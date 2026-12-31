# Neutral benchmark harness — the toml++ methodology (issue #276)

This directory reproduces the methodology of the independent toml++
benchmark page (<https://marzer.github.io/tomlplusplus/benchmarks.html>) so
teptris can be measured on the same terms as the libraries already on that
table: toml++ v3.5.3 / v3.5.2, tomlc17, toml-rs, smol-toml, rtoml and
tomllib.

The upstream sources are pinned to **marzer/tomlplusplus v3.5.3**
(`e2d7b8950b9dc68600c9b4ff6ed0496ffd4d6abc`, the run published 2026-12-29):
`benchmarks/compare/compare.py` (protocol and statistics),
`benchmarks/compare/cpp/write_documents.cpp` + `benchmarks/documents.hpp`
(fixtures), and each language's upstream driver (`cpp/tomlplusplus.cpp`,
`cpp/tomlc17.cpp`, `rust/main.rs`, `javascript/main.mjs`, `python/main.py`).
The default timing clock is upstream's wall clock. `--cpu-time` selects
process CPU time instead, through the adapted drivers in `drivers/`
(upstream v3.5.3 drivers plus a clock switch keyed on
`NEUTRAL_BENCH_CPU_TIME=1`); the CLI, loop, rounds and statistics are
unchanged.

## Method (identical to upstream)

- **Documents (14)**: `bundled` (toml++'s example document), `cargo-lock`
  (Cargo 0.92.0 lock file), and generated `small` (~20 KB) / `large`
  (~1 MB) sets in six shapes (`mixed`, `nested`, `numbers`, `strings`,
  `tables`, `unicode`) from the upstream `write_documents` generator.
  Every fixture is verified byte-for-byte (size + SHA-256) against the
  upstream published run before any measurement.
- **Operations**: `parse` (text → the library's generic document) and
  `format` (that document back to TOML text).
- **Protocol**: each measurement runs the implementation program for
  `--seconds 0.5` (the upstream CI setting), samples are grouped into
  ≥ 0.02 s blocks and their averages' median is the measurement
  (`typical_seconds`); each (operation, document) is measured 3 times
  (`--rounds 3`) and the fastest counts.
- **Statistics**: MB/s = original document bytes / 1e6 / seconds.
  Relative speed = geometric mean over the documents in a group of
  `baseline_seconds / impl_seconds`; baseline = first implementation
  (toml++ v3.5.3).
- **Cross-check**: every implementation must report the same number of
  top-level keys on every document (the upstream `problems` check; a
  disagreement fails the run).
- **Driver contract**: every program takes
  `parse|format <document> <seconds>` and prints the top-level key count
  followed by one sample per line, so the measurement loop is identical
  for all implementations. `teptris_bench.cpp` implements this contract
  for teptris (`teptris_parse`, `teptris_document_emit`,
  `teptris_node_table_length(teptris_document_root(doc))`).
- **Timing clock**: wall time (`steady_clock` / `perf_counter` /
  `performance.now` / `Instant`) by default, exactly as upstream. With
  `--cpu-time` each sample is process CPU time (user+sys) — C/C++
  `CLOCK_PROCESS_CPUTIME_ID` (`getrusage` fallback), Python
  `time.process_time`, Node `process.cpuUsage()` (process-wide, so V8
  worker/GC threads count), Rust `getrusage(RUSAGE_SELF)` — and CPU
  seconds replace wall seconds in the loop (`--seconds 0.5` = 0.5 CPU
  seconds per measurement) and in MB/s. Descheduling on a contended host
  does not enter the measurement. The adapted drivers in `drivers/` are
  upstream's with this clock switch added.

## Pins

| implementation | version | source / pin | build |
| --- | --- | --- | --- |
| toml++ | v3.5.3 | marzer/tomlplusplus `e2d7b895` | Clang Release `-O3 -DNDEBUG -falign-functions=64`, upstream `tomlplusplus.cpp` (or `drivers/tomlplusplus.cpp`) |
| toml++ | v3.5.2 | marzer/tomlplusplus `2a9b0e63` | same (prior baseline of the 2026-12-22 table) |
| teptris | 0.3.43 | leptris/teptris `6c5d061` (tag v0.3.43) | CMake Release (`-O3 -DNDEBUG -flto=thin`); driver `-std=c++17 -O3 -DNDEBUG -falign-functions=64 -flto=thin` (`teptris_bench.cpp`) |
| tomlc17 | R261116 | cktan/tomlc17 `bfc5b9cd` | Clang C11, upstream `tomlc17.cpp` (or `drivers/tomlc17.cpp`); no formatter (parse only) |
| toml-rs | 1.2.3 | crates.io `toml = "=1.2.3"` | cargo release, `codegen-units = 1`, `lto = true`, `panic = "abort"`, upstream `rust/main.rs` (or `drivers/main.rs`) |
| smol-toml | 1.9.1 | npm `smol-toml@1.9.1` | Node.js, upstream `javascript/main.mjs` (or `drivers/main.mjs`) with `integersAsBigInt: "asNeeded"` |
| rtoml | 0.14.0 | PyPI `rtoml==0.14.0` | Python 3.15.3, upstream `python/main.py` (or `drivers/main.py`) |
| tomllib | 3.15.3 | Python stdlib | Python 3.15.3, upstream `python/main.py` (or `drivers/main.py`); no formatter (parse only) |

## Recorded run

**CPU-time measured, hosted on a contended machine (load 224, 2026-12-31,
Apple M1 Max, Clang 22.1.1).** Artifact `date` 2026-12-31T15:11:25Z (local
evening of 2026-12-31), host **Apple M1 Max** (10 cores, macOS 14.1.1 /
Darwin arm64), compiled with **Clang 22.1.1** (Homebrew LLVM), rustc
1.98.0, Node.js 24.24.0, Python 3.15.3. teptris: engine **0.3.43**
(`6c5d061`, tag v0.3.43; this harness adds no engine changes). The
artifact's `commit` is the harness branch commit `cdb7a32` on top of that
tag. Command:

```sh
python3 benchmarks/neutral/run.py --cpu-time --taskpolicy
```

Each driver read process CPU time (user+sys) per sample, so descheduling
does not enter the numbers. The host was shared with other workloads
throughout the run (1-minute load average 224 at start, 276 at end;
5-minute 293 -> 261); `--taskpolicy` (macOS app QoS, scheduling class
only) wrapped build and measured commands identically for every
implementation so the run finished in reasonable wall time (the 84
operation/document measurement points took about 6 minutes of wall time) —
with `--cpu-time` it cannot change the counted time. Wall-clock and load
averages are recorded in the artifact (`harness.clock`,
`harness.drivers`, `harness.scheduling`, `harness.load_average_*`).

Sanity checks: (a) toml++ v3.5.3 on `small/mixed` parses in 0.10832 ms
here against 0.10756 ms in the upstream published run (0.7% apart); (b)
the same host's upstream-clock wall run
(`results/2026-12-31-apple-m1-max-wall.json`, plain wall clock under
`taskpolicy -a`) reads 1.95x/1.55x parse and 2.32x/2.33x format for
teptris vs toml++ v3.5.3 — the CPU-time run reads 1.88x/1.51x and
2.27x/2.32x; (c) all eight implementations report the same top-level key
count on all 14 documents (`problems: []`, `harness.top_level_keys`).

## Reproduce

Prerequisites: `git`, `cmake` ≥ 3.20, `clang`/`clang++`, `cargo`/`rustc`,
`node`/`npm`, and a Python ≥ 3.11 (for `tomllib`; `pip` installs `rtoml`).
From the repository root:

```sh
python3 benchmarks/neutral/run.py
```

The first run clones the pinned competitor sources into `build-neutral/`
(gitignored), builds everything, generates and verifies the fixtures, then
measures. Builds are cached under `build-neutral/stamps/` (a step is
skipped when its command and input fingerprints are unchanged, so
`--build-only` followed by a measurement run reuses the binaries). Options:

```sh
# quick subset (first implementation is the baseline)
python3 benchmarks/neutral/run.py --only teptris --only toml++@v3.5.3
# build only, no measurement
python3 benchmarks/neutral/run.py --build-only
# process CPU time (user+sys) instead of wall clock (recorded run)
python3 benchmarks/neutral/run.py --cpu-time
# macOS: taskpolicy -a for build and measured commands (scheduling only)
python3 benchmarks/neutral/run.py --taskpolicy
# choose the interpreter used for tomllib/rtoml
python3 benchmarks/neutral/run.py --python /path/to/python3.15
```

The artifact is `benchmarks/neutral/results/<date>-<cpu>.json` for the
wall clock (`-cputime` appended with `--cpu-time`; override with
`--json PATH`). It uses the upstream `benchmarks.json` schema (`date`,
`commit`, `cpu`, `documents`, `implementations`, `problems`) plus a
`harness` object with the pins, clock, drivers, compile flags, fixture
hashes, per-document top-level key counts, and load averages.

## Determinism

- **Fixtures are deterministic.** The 14 documents are generated from the
  pinned upstream sources; every run verifies each file's byte size and
  SHA-256 (mismatch = hard error). The manifest is the `fixtures` object of
  the recorded artifact and the list below:

| fixture | bytes | sha256 |
| --- | ---: | --- |
| small/bundled | 26529 | `6c4b3085bf74586c21c3b5e4b2e7e2544952dca6a204e6781a98c77784221eef` |
| small/cargo-lock | 129501 | `888bb3ef2974684c4831bc67097243d6c363540fe81dc93a54d5a071d6839937` |
| small/mixed | 22115 | `7356e08fbd563f30211260c24e84dfad30bc8ac5425d2356bd65e93384c62b0b` |
| small/nested | 21447 | `9765d6f906d38537e2b610af893fe36519c73af6a19deab9adf664d248f1c6c3` |
| small/numbers | 20053 | `4ff12ca4d5f467f1e7b78f84056002edcb7aece5010ac6bffe11cfa874b9f675` |
| small/strings | 20192 | `11f953826d76476734d3779ab746d5e125b5bb585017491e7c9d9ccc57c2c629` |
| small/tables | 20094 | `5c374ba91d5b20b838e96073d10ebfa080a99e450258a0afe7a5168fe4dec8cc` |
| small/unicode | 20172 | `9300e22298179666c9021562b704d3e18f49c629286c255b6c2bff80443ff1f5` |
| large/mixed | 1000958 | `c109f5832582343739830380d16e1a3383179ea6b36bb6c5f1beeea7917fbee7` |
| large/nested | 1000406 | `1a09fd0b8ddcc9b744810d9e7ea3dddefba2743a0f861b298de73fa1aa346273` |
| large/numbers | 1003205 | `ab0589ebd632fd1f380d38b5ef9ebc34361710f8187cad05a88303d72343e821` |
| large/strings | 1000525 | `981c1690bd35259af19d7903e872558db507ef7a01d4cf75cb2d759ca5e95ab3` |
| large/tables | 1000186 | `a89cfdb7064f5d4554dd6beaaa0fcfc1bbfba1958301727930a5727b563f9a56` |
| large/unicode | 1000228 | `0edc60df86a92dfb213310ae462f6f268deef2f44fa019edf652fc5db70ee9a0` |

- **Timings vary.** Absolute MB/s depends on host and background load;
  the protocol's median-of-groups and best-of-3 rounds reduce short
  spikes, and relative speed (geometric mean vs the baseline) is the
  comparable statistic. Compare numbers inside one recorded run. With
  `--cpu-time`, CPU seconds are measured instead of wall seconds, which
  removes scheduler contention but still varies with other host effects
  (cache, memory bandwidth, CPU frequency).

## Results

> **CPU-time measured, hosted on a contended machine (load 224, 2026-12-31,
> Apple M1 Max, Clang 22.1.1).** Process CPU time (user+sys) per sample;
> `python3 benchmarks/neutral/run.py --cpu-time --taskpolicy`. The
> upstream-clock wall run on the same host is
> `results/2026-12-31-apple-m1-max-wall.json` (teptris 1.95x/1.55x parse,
> 2.32x/2.33x format vs toml++ v3.5.3).

### Relative speed vs toml++ v3.5.3 (baseline, geometric mean)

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

### Relative speed vs toml++ v3.5.2 (prior baseline of the 2026-12-22 table, geometric mean)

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

### Upstream-format tables (MB/s; best of 3 rounds)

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

The upstream-format tables are the printed output of the recorded run; the
artifact holds every per-document time in `implementations[].parse.seconds`
and `implementations[].format.seconds`, and the relative means in
`implementations[].parse.relative` / `format.relative` plus
`harness.relative_to_prior_baseline`.

teptris leads every geometric-mean cell. Per document it is fastest on 12
of the 14 parse documents and on all 14 format documents. The exception is
the `strings` parse shape: toml++ v3.5.3 is fastest there (698 vs 200 MB/s
small; 424 vs 186 MB/s large), and tomlc17 (325 / 281 MB/s), toml-rs
(308 / 222 MB/s) and smol-toml (211 / 188 MB/s) also beat teptris on both
`strings` documents.

## Notes and limits

- The upstream page also lists toml11, go-toml, BurntSushi/toml and
  tomlkit. This harness covers the issue #276 matrix only; adding another
  upstream implementation means extending `run.py`'s pins and builder.
- C and C++ implementations are built with the same Clang and the upstream
  flags (`-O3 -DNDEBUG -falign-functions=64`). Rust uses the toml-rs
  benchmark profile (LTO). JavaScript and Python use the upstream drivers
  and options; Python's UTF-8 decoding is untimed, as upstream.
- `tomlc17` and `tomllib` have no formatter: they appear in the parse
  tables only (as upstream).
- teptris is built at its default settings (TOML 1.1 superset grammar;
  `TEPTRIS_STRING_STYLE_LITERAL` emit default). The generated documents
  are TOML 1.0-valid, so no option changes behaviour.
- The local host is a Mac (Apple M1 Max), not the Linux CI runner behind
  the upstream page; absolute MB/s differ across hosts, relative speeds
  are the comparison intended to travel. On this host the reproduction
  lands close to the upstream published table: toml++ v3.5.3 `small/mixed`
  parse is 0.10832 ms here vs 0.10756 ms published (0.7% apart), and the
  relative orderings track (tomlc17 0.72/0.68 small/large vs 0.73/0.69
  upstream; toml++ v3.5.2 0.67/0.78 vs 0.63/0.74; toml-rs 0.46/0.42 vs
  0.39/0.45; smol-toml 0.47/0.41 vs 0.42/0.43; rtoml 0.36/0.38 vs
  0.33/0.36; tomllib 0.05/0.07 vs 0.05/0.06).
- CPU-time notes: each sample pays two clock reads (~0.7 us total,
  identical for all implementations; group averages amortise it). Node's
  `process.cpuUsage()` is process-wide, so V8 worker/GC threads are
  included; the C/C++ and Rust clocks are process-wide as well.
- `--taskpolicy` is macOS-only and optional: it wraps build and measured
  commands with `taskpolicy -a` (app QoS; scheduling class only, uniformly
  for every implementation). With `--cpu-time` it only shortens the run's
  wall time; with the default wall clock it keeps timed processes from
  being preempted on a busy host (`taskpolicy -a` does not propagate
  through Python subprocesses, so commands are wrapped individually).
- Upstream submission: `benchmarks/neutral/` carries the exact patch for
  marzer/tomlplusplus (`benchmarks/compare/cpp/teptris.cpp` +
  `compare.py` entry + two generic CMake variables) and the verification
  was run locally against `e2d7b895`. Filing with the upstream project is
  the owner's decision; this repository does not contact third-party
  repositories.

## Files

- `run.py` — orchestrator: fixtures, builds, measurement protocol, JSON.
- `teptris_bench.cpp` — teptris driver (upstream harness CLI contract,
  wall or CPU clock).
- `drivers/` — upstream v3.5.3 drivers with the `NEUTRAL_BENCH_CPU_TIME`
  clock switch (`harness.hpp`, `tomlplusplus.cpp`, `tomlc17.cpp`,
  `main.py`, `main.mjs`, `main.rs`).
- `results/` — recorded artifacts: `2026-12-31-apple-m1-max-cputime.json`
  (recorded run, CPU time) and `2026-12-31-apple-m1-max-wall.json`
  (upstream wall clock, same host).
- `README.md` — this file.
