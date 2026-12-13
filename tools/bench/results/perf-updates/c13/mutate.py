#-------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
# Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
#-------------------------------------------------------------------------------------------------------
# Two engine mutants of the Iterator constructor's realm fallback, one build each, with the in-tree
# test and the probe run on each. The source is restored and the tree's build is made again in
# `finally`; its code sections are compared with the frozen C13 build afterwards.
import pathlib, subprocess, re, os
P = pathlib.Path("lib/Runtime/Library/JavascriptIterator.cpp")
with open(P, encoding="utf-8", newline="") as f: FINAL = f.read()
def one(s, old, new):
    assert s.count(old) == 1, (old[:60], s.count(old)); return s.replace(old, new)
MUTANTS = [
    ("M2 the fallback is dropped: a newTarget whose prototype is not an object keeps this realm's Iterator.prototype",
     lambda s: one(s, "if (newTargetContext != nullptr && newTargetContext != scriptContext)", "if (false)")),
    ("M3 the fallback resolves the other realm's AsyncIteratorPrototype instead of its IteratorPrototype",
     lambda s: one(s, "newTargetContext->GetLibrary()->GetIteratorPrototype();", "newTargetContext->GetLibrary()->GetAsyncIteratorPrototype();")),
]
def run(cmd, timeout=1800):
    r = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout)
    return (r.stdout + r.stderr)
def build(): return subprocess.run(["mise", "exec", "--", "zig", "build", "-Dprofile=jit", "-Dwasm=true"], capture_output=True, text=True, timeout=1800).returncode == 0
def in_tree(binary="out/jit/bin/ch"):
    out = run([binary, "-ExtendedErrorStackForTestHost", "-BaselineMode", "-WERExceptionSupport", "-nonative", "-ESBigInt", "-args", "summary", "-endargs", "test/es6/crossRealmSemantics.js"], 300)
    m = re.search(r"Summary of tests: total executed: (\d+); passed: (\d+); failed: (\d+)", out)
    if m: return "fails %s of %s" % (m.group(3), m.group(1))
    return "pass" if out.strip().endswith("pass") else "NO VERDICT: " + out[-200:]
def probe(binary="out/jit/bin/ch"):
    v8 = [l for l in open("out/perf/c13/iterator-proto-realm-v8.txt").read().split("\n") if l.strip()]
    out = run([binary, "-Test262", "out/perf/c13/iterator-proto-realm.js"], 120).split("\n")
    assert len([l for l in out if l.strip()]) == len(v8), (binary, len(out))
    return "%d of %d lines differ from V8" % (sum(1 for a, b in zip(v8, out) if a != b), len(v8))
try:
    print("M1 the realm taken from the newTarget object itself, which is what the code did before the fix (the frozen C12 build with the new test): test %s | probe %s" % (in_tree("out/perf-c12-build/jit/ch"), probe("out/perf-c12-build/jit/ch")))
    for name, mutate in MUTANTS:
        with open(P, "w", encoding="utf-8", newline="") as f: f.write(mutate(FINAL))
        ok = build()
        print("%s (build %s)" % (name, "ok" if ok else "FAILED"))
        if ok: print("    test %s | probe %s" % (in_tree(), probe()), flush=True)
    with open(P, "w", encoding="utf-8", newline="") as f: f.write(FINAL)
    print("the fix: build %s" % ("ok" if build() else "FAILED")); print("    test %s | probe %s" % (in_tree(), probe()), flush=True)
finally:
    with open(P, "w", encoding="utf-8", newline="") as f: f.write(FINAL)
    try: os.remove("out/jit/bin/ch")
    except FileNotFoundError: pass
    print("restored: build", "ok" if build() else "FAILED", flush=True)
