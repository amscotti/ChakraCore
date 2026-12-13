#-------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
# Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
#-------------------------------------------------------------------------------------------------------
# Mutation check of the Symbol().description fix. One build per mutant; the sources are restored after each.
import pathlib, subprocess, sys, time, re
F = {k: pathlib.Path(p) for k, p in {"sym": "lib/Runtime/Library/JavascriptSymbol.cpp", "rec": "lib/Runtime/Base/PropertyRecord.h"}.items()}
FINAL = {k: open(p, encoding="utf-8", newline="").read() for k, p in F.items()}
def build():
    b = subprocess.run(["mise", "exec", "--", "zig", "build", "-Dprofile=jit", "-Dwasm=true"], capture_output=True, text=True)
    if b.returncode != 0:
        err = [l.strip() for l in (b.stderr + b.stdout).split("\n") if "error:" in l][:1]
        return "BUILD FAILED " + (" | ".join(err))[:230]
    return "build ok"
def run(args):
    r = subprocess.run(["out/jit/bin/ch"] + args, capture_output=True, text=True); return r.stdout + r.stderr
def ttd():
    import tempfile, shutil
    d = tempfile.mkdtemp(prefix="ttd-mut-"); out = []
    try:
        run(["-TTRecord=symbolTest", "-TTSnapInterval=0", "test/TTBasic/symbol.js"])
        a = run(["-TTReplay=symbolTest", "test/TTBasic/ttdSentinal.js"]); b = run(["-TTReplay=symbolTest", "-TTDStartEvent=2", "test/TTBasic/ttdSentinal.js"])
        for name, t in (("replay", a), ("replay from event 2", b)):
            out.append("%s %s" % (name, "assert failed" if "TTD assert failed" in t else "no assert"))
    finally: shutil.rmtree(d, ignore_errors=True)
    return "; ".join(out)
def measure(label):
    t0 = time.time(); b = build()
    if b != "build ok": print("%-46s %s" % (label, b), flush=True); return
    new = run(["test/es6/symbol-description.js"]); old = run(["test/es7/symboldescription.js", "-args", "summary", "-endargs"])
    m = re.search(r"Error: (\d+) of (\d+) checks failed", new)
    print("%-46s build ok (%d s) | new test: %s | es7 test: %s | TTD: %s" % (label, time.time() - t0, ("fails %s of %s" % (m.group(1), m.group(2))) if m else new.strip()[:20], "FAILED" if ("failed: 1" in old or "threw" in old) else "pass", ttd()), flush=True)
S = FINAL["sym"]
mutants = [
 ("M1 Symbol() does not set the flag", "sym", "        symbol->GetValue()->SetNoDescription();\n", ""),
 ("M2 the getter ignores the flag", "sym", "        if (val->HasNoDescription())\n", "        if (false)\n"),
 ("M3 Symbol('') is marked as having no description too", "sym",
  "            return scriptContext->GetLibrary()->CreateSymbol(JavascriptConversion::ToString(args[1], scriptContext));\n",
  "            JavascriptSymbol* withText = scriptContext->GetLibrary()->CreateSymbol(JavascriptConversion::ToString(args[1], scriptContext));\n            if (withText->GetValue()->GetLength() == 0) withText->GetValue()->SetNoDescription();\n            return withText;\n"),
 ("M4 a missing argument counts, Symbol(undefined) does not", "sym",
  "        if (args.Info.Count > 1 && !JavascriptOperators::IsUndefined(args[1]))\n", "        if (args.Info.Count > 1)\n"),
 ("M5 the getter returns undefined for every empty description", "sym",
  "        if (val->HasNoDescription())\n", "        if (val->GetLength() == 0)\n"),
 ("M6 the flag placed after byteCount (the record grows)", "rec",
  "        mutable Field(bool) noDescription;\n        // Have the length before the buffer so that the buffer would have a BSTR format\n        Field(DWORD) byteCount;\n",
  "        // Have the length before the buffer so that the buffer would have a BSTR format\n        Field(DWORD) byteCount;\n        mutable Field(bool) noDescription;\n"),
]
only = set(sys.argv[1:])
for name, f, old, new in mutants:
    if only and name.split()[0] not in only: continue
    assert FINAL[f].count(old) == 1, name
    F[f].write_bytes(FINAL[f].replace(old, new).encode("utf-8"))
    measure(name)
    F[f].write_bytes(FINAL[f].encode("utf-8"))
print("restored:", measure("the fix as committed"), flush=True)
print("MUTATIONS_DONE")
