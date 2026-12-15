# BEST-EVER — the mission and the plan

**Mission: be the best TOML parser and builder ever made — in C, in
Ruby, in Rust, and in JavaScript — measured, not claimed.**

teptris is one engine (pure C99) with four native surfaces. A win in
the engine is a win everywhere; a gap in any surface × dimension is a
family gap. This document is the bar, the current honest standing, and
the plan to close every remaining gap. It is refreshed at every
release.

## Mission status

**The ledger table below carried no GAP cells at 2026-11-11; on
2026-12-15 a new competitor number re-opened one cell as a named,
measured loss (B5), and the same day's fast-path round closed it to
three shapes.** Every dimension reads measured-best, parity with a
stated reason, or a named loss with its floor profiled: the residual
cells are the JS dumps' three shapes (0.80-0.90x — the host-object
walk vs smol's own-AST walk, attacked from both architectures,
LEDGER), py dumps' scalar_int (~0.90x — rtoml's own best shape, the
PyLong-extraction floor, 32% of the remaining flat-dump time), and rs
dumps' three table-heavy shapes vs the toml crate 1.2.x (0.85-0.89x —
the B5 update: five wins, one parity, three named losses; roundtrip
stays 9/9). "Parity is not best" stands: those cells are not claimed
as wins — they are named, measured, and carry their next lever's
price in the LEDGER.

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

Last refreshed: 2026-12-15 (engine v0.3.36 family; the measured cells
keep their original date + host — new capability cells carry theirs).

| dimension | C engine | Ruby | Python | Rust | JS/TS |
| --- | --- | --- | --- | --- | --- |
| correctness | 720/720 toml-test (1.1 view, pin 96fd088); the 1.0 view is 708/9 — the 9 accepts are TOML 1.1-legalized constructs, documented in `scripts/toml-test-run.sh` | parity specs vs tomllib-shape | tomllib-shape parity | toml-test via engine | toml-test via engine |
| differential vs references | **CLOSED** — the nightly differential lane (vs tomllib, `scripts/differential.py`) runs over the fuzz corpus; zero divergences (latest green run 2026-10-31) | rides the engine lane | rides the engine lane | rides the engine lane | rides the engine lane |
| speed: parse | **best** — 4.1–9.8× the best C/C++ competitor, every shape (379–547 MB/s, run 7: 2026-12-15, M1 Max, min-of-10, pins toml11 v4.4.0 / tomlplusplus v3.5.1) | **best** — 9/9, 19–184× tomlrb, 7–370× tomlib | **best** — 9/9, 16–26× tomllib, 1.5–7.3× rtoml | **best** — 9/9, 3.4–55.1× toml 1.2.3 (2026-12-15, M-series host, best-of-40, two runs; the 1.2 line is the toml_edit-based rewrite — datetime_heavy 55×, scalar_float 36×, scalar_int 26×, scalar_string 11×, table_heavy 6.6×, the flat shapes 3.4–4.1×). Descriptor plan-tier vs the 1.2.3 serde-derive path (415 KB struct-shaped doc, best-of-20): parse floor 4.86×, borrowed walk 2.1× ahead (1.74 vs 3.71 ms), full-schema walk 1.26×, partial (2/8 fields) 2.88×. The serde-derive cells from 0.1.6 are retired — serde was REMOVED from teptris-rs by owner ruling 2026-12-13 (see Phase 4 item 10); serde users use yeptris | @iarna beaten everywhere (1.4–3.3×); **loads: best 9/9 vs smol-toml** (1.09–3.76×, 2026-11-01, M-series host, best-of-40 × best-of-3-runs, FROM the published npm artifact — the encodeInto fast path: TextEncoder writes the input into the wasm heap in one native pass, the profiled biggest JS-side cost of the crossing; teptris-ts 0.3.23) |
| speed: emit | **best** — 3.0–5.9× tomlplusplus v3.5.1, 11–89× toml11 v4.4.0, every shape (281–906 MB/s, run 7: 2026-12-15, M1 Max, min-of-10, after the emit/writer fast paths) + the streaming writer API (v0.3.5) | **best** — 9/9 vs Tomlib.dump 6–10× (tomlrb has no serializer) | **best 5 + 3 parity + 1** — vs rtoml on 0.3.28 (engine writer inline keys, 2026-11-11, M-series host, best-of-40, paired same-run A/B): datetime_heavy ~1.9×, scalar_string ~1.5×, cargo_like ~1.14×, array_heavy ~1.07× won; mixed/table_heavy ~1.0×, deep_tables/scalar_float ~0.95-0.97× at parity; the single named loss is scalar_int ~0.90× — rtoml's own best shape, the PyLong-extraction floor (32% of our flat-dump time, the minimal C-API surface; profiled in the LEDGER). The standing it replaces cited engine 0.3.7.3. Native-doc dumps_doc wins the roundtrip 9/9 at 3.0-10.1× | **best 5 + 1 parity + 3 named losses, B5 update** — vs toml 1.2.3 (2026-12-15, M-series host, best-of-40, two runs, after the fused-writer dump + engine fast paths): dumps **5/9 wins** — array_heavy 1.23×, datetime_heavy ~15×, mixed ~11×, scalar_float 1.03×, scalar_int 1.07×; scalar_string parity (1.00×); the three named losses 0.85-0.89× (cargo_like 0.85×, deep_tables 0.86×, table_heavy 0.89×). From the pre-fix 2/9 (7 losses at 0.37-0.53×) via the fused writer op-stream dump (teptris-rs #96) and the engine emit/writer fast paths. **Roundtrip (load+dump) stays 9/9 at 2.4-11×** — parse dominates end-to-end. serde to_string cell retired (owner ruling 2026-12-13) | **best 6/9** — dumps vs smol-toml: datetime_heavy 2.36×, mixed 1.27×, scalar_int 1.16×, cargo_like 1.12×, table_heavy 1.12×, deep_tables 1.01×; losses array_heavy 0.81×, scalar_string 0.80×, scalar_float 0.90× (teptris-ts with engine 0.3.27's DATETIME-TEXT writer op, 2026-11-09, M-series host, best-of-40, same-host old/new A/B in the LEDGER; the datetime parse left JS entirely — the JS regex + field extraction was the datetime bound, 25.10 -> 14.50 ms). The three residual losses are the STRUCTURAL host-object walk (smol stringify walks its own AST); the JSON.stringify-bridge architecture was TRIED and lost (LEDGER dead end: stringify alone costs what smol's whole walk costs). Loads is 9/9; AoT-element nested tables dump canonically (byte-identical with py) |
| memory safety | **5 fuzz harnesses** (parse, parse_batch, plan, dump, edit), ASan/UBSan/TSan lanes, depth caps, stderr-silence test; the nightly found + killed a real one-byte overread in v0.3.14 (datetime HH:MM at EOF, heap-exact regression) | inherits engine | inherits engine | inherits engine | inherits engine (wasm build warning-gated) |
| ergonomics | stable C ABI, opaque handles, **format-preserving edit (v3)**: `teptris_edit_scalar` rewrites one value's bytes; comments/formatting/CRLF survive; multiline + inline targets splice parse-verified. **Schema validation (2026-11-05, SOTA-complete)**: JSON Schema 2020-12 practical subset compiled once/validated many, four documented TOML/JSON policies, ReDoS-immune patterns, **official-suite conformance 1013/1013 (draft 2020-12 gate, pin 245a45a) + 1173/1173 through tombi's own Definition A harness — zero misses, zero schema rejections**, dialect-gated format/content (spec-exact annotation under a declared draft, assertion in the practical no-dialect default), measured faster than tombi on every CLI API (parse 17.7x, format 30.8x, schema validate 38.2x, schema compile 3.4x — [LEDGER](benchmarks/LEDGER.md)), Unicode property escapes in patterns, a schema-side bench tier, full unevaluated*/$dynamic* annotation semantics, 23 enforced formats incl. tombi's TOML-native pair, strict superset of taplo and tombi's enforced surface ([SCHEMAS.md](SCHEMAS.md)) | tomlib-shaped + Descriptor + `TOML.edit` | tomllib-shaped + Descriptor + `teptris.edit` | value model + Descriptor crate + `edit_scalar` + borrowed AoT reads at full-schema parity | ES module + .d.ts + Descriptor + `edit()`; dumps byte-canonical with py |
| packaging | pkg-config/cmake, 18 CI jobs across three workflows (ci 9 / bench 6 / fuzz 3) | fat gems, every platform, OIDC | 60 wheels + sdist, PGO | crates.io TP | npm TP, wasm, provenance |
| truthfulness | v0.3.18 anchor | 0.3.18.0 = engine 0.3.18 | 0.3.18.0 = engine 0.3.18 | 0.3.18 = engine 0.3.18 (exact match) | 0.3.25 (compressed {major.minor}.{iteration} law — the iteration moves without the engine when a release is binding-only) |

### The format-preserving edit dimension (2026-11-01)

The editor is an ENGINE capability, not per-language glue: one C
implementation (fuzz-harnessed, 126 unit cases) exposed byte-identically
on all four runtimes. Cross-runtime parity battery — 8 cases (plain,
section-scoped, dotted line, quoted key, multiline target, inline
target, CRLF source, AoT dotted-under-section) run against the
REGISTRY artifacts of all four runtimes: **8/8 × 4 runtimes, 2026-11-01**.
This is the inline-preservation lead: competitors reshape the whole
document on write; teptris edits one value and touches nothing else.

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
6. Engine CI: a differential job running teptris and a reference
   (tomllib as oracle) over the full corpus + fuzz seeds, asserting
   tree/value equality.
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
| py vs rtoml | 1.25-10.2 ms per shape (1.2 MB/s scalar_float - 10.2 MB/s array) | 5.99-35.12 ms per shape | **best 9/9, 3.0-10.1x** |
| js vs smol | 3.1-22.9 ms per shape | 6.1-56.9 ms per shape | **best 9/9, 1.4-4.7x** |
| ruby vs tomlib | 0.99-8.3 ms per shape (245-364 MB/s; scalar_int 5.0 ms) | 13.6-16895 ms per shape (tomlib collapses on flat shapes) | **best 9/9, 16.5-3751x** |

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
table_heavy). The residual is the op-encode + writer constant factor
on section-heavy shapes (the encode is ~15-25% of the dump time; the
writer alone already beats toml on every shape) — an accepted, named
floor. The roundtrip 9/9 and loads 9/9 cells stand regardless.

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

## E5 - error spans (2026-10-21)

teptris_error carries start_offset/end_offset (point spans, byte
offsets into the parse input; append-only, ABI-safe). Engine v0.3.7;
py TOMLDecodeError.span carries it end-to-end (E5 gate met on the py
surface); ts/ruby follow on their next releases.

## What "done" means

The mission is achieved when this table has no GAP cells, every BEST
cell has fresh evidence, and each of the four surfaces is the
default recommendation for TOML in its ecosystem on every dimension
at once. Then we keep it that way: every new competitor number is a
gap until beaten.
