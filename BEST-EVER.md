# BEST-EVER — the mission and the plan

**Mission: be the best TOML parser and builder ever made — in C, in
Ruby, in Rust, and in JavaScript — measured, not claimed.**

teptris is one engine (pure C99) with four native surfaces. A win in
the engine is a win everywhere; a gap in any surface × dimension is a
family gap. This document is the bar, the current honest standing, and
the plan to close every remaining gap. It is refreshed at every
release.

## Mission status

**The ledger table below carried no GAP cells at 2026-11-11; the
2026-12-15 B5 re-opening was closed the same day, and the 2026-12-16
engine v0.3.38 wave closed the remaining measured loss cells (the
Rust dump trio + scalar-string parity, the Python dump array-heavy
cell, and the JavaScript dump near-ties).** Every speed cell in the
family ledger now reads measured-best with dated evidence: the C
engine is fastest on every parse and emit shape, and each binding
wins its parse, dump and roundtrip cells against the best competitor
in its ecosystem (the source runs and competitor versions are recorded
in the table and in benchmarks/LEDGER.md).

**Ruby 4.1 (GA 2026-12-25) rides the family (teptris-ruby 0.3.40.0,
2026-12-28):** the fat gems carry per-minor extensions through 4.1 —
the 4.1 gnu/darwin extensions are compiled by 4.1.0 final (a
3.3-compiled 4.1 ext is wrong by layout: `rb_data_type_t` grew a
member in 4.1); the Windows ucrt gems carry 4.1 since 0.3.39.6
(RubyInstaller 4.1), and mswin Ruby 4.1 installs the source gem. The
4.1 tier is measured — 2026-12-28 lang-tier run, YJIT off / on
([LEDGER](benchmarks/LEDGER.md)). The ledger's Ractor-pool dead end was
rechecked on 4.1.0: the pool completes now (the 3.4 hang is gone) but
stays 1.49× slower than sequential — sequential per-doc loading
remains the batch verdict ([LEDGER](benchmarks/LEDGER.md)).

**Engine 0.3.41-0.3.42 (2026-12-29/30) and the 0.3.42.0 / 0.4.9 /
0.3.51 binding wave:** the editor, diagnostic and query faces land on
every surface — the statement source map (`teptris_document_sourcemap`
/ `teptris_sourcemap_find`), the multi-error recovery pass
(`teptris_parse_diagnostics`), the CST format-preserving edit set
(`teptris_node_set_value` / `table_set_value` / `table_remove` /
`array_append` / `table_rename_key`, `teptris_document_table_remove`,
`teptris_document_emit_preserving`), engine path lookup
(`teptris_document_lookup` / `teptris_node_lookup` /
`teptris_document_node_span`, one TOML path grammar with array
indices) and the CLI query surface (`teptris get` / `diagnostics` /
`sourcemap` / `remove-table` / `rename-key`). Every binding exposes
the same faces (`Doc#get` / `Doc.get` / `Document::get` / `doc.get`,
source map, diagnostics, CST edits); the JS surface adds the exact
numeric model (`loads`/`dump` `exact` option: BigInt integers,
float-preserving round trip). Two UBSan findings were fixed (the
source-map empty-key slice and the base64 decoder accumulator shift);
the unit suite and `fuzz_cst` driver run UBSan-clean.

**Neutral benchmark exposure (2026-12-31):** the independent toml++
benchmark methodology (marzer/tomlplusplus v3.5.3,
`benchmarks/compare/compare.py`) is reproduced in `benchmarks/neutral/`
(issue #276): the same 14 documents (byte-verified against the upstream
2026-12-29 run), parse + format back to TOML, 0.5 s per measurement,
fastest of 3 rounds, geometric-mean relative speed. teptris 0.3.43
measures **1.88× / 1.51×** toml++ v3.5.3 on parse (small / large) and
**2.27× / 2.32×** on format — **2.80× / 1.93×** and **3.44× / 3.07×**
against the v3.5.2 baseline of the 2026-12-22 table — and leads the
C/C++/Rust/JS/Python field (CPU-time measured, hosted on a contended
machine, load 224; the host's wall-clock run reads 1.95×/1.55× and
2.32×/2.33×). Host, pins, validation and artifact are in
[LEDGER](benchmarks/LEDGER.md). The upstream patch (driver + `compare.py`
entry, verified locally against `e2d7b895`) is ready for the owner.

**Engine 0.3.43–0.3.46 and the 0.3.43.0 / 0.4.11 / 0.3.52 → 0.3.46.0 /
0.4.14 / 0.3.55 waves (2027-01-01/02):** the reference TOML language
server (`teptris lsp`), the TOML 1.1 differential oracles (toml-rs
1.2.3 + smol-toml 1.9.1), the streaming writer (`RAW-NUMBER` op,
`teptris_writer_drain`, `teptris_float_style` matching Ruby
`Float#inspect`) and the freestanding `wasm32-unknown-unknown` build
kit (weak-symbol libc shim, toml-test 1.1 view 720/0 through wasm)
landed across the waves. The 0.3.44 performance round sized the
arena's first block for small documents and kept the first writer
frames inline in the handle; teptris-ruby bulk-inserted hash pairs
and stack-copied small inputs, teptris-py borrowed `str` UTF-8, and
teptris-ts reused a persistent wasm input scratch; teptris-rs added
`Value::RawNumber`, `FloatStyle::Ruby`, the streaming `Writer`, and
the target-gated `wasm` feature (crate 0.4.14). The schema int64/double
identity dropped `long double` (`sv_int_float_equal`), fixing MSVC
and freestanding wasm links. moxml/canon-rs#91 merged the wasm TOML
bundle via teptris 0.4.14 (unblocking canon-ts#18).

**Schema completeness (2026-11-12):** the unified-suite adoption
closed at **1789/1789 — zero divergences** on the entire official
JSON Schema test suite (draft-agnostic model, assertion-stance
formats included). The format battery is real RFC/Unicode engines,
not crate mirrors — RFC 5322/6531/3986/3987/6570/3339/4122/5891/5892/
5893/3492 and UTS #46 (generated tables). See SCHEMAS.md.

## The bar — six dimensions

A surface can call itself best only when every dimension below is
either (a) measured best with published numbers, or (b) explicitly
N/A with a stated reason. **"At parity" is not best. "Unmeasured" is
not best.**

1. **Correctness** — TOML 1.1 superset; 100% on toml-test (1.1 and 1.0
   views); differential-tested against reference implementations.
2. **Speed** — fastest parse AND emit, on every corpus shape, vs the
   best native competitor in each ecosystem.
3. **Memory safety** — sanitizer-clean (ASan/UBSan/TSan); one fuzz
   harness per public entrypoint run nightly; no UB, no leaks, and a
   library that never writes to stdout/stderr on normal paths.
4. **Ergonomics** — idiomatic per language: `tomllib` shape in Python,
   `tomlib` shape in Ruby, idiomatic Rust value model, real TypeScript
   types; the Descriptor plan ABI for framework adapters that need
   planned-key materialization at engine speed.
5. **Packaging** — prebuilt artifacts on every registry (rubygems,
   PyPI, crates.io, npm), self-publishing pipelines, and every
   published artifact smoke-tested *from the registry*.
6. **Truthfulness** — a version number is a claim about the engine
   inside ({engine}.{iteration} law; the pin moves in the same PR as
   the bump). Every number in the ledger carries a date, a host, and a
   competitor version. Measurement limits are stated (±25% cross-host
   ref rule; best-of-≥40 for binding benches).

## The ledger — current honest standing

Last refreshed: 2027-01-02 (engine v0.3.46 family; the Ruby/Python/
Rust/TS columns carry the 0.3.46 wave — ruby/py 0.3.46.0, rs 0.4.14,
ts 0.3.55; the Ruby columns keep the 2026-12-28 Ruby 4.1.0 tier run;
the measured speed cells keep their original date + host — new
capability cells carry theirs).

| dimension | C engine | Ruby | Python | Rust | JS/TS |
| --- | --- | --- | --- | --- | --- |
| correctness | 720/720 toml-test (1.1 view, pin 96fd088 = upstream main tip, v2.2.0 + 19 commits); the 1.0 view is 708/9 (strict 1.0: 717/0) — the 9 accepts are TOML 1.1-legalized constructs, documented in `scripts/toml-test-run.sh` | parity specs vs tomllib-shape | tomllib-shape parity | toml-test via engine | toml-test via engine |
| differential vs references | **zero unexplained divergences** — three oracles under the CI `differential` job: tomllib (`scripts/differential.py`, TOML 1.0: 266 valid + 9-shape corpus; also the nightly post-fuzz lane) and toml-rs 1.2.3 (`scripts/diff_toml_rs`) + smol-toml 1.9.1 Temporal mode (`scripts/diff_smol_toml`) through `scripts/differential_1_1.py` (TOML 1.1.0: typed-JSON value-tree equality + accept/reject agreement) over the toml-test 1.1 view (218 valid + 502 invalid) + the 9-shape fuzz seed corpus + differential fixtures. 2026-12-31 local run per oracle: 227 equal + 502 both-reject, one recorded spec-permitted difference (CRLF normalization inside multi-line strings — teptris follows tomllib to LF, both oracles preserve CRLF; the TOML spec leaves it to the parser) | rides the engine lane | rides the engine lane | rides the engine lane | rides the engine lane |
| speed: parse | **best** — 4.1–9.8× the best C/C++ competitor, every shape (379–547 MB/s, run 7: 2026-12-15, M1 Max, min-of-10, pins toml11 v4.4.0 / tomlplusplus v3.5.1); the reproducible container X2 run at engine 0.3.38 (2026-12-16, ubuntu-24.04 x86_64) reads 303.8–838.0 MB/s, 2.8–6.2×; neutral toml++-methodology reproduction (2026-12-31, M1 Max, 14 upstream docs, best-of-3, CPU-time measured on a contended host, load 224): 1.88×/1.51× toml++ v3.5.3 parse (small/large), 2.80×/1.93× v3.5.2, leading all 7 competitors | **best** — 9/9, 3.3–11.2× tomlrb, 3.3–1,393× tomlib (2026-12-16 CI run, ubuntu-26.04, Ruby 3.3.14, best-of-12); Ruby 4.1.0 (2026-12-28 CI run, ubuntu-26.04, tomlib 0.7.3 / tomlrb 3.0.0, best-of-12): 9/9, 3.0–11.7× tomlrb, 3.7–2,001× tomlib — the 4.1 + YJIT cell reads 0.6–13% slower than YJIT off (recorded in LEDGER) | **best** — 9/9, 1.8–4.6× rtoml, 18–32× tomllib, 94–5,092× tomlkit (2026-12-16 CI run, ubuntu-26.04, Python 3.12.16, best-of-12) | **best** — 9/9, 2.2–10.9× toml 1.2.3 (2026-12-16 CI run, ubuntu-26.04, best-of-20); roundtrip 9/9, 3.0–13.8× (3.0–7.6× vs toml_edit 0.25). Descriptor plan-tier vs the 1.2.3 serde-derive path (415 KB struct-shaped doc, best-of-20): parse floor 4.86×, borrowed walk 2.1× ahead (1.74 vs 3.71 ms), full-schema walk 1.26×, partial (2/8 fields) 2.88×. The serde-derive cells from 0.1.6 are retired — serde was REMOVED from teptris-rs by owner ruling 2026-12-13 (see Phase 4 item 10); serde users use yeptris | **best** — loads 9/9 vs smol-toml (1.7–3.6×); @iarna beaten everywhere it runs (3.6–6.6× on 7 shapes — rejects array-heavy and mixed loads); @ltd/j-toml 3.5–19.3× on 8 shapes (rejects mixed) (2026-12-16 CI run, ubuntu-26.04, Node 22.23.5, best-of-20) |
| speed: emit | **best** — 3.0–5.9× tomlplusplus v3.5.1, 11–89× toml11 v4.4.0, every shape (281–906 MB/s, run 7: 2026-12-15, M1 Max, min-of-10) + the streaming writer API (v0.3.5); the 0.3.38 writer round adds a +0.5–62.5% emit A/B (run 8: 2026-12-16, CI ubuntu-latest; scalar_string +62.5%, array_heavy +9.2%, cargo_like +7.7%, deep_tables +6.3%); neutral toml++-methodology reproduction (2026-12-31, M1 Max, 14 upstream docs, best-of-3, CPU-time measured on a contended host, load 224): 2.27×/2.32× toml++ v3.5.3 format (small/large), 3.44×/3.07× v3.5.2, ahead of every formatting competitor | **best** — 9/9 vs Tomlib.dump 6.5–14.8× (tomlrb has no serializer; 2026-12-16 CI, best-of-40); native-doc roundtrip 9/9, 10.9–3,638× tomlib (best-of-5); Ruby 4.1.0 (2026-12-28 CI run): 9/9, 3.9–13.0× tomlib (YJIT both sides 2.2–7.4×), native roundtrip 9/9 at 10.6–4,822× | **best** — 9/9 vs rtoml at 1.37–3.86× (2026-12-16 CI run, best-of-40; engine 0.3.38 + the one-reserve dumps encoder), 11–32× tomli-w, 17–105× tomlkit; native-doc dumps_doc roundtrip 9/9 at 3.0–14.0× | **best** — 9/9 wins vs toml 1.2.3, 1.7–20.7× (2026-12-16 CI run, ubuntu-26.04, best-of-20, after the fused-writer dump + engine 0.3.38 writer round; previously 5 wins + 1 parity + 3 losses); roundtrip 9/9, 3.0–13.8×; serde to_string cell retired (owner ruling 2026-12-13) | **best** — 9/9 dumps vs smol-toml (1.03–2.4×; scalar_string 1.03×, scalar_float 1.06×, array_heavy 1.12× the closest); @iarna 3.2–5.0× on 8 shapes (rejects array-heavy dumps); @ltd/j-toml 1.2–51.9× on 9 (2026-12-16 CI run, best-of-20; native-doc roundtrip 9/9, 4.3–17.4× smol parse+stringify, best-of-40) |
| memory safety | **8 fuzz harnesses** (parse, parse_batch, parse_diagnostics, cst, dump, edit, plan, schema), ASan/UBSan/TSan lanes, depth caps, stderr-silence test; the nightly found + killed a real one-byte overread in v0.3.14 (datetime HH:MM at EOF, heap-exact regression) | inherits engine | inherits engine | inherits engine | inherits engine (wasm build warning-gated) |
| ergonomics | stable C ABI, opaque handles, **format-preserving edit (v3)**: `teptris_edit_scalar` rewrites one value's bytes; comments/formatting/CRLF survive; multiline + inline targets splice parse-verified. **Schema validation (2026-11-05, complete on the official suite)**: JSON Schema 2020-12 practical subset compiled once/validated many, four documented TOML/JSON policies, ReDoS-immune patterns, **official-suite conformance 1013/1013 (draft 2020-12 gate, pin 245a45a) + 1173/1173 through tombi's own Definition A harness — zero misses, zero schema rejections**, dialect-gated format/content (spec-exact annotation under a declared draft, assertion in the practical no-dialect default), measured faster than tombi on every CLI API (parse 17.7x, format 30.8x, schema validate 38.2x, schema compile 3.4x — [LEDGER](benchmarks/LEDGER.md)), Unicode property escapes in patterns, a schema-side bench tier, full unevaluated*/$dynamic* annotation semantics, 23 enforced formats incl. tombi's TOML-native pair, strict superset of taplo and tombi's enforced surface ([SCHEMAS.md](SCHEMAS.md)). **Emit string style (2026-12-21)**: `teptris_emit_options.string_style` — `TEPTRIS_STRING_STYLE_BASIC` emits basic double-quoted values and quoted keys with Ruby toml-rb escaping, `LITERAL` default byte-identical (teptris-rs#100). **Edit / diagnostic / query faces (0.3.41-0.3.42)**: statement source map (`teptris_document_sourcemap` / `teptris_sourcemap_find`), multi-error diagnostics (`teptris_parse_diagnostics`), CST format-preserving mutations (`teptris_node_set_value` / `table_set_value` / `table_remove` / `array_append` / `table_rename_key`, `teptris_document_table_remove`, `teptris_document_emit_preserving`) and engine path lookup (`teptris_document_lookup` / `teptris_node_lookup` / `teptris_document_node_span`); CLI `get` / `diagnostics` / `sourcemap` / `remove-table` / `rename-key`. **Language server / writer / wasm (0.3.44-0.3.46)**: `teptris lsp` (stdio JSON-RPC: diagnostics, schema validation, formatting, rename, definition, hover; `--strict-toml-1-0`); streaming writer `RAW-NUMBER` op + `teptris_writer_drain` + `teptris_float_style` (`TEPTRIS_FLOAT_STYLE_RUBY`); freestanding `wasm32-unknown-unknown` build kit under `wasm/` | tomlib-shaped + Descriptor + `TOML.edit` + `ParseError#span` (E5) + source map / diagnostics / CST edits incl. `rename_key` / `remove_table` + `Doc#get` (0.3.41.0 / 0.3.42.0) | tomllib-shaped + Descriptor + `teptris.edit` + source map / diagnostics / CST edits + `Doc.get` (0.3.41.0 / 0.3.42.0) + `strict_toml_1_0` (0.3.40.0) | value model + Descriptor crate + `edit_scalar` + borrowed AoT reads at full-schema parity + `dump_with`/`EmitOptions` (`StringStyle::Basic` = toml-rb quoting, `FloatStyle::Ruby`) + `Value::RawNumber` + streaming `Writer` (#127) + source map / diagnostics / CST edits (0.4.8) + `Document::get` / `rename_key` / `remove_table` (0.4.9) + target-gated `wasm` feature (0.4.14) | ES module + .d.ts + Descriptor + `edit()` + `TeptrisError.span` (E5); dumps byte-canonical with py + source map / diagnostics / CST edits (0.3.49-0.3.50) + exact numeric model `loads`/`dump` `exact` option (0.3.50) + `doc.get` / `renameKey` / `removeTable` / `validate` options (0.3.51) |
| packaging | pkg-config/cmake, CI across three workflows (ci / bench / fuzz) | fat gems (the six unix fat platforms carry Ruby 3.0–4.1 per-minor exts — teptris-ruby#230; Windows ucrt 3.1–4.1; mswin Ruby 4.1 = source gem + x64-mswin64 platform gem since 0.3.43.0; the 4.1 exts compiled by 4.1.0 final), every platform, OIDC | 50 wheels + sdist (semalume platform matrix: macOS universal2, manylinux2014 incl. i686, win32/amd64/arm64), PGO | crates.io TP | npm TP, wasm, provenance |
| truthfulness | v0.3.46 anchor (wasm kit, writer raw/drain/float style, lsp, differential oracles, small-doc perf) | 0.3.46.0 = engine 0.3.46 (Ruby 4.1.0 tier measured 2026-12-28 — YJIT off / on, [LEDGER](benchmarks/LEDGER.md)) | 0.3.46.0 = engine 0.3.46 | 0.4.14 = engine 0.3.46 (target-gated `wasm` feature, `Value::RawNumber`, streaming `Writer`, pin in the same commit) | 0.3.55 (engine 0.3.46; compressed {major.minor}.{iteration} law, the iteration moves without the engine when a release is binding-only) |

### The format-preserving edit dimension (2026-11-01)

The editor is an ENGINE capability, not per-language glue: one C
implementation (fuzz-harnessed, 126 unit cases) exposed byte-identically
on all four runtimes. Cross-runtime parity battery — 8 cases (plain,
section-scoped, dotted line, quoted key, multiline target, inline
target, CRLF source, AoT dotted-under-section) run against the
REGISTRY artifacts of all four runtimes: **8/8 × 4 runtimes, 2026-11-01**.
This is the inline-preservation lead: competitors reshape the whole
document on write; teptris edits one value and touches nothing else.

## The CST edit, source-map, diagnostics and lookup faces (0.3.41–0.3.42)

Engine 0.3.41 exposed the statement source map (issue #250),
multi-error recovery diagnostics (issue #249) and the CST
format-preserving mutation set (issue #252); engine 0.3.42 added
engine-owned path lookup (issue #259), key rename + section removal
(issue #260) and the CLI query surface (issue #261). Every binding
carries the same faces — Ruby 0.3.41.0/0.3.42.0, Python
0.3.41.0/0.3.42.0, Rust 0.4.8/0.4.9, TypeScript 0.3.49–0.3.51. The
path grammar is the engine's (bare, basic-string and literal-string
components with 0-based decimal indices applied to arrays and arrays
of tables), so `get(path)`, `span(path)` and the mutators agree
across runtimes, and `teptris_document_node_span` maps a node back to
the statement that defines it. The TypeScript surface adds the exact
numeric model (`loads`/`dump` `exact` option — BigInt integers and a
float-preserving round trip) lifting its two documented numeric
floors.

## The plan to close every gap

Each phase carries an acceptance gate. A phase is done when its gate
holds, not when its code merges.

### Phase 1 — kill every unmeasured cell ✅ (2026-10-19, run 5)
1. ✅ Ruby vs tomlrb: 9/9 parse, 19–184× (tomlrb has no serializer —
   dump N/A).
2. ✅ C emit vs toml11/tomlplusplus: 3.1–57× tomlplusplus, every
   shape.
3. ✅ Rust emit vs the toml crate: 9/9, 2.9–5×.
4. ✅ JS per-shape vs smol-toml + @iarna: @iarna beaten everywhere;
   smol-toml GAP cells recorded.
5. ✅ Python dumps re-confirmed: rtoml wins — GAP cell (re-measured 2026-10-22 on the 3.10-floor build: rtoml 5/9 → 4/9 teptris after borrowed keys shipped everywhere; the residual is rtoml's PyO3 value extraction, structural).

**Gate:** no cell in the ledger reads "unmeasured". Two measured-loss
cells (py dumps, JS) now carry optimization levers.

### Phase 2 — differential correctness everywhere
6. Engine CI: a differential job running teptris and the references
   (tomllib as the TOML 1.0 oracle; toml-rs 1.2.3 and smol-toml 1.9.1
   as the TOML 1.1 oracles, issue #277) over the full corpus + fuzz
   seeds, asserting tree/value equality and accept/reject agreement.
7. Binding CI: per-language differential vs the native reference where
   one exists (ruby→toml-test goldens are already total; py→tomllib;
   js→smol-toml on the shared corpus; rs→toml crate).

**Gate:** zero divergences on corpus + seeds; differential wired into
the nightly lane.

### Phase 3 — win JavaScript outright
8. Profile the wasm boundary per shape; attack call overhead: API
   thinning, memory pooling, bulk-load paths, single-instantiation
   API.
9. Re-measure; publish per-shape numbers.

**Gate:** strictly faster than smol-toml on every bench shape, parse
and emit.

### Phase 4 — Rust ecosystem table stakes (owner decision pending)
10. ~~serde support~~ SHIPPED 2026-10-22 (owner GO; teptris-rs 0.1.6 —
    from_str/to_string + Value/Table/Datetime traits, the toml-crate
    datetime convention), then **REMOVED by owner ruling 2026-12-13**
    ("we don't want serde — if we need to use it we use yeptris"):
    teptris-rs 0.4.0 carries no serde in the runtime dependency graph
    (zero deps — `cargo tree` is the crate alone); the serde test/bench
    surfaces went with it. The plan-tier comparator keeps the
    serde-derive arm as the *competitor* measurement only. Any future
    serde support is an owner decision, not an engineering one.

**Gate:** the rust surface is idiomatic by the ecosystem's own
conventions, or the owner records the scope decision here.

### Phase 5 — ergonomics and error quality
11. Error-message audit vs competitors: every error carries line:col
    (already enforced); review message quality against native
    references per language.
12. API review per surface against native conventions.

**Gate: MET (2026-10-23)** — [API-CONVENTIONS.md](API-CONVENTIONS.md)
documents per-surface alignment and deliberate divergences;
[ERRORS.md](ERRORS.md) covers the error half (with the duplicate-key
context improvement shipped in v0.3.8).

### Phase 6 — ledger discipline
13. Bench lanes post summaries on every release; every release PR
    refreshes the affected cells here (date + host + competitor
    version).

**Gate:** every release ships with a refreshed BEST-EVER.md.

## The native roundtrip dimension (2026-10-20)

Reserialization WITHOUT host objects: loads_doc/dumps_doc (py),
loadsDoc/dumpDoc (js) - the engine document retained behind a handle,
emitted at C speed. vs the competitors' own loads+dumps roundtrip:

| surface | teptris native | competitor dict roundtrip | result |
| --- | --- | --- | --- |
| py vs rtoml | 0.88–8.17 ms per shape (179.5–398.0 MB/s) | 5.24–40.24 ms per shape | **best 9/9, 3.0-14.0x** (2026-12-16 CI) |
| js vs smol | 1.29–11.61 ms per shape (126.3–250.4 MB/s) | 6.92–76.55 ms per shape | **best 9/9, 4.3-17.4x** (2026-12-16 CI, best-of-40) |
| ruby vs tomlib | 1.17–10.15 ms per shape (128.5–327.6 MB/s) | 22.09–23,234 ms per shape (tomlib collapses on flat shapes) | **best 9/9, 10.9-3638x** (2026-12-16 CI) |

Every shape, both surfaces: the native roundtrip is the fastest
reserialization path in each ecosystem.

## New-competitor coverage (2026-10-20, X1)

| comparator | tier | teptris result |
| --- | --- | --- |
| qtoml (py, pure-python parse) | loads | **9/9, 60-145x** (0.9-2.6 MB/s) |
| tomli-w (py, write-only) | dumps | **9/9, 5-13x** (13.2-82.6 ms) |
| the toml crate's serde path (rust, derive) | serde in/out | ~~**4.9× derive-deserialization, 3.9× serialization**~~ (teptris 0.1.6 vs toml 0.8, 415 KB struct-shaped doc, M1 Max 2026-10-22, best-of-20) — **historical**: the serde surface was removed by owner ruling 2026-12-13; the comparator re-measured vs toml 1.2.3 on 2026-12-15 (parse floor 4.86×, borrowed walk 2.1× — see the rs parse cell) |
| @ltd/j-toml (js, ESM TOML 1.0) | loads + dumps | **9/9 + 9/9, 1.6-5.6x loads / 1.6-20x dumps** (rejects heterogeneous arrays) |

rtoml (py) and smol-toml (js) remain the only close comparators in
their ecosystems.

## B4 - the js dict-dumps architectural record (2026-10-20)

One bounded attempt (per-value batched op writes) improved scalar_int
~15% (26.3 to 22.3 ms) but the mega-flat shapes stay 1.02-1.6x behind
smol-toml stringify. **Recorded architectural reason:** smol
stringifies a structure it parsed into its own representation; teptris
walks host objects it did not create and crosses the wasm boundary
once per dump - that walk + crossing is the floor for ANY dict-API
dump. The native-doc API (loadsDoc/dumpDoc, 9/9) is the sanctioned
fast path for the reserialize shape; the dict cell keeps the
batched-writes improvement and the record closes B4.

## B5 - the rs dumps loss vs toml 1.2.x (2026-12-15)

The toml crate's 1.2 line (1.2.0 2026-11-04 → 1.2.3 2026-11-25, the
toml_edit-based rewrite, spec-1.1.0) serialized the flat corpus shapes
2-2.7× faster than our native C emitter — flipping the vs-0.8 dumps
standing (was 9/9) to 2/9 (datetime_heavy and mixed stay big wins;
their datetime formatting and derive path are the slow arms).
**Evidence:** teptris-rs bench tier vs toml 1.2.3, M-series host,
best-of-40, two runs (dumps stable at 0.37-0.53× on the 7 losses;
loads 9/9 3.4-55×; roundtrip 9/9 2.1-38.6× — parse dominates
end-to-end, and the roundtrip is what a load-then-store user pays).

**Profiled floor (macOS sample, cargo_like 400-iter loop):** the emit
share splits across `emit_table_children` recursion, per-value
`emit_value` dispatch, and `emit_key`/`key_to_buf` quoting; the shared
layer is already span-scanned (`emit_basic_bytes`), direct-writer
(`emit_i64`, ryu `emit_float`), stack-keyed (`emit_key` ≤256 B), and
amortized-doubling (`eb_reserve`) — no strlen on runtime strings (all
`eb_str` sites are literals), no quadratic growth. The residual is the
per-token constant factor of the DOM walk vs their lean in-process
serializer.

**B5 update — closed to three shapes (2026-12-15, same day):** the
lever shipped. teptris-rs #96 dumped the Value through the engine
writer's fused op-stream (no builder DOM; byte-parity pinned against
the parsed-document emit) and dropped the per-key CString allocation;
the engine round added the emit/writer fast paths (bare-key direct
write, two-digit int writer, single-reserve literal-string write,
single-pass section-less children, emit pre-size from doc->src_len,
writer section-frame freelist). Dumps vs toml 1.2.3, best-of-40, two
runs: **5/9 wins** (array_heavy 1.23×, datetime_heavy ~15×, mixed
~11×, scalar_float 1.03×, scalar_int 1.07×), scalar_string parity,
three named losses at 0.85-0.89× (cargo_like, deep_tables,
table_heavy). The residual was the op-encode + writer constant factor
on section-heavy shapes; the engine 0.3.38 writer round (cached
section paths, zero-copy pending keys, pre-sized output, one-pass
key/string writes) plus the binding's single-pass leaf-table encoder
closed it: **9/9 dumps wins, 1.7–20.7×** on the 2026-12-16 CI run
(ubuntu-26.04, best-of-20), roundtrip 9/9, loads 9/9.

## Competitor version sweep at this refresh (2026-12-15)

Every ledger cell's competitor, at its current registry version:
toml 1.2.3+spec-1.1.0 (2026-11-25), toml_edit 0.25.21 (2026-11-25),
rtoml 0.14.0 (2026-10-12), tomli 2.5.0 (2026-10-07), tomlkit 0.15.3
(2026-11-24), smol-toml 1.9.1 (2026-10-09), toml(npm) 5.0.1
(2026-10-12), tomlrb 3.0.0 (2026-10-15), tomlib 0.7.3 (2024-11-29),
tomlplusplus v3.5.1 (2026-11-22), toml11 v4.4.0. The py/js/ruby
lang-tier and binding-bench lanes install competitors UNPINNED and so
measure the current versions on every push; only the C engine bench
lane pins (toml11 v4.4.0, tomlplusplus v3.5.1 — bumped and re-measured
in run 6, benchmarks/LEDGER.md) for reproducible evidence. The one cell this sweep forced a
re-measure of is the rs dumps/parse pair (B5) — the 1.2 major rewrite
postdated the 2026-11-02 evidence; every other competitor moved within
the margins the standing cells already absorb.

## E5 - error spans (2026-10-21, completed 2026-12-16)

teptris_error carries start_offset/end_offset (point spans, byte
offsets into the parse input; append-only, ABI-safe). Engine v0.3.7;
py TOMLDecodeError.span carries it end-to-end (E5 gate met on the py
surface); ruby ParseError#span and ts TeptrisError.span follow in the
0.3.38 wave (2026-12-16) — the error span is exposed on the engine,
Python, Ruby and TypeScript surfaces; Rust's ParseError carries
`start_offset`/`end_offset` since teptris-rs 0.4.8.

## What "done" means

The mission is achieved when this table has no GAP cells, every BEST
cell has fresh evidence, and each of the four surfaces is the
default recommendation for TOML in its ecosystem on every dimension
at once. Then we keep it that way: every new competitor number is a
gap until beaten.
