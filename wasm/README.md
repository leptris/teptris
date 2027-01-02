# Freestanding wasm32 build of teptris (teptris#288)

The engine compiles and RUNS under `wasm32-unknown-unknown` with no OS
libc: `wasm/shim/` is a self-contained freestanding libc shim and
`wasm/main.c` is a small C probe face over the public `teptris.h` API.

Build + run the node smoke (clang with a wasm32 target, wasm-ld from any
rustup toolchain or Homebrew llvm, node):

    ./wasm/build_probe.sh          # build wasm/teptris.wasm + run run.js
    ./wasm/build_probe.sh --build  # build only

Conformance (a materialized toml-test view, e.g.
`toml-test copy -toml=1.1 DIR`):

    node wasm/toml-test.js DIR [wasm/teptris.wasm]

Measured 2027-01-02 (engine 0.3.45 + wasm kit):

    view 1.1: 720 pass, 0 fail  (valid 218, invalid 502)
    view 1.0: 708 pass, 9 fail  (valid 208, invalid 509; the 9 are the
               TOML 1.1-legalized constructs the default grammar
               accepts — identical to the native CLI baseline in
               scripts/toml-test-run.sh)

## What the build compiles

- Engine TUs: the list parsed from `src/CMakeLists.txt`
  (`set(TEPTRIS_SOURCES …)`), the same list the CMake build and the
  teptris-rs vendored build compile.
- `-DRYU_ONLY_64_BIT_OPS`: wasm32 has no 128-bit multiply and a
  freestanding link ships no compiler-rt (`__multi3`/`__lshrti3`); ryu's
  portable 64-bit path is the same correctly-rounded algorithm without
  `uint128_t`.
- `-fno-builtin` (plus the shim's headers on the include path): the
  shim's own `memcpy`/`memset` loops must not be folded into calls to
  themselves.
- No `-DRYU`/`simd` exclusions are needed: the SIMD headers are off on
  wasm32 (neither `__aarch64__` nor `__SSE2__`), scalar paths serve.
- Engine code carries no `long double` arithmetic: `sv_equal` compares
  int64 and double exactly without it (`sv_int_float_equal`), so no
  binary128 soft-float helpers are referenced. (On MSVC `long double`
  is plain double, so the same fix removes a rounding error there.)

## The shim (`wasm/shim/`)

C99 surface the engine references, over wasm linear memory:

- `string.h`, `stdlib.h` (64-bit `strtoll`/`strtoull` with ERANGE,
  32-bit `long` `strtol`/`strtoul`, `strtod`, heapsort `qsort`,
  `bsearch`), `stdio.h` (bounded `snprintf` core for the diagnostics
  and date spelling; file IO fails cleanly, streams discard),
  `math.h` (`isnan`/`isinf`), `errno.h`, `assert.h`,
  `inttypes.h` (clang's freestanding resource dir ships `stdint.h`
  but not the `PRI*` macros).
- Allocation: first-fit freelist over wasm linear memory by default;
  `-DTEPTRIS_SHIM_RUST_ALLOC` instead routes `malloc`/`free`/`realloc`
  through `teptris_rust_alloc`/`teptris_rust_dealloc`/
  `teptris_rust_realloc` externs — the teptris-rs `wasm` feature
  defines them over `std::alloc` so one allocator serves the whole
  module (a second growing heap in a Rust wasm-bindgen module would
  collide with rustc's dlmalloc at `__heap_base`).
- Every external definition is **weak**. The canon-rs wasm bundle
  links teptris next to leptris, whose shim defines the same
  `strcmp`/`memcpy`/`malloc`/… names strongly; wasm-ld selects the
  strong definition over the weak one in either archive order, so the
  two shims coexist without duplicate symbols. Linked alone (the probe
  kit), the weak definitions serve.

Known limits (none touch the TOML parse/emit path): file IO has no
filesystem (`fopen` returns NULL, so external schema `$ref` resources
fail cleanly), `strtod` is a simple accumulator (the TOML float path
is ryu s2d for ≤17 significant digits and only falls back to `strtod`
beyond that), and `%g`/`%e` printf ride the fixed-point path (used
only by JSON Schema numeric canonicalisation).

## The three wasm-bare-metal traps this kit encodes

1. **Allocator must bump from `__heap_base`** — wasm-ld reserves the
   stack region first; the heap starts at `__heap_base` (the end of
   the data segment) and grows with `memory.grow`.
2. **Coalescing requires ADDRESS adjacency** — the block list is kept
   in address order and a freed block merges only with the block that
   starts at its end.
3. **Leave `__stack_pointer` alone** — without a crt0 the linker still
   initialises it to the top of the stack-first region (`[0,
   stack-size)` = the start of the data segment). Pointing it at
   `__heap_base` (as the leptris probe notes once suggested) makes the
   stack grow down THROUGH the data segment and corrupt the shim's own
   allocator globals — memory corruption that only shows up once a
   later call reuses the clobbered free list.

## Probe ABI (`wasm/main.c`)

| export | contract |
| --- | --- |
| `teptris_wasm_version()` | engine version string pointer |
| `teptris_wasm_parse_ok(in, len)` | engine status (0 = TEPTRIS_OK) |
| `teptris_wasm_roundtrip(in, len, out, cap)` | parse → canonical TOML emit; returns byte length or `-(status)-1000/2000`, `-3000` when `cap` is too small |
| `teptris_wasm_to_json(in, len, out, cap)` | parse → toml-test wire JSON; same return convention |
| `teptris_wasm_error(in, len, out, cap)` | `line:col: message`; returns message length (0 = valid) |

The probe allocates nothing from the host: `out` is caller memory. The
engine's internal allocations go through the shim, so `malloc`/`free`
are exported as well for hosts that want to place the buffers.
