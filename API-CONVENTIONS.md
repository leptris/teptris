# API conventions review (Phase 5, item 12 — 2026-10-23)

Per surface: the native convention each binding aligns to, what holds,
and the deliberate divergences. The gate (BEST-EVER Phase 5): every
surface documents its ergonomics decisions and divergences — this file
is that documentation; the error-message half lives in
[ERRORS.md](ERRORS.md).

## Python — aligned to `tomllib` (stdlib)

- Holds: `loads(data)` (str or bytes) → dict with `str` keys;
  `TOMLDecodeError` carrying line/column; `dumps` (the stdlib has no
  dumps — the name follows `json`/`tomli_w`).
- Deliberate divergences, all additive: `TOMLDecodeError.span` (byte
  offsets, beyond tomllib's line/column); `loads_batch`, `loads_lazy`,
  `loads_doc`/`dumps_doc` (the perf surfaces — no stdlib analogue);
  `Descriptor` (the schema layer — type enforcement is the host's job,
  matching tomllib's philosophy of parse-only); `dumps_json_natural`.
  No `tomllib.load(fp)` — `loads` covers both input types.

## Ruby — aligned to `Tomlib`

- Holds: `Teptris::TOML.load/dump/load_file` with Tomlib's datetime
  contract (Time with zone for offsets, local Time, Date, "HH:MM:SS"
  strings for local times).
- Deliberate divergences: the `Teptris::TOML` namespace (Tomlib mounts
  the module at the top level — a second TOML gem cannot own that
  name); additive `load_batch`/`load_lazy`/`load_doc`/`dump_doc`/
  `dump_json_natural`/Descriptor; `ParseError#span` (E5 byte-offset
  range beyond Tomlib's line/column).

## Rust — aligned to the `toml` crate

- Holds: `loads`/`dump` — the crate's idiomatic pair. No serde by
  owner ruling 2026-12-06: the crate is dependency-free; projects that
  want serde over TOML-family data use yeptris (the YAML sibling) or
  the `toml` crate.
- Deliberate divergences: `Value` is teptris's own model
  (insertion-ordered tables, real datetime fields) — not
  `toml::Value`; the engine requires ownership of the parse input
  (`parse_buf(Vec<u8>)`), so `loads` copies — visible in the API,
  documented in the README; additive `dump_with(&Value, &EmitOptions)`
  (`StringStyle::Basic` = Ruby `toml-rb`'s basic double-quoted
  strings; `StringStyle::Literal` is `dump`'s canonical default),
  `Document::to_toml_string_with`, `dump_json_natural`, and the
  Descriptor crate.

## JavaScript — no native TOML convention exists

- The nearest references disagree (`smol-toml`: `parse`/`stringify`,
  following `JSON`; `@iarna/toml`: `parse`/`stringify` too).
- Deliberate divergence: `loads`/`dump`/`dumpJson` — the family-wide
  verb set, so the five surfaces read the same; `init()` for the wasm
  instantiation (the one wasm-mandated difference), `loadsDoc`/
  `dumpDoc` for the native roundtrip. `parse`/`stringify` aliases were
  considered and not added: two names for one function is a cost, and
  the family verb set is the documented contract.

## C — the reference

- The stable ABI (`teptris.h`) is the native convention everything
  else aligns to: opaque handles, `line:col` + byte-span errors,
  insertion-ordered tables, the builder/writer pair. Conventions for
  C TOML do not exist to diverge from.

## The format-preserving edit — one contract, four native surfaces (2026-11-02)

The editor is an engine capability (`teptris_edit_scalar`): rewrite
exactly the value bytes of one `key = value` line; every other byte of
the source survives (comments, blank lines, formatting, CRLF endings).
Dotted paths address the key — a `[table]` prefix matches the open
section, a dotted key line may continue it; multiline strings and
inline collections splice with parse-verified spans; a repeated
`[[header]]` edits the FIRST match. The replacement is the value's
TEXT, validated by the engine by parsing `k = <replacement>`.

Per surface (the native naming, the shared contract):

- **C**: `teptris_edit_scalar(src, len, keypath, replacement, &buf,
  &out_len)` — `TEPTRIS_ERR_STATE` on an absent key, `TEPTRIS_ERR_ARG`
  on a malformed span or replacement; `*buf` malloc'd, caller frees.
- **Rust**: `teptris::edit_scalar(&str, &str, &str) ->
  Result<String, Error>` — `Error(ERR_STATE)` / `Error(ERR_ARG)`;
  interior NULs in keypath/replacement are rejected (the engine
  strlen's them).
- **JS**: `edit(source, keyPath, replacement) -> string` — throws
  `Error` (the shim carries the engine status); typed in `index.d.ts`.
- **Ruby**: `Teptris::TOML.edit(source, key_path, replacement) ->
  String` — raises `Teptris::Error`.
- **Python**: `teptris.edit(source, key_path, replacement) -> str` —
  raises `ValueError` (tomllib-shape: decode failures are ValueError
  subclasses there too).

Cross-runtime parity battery: 8 cases × 4 runtimes from the registry
artifacts, byte-exact — see BEST-EVER's edit-dimension section.

## Format-preserving mutation — the concrete syntax tree (2026-12-27)

`teptris_edit_scalar` (above) rewrites ONE value by textual path. The
CST path (issue #252) generalizes it to parse → edit → emit: the
document keeps the link between every source statement and the node it
produced, the node mutators mark what changed, and
`teptris_document_emit_preserving(doc, &buf, &len)` writes the
original bytes back for everything else (comments, blank lines,
indentation, spacing, trailing comments, CRLF endings).

- **C**: `teptris_options.flags = TEPTRIS_OPT_CST` attaches the CST at
  parse (one scan; without the flag the parse path is unchanged and
  the first `teptris_document_emit_preserving` call builds it from the
  document's source). Mutators: `teptris_node_set_value(doc, node,
  text, len)`, `teptris_node_table_set_value(doc, table, key, key_len,
  text, len)` (insert or replace), `teptris_node_table_remove(doc,
  table, key, key_len)`, `teptris_node_array_append(doc, array, text,
  len)`. Bindings: follow-up (the ruby/ts/rs `edit` doors get a
  document-level `set`/`dump_preserving` pair on top of these).

Decisions:

- **Value TEXT, not typed setters** — one mutator per shape instead of
  five per scalar kind; the text is validated by parsing it into the
  document's arena, so a rejected text is `TEPTRIS_ERR_ARG` and the
  document is untouched. The canonical spelling of the parsed value is
  what the splice writes (literal strings, `{a = 1}` inline tables).
- **The read API's handles are the write API's handles** — mutators
  take the same `const teptris_node *` and write through the owning
  document; a replaced node keeps its address (every handle and every
  CST statement stay valid).
- **Sections are structure** — a `[table]` table or a
  `[[array-of-tables]]` array cannot be replaced, removed or appended
  as a value (`TEPTRIS_ERR_ARG`); removing a whole section is a
  follow-up.
- **Splice granularity** — a replaced value takes only its byte span;
  a removed key drops exactly its line (trailing comment included,
  comments and blank lines around it kept); an inserted key lands after
  its owning table's last statement, or right after the header of a
  table without one (a dotted key repeats its written prefix; the root
  inserts before the first header). A changed inline table or array
  re-emits wholesale: comments INSIDE it do not survive — documented,
  and the one place the CST is lossy.
- **Nothing is silently dropped** — an inserted key whose table owns
  neither a header nor a statement (the implicit parent of `[a.b]`)
  fails the emit with `TEPTRIS_ERR_STATE`; a builder document (no
  source bytes) too.
- **Idempotent** — the marks are not consumed; the canonical
  `teptris_document_emit` sees the same DOM and ignores them, so
  `emit(parse(emit_preserving(x))) == emit(x)`.

## Schema validation — compile once, validate many (2026-11-02)

`teptris/schema.h`: `teptris_schema_compile(json, len, &sch, &diag,
&diag_len)` compiles the 2020-12 practical subset into an immutable,
arena-backed handle; unsupported constructs are rejected at compile
with one malloc'd `{"error": ...}` diag (freed by
`teptris_diag_free`). `teptris_schema_validate` /
`teptris_schema_validate_doc` walk a document once and hand back one
malloc'd JSON array of `{"path", "schemaPath", "message"}` objects
(`"[]"` = valid; freed with `free()`). A document that does not parse
reports `TEPTRIS_ERR_SYNTAX` with no buffer. The four TOML/JSON
policies (null, integer identity, datetimes, non-finite floats) are
contract, not convention — [SCHEMAS.md](SCHEMAS.md) is the authority.
Bindings surface it as compiled-schema handles (C/RS/JS/Ruby/Py), with
the error list decoded into each runtime's native shape.

## Emit string style — toml-rb parity (2026-12-21)

`teptris.h` carries `teptris_string_style` + `teptris_emit_options` on
the emit entry points `teptris_document_emit_ex` and
`teptris_writer_new_ex` (`opts == NULL` is the canonical default;
unknown option values are `TEPTRIS_ERR_ARG` / NULL).
`TEPTRIS_STRING_STYLE_BASIC` writes every string value and quoted key
as a basic double-quoted string with Ruby `toml-rb`'s escaping (`\"`,
`\\`, `\b \t \n \f \r`, uppercase `\uXXXX` for the other control
bytes); bare keys stay bare; `TEPTRIS_STRING_STYLE_LITERAL` keeps the
canonical literal-first text byte-identical.

- **C**: `teptris_document_emit_ex(doc, &opts, &buf, &len)` /
  `teptris_writer_new_ex(&opts)` — `TEPTRIS_STRING_STYLE_BASIC`.
- **Rust**: `dump_with(&Value, &EmitOptions)` and
  `Document::to_toml_string_with(&EmitOptions)` —
  `EmitOptions { string_style: StringStyle::Basic }` (teptris-rs#100;
  replaces lutaml-rs's `ruby_toml_quotes` post-processor).

## Writer raw numbers, drain and Ruby float style (2027-01-02)

The streaming writer gains an exact-number op and an incremental sink,
and the emit options gain a Ruby `Float#inspect` spelling
(teptris-rs#127):

- **Raw number op `0x10`**: `RAW-NUMBER u32 len <bytes>` emits a TOML
  number lexeme verbatim after validating it against the TOML 1.0
  number grammar (signed/unsigned decimal, `0x`/`0o`/`0b` integers,
  floats with fraction/exponent, underscores between digits, no
  leading zeros, signed `inf`/`nan`). Anything else is
  `TEPTRIS_ERR_ARG`. It is keyed like any scalar at a table/inline
  table value position and keyless inside an array. Hosts use it for
  values i64/f64 cannot carry (big integers, `BigDecimal` lexemes such
  as `0.15e1`).
- **`teptris_writer_drain(w, &buf, &len)`**: takes the bytes emitted
  since the last drain as a malloc'd, NUL-terminated copy and resets
  the pending buffer (`*buf == NULL`, `*len == 0` when nothing is
  pending; the writer keeps its capacity). A sticky writer error is
  returned with nothing pending. `teptris_writer_finish` still returns
  the remaining tail as before; drains and finish concatenated equal
  the single-shot output.
- **`teptris_float_style`**: `teptris_emit_options.float_style`
  (replaces the first reserved word; same 16-byte struct, zero =
  default) selects `TEPTRIS_FLOAT_STYLE_TERSE` (canonical, unchanged)
  or `TEPTRIS_FLOAT_STYLE_RUBY` (Ruby `Float#inspect` / toml-rb):
  fixed for decimal exponents -4..14 with `.0` on integral values,
  digits split when the point falls inside the shortest digits,
  otherwise `d.ddde±NN` with a signed two-or-more-digit exponent;
  `nan`/`inf`/`-inf`. Works on `teptris_document_emit_ex` and
  `teptris_writer_new_ex`; unknown values are `TEPTRIS_ERR_ARG`/NULL.
- **Rust** (teptris-rs#127, same wave): `Value::RawNumber(String)`,
  `FloatStyle::Ruby`, `EmitOptions { string_style, float_style }` +
  `EmitOptions::toml_rb()`, and the streaming `Writer<W: io::Write>`.

## Strict TOML 1.0 mode — portability validation (2026-12-27)

The default grammar is the TOML 1.1 draft as a strict superset of 1.0
(owner decision 2026-10-22). `teptris_options.flags` (the first
reserved word of the frozen options struct; zero = today's behaviour)
carries `TEPTRIS_OPT_STRICT_TOML_1_0`: reject the constructs 1.1
legalized so an accepted document is portable to a 1.0-only parser —
`\e`, `\xNN`, optional seconds in times/date-times, and newlines,
comments or a trailing comma inside inline tables. The error names the
construct with the usual line/column/E5 span; nothing else changes
(arrays stay lenient; 1.0 documents parse identically in both modes).
`scripts/toml-test-run.sh` with `TOML_VERSION=1.0 TOML_STRICT_1_0=1`
reads 717/0 (the 9 legalized invalid/ accepts flip to rejects).

- **C**: `teptris_parse(data, len, &opts, &doc)` with
  `opts.flags = TEPTRIS_OPT_STRICT_TOML_1_0` (and `teptris_parse_batch`);
  CLI `teptris validate --strict-toml-1-0 file`.
- **Ruby**: `Teptris::TOML.load(src, strict: :toml_1_0)` (and
  `safe_load`, `load_doc`, `load_file`).
- **Python**: `teptris.loads(src, strict_toml_1_0=True)`.
- **Rust**: `LoadOptions::strict_toml_1_0(true)`.
- **JavaScript/TypeScript**: `loads(src, { strictToml10: true })`.

## Source-map spans (2026-12-27)

`teptris_document_sourcemap(doc)` builds the statement source map of a
parsed document (issue #250): one `teptris_span_entry` per statement in
source order — `TEPTRIS_SPAN_KEYVALUE`, `TEPTRIS_SPAN_TABLE`,
`TEPTRIS_SPAN_TABLE_ARRAY`, `TEPTRIS_SPAN_COMMENT` (full-line and
trailing). Every entry carries the `[start_offset, end_offset)` byte span
of the statement, the 1-based line/column of its first byte, and the
input-backed key text (`key`/`key_len`, `key_start`/`key_end`);
key/value statements also carry `[value_start, value_end)`. Offsets are
UTF-8 byte offsets into the parse input (the same contract as
`teptris_error.start_offset`); the map is built on demand from the
document's source and borrows the input (builder-built documents have
none: NULL). `teptris_sourcemap_find(m, path, len, &out)` resolves a
dotted path to its key/value statement under the same textual path
rules as `teptris_edit_scalar`.

- **C**: `teptris_document_sourcemap` / `teptris_sourcemap_count` /
  `teptris_sourcemap_get` / `teptris_sourcemap_find` /
  `teptris_sourcemap_free`.
- **Ruby**: `Teptris::TOML.load_doc(src).sourcemap` (enumerable of
  `Teptris::Span`), `doc.span("owner.name")`.
- **Python**: `teptris.loads_doc(src).sourcemap()`.
- **Rust**: `teptris::sourcemap(src)`.
- **JavaScript/TypeScript**: `sourcemap(src)`.

## Multi-error diagnostics (2026-12-27)

`teptris_parse_diagnostics(data, len, opts, &diags)` (issue #249) runs
the parse with statement-level recovery: after a failure it records the
diagnostic and resynchronizes at the next line that can start a
statement (a column-0 `[`, `#`, or `key =` line; continuation lines of
a broken multiline value are skipped), so one broken statement yields
one diagnostic and cascades are suppressed. The list is in source
order and semantic errors (duplicate keys, redefinitions) are collected
too. Returns `TEPTRIS_OK` iff the list is empty, otherwise the first
diagnostic's status; `teptris_diagnostics_at(d, 0)` is exactly what
`teptris_parse` reports for the same input. The default parse path is
untouched.

- **C**: `teptris_parse_diagnostics` / `teptris_diagnostics_count` /
  `teptris_diagnostics_at` / `teptris_diagnostics_free`.
- **Ruby**: `Teptris::TOML.validate(src)` → array of diagnostics.
- **Python**: `teptris.diagnostics(src)`.
- **Rust**: `teptris::diagnostics(src)`.
- **JavaScript/TypeScript**: `diagnostics(src)`.
