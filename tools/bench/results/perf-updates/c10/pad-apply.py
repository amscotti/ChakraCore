#-------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
# Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
#-------------------------------------------------------------------------------------------------------
# Is the apply / hasOwnProperty reading of the C10 build tied to its logic or to its placement?
# The C10 sources plus an irrelevant volatile counter in a store function (not on those paths), built twice.
import pathlib, subprocess, re
SRC = pathlib.Path("lib/Runtime/Language/JavascriptOperators.cpp"); FINAL = open(SRC, encoding="utf-8", newline="").read()
anchor = "        bool receiverNonWritable = false;\n"
assert FINAL.count(anchor) == 1
RX = re.compile(r"^\s+(\S+)\s+A=\s*([\d.]+) \(\+/- [\d.]+\)\s+B=\s*([\d.]+) \(\+/- [\d.]+\)\s+B/A=\s*[\d.]+\s+([+-][\d.]+)%", re.M)
def build():
    b = subprocess.run(["mise", "exec", "--", "zig", "build", "-Dprofile=jit", "-Dwasm=true"], capture_output=True, text=True)
    return b.returncode == 0
def measure():
    out = {}
    for a, label in (("out/perf-round4-reference/jit/ch", "ref"), ("out/perf-c9-build/jit/ch", "c9")):
        r = subprocess.run(["python3", "tools/bench/ab.py", "--a", a, "--b", "out/jit/bin/ch", "--reps", "9", "out/perf/c10/solo-moved.js"], capture_output=True, text=True)
        for m in RX.finditer(r.stdout): out[(label, m.group(1))] = (m.group(2), m.group(3), m.group(4))
    return out
OPS = ("obj.hasOwn", "fn.apply.array.100k", "fn.reflect.apply.100k")
def run(label):
    d = measure()
    print("%-34s %s" % (label, " | ".join("%s: ref %s c9 %s" % (o.replace(".100k", ""), d[("ref", o)][2], d[("c9", o)][2]) for o in OPS)), flush=True)
    print("%-34s %s" % ("", " | ".join("%s: ms %s" % (o.replace(".100k", ""), d[("c9", o)][1]) for o in OPS)), flush=True)
try:
    for n in (1, 16):
        pad = "        { volatile int layoutProbe = 0; " + " ".join(["layoutProbe++;"] * n) + " }\n"
        SRC.write_bytes(FINAL.replace(anchor, anchor + pad).encode("utf-8"))
        ok = build()
        run("C10 + counter x%d (build %s)" % (n, "ok" if ok else "FAILED"))
        if not ok: break
finally:
    SRC.write_bytes(FINAL.encode("utf-8"))
print("restored: build", "ok" if build() else "FAILED", flush=True)
