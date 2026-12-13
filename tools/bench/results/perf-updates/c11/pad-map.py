#-------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
# Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
#-------------------------------------------------------------------------------------------------------
# Is the arr.map reading of the C11 build tied to its logic or to its placement? The C11 sources plus
# an irrelevant volatile counter in a store function (not on the map path), built twice.
import pathlib, subprocess, re
SRC = pathlib.Path("lib/Runtime/Language/JavascriptOperators.cpp"); FINAL = open(SRC, encoding="utf-8", newline="").read()
anchor = "        bool receiverNonWritable = false;\n"; assert FINAL.count(anchor) == 1
RX = re.compile(r"^\s+(\S+)\s+A=\s*([\d.]+) \(\+/- [\d.]+\)\s+B=\s*([\d.]+) \(\+/- [\d.]+\)\s+B/A=\s*[\d.]+\s+([+-][\d.]+)%", re.M)
OPS = ("ta.set.f64.from.i32.1m", "arr.map.ints", "arr.map.objs", "arr.forEach.ints")
def build(): return subprocess.run(["mise", "exec", "--", "zig", "build", "-Dprofile=jit", "-Dwasm=true"], capture_output=True, text=True).returncode == 0
def measure(a):
    r = subprocess.run(["python3", "tools/bench/ab.py", "--a", a, "--b", "out/jit/bin/ch", "--reps", "9", "out/perf/c11/solo-moved-c11.js"], capture_output=True, text=True)
    return {m.group(1): m.group(4) for m in RX.finditer(r.stdout)}
def run(label):
    c10, c11 = measure("out/perf-c10-build/jit/ch"), measure("out/perf-c11-build/jit/ch")
    print("%-30s %s" % (label, " | ".join("%s: vs C10 %s, vs C11 %s" % (o.replace("ta.set.", "").replace(".1m", ""), c10.get(o, "?"), c11.get(o, "?")) for o in OPS)), flush=True)
try:
    for n in (1, 16):
        pad = "        { volatile int layoutProbe = 0; " + " ".join(["layoutProbe++;"] * n) + " }\n"
        with open(SRC, "w", encoding="utf-8", newline="") as f: f.write(FINAL.replace(anchor, anchor + pad))
        run("C11 + counter x%d (build %s)" % (n, "ok" if build() else "FAILED"))
finally:
    with open(SRC, "w", encoding="utf-8", newline="") as f: f.write(FINAL)
import os
try: os.remove("out/jit/bin/ch")
except FileNotFoundError: pass
print("restored: build", "ok" if build() else "FAILED", flush=True)
