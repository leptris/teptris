/* Source-map scanner (issue #250): byte-exact statement spans over the
 * parse input, computed on demand from the document's source — the
 * default parse path is untouched. One entry per statement, in source
 * order: key/value lines, [table] and [[array-of-tables]] headers, and
 * comments (full-line and trailing). The value scan reuses the
 * editor's scanner (edit_value_span) so multiline strings and inline
 * collections are bounded the same way. */
#include <stdlib.h>
#include <string.h>

#include "teptris/dom/dom.h"
#include "teptris/edit/scan.h"
#include "teptris/teptris.h"

typedef struct sm_entry {
    teptris_span_entry pub;
    const char *sec; /* open section path text (input-backed), '' at root */
    size_t sec_len;
} sm_entry;

struct teptris_sourcemap {
    sm_entry *entries;
    size_t count, cap;
};

/* 1-based line/column tracking; always advances forward */
typedef struct scanner {
    const char *pos; /* scanned-to position */
    const char *bol; /* start of the current line */
    size_t line;
} scanner;

static void scan_advance(scanner *s, const char *to)
{
    const char *q = s->pos;
    while (q < to) {
        const char *nl = memchr(q, '\n', (size_t)(to - q));
        if (nl == NULL) {
            break;
        }
        s->line++;
        s->bol = nl + 1;
        q = nl + 1;
    }
    s->pos = to;
}

static int sm_push(teptris_sourcemap *m, const sm_entry *e)
{
    if (m->count == m->cap) {
        size_t ncap = m->cap ? m->cap * 2 : 32;
        sm_entry *ne = realloc(m->entries, ncap * sizeof(*ne));
        if (ne == NULL) {
            return -1;
        }
        m->entries = ne;
        m->cap = ncap;
    }
    m->entries[m->count++] = *e;
    return 0;
}

static void sm_comment(teptris_sourcemap *m, const char *src, scanner *sc,
                       const char *start, const char *stop, int *oom)
{
    if (*oom) {
        return;
    }
    scan_advance(sc, start);
    sm_entry e;
    memset(&e, 0, sizeof(e));
    e.pub.kind = TEPTRIS_SPAN_COMMENT;
    e.pub.start_offset = (size_t)(start - src);
    e.pub.end_offset = (size_t)(stop - src);
    e.pub.line = sc->line;
    e.pub.column = (size_t)(start - sc->bol) + 1;
    if (sm_push(m, &e) != 0) {
        *oom = 1;
    }
}

teptris_sourcemap *teptris_document_sourcemap(const teptris_document *doc)
{
    if (doc == NULL || doc->src == NULL) {
        return NULL;
    }
    const char *src = doc->src;
    const char *end = src + doc->src_len;
    teptris_sourcemap *m = calloc(1, sizeof(*m));
    if (m == NULL) {
        return NULL;
    }

    scanner sc;
    sc.pos = src;
    sc.bol = src;
    sc.line = 1;

    const char *p = src;
    if (doc->src_len >= 3 && (unsigned char)src[0] == 0xEF &&
        (unsigned char)src[1] == 0xBB && (unsigned char)src[2] == 0xBF) {
        p += 3; /* the BOM is not part of any statement */
        sc.pos = p;
        sc.bol = p;
    }
    const char *sec = p; /* root: empty section path */
    size_t sec_len = 0;
    int oom = 0;

    while (p < end && !oom) {
        const char *nl = memchr(p, '\n', (size_t)(end - p));
        const char *le = nl ? nl : end; /* line end: excludes '\n' */
        const char *ce = le;
        if (ce > p && ce[-1] == '\r') {
            ce--; /* CRLF: the line content stops before '\r' */
        }
        const char *t = edit_skip_ws(p, ce);
        if (t >= ce) { /* blank line */
            if (nl == NULL) {
                break;
            }
            p = nl + 1;
            continue;
        }
        scan_advance(&sc, t);
        size_t line = sc.line;
        size_t column = (size_t)(t - sc.bol) + 1;
        int inq = 0;
        char qc = 0;

        if (*t == '#') {
            sm_comment(m, src, &sc, t, ce, &oom);
        } else if (*t == '[') {
            const char *q = t + 1;
            int arr = 0;
            if (q < ce && *q == '[') {
                arr = 1;
                q++;
            }
            q = edit_skip_ws(q, ce);
            const char *hs = q;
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
            const char *hstop = q;
            while (hstop > hs && edit_is_ws(hstop[-1])) {
                hstop--;
            }
            if (q < ce && *q == ']') {
                q++;
                if (arr && q < ce && *q == ']') {
                    q++;
                }
            }
            sm_entry e;
            memset(&e, 0, sizeof(e));
            e.pub.kind = arr ? TEPTRIS_SPAN_TABLE_ARRAY : TEPTRIS_SPAN_TABLE;
            e.pub.start_offset = (size_t)(t - src);
            e.pub.end_offset = (size_t)(q - src);
            e.pub.line = line;
            e.pub.column = column;
            e.pub.key = hs;
            e.pub.key_len = (size_t)(hstop - hs);
            e.pub.key_start = (size_t)(hs - src);
            e.pub.key_end = (size_t)(hstop - src);
            if (sm_push(m, &e) != 0) {
                oom = 1;
                break;
            }
            sec = hs;
            sec_len = e.pub.key_len;
            q = edit_skip_ws(q, ce);
            if (q < ce && *q == '#') {
                sm_comment(m, src, &sc, q, ce, &oom);
            }
        } else {
            /* key = value: locate '=' outside quoted components */
            const char *q = t;
            const char *eq = NULL;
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
                const char *ke = eq;
                while (ke > t && edit_is_ws(ke[-1])) {
                    ke--;
                }
                const char *vs = NULL;
                const char *ve = NULL;
                int verified = 0;
                if (edit_value_span(eq + 1, end, &vs, &ve, &verified) != 0) {
                    /* unterminated value: best effort to the line end */
                    vs = edit_skip_ws(eq + 1, ce);
                    ve = ce;
                }
                (void)verified;
                sm_entry e;
                memset(&e, 0, sizeof(e));
                e.pub.kind = TEPTRIS_SPAN_KEYVALUE;
                e.pub.start_offset = (size_t)(t - src);
                e.pub.end_offset = (size_t)(ve - src);
                e.pub.line = line;
                e.pub.column = column;
                e.pub.key = t;
                e.pub.key_len = (size_t)(ke - t);
                e.pub.key_start = (size_t)(t - src);
                e.pub.key_end = (size_t)(ke - src);
                e.pub.value_start = (size_t)(vs - src);
                e.pub.value_end = (size_t)(ve - src);
                e.sec = sec;
                e.sec_len = sec_len;
                if (sm_push(m, &e) != 0) {
                    oom = 1;
                    break;
                }
                /* trailing comment on the line the value ends on */
                const char *vnl = memchr(ve, '\n', (size_t)(end - ve));
                const char *vce = vnl ? vnl : end;
                if (vce > ve && vce[-1] == '\r') {
                    vce--;
                }
                const char *ct = edit_skip_ws(ve, vce);
                if (ct < vce && *ct == '#') {
                    sm_comment(m, src, &sc, ct, vce, &oom);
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
    if (oom) {
        teptris_sourcemap_free(m);
        return NULL;
    }
    return m;
}

void teptris_sourcemap_free(teptris_sourcemap *m)
{
    if (m == NULL) {
        return;
    }
    free(m->entries);
    free(m);
}

size_t teptris_sourcemap_count(const teptris_sourcemap *m)
{
    return (m != NULL) ? m->count : 0;
}

teptris_status teptris_sourcemap_get(const teptris_sourcemap *m, size_t i,
                                     teptris_span_entry *out)
{
    if (m == NULL || out == NULL || i >= m->count) {
        return TEPTRIS_ERR_ARG;
    }
    *out = m->entries[i].pub;
    return TEPTRIS_OK;
}

teptris_status teptris_sourcemap_find(const teptris_sourcemap *m,
                                      const char *path, size_t path_len,
                                      teptris_span_entry *out)
{
    if (m == NULL || path == NULL || out == NULL) {
        return TEPTRIS_ERR_ARG;
    }
    if (path_len == 0) {
        return TEPTRIS_ERR_STATE;
    }
    for (size_t i = 0; i < m->count; i++) {
        const sm_entry *e = &m->entries[i];
        if (e->pub.kind != TEPTRIS_SPAN_KEYVALUE) {
            continue;
        }
        const char *kt = e->pub.key;
        const char *kend = kt + e->pub.key_len;
        const char *after = NULL;
        if (e->sec_len == 0) {
            /* root: a dotted key line may carry the full path */
            after = edit_match_path(kt, kend, path, path_len);
        }
        if (after == NULL) {
            const char *pfx;
            size_t pfx_len;
            const char *lastc;
            size_t last_len;
            edit_split_target(path, path_len, &pfx, &pfx_len, &lastc,
                              &last_len);
            if (last_len > 0 &&
                edit_section_matches(pfx, pfx_len, e->sec, e->sec_len)) {
                after = edit_match_path(kt, kend, lastc, last_len);
            }
            if (after == NULL && e->sec_len > 0) {
                const char *rest;
                size_t rest_len;
                if (edit_strip_section_prefix(path, path_len, e->sec,
                                              e->sec_len, &rest, &rest_len)) {
                    after = edit_match_path(kt, kend, rest, rest_len);
                }
            }
        }
        if (after != NULL) {
            *out = e->pub;
            return TEPTRIS_OK;
        }
    }
    return TEPTRIS_ERR_STATE;
}
