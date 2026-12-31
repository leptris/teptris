/* The concrete syntax tree (issue #252): parse -> edit -> emit with the
 * original bytes kept. The build links every statement of the source
 * (the shared statement scanner, stmts.c) to the DOM node it produced
 * and records each region's insertion anchor; the emit walks the
 * statement list, copies every unmodified byte verbatim and splices
 * only what a mutator (dom/mutate.c) marked:
 *
 *   NODE_CST_DIRTY   the value's bytes are replaced by the canonical
 *                    spelling of the new value (key, spacing, trailing
 *                    comment and line ending kept)
 *   NODE_CST_REMOVED the statement's whole line is dropped
 *   NODE_CST_FRESH   a new entry: `key = value` lines are inserted at
 *                    the end of the owning table's statement run
 *
 * Comments and blank lines are never statements of the DOM: they are
 * trivia between statements and survive as the verbatim bytes they
 * are. CRLF documents keep CRLF (fresh lines repeat the detected
 * ending). The marks are not consumed: emit_preserving is idempotent,
 * and the canonical emitter stays blind to them. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "teptris/dom/dom.h"
#include "teptris/edit/cst.h"
#include "teptris/edit/scan.h"
#include "teptris/emit/emit_shared.h"
#include "teptris/emit/emitter.h"
#include "teptris/parse/parse.h"
#include "teptris/teptris.h"

/* --------------------------------------------------------------- build -- */

/* Decode a dotted key path written in the source at [off, off+len)
 * with the parser's own key decoder (quoting and escapes exactly as
 * the parse read them). Parts are views into the source or into arena
 * copies; valid until the document is freed. */
static teptris_status cst_decode_path(teptris_document* doc, const char* text, size_t len,
                                      teptris_view** parts, size_t* count) {
    teptris_parser ps;
    memset(&ps, 0, sizeof(ps));
    ps.doc = doc;
    ps.src = text;
    ps.p = text;
    ps.end = text + len;
    ps.max_depth = doc->max_depth ? doc->max_depth : 512;
    ps.flags = doc->flags;
    /* the parts array itself must outlive this frame: the scan callback
     * keeps it until the lookup finishes. Allocate it in the document's
     * arena like every other document-reachable allocation (a stack
     * scratch here is a stack-use-after-return: the callback runs after
     * this frame has popped). */
    teptris_view* sbuf = teptris_arena_alloc(&doc->arena, 8 * sizeof(teptris_view));
    if (sbuf == NULL) {
        return TEPTRIS_ERR_ALLOC;
    }
    teptris_status st = teptris_parse_key_path(&ps, sbuf, 8, parts, count);
    if (st != TEPTRIS_OK) {
        return st;
    }
    st = tep_skip_ws(&ps);
    if (st == TEPTRIS_OK && ps.p != ps.end) {
        return TEPTRIS_ERR_SYNTAX;
    }
    return st;
}

/* Walk n components down from table t; an array of tables resolves to
 * its last element (the open one). NULL when the path does not exist. */
static const teptris_node* cst_descend(const teptris_node* t, const teptris_view* parts, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (t == NULL || t->kind != TEPTRIS_TABLE) {
            return NULL;
        }
        if (parts[i].ptr == NULL) {
            return NULL;
        }
        const teptris_entry* e = teptris_dom_table_find(t, parts[i].ptr, parts[i].len);
        if (e == NULL) {
            return NULL;
        }
        const teptris_node* v = e->value;
        if (v->kind == TEPTRIS_ARRAY) {
            if (!(v->flags & ARR_AOT) || v->as.array.len == 0) {
                return NULL;
            }
            t = v->as.array.items[v->as.array.len - 1];
            if (t->kind != TEPTRIS_TABLE) {
                return NULL;
            }
            continue;
        }
        if (v->kind != TEPTRIS_TABLE) {
            return NULL;
        }
        t = v;
    }
    return t;
}

/* offset just past the last unquoted '.' of a key text, ws included */
static size_t cst_prefix_end(const char* src, size_t key_start, size_t key_end) {
    int inq = 0;
    char qc = 0;
    size_t last = SIZE_MAX;
    for (size_t i = key_start; i < key_end; i++) {
        char c = src[i];
        if (inq) {
            if (qc == '"' && c == '\\' && i + 1 < key_end) {
                i++;
                continue;
            }
            if (c == qc) {
                inq = 0;
            }
            continue;
        }
        if (c == '\'' || c == '"') {
            inq = 1;
            qc = c;
            continue;
        }
        if (c == '.') {
            last = i;
        }
    }
    if (last == SIZE_MAX) {
        return 0;
    }
    last++;
    while (last < key_end && edit_is_ws(src[last])) {
        last++;
    }
    return last;
}

/* offset of the last component of a key text: just past the last
 * unquoted '.' (ws included), or key_start for a single component */
static size_t cst_last_comp_start(const char* src, size_t key_start, size_t key_end) {
    int inq = 0;
    char qc = 0;
    size_t last = SIZE_MAX;
    for (size_t i = key_start; i < key_end; i++) {
        char c = src[i];
        if (inq) {
            if (qc == '"' && c == '\\' && i + 1 < key_end) {
                i++;
                continue;
            }
            if (c == qc) {
                inq = 0;
            }
            continue;
        }
        if (c == '\'' || c == '"') {
            inq = 1;
            qc = c;
            continue;
        }
        if (c == '.') {
            last = i;
        }
    }
    if (last == SIZE_MAX) {
        return key_start;
    }
    last++;
    while (last < key_end && edit_is_ws(src[last])) {
        last++;
    }
    return last;
}

static int cst_count_cb(void* ctx, const edit_stmt* st) {
    (void)st;
    (*(size_t*)ctx)++;
    return 0;
}

/* [[array-of-tables]] headers resolve in source order: the k-th header
 * of one array opens its k-th element, so the build counts how many
 * elements each array has gained so far (the parser's own rule). */
typedef struct cst_aot_count {
    const teptris_node* arr;
    size_t seen;
} cst_aot_count;

typedef struct cst_link_ctx {
    teptris_document* doc;
    struct teptris_cst* cst;
    uint32_t region;
    int saw_header;
    size_t bom;
    cst_aot_count* aots;
    size_t aot_n, aot_cap;
} cst_link_ctx;

static size_t aot_seen(cst_link_ctx* c, const teptris_node* arr, int bump) {
    for (size_t i = 0; i < c->aot_n; i++) {
        if (c->aots[i].arr == arr) {
            size_t n = c->aots[i].seen;
            c->aots[i].seen += (size_t)bump;
            return n;
        }
    }
    if (c->aot_n == c->aot_cap) {
        size_t nc = c->aot_cap ? c->aot_cap * 2 : 8;
        cst_aot_count* nv = realloc(c->aots, nc * sizeof(*nv));
        if (nv == NULL) {
            return 0;
        }
        c->aots = nv;
        c->aot_cap = nc;
    }
    c->aots[c->aot_n].arr = arr;
    c->aots[c->aot_n].seen = (size_t)bump;
    c->aot_n++;
    return 0;
}

/* resolve a header path from the root: an intermediate array of tables
 * resolves to its OPEN element (the last one so far), and the final
 * component of an [[..]] header to the element that header creates */
static const teptris_node* cst_walk_header(cst_link_ctx* c, const teptris_view* parts, size_t count,
                                           int is_aot) {
    const teptris_node* t = c->doc->root;
    for (size_t i = 0; i < count; i++) {
        if (t == NULL || t->kind != TEPTRIS_TABLE) {
            return NULL;
        }
        if (parts[i].ptr == NULL) {
            return NULL;
        }
        const teptris_entry* e = teptris_dom_table_find(t, parts[i].ptr, parts[i].len);
        if (e == NULL) {
            return NULL;
        }
        const teptris_node* v = e->value;
        if (v->kind == TEPTRIS_ARRAY) {
            if (!(v->flags & ARR_AOT) || v->as.array.len == 0) {
                return NULL;
            }
            size_t idx;
            if (i + 1 == count && is_aot) {
                idx = aot_seen(c, v, 1); /* this header's element */
            } else {
                idx = aot_seen(c, v, 0); /* the open element */
                if (idx > 0) {
                    idx--;
                }
            }
            if (idx >= v->as.array.len) {
                return NULL;
            }
            t = v->as.array.items[idx];
            if (t->kind != TEPTRIS_TABLE) {
                return NULL;
            }
            continue;
        }
        if (v->kind != TEPTRIS_TABLE) {
            return NULL;
        }
        t = v;
    }
    return t;
}

static int cst_link_cb(void* ctxp, const edit_stmt* st) {
    cst_link_ctx* c = ctxp;
    struct teptris_cst* cst = c->cst;
    const char* src = c->doc->src;
    teptris_cst_stmt cs;
    memset(&cs, 0, sizeof(cs));
    cs.kind = st->kind;
    cs.region = c->region;
    cs.start = st->start;
    cs.end = st->end;
    cs.line_start = st->line_start;
    cs.line_end = st->line_end;
    cs.value_start = st->value_start;
    cs.value_end = st->value_end;
    cs.key_start = st->key_start;
    cs.key_end = st->key_end;

    if (st->kind == TEPTRIS_SPAN_TABLE || st->kind == TEPTRIS_SPAN_TABLE_ARRAY) {
        if (!c->saw_header) {
            /* the root region's insertion anchor when the root has no
             * statement of its own: the first header's line start (or
             * the input end for a header-less document) */
            c->saw_header = 1;
            size_t ls = st->line_start;
            if (ls < c->bom) {
                ls = c->bom;
            }
            cst->regions[0].base = ls;
        }
        uint32_t r = (uint32_t)cst->region_count++;
        cst->regions[r].table = NULL;
        cst->regions[r].first = cst->count;
        cst->regions[r].base = st->line_end;
        cs.region = r;

        teptris_view* parts = NULL;
        size_t count = 0;
        if (cst_decode_path(c->doc, src + st->key_start, st->key_end - st->key_start, &parts,
                            &count) == TEPTRIS_OK) {
            const teptris_node* tbl = cst_walk_header(c, parts, count, st->is_aot);
            cst->regions[r].table = tbl;
            cs.owner = tbl;
            cs.value = tbl;
        }
        cst->stmts[cst->count++] = cs;
        c->region = r;
        return 0;
    }

    if (st->kind == TEPTRIS_SPAN_KEYVALUE) {
        teptris_view* parts = NULL;
        size_t count = 0;
        if (cst_decode_path(c->doc, src + st->key_start, st->key_end - st->key_start, &parts,
                            &count) == TEPTRIS_OK &&
            count > 0 && parts[count - 1].ptr != NULL) {
            cs.key_name = parts[count - 1];
            cs.last_key_start = cst_last_comp_start(src, st->key_start, st->key_end);
            const teptris_node* owner =
                cst_descend(cst->regions[c->region].table, parts, count - 1);
            const teptris_entry* e =
                (owner != NULL)
                    ? teptris_dom_table_find(owner, parts[count - 1].ptr, parts[count - 1].len)
                    : NULL;
            if (e != NULL) {
                cs.owner = owner;
                cs.value = e->value;
                if (count > 1) {
                    cs.prefix_end = cst_prefix_end(src, st->key_start, st->key_end);
                }
            }
        }
    }
    cst->stmts[cst->count++] = cs;
    return 0;
}

teptris_status teptris_cst_build(teptris_document* doc) {
    if (doc == NULL || doc->src == NULL || doc->root == NULL) {
        return TEPTRIS_ERR_STATE;
    }
    if (doc->cst != NULL) {
        return TEPTRIS_OK; /* idempotent */
    }
    struct teptris_cst* cst = teptris_arena_alloc(&doc->arena, sizeof(*cst));
    if (cst == NULL) {
        return TEPTRIS_ERR_ALLOC;
    }
    memset(cst, 0, sizeof(*cst));
    const char* nl = memchr(doc->src, '\n', doc->src_len);
    cst->crlf = (char)(nl != NULL && nl > doc->src && nl[-1] == '\r');

    /* the build decodes key paths through the parser, whose error
     * reporter writes doc->err: keep the document's own verdict */
    teptris_error save = doc->err;
    char msg[sizeof(doc->err_msg)];
    memcpy(msg, doc->err_msg, sizeof(msg));

    size_t n = 0;
    edit_scan_statements(doc->src, doc->src_len, cst_count_cb, &n);
    cst->stmts = teptris_arena_alloc(&doc->arena, (n + 1) * sizeof(*cst->stmts));
    cst->regions = teptris_arena_alloc(&doc->arena, (n + 2) * sizeof(*cst->regions));
    if (cst->stmts == NULL || cst->regions == NULL) {
        doc->err = save;
        memcpy(doc->err_msg, msg, sizeof(msg));
        doc->err.message = doc->err_msg;
        return TEPTRIS_ERR_ALLOC;
    }
    cst->regions[0].table = doc->root;
    cst->regions[0].first = 0;
    cst->regions[0].base = doc->src_len;
    cst->region_count = 1;

    cst_link_ctx c;
    memset(&c, 0, sizeof(c));
    c.doc = doc;
    c.cst = cst;
    c.bom = (doc->src_len >= 3 && (unsigned char)doc->src[0] == 0xEF &&
             (unsigned char)doc->src[1] == 0xBB && (unsigned char)doc->src[2] == 0xBF)
                ? 3
                : 0;
    edit_scan_statements(doc->src, doc->src_len, cst_link_cb, &c);
    free(c.aots);

    doc->err = save;
    memcpy(doc->err_msg, msg, sizeof(msg));
    doc->err.message = doc->err_msg;
    doc->cst = cst;
    return TEPTRIS_OK;
}

/* ---------------------------------------------------------------- emit -- */

/* Dirty propagation: a change anywhere in a subtree re-emits the
 * statement whose value encloses it (an inline table or array). Every
 * marked node also carries DIRTY, which section tables and the root
 * ignore. */
/* value node -> (entry, owning table) index for the rename check
 * below: the entry that holds value v in table `owner`, or NULL (rename
 * detection: the statement was linked before the DOM key changed).
 *
 * Built once per emit. The direct scan over the owner table's entries
 * was O(table size) per keyvalue statement — O(n^2) for a document
 * with tens of thousands of keys in one table: the 452 KB
 * datetime_heavy fuzz seed (16,181 keys) spent 6.3 s under ASan/UBSan
 * against a 3.7 ms parse (fuzz_cst timeout). */
typedef struct cst_entry_slot {
    const teptris_node* value;
    const teptris_entry* entry;
    const teptris_node* owner;
} cst_entry_slot;

typedef struct cst_entry_index {
    cst_entry_slot* slots;
    size_t cap; /* power of two; NULL value = empty */
} cst_entry_index;

static size_t cst_index_hash(const teptris_node* v, size_t mask) {
    uint64_t x = (uint64_t)(uintptr_t)v;
    x ^= x >> 33;
    x *= 0xff51afd7ed558ccdULL;
    x ^= x >> 33;
    return (size_t)x & mask;
}

static size_t cst_index_count(const teptris_node* n) {
    size_t total = 0;
    if (n == NULL) {
        return 0;
    }
    if (n->kind == TEPTRIS_TABLE) {
        for (size_t i = 0; i < n->as.table.len; i++) {
            total += 1 + cst_index_count(n->as.table.entries[i].value);
        }
    } else if (n->kind == TEPTRIS_ARRAY) {
        for (size_t i = 0; i < n->as.array.len; i++) {
            total += cst_index_count(n->as.array.items[i]);
        }
    }
    return total;
}

static void cst_index_walk(cst_entry_index* ix, const teptris_node* n) {
    if (n == NULL) {
        return;
    }
    if (n->kind == TEPTRIS_TABLE) {
        for (size_t i = 0; i < n->as.table.len; i++) {
            const teptris_entry* e = &n->as.table.entries[i];
            size_t mask = ix->cap - 1;
            size_t slot = cst_index_hash(e->value, mask);
            while (ix->slots[slot].value != NULL) {
                slot = (slot + 1) & mask;
            }
            ix->slots[slot].value = e->value;
            ix->slots[slot].entry = e;
            ix->slots[slot].owner = n;
            cst_index_walk(ix, e->value);
        }
    } else if (n->kind == TEPTRIS_ARRAY) {
        for (size_t i = 0; i < n->as.array.len; i++) {
            cst_index_walk(ix, n->as.array.items[i]);
        }
    }
}

static int cst_entry_index_build(cst_entry_index* ix, const teptris_node* root) {
    memset(ix, 0, sizeof(*ix));
    size_t count = cst_index_count(root);
    if (count == 0) {
        return 1;
    }
    size_t cap = 16;
    while (cap < count * 2) {
        cap <<= 1;
    }
    ix->slots = calloc(cap, sizeof(*ix->slots));
    if (ix->slots == NULL) {
        return 0;
    }
    ix->cap = cap;
    cst_index_walk(ix, root);
    return 1;
}

static void cst_entry_index_free(cst_entry_index* ix) {
    free(ix->slots);
    ix->slots = NULL;
    ix->cap = 0;
}

static const teptris_entry* cst_entry_of_value(const cst_entry_index* ix,
                                               const teptris_node* owner,
                                               const teptris_node* v) {
    if (ix->cap == 0 || owner == NULL || owner->kind != TEPTRIS_TABLE || v == NULL) {
        return NULL;
    }
    size_t mask = ix->cap - 1;
    size_t slot = cst_index_hash(v, mask);
    while (ix->slots[slot].value != NULL) {
        if (ix->slots[slot].value == v) {
            return ix->slots[slot].owner == owner ? ix->slots[slot].entry : NULL;
        }
        slot = (slot + 1) & mask;
    }
    return NULL;
}

static int cst_mark(teptris_node* n) {
    int marked = (n->flags & (NODE_CST_DIRTY | NODE_CST_REMOVED | NODE_CST_FRESH)) != 0;
    if (n->kind == TEPTRIS_TABLE) {
        for (size_t i = 0; i < n->as.table.len; i++) {
            if (cst_mark(n->as.table.entries[i].value)) {
                marked = 1;
            }
        }
    } else if (n->kind == TEPTRIS_ARRAY) {
        for (size_t i = 0; i < n->as.array.len; i++) {
            if (cst_mark(n->as.array.items[i])) {
                marked = 1;
            }
        }
    }
    if (marked) {
        n->flags |= NODE_CST_DIRTY;
    }
    return marked;
}

typedef struct cst_fresh {
    const teptris_node* owner; /* the table holding the fresh entry */
    teptris_view key;
    const teptris_node* value;
    int placed;
} cst_fresh;

typedef struct cst_edit {
    size_t start;
    size_t end; /* [start, end) replaced (text != NULL) or deleted */
    char* text; /* malloc'd replacement; NULL = pure delete */
    size_t text_len;
} cst_edit;

typedef struct cst_emit_ctx {
    const teptris_document* doc;
    struct teptris_cst* cst;
    cst_edit* ed;
    size_t ed_n, ed_cap;
    cst_fresh* fl;
    size_t fl_n, fl_cap;
    int oom;
} cst_emit_ctx;

static void ed_push(cst_emit_ctx* ec, size_t start, size_t end, char* text, size_t text_len) {
    if (ec->oom) {
        free(text);
        return;
    }
    if (ec->ed_n == ec->ed_cap) {
        size_t nc = ec->ed_cap ? ec->ed_cap * 2 : 16;
        cst_edit* nv = realloc(ec->ed, nc * sizeof(*nv));
        if (nv == NULL) {
            ec->oom = 1;
            free(text);
            return;
        }
        ec->ed = nv;
        ec->ed_cap = nc;
    }
    ec->ed[ec->ed_n].start = start;
    ec->ed[ec->ed_n].end = end;
    ec->ed[ec->ed_n].text = text;
    ec->ed[ec->ed_n].text_len = text_len;
    ec->ed_n++;
}

static void collect_fresh(teptris_node* n, cst_emit_ctx* ec) {
    if (ec->oom) {
        return;
    }
    if (n->kind == TEPTRIS_TABLE) {
        for (size_t i = 0; i < n->as.table.len; i++) {
            teptris_node* v = n->as.table.entries[i].value;
            if (v->flags & NODE_CST_FRESH) {
                if (ec->fl_n == ec->fl_cap) {
                    size_t nc = ec->fl_cap ? ec->fl_cap * 2 : 8;
                    cst_fresh* nv = realloc(ec->fl, nc * sizeof(*nv));
                    if (nv == NULL) {
                        ec->oom = 1;
                        return;
                    }
                    ec->fl = nv;
                    ec->fl_cap = nc;
                }
                ec->fl[ec->fl_n].owner = n;
                ec->fl[ec->fl_n].key = n->as.table.entries[i].key;
                ec->fl[ec->fl_n].value = v;
                ec->fl[ec->fl_n].placed = 0;
                ec->fl_n++;
            }
            collect_fresh(v, ec);
        }
    } else if (n->kind == TEPTRIS_ARRAY) {
        for (size_t i = 0; i < n->as.array.len; i++) {
            collect_fresh(n->as.array.items[i], ec);
        }
    }
}

/* last KEYVALUE statement of `owner` in region [first, end_idx) */
static const teptris_cst_stmt* owner_last_stmt(const cst_emit_ctx* ec, size_t first, size_t end_idx,
                                               const teptris_node* owner) {
    const teptris_cst_stmt* last = NULL;
    for (size_t i = first; i < end_idx; i++) {
        const teptris_cst_stmt* st = &ec->cst->stmts[i];
        if (st->kind == TEPTRIS_SPAN_KEYVALUE && st->owner == owner) {
            last = st;
        }
    }
    return last;
}

/* splice the fresh entries owned by `owner` at `anchor`; prefix_stmt's
 * key prefix (a dotted key's leading components) is repeated so the
 * new line lands in the same table */
static void emit_fresh_for(cst_emit_ctx* ec, const teptris_node* owner, size_t anchor,
                           const teptris_cst_stmt* prefix_stmt) {
    ebuf tb = {0};
    int any = 0;
    for (size_t i = 0; i < ec->fl_n; i++) {
        cst_fresh* f = &ec->fl[i];
        if (f->placed || f->owner != owner) {
            continue;
        }
        if (!any && prefix_stmt != NULL && prefix_stmt->prefix_end > prefix_stmt->key_start) {
            eb_put(&tb, ec->doc->src + prefix_stmt->key_start,
                   prefix_stmt->prefix_end - prefix_stmt->key_start);
        }
        any = 1;
        f->placed = 1;
        emit_key(&tb, f->key, TEPTRIS_STRING_STYLE_LITERAL);
        eb_str(&tb, " = ");
        teptris_emit_value_into(&tb, f->value, TEPTRIS_STRING_STYLE_LITERAL);
        eb_put(&tb, ec->cst->crlf ? "\r\n" : "\n", ec->cst->crlf ? 2 : 1);
    }
    if (!any) {
        free(tb.p);
        return;
    }
    if (tb.st != TEPTRIS_OK) {
        free(tb.p);
        ec->oom = 1;
        return;
    }
    const char* eol = ec->cst->crlf ? "\r\n" : "\n";
    size_t eol_len = ec->cst->crlf ? 2 : 1;
    const char* src = ec->doc->src;
    int lead = (anchor > 0 && src[anchor - 1] != '\n');
    size_t tlen = tb.len + (lead ? eol_len : 0);
    char* text = malloc(tlen);
    if (text == NULL) {
        free(tb.p);
        ec->oom = 1;
        return;
    }
    size_t off = 0;
    if (lead) {
        memcpy(text, eol, eol_len);
        off = eol_len;
    }
    memcpy(text + off, tb.p, tb.len);
    free(tb.p);
    ed_push(ec, anchor, anchor, text, tlen);
}

static void close_region(cst_emit_ctx* ec, uint32_t r, size_t end_idx) {
    if (ec->fl_n == 0 || ec->oom) {
        return;
    }
    const teptris_cst_region* rg = &ec->cst->regions[r];
    /* the region's own table: after its last own statement, else the
     * header line end (root: the first header's line start / input end) */
    if (rg->table != NULL) {
        const teptris_cst_stmt* last = owner_last_stmt(ec, rg->first, end_idx, rg->table);
        emit_fresh_for(ec, rg->table, last ? last->line_end : rg->base, last);
    }
    /* dotted-key intermediate tables: they own statements in this
     * region but no header, so the fresh line repeats their key prefix
     * right after their last statement */
    for (size_t i = rg->first; i < end_idx; i++) {
        const teptris_cst_stmt* st = &ec->cst->stmts[i];
        if (st->kind != TEPTRIS_SPAN_KEYVALUE || st->owner == NULL || st->owner == rg->table) {
            continue;
        }
        int seen = 0;
        for (size_t j = rg->first; j < i; j++) {
            if (ec->cst->stmts[j].kind == TEPTRIS_SPAN_KEYVALUE &&
                ec->cst->stmts[j].owner == st->owner) {
                seen = 1;
                break;
            }
        }
        if (seen) {
            continue;
        }
        const teptris_cst_stmt* last = owner_last_stmt(ec, rg->first, end_idx, st->owner);
        if (last != NULL) {
            emit_fresh_for(ec, st->owner, last->line_end, last);
        }
    }
}

static int edit_cmp(const void* a, const void* b) {
    const cst_edit* ea = a;
    const cst_edit* eb = b;
    if (ea->start != eb->start) {
        return ea->start < eb->start ? -1 : 1;
    }
    /* at one offset, a pure insert lands AFTER a replacement so the
     * replaced bytes are dropped before the new text arrives */
    int ia = (ea->start == ea->end);
    int ib = (eb->start == eb->end);
    return ia - ib;
}

teptris_status teptris_document_emit_preserving(const teptris_document* doc, char** buf,
                                                size_t* len) {
    return teptris_cst_emit(doc, buf, len);
}

teptris_status teptris_cst_emit(const teptris_document* doc, char** buf, size_t* len) {
    if (doc == NULL || doc->root == NULL || buf == NULL || len == NULL) {
        return TEPTRIS_ERR_ARG;
    }
    if (doc->src == NULL) {
        return TEPTRIS_ERR_STATE; /* builder document: no source bytes */
    }
    teptris_document* d = (teptris_document*)doc;
    if (d->cst == NULL) {
        teptris_status st = teptris_cst_build(d);
        if (st != TEPTRIS_OK) {
            return st;
        }
    }
    struct teptris_cst* cst = d->cst;
    cst_mark(d->root);

    cst_emit_ctx ec;
    memset(&ec, 0, sizeof(ec));
    ec.doc = doc;
    ec.cst = cst;
    collect_fresh(d->root, &ec);
    if (ec.oom) {
        free(ec.fl);
        return TEPTRIS_ERR_ALLOC;
    }
    cst_entry_index eix;
    if (!cst_entry_index_build(&eix, d->root)) {
        free(ec.fl);
        return TEPTRIS_ERR_ALLOC;
    }

    uint32_t cur = 0;
    for (size_t i = 0; i < cst->count && !ec.oom; i++) {
        const teptris_cst_stmt* st = &cst->stmts[i];
        if (st->kind == TEPTRIS_SPAN_TABLE || st->kind == TEPTRIS_SPAN_TABLE_ARRAY) {
            close_region(&ec, cur, i);
            cur = st->region;
            if (st->value != NULL && (st->value->flags & NODE_CST_REMOVED)) {
                ed_push(&ec, st->line_start, st->line_end, NULL, 0);
            }
            continue;
        }
        if (st->kind != TEPTRIS_SPAN_KEYVALUE) {
            continue;
        }
        if ((st->value != NULL && (st->value->flags & NODE_CST_REMOVED)) ||
            (st->owner != NULL && (st->owner->flags & NODE_CST_REMOVED))) {
            ed_push(&ec, st->line_start, st->line_end, NULL, 0);
            continue;
        }
        const teptris_node* v = st->value;
        if (v == NULL) {
            continue;
        }
        /* a key renamed in the DOM: splice the canonical spelling of
         * the entry's current key over the source's last key
         * component, keeping spacing, the value and the comment */
        const teptris_entry* ke = cst_entry_of_value(&eix, st->owner, v);
        if (ke != NULL &&
            (ke->key.len != st->key_name.len ||
             (ke->key.len > 0 && memcmp(ke->key.ptr, st->key_name.ptr, ke->key.len) != 0))) {
            ebuf kb = {0};
            emit_key(&kb, ke->key, TEPTRIS_STRING_STYLE_LITERAL);
            if (kb.st != TEPTRIS_OK) {
                free(kb.p);
                ec.oom = 1;
                break;
            }
            ed_push(&ec, st->last_key_start, st->key_end, kb.p, kb.len);
        }
        if (v->flags & NODE_CST_DIRTY) {
            ebuf vb = {0};
            teptris_emit_value_into(&vb, v, TEPTRIS_STRING_STYLE_LITERAL);
            if (vb.st != TEPTRIS_OK) {
                free(vb.p);
                ec.oom = 1;
                break;
            }
            ed_push(&ec, st->value_start, st->value_end, vb.p, vb.len);
        }
    }
    if (!ec.oom) {
        close_region(&ec, cur, cst->count);
    }
    if (ec.oom) {
        for (size_t i = 0; i < ec.ed_n; i++) {
            free(ec.ed[i].text);
        }
        free(ec.ed);
        free(ec.fl);
        cst_entry_index_free(&eix);
        return TEPTRIS_ERR_ALLOC;
    }

    /* every fresh entry must land somewhere: either the owner is a
     * region owner / has statements (placed above), or it sits inside
     * an inline table whose enclosing statement re-emits wholesale */
    int unplaced = 0;
    for (size_t i = 0; i < ec.fl_n; i++) {
        const cst_fresh* f = &ec.fl[i];
        if (f->placed) {
            continue;
        }
        if (f->owner->kind == TEPTRIS_TABLE && (f->owner->flags & TBL_INLINE)) {
            continue;
        }
        unplaced = 1;
        break;
    }
    if (unplaced) {
        for (size_t i = 0; i < ec.ed_n; i++) {
            free(ec.ed[i].text);
        }
        free(ec.ed);
        free(ec.fl);
        cst_entry_index_free(&eix);
        return TEPTRIS_ERR_STATE; /* no place to put the new key */
    }

    if (ec.ed_n > 1) {
        qsort(ec.ed, ec.ed_n, sizeof(*ec.ed), edit_cmp);
    }
    /* apply: copy the source verbatim between edits, splice the text */
    size_t total = doc->src_len;
    for (size_t i = 0; i < ec.ed_n; i++) {
        total -= ec.ed[i].end - ec.ed[i].start;
        total += ec.ed[i].text_len;
    }
    char* out = malloc(total + 1);
    if (out == NULL) {
        for (size_t i = 0; i < ec.ed_n; i++) {
            free(ec.ed[i].text);
        }
        free(ec.ed);
        free(ec.fl);
        cst_entry_index_free(&eix);
        return TEPTRIS_ERR_ALLOC;
    }
    size_t copied = 0, pos = 0;
    for (size_t i = 0; i < ec.ed_n; i++) {
        const cst_edit* e = &ec.ed[i];
        /* the cursor never moves back: edits are built disjoint, and a
         * touch at the same offset keeps the earlier one's extent */
        size_t from = (e->start > copied) ? e->start : copied;
        if (from > copied) {
            memcpy(out + pos, doc->src + copied, from - copied);
            pos += from - copied;
        }
        if (e->text != NULL) {
            memcpy(out + pos, e->text, e->text_len);
            pos += e->text_len;
            free(e->text);
        }
        copied = (e->end > from) ? e->end : from;
    }
    if (doc->src_len > copied) {
        memcpy(out + pos, doc->src + copied, doc->src_len - copied);
        pos += doc->src_len - copied;
    }
    free(ec.ed);
    free(ec.fl);
    cst_entry_index_free(&eix);
    out[pos] = '\0';
    *buf = out;
    *len = pos;
    return TEPTRIS_OK;
}
