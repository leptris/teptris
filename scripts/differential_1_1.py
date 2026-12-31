#!/usr/bin/env python3
"""TOML 1.1 differential oracles: teptris vs toml-rs and smol-toml.

The tomllib differential (scripts/differential.py) is TOML 1.0 only:
Python's tomllib rejects TOML 1.1 constructs (multi-line inline tables,
trailing commas, \\e/\\xHH escapes, optional seconds), so it cannot
score the 1.1 corpus view. This script compares teptris against two
TOML 1.1.0 implementations instead:

  toml-rs   -- the Rust `toml` crate 1.2.x through scripts/diff_toml_rs
  smol-toml -- the JavaScript `smol-toml` package 1.9.x through
               scripts/diff_smol_toml (Temporal mode: strict calendar,
               nanosecond precision, BigInt integers)

For every input file, teptris and each oracle must agree on:

  1. acceptance -- both accept the document or both reject it;
  2. value tree -- on accepted inputs, the same canonical values.

Both sides are compared in teptris's typed-JSON shape (`teptris parse`):
tables/arrays structurally, scalars type-tagged (string, integer, float,
bool, datetime, datetime-local, date-local, time-local). Floats
compare as exact IEEE-754 doubles (including the sign of zero); the
oracles' datetime spellings are normalized to teptris's emit_dt form
(optional seconds -> :00, trailing fraction zeros trimmed, +00:00 ->
Z, space separator -> T) before comparison.

Triage rule: every divergence is either a teptris bug (fix it) or a
recorded difference (a spec-permitted representation choice or an
oracle lag), named with its construct in KNOWN_DIVERGENCES. An
unlisted divergence fails the run.

Usage:
  differential_1_1.py <teptris-cli> <dir-or-file>... [options]

Exit 0 = zero unexplained divergences.
"""
import argparse
import json
import math
import re
import struct
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent

# Triaged divergences: (oracle, path-suffix) -> construct + reason.
# Every entry names the construct and why both sides are right (a
# spec-permitted choice) or which side lags the spec. A divergence
# matching an entry is printed as KNOWN and counted separately, never
# silently dropped. Ours being wrong is a bug to fix, not an entry.
KNOWN_DIVERGENCES = {
    ("toml-rs", "test/differential-fixtures/crlf-multiline.toml"):
        "CRLF inside multi-line basic/literal strings: teptris "
        "normalizes CRLF->LF (the tomllib reference); toml-rs preserves "
        "CRLF. TOML 1.1 says parsers 'should feel free to normalize "
        "newline to whatever makes sense for their platform', so both "
        "are spec-legal and toml-test pins neither",
    ("smol-toml", "test/differential-fixtures/crlf-multiline.toml"):
        "CRLF inside multi-line basic/literal strings: teptris "
        "normalizes CRLF->LF (the tomllib reference); smol-toml "
        "preserves CRLF. TOML 1.1 says parsers 'should feel free to "
        "normalize newline to whatever makes sense for their platform', "
        "so both are spec-legal and toml-test pins neither",
}

_DATE = r"(?P<y>\d{4})-(?P<mo>\d{2})-(?P<d>\d{2})"
_TIME = (r"(?P<h>\d{2}):(?P<mi>\d{2})"
         r"(?::(?P<s>\d{2})(?:\.(?P<f>\d+))?)?")
_OFFSET = r"(?P<off>[Zz]|[+-]\d{2}:\d{2})"
_DT_PATTERNS = {
    "datetime": re.compile(rf"^{_DATE}[Tt ]{_TIME}{_OFFSET}$"),
    "datetime-local": re.compile(rf"^{_DATE}[Tt ]{_TIME}$"),
    "date-local": re.compile(rf"^{_DATE}$"),
    "time-local": re.compile(rf"^{_TIME}$"),
}


def canon_datetime(kind, raw):
    """Normalize any implementation's datetime spelling to teptris's
    emit_dt canonical string (see src/teptris/emit/emit_shared.h)."""
    pat = _DT_PATTERNS.get(kind)
    if pat is None:
        return None
    m = pat.match(raw)
    if m is None:
        return None
    g = m.groupdict()
    out = ""
    if g.get("y") is not None:
        out = f"{g['y']}-{g['mo']}-{g['d']}"
    if g.get("h") is not None:
        if out:
            out += "T"
        sec = g["s"] if g["s"] is not None else "00"
        out += f"{g['h']}:{g['mi']}:{sec}"
        frac = g.get("f")
        if frac:
            # teptris keeps nanoseconds; trailing zeros are trimmed and
            # an all-zero fraction is not emitted
            frac = frac[:9].rstrip("0")
            if frac:
                out += "." + frac
    off = g.get("off")
    if off is not None:
        if off in ("Z", "z", "+00:00", "-00:00"):
            out += "Z"
        else:
            out += off
    return out


def canon_float(raw):
    """Exact-double key for a float string; distinguishes -0.0/0.0."""
    low = raw.lower()
    if low in ("nan", "+nan", "-nan"):
        return "nan"
    if low in ("inf", "+inf"):
        return "inf"
    if low == "-inf":
        return "-inf"
    try:
        f = float(raw)
    except ValueError:
        return "bad:" + raw
    if math.isnan(f):
        return "nan"
    if math.isinf(f):
        return "inf" if f > 0 else "-inf"
    return "bits:" + struct.pack(">d", f).hex()


def canon_scalar(node):
    """Typed-JSON scalar node -> (kind, canonical key, raw display)."""
    t = node.get("type")
    v = node.get("value")
    if not isinstance(t, str) or not isinstance(v, str):
        return None
    if t == "string":
        return ("string", v, v)
    if t == "integer":
        try:
            return ("integer", str(int(v)), v)
        except ValueError:
            return None
    if t == "bool":
        if v not in ("true", "false"):
            return None
        return ("bool", v, v)
    if t == "float":
        return ("float", canon_float(v), v)
    if t in _DT_PATTERNS:
        c = canon_datetime(t, v)
        if c is None:
            return None
        return (t, c, v)
    return None


def normalize(node):
    """Typed-JSON value -> comparable tree.

    table  -> ("table", {key: normalized})
    array  -> ("array", [normalized, ...])
    scalar -> ("scalar", kind, canonical, raw)
    Raises ValueError on a malformed node.
    """
    if isinstance(node, list):
        return ("array", [normalize(x) for x in node])
    if isinstance(node, dict):
        # a scalar node is exactly {"type": <str>, "value": <str>};
        # table entries are always typed nodes (dicts) or arrays, so a
        # table can never satisfy this (its "type" key maps to a node)
        if (set(node.keys()) == {"type", "value"}
                and isinstance(node["type"], str)
                and isinstance(node["value"], str)):
            c = canon_scalar(node)
            if c is None:
                raise ValueError(f"malformed scalar node {node!r}")
            return ("scalar",) + c
        return ("table", {k: normalize(v) for k, v in node.items()})
    raise ValueError(f"malformed typed-JSON node {node!r}")


def show(node):
    if node[0] == "scalar":
        return f"{node[1]}={node[3]!r}"
    return node[0]


def diff_norm(got, exp, oracle, path, out, limit=5):
    """Record value differences between teptris (got) and oracle (exp)."""
    if len(out) >= limit:
        return
    if got[0] != exp[0]:
        out.append(f"{path}: teptris={got[0]} {oracle}={exp[0]}")
        return
    kind = got[0]
    if kind == "scalar":
        if got[1] != exp[1] or got[2] != exp[2]:
            out.append(f"{path}: teptris={show(got)} {oracle}={show(exp)}")
    elif kind == "table":
        ka, kb = got[1], exp[1]
        for k in sorted(set(ka) | set(kb)):
            if k not in ka:
                out.append(f"{path}.{k}: missing on teptris side")
            elif k not in kb:
                out.append(f"{path}.{k}: missing on {oracle} side")
            else:
                diff_norm(ka[k], kb[k], oracle, f"{path}.{k}", out, limit)
            if len(out) >= limit:
                return
    else:  # array
        la, lb = got[1], exp[1]
        if len(la) != len(lb):
            out.append(f"{path}: len teptris={len(la)} {oracle}={len(lb)}")
            return
        for i, (x, y) in enumerate(zip(la, lb)):
            diff_norm(x, y, oracle, f"{path}[{i}]", out, limit)
            if len(out) >= limit:
                return


def teptris_parse(cli, f, timeout=120):
    """Run teptris CLI `parse` on one file -> driver-shaped result."""
    try:
        p = subprocess.run([str(cli), "parse", str(f)],
                           capture_output=True, timeout=timeout)
    except subprocess.TimeoutExpired:
        return {"timeout": True}
    if p.returncode != 0:
        err = p.stderr.decode("utf-8", "replace").strip()
        return {"ok": False, "error": err.splitlines()[0][:240] if err else
                f"exit {p.returncode}"}
    try:
        return {"ok": True, "value": json.loads(p.stdout.decode("utf-8"))}
    except (ValueError, UnicodeDecodeError) as e:
        return {"driver_error": f"teptris parse output not JSON: {e}"}


def run_driver(cmd, files, label, cwd=REPO, timeout=900):
    """Feed every path to a batch driver; return one result per file."""
    payload = "".join(f"{f.resolve()}\n" for f in files)
    try:
        p = subprocess.run(cmd, input=payload.encode("utf-8"),
                           capture_output=True, cwd=str(cwd), timeout=timeout)
    except FileNotFoundError:
        sys.exit(f"differential_1_1: {label} driver not found: {cmd[0]}\n"
                 f"  build/install it first (see the differential CI job)")
    except subprocess.TimeoutExpired:
        sys.exit(f"differential_1_1: {label} driver timed out after {timeout}s")
    if p.returncode != 0:
        sys.stderr.write(p.stderr.decode("utf-8", "replace")[-2000:])
        sys.exit(f"differential_1_1: {label} driver exited {p.returncode}")
    lines = p.stdout.decode("utf-8", "replace").splitlines()
    if len(lines) != len(files):
        sys.stderr.write(p.stderr.decode("utf-8", "replace")[-2000:])
        sys.exit(f"differential_1_1: {label} driver returned {len(lines)} "
                 f"records for {len(files)} inputs")
    out = []
    for line in lines:
        try:
            out.append(json.loads(line))
        except ValueError as e:
            sys.exit(f"differential_1_1: {label} driver emitted bad JSON: "
                     f"{e}: {line[:200]}")
    return out


def lock_version_toml_rs():
    lock = REPO / "scripts" / "diff_toml_rs" / "Cargo.lock"
    try:
        text = lock.read_text()
    except OSError:
        return "toml 1.2.x"
    for block in text.split("[[package]]"):
        if re.search(r'^name = "toml"$', block, re.M):
            m = re.search(r'^version = "([^"]+)"$', block, re.M)
            if m:
                return "toml " + m.group(1)
    return "toml 1.2.x"


def lock_version_smol_toml():
    lock = REPO / "scripts" / "diff_smol_toml" / "package-lock.json"
    try:
        data = json.loads(lock.read_text())
        v = data["packages"]["node_modules/smol-toml"]["version"]
        return "smol-toml " + v
    except (OSError, KeyError, ValueError):
        return "smol-toml 1.9.x"


def known_divergence(oracle, f):
    s = str(f)
    for (o, suffix), reason in KNOWN_DIVERGENCES.items():
        if o == oracle and s.endswith(suffix):
            return reason
    return None


def main():
    ap = argparse.ArgumentParser(
        description="TOML 1.1 differential: teptris vs toml-rs and smol-toml")
    ap.add_argument("cli", help="path to the teptris CLI binary")
    ap.add_argument("inputs", nargs="+", help="directories or .toml files")
    ap.add_argument("--oracles", default="toml-rs,smol-toml",
                    help="comma-separated oracles (default: toml-rs,smol-toml)")
    ap.add_argument("--toml-rs-driver",
                    default=str(REPO / "scripts" / "diff_toml_rs" /
                                "target" / "release" / "diff-toml-rs"))
    ap.add_argument("--smol-toml-driver",
                    default=str(REPO / "scripts" / "diff_smol_toml" /
                                "driver.mjs"))
    ap.add_argument("--node", default="node",
                    help="node binary (run with --harmony-temporal)")
    args = ap.parse_args()

    cli = Path(args.cli).resolve()
    if not cli.is_file():
        sys.exit(f"differential_1_1: no such teptris CLI: {args.cli}")

    files = []
    for arg in args.inputs:
        p = Path(arg)
        if p.is_dir():
            files.extend(sorted(p.rglob("*.toml")))
        elif p.is_file():
            files.append(p)
        else:
            sys.exit(f"differential_1_1: no such path {arg}")
    if not files:
        sys.exit("differential_1_1: no inputs")

    oracles = [o.strip() for o in args.oracles.split(",") if o.strip()]
    drivers = {}
    labels = {}
    if "toml-rs" in oracles:
        drivers["toml-rs"] = [args.toml_rs_driver]
        labels["toml-rs"] = lock_version_toml_rs()
    if "smol-toml" in oracles:
        drivers["smol-toml"] = [args.node, "--harmony-temporal",
                                args.smol_toml_driver]
        labels["smol-toml"] = lock_version_smol_toml()
    unknown = [o for o in oracles if o not in drivers]
    if unknown:
        sys.exit(f"differential_1_1: unknown oracle(s): {', '.join(unknown)}")

    # teptris side once per input (typed-JSON parse)
    teptris = {}
    for f in files:
        teptris[f] = teptris_parse(cli, f)

    failed = False
    for oracle in oracles:
        label = labels[oracle]
        results = run_driver(drivers[oracle], files, oracle)
        agree_valid = agree_invalid = known = 0
        divergences = []
        for f, res in zip(files, results):
            if "driver_error" in res:
                divergences.append((f, f"driver error: {res['driver_error']}"))
                continue
            if "timeout" in res:
                divergences.append((f, "oracle driver timeout"))
                continue
            t = teptris[f]
            if "driver_error" in t:
                divergences.append((f, f"teptris error: {t['driver_error']}"))
                continue
            if "timeout" in t:
                divergences.append((f, "teptris timeout"))
                continue

            t_ok = t.get("ok", False)
            o_ok = res.get("ok", False)
            if t_ok and o_ok:
                try:
                    tn = normalize(t["value"])
                except ValueError as e:
                    divergences.append((f, f"teptris typed JSON: {e}"))
                    continue
                try:
                    on = normalize(res["value"])
                except ValueError as e:
                    divergences.append(
                        (f, f"{oracle} typed JSON: {e}"))
                    continue
                diffs = []
                diff_norm(tn, on, oracle, "$", diffs)
                if diffs:
                    divergences.append((f, "value: " + "; ".join(diffs)))
                else:
                    agree_valid += 1
            elif not t_ok and not o_ok:
                agree_invalid += 1
            elif t_ok and not o_ok:
                divergences.append(
                    (f, f"teptris accepts, {oracle} rejects: "
                        f"{res.get('error', '')[:160]}"))
            else:
                divergences.append(
                    (f, f"{oracle} accepts, teptris rejects: "
                        f"{t.get('error', '')[:160]}"))

        unexplained = []
        for f, why in divergences:
            # driver failures/timeouts are harness faults, never a
            # recorded oracle difference
            triageable = why.startswith("value:") or " accepts" in why
            reason = known_divergence(oracle, f) if triageable else None
            if reason is not None:
                known += 1
                print(f"KNOWN {oracle} divergence: {f}: {reason} "
                      f"[{why[:200]}]")
            else:
                unexplained.append((f, why))
                print(f"DIVERGENCE {oracle} {f}: {why}")
        if unexplained:
            failed = True
        total = len(files)
        print(f"differential_1_1 [{oracle} {label}]: "
              f"{agree_valid} equal, {agree_invalid} both-reject, "
              f"{known} recorded divergence, "
              f"{len(unexplained)} unexplained ({total} inputs)")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
