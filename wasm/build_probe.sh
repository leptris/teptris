#!/bin/bash
# teptris#288: freestanding wasm32-unknown-unknown probe build.
#
# Compiles every engine TU listed in src/CMakeLists.txt (the same list
# the CMake build and the teptris-rs vendored build compile) with the
# bundled libc shim in wasm/shim/, links the probe face wasm/main.c
# into wasm/out/teptris.wasm, and runs the node smoke.
#
#   ./wasm/build_probe.sh          # build + run
#   ./wasm/build_probe.sh --build  # build only
#
# Requirements: clang with a wasm32 target (Apple clang or Homebrew
# llvm), wasm-ld (ships in every rustup toolchain under
# lib/rustlib/*/bin/gcc-ld/), node.
set -euo pipefail
cd "$(dirname "$0")/.."
ROOT=$PWD
OUT=$ROOT/wasm/out

CLANG=${CLANG:-clang}
WASMLD=${WASMLD:-$(ls ~/.rustup/toolchains/*/lib/rustlib/*/bin/gcc-ld/wasm-ld 2>/dev/null | tail -1)}
if [ -z "$WASMLD" ] || [ ! -x "$WASMLD" ]; then
    if command -v wasm-ld >/dev/null 2>&1; then
        WASMLD=$(command -v wasm-ld)
    else
        echo "wasm-ld not found — set WASMLD or install rustup/llvm" >&2
        exit 2
    fi
fi

WASM_FLAGS=(--target=wasm32-unknown-unknown -O2 -ffreestanding -fno-builtin)
# RYU_ONLY_64_BIT_OPS: wasm32 has no 128-bit multiply instruction and no
# compiler-rt in a freestanding link (__multi3); ryu's portable 64-bit
# path is the same correctly-rounded algorithm without uint128_t.
INCLUDES=(-I"$ROOT/wasm/shim" -I"$ROOT/src/include" -I"$ROOT/src")

rm -rf "$OUT"
mkdir -p "$OUT"

# The TU list is parsed out of src/CMakeLists.txt (set(TEPTRIS_SOURCES
# ...) plus any list(APPEND TEPTRIS_SOURCES ...)), never duplicated here.
SRCS=$(sed -n '/set(TEPTRIS_SOURCES/,/^)/p' "$ROOT/src/CMakeLists.txt" \
    | grep -oE 'teptris/[A-Za-z0-9_/]+\.c' | sed 's|^|src/|')
[ "$(echo "$SRCS" | wc -l | tr -d ' ')" -ge 20 ] || {
    echo "parsed an implausible TU list from src/CMakeLists.txt" >&2
    exit 1
}
for f in $SRCS; do
    obj=$OUT/$(echo "$f" | tr '/' '_').o
    "$CLANG" "${WASM_FLAGS[@]}" -DRYU_ONLY_64_BIT_OPS "${INCLUDES[@]}" \
        -c "$ROOT/$f" -o "$obj"
done

"$CLANG" "${WASM_FLAGS[@]}" "${INCLUDES[@]}" -c "$ROOT/wasm/main.c" -o "$OUT/_main.o"
# -fno-builtin keeps clang from folding the shim's own memcpy/memset
# loops back into calls to themselves.
"$CLANG" "${WASM_FLAGS[@]}" -I"$ROOT/wasm/shim" -c "$ROOT/wasm/shim/shim.c" -o "$OUT/_shim.o"

# --no-entry + the exported symbols: __stack_pointer/__heap_base are
# set up by the host (run.js) — there is no crt0 on this target.
"$WASMLD" --no-entry --export-dynamic \
    --export=__heap_base --export=__stack_pointer --export=malloc --export=free \
    -z stack-size=1048576 -o "$ROOT/wasm/teptris.wasm" \
    $(ls "$OUT"/*.o | grep -vE '_(main|shim)\.o$') "$OUT/_shim.o" "$OUT/_main.o"

echo "wasm/teptris.wasm: $(du -h "$ROOT/wasm/teptris.wasm" | cut -f1)"
if [ "${1:-}" != "--build" ]; then
    node "$ROOT/wasm/run.js"
fi
