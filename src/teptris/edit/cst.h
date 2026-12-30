/* Concrete syntax tree (issue #252): the statement list of a parse
 * input, linked to the DOM nodes it produced, plus the per-region
 * insertion anchors the preserving emitter splices fresh statements
 * at. Internal to edit/cst.c and dom/mutate.c; the public surface is
 * TEPTRIS_OPT_CST + teptris_document_emit_preserving. */
#ifndef TEPTRIS_EDIT_CST_H
#define TEPTRIS_EDIT_CST_H

#include "teptris/dom/dom.h"
#include "teptris/edit/scan.h"

typedef struct teptris_cst_stmt {
    uint8_t kind;    /* teptris_span_kind */
    uint32_t region; /* owning region index */
    size_t start;    /* [start, end): the statement's bytes */
    size_t end;
    size_t line_start; /* the statement's whole-line extent: a removal
                        * drops exactly this (indentation, trailing
                        * comment and line ending included) */
    size_t line_end;
    size_t value_start; /* KEYVALUE: [value_start, value_end) */
    size_t value_end;
    size_t key_start; /* [key_start, key_end): key text */
    size_t key_end;
    size_t last_key_start; /* KEYVALUE: start of the last key component
                            * within [key_start, key_end) */
    teptris_view key_name; /* KEYVALUE: the source's decoded last key
                            * component (input- or arena-backed) */
    size_t prefix_end;         /* dotted key: just past the last separator (ws
                                * included) — the prefix fresh keys repeat;
                                * 0 for a bare key */
    const teptris_node* owner; /* KEYVALUE: the table holding the key;
                                * header: the region's table */
    const teptris_node* value; /* KEYVALUE: the value node */
} teptris_cst_stmt;

typedef struct teptris_cst_region {
    const teptris_node* table; /* the region's table (AOT: the element) */
    size_t first;              /* first statement index of the region */
    size_t base;               /* insertion anchor when the table has no statement of
                                * its own: the header's line end, or (root) the first
                                * header's line start / the input end */
} teptris_cst_region;

struct teptris_cst {
    teptris_cst_stmt* stmts;
    size_t count;
    teptris_cst_region* regions;
    size_t region_count;
    char crlf; /* the document's line ending: fresh lines repeat it */
};

/* Scan the document's source and attach the CST (idempotent). The
 * parse path is untouched: a statement that cannot be linked to a node
 * (it never happens for an accepted document) simply stays verbatim. */
teptris_status teptris_cst_build(teptris_document* doc);

/* teptris_document_emit_preserving. Builds the CST on demand when the
 * document has a source and none is attached. */
teptris_status teptris_cst_emit(const teptris_document* doc, char** buf, size_t* len);

#endif /* TEPTRIS_EDIT_CST_H */
