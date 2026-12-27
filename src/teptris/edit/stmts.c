/* The statement scanner: one pass over a TOML parse input yielding
 * every top-level statement in source order — key/value lines, [table]
 * and [[array-of-tables]] headers, and comments (full-line and
 * trailing). It is the single scanner behind the source map
 * (sourcemap.c, issue #250) and the concrete syntax tree (cst.c,
 * issue #252); the value scan reuses the editor's scanner
 * (edit_value_span) so multiline strings and inline collections are
 * bounded the same way everywhere. Blank lines and the bytes between
 * statements are not statements: they are trivia, which the CST copies
 * verbatim. */
#include <string.h>

#include "teptris/edit/scan.h"
#include "teptris/teptris.h"

/* 1-based line/column tracking; always advances forward */
typedef struct scanner {
    const char* pos; /* scanned-to position */
    const char* bol; /* start of the current line */
    size_t line;
} scanner;

static void scan_advance(scanner* sc, const char* to) {
    const char* q = sc->pos;
    while (q < to) {
        const char* nl = memchr(q, '\n', (size_t)(to - q));
        if (nl == NULL) {
            break;
        }
        sc->line++;
        sc->bol = nl + 1;
        q = nl + 1;
    }
    sc->pos = to;
}

static size_t line_start_of(const char* src, size_t off) {
    while (off > 0 && src[off - 1] != '\n') {
        off--;
    }
    return off;
}

static size_t line_end_of(const char* src, size_t len, size_t off) {
    const char* nl = memchr(src + off, '\n', len - off);
    return nl ? (size_t)(nl - src) + 1 : len;
}

static void fill_extent(const char* src, size_t len, edit_stmt* st) {
    st->line_start = line_start_of(src, st->start);
    st->line_end = line_end_of(src, len, st->end);
}

int edit_scan_statements(const char* src, size_t len, edit_stmt_cb cb, void* ctx) {
    const char* end = src + len;
    scanner sc;
    sc.pos = src;
    sc.bol = src;
    sc.line = 1;

    const char* p = src;
    if (len >= 3 && (unsigned char)src[0] == 0xEF && (unsigned char)src[1] == 0xBB &&
        (unsigned char)src[2] == 0xBF) {
        p += 3; /* the BOM is not part of any statement */
        sc.pos = p;
        sc.bol = p;
    }
    /* the open [section] path text ('' = root) */
    const char* sec = p;
    size_t sec_len = 0;
    int rc = 0;

    while (p < end && rc == 0) {
        const char* nl = memchr(p, '\n', (size_t)(end - p));
        const char* le = nl ? nl : end; /* line end: excludes '\n' */
        const char* ce = le;
        if (ce > p && ce[-1] == '\r') {
            ce--; /* CRLF: the line content stops before '\r' */
        }
        const char* t = edit_skip_ws(p, ce);
        if (t >= ce) { /* blank line */
            if (nl == NULL) {
                break;
            }
            p = nl + 1;
            continue;
        }
        scan_advance(&sc, t);
        edit_stmt st;
        memset(&st, 0, sizeof(st));
        st.line = sc.line;
        st.column = (size_t)(t - sc.bol) + 1;
        st.start = (size_t)(t - src);
        st.sec_start = (size_t)(sec - src);
        st.sec_end = st.sec_start + sec_len;
        int inq = 0;
        char qc = 0;

        if (*t == '#') {
            st.kind = TEPTRIS_SPAN_COMMENT;
            st.end = (size_t)(ce - src);
            fill_extent(src, len, &st);
            rc = cb(ctx, &st);
        } else if (*t == '[') {
            const char* q = t + 1;
            int arr = 0;
            if (q < ce && *q == '[') {
                arr = 1;
                q++;
            }
            q = edit_skip_ws(q, ce);
            const char* hs = q;
            /* scan the path to the closing ']'; quoted keys may hold
             * ']' or '#' */
            while (q < ce) {
                char c = *q;
                if (inq) {
                    if (qc == '"' && c == '\\' && q + 1 < ce) {
                        q += 2;
                        continue;
                    }
                    if (c == qc) {
                        inq = 0;
                    }
                    q++;
                    continue;
                }
                if (c == '\'' || c == '"') {
                    inq = 1;
                    qc = c;
                    q++;
                    continue;
                }
                if (c == ']' || c == '#') {
                    break;
                }
                q++;
            }
            const char* hstop = q;
            while (hstop > hs && edit_is_ws(hstop[-1])) {
                hstop--;
            }
            if (q < ce && *q == ']') {
                q++;
                if (arr && q < ce && *q == ']') {
                    q++;
                }
            }
            st.kind = arr ? TEPTRIS_SPAN_TABLE_ARRAY : TEPTRIS_SPAN_TABLE;
            st.is_aot = (uint8_t)arr;
            st.end = (size_t)(q - src);
            st.key_start = (size_t)(hs - src);
            st.key_end = (size_t)(hstop - src);
            fill_extent(src, len, &st);
            rc = cb(ctx, &st);
            sec = hs;
            sec_len = (size_t)(hstop - hs);
            if (rc == 0) {
                q = edit_skip_ws(q, ce);
                if (q < ce && *q == '#') {
                    edit_stmt cm;
                    memset(&cm, 0, sizeof(cm));
                    cm.kind = TEPTRIS_SPAN_COMMENT;
                    cm.start = (size_t)(q - src);
                    cm.end = (size_t)(ce - src);
                    cm.line = sc.line;
                    cm.column = (size_t)(q - sc.bol) + 1;
                    cm.sec_start = st.sec_start;
                    cm.sec_end = st.sec_end;
                    fill_extent(src, len, &cm);
                    rc = cb(ctx, &cm);
                }
            }
        } else {
            /* key = value: locate '=' outside quoted components */
            const char* q = t;
            const char* eq = NULL;
            while (q < ce) {
                char c = *q;
                if (inq) {
                    if (qc == '"' && c == '\\' && q + 1 < ce) {
                        q += 2;
                        continue;
                    }
                    if (c == qc) {
                        inq = 0;
                    }
                    q++;
                    continue;
                }
                if (c == '\'' || c == '"') {
                    inq = 1;
                    qc = c;
                    q++;
                    continue;
                }
                if (c == '=') {
                    eq = q;
                    break;
                }
                if (c == '#') {
                    break;
                }
                q++;
            }
            if (eq != NULL) {
                const char* ke = eq;
                while (ke > t && edit_is_ws(ke[-1])) {
                    ke--;
                }
                const char* vs = NULL;
                const char* ve = NULL;
                int verified = 0;
                if (edit_value_span(eq + 1, end, &vs, &ve, &verified) != 0) {
                    /* unterminated value: best effort to the line end */
                    vs = edit_skip_ws(eq + 1, ce);
                    ve = ce;
                }
                (void)verified;
                st.kind = TEPTRIS_SPAN_KEYVALUE;
                st.end = (size_t)(ve - src);
                st.key_start = (size_t)(t - src);
                st.key_end = (size_t)(ke - src);
                st.value_start = (size_t)(vs - src);
                st.value_end = (size_t)(ve - src);
                fill_extent(src, len, &st);
                rc = cb(ctx, &st);
                if (rc != 0) {
                    break;
                }
                /* trailing comment on the line the value ends on */
                const char* vnl = memchr(ve, '\n', (size_t)(end - ve));
                const char* vce = vnl ? vnl : end;
                if (vce > ve && vce[-1] == '\r') {
                    vce--;
                }
                const char* ct = edit_skip_ws(ve, vce);
                if (ct < vce && *ct == '#') {
                    edit_stmt cm;
                    memset(&cm, 0, sizeof(cm));
                    cm.kind = TEPTRIS_SPAN_COMMENT;
                    cm.start = (size_t)(ct - src);
                    cm.end = (size_t)(vce - src);
                    cm.sec_start = st.sec_start;
                    cm.sec_end = st.sec_end;
                    /* the comment sits on the value's LAST line */
                    scan_advance(&sc, ct);
                    cm.line = sc.line;
                    cm.column = (size_t)(ct - sc.bol) + 1;
                    fill_extent(src, len, &cm);
                    rc = cb(ctx, &cm);
                }
                /* continue after the line the value ends on */
                if (vnl == NULL) {
                    break;
                }
                p = vnl + 1;
                continue;
            }
            /* malformed line (no '='): leave it unspanned */
        }
        if (nl == NULL) {
            break;
        }
        p = nl + 1;
    }
    return rc;
}
