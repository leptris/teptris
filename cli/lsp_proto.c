#include "lsp_proto.h"

#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------ lsp_buf -- */

void lsp_buf_init(lsp_buf* b) {
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
    b->oom = 0;
}

void lsp_buf_free(lsp_buf* b) {
    free(b->data);
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

void lsp_buf_reset(lsp_buf* b) {
    b->len = 0;
    if (b->data != NULL) {
        b->data[0] = '\0';
    }
}

static int lsp_buf_reserve(lsp_buf* b, size_t extra) {
    if (b->oom) {
        return 0;
    }
    if (extra > (size_t)-1 - b->len - 1) {
        b->oom = 1;
        return 0;
    }
    size_t need = b->len + extra + 1;
    if (need <= b->cap) {
        return 1;
    }
    size_t cap = b->cap == 0 ? 256 : b->cap;
    while (cap < need) {
        if (cap > ((size_t)-1) / 2) {
            cap = need;
            break;
        }
        cap *= 2;
    }
    char* p = realloc(b->data, cap);
    if (p == NULL) {
        b->oom = 1;
        return 0;
    }
    b->data = p;
    b->cap = cap;
    return 1;
}

void lsp_buf_append(lsp_buf* b, const char* s, size_t n) {
    if (n == 0) {
        return;
    }
    if (!lsp_buf_reserve(b, n)) {
        return;
    }
    memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
}

void lsp_buf_puts(lsp_buf* b, const char* s) {
    lsp_buf_append(b, s, strlen(s));
}

void lsp_buf_putc(lsp_buf* b, char c) {
    lsp_buf_append(b, &c, 1);
}

void lsp_buf_put_uint(lsp_buf* b, unsigned long long v) {
    char tmp[32];
    size_t n = 0;
    if (v == 0) {
        tmp[n++] = '0';
    } else {
        while (v > 0) {
            tmp[n++] = (char)('0' + (v % 10));
            v /= 10;
        }
    }
    while (n > 0) {
        lsp_buf_putc(b, tmp[--n]);
    }
}

void lsp_buf_put_json_string(lsp_buf* b, const char* s, size_t n) {
    static const char hex[] = "0123456789abcdef";
    lsp_buf_putc(b, '"');
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        switch (c) {
        case '"':
            lsp_buf_puts(b, "\\\"");
            break;
        case '\\':
            lsp_buf_puts(b, "\\\\");
            break;
        case '\b':
            lsp_buf_puts(b, "\\b");
            break;
        case '\f':
            lsp_buf_puts(b, "\\f");
            break;
        case '\n':
            lsp_buf_puts(b, "\\n");
            break;
        case '\r':
            lsp_buf_puts(b, "\\r");
            break;
        case '\t':
            lsp_buf_puts(b, "\\t");
            break;
        default:
            if (c < 0x20) {
                char esc[6] = {'\\', 'u', '0', '0', hex[c >> 4], hex[c & 0xf]};
                lsp_buf_append(b, esc, sizeof esc);
            } else {
                lsp_buf_putc(b, (char)c);
            }
            break;
        }
    }
    lsp_buf_putc(b, '"');
}

void lsp_buf_put_json_cstr(lsp_buf* b, const char* s) {
    lsp_buf_put_json_string(b, s != NULL ? s : "", s != NULL ? strlen(s) : 0);
}

/* ------------------------------------------------------------ JSON DOM -- */

struct lsp_json {
    lsp_json_kind kind;
    int boolean;
    char* str; /* STRING: decoded bytes; NUMBER: raw slice */
    size_t slen;
    lsp_json** items; /* ARRAY */
    size_t n, cap;
    char** keys; /* OBJECT */
    size_t* key_lens;
    lsp_json** vals;
};

static lsp_json* jnew(lsp_json_kind kind) {
    lsp_json* v = calloc(1, sizeof *v);
    if (v != NULL) {
        v->kind = kind;
    }
    return v;
}

static void jfree(lsp_json* v) {
    if (v == NULL) {
        return;
    }
    if (v->kind == LSP_JSON_STRING || v->kind == LSP_JSON_NUMBER) {
        free(v->str);
    } else if (v->kind == LSP_JSON_ARRAY) {
        for (size_t i = 0; i < v->n; i++) {
            jfree(v->items[i]);
        }
        free(v->items);
    } else if (v->kind == LSP_JSON_OBJECT) {
        for (size_t i = 0; i < v->n; i++) {
            free(v->keys[i]);
            jfree(v->vals[i]);
        }
        free(v->keys);
        free(v->key_lens);
        free(v->vals);
    }
    free(v);
}

void lsp_json_free(lsp_json* v) {
    jfree(v);
}

typedef struct jparser {
    const char* p;
    size_t len;
    size_t pos;
    int depth;
} jparser;

static void jskip(jparser* jp) {
    while (jp->pos < jp->len) {
        char c = jp->p[jp->pos];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            jp->pos++;
        } else {
            break;
        }
    }
}

static int jhex(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

static int jparse_hex4(jparser* jp, unsigned long* out) {
    if (jp->pos + 4 > jp->len) {
        return 0;
    }
    unsigned long v = 0;
    for (int i = 0; i < 4; i++) {
        int h = jhex(jp->p[jp->pos + (size_t)i]);
        if (h < 0) {
            return 0;
        }
        v = (v << 4) | (unsigned long)h;
    }
    jp->pos += 4;
    *out = v;
    return 1;
}

static void append_utf8_buf(lsp_buf* b, unsigned long cp) {
    char tmp[4];
    size_t n;
    if (cp < 0x80) {
        tmp[0] = (char)cp;
        n = 1;
    } else if (cp < 0x800) {
        tmp[0] = (char)(0xC0 | (cp >> 6));
        tmp[1] = (char)(0x80 | (cp & 0x3F));
        n = 2;
    } else if (cp < 0x10000) {
        tmp[0] = (char)(0xE0 | (cp >> 12));
        tmp[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[2] = (char)(0x80 | (cp & 0x3F));
        n = 3;
    } else {
        tmp[0] = (char)(0xF0 | (cp >> 18));
        tmp[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        tmp[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[3] = (char)(0x80 | (cp & 0x3F));
        n = 4;
    }
    lsp_buf_append(b, tmp, n);
}

/* Parse a JSON string starting at the opening quote. Returns a malloc'd
 * NUL-terminated buffer and its length, or NULL. */
static char* jparse_string_raw(jparser* jp, size_t* out_len) {
    if (jp->pos >= jp->len || jp->p[jp->pos] != '"') {
        return NULL;
    }
    jp->pos++;
    lsp_buf b;
    lsp_buf_init(&b);
    for (;;) {
        if (jp->pos >= jp->len) {
            lsp_buf_free(&b);
            return NULL;
        }
        unsigned char c = (unsigned char)jp->p[jp->pos++];
        if (c == '"') {
            break;
        }
        if (c < 0x20) {
            lsp_buf_free(&b);
            return NULL;
        }
        if (c != '\\') {
            lsp_buf_putc(&b, (char)c);
            continue;
        }
        if (jp->pos >= jp->len) {
            lsp_buf_free(&b);
            return NULL;
        }
        char e = jp->p[jp->pos++];
        switch (e) {
        case '"':
            lsp_buf_putc(&b, '"');
            break;
        case '\\':
            lsp_buf_putc(&b, '\\');
            break;
        case '/':
            lsp_buf_putc(&b, '/');
            break;
        case 'b':
            lsp_buf_putc(&b, '\b');
            break;
        case 'f':
            lsp_buf_putc(&b, '\f');
            break;
        case 'n':
            lsp_buf_putc(&b, '\n');
            break;
        case 'r':
            lsp_buf_putc(&b, '\r');
            break;
        case 't':
            lsp_buf_putc(&b, '\t');
            break;
        case 'u': {
            unsigned long cp = 0;
            if (!jparse_hex4(jp, &cp)) {
                lsp_buf_free(&b);
                return NULL;
            }
            if (cp >= 0xD800 && cp <= 0xDBFF) {
                if (jp->pos + 2 > jp->len || jp->p[jp->pos] != '\\' || jp->p[jp->pos + 1] != 'u') {
                    lsp_buf_free(&b);
                    return NULL;
                }
                jp->pos += 2;
                unsigned long lo = 0;
                if (!jparse_hex4(jp, &lo) || lo < 0xDC00 || lo > 0xDFFF) {
                    lsp_buf_free(&b);
                    return NULL;
                }
                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
            } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                lsp_buf_free(&b);
                return NULL;
            }
            append_utf8_buf(&b, cp);
            break;
        }
        default:
            lsp_buf_free(&b);
            return NULL;
        }
    }
    if (b.oom) {
        lsp_buf_free(&b);
        return NULL;
    }
    if (b.data == NULL) {
        b.data = malloc(1);
        if (b.data == NULL) {
            return NULL;
        }
        b.data[0] = '\0';
    }
    *out_len = b.len;
    return b.data;
}

static lsp_json* jparse_value(jparser* jp);

static int jarr_push(lsp_json* v, lsp_json* item) {
    if (v->n == v->cap) {
        size_t cap = v->cap == 0 ? 8 : v->cap * 2;
        lsp_json** items = realloc(v->items, cap * sizeof *items);
        if (items == NULL) {
            return 0;
        }
        v->items = items;
        v->cap = cap;
    }
    v->items[v->n++] = item;
    return 1;
}

static int jobj_push(lsp_json* v, char* key, size_t key_len, lsp_json* val) {
    if (v->n == v->cap) {
        size_t cap = v->cap == 0 ? 8 : v->cap * 2;
        char** keys = realloc(v->keys, cap * sizeof *keys);
        if (keys == NULL) {
            return 0;
        }
        v->keys = keys;
        size_t* key_lens = realloc(v->key_lens, cap * sizeof *key_lens);
        if (key_lens == NULL) {
            return 0;
        }
        v->key_lens = key_lens;
        lsp_json** vals = realloc(v->vals, cap * sizeof *vals);
        if (vals == NULL) {
            return 0;
        }
        v->vals = vals;
        v->cap = cap;
    }
    v->keys[v->n] = key;
    v->key_lens[v->n] = key_len;
    v->vals[v->n] = val;
    v->n++;
    return 1;
}

static lsp_json* jparse_number(jparser* jp) {
    size_t start = jp->pos;
    if (jp->pos < jp->len && jp->p[jp->pos] == '-') {
        jp->pos++;
    }
    if (jp->pos >= jp->len) {
        return NULL;
    }
    if (jp->p[jp->pos] == '0') {
        jp->pos++;
    } else if (jp->p[jp->pos] >= '1' && jp->p[jp->pos] <= '9') {
        while (jp->pos < jp->len && jp->p[jp->pos] >= '0' && jp->p[jp->pos] <= '9') {
            jp->pos++;
        }
    } else {
        return NULL;
    }
    if (jp->pos < jp->len && jp->p[jp->pos] == '.') {
        jp->pos++;
        if (jp->pos >= jp->len || jp->p[jp->pos] < '0' || jp->p[jp->pos] > '9') {
            return NULL;
        }
        while (jp->pos < jp->len && jp->p[jp->pos] >= '0' && jp->p[jp->pos] <= '9') {
            jp->pos++;
        }
    }
    if (jp->pos < jp->len && (jp->p[jp->pos] == 'e' || jp->p[jp->pos] == 'E')) {
        jp->pos++;
        if (jp->pos < jp->len && (jp->p[jp->pos] == '+' || jp->p[jp->pos] == '-')) {
            jp->pos++;
        }
        if (jp->pos >= jp->len || jp->p[jp->pos] < '0' || jp->p[jp->pos] > '9') {
            return NULL;
        }
        while (jp->pos < jp->len && jp->p[jp->pos] >= '0' && jp->p[jp->pos] <= '9') {
            jp->pos++;
        }
    }
    lsp_json* v = jnew(LSP_JSON_NUMBER);
    if (v == NULL) {
        return NULL;
    }
    v->slen = jp->pos - start;
    v->str = malloc(v->slen + 1);
    if (v->str == NULL) {
        free(v);
        return NULL;
    }
    memcpy(v->str, jp->p + start, v->slen);
    v->str[v->slen] = '\0';
    return v;
}

static lsp_json* jparse_value(jparser* jp) {
    if (jp->depth > 128) {
        return NULL;
    }
    jskip(jp);
    if (jp->pos >= jp->len) {
        return NULL;
    }
    char c = jp->p[jp->pos];
    if (c == '{') {
        jp->depth++;
        jp->pos++;
        lsp_json* v = jnew(LSP_JSON_OBJECT);
        if (v == NULL) {
            return NULL;
        }
        jskip(jp);
        if (jp->pos < jp->len && jp->p[jp->pos] == '}') {
            jp->pos++;
            jp->depth--;
            return v;
        }
        for (;;) {
            jskip(jp);
            size_t klen = 0;
            char* key = jparse_string_raw(jp, &klen);
            if (key == NULL) {
                jfree(v);
                return NULL;
            }
            jskip(jp);
            if (jp->pos >= jp->len || jp->p[jp->pos] != ':') {
                free(key);
                jfree(v);
                return NULL;
            }
            jp->pos++;
            lsp_json* val = jparse_value(jp);
            if (val == NULL || !jobj_push(v, key, klen, val)) {
                if (val == NULL) {
                    free(key);
                } else {
                    free(key);
                    jfree(val);
                }
                jfree(v);
                return NULL;
            }
            jskip(jp);
            if (jp->pos >= jp->len) {
                jfree(v);
                return NULL;
            }
            if (jp->p[jp->pos] == ',') {
                jp->pos++;
                continue;
            }
            if (jp->p[jp->pos] == '}') {
                jp->pos++;
                jp->depth--;
                return v;
            }
            jfree(v);
            return NULL;
        }
    }
    if (c == '[') {
        jp->depth++;
        jp->pos++;
        lsp_json* v = jnew(LSP_JSON_ARRAY);
        if (v == NULL) {
            return NULL;
        }
        jskip(jp);
        if (jp->pos < jp->len && jp->p[jp->pos] == ']') {
            jp->pos++;
            jp->depth--;
            return v;
        }
        for (;;) {
            lsp_json* item = jparse_value(jp);
            if (item == NULL || !jarr_push(v, item)) {
                if (item != NULL) {
                    jfree(item);
                }
                jfree(v);
                return NULL;
            }
            jskip(jp);
            if (jp->pos >= jp->len) {
                jfree(v);
                return NULL;
            }
            if (jp->p[jp->pos] == ',') {
                jp->pos++;
                continue;
            }
            if (jp->p[jp->pos] == ']') {
                jp->pos++;
                jp->depth--;
                return v;
            }
            jfree(v);
            return NULL;
        }
    }
    if (c == '"') {
        size_t slen = 0;
        char* s = jparse_string_raw(jp, &slen);
        if (s == NULL) {
            return NULL;
        }
        lsp_json* v = jnew(LSP_JSON_STRING);
        if (v == NULL) {
            free(s);
            return NULL;
        }
        v->str = s;
        v->slen = slen;
        return v;
    }
    if (c == '-' || (c >= '0' && c <= '9')) {
        return jparse_number(jp);
    }
    if (jp->len - jp->pos >= 4 && memcmp(jp->p + jp->pos, "true", 4) == 0) {
        jp->pos += 4;
        lsp_json* v = jnew(LSP_JSON_BOOL);
        if (v != NULL) {
            v->boolean = 1;
        }
        return v;
    }
    if (jp->len - jp->pos >= 5 && memcmp(jp->p + jp->pos, "false", 5) == 0) {
        jp->pos += 5;
        return jnew(LSP_JSON_BOOL);
    }
    if (jp->len - jp->pos >= 4 && memcmp(jp->p + jp->pos, "null", 4) == 0) {
        jp->pos += 4;
        return jnew(LSP_JSON_NULL);
    }
    return NULL;
}

lsp_json* lsp_json_parse(const char* text, size_t len) {
    jparser jp;
    jp.p = text;
    jp.len = len;
    jp.pos = 0;
    jp.depth = 0;
    lsp_json* v = jparse_value(&jp);
    if (v == NULL) {
        return NULL;
    }
    jskip(&jp);
    if (jp.pos != jp.len) {
        jfree(v);
        return NULL;
    }
    return v;
}

lsp_json_kind lsp_json_kind_of(const lsp_json* v) {
    return v != NULL ? v->kind : LSP_JSON_NULL;
}

const lsp_json* lsp_json_obj_get(const lsp_json* v, const char* key) {
    if (v == NULL || v->kind != LSP_JSON_OBJECT || key == NULL) {
        return NULL;
    }
    size_t klen = strlen(key);
    for (size_t i = v->n; i > 0; i--) {
        if (v->key_lens[i - 1] == klen && memcmp(v->keys[i - 1], key, klen) == 0) {
            return v->vals[i - 1];
        }
    }
    return NULL;
}

size_t lsp_json_arr_len(const lsp_json* v) {
    return v != NULL && v->kind == LSP_JSON_ARRAY ? v->n : 0;
}

const lsp_json* lsp_json_arr_at(const lsp_json* v, size_t i) {
    if (v == NULL || v->kind != LSP_JSON_ARRAY || i >= v->n) {
        return NULL;
    }
    return v->items[i];
}

int lsp_json_bool(const lsp_json* v, int* out) {
    if (v == NULL || v->kind != LSP_JSON_BOOL) {
        return 0;
    }
    if (out != NULL) {
        *out = v->boolean;
    }
    return 1;
}

int lsp_json_string(const lsp_json* v, const char** out, size_t* len) {
    if (v == NULL || v->kind != LSP_JSON_STRING) {
        return 0;
    }
    if (out != NULL) {
        *out = v->str;
    }
    if (len != NULL) {
        *len = v->slen;
    }
    return 1;
}

int lsp_json_number_raw(const lsp_json* v, const char** out, size_t* len) {
    if (v == NULL || v->kind != LSP_JSON_NUMBER) {
        return 0;
    }
    if (out != NULL) {
        *out = v->str;
    }
    if (len != NULL) {
        *len = v->slen;
    }
    return 1;
}

void lsp_json_write(lsp_buf* b, const lsp_json* v) {
    if (v == NULL || v->kind == LSP_JSON_NULL) {
        lsp_buf_puts(b, "null");
        return;
    }
    switch (v->kind) {
    case LSP_JSON_BOOL:
        lsp_buf_puts(b, v->boolean ? "true" : "false");
        break;
    case LSP_JSON_NUMBER:
        lsp_buf_append(b, v->str, v->slen);
        break;
    case LSP_JSON_STRING:
        lsp_buf_put_json_string(b, v->str, v->slen);
        break;
    case LSP_JSON_ARRAY:
        lsp_buf_putc(b, '[');
        for (size_t i = 0; i < v->n; i++) {
            if (i > 0) {
                lsp_buf_putc(b, ',');
            }
            lsp_json_write(b, v->items[i]);
        }
        lsp_buf_putc(b, ']');
        break;
    case LSP_JSON_OBJECT:
        lsp_buf_putc(b, '{');
        for (size_t i = 0; i < v->n; i++) {
            if (i > 0) {
                lsp_buf_putc(b, ',');
            }
            lsp_buf_put_json_string(b, v->keys[i], v->key_lens[i]);
            lsp_buf_putc(b, ':');
            lsp_json_write(b, v->vals[i]);
        }
        lsp_buf_putc(b, '}');
        break;
    default:
        lsp_buf_puts(b, "null");
        break;
    }
}

/* ----------------------------------------------------- JSON-RPC framing -- */

static int ci_prefix_eq(const char* s, const char* lit, size_t n) {
    for (size_t i = 0; i < n; i++) {
        char a = s[i];
        char b = lit[i];
        if (a >= 'A' && a <= 'Z') {
            a = (char)(a - 'A' + 'a');
        }
        if (a != b) {
            return 0;
        }
    }
    return 1;
}

int lsp_message_read(FILE* in, char** body, size_t* len) {
    char line[4096];
    size_t content_length = 0;
    int have_length = 0;
    int first_line = 1;

    for (;;) {
        size_t n = 0;
        int c = fgetc(in);
        if (c == EOF) {
            return first_line ? 0 : -1;
        }
        first_line = 0;
        while (c != EOF && c != '\n') {
            if (n + 1 >= sizeof line) {
                return -1;
            }
            line[n++] = (char)c;
            c = fgetc(in);
        }
        if (c == EOF) {
            return -1; /* header line not terminated */
        }
        if (n > 0 && line[n - 1] == '\r') {
            n--;
        }
        line[n] = '\0';
        if (n == 0) {
            if (!have_length) {
                return -1;
            }
            break;
        }
        char* colon = memchr(line, ':', n);
        if (colon == NULL) {
            return -1;
        }
        size_t name_len = (size_t)(colon - line);
        while (name_len > 0 && (line[name_len - 1] == ' ' || line[name_len - 1] == '\t')) {
            name_len--;
        }
        if (name_len == 14 && ci_prefix_eq(line, "content-length", 14)) {
            const char* v = colon + 1;
            const char* end = line + n;
            while (v < end && (*v == ' ' || *v == '\t')) {
                v++;
            }
            while (end > v && (end[-1] == ' ' || end[-1] == '\t')) {
                end--;
            }
            if (v == end) {
                return -1;
            }
            size_t cl = 0;
            for (const char* q = v; q < end; q++) {
                if (*q < '0' || *q > '9') {
                    return -1;
                }
                size_t digit = (size_t)(*q - '0');
                if (cl > (LSP_MAX_MESSAGE - digit) / 10) {
                    return -1;
                }
                cl = cl * 10 + digit;
            }
            content_length = cl;
            have_length = 1;
        }
        /* unknown headers (Content-Type, ...) are ignored */
    }

    char* buf = malloc(content_length + 1);
    if (buf == NULL) {
        return -1;
    }
    if (content_length > 0 && fread(buf, 1, content_length, in) != content_length) {
        free(buf);
        return -1;
    }
    buf[content_length] = '\0';
    *body = buf;
    *len = content_length;
    return 1;
}

int lsp_message_write(FILE* out, const char* body, size_t len) {
    char hdr[64];
    int n = snprintf(hdr, sizeof hdr, "Content-Length: %llu\r\n\r\n", (unsigned long long)len);
    if (n < 0 || (size_t)n >= sizeof hdr) {
        return -1;
    }
    if (fwrite(hdr, 1, (size_t)n, out) != (size_t)n) {
        return -1;
    }
    if (len > 0 && fwrite(body, 1, len, out) != len) {
        return -1;
    }
    if (fflush(out) != 0) {
        return -1;
    }
    return 0;
}
