#!/usr/bin/env bash
# teptris pre-completion gate: clean warnings-as-errors build → tests →
# CLI smoke → leak check. Mirrors libyeptris scripts/validate.sh.
set -euo pipefail
cd "$(dirname "$0")/.."

BUILD=build-validate

echo "== clean warnings-as-errors build =="
cmake -B "$BUILD" -S . -DCMAKE_BUILD_TYPE=Debug -DTEPTRIS_WARNINGS_AS_ERRORS=ON
cmake --build "$BUILD" -j

echo "== tests =="
ctest --test-dir "$BUILD" --output-on-failure

echo "== CLI smoke =="
CLI="$BUILD/cli/teptris"
printf 'title = "teptris"\n[owner]\nname = "t"\n' > /tmp/teptris_smoke.toml
printf 'a = 1\nb =\n' > /tmp/teptris_smoke_bad.toml
"$CLI" validate /tmp/teptris_smoke.toml
"$CLI" parse /tmp/teptris_smoke.toml > /dev/null
"$CLI" format /tmp/teptris_smoke.toml > /dev/null
if echo 'x = [1,' | "$CLI" validate /dev/stdin 2>/dev/null; then
    echo "FAIL: invalid input accepted" >&2
    exit 1
fi

expect_rc() {
    local want="$1"
    shift
    local rc=0
    "$@" >/dev/null 2>&1 || rc=$?
    if [ "$rc" -ne "$want" ]; then
        echo "FAIL: expected exit $want, got $rc: $*" >&2
        exit 1
    fi
}
expect_out() {
    local want="$1"
    shift
    local got rc=0
    got=$("$@" 2>/dev/null) || rc=$?
    if [ "$rc" -ne 0 ] || [ "$got" != "$want" ]; then
        echo "FAIL: expected [$want] (exit 0), got [$got] (exit $rc): $*" >&2
        exit 1
    fi
}
expect_contains() {
    local needle="$1"
    shift
    local got
    got=$("$@" 2>/dev/null || true)
    case "$got" in
    *"$needle"*) ;;
    *)
        echo "FAIL: output lacks [$needle]: $*" >&2
        exit 1
        ;;
    esac
}

# get: natural JSON, --raw span bytes, exit codes
expect_out '"t"' "$CLI" get /tmp/teptris_smoke.toml owner.name
expect_out '{"name":"t"}' "$CLI" get /tmp/teptris_smoke.toml owner
expect_out '"t"' "$CLI" get /tmp/teptris_smoke.toml owner.name --raw
printf 'n = 42\nf = 1.5\nb = true\ndt = 1979-05-27T07:32:00Z\narr = [1, 2]\n' \
    > /tmp/teptris_smoke_values.toml
expect_out '42' "$CLI" get /tmp/teptris_smoke_values.toml n
expect_out '1.5' "$CLI" get /tmp/teptris_smoke_values.toml f
expect_out 'true' "$CLI" get /tmp/teptris_smoke_values.toml b
expect_out '"1979-05-27T07:32:00Z"' "$CLI" get /tmp/teptris_smoke_values.toml dt
expect_out '[1,2]' "$CLI" get /tmp/teptris_smoke_values.toml arr
expect_out '2' "$CLI" get /tmp/teptris_smoke_values.toml arr.1
expect_out '[1, 2]' "$CLI" get /tmp/teptris_smoke_values.toml arr --raw
expect_out '2' "$CLI" get /tmp/teptris_smoke_values.toml arr.1 --raw
expect_rc 1 "$CLI" get /tmp/teptris_smoke.toml owner.missing
expect_rc 2 "$CLI" get /tmp/teptris_smoke.toml 'owner..name'
expect_rc 2 "$CLI" get /tmp/teptris_smoke.toml
expect_rc 1 "$CLI" get /tmp/teptris_smoke_bad.toml a

# diagnostics: valid is silent 0; invalid lists every error and exits 1
expect_out '' "$CLI" diagnostics /tmp/teptris_smoke.toml
expect_rc 1 "$CLI" diagnostics /tmp/teptris_smoke_bad.toml
expect_contains '2:4: expected value' "$CLI" diagnostics /tmp/teptris_smoke_bad.toml
expect_contains '"line":2' "$CLI" diagnostics /tmp/teptris_smoke_bad.toml --json
expect_contains '"message":"expected value"' \
    "$CLI" diagnostics /tmp/teptris_smoke_bad.toml --json
printf 't = 07:32\n' > /tmp/teptris_smoke_11.toml
expect_rc 0 "$CLI" diagnostics /tmp/teptris_smoke_11.toml
expect_rc 1 "$CLI" diagnostics /tmp/teptris_smoke_11.toml --strict-toml-1-0

# sourcemap: one line per statement; --json objects; arg errors exit 2
sm_lines=$("$CLI" sourcemap /tmp/teptris_smoke.toml | wc -l | tr -d ' ')
if [ "$sm_lines" != "3" ]; then
    echo "FAIL: expected 3 sourcemap lines, got $sm_lines" >&2
    exit 1
fi
expect_contains "$(printf 'keyvalue\t0\t')" "$CLI" sourcemap /tmp/teptris_smoke.toml
expect_contains '"kind":"table"' "$CLI" sourcemap /tmp/teptris_smoke.toml --json
printf '# c\nx = 1 # t\n' > /tmp/teptris_smoke_comment.toml
expect_contains '"kind":"comment"' \
    "$CLI" sourcemap /tmp/teptris_smoke_comment.toml --json
expect_contains '"key":null' "$CLI" sourcemap /tmp/teptris_smoke_comment.toml --json
expect_rc 2 "$CLI" sourcemap
expect_rc 2 "$CLI" sourcemap /tmp/teptris_smoke.toml --bogus
expect_rc 1 "$CLI" sourcemap /tmp/teptris_smoke_bad.toml

# remove-table: in-place section removal; exit codes like set
cp /tmp/teptris_smoke.toml /tmp/teptris_smoke_remove.toml
expect_rc 0 "$CLI" remove-table /tmp/teptris_smoke_remove.toml owner
grep -q '^title = "teptris"' /tmp/teptris_smoke_remove.toml
if grep -q '^\[owner\]' /tmp/teptris_smoke_remove.toml; then
    echo "FAIL: remove-table left the section behind" >&2
    exit 1
fi
expect_rc 1 "$CLI" remove-table /tmp/teptris_smoke_remove.toml owner
expect_rc 2 "$CLI" remove-table /tmp/teptris_smoke.toml 'owner..name'
expect_rc 2 "$CLI" remove-table /tmp/teptris_smoke.toml ''
expect_rc 2 "$CLI" remove-table /tmp/teptris_smoke.toml

# rename-key: root table is "", table path works; exit codes like set
cp /tmp/teptris_smoke.toml /tmp/teptris_smoke_rename.toml
expect_rc 0 "$CLI" rename-key /tmp/teptris_smoke_rename.toml '' title heading
grep -q '^heading = "teptris"' /tmp/teptris_smoke_rename.toml
if grep -q '^title' /tmp/teptris_smoke_rename.toml; then
    echo "FAIL: rename-key left the old key behind" >&2
    exit 1
fi
expect_rc 0 "$CLI" rename-key /tmp/teptris_smoke_rename.toml owner name label
grep -q '^label = "t"' /tmp/teptris_smoke_rename.toml
expect_rc 1 "$CLI" rename-key /tmp/teptris_smoke_rename.toml owner name again
printf 'a = 1\nb = 2\n' > /tmp/teptris_smoke_collide.toml
expect_rc 2 "$CLI" rename-key /tmp/teptris_smoke_collide.toml '' a b
expect_rc 2 "$CLI" rename-key /tmp/teptris_smoke.toml 'owner..name' name x
expect_rc 2 "$CLI" rename-key /tmp/teptris_smoke.toml owner name
grep -q '^title = "teptris"' /tmp/teptris_smoke.toml

# lsp: stdio JSON-RPC session — initialize, didOpen multi-error
# diagnostics, shutdown, exit; stdout carries only framed JSON-RPC
lsp_msg() {
    printf 'Content-Length: %d\r\n\r\n%s' "${#1}" "$1"
}
lsp_in=$(lsp_msg '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"capabilities":{}}}')
lsp_in+=$(lsp_msg '{"jsonrpc":"2.0","method":"textDocument/didOpen","params":{"textDocument":{"uri":"file:///tmp/teptris_smoke.toml","languageId":"toml","version":1,"text":"a = 1\nb =\nc = 2\nd =\n"}}}')
lsp_in+=$(lsp_msg '{"jsonrpc":"2.0","id":2,"method":"shutdown"}')
lsp_in+=$(lsp_msg '{"jsonrpc":"2.0","method":"exit"}')
lsp_out=$(printf '%s' "$lsp_in" | "$CLI" lsp)
case "$lsp_out" in
"Content-Length: "*) ;;
*)
    echo "FAIL: lsp stdout is not framed JSON-RPC: $lsp_out" >&2
    exit 1
    ;;
esac
case "$lsp_out" in
*'"code":"parse","message":"expected value"'*'"code":"parse","message":"expected value"'*) ;;
*)
    echo "FAIL: lsp multi-error diagnostics missing: $lsp_out" >&2
    exit 1
    ;;
esac
case "$lsp_out" in
*'"id":2,"result":null'*) ;;
*)
    echo "FAIL: lsp shutdown response missing: $lsp_out" >&2
    exit 1
    ;;
esac

echo "== leak check =="
if command -v leaks >/dev/null 2>&1; then
    leaks --atExit -- "$CLI" parse /tmp/teptris_smoke.toml > /dev/null
elif command -v valgrind >/dev/null 2>&1; then
    valgrind --leak-check=full --error-exitcode=1 "$CLI" parse /tmp/teptris_smoke.toml > /dev/null
else
    echo "(no leaks/valgrind found — skipped)"
fi

echo "VALIDATE OK"
