#!/usr/bin/env python3
# Adapted from toml++'s benchmarks/compare/python/main.py
# (marzer/tomlplusplus v3.5.3, e2d7b8950b9dc68600c9b4ff6ed0496ffd4d6abc; MIT).
# The CLI and loop are unchanged. NEUTRAL_BENCH_CPU_TIME=1 swaps
# perf_counter (wall) for process_time (process CPU, user+sys), which
# excludes descheduling on a contended host.

import importlib
import os
import sys
from pathlib import Path
from time import perf_counter, process_time


def clock():
    value = os.environ.get('NEUTRAL_BENCH_CPU_TIME', '')
    return process_time if value and value != '0' else perf_counter


def main():
    if len(sys.argv) != 5:
        sys.exit('usage: main.py <library> parse|format <document> <seconds>')
    toml = importlib.import_module(sys.argv[1])
    text = Path(sys.argv[3]).read_bytes().decode('utf-8')
    limit = float(sys.argv[4])
    now = clock()

    document = toml.loads(text)
    func, argument = (toml.dumps, document) if sys.argv[2] == 'format' else (toml.loads, text)

    samples = []
    start = now()
    while not samples or now() - start < limit:
        before = now()
        func(argument)
        samples.append(now() - before)

    print(len(document))
    print(*samples, sep='\n')


if __name__ == '__main__':
    try:
        main()
    except Exception as err:
        sys.exit(f'{type(err).__name__}: {err}')
