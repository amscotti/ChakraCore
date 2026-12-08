#!/usr/bin/env python3
#-------------------------------------------------------------------------------------------------------
# Copyright (c) ChakraCore Project Contributors. All rights reserved.
# Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
#-------------------------------------------------------------------------------------------------------
"""Interleaved A/B runner for the micro-benchmarks in tools/bench/micro.

Runs each benchmark file alternately on binary A and binary B (--reps times
each, same host), parses the `OP <name> <ms> <checksum>` lines every file
prints, compares per-operation medians and checks that every checksum is
identical on both binaries. A checksum mismatch is expected only when an
intended output change is being measured (see doc/performance-updates.md).

Usage:
  python3 tools/bench/ab.py --a out/baseline/ch --b out/jit/bin/ch \
      [--reps 5] [--flags "-ESBigInt-"] [--only name-substrings] FILE...

A = reference binary, B = candidate. B/A < 1 means B is faster.
Exit code: 1 if any run failed or any checksum differs between A and B.
"""
import argparse
import re
import statistics as _stats
import subprocess
import sys
from pathlib import Path

OP_RE = re.compile(r"^OP (\S+) (\S+) (\S+)$")


def run(binary, flags, path):
    proc = subprocess.run([str(binary), *flags, path.name], cwd=path.parent,
                          capture_output=True, text=True, timeout=600)
    ops = []
    for line in proc.stdout.splitlines():
        m = OP_RE.match(line.strip())
        if m:
            ops.append((m.group(1), float(m.group(2)), m.group(3)))
    return proc.returncode, ops, proc.stderr


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--a", required=True)
    ap.add_argument("--b", required=True)
    ap.add_argument("--reps", type=int, default=5)
    ap.add_argument("--flags", default="")
    ap.add_argument("--only", default="", help="comma-separated op-name substrings")
    ap.add_argument("files", nargs="+")
    args = ap.parse_args()
    flags = args.flags.split()
    a, b = Path(args.a).resolve(), Path(args.b).resolve()
    only = [s for s in args.only.split(",") if s]
    bad = 0
    grand = []
    for f in args.files:
        path = Path(f)
        ta, tb = {}, {}
        csa, csb = {}, {}
        fail = None
        for _ in range(args.reps):
            for binary, times, sums in ((a, ta, csa), (b, tb, csb)):
                rc, ops, err = run(binary, flags, path)
                if rc != 0 or not ops:
                    fail = f"{binary.name} rc={rc} err={err.strip().splitlines()[-1:] }"
                    break
                for name, ms, cs in ops:
                    times.setdefault(name, []).append(ms)
                    sums.setdefault(name, set()).add(cs)
            if fail:
                break
        print(f"== {path.name}")
        if fail:
            print(f"   RUN FAILURE: {fail}")
            bad += 1
            continue
        for name in ta:
            if only and not any(s in name for s in only):
                continue
            ma, mb = _stats.median(ta[name]), _stats.median(tb[name])
            mad_a = _stats.median([abs(x - ma) for x in ta[name]])
            mad_b = _stats.median([abs(x - mb) for x in tb[name]])
            ratio = mb / ma if ma else float("nan")
            delta = (ratio - 1.0) * 100.0
            ok_cs = csa[name] == csb[name] and len(csa[name]) == 1
            if not ok_cs:
                bad += 1
            flag = "" if abs(delta) < 3.0 else ("  <-- faster" if delta < 0 else "  <-- SLOWER")
            print(f"   {name:28} A={ma:9.2f} (+/-{mad_a:5.2f})  B={mb:9.2f} (+/-{mad_b:5.2f})  "
                  f"B/A={ratio:5.3f}  {delta:+6.1f}%  cs={'ok' if ok_cs else 'MISMATCH'}{flag}")
            grand.append((name, ratio, delta))
    if grand:
        # geometric mean of per-op ratios
        prod = 1.0
        for _, r, _ in grand:
            prod *= r
        gm = prod ** (1.0 / len(grand))
        print(f"== geomean B/A over {len(grand)} ops: {gm:.4f} ({(gm - 1) * 100:+.1f}%)")
    print(f"== checksum mismatches/failures: {bad}")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
