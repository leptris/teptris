/* Node mutation (issue #252): the write side of the concrete syntax
 * tree. Every mutator changes the DOM through the same constructors
 * the parser uses, then marks the node so the preserving emitter
 * (edit/cst.c) knows what to splice:
 *
 *   teptris_node_set_value        DIRTY on the node
 *   teptris_node_table_set_value  DIRTY (replaced) / FRESH (new key)
 *   teptris_node_table_remove     REMOVED on the detached value node
 *   teptris_node_array_append     FRESH element, DIRTY array
 *
 * Value text follows teptris_edit_scalar's contract: the caller hands
 * the value's TOML TEXT ("42", "\"str\"", "{a = 1}"), the engine
 * validates it by parsing it — straight into the document's arena, so
 * the result lives and dies with the document. Sections ([table]
 * headers and [[array-of-tables]]) are structure, not values: a
 * mutator that would replace, remove or append one is TEPTRIS_ERR_ARG.
 * The canonical emitter (teptris_document_emit) sees the same DOM and
 * is unaware of any of this. */
#include <stdlib.h>
#include <string.h>

#include "teptris/dom/dom.h"
#include "teptris/parse/parse.h"
#include "teptris/teptris.h"

static int is_section(const teptris_node* n) {
    if (n->kind == TEPTRIS_TABLE) {
        return (n->flags & TBL_INLINE) == 0;
    }
    if (n->kind == TEPTRIS_ARRAY) {
        return (n->flags & ARR_AOT) != 0;
    }
    return 0;
}

/* A key parsed from caller text is a view into that text (bare keys
 * are zero-copy): copy every such key into the document's arena so the
 * value outlives the caller's buffer. Strings are already arena
 * copies (the scalar scanners copy). */
static teptris_status own_keys(teptris_document* doc, teptris_node* n, const char* text,
                               size_t len) {
    if (n->kind == TEPTRIS_TABLE) {
        for (size_t i = 0; i < n->as.table.len; i++) {
            teptris_view* k = &n->as.table.entries[i].key;
            if (k->ptr >= text && k->ptr < text + len) {
                char* copy = teptris_arena_alloc(&doc->arena, k->len + 1);
                if (copy == NULL) {
                    return TEPTRIS_ERR_ALLOC;
                }
                memcpy(copy, k->ptr, k->len);
                copy[k->len] = '\0';
                k->ptr = copy;
            }
            teptris_status st = own_keys(doc, n->as.table.entries[i].value, text, len);
            if (st != TEPTRIS_OK) {
                return st;
            }
        }
    } else if (n->kind == TEPTRIS_ARRAY) {
        for (size_t i = 0; i < n->as.array.len; i++) {
            teptris_status st = own_keys(doc, n->as.array.items[i], text, len);
            if (st != TEPTRIS_OK) {
                return st;
            }
        }
    }
    return TEPTRIS_OK;
}

/* Parse `text` as exactly one TOML value, into doc's arena. The
 * scratch parser reports through doc->err like any parse, so the
 * document's own verdict is saved and restored: a rejected mutation
 * leaves the document exactly as it was. */
static teptris_status parse_value_text(teptris_document* doc, const char* text, size_t len,
                                       teptris_node** out) {
    teptris_error save = doc->err;
    char msg[sizeof(doc->err_msg)];
    memcpy(msg, doc->err_msg, sizeof(msg));

    teptris_parser ps;
    memset(&ps, 0, sizeof(ps));
    ps.doc = doc;
    ps.src = text;
    ps.p = text;
    ps.end = text + len;
    ps.max_depth = doc->max_depth ? doc->max_depth : 512;
    ps.flags = doc->flags;

    teptris_node* v = NULL;
    teptris_status st = tep_skip_ws(&ps);
    if (st == TEPTRIS_OK) {
        st = teptris_parse_value(&ps, &v);
    }
    if (st == TEPTRIS_OK) {
        st = tep_skip_ws(&ps);
        if (st == TEPTRIS_OK && ps.p != ps.end) {
            st = TEPTRIS_ERR_ARG; /* trailing bytes after the value */
        }
    }
    if (st == TEPTRIS_OK) {
        st = own_keys(doc, v, text, len);
    }

    doc->err = save;
    memcpy(doc->err_msg, msg, sizeof(msg));
    doc->err.message = doc->err_msg;
    if (st != TEPTRIS_OK) {
        return (st == TEPTRIS_ERR_ALLOC) ? st : TEPTRIS_ERR_ARG;
    }
    *out = v;
    return TEPTRIS_OK;
}

/* Replace a node's content in place: every handle to the node (and
 * its CST statement) stays valid, the CST marks survive. */
static void adopt_value(teptris_node* dst, const teptris_node* src) {
    uint8_t marks = (uint8_t)(dst->flags & (NODE_CST_DIRTY | NODE_CST_REMOVED | NODE_CST_FRESH));
    *dst = *src;
    dst->flags = (uint8_t)(src->flags | NODE_CST_DIRTY | marks);
}

teptris_status teptris_node_set_value(teptris_document* doc, const teptris_node* node,
                                      const char* text, size_t len) {
    if (doc == NULL || node == NULL || text == NULL || len == 0) {
        return TEPTRIS_ERR_ARG;
    }
    if (node == doc->root || is_section(node)) {
        return TEPTRIS_ERR_ARG; /* sections are structure, not values */
    }
    teptris_node* v = NULL;
    teptris_status st = parse_value_text(doc, text, len, &v);
    if (st != TEPTRIS_OK) {
        return st;
    }
    adopt_value((teptris_node*)node, v);
    return TEPTRIS_OK;
}

teptris_status teptris_node_table_set_value(teptris_document* doc, const teptris_node* table,
                                            const char* key, size_t key_len, const char* text,
                                            size_t len) {
    if (doc == NULL || table == NULL || key == NULL || key_len == 0 || text == NULL || len == 0) {
        return TEPTRIS_ERR_ARG;
    }
    if (table->kind != TEPTRIS_TABLE) {
        return TEPTRIS_ERR_ARG;
    }
    teptris_node* t = (teptris_node*)table;
    teptris_entry* e = teptris_dom_table_find(t, key, key_len);
    if (e != NULL) {
        return teptris_node_set_value(doc, e->value, text, len);
    }
    teptris_node* v = NULL;
    teptris_status st = parse_value_text(doc, text, len, &v);
    if (st != TEPTRIS_OK) {
        return st;
    }
    v->flags |= NODE_CST_FRESH;
    teptris_view kview;
    char* copy = teptris_arena_alloc(&doc->arena, key_len + 1);
    if (copy == NULL) {
        return TEPTRIS_ERR_ALLOC;
    }
    memcpy(copy, key, key_len);
    copy[key_len] = '\0';
    kview.ptr = copy;
    kview.len = key_len;
    return teptris_dom_table_insert(doc, t, kview, v);
}

teptris_status teptris_node_table_remove(teptris_document* doc, const teptris_node* table,
                                         const char* key, size_t key_len) {
    if (doc == NULL || table == NULL || key == NULL) {
        return TEPTRIS_ERR_ARG;
    }
    if (table->kind != TEPTRIS_TABLE) {
        return TEPTRIS_ERR_ARG;
    }
    teptris_node* t = (teptris_node*)table;
    for (size_t i = 0; i < t->as.table.len; i++) {
        const teptris_entry* e = &t->as.table.entries[i];
        if (e->key.len != key_len || memcmp(e->key.ptr, key, key_len) != 0) {
            continue;
        }
        if (is_section(e->value)) {
            return TEPTRIS_ERR_ARG; /* a section is not a removable key */
        }
        /* the detached node stays in the arena: the CST reads its mark */
        if (!(e->value->flags & NODE_CST_FRESH)) {
            e->value->flags |= NODE_CST_REMOVED;
        }
        teptris_dom_table_remove(doc, t, i);
        if (t->flags & TBL_INLINE) {
            /* an inline table is a value: its statement re-emits
             * wholesale (the detached entry cannot propagate) */
            t->flags |= NODE_CST_DIRTY;
        }
        return TEPTRIS_OK;
    }
    return TEPTRIS_ERR_STATE; /* absent key */
}

teptris_status teptris_node_array_append(teptris_document* doc, const teptris_node* array,
                                         const char* text, size_t len) {
    if (doc == NULL || array == NULL || text == NULL || len == 0) {
        return TEPTRIS_ERR_ARG;
    }
    if (array->kind != TEPTRIS_ARRAY) {
        return TEPTRIS_ERR_ARG;
    }
    if (array->flags & ARR_AOT) {
        return TEPTRIS_ERR_ARG; /* [[sections]] are not appended values */
    }
    teptris_node* v = NULL;
    teptris_status st = parse_value_text(doc, text, len, &v);
    if (st != TEPTRIS_OK) {
        return st;
    }
    v->flags |= NODE_CST_FRESH;
    teptris_node* a = (teptris_node*)array;
    st = teptris_dom_array_push(doc, a, v);
    if (st != TEPTRIS_OK) {
        return st;
    }
    a->flags |= NODE_CST_DIRTY;
    return TEPTRIS_OK;
}
