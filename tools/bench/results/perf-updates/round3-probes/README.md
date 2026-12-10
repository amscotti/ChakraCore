# Round 3 probes: sources and outputs

Small scripts behind the measurements in `doc/performance-updates.md` for
round 3 ("Round 3, continued", change 8, C8) and the conformance fixes. Each
output file is named `<probe>-<binary>-<configuration>.txt`:

| binary | built from | library on this machine |
|---|---|---|
| `reference` | `879b1fcb6`, the round-3 reference | `out/perf-round3-reference/jit/ch`, dylib `0b9610b7cd8dbc6a3...` |
| `final` | the commit that adds C8 (`conformance,array: spreading an Array ...`) | `out/jit/bin/ch`, dylib `bc0e28680b28e617...` |

`configuration` is `bundle` (the default library, with JS-source built-ins)
or `native` (`-JsBuiltIn-`). The two builds are not in the repository; rebuild
them from the commits named above to reproduce an output. Every timing probe
prints its own unit; all take the best of several repetitions.

| Probe | What it shows |
|---|---|
| `setarray.js` | `%TypedArray%.prototype.set` and the constructor with Array sources of six shapes, per element (change 8) |
| `allholes.js` | the same for sources made of holes, at a resolution the timer can resolve (change 8) |
| `iter2.js` | cost of one array-iterator `next()`, exhausted and live, against ordinary builtin calls |
| `from.js` | `Array.from`, `Int32Array.from`, a `for…of` loop and the bare iterator protocol, per element |
| `spin3.js` | one construct per run (`-args a c d g -endargs`): the array iterator's `next`, a builtin that does not allocate, `Object.create`, the string iterator's `next` |
| `whatnext.js` | what `Array.prototype.values().next` prints as, and what it owns |
| `inventory.js` | own property names of the builtins, to diff the two configurations |
| `spreadguard.js` | spreading an array whose iterator method is another function (C8) |
| `iterdetached.js` | `next()` on a detached or out-of-bounds typed array, and related edge cases (checked, conformant) |
| `isinstcache.js` | `instanceof` results around prototype-chain changes, on the path that uses the inline cache |
| `symbol-description.js` | `Symbol().description` against `Symbol("").description` (an open conformance item) |
| `typed-array-prototype-chain-set.js` | storing a canonical numeric index on an object whose prototype chain holds a typed array (an open conformance item) |
| `isinst_receipt.lldb`, `isinst_receipt.py` | LLDB: breakpoint on `OP_IsInst` inside a JIT-compiled loop that only calls an array iterator's `next`; prints what the debugger sees |

For the functional probes, `<probe>-v8.txt` is V8's output (Node 26.5) of the same script, for comparison.

Run the LLDB receipt from the repository root:

    lldb --batch -s tools/bench/results/perf-updates/round3-probes/isinst_receipt.lldb -- <ch> -forceNative -off:simpleJit -bgJitDelay:0 tools/bench/results/perf-updates/round3-probes/spin3.js -args a -endargs

The two regression tests added after C8 (`test/es6/regex-symbol-dispatch.js`
and `test/Strings/string-object-delete.js`) were run on a build of `5ef680c63`
(before the conformance fixes; `out/perf-conformance/jit/ch`, dylib
`916e103cbfcb77b8e...`): they fail there, 39 of 228 and 16 of 48 checks, and
pass on `reference`, `final` and V8.
