/* teptris lsp — stdio JSON-RPC 2.0 language server (issue #278).
 *
 * A reference TOML language server built only on the engine faces:
 *   - teptris_parse_diagnostics          multi-error diagnostics
 *   - teptris_document_sourcemap        statement spans
 *   - teptris_document_node_span        defining statement spans
 *   - teptris_document_lookup + DOM     key-path resolution
 *   - teptris_node_table_rename_key     CST key rename
 *   - teptris_document_emit_preserving  format-preserving output
 *   - teptris_document_emit             canonical formatting
 *   - teptris_schema_compile_ex / validate_doc   JSON Schema 2020-12
 *
 * Protocol: LSP 3.17 subset over stdio. Nothing but JSON-RPC frames is
 * ever written to stdout; the server is single-threaded and processes
 * messages in order (one message in, its responses out). */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "teptris/schema.h"
#include "teptris/teptris.h"

#include "cli_common.h"
#include "lsp.h"
#include "lsp_proto.h"

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

/* ------------------------------------------------------------- server -- */

typedef struct lsp_doc {
    char* uri;
    size_t uri_len;
    char* text;
    size_t len;
    long long version;
    int has_version;
} lsp_doc;

typedef struct lsp_schema_entry {
    char* path;
    char* text;
    size_t text_len;
    teptris_schema* schema;
    char* error; /* compile diagnostic when schema == NULL */
} lsp_schema_entry;

typedef struct lsp_server {
    lsp_doc* docs;
    size_t ndocs;
    size_t docs_cap;
    lsp_schema_entry* schemas;
    size_t nschemas;
    size_t schemas_cap;
    const char* cli_schema_path;
    int strict_10;
    int initialized;
    int shutdown_received;
    int should_exit;
    int exit_code;
} lsp_server;

/* ---------------------------------------------------------- small utils -- */

static char* dup_bytes(const char* s, size_t n) {
    char* p = malloc(n + 1);
    if (p == NULL) {
        return NULL;
    }
    if (n > 0 && s != NULL) {
        memcpy(p, s, n);
    }
    p[n] = '\0';
    return p;
}

static char* fmt_alloc2(const char* prefix, const char* a, const char* mid, const char* b) {
    size_t lp = prefix != NULL ? strlen(prefix) : 0;
    size_t la = a != NULL ? strlen(a) : 0;
    size_t lm = mid != NULL ? strlen(mid) : 0;
    size_t lb = b != NULL ? strlen(b) : 0;
    char* p = malloc(lp + la + lm + lb + 1);
    if (p == NULL) {
        return NULL;
    }
    size_t off = 0;
    if (lp) {
        memcpy(p + off, prefix, lp);
        off += lp;
    }
    if (la) {
        memcpy(p + off, a, la);
        off += la;
    }
    if (lm) {
        memcpy(p + off, mid, lm);
        off += lm;
    }
    if (lb) {
        memcpy(p + off, b, lb);
        off += lb;
    }
    p[off] = '\0';
    return p;
}

static char* read_file_all(const char* path, size_t* len_out) {
    FILE* f = fopen(path, "rb");
    if (f == NULL) {
        return NULL;
    }
    size_t cap = 4096, n = 0;
    char* buf = malloc(cap);
    if (buf == NULL) {
        fclose(f);
        return NULL;
    }
    for (;;) {
        if (n == cap) {
            if (cap > ((size_t)-1) / 2) {
                free(buf);
                fclose(f);
                return NULL;
            }
            cap *= 2;
            char* nb = realloc(buf, cap);
            if (nb == NULL) {
                free(buf);
                fclose(f);
                return NULL;
            }
            buf = nb;
        }
        size_t r = fread(buf + n, 1, cap - n, f);
        n += r;
        if (r == 0) {
            break;
        }
    }
    fclose(f);
    *len_out = n;
    return buf;
}

static int method_eq(const char* m, size_t n, const char* lit) {
    size_t l = strlen(lit);
    return n == l && memcmp(m, lit, l) == 0;
}

static int json_uint(const lsp_json* v, size_t* out) {
    const char* s = NULL;
    size_t n = 0;
    if (!lsp_json_number_raw(v, &s, &n) || n == 0) {
        return 0;
    }
    unsigned long long x = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9') {
            return 0;
        }
        unsigned long long d = (unsigned long long)(s[i] - '0');
        if (x > ((unsigned long long)-1 - d) / 10) {
            return 0;
        }
        x = x * 10 + d;
    }
    if (x > (unsigned long long)((size_t)-1)) {
        return 0;
    }
    *out = (size_t)x;
    return 1;
}

static int json_ll(const lsp_json* v, long long* out) {
    const char* s = NULL;
    size_t n = 0;
    if (!lsp_json_number_raw(v, &s, &n) || n == 0) {
        return 0;
    }
    size_t i = 0;
    int neg = 0;
    if (s[0] == '-') {
        neg = 1;
        i = 1;
    }
    if (i >= n) {
        return 0;
    }
    unsigned long long x = 0;
    for (; i < n; i++) {
        if (s[i] < '0' || s[i] > '9') {
            return 0;
        }
        unsigned long long d = (unsigned long long)(s[i] - '0');
        if (x > ((unsigned long long)-1 - d) / 10) {
            return 0;
        }
        x = x * 10 + d;
    }
    if (neg) {
        if (x > (unsigned long long)(1ULL << 63)) {
            return 0;
        }
        *out = (long long)(-(long long)x);
    } else {
        if (x > (unsigned long long)((1ULL << 63) - 1)) {
            return 0;
        }
        *out = (long long)x;
    }
    return 1;
}

/* -------------------------------------------------- UTF-8 / UTF-16 positions -- */

static void lsp_append_utf8(lsp_buf* b, unsigned long cp) {
    char tmp[4];
    size_t n;
    if (cp < 0x80) {
        tmp[0] = (char)cp;
        n = 1;
    } else if (cp < 0x800) {
        tmp[0] = (char)(0xC0 | (cp >> 6));
        tmp[1] = (char)(0x80 | (cp & 0x3F));
        n = 2;
    } else if (cp < 0x10000) {
        tmp[0] = (char)(0xE0 | (cp >> 12));
        tmp[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[2] = (char)(0x80 | (cp & 0x3F));
        n = 3;
    } else {
        tmp[0] = (char)(0xF0 | (cp >> 18));
        tmp[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        tmp[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[3] = (char)(0x80 | (cp & 0x3F));
        n = 4;
    }
    lsp_buf_append(b, tmp, n);
}

/* Decode one UTF-8 code point; invalid sequences consume one byte as a
 * single unit so malformed input still yields monotonic positions. */
static size_t utf8_decode(const char* s, size_t len, unsigned long* cp) {
    const unsigned char* u = (const unsigned char*)s;
    if (len == 0) {
        *cp = 0;
        return 0;
    }
    unsigned char c = u[0];
    if (c < 0x80) {
        *cp = c;
        return 1;
    }
    if ((c & 0xE0) == 0xC0 && len >= 2 && (u[1] & 0xC0) == 0x80) {
        *cp = ((unsigned long)(c & 0x1F) << 6) | (u[1] & 0x3F);
        return 2;
    }
    if ((c & 0xF0) == 0xE0 && len >= 3 && (u[1] & 0xC0) == 0x80 && (u[2] & 0xC0) == 0x80) {
        *cp =
            ((unsigned long)(c & 0x0F) << 12) | ((unsigned long)(u[1] & 0x3F) << 6) | (u[2] & 0x3F);
        return 3;
    }
    if ((c & 0xF8) == 0xF0 && len >= 4 && (u[1] & 0xC0) == 0x80 && (u[2] & 0xC0) == 0x80 &&
        (u[3] & 0xC0) == 0x80) {
        *cp = ((unsigned long)(c & 0x07) << 18) | ((unsigned long)(u[1] & 0x3F) << 12) |
              ((unsigned long)(u[2] & 0x3F) << 6) | (u[3] & 0x3F);
        return 4;
    }
    *cp = c;
    return 1;
}

static void offset_to_position(const char* text, size_t len, size_t off, size_t* line_out,
                               size_t* char_out) {
    if (off > len) {
        off = len;
    }
    size_t line = 0, ch = 0, i = 0;
    while (i < off) {
        if (text[i] == '\n') {
            line++;
            ch = 0;
            i++;
            continue;
        }
        unsigned long cp = 0;
        size_t clen = utf8_decode(text + i, len - i, &cp);
        if (clen == 0) {
            clen = 1;
        }
        if (i + clen > off) {
            /* offset inside a code point: count the partial bytes as one */
            ch += 1;
            i = off;
            break;
        }
        ch += cp >= 0x10000 ? 2 : 1;
        i += clen;
    }
    *line_out = line;
    *char_out = ch;
}

static size_t position_to_offset(const char* text, size_t len, size_t line, size_t character) {
    size_t i = 0, cur_line = 0;
    while (cur_line < line && i < len) {
        if (text[i] == '\n') {
            cur_line++;
        }
        i++;
    }
    if (cur_line < line) {
        return len;
    }
    size_t units = 0;
    while (i < len && units < character) {
        if (text[i] == '\n') {
            break;
        }
        unsigned long cp = 0;
        size_t clen = utf8_decode(text + i, len - i, &cp);
        if (clen == 0) {
            break;
        }
        size_t u = cp >= 0x10000 ? 2 : 1;
        if (units + u > character) {
            break;
        }
        units += u;
        i += clen;
    }
    return i;
}

static void put_position(lsp_buf* b, const char* text, size_t len, size_t off) {
    size_t line = 0, ch = 0;
    offset_to_position(text, len, off, &line, &ch);
    lsp_buf_puts(b, "{\"line\":");
    lsp_buf_put_uint(b, (unsigned long long)line);
    lsp_buf_puts(b, ",\"character\":");
    lsp_buf_put_uint(b, (unsigned long long)ch);
    lsp_buf_putc(b, '}');
}

static void put_range(lsp_buf* b, const char* text, size_t len, size_t start, size_t end) {
    lsp_buf_puts(b, "{\"start\":");
    put_position(b, text, len, start);
    lsp_buf_puts(b, ",\"end\":");
    put_position(b, text, len, end);
    lsp_buf_putc(b, '}');
}

/* ---------------------------------------------------- TOML key components -- */

typedef struct lsp_key_comp {
    size_t start; /* byte offsets relative to the key text */
    size_t end;
} lsp_key_comp;

static int is_ws_byte(char c) {
    return c == ' ' || c == '\t';
}

/* Split a decoded-safe dotted key path as written (bare, "basic" or
 * 'literal' components) into component byte spans. Returns 1 on
 * success, 0 on malformed text or too many components. */
static int key_split(const char* s, size_t len, lsp_key_comp* comps, size_t max_comps,
                     size_t* n_out) {
    size_t i = 0, n = 0;
    while (i < len) {
        while (i < len && is_ws_byte(s[i])) {
            i++;
        }
        if (i >= len) {
            break;
        }
        if (n == max_comps) {
            return 0;
        }
        size_t start = i;
        if (s[i] == '"') {
            i++;
            int closed = 0;
            while (i < len) {
                if (s[i] == '\\') {
                    i += (i + 1 < len) ? 2 : 1;
                    continue;
                }
                if (s[i] == '"') {
                    i++;
                    closed = 1;
                    break;
                }
                i++;
            }
            if (!closed) {
                return 0;
            }
        } else if (s[i] == '\'') {
            i++;
            int closed = 0;
            while (i < len) {
                if (s[i] == '\'') {
                    i++;
                    closed = 1;
                    break;
                }
                i++;
            }
            if (!closed) {
                return 0;
            }
        } else {
            while (i < len && !is_ws_byte(s[i]) && s[i] != '.') {
                i++;
            }
        }
        comps[n].start = start;
        comps[n].end = i;
        n++;
        while (i < len && is_ws_byte(s[i])) {
            i++;
        }
        if (i < len) {
            if (s[i] != '.') {
                return 0;
            }
            i++;
            size_t j = i;
            while (j < len && is_ws_byte(s[j])) {
                j++;
            }
            if (j >= len) {
                return 0;
            }
        }
    }
    *n_out = n;
    return n > 0;
}

static int hex_digit(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

/* Decode one TOML key component (bare name, "basic" string with escapes
 * or 'literal' string) into the decoded key name. */
static int decode_component(const char* s, size_t len, lsp_buf* out) {
    if (len >= 2 && s[0] == '"' && s[len - 1] == '"') {
        size_t i = 1, end = len - 1;
        while (i < end) {
            char c = s[i];
            if (c != '\\') {
                lsp_buf_putc(out, c);
                i++;
                continue;
            }
            i++;
            if (i >= end) {
                return 0;
            }
            char e = s[i++];
            switch (e) {
            case 'b':
                lsp_buf_putc(out, '\b');
                break;
            case 't':
                lsp_buf_putc(out, '\t');
                break;
            case 'n':
                lsp_buf_putc(out, '\n');
                break;
            case 'f':
                lsp_buf_putc(out, '\f');
                break;
            case 'r':
                lsp_buf_putc(out, '\r');
                break;
            case '"':
                lsp_buf_putc(out, '"');
                break;
            case '\\':
                lsp_buf_putc(out, '\\');
                break;
            case 'e':
                lsp_buf_putc(out, 0x1B);
                break;
            case 'x':
            case 'u':
            case 'U': {
                size_t nd = e == 'x' ? 2 : (e == 'u' ? 4 : 8);
                if (i + nd > end) {
                    return 0;
                }
                unsigned long cp = 0;
                for (size_t k = 0; k < nd; k++) {
                    int h = hex_digit(s[i + k]);
                    if (h < 0) {
                        return 0;
                    }
                    cp = (cp << 4) | (unsigned long)h;
                }
                i += nd;
                if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
                    return 0;
                }
                lsp_append_utf8(out, cp);
                break;
            }
            default:
                return 0;
            }
        }
        return !out->oom;
    }
    if (len >= 2 && s[0] == '\'' && s[len - 1] == '\'') {
        lsp_buf_append(out, s + 1, len - 2);
        return !out->oom;
    }
    lsp_buf_append(out, s, len);
    return !out->oom;
}

static size_t comp_at(const lsp_key_comp* comps, size_t n, size_t rel) {
    size_t sel = 0;
    for (size_t i = 0; i < n; i++) {
        if (comps[i].start <= rel) {
            sel = i;
        } else {
            break;
        }
    }
    return sel;
}

/* ------------------------------------------------ DOM path resolution -- */

/* Resolve a dotted key path (as written: bare / quoted components) from
 * `start`, descending into the last element of any array-of-tables
 * encountered. Returns the node or NULL. */
static const teptris_node* resolve_dom_path(const teptris_node* start, const char* raw,
                                            size_t raw_len) {
    if (raw_len == 0) {
        return start;
    }
    lsp_key_comp comps[64];
    size_t nc = 0;
    if (!key_split(raw, raw_len, comps, 64, &nc)) {
        return NULL;
    }
    const teptris_node* cur = start;
    for (size_t i = 0; i < nc; i++) {
        if (cur == NULL) {
            return NULL;
        }
        if (teptris_node_kind(cur) == TEPTRIS_ARRAY) {
            size_t alen = teptris_node_array_length(cur);
            if (alen == 0) {
                return NULL;
            }
            cur = teptris_node_array_at(cur, alen - 1);
        }
        if (cur == NULL || teptris_node_kind(cur) != TEPTRIS_TABLE) {
            return NULL;
        }
        lsp_buf name;
        lsp_buf_init(&name);
        if (!decode_component(raw + comps[i].start, comps[i].end - comps[i].start, &name)) {
            lsp_buf_free(&name);
            return NULL;
        }
        const teptris_node* next =
            teptris_node_table_get(cur, name.data != NULL ? name.data : "", name.len);
        lsp_buf_free(&name);
        if (next == NULL) {
            return NULL;
        }
        cur = next;
    }
    if (cur != NULL && teptris_node_kind(cur) == TEPTRIS_ARRAY) {
        size_t alen = teptris_node_array_length(cur);
        if (alen > 0) {
            const teptris_node* last = teptris_node_array_at(cur, alen - 1);
            if (last != NULL && teptris_node_kind(last) == TEPTRIS_TABLE) {
                cur = last;
            }
        }
    }
    return cur;
}

/* ------------------------------- source order: statement + section scan -- */

typedef struct lsp_aot {
    char* key;
    size_t key_len;
    size_t index;
} lsp_aot;

typedef struct lsp_aot_map {
    lsp_aot* items;
    size_t n;
    size_t cap;
} lsp_aot_map;

static lsp_aot* aot_find(lsp_aot_map* m, const char* key, size_t len) {
    for (size_t i = 0; i < m->n; i++) {
        if (m->items[i].key_len == len && memcmp(m->items[i].key, key, len) == 0) {
            return &m->items[i];
        }
    }
    return NULL;
}

static lsp_aot* aot_add(lsp_aot_map* m, const char* key, size_t len) {
    if (m->n == m->cap) {
        size_t cap = m->cap == 0 ? 8 : m->cap * 2;
        lsp_aot* items = realloc(m->items, cap * sizeof *items);
        if (items == NULL) {
            return NULL;
        }
        m->items = items;
        m->cap = cap;
    }
    char* k = dup_bytes(key, len);
    if (k == NULL) {
        return NULL;
    }
    lsp_aot* e = &m->items[m->n++];
    e->key = k;
    e->key_len = len;
    e->index = 0;
    return e;
}

static void aot_map_free(lsp_aot_map* m) {
    for (size_t i = 0; i < m->n; i++) {
        free(m->items[i].key);
    }
    free(m->items);
    m->items = NULL;
    m->n = 0;
    m->cap = 0;
}

/* Canonical, collision-free encoding of a decoded path prefix:
 * "<len>:<name>|" per component, plus "#<index>|" for an AOT element. */
static void canon_append(lsp_buf* ck, const char* name, size_t nlen, int has_index, size_t idx) {
    lsp_buf_put_uint(ck, (unsigned long long)nlen);
    lsp_buf_putc(ck, ':');
    lsp_buf_append(ck, name, nlen);
    lsp_buf_putc(ck, '|');
    if (has_index) {
        lsp_buf_putc(ck, '#');
        lsp_buf_put_uint(ck, (unsigned long long)idx);
        lsp_buf_putc(ck, '|');
    }
}

/* Resolve a [table] / [[array-of-tables]] header path to its DOM node,
 * updating `map` for array-of-tables occurrence indices as headers are
 * walked in source order. */
static const teptris_node* resolve_header(const teptris_document* doc, const char* raw,
                                          size_t raw_len, int is_aot, lsp_aot_map* map) {
    lsp_key_comp comps[64];
    size_t nc = 0;
    if (raw_len == 0 || !key_split(raw, raw_len, comps, 64, &nc)) {
        return NULL;
    }
    lsp_buf lp, ck;
    lsp_buf_init(&lp);
    lsp_buf_init(&ck);
    const teptris_node* node = NULL;
    int ok = 1;
    for (size_t j = 0; j < nc; j++) {
        const char* craw = raw + comps[j].start;
        size_t craw_len = comps[j].end - comps[j].start;
        lsp_buf name;
        lsp_buf_init(&name);
        if (!decode_component(craw, craw_len, &name)) {
            lsp_buf_free(&name);
            ok = 0;
            break;
        }
        lsp_buf arrkey;
        lsp_buf_init(&arrkey);
        lsp_buf_append(&arrkey, ck.data != NULL ? ck.data : "", ck.len);
        canon_append(&arrkey, name.data != NULL ? name.data : "", name.len, 0, 0);
        lsp_aot* e = aot_find(map, arrkey.data != NULL ? arrkey.data : "", arrkey.len);
        int is_last = (j + 1 == nc);
        int has_idx = 0;
        size_t idx = 0;
        if (is_last && is_aot) {
            if (e != NULL) {
                e->index++;
                idx = e->index;
            } else {
                e = aot_add(map, arrkey.data != NULL ? arrkey.data : "", arrkey.len);
                if (e == NULL) {
                    lsp_buf_free(&arrkey);
                    lsp_buf_free(&name);
                    ok = 0;
                    break;
                }
                e->index = 0;
                idx = 0;
            }
            has_idx = 1;
        } else if (e != NULL) {
            has_idx = 1;
            idx = e->index;
        }
        lsp_buf_free(&arrkey);
        canon_append(&ck, name.data != NULL ? name.data : "", name.len, has_idx, idx);
        lsp_buf_free(&name);
        if (lp.len > 0) {
            lsp_buf_putc(&lp, '.');
        }
        lsp_buf_append(&lp, craw, craw_len);
        if (has_idx) {
            lsp_buf_putc(&lp, '.');
            lsp_buf_put_uint(&lp, (unsigned long long)idx);
        }
        if (lp.oom || ck.oom) {
            ok = 0;
            break;
        }
    }
    if (ok) {
        if (teptris_document_lookup(doc, lp.data != NULL ? lp.data : "", lp.len, &node) !=
            TEPTRIS_OK) {
            node = NULL;
        }
    }
    lsp_buf_free(&lp);
    lsp_buf_free(&ck);
    return node;
}

typedef struct lsp_stmt_ctx {
    int found;
    int is_header;
    teptris_span_kind kind;
    size_t start, end;
    size_t key_start, key_end;
    size_t value_start, value_end;
    int in_key;
    int in_value;
    const teptris_node* section_node;
    int has_section;
    size_t section_key_start, section_key_end;
} lsp_stmt_ctx;

/* Locate the statement containing byte offset `off`, tracking the
 * enclosing section table node (and its header key bytes). */
static int scan_statement(const teptris_document* doc, const char* text, size_t len, size_t off,
                          lsp_stmt_ctx* ctx) {
    memset(ctx, 0, sizeof *ctx);
    teptris_sourcemap* m = teptris_document_sourcemap(doc);
    if (m == NULL) {
        return 0;
    }
    lsp_aot_map map;
    memset(&map, 0, sizeof map);
    const teptris_node* section = teptris_document_root(doc);
    int has_section = 0;
    size_t sec_ks = 0, sec_ke = 0;
    size_t count = teptris_sourcemap_count(m);
    int hit = 0;
    for (size_t i = 0; i < count && !hit; i++) {
        teptris_span_entry e;
        if (teptris_sourcemap_get(m, i, &e) != TEPTRIS_OK) {
            continue;
        }
        if (e.start_offset > len || e.end_offset > len || e.start_offset > e.end_offset) {
            continue;
        }
        size_t ks = e.key_start, ke = e.key_end;
        if (!(ks < ke && ks >= e.start_offset && ke <= e.end_offset && ke <= len)) {
            if (e.key != NULL && e.key >= text && e.key <= text + len) {
                size_t diff = (size_t)(e.key - text);
                if (diff + e.key_len <= len) {
                    ks = diff;
                    ke = diff + e.key_len;
                } else {
                    ks = ke = 0;
                }
            } else {
                ks = ke = 0;
            }
        }
        if (e.kind == TEPTRIS_SPAN_TABLE || e.kind == TEPTRIS_SPAN_TABLE_ARRAY) {
            int is_aot = e.kind == TEPTRIS_SPAN_TABLE_ARRAY;
            const teptris_node* sec = resolve_header(doc, text + ks, ke - ks, is_aot, &map);
            if (sec != NULL) {
                section = sec;
            }
            has_section = 1;
            sec_ks = ks;
            sec_ke = ke;
            if (off >= e.start_offset && off <= e.end_offset) {
                ctx->found = 1;
                ctx->is_header = 1;
                ctx->kind = e.kind;
                ctx->start = e.start_offset;
                ctx->end = e.end_offset;
                ctx->key_start = ks;
                ctx->key_end = ke;
                ctx->in_key = ks < ke && off >= ks && off <= ke;
                ctx->section_node = section;
                ctx->has_section = 1;
                ctx->section_key_start = ks;
                ctx->section_key_end = ke;
                hit = 1;
            }
        } else if (e.kind == TEPTRIS_SPAN_KEYVALUE) {
            if (off >= e.start_offset && off <= e.end_offset) {
                ctx->found = 1;
                ctx->is_header = 0;
                ctx->kind = e.kind;
                ctx->start = e.start_offset;
                ctx->end = e.end_offset;
                ctx->key_start = ks;
                ctx->key_end = ke;
                ctx->value_start = e.value_start;
                ctx->value_end = e.value_end;
                ctx->in_key = ks < ke && off >= ks && off <= ke;
                ctx->in_value = off >= e.value_start && off <= e.value_end;
                ctx->section_node = section;
                ctx->has_section = has_section;
                ctx->section_key_start = sec_ks;
                ctx->section_key_end = sec_ke;
                hit = 1;
            }
        }
        if (!hit && e.kind != TEPTRIS_SPAN_COMMENT && e.start_offset > off) {
            break;
        }
    }
    aot_map_free(&map);
    teptris_sourcemap_free(m);
    return hit;
}

/* ----------------------------------------------- path resolution target -- */

typedef struct lsp_target {
    const teptris_node* node;
    lsp_buf path;
    size_t range_start;
    size_t range_end;
    int in_key;
} lsp_target;

/* Resolve the key path at byte offset `off`: the component under the
 * cursor when the cursor is on a key (or header) path, otherwise the
 * statement's whole key path. */
static int resolve_target(const teptris_document* doc, const char* text, size_t len, size_t off,
                          lsp_target* t) {
    memset(t, 0, sizeof *t);
    lsp_buf_init(&t->path);
    lsp_stmt_ctx ctx;
    if (!scan_statement(doc, text, len, off, &ctx) || !ctx.found) {
        return 0;
    }
    if (!(ctx.key_end > ctx.key_start) || ctx.key_end > len) {
        return 0;
    }
    const char* key = text + ctx.key_start;
    size_t key_len = ctx.key_end - ctx.key_start;
    lsp_key_comp comps[64];
    size_t nc = 0;
    if (!key_split(key, key_len, comps, 64, &nc)) {
        return 0;
    }
    size_t sel;
    if (ctx.in_key) {
        size_t rel = off - ctx.key_start;
        sel = comp_at(comps, nc, rel);
        t->range_start = ctx.key_start + comps[sel].start;
        t->range_end = ctx.key_start + comps[sel].end;
        t->in_key = 1;
    } else {
        sel = nc - 1;
        t->range_start = ctx.start;
        t->range_end = ctx.end;
    }
    if (ctx.is_header) {
        const char* raw = key + comps[0].start;
        size_t rlen = comps[sel].end - comps[0].start;
        const teptris_node* node = NULL;
        if (teptris_document_lookup(doc, raw, rlen, &node) != TEPTRIS_OK) {
            node = NULL;
        }
        if (node == NULL && sel == nc - 1) {
            node = ctx.section_node;
        }
        if (node == NULL) {
            lsp_buf_free(&t->path);
            return 0;
        }
        t->node = node;
        for (size_t i = 0; i <= sel; i++) {
            if (i > 0) {
                lsp_buf_putc(&t->path, '.');
            }
            lsp_buf_append(&t->path, key + comps[i].start, comps[i].end - comps[i].start);
        }
    } else {
        const teptris_node* node = resolve_dom_path(ctx.section_node, key, comps[sel].end);
        if (node == NULL) {
            lsp_buf_free(&t->path);
            return 0;
        }
        t->node = node;
        if (ctx.has_section && ctx.section_key_end > ctx.section_key_start) {
            lsp_buf_append(&t->path, text + ctx.section_key_start,
                           ctx.section_key_end - ctx.section_key_start);
        }
        for (size_t i = 0; i <= sel; i++) {
            if (t->path.len > 0) {
                lsp_buf_putc(&t->path, '.');
            }
            lsp_buf_append(&t->path, key + comps[i].start, comps[i].end - comps[i].start);
        }
    }
    if (t->path.oom) {
        lsp_buf_free(&t->path);
        return 0;
    }
    return 1;
}

/* Fallback defining-statement search for nodes without a statement span
 * of their own (implicit / dotted tables, inline members): walk the
 * source map again and compare DOM node identity. */
static int find_definition_stmt(const teptris_document* doc, const char* text, size_t len,
                                const teptris_node* target, size_t* start_out, size_t* end_out) {
    teptris_sourcemap* m = teptris_document_sourcemap(doc);
    if (m == NULL) {
        return 0;
    }
    lsp_aot_map map;
    memset(&map, 0, sizeof map);
    const teptris_node* root = teptris_document_root(doc);
    const teptris_node* section = root;
    int found = 0;
    size_t count = teptris_sourcemap_count(m);
    for (size_t i = 0; i < count && !found; i++) {
        teptris_span_entry e;
        if (teptris_sourcemap_get(m, i, &e) != TEPTRIS_OK) {
            continue;
        }
        if (e.start_offset > len || e.end_offset > len || e.start_offset > e.end_offset) {
            continue;
        }
        size_t ks = e.key_start, ke = e.key_end;
        if (!(ks < ke && ks >= e.start_offset && ke <= e.end_offset && ke <= len)) {
            if (e.key != NULL && e.key >= text && e.key <= text + len) {
                size_t diff = (size_t)(e.key - text);
                if (diff + e.key_len <= len) {
                    ks = diff;
                    ke = diff + e.key_len;
                } else {
                    ks = ke = 0;
                }
            } else {
                ks = ke = 0;
            }
        }
        if (e.kind == TEPTRIS_SPAN_TABLE || e.kind == TEPTRIS_SPAN_TABLE_ARRAY) {
            int is_aot = e.kind == TEPTRIS_SPAN_TABLE_ARRAY;
            const teptris_node* sec = resolve_header(doc, text + ks, ke - ks, is_aot, &map);
            if (sec != NULL) {
                section = sec;
                if (sec == target) {
                    *start_out = e.start_offset;
                    *end_out = e.end_offset;
                    found = 1;
                    break;
                }
            }
            /* implicit / intermediate header components */
            lsp_key_comp comps[64];
            size_t nc = 0;
            if (ks < ke && key_split(text + ks, ke - ks, comps, 64, &nc)) {
                for (size_t k = 0; k + 1 < nc; k++) {
                    size_t plen = comps[k].end - comps[0].start;
                    const teptris_node* pn = NULL;
                    if (teptris_document_lookup(doc, text + ks + comps[0].start, plen, &pn) ==
                            TEPTRIS_OK &&
                        pn == target) {
                        *start_out = e.start_offset;
                        *end_out = e.end_offset;
                        found = 1;
                        break;
                    }
                }
            }
        } else if (e.kind == TEPTRIS_SPAN_KEYVALUE && ks < ke) {
            lsp_key_comp comps[64];
            size_t nc = 0;
            if (!key_split(text + ks, ke - ks, comps, 64, &nc)) {
                continue;
            }
            for (size_t k = 0; k < nc; k++) {
                const teptris_node* pn = resolve_dom_path(section, text + ks, comps[k].end);
                if (pn != NULL && pn == target) {
                    *start_out = e.start_offset;
                    *end_out = e.end_offset;
                    found = 1;
                    break;
                }
            }
        }
    }
    aot_map_free(&map);
    teptris_sourcemap_free(m);
    return found;
}

/* ------------------------------------------------------------ schema -- */

typedef struct lsp_schema_directive {
    int found;
    char* value;
    size_t line_start;
    size_t line_end;
} lsp_schema_directive;

static lsp_schema_directive find_schema_directive(const lsp_doc* doc) {
    lsp_schema_directive d;
    memset(&d, 0, sizeof d);
    size_t pos = 0;
    while (pos < doc->len) {
        size_t line_start = pos;
        size_t line_end = pos;
        while (line_end < doc->len && doc->text[line_end] != '\n') {
            line_end++;
        }
        size_t next = line_end < doc->len ? line_end + 1 : doc->len;
        size_t i = line_start;
        while (i < line_end && (doc->text[i] == ' ' || doc->text[i] == '\t')) {
            i++;
        }
        if (i == line_end) {
            /* blank line: keep scanning the leading comment block */
            pos = next;
            continue;
        }
        if (doc->text[i] != '#') {
            break; /* the leading comment block ends at the first statement */
        }
        i++;
        if (line_end - i >= 7 && memcmp(doc->text + i, ":schema", 7) == 0 &&
            (i + 7 == line_end || doc->text[i + 7] == ' ' || doc->text[i + 7] == '\t')) {
            size_t vs = i + 7;
            while (vs < line_end && (doc->text[vs] == ' ' || doc->text[vs] == '\t')) {
                vs++;
            }
            size_t ve = line_end;
            while (ve > vs && (doc->text[ve - 1] == ' ' || doc->text[ve - 1] == '\t' ||
                               doc->text[ve - 1] == '\r')) {
                ve--;
            }
            if (ve > vs) {
                size_t vlen = ve - vs;
                if (vlen >= 2 && doc->text[vs] == '"' && doc->text[ve - 1] == '"') {
                    vs++;
                    vlen -= 2;
                }
                d.value = dup_bytes(doc->text + vs, vlen);
                if (d.value != NULL) {
                    d.found = 1;
                    d.line_start = line_start;
                    d.line_end = line_end;
                }
            }
            break;
        }
        pos = next;
    }
    return d;
}

static char* percent_decode(const char* s, size_t n) {
    char* out = malloc(n + 1);
    if (out == NULL) {
        return NULL;
    }
    size_t o = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '%' && i + 2 < n) {
            int h1 = hex_digit(s[i + 1]);
            int h2 = hex_digit(s[i + 2]);
            if (h1 >= 0 && h2 >= 0) {
                out[o++] = (char)((h1 << 4) | h2);
                i += 2;
                continue;
            }
        }
        out[o++] = s[i];
    }
    out[o] = '\0';
    return out;
}

static int has_scheme_not_drive(const char* s, size_t n) {
    if (n == 0) {
        return 0;
    }
    if (!((s[0] >= 'A' && s[0] <= 'Z') || (s[0] >= 'a' && s[0] <= 'z'))) {
        return 0;
    }
    size_t i = 1;
    while (i < n && ((s[i] >= 'A' && s[i] <= 'Z') || (s[i] >= 'a' && s[i] <= 'z') ||
                     (s[i] >= '0' && s[i] <= '9') || s[i] == '+' || s[i] == '-' || s[i] == '.')) {
        i++;
    }
    if (i >= n || s[i] != ':') {
        return 0;
    }
    if (i == 1) {
        return 0; /* a Windows drive letter, not a scheme */
    }
    return 1;
}

/* Convert a client URI (file:// or a plain path) into a local path.
 * Returns NULL for non-file schemes (untitled:, http:, ...). */
static char* uri_to_path(const char* uri, size_t len) {
    if (len >= 7 && memcmp(uri, "file://", 7) == 0) {
        const char* p = uri + 7;
        size_t n = len - 7;
        char* decoded = percent_decode(p, n);
        if (decoded == NULL) {
            return NULL;
        }
#ifdef _WIN32
        if (decoded[0] == '/' && decoded[1] != '\0' && decoded[2] == ':') {
            memmove(decoded, decoded + 1, strlen(decoded));
        }
#endif
        return decoded;
    }
    if (has_scheme_not_drive(uri, len)) {
        return NULL;
    }
    return dup_bytes(uri, len);
}

static int path_is_absolute(const char* p, size_t n) {
    if (n == 0) {
        return 0;
    }
    if (p[0] == '/') {
        return 1;
    }
#ifdef _WIN32
    if (p[0] == '\\') {
        return 1;
    }
    if (n >= 2 && ((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z')) && p[1] == ':') {
        return 1;
    }
#endif
    return 0;
}

typedef enum schema_res_kind {
    SCHEMA_RES_NONE = 0,
    SCHEMA_RES_PATH,
    SCHEMA_RES_REMOTE,
    SCHEMA_RES_ERROR
} schema_res_kind;

static schema_res_kind resolve_directive_schema(const lsp_doc* doc, const lsp_schema_directive* d,
                                                char** path_out, char** err_out) {
    *path_out = NULL;
    *err_out = NULL;
    const char* v = d->value;
    size_t vlen = strlen(v);
    if ((vlen >= 7 && memcmp(v, "http://", 7) == 0) ||
        (vlen >= 8 && memcmp(v, "https://", 8) == 0)) {
        *err_out = dup_bytes(v, vlen);
        return *err_out != NULL ? SCHEMA_RES_REMOTE : SCHEMA_RES_ERROR;
    }
    if (vlen >= 7 && memcmp(v, "file://", 7) == 0) {
        char* p = uri_to_path(v, vlen);
        if (p == NULL) {
            *err_out = fmt_alloc2("cannot resolve schema path ", v, "", "");
            return SCHEMA_RES_ERROR;
        }
        *path_out = p;
        return SCHEMA_RES_PATH;
    }
    if (path_is_absolute(v, vlen)) {
        *path_out = dup_bytes(v, vlen);
        return *path_out != NULL ? SCHEMA_RES_PATH : SCHEMA_RES_ERROR;
    }
    /* relative to the document's directory */
    char* doc_path = uri_to_path(doc->uri, doc->uri_len);
    if (doc_path == NULL) {
        *err_out = fmt_alloc2("cannot resolve relative schema path ", v, "", "");
        return SCHEMA_RES_ERROR;
    }
    size_t dlen = strlen(doc_path);
    size_t cut = 0;
    for (size_t i = dlen; i > 0; i--) {
        if (doc_path[i - 1] == '/' || doc_path[i - 1] == '\\') {
            cut = i;
            break;
        }
    }
    size_t total = cut + vlen + 1;
    char* joined = malloc(total + 1);
    if (joined == NULL) {
        free(doc_path);
        return SCHEMA_RES_ERROR;
    }
    if (cut > 0) {
        memcpy(joined, doc_path, cut);
    }
    memcpy(joined + cut, v, vlen);
    joined[cut + vlen] = '\0';
    free(doc_path);
    *path_out = joined;
    return SCHEMA_RES_PATH;
}

/* Compile (or reuse) a schema by path; the cache re-reads the file and
 * recompiles only when its bytes changed. Returns NULL with *err_out
 * set (malloc'd) on a read or compile failure. */
static teptris_schema* schema_get(lsp_server* s, const char* path, char** err_out) {
    *err_out = NULL;
    size_t tlen = 0;
    char* tbuf = read_file_all(path, &tlen);
    if (tbuf == NULL) {
        *err_out = fmt_alloc2("cannot read schema ", path, "", "");
        return NULL;
    }
    lsp_schema_entry* e = NULL;
    for (size_t i = 0; i < s->nschemas; i++) {
        if (strcmp(s->schemas[i].path, path) == 0) {
            e = &s->schemas[i];
            break;
        }
    }
    if (e != NULL && e->text_len == tlen && (tlen == 0 || memcmp(e->text, tbuf, tlen) == 0)) {
        free(tbuf);
        if (e->schema != NULL) {
            return e->schema;
        }
        *err_out = dup_bytes(e->error != NULL ? e->error : "invalid schema",
                             e->error != NULL ? strlen(e->error) : 14);
        return NULL;
    }
    if (e == NULL) {
        if (s->nschemas == s->schemas_cap) {
            size_t cap = s->schemas_cap == 0 ? 4 : s->schemas_cap * 2;
            lsp_schema_entry* ns = realloc(s->schemas, cap * sizeof *ns);
            if (ns == NULL) {
                free(tbuf);
                *err_out = fmt_alloc2("out of memory", "", "", "");
                return NULL;
            }
            s->schemas = ns;
            s->schemas_cap = cap;
        }
        e = &s->schemas[s->nschemas];
        memset(e, 0, sizeof *e);
        e->path = dup_bytes(path, strlen(path));
        if (e->path == NULL) {
            free(tbuf);
            *err_out = fmt_alloc2("out of memory", "", "", "");
            return NULL;
        }
        s->nschemas++;
    }
    free(e->text);
    e->text = tbuf;
    e->text_len = tlen;
    free(e->error);
    e->error = NULL;
    if (e->schema != NULL) {
        teptris_schema_free(e->schema);
        e->schema = NULL;
    }
    char base_dir[1024];
    size_t plen = strlen(path);
    size_t cut = 0;
    for (size_t i = plen; i > 0; i--) {
        if (path[i - 1] == '/' || path[i - 1] == '\\') {
            cut = i;
            break;
        }
    }
    if (cut >= sizeof base_dir) {
        cut = sizeof base_dir - 1;
    }
    if (cut > 0) {
        memcpy(base_dir, path, cut);
    }
    base_dir[cut] = '\0';
    char* diag = NULL;
    size_t dlen = 0;
    teptris_status st =
        teptris_schema_compile_ex(tbuf, tlen, base_dir, strlen(base_dir), &e->schema, &diag, &dlen);
    if (st != TEPTRIS_OK || e->schema == NULL) {
        e->schema = NULL;
        if (diag != NULL && dlen > 0) {
            e->error = dup_bytes(diag, dlen);
        } else {
            e->error = dup_bytes("invalid schema", 14);
        }
        teptris_diag_free(diag);
        *err_out = dup_bytes(e->error != NULL ? e->error : "invalid schema",
                             e->error != NULL ? strlen(e->error) : 14);
        return NULL;
    }
    teptris_diag_free(diag);
    return e->schema;
}

/* ------------------------------------------------------- diagnostics -- */

static void emit_diag(lsp_buf* diags, int* first, const char* text, size_t text_len, size_t start,
                      size_t end, int severity, const char* code, const char* message) {
    if (start > text_len) {
        start = text_len;
    }
    if (end > text_len) {
        end = text_len;
    }
    if (end < start) {
        end = start;
    }
    if (!*first) {
        lsp_buf_putc(diags, ',');
    }
    *first = 0;
    lsp_buf_puts(diags, "{\"range\":");
    put_range(diags, text, text_len, start, end);
    lsp_buf_puts(diags, ",\"severity\":");
    lsp_buf_put_uint(diags, (unsigned long long)severity);
    lsp_buf_puts(diags, ",\"source\":\"teptris\",\"code\":");
    lsp_buf_put_json_cstr(diags, code);
    lsp_buf_puts(diags, ",\"message\":");
    lsp_buf_put_json_cstr(diags, message != NULL ? message : "");
    lsp_buf_putc(diags, '}');
}

static void add_schema_diagnostics(lsp_server* s, const lsp_doc* doc,
                                   const teptris_document* parsed, lsp_buf* diags, int* first) {
    const char* schema_path = s->cli_schema_path;
    char* resolved = NULL;
    size_t warn_start = 0, warn_end = 0;
    if (schema_path == NULL) {
        lsp_schema_directive d = find_schema_directive(doc);
        if (!d.found) {
            return;
        }
        char* err = NULL;
        schema_res_kind rk = resolve_directive_schema(doc, &d, &resolved, &err);
        warn_start = d.line_start;
        warn_end = d.line_end;
        free(d.value);
        if (rk == SCHEMA_RES_REMOTE) {
            lsp_buf msg;
            lsp_buf_init(&msg);
            lsp_buf_puts(&msg, "remote schema not fetched (teptris never uses the "
                               "network): ");
            lsp_buf_puts(&msg, err != NULL ? err : "");
            emit_diag(diags, first, doc->text, doc->len, warn_start, warn_end, 2, "schema",
                      msg.data != NULL ? msg.data : "remote schema");
            lsp_buf_free(&msg);
            free(err);
            return;
        }
        if (rk == SCHEMA_RES_ERROR) {
            emit_diag(diags, first, doc->text, doc->len, warn_start, warn_end, 2, "schema",
                      err != NULL ? err : "schema path error");
            free(err);
            return;
        }
        free(err);
        schema_path = resolved;
    }
    char* err = NULL;
    teptris_schema* sch = schema_get(s, schema_path, &err);
    if (sch == NULL) {
        emit_diag(diags, first, doc->text, doc->len, warn_start, warn_end, 2, "schema",
                  err != NULL ? err : "schema compile failed");
        free(err);
        free(resolved);
        return;
    }
    char* errs = NULL;
    size_t elen = 0;
    teptris_status vst = teptris_schema_validate_doc(sch, parsed, &errs, &elen);
    if (vst != TEPTRIS_OK) {
        lsp_buf msg;
        lsp_buf_init(&msg);
        lsp_buf_puts(&msg, "schema validation failed (status ");
        lsp_buf_put_uint(&msg, (unsigned long long)vst);
        lsp_buf_putc(&msg, ')');
        emit_diag(diags, first, doc->text, doc->len, warn_start, warn_end, 2, "schema",
                  msg.data != NULL ? msg.data : "schema validation failed");
        lsp_buf_free(&msg);
    } else if (elen > 2) {
        lsp_json* arr = lsp_json_parse(errs, elen);
        size_t na = lsp_json_arr_len(arr);
        for (size_t i = 0; i < na; i++) {
            const lsp_json* item = lsp_json_arr_at(arr, i);
            const char* path = "";
            size_t plen = 0;
            const char* message = "";
            size_t mlen = 0;
            lsp_json_string(lsp_json_obj_get(item, "path"), &path, &plen);
            lsp_json_string(lsp_json_obj_get(item, "message"), &message, &mlen);
            size_t st = 0, en = 0;
            int have_span = 0;
            const teptris_node* node = NULL;
            if (teptris_document_lookup(parsed, path, plen, &node) == TEPTRIS_OK && node != NULL &&
                teptris_document_node_span(parsed, node, &st, &en) == TEPTRIS_OK) {
                have_span = 1;
            }
            lsp_buf msg;
            lsp_buf_init(&msg);
            if (plen > 0) {
                lsp_buf_append(&msg, path, plen);
                lsp_buf_puts(&msg, ": ");
            }
            lsp_buf_append(&msg, message, mlen);
            emit_diag(diags, first, doc->text, doc->len, have_span ? st : 0, have_span ? en : 0, 1,
                      "schema", msg.data != NULL ? msg.data : "");
            lsp_buf_free(&msg);
        }
        lsp_json_free(arr);
    }
    free(errs);
    free(resolved);
}

static void send_publish_diagnostics(lsp_server* s, const lsp_doc* doc, const lsp_buf* diags) {
    lsp_buf m;
    lsp_buf_init(&m);
    lsp_buf_puts(&m, "{\"jsonrpc\":\"2.0\",\"method\":"
                     "\"textDocument/publishDiagnostics\",\"params\":{\"uri\":");
    lsp_buf_put_json_string(&m, doc->uri, doc->uri_len);
    if (doc->has_version) {
        lsp_buf_puts(&m, ",\"version\":");
        if (doc->version < 0) {
            lsp_buf_putc(&m, '-');
            lsp_buf_put_uint(&m, (unsigned long long)(-doc->version));
        } else {
            lsp_buf_put_uint(&m, (unsigned long long)doc->version);
        }
    }
    lsp_buf_puts(&m, ",\"diagnostics\":");
    lsp_buf_append(&m, diags->data != NULL ? diags->data : "[]", diags->len);
    lsp_buf_puts(&m, "}}");
    if (!m.oom) {
        lsp_message_write(stdout, m.data, m.len);
    }
    lsp_buf_free(&m);
    (void)s;
}

static void publish_empty_diagnostics(const char* uri, size_t uri_len) {
    lsp_buf m;
    lsp_buf_init(&m);
    lsp_buf_puts(&m, "{\"jsonrpc\":\"2.0\",\"method\":"
                     "\"textDocument/publishDiagnostics\",\"params\":{\"uri\":");
    lsp_buf_put_json_string(&m, uri, uri_len);
    lsp_buf_puts(&m, ",\"diagnostics\":[]}}");
    if (!m.oom) {
        lsp_message_write(stdout, m.data, m.len);
    }
    lsp_buf_free(&m);
}

static void publish_diagnostics(lsp_server* s, lsp_doc* doc) {
    lsp_buf diags;
    lsp_buf_init(&diags);
    lsp_buf_putc(&diags, '[');
    int first = 1;
    teptris_options opts;
    memset(&opts, 0, sizeof opts);
    if (s->strict_10) {
        opts.flags |= TEPTRIS_OPT_STRICT_TOML_1_0;
    }
    teptris_diagnostics* pd = NULL;
    teptris_parse_diagnostics(doc->text, doc->len, s->strict_10 ? &opts : NULL, &pd);
    size_t count = pd != NULL ? teptris_diagnostics_count(pd) : 0;
    for (size_t i = 0; i < count; i++) {
        const teptris_error* e = teptris_diagnostics_at(pd, i);
        if (e == NULL) {
            continue;
        }
        emit_diag(&diags, &first, doc->text, doc->len, e->start_offset, e->end_offset, 1, "parse",
                  e->message != NULL ? e->message : "parse error");
    }
    teptris_diagnostics_free(pd);
    if (count == 0) {
        teptris_document* parsed = NULL;
        if (teptris_parse(doc->text, doc->len, s->strict_10 ? &opts : NULL, &parsed) ==
                TEPTRIS_OK &&
            parsed != NULL) {
            add_schema_diagnostics(s, doc, parsed, &diags, &first);
        }
        teptris_document_free(parsed);
    }
    lsp_buf_putc(&diags, ']');
    send_publish_diagnostics(s, doc, &diags);
    lsp_buf_free(&diags);
}

/* ------------------------------------------------------ document store -- */

static lsp_doc* doc_find(lsp_server* s, const char* uri, size_t uri_len) {
    for (size_t i = 0; i < s->ndocs; i++) {
        if (s->docs[i].uri_len == uri_len && memcmp(s->docs[i].uri, uri, uri_len) == 0) {
            return &s->docs[i];
        }
    }
    return NULL;
}

static lsp_doc* doc_put(lsp_server* s, const char* uri, size_t uri_len, const char* text,
                        size_t text_len, long long version, int has_version) {
    lsp_doc* d = doc_find(s, uri, uri_len);
    char* copy = dup_bytes(text, text_len);
    if (copy == NULL) {
        return NULL;
    }
    if (d == NULL) {
        if (s->ndocs == s->docs_cap) {
            size_t cap = s->docs_cap == 0 ? 4 : s->docs_cap * 2;
            lsp_doc* nd = realloc(s->docs, cap * sizeof *nd);
            if (nd == NULL) {
                free(copy);
                return NULL;
            }
            s->docs = nd;
            s->docs_cap = cap;
        }
        d = &s->docs[s->ndocs++];
        memset(d, 0, sizeof *d);
        d->uri = dup_bytes(uri, uri_len);
        if (d->uri == NULL) {
            s->ndocs--;
            free(copy);
            return NULL;
        }
        d->uri_len = uri_len;
    } else {
        free(d->text);
    }
    d->text = copy;
    d->len = text_len;
    d->version = version;
    d->has_version = has_version;
    return d;
}

static void doc_remove(lsp_server* s, const char* uri, size_t uri_len) {
    for (size_t i = 0; i < s->ndocs; i++) {
        if (s->docs[i].uri_len == uri_len && memcmp(s->docs[i].uri, uri, uri_len) == 0) {
            free(s->docs[i].uri);
            free(s->docs[i].text);
            if (i + 1 < s->ndocs) {
                memmove(&s->docs[i], &s->docs[i + 1], (s->ndocs - i - 1) * sizeof *s->docs);
            }
            s->ndocs--;
            return;
        }
    }
}

/* ----------------------------------------------------- JSON-RPC output -- */

static void send_response(lsp_server* s, const lsp_json* id, const char* result,
                          size_t result_len) {
    lsp_buf b;
    lsp_buf_init(&b);
    lsp_buf_puts(&b, "{\"jsonrpc\":\"2.0\",\"id\":");
    lsp_json_write(&b, id);
    lsp_buf_puts(&b, ",\"result\":");
    lsp_buf_append(&b, result, result_len);
    lsp_buf_putc(&b, '}');
    if (!b.oom) {
        lsp_message_write(stdout, b.data, b.len);
    }
    lsp_buf_free(&b);
    (void)s;
}

static void send_error(lsp_server* s, const lsp_json* id, int code, const char* message) {
    lsp_buf b;
    lsp_buf_init(&b);
    lsp_buf_puts(&b, "{\"jsonrpc\":\"2.0\",\"id\":");
    lsp_json_write(&b, id);
    lsp_buf_puts(&b, ",\"error\":{\"code\":");
    char tmp[32];
    snprintf(tmp, sizeof tmp, "%d", code);
    lsp_buf_puts(&b, tmp);
    lsp_buf_puts(&b, ",\"message\":");
    lsp_buf_put_json_cstr(&b, message);
    lsp_buf_puts(&b, "}}");
    if (!b.oom) {
        lsp_message_write(stdout, b.data, b.len);
    }
    lsp_buf_free(&b);
    (void)s;
}

/* ------------------------------------------------------ request params -- */

static int params_uri(const lsp_json* params, const char** uri, size_t* uri_len) {
    const lsp_json* td = lsp_json_obj_get(params, "textDocument");
    return lsp_json_string(lsp_json_obj_get(td, "uri"), uri, uri_len);
}

static int params_position(const lsp_json* params, size_t* line, size_t* character) {
    const lsp_json* pos = lsp_json_obj_get(params, "position");
    return json_uint(lsp_json_obj_get(pos, "line"), line) &&
           json_uint(lsp_json_obj_get(pos, "character"), character);
}

/* ----------------------------------------------------------- handlers -- */

static void send_initialize_result(lsp_buf* out) {
    lsp_buf_puts(out, "{\"capabilities\":{\"positionEncoding\":\"utf-16\","
                      "\"textDocumentSync\":{\"openClose\":true,\"change\":1},"
                      "\"documentFormattingProvider\":true,"
                      "\"renameProvider\":true,"
                      "\"definitionProvider\":true,"
                      "\"hoverProvider\":true},"
                      "\"serverInfo\":{\"name\":\"teptris\",\"version\":");
    lsp_buf_put_json_cstr(out, teptris_version_string());
    lsp_buf_puts(out, "}}");
}

static int handle_formatting(lsp_server* s, const lsp_json* params, lsp_buf* out) {
    const char* uri = NULL;
    size_t ulen = 0;
    if (!params_uri(params, &uri, &ulen)) {
        return 0;
    }
    lsp_doc* doc = doc_find(s, uri, ulen);
    if (doc == NULL) {
        lsp_buf_puts(out, "null");
        return 1;
    }
    teptris_options opts;
    memset(&opts, 0, sizeof opts);
    if (s->strict_10) {
        opts.flags |= TEPTRIS_OPT_STRICT_TOML_1_0;
    }
    teptris_document* d = NULL;
    if (teptris_parse(doc->text, doc->len, s->strict_10 ? &opts : NULL, &d) != TEPTRIS_OK ||
        d == NULL) {
        teptris_document_free(d);
        lsp_buf_puts(out, "null");
        return 1;
    }
    char* buf = NULL;
    size_t blen = 0;
    teptris_status st = teptris_document_emit(d, &buf, &blen);
    teptris_document_free(d);
    if (st != TEPTRIS_OK || buf == NULL) {
        free(buf);
        lsp_buf_puts(out, "null");
        return 1;
    }
    if (blen == doc->len && (blen == 0 || memcmp(buf, doc->text, blen) == 0)) {
        lsp_buf_puts(out, "[]");
        free(buf);
        return 1;
    }
    lsp_buf_puts(out, "[{\"range\":");
    put_range(out, doc->text, doc->len, 0, doc->len);
    lsp_buf_puts(out, ",\"newText\":");
    lsp_buf_put_json_string(out, buf, blen);
    lsp_buf_puts(out, "}]");
    free(buf);
    return 1;
}

static void diff_span(const char* a, size_t alen, const char* b, size_t blen, size_t* p_out,
                      size_t* a_end_out, size_t* b_end_out) {
    size_t p = 0;
    while (p < alen && p < blen && a[p] == b[p]) {
        p++;
    }
    while (p > 0 && ((p < alen && ((unsigned char)a[p] & 0xC0) == 0x80) ||
                     (p < blen && ((unsigned char)b[p] & 0xC0) == 0x80))) {
        p--;
    }
    size_t s = 0;
    while (s < alen - p && s < blen - p && a[alen - 1 - s] == b[blen - 1 - s]) {
        s++;
    }
    while (s > 0 && ((alen - s < alen && ((unsigned char)a[alen - s] & 0xC0) == 0x80) ||
                     (blen - s < blen && ((unsigned char)b[blen - s] & 0xC0) == 0x80))) {
        s--;
    }
    while (p + s > alen) {
        s--;
    }
    while (p + s > blen) {
        s--;
    }
    *p_out = p;
    *a_end_out = alen - s;
    *b_end_out = blen - s;
}

static int handle_rename(lsp_server* s, const lsp_json* params, lsp_buf* out) {
    const char* uri = NULL;
    size_t ulen = 0;
    if (!params_uri(params, &uri, &ulen)) {
        return 0;
    }
    size_t line = 0, character = 0;
    if (!params_position(params, &line, &character)) {
        return 0;
    }
    const char* new_name = NULL;
    size_t new_len = 0;
    if (!lsp_json_string(lsp_json_obj_get(params, "newName"), &new_name, &new_len)) {
        return 0;
    }
    lsp_doc* doc = doc_find(s, uri, ulen);
    if (doc == NULL) {
        lsp_buf_puts(out, "null");
        return 1;
    }
    size_t off = position_to_offset(doc->text, doc->len, line, character);
    teptris_options opts;
    memset(&opts, 0, sizeof opts);
    if (s->strict_10) {
        opts.flags |= TEPTRIS_OPT_STRICT_TOML_1_0;
    }
    teptris_document* d = NULL;
    if (teptris_parse(doc->text, doc->len, s->strict_10 ? &opts : NULL, &d) != TEPTRIS_OK ||
        d == NULL) {
        teptris_document_free(d);
        lsp_buf_puts(out, "null");
        return 1;
    }
    lsp_stmt_ctx ctx;
    if (!scan_statement(d, doc->text, doc->len, off, &ctx) || !ctx.found || ctx.is_header ||
        !(ctx.key_end > ctx.key_start) || ctx.key_end > doc->len) {
        teptris_document_free(d);
        lsp_buf_puts(out, "null");
        return 1;
    }
    lsp_key_comp comps[64];
    size_t nc = 0;
    if (!key_split(doc->text + ctx.key_start, ctx.key_end - ctx.key_start, comps, 64, &nc)) {
        teptris_document_free(d);
        lsp_buf_puts(out, "null");
        return 1;
    }
    size_t sel;
    if (ctx.in_key) {
        sel = comp_at(comps, nc, off - ctx.key_start);
    } else {
        sel = nc - 1;
    }
    /* teptris_node_table_rename_key renames one key in its table; the
     * last component of a (possibly dotted) key path is that key. */
    if (sel != nc - 1) {
        teptris_document_free(d);
        lsp_buf_puts(out, "null");
        return 1;
    }
    const teptris_node* table = ctx.section_node;
    if (nc > 1) {
        table = resolve_dom_path(ctx.section_node, doc->text + ctx.key_start, comps[nc - 2].end);
    }
    if (table == NULL || teptris_node_kind(table) != TEPTRIS_TABLE) {
        teptris_document_free(d);
        lsp_buf_puts(out, "null");
        return 1;
    }
    lsp_buf dec;
    lsp_buf_init(&dec);
    if (!decode_component(doc->text + ctx.key_start + comps[nc - 1].start,
                          comps[nc - 1].end - comps[nc - 1].start, &dec)) {
        lsp_buf_free(&dec);
        teptris_document_free(d);
        lsp_buf_puts(out, "null");
        return 1;
    }
    teptris_status rst = teptris_node_table_rename_key(d, table, dec.data != NULL ? dec.data : "",
                                                       dec.len, new_name, new_len);
    lsp_buf_free(&dec);
    if (rst != TEPTRIS_OK) {
        teptris_document_free(d);
        lsp_buf_puts(out, "null");
        return 1;
    }
    char* new_text = NULL;
    size_t new_len_out = 0;
    if (teptris_document_emit_preserving(d, &new_text, &new_len_out) != TEPTRIS_OK ||
        new_text == NULL) {
        free(new_text);
        teptris_document_free(d);
        lsp_buf_puts(out, "null");
        return 1;
    }
    teptris_document_free(d);
    if (new_len_out == doc->len && (doc->len == 0 || memcmp(new_text, doc->text, doc->len) == 0)) {
        free(new_text);
        lsp_buf_puts(out, "null");
        return 1;
    }
    size_t p = 0, a_end = 0, b_end = 0;
    diff_span(doc->text, doc->len, new_text, new_len_out, &p, &a_end, &b_end);
    lsp_buf_puts(out, "{\"changes\":{");
    lsp_buf_put_json_string(out, doc->uri, doc->uri_len);
    lsp_buf_puts(out, ":[{\"range\":");
    put_range(out, doc->text, doc->len, p, a_end);
    lsp_buf_puts(out, ",\"newText\":");
    lsp_buf_put_json_string(out, new_text + p, b_end - p);
    lsp_buf_puts(out, "}]}}");
    free(new_text);
    return 1;
}

static const char* node_kind_name(teptris_kind k) {
    switch (k) {
    case TEPTRIS_STRING:
        return "string";
    case TEPTRIS_INTEGER:
        return "integer";
    case TEPTRIS_FLOAT:
        return "float";
    case TEPTRIS_BOOLEAN:
        return "boolean";
    case TEPTRIS_DATETIME_OFFSET:
        return "datetime";
    case TEPTRIS_DATETIME_LOCAL:
        return "datetime-local";
    case TEPTRIS_DATE_LOCAL:
        return "date-local";
    case TEPTRIS_TIME_LOCAL:
        return "time-local";
    case TEPTRIS_ARRAY:
        return "array";
    case TEPTRIS_TABLE:
        return "table";
    }
    return "unknown";
}

static int handle_definition(lsp_server* s, const lsp_json* params, lsp_buf* out) {
    const char* uri = NULL;
    size_t ulen = 0;
    if (!params_uri(params, &uri, &ulen)) {
        return 0;
    }
    size_t line = 0, character = 0;
    if (!params_position(params, &line, &character)) {
        return 0;
    }
    lsp_doc* doc = doc_find(s, uri, ulen);
    if (doc == NULL) {
        lsp_buf_puts(out, "null");
        return 1;
    }
    size_t off = position_to_offset(doc->text, doc->len, line, character);
    teptris_options opts;
    memset(&opts, 0, sizeof opts);
    if (s->strict_10) {
        opts.flags |= TEPTRIS_OPT_STRICT_TOML_1_0;
    }
    teptris_document* d = NULL;
    if (teptris_parse(doc->text, doc->len, s->strict_10 ? &opts : NULL, &d) != TEPTRIS_OK ||
        d == NULL) {
        teptris_document_free(d);
        lsp_buf_puts(out, "null");
        return 1;
    }
    lsp_target t;
    if (!resolve_target(d, doc->text, doc->len, off, &t)) {
        teptris_document_free(d);
        lsp_buf_puts(out, "null");
        return 1;
    }
    size_t def_s = 0, def_e = 0;
    int have_def = 0;
    size_t ns = 0, ne = 0;
    if (teptris_document_node_span(d, t.node, &ns, &ne) == TEPTRIS_OK) {
        def_s = ns;
        def_e = ne;
        have_def = 1;
        teptris_sourcemap* m = teptris_document_sourcemap(d);
        if (m != NULL) {
            size_t count = teptris_sourcemap_count(m);
            for (size_t i = 0; i < count; i++) {
                teptris_span_entry e;
                if (teptris_sourcemap_get(m, i, &e) != TEPTRIS_OK) {
                    continue;
                }
                if (e.kind == TEPTRIS_SPAN_COMMENT) {
                    continue;
                }
                if (e.start_offset <= ns && ne <= e.end_offset) {
                    def_s = e.start_offset;
                    def_e = e.end_offset;
                    break;
                }
            }
            teptris_sourcemap_free(m);
        }
    } else {
        have_def = find_definition_stmt(d, doc->text, doc->len, t.node, &def_s, &def_e);
    }
    lsp_buf_free(&t.path);
    teptris_document_free(d);
    if (!have_def) {
        lsp_buf_puts(out, "null");
        return 1;
    }
    lsp_buf_puts(out, "{\"uri\":");
    lsp_buf_put_json_string(out, uri, ulen);
    lsp_buf_puts(out, ",\"range\":");
    put_range(out, doc->text, doc->len, def_s, def_e);
    lsp_buf_putc(out, '}');
    return 1;
}

static int handle_hover(lsp_server* s, const lsp_json* params, lsp_buf* out) {
    const char* uri = NULL;
    size_t ulen = 0;
    if (!params_uri(params, &uri, &ulen)) {
        return 0;
    }
    size_t line = 0, character = 0;
    if (!params_position(params, &line, &character)) {
        return 0;
    }
    lsp_doc* doc = doc_find(s, uri, ulen);
    if (doc == NULL) {
        lsp_buf_puts(out, "null");
        return 1;
    }
    size_t off = position_to_offset(doc->text, doc->len, line, character);
    teptris_options opts;
    memset(&opts, 0, sizeof opts);
    if (s->strict_10) {
        opts.flags |= TEPTRIS_OPT_STRICT_TOML_1_0;
    }
    teptris_document* d = NULL;
    if (teptris_parse(doc->text, doc->len, s->strict_10 ? &opts : NULL, &d) != TEPTRIS_OK ||
        d == NULL) {
        teptris_document_free(d);
        lsp_buf_puts(out, "null");
        return 1;
    }
    lsp_target t;
    if (!resolve_target(d, doc->text, doc->len, off, &t)) {
        teptris_document_free(d);
        lsp_buf_puts(out, "null");
        return 1;
    }
    teptris_kind kind = teptris_node_kind(t.node);
    lsp_buf md;
    lsp_buf_init(&md);
    lsp_buf_putc(&md, '`');
    lsp_buf_append(&md, t.path.data != NULL ? t.path.data : "", t.path.len);
    lsp_buf_puts(&md, "` \xe2\x80\x94 `");
    lsp_buf_puts(&md, node_kind_name(kind));
    lsp_buf_putc(&md, '`');
    if (kind == TEPTRIS_TABLE) {
        lsp_buf_puts(&md, " (");
        lsp_buf_put_uint(&md, (unsigned long long)teptris_node_table_length(t.node));
        lsp_buf_puts(&md, " keys)");
    } else if (kind == TEPTRIS_ARRAY) {
        lsp_buf_puts(&md, " (");
        lsp_buf_put_uint(&md, (unsigned long long)teptris_node_array_length(t.node));
        lsp_buf_puts(&md, " elements)");
    } else {
        char* jbuf = NULL;
        size_t jlen = 0;
        if (teptris_cli_emit_node_json_natural(t.node, &jbuf, &jlen) == TEPTRIS_OK &&
            jbuf != NULL) {
            lsp_buf_puts(&md, "\n\n```json\n");
            lsp_buf_append(&md, jbuf, jlen);
            lsp_buf_puts(&md, "\n```");
            free(jbuf);
        }
    }
    lsp_buf_puts(out, "{\"contents\":{\"kind\":\"markdown\",\"value\":");
    lsp_buf_put_json_string(out, md.data != NULL ? md.data : "", md.len);
    lsp_buf_puts(out, "},\"range\":");
    put_range(out, doc->text, doc->len, t.range_start, t.range_end);
    lsp_buf_putc(out, '}');
    lsp_buf_free(&md);
    lsp_buf_free(&t.path);
    teptris_document_free(d);
    return 1;
}

/* ------------------------------------------------------ notifications -- */

static void handle_did_open(lsp_server* s, const lsp_json* params) {
    const lsp_json* td = lsp_json_obj_get(params, "textDocument");
    const char* uri = NULL;
    size_t ulen = 0;
    if (!lsp_json_string(lsp_json_obj_get(td, "uri"), &uri, &ulen)) {
        return;
    }
    const char* text = "";
    size_t tlen = 0;
    if (!lsp_json_string(lsp_json_obj_get(td, "text"), &text, &tlen)) {
        text = "";
        tlen = 0;
    }
    long long ver = 0;
    int has_ver = 0;
    const lsp_json* vn = lsp_json_obj_get(td, "version");
    if (vn != NULL && json_ll(vn, &ver)) {
        has_ver = 1;
    }
    lsp_doc* d = doc_put(s, uri, ulen, text, tlen, ver, has_ver);
    if (d != NULL) {
        publish_diagnostics(s, d);
    }
}

static void handle_did_change(lsp_server* s, const lsp_json* params) {
    const lsp_json* td = lsp_json_obj_get(params, "textDocument");
    const char* uri = NULL;
    size_t ulen = 0;
    if (!lsp_json_string(lsp_json_obj_get(td, "uri"), &uri, &ulen)) {
        return;
    }
    lsp_doc* d = doc_find(s, uri, ulen);
    if (d == NULL) {
        return;
    }
    const lsp_json* changes = lsp_json_obj_get(params, "contentChanges");
    size_t n = lsp_json_arr_len(changes);
    for (size_t i = 0; i < n; i++) {
        const lsp_json* c = lsp_json_arr_at(changes, i);
        const char* text = NULL;
        size_t tlen = 0;
        if (!lsp_json_string(lsp_json_obj_get(c, "text"), &text, &tlen)) {
            continue;
        }
        char* copy = dup_bytes(text, tlen);
        if (copy == NULL) {
            continue;
        }
        free(d->text);
        d->text = copy;
        d->len = tlen;
    }
    long long ver = 0;
    const lsp_json* vn = lsp_json_obj_get(td, "version");
    if (vn != NULL && json_ll(vn, &ver)) {
        d->version = ver;
        d->has_version = 1;
    }
    publish_diagnostics(s, d);
}

static void handle_did_close(lsp_server* s, const lsp_json* params) {
    const char* uri = NULL;
    size_t ulen = 0;
    if (!params_uri(params, &uri, &ulen)) {
        return;
    }
    doc_remove(s, uri, ulen);
    publish_empty_diagnostics(uri, ulen);
}

/* -------------------------------------------------------- message loop -- */

static void handle_message(lsp_server* s, const lsp_json* msg) {
    if (lsp_json_kind_of(msg) != LSP_JSON_OBJECT) {
        send_error(s, NULL, -32600, "Invalid Request");
        return;
    }
    const lsp_json* id = lsp_json_obj_get(msg, "id");
    int has_id = id != NULL;
    const char* method = NULL;
    size_t mlen = 0;
    if (!lsp_json_string(lsp_json_obj_get(msg, "method"), &method, &mlen)) {
        if (has_id) {
            send_error(s, id, -32600, "Invalid Request: missing method");
        }
        return;
    }
    if (method_eq(method, mlen, "exit")) {
        s->should_exit = 1;
        s->exit_code = s->shutdown_received ? 0 : 1;
        return;
    }
    if (method_eq(method, mlen, "shutdown")) {
        if (has_id) {
            send_response(s, id, "null", 4);
        }
        s->shutdown_received = 1;
        return;
    }
    if (method_eq(method, mlen, "initialize")) {
        if (!has_id) {
            return;
        }
        lsp_buf r;
        lsp_buf_init(&r);
        send_initialize_result(&r);
        send_response(s, id, r.data != NULL ? r.data : "null", r.len);
        lsp_buf_free(&r);
        s->initialized = 1;
        return;
    }
    if (!s->initialized) {
        if (has_id) {
            send_error(s, id, -32002, "Server not initialized");
        }
        return;
    }
    if (s->shutdown_received) {
        if (has_id) {
            send_error(s, id, -32600, "Invalid Request: server is shutting down");
        }
        return;
    }
    const lsp_json* params = lsp_json_obj_get(msg, "params");
    if (method_eq(method, mlen, "initialized")) {
        return;
    }
    if (method_eq(method, mlen, "textDocument/didOpen")) {
        if (params != NULL) {
            handle_did_open(s, params);
        }
        return;
    }
    if (method_eq(method, mlen, "textDocument/didChange")) {
        if (params != NULL) {
            handle_did_change(s, params);
        }
        return;
    }
    if (method_eq(method, mlen, "textDocument/didClose")) {
        if (params != NULL) {
            handle_did_close(s, params);
        }
        return;
    }
    if (!has_id) {
        /* optional notifications (didSave, $/setTrace, $/cancelRequest,
         * workspace notifications) are ignored */
        return;
    }
    int known = 1;
    int ok = 0;
    lsp_buf r;
    lsp_buf_init(&r);
    if (method_eq(method, mlen, "textDocument/formatting")) {
        ok = params != NULL && handle_formatting(s, params, &r);
    } else if (method_eq(method, mlen, "textDocument/rename")) {
        ok = params != NULL && handle_rename(s, params, &r);
    } else if (method_eq(method, mlen, "textDocument/definition")) {
        ok = params != NULL && handle_definition(s, params, &r);
    } else if (method_eq(method, mlen, "textDocument/hover")) {
        ok = params != NULL && handle_hover(s, params, &r);
    } else {
        known = 0;
    }
    if (!known) {
        send_error(s, id, -32601, "Method not found");
    } else if (!ok) {
        send_error(s, id, -32602, "Invalid params");
    } else {
        send_response(s, id, r.data != NULL ? r.data : "null", r.len);
    }
    lsp_buf_free(&r);
}

static void server_cleanup(lsp_server* s) {
    for (size_t i = 0; i < s->ndocs; i++) {
        free(s->docs[i].uri);
        free(s->docs[i].text);
    }
    free(s->docs);
    for (size_t i = 0; i < s->nschemas; i++) {
        free(s->schemas[i].path);
        free(s->schemas[i].text);
        free(s->schemas[i].error);
        teptris_schema_free(s->schemas[i].schema);
    }
    free(s->schemas);
}

int teptris_lsp_main(int argc, char** argv) {
    lsp_server s;
    memset(&s, 0, sizeof s);
    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--schema") == 0 && i + 1 < argc) {
            s.cli_schema_path = argv[++i];
        } else if (strcmp(argv[i], "--strict-toml-1-0") == 0) {
            s.strict_10 = 1;
        } else {
            fprintf(stderr, "usage: %s lsp [--schema F] [--strict-toml-1-0]\n", argv[0]);
            return 2;
        }
    }
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    if (s.cli_schema_path != NULL) {
        char* err = NULL;
        teptris_schema* sch = schema_get(&s, s.cli_schema_path, &err);
        if (sch == NULL) {
            fprintf(stderr, "teptris lsp: bad schema %s: %s\n", s.cli_schema_path,
                    err != NULL ? err : "invalid schema");
            free(err);
            server_cleanup(&s);
            return 2;
        }
        free(err);
    }
    int rc = 0;
    for (;;) {
        char* body = NULL;
        size_t blen = 0;
        int r = lsp_message_read(stdin, &body, &blen);
        if (r == 0) {
            break;
        }
        if (r < 0) {
            fprintf(stderr, "teptris lsp: malformed JSON-RPC frame\n");
            rc = 1;
            break;
        }
        lsp_json* msg = lsp_json_parse(body, blen);
        free(body);
        if (msg == NULL) {
            send_error(&s, NULL, -32700, "Parse error");
            continue;
        }
        handle_message(&s, msg);
        lsp_json_free(msg);
        if (s.should_exit) {
            rc = s.exit_code;
            break;
        }
    }
    server_cleanup(&s);
    return rc;
}
