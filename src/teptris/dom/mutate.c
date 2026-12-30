/* Node mutation (issue #252): the write side of the concrete syntax
 * tree. Every mutator changes the DOM through the same constructors
 * the parser uses, then marks the node so the preserving emitter
 * (edit/cst.c) knows what to splice:
 *
 *   teptris_node_set_value        DIRTY on the node
 *   teptris_node_table_set_value  DIRTY (replaced) / FRESH (new key)
 *   teptris_node_table_remove     REMOVED on the detached value node
 *   teptris_node_array_append     FRESH element, DIRTY array
 *   teptris_node_table_rename_key rekey in the DOM; the preserving
 *                                 emitter splices the new key from the
 *                                 DOM/source diff, inline tables DIRTY
 *   teptris_document_table_remove REMOVED on the section subtree's table
 *                                 nodes (their headers and key/value
 *                                 lines are dropped whole-line)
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
#include "teptris/edit/cst.h"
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

/* Where a node sits in the DOM tree: the table entry holding it, or (an
 * array-of-tables element) the array slot it occupies. Nodes carry no
 * parent pointers, so mutations locate their target from the root. */
typedef struct dom_loc {
    int is_element;
    const teptris_node* parent_table; /* !is_element: the owning table */
    size_t entry_idx;
    const teptris_node* container_array; /* is_element: the owning array */
    size_t array_idx;
    const teptris_node* array_parent_table; /* table holding that array */
    size_t array_entry_idx;
} dom_loc;

static int dom_find_in_table(const teptris_node* t, const teptris_node* target,
                             dom_loc* loc);

static int dom_find_in_node(const teptris_node* n, const teptris_node* target,
                            dom_loc* loc) {
    if (n->kind == TEPTRIS_TABLE) {
        return dom_find_in_table(n, target, loc);
    }
    if (n->kind == TEPTRIS_ARRAY) {
        for (size_t i = 0; i < n->as.array.len; i++) {
            if (dom_find_in_node(n->as.array.items[i], target, loc)) {
                return 1;
            }
        }
    }
    return 0;
}

static int dom_find_in_table(const teptris_node* t, const teptris_node* target,
                             dom_loc* loc) {
    for (size_t i = 0; i < t->as.table.len; i++) {
        if (t->as.table.entries[i].value == target) {
            memset(loc, 0, sizeof(*loc));
            loc->parent_table = t;
            loc->entry_idx = i;
            return 1;
        }
    }
    for (size_t i = 0; i < t->as.table.len; i++) {
        const teptris_node* v = t->as.table.entries[i].value;
        if (v->kind == TEPTRIS_ARRAY) {
            for (size_t j = 0; j < v->as.array.len; j++) {
                const teptris_node* item = v->as.array.items[j];
                if (item == target) {
                    memset(loc, 0, sizeof(*loc));
                    loc->is_element = 1;
                    loc->container_array = v;
                    loc->array_idx = j;
                    loc->array_parent_table = t;
                    loc->array_entry_idx = i;
                    return 1;
                }
                if (dom_find_in_node(item, target, loc)) {
                    return 1;
                }
            }
        } else if (v->kind == TEPTRIS_TABLE) {
            if (dom_find_in_table(v, target, loc)) {
                return 1;
            }
        }
    }
    return 0;
}

/* Identity membership test over the whole tree (tables, arrays, inline
 * tables and elements alike). */
static int dom_contains(const teptris_node* n, const teptris_node* target) {
    if (n == target) {
        return 1;
    }
    if (n->kind == TEPTRIS_TABLE) {
        for (size_t i = 0; i < n->as.table.len; i++) {
            if (dom_contains(n->as.table.entries[i].value, target)) {
                return 1;
            }
        }
    } else if (n->kind == TEPTRIS_ARRAY) {
        for (size_t i = 0; i < n->as.array.len; i++) {
            if (dom_contains(n->as.array.items[i], target)) {
                return 1;
            }
        }
    }
    return 0;
}

/* Mark every table node in a removed section's subtree: the preserving
 * emitter reads the mark to drop header and key/value statement lines. */
static void dom_mark_subtree_removed(teptris_node* n) {
    if (n->kind == TEPTRIS_TABLE) {
        n->flags |= NODE_CST_REMOVED;
        for (size_t i = 0; i < n->as.table.len; i++) {
            dom_mark_subtree_removed(n->as.table.entries[i].value);
        }
    } else if (n->kind == TEPTRIS_ARRAY) {
        for (size_t i = 0; i < n->as.array.len; i++) {
            dom_mark_subtree_removed(n->as.array.items[i]);
        }
    }
}

/* Drop now-empty implicit ancestor tables (created only as header-path
 * intermediates): they have no source statement of their own, so
 * leaving them in the DOM would make the canonical emit disagree with
 * the preserving emit's parse. */
static void dom_prune_implicit(teptris_document* doc, const teptris_node* t) {
    while (t != NULL && t != doc->root && t->kind == TEPTRIS_TABLE &&
           (t->flags & (TBL_IMPLICIT | TBL_EXPLICIT)) == TBL_IMPLICIT &&
           t->as.table.len == 0) {
        dom_loc loc;
        if (!dom_find_in_table(doc->root, t, &loc) || loc.is_element) {
            break;
        }
        teptris_dom_table_remove(doc, (teptris_node*)loc.parent_table,
                                 loc.entry_idx);
        t = loc.parent_table;
    }
}

/* The mutators below read the CST's statement links; a document parsed
 * without TEPTRIS_OPT_CST gets the tree built before its DOM changes
 * (a source-less builder document skips it: canonical emit is all it
 * has). */
static teptris_status ensure_cst(teptris_document* doc) {
    if (doc->src == NULL || doc->cst != NULL) {
        return TEPTRIS_OK;
    }
    return teptris_cst_build(doc);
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

/* A decoded key name must be representable as a TOML quoted key: valid
 * UTF-8, non-empty, and free of control bytes other than tab. */
static int key_name_valid(const char* key, size_t len) {
    if (len == 0) {
        return 0;
    }
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)key[i];
        if ((c < 0x20 && c != '\t') || c == 0x7F) {
            return 0;
        }
    }
    return tep_utf8_valid(key, len);
}

teptris_status teptris_node_table_rename_key(teptris_document* doc,
                                             const teptris_node* table,
                                             const char* key, size_t key_len,
                                             const char* new_key,
                                             size_t new_key_len) {
    if (doc == NULL || table == NULL || key == NULL || new_key == NULL) {
        return TEPTRIS_ERR_ARG;
    }
    if (table->kind != TEPTRIS_TABLE) {
        return TEPTRIS_ERR_ARG;
    }
    if (!key_name_valid(new_key, new_key_len)) {
        return TEPTRIS_ERR_ARG;
    }
    if (doc->root == NULL || doc->err.status != TEPTRIS_OK ||
        !dom_contains(doc->root, table)) {
        return TEPTRIS_ERR_STATE; /* no usable tree / not this doc's table */
    }
    teptris_node* t = (teptris_node*)table;
    teptris_entry* e = teptris_dom_table_find(t, key, key_len);
    if (e == NULL) {
        return TEPTRIS_ERR_STATE; /* absent key */
    }
    if (is_section(e->value)) {
        return TEPTRIS_ERR_ARG; /* sections are structure, not keys */
    }
    if (e->key.len == new_key_len &&
        memcmp(e->key.ptr, new_key, new_key_len) == 0) {
        return TEPTRIS_OK; /* same decoded name: a no-op */
    }
    if (teptris_dom_table_find(t, new_key, new_key_len) != NULL) {
        return TEPTRIS_ERR_ARG; /* collides with another key of the table */
    }
    teptris_status st = ensure_cst(doc);
    if (st != TEPTRIS_OK) {
        return st;
    }
    char* copy = teptris_arena_alloc(&doc->arena, new_key_len + 1);
    if (copy == NULL) {
        return TEPTRIS_ERR_ALLOC;
    }
    memcpy(copy, new_key, new_key_len);
    copy[new_key_len] = '\0';
    teptris_view nk;
    nk.ptr = copy;
    nk.len = new_key_len;
    size_t idx = (size_t)(e - t->as.table.entries);
    teptris_dom_table_rekey(t, idx, nk);
    if (t->flags & TBL_INLINE) {
        /* an inline table is a value: its statement re-emits wholesale
         * (member keys have no editable token of their own) */
        t->flags |= NODE_CST_DIRTY;
    }
    return TEPTRIS_OK;
}

teptris_status teptris_document_table_remove(teptris_document* doc,
                                             const teptris_node* table) {
    if (doc == NULL || table == NULL) {
        return TEPTRIS_ERR_ARG;
    }
    int is_aot = table->kind == TEPTRIS_ARRAY && (table->flags & ARR_AOT) != 0;
    if (!is_aot && table->kind != TEPTRIS_TABLE) {
        return TEPTRIS_ERR_ARG;
    }
    if (doc->root == NULL || doc->err.status != TEPTRIS_OK) {
        return TEPTRIS_ERR_STATE; /* no usable tree */
    }
    if (table == doc->root) {
        return TEPTRIS_ERR_ARG; /* the root is not a section */
    }
    if (!is_aot && ((table->flags & TBL_INLINE) || !(table->flags & TBL_EXPLICIT))) {
        return TEPTRIS_ERR_ARG; /* inline, implicit or dotted: no header */
    }
    dom_loc loc;
    if (!dom_find_in_table(doc->root, table, &loc)) {
        return TEPTRIS_ERR_STATE; /* not (or no longer) in the document */
    }
    teptris_status st = ensure_cst(doc);
    if (st != TEPTRIS_OK) {
        return st;
    }
    if (is_aot) {
        /* whole [[..]] section: every element's subtree goes */
        for (size_t i = 0; i < table->as.array.len; i++) {
            dom_mark_subtree_removed((teptris_node*)table->as.array.items[i]);
        }
    } else {
        dom_mark_subtree_removed((teptris_node*)table);
    }
    if (loc.is_element) {
        teptris_node* arr = (teptris_node*)loc.container_array;
        teptris_dom_array_remove(arr, loc.array_idx);
        if (arr->as.array.len == 0) {
            /* a zero-element [[section]] has no TOML spelling: drop the
             * array entry too, or the canonical emit would lose it */
            teptris_dom_table_remove(doc, (teptris_node*)loc.array_parent_table,
                                     loc.array_entry_idx);
            dom_prune_implicit(doc, loc.array_parent_table);
        }
    } else {
        teptris_dom_table_remove(doc, (teptris_node*)loc.parent_table, loc.entry_idx);
        dom_prune_implicit(doc, loc.parent_table);
    }
    return TEPTRIS_OK;
}
