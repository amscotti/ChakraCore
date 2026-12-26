#!/usr/bin/env python3
# -------------------------------------------------------------------------------------------------------
# Copyright (c) ChakraCore Project Contributors. All rights reserved.
# Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
# -------------------------------------------------------------------------------------------------------
"""Benchmark smoke runner for the in-tree legacy suites.

Correctness first: every test records rc + parsed marker before any
timing is trusted. A crash or timeout is a result, not a harness
failure. Applicability is explicit per platform (see EXCLUDED /
KNOWN_ISSUES); scores across tiers or machines are never mixed.

Unlike test/benchmarks/perftest.pl this runner does not add
-dynamicProfileCache and does not need a baseline file. Use perftest.pl
for legacy A/B comparisons; use this for smoke matrices and baseline
receipts (doc/perf-baseline.md).

Usage:
  tools/bench/run.py --binary out/jit/bin/agni [--tier jit|simplejit|interp]
      [--flags -ESBigInt-] [--suite SunSpider,Kraken,Octane,JetStream]
      [--iterations 3] [--timeout 60] [--test splay] [-o results.json]
"""

import argparse
import hashlib
import json
import platform
import re
import shlex
import statistics
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BENCH_DIR = ROOT / "test" / "benchmarks"

SUITES = {
    "SunSpider": ("SunSpider", "time"),
    "Kraken": ("Kraken", "time"),
    "Octane": ("Octane", "score"),
    "JetStream": ("jetstream", "score"),
}

TIER_FLAGS = {
    "jit": [],
    "simplejit": ["-off:fullJit"],
    "interp": ["-nonative"],
}

# Tests that cannot run meaningfully on a platform or tier. Keys are
# (suite, filename, sys.platform-prefix, machine, tier, reason) tuples;
# machine "" matches any, tier "" matches any. Excluded tests are
# reported, never silently dropped.
EXCLUDED = [
    ("Octane", "zlib.js", "darwin", "arm64", "interp",
     "Emscripten zlib in interpreter tier exceeds standard benchmark timeout "
     "on arm64; runs on jit/simplejit."),
]

# Tests with a tracked defect. They still run; a crash is reported as
# KNOWN-CRASH instead of failing the harness exit code.
KNOWN_ISSUES = [
    # Octane/splay.js was tracked here (full-JIT + concurrent-GC crash:
    # missing ARM64 JIT software write barrier). Fixed; a crash now
    # fails the harness as a regression.
    # JetStream/cdjs.js (interp and simplejit tiers) was tracked here
    # (16-bit byte-offset truncation in SmallHeapBlockT::GetRealAddressFromInterior
    # on 128 KiB medium blocks). Fixed; a crash now fails the harness as
    # a regression.
]

MARKER_RE = re.compile(r"###\s*(TIME|SCORE):\s*([0-9]+(?:\.[0-9]+)?)")


def suite_files(suite):
    subdir, _kind = SUITES[suite]
    return sorted(p.name for p in (BENCH_DIR / subdir).glob("*.js"))


def exclusion_reason(suite, fname, tier="jit"):
    plat, mach = sys.platform, platform.machine()
    for s, f, p, m, t, why in EXCLUDED:
        if (s == suite and f == fname and plat.startswith(p)
                and (m == "" or m == mach) and (t == "" or t == tier)):
            return why
    return None


def flaglist_supported(binary, timeout=10.0):
    """Return False for Release builds where agni -? disables [flaglist]."""
    try:
        proc = subprocess.run(
            [str(binary), "-?"],
            capture_output=True, text=True, timeout=timeout)
    except (subprocess.TimeoutExpired, OSError):
        return True
    if proc.returncode != 0:
        return True
    return "not supported in Release builds" not in (
        (proc.stdout or "") + (proc.stderr or ""))


def known_issue(suite, fname, tier):
    for s, f, t, why in KNOWN_ISSUES:
        if s == suite and f == fname and t == tier:
            return why
    return None


def run_once(binary, flags, path, timeout):
    start = time.monotonic()
    try:
        proc = subprocess.run(
            [str(binary), *flags, path.name],
            cwd=path.parent, capture_output=True, text=True, timeout=timeout)
        wall = time.monotonic() - start
        out = proc.stdout + proc.stderr
        m = MARKER_RE.search(out)
        return {
            "rc": proc.returncode,
            "wallSec": round(wall, 3),
            "marker": m.group(1) if m else None,
            "value": float(m.group(2)) if m else None,
            "failedMarker": "*** FAIL ***" in out,
        }
    except subprocess.TimeoutExpired:
        return {"rc": None, "wallSec": round(time.monotonic() - start, 3),
                "marker": None, "value": None, "timeout": True}
    except OSError as exc:
        return {"rc": None, "wallSec": round(time.monotonic() - start, 3),
                "marker": None, "value": None, "error": str(exc)}


def median_mad(values):
    med = statistics.median(values)
    mad = statistics.median([abs(v - med) for v in values]) if len(values) > 1 else 0.0
    return med, mad


def normalize_flag_args(argv, flag_options):
    """Rewrite `--opt -AgniFlag` as `--opt=-AgniFlag` so argparse keeps leading `-`."""
    out = []
    i = 0
    while i < len(argv):
        tok = argv[i]
        if (tok in flag_options and i + 1 < len(argv)
                and not argv[i + 1].startswith("--")
                and argv[i + 1] not in ("-h", "-o")):
            out.append(f"{tok}={argv[i + 1]}")
            i += 2
        else:
            out.append(tok)
            i += 1
    return out


def parse_flag_values(flag_strings):
    """Split and flatten repeatable space-separated flag strings."""
    flags = []
    for raw in flag_strings:
        if raw:
            flags.extend(shlex.split(raw))
    return flags


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--binary", required=True, help="path to agni binary")
    ap.add_argument("--tier", default="jit", choices=sorted(TIER_FLAGS))
    ap.add_argument("--flags", action="append", default=[],
                    help="extra space-separated agni flags (repeatable)")
    ap.add_argument("--suite", default=",".join(SUITES),
                    help="comma-separated suites (default: all)")
    ap.add_argument("--iterations", type=int, default=3)
    ap.add_argument("--timeout", type=float, default=None,
                    help="per-run timeout in seconds (default: 300 for interp, 60 otherwise)")
    ap.add_argument("--test", default="",
                    help="substring filter on suite/file (e.g. splay)")
    ap.add_argument("-o", "--output", default="",
                    help="write JSON results to this path")
    raw_argv = sys.argv[1:] if argv is None else list(argv)
    args = ap.parse_args(normalize_flag_args(raw_argv, {"--flags"}))

    binary = Path(args.binary).resolve()
    if not binary.exists():
        print(f"binary not found: {binary}")
        return 2
    digest = hashlib.sha256(binary.read_bytes()).hexdigest()
    flags = list(TIER_FLAGS[args.tier]) + parse_flag_values(args.flags)
    if flags and not flaglist_supported(binary):
        print(f"error: --tier {args.tier} / --flags require a non-Release agni build "
              f"with flaglist support (e.g. out/jit/bin/agni): {binary}")
        return 2
    if args.iterations < 1:
        print(f"error: --iterations must be >= 1, got {args.iterations}")
        return 2
    timeout = args.timeout if args.timeout is not None else (
        300.0 if args.tier == "interp" else 60.0)
    if timeout <= 0.0:
        print(f"error: --timeout must be > 0, got {timeout}")
        return 2
    suites = [s.strip() for s in args.suite.split(",") if s.strip()]
    unknown = [s for s in suites if s not in SUITES]
    if unknown:
        print(f"unknown suite(s): {unknown}; known: {sorted(SUITES)}")
        return 2

    print(f"binary: {binary} sha256:{digest}")
    print(f"host: {sys.platform} {platform.machine()} tier: {args.tier} "
          f"flags: {' '.join(flags) or '(none)'} iterations: {args.iterations} "
          f"timeout: {timeout:g}s")
    print(f"{'test':44} {'status':12} {'median':>12} {'mad':>10}")
    print("-" * 82)

    results = []
    unexpected = 0
    for suite in suites:
        subdir, kind = SUITES[suite]
        for fname in suite_files(suite):
            label = f"{suite}/{fname}"
            if args.test and args.test not in label:
                continue
            path = BENCH_DIR / subdir / fname
            why = exclusion_reason(suite, fname, tier=args.tier)
            if why:
                print(f"{label:44} {'EXCLUDED':12} {'':>12}  {why[:60]}")
                results.append({"test": label, "status": "excluded", "reason": why})
                continue
            issue = known_issue(suite, fname, args.tier)
            expected_marker = "TIME" if kind == "time" else "SCORE"
            runs = [run_once(binary, flags, path, timeout)
                    for _ in range(args.iterations)]
            ok = [r for r in runs
                  if r["rc"] == 0 and not r.get("failedMarker")
                  and r["marker"] == expected_marker and r["value"] is not None]
            if ok:
                med, mad = median_mad([r["value"] for r in ok])
                status = "PASS" if len(ok) == len(runs) else "FLAKY"
                if status == "FLAKY" and not issue:
                    unexpected += 1
                print(f"{label:44} {status:12} {med:12.1f} {mad:10.1f}  ({kind})")
                results.append({"test": label, "status": status.lower(),
                                "kind": kind, "median": med, "mad": mad, "runs": runs,
                                **({"knownIssue": issue} if issue else {})})
            else:
                crashed = any(r["rc"] not in (0, None) or r.get("error") for r in runs)
                all_timeout = all(r.get("timeout") for r in runs)
                if crashed and issue:
                    status = "KNOWN-CRASH"
                elif crashed:
                    status = "CRASH"
                elif all_timeout:
                    status = "TIMEOUT"
                else:
                    status = "BAD-OUTPUT"
                if not issue:
                    unexpected += 1
                rep = next((r for r in runs if r["rc"] not in (0, None)), runs[0])
                print(f"{label:44} {status:12} {'':>12}  rc={rep['rc']} "
                      f"wall={rep['wallSec']}s" + (f"  [{issue[:40]}]" if issue else ""))
                results.append({"test": label, "status": status.lower(),
                                "kind": kind, "runs": runs,
                                **({"knownIssue": issue} if issue else {})})

    if not results:
        print(f"error: no tests matched filter {args.test!r}")
        return 2

    passed = sum(1 for r in results if r["status"] in ("pass", "flaky"))
    total = sum(1 for r in results if r["status"] != "excluded")
    print("-" * 82)
    print(f"{passed}/{total} applicable tests produced a score; "
          f"{unexpected} unexpected failure(s)")
    if args.output:
        payload = {
            "binary": str(binary), "binarySha256": digest,
            "platform": sys.platform, "machine": platform.machine(),
            "tier": args.tier, "flags": flags,
            "iterations": args.iterations, "timeoutSec": timeout,
            "results": results,
        }
        Path(args.output).write_text(json.dumps(payload, indent=1) + "\n", encoding="utf-8")
        print(f"wrote {args.output}")
    return 1 if unexpected else 0


if __name__ == "__main__":
    raise SystemExit(main())
