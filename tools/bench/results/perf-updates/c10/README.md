# C10: `Symbol()` has no description

Sources and outputs behind the C10 section of `doc/performance-updates.md`
("Out-of-spec behaviour: triage and fixes", C10).

| binary | built from | library on this machine |
|---|---|---|
| before the fix | `0a7e96742` (C9) | `out/perf-c9-build/jit/ch`, dylib `90fbd4d19f4f3861...` |
| fixed | the commit that adds C10 | `out/perf-c10-build/jit/ch`, dylib `ddd155f6adb18991...` |

Neither build is in the repository; rebuild from the commits named above to
reproduce an output. `-v8.txt` is V8's output (Node 26.5) of the same script.

## Behaviour

| File | What it shows |
|---|---|
| `symbol-description-fixed.txt`, `symbol-description-fixed-native.txt` | the verification pass's diagnosis probe (`../round3-probes/symbol-description.js`) on the fixed build, default and `-JsBuiltIn-`: identical line for line to `../round3-probes/symbol-description-v8.txt`, where the two outputs recorded before the fix differ on four lines |
| `run-on-node.js`, `symbol-description-test-v8.txt` | `test/es6/symbol-description.js` on V8. The script supplies `print` and `WScript.LoadScript(code, 'samethread')` (in ch it returns the global object of a new script context of the same runtime) on top of `vm`: `pass`, so every expectation of the test is V8's answer to the test's own code |
| `symbol-description-test-before-fix.txt` | the same test on the build before the fix: 30 of 77 checks fail |
| `cross-context-shapes.js` | a symbol of another script context of the same runtime, as a value and as the name of a property. In ch the second context is `WScript.LoadScript(code, 'samethread')`; in V8, `vm` |
| `cross-context-shapes-v8.txt`, `-unfixed.txt`, `-fixed.txt` | the same 17 shapes on V8, on the build before the fix (14 differ) and on the fixed build (none differ) |
| `cross-context-shapes-flag-on-symbol-object.txt`, `design-flag-on-symbol-object.py` | the other design, built for comparison: the flag on the symbol object, carried by the clone of a symbol value. Same-context behaviour is right; 6 of the 17 shapes differ from V8, all of them symbols that arrive as a property name only |

## Time travel

| File | What it shows |
|---|---|
| `ttd-symbol-record.txt`, `ttd-symbol-replay.txt`, `ttd-symbol-replay-from-event-2.txt` | `test/TTBasic/symbol.js` recorded and replayed on the frozen build (the same lines as its baselines) |
| `ttd-no-carry-record.txt`, `ttd-no-carry-replay.txt`, `ttd-no-carry-replay-from-event-2.txt` | the fix without the snapshot change (`TTSnapTypes.cpp` as before the fix), on an earlier version of the test: recording and a full replay are right, because the replayed `Symbol()` sets the flag again; a replay that starts from a snapshot rebuilds the records and loses it (`TTD assert failed: Telemetry messages differ`) |

## Checks

| File | What it shows |
|---|---|
| `mutate.py`, `mutations.txt` | six engine mutants, one build each: five caught by `test/es6/symbol-description.js` (30, 30, 19, 5 and 20 of 77 checks) and by the corrected `test/es7/symboldescription.js`; the sixth, the flag placed where it grows the record, fails to compile on the `static_assert` |
| `mutate-runner.py`, `mutations-runner.txt` | three of them through the in-tree runner on the `test` profile: `TTBasic`, `es6` and `es7` each fail entries; the fix restored passes all |
| `probe-vs-engine.sh`, `nodeapi-coerce-probe-fixed.log`, `nodeapi-coerce-probe-crossed.txt` | the Node-API coerce probe: `PASS (443/443)` on the fixed engine, test and jit profiles; the probe as it was fails there (`441/443`), and the new probe fails on the engine before the fix (`441/443`) |
| `debug-gate-first-run.txt` | the first run of the gates: the `debug-static` gate on an assertion of the fix that was too strict |
| `native-test-flake.txt` | the second run of the gates: the jit gate's one failing step is a native test that fails by chance on any build, measured on three |

## Receipts

In the parent directory: `ab-c10.txt` (whole micro suite, interleaved A/B of
the frozen C10 build against the frozen C9 build) and `smoke-c10.txt`
(`check_perf_smoke.py` A/B), taken in the same loaded-machine conditions as
C9's (`../aa-c9.txt` is the calibration). The readings that needed a closer
look:

| File | What it shows |
|---|---|
| `solo-moved.js`, `solo-moved.txt` | the operations 5% or more apart in the suite, alone in one file: `obj.hasOwn` is back at the round-4 reference's speed (C9 had it 6% slower); `Function.prototype.apply` and `Reflect.apply` with a three-element array are 8% faster in the C10 build |
| `apply-timeline.js`, `apply-timeline.txt` | `f3.apply(null, [1, 2, 3])` block by block on the reference, C9 and C10 builds: the difference holds in steady state |
| `pad-apply.py`, `pad-apply.txt` | the C10 sources with an irrelevant counter in a store function, built twice: neither reading moves back; and every symbol of the C9 and C10 libraries compared by size |
