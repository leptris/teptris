#!/usr/bin/env bash
# toml-test conformance runner (TODO.impl/07).
#
# teptris targets the TOML 1.1 draft grammar — a strict superset of
# 1.0. toml-test master carries tests for both versions; the `copy`
# command materializes a version-filtered view, and we run the view
# matching our grammar level (TOML_VERSION, default 1.1). The 1.0
# view's valid/ tests all pass too; its invalid/ tree contains the
# 1.1-legalized constructs (inline-table newlines, trailing commas,
# optional seconds, \e/\xNN escapes) we deliberately accept.
set -uo pipefail
cd "$(dirname "$0")/.."
CORPUS=${1:-corpus/toml-test}
VERSION=${TOML_VERSION:-1.1}
VIEW=${TOML_TEST_VIEW_DIR:-/tmp/teptris-toml-test-$VERSION}
# Main tip 2026-11-07 (96fd088: 9 new invalid date/float cases, all
# rejected; 1.1 view 712 -> 720, 1.0 view 700/9 -> 708/9). PIN is the
# upstream main tip — v2.2.0 (ce08da1) + 19 commits; verified 0 commits
# behind on 2026-12-31 (issue #277). Upstream tags lag: v2.2.0 sat 18
# commits behind and still carried the UTF-8 BOM tests upstream backed
# out in 0d1c92e — the 1.1 view moved 714 -> 712 with that backout, 0
# fail either way. Pin a commit, not a tag, until upstream cuts a
# release past the backout.
PIN=96fd088448ec0f4d9f061c730ed7854399c46faf
if [ ! -d "$CORPUS/tests/valid" ]; then
    mkdir -p "$(dirname "$CORPUS")"
    git clone -q https://github.com/toml-lang/toml-test.git "$CORPUS" 2>/dev/null
    git -C "$CORPUS" checkout -q "$PIN"
fi
CLI=build/cli/teptris
if ! command -v go >/dev/null 2>&1; then
    echo "go toolchain required to materialize the version view" >&2
    exit 2
fi
(cd "$CORPUS" && go build -o /tmp/teptris-toml-test-bin ./cmd/toml-test)
rm -rf "$VIEW"
/tmp/teptris-toml-test-bin copy -toml="$VERSION" "$VIEW"

# TOML_STRICT_1_0=1: run the same view under TEPTRIS_OPT_STRICT_TOML_1_0
# (the CLI's --strict-toml-1-0). With TOML_VERSION=1.0 the 1.0 view then
# reads 717/0: the 9 1.1-legalized invalid/ cases flip to rejects.
STRICT_FLAG=""
[ "${TOML_STRICT_1_0:-0}" = "1" ] && STRICT_FLAG="--strict-toml-1-0"

pass=0; fail=0
while IFS= read -r f; do
    if $CLI parse $STRICT_FLAG "$f" 2>/dev/null > /tmp/tt.json && python3 scripts/json_eq.py /tmp/tt.json "${f%.toml}.json"; then
        pass=$((pass+1)); else fail=$((fail+1)); echo "FAIL valid: $f"; fi
done < <(find "$VIEW/valid" -name "*.toml" | sort)
while IFS= read -r f; do
    if $CLI validate $STRICT_FLAG "$f" >/dev/null 2>&1; then
        fail=$((fail+1)); echo "FAIL invalid (accepted): $f"; else pass=$((pass+1)); fi
done < <(find "$VIEW/invalid" -name "*.toml" | sort)
echo "toml-test @$PIN (view $VERSION, strict_toml_1_0=${TOML_STRICT_1_0:-0}): $pass pass, $fail fail"
[ "$fail" -eq 0 ]
