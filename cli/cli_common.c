#include "cli_common.h"

#include <stdlib.h>
#include <string.h>

/* Rebuild `node` under `key` in a builder document so the engine's
 * natural-JSON emitter renders exactly one node's value; a table's
 * members and an array's elements keep their insertion order. */
static teptris_status copy_node_to_builder(teptris_builder* b, const char* key, size_t key_len,
                                           const teptris_node* n) {
    teptris_status st;
    switch (teptris_node_kind(n)) {
    case TEPTRIS_TABLE:
        st = teptris_builder_open_table(b, key, key_len);
        if (st != TEPTRIS_OK) {
            return st;
        }
        {
            size_t count = teptris_node_table_length(n);
            for (size_t i = 0; i < count; i++) {
                teptris_view k;
                memset(&k, 0, sizeof(k));
                const teptris_node* child = teptris_node_table_at(n, i, &k);
                if (child == NULL) {
                    return TEPTRIS_ERR_STATE;
                }
                st = copy_node_to_builder(b, k.ptr != NULL ? k.ptr : "", k.len, child);
                if (st != TEPTRIS_OK) {
                    return st;
                }
            }
        }
        return teptris_builder_close(b);
    case TEPTRIS_ARRAY:
        st = teptris_builder_open_inline_array(b, key, key_len);
        if (st != TEPTRIS_OK) {
            return st;
        }
        {
            size_t count = teptris_node_array_length(n);
            for (size_t i = 0; i < count; i++) {
                const teptris_node* child = teptris_node_array_at(n, i);
                if (child == NULL) {
                    return TEPTRIS_ERR_STATE;
                }
                st = copy_node_to_builder(b, NULL, 0, child);
                if (st != TEPTRIS_OK) {
                    return st;
                }
            }
        }
        return teptris_builder_close(b);
    case TEPTRIS_STRING: {
        teptris_view v;
        st = teptris_node_string(n, &v);
        if (st != TEPTRIS_OK) {
            return st;
        }
        return teptris_builder_put_string(b, key, key_len, v.ptr != NULL ? v.ptr : "", v.len);
    }
    case TEPTRIS_INTEGER: {
        int64_t v = 0;
        st = teptris_node_integer(n, &v);
        if (st != TEPTRIS_OK) {
            return st;
        }
        return teptris_builder_put_integer(b, key, key_len, v);
    }
    case TEPTRIS_FLOAT: {
        double v = 0.0;
        st = teptris_node_float(n, &v);
        if (st != TEPTRIS_OK) {
            return st;
        }
        return teptris_builder_put_float(b, key, key_len, v);
    }
    case TEPTRIS_BOOLEAN: {
        bool v = false;
        st = teptris_node_boolean(n, &v);
        if (st != TEPTRIS_OK) {
            return st;
        }
        return teptris_builder_put_boolean(b, key, key_len, v);
    }
    case TEPTRIS_DATETIME_OFFSET:
    case TEPTRIS_DATETIME_LOCAL:
    case TEPTRIS_DATE_LOCAL:
    case TEPTRIS_TIME_LOCAL: {
        teptris_datetime dt;
        st = teptris_node_datetime(n, &dt);
        if (st != TEPTRIS_OK) {
            return st;
        }
        return teptris_builder_put_datetime(b, key, key_len, teptris_node_kind(n), &dt);
    }
    }
    return TEPTRIS_ERR_STATE;
}

teptris_status teptris_cli_emit_node_json_natural(const teptris_node* node, char** buf,
                                                  size_t* len) {
    teptris_builder* b = teptris_builder_new();
    if (b == NULL) {
        return TEPTRIS_ERR_ALLOC;
    }
    teptris_status st = copy_node_to_builder(b, "v", 1, node);
    teptris_document* tmp = NULL;
    if (st == TEPTRIS_OK) {
        st = teptris_builder_finish(b, &tmp);
    }
    teptris_builder_free(b);
    if (st != TEPTRIS_OK) {
        teptris_document_free(tmp);
        return st;
    }
    char* json = NULL;
    size_t jlen = 0;
    st = teptris_document_emit_json_natural(tmp, &json, &jlen);
    teptris_document_free(tmp);
    if (st != TEPTRIS_OK) {
        return st;
    }
    if (jlen < 6 || memcmp(json, "{\"v\":", 5) != 0 || json[jlen - 1] != '}') {
        free(json);
        return TEPTRIS_ERR_STATE;
    }
    size_t nlen = jlen - 6;
    char* out = malloc(nlen + 1);
    if (out == NULL) {
        free(json);
        return TEPTRIS_ERR_ALLOC;
    }
    if (nlen > 0) {
        memcpy(out, json + 5, nlen);
    }
    out[nlen] = '\0';
    free(json);
    *buf = out;
    *len = nlen;
    return TEPTRIS_OK;
}
