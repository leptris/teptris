# Changelog

All notable changes to libteptris. The release workflow renames the
`[Unreleased]` section to the version being cut — write entries here
as they land on main.

## [Unreleased]

## [0.3.46] - 2027-01-02

### Added
- Freestanding `wasm32-unknown-unknown` build (issue #288): a `wasm/`
  kit compiles every engine TU for wasm with a self-contained libc shim
  (`wasm/shim/`, allocation over wasm linear memory; every external
  definition is weak so the engine links next to leptris's wasm shim in
  one canon-rs bundle without duplicate `strcmp`/`memcpy`/… symbols),
  a probe face (`wasm/main.c`), `wasm/build_probe.sh`, a node smoke
  (`wasm/run.js`) and a toml-test runner (`wasm/toml-test.js`). The
  build adds `-DRYU_ONLY_64_BIT_OPS` (no 128-bit multiply / compiler-rt
  in a freestanding link) and an `inttypes.h` shim header. Through the
  wasm probe the toml-test corpus matches the native CLI baseline: 1.1
  view 720 pass / 0 fail, 1.0 view 708 pass / 9 fail (the TOML
  1.1-legalized constructs the default grammar accepts). See
  [wasm/README.md](wasm/README.md).

### Fixed
- JSON Schema numeric identity no longer uses `long double`
  (`sv_equal` → `sv_int_float_equal`): int64 and double are compared
  exactly with range/integrality checks. Removes the binary128
  soft-float helpers (`__floatditf`/`__extenddftf2`/`__eqtf2`) that
  broke freestanding wasm links, and fixes MSVC (where `long double`
  is double) treating 9007199254740993 and 9007199254740992.0 as
  equal.

## [0.3.45] - 2027-01-01

### Added
- Streaming writer for exact numeric passthrough and incremental sinks
  (teptris-rs#127): op `0x10 RAW-NUMBER u32 len <bytes>` emits a
  validated TOML number lexeme verbatim (decimal/hex/oct/bin integers,
  floats, `inf`/`nan`; invalid text is `TEPTRIS_ERR_ARG`), so hosts can
  emit arbitrary-precision integers and `BigDecimal` spellings without
  an f64/i64 round-trip. `teptris_writer_drain(w, &buf, &len)` hands
  out the bytes emitted since the last drain as a malloc'd
  NUL-terminated copy and resets the pending buffer (NULL/0 when
  nothing is pending), for `io::Write`-style incremental sinks;
  `teptris_writer_finish` returns the remaining tail.
- `teptris_float_style` in `teptris_emit_options` (`float_style`
  reuses the first reserved slot; struct size and ABI layout are
  unchanged, zero = default): `TEPTRIS_FLOAT_STYLE_RUBY` spells
  non-finite and finite floats exactly as Ruby `Float#inspect` (the
  toml-rb rule) on `teptris_document_emit_ex` and
  `teptris_writer_new_ex` — fixed notation for decimal exponents
  -4..14 with `.0` on integral values (`100000000000000.0`,
  `0.0001`), digits split when the point falls inside the shortest
  digits (`1600979497362037.2`), otherwise `d.ddde±NN` with a signed
  >=2-digit exponent (`1.0e+15`, `1.5e-05`), and `nan`/`inf`/`-inf`.
  Verified identical to Ruby 4.1.0 `Float#inspect` on 160,964 doubles
  (all exponent buckets + random bit patterns). `TEPTRIS_FLOAT_STYLE_TERSE`
  keeps the canonical output byte-identical.

## [0.3.44] - 2027-01-01

### Added
- `teptris lsp` — a reference TOML language server (issue #278): stdio
  JSON-RPC 2.0 over the engine faces (LSP 3.17 subset). `initialize` /
  `initialized` / `shutdown` / `exit`; full-sync `didOpen` / `didChange`
  / `didClose` publishing multi-error parse diagnostics and JSON Schema
  2020-12 validation diagnostics (`--schema <file>` or a `#:schema`
  comment pointing at a local path / `file://` URI, relative to the
  document; remote schemas are warned about, never fetched);
  `textDocument/formatting` (canonical emit as one `TextEdit`);
  `textDocument/rename` through `teptris_node_table_rename_key` +
  `teptris_document_emit_preserving` (minimal `WorkspaceEdit` diff);
  `textDocument/definition` and `textDocument/hover` over the source
  map, node spans and DOM path resolution; `--strict-toml-1-0`. JSON
  framing and a small JSON DOM live in `cli/lsp_proto.c` (unit-tested,
  `test/unit/test_lsp_proto.cpp`); seven scripted CLI sessions in
  `test/cli_check.cmake`. No new exported C API symbols. Docs:
  [LSP.md](LSP.md), README CLI section.
- TOML 1.1 differential oracles (issue #277): `scripts/differential_1_1.py`
  compares teptris against toml-rs 1.2.3 (`scripts/diff_toml_rs`, a
  Cargo-locked batch driver over the Rust `toml` crate) and smol-toml
  1.9.1 (`scripts/diff_smol_toml`, an npm-locked Node driver run in
  Temporal mode with BigInt integers) on the full toml-test 1.1 view
  (218 valid + 502 invalid: accept/reject agreement and typed-JSON
  value-tree equality — floats as exact IEEE-754 doubles, datetimes
  normalized across spellings) plus the 9-shape fuzz seed corpus and
  the differential fixtures. 2026-12-31 local run per oracle: 227
  equal + 502 both-reject, zero unexplained divergences; the one
  recorded difference is CRLF normalization inside multi-line strings
  (teptris follows tomllib and normalizes to LF; toml-rs and smol-toml
  preserve CRLF; the TOML spec leaves newline normalization to the
  parser). Wired into the `differential` CI job alongside the intact
  tomllib differential. The toml-test pin `96fd088` is already the
  upstream main tip (v2.2.0 + 19 commits, 0 behind on 2026-12-31; the
  pin-freshness lane enforces it): 1.1 view 720/720, 1.0 view 708/9,
  strict 1.0 view 717/0.

### Changed
- Small-document parse memory (issue #284): the arena's first block is
  sized for the document (`teptris_arena_reserve`: input × 8 + 1 KiB,
  4 KiB floor) instead of always being a 64 KiB malloc/free — the
  fixed per-parse cost that dominated parses below ~4 KiB of input.
  `small.toml` parse+free 0.30 → 0.24 us (−23%, arm64 dev host,
  best-of-rounds median of 1000-iteration rounds); medium and large
  documents keep the same block sizes and counts. Applies to
  `teptris_parse`, `teptris_parse_batch` and
  `teptris_parse_diagnostics`.
- Streaming writer frames (issue #284): the writer keeps its first
  eight `wframe`s inline in the handle (`stack_frames`), so a small
  document's push/close cycle (root plus a handful of sections) never
  reaches calloc/free; deeper documents fall back to heap frames
  unchanged. Writer new+feed+finish+free on a 151-byte document:
  0.161 → 0.146 us (arm64 dev host, median of 1000-iteration rounds).
  Every binding's fused dump path goes through this writer.

## [0.3.43] - 2026-12-31

### Fixed
- `teptris_parse_diagnostics` no longer rescans the source for every
  error's line/column: `tep_fail_at` caches the line/BOL cursor on
  `teptris_parser` and extends it forward (issue #271). The recovery
  pass over a 350 KB many-error input (9,819 diagnostics) drops from
  2 s (release) / 14.5 s (ASan+UBSan) to 3.2 ms / 9.2 ms with identical
  diagnostics; the nightly `fuzz` lane's `fuzz_parse_diagnostics`
  timeout (three red nights) is fixed.
- `teptris_cst_emit` / `teptris_document_emit_preserving` no longer
  scan the owner table per keyvalue statement: the rename check uses a
  value-node index built once per emit (issue #274). A 452 KB
  single-table document (16,181 keys) drops from 6.3 s to 258 ms under
  ASan+UBSan; the `fuzz_cst` timeout is fixed.

## [0.3.42] - 2026-12-30

### Added
- Engine path lookup and node statement spans (issue #259):
  `teptris_document_lookup(doc, path, len, &node)` resolves a key path
  from the document root and `teptris_node_lookup(node, path, len,
  &node)` from any table or array node, under one engine-owned path
  grammar shared by every binding: dotted bare, basic-string (escapes
  decoded) and literal-string key components with 0-based decimal
  indices applied to arrays and arrays of tables (`items.0.sku`),
  whitespace around components and dots ignored, an empty path
  addressing the starting node. `TEPTRIS_ERR_ARG` on NULL arguments, a
  malformed path or a non-container starting node;
  `TEPTRIS_ERR_STATE` when the path does not resolve.
  `teptris_document_node_span(doc, node, &start, &end)` returns the
  source span of the statement that directly defines a node — a
  key/value value's `[value_start, value_end)` bytes or a `[table]` /
  `[[array-of-tables]]` header's statement bytes — and
  `TEPTRIS_ERR_STATE` for nodes with no statement of their own (root,
  implicit/dotted tables, array elements, inline members) or a
  source-less document; the CST is built lazily when the parse did not
  attach one. Tests: `test/unit/test_lookup.cpp` (12 cases); the
  `fuzz_cst` harness drives all three entrypoints with arbitrary path
  bytes. Bindings: follow-up.
- Format-preserving CST edits: rename a key and remove a table
  section (issue #260). `teptris_node_table_rename_key(doc, table,
  key, key_len, new_key, new_key_len)` takes decoded key names and
  replaces the key in place: the DOM entry's key/hash/index are
  updated and, when the document has source, the defining statement's
  key is edited — a simple `key = value` line or a dotted key line's
  last component takes the canonical TOML spelling of the new name,
  keeping spacing, the value's bytes and trailing comments; an inline
  table re-emits wholesale and a fresh inserted key emits under the
  new name. Sections, collisions, invalid/empty new names and absent
  keys are rejected. `teptris_document_table_remove(doc, table)`
  removes a section table (`[t]`), an array-of-tables element
  (`[[t]]`) or an array-of-tables array node (the whole `[[t]]`
  section) and its whole subtree: every header and key/value
  statement of the region and its descendant section regions is
  dropped whole-line (trailing comments included) from the preserving
  emit, the DOM entry is removed (an emptied array-of-tables drops its
  entry too, empty implicit ancestors are pruned so the canonical emit
  agrees with the preserving emit's parse), and the root, inline,
  implicit and dotted tables are rejected. Tests:
  `test/unit/test_cst.cpp` (10 new cases); the `fuzz_cst` harness
  drives both mutators with arbitrary inputs.
- CLI query surface (issue #261): `teptris get <file> <path> [--raw]`
  resolves a path through the engine grammar (`teptris_document_lookup`)
  and prints the value as natural JSON (rendered by the engine emitter:
  real numbers, JSON booleans, RFC 3339 datetimes, non-finite floats as
  null); `--raw` prints the value's exact source bytes when
  `teptris_document_node_span` yields a statement span and falls back to
  natural JSON otherwise (exit 1 missing path/invalid document, 2
  misuse/malformed path). `teptris diagnostics <file> [--json]` prints
  every `teptris_parse_diagnostics` error as `<line>:<column>: <message>`
  or a JSON array (`status` integer, `line`, `column`, `message`,
  `start`, `end`), exits 1 on any error and honors `--strict-toml-1-0`.
  `teptris sourcemap <file> [--json]` prints one line per statement
  (`kind`, `start`, `end`, `line`, `column`, `key`; kind
  `keyvalue|table|table_array|comment`) or a JSON array of the same
  objects; unknown/missing arguments exit 2. `teptris remove-table
  <file> <table-path>` and `teptris rename-key <file> <table-path> <key>
  <new-key>` perform the #260 CST edits in place via
  `teptris_document_lookup` + `teptris_document_emit_preserving` with
  `set`'s exit codes (0 edited, 1 not found/rejected state, 2
  misuse/arg); an empty `<table-path>` for `rename-key` is the root
  table. README CLI section, the new `cli_*` ctest cases and
  `scripts/validate.sh` CLI smoke cover each subcommand (success and
  failure exit codes). No new exported C API symbols.

### Fixed
- Undefined behaviour under `-fsanitize=undefined` (issues #264, #266):
  `teptris_sourcemap_find` computed `NULL + 0` on the empty key of a
  malformed key/value line in a failed-parse document's source map
  (now a valid empty slice), and the JSON Schema `contentEncoding:
  base64` decoder left-shifted a signed `int` accumulator past bit 31
  on payloads longer than 8 base64 digits (now a bounded unsigned
  accumulator; decoded bytes unchanged).

## [0.3.41] - 2026-12-29

### Added
- The concrete syntax tree path (issue #252): parse -> edit -> emit
  with every untouched byte kept. `teptris_options.flags =
  TEPTRIS_OPT_CST` attaches the CST at parse (one scan of the input;
  without the flag the parse path is byte-identical to before and
  `teptris_document_emit_preserving` builds the CST from the document's
  source on first use): every source statement is linked to the node it
  produced, with its byte span. The node mutators
  `teptris_node_set_value`, `teptris_node_table_set_value` (insert or
  replace), `teptris_node_table_remove` and `teptris_node_array_append`
  take the value's TEXT, validated by parsing it straight into the
  document's arena (the `teptris_edit_scalar` contract; a rejected
  text leaves the document untouched) and mark what changed.
  `teptris_document_emit_preserving` writes the ORIGINAL bytes back for
  everything else — comments, blank lines, indentation, spacing around
  `=`, trailing comments and CRLF endings survive; a replaced value
  takes only its own byte span, a removed key drops exactly its line,
  an inserted key lands after its owning table's last statement (a
  dotted key repeats its prefix; a source without a final newline gets
  one; fresh lines repeat the document's line ending). A mutated inline
  table or array re-emits wholesale. Sections are structure
  (replace/remove/append on a `[table]` or `[[array-of-tables]]` is
  `TEPTRIS_ERR_ARG`); a key inserted into a table that owns neither a
  header nor a statement (the implicit parent of `[a.b]`) makes the
  preserving emit `TEPTRIS_ERR_STATE` instead of dropping the key. The
  statement scanner behind the source map moved to `edit/stmts.c` and
  is shared with the CST. Tests: `test/unit/test_cst.cpp` (14 cases);
  fuzz harness `fuzz_cst` (byte-identical unmutated round trip,
  mutator accept/reject, spliced output parses + is idempotent, source
  map walk) rides the nightly lane. Bindings: follow-up.

## [0.3.40] - 2026-12-27

### Added
- Strict TOML 1.0 mode: `teptris_options.flags = TEPTRIS_OPT_STRICT_TOML_1_0`
  rejects the constructs TOML 1.1 legalized (`\e`, `\xNN`, optional
  seconds, inline-table newlines/comments/trailing comma) with the
  usual line/column/span error, so an accepted document is portable to a
  1.0-only parser; `flags == 0` keeps the default grammar byte-identical
  (the flag takes the options struct's first reserved word — same layout).
  CLI `--strict-toml-1-0` on every parse command;
  `TOML_VERSION=1.0 TOML_STRICT_1_0=1 scripts/toml-test-run.sh` reads
  717/0 (issue #248).
- Source-map spans (issue #250): `teptris_document_sourcemap(doc)`
  returns byte-exact statement spans over the parse input — one entry
  per key/value line, `[table]` / `[[array-of-tables]]` header, and
  comment (full-line or trailing) in source order, with the 1-based
  line/column, the input-backed key text, and the key and value byte
  spans; `teptris_sourcemap_find(m, "owner.name", ...)` resolves a
  dotted path to its statement under the edit API's path rules. Built
  on demand from the document's source — the parse path is untouched.
- Multi-error diagnostics (issue #249):
  `teptris_parse_diagnostics(data, len, opts, &diags)` runs the parse
  with statement-level recovery and returns every confirmed error in
  source order (one diagnostic per broken statement; semantic errors
  collected too); `teptris_diagnostics_count` / `_at` / `_free` read
  and release the list. Returns `TEPTRIS_OK` iff the list is empty; the
  first diagnostic is exactly `teptris_parse`'s error. The default
  parse path is untouched. New fuzz harness `fuzz_parse_diagnostics`
  asserts the agreement invariant in the nightly lane.
## [0.3.39] - 2026-12-21

### Added
- Emit string-style option (`teptris_emit_options.string_style`):
  `TEPTRIS_STRING_STYLE_BASIC` emits every string value and quoted key
  as a basic double-quoted string with Ruby toml-rb's escaping (`\"`,
  `\\`, `\b \t \n \f \r`, uppercase `\uXXXX` for the other control
  bytes), so bindings can match toml-rb output without a
  post-processor (teptris-rs#100); the default
  `TEPTRIS_STRING_STYLE_LITERAL` keeps the canonical literal-first
  text byte-identical. New entry points: `teptris_document_emit_ex`
  and `teptris_writer_new_ex` (opts NULL = default; unknown option
  values are `TEPTRIS_ERR_ARG` / NULL). Bare keys stay bare in both
  styles; the quoted-key basic path now shares the escaping rules
  (DEL escapes as `\u007F`, was raw).

## [0.3.38] - 2026-12-16

### Changed
- Emit/writer second fast-path round: the streaming writer caches the
  dotted section path (a header copies the prebuilt path instead of
  re-walking and re-quoting every ancestor), takes pending keys
  zero-copy from the op stream (copying only at a chunk boundary),
  decodes LE scalars/offsets with a memcpy fast path, pre-sizes the
  output from the op-stream length and fast-paths the section
  key/value prefix; the shared emit layer writes bare keys and literal
  strings in one pass (optimistic for short strings, the parser's SIMD
  stop-scan for long ones). Measured on the Rust binding dump tier
  (M1 Max, best-of-40): all 9 shapes ahead of toml 1.2.3 (cargo_like
  0.85x -> 1.05-1.08x, deep_tables 0.86x -> 1.23-1.29x, table_heavy
  0.89x -> 1.08-1.12x); Python dumps array_heavy flips from 0.93x to
  ahead of rtoml in local measurement.

## [0.3.37] - 2026-12-15

### Changed
- Emit and writer fast paths (the B5 lever's engine half): the shared
  writer layer gains a bare-key direct path (no stack round-trip), a
  two-digit integer writer and a single-reserve literal-string write;
  the document emitter runs one child pass on section-less tables and
  pre-sizes the output from the parse input (doc->src_len); the
  streaming writer recycles section frames through a freelist (was a
  ~300 B calloc/free per section).
  C emit 281-906 MB/s (was 262-757).
- Competitor pins refreshed: bench.yml and the bench-container
  Dockerfile move toml11 v4.2.0 -> v4.4.0 and tomlplusplus v3.4.0 ->
  v3.5.1, re-measured in run 6 (BEST-EVER.md cells + benchmarks/LEDGER.md):
  parse 4.0-18.0x the best competitor (364-559 MB/s), emit 2.1-33x
  tomlplusplus / 27-231x toml11 (262-757 MB/s).
- Ledger refresh (BEST-EVER.md): re-measured the Rust surface against
  toml 1.2.3 (the 1.2 serializer rewrite, 2026-11-04→11-25) — parse
  stays 9/9 (3.4-55x) and roundtrip stays 9/9 (2.1-38.6x); dumps is
  now an honestly-recorded 2/9 (B5: the seven scalar/table losses at a
  stable 0.37-0.53x, profiled floor, and the planned emit-walk lever).
  The serde cells are retired with the owner ruling that removed serde
  from teptris-rs (serde users use yeptris).

## [0.3.36] - 2026-12-13

### Fixed
- Schema compile: a string `$id` beginning with `/` no longer crashes
  a base-less compile. `teptris_uri_join`'s network-path branch read
  the base before the function's own NULL guard (the extended fuzz
  lane's second find, 2026-12-12 - one day after its first). The base
  read is guarded; a NULL base falls through to the absolute-path
  resolution as intended.

## [0.3.35] - 2026-12-12

### Fixed
- Schema compile: a non-string `$id` is rejected with a diagnostic
  instead of crashing. `collect_ids` fell through its string branch
  for the non-string kind and the resource registration then read the
  NULL base of a base-less compile - a SEGV the extended fuzz lane
  found on its first completed run (2026-12-12, the lane's own wall
  fix let it reach the find). The diagnostic path now also honors a
  collect-phase rejection (it previously consulted the error only
  when the node compile yielded nothing).

## [0.3.34] - 2026-12-03

### Fixed
- `idna_tables.h`'s IDNA map pool is emitted as compiler-concatenated
  4 KB literals instead of one ~17 KB string: MSVC caps a single
  literal (C2026 "string too big") and the one-literal form blocked
  every MSVC-linked consumer (the Rust windows leg). The pool is
  byte-identical - adjacent literals concatenate at translation time -
  and the generator chunks at the source, so regenerated tables stay
  MSVC-safe (#221).

## [0.3.33] - 2026-11-23

### Fixed
- The `noipa` attribute on the IDNA A-label decoder is removed: it
  never silenced the GCC false positive and broke LTO archive links
  on some vintages ("final link failed: bad value" at the consumer
  link). The release lane's exact-string filter carries the
  suppression; the decoder's stores remain provably bounded.

## [0.3.32] - 2026-11-23

### Fixed
- The IDNA A-label decoder rides `noipa` under GCC 15: the refreshed
  ubuntu image's optimizer models the punycode store (provably
  bounded by the max_out gates) as a size-0 write and flags it
  `-Wstringop-overflow` from a stage the diagnostic pragma cannot
  reach; the scratch pair also hoists to one declaration per domain
  walk. The warning-class false positive filtered exactly, in the
  release lane, with the drop condition dated.

### Changed
- The release automation lands: the two-phase flow (bump + CHANGELOG
  section rename -> release PR -> tag + notes extracted from the
  section), the engine-lockstep tooling, and the version part-macros
  move with the string again.

## [0.3.31] - 2026-11-13

### Fixed
- The ryu s2d `floor_log2` gains the 32-bit MSVC path: the gate was
  `_MSC_VER` alone, so a win32 (x86) build referenced
  `_BitScanReverse64`, an intrinsic that only exists off 64-bit x86
  (LNK2001 `__BitScanReverse64` on the teptris-py cp312-win32 wheel
  leg). The `_WIN64` build keeps the 64-bit intrinsic; the x86 split
  takes the hi word then the lo word via `_BitScanReverse`, with the
  zero case returning 64 as before.

## [0.3.30] - 2026-11-12

### Added
- The schema layer ships at zero divergence: the unified JSON Schema
  suite gate reads 1789/1789 — the 172-case format-precision campaign
  closed family by family (RFC 5322/6531/3986/3987/6570/3339/4122/
  5891/5892/5893/3492 + UTS #46 with generated Unicode tables, NFC,
  punycode — hostname and idn-hostname at full IDNA conformance).
- Windows test and CLI binaries carry an 8MB stack so the walk's
  512-hop depth cap holds its frame budget under MSVC/LTO.

### Changed
- CMake project VERSION aligned to version.h (they had drifted).
