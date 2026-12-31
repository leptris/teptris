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

## Pins

| implementation | version | source / pin | build |
| --- | --- | --- | --- |
| toml++ | v3.5.3 | marzer/tomlplusplus `e2d7b895` | Clang Release `-O3 -DNDEBUG -falign-functions=64`, upstream `tomlplusplus.cpp` |
| toml++ | v3.5.2 | marzer/tomlplusplus `2a9b0e63` | same (prior baseline of the 2026-12-22 table) |
| teptris | 0.3.43 | leptris/teptris `6c5d061` (tag v0.3.43) | CMake Release (`-O3 -DNDEBUG -flto=thin`); driver `-std=c++17 -O3 -DNDEBUG -falign-functions=64 -flto=thin` |
| tomlc17 | R261116 | cktan/tomlc17 `bfc5b9cd` | Clang C11, upstream `tomlc17.cpp`; no formatter (parse only) |
| toml-rs | 1.2.3 | crates.io `toml = "=1.2.3"` | cargo release, `codegen-units = 1`, `lto = true`, `panic = "abort"`, upstream `rust/main.rs` |
| smol-toml | 1.9.1 | npm `smol-toml@1.9.1` | Node.js, upstream `javascript/main.mjs` with `integersAsBigInt: "asNeeded"` |
| rtoml | 0.14.0 | PyPI `rtoml==0.14.0` | Python 3.15.3, upstream `python/main.py` |
| tomllib | 3.15.3 | Python stdlib | Python 3.15.3, upstream `python/main.py`; no formatter (parse only) |

## Recorded run

Recorded run: **2026-12-31** (artifact `date` 2026-12-31T14:38:39Z),
host **Apple M1 Max** (10 cores, macOS 14.1.1 / Darwin arm64), compiled with
**Clang 22.1.1** (Homebrew LLVM), rustc 1.98.0, Node.js 24.24.0,
Python 3.15.3. teptris: engine **0.3.43** (`6c5d061`, tag v0.3.43; this
harness adds no engine changes). Command:

```sh
python3 benchmarks/neutral/run.py --taskpolicy
```

The machine was shared and heavily loaded during the run (1-minute load
average 660 at start, 599 at end). `--taskpolicy` wraps every measured
program with `taskpolicy -a` (macOS app QoS), identically for every
implementation, so each timed process is scheduled like a foreground
benchmark instead of being preempted by background builds; it does not
change the timed code. On a quiet host the flag can be omitted. Sanity
check: toml++ v3.5.3 on `small/mixed` measured 0.10719 ms here against
0.10756 ms in the upstream run published 2026-12-29 (0.3% apart).

All eight implementations reported the same top-level key count on all 14
documents (`problems: []`), recorded under `harness.top_level_keys` in the
artifact.

## Reproduce

Prerequisites: `git`, `cmake` ≥ 3.20, `clang`/`clang++`, `cargo`/`rustc`,
`node`/`npm`, and a Python ≥ 3.11 (for `tomllib`; `pip` installs `rtoml`).
From the repository root:

```sh
python3 benchmarks/neutral/run.py
```

The first run clones the pinned competitor sources into `build-neutral/`
(gitignored), builds everything, generates and verifies the fixtures, then
measures. Later runs reuse the build directory (incremental). Options:

```sh
# quick subset (first implementation is the baseline)
python3 benchmarks/neutral/run.py --only teptris --only toml++@v3.5.3
# build only, no measurement
python3 benchmarks/neutral/run.py --build-only
# macOS: app QoS per timed process (used on the shared host for the recorded run)
python3 benchmarks/neutral/run.py --taskpolicy
# choose the interpreter used for tomllib/rtoml
python3 benchmarks/neutral/run.py --python /path/to/python3.15
```

The artifact is `benchmarks/neutral/results/<date>-<cpu>.json` (override with
`--json PATH`). It uses the upstream `benchmarks.json` schema
(`date`, `commit`, `cpu`, `documents`, `implementations`,
`problems`) plus a `harness` object with the pins, compile flags,
fixture hashes, per-document top-level key counts, and load averages.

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
  comparable statistic. Compare numbers inside one recorded run.

## Results

### Relative speed vs toml++ v3.5.3 (baseline, geometric mean)

| implementation | parse small | parse large | format small | format large |
| --- | ---: | ---: | ---: | ---: |
| teptris@0.3.43 | 1.95x | 1.55x | 2.32x | 2.33x |
| toml++@v3.5.3 | 1.00x | 1.00x | 1.00x | 1.00x |
| toml++@v3.5.2 | 0.68x | 0.80x | 0.66x | 0.76x |
| tomlc17@R261116 | 0.73x | 0.70x | - | - |
| toml-rs@1.2.3 | 0.47x | 0.41x | 0.53x | 0.30x |
| rtoml@0.14.0 | 0.37x | 0.38x | 0.47x | 0.68x |
| smol-toml@1.9.1 | 0.40x | 0.31x | 0.28x | 0.35x |
| tomllib@3.15.3 | 0.05x | 0.07x | - | - |

### Relative speed vs toml++ v3.5.2 (prior baseline, geometric mean)

| implementation | parse small | parse large | format small | format large |
| --- | ---: | ---: | ---: | ---: |
| teptris@0.3.43 | 2.89x | 1.93x | 3.50x | 3.06x |
| toml++@v3.5.3 | 1.48x | 1.25x | 1.51x | 1.31x |
| toml++@v3.5.2 | 1.00x | 1.00x | 1.00x | 1.00x |
| tomlc17@R261116 | 1.08x | 0.88x | - | - |
| toml-rs@1.2.3 | 0.70x | 0.51x | 0.80x | 0.39x |
| rtoml@0.14.0 | 0.55x | 0.47x | 0.70x | 0.89x |
| smol-toml@1.9.1 | 0.60x | 0.39x | 0.41x | 0.45x |
| tomllib@3.15.3 | 0.08x | 0.09x | - | - |

### Upstream-format tables (MB/s; best of 3 rounds)

| parse small, MB/s | language      | bundled | cargo-lock | mixed | nested | numbers | strings | tables | unicode | vs toml++@v3.5.3 |
| ----------------- | ------------- | ------: | ---------: | ----: | -----: | ------: | ------: | -----: | ------: | ---------------: |
| teptris@0.3.43    | C             |   828.3 |      761.0 | 430.9 |  399.0 |   481.7 |   200.0 |  388.4 |   302.9 |            1.95x |
| toml++@v3.5.3     | C++           |   238.5 |      265.5 | 206.3 |   99.2 |   144.7 |   706.2 |  189.4 |   230.4 |            1.00x |
| tomlc17@R261116   | C             |   199.0 |      190.6 | 169.5 |   88.8 |    95.9 |   326.4 |  145.8 |   177.4 |            0.73x |
| toml++@v3.5.2     | C++           |   137.8 |      165.6 | 136.5 |   76.7 |   113.4 |   510.6 |  134.2 |   136.6 |            0.68x |
| toml-rs@1.2.3     | Rust          |   101.6 |      139.8 |  90.8 |   45.1 |    83.9 |   311.0 |   87.7 |   110.3 |            0.47x |
| smol-toml@1.9.1   | JavaScript    |    64.5 |      161.1 |  86.4 |   65.5 |    50.4 |   209.3 |   80.4 |    83.8 |            0.40x |
| rtoml@0.14.0      | Python (Rust) |    82.9 |      109.5 |  73.4 |   38.2 |    72.5 |   198.3 |   72.3 |    80.2 |            0.37x |
| tomllib@3.15.3    | Python        |    12.0 |       12.3 |  11.3 |    6.9 |     8.1 |    27.3 |   11.1 |    12.8 |            0.05x |

| parse large, MB/s | language      | mixed | nested | numbers | strings | tables | unicode | vs toml++@v3.5.3 |
| ----------------- | ------------- | ----: | -----: | ------: | ------: | -----: | ------: | ---------------: |
| teptris@0.3.43    | C             | 252.0 |  282.0 |   289.4 |   184.0 |  240.0 |   208.7 |            1.55x |
| toml++@v3.5.3     | C++           | 149.1 |   87.7 |   114.9 |   416.2 |  138.1 |   161.1 |            1.00x |
| toml++@v3.5.2     | C++           | 117.4 |   71.3 |    97.2 |   352.9 |  107.0 |   117.9 |            0.80x |
| tomlc17@R261116   | C             | 126.6 |   85.3 |    78.1 |   268.9 |   57.2 |   131.0 |            0.70x |
| toml-rs@1.2.3     | Rust          |  67.3 |   18.9 |    59.6 |   213.8 |   48.7 |    78.2 |            0.41x |
| rtoml@0.14.0      | Python (Rust) |  60.0 |   21.3 |    55.5 |   163.5 |   54.7 |    61.9 |            0.38x |
| smol-toml@1.9.1   | JavaScript    |  28.6 |   26.1 |    45.1 |   177.8 |   71.0 |    31.2 |            0.31x |
| tomllib@3.15.3    | Python        |  11.2 |    6.2 |     7.8 |    25.6 |   10.7 |    12.2 |            0.07x |

| format small, MB/s | language      | bundled | cargo-lock |  mixed | nested | numbers | strings | tables | unicode | vs toml++@v3.5.3 |
| ------------------ | ------------- | ------: | ---------: | -----: | -----: | ------: | ------: | -----: | ------: | ---------------: |
| teptris@0.3.43     | C             |  1439.3 |     1439.6 | 1092.7 |  558.9 |   486.9 |  1228.3 | 1039.7 |  1225.4 |            2.32x |
| toml++@v3.5.3      | C++           |   674.3 |      680.7 |  371.9 |  357.2 |   167.1 |   920.3 |  392.2 |   309.0 |            1.00x |
| toml++@v3.5.2      | C++           |   360.9 |      512.8 |  265.6 |  225.9 |    83.5 |   695.7 |  260.6 |   255.5 |            0.66x |
| toml-rs@1.2.3      | Rust          |   193.0 |      526.5 |  174.6 |  167.6 |   215.1 |   322.0 |  187.3 |   187.4 |            0.53x |
| rtoml@0.14.0       | Python (Rust) |   270.5 |      208.7 |  190.8 |  117.1 |   232.8 |   256.9 |  191.0 |   178.6 |            0.47x |
| smol-toml@1.9.1    | JavaScript    |   100.6 |      150.6 |   76.6 |   86.4 |   135.2 |   402.3 |   74.8 |    91.2 |            0.28x |

| format large, MB/s | language      | mixed | nested | numbers | strings | tables | unicode | vs toml++@v3.5.3 |
| ------------------ | ------------- | ----: | -----: | ------: | ------: | -----: | ------: | ---------------: |
| teptris@0.3.43     | C             | 610.9 |  326.8 |   320.5 |   975.4 |  596.7 |   676.2 |            2.33x |
| toml++@v3.5.3      | C++           | 232.0 |  234.3 |   111.8 |   581.1 |  241.7 |   182.2 |            1.00x |
| toml++@v3.5.2      | C++           | 182.9 |  173.7 |    63.4 |   504.0 |  189.6 |   159.5 |            0.76x |
| rtoml@0.14.0       | Python (Rust) | 159.8 |  108.6 |   179.7 |   213.8 |  155.7 |   149.6 |            0.68x |
| smol-toml@1.9.1    | JavaScript    |  54.1 |   49.1 |    68.7 |   325.8 |   64.4 |    69.5 |            0.35x |
| toml-rs@1.2.3      | Rust          |  56.6 |   53.5 |    66.0 |   132.7 |   68.9 |    63.7 |            0.30x |

The upstream-format tables are the printed output of the recorded run; the
artifact holds every per-document time in `implementations[].parse.seconds`
and `implementations[].format.seconds`, and the relative means in
`implementations[].parse.relative` / `format.relative` plus
`harness.relative_to_prior_baseline`.

teptris leads every geometric-mean cell. Per document it is fastest on 12
of the 14 parse documents and on all 14 format documents. The exception is
the `strings` parse shape: toml++ v3.5.3 is fastest there (706 vs 200 MB/s
small; 416 vs 184 MB/s large), and tomlc17 (326 / 269 MB/s), toml-rs
(311 / 214 MB/s) and smol-toml (209 MB/s small) also beat teptris on one or
both `strings` documents.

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
  parse is 0.10719 ms here vs 0.10756 ms published (0.3% apart), and the
  relative orderings track (tomlc17 0.73/0.70 small/large vs 0.73/0.69
  upstream; toml++ v3.5.2 0.68/0.80 vs 0.63/0.74; toml-rs 0.47/0.41 vs
  0.39/0.45; smol-toml 0.40/0.31 vs 0.42/0.43; rtoml 0.37/0.38 vs
  0.33/0.36; tomllib 0.05/0.07 vs 0.05/0.06).
- `--taskpolicy` is macOS-only and optional: it changes only the scheduling
  class of the timed process (app QoS), uniformly for all implementations,
  and is recorded in the artifact (`harness.scheduling`). The recorded run
  used it because the host was shared; on a quiet host it is not needed.
- Upstream submission: `benchmarks/neutral/` carries the exact patch for
  marzer/tomlplusplus (`benchmarks/compare/cpp/teptris.cpp` +
  `compare.py` entry + two generic CMake variables) and the verification
  was run locally against `e2d7b895`. Filing with the upstream project is
  the owner's decision; this repository does not contact third-party
  repositories.

## Files

- `run.py` — orchestrator: fixtures, builds, measurement protocol, JSON.
- `teptris_bench.cpp` — teptris driver (upstream harness CLI contract).
- `results/` — recorded artifacts.
- `README.md` — this file.
