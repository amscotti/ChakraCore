#-------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
# Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
#-------------------------------------------------------------------------------------------------------
# Layout lottery test for the C9 build: the final sources, plus an irrelevant volatile counter in a store
# function. The logic is unchanged; only the code's size and placement move. Measures the operations
# that read slower in the per-change A/B, and typeof.
import pathlib, subprocess, re, hashlib
SRC = pathlib.Path("lib/Runtime/Language/JavascriptOperators.cpp"); FINAL = pathlib.Path("out/perf/c9/JavascriptOperators.cpp.c9final").read_text(encoding="utf-8")
assert SRC.read_text(encoding="utf-8") == FINAL, "the tree is not at the saved final form"
anchor = "        bool receiverNonWritable = false;\n"
assert FINAL.count(anchor) == 1
RX = re.compile(r"^\s+(\S+)\s+A=\s*([\d.]+) \(\+/- [\d.]+\)\s+B=\s*([\d.]+) \(\+/- [\d.]+\)\s+B/A=\s*[\d.]+\s+([+-][\d.]+)%", re.M)
def sha():
    return hashlib.sha256(pathlib.Path("out/jit/bin/libChakraCore.dylib").read_bytes()).hexdigest()[:16]
def measure():
    out = {}
    for f in ("out/perf/c9/solo-stores.js", "out/perf/c9/typeof-only.js"):
        r = subprocess.run(["python3", "tools/bench/ab.py", "--a", "out/perf-round4-reference/jit/ch", "--b", "out/jit/bin/ch", "--reps", "7", f], capture_output=True, text=True)
        for m in RX.finditer(r.stdout): out[m.group(1)] = m.group(4)
    return out
OPS = ("obj.read.proto-chain", "obj.write.keyed", "obj.hasOwn", "obj.json.roundtrip.small", "obj.defineprop", "typeof.mixed.1e6")
def run(label):
    d = measure()
    print("%-52s %s" % (label, " | ".join("%s %s" % (n.replace("obj.", "").replace(".1e6", ""), d.get(n, "?")) for n in OPS)), flush=True)
print("Columns: B/A of the build against out/perf-round4-reference/jit/ch, ab.py --reps 7, one file per family (out/perf/c9/solo-stores.js, out/perf/c9/typeof-only.js).")
run("C9 as committed (dylib %s)" % sha())
pads = {1: 1, 4: 4, 16: 16, 64: 64}
for n, count in pads.items():
    pad = "        { volatile int layoutProbe = 0; " + " ".join(["layoutProbe++;"] * count) + " }\n"
    SRC.write_text(FINAL.replace(anchor, anchor + pad), encoding="utf-8", newline="")
    b = subprocess.run(["mise", "exec", "--", "zig", "build", "-Dprofile=jit", "-Dwasm=true"], capture_output=True, text=True)
    if b.returncode != 0:
        print("pad %d: BUILD FAILED %s" % (count, b.stderr[-300:]), flush=True); continue
    t = subprocess.run(["out/jit/bin/ch", "test/typedarray/set-through-prototype-chain.js"], capture_output=True, text=True)
    run("C9 + an irrelevant volatile counter, %d increment(s) (dylib %s, test %s)" % (count, sha(), t.stdout.strip()[:4]))
SRC.write_text(FINAL, encoding="utf-8", newline="")
b = subprocess.run(["mise", "exec", "--", "zig", "build", "-Dprofile=jit", "-Dwasm=true"], capture_output=True, text=True)
print("restored: build %s, dylib %s" % ("ok" if b.returncode == 0 else "FAILED", sha()), flush=True)
print("PAD_DONE")
