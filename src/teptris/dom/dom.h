#ifndef TEPTRIS_DOM_H
#define TEPTRIS_DOM_H

#include <stdint.h>
#include <string.h>

#include "teptris/memory/arena.h"
#include "teptris/teptris.h"

/* Table define-semantics flags (parser-only state, invisible to readers). */
#define TBL_EXPLICIT 0x01u /* named by a [table] header (or root) */
#define TBL_IMPLICIT 0x02u /* intermediate of a header path */
#define TBL_DOTTED 0x04u   /* intermediate of a dotted key */
#define TBL_INLINE 0x08u   /* inline table value: immutable */
#define ARR_AOT 0x10u      /* array created by [[...]] headers */

/* Concrete-syntax-tree marks (issue #252): set by the mutators in
 * dom/mutate.c, read by the preserving emitter (edit/cst.h). A
 * document that is never mutated never carries them; every reader is
 * blind to them. The three top bits are the ones no table/array flag
 * uses. */
#define NODE_CST_DIRTY 0x20u   /* value replaced: re-emit the value, keep
                                * the line's other bytes */
#define NODE_CST_REMOVED 0x40u /* statement dropped from the output */
#define NODE_CST_FRESH 0x80u   /* no source statement behind this node */

struct teptris_cst; /* edit/cst.h */

typedef struct teptris_entry {
    teptris_view key;    /* view into the parse input */
    teptris_node *value;
    uint64_t hash;       /* cached: index rebuilds never re-hash keys */
} teptris_entry;

struct teptris_node {
    uint8_t kind;
    uint8_t flags;
    union {
        teptris_view str; /* NUL-terminated arena copy */
        int64_t i;
        double f;
        bool b;
        teptris_datetime dt;
        struct {
            teptris_entry *entries; /* insertion order */
            size_t len, cap;
            uint32_t *index; /* entry_idx+1; 0 = empty; linear probe */
            size_t idx_cap;
        } table;
        struct {
            struct teptris_node **items;
            size_t len, cap;
        } array;
    } as;
};

/* C99/MSVC-C-mode/nd C++ portable static assert (negative array
 * size on violation); _Static_assert would pin us to C11+ */
#if defined(__cplusplus)
#define TEP_SA(cond, name) static_assert(cond, #name)
#else
#define TEP_SA(cond, name) typedef char tep_sa_##name[(cond) ? 1 : -1]
#endif
TEP_SA(sizeof(teptris_node) <= 64, node_fits_64);

struct teptris_document {
    teptris_arena arena;
    teptris_node *root;
    teptris_error err;
    char err_msg[192];
    uint32_t max_depth;
    uint32_t flags; /* TEPTRIS_OPT_* from the parse options */
    size_t src_len; /* parse input length: the emit pre-size hint */
    const char *src; /* parse input (caller-owned; NULL for builder docs):
                      * the source map scans it */
    teptris_diagnostics *diags; /* recovery sink (teptris_parse_diagnostics);
                                 * NULL = stop at the first error */
    struct teptris_cst *cst; /* concrete syntax tree (issue #252): attached
                              * by TEPTRIS_OPT_CST at parse, or lazily by
                              * teptris_document_emit_preserving; NULL when
                              * absent or for builder documents. Arena-
                              * backed: nothing to free. */
};

/* Constructors (arena-owned, zeroed). Return NULL on allocation failure. */
teptris_node *teptris_dom_new_node(teptris_document *doc, teptris_kind kind);
teptris_node *teptris_dom_new_table(teptris_document *doc, uint8_t flags);
teptris_node *teptris_dom_new_array(teptris_document *doc, uint8_t flags);

/* Find by key (hash index); NULL when absent. */
teptris_entry *teptris_dom_table_find(const teptris_node *table, const char *key,
                                      size_t key_len);

/* Single-hash variants: find also reports the key hash so a following
 * insert does not rehash (the common insert-dotted/resolve flow). */
uint64_t teptris_dom_key_hash(const char *key, size_t key_len);
teptris_entry *teptris_dom_table_find_h(const teptris_node *table,
                                        const char *key, size_t key_len,
                                        uint64_t *hash_out);

/* Probe with a PRECOMPUTED hash that also reports the empty index
 * slot the walk stopped at, for reuse by insert_slot — one walk for
 * the whole miss->insert sequence (header and keyval paths).
 * *slot_out is SIZE_MAX when the slot cannot be reused (empty table,
 * non-table). Must be header-inline: cross-TU, the call cost ate the
 * measured gain last time. */
static inline teptris_entry *
teptris_dom_table_probe_slot(const teptris_node *t, uint64_t hash,
                             const char *key, size_t key_len, size_t *slot_out)
{
    *slot_out = SIZE_MAX;
    if (t == NULL || t->kind != TEPTRIS_TABLE || t->as.table.idx_cap == 0) {
        return NULL;
    }
    size_t mask = t->as.table.idx_cap - 1;
    size_t slot = (size_t)hash & mask;
    while (t->as.table.index[slot] != 0) {
        uint32_t ei = t->as.table.index[slot] - 1;
        const teptris_entry *e = &t->as.table.entries[ei];
        if (e->hash == hash && e->key.len == key_len &&
            memcmp(e->key.ptr, key, key_len) == 0) {
            return (teptris_entry *)e;
        }
        slot = (slot + 1) & mask;
    }
    *slot_out = slot;
    return NULL;
}

/* Insert; the key must not already exist (caller checks). */
teptris_status teptris_dom_table_insert(teptris_document *doc, teptris_node *table,
                                        teptris_view key, teptris_node *value);
teptris_status teptris_dom_table_insert_h(teptris_document *doc,
                                          teptris_node *table, teptris_view key,
                                          uint64_t hash, teptris_node *value);
/* insert_h with the empty index slot pre-resolved by probe_slot
 * (SIZE_MAX = unresolved). A load-factor rebuild invalidates the
 * slot internally and falls back to a fresh probe. */
teptris_status teptris_dom_table_insert_slot(teptris_document *doc,
                                             teptris_node *table,
                                             teptris_view key, uint64_t hash,
                                             teptris_node *value, size_t slot);

teptris_status teptris_dom_array_push(teptris_document *doc, teptris_node *array,
                                      teptris_node *value);

/* Detach entry `entry_idx` from a table, keeping insertion order (the
 * remaining entries shift down and the hash index is rebuilt). The
 * detached value node stays alive in the arena — the CST reads its
 * marks. */
void teptris_dom_table_remove(teptris_document *doc, teptris_node *table,
                              size_t entry_idx);

/* Replace entry `entry_idx`'s key in place (the hash and probe index
 * are rebuilt). */
void teptris_dom_table_rekey(teptris_node *table, size_t entry_idx,
                             teptris_view key);

/* Remove element `index` from an array, keeping order. The detached
 * node stays alive in the arena. */
void teptris_dom_array_remove(teptris_node *array, size_t index);

#endif /* TEPTRIS_DOM_H */
