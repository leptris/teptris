/* Engine-owned path lookup and node statement spans (issue #259).
 *
 * One path grammar serves every binding's get(path) / span(path) and the
 * CST mutator addressing: dotted components (bare keys, single-line basic
 * strings with TOML escapes decoded, literal strings) with 0-based
 * decimal indices applied to arrays. The path is parsed and validated in
 * full before any resolution step, so a malformed path is TEPTRIS_ERR_ARG
 * regardless of the document's contents, and an unresolvable path is
 * TEPTRIS_ERR_STATE.
 *
 * teptris_document_node_span maps a node back to the statement that
 * directly defines it through the concrete syntax tree (edit/cst.h):
 * a key/value statement's value node gets its value bytes, a [table] or
 * [[array-of-tables]] element gets its header statement; every node the
 * source does not name in a statement of its own rejects with
 * TEPTRIS_ERR_STATE. The CST is built lazily when the parse did not
 * attach one (the same on-demand build teptris_document_emit_preserving
 * uses). */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "teptris/common/chartype.h"
#include "teptris/dom/dom.h"
#include "teptris/edit/cst.h"
#include "teptris/teptris.h"

#define LOOKUP_STACK_COMPS 16
#define LOOKUP_STACK_DECODED 256

typedef struct lookup_comp {
    const char* ptr; /* key bytes: raw bare key or decoded quoted key */
    size_t len;
    uint8_t quoted;    /* a basic/literal string component is always a key */
    uint8_t is_digits; /* an unquoted run of ASCII digits: a decimal index */
    uint8_t overflow;  /* the digit run overflows size_t */
    size_t index;
} lookup_comp;

typedef struct lookup_path {
    lookup_comp stack[LOOKUP_STACK_COMPS];
    lookup_comp* comps;
    size_t n, cap;
    int heap_comps;
    char stack_decoded[LOOKUP_STACK_DECODED];
    char* decoded;
    size_t decoded_len, decoded_cap;
    int heap_decoded;
} lookup_path;

static void lookup_path_clear(lookup_path* lp) {
    if (lp->heap_comps) {
        free(lp->comps);
    }
    if (lp->heap_decoded) {
        free(lp->decoded);
    }
}

static teptris_status lookup_path_push(lookup_path* lp, lookup_comp c) {
    if (lp->n == lp->cap) {
        size_t ncap = lp->cap * 2;
        lookup_comp* nc;
        if (lp->heap_comps) {
            nc = realloc(lp->comps, ncap * sizeof(*nc));
            if (nc == NULL) {
                return TEPTRIS_ERR_ALLOC;
            }
        } else {
            nc = malloc(ncap * sizeof(*nc));
            if (nc == NULL) {
                return TEPTRIS_ERR_ALLOC;
            }
            memcpy(nc, lp->comps, lp->n * sizeof(*nc));
            lp->heap_comps = 1;
        }
        lp->comps = nc;
        lp->cap = ncap;
    }
    lp->comps[lp->n++] = c;
    return TEPTRIS_OK;
}

static void lookup_utf8_put(char* dst, size_t* n, uint32_t cp) {
    if (cp < 0x80) {
        dst[(*n)++] = (char)cp;
    } else if (cp < 0x800) {
        dst[(*n)++] = (char)(0xC0 | (cp >> 6));
        dst[(*n)++] = (char)(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        dst[(*n)++] = (char)(0xE0 | (cp >> 12));
        dst[(*n)++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        dst[(*n)++] = (char)(0x80 | (cp & 0x3F));
    } else {
        dst[(*n)++] = (char)(0xF0 | (cp >> 18));
        dst[(*n)++] = (char)(0x80 | ((cp >> 12) & 0x3F));
        dst[(*n)++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        dst[(*n)++] = (char)(0x80 | (cp & 0x3F));
    }
}

static teptris_status lookup_hex(const char** pp, const char* end, int digits, uint32_t* out) {
    const char* p = *pp;
    uint32_t v = 0;
    for (int i = 0; i < digits; i++) {
        if (p >= end || !tep_is_hex((unsigned char)*p)) {
            return TEPTRIS_ERR_ARG;
        }
        unsigned char c = (unsigned char)*p;
        uint32_t d = (c <= '9') ? (uint32_t)(c - '0') : (uint32_t)((c | 0x20) - 'a' + 10);
        v = v * 16 + d;
        p++;
    }
    *pp = p;
    *out = v;
    return TEPTRIS_OK;
}

/* One single-line basic or literal string component, decoded into the
 * path's scratch buffer (the caller's cursor sits on the opening quote).
 * The rules mirror the parser's key scanner: a basic string decodes the
 * TOML 1.1 escape set (\e and \xNN included), a literal string is raw;
 * raw newlines and control bytes are malformed. */
static teptris_status lookup_decode_quoted(const char** pp, const char* end, lookup_path* lp,
                                           lookup_comp* c) {
    const char* p = *pp;
    char q = *p++;
    size_t avail = lp->decoded_cap - lp->decoded_len;
    char* dst = lp->decoded + lp->decoded_len;
    size_t n = 0;
    if (q == '\'') {
        while (p < end && *p != '\'') {
            unsigned char ch = (unsigned char)*p;
            if (ch == '\n' || ch == '\r' || ch == 0x7F || (ch < 0x20 && ch != '\t')) {
                return TEPTRIS_ERR_ARG;
            }
            if (n >= avail) {
                return TEPTRIS_ERR_ARG;
            }
            dst[n++] = (char)ch;
            p++;
        }
        if (p >= end) {
            return TEPTRIS_ERR_ARG; /* unterminated literal string */
        }
        p++;
    } else {
        while (p < end && *p != '"') {
            unsigned char ch = (unsigned char)*p;
            if (ch == '\\') {
                p++;
                if (p >= end) {
                    return TEPTRIS_ERR_ARG; /* unterminated escape */
                }
                unsigned char e = (unsigned char)*p++;
                switch (e) {
                case 'b':
                    if (n >= avail)
                        return TEPTRIS_ERR_ARG;
                    dst[n++] = '\b';
                    break;
                case 't':
                    if (n >= avail)
                        return TEPTRIS_ERR_ARG;
                    dst[n++] = '\t';
                    break;
                case 'n':
                    if (n >= avail)
                        return TEPTRIS_ERR_ARG;
                    dst[n++] = '\n';
                    break;
                case 'f':
                    if (n >= avail)
                        return TEPTRIS_ERR_ARG;
                    dst[n++] = '\f';
                    break;
                case 'r':
                    if (n >= avail)
                        return TEPTRIS_ERR_ARG;
                    dst[n++] = '\r';
                    break;
                case '"':
                    if (n >= avail)
                        return TEPTRIS_ERR_ARG;
                    dst[n++] = '"';
                    break;
                case '\\':
                    if (n >= avail)
                        return TEPTRIS_ERR_ARG;
                    dst[n++] = '\\';
                    break;
                case 'e': /* TOML 1.1: ESC */
                    if (n >= avail)
                        return TEPTRIS_ERR_ARG;
                    dst[n++] = 0x1B;
                    break;
                case 'x': { /* TOML 1.1: \xNN, first 256 codepoints */
                    uint32_t cp;
                    teptris_status st = lookup_hex(&p, end, 2, &cp);
                    if (st != TEPTRIS_OK) {
                        return st;
                    }
                    if (n + 4 > avail)
                        return TEPTRIS_ERR_ARG;
                    lookup_utf8_put(dst, &n, cp);
                    break;
                }
                case 'u':
                case 'U': {
                    uint32_t cp;
                    teptris_status st = lookup_hex(&p, end, (e == 'u') ? 4 : 8, &cp);
                    if (st != TEPTRIS_OK) {
                        return st;
                    }
                    if ((cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF) {
                        return TEPTRIS_ERR_ARG;
                    }
                    if (n + 4 > avail)
                        return TEPTRIS_ERR_ARG;
                    lookup_utf8_put(dst, &n, cp);
                    break;
                }
                default:
                    return TEPTRIS_ERR_ARG; /* invalid escape */
                }
                continue;
            }
            if (ch == '\n' || ch == '\r' || ch == 0x7F || (ch < 0x20 && ch != '\t')) {
                return TEPTRIS_ERR_ARG;
            }
            if (n >= avail) {
                return TEPTRIS_ERR_ARG;
            }
            dst[n++] = (char)ch;
            p++;
        }
        if (p >= end) {
            return TEPTRIS_ERR_ARG; /* unterminated basic string */
        }
        p++;
    }
    c->ptr = dst;
    c->len = n;
    lp->decoded_len += n;
    *pp = p;
    return TEPTRIS_OK;
}

/* A bare token of ASCII digits denotes a decimal array index; the same
 * token on a table is a bare key (so a table member literally named "0"
 * is addressed by `0`). */
static void lookup_comp_digits(lookup_comp* c) {
    if (c->quoted || c->len == 0) {
        return;
    }
    size_t v = 0;
    for (size_t i = 0; i < c->len; i++) {
        unsigned char ch = (unsigned char)c->ptr[i];
        if (ch < '0' || ch > '9') {
            return;
        }
        size_t d = (size_t)(ch - '0');
        if (!c->overflow) {
            if (v > (SIZE_MAX - d) / 10) {
                c->overflow = 1;
            } else {
                v = v * 10 + d;
            }
        }
    }
    c->is_digits = 1;
    c->index = v;
}

/* Parse and validate the whole path into components (empty path: zero
 * components). Errors: TEPTRIS_ERR_ARG for a malformed path,
 * TEPTRIS_ERR_ALLOC for an allocation failure. */
static teptris_status lookup_path_parse(const char* path, size_t path_len, lookup_path* lp) {
    memset(lp, 0, sizeof(*lp));
    lp->comps = lp->stack;
    lp->cap = LOOKUP_STACK_COMPS;
    lp->decoded_cap = (path_len <= LOOKUP_STACK_DECODED) ? LOOKUP_STACK_DECODED : path_len;
    if (path_len > LOOKUP_STACK_DECODED) {
        lp->decoded = malloc(lp->decoded_cap);
        if (lp->decoded == NULL) {
            return TEPTRIS_ERR_ALLOC;
        }
        lp->heap_decoded = 1;
    } else {
        lp->decoded = lp->stack_decoded;
    }
    const char* p = path;
    const char* end = path + path_len;
    while (p < end && tep_is_ws((unsigned char)*p)) {
        p++;
    }
    if (p == end) {
        return TEPTRIS_OK; /* empty path addresses the starting node */
    }
    for (;;) {
        lookup_comp c;
        memset(&c, 0, sizeof(c));
        if (*p == '"' || *p == '\'') {
            teptris_status st = lookup_decode_quoted(&p, end, lp, &c);
            if (st != TEPTRIS_OK) {
                return st;
            }
            c.quoted = 1;
        } else if (tep_is_barekey((unsigned char)*p)) {
            const char* s = p;
            while (p < end && tep_is_barekey((unsigned char)*p)) {
                p++;
            }
            c.ptr = s;
            c.len = (size_t)(p - s);
        } else {
            return TEPTRIS_ERR_ARG; /* not a key or quoted component */
        }
        while (p < end && tep_is_ws((unsigned char)*p)) {
            p++;
        }
        lookup_comp_digits(&c);
        teptris_status st = lookup_path_push(lp, c);
        if (st != TEPTRIS_OK) {
            return st;
        }
        if (p == end) {
            break;
        }
        if (*p != '.') {
            return TEPTRIS_ERR_ARG; /* trailing junk after a component */
        }
        p++;
        while (p < end && tep_is_ws((unsigned char)*p)) {
            p++;
        }
        if (p == end) {
            return TEPTRIS_ERR_ARG; /* trailing dot: empty component */
        }
    }
    return TEPTRIS_OK;
}

static teptris_status lookup_resolve(const teptris_node* start, const lookup_path* lp,
                                     const teptris_node** out) {
    const teptris_node* cur = start;
    for (size_t i = 0; i < lp->n; i++) {
        const lookup_comp* c = &lp->comps[i];
        if (cur->kind == TEPTRIS_TABLE) {
            const teptris_entry* e = teptris_dom_table_find(cur, c->ptr, c->len);
            if (e == NULL) {
                return TEPTRIS_ERR_STATE; /* absent key */
            }
            cur = e->value;
        } else if (cur->kind == TEPTRIS_ARRAY) {
            if (c->quoted || !c->is_digits || c->overflow || c->index >= cur->as.array.len) {
                return TEPTRIS_ERR_STATE; /* key into array / out of range */
            }
            cur = cur->as.array.items[c->index];
        } else {
            return TEPTRIS_ERR_STATE; /* cannot descend into a scalar */
        }
    }
    *out = cur;
    return TEPTRIS_OK;
}

teptris_status teptris_node_lookup(const teptris_node* node, const char* path, size_t path_len,
                                   const teptris_node** out) {
    if (out == NULL) {
        return TEPTRIS_ERR_ARG;
    }
    *out = NULL;
    if (node == NULL || path == NULL) {
        return TEPTRIS_ERR_ARG;
    }
    if (node->kind != TEPTRIS_TABLE && node->kind != TEPTRIS_ARRAY) {
        return TEPTRIS_ERR_ARG; /* starting node must be a container */
    }
    lookup_path lp;
    teptris_status st = lookup_path_parse(path, path_len, &lp);
    if (st == TEPTRIS_OK) {
        st = lookup_resolve(node, &lp, out);
    }
    lookup_path_clear(&lp);
    return st;
}

teptris_status teptris_document_lookup(const teptris_document* doc, const char* path,
                                       size_t path_len, const teptris_node** out) {
    if (out == NULL) {
        return TEPTRIS_ERR_ARG;
    }
    *out = NULL;
    if (doc == NULL || path == NULL) {
        return TEPTRIS_ERR_ARG;
    }
    if (doc->err.status != TEPTRIS_OK || doc->root == NULL) {
        return TEPTRIS_ERR_STATE; /* the document has no usable root */
    }
    return teptris_node_lookup(doc->root, path, path_len, out);
}

teptris_status teptris_document_node_span(const teptris_document* doc, const teptris_node* node,
                                          size_t* start, size_t* end) {
    if (doc == NULL || node == NULL || start == NULL || end == NULL) {
        return TEPTRIS_ERR_ARG;
    }
    *start = 0;
    *end = 0;
    if (doc->src == NULL || doc->root == NULL || doc->err.status != TEPTRIS_OK) {
        return TEPTRIS_ERR_STATE; /* no source (builder) or no parsed tree */
    }
    teptris_document* d = (teptris_document*)doc;
    if (d->cst == NULL) {
        teptris_status st = teptris_cst_build(d);
        if (st != TEPTRIS_OK) {
            return st;
        }
    }
    const struct teptris_cst* cst = d->cst;
    for (size_t i = 0; i < cst->count; i++) {
        const teptris_cst_stmt* st = &cst->stmts[i];
        if (st->value != node) {
            continue;
        }
        if (st->kind == TEPTRIS_SPAN_KEYVALUE) {
            *start = st->value_start;
            *end = st->value_end;
            return TEPTRIS_OK;
        }
        if (st->kind == TEPTRIS_SPAN_TABLE || st->kind == TEPTRIS_SPAN_TABLE_ARRAY) {
            *start = st->start;
            *end = st->end;
            return TEPTRIS_OK;
        }
    }
    return TEPTRIS_ERR_STATE; /* no statement directly defines the node */
}
