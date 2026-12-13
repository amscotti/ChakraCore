#-------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
# Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
#-------------------------------------------------------------------------------------------------------
# Is the arr.map reading tied to where the code that follows JavascriptConversion.cpp is linked?
# Between the C10 and the C11 builds every function from JavascriptConversion::LongToDouble on, in
# that file and in every file linked after it, is 204 bytes earlier (nm -n on the two frozen
# libraries). This build is C11 plus a never-called function of exactly 204 bytes at the end of
# JavascriptConversion.cpp, so that the code linked after the file is at the addresses it has in
# the C10 build, while the functions inside the file are at their C11 addresses. The source is
# restored and the tree's build is made again in `finally`; its code sections are compared with
# the frozen C11 library afterwards.
import pathlib, subprocess, re, os
P = pathlib.Path("lib/Runtime/Language/JavascriptConversion.cpp")
with open(P, encoding="utf-8", newline="") as f: FINAL = f.read()
RX = re.compile(r"^\s+(\S+)\s+A=\s*([\d.]+) \(\+/- [\d.]+\)\s+B=\s*([\d.]+) \(\+/- [\d.]+\)\s+B/A=\s*[\d.]+\s+([+-][\d.]+)%", re.M)
OPS = ("arr.map.ints", "arr.map.objs", "ta.set.f64.from.i32.1m", "arr.forEach.ints")
def build():
    r = subprocess.run(["mise", "exec", "--", "zig", "build", "-Dprofile=jit", "-Dwasm=true"], capture_output=True, text=True, timeout=1800)
    return r.returncode == 0
def measure(a):
    r = subprocess.run(["python3", "tools/bench/ab.py", "--a", a, "--b", "out/jit/bin/ch", "--reps", "9", "out/perf/c11/solo-moved-c11.js"], capture_output=True, text=True, timeout=900)
    rows = {m.group(1): m.group(4) for m in RX.finditer(r.stdout)}
    assert len(rows) == 8, (r.returncode, r.stdout[-300:], r.stderr[-300:])
    return rows
def syms(path):
    out = subprocess.run(["nm", "-n", path], capture_output=True, text=True, timeout=120).stdout.split("\n")
    return [(int(l.split()[0], 16), l.split()[-1]) for l in out if re.match(r"[0-9a-f]{16} [Tt] ", l)]
def layout(lib):
    c10, c11, new = syms("out/perf-c10-build/jit/libChakraCore.dylib"), syms("out/perf-c11-build/jit/libChakraCore.dylib"), syms(lib)
    assert [n for _, n in c10] == [n for _, n in c11]
    d11, dn = dict((n, ad) for ad, n in c11), dict((n, ad) for ad, n in new)
    i = next(i for i, (_, n) in enumerate(c10) if n == "__ZN2Js20JavascriptConversion12LongToDoubleEl")
    after = c10[i:i + 400]
    probe = [(ad, n) for ad, n in new if "LayoutProbeNeverCalled" in n]
    nxt = sorted(ad for ad, _ in new if ad > probe[0][0])[1] if probe else None
    return ("the first 400 symbols from LongToDouble on: address minus the C10 build's, min %d, max %d; minus the C11 build's, min %d, max %d" % (
            min(dn[n] - ad for ad, n in after), max(dn[n] - ad for ad, n in after), min(dn[n] - d11[n] for ad, n in after), max(dn[n] - d11[n] for ad, n in after))
            + "; probe at 0x%x, %d bytes to the next symbol" % (probe[0][0], nxt - probe[0][0]))
try:
    probe = ('\n// never called: a layout experiment\nextern "C" __attribute__((used)) void LayoutProbeNeverCalled(volatile int* p, int k)\n{\n'
             + "".join("    p[%d] = %d;\n" % (i, i) for i in range(25)) + "    p[25] = k;\n}\n")
    with open(P, "w", encoding="utf-8", newline="") as f: f.write(FINAL + probe)
    ok = build()
    if ok: print("  layout: " + layout("out/jit/bin/libChakraCore.dylib"), flush=True)
    c10, c11 = measure("out/perf-c10-build/jit/ch"), measure("out/perf-c11-build/jit/ch")
    print("C11 + 204 bytes after the file (build %s) %s" % ("ok" if ok else "FAILED", " | ".join("%s: vs C10 %s, vs C11 %s" % (o.replace("ta.set.", "").replace(".1m", ""), c10.get(o, "?"), c11.get(o, "?")) for o in OPS)), flush=True)
finally:
    with open(P, "w", encoding="utf-8", newline="") as f: f.write(FINAL)
    try: os.remove("out/jit/bin/ch")
    except FileNotFoundError: pass
    print("restored: build", "ok" if build() else "FAILED", flush=True)
