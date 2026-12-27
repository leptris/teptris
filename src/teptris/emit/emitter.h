#ifndef TEPTRIS_EMITTER_H
#define TEPTRIS_EMITTER_H

#include "teptris/teptris.h"

/* ebuf + the scalar/key writers (static inline, per-TU copies) */
#include "emit_shared.h"

teptris_status teptris_emit_document(const teptris_document *doc, char **buf,
                                     size_t *len);
teptris_status teptris_emit_document_ex(const teptris_document *doc,
                                        const teptris_emit_options *opts,
                                        char **buf, size_t *len);
teptris_status teptris_emit_document_json(const teptris_document *doc,
                                          char **buf, size_t *len);

teptris_status teptris_emit_document_json_natural(
    const teptris_document *doc, char **buf, size_t *len);

/* The canonical spelling of ONE value, appended to b — the format-
 * preserving emitter (edit/cst.c) splices new values through here so
 * there is exactly one spelling of every scalar and collection. */
void teptris_emit_value_into(ebuf *b, const teptris_node *n,
                             teptris_string_style style);

#endif /* TEPTRIS_EMITTER_H */
