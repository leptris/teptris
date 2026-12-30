/* Source map (issue #250): byte-exact statement spans over the parse
 * input, computed on demand from the document's source — the default
 * parse path is untouched. One entry per statement, in source order:
 * key/value lines, [table] and [[array-of-tables]] headers, and
 * comments (full-line and trailing). The statements come from the
 * shared statement scanner (stmts.c), the same pass the concrete
 * syntax tree (cst.c) is built from. */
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

typedef struct sm_ctx {
    const teptris_document *doc;
    const char *src;
    teptris_sourcemap *m;
} sm_ctx;

static int sm_stmt(void *ctxp, const edit_stmt *st)
{
    sm_ctx *c = ctxp;
    sm_entry e;
    memset(&e, 0, sizeof(e));
    e.pub.kind = (teptris_span_kind)st->kind;
    e.pub.start_offset = st->start;
    e.pub.end_offset = st->end;
    e.pub.line = st->line;
    e.pub.column = st->column;
    e.pub.key = (st->key_end > st->key_start) ? c->src + st->key_start : NULL;
    e.pub.key_len = st->key_end - st->key_start;
    e.pub.key_start = st->key_start;
    e.pub.key_end = st->key_end;
    e.pub.value_start = st->value_start;
    e.pub.value_end = st->value_end;
    e.sec = c->src + st->sec_start;
    e.sec_len = st->sec_end - st->sec_start;
    return sm_push(c->m, &e) != 0 ? -1 : 0;
}

teptris_sourcemap *teptris_document_sourcemap(const teptris_document *doc)
{
    if (doc == NULL || doc->src == NULL) {
        return NULL;
    }
    teptris_sourcemap *m = calloc(1, sizeof(*m));
    if (m == NULL) {
        return NULL;
    }
    sm_ctx c;
    c.doc = doc;
    c.src = doc->src;
    c.m = m;
    if (edit_scan_statements(doc->src, doc->src_len, sm_stmt, &c) != 0) {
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
        /* a malformed keyvalue line from a failed parse can carry
         * key == NULL with key_len 0: hand the matcher a valid empty
         * slice instead of computing NULL + 0 (ubsan, issue #264) */
        const char *kt = e->pub.key != NULL ? e->pub.key : "";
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
