/* Shared emit layer: buffer + scalar/escape/key writers used by both
 * the DOM emitters (emitter.c) and the streaming writer (writer.c).
 * Static-in-header: each TU gets its own copy; these are small and
 * monomorphic. */
#ifndef TEPTRIS_EMIT_SHARED_H
#define TEPTRIS_EMIT_SHARED_H

#include <math.h>
#include <stdio.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "teptris/common/chartype.h"
#include "teptris/common/ryu/ryu_d2s.h"
#include "teptris/common/simd.h"
#include "teptris/dom/dom.h"

typedef struct {
    char *p;
    size_t len, cap;
    teptris_status st;
} ebuf;

static inline void eb_reserve(ebuf *b, size_t extra)
{
    if (b->st != TEPTRIS_OK) {
        return;
    }
    if (b->len + extra + 1 <= b->cap) {
        return;
    }
    size_t ncap = b->cap ? b->cap : 256;
    while (b->len + extra + 1 > ncap) {
        ncap *= 2;
    }
    char *np = realloc(b->p, ncap);
    if (np == NULL) {
        free(b->p);
        b->p = NULL;
        b->st = TEPTRIS_ERR_ALLOC;
        return;
    }
    b->p = np;
    b->cap = ncap;
}

static inline void eb_put(ebuf *b, const char *s, size_t n)
{
    if (b->st != TEPTRIS_OK) {
        return;
    }
    if (b->len + n + 1 <= b->cap) {
        memcpy(b->p + b->len, s, n);
        b->len += n;
        return;
    }
    eb_reserve(b, n);
    if (b->st != TEPTRIS_OK) {
        return;
    }
    memcpy(b->p + b->len, s, n);
    b->len += n;
}

static inline void eb_c(ebuf *b, char c)
{
    if (b->st == TEPTRIS_OK && b->len + 2 <= b->cap) {
        b->p[b->len++] = c;
        return;
    }
    eb_put(b, &c, 1);
}

/* ", " — the element/entry separator — as one direct 2-byte write;
 * the densest loops pay it per element */
static inline void eb_sep2(ebuf *b)
{
    if (b->st == TEPTRIS_OK && b->len + 3 <= b->cap) {
        b->p[b->len] = ',';
        b->p[b->len + 1] = ' ';
        b->len += 2;
        return;
    }
    eb_put(b, ", ", 2);
}

static inline void eb_str(ebuf *b, const char *s)
{
    eb_put(b, s, strlen(s));
}

/* ------------------------------------------------------------- scalars -- */

/* direct writer, shared by both emit views: snprintf costs a
 * format-parse + locale check per number */
static inline void emit_i64(ebuf *b, int64_t v)
{
    uint64_t mag;
    bool neg = v < 0;
    if (neg) {
        mag = (uint64_t)(-(v + 1)) + 1; /* INT64_MIN safe */
    } else {
        mag = (uint64_t)v;
    }
    static const char dig2[201] =
        "0001020304050607080910111213141516171819"
        "2021222324252627282930313233343536373839"
        "4041424344454647484950515253545556575859"
        "6061626364656667686970717273747576777879"
        "8081828384858687888990919293949596979899";
    char tmp[32];
    char *q = tmp + sizeof(tmp);
    while (mag >= 100) {
        unsigned int r = (unsigned int)(mag % 100);
        mag /= 100;
        q -= 2;
        q[0] = dig2[r * 2];
        q[1] = dig2[r * 2 + 1];
    }
    if (mag >= 10) {
        q -= 2;
        q[0] = dig2[(unsigned)mag * 2];
        q[1] = dig2[(unsigned)mag * 2 + 1];
    } else {
        *--q = (char)('0' + (char)mag);
    }
    if (neg) {
        *--q = '-';
    }
    eb_put(b, q, (size_t)(tmp + sizeof(tmp) - q));
}

static inline void emit_float(ebuf *b, double f)
{
    if (isnan(f)) {
        eb_str(b, "nan");
        return;
    }
    if (isinf(f)) {
        eb_str(b, f < 0 ? "-inf" : "inf");
        return;
    }
    /* ryu shortest round-trip digits ("D[.DD]E[X]"), re-rendered in TOML
     * notation: fixed-point when compact, scientific otherwise. */
    char tmp[32];
    int n = teptris_ryu_d2s_buffered_n(f, tmp);
    /* the _n ryu variant does NOT terminate: bound every later read */
    tmp[n] = '\0';

    size_t i = 0;
    bool neg = false;
    if (tmp[0] == '-') {
        neg = true;
        i = 1;
    }
    char digits[24];
    size_t nd = 0;
    for (; i < (size_t)n && tmp[i] != 'E'; i++) {
        if (tmp[i] != '.') {
            digits[nd++] = tmp[i];
        }
    }
    long sci_exp = (i < (size_t)n) ? strtol(tmp + i + 1, NULL, 10) : 0;
    long e10 = sci_exp - (long)nd + 1; /* value = digits * 10^e10 */

    char out[44];
    size_t o = 0;
    if (neg) {
        out[o++] = '-';
    }
    if (e10 >= 0 && e10 + (long)nd <= 16) {
        memcpy(out + o, digits, nd);
        o += nd;
        for (long k = 0; k < e10; k++) {
            out[o++] = '0';
        }
        out[o++] = '.';
        out[o++] = '0';
    } else if (e10 < 0 && -e10 <= (long)nd) {
        long ip = (long)nd + e10;
        if (ip > 0) {
            memcpy(out + o, digits, (size_t)ip);
            o += (size_t)ip;
            out[o++] = '.';
            memcpy(out + o, digits + ip, nd - (size_t)ip);
            o += nd - (size_t)ip;
        } else {
            out[o++] = '0';
            out[o++] = '.';
            memcpy(out + o, digits, nd);
            o += nd;
        }
    } else if (e10 < 0 && -e10 - (long)nd <= 6) {
        out[o++] = '0';
        out[o++] = '.';
        for (long k = 0; k < -e10 - (long)nd; k++) {
            out[o++] = '0';
        }
        memcpy(out + o, digits, nd);
        o += nd;
    } else {
        out[o++] = digits[0];
        if (nd > 1) {
            out[o++] = '.';
            memcpy(out + o, digits + 1, nd - 1);
            o += nd - 1;
        }
        o += (size_t)snprintf(out + o, sizeof(out) - o, "e%ld", sci_exp);
    }
    eb_put(b, out, o);
}

/* Ruby Float#inspect spelling (toml-rb's Float rule): the same shortest
 * round-trip digits, laid out the way Ruby's flo_to_s lays them out
 * (decpt = digits before the decimal point):
 *   decpt > 0, decpt < nd  -> digits with the point inside them
 *                             (1600979497362037.2)
 *   decpt > 0, decpt <= 15 -> trailing zeros + ".0" (100000000000000.0)
 *   -4 < decpt <= 0        -> 0.000digits (0.0001)
 *   otherwise              -> d.ddde±NN, signed exponent of >=2 digits
 *                             (1.0e+15, 1.5e-05)
 * Non-finite values are the TOML literals nan/inf/-inf. */
static inline void emit_float_ruby(ebuf *b, double f)
{
    if (isnan(f)) {
        eb_str(b, "nan");
        return;
    }
    if (isinf(f)) {
        eb_str(b, f < 0 ? "-inf" : "inf");
        return;
    }
    char tmp[32];
    int n = teptris_ryu_d2s_buffered_n(f, tmp);
    tmp[n] = '\0';

    size_t i = 0;
    bool neg = false;
    if (tmp[0] == '-') {
        neg = true;
        i = 1;
    }
    char digits[24];
    size_t nd = 0;
    for (; i < (size_t)n && tmp[i] != 'E'; i++) {
        if (tmp[i] != '.') {
            digits[nd++] = tmp[i];
        }
    }
    long sci_exp = (i < (size_t)n) ? strtol(tmp + i + 1, NULL, 10) : 0;
    /* ryu prints d.dddE±X, so value = 0.digits * 10^(X+1) */
    long decpt = sci_exp + 1;

    char out[44];
    size_t o = 0;
    if (neg) {
        out[o++] = '-';
    }
    if (decpt > 0 && (size_t)decpt < nd) {
        /* the point falls inside the shortest digits (e.g.
         * 1600979497362037.2); Ruby's first branch, any decpt */
        memcpy(out + o, digits, (size_t)decpt);
        o += (size_t)decpt;
        out[o++] = '.';
        memcpy(out + o, digits + decpt, nd - (size_t)decpt);
        o += nd - (size_t)decpt;
    } else if (decpt > 0 && decpt <= 15) {
        memcpy(out + o, digits, nd);
        o += nd;
        for (long k = (long)nd; k < decpt; k++) {
            out[o++] = '0';
        }
        out[o++] = '.';
        out[o++] = '0';
    } else if (decpt <= 0 && decpt > -4) {
        out[o++] = '0';
        out[o++] = '.';
        for (long k = decpt; k < 0; k++) {
            out[o++] = '0';
        }
        memcpy(out + o, digits, nd);
        o += nd;
    } else {
        out[o++] = digits[0];
        out[o++] = '.';
        if (nd > 1) {
            memcpy(out + o, digits + 1, nd - 1);
            o += nd - 1;
        } else {
            out[o++] = '0';
        }
        out[o++] = 'e';
        long e = sci_exp;
        if (e < 0) {
            out[o++] = '-';
            e = -e;
        } else {
            out[o++] = '+';
        }
        if (e >= 100) {
            out[o++] = (char)('0' + e / 100);
            e %= 100;
        }
        out[o++] = (char)('0' + e / 10);
        out[o++] = (char)('0' + e % 10);
    }
    eb_put(b, out, o);
}

static inline void emit_float_style(ebuf *b, double f,
                                    teptris_float_style style)
{
    if (style == TEPTRIS_FLOAT_STYLE_RUBY) {
        emit_float_ruby(b, f);
        return;
    }
    emit_float(b, f);
}

static inline size_t put_digits2(char *p, unsigned v)
{
    p[0] = (char)('0' + (v / 10));
    p[1] = (char)('0' + (v % 10));
    return 2;
}

static inline size_t put_digits4(char *p, unsigned v)
{
    put_digits2(p, v / 100);
    put_digits2(p + 2, v % 100);
    return 4;
}

static inline void emit_dt(ebuf *b, const teptris_datetime *dt, teptris_kind k)
{
    char tmp[64];
    size_t n = 0;
    if (k != TEPTRIS_TIME_LOCAL) {
        n += put_digits4(tmp + n, (unsigned)dt->year);
        tmp[n++] = '-';
        n += put_digits2(tmp + n, dt->month);
        tmp[n++] = '-';
        n += put_digits2(tmp + n, dt->day);
        if (k != TEPTRIS_DATE_LOCAL) {
            tmp[n++] = 'T';
        }
    }
    if (k != TEPTRIS_DATE_LOCAL) {
        n += put_digits2(tmp + n, dt->hour);
        tmp[n++] = ':';
        n += put_digits2(tmp + n, dt->minute);
        tmp[n++] = ':';
        n += put_digits2(tmp + n, dt->second);
    }
    if (dt->nanosecond != 0 && k != TEPTRIS_DATE_LOCAL) {
        tmp[n++] = '.';
        unsigned v = dt->nanosecond;
        for (int i = 8; i >= 0; i--) {
            tmp[n + (size_t)i] = (char)('0' + v % 10);
            v /= 10;
        }
        n += 9;
        while (n > 0 && tmp[n - 1] == '0') {
            n--; /* trim trailing fraction zeros, keep at least one digit */
        }
    }
    if (k == TEPTRIS_DATETIME_OFFSET) {
        int32_t off = dt->offset_seconds;
        if (off == 0) {
            tmp[n++] = 'Z';
        } else {
            int32_t a = (off < 0) ? -off : off;
            tmp[n++] = (off < 0) ? '-' : '+';
            n += put_digits2(tmp + n, (unsigned)(a / 3600));
            tmp[n++] = ':';
            n += put_digits2(tmp + n, (unsigned)((a % 3600) / 60));
        }
    }
    eb_put(b, tmp, n);
}

/* One byte of basic-string content: short escapes for the TOML named
 * escapes and \uXXXX (uppercase hex) for the other control bytes —
 * the spelling Ruby toml-rb emits. Returns bytes written (2 or 6). */
static inline size_t put_basic_escape(char *dst, unsigned char c)
{
    switch (c) {
    case '"':
        dst[0] = '\\';
        dst[1] = '"';
        return 2;
    case '\\':
        dst[0] = '\\';
        dst[1] = '\\';
        return 2;
    case '\b':
        dst[0] = '\\';
        dst[1] = 'b';
        return 2;
    case '\t':
        dst[0] = '\\';
        dst[1] = 't';
        return 2;
    case '\n':
        dst[0] = '\\';
        dst[1] = 'n';
        return 2;
    case '\f':
        dst[0] = '\\';
        dst[1] = 'f';
        return 2;
    case '\r':
        dst[0] = '\\';
        dst[1] = 'r';
        return 2;
    default: {
        static const char hex[] = "0123456789ABCDEF";
        dst[0] = '\\';
        dst[1] = 'u';
        dst[2] = '0';
        dst[3] = '0';
        dst[4] = hex[(c >> 4) & 0xF];
        dst[5] = hex[c & 0xF];
        return 6;
    }
    }
}

static inline void emit_basic_bytes(ebuf *b, const char *s, size_t n)
{
    eb_c(b, '"');
    size_t i = 0;
    while (i < n) {
        /* span-scan to the next byte needing escape; the clean run
         * goes out as one eb_put instead of per-byte eb_c */
        size_t start = i;
        while (i < n) {
            unsigned char c = (unsigned char)s[i];
            if (c == '"' || c == '\\' || c < 0x20 || c == 0x7F) {
                break;
            }
            i++;
        }
        eb_put(b, s + start, i - start);
        if (i == n) {
            break;
        }
        unsigned char c = (unsigned char)s[i++];
        char esc[8];
        size_t en = put_basic_escape(esc, c);
        eb_put(b, esc, en);
    }
    eb_c(b, '"');
}

static inline void emit_string_value(ebuf *b, teptris_view s,
                                     teptris_string_style style)
{
    if (style == TEPTRIS_STRING_STYLE_BASIC) {
        emit_basic_bytes(b, s.ptr, s.len);
        return;
    }
    if (s.len >= 16) {
        /* long strings: one vector stop-scan (the parser's shared
         * kernel), then the body is a straight memcpy */
        if (tep_simd_str_stop(s.ptr, s.len, '\'', 0) == s.len) {
            eb_reserve(b, s.len + 2);
            if (b->st != TEPTRIS_OK) {
                return;
            }
            char *w = b->p + b->len;
            w[0] = '\'';
            memcpy(w + 1, s.ptr, s.len);
            w[s.len + 1] = '\'';
            b->len += s.len + 2;
            return;
        }
        emit_basic_bytes(b, s.ptr, s.len);
        return;
    }
    /* short strings: optimistic literal in ONE pass — write the bytes
     * as they are scanned; the first byte that forbids a literal
     * aborts the scan and the basic-string path rewrites from the same
     * output offset (the optimistic bytes never advance b->len) */
    eb_reserve(b, s.len + 2);
    if (b->st != TEPTRIS_OK) {
        return;
    }
    char *w = b->p + b->len;
    w[0] = '\'';
    for (size_t i = 0; i < s.len; i++) {
        unsigned char c = (unsigned char)s.ptr[i];
        if (c == '\'' || (c < 0x20 && c != '\t') || c == 0x7F) {
            emit_basic_bytes(b, s.ptr, s.len);
            return;
        }
        w[i + 1] = s.ptr[i];
    }
    w[s.len + 1] = '\'';
    b->len += s.len + 2;
}

/* Worst-case quoted-key length: 6 bytes per input byte (\u00XX) + 2 quotes. */
static inline size_t key_buf_cap(teptris_view key)
{
    return key.len * 6 + 4;
}

static inline size_t key_to_buf(char *dst, teptris_view key,
                                teptris_string_style style)
{
    bool bare = key.len > 0;
    for (size_t i = 0; i < key.len; i++) {
        if (!tep_is_barekey((unsigned char)key.ptr[i])) {
            bare = false;
            break;
        }
    }
    if (bare) {
        memcpy(dst, key.ptr, key.len);
        return key.len;
    }
    size_t n = 0;
    if (style == TEPTRIS_STRING_STYLE_LITERAL) {
        bool literal = true;
        for (size_t i = 0; i < key.len; i++) {
            unsigned char c = (unsigned char)key.ptr[i];
            if (c == '\'' || (c < 0x20 && c != '\t') || c == 0x7F) {
                literal = false;
                break;
            }
        }
        if (literal) {
            dst[n++] = '\'';
            memcpy(dst + n, key.ptr, key.len);
            n += key.len;
            dst[n++] = '\'';
            return n;
        }
    }
    dst[n++] = '"';
    for (size_t i = 0; i < key.len; i++) {
        unsigned char c = (unsigned char)key.ptr[i];
        if (c == '"' || c == '\\' || c < 0x20 || c == 0x7F) {
            n += put_basic_escape(dst + n, c);
        } else {
            dst[n++] = (char)c;
        }
    }
    dst[n++] = '"';
    return n;
}

static inline void emit_key(ebuf *b, teptris_view key,
                            teptris_string_style style)
{
    /* bare-key fast path: scan and write in one pass (one copy, no
     * stack round-trip) — bare keys are the overwhelming majority. A
     * non-bare byte aborts before b->len moves and the quoting path
     * rewrites from the same offset. */
    if (key.len > 0) {
        eb_reserve(b, key.len + 1);
        if (b->st != TEPTRIS_OK) {
            return;
        }
        char *w = b->p + b->len;
        size_t i = 0;
        while (i < key.len && tep_is_barekey((unsigned char)key.ptr[i])) {
            w[i] = key.ptr[i];
            i++;
        }
        if (i == key.len) {
            b->len += key.len;
            return;
        }
    }
    /* keys <= ~42 bytes (every bare key, nearly all quoted) never
     * touch the allocator */
    char stack[256];
    if (key_buf_cap(key) <= sizeof(stack)) {
        size_t n = key_to_buf(stack, key, style);
        eb_put(b, stack, n);
        return;
    }
    char *ks = malloc(key_buf_cap(key));
    if (ks == NULL) {
        b->st = TEPTRIS_ERR_ALLOC;
        return;
    }
    size_t n = key_to_buf(ks, key, style);
    eb_put(b, ks, n);
    free(ks);
}

/* --------------------------------------------------------------- values -- */
#endif /* TEPTRIS_EMIT_SHARED_H */
