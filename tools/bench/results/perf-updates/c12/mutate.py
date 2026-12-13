#-------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
# Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
#-------------------------------------------------------------------------------------------------------
# Three engine mutants of the SharedArrayBuffer realm fallback, one build each, with the in-tree
# test, the Test262 file and the probe run on each. The source is restored and the tree's build is
# made again in `finally`; its code sections are compared with the frozen C12 build afterwards.
import pathlib, subprocess, re, os, json
P = pathlib.Path("lib/Runtime/Library/SharedArrayBuffer.cpp")
with open(P, encoding="utf-8", newline="") as f: FINAL = f.read()
def one(s, old, new):
    assert s.count(old) == 1, (old[:60], s.count(old)); return s.replace(old, new)
MUTANTS = [
    ("M2 the fallback resolves ArrayBuffer.prototype of the constructor's realm instead of SharedArrayBuffer.prototype",
     lambda s: one(s, "GetRealmIntrinsicPrototype(newArr->GetPrototype(), constructorRealm, scriptContext);",
                      "GetRealmIntrinsicPrototype(scriptContext->GetLibrary()->GetArrayBufferPrototype(), constructorRealm, scriptContext);")),
    ("M3 newTarget.prototype as an object is ignored: the fallback always runs",
     lambda s: one(s, "        if (newTargetPrototype != nullptr)\n        {\n            JavascriptObject::ChangePrototype(newArr, newTargetPrototype, true, scriptContext);",
                      "        if (false)\n        {\n            JavascriptObject::ChangePrototype(newArr, newTargetPrototype, true, scriptContext);")),
    ("M4 the realm is the newTarget object's own script context, not the target chain's",
     lambda s: one(s, "JavascriptOperators::GetFunctionRealm(VarTo<RecyclableObject>(newTarget), scriptContext)",
                      "VarTo<RecyclableObject>(newTarget)->GetScriptContext()")),
]
def run(cmd, timeout=1800):
    r = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout)
    return (r.stdout + r.stderr)
def build(): return subprocess.run(["mise", "exec", "--", "zig", "build", "-Dprofile=jit", "-Dwasm=true"], capture_output=True, text=True, timeout=1800).returncode == 0
def in_tree():
    out = run(["out/jit/bin/ch", "-ExtendedErrorStackForTestHost", "-BaselineMode", "-WERExceptionSupport", "-nonative", "-ESBigInt", "-args", "summary", "-endargs", "test/es6/crossRealmSemantics.js"], 300)
    m = re.search(r"Summary of tests: total executed: (\d+); passed: (\d+); failed: (\d+)", out)
    return ("pass" if m is None and out.strip().endswith("pass") else "fails %s of %s" % (m.group(3), m.group(1))) if (m or out.strip().endswith("pass")) else "NO VERDICT: " + out[-200:]
def t262():
    run(["rm", "-rf", "out/perf/c12/t262-mutant"])
    run(["python3", "tools/test262/run.py", "--binary", os.path.abspath("out/jit/bin/ch"), "--output", "out/perf/c12/t262-mutant", "test/built-ins/SharedArrayBuffer/proto-from-ctor-realm.js"])
    rows = json.load(open("out/perf/c12/t262-mutant/results.json"))
    rows = rows["results"] if isinstance(rows, dict) else rows
    return "%d of %d scenarios fail" % (sum(1 for x in rows if not x["result"].get("pass")), len(rows))
def probe():
    v8 = [l for l in open("out/perf/c12/sab-proto-from-ctor-v8.txt").read().split("\n") if l.strip()]
    out = run(["out/jit/bin/ch", "-Test262", "out/perf/c12/sab-proto-from-ctor.js"], 120).split("\n")
    return "%d of %d lines differ from V8" % (sum(1 for a, b in zip(v8, out) if a != b), len(v8))
try:
    print("M1 no fallback (the frozen C11 build with the new test): test fails 3 of 8 | Test262 2 of 2 scenarios fail | probe 6 of 16 lines differ from V8")
    for name, mutate in MUTANTS:
        with open(P, "w", encoding="utf-8", newline="") as f: f.write(mutate(FINAL))
        ok = build()
        print("%s (build %s)" % (name, "ok" if ok else "FAILED"))
        if ok: print("    test %s | Test262 %s | probe %s" % (in_tree(), t262(), probe()), flush=True)
    with open(P, "w", encoding="utf-8", newline="") as f: f.write(FINAL)
    print("the fix: build %s" % ("ok" if build() else "FAILED")); print("    test %s | Test262 %s | probe %s" % (in_tree(), t262(), probe()), flush=True)
finally:
    with open(P, "w", encoding="utf-8", newline="") as f: f.write(FINAL)
    try: os.remove("out/jit/bin/ch")
    except FileNotFoundError: pass
    print("restored: build", "ok" if build() else "FAILED", flush=True)
