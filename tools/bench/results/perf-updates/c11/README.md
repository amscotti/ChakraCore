# C11: a Symbol wrapper is converted like any other object

Sources and outputs behind the C11 section of `doc/performance-updates.md`
("Out-of-spec behaviour: triage and fixes", C11).

| binary | built from | library on this machine |
|---|---|---|
| before the fix | `096b4efc8` (C10) | `out/perf-c10-build/jit/ch`, dylib `ddd155f6adb18991...` |
| the first engine, with only the `ToString` shortcut removed | never committed, and its frozen copy was replaced by the final one | its gates are kept in `out/perf/gates-c11-first-run/` and `out/perf/gates-c11-first-engine/`; what it still got wrong is in `proxy-prototype-before.txt` (the same lines) |
| fixed | the commit that adds C11 | `out/perf-c11-build/jit/ch`, dylib `3848aa3b8764aba2...` |

Neither build is in the repository; rebuild from the commits named above to
reproduce an output. `-v8.txt` is V8's output (Node 26.5) of the same script.
Every probe prints `<label> -> <result>`; a line is compared by its result.

## Behaviour

| Probe (each with `-v8`, `-before`, `-after`) | Lines | Differ from V8 before the fix | after |
|---|---:|---:|---:|
| `stock-wrapper.js`: the default configuration in a fresh process. `String()`, a template literal, `join`, `new Error`, arithmetic, equality and keys of a wrapper | 21 | 7 | 0 |
| `proxy-prototype.js`: a wrapper whose own prototype is a Proxy that hands `toString` and `valueOf` out from its `get` trap, so that nothing ever receives a property with one of those names | 8 | 8 | 0 |
| `own-prototype-fresh-process.js`: a wrapper whose own prototype is an object literal with `toString` and `valueOf` | 6 | 1 | 0 |
| `own-prototype-and-deletions.js`: more of the same, after `@@toPrimitive` was deleted and restored | 16 | 4 | 0 |
| `deletions-one-at-a-time.js`: `@@toPrimitive`, then `toString`, then `valueOf` deleted from `Symbol.prototype` | 9 | 2 | 0 |
| `deletions-valueOf-fresh-process.js`, `deletions-toString-fresh-process.js`: two of those deletions, each in a process of its own | 10 | 1 | 0 |

Every line that differed is a conversion of a wrapper to a primitive. The
`proxy-prototype` lines are what the first engine (only `ToString` fixed)
still got wrong, and what told that the shortcut in `ToPrimitive` had to go
too: it unwrapped a wrapper to its symbol unless a side-effect flag was set,
and the flag is set only by the *definition* of a property named `toString`,
`valueOf` or `@@toPrimitive`.

## What is still wrong, and why it is not part of C11

| Probe (each with `-v8`, `-before`, `-after`) | Lines | Differ from V8 before the fix | after |
|---|---:|---:|---:|
| `wrappers-through-a-proxy.js`: fresh process; a wrapper of each kind whose own prototype is a Proxy handing out `toString` and `valueOf` from its `get` trap; a Date with such a prototype | 33 | 21 (Symbol 6, Number 6, String 6, Date 3) | 15 (Number 6, String 6, Date 3) |
| `toprimitive-through-a-proxy.js`: fresh process; the Proxy hands `@@toPrimitive` out instead, for a plain object (directly and two links up), an array, a function and a wrapper of each kind | 45 | 11 (Symbol 4, Number 4, String 3) | 7 (Number 4, String 3) |
| `toprimitive-through-a-proxy-defined.js`: as the previous one, but the Proxy's target object has `@@toPrimitive` as an own property, which is a definition and sets the flag | 40 | 2 (Symbol) | 0 |
| `wrapper-prototypes.js`: fresh process; Number, String, Boolean and BigInt wrappers and Dates with the original prototype, and re-pointed to an empty object, to `null`, to an array, or to an object that inherits the original prototype; two subtractions of Dates | 83 | 20 (Number 12, String 7, Date 1) | 20 |

The lines that still differ are Number, String and Date wrappers:
`ToPrimitive` has a case for each, guarded by the side-effect flag only. A
Proxy is not needed to see it: a re-pointed prototype is enough. Boolean and
BigInt wrappers have no such case and matched V8 throughout, as did the
plain objects, the array and the function.

## Tests and checks

| File | What it shows |
|---|---|
| `symbol-wrapper-conversion-test-v8.txt`, `-before-fix.txt`, `-fixed.txt` | `test/es6/symbol-wrapper-conversion.js` on V8 (`pass`, through `../c10/run-on-node.js`), on the build before the fix (26 of 69 checks fail) and on the fixed build |
| `symbol-wrapper-unflagged-test-v8.txt`, `-before-fix.txt`, `-fixed.txt` | `test/es6/symbol-wrapper-unflagged.js`, the file that defines no property named `toString`, `valueOf` or `@@toPrimitive`: `pass` on V8 and on the fixed build; 17 of 25 checks fail before the fix |
| `mutate.py`, `mutations.txt` | three engine mutants, one build each, with both tests and two probes run on each |
| `first-gate-run.txt` | the gates of the first engine: all three build gates on `test/es7/bigint-asintn.js`, which built a message with `String(Object(Symbol("1")))`; then a pin of mine off by one; then the final engine's gates |

## Performance

The receipts are `../ab-c11.txt` and `../smoke-c11.txt`. These files are the
follow-up to the two `arr.map` operations, which read 4.6% and 5.0% apart in
the suite and are stable alone:

| File | What it shows |
|---|---|
| `solo-moved-c11.js`, `solo-moved.txt` | eight operations of the suite alone in one file (`ab.py --reps 11`): the two `arr.map` ones, `ta.set.f64.from.i32.1m`, `ta.set.u8.from.i32.1m`, `new.Function.small` and `eval.global.small`, six of the nineteen that read 3% or more apart in `ab-c11.txt`, and two that did not, `ta.fill.i32.1m` and `arr.forEach.ints`. C10 against C11, C10 against itself, and the round-4 reference, C9 and C10 against C11 and against each other |
| `solo-rest.js`, `solo-rest.txt` | the other four of the eight that read 5% or more apart, alone: `obj.keys`, `ta.indexOf.u8.absent`, `ta.new.zero.1m` and `ta.slice.i32.1m` |
| `layout-a.py`, `layout-a.txt` | the C11 sources with a never-called function of exactly 204 bytes appended to `JavascriptConversion.cpp`, which puts every function linked after the file at its C10 address: `arr.map.ints` reads 0.0% from C10 and 4.1% slower than C11 |
| `layout-b.py`, `layout-b.txt` | the same with 212 and with 220 bytes: `arr.map.ints` reads like C11 |
| `pad-same-tu.py`, `pad-same-tu.txt` | the same with 1,200, 2,000, 2,800, 3,600 and 4,800 bytes: `arr.map.ints` within 0.4% of C11 |
| `pad-map.py`, `pad-map.txt` | the C11 sources with a counter added to a store function (another file), twice |

Every script that changes a source restores it and rebuilds in `finally`.
After the last of them the tree's library had the code sections of the frozen
C11 library (`deb34915aa475995...`).
