#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "teptris/schema.h"
#include "teptris/teptris.h"

static void usage(FILE *out, const char *prog)
{
    fprintf(out,
            "usage: %s <command> [file]\n"
            "\n"
            "commands:\n"
            "  parse|to-json   parse and dump the typed-JSON tree\n"
            "    --natural     dump natural JSON instead (real numbers,\n"
            "                  booleans, RFC 3339 datetime strings;\n"
            "                  non-finite floats become null)\n"
            "  format          parse and re-emit canonical TOML\n"
            "  validate        exit 0 when valid, 1 with line:col otherwise\n"
            "    --schema F    also validate against the JSON Schema in F\n"
            "                  (exit 0 valid, 1 with the error list, 2 for\n"
            "                  usage or an unusable schema)\n"
            "    --strict-toml-1-0\n"
            "                  reject the TOML 1.1-legalized constructs so an\n"
            "                  accepted file is portable to TOML 1.0 parsers\n"
            "                  (applies to every parse command)\n"
            "  get <file> <path> [--raw]\n"
            "                  print the value at <path> (dotted/quoted keys,\n"
            "                  array indices) as natural JSON; --raw prints\n"
            "                  the value's exact source bytes when the node\n"
            "                  has a statement span (falls back to natural\n"
            "                  JSON otherwise). Exit 1 on a missing path, 2\n"
            "                  on misuse or a malformed path\n"
            "  diagnostics <file> [--json]\n"
            "                  every confirmed parse error, one per line as\n"
            "                  <line>:<column>: <message> (--json: an array of\n"
            "                  objects); exit 1 when any error, 0 when valid\n"
            "  sourcemap <file> [--json]\n"
            "                  one line per statement: kind, start, end,\n"
            "                  line, column, key (tab-separated; --json: an\n"
            "                  array of objects)\n"
            "  set <file> <key.path> <value>\n"
            "                  format-preserving in-place edit: rewrite\n"
            "                  exactly that value's bytes (single-line\n"
            "                  scalars; comments and formatting kept)\n"
            "  remove-table <file> <table-path>\n"
            "                  format-preserving in-place removal of a table\n"
            "                  section\n"
            "  rename-key <file> <table-path> <key> <new-key>\n"
            "                  format-preserving in-place key rename (an\n"
            "                  empty <table-path> is the root table)\n"
            "  version         print the library version\n"
            "\n"
            "Reads stdin when file is '-' or omitted for parse, format,\n"
            "validate and diagnostics; sourcemap requires <file>.\n",
            prog);
}

static char *read_all(const char *path, size_t *len)
{
    FILE *f;
    if (path == NULL || strcmp(path, "-") == 0) {
        f = stdin;
    } else {
        f = fopen(path, "rb");
        if (f == NULL) {
            return NULL;
        }
    }
    size_t cap = 1 << 16, n = 0;
    char *buf = malloc(cap);
    if (buf == NULL) {
        if (f != stdin) {
            fclose(f);
        }
        return NULL;
    }
    for (;;) {
        if (n == cap) {
            cap *= 2;
            char *nb = realloc(buf, cap);
            if (nb == NULL) {
                free(buf);
                if (f != stdin) {
                    fclose(f);
                }
                return NULL;
            }
            buf = nb;
        }
        size_t r = fread(buf + n, 1, cap - n, f);
        n += r;
        if (r == 0) {
            break;
        }
    }
    if (f != stdin) {
        fclose(f);
    }
    *len = n;
    return buf;
}

/* JSON string escaping for CLI diagnostics and source-map output:
 * control characters, quotes and backslashes escaped, everything else
 * (valid UTF-8 included) passed through byte-for-byte. */
static void json_write_string(FILE *out, const char *s, size_t len)
{
    fputc('"', out);
    size_t i = 0;
    while (i < len) {
        size_t start = i;
        while (i < len) {
            unsigned char c = (unsigned char)s[i];
            if (c == '"' || c == '\\' || c < 0x20) {
                break;
            }
            i++;
        }
        if (i > start) {
            fwrite(s + start, 1, i - start, out);
        }
        if (i == len) {
            break;
        }
        unsigned char c = (unsigned char)s[i++];
        switch (c) {
        case '"':
            fputs("\\\"", out);
            break;
        case '\\':
            fputs("\\\\", out);
            break;
        case '\b':
            fputs("\\b", out);
            break;
        case '\t':
            fputs("\\t", out);
            break;
        case '\n':
            fputs("\\n", out);
            break;
        case '\f':
            fputs("\\f", out);
            break;
        case '\r':
            fputs("\\r", out);
            break;
        default:
            fprintf(out, "\\u%04X", (unsigned)c);
            break;
        }
    }
    fputc('"', out);
}

static void json_write_cstr(FILE *out, const char *s)
{
    json_write_string(out, s, strlen(s));
}

static const char *span_kind_name(teptris_span_kind k)
{
    switch (k) {
    case TEPTRIS_SPAN_KEYVALUE:
        return "keyvalue";
    case TEPTRIS_SPAN_TABLE:
        return "table";
    case TEPTRIS_SPAN_TABLE_ARRAY:
        return "table_array";
    case TEPTRIS_SPAN_COMMENT:
        return "comment";
    }
    return "unknown";
}

/* Rebuild `node` under `key` in a builder document so the engine's
 * natural-JSON emitter renders exactly one node's value; a table's
 * members and an array's elements keep their insertion order. */
static teptris_status copy_node_to_builder(teptris_builder *b, const char *key,
                                           size_t key_len,
                                           const teptris_node *n)
{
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
                const teptris_node *child = teptris_node_table_at(n, i, &k);
                if (child == NULL) {
                    return TEPTRIS_ERR_STATE;
                }
                st = copy_node_to_builder(
                    b, k.ptr != NULL ? k.ptr : "", k.len, child);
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
                const teptris_node *child = teptris_node_array_at(n, i);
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
        return teptris_builder_put_string(b, key, key_len,
                                          v.ptr != NULL ? v.ptr : "", v.len);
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
        return teptris_builder_put_datetime(b, key, key_len,
                                            teptris_node_kind(n), &dt);
    }
    }
    return TEPTRIS_ERR_STATE;
}

/* Natural JSON of one node, rendered through the engine emitter: the
 * node is rebuilt under the fixed wrapper key "v" and the wrapper is
 * stripped from the result. */
static teptris_status emit_node_json_natural(const teptris_node *node,
                                             char **buf, size_t *len)
{
    teptris_builder *b = teptris_builder_new();
    if (b == NULL) {
        return TEPTRIS_ERR_ALLOC;
    }
    teptris_status st = copy_node_to_builder(b, "v", 1, node);
    teptris_document *tmp = NULL;
    if (st == TEPTRIS_OK) {
        st = teptris_builder_finish(b, &tmp);
    }
    teptris_builder_free(b);
    if (st != TEPTRIS_OK) {
        teptris_document_free(tmp);
        return st;
    }
    char *json = NULL;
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
    char *out = malloc(nlen + 1);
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

static int write_file_in_place(const char *path, const char *buf, size_t len)
{
    FILE *f = fopen(path, "wb");
    if (f == NULL) {
        fprintf(stderr, "teptris: cannot write %s\n", path);
        return 0;
    }
    int ok = fwrite(buf, 1, len, f) == len;
    if (fclose(f) != 0) {
        ok = 0;
    }
    if (!ok) {
        fprintf(stderr, "teptris: cannot write %s\n", path);
    }
    return ok;
}

static void print_parse_error(const char *path, const teptris_error *e)
{
    fprintf(stderr, "%s:%zu:%zu: error: %s\n",
            (strcmp(path, "-") == 0) ? "<stdin>" : path, e->line, e->column,
            e->message);
}

static const char *display_path(const char *path)
{
    return (strcmp(path, "-") == 0) ? "<stdin>" : path;
}

static int parse_source(const char *file, char *data, size_t len,
                        int strict_10, teptris_document **out)
{
    teptris_options opts;
    memset(&opts, 0, sizeof(opts));
    if (strict_10) {
        opts.flags |= TEPTRIS_OPT_STRICT_TOML_1_0;
    }
    teptris_status st = teptris_parse(data, len, strict_10 ? &opts : NULL,
                                      out);
    if (st != TEPTRIS_OK) {
        print_parse_error(file, teptris_document_error(*out));
        teptris_document_free(*out);
        *out = NULL;
        return 1;
    }
    return 0;
}

static int lookup_or_report(const teptris_document *doc, const char *path,
                            const teptris_node **node)
{
    teptris_status st = teptris_document_lookup(doc, path, strlen(path),
                                                node);
    if (st == TEPTRIS_ERR_ARG) {
        fprintf(stderr, "teptris: malformed path: %s\n", path);
        return 2;
    }
    if (st == TEPTRIS_ERR_STATE) {
        fprintf(stderr, "teptris: path not found: %s\n", path);
        return 1;
    }
    if (st != TEPTRIS_OK) {
        fprintf(stderr, "teptris: lookup failed (status %d)\n", (int)st);
        return 2;
    }
    return 0;
}

static int emit_preserving_in_place(const char *file,
                                    const teptris_document *doc)
{
    char *out = NULL;
    size_t olen = 0;
    teptris_status st = teptris_document_emit_preserving(doc, &out, &olen);
    if (st != TEPTRIS_OK) {
        fprintf(stderr, "teptris: edit failed (status %d)\n", (int)st);
        return st == TEPTRIS_ERR_STATE ? 1 : 2;
    }
    int rc = write_file_in_place(file, out, olen) ? 0 : 2;
    free(out);
    return rc;
}

static int cmd_get(int argc, char **argv)
{
    const char *file = NULL;
    const char *path = NULL;
    int raw = 0;
    int strict_10 = 0;
    for (int i = 2; i < argc; i++) {
        const char *a = argv[i];
        if (strcmp(a, "--raw") == 0) {
            raw = 1;
        } else if (strcmp(a, "--strict-toml-1-0") == 0) {
            strict_10 = 1;
        } else if (strncmp(a, "--", 2) == 0) {
            fprintf(stderr, "teptris: unknown option %s\n", a);
            return 2;
        } else if (file == NULL) {
            file = a;
        } else if (path == NULL) {
            path = a;
        } else {
            fprintf(stderr, "usage: %s get <file> <path> [--raw]\n",
                    argv[0]);
            return 2;
        }
    }
    if (file == NULL || path == NULL) {
        fprintf(stderr, "usage: %s get <file> <path> [--raw]\n", argv[0]);
        return 2;
    }
    size_t len = 0;
    char *data = read_all(file, &len);
    if (data == NULL) {
        fprintf(stderr, "teptris: cannot read %s\n", display_path(file));
        return 2;
    }
    teptris_document *doc = NULL;
    if (parse_source(file, data, len, strict_10, &doc) != 0) {
        free(data);
        return 1;
    }
    const teptris_node *node = NULL;
    int lrc = lookup_or_report(doc, path, &node);
    if (lrc != 0) {
        teptris_document_free(doc);
        free(data);
        return lrc;
    }
    int rc = 0;
    if (raw) {
        size_t start = 0, end = 0;
        teptris_status sst = teptris_document_node_span(doc, node, &start,
                                                        &end);
        if (sst == TEPTRIS_OK && start <= end && end <= len) {
            fwrite(data + start, 1, end - start, stdout);
            putchar('\n');
            teptris_document_free(doc);
            free(data);
            return 0;
        }
    }
    char *buf = NULL;
    size_t blen = 0;
    teptris_status st = emit_node_json_natural(node, &buf, &blen);
    if (st == TEPTRIS_OK) {
        fwrite(buf, 1, blen, stdout);
        putchar('\n');
        free(buf);
    } else {
        fprintf(stderr, "teptris: cannot encode value (status %d)\n",
                (int)st);
        rc = 2;
    }
    teptris_document_free(doc);
    free(data);
    return rc;
}

static int cmd_diagnostics(int argc, char **argv)
{
    int json = 0;
    int strict_10 = 0;
    const char *file = NULL;
    for (int i = 2; i < argc; i++) {
        const char *a = argv[i];
        if (strcmp(a, "--json") == 0) {
            json = 1;
        } else if (strcmp(a, "--strict-toml-1-0") == 0) {
            strict_10 = 1;
        } else if (a[0] == '-' && a[1] != '\0' && strcmp(a, "-") != 0) {
            fprintf(stderr, "teptris: unknown option %s\n", a);
            return 2;
        } else if (file == NULL) {
            file = a;
        } else {
            fprintf(stderr, "usage: %s diagnostics <file> [--json]\n",
                    argv[0]);
            return 2;
        }
    }
    if (file == NULL) {
        file = "-";
    }
    size_t len = 0;
    char *data = read_all(file, &len);
    if (data == NULL) {
        fprintf(stderr, "teptris: cannot read %s\n", display_path(file));
        return 2;
    }
    teptris_options opts;
    memset(&opts, 0, sizeof(opts));
    if (strict_10) {
        opts.flags |= TEPTRIS_OPT_STRICT_TOML_1_0;
    }
    teptris_diagnostics *diags = NULL;
    teptris_status st = teptris_parse_diagnostics(
        data, len, strict_10 ? &opts : NULL, &diags);
    if (diags == NULL) {
        fprintf(stderr, "teptris: cannot collect diagnostics (status %d)\n",
                (int)st);
        free(data);
        return 2;
    }
    size_t count = teptris_diagnostics_count(diags);
    if (json) {
        fputc('[', stdout);
        int first = 1;
        for (size_t i = 0; i < count; i++) {
            const teptris_error *e = teptris_diagnostics_at(diags, i);
            if (e == NULL) {
                continue;
            }
            if (!first) {
                fputc(',', stdout);
            }
            first = 0;
            printf("{\"status\":%d,\"line\":%zu,\"column\":%zu,\"message\":",
                   (int)e->status, e->line, e->column);
            json_write_cstr(stdout, e->message != NULL ? e->message : "");
            printf(",\"start\":%zu,\"end\":%zu}", e->start_offset,
                   e->end_offset);
        }
        fputs("]\n", stdout);
    } else {
        for (size_t i = 0; i < count; i++) {
            const teptris_error *e = teptris_diagnostics_at(diags, i);
            if (e == NULL) {
                continue;
            }
            printf("%zu:%zu: %s\n", e->line, e->column,
                   e->message != NULL ? e->message : "");
        }
    }
    int rc = count > 0 ? 1 : 0;
    teptris_diagnostics_free(diags);
    free(data);
    return rc;
}

static int cmd_sourcemap(int argc, char **argv)
{
    int json = 0;
    int strict_10 = 0;
    const char *file = NULL;
    for (int i = 2; i < argc; i++) {
        const char *a = argv[i];
        if (strcmp(a, "--json") == 0) {
            json = 1;
        } else if (strcmp(a, "--strict-toml-1-0") == 0) {
            strict_10 = 1;
        } else if (a[0] == '-' && a[1] != '\0' && strcmp(a, "-") != 0) {
            fprintf(stderr, "teptris: unknown option %s\n", a);
            return 2;
        } else if (file == NULL) {
            file = a;
        } else {
            fprintf(stderr, "usage: %s sourcemap <file> [--json]\n",
                    argv[0]);
            return 2;
        }
    }
    if (file == NULL) {
        fprintf(stderr, "usage: %s sourcemap <file> [--json]\n", argv[0]);
        return 2;
    }
    size_t len = 0;
    char *data = read_all(file, &len);
    if (data == NULL) {
        fprintf(stderr, "teptris: cannot read %s\n", display_path(file));
        return 2;
    }
    teptris_document *doc = NULL;
    if (parse_source(file, data, len, strict_10, &doc) != 0) {
        free(data);
        return 1;
    }
    teptris_sourcemap *m = teptris_document_sourcemap(doc);
    if (m == NULL) {
        fprintf(stderr, "teptris: cannot build source map for %s\n",
                display_path(file));
        teptris_document_free(doc);
        free(data);
        return 1;
    }
    size_t count = teptris_sourcemap_count(m);
    if (json) {
        fputc('[', stdout);
    }
    int first = 1;
    for (size_t i = 0; i < count; i++) {
        teptris_span_entry e;
        if (teptris_sourcemap_get(m, i, &e) != TEPTRIS_OK) {
            continue;
        }
        const char *kind = span_kind_name(e.kind);
        if (json) {
            if (!first) {
                fputc(',', stdout);
            }
            first = 0;
            printf("{\"kind\":\"%s\",\"start\":%zu,\"end\":%zu,"
                   "\"line\":%zu,\"column\":%zu,\"key\":",
                   kind, e.start_offset, e.end_offset, e.line, e.column);
            if (e.key != NULL) {
                json_write_string(stdout, e.key, e.key_len);
            } else {
                fputs("null", stdout);
            }
            fputc('}', stdout);
        } else {
            printf("%s\t%zu\t%zu\t%zu\t%zu\t", kind, e.start_offset,
                   e.end_offset, e.line, e.column);
            if (e.key != NULL && e.key_len > 0) {
                fwrite(e.key, 1, e.key_len, stdout);
            }
            fputc('\n', stdout);
        }
    }
    if (json) {
        fputs("]\n", stdout);
    }
    teptris_sourcemap_free(m);
    teptris_document_free(doc);
    free(data);
    return 0;
}

static int cmd_remove_table(int argc, char **argv)
{
    if (argc != 4) {
        fprintf(stderr, "usage: %s remove-table <file> <table-path>\n",
                argv[0]);
        return 2;
    }
    const char *file = argv[2];
    const char *tpath = argv[3];
    size_t len = 0;
    char *data = read_all(file, &len);
    if (data == NULL) {
        fprintf(stderr, "teptris: cannot read %s\n", display_path(file));
        return 2;
    }
    teptris_document *doc = NULL;
    if (parse_source(file, data, len, 0, &doc) != 0) {
        free(data);
        return 1;
    }
    const teptris_node *node = NULL;
    int lrc = lookup_or_report(doc, tpath, &node);
    if (lrc != 0) {
        teptris_document_free(doc);
        free(data);
        return lrc;
    }
    teptris_status st = teptris_document_table_remove(doc, node);
    if (st == TEPTRIS_ERR_STATE) {
        fprintf(stderr, "teptris: cannot remove %s (rejected state)\n",
                tpath);
        teptris_document_free(doc);
        free(data);
        return 1;
    }
    if (st == TEPTRIS_ERR_ARG) {
        fprintf(stderr,
                "teptris: cannot remove %s (not a section table)\n", tpath);
        teptris_document_free(doc);
        free(data);
        return 2;
    }
    if (st != TEPTRIS_OK) {
        fprintf(stderr, "teptris: remove failed (status %d)\n", (int)st);
        teptris_document_free(doc);
        free(data);
        return 2;
    }
    int rc = emit_preserving_in_place(file, doc);
    teptris_document_free(doc);
    free(data);
    return rc;
}

static int cmd_rename_key(int argc, char **argv)
{
    if (argc != 6) {
        fprintf(stderr,
                "usage: %s rename-key <file> <table-path> <key> "
                "<new-key>\n",
                argv[0]);
        return 2;
    }
    const char *file = argv[2];
    const char *tpath = argv[3];
    const char *key = argv[4];
    const char *new_key = argv[5];
    size_t len = 0;
    char *data = read_all(file, &len);
    if (data == NULL) {
        fprintf(stderr, "teptris: cannot read %s\n", display_path(file));
        return 2;
    }
    teptris_document *doc = NULL;
    if (parse_source(file, data, len, 0, &doc) != 0) {
        free(data);
        return 1;
    }
    const teptris_node *table = NULL;
    int lrc = lookup_or_report(doc, tpath, &table);
    if (lrc != 0) {
        teptris_document_free(doc);
        free(data);
        return lrc;
    }
    teptris_status st = teptris_node_table_rename_key(
        doc, table, key, strlen(key), new_key, strlen(new_key));
    if (st == TEPTRIS_ERR_STATE) {
        fprintf(stderr, "teptris: key not found: %s\n", key);
        teptris_document_free(doc);
        free(data);
        return 1;
    }
    if (st == TEPTRIS_ERR_ARG) {
        fprintf(stderr,
                "teptris: cannot rename %s to %s (invalid new key, "
                "collision, or not a table key)\n",
                key, new_key);
        teptris_document_free(doc);
        free(data);
        return 2;
    }
    if (st != TEPTRIS_OK) {
        fprintf(stderr, "teptris: rename failed (status %d)\n", (int)st);
        teptris_document_free(doc);
        free(data);
        return 2;
    }
    int rc = emit_preserving_in_place(file, doc);
    teptris_document_free(doc);
    free(data);
    return rc;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        usage(stderr, argv[0]);
        return 2;
    }
    const char *cmd = argv[1];

    if (strcmp(cmd, "version") == 0) {
        printf("%s\n", teptris_version_string());
        return 0;
    }
    if (strcmp(cmd, "set") == 0) {
        if (argc != 5) {
            fprintf(stderr,
                    "usage: %s set <file> <key.path> <value>\n", argv[0]);
            return 2;
        }
        size_t slen = 0;
        char *src = read_all(argv[2], &slen);
        if (src == NULL) {
            fprintf(stderr, "teptris: cannot read %s\n", argv[2]);
            return 2;
        }
        char *out = NULL;
        size_t olen = 0;
        teptris_status st = teptris_edit_scalar(src, slen, argv[3],
                                                argv[4], &out, &olen);
        free(src);
        if (st == TEPTRIS_ERR_STATE) {
            fprintf(stderr, "teptris: key not found: %s\n", argv[3]);
            return 1;
        }
        if (st == TEPTRIS_ERR_ARG) {
            fprintf(stderr,
                    "teptris: cannot edit %s (the replacement must be "
                    "one valid TOML value; malformed spans reject with "
                    "the document untouched)\n",
                    argv[3]);
            return 2;
        }
        if (st != TEPTRIS_OK) {
            fprintf(stderr, "teptris: edit failed (status %d)\n", (int)st);
            return 2;
        }
        FILE *f = fopen(argv[2], "wb");
        if (f == NULL) {
            fprintf(stderr, "teptris: cannot write %s\n", argv[2]);
            free(out);
            return 2;
        }
        fwrite(out, 1, olen, f);
        fclose(f);
        free(out);
        return 0;
    }
    if (strcmp(cmd, "get") == 0) {
        return cmd_get(argc, argv);
    }
    if (strcmp(cmd, "diagnostics") == 0) {
        return cmd_diagnostics(argc, argv);
    }
    if (strcmp(cmd, "sourcemap") == 0) {
        return cmd_sourcemap(argc, argv);
    }
    if (strcmp(cmd, "remove-table") == 0) {
        return cmd_remove_table(argc, argv);
    }
    if (strcmp(cmd, "rename-key") == 0) {
        return cmd_rename_key(argc, argv);
    }
    if (strcmp(cmd, "parse") != 0 && strcmp(cmd, "to-json") != 0 &&
        strcmp(cmd, "format") != 0 && strcmp(cmd, "validate") != 0) {
        usage(stderr, argv[0]);
        return 2;
    }

    int natural = 0;
    int strict_10 = 0;
    const char *path = "-";
    const char *schema_path = NULL;
    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--natural") == 0) {
            natural = 1;
        } else if (strcmp(argv[i], "--schema") == 0 && i + 1 < argc) {
            schema_path = argv[++i];
        } else if (strcmp(argv[i], "--strict-toml-1-0") == 0) {
            strict_10 = 1;
        } else {
            path = argv[i];
        }
    }
    if (natural && strcmp(cmd, "to-json") != 0) {
        fprintf(stderr, "teptris: --natural applies to to-json only\n");
        return 2;
    }
    if (schema_path != NULL && strcmp(cmd, "validate") != 0) {
        fprintf(stderr, "teptris: --schema applies to validate only\n");
        return 2;
    }
    size_t len = 0;
    char *data = read_all(path, &len);
    if (data == NULL) {
        fprintf(stderr, "teptris: cannot read %s\n", path);
        return 2;
    }

    teptris_options opts;
    memset(&opts, 0, sizeof(opts));
    if (strict_10) {
        opts.flags |= TEPTRIS_OPT_STRICT_TOML_1_0;
    }
    teptris_document *doc = NULL;
    teptris_status st = teptris_parse(data, len, strict_10 ? &opts : NULL, &doc);
    if (st != TEPTRIS_OK) {
        const teptris_error *e = teptris_document_error(doc);
        fprintf(stderr, "%s:%zu:%zu: error: %s\n",
                (strcmp(path, "-") == 0) ? "<stdin>" : path, e->line, e->column,
                e->message);
        teptris_document_free(doc);
        free(data);
        return 1;
    }

    int rc = 0;
    if (schema_path != NULL) {
        size_t slen = 0;
        char *stext = read_all(schema_path, &slen);
        if (stext == NULL) {
            fprintf(stderr, "teptris: cannot read %s\n", schema_path);
            teptris_document_free(doc);
            free(data);
            return 2;
        }
        teptris_schema *sch = NULL;
        char *diag = NULL;
        size_t dlen = 0;
        /* the schema's directory backs relative $refs and $ids */
        char base_dir[1024];
        const char *slash = strrchr(schema_path, '/');
        if (slash != NULL) {
            size_t n = (size_t)(slash - schema_path);
            if (n >= sizeof base_dir) n = sizeof base_dir - 1;
            memcpy(base_dir, schema_path, n);
            base_dir[n] = '\0';
        } else {
            base_dir[0] = '\0';
        }
        teptris_status sst = teptris_schema_compile_ex(
            stext, slen, base_dir, strlen(base_dir), &sch, &diag, &dlen);
        free(stext);
        if (sst != TEPTRIS_OK) {
            fprintf(stderr, "teptris: bad schema %s: %.*s\n", schema_path,
                    diag != NULL ? (int)dlen : 6,
                    diag != NULL ? diag : "(null)");
            teptris_diag_free(diag);
            teptris_document_free(doc);
            free(data);
            return 2;
        }
        char *errs = NULL;
        size_t elen = 0;
        teptris_status vst = teptris_schema_validate_doc(sch, doc, &errs,
                                                         &elen);
        teptris_schema_free(sch);
        if (vst != TEPTRIS_OK) {
            fprintf(stderr, "teptris: validation failed (status %d)\n",
                    (int)vst);
            rc = 2;
        } else if (elen > 2) {
            /* "[]" means no errors; anything else is the error list */
            fwrite(errs, 1, elen, stderr);
            fputc('\n', stderr);
            rc = 1;
        }
        free(errs);
    } else if (strcmp(cmd, "parse") == 0 || strcmp(cmd, "to-json") == 0) {
        char *buf = NULL;
        size_t blen = 0;
        teptris_status est = natural
            ? teptris_document_emit_json_natural(doc, &buf, &blen)
            : teptris_document_emit_json(doc, &buf, &blen);
        if (est == TEPTRIS_OK) {
            fwrite(buf, 1, blen, stdout);
            putchar('\n');
            free(buf);
        } else {
            rc = 1;
        }
    } else if (strcmp(cmd, "format") == 0) {
        char *buf = NULL;
        size_t blen = 0;
        if (teptris_document_emit(doc, &buf, &blen) == TEPTRIS_OK) {
            fwrite(buf, 1, blen, stdout);
            free(buf);
        } else {
            rc = 1;
        }
    }
    /* validate: silent success */

    teptris_document_free(doc);
    free(data);
    return rc;
}
