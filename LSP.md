# teptris lsp — the reference TOML language server

`teptris lsp` is a stdio JSON-RPC 2.0 language server (LSP 3.17 subset)
built only on the engine faces: multi-error diagnostics
(`teptris_parse_diagnostics`), the statement source map
(`teptris_document_sourcemap`), node statement spans
(`teptris_document_node_span`), path lookup (`teptris_document_lookup`),
CST edits (`teptris_node_table_rename_key`,
`teptris_document_emit_preserving`), canonical emit
(`teptris_document_emit`) and JSON Schema 2020-12 validation
(`teptris_schema_compile_ex` / `teptris_schema_validate_doc`).

```sh
teptris lsp                       # stdio server
teptris lsp --schema schema.json  # validate every document against one schema
teptris lsp --strict-toml-1-0     # reject TOML 1.1-legalized constructs
```

## Protocol

- Framing: `Content-Length: N\r\n\r\n` + N bytes of UTF-8 JSON. On
  input the header terminator may also be LF-only and unknown headers
  (e.g. `Content-Type`) are ignored. Output is always CRLF-framed, one
  message per frame, flushed.
- **Nothing but JSON-RPC frames is written to stdout.** Diagnostics are
  delivered through `textDocument/publishDiagnostics` notifications;
  startup errors (usage, an unusable `--schema`) go to stderr and exit
  2.
- Single-threaded, sequential processing. `shutdown` then `exit` exits
  0; `exit` without `shutdown` exits 1 (LSP convention). EOF on stdin
  also ends the server (0).
- Before `initialize`, requests get `-32002 Server not initialized`;
  after `shutdown`, requests get `-32600`. Unknown requests get
  `-32601 Method not found`; malformed JSON gets `-32700 Parse error`
  and the server keeps reading. Unknown notifications (`didSave`,
  `$/cancelRequest`, `$/setTrace`, workspace notifications) are
  ignored.
- Positions are UTF-16 code units (`positionEncoding: "utf-16"`), the
  LSP default.

## Capabilities

```json
{
  "positionEncoding": "utf-16",
  "textDocumentSync": { "openClose": true, "change": 1 },
  "documentFormattingProvider": true,
  "renameProvider": true,
  "definitionProvider": true,
  "hoverProvider": true
}
```

`change: 1` is full-text sync: `textDocument/didChange` takes
`contentChanges[].text` as the complete new document.

## Methods

| method | behaviour |
| --- | --- |
| `initialize` | returns the capabilities above and `serverInfo` (`name: "teptris"`, engine version) |
| `initialized` | notification, accepted and ignored |
| `textDocument/didOpen` | stores the document and publishes diagnostics |
| `textDocument/didChange` | replaces the document text (full sync) and republishes diagnostics |
| `textDocument/didClose` | drops the document and publishes an empty diagnostic list |
| `textDocument/formatting` | canonical TOML via `teptris_document_emit` as one `TextEdit` replacing the document; `[]` when already canonical; `null` when the document does not parse |
| `textDocument/rename` | `WorkspaceEdit` (`changes[uri]`) with one `TextEdit`: the minimal changed span between the original text and `teptris_document_emit_preserving` after `teptris_node_table_rename_key`; `null` when the rename is rejected (invalid/colliding name, non-key position) |
| `textDocument/definition` | `Location` of the statement that defines the key path under the cursor (the enclosing `key = value` line, `[table]` or `[[array-of-tables]]` header), or `null` |
| `textDocument/hover` | `Hover` (markdown): the key path, the node kind and a natural-JSON preview of a scalar value (or `table`/`array` shape), with the token range, or `null` |

### Diagnostics

Every `didOpen`/`didChange` publishes `textDocument/publishDiagnostics`
with `source: "teptris"`:

- **Parse diagnostics** (`code: "parse"`, severity Error): every error
  the engine recovery pass confirms, in source order, at the engine's
  byte span (a multi-error document yields every error, not just the
  first). `--strict-toml-1-0` makes the TOML 1.1-legalized constructs
  errors.
- **Schema diagnostics** (`code: "schema"`, severity Error): JSON Schema
  2020-12 validation against the associated schema, one diagnostic per
  schema error object, positioned at the value's node statement span
  when the engine path lookup resolves it and the node has a span of
  its own (file start otherwise). Messages are
  `"<path>: <message>"` (or just `<message>` for the document root).
  Schema validation runs only when the document parses.
- **Schema association** (first match wins): the `--schema <file>` CLI
  option applies to every document; otherwise the first `#:schema
  <value>` comment in the leading comment block sets the schema. `<value>` may be an absolute
  path, a `file://` URI, or a path relative to the document's file URI.
  Remote `http(s)://` schemas are **not fetched** (the library never
  touches the network): a Warning diagnostic names the skipped URI. A
  missing or invalid schema yields a Warning diagnostic instead of
  silently disabling validation.
- Compiling a schema caches it by path and recompiles only when the
  schema file's bytes change.

### Rename

The rename target is the key of the `key = value` statement containing
the position: the last component of a dotted key (`a.b = 1` renames
`b` in table `a`), resolved with the source map and DOM walking — so
keys inside the current element of an array-of-tables (`[[items]]`)
resolve to that element. The new name is the decoded key name handed
to `teptris_node_table_rename_key` (canonically spelled on output: bare
when possible, quoted otherwise); a collision or invalid name is `null`.
The returned edit is the byte diff between the old source and
`teptris_document_emit_preserving`, so untouched bytes are never
rewritten in the client.

Limits: only the final key component of a key/value statement is
renameable (renaming a table header or an intermediate dotted component
returns `null`); keys inside inline tables are not separately
addressable (the enclosing statement's key is).

### Definition and hover

The cursor on a key resolves the path prefix up to the component under
the cursor: `name` in `[t]` resolves `t.name`, `owner` in
`[owner.sub]` resolves the `owner` table, `sku` under `[[items]]`
resolves the key in the current array element. The value node is
resolved from the enclosing section table (array-of-tables descend to
the current element by occurrence order). Definition uses
`teptris_document_node_span` to find the defining statement and widens
it to the whole source-map statement; nodes without a span of their own
(implicit/dotted tables, inline members) fall back to a DOM-identity
walk over the source map. Hover shows the path, node kind, and a
natural-JSON preview for scalars.

## Tests

- `test/unit/test_lsp_proto.cpp` — JSON DOM parse/serialize and
  Content-Length framing (CRLF/LF headers, extra headers, truncated
  bodies, malformed frames, embedded NUL bytes).
- `test/cli_check.cmake` cases `lsp_session`, `lsp_schema`,
  `lsp_schema_cli`, `lsp_bad_schema`, `lsp_protocol`,
  `lsp_exit_no_shutdown` and `lsp_strict` — scripted sessions through
  the built binary covering initialize, multi-error diagnostics,
  full-sync `didChange`, formatting, rename, hover, definition, schema
  validation (`#:schema` absolute and relative, `--schema`), protocol
  errors and exit codes.
