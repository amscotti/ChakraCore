#-------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
# Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
#-------------------------------------------------------------------------------------------------------
# How wide is the placement effect that layout-a.py found? There: C11 plus 204 bytes of never-called
# code at the end of JavascriptConversion.cpp puts every function linked after the file at its C10
# address, and arr.map.ints reads as in the C10 build (4.1% slower than C11). Here the same with 212
# and with 220 bytes (204 + 8, 204 + 16), so that the code after the file is shifted by that much
# more than in the C10 build. pad-same-tu.txt has five more sizes, 1,200 to 4,800 bytes, all read
# like C11. Source restored and the tree's build made again in `finally`.
import pathlib, subprocess, re, os
P = pathlib.Path("lib/Runtime/Language/JavascriptConversion.cpp")
with open(P, encoding="utf-8", newline="") as f: FINAL = f.read()
RX = re.compile(r"^\s+(\S+)\s+A=\s*([\d.]+) \(\+/- [\d.]+\)\s+B=\s*([\d.]+) \(\+/- [\d.]+\)\s+B/A=\s*[\d.]+\s+([+-][\d.]+)%", re.M)
OPS = ("arr.map.ints", "arr.map.objs", "ta.set.f64.from.i32.1m", "arr.forEach.ints")
def build():
    return subprocess.run(["mise", "exec", "--", "zig", "build", "-Dprofile=jit", "-Dwasm=true"], capture_output=True, text=True, timeout=1800).returncode == 0
def measure(a):
    r = subprocess.run(["python3", "tools/bench/ab.py", "--a", a, "--b", "out/jit/bin/ch", "--reps", "9", "out/perf/c11/solo-moved-c11.js"], capture_output=True, text=True, timeout=900)
    rows = {m.group(1): m.group(4) for m in RX.finditer(r.stdout)}
    assert len(rows) == 8, (r.returncode, r.stdout[-300:], r.stderr[-300:])
    return rows
def later_shift(lib):
    def syms(path):
        out = subprocess.run(["nm", "-n", path], capture_output=True, text=True, timeout=120).stdout.split("\n")
        return [(int(l.split()[0], 16), l.split()[-1]) for l in out if re.match(r"[0-9a-f]{16} [Tt] ", l)]
    c11, new = syms("out/perf-c11-build/jit/libChakraCore.dylib"), syms(lib)
    d11, dn = dict((n, ad) for ad, n in c11), dict((n, ad) for ad, n in new)
    i = next(i for i, (_, n) in enumerate(c11) if n == "__ZN2Js17SimpleTypeHandlerILm6EEC1ERA6_KNS_24SimplePropertyDescriptorEN6Memory21_no_write_barrier_tagEhtt")
    return [dn[n] - d11[n] for _, n in c11[i:i + 2000]]
try:
    for nbytes in (212, 220):
        assert nbytes % 8 == 4
        probe = ('\n// never called: a layout experiment\nextern "C" __attribute__((used)) void LayoutProbeNeverCalled(volatile int* p, int k)\n{\n'
                 + "".join("    p[%d] = %d;\n" % (i, i) for i in range((nbytes - 4) // 8)) + "    p[%d] = k;\n}\n" % ((nbytes - 4) // 8))
        with open(P, "w", encoding="utf-8", newline="") as f: f.write(FINAL + probe)
        ok = build()
        sh = later_shift("out/jit/bin/libChakraCore.dylib") if ok else []
        c10, c11 = measure("out/perf-c10-build/jit/ch"), measure("out/perf-c11-build/jit/ch")
        print("C11 + %d bytes after the file (build %s; the first 2,000 symbols of the next file: address minus the C11 build's, min %d, max %d) %s" % (
            nbytes, "ok" if ok else "FAILED", min(sh), max(sh),
            " | ".join("%s: vs C10 %s, vs C11 %s" % (o.replace("ta.set.", "").replace(".1m", ""), c10.get(o, "?"), c11.get(o, "?")) for o in OPS)), flush=True)
finally:
    with open(P, "w", encoding="utf-8", newline="") as f: f.write(FINAL)
    try: os.remove("out/jit/bin/ch")
    except FileNotFoundError: pass
    print("restored: build", "ok" if build() else "FAILED", flush=True)
