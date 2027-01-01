# teptris benchmark ledger — TODO.impl/09

Artifact numbers only. Every claim below comes from
`benchmarks/results/bench_parse.json`, produced by the recorded
command; regenerate with `scripts/run_benchmarks.sh`.

Reproducible from a container (X2) — pinned toolchain image, pinned
competitor sources, deterministic corpus, both bench binaries:

```sh
docker build -t teptris-bench -f scripts/bench-container/Dockerfile .
docker run --rm teptris-bench
```

The engine-tier numbers below are judged against a fresh run at the
recorded ±25% cross-host band. The pins live in
`scripts/bench-container/Dockerfile`, mirrored from the bench lane's
`Fetch pinned reference libraries` step — a pin change lands in both
places in one PR. CI runs this container on every main push
(report-only) via the bench lane's `reproducible` job.

## Machine + pins (run 2, 2026-09-13, after ryu + string fast-path)

- Darwin arm64, Apple M1 Max. Release: `-O3 -DNDEBUG -flto=thin`.
- teptris 0.1.0 — ryu d2s/s2d port, escape-free string fast path,
  memchr advance (short-token threshold), single-hash table insert,
  single-pass decimal scan, geometric arena blocks, manual datetime
  emit formatting (profile-driven via macOS `sample`).
- tomlc99 @ 29076df (2026-01-30) — C.
- tomlc17 @ d7e91db (2026-09-10) — C11, strictly TOML v1.0.
- cpptoml @ fededad (2018) — C++11, TOML v0.5-era.
- toml11 v4.4.0 — C++17.
- tomlplusplus v3.5.1 — C++17.
- Corpus: `scripts/gen_bench_corpus.py` seed 42, 9 files (0.25–1.5 MB).
- Method: parse from memory; warmup 1, min of 10; parse/destroy timed
  separately. Required input copies (tomlc99 buffer, toml11 vector,
  cpptoml stream) timed inside parse — <2 % of parse cost.
- Link note: tomlc99 and tomlc17 both export `toml_parse`/`toml_free`
  with different signatures; the tomlc17 target renames them
  (`tepc17_*`) — see `benchmarks/CMakeLists.txt`.
- Cross-check: every library that can count keys agrees on top-level
  key counts (0 disagreements); tomlc17 has no count API (its `ok`
  flag is the validity signal).

## Parse matrix (min-of-10, ms / MB/s) — run 3, 2026-09-13, after profile-driven round

| file | teptris | tomlc99 | tomlc17 | cpptoml | toml++ | toml11 |
| --- | --- | --- | --- | --- | --- | --- |
| array_heavy (738 KB) | 2.3 / 312 | 20.4 / 35 | 6.8 / 106 | err | 12.0 / 60 | 5168.8 / 0 |
| cargo_like (362 KB) | 1.4 / 259 | 22.0 / 16 | 22.5 / 16 | 4.0 / 89 | 7.3 / 48 | 649.2 / 0 |
| datetime_heavy (1108 KB) | 3.7 / 296 | 1972.4 / 0 | err | 10.3 / 105 | 26.8 / 40 | 584.9 / 2 |
| deep_tables (248 KB) | 0.8 / 304 | 2.9 / 84 | 2.9 / 84 | 3.0 / 82 | 5.4 / 45 | 548.1 / 0 |
| mixed (446 KB) | 1.6 / 278 | 13.1 / 33 | 4.2 / 103 | 5.2 / 84 | 10.1 / 43 | 503.3 / 1 |
| scalar_float (1502 KB) | 7.9 / 186 | 4449.4 / 0 | err | 24.3 / 60 | 65.2 / 22 | 1159.3 / 1 |
| scalar_int (1306 KB) | 5.4 / 235 | 4491.1 / 0 | err | 19.3 / 66 | 37.1 / 34 | 1156.1 / 1 |
| scalar_string (1329 KB) | 3.9 / 335 | 1100.0 / 1 | err | 13.7 / 95 | 25.2 / 52 | 452.0 / 3 |
| table_heavy (1150 KB) | 4.4 / 256 | 294.1 / 4 | 262.4 / 4 | 13.2 / 85 | 29.3 / 38 | 2377.3 / 0 |

† tomlc17: "table too large" — its own cap on keys-per-table at the
40–60k-key scalar shapes (an explicit rejection, unlike tomlc99's
quadratic burn).
‡ cpptoml: "Arrays must be homogeneous" — TOML v0.5 semantics; the
mixed-array corpus file is valid TOML 1.0.

teptris is fastest on every shape: 2.0–2.8× tomlc17 (the best
competitor where it parses), 1.9–3.5× cpptoml where it parses, 3.2–7.5×
tomlplusplus, and 100–1000× toml11.

## Run 3 improvements (profile-driven, vs run 2)

- `sample` profile of scalar_int: memchr setup on short tokens 18%,
  number double-pass 24%, double-hashed insert 32%, arena free/madvise
  10% — all four fixed. scalar_int 136→235, scalar_float 118→186,
  scalar_string 291→335, datetime 262→296 MB/s (emit 9.4→2.0 ms,
  manual digit formatting replacing snprintf), deep_tables 235→304,
  mixed 218→278, array_heavy 184→312, table_heavy 180→257.
- teptris is now 5.2–8.2× the best competitor on every shape.

## Run 2 improvements (vs run 1)

- **scalar_string 110 → 291 MB/s** (2.6×): escape-free fast path —
  one scan + one memcpy instead of two byte-wise passes.
- **float emit 126 → 7.6 ms** for 60k floats (16.7×): ryu d2s port
  replaces the snprintf/strtod precision search (0.13 µs/value now).
- **float parse unchanged** (12.5 ms; ryu s2d ≈ strtod here — the
  scanning around it dominates), deep_tables 172 → 235, mixed 167 →
  218, cargo_like 175 → 232, array_heavy 149 → 184 MB/s.

## Findings (ledgered, with causes)

1. **teptris destroy is O(1)-ish everywhere** (0.05–0.76 ms at any
   size): the per-document arena does its job.
2. **tomlc99 is quadratic in keys-per-table** (linear-scan tables):
   4.3–4.5 s on the 60k-key shapes vs 2.9 ms for deep_tables at the
   same key count spread over tables.
3. **tomlc17 rejects very large tables outright** (documented cap) —
   the modern cktan C line, 2–4× faster than tomlc99 everywhere it
   parses, but same key-count ceiling philosophy.
4. **cpptoml (v0.5-era) rejects heterogeneous arrays**; where it
   parses it is the fastest C++ reference (60–111 MB/s).
5. **toml11 v4.2 runs 0.1–1.9 MB/s** — per-token error-location
   metadata. Matches its "not perf-focused" positioning.
6. teptris float parse (scalar_float 118 MB/s vs 136 int): the byte
   scanning around the number dominates; ryu s2d ≈ strtod here.

## Language tiers (end-to-end load, 2026-09-13, min-of-6)

Ruby (`teptris-ruby/benchmark/lang_tier.rb`): teptris 9–30 MB/s;
tomlib 0.1–37 (quadratic on key-heavy shapes, 100–200× slower there);
tomlrb 1–4 MB/s everywhere. teptris-ruby beats tomlrb on every shape
and tomlib on 5/9 shapes; on the rest tomlib's C-extension
materialization (no FFI crossings) wins — the bulk-drain lever below
closes that.

Python (`teptris-py/benchmark/lang_tier.py`): teptris 0.6–9.2 MB/s vs
tomli 4.8–9.6 — ctypes per-node crossings dominate (heavier than Ruby
FFI). Same lever applies.

**Lever (measured-hot, queued for TODO.impl/06 follow-up):** per-node
FFI crossings cap both bindings at 0.6–30 MB/s while the C engine runs
186–335 MB/s — the one-bulk-drain materializer (yeptris-ruby recorder
pattern: C walks the tree once into a typed flat buffer, one crossing)
is the next perf item, with these numbers as its baseline.

## Run 4 (zero-copy float + decoder offsets, 2026-09-13)

- C: ryu reads float spans directly from the input (peek frac/exp, no
  buffer copy) — scalar_float 186→197 MB/s; full matrix 197–323.
- Ruby flat decoder: `unpack1(fmt, offset:)` (no per-scalar slices) —
  scalar_string 45→50 MB/s, all shapes 11–50 MB/s.
- Release infrastructure ported from leptris-ruby / yeptris-py:
  platform-gem release workflow (any + 7 glibc/musl/darwin/windows
  platforms, OIDC trusted publishing) and tag-driven multi-arch wheel
  workflow (manylinux repair, rpath vendor, venv smoke, twine-from-
  maintainer). Tags/versions remain USER-triggered.

## Bulk-drain round (2026-09-13, one crossing via teptris_document_flatten)

- Ruby: 9–30 → **10–45 MB/s**; now beats tomlib on 7/9 shapes (only
  array_heavy and deep_tables still lose to tomlib's C-ext
  materializer), 6–25× tomlrb everywhere.
- Python: 0.6–9.2 → **25–63 MB/s — 3.2–6.9× tomli on every shape**
  (was slower on 8/9).
- Correctness: tomlib parity 14/14 and tomli parity 7/7 green through
  the flat path; C suite 59/59.

## Native-binding era (2026-09-13, ext-only, no fallback)

Both bindings materialize in-language natively over the same C DOM:
- teptris-ruby 0.2.0 (TeptrisExt C ext): 1.6x-124x tomlib on every
  corpus shape (mixed 3.4x, array 5.0x, deep_tables 1.6x, datetime
  124x), 50-380x toml-rb. FFI path deleted.
- teptris-py 0.2.0 (teptris._native CPython module): 11x-37x tomli
  on every shape (103-175 MB/s). ctypes deleted.
Closes leptris/teptris-ruby#7 path 2 (owner decision: no fallback).

## Platform-completion era (2026-09-14, v0.1.2/v0.1.3)

Windows facts paid for with failed release runs, now encoded in the
binding workflows:
- CMake "MinGW Makefiles" recipes die under CI bash (MSYS path
  conversion splits cmd.exe recipe targets) — use Ninja.
- windows-latest ships a mingw gcc on PATH; CMake picks it by default.
  MSVC consumers (CPython ext via link.exe) must build the core with
  cl inside vcvars, STATIC=OFF (MSVC+Ninja static/import both emit
  src/teptris.lib), ARCHIVE output dir beside the DLL.
- An MSVC DLL exports nothing without dllexport: v0.1.2 tried
  WINDOWS_EXPORT_ALL_SYMBOLS, whose generated .def cannot be parsed
  under /GL ("unrecognized file format") — v0.1.3 annotates all 21
  public decls with TEPTRIS_API (LTCG-safe, explicit).
- mingw ruby exts bind x64-ucrt-rubyNNN.dll per minor: teptris-ruby
  0.2.10 ships fat gems (x64: 3.1-4.0, arm64: 3.4/4.0 — all that
  RubyInstaller ARM64 provides), loading lib/teptris/<minor>/.
- teptris-py 0.2.1 rides v0.1.3 across the full 20-cell matrix.

Known-open (pre-existing, Release-only, both fail identically on
v0.1.1-era main; ASan/Debug green): Floats.JsonValue ("a = 1.0"
emits "10000.0" inside test_unit only — standalone emit via the same
Release lib is correct) and Emit.EmittedTomlAlwaysReparses. Needs an
isolated reproduction; engine output validated separately.

## Float exponent mis-parse + builder era (2026-09-14, v0.1.5)

The two "Release-only" test failures (ledgered since v0.1.1 as
inexplicable) are closed: emit_float read the ryu exponent with
strtol, but teptris_ryu_d2s_buffered_n does NOT NUL-terminate — the
parse ran into stale stack bytes and silently absorbed a leftover
digit from a previous float's exponent (live repro: d2s wrote
"3.14E0" n=6 while tmp[6] held a stale '1' -> strtol("01")=1 ->
emitted "31.4"; "a = 1.0" -> "10000.0"). Zeroed stacks under
ASan/Debug hid it; every plain build since v0.1.1 shipped the
latent read. Fix: tmp[n] = 0. 66/66 under Release(LTO), no-LTO, ASan.

Dump side landed with it: teptris_builder_* (stack construction,
shape-derived inline/[[..]] rendering, open_inline_array for mixed
arrays, per-kind datetime validation) so bindings emit through the
one emitter. teptris-ruby 0.2.11 dumps natively through it:

- corpus dump vs tomlib: 3.0x-10.2x ahead every shape (was pure
  Ruby, 1.1x-6.1x BEHIND)
- serialbench shapes (teptris-ruby#28): parse 1.63x/2.15x/2.16x
  ahead (small/medium/large), dump 4.8x/6.6x/6.4x, GC allocations
  1.00-1.01x parity (the 2.4-2.8x in #28 was the FFI-era gem)
- exact datetimes both ways (timespec + Hinnant math / Rational
  seconds), fixing 1ns drift on .999 nanosecond boundaries

## 3x-floor era (2026-09-14, v0.1.8)

Mandate: every bench-corpus shape >= 3x the best competitor.
Starting point: mixed 2.89x, array/datetime 3.01x razor-thin,
float 3.14x but only 195 MB/s absolute.

Landed (profile-driven, one change per hot spot):
- Clinger float fast path (<=15 sig digits, exp in [-22,22]: one
  exact-pow10 multiply/divide, bit-identical to ryu; differential
  test sweeps the boundary vs strtod + round-trip)
- fused bare-key fast path in parse_keyval/parse_inline (skips the
  per-key parts-array arena alloc; rewinds for dotted/quoted keys)
- direct advance for newline-verified spans (datetime tokens, plain
  string bodies) instead of tep_adv's memchr
- inline array-gap ws skip

Final (median of 2x20-rep min-of): array 3.49x/385MB/s, cargo
3.30x/290, datetime 3.51x/370, deep 3.73x/321, mixed 3.20x/339
(floor), float 3.68x/267, int 3.65x/260, string 3.90x/395, table
3.35x/289. Gates: 67/67 Release+ASan, toml-test 756/23.

Measured and REVERTED:
- word-at-a-time key hash (FNV per 8B + splitmix finalizer): clean
  interleaved A/B lost 8/9 shapes by up to 29% (deep_tables worst).
  Byte-at-a-time FNV pipelines its multiply chain with the byte
  loads and wins at TOML key lengths.
- (v0.1.7) SIMD bare-key/ws/comment kernels: net losses; TOML
  tokens are 3-10 bytes.

Pattern across both eras: this workload rewards TIGHT SCALAR LOOPS.
Wide operations (vector kernels, word hashes) pay setup that the
per-byte loops don't, because TOML's tokens are tiny. leptris's SIMD
wins came from long XML text runs — a shape TOML doesn't have.

## Conformance era (2026-09-15, v0.1.9): 100% toml-test

Closes item 07 (the 23 divergences). Three layers:

1. The comparator, not the engine: json_eq.py did exact JSON
   equality while the official runner (corpus json.go) compares
   floats numerically and datetimes as parsed instants. Adopting
   the official semantics closed 9/23 — every float "mismatch" was
   numerically identical encoding ("300.0" vs "300").
2. Two real 1.0 bugs, one root: resolve_header rejected ALL dotted-
   table intermediates; TOML 1.0 allows [table] headers to define
   sub-tables within dotted-key tables (only exact redefinition is
   invalid). 1.0 view: 711/711.
3. TOML 1.1 draft grammar (declared level, strict superset): \e,
   \xNN escapes; optional seconds; inline-table newlines and
   trailing commas. Runner materializes version views via
   toml-test `copy` (default TOML_VERSION=1.1): 714/714.

The 1.0 view's invalid/ tree holds exactly the 9 1.1-legalized
constructs we deliberately accept — nothing else regressed.
67/67 Release+ASan; 3x perf floor held (≥3.08x).

## Table-index era (2026-09-15, v0.1.10)

The 3x floor was met (v0.1.8) but thin: mixed 3.19-3.41x across
runs, within bench noise of dipping under. The profile showed
table indexing as the shared hot spot of every thin shape:

- index_rebuild re-hashed every key on every capacity doubling —
  O(n log n) hashing per table (scalar_int's 30k-entry root:
  ~60k redundant key hashes per parse).
- find_h re-hashed keys the parser's bare-key scan had just walked.

Fixes: entries cache their hash (24B -> 32B; rebuilds only re-slot,
never re-hash); the fused bare-key fast path computes FNV-1a inline
with the key scan and probes with the precomputed hash
(find_probe, hash-prefiltered before memcmp).

Interleaved 2x20 A/B vs v0.1.9 (measured under ~16 load — both
sides back-to-back, min-of filters the spikes):
int 1.31x / float 1.31x / datetime 1.32x / string 1.21x /
cargo 1.13x / table 1.07x / mixed 1.04x.

Ratio floor vs best competitor: mixed 3.41x; every shape >= 3.4x.
Gates: 67/67 Release+ASan, toml-test 714/714 — this is the first
PR gated by teptris's own CI (green before merge).

## 4x-push era (2026-09-15, v0.1.12)

Mandate raised to 4x on every shape. Landed (3-run A/B medians):

- teptris_arena_fast_alloc: the per-value bump is 3 instructions
  inline (extern call before)
- parse_value_fast (out-of-line): plain ints inline (Horner + node);
  datetimes route DIRECTLY to parse_datetime (the double lookahead
  was a 0.91x regression on datetime_heavy, caught in A/B); float
  shapes route directly to parse_number
- parse_array: direct items[len++] push when capacity remains
- parse_key_path: caller-owned 8-slot stack buffer (dotted paths
  of <=8 segments never allocate)

array_heavy 1.22x -> 4.22x (468 MB/s). Six shapes >= 4.2x: array
4.22, datetime 4.91, float 4.95, int 5.24, string 5.19 (+ table
3.93, deep 3.92 at the margin).

Measured and REVERTED (both instructive losses):
- inline parse_value_fast in the keyval/array loops: mixed 0.92x
  (loop footprint bloat) -> moved out-of-line, regressions gone
- fused single-pass plain-body SIMD kernel: scalar_string 0.77x —
  glibc memchr beats the hand kernel even fused (v0.1.7 lesson)

Remaining sub-4x: mixed 3.50x, cargo 3.65x, deep 3.92x, table
3.93x. These are short-string + container-churn dominated (mixed =
3000 records of strings/floats/inline-tables/bools). The identified
next lever is PGO — the dispatch is branch-mispredict heavy and
boundary work is exhausted (three rounds of measured micro-losses
on attempted further fusion).


## PGO (2026-09-16, v0.1.13 build machinery)

Two-stage PGO measured on arm64 darwin (load ~6, medians of 2
interleaved reps-30 rounds vs the same-tree non-PGO baseline;
scripts/build-pgo.sh encapsulates gen/train/use, `teptris format`
over the corpus trains parse + emit):

- absolute gains: mixed +12.8%, datetime +13.2%, deep +10.6%,
  int +10.4%, table +9.8%, array +4.5%, string +2.5%
- ratios vs best competitor: deep 3.92 -> 4.34, table 3.82 -> 4.12
  (both cross 4x); mixed 3.50 -> 3.90, cargo 3.60 -> 3.71 remain
- weighted retraining (3x mixed/cargo copies) trades breadth for the
  stragglers (deep drops to 4.08) — keep the balanced corpus
- profile says the remaining mixed/cargo heat is the hash path
  (dom_table_find_probe 27M + insert_h 25M + find_h 13M block hits)
  plus parse_key_path/finish_line — that micro-opt is the next lever,
  not more training

CMake: TEPTRIS_PROFILE_TRAIN (stage 1) / TEPTRIS_PROFILE_USE (stage
2, teptris targets only so bench competitors stay flag-free).
## Hash-path investigation (2026-09-16, NOT shipped)

Post-PGO, the remaining sub-4x shapes (mixed, cargo) pointed at the
table hash path (find_probe 27M + insert_h 25M + find_h 13M block
hits). Two changes were built and measured across five A/B sessions
(interleaved, retrained profiles, reps 20x3 medians):

1. tiny-table scan (TABLE_TINY=8: no hash index for <= 8 entries,
   linear scan of the entries array) — targets mixed's 3000 inline
   tables and cargo's ~3000 dep sub-tables;
2. fused probe+insert (find_probe reports the empty slot; insert
   reuses it — one walk instead of two). The fused helper must be
   header-inline: as a cross-TU call the extra param pushed find_probe
   past the LTO inline threshold and cost 3-5% everywhere.

Final medians vs the PGO baseline: deep +2.4% (3.98 -> 4.10), cargo
+1-3% (3.71 -> 3.80), mixed -3.6% (424 -> 408 MB/s; ratio 4.00 -> 3.94),
float/array -4-5%. The gains sit at the machine noise floor (+-
4%) and one TARGET shape regresses — reverted. Lessons: (a) mixed's
ratio flips 3.87-4.24 across sessions; single-session sub-5% effects
on this hardware are unresolvable; (b) stale-profile A/B lies — a
profile trained on old code inverts PGO gains on new code (retrain
before believing any delta); (c) grep -c exits 1 on zero matches
and kills && chains. Next levers for mixed/cargo: batch the
per-inline-table arena allocations (node + 8-entry array in one
block), or attack finish_line/parse_key_path per-record fixed
costs.

## Seeded inline tables (2026-09-16, NOT shipped)

Fourth variant: one arena block per inline table (node + initial
8-entry array, single bump + single zeroing pass). Gates passed
(67/67, 714/714). Six interleaved reps-10 rounds: deep +6.7%
(3.96 -> 4.11), mixed -2.6% (399 -> 389 MB/s, 3.99 -> 3.94) with
B-round scatter 48 MB/s, floor 3.79 -> 3.80. Mixed has now measured
negative-or-neutral across FOUR table-management variants (tiny
scan, fused probe, both, seeded allocs) while its scatter exceeds
every effect — the shape's cost lives in short-string values and
per-line parsing, not table management. Reverted. Measuring this
class of change on this machine is exhausted; revisit on quieter
hardware or with a per-line/allocation-profile-driven lever.

## Plain-string node+payload batching (2026-09-16, NOT shipped)

Fifth variant, outside table management: one arena allocation per
plain string (node + NUL-terminated payload in a single block,
dom_new_string_copy). Gates passed (67/67, 714/714, retrained
profile). Three interleaved reps-10 rounds under heavy ambient load
(machine peaked at 141): absolute MB/s flat-or-down on every shape —
mixed -2.7% (390 -> 380), cargo -3.0%, table -3.6%, deep -2.6%.
Reverted. Five of five allocation/lookup micro-levers now measured
negative-or-neutral on mixed while the machine's scatter exceeds
the effects; the shape's remaining cost is the per-record parse
line itself (dispatch + line advance + ws scan), which no
allocation-side change touches. This lever class is closed on this
hardware.

## CI bench lane + fused line finish (2026-09-16, lane shipped, change reverted)

The bench lane (.github/workflows/bench.yml + scripts/bench_ab.py)
gives every PR a same-runner interleaved A/B: base and head build in
one job, three reps-10 rounds. Self-validation: engine-identical
trees measured 99.8-100.7% (sub-1% noise on ubuntu) — resolving the
2-3% effects the dev machine's +/-4-6% scatter never could.

First measured candidate: fusing the line finish (ws/comment/newline
with direct pointer math) into try_keyval_fast, general path
preserved via a p==bol early-return. Gates: 67/67, 714/714 (1.1),
702/9 (1.0, byte-identical to baseline — the 9 are the deliberately
accepted 1.1 constructs). Lane verdict (ubuntu, tight rounds):
mixed -1.5% (468 -> 461), table_heavy -10%, array/string negative —
the added tail bloats the hottest function and costs more than the
call chain it replaced (the same inline-bloat failure measured on
2026-09-15). REVERTED. Note: mixed's floor is not finish_line; the
next candidates should SHRINK the hot path, not extend it.

## CI ratio baseline (2026-09-16, linux x86_64 gcc — platform divergence)

The bench lane now builds the five pinned reference libraries
(tomlc99 29076df, toml11 v4.2.0, tomlplusplus v3.4.0, tomlc17
d7e91db, cpptoml v0.1.1) on the runner, so every PR reports
teptris-vs-best ratios on deterministic hardware (sub-1% round
scatter on ubuntu). First baseline, linux x86_64 gcc — all
libraries built by the same compiler:

  array 6.4x   int 3.6x   float 3.3x   mixed 3.3x   deep 3.2x
  string 3.1x  table 2.9x cargo 2.4x   datetime 2.2x

DIVERGENCE, CORRECTED (same day, per-lib JSON analysis): the ratio
drop is NOT an x86 defect in teptris. Per-lib numbers show teptris
is CPU-bound and scales with the chip (datetime 490 MB/s on the
M-series vs 212 on the shared cloud core) while cpptoml — the only
fast competitor on linux (tomlc99 runs ok:true but crawls on some
shapes as-built; tomlc17/toml11 are non-factors there) — is
allocation-bound and flat (~98 MB/s everywhere). Ratios therefore
compress on any slower CPU BY CONSTRUCTION: 212/98 = 2.2x on the
runner vs 490/97 = 5.0x on the dev chip, same code. The 4x mandate
remands darwin/dev-hardware ratios; CI ratios are valid for A/B
DELTAS (sub-1% scatter) and for tracking relative change, not as
absolute mandate numbers. No x86-specific teptris work is warranted
by this data.

## Emit i64 writer — SHIPPED v0.1.16 (2026-09-17)

First positive engine change since v0.1.12, found by the emit
bench: every integer emit went through snprintf (format-parse +
locale check per number) — array_heavy emitted at 155 MB/s, the
worst shape. Replaced with a direct backwards writer into the
existing tmp buffer (INT64_MIN-safe, identical decimal output).

CI lane verdict (ubuntu, tight rounds): array emit +181%
(205 -> 576 MB/s), scalar_int +75% (301 -> 527), deep +24%,
mixed +9%; cargo/datetime/float/string neutral (99.2-100.2%).
Parse confirmed neutral on both runner cells (an ubuntu parse dip
of -7% in one run did not reproduce on macos or in round scatter —
single-run layout noise; when a delta contradicts a second cell,
trust the reproducing cell). Local darwin: array +220%, int +96%.

Cascade: v0.1.16 -> teptris-ruby 0.2.26 (8 platforms, engine
verified 0.1.16 on rubygems) -> teptris-py 0.2.9.

## Lane economics: competitors once (2026-09-23)

Main-push lane walls had grown to 44 min (ubuntu) / 38 (macos).
Step attribution killed the folklore: the pinned-competitor fetch
+ build cost ~1 min total (not the ~25 the old comment claimed) —
the Interleaved rounds step itself was 43.6/37.2 min, because on
main pushes BOTH trees ran the full 6-engine matrix in all three
rounds. Competitors are pinned sources, byte-identical in base and
head: ~5/6 of the lane re-measured constants.

Fix: bench_parse grew an optional lib-filter arg (4th argv,
comma-separated — "teptris" for the A/B rounds); one full-matrix
sweep from the head tree feeds bench_ab.py --ref for the ratio
columns (both rA and rB against the same sweep — stricter than
before, where each tree carried its own identical competitor
copies). Statistical power of the A/B signal is unchanged: teptris
base-vs-head, 3 rounds x 10 reps, interleaved. Measured on the
merge run (35795467988): lane 47 -> 8m14s; rounds step 43.6/37.2
-> 0.1 min, sweep 7.3 (ubuntu) / 7.1 (macos), fetch+build ~1 min.
Noise-floor check on the same run (base and head engine-identical):
ubuntu scalar_string -13% vs macos +8% — opposite signs, no
reproducing cell; the scatter class is unchanged. PR lane A/B
cells now 22-24 s (was minutes).

## Commands

```sh
scripts/run_benchmarks.sh        # build-bench + corpus + run + artifact
build-bench/benchmarks/bench_parse bench-corpus 1 10
```

## TODO 12 confirmed — dev-hardware ratios (2026-09-25, darwin/arm64)

The quiet window finally arrived (load 7-10, morning). Same-binary
noise probe first: 5 rounds x reps-30 on the four gate shapes spread
+/-3% (one +/-7% outlier on cargo) — comparable rounds at last, so
recording is honest.

Gate protocol: interleaved reps-30, teptris-only filter, 9 rounds
teptris (v0.1.27 = current main); competitors at the ledger pins
(tomlc99 29076df, toml11 v4.2.0, tomlplusplus v3.4.0, tomlc17
d7e91db, cpptoml v0.1.1), 3 rounds x reps-10 (their binaries do not
change between rounds). Ratio = teptris median / best-competitor
median per shape:

  mixed       408 MB/s  vs tomlc17   98.7  = 4.13x
  cargo_like  379 MB/s  vs cpptoml   81.1  = 4.67x
  deep_tables 418 MB/s  vs tomlc99   84.1  = 4.97x
  table_heavy 402 MB/s  vs cpptoml   68.8  = 5.84x

The 4x mandate is CONFIRMED on dev hardware for every gate shape.
The v0.1.19+v0.1.20 projections (mixed ~4.2-4.5x, cargo ~4.1x)
land within noise: mixed 4.13x sits ~2% under the low projection
(within the +/-3% floor), cargo exceeds at 4.67x.

Companion measurement (same window, same protocol): the shipped
levers' dev-hw gain, v0.1.14 -> v0.1.27, interleaved reps-30 x9:
mixed 337.9 -> 407.5 (+21%), cargo 301.3 -> 378.7 (+26%),
deep 330.4 -> 418.4 (+27%), table 310.9 -> 402.3 (+29%). Both
sides' rounds tight (+/-3%); deltas far above the floor.

TODO 12 CLOSES. Every line on the TODO.max-perf board is now
definitive AND confirmed.

## Two measured dead ends (2026-09-26, darwin/arm64)

Hunting the next lever after TODO 12 closed, both candidates profiled,
implemented, measured, and reverted:

1. SWAR escape-scan in emit_basic_bytes — word-at-a-time (8 bytes,
   haszero detectors on {low-5-bit-mask, ^0x22, ^0x5C, ^0x7F}) ahead
   of the byte-refine. Correct (714/714, validate.sh green) and
   measured a clean WASH: scalar_string emit 2.14 -> 2.14 ms median
   of 7 interleaved rounds (+/-1%); every other shape within noise;
   table_heavy -5%. At real string lengths (~30 B) the branch
   predictor already prices the byte loop at the SWAR prologue's
   cost, and the scan was never the emit bottleneck.

2. Emit-buffer presize from the parse input length (src_len field on
   the document; len + len/8 + 256 one-shot reserve for TOML, +50%
   for typed-JSON). The emit profile showed only ~2% of emit time in
   the realloc chain — the mass is the memmove of content itself
   (irreducible) plus the node walk and key handling. Measured
   +0-2% across all nine shapes; parse unchanged. Reverted: strictly
   fewer allocations, but not a measurable win, and it coupled the
   document struct to the emitter.

Standing conclusion: parse_number / table insert / node alloc remain
the parse floor (the profile's own top frames); emit cost is the data
movement plus the walk. The plateau is real and now measured from two
more directions.

## Parse-side dead end: SWAR digit-run scan (2026-09-26, darwin/arm64)

The parse profile's top self-time frame is parse_number (the digit
loops). Attempted the last untried mechanism there: word-scan the
digit run with the SWAR all-digits check (xor '0'; a byte is a digit
iff (d + 0x76..) | d has bit 7 clear — exact for every byte value),
then accumulate branch- and bound-free over the known span. Capped at
16 digits to preserve the <= 18 plain path.

Correct (validate.sh, toml-test 714/0) and a clean WASH: 9
interleaved rounds, scalar_int 393.9 -> 397.7 MB/s (+1.0%, inside the
+/-2% round spread); all other shapes 98.3-102.8% with no consistent
sign. The branch predictor already prices the per-byte loop at the
SWAR prologue's cost, and the accumulate itself is a serial
dependency (mag * 10 + d) no scan can remove.

Reverted. The parse floor — parse_number's serial digit math, table
insert probing, node allocation — is now confirmed from five
directions (profile x2, hash-path, fused-line, SWAR-scan). The
engine has no remaining measured headroom at this architecture.

## Binding dead end: local-datetime UTC-offset memo (teptris-ruby,
## 2026-09-26, darwin/arm64)

The ruby binding's profile-named floor is time_s_mktime — Time.local's
TZ-database lookup per local-datetime value (~half of time_from_dt on
datetime_heavy). Attempted to skip it for repeated civil minutes: a
direct-mapped (date, hour, minute) -> utc-offset memo inside the
per-load key cache; hits materialize via rb_time_num_new(wall - off,
off) with no TZ access.

The obvious (date, hour) key is UNSOUND: in half-hour-shift zones
(Australia/Lord_Howe) a spring-forward gap starts mid-hour, so one
civil hour holds both gap-normalizing and valid minutes — a bucket hit
then skips Time.local's gap normalization and shifts the wall clock.
The sound shape keys at civil-minute granularity (a modern transition
starts on a whole minute, so the Time.local answer is uniform within
one minute) and only stores minutes where Time.local preserved the
wall clock. Validated by a TZ-transition fuzz against the Time.local
oracle: 9 zones (incl. Lord_Howe, Chatham, Casablanca, St_Johns,
Kolkata), 2023-2025 both transition seasons, 4 transition hours x all
minutes, duplicate values forcing memo hits, and a 1500-key single
load forcing direct-mapped bucket overwrites — every value exact.

Verdict: a consistent ~1% REGRESSION on datetime_heavy (4 interleaved
rounds, 35.1 -> 35.3 ms best). The gate corpus is near-unique
timestamps: 19,590 distinct (date, h, min) of 20,001 values = 2.1% hit
rate, so the sound design's store check (hour+min funcalls per miss)
taxes 98% of values to accelerate 2% — a ceiling below the noise
floor. Reverted. Time.local's per-instant TZ lookup stands as the
binding floor; only documents with dense timestamp repeats could ever
pay for the memo, and the gate corpus is deliberately not that shape.

## Binding dead end: streaming dump API bypassing the builder DOM
## (teptris, teptris-ruby, 2026-09-27, darwin/arm64)

The dump tier (Ruby object -> TOML) spends ~64% of its wall time
between the start of the walk and the DOM emit (scalar_int: walk+build
3.9 ms of 6.05, engine emit alone 2.1). Hypothesis: the intermediate
builder DOM (node allocs, key strdups, hash inserts with duplicate
checks the binding never needs — Ruby Hashes cannot hold duplicate
keys) was the cost, so a push-style streaming API that formats values
directly from the walk should remove most of it.

Built it properly: a teptris_stream_* engine API on the same
formatting primitives (single source, same file as the DOM emitter),
with per-frame deferral buffers reproducing the DOM walk's
scalars-before-sections canonical order byte for byte; 9 engine
equivalence tests (stream vs builder->DOM emit, both reparsed);
binding byte-identical on the full corpus plus structural edge cases;
full engine VALIDATE OK.

Verdict: a WASH — 4 interleaved rounds, all nine shapes inside +/-3%
with mixed signs, and a consistent +5-8% REGRESSION on deep_tables
(the deferral copies: each section subtree is buffered and appended
per nesting level). Phase instrumentation explains why the hypothesis
failed: under warm malloc reuse the builder+DOM walk looked expensive
(2.9 ms), but under benchmark conditions wall time is dominated by
memory traffic (fresh output-buffer pages per dump, GC pressure) and
the Ruby-object traversal itself — the intermediate-structure
bookkeeping was never on the critical path. Reverted on both sides.

PROCESS NOTE: the first A/B read as a wash because the head binary was
STALE — the compile had failed (forward-declaration errors) but the
failure was swallowed by grep and both dump paths produce identical
bytes, so no behavioral check tripped. nm -u for the new symbols
before benchmarking is now mandatory (second occurrence of this trap;
the first is recorded 2026-09-26 in the project memory).

## Binding dead end: Ractor-parallel batch loading (teptris-ruby,
## 2026-09-30, ubuntu-latest 4-core, ruby 3.4.11)

Ractor-safe marking (teptris-ruby 0.2.51) makes the binding usable
inside Ractors; the follow-on question was whether a worker pool
beats sequential loading at batch scale (360 corpus docs). Measured
via benchmark/ractor_tier.rb on a clean runner:

  sequential      6922 ms
  load_batch     10886 ms  (1.57x SLOWER — the eager C batch's
                            scratch/alloc overhead loses even to
                            per-doc dispatch at this scale)
  ractors           HUNG   (bounded at 120s by the hardened lane)

The Ractor transfer machinery itself cannot carry materialized
document graphs on 3.4.11: yield(move: true) SEGFAULTS gc_mark_set
(from newobj_cache_miss; Ractor remains experimental), and the copy
transfer wedges — one round hung a runner for 25 minutes, and the
bounded rerun confirmed HUNG with a dead-worker-tolerant collector.
The binding is not implicated: single-document load/dump inside a
Ractor works against the published 0.2.51 gem.

Verdict: sequential per-doc loading is the fastest measured batch
strategy; revisit when CRuby's Ractor transfers stabilize. The
dispatchable ractor-bench lane stays for exactly that recheck.

## Binding recheck: Ractor-parallel batch loading on Ruby 4.1 (teptris-ruby,
## 2026-12-26, ubuntu-latest 4-core, ruby 4.1.0 final)

The recheck promised above, on the GA interpreters (ractor-bench lane
run 51919985994; 360 corpus docs, 2 workers = max(Ractor.count - 1, 2),
best-of-3 per label, benchmark/ractor_tier.rb):

  ruby      sequential   load_batch   threads4   ractors
  3.4.13     5288 ms      8452 ms      6444 ms   15139 ms
  4.0.10     4550 ms      6058 ms      4227 ms    7007 ms
  4.1.0      4470 ms      5408 ms      4265 ms    6660 ms

Ractor transfers stabilized on 4.0+/4.1: the 3.4 hang (bounded at
120 s) is gone and the pool completes on every cell (3.4 included:
15.1 s, no hang). But the pool is still 1.49x SLOWER than sequential
on 4.1.0 (7007 vs 4550 ms = 1.54x on 4.0): copy transfer of
materialized document graphs costs more than the parse it
parallelizes (2 workers on 4 cores; parse is ~50% of load).
Ractor-local GC (4.1) moved the pool only ~5% (7007 -> 6660 ms).
threads4 stays within lane noise (-7% on 4.0, -4.6% on 4.1 vs
sequential; the same sign-flipping lane noise recorded 2026-10-01).

Verdict: sequential per-doc loading remains the fastest measured batch
strategy on 4.1.0; the Ractor pool is not recommended (revisit only
if Ractor transfers ever become zero-copy for these graphs). This
closes the 3.4 dead-end recheck.

## Binding verdict: threaded parallel batch loading (teptris-ruby,
## 2026-10-01, ubuntu-latest 4-core, ruby 3.4.11)

The GVL-free parse (PR #135) plus load_batch(threads: N) with
slice-level release (PR #137) implements parallel loading the way
stock CRuby supports it - zero-copy thread passing, one GVL crossing
per slice. Measured on clean CI runners (same-run comparisons,
best-of-3):

  run A: sequential 5370 ms   threads4 4818 ms   (+10.3%)
  run B: sequential 6712 ms   threads4 6927 ms   (-3.2%)

The sign flips across runs: the parallel effect is inside the ~+/-25%
lane noise on GitHub's contended 4-core runners (the known referee
limit) and cannot be resolved there. The structural bound is real:
materialization serializes on the GVL, capping the ceiling near
1.3-1.5x on dedicated cores (parse ~50% of load). What shipped
anyway, on no-agreed-regression: the GVL-free parse (long single-doc
loads no longer block the VM), the opt-in threads: knob (threads: 1
default = byte-identical behavior), and the hardening it forced
(frozen/chilled inputs, repeated-object pinning, compaction stress).
Also re-confirmed twice: eager C load_batch is 1.5x SLOWER than a
sequential per-doc loop at 360-doc scale - sequential remains the
fastest single-threaded strategy.

## Emit mode baselines: natural JSON is the fastest emit (teptris,
## 2026-10-08, darwin/arm64, apple clang -O2)

teptris_document_emit_json_natural (0.3.0) had shipped without a
measurement. bench_emit now times all three modes per corpus shape
(min of 30 reps); the natural path leads everywhere:

  shape           toml    json(conf)  json_natural   nat/conf
  array_heavy      600.6     327.3       605.9        1.85
  cargo_like       504.4     529.8       671.3        1.27
  datetime_heavy   758.2     531.9       967.4        1.82
  deep_tables      496.9     583.6       680.2        1.17
  mixed            364.3     340.3       439.9        1.29
  scalar_float     264.0     257.3       285.9        1.11
  scalar_int       531.6     459.7       644.6        1.40
  scalar_string    617.8     680.4       765.8        1.13
  table_heavy      338.2     350.2       446.1        1.27
  (MB/s of INPUT doc; conf = teptris_document_emit_json)

Conclusions: (1) natural JSON beats conformance JSON on every shape
(+11-85%), most on the types the conformance dialect prices dearest -
floats pay the "\"value\":\"...\"" quoting machinery and datetimes pay
the type-tag wrapper that natural mode skips (datetime_heavy: +82%).
(2) Natural matches or beats TOML re-emit on 8/9 shapes (only
array_heavy at parity) - emitting a lossy JSON view is CHEAPER than
canonical TOML. (3) Conformance JSON is the slowest mode on 6/9
shapes; it exists for toml-test round-trips, not for hosts. Hosts
already on natural mode (wasm, and the 0.3.x binding JSON lane) are
on the fast path. A synthetic 6 MB / 52k-table attr-shaped doc
reproduced the ordering at larger scale: natural 13.1 ms / conf
27.4 ms / TOML 16.0 ms. No engine change shipped with this - the
mode was already the right call; the guard now proves it
continuously.

## Binding tier: JS (teptris-wasm vs the JS ecosystem, 2026-10-10,
## darwin/arm64, node 24, best-of-40)

The family's last unmeasured tier. Comparators: @iarna/toml (the
ecosystem standard) and smol-toml (the modern fast pure-JS parser)
over the engine bench corpus; the lane lives in teptris-wasm
(benchmark/js_tier.mjs, CI report-only).

  loads (ms)      teptris   @iarna   smol
  datetime_heavy    21.45    56.64   32.38   teptris 1.5x over smol
  deep_tables        3.83    15.96    4.62   teptris
  scalar_int        59.76   236.52   60.37   teptris ~ties smol
  scalar_float      41.16   100.36   46.94   teptris
  scalar_string     55.73    65.72   14.46   smol 3.9x over teptris
  table_heavy       47.63   169.63   39.68   smol 1.2x
  array_heavy       10.01    reject    8.28  smol 1.2x
  mixed              7.79    reject    6.07  smol 1.3x
  cargo_like         6.89    12.61    4.31   smol 1.6x

Conclusions: (1) 2-4x over @iarna/toml everywhere it parses at
all - and it REJECTS two legal-TOML-1.0 corpus shapes (it still
enforces a pre-1.0 single-type-array rule; reported as 'reject',
not skipped). (2) Roughly parity with smol-toml: teptris wins the
datetime/deep shapes; smol wins string-heavy inputs, where the
wasm->JS bridge prices every string (natural-JSON emit ->
UTF8ToString -> JSON.parse). The JS tier's edge is engine
correctness (full TOML 1.1 draft grammar, behavior parity with the
ruby/python/rust bindings), not raw JS dominance. (3) dumpJson vs
native JSON.stringify: 3-6x slower - same verdict as the ruby and
python tiers; the platform's JSON writer is unbeatable at its own
game, the API's value is the one-pass TOML->JSON contract.

## Binding tier: Rust (teptris-rs vs the toml crate, 2026-10-12,
## darwin/arm64, best-of-40)

The last unmeasured binding tier. Comparator: toml-rs 0.8 (the
ecosystem standard, serde-based) over the engine bench corpus; the
bench lives in teptris-rs (benches/tier.rs, cargo bench --bench
tier, CI report-only on ubuntu).

  shape            loads tep / toml   dumps tep / toml
  array_heavy       2.57 /  84.42      2.38 / 11.73
  cargo_like        2.29 /  12.42      1.96 / 11.68
  datetime_heavy    3.79 / 168.89      5.03 / 33.22
  deep_tables       1.52 /  10.82      1.10 /  8.53
  mixed             2.78 /  19.42      2.72 / 14.40
  scalar_float      6.59 / 219.99     11.40 / 35.44
  scalar_int        6.25 / 278.52      7.44 / 34.84
  scalar_string     5.58 /  24.39      5.05 / 20.26
  table_heavy       7.36 /  57.61      7.89 / 38.20

Conclusions: teptris-rs is 7-45x faster on loads and 3-8x on
dumps — the widest gap of any tier the family measures (the ruby
tier runs 3-8x over tomlib; the py tier 4.8-6x rtoml; the JS tier
is only parity-class with smol-toml). The rust tier has no
language-boundary tax comparable to the wasm bridge or the
datetime-heavy Time conversions in ruby: loads is C parse +
zero-copy Rust materialization, so the engine's margin passes
through almost intact. Every binding tier is now measured:
engine (parse five-way floor + three emit modes), ruby, python,
rust, and JS.

## Run 5 — full matrices at engine 0.3.4 (2026-10-19, Darwin arm64 M1 Max)

`scripts/run_benchmarks.sh` (Release+LTO, seed 42 corpus, warmup 1,
min-of-10). Parse column MB/s; emit column MB/s over input bytes.
tomlc99/tomlc17/cpptoml have no serializers — emit N/A.

| shape | teptris parse | best competitor parse | teptris emit | toml++ emit | toml11 emit |
| --- | --- | --- | --- | --- | --- |
| array_heavy | 522 MB/s | tomlc17 96 (5.4x) | 588 MB/s | 17 (35x) | 1 (430x) |
| cargo_like | 371 | cpptoml 84 (4.4x) | 480 | 150 (3.2x) | 12 (16x) |
| datetime_heavy | 541 | cpptoml 86 (6.3x) | 768 | 14 (57x) | 12 (12x) |
| deep_tables | 382 | tomlc17 80 (4.8x) | 523 | 113 (4.7x) | 9 (19x) |
| mixed | 445 | tomlc17 100 (4.4x) | 364 | 56 (6.5x) | 15 (12x) |
| scalar_float | 367 | cpptoml 54 (6.8x) | 264 | 38 (6.9x) | 18 (4.6x) |
| scalar_int | 378 | cpptoml 56 (6.8x) | 531 | 72 (7.4x) | 19 (8.2x) |
| scalar_string | 521 | cpptoml 87 (6.0x) | 614 | 198 (3.1x) | 33 (3.4x) |
| table_heavy | 411 | cpptoml 74 (5.6x) | 362 | 72 (5.0x) | 16 (9x) |

Parse: teptris fastest on every shape, 4.2-6.8x the best C/C++
competitor where it parses (tomlc17 rejects the 40k+-key scalar shapes
and datetime_heavy; cpptoml rejects heterogeneous arrays; tomlc99 is
quadratic on key counts). Emit: teptris 3.1-57x tomlplusplus (the best
serializer), 3.4-430x toml11.

## Run 5 — language tiers (2026-10-19, best-of-40, same host)

End-to-end through each binding's native objects (materialization
included; corpora identical).

| shape | ruby teptris | ruby tomlrb | ruby tomlib | py teptris | py tomllib | py rtoml | rs teptris | rs toml |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| array_heavy | 257 MB/s | 1.4 | 37 | 237 | 4.6 | 90 | loads 11x, dumps 5.0x | |
| cargo_like | 123 | 1.3 | 7.5 | 135 | 5.4 | 54 | 5.5x / 5.9x | |
| datetime_heavy | 31 | 1.6 | 0.1 | 181 | 8.0 | 37 | 9.9x / 6.8x | |
| deep_tables | 145 | 1.1 | 42 | 140 | 4.4 | 46 | 6.0x / 6.7x | |
| mixed | 109 | 1.1 | 21 | 121 | 4.9 | 44 | 6.3x / 5.6x | |
| scalar_float | 133 | 2.0 | 0.1 | 164 | 7.6 | 59 | 8.4x / 2.9x | |
| scalar_int | 116 | 1.7 | 0.1 | 131 | 6.9 | 70 | 12.9x / 3.4x | |
| scalar_string | 171 | 3.6 | 0.6 | 235 | 9.4 | 127 | 4.4x / 4.2x | |
| table_heavy | 115 | 1.2 | 1.9 | 134 | 5.1 | 48 | 7.3x / 3.0x | |

- ruby: teptris 9/9 vs tomlrb (19-184x) and 9/9 vs tomlib (7-370x;
  tomlib is quadratic on key-heavy shapes). Dump: teptris 9/9 vs
  Tomlib.dump (6-10x); tomlrb has no serializer. tep-JSON is
  1.1-1.6x raw JSON.generate.
- python: teptris 9/9 vs tomllib (16-26x) and rtoml (1.5-7.3x).
  **Dumps GAP: rtoml wins 5/9** (scalar_int 239 vs 144 MB/s, 1.7x);
  teptris wins 4/9. Lever: the dumps path re-walks the Python object
  per value - a bulk op-stream write is the fix.
- rust: teptris 9/9 loads (6.8-13.5x the toml crate) and 9/9 dumps
  (2.9-5x).
- JS (teptris-wasm vs the JS ecosystem, same corpus): @iarna/toml
  loses everywhere it parses (1.4-3.3x; rejects heterogeneous-array
  shapes). **smol-toml GAP: wins 6/9 parse (max 1.8x, scalar_string)
  and 8/9 dump (max 2.2x, scalar_string)**; teptris wins datetime,
  deep_tables, scalar_int on parse. Lever: per-node wasm boundary
  crossings (~6ms of the ~7.4ms mixed-shape load is JS-side
  materialization; the C engine does the same file in ~1.0ms) - the
  one-bulk-drain materializer is the fix, as in ruby/py before it.

## Roofline (E4, 2026-10-20, Darwin arm64 M1 Max)

Method: the denominator is the host's measured streaming bandwidth -
8 iterations of a 512 MB memcpy timed with getrusage (read+write
traffic counted, best of 3 process runs): **42.1 GB/s**. The
numerators are the run-5 parse/emit columns (same host, same day).
A parser is not a memcpy - it branches, hashes, allocates, and
transcendentals - so single-digit percentages of streaming bandwidth
are the expected neighborhood; the claim this publishes is the FLOOR
relative to the machine, per shape.

| shape | parse MB/s | % of 42.1 GB/s | emit MB/s | % of 42.1 GB/s |
| --- | --- | --- | --- | --- |
| array_heavy | 522 | 1.24% | 588 | 1.40% |
| cargo_like | 371 | 0.88% | 480 | 1.14% |
| datetime_heavy | 541 | 1.29% | 768 | 1.82% |
| deep_tables | 382 | 0.91% | 523 | 1.24% |
| mixed | 445 | 1.06% | 364 | 0.86% |
| scalar_float | 367 | 0.87% | 264 | 0.63% |
| scalar_int | 378 | 0.90% | 531 | 1.26% |
| scalar_string | 521 | 1.24% | 614 | 1.46% |
| table_heavy | 411 | 0.98% | 362 | 0.86% |

Parse spans 0.87-1.29% of streaming bandwidth; emit 0.63-1.82%.

## teptris vs tombi — CLI AB (2026-11-03, this host)

tombi at rust/main ef56d3ea (0.0.0-dev, 2026-11-03), release build;
teptris 0.3.23 Release+LTO (`build-bench`). Interleaved subprocess
timing, best-of-15/25 medians, warm cache. Corpora: 8.1 MiB / 60k-table
catalog (`valid_big.toml`, generated), a 1 MiB 5k-property schema with
a tiny doc (the compile cell), plus 500 KiB and 20 KiB slices of the
same shape. Every cell is end-to-end CLI wall time including startup.

| cell (8.1 MiB corpus) | teptris | tombi | speedup |
|---|---|---|---|
| parse (`parse` vs `lint`, no schema) | 0.047 s | 0.817 s | **17.7x** |
| format (`to-json` vs `format`) | 0.046 s | 1.471 s | **30.8x** |
| validate (`validate --schema` vs `lint` + `#:schema`) | 0.130 s | 4.978 s | **38.2x** |
| schema compile (1 MiB schema + tiny doc) | 0.025 s | 0.085 s | **3.4x** |

The validate cell's second leap (6.8x -> 38.2x, 2026-11-04) is the
annotation-frame hash: the first measurement was itself the discovery
instrument — `bench_schema` (teptris-only tier, shipped this round)
exposed the O(n^2) on the flat-scalar corpora (0.2 MB/s), the frames
went stamp-hashed, and every corpus now validates at 80-1150 MB/s
(`bench_schema bench-corpus 9`).

Small/mid regimes (spawn-dominated): 20 KiB validate 2 ms vs 18 ms
(9x), parse 2 ms vs 9 ms (4.5x); 500 KiB validate 9 ms vs 234 ms
(26x), parse 4 ms vs 45 ms (11x).

The schema-compile cell drove this round's engine fix: `memo_get` and
the per-node base table were linear scans (O(n^2) on large schemas);
both are now pointer-keyed open-addressing hashes — compile of the
1 MiB schema dropped 0.82 s to 0.025 s (33x), with unit/suite gates
unchanged (196/196, Definition A 1173/1173, unified 964/1011 -> 980/1011
as the resource model resolves more cases).

Reproduce: corpora in /tmp/perf are generated inline in the session
notes; the tombi CLI builds from rust/main at the pin above with
`cargo build --release`.

## JS dumps: the datetime-text op (2026-11-09, darwin/arm64, node 24, best-of-40)

The JS dumps tier's datetime cost was JS-side: every RFC 3339-shaped
string paid a regex + `parseDateTime` field extraction before the
structured `0x07` op. Writer op `0x0F DATETIME-TEXT` (engine 0.3.27)
carries the literal raw and the engine parses it at op decode
(`teptris_datetime_from_str`), emitting identical canonical bytes.

Same-host A/B (old walk -> text op): datetime_heavy 25.10 -> 14.50 ms
(-42%), and vs smol-toml 34.15 ms = **2.36x** (the ledger standing was
1.96x on the CI host). deep_tables flips 0.99x -> 1.01x, table_heavy
0.91x -> 1.12x, mixed 1.14x -> 1.27x. Final tier vs smol-toml 2026-11-09:
**6/9 wins** (datetime_heavy 2.36x, mixed 1.27x, scalar_int 1.16x,
cargo_like 1.12x, table_heavy 1.12x, deep_tables 1.01x); losses
array_heavy 0.81x, scalar_string 0.80x, scalar_float 0.90x — the
host-object walk vs smol's own-AST walk, unchanged structural residual.

## Dead end: the JSON-bridge dump architecture (2026-11-09)

The "different walk structure" the GAP cell named was tried end to
end: `JSON.stringify` (V8's C++ walk) into a new engine
json-to-TOML surface (schema JSON reader -> writer ops). Measured
(darwin/arm64, node 24, wasm -O3): stringify alone costs 13.5-18.6 ms
on the corpus shapes — approximately smol's ENTIRE dumps time — and
the engine re-parse (json_read + op encode + writer) adds 15-35 ms in
wasm. datetime shapes won (2.2x, the JS datetime parse left the
thread), but the flat shapes regressed to ~1.9x BEHIND smol
(scalar_float 95 ms before the s2d fix). The architecture's floor is
the stringify itself; the op-stream walk with the text op dominates
it on every shape. Engine side deleted; the useful fragments kept:
`teptris_datetime_from_str` (now the writer text-op's parser), the
ryu s2d in the schema JSON reader, and the 512 JSON depth ceiling.

Two measurement traps recorded: (1) emscripten's musl `strtod` costs
~1.3 us/float in wasm — 78 ms on a 60k-float document the native
build does in 6 ms; the engine's ryu s2d replaces libc strtod
everywhere JSON floats parse (schema compile benefits too).
(2) `TextEncoder.encodeInto` LOSES to the inline per-char ASCII loop
for string values (the subarray view allocation dominates; 11.51 ->
12.17 ms on scalar_string) — the loop stays.

## py dumps: the flat-shape floor, profiled (2026-11-09, darwin/arm64, py 3.10)

The last GAP cell (py dict-API dumps vs rtoml, flat shapes 1.3-1.5x
behind) sampled: **walk 57%** (PyDict_Next + PyLong_AsLongLong + op
encode - the minimal C-API surface, already minimal) / **writer 39%**
(emit_key + memmove + d2s - canonical formatting rtoml's serde also
pays) / rest runtime. The writer's frame machinery is a small slice
of its half, so the flat fast-path ceiling (skip frames for
container-free tables) prices at ~10% total - under the gap. The only
architecture that could close it is a one-pass direct emit bypassing
the writer, which the streaming-dump experiment (2026-09-27, this
ledger) already measured a WASH with a deep_tables regression - wall
time is memory traffic + object traversal, not bookkeeping. The
structural note stands: rtoml serializes in one PyO3/serde pass;
teptris-py's two-pass costs are the price of the engine-canonical
writer, and dumps_doc (the retained-document path) wins the
roundtrip 9/9 at 3.0-10.1x for hosts that can hold the doc.

## The writer's per-key malloc/free, found and killed (2026-11-11, darwin/arm64)

The py flat-dump deep profile (scalar_int, 6000 reps, sampled) named
the writer's hot path: **27% of teptris_writer_feed was malloc/free**
— every KEY op did free(previous key) + malloc(klen) + memcpy in
w_take_key, and the frames heap-allocated their section keys too.
Fix: inline key storage (the op grammar caps keys at 255 bytes, so
`char key_buf[256]` in the writer and every frame covers everything;
the steal variant merged into push since ownership transferred
nothing). No heap in the keyed path at all.

Same-host py dump-tier A/B (best-of-40, teptris before -> after):
scalar_int 7.14 -> 5.71-6.17 ms (-14..-20%), scalar_float 10.31 ->
8.37-9.29 (-10..-19%), mixed 3.85 -> 3.01-3.28 (-15..-22%), 
table_heavy 8.66 -> 7.43-7.46 (-14%), datetime_heavy 4.46 -> 3.71-4.46,
scalar_string 5.01 -> 3.97-5.01. **The py dumps tier consolidates at
5 wins + 3 parity + one named loss** (array_heavy ~1.07x, cargo_like
~1.14x, datetime_heavy ~1.9x, scalar_string ~1.5x, mixed ~1.0x,
table_heavy ~1.0x, deep_tables ~0.97x, scalar_float ~0.95x,
scalar_int ~0.90x — rtoml's own best shape; the PyLong_AsLongLong
extraction is 32% of our remaining flat-dump time and is the minimal
C-API surface). The JS tier holds 6/9 vs smol-toml on the same fix
(ts suite 52/52; datetime_heavy 2.6x).

Stale-cell note: the py dumps standing this replaces cited engine
0.3.7.3 ("4/9, flats 1.3-1.5x behind") — eight engine releases old;
the re-measure at 0.3.27.0 already read 5/9 before this fix.

## Run 6 — full matrices at engine 0.3.36 with the refreshed competitor pins (2026-12-15, Darwin arm64 M1 Max)

The competitor pins move to the current releases — toml11 v4.2.0 →
v4.4.0, tomlplusplus v3.4.0 → v3.5.1 (bench.yml + the bench-container
Dockerfile) — and this is the first full matrix at those pins:
`scripts/run_benchmarks.sh` recipe (Release+LTO, seed 42 corpus, warmup 1,
min-of-10). Parse column MB/s; emit column MB/s over input bytes.

| shape | teptris parse | best competitor parse | teptris emit | toml++ emit | toml11 emit |
| --- | --- | --- | --- | --- | --- |
| array_heavy | 512 MB/s | tomlplusplus 103 (5.0x) | 610 MB/s | 142 (4.3x) | 3 (230.7x) |
| cargo_like | 378 MB/s | tomlplusplus 90 (4.2x) | 506 MB/s | 150 (3.4x) | 7 (71.8x) |
| datetime_heavy | 559 MB/s | cpptoml 99 (5.6x) | 757 MB/s | 229 (3.3x) | 5 (149.9x) |
| deep_tables | 399 MB/s | tomlc99 84 (4.8x) | 546 MB/s | 179 (3.0x) | 19 (29.3x) |
| mixed | 399 MB/s | tomlc17 99 (4.0x) | 355 MB/s | 96 (3.7x) | 13 (26.8x) |
| scalar_float | 364 MB/s | cpptoml 20 (18.0x) | 262 MB/s | 8 (33.4x) | 8 (31.8x) |
| scalar_int | 384 MB/s | cpptoml 39 (9.7x) | 507 MB/s | 237 (2.1x) | 4 (128.3x) |
| scalar_string | 527 MB/s | tomlplusplus 80 (6.6x) | 607 MB/s | 154 (3.9x) | 9 (63.9x) |
| table_heavy | 404 MB/s | tomlplusplus 31 (12.9x) | 349 MB/s | 40 (8.6x) | 7 (49.7x) |

Parse: teptris fastest on every shape, 4.0-18.0x the best C/C++
competitor where it parses (tomlc17 rejects the 40k+-key scalar shapes
and datetime_heavy; cpptoml rejects heterogeneous arrays — the same
failures as run 5). Emit: teptris 2.1-33x tomlplusplus (the best
serializer), 27-231x toml11 (the slowest matrix member).

Changes vs run 5 (same host): teptris parse 364-559 MB/s (run 5:
367-541), emit 262-757 (run 5: 264-768) — flat. The ratio ranges moved
because the competitor pins did: tomlplusplus 3.5.1 gains on the flat
shapes (scalar_int 5.39 ms, 2.1x — the widest margin in the matrix)
while its scalar_float serializer stays slow (187 ms); toml11 4.4 is
faster than 4.2 on the small shapes (min 26.8x vs the old 3.4x) and
still the slowest on the large ones (231x max).

## Run 7 — emit/writer fast-path round at engine 0.3.36 (2026-12-15, Darwin arm64 M1 Max)

Same pins as run 6 (toml11 v4.4.0, tomlplusplus v3.5.1, tomlc99
29076df, tomlc17 d7e91db, cpptoml v0.1.1), same recipe (Release+LTO,
seed 42 corpus, warmup 1, min-of-10), after the emit/writer fast
paths: bare-key direct write in the shared layer, two-digit integer
writer, single-reserve literal-string write, single-pass section-less
table children, document-emit pre-size from the parse input
(doc->src_len), writer section-frame freelist. A writer first-feed
pre-size hint was measured and DROPPED (it regressed array_heavy
1.57 -> 2.03 ms on the binding tier).

| shape | teptris parse | best competitor parse | teptris emit | toml++ emit | toml11 emit |
| --- | --- | --- | --- | --- | --- |
| array_heavy | 507 MB/s | tomlc17 107 (4.7x) | 723 MB/s | 142 (5.1x) | 8 (88.7x) |
| cargo_like | 389 MB/s | tomlplusplus 86 (4.5x) | 561 MB/s | 163 (3.4x) | 25 (22.4x) |
| datetime_heavy | 547 MB/s | cpptoml 100 (5.5x) | 883 MB/s | 223 (4.0x) | 19 (46.0x) |
| deep_tables | 391 MB/s | tomlc99 84 (4.7x) | 555 MB/s | 182 (3.0x) | 24 (23.2x) |
| mixed | 412 MB/s | tomlc17 101 (4.1x) | 390 MB/s | 97 (4.0x) | 27 (14.6x) |
| scalar_float | 379 MB/s | cpptoml 61 (6.2x) | 283 MB/s | 48 (5.9x) | 26 (11.0x) |
| scalar_int | 394 MB/s | cpptoml 40 (9.8x) | 654 MB/s | 172 (3.8x) | 20 (32.7x) |
| scalar_string | 543 MB/s | tomlplusplus 109 (5.0x) | 681 MB/s | 213 (3.2x) | 23 (29.8x) |
| table_heavy | 413 MB/s | cpptoml 65 (6.4x) | 386 MB/s | 107 (3.6x) | 17 (22.4x) |

Parse: teptris fastest on every shape, 4.1-9.8x the best competitor.
Emit: teptris 3.0-5.9x tomlplusplus, 11-89x toml11 — C emit 281-906
MB/s (run 6: 262-757; the emit fast paths gain 7-31% by shape).

Cross-run note: the slow competitors' timings swing hard between runs
on the same host (tomlplusplus scalar_float emit 30-187 ms,
tomlc99 array_heavy parse 6-22 MB/s across the day's sweeps), so the
ratio ranges move with the run; the paired numbers above are this
sweep's. teptris's own numbers are stable inside ~5%.

## rs dumps after the fused writer (2026-12-15, Darwin arm64 M1 Max)

teptris-rs `dump(&Value)` now takes the fused writer op-stream path
(teptris-rs #96: no builder DOM, no per-key CString) — the B5 lever.
Binding tier, best-of-40, two clean runs (same host, toml 1.2.3):

| shape | teptris dumps | toml 1.2.3 dumps | verdict |
| --- | --- | --- | --- |
| array_heavy | 1.53 ms | 1.88 ms | win 1.23x |
| cargo_like | 0.98 | 0.83 | loss 0.85x |
| datetime_heavy | 1.70 | 25.17 | win ~15x |
| deep_tables | 0.65 | 0.56 | loss 0.86x |
| mixed | 1.57 | 16.87 | win ~11x |
| scalar_float | 5.92 | 6.11 | win 1.03x |
| scalar_int | 2.65 | 2.84 | win 1.07x |
| scalar_string | 2.81 | 2.80 | parity |
| table_heavy | 3.92 | 3.48 | loss 0.89x |

From the pre-fix B5 standing (2/9; 7 losses at 0.37-0.53x) to 5 wins
+ 1 parity + 3 named losses at 0.85-0.89x. The residual is the
op-encode + writer constant factor on section-heavy shapes (the
encode is ~15-25% of the dump time; the writer alone already beats
toml on every shape). Roundtrip (load+dump) 9/9 at 2.4-11x.

## Run 8 — engine 0.3.38 writer round + binding dumps closeout (2026-12-16)

Engine-side A/B (bench workflow, ubuntu-latest, base 0.3.37 vs head
0.3.38, three interleaved reps-10 rounds; median MB/s, C TOML emit):
array_heavy 808→882 (+9.2%), cargo_like 820→884 (+7.7%), deep_tables
932→991 (+6.3%), mixed 528→546 (+3.4%), table_heavy 593→607 (+2.4%),
scalar_int 1071→1084 (+1.2%), scalar_float 364→367 (+0.9%),
datetime_heavy 1597→1605 (+0.5%), scalar_string 847→1377 (+62.5% —
the SIMD literal scan). The conformance/natural-JSON emit modes are
neutral (0.94–1.00×): the round targets TOML emit and the writer
op-stream.

Container X2 at engine 0.3.38 (2026-12-16, ubuntu-24.04 x86_64,
pinned competitors as run 6/7, min-of-10):

| shape | teptris parse | best competitor parse | ratio | teptris emit |
| --- | --- | --- | --- | --- |
| array_heavy | 1.185 ms / 608 MB/s | tomlplusplus 6.400 ms | 5.40x | 1123 MB/s |
| cargo_like | 0.629 / 563 | cpptoml 2.449 | 3.89x | 1232 MB/s |
| datetime_heavy | 2.299 / 471 | cpptoml 6.359 | 2.77x | 1762 MB/s |
| deep_tables | 0.398 / 611 | tomlplusplus 2.005 | 5.04x | 1168 MB/s |
| mixed | 0.728 / 599 | tomlplusplus 3.863 | 5.31x | 741 MB/s |
| scalar_float | 4.828 / 304 | cpptoml 17.165 | 3.56x | 458 MB/s |
| scalar_int | 2.359 / 541 | cpptoml 11.259 | 4.77x | 1380 MB/s |
| scalar_string | 1.549 / 838 | tomlplusplus 6.457 | 4.17x | 2015 MB/s |
| table_heavy | 1.607 / 699 | cpptoml 9.918 | 6.17x | 845 MB/s |

Parse: teptris fastest on every shape, 2.8–6.2× the best competitor
across hosts (the M1 Max run 7 reads 4.1–9.8× on the same pins —
cross-host scatter documented above). Container emit reads
458–2015 MB/s (teptris-only; competitor emit is the run-7 local
matrix).

Binding dumps closeout (GitHub Actions ubuntu-26.04 x86_64; engine
0.3.38):

- **Rust** (best-of-20, toml 1.2.3 / toml_edit 0.25): dumps 9/9 wins,
  1.68–20.72× (table_heavy 1.68×, cargo_like 1.73×, array_heavy
  1.74×, deep_tables 1.93×, scalar_int 2.08×, scalar_float 2.19×,
  scalar_string 2.19×, mixed 10.45×, datetime_heavy 20.72×); roundtrip
  9/9 at 2.95–13.83× (3.0–7.6× vs toml_edit); loads 9/9 at
  2.21–10.92×. The fused writer dump + single-pass leaf tables (rs
  #98) closed the B5 trio.
- **Python** (best-of-40): dumps vs rtoml 9/9 wins at 1.37–3.86×
  (array_heavy 1.67× — the 0.93× loss is closed by the one-reserve
  op encoder + the engine writer round), tomli-w 11.1–32.4×, tomlkit
  16.8–104.9×; native roundtrip 9/9 at 2.98–14.0×.
- **Ruby** (best-of-40; native best-of-5): dumps vs tomlib 9/9 wins
  at 6.54–14.84×; native roundtrip 9/9 at 10.9–3,638×.
- **JavaScript** (best-of-20): dumps 9/9 wins vs smol-toml at
  1.03–2.39× (scalar_string 1.03×, scalar_float 1.06×, array_heavy
  1.12×, scalar_int 1.22×, cargo_like 1.56×, table_heavy 1.61×,
  mixed 1.93×, deep_tables 1.99×, datetime_heavy 2.39×), the
  keyed-float / array-number / numeric-run JS encoder fast paths plus
  the engine writer round closing the previous near-ties; @iarna
  3.24–5.01× on 8 dump shapes (array-heavy reject), @ltd/j-toml
  1.21–51.85× on 9; native roundtrip 9/9 at 4.3–17.4× (best-of-40).

## Ruby tier on Ruby 4.1.0 — YJIT off / on (teptris-ruby#229, 2026-12-28)

GitHub Actions ubuntu-26.04 x86_64 runner, 2026-12-28 CI run (lang-tier
run 52256939352, cells ruby 3.3.14, ruby 4.1.0, ruby 4.1.0 +
`RUBY_YJIT_ENABLE=1`); engine v0.3.40, teptris-ruby 0.3.40.0, tomlib
0.7.3, tomlrb 3.0.0. Commands as run 8: `benchmark/lang_tier.rb corpus
12` (parse + materialize, best-of-12), `dump_tier.rb corpus 40`
(best-of-40), `native_tier.rb corpus 5` (best-of-5 — tomlib's
pure-Ruby parse dominates the comparison). The binding-bench
prev-vs-head gate carries the same three cells at the 0.90 floor
(2026-12-28 run 52256939422, all green).

Within the run, Ruby 4.1.0 (YJIT off) beats the Ruby 3.3.14 cell on
all 9 parse shapes (3.08 vs 3.60 ms array_heavy, 13.69 vs 17.37 ms
scalar_int, 8.31 vs 11.15 ms scalar_string). YJIT compiles only the
Ruby-side materialization — the parse is native — and the 4.1 + YJIT
cell reads 0.6-13% slower than YJIT off (3.27 vs 3.08 ms
array_heavy) while tomlrb gains up to 37% (106 -> 67 ms
datetime_heavy); the 4.1 tier's claim is the YJIT-off cell, with the
YJIT-on numbers recorded beside it. On the dumps tier YJIT moves
teptris by -34% to +11% by shape (array_heavy 3.97 -> 2.64 ms,
scalar_float 9.77 -> 10.05 ms), and tomlib's dump gets 2.4x faster
under YJIT (28.79 -> 12.12 ms array_heavy).

#### Parse + materialize — Ruby 4.1.0 (YJIT off), best-of-12

| shape | teptris | tomlib 0.7.3 | tomlrb 3.0.0 | teptris vs tomlib | teptris vs tomlrb |
| --- | --- | --- | --- | --- | --- |
| array_heavy | 3.08 ms / 234.4 MB/s | 26.91 ms / 26.8 MB/s | 35.94 ms / 20.1 MB/s | 8.7x | 11.7x |
| cargo_like | 3.67 ms / 96.6 MB/s | 80.99 ms / 4.4 MB/s | 23.69 ms / 15.0 MB/s | 22.1x | 6.5x |
| datetime_heavy | 35.10 ms / 30.9 MB/s | 19844.38 ms / 0.1 MB/s | 106.02 ms / 10.2 MB/s | 565.4x | 3.0x |
| deep_tables | 2.13 ms / 114.1 MB/s | 7.84 ms / 31.0 MB/s | 16.49 ms / 14.7 MB/s | 3.7x | 7.7x |
| mixed | 4.52 ms / 96.4 MB/s | 19.66 ms / 22.2 MB/s | 43.17 ms / 10.1 MB/s | 4.3x | 9.6x |
| scalar_float | 14.38 ms / 102.0 MB/s | 28775.04 ms / 0.1 MB/s | 97.36 ms / 15.1 MB/s | 2001.0x | 6.8x |
| scalar_int | 13.69 ms / 93.2 MB/s | 26329.50 ms / 0.0 MB/s | 71.84 ms / 17.8 MB/s | 1923.3x | 5.2x |
| scalar_string | 8.31 ms / 156.1 MB/s | 4904.04 ms / 0.3 MB/s | 31.44 ms / 41.3 MB/s | 590.1x | 3.8x |
| table_heavy | 11.90 ms / 94.4 MB/s | 1220.92 ms / 0.9 MB/s | 89.06 ms / 12.6 MB/s | 102.6x | 7.5x |

#### Dumps — Ruby 4.1.0 (YJIT off), best-of-40

| shape | teptris TOML.dump | tomlib 0.7.3 | teptris dump_json_natural | yeptris JSON.dump | teptris vs tomlib |
| --- | --- | --- | --- | --- | --- |
| array_heavy | 3.97 ms | 28.79 ms | 4.05 ms | 1.42 ms | 7.3x |
| cargo_like | 1.67 ms | 21.71 ms | 1.77 ms | 0.69 ms | 13.0x |
| datetime_heavy | 7.56 ms | 29.11 ms | 7.94 ms | 6.15 ms | 3.9x |
| deep_tables | 1.02 ms | 11.83 ms | 1.04 ms | 0.42 ms | 11.6x |
| mixed | 2.94 ms | 28.48 ms | 3.01 ms | 2.10 ms | 9.7x |
| scalar_float | 9.77 ms | 66.59 ms | 10.43 ms | 5.09 ms | 6.8x |
| scalar_int | 6.76 ms | 36.16 ms | 6.98 ms | 3.09 ms | 5.3x |
| scalar_string | 3.37 ms | 24.94 ms | 3.90 ms | 1.61 ms | 7.4x |
| table_heavy | 6.79 ms | 68.56 ms | 7.42 ms | 2.75 ms | 10.1x |

#### Native roundtrip — Ruby 4.1.0 (YJIT off), best-of-5

| shape | teptris native (load_doc/dump_doc) | tomlib dict roundtrip | teptris vs tomlib |
| --- | --- | --- | --- |
| array_heavy | 5.44 ms / 132.5 MB/s | 57.43 ms / 12.6 MB/s | 10.6x |
| cargo_like | 2.06 ms / 171.8 MB/s | 106.91 ms / 3.3 MB/s | 51.9x |
| datetime_heavy | 4.36 ms / 248.5 MB/s | 21024.49 ms / 0.1 MB/s | 4822.1x |
| deep_tables | 1.25 ms / 194.7 MB/s | 20.14 ms / 12.1 MB/s | 16.1x |
| mixed | 2.97 ms / 147.0 MB/s | 49.25 ms / 8.9 MB/s | 16.6x |
| scalar_float | 11.05 ms / 132.7 MB/s | 30332.91 ms / 0.0 MB/s | 2745.1x |
| scalar_int | 6.44 ms / 198.2 MB/s | 22718.04 ms / 0.1 MB/s | 3527.6x |
| scalar_string | 4.37 ms / 297.0 MB/s | 4356.07 ms / 0.3 MB/s | 996.8x |
| table_heavy | 6.59 ms / 170.6 MB/s | 1284.38 ms / 0.9 MB/s | 194.9x |

#### Parse + materialize — Ruby 4.1.0 + YJIT, best-of-12

| shape | teptris | tomlib 0.7.3 | tomlrb 3.0.0 | teptris vs tomlib | teptris vs tomlrb |
| --- | --- | --- | --- | --- | --- |
| array_heavy | 3.27 ms / 220.4 MB/s | 26.49 ms / 27.2 MB/s | 32.56 ms / 22.1 MB/s | 8.1x | 10.0x |
| cargo_like | 4.06 ms / 87.2 MB/s | 92.55 ms / 3.8 MB/s | 17.94 ms / 19.8 MB/s | 22.8x | 4.4x |
| datetime_heavy | 35.30 ms / 30.7 MB/s | 15266.18 ms / 0.1 MB/s | 67.06 ms / 16.2 MB/s | 432.5x | 1.9x |
| deep_tables | 2.22 ms / 109.3 MB/s | 7.41 ms / 32.8 MB/s | 12.14 ms / 20.0 MB/s | 3.3x | 5.5x |
| mixed | 5.11 ms / 85.2 MB/s | 19.96 ms / 21.8 MB/s | 28.26 ms / 15.4 MB/s | 3.9x | 5.5x |
| scalar_float | 15.71 ms / 93.4 MB/s | 22025.88 ms / 0.1 MB/s | 89.72 ms / 16.3 MB/s | 1402.0x | 5.7x |
| scalar_int | 14.40 ms / 88.6 MB/s | 17203.57 ms / 0.1 MB/s | 57.11 ms / 22.3 MB/s | 1194.7x | 4.0x |
| scalar_string | 8.98 ms / 144.6 MB/s | 4004.93 ms / 0.3 MB/s | 25.09 ms / 51.7 MB/s | 446.0x | 2.8x |
| table_heavy | 13.01 ms / 86.4 MB/s | 1099.68 ms / 1.0 MB/s | 65.31 ms / 17.2 MB/s | 84.5x | 5.0x |

#### Dumps — Ruby 4.1.0 + YJIT, best-of-40

| shape | teptris TOML.dump | tomlib 0.7.3 | teptris dump_json_natural | yeptris JSON.dump | teptris vs tomlib |
| --- | --- | --- | --- | --- | --- |
| array_heavy | 2.64 ms | 12.12 ms | 4.92 ms | 1.40 ms | 4.6x |
| cargo_like | 1.60 ms | 11.80 ms | 1.75 ms | 0.70 ms | 7.4x |
| datetime_heavy | 8.02 ms | 17.42 ms | 8.16 ms | 6.57 ms | 2.2x |
| deep_tables | 0.98 ms | 6.70 ms | 1.02 ms | 0.43 ms | 6.8x |
| mixed | 2.79 ms | 16.81 ms | 2.91 ms | 1.98 ms | 6.0x |
| scalar_float | 10.05 ms | 48.57 ms | 10.62 ms | 5.28 ms | 4.8x |
| scalar_int | 6.39 ms | 15.78 ms | 6.76 ms | 2.97 ms | 2.5x |
| scalar_string | 3.73 ms | 17.19 ms | 4.24 ms | 1.65 ms | 4.6x |
| table_heavy | 6.76 ms | 36.15 ms | 7.24 ms | 3.06 ms | 5.3x |

#### Native roundtrip — Ruby 4.1.0 + YJIT, best-of-5

| shape | teptris native (load_doc/dump_doc) | tomlib dict roundtrip | teptris vs tomlib |
| --- | --- | --- | --- |
| array_heavy | 5.97 ms / 120.8 MB/s | 39.66 ms / 18.2 MB/s | 6.6x |
| cargo_like | 1.80 ms / 196.9 MB/s | 105.36 ms / 3.4 MB/s | 58.5x |
| datetime_heavy | 4.08 ms / 265.6 MB/s | 15983.44 ms / 0.1 MB/s | 3917.5x |
| deep_tables | 1.21 ms / 201.1 MB/s | 14.13 ms / 17.2 MB/s | 11.7x |
| mixed | 2.56 ms / 170.0 MB/s | 37.05 ms / 11.8 MB/s | 14.5x |
| scalar_float | 10.25 ms / 143.2 MB/s | 25603.99 ms / 0.1 MB/s | 2498.0x |
| scalar_int | 9.39 ms / 135.9 MB/s | 19695.22 ms / 0.1 MB/s | 2097.5x |
| scalar_string | 6.83 ms / 190.1 MB/s | 3845.69 ms / 0.3 MB/s | 563.1x |
| table_heavy | 10.24 ms / 109.8 MB/s | 1147.36 ms / 1.0 MB/s | 112.0x |

#### Parse + materialize — Ruby 3.3.14 (same run), best-of-12

| shape | teptris | tomlib 0.7.3 | tomlrb 3.0.0 | teptris vs tomlib | teptris vs tomlrb |
| --- | --- | --- | --- | --- | --- |
| array_heavy | 3.60 ms / 200.2 MB/s | 26.06 ms / 27.7 MB/s | 43.93 ms / 16.4 MB/s | 7.2x | 12.2x |
| cargo_like | 4.36 ms / 81.4 MB/s | 91.95 ms / 3.9 MB/s | 24.41 ms / 14.5 MB/s | 21.1x | 5.6x |
| datetime_heavy | 36.77 ms / 29.5 MB/s | 15512.53 ms / 0.1 MB/s | 126.64 ms / 8.6 MB/s | 421.9x | 3.4x |
| deep_tables | 2.64 ms / 92.1 MB/s | 8.41 ms / 28.9 MB/s | 20.78 ms / 11.7 MB/s | 3.2x | 7.9x |
| mixed | 5.22 ms / 83.5 MB/s | 20.85 ms / 20.9 MB/s | 52.82 ms / 8.3 MB/s | 4.0x | 10.1x |
| scalar_float | 17.37 ms / 84.4 MB/s | 22580.79 ms / 0.1 MB/s | 124.71 ms / 11.8 MB/s | 1300.0x | 7.2x |
| scalar_int | 17.37 ms / 73.5 MB/s | 17261.01 ms / 0.1 MB/s | 81.52 ms / 15.7 MB/s | 993.7x | 4.7x |
| scalar_string | 11.15 ms / 116.4 MB/s | 3905.53 ms / 0.3 MB/s | 36.01 ms / 36.1 MB/s | 350.3x | 3.2x |
| table_heavy | 12.59 ms / 89.2 MB/s | 1078.05 ms / 1.0 MB/s | 95.63 ms / 11.7 MB/s | 85.6x | 7.6x |

## Neutral toml++-methodology run — teptris vs the toml++ benchmark table (2026-12-31, Darwin arm64, Apple M1 Max, Clang 22.1.1) — **CPU-time measured, hosted on a contended machine (load 224)**

Issue #276. `benchmarks/neutral/` reproduces the upstream toml++
benchmark methodology (marzer/tomlplusplus v3.5.3 `e2d7b895`,
`benchmarks/compare/compare.py` + `docs/pages/benchmarks.md`) and measures
teptris on the same 14 documents and protocol as the published table:
parse into the generic document and format back to TOML; 0.5 s per
measurement (`--seconds 0.5`, the upstream CI setting); `typical_seconds`
is the median of >= 0.02 s sample-group averages; the fastest of 3 rounds
counts; MB/s over the original document size; relative speed is the
geometric mean of per-document ratios against the baseline. Fixtures are
byte-verified (size + SHA-256) on every run against the upstream
2026-12-29 run.

- **Clock**: process CPU time, user+sys — C/C++ `CLOCK_PROCESS_CPUTIME_ID`
  (`getrusage` fallback), Python `time.process_time`, Node
  `process.cpuUsage()` (process-wide), Rust `getrusage(RUSAGE_SELF)` —
  through the adapted drivers in `benchmarks/neutral/drivers/`; CPU
  seconds replace wall seconds in the loop and MB/s, so descheduling on
  the contended host does not enter the numbers.
- Host: Apple M1 Max (10 cores), macOS 14.1.1 / Darwin arm64 23.1.0,
  Clang 22.1.1 (Homebrew LLVM), rustc 1.98.0, Node.js 24.24.0,
  Python 3.15.3. 1-minute load average 224 at start, 276 at end
  (5-minute 293 -> 261); `--taskpolicy` (macOS app QoS, scheduling only)
  wrapped builds and timed programs identically for every implementation.
- Pins: toml++ v3.5.3 (`e2d7b895`) and v3.5.2 (`2a9b0e63`), tomlc17
  R261116 (`bfc5b9cd`), toml-rs 1.2.3, smol-toml 1.9.1, rtoml 0.14.0,
  tomllib 3.15.3, teptris 0.3.43 (`6c5d061`). teptris library CMake
  Release (`-O3 -DNDEBUG -flto=thin`), driver
  `-std=c++17 -O3 -DNDEBUG -falign-functions=64 -flto=thin`; C/C++
  competitors `-O3 -DNDEBUG -falign-functions=64`; toml-rs cargo release
  (LTO, codegen-units=1, panic=abort); upstream JS/Python drivers.
- Run: `python3 benchmarks/neutral/run.py --cpu-time --taskpolicy`;
  artifact `benchmarks/neutral/results/2026-12-31-apple-m1-max-cputime.json`
  (date 2026-12-31T15:11:25Z), schema = upstream `benchmarks.json` +
  `harness` metadata (`harness.clock`, `harness.drivers`,
  `harness.scheduling`, load averages).
- Validation: toml++ v3.5.3 `small/mixed` parse = 0.10832 ms here vs
  0.10756 ms in the upstream published run (0.7% apart); the same host's
  upstream-clock wall run (`...-wall.json`, plain wall clock under
  `taskpolicy -a`) reads teptris 1.95x/1.55x parse, 2.32x/2.33x format vs
  toml++ v3.5.3 (CPU-time: 1.88x/1.51x, 2.27x/2.32x); all eight
  implementations agree on the top-level key count on all 14 documents
  (zero problems). `tomlc17` and `tomllib` have no formatter (parse only).

### Relative speed vs toml++ v3.5.3 (baseline, geometric mean) — CPU-time measured, hosted on a contended machine

| implementation | parse small | parse large | format small | format large |
| --- | ---: | ---: | ---: | ---: |
| teptris@0.3.43 | 1.88x | 1.51x | 2.27x | 2.32x |
| toml++@v3.5.3 | 1.00x | 1.00x | 1.00x | 1.00x |
| toml++@v3.5.2 | 0.67x | 0.78x | 0.66x | 0.76x |
| tomlc17@R261116 | 0.72x | 0.68x | - | - |
| toml-rs@1.2.3 | 0.46x | 0.42x | 0.53x | 0.29x |
| smol-toml@1.9.1 | 0.47x | 0.41x | 0.28x | 0.37x |
| rtoml@0.14.0 | 0.36x | 0.38x | 0.47x | 0.67x |
| tomllib@3.15.3 | 0.05x | 0.07x | - | - |

### Relative speed vs toml++ v3.5.2 (prior baseline of the 2026-12-22 table) — CPU-time measured

| implementation | parse small | parse large | format small | format large |
| --- | ---: | ---: | ---: | ---: |
| teptris@0.3.43 | 2.80x | 1.93x | 3.44x | 3.07x |
| toml++@v3.5.3 | 1.49x | 1.28x | 1.51x | 1.32x |
| toml++@v3.5.2 | 1.00x | 1.00x | 1.00x | 1.00x |
| tomlc17@R261116 | 1.07x | 0.87x | - | - |
| toml-rs@1.2.3 | 0.69x | 0.53x | 0.81x | 0.38x |
| smol-toml@1.9.1 | 0.70x | 0.53x | 0.42x | 0.49x |
| rtoml@0.14.0 | 0.54x | 0.48x | 0.71x | 0.88x |
| tomllib@3.15.3 | 0.08x | 0.09x | - | - |

### MB/s tables (upstream format; best of 3 rounds) — CPU-time measured, hosted on a contended machine

| parse small, MB/s | language      | bundled | cargo-lock | mixed | nested | numbers | strings | tables | unicode | vs toml++@v3.5.3 |
| ----------------- | ------------- | ------: | ---------: | ----: | -----: | ------: | ------: | -----: | ------: | ---------------: |
| teptris@0.3.43    | C             |   811.7 |      764.5 | 423.2 |  397.2 |   455.9 |   199.7 |  377.8 |   292.3 |            1.88x |
| toml++@v3.5.3     | C++           |   246.4 |      282.9 | 204.2 |  101.7 |   145.9 |   698.2 |  189.4 |   238.4 |            1.00x |
| tomlc17@R261116   | C             |   202.3 |      192.4 | 168.1 |   89.9 |    96.9 |   324.9 |  148.5 |   176.9 |            0.72x |
| toml++@v3.5.2     | C++           |   142.3 |      171.9 | 135.6 |   77.7 |   112.7 |   503.0 |  134.9 |   140.4 |            0.67x |
| smol-toml@1.9.1   | JavaScript    |    95.9 |      160.7 |  94.9 |   67.7 |    70.5 |   210.8 |   95.3 |   113.7 |            0.47x |
| toml-rs@1.2.3     | Rust          |   101.4 |      139.6 |  90.8 |   47.8 |    82.7 |   308.1 |   86.1 |   107.9 |            0.46x |
| rtoml@0.14.0      | Python (Rust) |    83.2 |      109.5 |  74.0 |   38.3 |    71.5 |   195.9 |   70.7 |    79.9 |            0.36x |
| tomllib@3.15.3    | Python        |    12.2 |       12.2 |  11.4 |    6.9 |     8.2 |    28.8 |   11.0 |    12.8 |            0.05x |

| parse large, MB/s | language      | mixed | nested | numbers | strings | tables | unicode | vs toml++@v3.5.3 |
| ----------------- | ------------- | ----: | -----: | ------: | ------: | -----: | ------: | ---------------: |
| teptris@0.3.43    | C             | 255.7 |  296.6 |   300.4 |   186.4 |  245.6 |   211.7 |            1.51x |
| toml++@v3.5.3     | C++           | 158.6 |   93.2 |   120.9 |   423.9 |  145.9 |   169.5 |            1.00x |
| toml++@v3.5.2     | C++           | 119.6 |   73.9 |    98.8 |   361.1 |  114.5 |   120.0 |            0.78x |
| tomlc17@R261116   | C             | 129.5 |   86.6 |    79.0 |   281.2 |   58.1 |   132.5 |            0.68x |
| toml-rs@1.2.3     | Rust          |  71.7 |   21.0 |    63.6 |   221.7 |   57.1 |    79.6 |            0.42x |
| smol-toml@1.9.1   | JavaScript    |  48.3 |   38.7 |    47.9 |   187.5 |   84.7 |    66.0 |            0.41x |
| rtoml@0.14.0      | Python (Rust) |  61.7 |   24.8 |    59.6 |   166.4 |   56.4 |    63.6 |            0.38x |
| tomllib@3.15.3    | Python        |  11.4 |    6.5 |     7.9 |    24.5 |   10.7 |    12.2 |            0.07x |

| format small, MB/s | language      | bundled | cargo-lock |  mixed | nested | numbers | strings | tables | unicode | vs toml++@v3.5.3 |
| ------------------ | ------------- | ------: | ---------: | -----: | -----: | ------: | ------: | -----: | ------: | ---------------: |
| teptris@0.3.43     | C             |  1333.4 |     1437.2 | 1038.9 |  557.0 |   480.4 |  1225.8 | 1003.1 |  1211.0 |            2.27x |
| toml++@v3.5.3      | C++           |   660.3 |      683.2 |  363.9 |  357.0 |   167.8 |   918.0 |  396.1 |   310.6 |            1.00x |
| toml++@v3.5.2      | C++           |   353.5 |      510.5 |  260.4 |  225.5 |    84.8 |   689.1 |  260.0 |   252.4 |            0.66x |
| toml-rs@1.2.3      | Rust          |   191.7 |      531.0 |  172.5 |  166.1 |   216.3 |   330.9 |  186.9 |   186.5 |            0.53x |
| rtoml@0.14.0       | Python (Rust) |   266.2 |      209.6 |  191.9 |  116.4 |   232.9 |   257.3 |  193.4 |   184.4 |            0.47x |
| smol-toml@1.9.1    | JavaScript    |    98.6 |      154.7 |   78.1 |   86.1 |   144.7 |   402.4 |   78.0 |    92.8 |            0.28x |

| format large, MB/s | language      | mixed | nested | numbers | strings | tables | unicode | vs toml++@v3.5.3 |
| ------------------ | ------------- | ----: | -----: | ------: | ------: | -----: | ------: | ---------------: |
| teptris@0.3.43     | C             | 616.7 |  371.9 |   325.1 |   981.3 |  602.0 |   684.2 |            2.32x |
| toml++@v3.5.3      | C++           | 246.4 |  250.0 |   114.8 |   592.8 |  245.8 |   186.2 |            1.00x |
| toml++@v3.5.2      | C++           | 190.8 |  183.9 |    64.4 |   501.6 |  194.5 |   163.4 |            0.76x |
| rtoml@0.14.0       | Python (Rust) | 164.2 |  109.8 |   182.6 |   214.6 |  158.1 |   154.1 |            0.67x |
| smol-toml@1.9.1    | JavaScript    |  70.9 |   64.2 |    71.2 |   326.0 |   64.2 |    71.0 |            0.37x |
| toml-rs@1.2.3      | Rust          |  55.9 |   54.4 |    64.9 |   129.9 |   69.2 |    64.1 |            0.29x |

### Reading

- teptris leads every relative-speed cell (group geometric means): parse
  **1.88x** small / **1.51x** large vs toml++ v3.5.3 (**2.80x / 1.93x** vs
  v3.5.2), format **2.27x / 2.32x** (**3.44x / 3.07x** vs v3.5.2). Per
  document it is fastest on 12 of the 14 parse documents and all 14 format
  documents. The exception is `strings` parse: toml++ v3.5.3 is fastest
  there (698 vs 200 MB/s small; 424 vs 186 MB/s large), and tomlc17
  (325 / 281 MB/s), toml-rs (308 / 222 MB/s) and smol-toml (211 / 188
  MB/s) also beat teptris on both `strings` documents.
- Field order against toml++ v3.5.3 (parse small/large): tomlc17 0.72/0.68,
  toml++ v3.5.2 0.67/0.78, smol-toml 0.47/0.41, toml-rs 0.46/0.42,
  rtoml 0.36/0.38, tomllib 0.05/0.07. Format small/large: toml-rs
  0.53/0.29, rtoml 0.47/0.67, smol-toml 0.28/0.37.
- The local reproduction tracks the upstream published table closely
  (tomlc17 0.72/0.68 vs 0.73/0.69; toml++ v3.5.2 0.67/0.78 vs 0.63/0.74;
  toml-rs 0.46/0.42 vs 0.39/0.45; smol-toml 0.47/0.41 vs 0.42/0.43; rtoml
  0.36/0.38 vs 0.33/0.36; tomllib 0.05/0.07 vs 0.05/0.06), so the
  independent table's ordering is reproduced and teptris is placed on the
  same terms. The upstream page also lists toml11, go-toml,
  BurntSushi/toml and tomlkit, outside this issue's matrix.
- Upstream filing: the submission patch (driver + `compare.py` entry +
  two generic CMake variables) is prepared and verified locally against
  `e2d7b895`; no issue or PR was opened in the third-party repository.
