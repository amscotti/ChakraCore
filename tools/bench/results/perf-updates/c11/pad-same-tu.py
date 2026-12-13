#-------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
# Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
#-------------------------------------------------------------------------------------------------------
# Is the arr.map reading of the C11 build a placement effect of the code that follows the two
# deleted cases? The C11 sources plus a never-called function in the same translation unit
# (JavascriptConversion.cpp), so that the code after it moves by the function's size. Built at
# several sizes; the source is restored afterwards.
import pathlib, subprocess, re, os
P = pathlib.Path("lib/Runtime/Language/JavascriptConversion.cpp"); FINAL = open(P, encoding="utf-8", newline="").read()
RX = re.compile(r"^\s+(\S+)\s+A=\s*([\d.]+) \(\+/- [\d.]+\)\s+B=\s*([\d.]+) \(\+/- [\d.]+\)\s+B/A=\s*[\d.]+\s+([+-][\d.]+)%", re.M)
OPS = ("arr.map.ints", "arr.map.objs", "ta.set.f64.from.i32.1m", "arr.forEach.ints")
def build(): return subprocess.run(["mise", "exec", "--", "zig", "build", "-Dprofile=jit", "-Dwasm=true"], capture_output=True, text=True).returncode == 0
def measure(a):
    r = subprocess.run(["python3", "tools/bench/ab.py", "--a", a, "--b", "out/jit/bin/ch", "--reps", "9", "out/perf/c11/solo-moved-c11.js"], capture_output=True, text=True)
    return {m.group(1): m.group(4) for m in RX.finditer(r.stdout)}
def run(label):
    c10, c11 = measure("out/perf-c10-build/jit/ch"), measure("out/perf-c11-build/jit/ch")
    print("%-36s %s" % (label, " | ".join("%s: vs C10 %s, vs C11 %s" % (o.replace("ta.set.", "").replace(".1m", ""), c10.get(o, "?"), c11.get(o, "?")) for o in OPS)), flush=True)
def sym_sizes():
    out = subprocess.run(["nm", "-n", "out/jit/bin/libChakraCore.dylib"], capture_output=True, text=True).stdout.split("\n")
    syms = [(int(l.split()[0], 16), l.split()[-1]) for l in out if re.match(r"[0-9a-f]{16} [Tt] ", l)]
    want = [s for s in syms if "LayoutProbeNeverCalled" in s[1] or "8ToPrimitiveILNS_13JavascriptHint" in s[1] or "8ToStringEPNS_3VarEPNS_13ScriptContextE" in s[1]]
    return [(n.split("::")[-1][:40], next((a2 for a2, n2 in syms if a2 > a) , 0) - a) for a, n in want]
try:
    for k in (150, 250, 350, 450, 600):
        probe = ("\n// never called: a layout experiment\nextern \"C\" __attribute__((used)) void LayoutProbeNeverCalled(volatile int* p)\n{\n" + "".join("    p[%d] = %d;\n" % (i, i) for i in range(k)) + "}\n")
        with open(P, "w", encoding="utf-8", newline="") as f: f.write(FINAL + probe)
        run("C11 + probe of %d stores (build %s)" % (k, "ok" if build() else "FAILED"))
        print("      sizes in bytes:", sym_sizes(), flush=True)
finally:
    with open(P, "w", encoding="utf-8", newline="") as f: f.write(FINAL)
try: os.remove("out/jit/bin/ch")
except FileNotFoundError: pass
print("restored: build", "ok" if build() else "FAILED", flush=True)
