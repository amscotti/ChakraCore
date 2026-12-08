# Performance updates -- investigation record and receipts

This is the running record for branch `modernize/performance-updates`. It
follows the receipt discipline of [perf-baseline.md](perf-baseline.md): same
host, same tier, A/B only; every number below states the binaries it came
from and the gates that were green when it was taken.

Policy for this branch: **accuracy and correctness before speed**. Every
change below

1. targets code that is already covered by the regression gate
   (`tools/build/gate_counts.json`), `check-fulljit`, `check-wasm` and
   Test262;
2. keeps the previous implementation reachable and, where the output can be
   compared, verifies against it;
3. is measured interleaved A/B against a frozen baseline binary and re-proved
   with the full gates, Test262 before/after, and the sanitizer legs.

The process earned its keep twice: the Test262 before/after run caught a
real bug in an earlier version of change 2 (section "What the checks caught"),
and the final A/B measurement caught a performance regression in an earlier
version of change 3. Both were fixed before anything was recorded as a result.

This file is written for a reviewer (human or agent) who was not present:
the **work log** below is the chronological record of what was done and what
it produced, the **review guide** says what to scrutinize and how to
re-run every claim, and each change section carries its before/after numbers.

## Work log (chronological)

| # | Step | Outcome | Where |
|---|---|---|---|
| 1 | Created branch `modernize/performance-updates` from `modernize/baseline` `989480b1a`; built `jit -Dwasm=true`; froze the binary for A/B | baseline `ch` `badcfe5a93c7...`, dylib `73a6585b03c85...` in `out/perf-baseline/jit/` | Host section |
| 2 | Mapped hot runtime code and its test coverage (string/number conversion, JSON, arrays, strings, typed arrays, RegExp, Zig codecs, gate membership) | input to candidate selection | -- |
| 3 | Wrote micro-benchmarks for the native runtime paths and an interleaved A/B runner | `tools/bench/micro/*.js`, `tools/bench/ab.py` | New tooling |
| 4 | Baseline numbers: full 4-suite receipt (64/64) + micro-benchmarks | receipts in `tools/bench/results/perf-updates-*` | Baseline numbers |
| 5 | Calibrated the harness | a checksum walking a large string cost more than the code under test (`toLowerCase` 2.1 ms was the harness; engine 0.076 ms). All checksums became O(n/997) samples | Method |
| 6 | Profiled outliers with `sample` | exceptions = macOS unwinder (F1); `toFixed` = 79% self time in `FDblToStr`; `String(x)` = legacy digit generator; `slice` = per-element boxing; `join` = one string per element | Findings, Changes |
| 7 | Probed `std::to_chars` cost standalone: 25 ns shortest, 44 ns fixed(2), 141 ns at 767 digits | sized change 1 before writing engine code | -- |
| 8 | Compared the legacy shortest generator with `to_chars` on 2,000,000 random doubles; cross-checked with Python `fractions`, Python `repr`, Node 22.22.3 and Node 26.5.0 | legacy not ES2021 (F2); decision: adopt the conformant output, keep the legacy generator behind a flag and verify in process | Findings F2 |
| 9 | Implemented change 1 (`FormatExactDoubleFast`, `FShortestDigitsToChars`, `FExactDecimalTie`, `-VerifyNumberToString`, `-LegacyNumberToString`) | requested-digit formats bit-identical to legacy; shortest strings = ES2021 | Change 1 |
| 10 | Wrote `test/Number/number-tostring-verify.js`; hand-written expectations were first checked against V8 (which corrected 10 of them) and exact arithmetic | pinned cases + corpus hash identical in Node and ChakraCore | Change 1 |
| 11 | Ran the regression gates; 5 tests failed on `String(x)` output | all 5 were legacy non-conformance; verified each new string, then refreshed 5 baselines | Change 1 |
| 12 | `check-wasm` failed 38 entries (AsmJs/wasm baselines printing doubles); 2 OOM tests also failed | 12 more baselines refreshed after whole-file "numbers only" verification; OOM tests fail identically on the baseline binary (F3) | Change 1, F3 |
| 13 | Measured change 1 interleaved A/B | -22%..-84% on formatting; standard suites neutral | Change 1 |
| 14 | Implemented change 2 (`slice` byte copy); gates green on all profiles | `slice` -94% | Change 2 |
| 15 | Layout-noise investigation: two size-only probe builds and a perturbed real build in a temporary worktree | untouched ops move -7%..+10% between any two builds | Noise floor |
| 16 | Full Test262 before/after | **caught a real bug**: overlap case of `slice`; fixed | What the checks caught |
| 17 | Implemented change 3 (`join` flat path). First version crashed on a prototype getter (measuring pass consulted the prototype chain); fixed with own-element reads | -- | What the checks caught |
| 18 | A/B measurement of change 3 | **caught a 2.2x regression** on string arrays; restricted to numbers | What the checks caught, Change 3 |
| 19 | Final gates on three profiles, gcstress, full Test262, four sanitizer builds | all green; Test262 differences confined to the flaky `Atomics/waitAsync` family (distribution measured) | Gates |
| 20 | Recorded everything, updated pins/docs, committed | `9df2903fb` | -- |
| 21 | Round 2 started: cache removed at the owner's request (clean rebuild), next candidates measured | see "Round 2 log" | below |

## Review guide

**What to scrutinize, per change.**

- *Change 1.* (a) The tie test `FExactDecimalTie`: `x * 2 * 10^(-p)` is an odd
  integer iff `wExp2Adj + cTz + 1 - p == 0` and, for `p > 0`, `5^p` divides the
  odd mantissa; convince yourself of this on `0.5.toFixed(0)`, `(1.25).toFixed(1)`,
  `150.toPrecision(1)` (a tie at a positive scale), and a non-tie such as
  `(2.675).toFixed(2)`. (b) The claim "legacy truncation + half-up == correctly
  rounded nearest-even except on an exact tie"; the in-process
  `-VerifyNumberToString` check asserts it on every call. (c) That the shortest
  form is intentionally *not* checked for equality with legacy, only for
  round trip, minimality and closeness (ES2021); the Node cross-checks are
  the oracle for "closest". (d) The 17 baseline diffs: every changed line must
  differ only in a number token.
- *Change 2.* The fast path only runs when the species result has the source's
  exact type id. Three cases: no overlap (`memmove_s`), destination below the
  source or disjoint (same as the spec's forward loop), and destination above
  and overlapping inside one buffer (the forward-loop result: the first
  `destination - source` bytes repeat). Destinations that are immutable,
  detached or out of bounds must receive nothing.
- *Change 3.* Two passes over the same elements with no user code in between:
  every read goes through `JoinFlatOwnItem`, which is the own element only
  (`DirectGetItemAt`), never `DirectGetItemAtFull` (which consults the
  prototype). Anything that is not a number, `undefined` or `null` returns
  `nullptr` before the single allocation. The builder and the separator are
  pinned (`ENTER_PINNED_SCOPE`) because boxing a float/typed-array element can
  allocate during pass 2.

**Re-run every claim (macOS ARM64, from the repository root).**

```sh
# Gates (pins live in tools/build/gate_counts.json)
mise exec -- zig build check
mise exec -- zig build -Dprofile=debug-static check
mise exec -- zig build -Dprofile=jit -Dwasm=true check check-fulljit check-wasm check-wasm-jit check-gcstress
# Sanitizers
mise exec -- zig build -Dsanitize=address check-sanitize
mise exec -- zig build -Dsanitize=undefined check-sanitize
mise exec -- zig build -Dprofile=jit -Dwasm=true -Dsanitize=address check-sanitize
mise exec -- zig build -Dprofile=jit -Dwasm=true -Dsanitize=undefined check-sanitize
# Focused tests for the three changes (any profile; add -VerifyNumberToString to the first)
out/jit/bin/ch -VerifyNumberToString test/Number/number-tostring-verify.js
out/jit/bin/ch test/Array/join-flat-fastpath.js
out/jit/bin/ch -CollectGarbage -args summary gc -endargs test/Array/join-flat-fastpath.js
# Test262 before/after on the affected suites (needs out/test262 prepared, see tools/test262/README.md)
python3 tools/test262/run.py --binary $PWD/out/jit/bin/ch --output out/t262-check \
  'test/built-ins/Number/**/*.js' 'test/built-ins/JSON/**/*.js' \
  'test/built-ins/TypedArray/prototype/slice/**/*.js' \
  'test/built-ins/Array/prototype/join/**/*.js' 'test/built-ins/TypedArray/prototype/join/**/*.js'
# Measurements: build a reference binary, then interleave (A = reference, B = candidate)
mise exec -- zig build -Dprofile=jit -Dwasm=true
python3 tools/bench/ab.py --a out/perf-baseline/jit/ch --b out/jit/bin/ch --reps 5 \
  tools/bench/micro/20_number.js tools/bench/micro/30_json.js
python3 tools/bench/ab.py --a out/perf-baseline/jit/ch --b out/jit/bin/ch --reps 4 \
  tools/bench/micro/60_misc.js tools/bench/micro/50_array.js tools/bench/micro/40_string.js
python3 tools/bench/check_perf_smoke.py --binary-a out/perf-baseline/jit/ch --binary-b out/jit/bin/ch --iterations 9 --warmup 1
python3 tools/bench/run.py --binary out/jit/bin/ch --tier jit --iterations 5 --timeout 120 -o after.json
```

`tools/bench/ab.py` prints one line per operation (`B/A` below 1 = candidate
faster) and `cs=MISMATCH` when the two binaries printed different checksums;
that is expected only for the number-formatting operations whose output
changed on purpose (ES2021).

**Reading the numbers.** All percentages are interleaved medians on one host.
The layout band (Noise floor) is about -8%..+5% for untouched code; single
SunSpider/Kraken tests move 1-3% run to run; `Atomics/waitAsync` Test262
scenarios are wall-clock flaky.

## Host, toolchain and provenance

| Field | Value |
|---|---|
| Date | 2026-12-07 / 2026-12-08 |
| Host | Apple M1 Max (8 performance + 2 efficiency cores), 64 GiB, macOS 26.6 (25G72), darwin/arm64 |
| Toolchain | Zig 0.17.0 (mise pin), MacOSX SDK 26.5, ICU 79.1 |
| Base commit | `989480b1a2387cdf0daaab60693815f5b8bae9da` (`modernize/baseline`) |
| Build | `mise exec -- zig build -Dprofile=jit -Dwasm=true` |
| Baseline binary | `ch` SHA-256 `badcfe5a93c771015550d10940de8bec7818c6c0db712ad8dd861ab36939f9ca`, `libChakraCore.dylib` SHA-256 `73a6585b03c85fadf9a7c22dc8752358b5e77eae71662d697202d2b29e80e14b` (frozen outside the build tree for the whole branch) |
| Final binary (changes 1-3) | `libChakraCore.dylib` SHA-256 `9a9ba58197a9bde7b43c83f49997cd5d55f23eff6e3e2f2fe569afb80791bdfb` (`ch` itself is only the launcher: `c6e5e5cc...`) |
| Harness | `tools/bench/run.py --tier jit --iterations 5 --timeout 120`, `tools/bench/check_perf_smoke.py`, `tools/bench/ab.py` over `tools/bench/micro/*.js` |

Note for anyone reproducing: `-g` embeds line information, so even a comment
edit changes the dylib hash. Compare hashes only for builds of identical
sources.

## Method

1. **Baseline.** Full 4-suite receipt (`SunSpider`, `Kraken`, `Octane`,
   `JetStream`; 64 applicable tests) plus micro-benchmarks that isolate the
   native runtime paths (`tools/bench/micro/`: codecs, number formatting,
   JSON, strings, arrays, typed arrays, `Map`/`Set`, RegExp, objects,
   exceptions). Each file prints `OP <name> <best-of-5 ms> <checksum>` lines
   and doubles as a differential test between two binaries.
2. **Profiling.** `sample` on a spinning script for each outlier before
   touching code, so the fix addresses a measured cost.
3. **Change.** Smallest change that removes the measured cost; the previous
   mechanism stays reachable until the new path is proved.
4. **Proof.** A focused differential test for the changed path, the complete
   gates on the `test`, `debug-static` and `jit` profiles, Test262
   before/after on the full default selection, and the ASan/UBSan legs.
5. **Measurement.** Interleaved A/B of the micro-benchmarks, the interleaved
   perf smoke gate and a full 4-suite receipt; recorded here.

Things the measurements taught about the measurements:

- A checksum that walks a large result string in the interpreter costs more
  than the code under test. The first `toLowerCase` reading (2.1 ms per
  200K chars) was the harness; the engine takes 0.076 ms (0.38 ns/char).
  All checksums are now O(n/997) samples.
- Between any two builds of the 24 MB engine, operations in code that did not
  change move by about -8% to +5%, and an unrelated size perturbation changes
  which ones move (code layout). The noise floor section quantifies this.
  Deltas are only claimed where they exceed it by a wide margin.

## Baseline numbers

### Full 4-suite receipt (baseline binary, `--tier jit --iterations 5`)

64/64 applicable tests passed, 0 unexpected failures.
Raw: `tools/bench/results/perf-updates-baseline-jit-darwin-arm64.json`.

| Suite | Metric | Baseline |
|---|---|---:|
| SunSpider | time ms, sum (geomean) | 161.0 (4.94) |
| Kraken | time ms, sum (geomean) | 1915.0 (77.58) |
| Octane | score geomean | 33145.83 |
| JetStream | score geomean | 283.51 |

### Micro-benchmarks (baseline binary, per operation)

| Area | Operation | Baseline | Note |
|---|---|---:|---|
| Number | `String(x)`, typical double | 0.42 us | legacy big-integer shortest algorithm |
| Number | `toFixed(2)` / `toExponential(3)` / `toPrecision(10)` | 1.05 / 1.03 / 1.08 us | 767-digit exact expansion on every call |
| JSON | `JSON.stringify`, number document (426 KB) | 265 ms per 30 stringifies | dominated by number formatting |
| Array | `[100k ints].join(",")` | 377 ms per 60 joins | one string allocation and one rope node per element |
| TypedArray | `Int32Array(1M).slice()` | 288 ms per 60 slices | vs 5 ms per 60 `set()` calls (memmove) |
| Codec | `Uint8Array.fromBase64(1 MiB)` | 0.43 ms | two passes; `setFromBase64` is 0.23 ms |
| Exceptions | `throw 1` / `catch` | 9.0 us | finding F1 |

(The per-operation tables in the change sections give the same numbers in
the harness's units: ms for the stated iteration count.)

## Findings

### F1. JS `throw`/`catch` costs 9-15 us on macOS (recorded, not changed)

Measured: `try { throw 1 } catch` 9.0 us, `throw new Error("x")` 14.6 us,
`new Error("m")` 1.7 us. `sample` shows about 95% of the main thread inside
`_Unwind_RaiseException` -> `UnwindCursor::step` ->
`_dyld_find_unwind_sections` -> `dyld4::APIs::findImageMappedAt`, which takes
a dyld loaders read lock and scans loaded images for every frame of every
unwind step. A JS `throw` is a C++ `throw`
(`JavascriptExceptionOperators::DoThrow`), so each one pays about fifteen such
lookups.

This is a platform property, not engine code: a standalone C++ program built
with Apple clang that throws and catches an `int` across three frames costs
3.7 us per iteration on this host. Removing it would mean eliminating C++
exceptions from the interpreter's throw path, as V8 and JavaScriptCore do.
That is an architectural change to unwinding, not a well-tested local
optimization, so it is recorded here and deliberately left alone. Any future
work that throws less (for example avoiding `OperationAbortedException` for
control flow) should be measured against this number first.

### F2. `Number.prototype.toString` was not ES2021 conformant (fixed by change 1)

`sample` on `toFixed` showed 79% of samples as self-time in
`NumberUtilities::FDblToStr`. `String(x)` used the legacy JScript
`FDblToRgbFast`/`FDblToRgbPrecise` shortest-digit algorithm. Comparing it
with `std::to_chars` (Ryu) over 2,000,000 random 64-bit patterns:

| | legacy | `std::to_chars` |
|---|---:|---:|
| strings that round trip | 2,000,000 | 2,000,000 |
| same (shortest) digit count | yes | yes |
| string farther from the exact value than the other candidate | 285,281 | 0 |
| exact tie between the two candidates | 459 | 459 |
| ... of the ties, candidate ending in an even digit | 0 | 459 |

Exact rational arithmetic (Python `fractions`) and two independent oracles
agree: Python `repr` and Node 22.22.3 / 26.5.0 (V8) print the `std::to_chars`
string in every one of the 2,000,000 cases. ES2021 `Number::toString` requires
that among the shortest strings the one closest to the value is chosen, and
the even one on an exact tie; the legacy generator picks the farther candidate
in about 14% of cases (in either direction) and the odd one on every tie.
Examples: `Math.LOG2E` was `1.4426950408889633` (correct:
`1.4426950408889634`); `2 ** -132` was `1.8367099231598243e-40` (correct:
`...242e-40`); `10694567779171.4375` printed `...437` (correct: `...438`).
So change 1 is a conformance fix that is also 10-20x faster.

### F3. `wasm/oom.js` and `wasm/oom_wasm.js` fail on a 64 GiB host (pre-existing)

Both tests allocate five 1 GiB `WebAssembly.Memory` objects, grow each by
another 1 GiB, and expect the allocation to fail. On this host it succeeds, so
the tests report `Expected argument out of range, received OOM Expected` /
`Expected 0, received 1`. The unmodified baseline binary fails identically, so
this is environmental (it is outside the `check-wasm` P1 manifest and does not
affect the 407/407 pin). Recorded so nobody attributes it to a later change.

## Changes

### Change 1 -- double formatting on `std::to_chars`

**Code** (`lib/Common/Common/NumberUtilities_strtod.cpp`):

- `String(x)` / `Number.prototype.toString` (also `toFixed` above 1e21 and the
  no-argument `toExponential()`): the shortest digits come from
  `std::to_chars(..., chars_format::scientific)` (Ryu, already a dependency of
  the exact path) instead of `FDblToRgbFast`/`FDblToRgbPrecise`; the existing
  `FormatDigits` renders them.
- `toFixed(n)` / `toExponential(n)` / `toPrecision(n)`: `FormatExactDoubleFast`
  asks `std::to_chars` for exactly the requested precision instead of
  expanding every value to 767 exact digits. This is exact because the legacy
  path truncates the exact expansion and rounds away from zero when the next
  digit is 5 or more, which equals correctly rounded nearest-even for every
  value that is not exactly on a tie; a tie at scale 10^p means
  `x * 2 * 10^(-p)` is an odd integer, decidable from the binary
  representation, and on a tie one more `to_chars` digit gives the exact
  expansion for the legacy rounding.
- Both legacy generators stay compiled in. `-LegacyNumberToString` restores
  them (non-release builds; it reproduces the old strings exactly, including
  the non-conformant ones). `-VerifyNumberToString` checks every call in
  process: requested-digit results must equal the legacy exact formatter, and
  shortest strings must round trip, be shortest, and be the candidate closest
  to the exact value (decided from the 767-digit expansion; ties must be
  even, per ES2021). Toolchains without floating-point `std::to_chars`
  (`NUMBERUTILS_EXACT_FORMATTING == 0`) keep the legacy paths unchanged.

**Performance** (interleaved A/B, median of 5; ms for the stated iteration
count, lower is better; raw `tools/bench/results/perf-updates/ab-final-number-json-codecs.txt`):

| Operation | Baseline | After | Delta |
|---|---:|---:|---:|
| `x.toFixed(2)`, typical doubles | 170.1 | 29.3 | **-82.8%** |
| `x.toFixed(6)`, integers | 185.9 | 41.5 | -77.7% |
| `x.toExponential(3)` | 168.6 | 26.3 | **-84.4%** |
| `x.toPrecision(10)` | 174.7 | 35.1 | -79.9% |
| `String(x)`, typical doubles | 67.4 | 43.1 | -36.1% |
| `String(x)`, 17-digit doubles | 52.7 | 40.9 | -22.4% |
| `String(x)`, tiny (1e-11..1e-3) | 86.5 | 45.9 | -47.0% |
| `String(x)`, huge (1e-20..1e260) | 95.6 | 47.3 | -50.5% |
| `String(x)`, NaN/Infinity/-0/1e21 mix | 21.7 | 16.3 | -24.8% |
| `JSON.stringify`, number document (426 KB) | 265.0 | 130.8 | **-50.7%** |
| `JSON.stringify`, mixed document (592 KB) | 249.7 | 200.4 | -19.7% |
| `JSON.stringify`, mixed, indent 2 | 191.1 | 157.8 | -17.4% |
| `String(x)` of small ints / int31, `toString(36)`, `toString(16)` | 7.4 / 17.1 / 14.0 / 25.1 | 7.5 / 17.1 / 14.8 / 25.3 | within the layout band (radix paths untouched) |
| number parsing (`Number`, `parseFloat`), `JSON.parse` | | | unchanged |

The remaining cost of `String(x)` is the builtin call and the string
allocation; the conversion itself is about 25 ns.

**Tests.**

| Gate | Result |
|---|---|
| New `test/Number/number-tostring-verify.js` (rlexe, `-VerifyNumberToString`) | pinned ES2021 cases (closest candidate, even on a tie, half-up `toFixed`/`toExponential`/`toPrecision`); 150k-value corpus (880,132 strings) whose hash is identical in Node 22.22.3, Node 26.5.0 and ChakraCore; the 7.5M-value stress corpus (44,006,496 strings) hashes identically in Node 26.5.0 and in ChakraCore with and without `-VerifyNumberToString` |
| 2,000,000 random 64-bit patterns, `String(x)` | new output byte-identical to Node 22.22.3 and Node 26.5.0 (legacy differed on 285,880); all 459 exact ties verified through the `-VerifyNumberToString` tie branch |
| Standard gates | see "Gates" below |

**Baselines refreshed (17 files).** Every changed line differs only in a
number token, and each new string was confirmed against V8 and exact rational
arithmetic before the baseline was regenerated with the test's own `rlexe.xml`
command line: `Basics/flagsES5`, `Operators/div`,
`fieldopts/redundanttype1`, `typedarray/dataview`, `typedarray/samethread`,
`AsmJs/{FunctionCalls, MathBuiltinsCall, ModuleVarRead, ReadArrayView,
ReadFixOffset, WriteArrayView, WriteFixOffset, basicMath, basicMathUnary,
functiontablecalls}`, `wasm/baselines/{call, global}`. Examples:
`Math.PI / 2` `1.5707963267948965` -> `1.5707963267948966`;
`Math.fround(10.1)` `10.100000381469726` -> `10.100000381469727`;
`Number.MAX_VALUE / 10` `...157e+307` -> `...158e+307`;
`1 / 124` `0.008064516129032257` -> `0.008064516129032258`;
`13 / 11` `1.1818181818181818` -> `1.1818181818181819`.

### Change 2 -- `TypedArray.prototype.slice` same-type byte copy

**Code** (`lib/Runtime/Library/JavascriptArray.cpp`, `SliceHelper`): when the
species-created result is a typed array of the same type as the source, the
in-bounds prefix is copied with `memmove_s` instead of a per-element virtual
`DirectGetItem` (which boxes every element into a `Var`) and `DirectSetItem`.
The per-element loop runs no user code between the read and the write, so the
byte copy computes what it computed, with one exception that the first version
got wrong: when the result is a view of the *same buffer* starting after the
source and overlapping it, the low-to-high loop re-reads what it just wrote,
and the first `(destination - source)` bytes repeat to the end. That case is
now reproduced explicitly (the ES2024+ spec text also copies byte by byte).
An immutable, detached or out-of-bounds destination still receives nothing,
exactly as before; a shrunk source still leaves the out-of-bounds tail zero.

**Performance** (interleaved A/B, median of 4): `Int32Array(1M).slice()`
287.6 -> 15.8 ms per 60 slices, **-94.5%**.

**Tests.** `test/built-ins/TypedArray/prototype/slice/**` (Test262, all
scenarios pass, including
`speciesctor-return-same-buffer-with-offset.js`), the `typedarray`, `Array`
and `es6` regression suites, `check-wasm` 407/407.

### Change 3 -- flat `join` for arrays of numbers

**Code** (`lib/Runtime/Library/JavascriptArray.cpp`, `JoinArrayFlat`): when
every element of the array is a number, `undefined` or `null`, the joined
result is written into one flat string (`BufferStringBuilder`) instead of a
rope that allocates one string per element. Pass 1 measures (own elements
only, through `JoinFlatOwnItem`, which never consults the prototype chain);
the single allocation happens between the passes; pass 2 writes. Anything
else -- a hole, a string, an object, a non-plain array object, a result too
long for one string -- returns `nullptr` before anything is allocated and the
generic path runs, so prototype getters and `toString` still run exactly
once. Strings deliberately take the generic path: its rope only appends
pointers, which is cheaper than copying (the first version accepted strings
and made `parts.join("")` 2.2x slower).

**Performance** (interleaved A/B, median of 4; raw
`tools/bench/results/perf-updates/ab-final-misc-array-string.txt`):

| Operation | Baseline | After | Delta |
|---|---:|---:|---:|
| `[100k ints].join(",")` | 377.0 | 221.1 | **-41.4%** |
| `[100k ints].join("")` | 336.2 | 196.1 | -41.7% |
| `[100k strings].join(",")` | 105.5 | 105.1 | unchanged (generic path) |
| mixed numbers/strings | 218.0 | 219.1 | unchanged (generic path) |
| `Int32Array(1M).slice()` | 287.6 | 15.8 | -94.5% (change 2) |

**Tests.** New `test/Array/join-flat-fastpath.js` (rlexe: default and
`-CollectGarbage`; the latter forces a collection on every allocation while
the result buffer is being filled): random arrays of every number kind,
strings, `undefined`, `null` and holes with eight separators against a spec
reference; typed arrays of all nine element types; fallbacks (prototype data
property, prototype getter called exactly once, `toString` once per position,
`Symbol.toPrimitive`, symbol element throwing, booleans, BigInts); 200k-element
arrays; `-0`, `NaN`, `Infinity`, `INT32_MIN`, `1e21`, denormals; array-likes
and length capture. `test/built-ins/Array/prototype/join/**` and
`test/built-ins/TypedArray/prototype/join/**` pass (Test262).

## What the checks caught

- **Change 2, first version** used `memmove` unconditionally. The full Test262
  before/after run flagged
  `TypedArray/prototype/slice/speciesctor-return-same-buffer-with-offset.js`
  (expected `[20, 20, 20, 60]`, got `[20, 30, 40, 60]`): a species constructor
  that returns a view of the same buffer at a higher offset. The in-tree
  suites had nothing like it. Fixed by reproducing the forward-loop result
  for overlapping views (above).
- **Change 3, first version** accepted string elements and flattened each one
  in the measuring pass. The correctness tests passed; the A/B measurement
  showed `parts.join("")` 2.2x slower and `[100k strings].join(",")` +37%.
  Fixed by limiting the fast path to numbers (above).
- **Change 3, first version** read elements with
  `TryTemplatedGetItem(..., checkHasItem = false)`, which is
  `DirectGetItemAtFull` -- and that falls back to a prototype lookup on a
  hole, so the measuring pass could invoke a prototype getter (user code)
  inside the reentrancy lock; the engine fail-fasted on
  `[1, 2, , 4].join(",")` with a getter on `Array.prototype[2]`. Fixed with
  the own-element-only `JoinFlatOwnItem`.

**The Test262 flaky family.** The `Atomics/waitAsync/no-spurious-wakeup-*`
scenarios assert that a wake-up happened within a time budget, so they are
wall-clock sensitive; the project's Test262 README already records them as
run-to-run flaky. On this host, four alternating `--jobs 1` runs of
`test/built-ins/Atomics/waitAsync/**` (202 scenarios) gave baseline
`194 / 187 / 188 / 188` passed and final `188 / 191 / 192 / 187`, with a
different set of failing files each time; the unmodified baseline binary fails
8-15 of them per run. The full-corpus before/after difference (-1 net) is
inside that noise, and no scenario outside the family changed.

## Gates (final sources)

| Gate | Result |
|---|---|
| `zig build check` (`test`) | exit 0: regression `2139/0`, smoke, `check-jit`, bytecode (`verify_bytecode_pure`), native (`test-shared-basic`), metadata (6 headers byte-identical, 32 JsRT exports), feature suites `23/23`, `check-selftest` (every check script's negative controls), build-tools unit tests `130` + `17` |
| `zig build -Dprofile=debug-static check` | exit 0: regression `2191/0`, native `8/8` static suites, metadata (550 archive members, self-contained `ch`), smoke, feature suites `23/23` |
| `zig build -Dprofile=jit -Dwasm=true check check-fulljit check-wasm check-wasm-jit check-gcstress` | exit 0: `check-fulljit` `967/0` (`--all-jit-suites`; default selection `656/0` pinned), `check-wasm` `407/407`, `check-wasm-jit` `280/407`, `check-gcstress` PASS (in-thread + concurrent bounded-heap walks), smoke, `check-jit`, bytecode, native, metadata, feature suites `28/28`. The raw runtests totals show 4 failures in each wasm mode: `wasm/oom.js` and `wasm/oom_wasm.js` (finding F3, identical on the baseline binary, outside the P1 manifest) |
| Test262, full default selection (93,141 scenarios; `test/language`, `test/built-ins`, `test/annexB`; default host flags), baseline binary vs final | before `92,177 / 964`, after `92,176 / 965`; every differing scenario is in the `Atomics/waitAsync/no-spurious-wakeup-*` family, which is wall-clock flaky on this host in both directions (see below). No other scenario changed in either direction. |
| ASan / UBSan (`test` and `jit -Dwasm=true`, `check-sanitize` legs + the `typedarray`, `Array`, `Number` suites under the sanitizer) | `check-sanitize`: `test` ASan `35/35`, `test` UBSan `35/35`, `jit` ASan `37/37`, `jit` UBSan `37/37` legs clean. `runtests.py --variants disable_jit` over `typedarray`, `Array`, `Number` (207 entries, 204 pass under each): ASan `204/0`, UBSan `204/0`. The two new test files plus `typedarray/{subarray,set,sort}.js`, `Array/{join2,array_indexOf}.js` clean under ASan and UBSan on the JIT-enabled builds in interpreter, full-JIT (`-forceNative -off:simpleJit -bgJitDelay:0`), default and `-CollectGarbage` configurations (`ASAN_OPTIONS=detect_leaks=0`, `UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1`) |

## Result on the standard suites

Interleaved perf smoke gate (`check_perf_smoke.py`, 9 iterations, warmup 1):
**PASS 8/8**; `Octane/splay.js` +9.4%, everything else within +/-1.6%.
Raw: `tools/bench/results/perf-updates-smoke-ab-darwin-arm64.json`.

Full 4-suite receipt, baseline vs final (two sequential 5-iteration runs, so
read the per-suite geomeans rather than single tests):

| Suite | Metric | Baseline | After changes 1-3 | Speedup |
|---|---|---:|---:|---:|
| SunSpider | time ms, sum (geomean) | 161.0 (4.94) | 158.0 (4.92) | 1.019x |
| Kraken | time ms, sum (geomean) | 1915.0 (77.58) | 1904.0 (77.32) | 1.006x |
| Octane | score geomean | 33145.83 | 33449.05 | 1.009x |
| JetStream | score geomean | 283.51 | 284.61 | 1.004x |
| **Overall** | geomean of per-test speedups (64) | | | **1.005x** |

64/64 applicable tests passed after the change. The standard suites barely
format non-integral doubles or join large number arrays, so they are neutral
within the layout band; the micro-benchmarks above are the evidence for the
changes. Raw: `tools/bench/results/perf-updates-after-jit-darwin-arm64.json`.

## Noise floor

Rebuilding the engine changes the speed of code that was not edited, because
the 24 MB dylib's code layout moves. To size that effect before attributing
anything, the same untouched operations were measured against two kinds of
builds that contain no logic change:

- **size-only probes**: the baseline sources plus the two new flags and a
  never-called dummy function in `NumberUtilities_strtod.cpp` (two different
  dummy sizes);
- **change + perturbation**: the real change plus a never-called dummy function
  in `JavascriptArray.cpp`.

B/A per operation (4 interleaved repetitions; negative = B faster):

| Operation (code untouched by the changes) | size-only probe 1 | size-only probe 2 | change 1+2 | change 1+2 + perturbation |
|---|---:|---:|---:|---:|
| `Reflect.apply(f, null, [1,2,3])` | +1.5% | +0.4% | +10.4% | +4.9% |
| `typeof` over a mixed array | +1.8% | -1.4% | +5.0% | -1.5% |
| `[].concat(array)` | -5.1% | -5.7% | -5.9% | -6.9% |
| bound function calls | -3.2% | -2.5% | -3.0% | -2.6% |
| `new Int32Array(1M)` | +0.5% | +0.2% | -37% | -37% |
| *controls that the change does touch:* | | | | |
| `Int32Array(1M).slice()` | -7.0% | -6.9% | **-94.1%** | **-94.9%** |
| `String(x)`, typical doubles | +0.7% | n/a | **-36.4%** | **-36.2%** |
| `toFixed(2)` | +0.2% | n/a | **-82.9%** | n/a |

Reading:

- Untouched operations move by about **-7% to +10%** between any two builds,
  and an unrelated size perturbation changes which ones move and in which
  direction (`Reflect.apply` goes from +10.4% to +4.9%, `typeof` from +5.0%
  to -1.5%). Deltas inside that band on untouched code are not evidence of a
  change; this applies to single standard-suite tests as well
  (`Octane/splay.js` +9-11% here).
- The changes are 5 to 14 times larger than the band and reproduce in every
  candidate build.
- `new Int32Array(1M)` (`-37%`) tracks the real change but not the size-only
  probes, while its own code path is untouched. It runs right after
  `ta.slice` in the same file, so the working hypothesis is an indirect
  allocation-pool effect of the much faster preceding operation. Confirmed:
  in its own file the op measures -6.4% (inside the band) and -2% when the
  `ta.slice` line is removed from `60_misc.js`. It is not an improvement and
  is not claimed as one.

## Candidates measured but not changed

| Area | Baseline reading | Why not in this branch |
|---|---|---|
| `Uint8Array.fromBase64` of 1 MiB | 0.43 ms vs 0.23 ms for `setFromBase64`: inputs above 1 KB decode twice (measure, then write) | about 15-20% available at best; the natural "adopt the temporary buffer" design is unsafe because `UsesVirtualAllocation()` decides how to free a buffer from its length, not from how it was allocated. Left for a dedicated slice with its own ownership record. |
| `join` of string arrays | 105 ms per 40 joins of 100k strings; the rope is already efficient | the flat path was tried and measured slower (see above); a hybrid would need a different design |
| `Array.from(array)` / `TypedArray.from(array)` | about 114 ns per element: generic iterator protocol, one iterator-result allocation per element | a fast path needs identity checks on `%Array.prototype.values%`, its prototype and `next`, plus hole handling; iterator semantics deserve their own slice and Test262 pass |
| `Array.prototype.filter` / `reduce` on native arrays | `HasItem` + `GetItem` per element, no native fast path | same shape as above |
| `toLowerCase`/`toUpperCase` | 0.38 ns/char on ASCII (fast path works) | none needed; the 2 ms reading was the harness |

## Round 2 log (next candidates)

Round 1 is commit `9df2903fb`. For round 2 the reference binary ("A") is
round 1 frozen in `out/perf-final/jit/` (dylib `9a9ba58197a9bde7...`), so
each new measurement isolates the new change from round 1. The full-corpus
Test262 results of that binary (`out/test262-perfup-after`) are the "before"
for the next comparison. Notes are appended here as each candidate is worked.

| # | Step | Outcome |
|---|---|---|
| 1 | Owner asked to remove the build cache to free disk space (`.zig-cache` was 726 GiB on a 99% full volume) | removed; every later build is a clean build, which doubles as a clean-tree build check of `9df2903fb` |
