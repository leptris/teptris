# teptris — TOML at library speed

[![ci](https://github.com/leptris/teptris/actions/workflows/ci.yml/badge.svg)](https://github.com/leptris/teptris/actions/workflows/ci.yml) [![fuzz](https://github.com/leptris/teptris/actions/workflows/fuzz.yml/badge.svg)](https://github.com/leptris/teptris/actions/workflows/fuzz.yml)

**Mission: be the best TOML parser and builder ever made — in C, in
Ruby, in Rust, and in JavaScript — measured, not claimed.** The bar,
the honest ledger, and the plan live in
[BEST-EVER.md](BEST-EVER.md); "parity" and "unmeasured" are gaps, not
wins.

An ultra-performance TOML 1.1 parser/writer in pure C99 — the TOML
sibling of [libleptris](https://github.com/leptris/leptris) (XML) and
[libyeptris](https://github.com/leptris/yeptris) (YAML+JSON). Zero
required runtime dependencies, stable C ABI, opaque handles.

Status: items 01–05, 07 (inline corpus) of the board are complete —
see `TODO.md` + `TODO.impl/`. Shipped: toml-test runner at 100%
(714/714, TOML 1.1 view), Ruby/Python bindings (teptris-ruby,
teptris-py), benchmarks, packaging.

## Build, test, validate

```sh
cmake -B build -S . -DCMAKE_BUILD_TYPE=Release   # LTO on by default
cmake --build build
ctest --test-dir build --output-on-failure
```

`scripts/validate.sh` is the pre-completion gate: clean
warnings-as-errors build → full tests → CLI smoke → leak check.

Sanitizer presets: `build-asan`, `build-ubsan` (TODO: tsan once the
thread contract lands with the batch API).

Freestanding wasm32 build (no OS libc): `./wasm/build_probe.sh`; see
[wasm/README.md](wasm/README.md).

## The TOML contract (the default, declared)

teptris implements the **TOML 1.1 draft as a strict superset of
1.0** — and that is the library's default contract, by owner decision
(2026-10-22, closing the #102 question):

- Every TOML 1.0 document parses unchanged.
- The draft's extensions are accepted by default: newlines and
  trailing commas inside inline tables, optional seconds in
  time-of-day, and the `\e` escape. (An earlier revision of this
  contract also claimed Unicode bare keys; the pinned toml-test 1.1
  grammar keeps them **invalid** — `invalid/key/special-character.toml`
  — and the parser correctly rejects them. The claim is withdrawn,
  owner-noted 2026-10-30.)
- Conformance is measured, not claimed: **720/720** on the toml-test
  1.1 view (pin `96fd088` = upstream main tip, v2.2.0 + 19 commits),
  and the 1.0 view is 708/9 — the nine accepts are exactly the
  1.1-legalized constructs above, listed in `scripts/toml-test-run.sh`.
- **Strict TOML 1.0 is a flag, not a fork**: `teptris_options.flags =
  TEPTRIS_OPT_STRICT_TOML_1_0` (CLI `--strict-toml-1-0`) rejects
  those constructs — `\e`, `\xNN`, optional seconds, inline-table
  newlines/comments/trailing commas — with the usual line/column/span
  error, so an accepted document is portable to a 1.0-only parser.
  Under the flag the 1.0 view reads **717/0**; 1.0 documents parse
  identically in both modes (API-CONVENTIONS.md).
- Value-level correctness beyond toml-test is differential-tested on
  every CI push with zero unexplained divergences. `scripts/differential.py`
  checks the Python `tomllib` reference (TOML 1.0) over the 266 valid
  cases + the 9-shape corpus in natural-JSON form; `scripts/differential_1_1.py`
  checks two TOML 1.1.0 implementations — toml-rs 1.2.3
  (`scripts/diff_toml_rs`) and smol-toml 1.9.1 in Temporal mode
  (`scripts/diff_smol_toml`) — over the full 1.1 view (218 valid + 502
  invalid: typed-JSON value-tree equality and accept/reject agreement)
  + the 9-shape fuzz seed corpus + differential fixtures. The one
  recorded difference is CRLF normalization inside multi-line strings
  (teptris follows tomllib and normalizes to LF; both Rust/JS oracles
  preserve CRLF), which the TOML spec leaves to the parser
  ("should feel free to normalize newline").

When the TOML specification finalizes 1.1, this contract is already
it; if the final text diverges from the draft, the change is an
engine patch-line event, measured and released like any other.

## The release law: every engine release ships every runtime

An engine release is not complete until **all four bindings publish
in the same wave**: teptris-ruby, teptris-py, teptris-rs, and
teptris-ts (owner rule, 2026-10-28). No exemptions — the "source +
link" binding ships too, carrying the engine-ref bump and whatever
honest content the wave has (a regression test, a bench tier), so
consumers can read the release as "validated against engine X.Y.Z".

Each binding follows the family versioning law (a binding version is
`{engine version}.{binding iteration}`; crates.io **matches the engine
version exactly** — teptris-rs 0.3.9 rides engine v0.3.9, owner
ruling 2026-10-30 — and npm keeps the compressed
`{engine major.minor}.{binding iteration}` form, since npm's own 0.3.9
is already published and the line cannot drop) and moves its engine
pin **in the same PR**. Every wave closes with a smoke of the
published artifact from its registry, asserting the engine version
inside and silence on stdout/stderr.

## The verification matrix (current standing)

| check | standing |
| --- | --- |
| unit + corpus suites | 226/226 green (scalars, datetimes, table define-semantics, errors with line:col + byte spans, emit goldens incl. the canonical-form reference artifact, roundtrip property, strict TOML 1.0, source-map spans, schema validation: the 2020-12 practical subset + tombi's Definition A suite at 1173/1173 + the four TOML/JSON policies + vendored cargo-like/pyproject-like manifests — [SCHEMAS.md](SCHEMAS.md)) |
| roundtrip property | parse → emit → parse tree equality + emit byte-stability over the corpus |
| ASAN | full suite green + fuzz smoke (truncations, mutations, random bytes) clean |
| parse matrix vs C/C++ references | teptris 379–547 MB/s, fastest on every shape vs tomlc99, tomlc17, cpptoml, toml11, tomlplusplus (4.1–9.8× the best competitor, run 7, 2026-12-15, M1 Max, min-of-10, pins toml11 v4.4.0 / tomlplusplus v3.5.1); the reproducible container X2 run at engine 0.3.38 (2026-12-16, ubuntu-24.04 x86_64) reads 304–838 MB/s, 2.8–6.2× — `benchmarks/LEDGER.md` |
| emit matrix | teptris 281–906 MB/s, 3.0–5.9× tomlplusplus / 11–89× toml11 (run 7, 2026-12-15); the 0.3.38 writer round adds a measured +0.5–62.5% emit A/B (run 8, 2026-12-16) — `benchmarks/LEDGER.md` |
| bindings | teptris-ruby, teptris-py, teptris-rs, teptris-ts — the tier verdicts live in `BEST-EVER.md` |
| toml-test (BurntSushi) | **100%** — 720/720 on the 1.1 view (pin 96fd088 = upstream main tip, v2.2.0 + 19 commits); the 1.0 view is 708/9 — the 9 accepts are TOML 1.1-legalized constructs, documented in `scripts/toml-test-run.sh`; strict 1.0 reads 717/0 |
| differential vs the reference implementations | **zero unexplained divergence** — `scripts/differential.py` (CLI natural-JSON vs a tomllib value-tree oracle, TOML 1.0): 266/266 toml-test valid cases + the 9-shape corpus, wired into the ci and fuzz lanes; `scripts/differential_1_1.py` (typed-JSON value-tree equality + accept/reject agreement, TOML 1.1.0): toml-rs 1.2.3 (`scripts/diff_toml_rs`) and smol-toml 1.9.1 in Temporal mode (`scripts/diff_smol_toml`) over the toml-test 1.1 view (218 valid + 502 invalid) + the 9-shape fuzz seed corpus + differential fixtures — 227 equal + 502 both-reject per oracle, one recorded spec-permitted difference (CRLF normalization inside multi-line strings); wired into the ci differential job |
| reproducible benchmarks | one container command reproduces the engine-tier numbers on any host — `scripts/bench-container/`, and a report-only CI job runs it on every main push |

Every engine-tier number reproduces from one container command
(pinned toolchain, pinned competitors, deterministic corpus —
`benchmarks/LEDGER.md`):

```sh
docker build -t teptris-bench -f scripts/bench-container/Dockerfile . && docker run --rm teptris-bench
```

## Fuzzing

Per-entrypoint libFuzzer harnesses under `test/fuzz/`, built with
`-fsanitize=fuzzer,address,undefined` and run nightly on a shared
generated corpus (budget split evenly; `workflow_dispatch` takes a
`minutes` override):

| target | surface |
| --- | --- |
| `fuzz_parse` | parse (input-driven `max_depth`) → full DOM walk through every typed accessor + `table_get` probes → emit → re-parse |
| `fuzz_parse_batch` | `teptris_parse_batch`: N-doc slicing, zeroing contract, per-document-failure docs, ERR_ALLOC path |
| `fuzz_parse_diagnostics` | `teptris_parse_diagnostics`: the recovery pass agrees with `teptris_parse` on the first error and never reports a diagnostic on a valid document |
| `fuzz_plan` | plan build → walk → every result accessor drained |
| `fuzz_dump` | builder op sequences → all three emitter views → flatten |
| `fuzz_edit` | format-preserving edit: splice + reject paths |
| `fuzz_cst` | concrete syntax tree: byte-identical round trip, mutator accept/reject, spliced output parses + is idempotent, source map walk |
| `fuzz_schema` | schema compile/validate: diag handback, recursive `$ref` memo, regex subset |

Found so far: two NULL-source `memcpy` UBs in dom clone growth
(v0.3.3), plus the harness's own OOB reads. Crash artifacts are
uploaded by the lane on failure.

## Schema validation

Validate TOML documents against JSON Schemas — the 2020-12 practical
subset, compiled once and reused across documents, with four
documented policies for the TOML/JSON incompatibilities (null, integer
identity, datetimes, non-finite floats). Audited against the 2026
state of the art — the official JSON Schema test suite (964/1011,
every miss a documented stance), tombi, and the modern jsonschema
crate: `unevaluatedProperties`/`unevaluatedItems` with full
annotation semantics, `$dynamicRef`/`$recursiveRef`, `contentSchema`,
and 23 enforced format names including tombi's TOML-native
`date-time-local`/`time-local`. Out-of-subset constructs are named at
compile, never silently ignored; errors come back as
`{"path", "schemaPath", "message"}` lists. The full contract, the
schema audit, keyword table and runtime surfaces live in
[`SCHEMAS.md`](SCHEMAS.md).

```sh
teptris validate --schema schema.json app.toml   # 0 valid, 1 invalid, 2 bad schema
```

## Descriptor plan ABI

Fused schema-descriptor materialization for framework adapters
(lutaml-model et al.): compile a plan once, walk a document once,
materialize only the planned keys. C header `src/include/teptris/plan.h`;
consumer contract and Ruby recipe in [`DESCRIPTOR_ABI.md`](DESCRIPTOR_ABI.md).

## API shape

```c
teptris_document *doc = NULL;
if (teptris_parse(data, len, NULL, &doc) != TEPTRIS_OK) {
    const teptris_error *e = teptris_document_error(doc);
    /* e->line, e->column (1-based), e->message */
}
const teptris_node *v = teptris_node_table_get(teptris_document_root(doc),
                                               "key", 3);
teptris_document_free(doc);
```

Key views point into the parse input (zero-copy); keep the input buffer
alive for the document's lifetime. Emitted TOML is canonical:
`parse(emit(d)) == d` and `emit(parse(emit(d))) == emit(d)`. The
reference artifact - the emitter's fixed point over every TOML
construct - is checked in at
[test/golden/canonical.toml](test/golden/canonical.toml) (contract +
regeneration rules in [canonical.md](test/golden/canonical.md)); CI
enforces byte-stable re-emission of that file and of the whole emit
surface (E6).

### Format-preserving edit

```c
char *out = NULL; size_t out_len = 0;
if (teptris_edit_scalar(src, len, "serve.port", "9090", &out, &out_len)
    == TEPTRIS_OK) {
    /* every byte of src survives except the one value's bytes */
    free(out);
}
```

`teptris_edit_scalar` rewrites exactly the value bytes of one
`key = value` line: comments, blank lines, formatting and CRLF endings
survive. Dotted paths address the key (a `[table]` prefix matches the
open section; a dotted key line may continue the section); multiline
strings and inline collections splice with parse-verified spans; the
replacement is the value's TEXT, validated by the engine. Absent key
→ `TEPTRIS_ERR_STATE`; malformed span or replacement →
`TEPTRIS_ERR_ARG`. Every runtime exposes it (see the bindings).

### Source-map spans

```c
teptris_sourcemap *m = teptris_document_sourcemap(doc);
teptris_span_entry e;
teptris_sourcemap_find(m, "owner.name", 10, &e);
/* e.value_start..e.value_end are the value's bytes in the input */
teptris_sourcemap_free(m);
```

`teptris_document_sourcemap` builds the byte-exact statement source map
of a parsed document (scanned on demand from the document's source — the
parse path is untouched): one entry per `key = value` line, `[table]`
/ `[[array-of-tables]]` header, and comment (full-line or trailing), in
source order, with the 1-based line/column, the input-backed key text,
and the key and value byte spans. `teptris_sourcemap_find` resolves a
dotted path to its statement under the edit API's path rules.

## CLI

```
teptris parse|to-json <file>   # typed-JSON tree (toml-test wire shape)
teptris format <file>          # canonical TOML
teptris validate <file>        # exit 1 with line:col on error
teptris validate --schema s.json <file>  # + JSON Schema (SCHEMAS.md)
teptris get <file> <path> [--raw]        # value at a key path, natural JSON
teptris diagnostics <file> [--json]      # every parse error, exit 1 on any
teptris sourcemap <file> [--json]        # one line per statement span
teptris set <file> <key.path> <value>    # format-preserving edit, in place
teptris remove-table <file> <table-path> # format-preserving section removal
teptris rename-key <file> <table-path> <key> <new-key>
                                         # format-preserving key rename
teptris lsp [--schema s.json] [--strict-toml-1-0]
                                         # stdio JSON-RPC 2.0 LSP 3.17
                                         # language server ([LSP.md](LSP.md))
teptris version
```

`get` resolves `<path>` with the engine path grammar (dotted bare,
basic-string and literal-string keys, 0-based decimal array indices
such as `items.0.sku`) and prints the value as natural JSON (real
numbers, JSON booleans, datetimes as RFC 3339 strings, non-finite
floats as `null`). `--raw` prints the value's exact source bytes when
the node has a statement span (a key/value value or a `[table]` /
`[[array-of-tables]]` header); nodes without one (root, array
elements, inline members) fall back to natural JSON. Exit codes: 0
printed, 1 path not found or invalid document, 2 misuse or malformed
path.

`diagnostics` runs the engine recovery pass and prints every confirmed
error, one per line as `<line>:<column>: <message>`; `--json` emits
`[{"status":<int>,"line":N,"column":N,"message":"...","start":N,"end":N}]`
(`status` is the engine `teptris_status` integer, `start`/`end` the
byte offsets of the offending position). Exit 0 when the document is
valid, 1 when any error is reported; `--strict-toml-1-0` is honored as
in `validate`.

`sourcemap` prints one line per statement,
`<kind>\t<start>\t<end>\t<line>\t<column>\t<key>` (`kind` is
`keyvalue`, `table`, `table_array` or `comment`; `<key>` is empty for a
comment); `--json` emits an array of
`{"kind":"...","start":N,"end":N,"line":N,"column":N,"key":"..."|null}`
objects. Missing or unknown arguments exit 2.

`set`, `remove-table` and `rename-key` edit the file in place with
every untouched byte preserved and return: 0 edited, 1 path or key not
found / rejected state, 2 misuse (a malformed path or replacement, a
non-section target for `remove-table`, or an invalid/colliding new key
for `rename-key`). An empty `<table-path>` for `rename-key` is the root
table; `remove-table` takes a section path (`table` or `items.0`). A
rejected edit leaves the document untouched.

`lsp` runs a reference TOML language server on stdin/stdout (stdio
JSON-RPC 2.0, LSP 3.17 subset) — nothing but protocol frames is written
to stdout. It implements `initialize`/`initialized`/`shutdown`/`exit`,
full-sync `textDocument/didOpen`/`didChange`/`didClose` with
`publishDiagnostics` (every confirmed parse error with its source span,
plus JSON Schema 2020-12 validation via `--schema <file>` or a
`#:schema <path>` comment), `textDocument/formatting` (canonical emit),
`textDocument/rename` (CST key rename as a minimal `WorkspaceEdit`),
and `textDocument/definition` / `textDocument/hover` for key paths
(statement spans from the source map and node spans). `--strict-toml-1-0`
makes the TOML 1.1-legalized constructs errors. A missing or invalid
`--schema` exits 2; a missing/invalid schema named by `#:schema` is
reported as a Warning diagnostic, and remote schemas are never fetched.
The full protocol surface and documented limits are in
[LSP.md](LSP.md).
