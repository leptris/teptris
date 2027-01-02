/* wasm probe face for the teptris engine (teptris#288).
 *
 * Exports a minimal C ABI over the public teptris.h surface so a
 * JavaScript host (wasm/run.js, or canon-rs's wasm bundle template)
 * can prove the freestanding build end to end:
 *   parse, canonical TOML emit, toml-test wire JSON emit, error text.
 * Caller-allocated output buffers keep the ABI malloc-free for the
 * probe: the engine's internal allocations go through the shim. */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <teptris/teptris.h>

__attribute__((export_name("teptris_wasm_version")))
const char *teptris_wasm_version(void) {
    return teptris_version_string();
}

/* 0 = TEPTRIS_OK, else the engine status code. */
__attribute__((export_name("teptris_wasm_parse_ok")))
int teptris_wasm_parse_ok(const char *in, int len) {
    teptris_document *doc = NULL;
    teptris_status st = teptris_parse(in, (size_t)len, NULL, &doc);
    if (doc) teptris_document_free(doc);
    return (int)st;
}

/* Parse, then emit canonical TOML into out[0..cap): returns the byte
 * length, or -(status) - 1000 on a parse/emit failure. */
__attribute__((export_name("teptris_wasm_roundtrip")))
int teptris_wasm_roundtrip(const char *in, int len, char *out, int cap) {
    teptris_document *doc = NULL;
    teptris_status st = teptris_parse(in, (size_t)len, NULL, &doc);
    if (st != TEPTRIS_OK) {
        if (doc) teptris_document_free(doc);
        return -(int)st - 1000;
    }
    char *buf = NULL;
    size_t blen = 0;
    st = teptris_document_emit(doc, &buf, &blen);
    teptris_document_free(doc);
    if (st != TEPTRIS_OK || buf == NULL) {
        if (buf) free(buf);
        return -(int)st - 2000;
    }
    if ((int)blen >= cap) {
        free(buf);
        return -3000;
    }
    memcpy(out, buf, blen);
    out[blen] = '\0';
    free(buf);
    return (int)blen;
}

/* Parse, then emit the toml-test wire JSON (scalars as {"type","value"})
 * into out[0..cap): returns the byte length, or -(status) - 1000. */
__attribute__((export_name("teptris_wasm_to_json")))
int teptris_wasm_to_json(const char *in, int len, char *out, int cap) {
    teptris_document *doc = NULL;
    teptris_status st = teptris_parse(in, (size_t)len, NULL, &doc);
    if (st != TEPTRIS_OK) {
        if (doc) teptris_document_free(doc);
        return -(int)st - 1000;
    }
    char *buf = NULL;
    size_t blen = 0;
    st = teptris_document_emit_json(doc, &buf, &blen);
    teptris_document_free(doc);
    if (st != TEPTRIS_OK || buf == NULL) {
        if (buf) free(buf);
        return -(int)st - 2000;
    }
    if ((int)blen >= cap) {
        free(buf);
        return -3000;
    }
    memcpy(out, buf, blen);
    out[blen] = '\0';
    free(buf);
    return (int)blen;
}

/* Parse error text ("line:col: message") into out[0..cap); returns the
 * message length (0 = no error, out gets ""). The engine status stays
 * observable through teptris_wasm_parse_ok. */
__attribute__((export_name("teptris_wasm_error")))
int teptris_wasm_error(const char *in, int len, char *out, int cap) {
    teptris_document *doc = NULL;
    teptris_status st = teptris_parse(in, (size_t)len, NULL, &doc);
    if (st == TEPTRIS_OK) {
        teptris_document_free(doc);
        if (cap > 0) out[0] = '\0';
        return 0;
    }
    const teptris_error *e = doc ? teptris_document_error(doc) : NULL;
    char tmp[512];
    if (e != NULL) {
        snprintf(tmp, sizeof tmp, "%zu:%zu: %s", e->line, e->column,
                 e->message ? e->message : teptris_status_string(st));
    } else {
        snprintf(tmp, sizeof tmp, "%s", teptris_status_string(st));
    }
    size_t l = strlen(tmp);
    if ((int)l >= cap) l = cap > 0 ? (size_t)cap - 1 : 0;
    if (cap > 0) {
        memcpy(out, tmp, l);
        out[l] = '\0';
    }
    if (doc) teptris_document_free(doc);
    return (int)l;
}
