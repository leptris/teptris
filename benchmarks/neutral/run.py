#!/usr/bin/env python3
"""Neutral benchmark harness for teptris — the toml++ methodology (issue #276).

Reproduces the toml++ benchmark comparison
(https://marzer.github.io/tomlplusplus/benchmarks.html; source
`benchmarks/compare/compare.py` at marzer/tomlplusplus v3.5.3, pinned
commit e2d7b8950b9dc68600c9b4ff6ed0496ffd4d6abc) so teptris can be
measured in the same table as the other libraries:

- the same documents: the upstream `write_documents` generator, the
  bundled toml++ example document, and the Cargo 0.92.0 lock file.
  Every fixture is verified byte-for-byte (size + SHA-256) against the
  upstream published run of 2026-12-29;
- the same operations: parse into the generic document type; format
  that document back to TOML text;
- the same protocol: 0.5 s of samples per measurement (the upstream CI
  invocation: `compare.py --seconds 0.5`), `typical_seconds` = median
  of >= 0.02 s group averages, best (minimum) of 3 rounds;
- the same statistics: MB/s over the original document size; relative
  speed = geometric mean of per-document ratios against the baseline
  (the first implementation, toml++ v3.5.3).

teptris is driven through a C++ program (`teptris_bench.cpp`) that
implements the upstream harness CLI contract (`parse|format <doc>
<seconds>`; prints the top-level key count and the samples), so the
measurement loop is identical for every implementation.

Usage (from a clean checkout; needs git, cmake, clang/clang++, cargo,
node/npm, and a Python >= 3.11 for tomllib):

    python3 benchmarks/neutral/run.py
    python3 benchmarks/neutral/run.py --only teptris --only toml++@v3.5.3
    python3 benchmarks/neutral/run.py --build-only     # build without measuring
    python3 benchmarks/neutral/run.py --seconds 0.5 --rounds 3
    python3 benchmarks/neutral/run.py --cpu-time       # process CPU time, user+sys
    python3 benchmarks/neutral/run.py --taskpolicy     # macOS: app QoS scheduling

On a busy shared host, `--cpu-time` swaps the timing clock from wall time
to process CPU time (user+sys: C/C++ CLOCK_PROCESS_CPUTIME_ID, Python
process_time, Node process.cpuUsage, Rust getrusage), so descheduling
does not enter the measurement; `drivers/` holds the upstream drivers
with that clock switch. `--taskpolicy` wraps build and measured commands
with `taskpolicy -a` (macOS app QoS; scheduling class only) so the run
finishes promptly while the host is loaded, identically for every
implementation. Both are recorded in the artifact.

The recorded run's artifact is `benchmarks/neutral/results/`. Nothing in
this harness writes to third-party repositories; competitor sources are
cloned read-only into the build directory (`build-neutral/`, gitignored).
"""

import argparse
import hashlib
import json
import os
import platform
import re
import shutil
import subprocess
import sys
import urllib.request
from collections import namedtuple
from datetime import datetime, timezone
from pathlib import Path
from statistics import geometric_mean, median

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]

# ---------------------------------------------------------------- pins --
# The upstream run the fixtures and protocol are pinned to: the
# ci-metadata benchmarks.json of 2026-12-29 (baseline toml++ v3.5.3);
# v3.5.2 is the baseline of the 2026-12-22 run quoted in issue #276.
TOMLPLUSPLUS_URL = "https://github.com/marzer/tomlplusplus.git"
TOMLPLUSPLUS_TAGS = {
    "v3.5.3": "e2d7b8950b9dc68600c9b4ff6ed0496ffd4d6abc",
    "v3.5.2": "2a9b0e63044640a395b332620f55a31b0468c055",
}
TOMLPLUSPLUS_BASELINE = "v3.5.3"

TOMLC17_URL = "https://github.com/cktan/tomlc17.git"
TOMLC17_TAG = "R261116"
TOMLC17_COMMIT = "bfc5b9cd953daa07d095dc7e893954b2115ee8e0"

CARGO_VERSION = "0.92.0"
CARGO_LOCK_URL = (
    f"https://raw.githubusercontent.com/rust-lang/cargo/{CARGO_VERSION}/Cargo.lock"
)
CARGO_LOCK_BYTES = 129501
CARGO_LOCK_SHA256 = (
    "888bb3ef2974684c4831bc67097243d6c363540fe81dc93a54d5a071d6839937"
)

TOML_RS_VERSION = "1.2.3"
SMOL_TOML_VERSION = "1.9.1"
RTOML_VERSION = "0.14.0"

OPERATIONS = ("parse", "format")
ROUNDS = 3
SECONDS = 0.5
TIMEOUT = 60
MIN_GROUP_LENGTH = 0.02

# Every fixture: (group, name, bytes, sha256). Sizes are the upstream
# benchmarks.json values; hashes pin the exact bytes generated from the
# pinned upstream sources.
DOCUMENTS = [
    ("small", "bundled", 26529,
     "6c4b3085bf74586c21c3b5e4b2e7e2544952dca6a204e6781a98c77784221eef"),
    ("small", "cargo-lock", 129501,
     "888bb3ef2974684c4831bc67097243d6c363540fe81dc93a54d5a071d6839937"),
    ("small", "mixed", 22115,
     "7356e08fbd563f30211260c24e84dfad30bc8ac5425d2356bd65e93384c62b0b"),
    ("small", "nested", 21447,
     "9765d6f906d38537e2b610af893fe36519c73af6a19deab9adf664d248f1c6c3"),
    ("small", "numbers", 20053,
     "4ff12ca4d5f467f1e7b78f84056002edcb7aece5010ac6bffe11cfa874b9f675"),
    ("small", "strings", 20192,
     "11f953826d76476734d3779ab746d5e125b5bb585017491e7c9d9ccc57c2c629"),
    ("small", "tables", 20094,
     "5c374ba91d5b20b838e96073d10ebfa080a99e450258a0afe7a5168fe4dec8cc"),
    ("small", "unicode", 20172,
     "9300e22298179666c9021562b704d3e18f49c629286c255b6c2bff80443ff1f5"),
    ("large", "mixed", 1000958,
     "c109f5832582343739830380d16e1a3383179ea6b36bb6c5f1beeea7917fbee7"),
    ("large", "nested", 1000406,
     "1a09fd0b8ddcc9b744810d9e7ea3dddefba2743a0f861b298de73fa1aa346273"),
    ("large", "numbers", 1003205,
     "ab0589ebd632fd1f380d38b5ef9ebc34361710f8187cad05a88303d72343e821"),
    ("large", "strings", 1000525,
     "981c1690bd35259af19d7903e872558db507ef7a01d4cf75cb2d759ca5e95ab3"),
    ("large", "tables", 1000186,
     "a89cfdb7064f5d4554dd6beaaa0fcfc1bbfba1958301727930a5727b563f9a56"),
    ("large", "unicode", 1000228,
     "0edc60df86a92dfb213310ae462f6f268deef2f44fa019edf652fc5db70ee9a0"),
]

# Ordered default matrix: baseline first (as upstream), then the prior
# baseline, teptris, and the competitors named in issue #276.
DEFAULT_SELECTION = [
    "toml++@v3.5.3",
    "toml++@v3.5.2",
    "teptris",
    "tomlc17@R261116",
    "toml-rs@1.2.3",
    "smol-toml@1.9.1",
    "tomllib",
    "rtoml@0.14.0",
]

ITEM_SPECS = {
    "toml++": ("toml++", set(TOMLPLUSPLUS_TAGS), TOMLPLUSPLUS_BASELINE),
    "tomlc17": ("tomlc17", {TOMLC17_TAG}, TOMLC17_TAG),
    "toml-rs": ("toml-rs", {TOML_RS_VERSION}, TOML_RS_VERSION),
    "smol-toml": ("smol-toml", {SMOL_TOML_VERSION}, SMOL_TOML_VERSION),
    "rtoml": ("rtoml", {RTOML_VERSION}, RTOML_VERSION),
    "tomllib": ("tomllib", None, None),
    "teptris": ("teptris", None, None),
}

Program = namedtuple("Program", "name version language command toolchain formats")
Document = namedtuple("Document", "group name path bytes sha256")


class Error(Exception):
    pass


# ------------------------------------------------------------- helpers --


def log(message):
    print(message, file=sys.stderr, flush=True)


def run(*command, cwd=None, timeout=None, env=None):
    try:
        result = subprocess.run(
            [str(c) for c in command], capture_output=True, cwd=cwd,
            timeout=timeout, env=env,
        )
    except subprocess.TimeoutExpired:
        raise Error("timed out") from None
    except OSError as err:
        raise Error(str(err)) from None
    if result.returncode:
        output = (result.stderr.strip() or result.stdout.strip()).decode(
            "utf-8", "replace"
        )
        raise Error(output or f"exited with code {result.returncode}")
    return result.stdout.decode("utf-8", "replace")


def tool(name):
    path = shutil.which(name)
    if not path:
        raise Error(f"{name} is not installed")
    return path


def download(url, dest, sha256, size=None):
    if dest.exists():
        data = dest.read_bytes()
        if hashlib.sha256(data).hexdigest() == sha256 and (
            size is None or len(data) == size
        ):
            return
    log(f"downloading {url}")
    try:
        with urllib.request.urlopen(url, timeout=60) as response:
            data = response.read()
    except OSError as err:
        raise Error(f"could not download {url}: {err}") from None
    got = hashlib.sha256(data).hexdigest()
    if got != sha256 or (size is not None and len(data) != size):
        raise Error(
            f"{url}: got sha256 {got} ({len(data)} bytes), "
            f"pinned {sha256} ({size} bytes)"
        )
    dest.parent.mkdir(parents=True, exist_ok=True)
    dest.write_bytes(data)


def ensure_checkout(build_root, name, url, tag, commit):
    dest = build_root / "src" / name
    if (dest / ".git").exists():
        head = run("git", "-C", dest, "rev-parse", "HEAD").strip()
        if head != commit:
            raise Error(
                f"{dest} is at {head}, pinned {tag} is {commit}; "
                f"remove the build directory and rerun"
            )
        return dest
    dest.mkdir(parents=True, exist_ok=True)
    run("git", "-C", dest, "init", "-q")
    run("git", "-C", dest, "remote", "add", "origin", url)
    run(
        "git", "-C", dest, "fetch", "-q", "--depth", "1", "origin",
        f"refs/tags/{tag}:refs/tags/{tag}",
    )
    run("git", "-C", dest, "checkout", "-q", tag)
    head = run("git", "-C", dest, "rev-parse", "HEAD").strip()
    if head != commit:
        raise Error(f"{name}@{tag} resolved to {head}, pinned {commit}")
    return dest


def copy_if_changed(source, dest):
    data = Path(source).read_bytes()
    if not Path(dest).exists() or Path(dest).read_bytes() != data:
        Path(dest).parent.mkdir(parents=True, exist_ok=True)
        Path(dest).write_bytes(data)


def write_if_changed(path, text):
    if not Path(path).exists() or Path(path).read_text(encoding="utf-8") != text:
        Path(path).write_text(text, encoding="utf-8")


def file_fingerprint(path):
    stat = Path(path).stat()
    return [str(Path(path)), stat.st_mtime_ns, stat.st_size]


def cached_run(build_root, key, steps, outputs, inputs, cwd=None, prefix=()):
    """Run build steps unless the same commands on the same inputs already
    produced the outputs (stamp under <build-dir>/stamps/)."""
    steps = [[str(arg) for arg in step] for step in steps]
    outputs = [Path(output) for output in outputs]
    inputs = [Path(path) for path in inputs]
    stamp_path = build_root / "stamps" / f"{key}.json"
    stamp = {
        "steps": steps,
        "inputs": [file_fingerprint(path) for path in inputs],
        "outputs": [str(output) for output in outputs],
    }
    try:
        previous = json.loads(stamp_path.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        previous = None
    if previous == stamp and all(output.exists() for output in outputs):
        log(f"up to date: {outputs[0]}")
        return
    for step in steps:
        run(*prefix, *step, cwd=cwd)
    for output in outputs:
        if not output.exists():
            raise Error(f"build did not produce {output}")
    stamp_path.parent.mkdir(parents=True, exist_ok=True)
    stamp_path.write_text(json.dumps(stamp, indent="\t") + "\n", encoding="utf-8")


def compiler_id(cxx):
    first = run(cxx, "--version").splitlines()[0]
    match = re.search(r"(\d+\.\d+\.\d+)", first)
    version = match.group(1) if match else first
    low = first.lower()
    if "clang" in low:
        return f"Clang {version}"
    if "gcc" in low or "gnu" in low:
        return f"GCC {version}"
    return first


def find_python(explicit):
    if explicit:
        candidates = [explicit]
    else:
        candidates = [sys.executable]
        names = ["python3.15", "python3.14", "python3.13", "python3.12", "python3.11",
                 "python3"]
        for name in names:
            path = shutil.which(name)
            if path:
                candidates.append(path)
        for prefix in ("/opt/homebrew/bin", "/usr/local/bin"):
            for name in names[:-1]:
                path = os.path.join(prefix, name)
                if os.path.exists(path):
                    candidates.append(path)
    best = None
    seen = set()
    for candidate in candidates:
        real = os.path.realpath(candidate)
        if real in seen:
            continue
        seen.add(real)
        try:
            version = run(
                candidate, "-c",
                "import sys; print('.'.join(map(str, sys.version_info[:3])))",
            ).strip()
        except Error:
            continue
        parts = tuple(int(p) for p in version.split("."))
        if parts >= (3, 11) and (best is None or parts > best[0]):
            best = (parts, candidate, version)
    if best is None:
        raise Error(
            "tomllib needs Python 3.11 or later; pass --python /path/to/python3.11+"
        )
    return best[1], best[2]


def host_cpu():
    if platform.system() == "Darwin":
        try:
            return run("sysctl", "-n", "machdep.cpu.brand_string").strip()
        except Error:
            pass
    try:
        for line in Path("/proc/cpuinfo").read_text().splitlines():
            if line.startswith("model name"):
                return line.split(":", 1)[1].strip()
    except OSError:
        pass
    return platform.processor() or platform.machine()


# ------------------------------------------------------------ fixtures --


def prepare_documents(build_root, prefix=()):
    src = ensure_checkout(
        build_root, "tomlplusplus-v3.5.3", TOMLPLUSPLUS_URL, "v3.5.3",
        TOMLPLUSPLUS_TAGS["v3.5.3"],
    )
    wd = build_root / "bin" / "write_documents"
    wd.parent.mkdir(parents=True, exist_ok=True)
    wd_source = src / "benchmarks" / "compare" / "cpp" / "write_documents.cpp"
    cached_run(
        build_root, "write_documents",
        [[tool("clang++"), "-std=c++17", "-O2", "-o", wd, wd_source]],
        [wd], [wd_source, src / "benchmarks" / "documents.hpp"], prefix=prefix,
    )
    docs_dir = build_root / "documents"
    docs_dir.mkdir(parents=True, exist_ok=True)
    run(*prefix, wd, docs_dir)
    copy_if_changed(
        src / "benchmarks" / "benchmark_data.toml",
        docs_dir / "small" / "bundled.toml",
    )
    download(
        CARGO_LOCK_URL, docs_dir / "small" / "cargo-lock.toml",
        CARGO_LOCK_SHA256, CARGO_LOCK_BYTES,
    )
    documents = []
    for group, name, size, digest in DOCUMENTS:
        path = docs_dir / group / f"{name}.toml"
        if not path.is_file():
            raise Error(f"missing fixture {path}")
        data = path.read_bytes()
        actual = hashlib.sha256(data).hexdigest()
        if len(data) != size or actual != digest:
            raise Error(
                f"fixture {group}/{name}: got {len(data)} bytes sha256 {actual}; "
                f"pinned {size} bytes {digest}"
            )
        documents.append(Document(group, name, path, size, actual))
    return src, documents


# ------------------------------------------------------------- builders --


class Builder:
    def __init__(self, build_root, harness_src, cxx, cc, compiler,
                 python_override=None, cpu_time=False, prefix=()):
        self.build_root = build_root
        self.harness_src = harness_src
        self.cxx = cxx
        self.cc = cc
        self.compiler = compiler
        self.python_override = python_override
        self.cpu_time = cpu_time
        self.prefix = list(prefix)
        self.drivers = HERE / "drivers"
        self.bin = build_root / "bin"
        self.bin.mkdir(parents=True, exist_ok=True)
        self._python = None

    def python(self):
        if self._python is None:
            self._python = find_python(self.python_override)
        return self._python

    def build(self, kind, version):
        if kind == "toml++":
            return self.build_tomlplusplus(version)
        if kind == "tomlc17":
            return self.build_tomlc17()
        if kind == "toml-rs":
            return self.build_toml_rs()
        if kind == "smol-toml":
            return self.build_smol_toml()
        if kind == "rtoml":
            return self.build_rtoml()
        if kind == "tomllib":
            return self.build_tomllib()
        if kind == "teptris":
            return self.build_teptris()
        raise Error(f"unknown implementation kind: {kind}")

    def _cxx_harness(self, key, out, source, includes, inputs):
        command = [
            self.cxx, "-std=c++17", "-O3", "-DNDEBUG", "-falign-functions=64",
        ]
        for include in includes:
            command += ["-I", str(include)]
        command += ["-o", str(out), str(source)]
        cached_run(
            self.build_root, key, [command], [out], [source, *inputs],
            prefix=self.prefix,
        )

    def build_tomlplusplus(self, tag):
        src = ensure_checkout(
            self.build_root, f"tomlplusplus-{tag}", TOMLPLUSPLUS_URL, tag,
            TOMLPLUSPLUS_TAGS[tag],
        )
        out = self.bin / f"tomlplusplus-{tag}"
        if self.cpu_time:
            source = self.drivers / "tomlplusplus.cpp"
            includes = [self.drivers, src / "include"]
            harness = self.drivers / "harness.hpp"
        else:
            source = src / "benchmarks" / "compare" / "cpp" / "tomlplusplus.cpp"
            includes = [src / "include"]
            harness = src / "benchmarks" / "compare" / "cpp" / "harness.hpp"
        self._cxx_harness(
            f"tomlplusplus-{tag}", out, source, includes, [harness]
        )
        return Program("toml++", tag, "C++", [str(out)], self.compiler, True)

    def build_tomlc17(self):
        src = ensure_checkout(
            self.build_root, "tomlc17", TOMLC17_URL, TOMLC17_TAG, TOMLC17_COMMIT
        )
        cpp_dir = self.harness_src / "benchmarks" / "compare" / "cpp"
        if self.cpu_time:
            cpp_source = self.drivers / "tomlc17.cpp"
            cpp_includes = [self.drivers, src / "src"]
            harness = self.drivers / "harness.hpp"
        else:
            cpp_source = cpp_dir / "tomlc17.cpp"
            cpp_includes = [src / "src", cpp_dir]
            harness = cpp_dir / "harness.hpp"
        obj_c = self.build_root / "obj" / "tomlc17.o"
        obj_cpp = self.build_root / "obj" / "tomlc17_bench.o"
        obj_c.parent.mkdir(parents=True, exist_ok=True)
        out = self.bin / "tomlc17"
        cpp_flags = [
            self.cxx, "-std=c++17", "-O3", "-DNDEBUG", "-falign-functions=64",
        ]
        for include in cpp_includes:
            cpp_flags += ["-I", str(include)]
        steps = [
            [
                self.cc, "-std=c11", "-O3", "-DNDEBUG",
                "-falign-functions=64", "-I", src / "src", "-c",
                src / "src" / "tomlc17.c", "-o", obj_c,
            ],
            [*cpp_flags, "-c", cpp_source, "-o", obj_cpp],
            [self.cxx, "-o", out, obj_cpp, obj_c],
        ]
        cached_run(
            self.build_root, "tomlc17", steps, [obj_c, obj_cpp, out],
            [src / "src" / "tomlc17.c", cpp_source, harness],
            prefix=self.prefix,
        )
        return Program("tomlc17", TOMLC17_TAG, "C", [str(out)], self.compiler, False)

    def build_toml_rs(self):
        directory = self.build_root / "rust"
        (directory / "src").mkdir(parents=True, exist_ok=True)
        main_rs = (
            self.drivers / "main.rs" if self.cpu_time
            else self.harness_src / "benchmarks" / "compare" / "rust" / "main.rs"
        )
        copy_if_changed(main_rs, directory / "src" / "main.rs")
        write_if_changed(
            directory / "Cargo.toml",
            '[package]\nname = "benchmark"\nedition = "2021"\n\n'
            f'[dependencies]\ntoml = "={TOML_RS_VERSION}"\n\n'
            '[profile.release]\ncodegen-units = 1\nlto = true\npanic = "abort"\n',
        )
        binary = directory / "target" / "release" / "benchmark"
        cached_run(
            self.build_root, "toml-rs",
            [[tool("cargo"), "build", "--release", "--target-dir",
              directory / "target"]],
            [binary], [directory / "src" / "main.rs", directory / "Cargo.toml"],
            cwd=directory, prefix=self.prefix,
        )
        compiler = " ".join(run(tool("rustc"), "--version").split()[:2])
        return Program(
            "toml-rs", TOML_RS_VERSION, "Rust",
            [str(directory / "target" / "release" / "benchmark")],
            compiler, True,
        )

    def build_smol_toml(self):
        directory = self.build_root / "js"
        directory.mkdir(parents=True, exist_ok=True)
        main_mjs = (
            self.drivers / "main.mjs" if self.cpu_time
            else self.harness_src / "benchmarks" / "compare" / "javascript" / "main.mjs"
        )
        copy_if_changed(main_mjs, directory / "main.mjs")
        cached_run(
            self.build_root, "smol-toml",
            [[tool("npm"), "install", "--ignore-scripts", "--no-audit",
              "--no-fund", "--prefix", directory,
              f"smol-toml@{SMOL_TOML_VERSION}"]],
            [directory / "node_modules" / "smol-toml" / "package.json"],
            [directory / "main.mjs"], prefix=self.prefix,
        )
        node = tool("node")
        runtime = "Node.js " + run(node, "--version").strip().removeprefix("v")
        return Program(
            "smol-toml", SMOL_TOML_VERSION, "JavaScript",
            [node, str(directory / "main.mjs"), "smol-toml"], runtime, True,
        )

    def _python_dir(self):
        directory = self.build_root / "python"
        directory.mkdir(parents=True, exist_ok=True)
        main_py = (
            self.drivers / "main.py" if self.cpu_time
            else self.harness_src / "benchmarks" / "compare" / "python" / "main.py"
        )
        copy_if_changed(main_py, directory / "main.py")
        return directory

    def build_rtoml(self):
        python, version = self.python()
        directory = self._python_dir()
        if not (directory / "rtoml").is_dir():
            run(
                *self.prefix, python, "-m", "pip", "install", "--quiet",
                "--disable-pip-version-check", "--target", directory,
                f"rtoml=={RTOML_VERSION}",
            )
        return Program(
            "rtoml", RTOML_VERSION, "Python (Rust)",
            [python, str(directory / "main.py"), "rtoml"],
            f"Python {version}", True,
        )

    def build_tomllib(self):
        python, version = self.python()
        directory = self._python_dir()
        return Program(
            "tomllib", version, "Python",
            [python, str(directory / "main.py"), "tomllib"],
            f"Python {version}", False,
        )

    def build_teptris(self):
        build_dir = self.build_root / "teptris"
        out = self.bin / "teptris_bench"
        library = build_dir / "src" / "libteptris.a"
        driver = HERE / "teptris_bench.cpp"
        inputs = [
            REPO / "CMakeLists.txt", driver,
            *sorted(p for p in (REPO / "src").rglob("*") if p.is_file()),
        ]
        steps = [
            [
                tool("cmake"), "-S", REPO, "-B", build_dir,
                "-DCMAKE_BUILD_TYPE=Release",
                f"-DCMAKE_C_COMPILER={self.cc}",
                f"-DCMAKE_CXX_COMPILER={self.cxx}",
                "-DBUILD_TESTING=OFF", "-DTEPTRIS_BUILD_CLI=OFF",
                "-DTEPTRIS_BUILD_BENCHMARKS=OFF",
            ],
            [tool("cmake"), "--build", build_dir, "-j", str(os.cpu_count() or 4)],
            [
                self.cxx, "-std=c++17", "-O3", "-DNDEBUG",
                "-falign-functions=64", "-flto=thin", "-I",
                REPO / "src" / "include", "-o", out, driver, library,
            ],
        ]
        cached_run(
            self.build_root, "teptris", steps, [out, library], inputs,
            prefix=self.prefix,
        )
        version_h = (REPO / "src" / "include" / "teptris" / "version.h").read_text(
            encoding="utf-8"
        )
        match = re.search(r'TEPTRIS_VERSION_STRING "([^"]+)"', version_h)
        if not match:
            raise Error("could not read TEPTRIS_VERSION_STRING")
        version = match.group(1)
        return Program("teptris", version, "C", [str(out)], self.compiler, True)


# ------------------------------------------------------- measurement ----


def typical_seconds(samples):
    # Upstream compare.py: averages of >= 0.02 s groups (so a GC or
    # JIT pause is spread over the runs that caused it), then the median.
    averages = []
    total = 0.0
    count = 0
    for sample in samples:
        total += sample
        count += 1
        if total >= MIN_GROUP_LENGTH:
            averages.append(total / count)
            total = 0.0
            count = 0
    if not averages:
        if not count:
            raise Error("no timing samples")
        return total / count
    return median(averages)


def measure(command, operation, path, seconds, env=None):
    output = run(
        *command, operation, path, str(seconds), timeout=seconds + TIMEOUT,
        env=env,
    ).split()
    if len(output) < 2:
        raise Error("no timing samples")
    return int(output[0]), typical_seconds(float(sample) for sample in output[1:])


def measure_all(programs, documents, operations, seconds, rounds,
                cpu_time=False):
    results = {}
    failures = {}
    key_counts = {document: {} for document in documents}
    env = os.environ.copy()
    env["NEUTRAL_BENCH_CPU_TIME"] = "1" if cpu_time else "0"
    measurements = [
        (operation, document) for operation in operations for document in documents
    ]
    total = len(measurements) * rounds
    for i, (operation, document) in enumerate(measurements * rounds):
        log(
            f"{i + 1} of {total}: {operation}, "
            f"{document.group}/{document.name}"
        )
        for label, program in programs.items():
            key = (operation, label, document)
            if key in failures or (operation == "format" and not program.formats):
                continue
            try:
                count, duration = measure(
                    program.command, operation, document.path, seconds, env
                )
                key_counts[document][label] = count
                results[key] = min(duration, results.get(key, duration))
            except Error as err:
                failures[key] = (
                    f"{operation}, {document.group}/{document.name}, {label}: "
                    f"{str(err).splitlines()[0]}"
                )
                results.pop(key, None)

    problems = list(failures.values())
    for document, counts in key_counts.items():
        if len(set(counts.values())) > 1:
            listing = ", ".join(
                f"{label} {count}" for label, count in sorted(counts.items())
            )
            problems.append(
                f"{document.group}/{document.name}: the numbers of top-level "
                f"keys differ: {listing}"
            )
    return results, problems, key_counts


def relative_speed(results, operation, label, baseline, documents):
    ratios = [
        results[operation, baseline, document]
        / results[operation, label, document]
        for document in documents
        if (operation, label, document) in results
        and (operation, baseline, document) in results
    ]
    return geometric_mean(ratios) if ratios else None


# -------------------------------------------------------------- output --


def print_table(operation, group, documents, programs, results):
    baseline = next(iter(programs))
    rows = []
    for label, program in programs.items():
        times = [results.get((operation, label, document)) for document in documents]
        if not any(times):
            continue
        speeds = [
            f"{document.path.stat().st_size / 1e6 / seconds:.1f}" if seconds else "error"
            for document, seconds in zip(documents, times)
        ]
        relative = relative_speed(results, operation, label, baseline, documents)
        row = [
            label, program.language, *speeds,
            f"{relative:.2f}x" if relative else "-",
        ]
        rows.append((relative or 0.0, row))
    if not rows:
        return
    rows.sort(key=lambda row: row[0], reverse=True)
    header = [
        f"{operation} {group}, MB/s", "language",
        *(document.name for document in documents), f"vs {baseline}",
    ]
    cells = [header, *(row for _, row in rows)]
    widths = [max(map(len, column)) for column in zip(*cells)]
    cells.insert(
        1, ["-" * width if i < 2 else "-" * (width - 1) + ":"
            for i, width in enumerate(widths)],
    )
    for row in cells:
        padded = [
            cell.ljust(widths[i]) if i < 2 else cell.rjust(widths[i])
            for i, cell in enumerate(row)
        ]
        print(f"| {' | '.join(padded)} |")
    print()


def print_relative_table(label, baseline, results, programs, operations, documents):
    groups = list(dict.fromkeys(document.group for document in documents))
    print(f"### Relative speed vs {label} (geometric mean)")
    print()
    print(
        "| implementation | "
        + " | ".join(f"{op} {group}" for op in operations for group in groups)
        + " |"
    )
    print(
        "| --- | "
        + " | ".join("---:" for _ in operations for _ in groups)
        + " |"
    )
    rows = []
    for impl_label, program in programs.items():
        cells = []
        score = None
        for operation in operations:
            for group in groups:
                members = [d for d in documents if d.group == group]
                value = relative_speed(
                    results, operation, impl_label, baseline, members
                )
                if value is None:
                    cells.append("-")
                else:
                    cells.append(f"{value:.2f}x")
                    if operation == operations[0] and group == groups[-1]:
                        score = value
        rows.append((score or 0.0, [impl_label, *cells]))
    rows.sort(key=lambda row: row[0], reverse=True)
    for _, row in rows:
        print(f"| {row[0]} | " + " | ".join(row[1:]) + " |")
    print()


def to_json(documents, programs, operations, results, problems, key_counts,
            meta):
    baseline = next(iter(programs))
    groups = {
        group: [d for d in documents if d.group == group]
        for group in dict.fromkeys(d.group for d in documents)
    }
    implementations = []
    for label, program in programs.items():
        measurements = {}
        for operation in operations:
            if operation == "format" and not program.formats:
                continue
            seconds = {
                f"{document.group}/{document.name}": results[
                    operation, label, document
                ]
                for document in documents
                if (operation, label, document) in results
            }
            relative = {
                group: relative_speed(
                    results, operation, label, baseline, members
                )
                for group, members in groups.items()
            }
            measurements[operation] = {"seconds": seconds, "relative": relative}
        implementations.append(
            {
                "name": program.name,
                "version": program.version,
                "language": program.language,
                "toolchain": program.toolchain,
                **measurements,
            }
        )
    prior = "toml++@v3.5.2"
    prior_relative = {}
    if prior in programs:
        for operation in operations:
            prior_relative[operation] = {
                impl_label: {
                    group: relative_speed(
                        results, operation, impl_label, prior, members
                    )
                    for group, members in groups.items()
                }
                for impl_label, program in programs.items()
                if operation != "format" or program.formats
            }
    harness = dict(meta)
    harness.update(
        {
            "baseline": baseline,
            "relative_to_prior_baseline": prior_relative,
            "top_level_keys": {
                f"{document.group}/{document.name}": (
                    next(iter(counts.values()))
                    if counts and len(set(counts.values())) == 1
                    else counts
                )
                for document, counts in key_counts.items()
            },
            "fixtures": {
                f"{document.group}/{document.name}": {
                    "bytes": document.bytes,
                    "sha256": document.sha256,
                }
                for document in documents
            },
        }
    )
    return {
        "date": datetime.now(timezone.utc).isoformat(timespec="seconds"),
        "commit": meta["teptris"]["commit"],
        "cpu": host_cpu(),
        "documents": [
            {"group": d.group, "name": d.name, "bytes": d.bytes}
            for d in documents
        ],
        "implementations": implementations,
        "problems": problems,
        "harness": harness,
    }


# -------------------------------------------------------------- driver --


def resolve_selection(arguments):
    selection = []
    for argument in arguments or DEFAULT_SELECTION:
        name, _, version = argument.partition("@")
        if name not in ITEM_SPECS:
            raise Error(f"unknown implementation: {argument}")
        kind, allowed, default = ITEM_SPECS[name]
        if allowed is not None:
            version = version or default
            if version not in allowed:
                raise Error(
                    f"unsupported version {name}@{version}; "
                    f"pinned: {', '.join(sorted(allowed))}"
                )
        elif version:
            raise Error(f"{name} takes no version (got @{version})")
        selection.append((kind, version))
    return selection


def main():
    parser = argparse.ArgumentParser(
        description=(
            "Neutral toml++-methodology benchmark for teptris and the "
            "reference TOML libraries (issue #276)."
        )
    )
    parser.add_argument(
        "--build-dir", type=Path, default=REPO / "build-neutral",
        help="build directory (default: %(default)s)",
    )
    parser.add_argument(
        "--seconds", type=float, default=SECONDS,
        help="length of each measurement in seconds (default: %(default)s)",
    )
    parser.add_argument(
        "--rounds", type=int, default=ROUNDS,
        help="number of rounds; the best of them counts (default: %(default)s)",
    )
    parser.add_argument(
        "--only", action="append", metavar="NAME[@VERSION]",
        help=(
            "implementation to time, repeatable (default: the issue #276 "
            "matrix); first one is the baseline"
        ),
    )
    parser.add_argument(
        "--json", type=Path, default=None,
        help="results artifact path (default: benchmarks/neutral/results/<date>-<cpu>.json)",
    )
    parser.add_argument(
        "--python", default=None,
        help="Python 3.11+ interpreter for tomllib and rtoml",
    )
    parser.add_argument(
        "--build-only", action="store_true",
        help="build the fixtures and every selected implementation, then exit "
             "without measuring (a later run reuses the build directory)",
    )
    parser.add_argument(
        "--taskpolicy", action="store_true",
        help="macOS: wrap build and measured commands with `taskpolicy -a` "
             "(app QoS; scheduling class only), identically for every "
             "implementation, so a busy shared host schedules them like a "
             "foreground benchmark; on a quiet host it changes nothing",
    )
    parser.add_argument(
        "--cpu-time", action="store_true",
        help="measure process CPU time, user+sys (C/C++ "
             "CLOCK_PROCESS_CPUTIME_ID, Python process_time, Node "
             "process.cpuUsage, Rust getrusage) instead of wall time, using "
             "the adapted drivers in drivers/; excludes descheduling on a "
             "contended host. Loop, rounds and statistics stay the upstream "
             "protocol's",
    )
    args = parser.parse_args()

    build_root = args.build_dir.resolve()
    build_root.mkdir(parents=True, exist_ok=True)
    selection = resolve_selection(args.only)

    prefix = []
    scheduling = "default"
    if args.taskpolicy:
        if platform.system() != "Darwin" or not shutil.which("taskpolicy"):
            sys.exit("error: --taskpolicy is macOS-only (taskpolicy not found)")
        prefix = [tool("taskpolicy"), "-a"]
        scheduling = "taskpolicy -a (macOS app QoS; builds and timed programs)"

    try:
        cxx = tool("clang++")
        cc = tool("clang")
        compiler = compiler_id(cxx)

        log("preparing documents (upstream toml++ write_documents + pins)")
        harness_src, documents = prepare_documents(build_root, prefix)
        builder = Builder(
            build_root, harness_src, cxx, cc, compiler, args.python,
            cpu_time=args.cpu_time, prefix=prefix,
        )

        programs = {}
        for kind, version in selection:
            log(f"building {kind}{'@' + version if version else ''}")
            program = builder.build(kind, version)
            label = f"{program.name}@{program.version}"
            if label in programs:
                label = f"{program.name}@{program.version} (dup)"
            programs[label] = program
    except Error as err:
        sys.exit(f"error: {err}")

    if args.build_only:
        for label, program in programs.items():
            print(f"built {label}: {' '.join(program.command)} ({program.toolchain})")
        print(f"documents: {build_root / 'documents'}")
        return 0

    if prefix:
        programs = {
            label: program._replace(command=[*prefix, *program.command])
            for label, program in programs.items()
        }

    operations = list(OPERATIONS)
    load_start = [round(x, 2) for x in os.getloadavg()]
    try:
        results, problems, key_counts = measure_all(
            programs, documents, operations, args.seconds, args.rounds,
            args.cpu_time,
        )
    except Error as err:
        sys.exit(f"error: {err}")

    print()
    for operation in operations:
        for group in dict.fromkeys(document.group for document in documents):
            print_table(
                operation, group,
                [d for d in documents if d.group == group],
                programs, results,
            )
    print_relative_table(
        next(iter(programs)), next(iter(programs)), results, programs,
        operations, documents,
    )
    if "toml++@v3.5.2" in programs and next(iter(programs)) != "toml++@v3.5.2":
        print_relative_table(
            "toml++@v3.5.2", "toml++@v3.5.2", results, programs,
            operations, documents,
        )
    for problem in problems:
        print(problem)
    print(
        ", ".join(
            dict.fromkeys([host_cpu(), *(p.toolchain for p in programs.values())])
        )
    )

    teptris_commit = "unknown"
    teptris_describe = "unknown"
    try:
        teptris_commit = run("git", "-C", REPO, "rev-parse", "HEAD").strip()
        teptris_describe = run(
            "git", "-C", REPO, "describe", "--tags", "--always", "--dirty"
        ).strip()
    except Error:
        pass
    teptris_version = next(
        (p.version for label, p in programs.items() if p.name == "teptris"), None
    )
    meta = {
        "method": (
            "toml++ benchmarks/compare at "
            f"marzer/tomlplusplus {TOMLPLUSPLUS_TAGS['v3.5.3']}"
        ),
        "rounds": args.rounds,
        "seconds_per_measurement": args.seconds,
        "min_group_length": MIN_GROUP_LENGTH,
        "clock": (
            "process CPU time, user+sys (C/C++ CLOCK_PROCESS_CPUTIME_ID / "
            "getrusage, Python process_time, Node process.cpuUsage, Rust "
            "getrusage)"
            if args.cpu_time
            else "wall (steady_clock / perf_counter / performance.now / Instant)"
        ),
        "drivers": (
            "benchmarks/neutral/drivers (upstream drivers with selectable clock)"
            if args.cpu_time
            else "upstream v3.5.3 drivers (unmodified)"
        ),
        "compiler": compiler,
        "compile_flags": {
            "c_cxx_competitors": (
                "Clang Release: -O3 -DNDEBUG -falign-functions=64 "
                "(upstream benchmarks/compare/cpp/CMakeLists.txt)"
            ),
            "teptris_library": (
                "cmake -DCMAKE_BUILD_TYPE=Release "
                "(-O3 -DNDEBUG -flto=thin, CMake IPO)"
            ),
            "teptris_driver": (
                "-std=c++17 -O3 -DNDEBUG -falign-functions=64 -flto=thin"
            ),
            "toml_rs": "cargo --release, codegen-units=1, lto=true, panic=abort",
        },
        "pins": {
            "tomlplusplus": {
                "url": TOMLPLUSPLUS_URL, "tags": TOMLPLUSPLUS_TAGS,
            },
            "tomlc17": {
                "url": TOMLC17_URL, "tag": TOMLC17_TAG,
                "commit": TOMLC17_COMMIT,
            },
            "cargo_lock": {
                "url": CARGO_LOCK_URL, "cargo": CARGO_VERSION,
                "bytes": CARGO_LOCK_BYTES, "sha256": CARGO_LOCK_SHA256,
            },
            "toml-rs": TOML_RS_VERSION,
            "smol-toml": SMOL_TOML_VERSION,
            "rtoml": RTOML_VERSION,
        },
        "teptris": {
            "version": teptris_version,
            "commit": teptris_commit,
            "describe": teptris_describe,
        },
        "platform": platform.platform(),
        "machine": platform.machine(),
        "scheduling": scheduling,
        "load_average_start": load_start,
        "load_average_end": [round(x, 2) for x in os.getloadavg()],
        "python": (
            {"executable": builder.python()[0], "version": builder.python()[1]}
            if any(k in ("rtoml", "tomllib") for k, _ in selection)
            else None
        ),
    }

    artifact = args.json
    if artifact is None:
        today = datetime.now().strftime("%Y-%m-%d")
        slug = re.sub(r"[^a-z0-9]+", "-", host_cpu().lower()).strip("-")
        suffix = "-cputime" if args.cpu_time else ""
        artifact = HERE / "results" / f"{today}-{slug}{suffix}.json"
    artifact.parent.mkdir(parents=True, exist_ok=True)
    payload = to_json(
        documents, programs, operations, results, problems, key_counts, meta
    )
    artifact.write_text(json.dumps(payload, indent="\t") + "\n", encoding="utf-8")
    print(f"artifact: {artifact}")

    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
