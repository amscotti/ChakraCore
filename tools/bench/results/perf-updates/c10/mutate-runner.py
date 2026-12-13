#-------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
# Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
#-------------------------------------------------------------------------------------------------------
# The in-tree runner on three engine mutants: do the registered entries (es6, es7, TTBasic with its record and replay baselines) catch them?
import pathlib, subprocess, re, sys
P = pathlib.Path("lib/Runtime/Library/JavascriptSymbol.cpp"); FINAL = open(P, encoding="utf-8", newline="").read()
def build(*args):
    b = subprocess.run(["mise", "exec", "--", "zig", "build", *args], capture_output=True, text=True); return b.returncode == 0
def runner():
    r = subprocess.run(["python3", "runtests.py", "--test", "--variants=disable_jit", "--binary=" + sys.argv[1] + "/zig-out/bin/ch", "TTBasic", "es6", "es7"], cwd="test", capture_output=True, text=True)
    out = r.stdout + r.stderr
    return [l for l in out.split("\n") if re.match(r"^(TTBasic|es6|es7): passed", l)], [l.strip() for l in out.split("\n") if "symbol" in l.lower() and ("FAIL" in l or "failed" in l.lower()) and "passed" not in l][:6]
for label, old, new in [
    ("M1 Symbol() does not set the flag", "        symbol->GetValue()->SetNoDescription();\n", ""),
    ("M4 a missing argument counts, Symbol(undefined) does not", "        if (args.Info.Count > 1 && !JavascriptOperators::IsUndefined(args[1]))\n", "        if (args.Info.Count > 1)\n"),
    ("M5 the getter returns undefined for every empty description", "        if (val->HasNoDescription())\n", "        if (val->GetLength() == 0)\n"),
]:
    assert FINAL.count(old) == 1
    P.write_bytes(FINAL.replace(old, new).encode("utf-8"))
    ok = build("-Dprofile=jit", "-Dwasm=true") and build()
    print("== %s: builds %s" % (label, "ok" if ok else "FAILED"), flush=True)
    if ok:
        sums, fails = runner()
        print("   " + " | ".join(sums)); print("   " + "\n   ".join(fails[:5]), flush=True)
    P.write_bytes(FINAL.encode("utf-8"))
ok = build("-Dprofile=jit", "-Dwasm=true") and build(); sums, fails = runner()
print("== the fix as committed: builds %s" % ("ok" if ok else "FAILED")); print("   " + " | ".join(sums))
print("RUNNER_MUTATIONS_DONE")
