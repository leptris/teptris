/* libFuzzer harness for teptris_parse_diagnostics: the recovery pass
 * must agree with teptris_parse — a valid document yields no
 * diagnostics, and a failing one's diagnostics[0] is exactly the
 * default parse's error (status, line, column, byte span, message).
 * Any disagreement or crash under ASan/UBSan fails the lane. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "teptris/teptris.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if (size == 0 || size > (1u << 20)) return 0;
    teptris_options opts;
    memset(&opts, 0, sizeof(opts));
    if (data[0] & 1) opts.flags = TEPTRIS_OPT_STRICT_TOML_1_0;

    teptris_document *doc = NULL;
    teptris_status st = teptris_parse((const char *)data, size, &opts, &doc);
    teptris_diagnostics *d = NULL;
    teptris_status dst =
        teptris_parse_diagnostics((const char *)data, size, &opts, &d);
    if (d == NULL) abort();
    size_t n = teptris_diagnostics_count(d);
    if (st == TEPTRIS_OK) {
        if (n != 0 || dst != TEPTRIS_OK) abort();
    } else {
        const teptris_error *e = teptris_document_error(doc);
        const teptris_error *d0 = teptris_diagnostics_at(d, 0);
        if (n == 0 || d0 == NULL) abort();
        if (d0->status != e->status || d0->line != e->line ||
            d0->column != e->column ||
            d0->start_offset != e->start_offset ||
            d0->end_offset != e->end_offset) abort();
        if (dst != d0->status) abort();
        if (strcmp(d0->message ? d0->message : "",
                   e->message ? e->message : "") != 0) abort();
    }
    for (size_t i = 0; i < n; i++) {
        const teptris_error *e = teptris_diagnostics_at(d, i);
        if (e == NULL || e->message == NULL) abort();
    }
    teptris_diagnostics_free(d);
    teptris_document_free(doc);
    return 0;
}
