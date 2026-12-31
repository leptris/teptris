#ifndef TEPTRIS_LSP_PROTO_H
#define TEPTRIS_LSP_PROTO_H

/* Minimal JSON + JSON-RPC framing for `teptris lsp` (issue #278).
 * C99, no dependencies: a small DOM parser/writer (enough for JSON-RPC
 * messages and the schema validator's error list) and Content-Length
 * framing over stdio. Internal to the CLI; no public ABI. */

#include <stddef.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------- growable byte buffer -- */
typedef struct lsp_buf {
    char* data; /* always NUL-terminated once allocated */
    size_t len;
    size_t cap;
    int oom;
} lsp_buf;

void lsp_buf_init(lsp_buf* b);
void lsp_buf_free(lsp_buf* b);
void lsp_buf_reset(lsp_buf* b);
void lsp_buf_append(lsp_buf* b, const char* s, size_t n);
void lsp_buf_puts(lsp_buf* b, const char* s);
void lsp_buf_putc(lsp_buf* b, char c);
void lsp_buf_put_uint(lsp_buf* b, unsigned long long v);
/* JSON-escape s and wrap it in double quotes. */
void lsp_buf_put_json_string(lsp_buf* b, const char* s, size_t n);
void lsp_buf_put_json_cstr(lsp_buf* b, const char* s);

/* ------------------------------------------------------------ JSON DOM -- */
typedef enum lsp_json_kind {
    LSP_JSON_NULL = 0,
    LSP_JSON_BOOL,
    LSP_JSON_NUMBER,
    LSP_JSON_STRING,
    LSP_JSON_ARRAY,
    LSP_JSON_OBJECT
} lsp_json_kind;

typedef struct lsp_json lsp_json;

/* Parse one JSON text. Returns NULL on malformed input or allocation
 * failure. Free with lsp_json_free. */
lsp_json* lsp_json_parse(const char* text, size_t len);
void lsp_json_free(lsp_json* v);

lsp_json_kind lsp_json_kind_of(const lsp_json* v);
/* Object lookup; NULL when v is not an object or key is absent. The
 * returned pointer is borrowed. Returns the last duplicate if a key
 * appears twice. */
const lsp_json* lsp_json_obj_get(const lsp_json* v, const char* key);
size_t lsp_json_arr_len(const lsp_json* v);
const lsp_json* lsp_json_arr_at(const lsp_json* v, size_t i);
/* Typed accessors: return 1 and fill *out on a matching kind, 0
 * otherwise. Strings are NUL-terminated (length also returned; embedded
 * NULs survive). Number access returns the raw JSON slice. */
int lsp_json_bool(const lsp_json* v, int* out);
int lsp_json_string(const lsp_json* v, const char** out, size_t* len);
int lsp_json_number_raw(const lsp_json* v, const char** out, size_t* len);
/* Serialize v as JSON. */
void lsp_json_write(lsp_buf* b, const lsp_json* v);

/* ----------------------------------------------------- JSON-RPC framing -- */
/* Hard cap on one message body (defensive: a bogus Content-Length must
 * not make the server allocate unbounded memory). */
#define LSP_MAX_MESSAGE (64u * 1024u * 1024u)

/* Read one framed message (Content-Length headers, CRLF CRLF, body)
 * from `in`. Header line endings are accepted as CRLF or LF; header
 * names are case-insensitive; unknown headers are ignored.
 * Returns 1 with *body malloc'd (NUL-terminated) and *len set,
 *         0 at a clean EOF before any header,
 *        -1 on a malformed/truncated frame or allocation failure. */
int lsp_message_read(FILE* in, char** body, size_t* len);
/* Write one framed message: "Content-Length: N\r\n\r\n" + body,
 * flushed. Returns 0 on success, -1 on a write error. */
int lsp_message_write(FILE* out, const char* body, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* TEPTRIS_LSP_PROTO_H */
