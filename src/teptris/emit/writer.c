/* Streaming TOML writer: an op-stream in, TOML text out.
 *
 * Fuses the builder's DOM construction and the emitter's tree walk
 * into one pass: bindings that walk host objects (Python dicts, JS
 * objects) encode an op-stream instead of calling builder_put_* per
 * value and re-emitting from the DOM. Sections emit as
 * [dotted.headers] / [[aot.headers]] with full paths; arrays and
 * inline tables render inline.
 *
 * Op grammar (little-endian, mirroring the flatten payload styles):
 *   0x00 END-OF-CHUNK
 *   0x01 KEY       u8 klen <bytes>        (klen 0 = the EMPTY key '';
 *                         array ELEMENTS carry no key op at all - the
 *                         array-context prefix never consults the key,
 *                         so a stale/stray key inside an array is a
 *                         grammar violation, enforced ERR_ARG)
 *   0x02 STRING    u32 len <bytes>
 *   0x03 INT       i64
 *   0x04 FLOAT     f64
 *   0x05 FALSE
 *   0x06 TRUE
 *   0x07 DATETIME  u8 kind(4..7) <25 B, same layout as flatten>
 *   0x0F DATETIME-TEXT u32 len <bytes> - an RFC 3339 literal carried
 *                  as raw text (the JS dump's datetime shape); the
 *                  engine parses it with teptris_datetime_from_str at
 *                  decode (non-datetime text = ERR_ARG). Emits the
 *                  same canonical bytes as the structured op - the
 *                  host never parses datetimes.
 *   0x08 BEGIN-TABLE        section header ([k] / [a.b])
 *   0x09 BEGIN-ARRAY        inline array as a value
 *   0x0A BEGIN-AOT          array-of-tables ([[k]], elements via BEGIN-TABLE)
 *   0x0B BEGIN-INLINE-TABLE {inline table: array element or keyed value}
 *   0x0C CLOSE
 *   0x0D EMPTY-TABLE        (value {})
 *   0x0E EMPTY-ARRAY        (value [])
 *   0x10 RAW-NUMBER u32 len <bytes> - a TOML number lexeme (integer or
 *                  float, dec/hex/oct/bin, inf/nan) emitted verbatim
 *                  for exact numeric passthrough (big integers,
 *                  BigDecimal lexemes); the lexeme is validated against
 *                  the TOML 1.0 number grammar at decode (invalid text
 *                  = ERR_ARG), so the output is always valid TOML.
 *
 * Caller contract: within each table, feed every scalar BEFORE any
 * nested table/AOT - TOML forbids keys after a sub-table header, and
 * the writer enforces that with ERR_STATE instead of emitting invalid
 * TOML. */
#include <stdlib.h>
#include <string.h>

#include "emit_shared.h"
#include "teptris/parse/parse.h"
#include "teptris/teptris.h"

enum {
    W_END = 0x00,
    W_KEY = 0x01,
    W_STRING = 0x02,
    W_INT = 0x03,
    W_FLOAT = 0x04,
    W_FALSE = 0x05,
    W_TRUE = 0x06,
    W_DATETIME = 0x07,
    W_BEGIN_TABLE = 0x08,
    W_BEGIN_ARRAY = 0x09,
    W_BEGIN_AOT = 0x0A,
    W_BEGIN_INLINE_TABLE = 0x0B,
    W_CLOSE = 0x0C,
    W_EMPTY_TABLE = 0x0D,
    W_EMPTY_ARRAY = 0x0E,
    W_DATETIME_TEXT = 0x0F,
    W_RAW = 0x10
};

enum {
    F_TABLE,  /* section table (root or [dotted]) or an AOT element */
    F_ARRAY,  /* inline array */
    F_AOT,    /* the AOT itself: contributes its key to element paths */
    F_ITAB    /* inline table */
};

/* keys ride inline: the op grammar caps a key at 255 bytes, so no
 * key ever needs the heap — the per-key malloc/free pair profiled at
 * ~27% of the writer's flat-dump hot path (2026-11-11) */
#define W_KEY_INLINE 256

typedef struct wframe {
    struct wframe *down;
    int kind;
    int first;             /* inline separator state */
    int saw_subtable;      /* TBL: a nested section was opened under us */
    size_t path_prev;      /* writer path length before this frame's key */
} wframe;

struct teptris_writer {
    ebuf out;
    ebuf path; /* cached dotted path of the open keyed chain (header
                  text, emit_key-quoted): a section header copies it
                  instead of re-walking and re-quoting every ancestor */
    const char *key; /* pending key (points INTO the feed buffer; copied
                        into key_buf only when the chunk ends on it) */
    size_t key_len;
    int key_owned;
    char key_buf[W_KEY_INLINE];
    wframe *top;
    wframe *free_top; /* recycled frames: a section push/close pair no
                         longer calloc/frees a frame each */
    /* The first frames live in the writer itself: a small document's
     * push/close cycle (root + a handful of sections) never reaches
     * malloc/free. Only frames past this array are heap frames, and
     * teptris_writer_free skips freeing the inline ones. */
    wframe stack_frames[8];
    unsigned used_frames;
    int finished;
    teptris_status st;
    teptris_string_style string_style;
    teptris_float_style float_style;
};

static wframe *w_push(teptris_writer *w, int kind, size_t path_prev);

teptris_writer *teptris_writer_new_ex(const teptris_emit_options *opts)
{
    teptris_string_style style = TEPTRIS_STRING_STYLE_LITERAL;
    teptris_float_style fstyle = TEPTRIS_FLOAT_STYLE_TERSE;
    if (opts != NULL) {
        if (opts->string_style != TEPTRIS_STRING_STYLE_LITERAL &&
            opts->string_style != TEPTRIS_STRING_STYLE_BASIC) {
            return NULL;
        }
        if (opts->float_style != TEPTRIS_FLOAT_STYLE_TERSE &&
            opts->float_style != TEPTRIS_FLOAT_STYLE_RUBY) {
            return NULL;
        }
        style = opts->string_style;
        fstyle = opts->float_style;
    }
    teptris_writer *w = calloc(1, sizeof(*w));
    if (w != NULL) {
        w->string_style = style;
        w->float_style = fstyle;
        /* implicit root table: tracks root-level value/sub-table
         * ordering; never closed by CLOSE */
        w_push(w, F_TABLE, 0);
        w->st = TEPTRIS_OK;
    }
    return w;
}

teptris_writer *teptris_writer_new(void)
{
    return teptris_writer_new_ex(NULL);
}

static int w_frame_is_inline(const teptris_writer *w, const wframe *f)
{
    return f >= &w->stack_frames[0] &&
           f < &w->stack_frames[sizeof(w->stack_frames) /
                                sizeof(w->stack_frames[0])];
}

void teptris_writer_free(teptris_writer *w)
{
    if (w == NULL) {
        return;
    }
    while (w->top != NULL) {
        wframe *f = w->top;
        w->top = f->down;
        if (!w_frame_is_inline(w, f)) {
            free(f);
        }
    }
    while (w->free_top != NULL) {
        wframe *f = w->free_top;
        w->free_top = f->down;
        if (!w_frame_is_inline(w, f)) {
            free(f);
        }
    }
    free(w->out.p);
    free(w->path.p);
    free(w);
}

static void w_take_key(teptris_writer *w, const char *k, size_t klen,
                       int at_end)
{
    /* NULL means "no key"; the empty key stays PENDING as a present
     * but zero-length view (the parse side accepts '' = 1, so the
     * writer must emit it via emit_key) */
    if (klen >= W_KEY_INLINE) {
        w->st = TEPTRIS_ERR_ARG; /* the grammar caps keys at 255 */
        return;
    }
    if (at_end) {
        /* the feed buffer may die after this call; a key pending at
         * the chunk boundary needs its own copy */
        memcpy(w->key_buf, k, klen);
        w->key = w->key_buf;
        w->key_owned = 1;
    } else {
        w->key = k; /* zero-copy: consumed within this feed call */
        w->key_owned = 0;
    }
    w->key_len = klen;
}

static void w_clear_key(teptris_writer *w)
{
    w->key = NULL;
    w->key_len = 0;
    w->key_owned = 0;
}

static wframe *w_push(teptris_writer *w, int kind, size_t path_prev)
{
    wframe *f = w->free_top;
    if (f != NULL) {
        w->free_top = f->down;
        f->kind = kind;
        f->first = 0;
        f->saw_subtable = 0;
    } else if (w->used_frames < (unsigned)(sizeof(w->stack_frames) /
                                          sizeof(w->stack_frames[0]))) {
        f = &w->stack_frames[w->used_frames++];
        f->kind = kind;
        f->first = 0;
        f->saw_subtable = 0;
    } else {
        f = calloc(1, sizeof(*f));
        if (f == NULL) {
            w->st = TEPTRIS_ERR_ALLOC;
            return NULL;
        }
        f->kind = kind;
    }
    f->path_prev = path_prev;
    f->down = w->top;
    w->top = f;
    return f;
}

/* append the pending key to the cached path (dotted; outermost first) */
static void w_path_append_key(teptris_writer *w)
{
    if (w->path.len > 0) {
        eb_c(&w->path, '.');
    }
    emit_key(&w->path, (teptris_view){w->key, w->key_len}, w->string_style);
    if (w->path.st != TEPTRIS_OK) {
        w->st = w->path.st;
    }
}

/* section headers follow the previous line directly (emitter style) */
static void w_sep(teptris_writer *w)
{
    (void)w;
}

static inline void w_sep_val(teptris_writer *w, wframe *f)
{
    if (f->first) {
        eb_put(&w->out, ", ", 2);
    }
    f->first = 1;
}

/* emit "key = " in a section/inline-table context; arrays take bare
 * values with separators; inline-table pairs take a ", " before every
 * pair but the first */
static inline void w_keyed_prefix(teptris_writer *w)
{
    wframe *f = w->top;
    if (f != NULL && f->kind == F_TABLE) {
        /* the common section-value path, first: no frame-kind cascade */
        if (w->key == NULL) {
            w->st = TEPTRIS_ERR_ARG;
            return;
        }
        if (f->saw_subtable) {
            w->st = TEPTRIS_ERR_STATE; /* value after a nested table header */
            return;
        }
        emit_key(&w->out, (teptris_view){w->key, w->key_len}, w->string_style);
        eb_put(&w->out, " = ", 3);
        w_clear_key(w);
        return;
    }
    if (f != NULL && f->kind == F_ARRAY) {
        w_sep_val(w, f);
        return;
    }
    if (f != NULL && f->kind == F_ITAB) {
        w_sep_val(w, f);
    }
    if (w->key == NULL) {
        w->st = TEPTRIS_ERR_ARG;
        return;
    }
    if (f != NULL && f->saw_subtable) {
        w->st = TEPTRIS_ERR_STATE; /* value after a nested table header */
        return;
    }
    emit_key(&w->out, (teptris_view){w->key, w->key_len}, w->string_style);
    eb_put(&w->out, " = ", 3);
    w_clear_key(w);
}

static inline void w_end_line(teptris_writer *w)
{
    wframe *f = w->top;
    if (f == NULL || f->kind == F_TABLE) {
        eb_c(&w->out, '\n');
    }
    /* inside inline arrays/tables the separator or close comes next */
}

static inline uint32_t rd_le32(const uint8_t *p)
{
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    uint32_t u;
    memcpy(&u, p, 4);
    return u;
#else
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
#endif
}

static inline uint64_t rd_le64(const uint8_t *p)
{
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    uint64_t u;
    memcpy(&u, p, 8);
    return u;
#else
    uint64_t u = 0;
    for (int b = 0; b < 8; b++) {
        u |= (uint64_t)p[b] << (8 * b);
    }
    return u;
#endif
}

/* TOML 1.0 number grammar for the RAW op: dec/hex/oct/bin integers and
 * decimal floats (with fraction and/or exponent, underscores between
 * digits, no leading zeros) plus the signed special floats inf/nan. The
 * lexeme is emitted verbatim, so anything this rejects would have
 * produced invalid TOML. */
static bool w_digit_in(unsigned char c, int radix)
{
    switch (radix) {
    case 10:
        return c >= '0' && c <= '9';
    case 16:
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
               (c >= 'A' && c <= 'F');
    case 8:
        return c >= '0' && c <= '7';
    default:
        return c == '0' || c == '1';
    }
}

static bool w_scan_digits(const char *s, size_t n, size_t *i, int radix,
                          size_t *count)
{
    size_t p = *i;
    size_t digits = 0;
    bool prev_digit = false;
    while (p < n) {
        unsigned char c = (unsigned char)s[p];
        if (w_digit_in(c, radix)) {
            digits++;
            prev_digit = true;
            p++;
        } else if (c == '_' && prev_digit && p + 1 < n &&
                   w_digit_in((unsigned char)s[p + 1], radix)) {
            prev_digit = false; /* underscore only between two digits */
            p++;
        } else {
            break;
        }
    }
    if (digits == 0) {
        return false;
    }
    *i = p;
    *count = digits;
    return true;
}

static bool w_raw_number_valid(const char *s, size_t n)
{
    if (n == 0 || s == NULL) {
        return false;
    }
    size_t i = 0;
    if (s[i] == '+' || s[i] == '-') {
        i++;
    }
    if (i >= n) {
        return false;
    }
    if (n - i == 3 && (memcmp(s + i, "inf", 3) == 0 ||
                       memcmp(s + i, "nan", 3) == 0)) {
        return true;
    }
    if (i == 0 && s[0] == '0' && n > 1 &&
        (s[1] == 'x' || s[1] == 'o' || s[1] == 'b')) {
        int radix = s[1] == 'x' ? 16 : (s[1] == 'o' ? 8 : 2);
        size_t p = 2, count = 0;
        if (!w_scan_digits(s, n, &p, radix, &count)) {
            return false;
        }
        return p == n;
    }
    size_t count = 0;
    size_t p = i;
    if (!w_scan_digits(s, n, &p, 10, &count)) {
        return false;
    }
    if (s[i] == '0' && count > 1) {
        return false; /* leading zero */
    }
    if (p < n && s[p] == '.') {
        p++;
        if (!w_scan_digits(s, n, &p, 10, &count)) {
            return false;
        }
    }
    if (p < n && (s[p] == 'e' || s[p] == 'E')) {
        p++;
        if (p < n && (s[p] == '+' || s[p] == '-')) {
            p++;
        }
        if (!w_scan_digits(s, n, &p, 10, &count)) {
            return false;
        }
    }
    return p == n;
}

teptris_status teptris_writer_feed(teptris_writer *w, const uint8_t *ops,
                                   size_t len)
{
    if (w == NULL || (ops == NULL && len > 0)) {
        return TEPTRIS_ERR_ARG;
    }
    if (w->finished) {
        return TEPTRIS_ERR_STATE;
    }
    if (w->out.p == NULL && len > 0) {
        eb_reserve(&w->out, len);
        if (w->out.st != TEPTRIS_OK) {
            return w->out.st;
        }
    }
    size_t i = 0;
    while (i < len && w->st == TEPTRIS_OK) {
        uint8_t op = ops[i++];
        switch (op) {
        case W_END:
            if (w->key != NULL && !w->key_owned) {
                /* keep a pending key alive past this feed buffer */
                memcpy(w->key_buf, w->key, w->key_len);
                w->key = w->key_buf;
                w->key_owned = 1;
            }
            return w->st;
        case W_KEY: {
            if (i >= len) {
                w->st = TEPTRIS_ERR_ARG;
                break;
            }
            uint8_t klen = ops[i++];
            if (i + klen > len) {
                w->st = TEPTRIS_ERR_ARG;
                break;
            }
            w_take_key(w, (const char *)ops + i, klen,
                       i + klen == len);
            i += klen;
            break;
        }
        case W_STRING: {
            if (i + 4 > len) {
                w->st = TEPTRIS_ERR_ARG;
                break;
            }
            uint32_t vlen = rd_le32(ops + i);
            i += 4;
            if (i + vlen > len) {
                w->st = TEPTRIS_ERR_ARG;
                break;
            }
            w_keyed_prefix(w);
            if (w->st != TEPTRIS_OK) {
                break;
            }
            emit_string_value(&w->out,
                              (teptris_view){(const char *)ops + i, vlen},
                              w->string_style);
            i += vlen;
            w_end_line(w);
            break;
        }
        case W_INT: {
            if (i + 8 > len) {
                w->st = TEPTRIS_ERR_ARG;
                break;
            }
            uint64_t u = rd_le64(ops + i);
            int64_t v;
            memcpy(&v, &u, 8);
            i += 8;
            w_keyed_prefix(w);
            if (w->st != TEPTRIS_OK) {
                break;
            }
            emit_i64(&w->out, v);
            w_end_line(w);
            break;
        }
        case W_FLOAT: {
            if (i + 8 > len) {
                w->st = TEPTRIS_ERR_ARG;
                break;
            }
            uint64_t u = rd_le64(ops + i);
            double d;
            memcpy(&d, &u, 8);
            i += 8;
            w_keyed_prefix(w);
            if (w->st != TEPTRIS_OK) {
                break;
            }
            emit_float_style(&w->out, d, w->float_style);
            w_end_line(w);
            break;
        }
        case W_FALSE:
        case W_TRUE: {
            w_keyed_prefix(w);
            if (w->st != TEPTRIS_OK) {
                break;
            }
            if (op == W_TRUE) {
                eb_put(&w->out, "true", 4);
            } else {
                eb_put(&w->out, "false", 5);
            }
            w_end_line(w);
            break;
        }
        case W_DATETIME: {
            if (i + 26 > len) { /* kind + i64 year + 5 + u32 ns + i64 off */
                w->st = TEPTRIS_ERR_ARG;
                break;
            }
            uint8_t kb = ops[i];
            if (kb < 4 || kb > 7) {
                w->st = TEPTRIS_ERR_ARG;
                break;
            }
            teptris_datetime dt;
            uint64_t yr = rd_le64(ops + i + 1);
            uint64_t off = rd_le64(ops + i + 18);
            uint64_t ns = rd_le32(ops + i + 14);
            dt.year = (int32_t)yr;
            dt.month = ops[i + 9];
            dt.day = ops[i + 10];
            dt.hour = ops[i + 11];
            dt.minute = ops[i + 12];
            dt.second = ops[i + 13];
            memcpy(&dt.nanosecond, &ns, 4);
            dt.offset_seconds = (int32_t)off;
            i += 26;
            w_keyed_prefix(w);
            if (w->st != TEPTRIS_OK) {
                break;
            }
            emit_dt(&w->out, &dt, (teptris_kind)kb);
            w_end_line(w);
            break;
        }
        case W_DATETIME_TEXT: {
            if (i + 4 > len) {
                w->st = TEPTRIS_ERR_ARG;
                break;
            }
            uint32_t tlen = rd_le32(ops + i);
            i += 4;
            if (i + tlen > len) {
                w->st = TEPTRIS_ERR_ARG;
                break;
            }
            teptris_datetime dt;
            teptris_kind dk;
            if (teptris_datetime_from_str((const char *)ops + i, tlen, &dt,
                                          &dk) != TEPTRIS_OK) {
                w->st = TEPTRIS_ERR_ARG;
                break;
            }
            i += tlen;
            w_keyed_prefix(w);
            if (w->st != TEPTRIS_OK) {
                break;
            }
            emit_dt(&w->out, &dt, dk);
            w_end_line(w);
            break;
        }
        case W_BEGIN_TABLE: {
            wframe *t = w->top;
            if (t != NULL && (t->kind == F_ARRAY || t->kind == F_ITAB)) {
                /* sections cannot live inside inline containers; use
                 * BEGIN_INLINE_TABLE there */
                w->st = TEPTRIS_ERR_ARG;
                break;
            }
            size_t prev_len = w->path.len;
            if (t != NULL && t->kind == F_AOT) {
                /* element: [[path]] header (the AOT's cached path),
                 * keyless frame inheriting it */
                eb_put(&w->out, "[[", 2);
                eb_put(&w->out, w->path.p != NULL ? w->path.p : "",
                       w->path.len);
                eb_put(&w->out, "]]\n", 3);
                w_clear_key(w);
                w_push(w, F_TABLE, prev_len);
                break;
            }
            if (w->key == NULL) {
                w->st = TEPTRIS_ERR_ARG;
                break;
            }
            if (t != NULL) {
                t->saw_subtable = 1;
            }
            w_sep(w);
            w_path_append_key(w);
            if (w->st != TEPTRIS_OK) {
                break;
            }
            eb_c(&w->out, '[');
            eb_put(&w->out, w->path.p, w->path.len);
            eb_put(&w->out, "]\n", 2);
            w_clear_key(w);
            w_push(w, F_TABLE, prev_len);
            break;
        }
        case W_BEGIN_AOT: {
            if (w->key == NULL) {
                w->st = TEPTRIS_ERR_ARG;
                break;
            }
            wframe *t = w->top;
            if (t != NULL && t->kind != F_TABLE) {
                w->st = TEPTRIS_ERR_ARG;
                break;
            }
            if (t != NULL) {
                t->saw_subtable = 1;
            }
            size_t prev_len = w->path.len;
            w_path_append_key(w);
            if (w->st != TEPTRIS_OK) {
                break;
            }
            w_clear_key(w);
            w_push(w, F_AOT, prev_len);
            break;
        }
        case W_BEGIN_ARRAY: {
            wframe *t = w->top;
            if (t != NULL && t->kind == F_AOT) {
                w->st = TEPTRIS_ERR_ARG;
                break;
            }
            if (t == NULL || t->kind == F_TABLE || t->kind == F_ITAB) {
                if (w->key == NULL) {
                    w->st = TEPTRIS_ERR_ARG;
                    break;
                }
                if (t != NULL && t->saw_subtable) {
                    w->st = TEPTRIS_ERR_STATE;
                    break;
                }
                if (t != NULL && t->kind == F_ITAB) {
                    w_sep_val(w, t);
                }
                emit_key(&w->out, (teptris_view){w->key, w->key_len},
                         w->string_style);
                eb_put(&w->out, " = [", 4);
                w_clear_key(w);
            } else { /* F_ARRAY: nested inline array */
                w_sep_val(w, t);
                eb_c(&w->out, '[');
            }
            w_push(w, F_ARRAY, w->path.len);
            break;
        }
        case W_BEGIN_INLINE_TABLE: {
            wframe *t = w->top;
            if (t != NULL && t->kind == F_ARRAY) {
                if (w->key != NULL) {
                    w->st = TEPTRIS_ERR_ARG;
                    break;
                }
                w_sep_val(w, t);
            } else {
                if (w->key == NULL) {
                    w->st = TEPTRIS_ERR_ARG;
                    break;
                }
                if (t != NULL && t->saw_subtable) {
                    w->st = TEPTRIS_ERR_STATE;
                    break;
                }
                if (t != NULL && t->kind == F_ITAB) {
                    w_sep_val(w, t);
                }
                emit_key(&w->out, (teptris_view){w->key, w->key_len},
                         w->string_style);
                eb_put(&w->out, " = ", 3);
                w_clear_key(w);
            }
            eb_c(&w->out, '{');
            w_push(w, F_ITAB, w->path.len);
            break;
        }
        case W_CLOSE: {
            wframe *f = w->top;
            if (f == NULL || f->down == NULL) {
                w->st = TEPTRIS_ERR_ARG; /* nothing (or only the root) open */
                break;
            }
            int kind = f->kind;
            w->top = f->down;
            w->path.len = f->path_prev; /* restore the parent section path */
            f->down = w->free_top; /* recycle: sections push/close in cycles */
            w->free_top = f;
            if (kind == F_ARRAY) {
                eb_c(&w->out, ']');
                w_end_line(w);
            } else if (kind == F_ITAB) {
                eb_c(&w->out, '}');
                w_end_line(w);
            }
            break;
        }
        case W_RAW: {
            if (i + 4 > len) {
                w->st = TEPTRIS_ERR_ARG;
                break;
            }
            uint32_t rlen = rd_le32(ops + i);
            i += 4;
            if (i + rlen > len ||
                !w_raw_number_valid((const char *)ops + i, rlen)) {
                w->st = TEPTRIS_ERR_ARG;
                break;
            }
            w_keyed_prefix(w);
            if (w->st != TEPTRIS_OK) {
                break;
            }
            eb_put(&w->out, (const char *)ops + i, rlen);
            i += rlen;
            w_end_line(w);
            break;
        }
        case W_EMPTY_TABLE:
        case W_EMPTY_ARRAY: {
            w_keyed_prefix(w);
            if (w->st != TEPTRIS_OK) {
                break;
            }
            if (op == W_EMPTY_TABLE) {
                eb_put(&w->out, "{}", 2);
            } else {
                eb_put(&w->out, "[]", 2);
            }
            w_end_line(w);
            break;
        }
        default:
            w->st = TEPTRIS_ERR_ARG;
            break;
        }
    }
    return w->st;
}

teptris_status teptris_writer_drain(teptris_writer *w, char **buf,
                                    size_t *len)
{
    if (w == NULL || buf == NULL || len == NULL) {
        return TEPTRIS_ERR_ARG;
    }
    *buf = NULL;
    *len = 0;
    if (w->st != TEPTRIS_OK) {
        return w->st;
    }
    if (w->out.len == 0) {
        return TEPTRIS_OK;
    }
    char *copy = malloc(w->out.len + 1);
    if (copy == NULL) {
        return TEPTRIS_ERR_ALLOC;
    }
    memcpy(copy, w->out.p, w->out.len);
    copy[w->out.len] = '\0';
    *buf = copy;
    *len = w->out.len;
    w->out.len = 0; /* keep the buffer for the next chunk */
    return TEPTRIS_OK;
}

teptris_status teptris_writer_finish(teptris_writer *w, char **buf,
                                     size_t *len)
{
    if (w == NULL || buf == NULL || len == NULL) {
        return TEPTRIS_ERR_ARG;
    }
    *buf = NULL;
    *len = 0;
    if (w->top == NULL || w->top->down != NULL) {
        return TEPTRIS_ERR_STATE; /* unclosed containers */
    }
    if (w->st != TEPTRIS_OK) {
        return w->st;
    }
    w->finished = 1;
    if (w->out.p == NULL) {
        char *empty = malloc(1);
        if (empty == NULL) {
            return TEPTRIS_ERR_ALLOC;
        }
        empty[0] = '\0';
        *buf = empty;
        *len = 0;
        return TEPTRIS_OK;
    }
    w->out.p[w->out.len] = '\0';
    *buf = w->out.p;
    *len = w->out.len;
    w->out.p = NULL; /* ownership transferred */
    return TEPTRIS_OK;
}
