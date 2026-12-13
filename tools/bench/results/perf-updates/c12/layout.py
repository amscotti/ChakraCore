#-------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
# Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
#-------------------------------------------------------------------------------------------------------
# Is the small, stable difference in re.exec.literal.global between the C11 and the C12 build tied to
# where the code that follows SharedArrayBuffer::NewInstance is linked? Between the two libraries every
# function from SharedArrayBuffer::EntryGetterByteLength on is 88 bytes later in the C12 one (nm -n on
# the two frozen libraries): the fix added 88 bytes to NewInstance. This build is the C11 sources plus
# a never-called function of exactly 88 bytes after NewInstance, so that the code after it is at the
# addresses it has in the C12 build. The C12 sources are in the working tree; they are put back and the
# tree's build is made again in `finally`; its code sections are compared with the frozen C12 build.
import pathlib, subprocess, re, os
P = pathlib.Path("lib/Runtime/Library/SharedArrayBuffer.cpp")
with open(P, encoding="utf-8", newline="") as f: WORK = f.read()
BASE = subprocess.run(["git", "show", "HEAD:" + str(P)], capture_output=True, text=True, timeout=60).stdout
assert BASE != WORK and "else if (isCtorSuperCall)" in WORK and "else if (isCtorSuperCall)" not in BASE
anchor = "    // SharedArrayBuffer.prototype.byteLength\n"; assert BASE.count(anchor) == 1
RX = re.compile(r"^\s+(\S+)\s+A=\s*([\d.]+) \(\+/- [\d.]+\)\s+B=\s*([\d.]+) \(\+/- [\d.]+\)\s+B/A=\s*[\d.]+\s+([+-][\d.]+)%", re.M)
OPS = ("re.exec.literal.global", "map.get.str.hit", "set.has.str.hit", "map.get.str.miss")
def build(): return subprocess.run(["mise", "exec", "--", "zig", "build", "-Dprofile=jit", "-Dwasm=true"], capture_output=True, text=True, timeout=1800).returncode == 0
def measure(a, f):
    r = subprocess.run(["python3", "tools/bench/ab.py", "--a", a, "--b", "out/jit/bin/ch", "--reps", "9", f], capture_output=True, text=True, timeout=900)
    rows = {m.group(1): m.group(4) for m in RX.finditer(r.stdout)}
    assert len(rows) >= 6, (r.returncode, r.stdout[-300:], r.stderr[-300:])
    return rows
def syms(path):
    out = subprocess.run(["nm", "-n", path], capture_output=True, text=True, timeout=120).stdout.split("\n")
    return [(int(l.split()[0], 16), l.split()[-1]) for l in out if re.match(r"[0-9a-f]{16} [Tt] ", l)]
def layout(lib):
    c12, new = syms("out/perf-c12-build/jit/libChakraCore.dylib"), syms(lib)
    i = next(i for i, (_, n) in enumerate(c12) if "17SharedArrayBuffer21EntryGetterByteLengthE" in n)
    d12, dn = dict((n, ad) for ad, n in c12), dict((n, ad) for ad, n in new)
    return "the first 2,000 symbols from EntryGetterByteLength on: address minus the C12 build's, min %d, max %d" % (min(dn[n] - ad for ad, n in c12[i:i + 2000]), max(dn[n] - ad for ad, n in c12[i:i + 2000]))
try:
    probe = ('\nextern "C" __attribute__((used)) void LayoutProbeNeverCalled(volatile int* p, int k)\n{\n'
             + "".join("    p[%d] = %d;\n" % (i, i) for i in range(10)) + "    p[10] = k;\n    p[11] = k;\n}\n")
    with open(P, "w", encoding="utf-8", newline="") as f: f.write(BASE.replace(anchor, probe + "\n" + anchor))
    ok = build()
    print("C11 + 88 bytes of never-called code after NewInstance (build %s): %s" % ("ok" if ok else "FAILED", layout("out/jit/bin/libChakraCore.dylib") if ok else ""), flush=True)
    c11, c12 = measure("out/perf-c11-build/jit/ch", "out/perf/c12/solo-regexp.js"), measure("out/perf-c12-build/jit/ch", "out/perf/c12/solo-regexp.js")
    c11b, c12b = measure("out/perf-c11-build/jit/ch", "out/perf/c12/solo-mapset2.js"), measure("out/perf-c12-build/jit/ch", "out/perf/c12/solo-mapset2.js")
    print("   re.exec.literal.global: vs C11 %s, vs C12 %s" % (c11.get("re.exec.literal.global"), c12.get("re.exec.literal.global")))
    for o in OPS[1:]: print("   %-20s vs C11 %s, vs C12 %s" % (o, c11b.get(o), c12b.get(o)), flush=True)
finally:
    with open(P, "w", encoding="utf-8", newline="") as f: f.write(WORK)
    try: os.remove("out/jit/bin/ch")
    except FileNotFoundError: pass
    print("restored: build", "ok" if build() else "FAILED", flush=True)
