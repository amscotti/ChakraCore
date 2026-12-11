# C12: a SharedArrayBuffer takes the prototype of its constructor's realm

Sources and outputs behind the C12 section of `doc/performance-updates.md`
("Out-of-spec behaviour: triage and fixes", C12).

| binary | built from | library on this machine |
|---|---|---|
| before the fix | `7dab05dad` (C11) | `out/perf-c11-build/jit/ch`, dylib `3848aa3b8764aba2...` |
| fixed | the commit that adds C12 | `out/perf-c12-build/jit/ch`, dylib `f1df07d9b50a3202...` |

Neither build is in the repository; rebuild from the commits named above to
reproduce an output. `-v8.txt` is V8's output (Node 26.5) of the same script,
through `../c10/run-on-node.js`, whose `WScript.LoadScript` makes a realm as
the engine's does. Every probe prints `<label> -> <result>`; a line is
compared by its result.

| File | What it shows |
|---|---|
| `sab-proto-from-ctor.js` (`-v8`, `-before`, `-after`) | a SharedArrayBuffer made with a newTarget of another script context: with `prototype` `null`, `5`, `undefined`, an object of either realm; the other realm's `SharedArrayBuffer` as the newTarget; a bound function; a Proxy of a foreign function; the growable form; the same-realm shapes; the same three shapes with `ArrayBuffer` for comparison. 16 lines; 6 differ from V8 before the fix, none after |
| `crossRealmSemantics-test-before.txt`, `crossRealmSemantics-test-fixed.txt` | `test/es6/crossRealmSemantics.js` with the SharedArrayBuffer assertions, on both builds, in the default configuration and with the full JIT forced: 3 of 8 subtests fail before the fix, `pass` after |
| `test262-file.txt` | `SharedArrayBuffer/proto-from-ctor-realm.js` run alone: both scenarios fail before the fix and pass on the fixed build |
| `mutate.py`, `mutations.txt` | three engine mutants, one build each, with the in-tree test, the Test262 file and the probe run on each |
| `iterator-proto-realm.js` (`-v8`, `-c12`) | found while listing the other constructors that read `newTarget.prototype` themselves: the abstract `Iterator` constructor with a newTarget of another realm, directly, bound and proxied. 9 lines; 2 differ from V8 on the C12 build: a Proxy of a foreign function gives this realm's `Iterator.prototype`. Fixed as C13 |

## Performance

| File | What it shows |
|---|---|
| `../ab-c12.txt`, `../smoke-c12.txt` | the whole-suite micro A/B of the frozen C12 build against the frozen C11 build (first run) and the smoke A/B |
| `../ab-c12-second.txt` | the whole-suite A/B a second time: in the first run three Map / Set operations read 8% to 15% slower in the C12 build |
| `solo-mapset.js`, `solo-mapset.txt` | those three operations, three more of their family and four controls, alone in one file (`ab.py --reps 11`): C11 against C12 twice, each against itself |
| `solo-mapset2.js`, `solo-mapset2.txt` | the whole Map / Set section of the suite's `60_misc.js`, verbatim and in its order, alone in one file |
| `solo-regexp.js`, `solo-regexp.txt` | the RegExp section of the suite's `60_misc.js`, its text built with the same draws and its benches verbatim, alone in one file: `re.exec.literal.global` reads 1% to 2% slower in the C12 build, where the whole suite reads 3.3% |
| `layout.py`, `layout.txt` | the C11 sources with a never-called function of exactly 88 bytes after `SharedArrayBuffer::NewInstance`, which puts the code after it at its C12 addresses: `re.exec.literal.global` reads like the C12 build |
| `../ab-c11-retaken.txt` | C11's whole-suite A/B taken a second time, without the orphaned probe process that had used one core during the first |

`str.slice.parts` and `arr.some.objs` in `solo-mapset.txt` build their data with the suite's
seeds; the object array is built without the number arrays that precede it in
`50_array.js`, so its values differ and its shape does not.
