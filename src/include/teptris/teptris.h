#ifndef TEPTRIS_TEPTRIS_H
#define TEPTRIS_TEPTRIS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "teptris/version.h"

/* Export annotation: the shared library builds with TEPTRIS_BUILDING_DLL
 * (dllexport); consumers may define TEPTRIS_USE_DLL for dllimport, and
 * static builds link plainly. Non-Windows platforms export by default. */
#if defined(_WIN32)
#  if defined(TEPTRIS_BUILDING_DLL)
#    define TEPTRIS_API __declspec(dllexport)
#  elif defined(TEPTRIS_USE_DLL)
#    define TEPTRIS_API __declspec(dllimport)
#  else
#    define TEPTRIS_API
#  endif
#else
#  define TEPTRIS_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* Opaque handles. Every node handed out by the read API is owned by its
 * document and valid until teptris_document_free. */
typedef struct teptris_document teptris_document;
typedef struct teptris_node teptris_node;

typedef enum teptris_status {
    TEPTRIS_OK = 0,
    TEPTRIS_ERR_ALLOC,
    TEPTRIS_ERR_SYNTAX,
    TEPTRIS_ERR_SEMANTIC,
    TEPTRIS_ERR_ENCODING,
    TEPTRIS_ERR_DEPTH,
    TEPTRIS_ERR_ARG,
    TEPTRIS_ERR_STATE
} teptris_status;

typedef enum teptris_kind {
    TEPTRIS_STRING = 0,
    TEPTRIS_INTEGER,
    TEPTRIS_FLOAT,
    TEPTRIS_BOOLEAN,
    TEPTRIS_DATETIME_OFFSET,
    TEPTRIS_DATETIME_LOCAL,
    TEPTRIS_DATE_LOCAL,
    TEPTRIS_TIME_LOCAL,
    TEPTRIS_ARRAY,
    TEPTRIS_TABLE
} teptris_kind;

/* Views are (ptr, len); string values are additionally NUL-terminated.
 * Table keys are views into the parse input and may not be. */
typedef struct teptris_view {
    const char *ptr;
    size_t len;
} teptris_view;

typedef struct teptris_datetime {
    int32_t year;                /* valid for DATE/DATETIME kinds */
    uint8_t month, day;          /* 1-based */
    uint8_t hour, minute, second; /* second may be 60 (leap second) */
    uint32_t nanosecond;
    int32_t offset_seconds;      /* valid for DATETIME_OFFSET only */
} teptris_datetime;

typedef struct teptris_error {
    teptris_status status;
    size_t line;   /* 1-based */
    size_t column; /* 1-based */
    const char *message; /* NUL-terminated, document-owned */
    /* E5 machine-readable span: byte offsets into the parse input.
     * Errors are point events, so start == end (the offset of the
     * offending position). Appended fields: consumers hold engine-
     * owned const pointers, so the struct may grow without breaking
     * already-built callers. */
    size_t start_offset;
    size_t end_offset;
} teptris_error;

typedef struct teptris_options {
    uint32_t max_depth; /* 0 = default (512) */
    uint32_t flags;     /* TEPTRIS_OPT_* bitmask; 0 = the TOML 1.1 superset */
    uint32_t _reserved[2];
} teptris_options;

/* teptris_options.flags: reject the constructs TOML 1.1 legalized, so
 * an accepted document is guaranteed portable to a TOML 1.0-only
 * implementation (tomllib, toml-rs, tomlrb, ...):
 *   - the \e (ESC) and \xNN escapes
 *   - optional seconds in times and date-times
 *   - newlines/comments inside inline tables and their trailing comma
 * Everything else is unchanged; flags == 0 (or opts == NULL) keeps the
 * default permissive grammar byte-for-byte. */
#define TEPTRIS_OPT_STRICT_TOML_1_0 0x1u

/* teptris_options.flags: parse with the concrete syntax tree attached
 * (issue #252) — every source statement linked to the node it
 * produced, with its byte span, so teptris_document_emit_preserving
 * writes the ORIGINAL bytes back for every node a mutator did not
 * touch (comments, blank lines, spacing, CRLF included). Costs one
 * scan of the input at parse; without the flag the parse path is
 * byte-identical to before, and teptris_document_emit_preserving still
 * works — it builds the CST from the document's source on first use. */
#define TEPTRIS_OPT_CST 0x2u

/* TOML string quoting style for emit (teptris_document_emit_ex,
 * teptris_writer_new_ex). Both styles emit valid TOML that parses back
 * to the same value; only the text differs. Bare keys stay bare. */
typedef enum teptris_string_style {
    /* Literal '...' where TOML permits, basic "..." with escapes
     * otherwise (the canonical default). */
    TEPTRIS_STRING_STYLE_LITERAL = 0,
    /* Basic "..." with escapes for every string value and quoted key
     * (Ruby toml-rb's output style). */
    TEPTRIS_STRING_STYLE_BASIC = 1
} teptris_string_style;

/* TOML float spelling for emit (teptris_document_emit_ex,
 * teptris_writer_new_ex). Both styles emit valid TOML that parses back
 * to the same double; only the text differs. */
typedef enum teptris_float_style {
    /* Canonical shortest TOML notation (the default): fixed notation
     * when compact, otherwise scientific without a sign or zero padding
     * (e.g. 1e15, 1e-05). */
    TEPTRIS_FLOAT_STYLE_TERSE = 0,
    /* Ruby Float#inspect spelling (toml-rb's Float rule): fixed notation
     * for decimal exponents -4..14 with ".0" on integral values
     * (100000000000000.0, 0.0001), otherwise d.ddde±NN with a signed
     * exponent of at least two digits (1.0e+15, 1.5e-05); nan/inf/-inf
     * for non-finite values. */
    TEPTRIS_FLOAT_STYLE_RUBY = 1
} teptris_float_style;

typedef struct teptris_emit_options {
    teptris_string_style string_style; /* LITERAL when opts is NULL */
    teptris_float_style float_style;   /* TERSE when opts is NULL */
    uint32_t _reserved[2];
} teptris_emit_options;

/* Parse a TOML 1.0 document. On failure the status is returned AND *out
 * is set (non-NULL) so the error can be read; free it either way.
 * Table-key views point into `data`: the caller must keep the input
 * buffer alive for the lifetime of the document.
 * Memory: *out must be freed with teptris_document_free. */
TEPTRIS_API teptris_status teptris_parse(const char *data, size_t len,
                             const teptris_options *opts,
                             teptris_document **out);

/* Parse N TOML documents in a single call. Caller pre-allocates
 * `out_docs[N]` and `out_statuses[N]` and frees each doc with
 * teptris_document_free. Per-document parse failures are reported
 * through out_statuses[i] (out_docs[i] is set so the caller can read
 * the error via teptris_document_error and free). TEPTRIS_ERR_ALLOC
 * means no documents were created — caller must not free. The `opts`
 * pointer is shared across the batch. n == 0 is TEPTRIS_OK and a
 * no-op. */
TEPTRIS_API teptris_status teptris_parse_batch(
    const char *const *data, const size_t *lens, size_t n,
    const teptris_options *opts,
    teptris_document **out_docs, teptris_status *out_statuses);

/* Memory: frees every allocation reachable from the document. */
TEPTRIS_API void teptris_document_free(teptris_document *doc);

TEPTRIS_API const teptris_error * teptris_document_error(const teptris_document *doc);
TEPTRIS_API const teptris_node * teptris_document_root(const teptris_document *doc);

TEPTRIS_API teptris_kind teptris_node_kind(const teptris_node *node);

/* Type-checked scalar accessors: return TEPTRIS_ERR_ARG on kind mismatch
 * (or TEPTRIS_ERR_STATE with a NULL node). */
TEPTRIS_API teptris_status teptris_node_string(const teptris_node *node, teptris_view *out);
TEPTRIS_API teptris_status teptris_node_integer(const teptris_node *node, int64_t *out);
TEPTRIS_API teptris_status teptris_node_float(const teptris_node *node, double *out);
TEPTRIS_API teptris_status teptris_node_boolean(const teptris_node *node, bool *out);
TEPTRIS_API teptris_status teptris_node_datetime(const teptris_node *node,
                                     teptris_datetime *out);

TEPTRIS_API size_t teptris_node_array_length(const teptris_node *node);
TEPTRIS_API const teptris_node * teptris_node_array_at(const teptris_node *node, size_t index);

/* Iteration is in insertion order. */
TEPTRIS_API size_t teptris_node_table_length(const teptris_node *node);
TEPTRIS_API const teptris_node * teptris_node_table_at(const teptris_node *node, size_t index,
                                          teptris_view *key_out);
TEPTRIS_API const teptris_node * teptris_node_table_get(const teptris_node *node,
                                           const char *key, size_t key_len);

/* Emit canonical TOML (deterministic; parse(emit(d)) == d).
 * Memory: *buf is malloc'd; caller frees with free(). */
TEPTRIS_API teptris_status teptris_document_emit(const teptris_document *doc,
                                     char **buf, size_t *len);

/* teptris_document_emit with explicit options; opts == NULL is the
 * default (teptris_document_emit). An unknown option value is
 * TEPTRIS_ERR_ARG. */
TEPTRIS_API teptris_status teptris_document_emit_ex(const teptris_document *doc,
                                     const teptris_emit_options *opts,
                                     char **buf, size_t *len);

/* In-place scalar edit (format-preserving v2): rewrite exactly the
 * value bytes of one key = value line; every other byte of the source
 * is preserved (comments, blank lines, formatting, CRLF endings).
 * dotted.key.path addresses the key (bare and quoted components; the
 * path may carry a [table] prefix, e.g. "t.x" for x inside [t]).
 * replacement is the value's TEXT (e.g. "42", "\"str\"", "2026-01-01",
 * or a multiline string value) and is validated by parsing
 * "k = <text>". v2 splices multiline strings and inline collections
 * too; those splices are parse-verified before handback (a
 * mis-scanned span rejects with TEPTRIS_ERR_ARG instead of
 * corrupting). Memory: *buf is malloc'd; caller frees. */
TEPTRIS_API teptris_status teptris_edit_scalar(const char *src, size_t len,
                                               const char *keypath,
                                               const char *replacement,
                                               char **buf, size_t *out_len);

/* ------------------------------------------- format-preserving mutation --
 * The concrete syntax tree path (issue #252): parse -> edit -> emit
 * with every untouched byte kept. Mutation goes through the node
 * setters below; each marks what changed, and
 * teptris_document_emit_preserving re-emits the original bytes for
 * everything else. The canonical teptris_document_emit sees the same
 * DOM and ignores the marks.
 *
 * Value text follows teptris_edit_scalar's contract: the caller hands
 * the value's TOML TEXT ("42", "\"str\"", "2026-01-01", "{a = 1}",
 * "[1, 2]"), validated by the engine by parsing it — a rejected text
 * is TEPTRIS_ERR_ARG and the document is left exactly as it was.
 * Nodes are the read API's handles (const): the mutator writes through
 * the document that owns them. A node that is a section (a [table]
 * table or a [[array-of-tables]] array) is structure, not a value:
 * replacing, removing or appending one is TEPTRIS_ERR_ARG.
 *
 * Memory: values are copied into the document's arena; nothing to
 * free until teptris_document_free. */

/* Replace a node's value (scalar, inline table or array) in place;
 * the node's kind may change. TEPTRIS_ERR_ARG on a section or the
 * root, or on text that is not exactly one TOML value. */
TEPTRIS_API teptris_status teptris_node_set_value(teptris_document *doc,
                                     const teptris_node *node,
                                     const char *text, size_t len);

/* Set `key` in a table: an existing key's value is replaced (same
 * contract as teptris_node_set_value), an absent key is inserted as a
 * new statement. An inline table re-emits wholesale with the new
 * member; a [section] table (or the root) gets a `key = value` line
 * appended after its last own statement. */
TEPTRIS_API teptris_status teptris_node_table_set_value(
    teptris_document *doc, const teptris_node *table, const char *key,
    size_t key_len, const char *text, size_t len);

/* Remove a key from a table. The statement's whole line goes with it
 * (its trailing comment included); the comments and blank lines
 * around it stay. TEPTRIS_ERR_STATE on an absent key,
 * TEPTRIS_ERR_ARG on a key whose value is a section. */
TEPTRIS_API teptris_status teptris_node_table_remove(teptris_document *doc,
                                         const teptris_node *table,
                                         const char *key, size_t key_len);

/* Append one element to an array value; the array is re-emitted in
 * canonical form (comments inside it do not survive). TEPTRIS_ERR_ARG
 * on a [[array-of-tables]] (sections are not appended values). */
TEPTRIS_API teptris_status teptris_node_array_append(teptris_document *doc,
                                         const teptris_node *array,
                                         const char *text, size_t len);

/* Rename a key in `table` (issue #260), keeping its value and the
 * line's other bytes. `key` and `new_key` are decoded key names (the
 * byte name, not its TOML spelling; the same contract as
 * teptris_node_table_remove's `key`). `new_key` must be a non-empty,
 * valid UTF-8 name without control bytes other than tab
 * (TEPTRIS_ERR_ARG otherwise); renaming a key to its own decoded name
 * is TEPTRIS_ERR_OK and changes nothing.
 *
 * The DOM entry's key, hash and probe index are updated, so
 * teptris_document_emit shows the new name; when the document has
 * source, the defining statement's key is edited in place:
 *   - a `key = value` line has its key text replaced with the
 *     canonical TOML spelling of new_key (bare when possible, quoted
 *     otherwise; spacing before '=', the value bytes and any trailing
 *     comment are kept);
 *   - a dotted key line (`a.b = 1`) has only its last component
 *     replaced;
 *   - a member of an inline table, and a fresh key inserted by
 *     teptris_node_table_set_value, has no key token of its own: the
 *     inline table re-emits wholesale (canonical), and a fresh key is
 *     emitted under the new name;
 *   - a quoted key whose decoded name is unchanged keeps its original
 *     spelling.
 * The source is left untouched when the document has no source (built
 * through the builder); the canonical emit still reflects the rename.
 *
 * Errors: TEPTRIS_ERR_ARG on NULL arguments, a non-table `table`, an
 * invalid new_key, a `key` whose value is a section (a non-inline table
 * or an array of tables: structure, not a key), or a new_key that
 * collides with an existing key of the same table;
 * TEPTRIS_ERR_STATE on an absent `key`, a table that does not belong
 * to `doc`, or a document that failed to parse; TEPTRIS_ERR_ALLOC on
 * allocation failure. A rejected rename leaves the document untouched. */
TEPTRIS_API teptris_status teptris_node_table_rename_key(
    teptris_document *doc, const teptris_node *table, const char *key,
    size_t key_len, const char *new_key, size_t new_key_len);

/* Remove a section table (`[t]`) or an array-of-tables element
 * (`[[t]]`) and its whole subtree (issue #260), format-preserving. An
 * array-of-tables array node is accepted too and removes the whole
 * `[[t]]` section (every element).
 *   - the DOM entry is removed from its parent table (an
 *     array-of-tables element is removed from its array; an element
 *     that empties the array also removes the array's entry, since a
 *     zero-element [[section]] has no TOML spelling);
 *   - in a document with source, every header statement and every
 *     key/value statement of the table's region and of its descendant
 *     section regions (sub-tables, array-of-tables elements) is dropped
 *     from teptris_document_emit_preserving's output over the
 *     statement's whole line extent (trailing comments included);
 *     standalone comment lines and blank lines between statements stay,
 *     as with teptris_node_table_remove;
 *   - empty implicit ancestor tables created only by the removed header
 *     path are pruned with it, so the canonical emit and the preserving
 *     emit's parse agree;
 *   - the canonical teptris_document_emit shows the updated DOM.
 * A source-less document (built through the builder) is updated in the
 * DOM only; its preserving emit is already TEPTRIS_ERR_STATE.
 *
 * Errors: TEPTRIS_ERR_ARG on NULL arguments, a non-table node (other
 * than an array-of-tables array), the root, an inline table, or a
 * table that is not an explicit section (an implicit parent or a
 * dotted-key intermediate: no header to remove); TEPTRIS_ERR_STATE on
 * a node that does not belong to `doc` (including one already removed:
 * removal is not idempotent) or a document that failed to parse;
 * TEPTRIS_ERR_ALLOC on allocation failure. A rejected removal leaves
 * the document untouched. */
TEPTRIS_API teptris_status teptris_document_table_remove(
    teptris_document *doc, const teptris_node *table);

/* Emit the document over its own source bytes: every statement a
 * mutator did not touch is written back byte-for-byte — comments,
 * blank lines, indentation, spacing around '=', trailing comments and
 * CRLF endings included — and only the changed values, removed lines
 * and inserted keys differ. Idempotent (the marks are not consumed);
 * the output is valid TOML for the same DOM as teptris_document_emit.
 * A replaced value takes the canonical spelling (literal strings); an
 * appended array and a mutated inline table re-emit wholesale; an
 * inserted key lands after the owning table's last statement (a
 * dotted key repeats its prefix) with the document's line ending.
 * TEPTRIS_ERR_STATE when the document has no source (built through
 * the builder) or when an inserted key has no statement to anchor to
 * (a table that owns neither a header nor a statement, e.g. the
 * implicit parent of [a.b]); TEPTRIS_ERR_ALLOC on allocation failure.
 * Memory: *buf is malloc'd; caller frees with free(). */
TEPTRIS_API teptris_status teptris_document_emit_preserving(
    const teptris_document *doc, char **buf, size_t *len);

/* ---------------------------------------------------------- source map --
 * Byte-exact statement spans over a parsed document (issue #250). One
 * entry per statement, in source order: key/value lines, [table] and
 * [[array-of-tables]] headers, and comments (full-line and trailing).
 * Offsets are UTF-8 byte offsets into the parse input; line and column
 * are 1-based. `key` points into the input (the same lifetime contract
 * as node key views) and is the dotted path text as written: for a
 * key/value line the key text before '=', for a header the text between
 * the brackets; NULL for a comment. */
typedef enum teptris_span_kind {
    TEPTRIS_SPAN_KEYVALUE = 1,    /* key = value */
    TEPTRIS_SPAN_TABLE = 2,       /* [name] */
    TEPTRIS_SPAN_TABLE_ARRAY = 3, /* [[name]] */
    TEPTRIS_SPAN_COMMENT = 4      /* # comment (full-line or trailing) */
} teptris_span_kind;

typedef struct teptris_span_entry {
    teptris_span_kind kind;
    size_t start_offset; /* [start, end): the statement's bytes — key
                          * start through value end for a key/value
                          * line, '[' through the closing ']' for a
                          * header, '#' through the line end for a
                          * comment */
    size_t end_offset;
    size_t line;   /* 1-based */
    size_t column; /* 1-based */
    const char *key; /* input-backed dotted path text; NULL for COMMENT */
    size_t key_len;
    size_t key_start; /* [key_start, key_end): the key/path bytes */
    size_t key_end;
    size_t value_start; /* KEYVALUE only: [value_start, value_end) */
    size_t value_end;
} teptris_span_entry;

typedef struct teptris_sourcemap teptris_sourcemap;

/* Build the statement source map of a parsed document. Returns NULL
 * when doc is NULL, the document has no source (built through the
 * builder), or on allocation failure. Memory: free with
 * teptris_sourcemap_free. */
TEPTRIS_API teptris_sourcemap *teptris_document_sourcemap(
    const teptris_document *doc);
TEPTRIS_API void teptris_sourcemap_free(teptris_sourcemap *m);
TEPTRIS_API size_t teptris_sourcemap_count(const teptris_sourcemap *m);
/* Copies entry i into *out; TEPTRIS_ERR_ARG on a NULL argument or an
 * out-of-range index. */
TEPTRIS_API teptris_status teptris_sourcemap_get(
    const teptris_sourcemap *m, size_t i, teptris_span_entry *out);
/* Find the KEYVALUE statement whose dotted path matches `path` under
 * the same textual path rules as teptris_edit_scalar (an optional
 * [section] prefix, bare and quoted components). TEPTRIS_ERR_STATE
 * when no statement matches. */
TEPTRIS_API teptris_status teptris_sourcemap_find(
    const teptris_sourcemap *m, const char *path, size_t path_len,
    teptris_span_entry *out);

/* ------------------------------------------- path lookup + node spans --
 * One engine-owned TOML key-path grammar (issue #259), shared by every
 * binding's get(path) and span(path):
 *
 *   path      = ws [ component *( ws "." ws component ) ] ws
 *   component = bare-key | basic-string | literal-string | decimal-index
 *
 *   bare-key        [A-Za-z0-9_-]+ (the TOML bare-key alphabet).
 *   basic-string    single-line TOML basic string "..." with its escapes
 *                   decoded (\b \t \n \f \r \" \\ \e \xNN \uXXXX
 *                   \UXXXXXXXX — the TOML 1.1 superset, independent of
 *                   TEPTRIS_OPT_STRICT_TOML_1_0).
 *   literal-string  single-line TOML literal string '...' (no escapes).
 *   decimal-index   an unquoted run of ASCII digits, applied when the
 *                   current node is an array (plain arrays and arrays of
 *                   tables: "items.0.sku", "arr.2"). Leading zeros are
 *                   accepted; an overflow or an out-of-range index is
 *                   TEPTRIS_ERR_STATE. A token like "-1" is a bare key,
 *                   not an index: it addresses a table member named
 *                   "-1" and is a key-into-array error on an array.
 *
 * Resolution is kind-driven: on a table every component is a key (a
 * member literally named "0" is addressed by `0`; a quoted component is
 * always a key, so `arr."0"` is a key into an array and does not
 * resolve); on an array only a decimal-index component resolves. A
 * quoted component with invalid TOML string syntax (bad escape, invalid
 * unicode scalar, raw newline/control byte, unterminated) and an empty
 * component (`a..b`, `.a`, `a.`) make the path malformed. `ws` is space
 * or tab, ignored around components and dots; an empty (or
 * whitespace-only) path addresses the starting node.
 *
 * Looking up from a document starts at the root table; teptris_node_lookup
 * starts at any table or array node (an empty path returns that node
 * itself; a scalar starting node is TEPTRIS_ERR_ARG). Both write the
 * addressed node (document-owned) to *out and set *out to NULL on
 * failure.
 *
 * Error mapping:
 *   TEPTRIS_ERR_ARG    NULL argument, malformed path, or a starting node
 *                      that is not a table or array.
 *   TEPTRIS_ERR_STATE  the path does not resolve: absent key, index out
 *                      of range or overflow, index into a non-array,
 *                      key into an array, descending into a scalar; or a
 *                      document with no usable root (the parse failed).
 *   TEPTRIS_ERR_ALLOC  allocation failure.
 */
TEPTRIS_API teptris_status teptris_document_lookup(const teptris_document *doc,
                                       const char *path, size_t path_len,
                                       const teptris_node **out);
TEPTRIS_API teptris_status teptris_node_lookup(const teptris_node *node,
                                   const char *path, size_t path_len,
                                   const teptris_node **out);

/* Source span of the statement that directly defines `node`:
 *   - a key/value statement's value node (scalar, inline table, inline
 *     array): its value bytes [value_start, value_end);
 *   - a section table ([t]) or an array-of-tables element ([[t]]): its
 *     header statement's bytes [start, end).
 * TEPTRIS_ERR_STATE for a node with no statement of its own (the root,
 * implicit or dotted tables, the array node of a [[..]] section,
 * elements inside arrays or inline tables), a document with no source
 * (built through the builder), a document that failed to parse, or a
 * node that does not belong to `doc`. The parse attaches the concrete
 * syntax tree with TEPTRIS_OPT_CST; without the flag (and from a batch
 * parse) it is built lazily on first use. TEPTRIS_ERR_ARG on a NULL
 * argument; TEPTRIS_ERR_ALLOC on allocation failure. On success [*start,
 * *end) are byte offsets into the parse input; on failure both are 0. */
TEPTRIS_API teptris_status teptris_document_node_span(
    const teptris_document *doc, const teptris_node *node, size_t *start,
    size_t *end);

/* --------------------------------------------------------- diagnostics --
 * Multi-error parse (issue #249): the recovery pass records EVERY error
 * it can confirm, in source order, instead of stopping at the first.
 * Recovery is statement-level — after a failure the scan resynchronizes
 * at the next line that can start a statement, so one broken statement
 * yields one diagnostic (cascades are suppressed). Semantic errors
 * (duplicate keys, redefinitions) are collected too. The default
 * teptris_parse is untouched: its first error equals diagnostics[0]. */
typedef struct teptris_diagnostics teptris_diagnostics;

/* Parse leniently and collect the diagnostics. *out is always set
 * (non-NULL unless allocation failed) so the list can be read; free it
 * with teptris_diagnostics_free. Returns TEPTRIS_OK iff the list is
 * empty, otherwise the status of the first diagnostic; TEPTRIS_ERR_ARG
 * on a NULL out; TEPTRIS_ERR_ALLOC when no list could be created. */
TEPTRIS_API teptris_status teptris_parse_diagnostics(
    const char *data, size_t len, const teptris_options *opts,
    teptris_diagnostics **out);
TEPTRIS_API size_t teptris_diagnostics_count(
    const teptris_diagnostics *d);
/* Borrowed from `d`; valid until teptris_diagnostics_free. NULL when i
 * is out of range. */
TEPTRIS_API const teptris_error *teptris_diagnostics_at(
    const teptris_diagnostics *d, size_t i);
TEPTRIS_API void teptris_diagnostics_free(teptris_diagnostics *d);

/* Emit the toml-test wire shape: scalars as {"type":..,"value":..},
 * tables as objects, arrays as lists, insertion order.
 * Memory: *buf is malloc'd; caller frees with free(). */
TEPTRIS_API teptris_status teptris_document_emit_json(const teptris_document *doc,
                                          char **buf, size_t *len);

/* Natural-JSON emit: host-shaped values - real numbers, JSON
 * booleans, datetimes as RFC 3339 strings (offset form carries its
 * offset; the four TOML datetime shapes render date, time,
 * date-time, and offset date-time). Two deliberate, lossy mappings:
 * non-finite floats (TOML allows nan/inf) become null, and a
 * datetime is indistinguishable from a same-shaped JSON string.
 * Memory: *buf is malloc'd; caller frees with free(). */
TEPTRIS_API teptris_status teptris_document_emit_json_natural(
    const teptris_document *doc, char **buf, size_t *len);

/* Bulk drain for FFI/ctypes bindings: the whole tree in ONE crossing as
 * a self-describing flat buffer (explicit little-endian):
 *   table  0x01 u32 n *(u32 klen key node)
 *   array  0x02 u32 n *(node)
 *   string 0x03 u32 len bytes
 *   int    0x04 i64
 *   float  0x05 f64
 *   bool   0x06 / 0x07
 *   dt     0x08..0x0B (offset/local-dt/date/time) i64 y u8 mo d h mi s u32 ns i64 off (25 B)
 * Memory: *buf is malloc'd; free with teptris_flatten_free. */
TEPTRIS_API teptris_status teptris_document_flatten(const teptris_document *doc,
                                        uint8_t **buf, size_t *len);
TEPTRIS_API void teptris_flatten_free(void *buf);

TEPTRIS_API const char * teptris_status_string(teptris_status status);
TEPTRIS_API const char * teptris_version_string(void);

/* ------------------------------------------------------------- builder --
 * Construct a document from materialized values (the dump side of
 * parse): every emission flows through teptris_document_emit, so the
 * emitter stays the single source of formatting truth.
 *
 * Stack discipline: open_* pushes a container, teptris_builder_close
 * pops it; scalars attach to the current container. A NULL key means
 * "element of the current array"; a keyed call requires a table
 * current. Array nature is derived: the first table element makes the
 * array an array-of-tables ([[..]] sections); scalars make it inline;
 * mixing them is TEPTRIS_ERR_ARG. Tables reachable only as array
 * elements or from inline tables render inline ({..}); tables under a
 * section render as [..] sections.
 *
 * Keys and strings are copied into the document (no parse input is
 * kept alive). Duplicate keys are TEPTRIS_ERR_ARG.
 * Memory: the builder owns its document until teptris_builder_finish
 * transfers it; otherwise teptris_builder_free destroys it. */
/* Streaming TOML writer: op-stream in (grammar in
 * src/teptris/emit/writer.c), TOML text out - the fused dumps path
 * for bindings that walk host objects. Caller contract: within each
 * table, scalar values must be fed before nested tables/AOTs;
 * violations are ERR_STATE (invalid TOML is never emitted).
 * Incremental sinks: teptris_writer_drain hands out every byte emitted
 * so far (a malloc'd copy, NUL-terminated) and resets the pending
 * buffer, so a feed/flush loop never holds the whole document in the
 * writer; teptris_writer_finish returns the remaining tail.
 * Memory: every *buf from teptris_writer_drain and
 * teptris_writer_finish is malloc'd; free it with free(). */
typedef struct teptris_writer teptris_writer;

TEPTRIS_API teptris_writer *teptris_writer_new(void);
/* teptris_writer_new with explicit options; opts == NULL is the
 * default (teptris_writer_new). Returns NULL on allocation failure or
 * an unknown option value. */
TEPTRIS_API teptris_writer *teptris_writer_new_ex(const teptris_emit_options *opts);
TEPTRIS_API void teptris_writer_free(teptris_writer *w);
TEPTRIS_API teptris_status teptris_writer_feed(teptris_writer *w,
                                               const uint8_t *ops,
                                               size_t len);
/* Take the bytes emitted since the last drain as a malloc'd,
 * NUL-terminated buffer and reset the pending buffer; *buf is NULL and
 * *len is 0 when nothing is pending. Fails with the writer's sticky
 * status (or ERR_ALLOC) and leaves nothing pending. */
TEPTRIS_API teptris_status teptris_writer_drain(teptris_writer *w,
                                                char **buf, size_t *len);
TEPTRIS_API teptris_status teptris_writer_finish(teptris_writer *w,
                                                 char **buf, size_t *len);

typedef struct teptris_builder teptris_builder;

TEPTRIS_API teptris_builder *teptris_builder_new(void);
TEPTRIS_API void teptris_builder_free(teptris_builder *b);

TEPTRIS_API teptris_status teptris_builder_put_string(teptris_builder *b,
                                        const char *key, size_t key_len,
                                        const char *val, size_t val_len);
TEPTRIS_API teptris_status teptris_builder_put_integer(teptris_builder *b,
                                        const char *key, size_t key_len,
                                        int64_t v);
TEPTRIS_API teptris_status teptris_builder_put_float(teptris_builder *b,
                                        const char *key, size_t key_len,
                                        double v);
TEPTRIS_API teptris_status teptris_builder_put_boolean(teptris_builder *b,
                                        const char *key, size_t key_len,
                                        bool v);
/* kind is one of TEPTRIS_DATETIME_OFFSET, TEPTRIS_DATETIME_LOCAL,
 * TEPTRIS_DATE_LOCAL, TEPTRIS_TIME_LOCAL; fields must be zero where
 * the kind does not use them (offset only for OFFSET). */
TEPTRIS_API teptris_status teptris_builder_put_datetime(teptris_builder *b,
                                        const char *key, size_t key_len,
                                        teptris_kind kind,
                                        const teptris_datetime *dt);

TEPTRIS_API teptris_status teptris_builder_open_table(teptris_builder *b,
                                        const char *key, size_t key_len);
TEPTRIS_API teptris_status teptris_builder_open_array(teptris_builder *b,
                                        const char *key, size_t key_len);
/* like open_array but pinned inline ([..]) — for callers whose
 * lookahead knows the array is not a homogeneous table array */
TEPTRIS_API teptris_status teptris_builder_open_inline_array(teptris_builder *b,
                                        const char *key, size_t key_len);
TEPTRIS_API teptris_status teptris_builder_close(teptris_builder *b);
TEPTRIS_API teptris_status teptris_builder_finish(teptris_builder *b,
                                        teptris_document **out);

#ifdef __cplusplus
}
#endif

#endif /* TEPTRIS_TEPTRIS_H */
