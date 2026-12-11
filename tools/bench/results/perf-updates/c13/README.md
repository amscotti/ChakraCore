# C13: the Iterator constructor takes the realm of a proxied newTarget from its target

Sources and outputs behind the C13 section of `doc/performance-updates.md`
("Out-of-spec behaviour: triage and fixes", C13).

| binary | built from | library on this machine |
|---|---|---|
| before the fix | `e7a93f3a8` (C12) | `out/perf-c12-build/jit/ch`, dylib `f1df07d9b50a3202...` |
| fixed | the commit that adds C13 | `out/perf-c13-build/jit/ch`, dylib `927d7db38141bdb2...` |

Neither build is in the repository; rebuild from the commits named above to
reproduce an output. `-v8.txt` is V8's output (Node 26.5) of the same script,
through `../c10/run-on-node.js`, whose `WScript.LoadScript` makes a realm as
the engine's does. Every probe prints `<label> -> <result>`; a line is
compared by its result.

| File | What it shows |
|---|---|
| `iterator-proto-realm.js` (`-v8`, `-before`, `-after`) | an object made by the abstract `Iterator` constructor with a newTarget of another script context: directly, with `prototype` `false`, `null` or an object of this realm; through a Proxy; through a bound function of the other realm, one made with this realm's `bind`, and a Proxy of one; a revoked Proxy; the same-realm shapes. 10 lines; 3 differ from V8 before the fix (the three through a Proxy or through a bound function made here), none after. The same probe with nine lines is in `../c12/`, where it was first run |
| `crossRealmSemantics-test-before.txt`, `crossRealmSemantics-test-fixed.txt` | `test/es6/crossRealmSemantics.js` with the Iterator assertions, on both builds, in the default configuration and with the full JIT forced: 1 of 8 subtests fail before the fix, `pass` after |
| `mutate.py`, `mutations.txt` | two engine mutants, one build each, with the in-tree test and the probe run on each |

No Test262 test reaches the shape.

## Performance

| File | What it shows |
|---|---|
| `../ab-c13.txt`, `../smoke-c13.txt` | the whole-suite micro A/B of the frozen C13 build against the frozen C12 build, and the smoke A/B |
| `solo-moved.js`, `solo-moved.txt` | the operations of the A/B that take a tenth of a millisecond or more and read 3% or more apart, alone in one file with a control (`ab.py --reps 11`): C12 against C13 twice, each against itself |

Between the two libraries no function moved (0 of 33,477 symbols), so the
movers of the suite are read against the runs of one binary against itself.
