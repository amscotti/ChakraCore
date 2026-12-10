# C9: a store that reaches a typed array through an object's prototype chain

Sources and outputs behind the C9 section of `doc/performance-updates.md`
("Out-of-spec behaviour: triage and fixes", C9) and its receipts.

| binary | built from | library on this machine |
|---|---|---|
| the build before the fix | `bbc0c3c19` and the commits after it up to `3d8670955` (no engine change among them) | `out/perf-round4-reference/jit/ch`, dylib `bc0e28680b28e617...` |
| fixed | the commit that adds C9 | a frozen copy, `out/perf-c9-build/jit/ch`: dylib `90fbd4d19f4f3861...`, code sections `3466c6b780a46ef2...` |

The two builds are not in the repository; rebuild them from the commits named
above to reproduce an output. `-v8.txt` is V8's output (Node 26.5) of the same
script.

The library that ran the gates and Test262 for C9 had sha256
`a907e044d99806f5...` and was not copied; it was replaced by a relink of the
same objects. A relink changes only the `LC_UUID` and the code signature, so
the frozen copy has the same code sections and a different file hash
(`relink-check.txt`).

## Behaviour

| Probe | What it shows |
|---|---|
| `store-shapes.js` | 45 shapes of a store that reaches a typed array through a prototype chain: element, property, `Reflect.set`, a proxy, an array receiver, strict mode, a detached buffer, a view out of bounds, an accessor or non-writable data beyond the typed array. 29 of 45 differed from V8 before the fix; none after |
| `cached-store-shapes.js` | the same store when the key reaches the cached property store (a key whose literal the function also uses as a property name, a `for…in` key, a proxy in front of the typed array). Prints `label: value` |
| `same-receiver-shapes.js` | `Reflect.set(object, key, value, typedArray)`: the typed array is the receiver, its own store runs and converts the value once. These shapes caught the first version of the fix |
| `primitive-receiver-shapes.js` | a typed array behind `Number.prototype` or `String.prototype`, and a store on a primitive |
| `immutable-view-shapes.js` | an immutable view in the chain fails the store. V8 has no immutable buffers, so `-v8.txt` only records that; the expected results are the proposal's text |

`<probe>-unfixed.txt` is the build before the fix, `<probe>-fixed.txt` the
frozen copy. The regression test `test/typedarray/set-through-prototype-chain.js`
carries the same cases with their expectations; `mutations-c9.txt` is the
output of its mutation check.

## Layout experiments

The fix removes a check that ran on every property store, so keyed stores and
the `lastIndex` write of a global `exec` got faster. Two operations in code the
fix does not touch moved with the placement of the added code, so equivalent
arrangements of the same logic were measured and one was chosen.

| File | What it is |
|---|---|
| `layout-tickets.txt` | every placement measured, with its readings: `typeof.mixed.1e6`, `ta.includes.i32.*`, `obj.write.keyed`, `re.exec.literal.global` |
| `k.py` | the script that wrote, built and measured the `K` arrangements and restored the sources |
| `pad2.py`, `pad2.txt` | the committed sources plus an irrelevant volatile counter in a store function, built four times: is a reading tied to the logic or to the placement? |
| `typeof-only.js`, `solo-includes200.js` | one operation per file, so that the suite's other operations do not set the JIT state (`ab.py --only` filters what is printed, not what is run) |
| `solo-stores.js`, `solo-untouched.js`, `solo-json.js` | the store family, and operations that read differently in the whole-suite A/B, each alone in a file |
| `json-roundtrip-timeline.js`, `solo-stores-timeline.js`, `json-roundtrip-timeline.txt` | `obj.json.roundtrip.small` block by block in both builds: level, where the suite read +19% once and 0% the next time |
| `mutate2.py` | the mutation check: ten builds, each with one branch of the fix disabled |
| `includes-loop/reference.txt`, `includes-loop/f3-build.txt` | the instructions of the `includes` scan loop (`otool -tV`) in the build before the fix and in an arrangement that runs it 2.7x slower: 88 instructions in each, identical when addresses are ignored, functions 512 bytes apart |
| `codehash.py`, `relink-check.txt` | sha256 over the code and data sections of a Mach-O file, and the two relinks it was written for |

## Receipts

In the parent directory: `ab-c9-gated-link.txt` and `ab-c9-final.txt` (whole
micro suite, interleaved A/B, on the gated link and on the frozen relink),
`aa-c9.txt` (the reference binary against itself, same conditions) and
`smoke-c9-final.txt` (`check_perf_smoke.py` A/B). They were taken while a
backup loaded the machine, which is not the quiet-machine condition of the
earlier receipts; read them with `aa-c9.txt`.
