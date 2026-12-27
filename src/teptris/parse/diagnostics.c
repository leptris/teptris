/* Multi-error diagnostics sink (issue #249): the parser's recovery pass
 * records each confirmed error here as a teptris_error copy whose
 * message is heap-owned, in source order. teptris_parse_diagnostics
 * hands the list to the caller; the single-error teptris_parse path
 * never creates a sink. */
#include <stdlib.h>
#include <string.h>

#include "teptris/dom/dom.h"
#include "teptris/parse/parse.h"
#include "teptris/teptris.h"

struct teptris_diagnostics {
    teptris_error *entries;
    size_t count, cap;
};

teptris_diagnostics *teptris_diag_sink_new(void)
{
    return calloc(1, sizeof(teptris_diagnostics));
}

teptris_status teptris_diag_sink_push(teptris_diagnostics *d,
                                      const teptris_document *doc)
{
    if (d == NULL || doc == NULL) {
        return TEPTRIS_ERR_ARG;
    }
    if (d->count == d->cap) {
        size_t ncap = d->cap ? d->cap * 2 : 8;
        teptris_error *ne = realloc(d->entries, ncap * sizeof(*ne));
        if (ne == NULL) {
            return TEPTRIS_ERR_ALLOC;
        }
        d->entries = ne;
        d->cap = ncap;
    }
    const teptris_error *e = &doc->err;
    const char *src = e->message != NULL ? e->message : "";
    size_t n = strlen(src);
    char *msg = malloc(n + 1);
    if (msg == NULL) {
        return TEPTRIS_ERR_ALLOC;
    }
    memcpy(msg, src, n + 1);
    teptris_error *dst = &d->entries[d->count++];
    *dst = *e;
    dst->message = msg;
    return TEPTRIS_OK;
}

size_t teptris_diagnostics_count(const teptris_diagnostics *d)
{
    return (d != NULL) ? d->count : 0;
}

const teptris_error *teptris_diagnostics_at(const teptris_diagnostics *d,
                                            size_t i)
{
    if (d == NULL || i >= d->count) {
        return NULL;
    }
    return &d->entries[i];
}

void teptris_diagnostics_free(teptris_diagnostics *d)
{
    if (d == NULL) {
        return;
    }
    for (size_t i = 0; i < d->count; i++) {
        free((void *)d->entries[i].message);
    }
    free(d->entries);
    free(d);
}
