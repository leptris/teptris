/* libFuzzer harness for the concrete syntax tree path (issue #252):
 * the input is sliced into a source document, a key and a value text.
 * The invariants: an UNMUTATED document round-trips byte-for-byte
 * through teptris_document_emit_preserving; every mutator either
 * takes (and the document stays consistent) or rejects; a successful
 * preserving emit hands back exactly one buffer of the reported length
 * that parses back as TOML, and a second emit writes the same bytes;
 * every other status hands back nothing. The source map of the same
 * input is walked through every accessor. Memory safety under
 * ASan/UBSan (including stack-use-after-return: the CST build hands
 * decoded key paths across the statement scanner) is the contract; the
 * unit suite and toml-test own semantics. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "teptris/teptris.h"

static size_t copy_token(char *dst, size_t cap, const uint8_t *src, size_t len)
{
    size_t n = len < cap - 1 ? len : cap - 1;
    size_t i = 0;
    for (; i < n && src[i] != 0; i++) {
        dst[i] = (char)src[i];
    }
    dst[i] = '\0';
    return i;
}

/* a key the emitter can always spell as a bare key: the fuzz bytes
 * filtered to [A-Za-z0-9_-], "k" when nothing survives. (A raw-byte
 * key would make "the output parses" a statement about the fuzz input
 * rather than about the CST.) */
static size_t bare_key(char *dst, size_t cap, const uint8_t *src, size_t len)
{
    size_t n = 0;
    for (size_t i = 0; i < len && n + 1 < cap; i++) {
        uint8_t c = src[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '_' || c == '-') {
            dst[n++] = (char)c;
        }
    }
    if (n == 0) {
        dst[n++] = 'k';
    }
    dst[n] = '\0';
    return n;
}

/* deterministic pick: one entry of a table (may be a section — the
 * mutators reject those) */
static const teptris_node *pick_value(const teptris_node *t, uint8_t sel)
{
    size_t n = teptris_node_table_length(t);
    if (n == 0) {
        return NULL;
    }
    return teptris_node_table_at(t, sel % n, NULL);
}

/* deterministic pick: the first array value of a table, scanning from
 * a selector-chosen offset */
static const teptris_node *pick_array(const teptris_node *t, uint8_t sel)
{
    size_t n = teptris_node_table_length(t);
    for (size_t i = 0; i < n; i++) {
        const teptris_node *v = teptris_node_table_at(t, (i + sel) % n, NULL);
        if (v != NULL && teptris_node_kind(v) == TEPTRIS_ARRAY) {
            return v;
        }
    }
    return NULL;
}

/* deterministic pick: the first table value of a table, scanning from
 * a selector-chosen offset (explicit section, inline or dotted table —
 * the section remover rejects the ones that are not explicit sections) */
static const teptris_node *pick_table(const teptris_node *t, uint8_t sel)
{
    size_t n = teptris_node_table_length(t);
    for (size_t i = 0; i < n; i++) {
        const teptris_node *v = teptris_node_table_at(t, (i + sel) % n, NULL);
        if (v != NULL && teptris_node_kind(v) == TEPTRIS_TABLE) {
            return v;
        }
    }
    return NULL;
}

/* the output must parse: the CST never writes invalid TOML */
static void must_parse(const char *buf, size_t len, teptris_document *owner)
{
    teptris_document *back = NULL;
    if (teptris_parse(buf, len, NULL, &back) != TEPTRIS_OK) {
        teptris_document_free(back);
        teptris_document_free(owner);
        abort();
    }
    teptris_document_free(back);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if (size < 4 || size > (1u << 20)) return 0;

    uint8_t sel = data[0];
    const uint8_t *body = data + 1;
    size_t n = size - 1;
    /* source | key bytes | value bytes */
    size_t s1 = n / 2;
    size_t s2 = s1 + (n - s1) / 2;

    char key[40];
    size_t klen = bare_key(key, sizeof key, body + s1, s2 - s1);
    char raw[128];
    size_t rlen = copy_token(raw, sizeof raw, body + s2, n - s2);
    /* one valid spelling per selector, so the splice paths run */
    static const char *const spells[4] = {"1", "'s'", "[1, 2]", "{a = 1}"};
    const char *val = spells[sel & 3];
    size_t vlen = strlen(val);

    teptris_options opts;
    memset(&opts, 0, sizeof(opts));
    if (sel & 4) {
        opts.flags |= TEPTRIS_OPT_CST;
    }
    if (sel & 8) {
        opts.flags |= TEPTRIS_OPT_STRICT_TOML_1_0;
    }

    teptris_document *doc = NULL;
    teptris_status st = teptris_parse((const char *)body, s1, &opts, &doc);
    if (doc == NULL) {
        abort();
    }

    /* the source map of the same input (parsed or not), every accessor */
    teptris_sourcemap *m = teptris_document_sourcemap(doc);
    if (m != NULL) {
        size_t cnt = teptris_sourcemap_count(m);
        for (size_t i = 0; i < cnt && i < 64; i++) {
            teptris_span_entry e;
            if (teptris_sourcemap_get(m, i, &e) != TEPTRIS_OK) {
                abort();
            }
            if (e.kind == TEPTRIS_SPAN_KEYVALUE && e.key_len > 0 &&
                e.key_len < 256) {
                teptris_span_entry hit;
                /* the written path resolves to a statement or rejects */
                (void)teptris_sourcemap_find(m, e.key, e.key_len, &hit);
            }
        }
        teptris_span_entry hit;
        (void)teptris_sourcemap_find(m, key, klen, &hit);
        teptris_sourcemap_free(m);
    }

    /* path lookup and node spans (issue #259): arbitrary fuzz bytes as
     * the path resolve or reject cleanly, *out is NULL on failure, and a
     * resolved node's span (when it has a statement of its own) lies
     * inside the source */
    const teptris_node *hit = NULL;
    teptris_status lst = teptris_document_lookup(doc, raw, rlen, &hit);
    if (lst == TEPTRIS_OK) {
        if (hit == NULL) abort();
        size_t s = 0, e = 0;
        if (teptris_document_node_span(doc, hit, &s, &e) == TEPTRIS_OK &&
            (s > e || e > s1)) {
            abort();
        }
    } else if (hit != NULL) {
        abort();
    }
    hit = NULL;
    lst = teptris_document_lookup(doc, key, klen, &hit);
    if (lst == TEPTRIS_OK) {
        if (hit == NULL) abort();
    } else if (hit != NULL ||
               (lst != TEPTRIS_ERR_STATE && lst != TEPTRIS_ERR_ALLOC)) {
        abort(); /* a bare key is always a well-formed path */
    }

    if (st != TEPTRIS_OK) {
        teptris_document_free(doc);
        return 0;
    }

    /* the preservation contract: nothing touched, nothing changes */
    char *out = NULL;
    size_t out_len = 0;
    if (teptris_document_emit_preserving(doc, &out, &out_len) != TEPTRIS_OK ||
        out == NULL || out_len != s1 || memcmp(out, body, s1) != 0) {
        free(out);
        teptris_document_free(doc);
        abort();
    }
    free(out);

    /* every mutator: accept (document stays consistent) or reject */
    const teptris_node *root = teptris_document_root(doc);
    if (root != NULL) {
        /* node_lookup starts at the root and at a table/array member;
         * an empty path returns the starting node itself, a scalar
         * starting node is ERR_ARG, and the root never has a span */
        const teptris_node *sub = NULL;
        teptris_status ns = teptris_node_lookup(root, raw, rlen, &sub);
        if (ns == TEPTRIS_OK) {
            if (sub == NULL) abort();
            size_t s = 0, e = 0;
            if (teptris_document_node_span(doc, sub, &s, &e) == TEPTRIS_OK &&
                (s > e || e > s1)) {
                abort();
            }
        } else if (sub != NULL) {
            abort();
        }
        const teptris_node *pick = pick_value(root, sel);
        if (pick != NULL) {
            teptris_kind k = teptris_node_kind(pick);
            sub = pick;
            ns = teptris_node_lookup(pick, "", 0, &sub);
            if (k == TEPTRIS_TABLE || k == TEPTRIS_ARRAY) {
                if (ns != TEPTRIS_OK || sub != pick) abort();
                sub = NULL;
                if (teptris_node_lookup(pick, raw, rlen, &sub) ==
                    TEPTRIS_OK) {
                    if (sub == NULL) abort();
                } else if (sub != NULL) {
                    abort();
                }
            } else if (ns != TEPTRIS_ERR_ARG || sub != NULL) {
                abort();
            }
            size_t s = 1, e = 1;
            teptris_status ss = teptris_document_node_span(doc, pick, &s, &e);
            if (ss == TEPTRIS_OK) {
                if (!(s <= e && e <= s1)) abort();
            } else if (ss != TEPTRIS_ERR_STATE && ss != TEPTRIS_ERR_ALLOC) {
                abort();
            }
        }
        size_t rs = 1, re = 1;
        if (teptris_document_node_span(doc, root, &rs, &re) !=
                TEPTRIS_ERR_STATE ||
            rs != 0 || re != 0) {
            abort();
        }
        const teptris_node *v = pick_value(root, sel);
        if (v != NULL) {
            (void)teptris_node_set_value(doc, v, val, vlen);
            if (rlen > 0) {
                (void)teptris_node_set_value(doc, v, raw, rlen);
            }
        }
        (void)teptris_node_table_set_value(doc, root, key, klen, val, vlen);
        if (rlen > 0) {
            (void)teptris_node_table_set_value(doc, root, key, klen, raw,
                                               rlen);
        }
        const teptris_node *arr = pick_array(root, (uint8_t)(sel >> 2));
        if (arr != NULL) {
            (void)teptris_node_array_append(doc, arr, val, vlen);
        }
        (void)teptris_node_table_remove(doc, root, key, klen);

        /* rename and section removal (issue #260): arbitrary new-key
         * bytes, a well-formed bare new key, and removal of a table
         * pick (the mutators accept or reject; the emit checks below
         * still require valid, idempotent output) */
        char newkey[40];
        size_t nklen =
            bare_key(newkey, sizeof newkey, (const uint8_t *)raw, rlen);
        (void)teptris_node_table_rename_key(doc, root, key, klen, raw, rlen);
        (void)teptris_node_table_rename_key(doc, root, key, klen, key, klen);
        (void)teptris_node_table_rename_key(doc, root, key, klen, newkey,
                                            nklen);
        const teptris_node *tbl = pick_table(root, (uint8_t)(sel >> 3));
        if (tbl != NULL) {
            (void)teptris_node_table_rename_key(doc, tbl, key, klen, newkey,
                                                nklen);
            (void)teptris_document_table_remove(doc, tbl);
        }
        /* an array-of-tables array node removes its whole [[..]] section
         * (a plain array is rejected) */
        const teptris_node *aot = pick_array(root, (uint8_t)(sel >> 4));
        if (aot != NULL) {
            (void)teptris_document_table_remove(doc, aot);
        }
    }

    /* a successful splice parses and is idempotent; a rejection hands
     * back nothing */
    out = NULL;
    teptris_status pst = teptris_document_emit_preserving(doc, &out, &out_len);
    if (pst == TEPTRIS_OK) {
        if (out == NULL) {
            abort();
        }
        /* out_len may be 0: a document whose every statement was
         * removed, or an empty source, emits nothing */
        must_parse(out, out_len, doc);
        char *out2 = NULL;
        size_t out2_len = 0;
        if (teptris_document_emit_preserving(doc, &out2, &out2_len) ==
            TEPTRIS_OK) {
            if (out2_len != out_len || memcmp(out2, out, out_len) != 0) {
                free(out2);
                free(out);
                teptris_document_free(doc);
                abort();
            }
        }
        free(out2);
    } else if (out != NULL) {
        abort();
    }
    free(out);

    /* the canonical emitter sees the same mutated DOM */
    char *can = NULL;
    size_t can_len = 0;
    if (teptris_document_emit(doc, &can, &can_len) == TEPTRIS_OK) {
        if (can == NULL) {
            abort();
        }
        must_parse(can, can_len, doc); /* an emptied document emits "" */
    }
    free(can);

    teptris_document_free(doc);
    return 0;
}
