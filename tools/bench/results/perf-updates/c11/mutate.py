#-------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
# Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
#-------------------------------------------------------------------------------------------------------
# Mutation check of the C11 fix (the Symbol-wrapper case deleted from JavascriptConversion::ToString).
# One build per mutant; the source is restored after each. Run only when no gate or benchmark uses the tree.
# Every run of the engine has a timeout: a mutant that makes a conversion loop forever is reported, not waited for.
import pathlib, subprocess, sys, time, re
P = pathlib.Path("lib/Runtime/Language/JavascriptConversion.cpp"); FINAL = open(P, encoding="utf-8", newline="").read()
E = pathlib.Path("tools/bench/results/perf-updates/c11")
TESTS = ["test/es6/symbol-wrapper-conversion.js", "test/es6/symbol-wrapper-unflagged.js"]
CASE_ANCHOR = "            case TypeIds_BigInt:\n                return UnsafeVarTo<JavascriptBigInt>(aValue)->ToString(scriptContext);\n"
assert FINAL.count(CASE_ANCHOR) == 1
NOPROTO = ("        // No case for TypeIds_SymbolObject: a Symbol wrapper takes the default path below, like any\n"
           "        // other object. Unwrapping it to its symbol here, which is what its stock @@toPrimitive\n"
           "        // returns, was right only while the wrapper's prototype chain was the original one. The\n"
           "        // side-effect flags that were consulted for that do not see a method that arrives through\n"
           "        // a Proxy or from another context (test/es6/symbol-wrapper-conversion.js).\n"
           "\n")
OLDPRIM = ("        case TypeIds_SymbolObject:\n"
           "            {\n"
           "                JavascriptSymbolObject* symbolObject = UnsafeVarTo<JavascriptSymbolObject>(aValue);\n"
           "                ScriptContext* objectScriptContext = symbolObject->GetScriptContext();\n"
           "                if (objectScriptContext->optimizationOverrides.GetSideEffects() & SideEffects_ToPrimitive)\n"
           "                {\n"
           "                    return MethodCallToPrimitive<hint>(symbolObject, requestContext);\n"
           "                }\n"
           "\n"
           "                return CrossSite::MarshalVar(requestContext, symbolObject->Unwrap(), objectScriptContext);\n"
           "            }\n"
           "\n")
assert FINAL.count(NOPROTO) == 1 and FINAL.count(CASE_ANCHOR) == 1
def build():
    return subprocess.run(["mise", "exec", "--", "zig", "build", "-Dprofile=jit", "-Dwasm=true"], capture_output=True, text=True).returncode == 0
def run(args, timeout=60):
    try:
        r = subprocess.run(["out/jit/bin/ch"] + args, capture_output=True, text=True, timeout=timeout); return r.stdout + r.stderr
    except subprocess.TimeoutExpired:
        return "HANGS (no output for %d s)" % timeout
def diffs(text, v8file):
    v = open(v8file).read().split("\n"); out = text.split("\n")
    return sum(1 for a, b in zip(out, v) if " -> " in b and a.rsplit(" -> ", 1)[-1] != b.rsplit(" -> ", 1)[-1]), sum(1 for b in v if " -> " in b)
def outcome():
    out = []
    for t in TESTS:
        r = run([t]); m = re.search(r"Error: (\d+) of (\d+) checks failed", r)
        out.append(("fails %s of %s" % (m.group(1), m.group(2))) if m else (r.strip()[:22] or "no output"))
    stock = diffs(run([str(E / "stock-wrapper.js")]), E / "stock-wrapper-v8.txt")[0]
    proxy = diffs(run([str(E / "proxy-prototype.js")]), E / "proxy-prototype-v8.txt")[0]
    return " | ".join(out), stock, proxy
mutants = [
    ("M1 ToString: the case restored as it was", CASE_ANCHOR, CASE_ANCHOR + "            case TypeIds_SymbolObject:\n                return JavascriptSymbol::ToString(UnsafeVarTo<JavascriptSymbolObject>(aValue)->GetValue(), scriptContext);\n"),
    ("M2 ToString: the shortcut guarded by the side-effect flags, else the generic path", CASE_ANCHOR, CASE_ANCHOR + "            case TypeIds_SymbolObject:\n                if (!(scriptContext->optimizationOverrides.GetSideEffects() & SideEffects_ToPrimitive))\n                {\n                    return JavascriptSymbol::ToString(UnsafeVarTo<JavascriptSymbolObject>(aValue)->GetValue(), scriptContext);\n                }\n                fPrimitiveOnly = true;\n                aValue = ToPrimitive<JavascriptHint::HintString>(aValue, scriptContext);\n                break;\n"),
    ("M4 ToPrimitive: the unwrap guarded by the side-effect flags, restored", NOPROTO, OLDPRIM),
]
only = set(sys.argv[1].split(","))
for name, old, new in mutants:
    if name.split()[0] not in only: continue
    assert FINAL.count(old) == 1, name
    with open(P, "w", encoding="utf-8", newline="") as f: f.write(FINAL.replace(old, new))
    try:
        t0 = time.time(); ok = build()
        if ok:
            t, stock, fresh = outcome()
            print("%s: build ok (%d s)\n    conversion test | unflagged test: %s\n    probe lines differing from V8: stock-wrapper %d of 21, proxy-prototype %d of 8" % (name, time.time() - t0, t, stock, fresh), flush=True)
        else:
            print("%-66s BUILD FAILED" % name, flush=True)
    finally:
        with open(P, "w", encoding="utf-8", newline="") as f: f.write(FINAL)
import os
os.remove("out/jit/bin/ch")   # never overwrite a signed executable in place: it is killed with SIGKILL afterwards
print("restored: build", "ok" if build() else "FAILED", flush=True)
t, stock, fresh = outcome()
print("the fix as gated: conversion test | unflagged test: %s | probe lines differing from V8: stock-wrapper %d, proxy-prototype %d" % (t, stock, fresh))
print("MUTATIONS_DONE")
