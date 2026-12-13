# Performance updates -- investigation record and receipts

## Integrated results

`modernize/performance-updates`, 2026-12-12, macOS ARM64. The comparison is
against `modernize/baseline` at `989480b1a`. The tested tree **includes
changes after `65cf990b1`**. That commit alone describes C13, not the build
below. From this checkout, `git diff 989480b1a -- lib test tools` includes
the working tree; a comparison ending at `HEAD` omits uncommitted fixes.
The [gate register](open-cards.md#368-integrated-results) lists the verified
profiles and pending native Linux x64 and Windows x64 checks. Historical entries labelled "final"
or "handover" refer only to their respective rounds.

> **Post-review update (2026-12-13):** Review remediation fixed Proxy/`CopyFromJavascriptArray` hole-run UAF and resizable-buffer OOB writes, `JoinArrayFlat` 32-bit overflow, `NUMBERUTILS_EXACT_FORMATTING` portability, `HasOnlyWritableDataProperties` / immutable TypedArray / Symbol / cross-realm / `BoundFunction` / `JavascriptProxy` edge cases, 3 stale Linux/Windows ES2021 baselines and 2 legacy double-`prototype` Proxy test expectations, `TTSerializeEnum` ordering, Linux/Windows smoke parity, doc/path cleanup, and the `OP_LdCustomSpreadIteratorList` spread fast path. On the final tree (`2026-12-13`), 15 isolated `arr.spread.copy` pairs measured `-0.1%` (`89.48` -> `89.38` ms, `0.999x`, eliminating the `+4.2%` regression below), micro A/B measured `-30.7%` across `172` ops and `-39.4%` across `18` number ops vs `989480b1a`, `check_perf_smoke` passed `8/8`, `release-jit` 4-suite passed `64/64`, targeted Test262 (`6,381` scenarios across changed built-ins) scored `6,379/2` (`+30` gained / `0` lost vs baseline), and all macOS profile gates (`test` `2160/0`, `debug-static` `2212/0`, `jit -Dwasm=true` `check check-fulljit` `977/0` / `407/407` & `280/407` WASM + `check-gcstress`, `release-shared`, `release-jit`, `check-nodeapi` `162/162`) passed.

**Sections:** [Runtime behavior](#runtime-behavior-after-c13) · [Conformance and timing](#conformance-and-timing) · [Work log (rounds 1–2)](#work-log-chronological) · [Round 1 review & reproducing](#review-guide-round-1-changes-1-3) · [Round 2 log](#round-2-log-next-candidates) · [Conformance fixes (C1–C13)](#out-of-spec-behaviour-triage-and-fixes) · [Round 3 log](#round-3-log-performance-work-resumed-after-the-conformance-fixes)

### Runtime behavior after C13

| Area | Behavior and test coverage (paths under `test/`) |
|---|---|
| Number formatting | With `NUMBERUTILS_EXACT_FORMATTING`, release builds now select the same shortest-decimal path as the test builds. `tools/build/check_smoke.py` checks both `String(Math.LOG2E)` and JSON against `1.4426950408889634`. `Number/number-tostring-verify.js` constructs subnormal powers of two by significand bit and parses decimal powers instead of using platform `pow`. |
| Array `join` | The flat path accepts tagged integers, `null` and `undefined`. Native integers outside the tag range, doubles, holes and strings fall back. Generic reads use `Get` without a proxy `has` trap, even for lengths 1 and 2. Typed arrays have their own join implementation. See `Array/join-flat-fastpath.js`. |
| Spread | Direct typed-array spread rejects an out-of-bounds view after resize. Custom iterators still run. `Array/spread_iterator_identity.js` also passes the actual array to the `Math.max` and `Math.min` negative tests. |
| Typed-array writes | A missing proxy `set` trap can forward directly to a typed array. For a mutable view and a different receiver, an invalid canonical index succeeds without defining anything; a valid index uses the receiver's own descriptor and does not call its setter. See `typedarray/set-through-prototype-chain.js`. |
| Symbols and proxies | `Symbol()` and `Symbol("")` produce method names `""` and `"[]"` respectively. Callable proxies work as `@@toPrimitive` methods and proxy traps. Revocation clears the target and handler without changing whether the proxy is callable or constructable. See `es6/symbol-description.js`, `es6/symbol-wrapper-*.js` and `es6/crossRealmSemantics.js`. |
| Argument and error order | JIT `@@split` dispatch supplies `undefined` for an omitted limit. `Atomics.notify()` throws `TypeError`; a missing index defaults to zero. `SharedArrayBuffer` resolves the constructor realm before the allocation limit check, so revocation during prototype lookup can throw first. See `es6/regex-symbol-dispatch.js`, `es7/atomics_test.js` and `es6/crossRealmSemantics.js`. |

**Time-travel debugging (TTD).** New snapshots store the symbol's
`noDescription` bit and the proxy's `isCallable` and `hasConstruct` bits.
The text reader accepts missing fields: it preserves the old empty-string
description and derives live proxy capabilities from the target. Old logs
cannot recover those bits for already revoked proxies, which replay as
non-callable and non-constructable. The binary format still requires the
current field layout. `TTBasic/{proxy,symbol}.js` passed record and replay
from event 2 under ASan and UBSan. Text recordings from the baseline and
C13 also replayed for the original symbol and proxy tests and a live
constructor proxy. This is not a guarantee for arbitrary old recordings.

### Conformance and timing

The two `jit -Dwasm=true` libraries had SHA-256 prefixes `73a6585b03c8`
(baseline) and `42ca05586656` (candidate). The default Test262 run used
`-nonative` on both, revision `2e0a56762801`, 25 controls, 8 jobs and
93,141 scored scenarios; 902 more were skipped. This is **not** the
edition-filtered ES2025 certification or a JIT-enabled Test262 run.

| Test262 | Passed | Failed |
|---|---:|---:|
| Baseline | 92,177 | 964 |
| Candidate | 92,222 | 919 |

Matching `relative` and `scenario` in the two `results.json` files gives
53 newly passing and 8 newly failing scenarios. Outside `Atomics.waitAsync`
there were 48 gains and no losses. All eight losses were elapsed-time
checks in `no-spurious-wakeup*`; serial runs of that subset gave 30 passes
and 6 failures on **each** binary, with different failing cases.

All 4,096 typical doubles from the number benchmark matched V8 on `jit`,
`release-shared` and `release-jit` (542 baseline differences). The corrected
corpus pins are 880,132 strings / hash `1522990960` and 44,006,496 strings /
hash `1337225172` in stress mode. The hashes summarize output; they are
not per-string comparisons.

The nine-iteration smoke comparison passed 8/8. Across SunSpider, Kraken,
Octane and JetStream the five-iteration comparison **failed one of 64**
applicable tests (`Octane/zlib.js` excluded). `controlflow-recursive.js`
went from 5 to 6 ms, then measured 6 ms on both binaries in a separate
101-iteration run. The geometric mean of all 64 original speedup ratios
was 1.003x, effectively flat.

Selected microbenchmarks (five alternating pairs, one fifth of the usual
iterations) took less time for typical `String(x)` (-38%), `toFixed(2)`
(-82%), integer `join` (-40%) and `Int32Array` slice (-96%). One repeatable
cost remains: copying 100,000 integers with `[...a]` took 91.1 vs 95.0 ms
**per 40 copies** (+4.2%, 15 isolated pairs). A nine-round comparison with
C13 included measured +4.5% vs baseline. This identifies a difference, not
its cause. See the [microbenchmark notes](../tools/bench/micro/README.md)
before comparing older results. These measurements were local; the archived
[benchmark receipts](perf-baseline.md) cover the individual rounds.

## Work log (chronological)

*Rounds 1–2 log; round 3 continues under [Round 3 log](#round-3-log-performance-work-resumed-after-the-conformance-fixes).*

| # | Step | Outcome | Where |
|---|---|---|---|
| 1 | Created branch `modernize/performance-updates` from `modernize/baseline` `989480b1a`; built `jit -Dwasm=true`; froze the binary for A/B | baseline `ch` `badcfe5a93c7...`, dylib `73a6585b03c85...` in `out/perf-baseline/jit/` | Host, toolchain and provenance |
| 2 | Mapped hot runtime code and its test coverage (string/number conversion, JSON, arrays, strings, typed arrays, RegExp, Zig codecs, gate membership) | input to candidate selection | -- |
| 3 | Wrote micro-benchmarks for the native runtime paths and an interleaved A/B runner | `tools/bench/micro/*.js`, `tools/bench/ab.py` | Reproducing the checks |
| 4 | Baseline numbers: full 4-suite receipt (64/64) + micro-benchmarks | receipts in `tools/bench/results/perf-updates-*` | Baseline numbers |
| 5 | Calibrated the harness | a checksum walking a large string cost more than the code under test (`toLowerCase` 2.1 ms was the harness; engine 0.076 ms). All checksums became O(n/997) samples | Method |
| 6 | Profiled outliers with `sample` | exceptions = macOS unwinder (F1); `toFixed` = 79% self time in `FDblToStr`; `String(x)` = legacy digit generator; `slice` = per-element boxing; `join` = one string per element | Findings, Changes |
| 7 | Probed `std::to_chars` cost standalone: 25 ns shortest, 44 ns fixed(2), 141 ns at 767 digits | sized change 1 before writing engine code | -- |
| 8 | Compared the legacy shortest generator with `to_chars` on 2,000,000 random doubles; cross-checked with Python `fractions`, Python `repr`, Node 22.22.3 and Node 26.5.0 | legacy not ES2021 (F2); decision: adopt the conformant output, keep the legacy generator behind a flag and verify in process | Findings (F2) |
| 9 | Implemented change 1 (`FormatExactDoubleFast`, `FShortestDigitsToChars`, `FExactDecimalTie`, `-VerifyNumberToString`, `-LegacyNumberToString`) | requested-digit formats bit-identical to legacy; shortest strings = ES2021 | Change 1 |
| 10 | Wrote `test/Number/number-tostring-verify.js`; hand-written expectations were first checked against V8 (which corrected 10 of them) and exact arithmetic | pinned cases + corpus hash identical in Node and ChakraCore | Change 1 |
| 11 | Ran the regression gates; 5 tests failed on `String(x)` output | all 5 were legacy non-conformance; verified each new string, then refreshed 5 baselines | Change 1 |
| 12 | `check-wasm` failed 38 entries (AsmJs/wasm baselines printing doubles); 2 OOM tests also failed | 12 more baselines refreshed after whole-file "numbers only" verification; OOM tests fail identically on the baseline binary (F3) | Change 1, F3 |
| 13 | Measured change 1 interleaved A/B | -22%..-84% on formatting; standard suites neutral | Change 1 |
| 14 | Implemented change 2 (`slice` byte copy); gates green on all profiles | `slice` -94% | Change 2 |
| 15 | Layout-noise investigation: two size-only probe builds and a perturbed real build in a temporary worktree | untouched ops move -7%..+10% between any two builds | Noise floor |
| 16 | Full Test262 before/after | **caught a real bug**: overlap case of `slice`; fixed | What the checks caught |
| 17 | Implemented change 3 (`join` flat path). First version crashed on a prototype getter (measuring pass consulted the prototype chain); fixed with own-element reads | -- | What the checks caught |
| 18 | A/B measurement of change 3 | **caught a 2.2x regression** on string arrays; restricted to tagged integers and nullish values | What the checks caught, Change 3 |
| 19 | Final gates on three profiles, gcstress, full Test262, four sanitizer builds | all green; Test262 differences confined to the flaky `Atomics/waitAsync` family (distribution measured) | Gates (round 1, changes 1-3) |
| 20 | Recorded everything, updated pins/docs, committed | `9df2903fb` | -- |
| 21 | Round 2 started: cache removed at the owner's request (clean rebuild), next candidates measured | see "Round 2 log" | below |

## Review guide (round 1, changes 1-3)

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
  prototype). Anything that is not a tagged integer, `undefined` or `null`
  falls back before the single allocation. The builder and the separator are
  pinned (`ENTER_PINNED_SCOPE`) while materializing the separator.

## Reproducing the checks

Run from the repository root on macOS ARM64. Run suites sequentially:
the regression variants share profile files. Check output as well as exit
status; `ch` can exit zero after a JavaScript exception. Focused tests
should print `pass`, `passed` or a summary with zero failures.

```sh
# Gates (pins live in tools/build/gate_counts.json)
mise exec -- zig build check
mise exec -- zig build -Dprofile=debug-static check
mise exec -- zig build -Dprofile=jit -Dwasm=true check check-fulljit check-wasm check-wasm-jit check-gcstress
mise exec -- zig build -Dprofile=release-shared check
mise exec -- zig build -Dprofile=release-jit -Dwasm=true check
# Sanitizers
for sanitizer in address undefined; do
  mise exec -- zig build -Dsanitize="$sanitizer" check-sanitize check-metadata
  mise exec -- zig build -Dprofile=jit -Dwasm=true -Dsanitize="$sanitizer" check-sanitize check-metadata
done
```

The focused matrix uses the same 18 scripts in five configurations.
Use the non-release `jit` host for the diagnostic switches. The block
below produced 93 `pass` lines (90 matrix runs and three extra checks).

```sh
focused() {
  for t in Number/number-tostring-verify Array/fromindex-int64-ub \
    Array/join-flat-fastpath Array/spread_iterator_identity JSON/stringify-escape-runs \
    typedarray/typedarray-search-raw typedarray/typedarray-set-raw \
    typedarray/typedarray-set-from-array typedarray/typedarray-builtin-lengths \
    typedarray/set-through-prototype-chain Strings/string-object-delete \
    es6/regex-symbol-dispatch es6/symbol-description es6/symbol-wrapper-conversion \
    es6/symbol-wrapper-unflagged es6/crossRealmSemantics es7/atomics_test es6/proxybugs
  do
    (cd "test/${t%/*}" && "$@" "${t##*/}.js" -args summary -endargs)
  done
}
B="$PWD/out/jit/bin/ch"
focused "$B" -nonative
focused "$B" -ForceNative -bgjit-
focused "$B"
focused "$PWD/out/release-shared/bin/ch"
focused "$PWD/out/release-jit/bin/ch"
"$B" -VerifyNumberToString test/Number/number-tostring-verify.js -args summary -endargs
"$B" -CollectGarbage test/Array/join-flat-fastpath.js -args summary gc -endargs
"$B" -JsBuiltIn- test/Array/spread_iterator_identity.js
```

For a comparison, build `989480b1a` in a separate checkout with the same
`-Dprofile=jit -Dwasm=true` settings. Set `A` to that build's absolute `ch`
path, with its own `libChakraCore.dylib` alongside. Paths under `out/` are
local, not prerequisites supplied by Git. Follow the [Test262 setup](../tools/test262/README.md#install-and-run)
first. Exit 1 means the corpus contains failures; exit 2 means the run is
invalid. Use distinct output directories and compare by scenario, not totals.

```sh
B="$PWD/out/jit/bin/ch"
mise exec -- python3 tools/test262/run.py --binary "$A" --output out/t262-before
mise exec -- python3 tools/test262/run.py --binary "$B" --output out/t262-after
mise exec -- python3 tools/test262/run.py --binary "$B" --jobs 1 --output out/t262-timing \
  'test/built-ins/Atomics/waitAsync/**/no-spurious-wakeup*.js'

mise exec -- python3 tools/bench/check_perf_smoke.py --binary-a "$A" --binary-b "$B" \
  --iterations 9 --warmup 1 --json-out out/perf-smoke.json
mise exec -- python3 tools/bench/check_perf_smoke.py --binary-a "$A" --binary-b "$B" \
  --suite SunSpider,Kraken,Octane,JetStream --iterations 5 --warmup 1 --timeout 120 \
  --json-out out/perf-suites.json
mise exec -- python3 tools/bench/check_perf_smoke.py --binary-a "$A" --binary-b "$B" \
  --tests SunSpider/controlflow-recursive.js --iterations 101 --warmup 5
mise exec -- python3 tools/bench/ab.py --a "$A" --b "$B" --reps 5 tools/bench/micro/*.js
```

`tools/bench/ab.py` prints one line per operation (`B/A` below 1 = candidate
faster) and `cs=MISMATCH` when the two binaries printed different checksums;
that is expected only for the number-formatting operations whose output
changed on purpose (ES2021).

**Reading the numbers.** `ab.py` runs the full scripts at their normal
iteration counts. Its times are not directly comparable to the shorter
local runs above. The standard-suite speedup ratio uses time A/B or score
B/A, so values above 1 favor the candidate.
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
The end-to-end speedup depends on the format: see the change 1 timings below.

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
| 2,000,000 random 64-bit patterns, `String(x)` | new output byte-identical to Node 22.22.3 and Node 26.5.0; all 459 exact ties verified through the `-VerifyNumberToString` tie branch |
| Standard gates | see "Gates (round 1, changes 1-3)" below |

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

### Change 3 -- flat `join` for arrays of tagged integers

**Code** (`lib/Runtime/Library/JavascriptArray.cpp`, `JoinArrayFlat`): when
every element of the array is a tagged integer, `undefined` or `null`, the joined
result is written into one flat string (`BufferStringBuilder`) instead of a
rope that allocates one string per element. Pass 1 measures (own elements
only, through `JoinFlatOwnItem`, which never consults the prototype chain);
the single allocation happens between the passes; pass 2 writes. Anything
else -- a hole, a double, a string, an object, a non-plain array object, a result too
long for one string -- returns `nullptr` before anything is allocated and the
generic path runs, so prototype getters and `toString` still run exactly
once. Strings deliberately take the generic path: its rope only appends
pointers, which is cheaper than copying (the first version accepted strings
and made `parts.join("")` 2.2x slower). Typed arrays use a separate path.
The original floating-point branches were unreachable: `TypeIds_Integer`
was checked after handling tagged integers. The implementation now
removes them; the timings below cover integer arrays, not doubles.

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
  Fixed by limiting the fast path to tagged integers and nullish values (above).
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

## Gates (round 1, changes 1-3)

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
that commit's clean build frozen in `out/perf-round1/jit/` (dylib
`7990241e725da659...`), so each new measurement isolates the new change from
round 1. (`out/perf-final/jit/`, the incremental build of the same sources with
dylib `9a9ba581...`, remains the round-1 record; the two have identical
sources but different hashes, see step 1.) The full-corpus Test262 results of
round 1 (`out/test262-perfup-after`) are the "before" for the next comparison.
Notes are appended here as each candidate is worked.

| # | Step | Outcome |
|---|---|---|
| 1 | Owner asked to remove the build cache to free disk space (`.zig-cache` was 726 GiB on a 99% full volume) | removed; free space 30 GiB -> 756 GiB after deleting the Time Machine local snapshot that pinned the deleted blocks. Every later build is a clean build; the clean build of `9df2903fb` took 4:40 and produced dylib `7990241e...` (a different hash from the incremental build of the same sources: builds are not byte-reproducible from a cold cache, so hashes are only compared within one cache state). That binary is frozen as the round-2 reference `out/perf-round1/jit/`. |
| 2 | Candidate survey on the reference binary | typed-array search: `indexOf` 3.7 ms per 1M-element search (Int32), 9.2 ms (Uint32), 10.5 ms (Float64); `Array.from(array)`/`TypedArray.from(array)` 114 ns per element; `TypedArray.set(jsArray)` 17.5 ns per element; `JSON.stringify` of a 275 KB string document 0.93 ms vs `JSON.parse` 0.064 ms |
| 3 | **Change 4 (typed-array `indexOf` / `includes` / `lastIndexOf` raw scan)** -- implemented, see "Change 4" below | -83%..-100% on the search operations |
| 4 | First hook of change 4 was placed in `Array.prototype.indexOf`'s typed-array branch; the measurement did not move | `%TypedArray%.prototype.indexOf/includes` have their own entry points that call `TemplatedIndexOfHelper` directly. Moved the hook inside the generic helper (overload on the array kind, as for `lastIndexOf`), so `Array.prototype.indexOf.call(typedArray)` and the typed-array methods share it |
| 5 | The test's detach cases first "threw TypeError" on both binaries | `WScript.detachArrayBuffer` is not a function in this host, so the throw came from the test itself (`ta.length` was still 4). This host detaches with `WScript.SerializeObject(buf, [buf])`; with a real detach the engine returns -1/false, which is what Test262 expects for this case, and the raw path matches the generic path exactly |
| 6 | `WScript`'s UnitTestFramework needs a fresh buffer per detach assertion (a detached typed array fails `ValidateTypedArray` at entry) | test restructured |
| 7 | **Change 5 (`TypedArray.prototype.set` from a typed array of another kind)** -- first version converted every non-memmove pair through the `JavascriptConversion::ToXxx(double)` functions | float destinations -52%..-77% and float -> int -50%, but **int -> int regressed** (`Uint8 <- Int32` +83%, `Int32 <- Uint8` +81%). Those wrappers are out of line in another translation unit and nest three calls deep (`ToUInt8` -> `ToUInt32` -> `ToInt32Core`), one more call than the old per-element path made. Fixed by converting integer sources with exact integer arithmetic; float -> int then improved from -50% to -91% by calling the inline `JavascriptMath::ToInt32Core` directly, which is all the six wrappers do. See "Change 5" |
| 8 | `ToUInt8Clamped` had no `double` overload | its rounding half moved unchanged into `ToUInt8Clamped(double)`; the `Var` overload now ends with `return ToUInt8Clamped(dval);` |
| 9 | Writing the `set` test: the first run failed 4 of 6 sections on both binaries | all defects in the test, found by running it on the reference binary and on V8: four cells of a hand-computed conversion table were wrong (now generated from V8), `Float64 -> Float64` is a memmove that keeps NaN payloads while the per-element copy canonicalizes them, `global` does not exist in this host, and two resizable-buffer cases threw `RangeError` as written |
| 10 | Mutation checks of the `set` test | with `CanonicalizeNan` disabled, with `ConvertToInt32` reduced to a plain cast, and with `ClampInteger` reduced to a cast (three separate builds), the test fails in the sections that cover each; restored and green again |
| 11 | The mutation run exposed a latent flaw in the test's same-buffer section | it used the per-element reference for every pair, including the same-kind float pairs that `set` copies bitwise, and passed only while the random patterns held no NaN (about 95% of seeds). Fixed to choose the bitwise reference for exactly the pairs `set` memmoves; three other seeds pass on both binaries |
| 12 | Two untouched allocation ops read far outside the noise band in the full A/B (`ta.new.zero.1m` -49%, `ta.rab.create` +204%) | investigated instead of written off; both are state artifacts, see "Measurement caveats" below |
| 13 | First run of the three profile gates: `test` and `jit` exit 0, **`debug-static` exit 1** (`typedarray: passed 69, failed 2`) | `typedarray-set-raw.js` in both rlexe variants: `ERROR: Test timed out!` (killed at 60 s). Not an assert and not a wrong result: under the debug build the file took 68 s even alone (3.3 s in release), 58 s of it in the "large copies" section (13 pairs x 200,000 elements, each compared with a one-element-at-a-time reference copy in an interpreted, assert-enabled build) and 11 s in the kind matrix. The sizes were arbitrary: large copies reduced to 16,383 elements and the matrix's largest length from 1000 to 333. The debug build now runs it in 9.8 s; coverage is unchanged (every kind pair, the NaN payloads, the byte-for-byte reference) and all eight release configurations still pass |
| 14 | Profile gates after the test was resized | exit 0 on all three profiles, see the first table under "Batch gates" |
| 15 | Sanitizer gates on the same sources: `check-sanitize` clean on all four builds (jit ASan `37/37`, jit UBSan `37/37`, test ASan `35/35`, test UBSan `35/35`). Both new files then run under the sanitized jit builds in four modes | ASan: all eight runs clean. UBSan: `typedarray-set-raw.js` clean, but **`typedarray-search-raw.js` aborts**: `JavascriptArray.h:574: runtime error: -inf is outside the range of representable values of type 'long'`. Pre-existing undefined behaviour in `JavascriptArray::GetFromIndex` (unchanged in `HEAD`), reached by the new test's `-Infinity` `fromIndex`; it is independent of the round-2 changes (plain `[1,2].indexOf(2, -Infinity)`, `slice(-Infinity)` and `splice(-Infinity, 0)` hit the same line). Fixed as change 6 |
| 16 | Pins for change 6's test (`test/Array/fromindex-int64-ub.js`) | `test` 2143 -> 2144, `debug` 2195 -> 2196, and because `Array` is in the fulljit default selection `fulljit` 656 -> 657 with variants 675/655/674 -> 676/656/675; Linux `RECORDED_BASELINE` 2979/2439 -> 2980/2440. `tools/build/test_build_tools.py`: 130 tests OK against the live rlexe selection |
| 17 | Final gate cycle on changes 4, 5 and 6 | see "Batch gates" below |
| 18 | Correction to the survey figures in step 2 | those three were read from benchmarks that also time building the JS array inside the timed region. Three ops added at the end of `60_misc.js` build the array in setup instead: `TypedArray.set(jsArray)` is **13.9 ns per element**, not 17.5; `Array.from(jsArray)` is **120 ns per element** and `Int32Array.from(jsArray)` **134 ns per element** (`ta.set.jsarray.only.100k`, `arr.from.jsarray.only.100k`, `ta.from.jsarray.only.100k` in `ab-round2-final.txt`) |
| 19 | Final interleaved A/B of the committed binary (`tools/bench/results/perf-updates/ab-round2-final.txt`, 130 ops with `50_array.js`, 0 checksum mismatches) | changes 4 and 5 reproduce within 0.4%; the array operations change 6 touches (`indexOf`, `includes`, `lastIndexOf`, `slice`) are within 3%; two untouched clusters were followed up rather than written off: the allocation ops of step 12 (same artifacts, -49% and +133%) and four Map / Set string lookups at +7%..+11%, re-measured in isolation, see step 20 |
| 20 | Map / Set string lookups re-measured in isolation (three rounds, six repetitions, interleaved) | the +7%..+11% does not persist: `map.get.str.hit` +1.4%, +0.1%, -6.5%; `map.get.str.miss` -2.0%, -3.1%, +2.8%; `set.has.str.hit` +1.3%, +1.5%, -3.5%; `set.has.str.miss` -0.3%, +4.7%, -12.8%. The reference binary alone moves by a tenth between rounds for these ops (`map.get.str.hit` 127.95 / 123.48 / 136.76 ms), so the cluster in the full receipt was their run-to-run variance. Not a regression |
| 21 | Benchmark-suite receipts on the committed binary, same session and recipe | interleaved `check_perf_smoke.py` A/B (9 iterations, warmup 1): PASS `8/8`. Four-suite totals, reference vs committed binary (`--tier jit --iterations 5`), both `64/64` with `Octane/zlib.js` excluded as in round 1: per-test geomean of medians B/A SunSpider `1.022`, Kraken `0.968`, Octane `1.003`, JetStream `0.999`; sums of medians 173.0 -> 175.0 ms, 2026 -> 1958 ms, 530,957 -> 534,820, 3262.8 -> 3267.8. As expected the suites do not move: none of them is hot in typed-array search or cross-kind `set`; SunSpider's 1-10 ms tests swing 20-33% either way at its 1 ms timer resolution |

### Change 4 -- typed-array `indexOf` / `includes` / `lastIndexOf` scan the raw elements

**Code** (`lib/Runtime/Library/JavascriptArray.{h,cpp}`): `TemplatedIndexOfHelper<T>` and
`LastIndexOfHelper<T>` call an overload selected by the array kind; for a
`TypedArrayBase*` the overloads try `TypedArraySearch` first. When the search
value is a number primitive (`TaggedInt` or `JavascriptNumber`) the search is a
scan of the raw elements per kind (int8..uint32, float32, float64, Float16 via
`Float16::ToDouble`; BigInt64/BigUint64 never match a number). The scan
covers `[first, limit)` with `limit` capped at the live length, which is what
the generic loop's out-of-bounds reads see (0 when detached, shorter after a
resize). `indexOf` never matches NaN and returns at once; `includes` matches
any NaN element; +0 equals -0. Anything else -- a non-number search value
(only an out-of-bounds `undefined` can match, and only for `includes`), or an
unknown typed array kind -- returns "not handled" before anything is read and
the generic loop runs unchanged. No allocation, no user code, and the raw
buffer pointer is only held across the scan itself.

**Performance** (interleaved A/B, median of 4; per search over 1,048,576
elements; raw `tools/bench/results/perf-updates/ab-round2-typedarray-search.txt`):

| Operation | Round 1 (generic loop) | Round 2 (raw scan) | Delta |
|---|---:|---:|---:|
| `Int32Array.indexOf`, absent / last element | 3.71 / 3.71 ms | 0.34 / 0.34 ms | **-91%** |
| `Int32Array.includes`, absent / last element | 2.36 / 2.35 ms | 0.39 / 0.39 ms | -84% |
| `Int8Array.indexOf`, absent | 3.71 ms | 0.33 ms | -91% |
| `Uint32Array.indexOf`, last element (values outside the tagged-int range take the slower comparison path) | 9.23 ms | 0.37 ms | **-96%** |
| `Float64Array.indexOf`, last element | 10.48 ms | 0.34 ms | **-97%** |
| `Float64Array.includes(NaN)` | 9.46 ms | 0.50 ms | -95% |
| `Float64Array.indexOf(NaN)` | 10.48 ms | immediate | -100% |
| `Int32Array.lastIndexOf`, absent | 3.72 ms | 0.38 ms | -90% |
| `Int32Array.indexOf` with a string argument (generic path) | 6.45 ms | 6.45 ms | unchanged |

**Tests.** New `test/typedarray/typedarray-search-raw.js` (rlexe: default and
`-CollectGarbage`): every typed array kind x random stored values x random
number and non-number search values x every `fromIndex` shape, against a
plain-Array reference; pinned cases for signed zero, NaN, wrapped and
clamped values, float32/float16 rounding, out-of-range and infinite search
values, BigInt arrays, boxed numbers, `Array.prototype.*.call(typedArray)`,
and detach / resize during `fromIndex` evaluation. The file passes unchanged
on the round-1 binary (it pins existing behavior). Test262
`TypedArray/prototype/{indexOf,includes,lastIndexOf}`: `260/260` on both
binaries. Run so far: interpreter, full JIT, default and `-CollectGarbage` on
both binaries; the in-tree `typedarray` suite with the default variants.
Untouched ops in the receipt: the regex ops +3%..+6%, `obj.write.keyed` +4.4%
and `eval.global.small` +4.6% sit at the top of the noise band documented in
round 1 (none of them calls the changed code); `obj.keys` reads 0.03 -> 0.06 ms,
a ~40 us op that shows 0.03, 0.04 or 0.06 from receipt to receipt (timer
resolution). Batch gates: see "Batch gates" below.

### Change 5 -- `%TypedArray%.prototype.set` converts the raw elements for a typed-array source of another kind

**Code** (`lib/Runtime/Library/TypedArray.cpp`, plus a `double` overload of
`JavascriptConversion::ToUInt8Clamped` in `lib/Runtime/Language/JavascriptConversion.{h,inl}`).
`TypedArrayBase::Set` already copies with `memmove` when the source has the
same type id, or is an integer kind of the same element size (except Int8 into
Uint8Clamped). Every other typed-array source in another buffer went element by
element: `DirectSetItemNoDetachCheck(offset + i, source->DirectGetItemNoDetachCheck(i))`,
i.e. read the element, box it as a Number, run the destination kind's
conversion, store. `RawSetFromTypedArray` now applies the same two conversions
to the raw elements when both kinds are number kinds, and returns false for a
BigInt source or destination so that the per-element loop (and the TypeError it
raises) is unchanged. Sources in the same buffer keep the existing
temporary-array path. No allocation, no user code; the range was checked by
the caller and the buffers are both attached.

- Integer sources (int8..uint32) hold exact integers, so the destination
  element is integer arithmetic: a narrowing cast for the integer kinds,
  `ClampInteger` for Uint8Clamped, an exact widening for float32 / float64 and
  `Float16::ToBits` for Float16.
- Floating sources (float32, float64, Float16) widen to a Number and go
  through the conversions the per-element path uses: the integer kinds are
  casts of the inline `JavascriptMath::ToInt32Core` (which is what
  `JavascriptConversion::ToInt8 / ToUInt8 / ToInt16 / ToUInt16 / ToInt32 / ToUInt32(double)`
  are), `ToUInt8Clamped(double)` for the clamped kind, and the float kinds
  store the Number.
- NaN bits: reading an element boxes it with `JavascriptNumber::ToVarWithCheck`,
  which replaces any NaN by the canonical quiet NaN of the same sign (read off
  the machine code of the reference binary: `Float32Array::DirectGetItem`
  widens the element and tail-calls `ToVarWithCheck`). The raw path applies the
  same rule, so the stored bytes are identical to the per-element path's. (V8
  keeps the payload instead; the spec leaves NaN encodings to the
  implementation. This change preserves this engine's behaviour, it does not
  change it to V8's.)

**Performance** (interleaved A/B, median of 4; per 1,048,576-element copy,
60 copies per timed sample; raw
`tools/bench/results/perf-updates/ab-round2-typedarray-set.txt`, which also
carries the change 4 numbers on the same binary):

| `set` source -> destination | Round 1 (per-element) | Round 2 (raw) | Delta |
|---|---:|---:|---:|
| Int32 -> Float64 | 2.11 ms | 0.14 ms | **-93%** |
| Int32 -> Uint8 | 2.04 ms | 0.05 ms | **-97%** |
| Uint8 -> Int32 | 2.05 ms | 0.08 ms | **-96%** |
| Float64 -> Int32 | 7.46 ms | 0.68 ms | **-91%** |
| Float64 -> Float32 | 4.42 ms | 1.02 ms | -77% |
| Float32 -> Float64 | 4.43 ms | 1.02 ms | -77% |
| Int32 -> Int32 (same kind: memmove, untouched) | 0.084 ms | 0.089 ms | +5%, inside the noise band |
| JS array -> Int32Array (untouched path) | 1.66 ms per 100k | 1.67 ms | unchanged |

For scale, the same-kind memmove is 0.09 ms per million elements, so integer
copies are now within about 2x of `memcpy`; float <-> float costs 1.0 ns per
element (a scalar widen plus the NaN check). The binary grows by 16.7 KB for
the loop instantiations.

**Tests.** New `test/typedarray/typedarray-set-raw.js` (rlexe: default and
`-CollectGarbage`): all 12 x 12 source and destination kinds with hostile
values (random bit patterns written through raw views, so NaNs with arbitrary
payloads, infinities, -0 and subnormals all appear, plus pinned edge values),
six lengths x three offsets, 200k-element copies, and views over one buffer;
every result is compared byte for byte against a reference copy, which is the
per-element copy (`dst[offset + i] = src[i]`) for the kinds that convert
element by element and a bitwise copy for the pairs `set` memmoves. Also
pinned: the NaN canonicalization rule, the conversion table for -0 / infinities
/ out-of-range values (generated from V8), resizable buffers, offsets, and
the `RangeError` / `TypeError` cases, including a detach during the offset
coercion. The file passes unchanged on the round-1 binary, so it pins existing
behaviour; the candidate is byte-identical to it. Mutation checks are logged
in steps 10 and 11.

**Gates run so far:** both new test files pass on the reference binary and the
candidate in interpreter, full JIT, default and `-CollectGarbage` modes, and
with three other PRNG seeds. Test262 `TypedArray/prototype/set`: `218/220` on
the candidate, the same two failures as round 1 (`set/length.js`: this engine
reported `TypedArray.prototype.set.length` as 2 where Test262 requires 1;
unrelated to that change, fixed afterwards in the out-of-scope change below). The in-tree `typedarray` and `es6` suites pass with the default
variants. Batch gates: see "Batch gates" below.

### Measurement caveats found in this round

- Two untouched allocation ops read far outside the noise band in the full
  A/B: `ta.new.zero.1m` -49% and `ta.rab.create` +204%.
  - `ta.rab.create` is bimodal (1.7 vs 5-8 ms) in all three frozen binaries
    across 12 alternating runs: kernel VM state, not tied to any binary.
  - `ta.new.zero.1m` was consistently 3.7-4.2 ms in the candidate and
    7.5-8.1 ms in both older builds, yet alone each binary takes the same
    50 us per 4 MB allocation, and moving the five new `set` ops after it in
    the benchmark file makes both fast (3.2 / 3.6 ms). The difference is
    process state left by the preceding ops: when an op ahead of it gets much
    faster, GC / page-reclaim timing for the next allocation-heavy op changes.
    It is not the allocation path.
  - Treat both ops as uninformative whenever an op ahead of them in the file
    changes speed.

### Change 6 -- a start argument below the int64 range is undefined behaviour in `JavascriptArray::GetFromIndex`

A correctness fix found by the change 4 test under UBSan, not a performance
change.

**Code** (`lib/Runtime/Library/JavascriptArray.h`): `GetFromIndex` (used by
`indexOf` / `includes` on arrays and typed arrays, `slice`, `splice` and the
typed-array `subarray`) computed `max(0i64, (int64)(value + length))` for a
negative start. `value` is `ToInteger`'s result, so for `-Infinity` or a
negative integer below -2^63 the conversion to `int64` is undefined behaviour;
it happened to yield 0 on ARM64 and x64, which is the specified result. The
start now clamps to 0 first and only converts an integer in `(0, length]`,
which is exact. Results are identical wherever the old expression was defined
(the new test also passes on the unfixed round-1 binary in all four modes).
The sibling `GetFromLastIndex` already tested `value + length < 0` before
converting and is unchanged.

**Test.** New `test/Array/fromindex-int64-ub.js` (rlexe: default): starts of
`-Infinity`, `-Number.MAX_VALUE`, `-1e300`, `-2^63`, `-2^63 - 1e15`, `-2^80`
and `-2^62` through `indexOf`, `includes`, `lastIndexOf`, `slice`, `splice`,
typed-array `slice` / `subarray`, a coerced start and the generic-object
forms, with the near-boundary and positive extremes; expected values were
generated from V8.

### Batch gates (round 2)

Final pins (`tools/build/gate_counts.json`): `test` 2139 -> 2144 and
`debug` 2191 -> 2196 for the five new rlexe entries; `fulljit` 656 -> 657 with
variants 675/655/674 -> 676/656/675, because `Array` is in that selection and
`typedarray` is not (`--all-jit-suites` therefore moved by the one Array
entry). Linux `RECORDED_BASELINE` 2975/2435 -> 2980/2440 in
`check_regression_linux.py` and `test_build_tools.py`, unverified locally as in
round 1. `tools/build/test_build_tools.py`: 130 tests OK.

**First cycle -- sources with changes 4 and 5 only (before change 6).** These
numbers describe those sources, not the commit; the final cycle follows below.

| Gate | Result |
|---|---|
| `zig build check` (`test`) | exit 0: regression `2143/0` |
| `zig build -Dprofile=debug-static check` | exit 0: regression `2195/0` (`typedarray` `71/0`); the first run failed on the 60 s timeout, see step 13 |
| `zig build -Dprofile=jit -Dwasm=true check check-fulljit check-wasm check-wasm-jit check-gcstress` | exit 0: `check-fulljit` `967/0`, `check-wasm` `407/407`, `check-wasm-jit` `280/407` (the recorded expectation), `check_jit` PASS, metadata PASS, `check-gcstress` PASS (in-thread and concurrent) |
| `check-sanitize` on `test` and `jit -Dwasm=true`, ASan and UBSan | all exit 0: jit ASan `37/37`, jit UBSan `37/37`, test ASan `35/35`, test UBSan `35/35` legs |
| The two new files under the sanitized jit builds | ASan clean in interpreter, full JIT, default and `-CollectGarbage`; `typedarray-set-raw.js` clean under UBSan; `typedarray-search-raw.js` under UBSan reported the pre-existing `GetFromIndex` undefined behaviour (change 6) |

**Final cycle -- the committed sources (changes 4, 5 and 6).**

| Gate | Result |
|---|---|
| `zig build check` (`test`) | exit 0: regression `2144/0` |
| `zig build -Dprofile=debug-static check` | exit 0: regression `2196/0` |
| `zig build -Dprofile=jit -Dwasm=true check check-fulljit check-wasm check-wasm-jit check-gcstress` | exit 0: `check-fulljit` `968/0` (default selection `657/0`: Basics 48, Array 127, Function 69, Regex 46, es6 226, es7 141), `check-wasm` `407/407`, `check-wasm-jit` `280/407` (the recorded expectation), `check_jit` PASS, metadata PASS, `check-gcstress` PASS (in-thread and concurrent) |
| `check-sanitize` on `test` and `jit -Dwasm=true`, ASan and UBSan | all exit 0: jit ASan `37/37`, jit UBSan `37/37`, test ASan `35/35`, test UBSan `35/35` legs |
| The three new files under the sanitized jit builds | 24 runs (ASan and UBSan, three files, interpreter / full JIT / default / `-CollectGarbage`), all clean; the search test is UBSan-clean after change 6 |
| In-tree suite under the sanitized jit builds (`runtests.py -t --variants disable_jit`, whole suite by accident: the folder filter needs the `test/` prefix) | UBSan `2144/0` with `halt_on_error=1`, i.e. the entire suite; ASan `1714/0`, the suite minus the `exclude_sanitize_address` tags |
| Full Test262, runner defaults as in round 1 (`out/test262-round2-full`; `ch` `190d760e2cdd2f39...`, dylib `87f44859adaa3f07...`) | `92,169 passed / 972 failed / 902 skipped` of 93,141 (round 1: `92,176 / 965 / 902`). Every family the changes touch is identical before and after: `TypedArray/prototype` `indexOf` `86/0`, `includes` `90/0`, `lastIndexOf` `84/0`, `slice` `184/0`, `subarray` `134/0`, `set` `218/2` (the same two `set/length.js`); `Array/prototype` `indexOf` `401/0`, `includes` `60/0`, `lastIndexOf` `395/0`, `slice` `142/0`, `splice` `162/0`; `Uint8ClampedArray` `28/0`; `JSON` `500/0`. The rest of the join (`out/perf/gates-round2/test262-diff.txt`): (1) `Atomics/waitAsync/no-spurious-wakeup-*`, 11 pass -> fail and 5 fail -> pass (`190/12` -> `184/18` of 202). Re-measured in isolation on the same quiet machine: the reference fails 11 of 202 with default parallelism and 11 with `--jobs=1`, the candidate 10 and 12, and one binary's failing sets differ between its own two runs (22 scenarios in the union, 6 in all four). Flaky in both directions on both binaries, as measured in round 1. (2) `Temporal/Now/instant/return-value-value.js` (default scenario only), 1 pass -> fail: a wall-clock assertion between `Date.now()` and `Temporal.Now.instant()` that runs no changed code; `24/24` in isolated harness runs on each binary, and a probe of the same three reads behaves identically on both (the failing condition did not occur in 1.2 million iterations on either). Recorded here as a second timing-flaky test, not previously documented. (3) `ThrowTypeError/unique-per-realm-non-simple.js`: the same failure, its message differing only by a temp-file name |

### Next candidates (investigated, not implemented)

- **`JSON.stringify` of string-heavy documents.** `JSONStringBuilder::EscapeAndAppendString`
  calls the out-of-line `AppendCharacter` once per character with a bounds
  assert, about 4.5 ns per character on the surveyed 275 KB document (0.93 ms,
  against 0.064 ms for `JSON.parse`). Copying each run of characters that need
  no escaping with one `AppendBuffer`, and keeping the per-character switch
  for the rest, removes most of that; the set of run characters must be
  exactly the ones that reach the switch's final `else` (not `"`, `\`, the
  five short escapes, anything below 0x20, or a surrogate).
- **`Array.from(jsArray)` / `TypedArray.from(jsArray)`**: 120 / 134 ns per
  element. Read, not yet measured in isolation or changed:

  - `Array.from` (`JavascriptArray::EntryFrom`, `JavascriptArray.cpp`) calls
    `GetMethod(items, @@iterator)` (observable: a getter there must run once),
    constructs the result through `constructor` when it is a constructor, and
    then goes through the iterator protocol for every element: `next()`, its
    fresh result object, and `CreateDataProperty` on the new array.
  - `TypedArray.from` (`TypedArrayBase::EntryFrom`) always takes the iterator
    route (`IteratorToList`, or `CreateNewInstanceFromIterator`) and then
    stores element by element.
  - The typed-array *constructor* already has a guarded fast path
    (`TypedArray.cpp`, "Only skip IteratorToList for contiguous, hole-free
    primitive arrays"): the iterator method is
    `library->EnsureArrayPrototypeValuesFunction()`, the source is a non-ES5,
    non-cross-site *unboxed* int or float array with
    `IsFillFromPrototypes()` false, and
    `!JavascriptLibrary::ArrayIteratorPrototypeHasUserDefinedNext(scriptContext)`.
    A plain array of tagged values does not qualify, so it still pays the
    full protocol.
  - A fast path for `Array.from` and `TypedArray.from` over any non-ES5
    array would reuse those three identity checks, and then per element:
    read the live length, read `Get(items, k)` (own element from the
    segments; hole or accessor through the generic path, which may run user
    code), call the map function, and `CreateDataProperty(A, k, value)` -- a
    define, not a store, because a setter-less accessor at that index on
    `Array.prototype` must not make it fail. After any user code the source's
    segments and length are read again (the pattern of change 8). It applies
    only when `constructor` is absent or the built-in `Array` and the created
    object is a plain non-ES5 array; everything else keeps the generic path.
  - Hazards to test before trusting it: `%ArrayIteratorPrototype%.next`
    replaced; `Symbol.iterator` replaced or behind a getter; accessors on the
    array; prototype getters and data properties at indices; a map function
    that truncates or grows the source or detaches a typed-array target; an
    exception leaving a partially built result; a cross-realm source (no fast
    path: another realm's `values` function is a different object).
- **`TypedArray.set(jsArray)`**: 13.9 ns per element in `SetObject`, which
  goes through the fully generic `JavascriptOperators::GetItem` for every
  element. `JavascriptArray::DirectGetItemAt<T>(index, &out)` returns false for
  a hole and the own element otherwise, so a per-element fast path (own
  element that is a number -> direct conversion, as in change 5; anything else
  -> the existing `GetItem` + `DirectSetItem`) keeps prototype getters and
  detach-during-conversion observable without a whole-array density check.

### Historical checkpoint after round 2

- Round 2 is commit `a23ee5429`, followed by the typed-array `length`
  conformance fix. The initial reference binary, before C1-C7, was frozen in
  `out/perf-conformance/jit/` (`ch` `190d760e2cdd2f39...`, dylib
  `916e103cbfcb77b8e...`); its full Test262 results
  (`out/test262-conformance-full`, `92,179 / 962 / 902 skipped`) are the
  "before" for the next comparison. (`out/perf-round2/jit/`, dylib
  `87f44859adaa3f07...`, is the pre-conformance-fix binary and
  `out/test262-round2-full` its Test262 run.)
- Tooling notes: `tools/test262/run.py` accepts `--jobs=1` or `--jobs 1`,
  and `--binary` must exist exactly as given; `test/runtests.py`
  wants `--binary` as an absolute path, `-t` or `-d`, and suite folders with
  the `test/` prefix (`test/typedarray`); with `--sanitize address` it also
  skips every test tagged `exclude_sanitize_address`; the debug gate runs ten
  tests in parallel with a 60 s limit per test, and an assert-enabled
  interpreted build is roughly twenty times slower than release for
  element-by-element reference loops.

## Out-of-scope change requested by the owner: typed-array builtin `length`

**Why a change that is not a performance change is in this record.** While
verifying change 5 I reported a pre-existing conformance gap I had noticed:
Test262 `TypedArray/prototype/set/length.js` requires
`%TypedArray%.prototype.set.length === 1` and this engine reported 2. I left
it alone as unrelated. The owner then instructed that non-compliance with the
specification should be fixed, in its own commit, and that this record say why
something outside the task's scope was changed. That is this section. It is a
conformance fix to an observable property value, not a performance change; no
benchmark in this record moves because of it.

**What "the spec says" means here, and a correction.** The specification is
ECMA-262, not an internal document. My evidence for the required values is the
Test262 suite that accompanies it (each file names the specification clause)
and V8; I did not open the ECMA-262 prose. For the abstract constructor the
Test262 file quotes it: "The length property of the %TypedArray% constructor
function is 0". For `set`, Test262's expectation and V8 agree on 1. My earlier
wording in this log ("the spec says 1") was a paraphrase of that, and the
precise statement is "Test262 requires 1 and V8 returns 1".

**Checked before changing anything.**

- How this engine defines a builtin's `length`: `AddFunctionToLibraryObject`
  stores it as an ordinary property with `PropertyConfigurable`
  (`{ [[Writable]]: false, [[Enumerable]]: false, [[Configurable]]: true }`),
  which is already what the specification requires, and the number is used for
  that property only. So the attributes were right and the fix could only be
  a value.
- The whole typed-array family against V8 (28 shared `%TypedArray%.prototype`
  methods, the four `Uint8Array`-only methods, the four accessors, the statics,
  the abstract and the concrete constructors): exactly two differences,
  `%TypedArray%.prototype.set` (2, V8 1) and the abstract `%TypedArray%`
  constructor (3, V8 0; it looked like the concrete constructors' `3` had been
  reused). There is no JS-implemented builtin variant for typed arrays, so the
  native registration is the only definition.
- Test262's `length` / arity tests engine-wide, from the full run of the
  pre-fix binary: 1,197 scenarios, 13 failing in 7 files. Nine are unimplemented
  features rather than length bugs (`ShadowRealm` and `AbstractModuleSource`
  are not defined). The other four scenarios are the two typed-array gaps
  above, in default and strict mode.

**The change** (`lib/Runtime/Library/JavascriptLibrary.cpp`, two constants):
`%TypedArray%` constructor `length` 3 -> 0, and `%TypedArray%.prototype.set`
2 -> 1; the concrete constructors keep 3 (`Int8Array ( object [ , byteOffset
[ , length ] ] )`). Both are in the commit because they are the same defect
class in the same registration block and both are Test262 failures.
Observable consequences: the two property values, and the lengths
`Function.prototype.bind` derives from `set.length` (`set.bind(ta).length` 2 ->
1, `set.bind(ta, source).length` 1 -> 0, as V8). Calling `set` is unchanged
(one or two arguments, the `TypeError` without a source, the `RangeError` for
an out-of-range offset). One in-tree assertion had encoded the wrong value,
`test/typedarray/Uint8ClampedArray.js` (`set.length === 2`), and now asserts 1.

**Test.** New `test/typedarray/typedarray-builtin-lengths.js` (rlexe: default):
the `length` value and attributes of every function in the family, the
accessors, the statics, the abstract and the twelve concrete constructors, the
bound-function lengths, and that `set` still behaves the same. Expected values
were generated from V8. The file passes on the fixed build in interpreter, full
JIT, default and `-CollectGarbage` modes and fails on the pre-fix binary with
`expected: 1, actual: 2`.

**Verification on these sources.**

- In-tree `typedarray` suite, default variants: `71/0` in each (one more entry
  than before, the new test).
- Test262 `test/built-ins/TypedArray/**`: `2884 / 6` -> `2888 / 2` of 2,890
  scenarios; the four flipped scenarios are exactly the two `length.js` files
  in default and strict mode, nothing went from pass to fail, and the two
  remaining failures (`prototype/sort/sort-tonumber.js`, a host detach helper
  failing) failed before as well and are unrelated.

**What the checks caught.** Before changing anything I had grepped the tests
for the old values and written that no other test depended on them. The first
gate cycle proved that wrong: three places recorded the non-conformant
numbers, and all three profiles failed on two of them.

- `test/es6/ES6TypedArrayExtensions.js` asserted `%TypedArray%.length === 3`
  and `set` length 2 directly. Both assertions now carry the required values.
- `test/typedarray/Uint8ClampedArray.js` asserted `set.length === 2` (this one
  the grep did find).
- `test/DebuggerCommon/TypedArray.js.dbg.baseline`: the debugger's inspection
  of `Int8Array.__proto__` (the abstract `%TypedArray%`) records its
  `length`. The debugger run wrote a `.rebase` file; compared structurally as
  JSON against the committed baseline there was exactly one differing path,
  `evaluate/Int8Array/#__proto__/length`: `number 3` -> `number 0`. The
  committed baseline was changed at that one line with its CRLF format
  intact, and the debugger run no longer produces a rebase.

Lesson for whoever touches a builtin's `length` next: a grep for `.length ===`
does not find the consumers; the suites do. Two false alarms are recorded so
they are not repeated: the `check_feature_suites` lines ending in `OOPS` are
the checker's negative self-tests (the real verdicts were `PASS 28/28` and
`23/23`), and running the default test variants against `zig-out/bin/ch`
fails every test when the last build installed there was a sanitizer build of
the `test` profile (use an explicit non-sanitized build such as
`out/jit/bin/ch`).

**Sanitizers on this engine source** (the engine did not change afterwards,
only tests and baselines): `check-sanitize` jit ASan `37/37`, jit UBSan
`37/37`, test ASan `35/35`, test UBSan `35/35`, all exit 0.

**Full Test262**, same runner defaults, per-scenario join against the full
run of the pre-fix binary (`out/test262-conformance-full`):
`92,169 / 972` -> `92,179 / 962` of 93,141 (902 skipped). Fourteen scenarios
went from fail to pass: the four `length.js` scenarios that are the point of
the change, nine in the `Atomics/waitAsync` flaky family, and the
`Temporal/Now/instant/return-value-value.js` scenario that was flaky in the
previous run. Four went from pass to fail, all in the `Atomics/waitAsync`
family. No other scenario changed in either direction.

**Gates on the committed sources** (`ch` `190d760e2cdd2f39...`, dylib
`916e103cbfcb77b8e...`):

| Gate | Result |
|---|---|
| `zig build check` (`test`) | exit 0: regression `2145/0`, feature suites `23/23` |
| `zig build -Dprofile=debug-static check` | exit 0: regression `2197/0` |
| `zig build -Dprofile=jit -Dwasm=true check check-fulljit check-wasm check-wasm-jit check-gcstress` | exit 0: `check-fulljit` `968/0` (default selection `657/0`, `es6` `226/0`), `check-wasm` `407/407`, `check-wasm-jit` `280/407` (the recorded expectation), `check-gcstress` PASS, metadata PASS, feature suites `28/28` |
| `check-sanitize` on `test` and `jit -Dwasm=true`, ASan and UBSan | all exit 0: `37/37`, `37/37`, `35/35`, `35/35` legs (engine source identical; run before the test and baseline corrections, which do not touch the engine) |
| Full Test262 | `92,169 / 972` -> `92,179 / 962`; see above |

Pins: `test` 2144 -> 2145 and `debug` 2196 -> 2197 for the new rlexe entry;
`fulljit`, its variants and `--all-jit-suites` are unchanged (typedarray is in
none of those selections; a first version of the lineage note said 968 -> 969
and was corrected to what the gate reported). Linux `RECORDED_BASELINE`
2980/2440 -> 2981/2441, unverified locally as before. `test_build_tools.py`
130 OK, `test_bench_tools.py` 17 OK.

No benchmark receipt changes: this commit alters two property values and
nothing on any timed path. For round 3 the reference binary is this commit's
build, frozen in `out/perf-conformance/jit/` (same `ch`, dylib
`916e103cbfcb77b8e...`); its full Test262 results (`out/test262-conformance-full`,
`92,179 / 962 / 902 skipped`) are the "before" for the next comparison. It
supersedes the historical round-2 note above, which named `out/perf-round2/jit/`.

## Out-of-spec behaviour: triage and fixes

**Mandate.** After the typed-array `length` fix the owner instructed: continue
the performance work, and fix anything found to be out of specification as
its own individual commit, with a note here. Each fix has its own subsection
below with what the specification requires, the change, and its verification.

**Triage of the full Test262 run of `5ef680c63`** (962 failing scenarios of
93,141; `out/test262-conformance-full`), by family. This is the list the fixes
are worked from; "status" is updated as each is resolved.

| Family | Scenarios | Classification | Status |
|---|---:|---|---|
| `language` (source-phase imports, import-defer, decorators, unicode property escapes, tail calls, top-level await, ...) | 523 | unimplemented features or feature-level gaps | not attempted; each is a project of its own |
| `ShadowRealm`, `AbstractModuleSource` | 132 | not defined: unimplemented features | not attempted |
| `RegExp` unicode property escapes, `annexB` legacy regexp | 173 | feature-level gaps | not attempted |
| `Error` stack accessor (`error-stack-accessor`) | 70 | feature-level gap (accessor `stack`) | not attempted |
| `Atomics/waitAsync` no-spurious-wakeup, timeouts | ~14 | wall-clock flaky (measured: 10-12 of 202 fail on any binary) | not a bug |
| `Symbol.prototype.description` | 6 | spec bug: `Symbol().description` is `""`, must be `undefined` | **fixed, C10** (diagnosed in the verification pass; 5 scenarios as first counted, 6 in the full run) |
| `Object.prototype.__lookupGetter__` / `__lookupSetter__` | 8 | spec bug: walks past an own data property to a prototype accessor | **fixed, C1** |
| `Proxy` | 16 | spec bugs: a revoked proxy is rejected as `new Proxy` target/handler (12 scenarios); null or missing trap with a proxy as target (4) | revoked: **fixed, C5**; `preventExtensions` missing trap (2): fixed by C2; `deleteProperty` null trap (2): **fixed, C7** (a String exotic object bug). The `Proxy` tree is now `607/0` |
| `Object.preventExtensions` with a proxy trap returning false | 2 | spec bug: must throw `TypeError` | **fixed, C2** |
| TypedArray `[[Set]]` with an invalid canonical numeric index | 4 | spec bug: with a typed array in an object's prototype chain, a store of an index that is not valid for it creates a property on the object | **fixed, C9** (diagnosed in the verification pass) |
| `ThrowTypeError` identity for unmapped `arguments` | 1 | spec bug: `callee` accessor is not the realm's `[[ThrowTypeError]]` function | open, investigated (below) |
| `ArrayIteratorPrototype.next` on an object without own iterator slots | 2 | spec bug, root cause in `Object.create`: `Object.create(iterator)` yields an object the engine accepts as an array iterator | open, diagnosed (below). Cause found later: the bundle's JavaScript iterator accepts it; the native `EntryNext` passes the test (round 3, continued) |
| `String.prototype.search` with a searcher whose `@@search` is undefined | 2 | spec bug: with a primitive regexp argument the builtin receives the raw receiver, not the string `S` (same in `match`) | **fixed, C3** |
| `SharedArrayBuffer` from another realm's constructor | 2 | spec bug: takes the current realm's prototype instead of the constructor's realm | **fixed, C12** |
| `String.prototype.replace` / `split` with a user `@@` method and no second argument | 0 (not in Test262; found by a differential probe) | spec bug: one argument passed instead of two | **fixed, C4** |
| `Symbol.prototype[Symbol.toPrimitive]` on a wrapper | 2 | spec bug: with the exotic method deleted a Symbol wrapper must use `OrdinaryToPrimitive`; the engine converts it as a primitive | **fixed, C11** |
| `Atomics/notify/undefined-index-defaults-to-zero.js` | 2 | spec bug: `Atomics.notify(ta)` threw `RangeError`; index and count are optional. The timeout was a side effect (below) | **fixed, C6** |
| `TypedArray/prototype/sort/sort-tonumber.js`, `ArrayBuffer/prototype/immutable/return-immutable.js` | 2 each | test-host detach helper, not the engine (below) | classified, not fixed |
| `ThrowTypeError/unique-per-realm-non-simple.js` (negative-phase record) | 1 | harness classification of the same test as above | n/a |
| Spread of an Array whose iterator method is another function from the JS-builtins bundle | 0 (not in Test262; found by reading the guard while attributing the array iterator's cost) | spec bug: only `values` may be short-cut; `keys`, `entries`, `forEach`, `Math.max`, another realm's `values` were skipped | **fixed, C8** (default library only; `-JsBuiltIn-` was right) |

Method note: for each fix the required behaviour is taken from the Test262
file's own quotation of the specification (its `info` block) and checked
against V8; the ECMA-262 prose itself was not opened at the time. In the
verification pass it was opened for the `String.prototype` regexp methods
(C3, C4) and `%ArrayIteratorPrototype%.next` (round 3, step 19): the fixes
stand, and the C3 note needed the corrections recorded there.

### C1. `__lookupGetter__` / `__lookupSetter__` stop at the first own property

- **Required** (Test262 `Object/prototype/__lookupGetter__/lookup-own-data.js`,
  `lookup-proto-data.js` and the `__lookupSetter__` twins, quoting the
  specification: "Repeat: a. Let desc be ? O.[[GetOwnProperty]](key). b. If
  desc is not undefined, then i. If IsAccessorDescriptor(desc) is true,
  return desc.[[Get]]. ii. Return undefined."). V8 agrees.
- **Was:** both entry points used `JavascriptOperators::GetAccessors`, which
  walks the whole chain for the first *accessor* and skips data properties, so
  a data property shadowing a prototype accessor did not end the search.
- **Change** (`lib/Runtime/Library/JavascriptObject.cpp`): one helper,
  `LookupAccessor`, shared by both entry points. Per level it makes exactly
  one `[[GetOwnProperty]]` call, as the specification does; combining the
  accessor lookup with a separate own-property check would have called a
  Proxy's `getOwnPropertyDescriptor` trap twice. An accessor yields its
  getter or setter (possibly `undefined`); a data property ends the search.
- **In-tree:** `test/es6/definegettersetter.js` asserted the old behaviour in
  two places ("looks for the first accessor property, skipping all others");
  both now assert `undefined`. Its baseline did not change.
- **Verification:** Test262 `__lookupGetter__` / `__lookupSetter__` trees
  `56 / 8` -> `64 / 0`, exactly those eight scenarios and none the other
  way; in-tree `es6` suite `241/0` and `226/0` (default variants) on the jit
  build. Full gates and the full Test262 join for this batch follow under
  "Batch C gates".

### C2. `Object.preventExtensions` throws when `[[PreventExtensions]]` returns false

- **Required** (Test262 `Object/preventExtensions/throws-when-false.js`,
  quoting the specification: "2. Let status be ? O.[[PreventExtensions]]().
  3. If status is false, throw a TypeError exception."). V8 throws a
  `TypeError` ("trap returned falsish").
- **Was:** `EntryPreventExtensions` called `object->PreventExtensions()` and
  discarded the result, so a Proxy trap returning `false` (or anything falsy)
  was silently accepted.
- **Change** (`lib/Runtime/Library/JavascriptObject.cpp`): a `false` result now
  throws `TypeError` "Proxy trap `preventExtensions` returned false"
  (`JSERR_ProxyTrapReturnedFalse`, an existing code). The throw is gated by
  `ThreadContext::RecordImplicitException()`, the pattern the proxy code
  already uses: in the JIT's probe mode with implicit calls disabled, a
  `false` only reports that the operation needs an implicit call and the
  caller retries, so nothing is thrown then. Checked under 300,000
  JIT-compiled iterations: the throw still happens and a conforming trap
  (which also prevents extensions on its target) still passes.
- **In-tree:** `test/es6/proxybugs.js`, "revoking the proxy in
  preventExtensions trap", called `Object.preventExtensions` on a trap that
  returns `undefined` and asserted that nothing was thrown; the specification
  requires a `TypeError` there (the target is still extensible and the trap
  result is falsy), and V8 throws one. It now asserts the throw and still
  checks the trap ran.
- **Verification:** Test262 `Object/preventExtensions`, `Object/seal`,
  `Object/freeze`, `Object/isExtensible`, `Reflect/preventExtensions` trees
  `462 / 2` -> `464 / 0`, exactly those two scenarios and none the other
  way; in-tree `es6` `241/0` and `226/0`, `es7` `141/0`, `Bugs` `110/0` and
  `105/0`. Batch gates follow under "Batch C gates".

### C3. `String.prototype.match` / `search` pass the string `S` to a created regexp

- **Required** (Test262 `String/prototype/search/invoke-builtin-search-searcher-undef.js`,
  quoting the specification: a searcher that *has its own* `@@search` is
  called with the original receiver `O`; otherwise "Let rx be
  RegExpCreate(regexp, undefined). Return Invoke(rx, @@search, « S »)" with
  `S` the string). The same two-case shape holds for `match`.
- **Was:** when the regexp argument is a primitive (so the engine creates the
  regexp and then invokes the method on it), the fallbacks of both `match` and
  `search` forwarded the *original* arguments, so a `String` wrapper receiver
  (or any non-string receiver) reached the method unconverted.
- **Change** (`lib/Runtime/Library/JavascriptString.cpp`): both fallbacks now
  call the method with the converted string. A searcher with its own method
  still receives the raw receiver, as before and as the specification requires.
- **Found by a differential probe** of `match` / `replace` / `search` /
  `split` on wrapper and number receivers, on the primitive-regexp path and
  the own-method path, against V8. `match` had the same bug as `search`
  without a Test262 test for it; the probe also surfaced C4 below. One
  assumption of mine was corrected by the probe: I expected the own-method
  path to pass the string too, but the specification and V8 pass the receiver.
- **Re-verified in the verification pass, against the current text.** The
  wording above is the edition Test262's file quotes. ECMA-262 today
  (`spec.html`, read 2026-12-09) is:

  > String.prototype.search ( regexpOrPattern ): 1. Let thisValue be the this
  > value. 2. Perform ? RequireObjectCoercible(thisValue). 3. If
  > regexpOrPattern is an Object, then a. Let searcher be ?
  > GetMethod(regexpOrPattern, %Symbol.search%). b. If searcher is not
  > undefined, then i. Return ? Call(searcher, regexpOrPattern, « thisValue »).
  > 4. Let string be ? ToString(thisValue). 5. Let regexp be ?
  > RegExpCreate(regexpOrPattern, undefined). 6. Return ? Invoke(regexp,
  > %Symbol.search%, « string »).

  Two corrections to this note follow from it. A searcher found on an Object
  argument, own **or inherited**, is called on that argument with the raw
  `thisValue`; "has its own" in the first bullet was wrong. And the string is
  produced only on the `RegExpCreate` path, which a primitive argument, an
  Object without the method, and `undefined` / `null` all take. The fix is in
  that path and is right. The engine was compared with V8 on both paths for
  `match`, `search`, `replace`, `split`, `matchAll` and `replaceAll`, with
  object, wrapper, number and primitive receivers: identical, including that
  `RegExpCreate(null)` yields `/null/` and `RegExpCreate({})` yields
  `/[object Object]/` (RegExpInitialize: only `undefined` is the empty
  pattern).
- **Regression tests.** `test/es6/regex-symbols.js` already guards the
  created-regexp path for an object receiver (its assertion, which had encoded
  the bug, is the one corrected in C4's commit below), and failed on the
  pre-fix build in 6 of its 122 cases. `test/es6/regex-symbol-dispatch.js`
  (added in the verification pass) pins the whole dispatch rule on both paths:
  four receivers (String wrapper, number, object with `toString`, primitive),
  five arguments that take the `RegExpCreate` path, an inherited and an own
  method, no `ToString` before an Object argument's method, and no lookup of a
  method on a primitive argument's prototype. 228 checks, validated on V8;
  the build before C1 fails 30 of them, all "the method did not get the
  string".
- **Verification:** Test262 trees for `String/prototype/{match, search,
  replace, split, matchAll, replaceAll}` and `RegExp/prototype/*/*`:
  `1642 / 6` -> `1648 / 0` over the same 1,648 scenarios (the two
  `search` scenarios flip, nothing the other way); in-tree `Strings` and
  `Regex` suites `89/0` combined (`Strings` `44`, `Regex` `45`) in each of the two default variants. Batch gates follow
  under "Batch C gates".

### C4. `replace` / `split` pass a missing second argument as `undefined`

- **Required** (specification, as the Test262 `replace` / `split` files quote
  it: "Return ? Call(replacer, searchValue, « O, replaceValue »)" and
  "Return ? Invoke(splitter, @@split, « O, limit »)"): two arguments, the
  second being `undefined` when the caller omitted it. V8: `arguments.length`
  is 2.
- **Was:** `CallRegExFunction<2>` fell back to a one-argument call whenever
  the third call argument was absent, so a user `@@replace` / `@@split`
  method saw `arguments.length === 1`. Not covered by Test262; found by the
  differential probe made for C3.
- **Change** (`lib/Runtime/Library/JavascriptString.cpp`): the second
  argument is always passed, as `undefined` when absent.
- **In-tree, carried by this commit though it belongs to C3:** C3 made
  `test/es6/regex-symbols.js` fail (C3 was committed before the in-tree
  suites were run, which is noted under "Batch C gates"). Its helper checked
  `stringArg === string` — the unconverted receiver — under the message
  "'string' argument is coerced to String". In that scenario (a regexp object
  whose own `@@match` / `@@search` is `undefined`) the specification still
  creates a new regexp and invokes the method with `S`, and V8 passes
  `"string value"`. The check now compares against the converted string,
  which is what its message always claimed.
- **Regression test** (added in the verification pass): until then nothing
  in the tree or in Test262 called `replace` or `split` without a second
  argument, so a relapse would have gone unnoticed.
  `test/es6/regex-symbol-dispatch.js` now checks two arguments for `replace`,
  `replaceAll` and `split` and one for `matchAll`, on the own-method path and
  the inherited-method path; the build before C1 fails 8 of those checks
  (`arguments.length` 1).
- **Verification:** the 23-case differential probe is identical to V8;
  Test262 trees of C3 `1648 / 0` with no flips; in-tree `Strings`, `Regex`,
  `es6`, `es7`: `471 / 0` and `456 / 0`.

### Batch C gates (C1-C4, head `6c340b8b1`)

| Gate | Result |
|---|---|
| `zig build check` (`test`) | exit 0: regression `2145/0` |
| `zig build -Dprofile=debug-static check` | first run exit 1: `es6/ProxyInProxy.js` `2196/1`; see below. After the test correction: `es6` suite `246/0` in that profile's variant; the three profile gates were re-run on the corrected head (follow-up commit) |
| `zig build -Dprofile=jit -Dwasm=true check check-fulljit check-wasm check-wasm-jit check-gcstress` | exit 0: fulljit `968/0` (`es6` `226/0`), `check-wasm` `407/407`, `check-wasm-jit` `280/407`, `check-gcstress` PASS, metadata PASS, feature suites `28/28` |
| `check-sanitize` on `test` and `jit -Dwasm=true`, ASan and UBSan | all exit 0: `37/37`, `37/37`, `35/35`, `35/35` |
| Full Test262, joined per scenario against `5ef680c63` | `92,179 / 962` -> `92,196 / 945` of 93,141. Fail -> pass: the eight `__lookupGetter__` / `__lookupSetter__`, the two `search`, the two `preventExtensions` scenarios, and `Proxy/preventExtensions/trap-is-missing-target-is-proxy.js` in both modes (repaired by C2: with no trap the operation is forwarded to a proxy target whose trap returns false, which must throw), plus six `Atomics/waitAsync` flakes. Pass -> fail: three `Atomics/waitAsync` flakes. Nothing else changed |

**What the gates caught.** C2 turned `es6/ProxyInProxy.js` into a failure in
the `debug-static` profile only (the file is tagged `exclude_test`, so the
`test` and `jit` profile regressions never run it): line 163 calls
`Object.preventExtensions` on an outer proxy whose inner proxy's
`preventExtensions` trap returns `false`, and the baseline recorded the old
silent acceptance. The specification requires a `TypeError` (the falsy result
is forwarded through the outer proxy), and V8 throws one. The test now wraps
the call in `try` / `catch` and prints the error, and the baseline gained that
line. C2 had been committed before the in-tree suites were re-run; the same
lesson as for the typed-array `length` fix: run every profile's suite before
committing a conformance change, because tags decide which profile sees which
test.

### C5. `new Proxy` accepts a revoked proxy as target or handler

- **Required** (Test262 `Proxy/create-{target,handler}-is-revoked-proxy.js`,
  `create-target-is-revoked-function-proxy.js` and the three
  `Proxy/revocable/` twins, quoting `ProxyCreate ( target, handler )`: "3.
  Let P be ! MakeBasicObject(...). ... 6. Set P.[[ProxyTarget]] to target. ...
  8. Return P."). Only "target and handler must be Objects" is checked, and a
  revoked proxy is an Object. V8 accepts it; an operation that reaches the
  revoked proxy through the new one throws.
- **Was:** `JavascriptProxy::Create` explicitly threw "Proxy argument
  target/handler is not a valid object" for a revoked proxy in either role.
- **Change** (`lib/Runtime/Library/JavascriptProxy.cpp`): the two revoked
  checks are removed. A non-object is still rejected.
- **Probe** of six cases (revoked as handler, as target, a trap forwarded to
  a revoked target, a revoked function proxy as target and calling through,
  a revoked handler with a null handler, a non-object): identical to V8 apart
  from message wording, which the specification leaves open.
- **In-tree:** `test/es6/proxytest9.js`, section "Revoked proxy passed as
  target/handler", printed the two old TypeErrors as expected output. It now
  accepts both and prints the revoked-proxy `TypeError` that an operation
  through the new proxy raises; two baseline lines changed.
- **Verification:** Test262 `Proxy` + `Reflect` trees `899 / 14` ->
  `911 / 2`: exactly the twelve revoked scenarios flip, nothing the other
  way. The two left are `deleteProperty/trap-is-null-target-is-proxy.js`.
  In-tree `es6`, `es7`, `Bugs`, `Strings`: `535 / 0` and `515 / 0`. Batch D
  gates follow.

### Classified in this pass, not fixed (open)

- **`ArrayIteratorPrototype/next/non-own-slots.js`.** `Object.create(iterator).next()`
  must throw a `TypeError` (V8 does); this engine ran `next` on the created
  object. The entry point already checks `VarIs<JavascriptArrayIterator>`, so
  the check passed: `Object.create(arrayIterator)` produced an object with own
  keys `__$nextIndex$__` / `__$internalDone$__` that the engine takes for an
  array iterator. Every other special prototype behaves correctly
  (`Object.create` of a `Date`, `Map`, `Set`, `RegExp`, `WeakMap`, `Promise`,
  typed array, boxed string or number, and of a map / set / string iterator,
  all match V8), so the cause is specific to the array iterator's type in
  `Object.create`'s type selection. Left open: the fix belongs in that type
  selection (core object creation), not in a receiver check.
- **`SharedArrayBuffer/proto-from-ctor-realm.js`.** `Reflect.construct(SharedArrayBuffer, [], otherRealmFunction)`
  must give an object whose prototype is the *constructor's realm's*
  `SharedArrayBuffer.prototype`; the engine used the current realm's. (The
  realm fallback had been added to the engine for every builtin that goes
  through `OrdinaryCreateFromConstructor` and for `ArrayBuffer`'s own early
  lookup; `SharedArrayBuffer`'s constructor, which reads the newTarget's
  prototype early as `ArrayBuffer`'s does, was missed. Fixed as C12 below.)
- **`Symbol/prototype/Symbol.toPrimitive/removed-symbol-wrapper-ordinary-toprimitive.js`.**
  With `Symbol.prototype[@@toPrimitive]` deleted, `ToPrimitive` on a Symbol
  wrapper must fall back to `OrdinaryToPrimitive` (the test installs a
  `valueOf` returning 123); the engine converted the wrapper as if it were a
  primitive symbol. (The diagnosis named `ToPrimitive`. There were two
  shortcuts: `ToPrimitive` unwrapped a wrapper to its symbol unless a
  side-effect flag was set, and `ToString` turned it into its symbol's text
  whatever the flag. Fixed as C11 below, with what else they got wrong.)
- **Test-host detach helper, not the engine.** The two files call
  `$262.detachArrayBuffer`, which this host implements as
  `WScript.SerializeObject(buffer, [buffer])`. In `sort-tonumber.js` the detach
  runs inside a sort comparator and that call fails there for every typed
  array kind (checked directly), while the same call works outside a
  comparator; so the question the test asks cannot be posed with this host.
  In `immutable/return-immutable.js` the helper is called on a buffer that
  `transferToImmutable()` has already detached, and it fails instead of
  being a no-op. Both are limitations of the test host.
- **`Proxy/deleteProperty/trap-is-null-target-is-proxy.js`** (2 scenarios, the
  last `Proxy` failures). Diagnosed to a more basic bug with no proxy
  involved: deleting an index below the length of a String exotic object must
  return `false` (those properties are non-configurable) and throw a
  `TypeError` in strict mode; this engine returned `true` for
  `delete s[0]`, `Reflect.deleteProperty(s, 0)` and `Reflect.deleteProperty(s, "0")`
  alike, while `Object.getOwnPropertyDescriptor(s, "0")` already reports
  `configurable: false`. `JavascriptStringObject` overrides both `DeleteProperty`
  forms but only for `length`, has no `DeleteItem` override, and the base
  reports success when no item is stored. The proxy tests merely forward to
  it. Fixed as C7.

- **`Symbol().description`** (diagnosed in the verification pass; 5 Test262
  scenarios as first counted, 6 in the full run; **fixed as C10 below**). `Symbol.prototype.description` returns `s.[[Description]]`,
  which is `undefined` when no description was given. This engine returns `""`
  for `Symbol().description`, for `Symbol(undefined).description` and for
  `Object(Symbol()).description`, and so `Symbol().description ===
  Symbol("").description` is `true` here; V8 gives `undefined` for the first
  three. Everything next to it is right: `Symbol("").description` is `""`,
  `Symbol("undefined").description` is the string, `String(Symbol())` is
  `"Symbol()"`. Cause: a `JavascriptSymbol` keeps its description as a pointer
  to a property record, and `Symbol()` gets a record named by the empty
  string, so the getter could not tell the two apart. (The last sentences of
  this bullet describe the state before the fix.) C10 puts one flag on the
  record; the reader that needed it was the getter alone, and the snapshot of
  a time-travel record.
  Probe and outputs (this engine and V8): `tools/bench/results/perf-updates/round3-probes/symbol-description*`.
- **A typed array in an object's prototype chain: a store of an index that is
  not valid for the typed array creates a property on the object** (diagnosed
  in the verification pass, **then fixed as C9 below**; Test262
  `TypedArrayConstructors/internals/Set/key-is-canonical-invalid-index-prototype-chain-set.js`
  and its BigInt twin, 4 scenarios). The specification's `[[Set]]` (P, V,
  Receiver), for a canonical numeric P and a Receiver other than the typed
  array: if the index is not a valid integer index, return `true` and do
  nothing; otherwise create a data property on Receiver with V as given. With
  `o = Object.create(typedArray)`: `o[5] = 5` for an index past the length,
  `o[0] = 5` after the buffer is detached, and the same in strict mode and for
  a BigInt array, each create an own property on `o`; V8 creates nothing. Every
  other shape matches V8: a valid index creates the property with the value
  unconverted (`o[0] = "7"` gives the string `"7"`; `valueOf` is not called),
  `"-1"` and `"1.5"` create nothing, `Reflect.set` with another receiver, and
  the typed array's own stores. Cause: on an element store the engine walks the
  prototype chain for a setter (`CheckPrototypesForAccessorOrNonWritableItem`);
  a typed array answers "no setter, stop here" (`GetItemSetter` returns
  `None_NoProto`) for every index alike, and the generic store then adds the
  property to the original receiver, which is right for a valid index and wrong
  for an invalid one. The generic path has no way to be told "succeeded, do
  nothing", so the fix is a small addition to that contract rather than a
  one-line change. Probe and outputs: `tools/bench/results/perf-updates/round3-probes/typed-array-prototype-chain-set*`.
  The last two sentences describe the state before the fix. The fix did not
  need a change to the walkers' contract: they already stop at a typed array
  with a flag nothing else produces, and the five store functions act on it.

### Batch D gates, part 1 (head `cdbdd963e`: the `ProxyInProxy` correction and C5)

| Gate | Result |
|---|---|
| `zig build check` (`test`) | exit 0: regression `2145/0` |
| `zig build -Dprofile=debug-static check` | exit 0: regression `2197/0` |
| `zig build -Dprofile=jit -Dwasm=true check check-fulljit check-wasm check-wasm-jit check-gcstress` | exit 0: fulljit `968/0`, `check-wasm` `407/407`, `check-wasm-jit` `280/407`, `check-gcstress` PASS, metadata PASS, feature suites `28/28` |
| `check-sanitize` on `test` and `jit -Dwasm=true`, ASan and UBSan | all exit 0: `37/37`, `37/37`, `35/35`, `35/35` |

### C6. `Atomics.notify` with only a typed array

- **Found:** `Atomics/notify/undefined-index-defaults-to-zero.js` had failed
  in every full run with the host killed after its timeout, including 5 of 5
  isolated runs. Not a flake.
- **Diagnosis.** The test's first half, `Atomics.notify(i32a, undefined, 1)`
  against two blocked agent threads, works (checked with a direct
  reproduction on the host's thread API: one agent woken, report `"ok"`).
  Its second half is `while (Atomics.notify(i32a) === 0);`, and the engine
  threw `RangeError: Atomics.notify: function called with too few arguments`
  there. The test had then failed, but its second agent was never notified
  and stayed blocked in `Atomics.wait`, which kept the process alive until
  the harness killed it. So the timeout was a side effect of one engine bug.
- **Required** (specification, quoted by the test: `Atomics.notify (
  typedArray [ , index [ , count ] ] )`; "If value is undefined, then let
  index be 0"). V8 returns 0 for `Atomics.notify(ta)`.
- **Was:** the entry point required a typed array *and* an index.
- **Change** (`lib/Runtime/Library/AtomicsObject.cpp`): only the typed array
  is required; an absent index is passed as `undefined`, which the existing
  conversion already maps to 0. `Atomics.notify.length` stays 3, which is
  what the specification's length rule and V8 give (checked before touching
  it).
- **In-tree:** `test/es7/atomics_test.js` asserted the old `RangeError` by
  name ("Calling Atomics.notify with 1 param only is not valid"); it now
  asserts the specified result, 0.
- **Verification:** the test passes in 3 of 3 isolated runs; Test262
  `Atomics` + `SharedArrayBuffer` trees `762 / 12` -> `766 / 8` over the
  same 774 scenarios (the two `notify` scenarios pass; four `waitAsync`
  flakes pass, two fail; the eight left are all `waitAsync` timing cases
  that failed before too, six prior failures and two timing flakes). Direct checks with two blocked agent threads:
  `notify(i32a, undefined, 1)` and `notify(i32a, 0, 1)` each wake one,
  `notify(i32a)` returns 0. In-tree `es7` and `es6` suites: see the batch D
  gates below.

### Batch D gates, part 2 (head `84a6555f2`: C5, C6 and the two test corrections)

| Gate | Result |
|---|---|
| `zig build check` (`test`) | exit 0: regression `2145/0` |
| `zig build -Dprofile=debug-static check` | exit 0: regression `2197/0` |
| `zig build -Dprofile=jit -Dwasm=true check check-fulljit check-wasm check-wasm-jit check-gcstress` | exit 0: fulljit `968/0`, `check-wasm` `407/407`, `check-wasm-jit` `280/407`, `check-gcstress` PASS, metadata PASS, feature suites `28/28` |
| `check-sanitize` on `test` and `jit -Dwasm=true`, ASan and UBSan | all exit 0: `37/37`, `37/37`, `35/35`, `35/35` |
| Full Test262, joined per scenario against the batch C head | `92,196 / 945` -> `92,208 / 933` of 93,141. Fail -> pass outside the flaky family: the twelve revoked-proxy scenarios (C5) and the two `Atomics.notify` scenarios (C6). The other flips (3 fail -> pass, 5 pass -> fail) are all `Atomics/waitAsync` timing cases. Nothing else changed |

(Superseded for round 3 by the batch E note after C7.)
### C7. Deleting a character index of a String exotic object returns false

- **Found** through the last two `Proxy` failures
  (`Proxy/deleteProperty/trap-is-null-target-is-proxy.js`), which forward
  `[[Delete]]` to a proxy whose target is a String object. Chasing them
  showed the bug has nothing to do with proxies: `delete s[0]`,
  `Reflect.deleteProperty(s, 0)` and `Reflect.deleteProperty(s, "0")` on a
  String exotic object all returned `true`.
- **Required** (10.4.4 String Exotic Objects: an index below the length is a
  data property with `[[Configurable]]: false`; OrdinaryDelete then returns
  `false`, and a strict-mode `delete` throws a `TypeError`). V8 does both.
  The engine already reported `configurable: false` for that descriptor; only
  the delete path ignored it.
- **Change** (`lib/Runtime/Library/JavascriptStringObject.{h,cpp}`):
  `JavascriptStringObject` gets the `DeleteItem` override its primitive
  counterpart `JavascriptString` already had (an index below the string's
  length is not deletable), and its property-id `DeleteProperty` now applies
  the class's existing `IsValidIndex` test. Both defer to the base class for
  every other key.
- **Verification:** 13 direct cases (String object and proxy over one, index
  and `"length"`, RegExp target, plain object target, strict and sloppy,
  `Reflect.deleteProperty` with number and string keys) are identical to V8.
  Test262 `Proxy` + `Reflect` + `String` trees `3354 / 2` -> `3356 / 0`,
  exactly those two scenarios; with them the whole `Proxy` tree passes
  (`607 / 0`). In-tree `Strings`, `es5`, `es6`, `es7`, `Bugs`, `Object`:
  `656 / 0` and `631 / 0`. Batch E gates follow.
- **Regression test** (added in the verification pass): those in-tree folders
  passed unchanged before the fix, so none of them guarded it; only the two
  Test262 Proxy tests did. `test/Strings/string-object-delete.js` now pins 48
  cases: every index form (`0`, `"0"`, `"00"`, `"-0"`, `1.5`, `NaN`,
  `Infinity`), `length`, added and absent properties, strict mode,
  `Reflect.deleteProperty`, proxies without traps, with a forwarding trap and
  with a trap that claims success, a subclass instance, and warmed callers.
  The build before C1 fails 16 of them.

### Batch E gates (head `879b1fcb6`: C7)

| Gate | Result |
|---|---|
| `zig build check` (`test`) | exit 0: regression `2145/0` |
| `zig build -Dprofile=debug-static check` | exit 0: regression `2197/0` |
| `zig build -Dprofile=jit -Dwasm=true check check-fulljit check-wasm check-wasm-jit check-gcstress` | exit 0: fulljit `968/0`, `check-wasm` `407/407`, `check-wasm-jit` `280/407`, `check-gcstress` PASS, metadata PASS, feature suites `28/28` |
| `check-sanitize` on `test` and `jit -Dwasm=true`, ASan and UBSan | all exit 0: `37/37`, `37/37`, `35/35`, `35/35` |
| Full Test262, joined per scenario against the batch D head | `92,208 / 933` -> `92,210 / 931`. The two flips outside the flaky family are the `Proxy/deleteProperty/trap-is-null-target-is-proxy.js` scenarios; the other movement (4 fail -> pass, 4 pass -> fail) is `Atomics/waitAsync` only |

The start of this work was `92,169 / 972`; it is now `92,210 / 931`: 41 scenarios fixed, of which all but the two timing-flaky families' variation are accounted for by C1-C7 and the typed-array `length` fix.

### C8. Spreading an Array skips any iterator method compiled from the JS-builtins bundle

Found by reading, not by a failing test: while attributing the array
iterator's cost (round 3, continued, steps 17 and 20) I read the guard that
lets a spread read an array directly. Not covered by Test262.

**Required.** `f(...arr)`, `[...arr]` and `new C(...arr)` use `GetIterator`:
call `arr[Symbol.iterator]` with `this = arr`, then iterate what it returns,
and throw `TypeError` if that is not an object. The engine may read the
elements directly only when the method is the built-in `values` function and
`%ArrayIteratorPrototype%.next` is unmodified.

**What happened.** `JavascriptLibrary::IsDefaultArrayValuesFunction`, used by
`OP_LdCustomSpreadIteratorList`, answered "yes" in the default library for
any `ScriptFunction` whose code is `IsJsBuiltInCode()`. That mark is set on
*every* function the bundle registers
(`CreateLibraryCodeScriptFunction(..., isJsBuiltIn = true)`). So for a dense
array whose iterator method was `keys`, `entries`, `forEach`, `indexOf`,
`filter`, `some`, `reduce`, `every`, `includes`, `Math.max`, `Math.min`, or
another realm's `values`, the array was spread as its own values: `[1,2,3]`
instead of `[0,1,2]` for `keys`, and no exception where the method must throw.
The native configuration (`-JsBuiltIn-`) compares entry points and is right.

**Change** (`lib/Runtime/Library/JavascriptLibrary.cpp`): in the JS-builtins
branch the test is now identity with the one function the library registered
as `values` (`EnsureArrayPrototypeValuesFunction()`), the comparison the
typed-array constructor's guard already makes. One comparison is replaced in
place; the surrounding structure and the native branch are unchanged. A
real `values` spread remains eligible for direct copying. The original
`arr.spread.copy` and `arr.forof.ints` benchmarks used `concat` and an
indexed loop, so their historical timings do not measure spread or `for...of`.

**Form of the change, and what its first form cost.** My first version also
removed the surrounding `TryFromVar<ScriptFunction>` block, which was
equivalent (a function that is not a script function cannot be the bundle's
`values`) and shorter. The per-change A/B of that version showed `JSON.parse`
of a numeric array consistently about 5% slower than on the round-3 reference
(+4.7%, +5.3%, +5.2% in three isolated interleaved rounds; reproduced at
+4.6% on a second build of the same source), with the other parse operations
+2-4%. C8 cannot reach the parser; the cause is the layout of the binary, most
plausibly a function in `JavascriptLibrary.cpp` getting shorter and everything
linked after it moving. I located it by building the tree with only C8's line
reverted: `json.parse.nums` was then level with the reference (+1.1%, +0.5%).
With the comparison made in place it is +1.9%, +2.2%. I kept the in-place form
because it is the smaller diff and does not carry that cost. The lottery is
recorded so that the JSON parse numbers of later builds are read with it in
mind: a one-line change in an unrelated file moved this operation by 5%.

**Test.** `test/Array/spread_iterator_identity.js`, registered twice in
`test/Array/rlexe.xml` (default library and `-JsBuiltIn-`): seven
`Array.prototype` methods and two `Math` functions as an own iterator method
(must throw), `keys` and `entries` (must produce their own elements), the same
on `Array.prototype` (every array affected), another realm's `values` with
that realm's `next` replaced, and controls that must keep working: `values`
itself, a user function, a replaced `next` in this realm, a typed array, and
400 warmed rounds. The original measurements below (62 checks) predate
the corrected own `Math` assertions and the new typed-array resize cases.
Unfixed binary (`ca59fec71`) at the time: default library 40 of 62 fail,
`-JsBuiltIn-` 0.

**Verification before the gates.** Candidate: 62 / 0 in eight combinations
(default, `-JsBuiltIn-`, forced full JIT with each, `-nonative` with each,
`-CollectGarbage` with each); `debug-static` build (assertions on): 62 / 0 in
both configurations, 3 s. Mutants: the unfixed binary is the reference itself;
comparing identity against the registered `entries` function instead of
`values` is caught by the test (the three `own entries` rows spread the values
instead of the pairs). These ran on the first, compact form of the fix; the
committed form makes the same comparison in place and was checked again on its
own build (62 / 0 in both configurations, full gates below). Through the
in-tree runner, folder `Array`: reference `129 / 1`, candidate `130 / 0`. Targeted Test262 (`built-ins/Array/**`,
`built-ins/ArrayIteratorPrototype/**`, `for-of`, arrow functions, async arrow
functions, async functions: 8,521 scenarios): reference `8,519 / 2`, candidate
`8,519 / 2`, no flips.

Three more of my own errors on the way, each caught before the gates: a
compile error (`IsDefaultArrayValuesFunction` is a static member, so the
library has to come through the script context); the test was silent on
success, and the in-tree runner reports a test **without a baseline** as failed
unless it prints a line `pass` or `passed` and nothing else, so both entries
were "Failed" with exit code 0 and no output while passing by hand; and I ran
the runner with `-d` (debug build) where I meant a directory.

**Gates for C8** (logs `out/perf/gates-c8/`). Run first on the compact form
of the fix, then again on the committed in-place form (dylib
`bc0e28680b28e617...`), with identical verdicts:

| Gate | Result |
|---|---|
| `zig build check` (`test`) | exit 0: regression `2150/0` |
| `zig build -Dprofile=debug-static check` | exit 0: regression `2202/0` (both entries ran interpreted, with assertions) |
| `zig build -Dprofile=jit -Dwasm=true check check-fulljit check-wasm check-wasm-jit check-gcstress` | exit 0: fulljit `970/0` on the all-suites selection (`Array=129`, `+2`; the default selection is `659`), `check-wasm` `407/407`, `check-wasm-jit` `280/407`, `check-gcstress` PASS, metadata PASS, feature suites `28/28` |
| `check-sanitize` on `test` and `jit -Dwasm=true`, ASan and UBSan | all exit 0: `37/37`, `37/37`, `35/35`, `35/35` |
| Interleaved micro A/B against the round-3 reference (`tools/bench/results/perf-updates/ab-c8.txt`, 5 reps) | geomean of 190 operations `0.977` (changes 7 and 8 are in both differences), 0 checksum mismatches; of the operations beyond the noise band, three are the ones changes 7 and 8 made faster and the rest are inside the documented variance of unchanged code |
| `check_perf_smoke.py` A/B (9 iterations, warmup 1) | PASS `8/8` (`tools/bench/results/perf-updates/round3-smoke-ab-c8.txt`) |
| Full Test262, joined per scenario against the change-8 head run | `92,208 / 933` -> `92,214 / 927` of 93,141. All eight flips are `Atomics/waitAsync/no-spurious-wakeup-*` timing cases (1 one way, 7 the other); that family fails 8 of 202 in this run, the fewest seen (the band measured earlier was 10-18, and the first run of C8 had 9); no other Atomics failure, nothing else changed |

Pins: `test` `2148 -> 2150`, `debug` `2200 -> 2202`, `fulljit` `657 -> 659`
and every variant `+2` (`678 / 658 / 677`), the all-suites selection
`968 -> 970`. Change 8's entries live in the `typedarray` folder, which no
full-JIT selection includes; these are in `Array`, which the selection does
include, so they moved the full-JIT pins too, four more numbers than I had
expected, each set from the live selection (`check_fulljit.parse_rlexe_suite`),
not by hand. Linux `RECORDED_BASELINE` `2984/2444 -> 2986/2446`, unverified
locally as before. `tools/build/test_build_tools.py`: 130 OK.

Two notes on reading these logs. The JIT gate log contains
`check_feature_suites: FAIL ... final stdout line was 'OOPS'` lines: they are
the checker's own negative controls run against a deliberately broken stub
(`check_feature_suites self-test: ALL NEGATIVE CONTROLS BEHAVE`), present in
every earlier green run as well; the verdict is the last line of each step.
And my first Test262 attempt for this batch aborted before its control phase
(`exit 2`, `No such file or directory: .../control-temp-...`) because I issued
the clean-up of the output directory and the launch as two parallel commands
and the clean-up landed after the runner had created the directory. No result
was taken from it; the run was repeated from a single sequential command.

### Regression coverage of the conformance fixes (measured in the verification pass)

The owner asked for every change and every note to be checked. One question I
had never answered directly was: for each fix, which test fails without it? I
measured it instead of inferring it from commit contents: the folders that
could plausibly hold such a test (`Strings`, `es5`, `Object`, `es6`, `es7`)
were run with the in-tree runner on a build of `5ef680c63` (before C1) and on
the round-3 reference. The first three are identical on both builds, so
nothing in them guards any of C1-C7; five files differ.

| Fix | Test that fails before and passes after | Scope |
|---|---|---|
| typed-array `length` | `typedarray/typedarray-builtin-lengths.js` (added) | every function of the family |
| C1 `__lookupGetter__` / `__lookupSetter__` | `es6/definegettersetter.js` (two assertions corrected by the fix) | a data property on the object shadows an accessor on the prototype |
| C2 `Object.preventExtensions` | `es6/proxybugs.js` (assertion corrected) | a falsy trap result |
| C3 `match` / `search` receiver | `es6/regex-symbols.js` (assertion corrected in C4's commit); `es6/regex-symbol-dispatch.js` (added) | the old test covers the created-regexp path for an object receiver; the new one covers both paths, four receivers and five argument shapes |
| C4 second argument | `es6/regex-symbol-dispatch.js` (added); before it nothing, in the tree or in Test262 | `replace`, `replaceAll`, `split` pass two arguments, `matchAll` one |
| C5 revoked proxy | `es6/proxytest9.js` (test and baseline revised) | |
| C6 `Atomics.notify(ta)` | `es7/atomics_test.js` (assertion corrected) | |
| C7 String exotic `[[Delete]]` | `Strings/string-object-delete.js` (added); before it nothing in the tree, two Proxy tests in Test262 | 48 cases |
| C8 spread guard | `Array/spread_iterator_identity.js` (added) | 62 cases |
| C9 typed array in a prototype chain (fixed after this table was first written) | `typedarray/set-through-prototype-chain.js` (added); before it, the two Test262 files above and nothing in the tree | 74 cases: every store path, detached and shrunk buffers, proxies, primitive receivers, same-receiver, cached-property keys |
| C10 `Symbol().description` (fixed after this table was first written) | `es6/symbol-description.js` (added), `es7/symboldescription.js` (two assertions corrected), `TTBasic/symbol.js` and its record and replay baselines (extended); before it, the one es7 test asserting the wrong value and the six Test262 scenarios | 77 cases: `Symbol()`, `Symbol(undefined)`, `Symbol("")`, wrappers, the getter, well-known and registered symbols, another script context as a value and as a property name, a JIT-compiled caller; and the time-travel record and replay |
| C11 a Symbol wrapper converted like any other object (fixed after this table was first written) | `es6/symbol-wrapper-conversion.js` and `es6/symbol-wrapper-unflagged.js` (both added); before them, the two Test262 scenarios and nothing in the tree | 69 and 25 checks: the default configuration (every conversion of a wrapper throws), a wrapper whose prototype chain supplies the methods through an object, through a Proxy, or after the prototype's methods were deleted; the Test262 steps with fetch and call counts; JIT-warmed callers |
| C12 a SharedArrayBuffer takes the prototype of its constructor's realm (fixed after this table was first written) | `es6/crossRealmSemantics.js` (extended: `SharedArrayBuffer` in its three realm-fallback groups; before it, the two Test262 scenarios and nothing in the tree) | a foreign newTarget whose `prototype` is `null`, and then an explicit prototype object; fixed and growable, with `instanceof` through both realms; a same-realm newTarget; a bound and a proxied newTarget; three mutants each caught, two only by this file |
| C13 the Iterator constructor takes a proxied newTarget's realm from its target (fixed after this table was first written) | `es6/crossRealmSemantics.js` (extended again: `Iterator` in its three realm-fallback groups); before it, nothing in the tree and no Test262 test | the fallback with a foreign newTarget whose `prototype` is `null` and with an explicit prototype; a same-realm newTarget; bound and proxied newTargets; two mutants each caught |

(My first reading of the commits said C3 had no test: its assertion travelled
in C4's commit. The C4 note already said so.)

The two added files: 228 and 48 checks, every expectation validated on V8
first; both pass on the round-3 reference and on the C8 head in default,
forced full JIT, `-nonative` and `-CollectGarbage` modes, and on the
`debug-static` build; through the runner `es6` is `242 / 0` and `Strings`
`44 / 0`. On the build before C1 they fail 39 and 16 checks, on exactly the
rows the fixes changed. They print `pass` on success and the failing checks
otherwise; that matters because `ch` exits 0 on an uncaught exception by
design (`bin/ch/ch.cpp`: `if (FAILED(hr)) exit(0);`), so the runner judges a
test without a baseline by its output.

What I got wrong while writing them, each caught by running on V8 and on both
engine builds before trusting the file: I first built the C3 test around a
RegExp argument, which takes the *other* dispatch path, and expected the
string there (V8, the build before the fix and the build after all disagreed
with me identically, which is the signature of a wrong expectation; reading
the current specification corrected the test and the C3 note); I expected
`RegExpCreate(null)` to give the empty regexp and `RegExpCreate({})` an
escaped source; a clean-up tried to restore a `String.prototype[@@search]`
that never existed, so the test threw on every engine before reporting; one
check compared a method's returned array with a fresh `[]`; in the C7 test an
unexpected exception escaped my `expect` helper and ended the run, and a
string I called 300 characters long had 299.

Pins after adding them: `test` `2150 -> 2152`, `debug` `2202 -> 2204`,
`fulljit` `659 -> 660` and each variant `+1` (`679 / 659 / 678`), the
all-suites selection `970 -> 971` (`es6` is in both selections, `Strings` in
neither), Linux `RECORDED_BASELINE` `2986/2446 -> 2988/2448`, unverified
locally as before.

**Gates for the commit that adds them** (logs `out/perf/gates-regtests/`): all
exit 0: `test` `2152/0`, `debug-static` `2204/0`, full-JIT `971/0` on the
all-suites selection (`es6=227`), feature suites `28/28`, gcstress PASS,
metadata PASS, `check-wasm` `407/407`, `check-wasm-jit` `280/407`,
`check-sanitize` `37/37`, `37/37`, `35/35`, `35/35`. Test262 was not re-run
for this commit, and here is why that is sound rather than convenient: it
changes no engine file (`git diff 9c7751d9b -- lib bin pal` is empty), and the
gates did not rebuild the `jit` library, so the file is the one that ran
Test262 for C8 (sha256 `bc0e28680b28e6179a16...`, modified 16:55, run
17:59-18:14). `92,214 / 927` is this binary's result.

### C9. A store that reaches a typed array through an object's prototype chain ends without effect

**Found** in the triage of the full Test262 run (4 scenarios:
`TypedArrayConstructors/internals/Set/key-is-canonical-invalid-index-prototype-chain-set.js`
and its BigInt twin, default and strict mode), diagnosed in the verification
pass (the second open item above), fixed here.

**Required.** Integer-indexed `[[Set]] ( P, V, Receiver )`, as the
immutable-buffer proposal's text gives it (the ECMA-262 algorithm plus the
immutable step; read from `spec.emu` in `tc39/proposal-immutable-arraybuffer`):

> 1.b. If numericIndex is not undefined, then
> ii. If IsImmutableBuffer(O.[[ViewedArrayBuffer]]) is true, return false.
> iii. If SameValue(O, Receiver) is true, then Perform ? TypedArraySetElement(O, numericIndex, V). Return true.
> iv. If IsValidIntegerIndex(O, numericIndex) is false, return true.
> 1.c. Return ? OrdinarySet(O, P, V, Receiver).

OrdinarySet reaches that `[[Set]]` when the typed array is on the prototype
chain of the assigned object ahead of anything that has the property: it asks
each object for the property and, finding none, hands the store to the
prototype with the original receiver. So for an index that is not valid (past
the length, a detached buffer, a view out of bounds, `"-1"`, `"1.5"`) the
store succeeds and creates nothing, without converting the value.

**What happened.** With `o = Object.create(typedArray)`, every form of store
added the property to `o`. Measured against V8 on 45 shapes
(`tools/bench/results/perf-updates/c9/`): 29 differed before the fix and none
after. Element store, property store, cached property store, `Reflect.set`,
`Object.assign`, compound assignment, a proxy in the chain or as the
receiver, an array receiver (whose `length` grew to 6 for `a[5] = 5`), a
strict-mode store on a frozen receiver (`TypeError`, which must not be
thrown), primitive receivers, JIT-compiled callers, a detached buffer, a view
out of bounds after a resize, and an accessor or non-writable data for that key
on the typed array's own prototype (correctly bypassed in both engines). An
immutable view in the chain let the property be created where the store must
fail. And a partial fix of October (`6589204ee`) covered only non-integer
canonical numeric keys on one of the five store paths, by re-walking the chain
on every property store and parsing each stored name.

**Cause.** Each store walks the prototype chain for a setter, a non-writable
property or a proxy. A typed array answers "nothing here, stop" with
`None_NoProto`, which only a typed array's setter lookup produces; the generic
store then added the property to the original receiver, right for a valid
index and wrong for an invalid one.

**Change** (`lib/Runtime/Language/JavascriptOperators.cpp`,
`lib/Runtime/Library/TypedArray.{h,cpp}`). After a walk stopped at a typed
array, each of the five store functions (numeric index, property, cached
property, and the two for primitive receivers) finishes the store on that
typed array's terms: an immutable buffer fails the store; a receiver that is
the typed array itself goes on to its own store; an index that is not valid
returns true and creates nothing; a valid index goes on to the ordinary store,
which creates the property on the receiver with the value as given. The
knowledge moved to the typed array: `TypedArrayBase::IsValidIntegerIndex`
(two forms) and `TypedArrayBase::FromPrototypeChainOf`. The partial fix's
per-store pre-check is gone. Nothing is added to the walk or to a store that
does not meet a typed array.

**A regression of mine, caught by the targeted Test262 trees before the
gates.** My first version treated every typed array reached this way as
"another receiver" and skipped the conversion of the value.
`key-is-out-of-bounds-receiver-is-proto.js` passes the typed array itself as
the receiver of `Reflect.set`: `SameValue(O, Receiver)` then holds and the
value is converted exactly once. V8 agrees, on eleven such shapes; the
condition is now explicit and they are pinned.

**Test.** `test/typedarray/set-through-prototype-chain.js` (rlexe: default and
full JIT): 74 checks. 70 expected values are V8's, produced by running the
file's own case code on Node 26.5; the 4 immutable-buffer cases cannot run on
V8 and state the proposal's text, skipped where the feature is absent. The
file passes on the fixed build in default, forced full JIT, `-nonative` and
`-CollectGarbage` modes and on the `debug-static` build; the build before the
fix fails 42 of its checks. Its first version had a hole the mutation check
found: none of its 55 cases reached the cached property store. Eight shapes
now do (a key whose literal the function also uses as a property name, a
`for…in` key, a proxy in front of the typed array).

**Mutation check** (ten builds, each restored afterwards): each of the five
store functions with its new branch disabled fails 35, 4, 6, 1 and 1 checks;
`index <= length` fails 4; a validity test that accepts every non-symbol key
fails 11; the immutable branch removed fails 3; the same-receiver condition
removed fails 6; a finder that never finds a typed array fails 46.

**Performance.** Two interleaved A/B runs of the whole micro suite against the
build before the fix, 190 operations, 0 checksum mismatches in both: one on
the link that ran the gates and Test262 (`ab-c9-gated-link.txt`, geometric
mean 0.994), one on a relink of the same objects, kept as the frozen copy
(`ab-c9-final.txt`, 0.998). Those geometric means say nothing on their own: the
reference against itself in the same conditions gives 0.995 (`aa-c9.txt`). The
readings that are stable across both runs:

| Operation | gated link | relink |
|---|---:|---:|
| `obj.write.keyed` | -14.4% | -14.7% |
| `re.exec.literal.global` | -15.3% | -16.0% |
| `re.exec.class.global` | -16.4% | -15.8% |
| `re.exec.word.global` | -17.0% | -17.7% |
| `ta.includes.i32.absent`, `.end` | -1.4%, +0.1% | 0.0%, +0.3% |
| `ta.indexOf.i32.absent`, `.end` | -0.4%, -0.2% | 0.0%, -0.1% |
| `typeof.mixed.1e6` | +1.4% | +1.3% |
| `obj.hasOwn` | +5.9% | +6.1% |
| `arr.holey.forEach` | +4.1% | +2.7% |
| `re.match.words` | +3.2% | +2.9% |
| `str.includes` | +3.2% | +2.6% |

Alone in a file, `obj.write.keyed` reads -16.7% and -16.1% (11 repetitions,
twice). The gains come from the removed pre-check, which ran on every property
store, including the `lastIndex` write inside `exec`.

Every other operation that moved by 3% or more in one run moved differently or
not at all in the other: 25 operations differ by more than 3% between the two
runs of the same code, as many as between the reference and either build.
`obj.json.roundtrip.small` read +19.0% and then +0.0%; `arr.reverse.100k`
+4.6% and -0.3%; `re.split` +4.5% and +0.6%; `ta.rab.create` -32.9% and +7.1%
(the reference against itself, in the same conditions: -55.4%); `obj.keys`
+22.7% and -9.1%, on a 0.02-0.04 ms operation. No operation outside the table
is attributed to the fix.

The JSON round-trip was looked into because it also read +5% to +7% in a file
of store operations. Over 40 or 60 successive blocks of 5,000 round-trips the
two builds are level: in a fresh process (median 3.53-3.59 ms per block on
both), after the keyed stores (3.16-3.20 on both) and in the store context
after the change of tier at block 23 (`c9/json-roundtrip-timeline.txt`). The
suite reads the best of five early rounds, taken before that change; the
reading moves with the JIT's timing, not with the operation.

`typeof` and `hasOwnProperty` are placement, and so, by the earlier noise
floor, are the three at about +3%: code the fix does not touch, moved by 676
bytes in the library. For the first two, the sources plus an irrelevant
counter in a store function, built four times, give `typeof` +1.3% as
committed, then -0.2%, +0.3%, 0.0%, +0.3%, and `hasOwnProperty` +6.1%, then
-0.9%, +2.5%, -0.1%, +0.3%, while keyed stores keep their gain: -17.0%, then
-16.0%, -16.7%, -15.9% (`c9/pad2.txt`). I took none of those builds: the
counter is a pad. (The fourth, 64 increments, reads +35% on keyed stores
because it puts real work in the store path.) Getting to the committed
arrangement took most of the time of this fix, and what it exposed belongs in
the record:

- *Two operations in unchanged code are sensitive to where they are linked.*
  With the fix first written, `typeof.mixed.1e6` read +5% while keyed stores
  read -14%. The counter experiment above settles that one. Separately, with
  two functions added to `TypedArray.cpp`, `ta.includes.i32.*` ran 2.7x slower
  (3 -> 8 ms for 20 searches) although its loop's instructions are
  byte-identical and its address moved by exactly 512 bytes, which keeps its
  alignment (`c9/includes-loop/`). I did not find why.
- *So the arrangement of the same logic was chosen by measurement.* I tried
  eleven placements of two helper definitions (order, inline in the header or
  in the `.cpp`, position in each file, including the very end of the file)
  and kept the kind on which `includes` stays level with `typeof` closest to
  level: the validity test inline in `TypedArray.h`, the chain finder in
  `TypedArray.cpp`. I did not pad anything. The two variants with nothing
  added to `TypedArray.cpp` cost +6% on `typeof`; the four with both
  definitions in `TypedArray.cpp` put `includes` at 2.7x; the five with one
  definition added to it keep `includes` level, at +1.0% to +1.6% on `typeof`
  when the validity test is the one in the header (four variants) and +6.4%
  when the chain finder is.
- *For later:* both loops should be made insensitive to their address (align
  them, or change their shape), so that the next change to either file does
  not have to re-run this lottery. Not attempted here.

**Gates for C9** (logs `out/perf/gates-c9/`), on the final form (dylib
`a907e044d99806f5...`, the hash `out/test262-c9-full/summary.json` records for
the library that ran Test262):

| Gate | Result |
|---|---|
| `zig build check` (`test`) | exit 0: regression `2154/0` (the `--test` run and its `disable_jit` variant) |
| `zig build -Dprofile=debug-static check` | exit 0: regression `2206/0` (the `--debug` run and its `disable_jit` variant: interpreted, with assertions) |
| `zig build -Dprofile=jit -Dwasm=true check check-fulljit check-wasm check-wasm-jit check-gcstress` | exit 0: full-JIT `971/0` on the all-suites selection (unchanged: the `typedarray` folder is in no full-JIT selection), feature suites `28/28`, `check-gcstress` PASS, metadata PASS, `check-wasm` `407/407`, `check-wasm-jit` `280/407` |
| `check-sanitize` on `test` and `jit -Dwasm=true`, ASan and UBSan | all exit 0: `37/37`, `37/37`, `35/35`, `35/35` |
| Targeted Test262 before the gates: `TypedArray/**`, `TypedArrayConstructors/**`, `ArrayBuffer/**`, `Reflect/set/**`, `expressions/assignment/**`, `Array/prototype/**` | `11,238 / 11` -> `11,242 / 7` of 11,249: exactly the four scenarios the fix is for, nothing else changed. The first version of the fix, before the same-receiver correction, also showed the two regressions that caught it |
| Full Test262 after the gates, joined per scenario against `out/test262-c8-full` | `92,214 / 927 / 902 skipped` -> `92,218 / 923 / 902` of 93,141. Fail -> pass: the four scenarios the fix is for. One pass -> fail (`no-spurious-wakeup-no-operation.js`, default) and one fail -> pass (`no-spurious-wakeup-on-xor.js`, strict), both in the wall-clock flaky family; checked directly afterwards with six alternating runs of those two files on each binary: the build before the fix passed `2, 3, 4, 3, 4, 4` of 4, the fixed build `3, 3, 4, 4, 4, 2`, a different scenario failing each run. `ThrowTypeError/unique-per-realm-non-simple.js` is `CHANGED` as in every join. No other scenario differs |

Pins: `test` `2152 -> 2154`, `debug` `2204 -> 2206`; the full-JIT pins do not
move; Linux `RECORDED_BASELINE` `2988/2448 -> 2990/2450`, unverified locally as
before. `tools/build/test_build_tools.py`: 130 OK.

**Which binary.** The library that ran the gates and Test262
(`a907e044d99806f5...`) was not copied, and a layout experiment replaced it
with a relink of the same objects; two more relinks followed. Two links of the
same objects differ only in the `LC_UUID` and the code signature, and their 17
code and data sections are byte-identical (`c9/relink-check.txt`,
`c9/codehash.py`). The frozen copy `out/perf-c9-build/jit/` (dylib
`90fbd4d19f4f3861...`, code sections `3466c6b780a46ef2...`) is such a relink.
That its code is the code of `a907e044...` rests on the sources being unchanged
and the compiler giving the same object bytes for them, which was checked on
two compiles; the first file itself no longer exists, so this is an inference
and not a comparison. The readings of the two links agree where the readings
are stable (the table above).

**Not a quiet machine.** A backup ran all day (load average 5-12). The
receipts above, and the smoke A/B (`smoke-c9-final.txt`), were taken in those
conditions. As a calibration the reference binary was run against itself on
the whole suite, interleaved, in the same conditions (`aa-c9.txt`): median
0.50%, 90th percentile 2.0%, 95th 3.2%; 13 of 190 operations at 3% or more,
among them `ta.rab.create` (-55.4%: the operation has two states), and none of
the operations over 30 ms beyond 1.8%. They are not the quiet-machine receipts
of the earlier rounds and should be read with that file.

**Measurement caveats found on the way.** `ab.py --only` filters what is
printed, not what is run: with every micro file listed it runs the whole
suite. The two runs of the same code (the gated link and its relink) moved 25
of 190 operations by more than 3% relative to each other: the best of five
rounds is a reading of the JIT's and the collector's timing as much as of the
operation, and a per-change difference below about 5% on one operation means
nothing unless it repeats. `ta.reduce.f64.1e6` has two
steady states on one contrived program (149 and 275 ms), entered by JIT timing:
each of four engine builds, including two that predate this work by months,
showed both. Whole-file runs took three times longer under the load, and one
operation per file is the reliable way to isolate.

### C10. `Symbol()` has no description

**Found** in the triage of the full Test262 run (6 scenarios:
`Symbol/prototype/description/*.js`), diagnosed in the verification pass (the
first open item above), fixed here.

**Required.** `Symbol.prototype.description` is an accessor that returns
`s.[[Description]]`. `Symbol(description)` does "If description is undefined,
let descString be undefined", so `Symbol()` and `Symbol(undefined)` have no
description and their `description` is `undefined`; `Symbol("")` has the empty
string.

**What happened.** `Symbol().description` was `""`, and so were
`Symbol(undefined).description`, `Object(Symbol()).description` and the getter
called on either; `Symbol().description === Symbol("").description` was
`true`. Everything around it was right: `Symbol("")`, `Symbol("undefined")`,
`String(Symbol())` is `"Symbol()"`. Two tests asserted the deviation
(`test/es7/symboldescription.js`, with a comment pointing at an old issue; the
Node-API coerce probe, with a comment calling it an engine deviation) and two
comments in `lib/NodeApi` described it.

**Cause.** A symbol keeps its description as the name of a property record,
and `Symbol()` got a record named by the empty string, as `Symbol("")` does.
The records are distinct (every call makes a fresh one, which is what makes
two symbols with the same text different property keys); the getter returned
the name and could not tell the two apart.

**Change** (`lib/Runtime/Base/PropertyRecord.{h,cpp}`,
`lib/Runtime/Library/JavascriptSymbol.cpp`,
`lib/Runtime/Debug/TTSerializeEnum.h`, `lib/Runtime/Debug/TTSnapTypes.{h,cpp}`):

- *The record carries one flag.* `Symbol()` sets it on its record right after
  the record is created; the getter returns `undefined` when it is set. It
  takes the byte of padding that preceded `byteCount`, so the record's size
  and the offset of its buffer are unchanged, and a `static_assert` in
  `GetBuffer()` says so at every build. No allocation, owner or release
  mechanism changes: the same allocators, the same sizes.
- *Why the record and not the symbol object.* One record serves every script
  context of the runtime; each maps it to a symbol of its own. A symbol made
  in one context reaches another as a value (`CloneToScriptContext`), and in
  eleven shapes of the probe only as the name of a property of an object of
  that context, where the other context has nothing but the record. With the
  flag on the record all seventeen shapes give V8's answers
  (`c10/cross-context-shapes*.txt`: 14 differed before the fix). The other
  design was built for comparison, with the flag carried by the clone of a
  value: its same-context behaviour is right, and six of the seventeen shapes,
  all of the second kind, give `""`
  (`c10/cross-context-shapes-flag-on-symbol-object.txt`); the other five of
  that kind pass there only because an earlier shape had brought the same
  symbol over as a value.
- *Time travel.* A replay rebuilds every property record from the snapshot,
  which keeps a record's name and three flags; the snapshot now carries this
  one too. Without that, recording and a full replay are right, because the
  replayed `Symbol()` sets the flag again, and a replay that starts from a
  snapshot loses it: the time-travel test then says `TTD assert failed:
  Telemetry messages differ` (`c10/ttd-no-carry-*.txt`).
- *Left as it is:* `JsCreateSymbol(NULL)` still makes a symbol whose
  description is the empty string. That is a host API's reading of a null
  argument rather than the bug reported here; it is an open card.

**Tests.**

- `test/es6/symbol-description.js` (new; rlexe: default and full JIT): 77
  checks. The file passes on V8 through `c10/run-on-node.js`, which supplies
  `print` and `WScript.LoadScript(code, 'samethread')` on top of `vm`, so
  every expectation is V8's answer to the file's own code. On the build before
  the fix 30 of them fail. Twenty-one checks use a second script context of
  the same runtime: its symbols read from here, and as the names of
  properties of objects of either context, listed from here or from there.
- `test/es7/symboldescription.js`: the two expectations that asserted `''` now
  assert `undefined`; the test fails on the build before the fix.
- `test/TTBasic/symbol.js`: ten lines on symbols without a description, made
  before the snapshot and during the replay. Its three entries (record, replay
  from the start, replay from event 2) run in the `test` and `debug` gates.
- Node-API: the coerce probe asserts the specification's behaviour and two
  comments were corrected. The probe passes on the fixed engine (`443/443`,
  test and jit profiles); the probe as it was fails there (`441/443`), and
  the new probe fails on the engine before the fix (`441/443`).

**What the checks caught.** The `debug-static` gate caught an assertion of
mine on the first run of the gates, after the `test` and `jit` gates had
passed. The setter then asserted that the flag was not set yet. A replay
restores a record from the snapshot with the flag and then replays the
`Symbol()` that created it, which set it again: in both replay entries of
`TTBasic`, `ASSERTION 14710` and `14714: (PropertyRecord.h, line 91)
isSymbol && !noDescription` (`c10/debug-gate-first-run.txt`). The setter is
idempotent now and asserts only that the record is a symbol's; the gates were
run again on that.

**Mutation check** (`c10/mutations.txt`, `c10/mutations-runner.txt`):

| Mutant | `es6/symbol-description.js` | `es7/symboldescription.js` | in-tree runner, `test` profile |
|---|---|---|---|
| `Symbol()` does not set the flag | 30 of 77 fail | fails | TTBasic 142/3, es6 242/2, es7 139/1 |
| the getter ignores the flag | 30 of 77 fail | fails | not run |
| `Symbol("")` is marked as well | 19 of 77 fail | fails | not run |
| `Symbol(undefined)` is not covered | 5 of 77 fail | fails | TTBasic 142/3, es6 241/3, es7 139/1 |
| `undefined` for every empty description | 20 of 77 fail | fails | TTBasic 142/3, es6 242/2, es7 139/1 |
| the flag placed where it grows the record | does not compile: the `static_assert` | | |
| the snapshot does not carry the flag | passes | passes | record and full replay right; replay from event 2 fails |
| the flag on the symbol object (the other design) | 6 of 77 fail | passes | not run |

**Gates for C10** (logs `out/perf/gates-c10/`), on the frozen build
`out/perf-c10-build/jit/` (dylib `ddd155f6adb18991...`):

| Gate | Result |
|---|---|
| `zig build check` (`test`) | exit 0: regression `2156/0` (TTBasic 145, es6 244, es7 140) |
| `zig build -Dprofile=debug-static check` | exit 0: regression `2208/0` (TTBasic 145, es6 249, es7 140) |
| `zig build -Dprofile=jit -Dwasm=true check check-fulljit check-wasm check-wasm-jit check-gcstress` | exit 0 on its third run: full-JIT `973/0` on the all-suites selection, `check-native` PASS, feature suites `28/28`, `check-gcstress` PASS, metadata PASS, `check-wasm` `407/407`, `check-wasm-jit` `280/407` |
| `check-sanitize` on `test` and `jit -Dwasm=true`, ASan and UBSan | all exit 0: `37/37`, `37/37`, `35/35`, `35/35` |
| Full Test262, joined per scenario against `out/test262-c9-full` | `92,218 / 923 / 902 skipped` -> `92,220 / 921 / 902` of 93,141, on the frozen build (its `summary.json` records the library's hash). Fail -> pass: the six scenarios under `Symbol/prototype/description/` (`get.js`, `wrapper.js`, `this-val-symbol.js`, default and strict). The six other flips are all in the wall-clock flaky family, five one way and one the other (`Atomics/waitAsync/no-spurious-wakeup-*`). `ThrowTypeError/unique-per-realm-non-simple.js` is `CHANGED` as in every join. No other scenario differs |

*Why the jit gate ran three times.* The first run of the seven gates was on
the version whose setter was too strict (above): `test`, `jit` and the
sanitizers passed, `debug-static` failed. After the correction all seven ran
again: six passed, and the jit gate failed in one step, `check-native`, where
`test-shared-basic` printed "normal GC must finalize unrooted external
ArrayBuffer once". That test fails by chance on any build. Its host program
was linked against three engines and looped, one process per run
(`c10/native-test-flake.txt`): 5 failures in 1,450 runs on the round-4
reference, which predates both fixes; 1 in 158 on the C9 build; 2 in 164 on
the C10 build. With one line added to the host to print the count, every
failure on the reference build reads `finalizeCount=0 after 5 collections`
(11 in 1,500 runs): the buffer is kept alive by something that looks like a
reference to it, and is never finalized twice. The test was not changed; the
third run of the jit gate passed.

Pins: `test` `2154 -> 2156`, `debug` `2206 -> 2208`;
`check-fulljit` `660 -> 662` on the default selection and `971 -> 973` on
`--all-jit-suites`, variants `679/659/678 -> 681/661/680`: both entries of
the new test are in the default selection and carry no exclusion tag. Linux
`RECORDED_BASELINE` `2990/2450 -> 2992/2452`, unverified locally as before.
`tools/build/check_fulljit.py` names the full-JIT pin in its own self-test and
moved with it; `tools/build/test_build_tools.py`: 130 OK.

**Performance.** Whole-suite interleaved A/B of the frozen C10 build against
the frozen C9 build (`ab-c10.txt`: 190 operations, geometric mean 1.0002, 0
checksum mismatches) and the smoke A/B (`smoke-c10.txt`, `8/8`, every reading
within 3.3%), both in the loaded-machine conditions of C9 (`aa-c9.txt` is the
calibration). The change adds a test to one getter and one store to each
property record's construction. Nothing in the suite uses a symbol, and
nothing was expected to move.

24 operations read 3% or more apart and 13 of them 5% or more; between two
runs of the same code in C9's receipts the counts were 25 and 12. Three
operations that read 5% or more apart in the suite are stable alone in a file
(11 repetitions, twice, with the same binary run against itself within 0.5%;
`c10/solo-moved.txt`), in milliseconds per operation:

| Operation | round-4 reference | C9 | C10 |
|---|---:|---:|---:|
| `obj.hasOwn` | 11.6-11.7 | 12.3-12.4 | 11.6 |
| `fn.apply.array.100k` | 66.8-67.1 | 66.6-67.1 | 61.4-61.6 |
| `fn.reflect.apply.100k` | 69.9-70.3 | 68.9-69.9 | 64.6-64.7 |

- `obj.hasOwn` is C9's +6% undone: the C9 build had it slower than the
  reference (shown there to be placement), and the C10 build has it at the
  reference's speed.
- The two `apply` operations are 8% faster in the C10 build than in the
  reference, the C9 build and two C10 builds with an irrelevant counter added
  to a store function (`c10/pad-apply.txt`), in every round and in steady
  state, block after block (`c10/apply-timeline.txt`). Their code is not
  touched: of every symbol in the two libraries, only the edited functions
  differ in size (by 4 to 32 bytes), besides the padding after the last one.
  I have not attributed the 8%. The object files the change enlarged shift the
  code that follows them, and the experiment that would isolate that (the same
  sources with the constructors' extra initializers removed) was not run.
  Nothing is credited to the change on their account.
- The other operations at 3% or more either moved between two runs of the same
  code in C9's receipts (`obj.keys`, `obj.json.roundtrip.small`,
  `ta.rab.create`, `ta.indexOf.u8.absent`, `obj.create.empty`, `re.exec.cached`,
  `re.search`) or are inside that band (`ta.set.u8.from.i32.1m` read +0.8% and
  +5.3% alone in two rounds; `ta.new.zero.1m` +0.6% and -1.3%).

The archived `ta.indexOf.u8.absent` timings here and below measured two
hits, not misses. The current benchmark limits its input bytes to 0-127
so that neither 254 nor 253 can occur.

*Erratum, found with C11.* `arr.map.ints` and `arr.map.objs` read +3.4% and
+3.6% in this run and were filed under the band. Measured alone they are
stable (`c11/solo-moved.txt`): the C10 build is 4.7% and 2.3% slower than
the round-4 reference on them, and the C11 build has them back at the
reference's speed. Both are code placement, shown in the C11 section: 204
bytes of never-called code after `JavascriptConversion.cpp` in the C11
sources bring the C10 readings back.

### C11. A Symbol wrapper is converted like any other object

**Found** in the triage of the full Test262 run (2 scenarios:
`Symbol/prototype/Symbol.toPrimitive/removed-symbol-wrapper-ordinary-toprimitive.js`),
classified in the first pass as open, fixed here at the owner's question
("Would we be able to fix the failing test?"). Reading the code to answer it
showed that the same lines were wrong in the default configuration, which is
the larger part of what this fix changes: `String(Object(Symbol('e')))`, a
template literal, `Array.prototype.join` and `new Error(wrapper)` gave
`"Symbol(e)"`, where the specification and V8 throw a `TypeError`.

**Required.** `Symbol.prototype[@@toPrimitive]` is: "Return ? ThisSymbolValue(this
value). The argument is ignored" (ECMA-262 `spec.html`, local copy): it returns
the symbol for every hint. `String(value)` returns the descriptive string only
when `value` is itself a Symbol; for a wrapper it does `? ToString(value)`,
which is `ToString(ToPrimitive(wrapper, string))`, and `ToString` of a symbol
throws. Once `@@toPrimitive` is deleted, `ToPrimitive` falls back to
`OrdinaryToPrimitive`, which fetches and calls the wrapper's `toString` and
`valueOf` (string hint: `toString` first; number and default: `valueOf`
first). If the wrapper's own prototype is something else, the methods come
from there.

**What happened.** Two shortcuts in `JavascriptConversion` skipped all of
that for a Symbol wrapper:

- *In `ToString`:* the wrapper became its symbol's descriptive string,
  whatever the context. That is the result of neither path. Measured against
  V8 on the default configuration (`c11/stock-wrapper{-v8,-before,-after}.txt`),
  7 of 21 shapes differed, all of them conversions to a string; with
  `@@toPrimitive` deleted and `toString` replaced, the replacement did not
  run (the Test262 file); with the wrapper's own prototype replaced or the
  prototype's methods deleted one at a time, 8 more lines differed
  (`c11/own-prototype-*.txt`, `c11/deletions-*.txt`).
- *In `ToPrimitive`:* the wrapper became its symbol unless a side-effect flag
  was set in its context. The flag is set by the definition of a property
  named `toString`, `valueOf` or `@@toPrimitive`, at compile time for an
  object literal and at run time for an assignment. A method that reaches the
  wrapper's prototype chain in any other way, through a Proxy or from another
  context, is not seen. For a wrapper whose prototype is a Proxy handing out
  `valueOf` and `toString`, the engine converted it as a plain Symbol wrapper:
  8 of 8 lines differed from V8 before the fix
  (`c11/proxy-prototype{-v8,-before}.txt`), and 8 of 8 still did once only
  the `ToString` shortcut was gone (the third mutant of the table below). In
  every shape of the first kind `ToPrimitive` had been right, which is why
  the first diagnosis stopped where it did: the mutation check found this
  one, on a test built for the purpose.

**Change.** `lib/Runtime/Language/JavascriptConversion.cpp`: both cases are
deleted. A Symbol wrapper takes the default branch of `ToPrimitive` and of
`ToString` like every other object. There is no counterpart in the JIT
(`lib/Backend` has no reference to the wrapper type in a conversion). What a
program sees: converting a Symbol wrapper to a string or a number throws a
`TypeError`, as in V8, unless its `@@toPrimitive`, `toString` or `valueOf`
says otherwise.

**Tests.** Two files, because the flag is set by the mere presence of a
definition in the compiled source:

- `test/es6/symbol-wrapper-conversion.js` (69 checks; rlexe: default and
  full JIT) needs such definitions, so in it the flag is set from compile
  time on. It covers a wrapper whose own prototype is an ordinary object, the
  prototype's methods deleted one at a time, the steps of the Test262 file
  with the fetch and call counts, the default configuration, and JIT-warmed
  callers. 26 of its checks fail on the build before the fix.
- `test/es6/symbol-wrapper-unflagged.js` (25 checks; rlexe: default and full
  JIT) defines no property with one of those names anywhere, not even in a
  branch that is never run; reading or calling one is fine. It is the only
  place where the behaviour with the flag unset can be checked: the default
  configuration, a wrapper whose prototype is a Proxy handing out the
  methods or `@@toPrimitive` from its `get` trap, and JIT-warmed callers.
  17 of its checks fail on the build before the fix.

Both pass on V8 through `c10/run-on-node.js` (they need only `print`), so
every expectation is V8's answer to the file's own code. Five expectations of
my first draft were wrong and V8 corrected them: a wrapper whose prototype
chain no longer includes `Symbol.prototype` stringifies as
`"[object Object]"`, not `"[object Symbol]"` (no `@@toStringTag`), and a
property key made from a wrapper is the symbol it wraps, not the wrapper.

**Mutation check** (`c11/mutations.txt`), one build per mutant, both tests
and two probes run on each:

| Mutant | `symbol-wrapper-conversion.js` | `symbol-wrapper-unflagged.js` | `stock-wrapper` probe | `proxy-prototype` probe |
|---|---|---|---|---|
| `ToString`: the case restored as it was | fails 26 of 69 | fails 10 of 25 | 7 of 21 differ | 3 of 8 differ |
| `ToString`: the shortcut guarded by the flag, else the generic path | passes | fails 10 of 25 | 7 of 21 differ | 3 of 8 differ |
| `ToPrimitive`: the unwrap guarded by the flag, restored | passes | fails 12 of 25 | 0 of 21 | 8 of 8 differ |
| the fix as committed | passes | passes | 0 of 21 | 0 of 8 |

The second and third mutants are the fix a narrower reading would have
produced, and only the second file catches them. My first version of the
test was the first file alone with its sections in another order: the second
mutant passed it, and tracing why showed that an object literal with a
`toString` method sets the flag when the file is compiled, and so led to the
`ToPrimitive` shortcut.

**What the gates caught.** One test in the tree relied on the old behaviour:
`test/es7/bigint-asintn.js` built an assertion message with
`"bigint=" + String(value)` for a list of values that includes
`Object(Symbol("1"))`. The message is evaluated before the assertion runs,
and `String()` of a Symbol wrapper throws a `TypeError` now, as it does in
V8. All three build gates failed on that one test (`c11/first-gate-run.txt`).
The message now uses the wrapper's own `toString()`; the assertions are
unchanged and the test passes on the build before the fix as well.

**Gates for C11** (logs `out/perf/gates-c11/`), on the tree built from the
final sources, whose 17 code and data sections are those of the frozen build
`out/perf-c11-build/jit/` (dylib `3848aa3b8764aba2...`), all seven in one
run:

| Gate | Result |
|---|---|
| `zig build check` (`test`) | exit 0: regression `2160/0` (es6 248, es7 140, TTBasic 145) |
| `zig build -Dprofile=debug-static check` | exit 0: regression `2212/0` (es6 253, es7 140, TTBasic 145) |
| `zig build -Dprofile=jit -Dwasm=true check check-fulljit check-wasm check-wasm-jit check-gcstress` | exit 0: full-JIT `977/0` on the all-suites selection, `check-native` PASS, feature suites `28/28`, `check-gcstress` PASS, metadata PASS, `check-wasm` `407/407`, `check-wasm-jit` `280/407` |
| `check-sanitize` on `test` and `jit -Dwasm=true`, ASan and UBSan | all exit 0: `37/37`, `37/37`, `35/35`, `35/35` |
| Full Test262, joined per scenario against `out/test262-c10-full` | `92,220 / 921 / 902 skipped` -> `92,225 / 916 / 902` of 93,141, on the frozen final build (its `summary.json` records the library's hash). Fail -> pass: the two scenarios of the Test262 file this fix is for. The seven other flips are all in the wall-clock flaky family, five one way and two the other (`Atomics/waitAsync/no-spurious-wakeup-*`). `ThrowTypeError/unique-per-realm-non-simple.js` is `CHANGED` as in every join. No other scenario differs: nothing in Test262 depended on a Symbol wrapper converting to its text |

After that run two comments in the test files were corrected, and nothing
else in the tree changed; all seven gates ran again on the committed tree
with the same results (`out/perf/gates-c11-committed-tree/`).

*The runs before that* (on the engine that had only the `ToString` shortcut
removed, and with one test file; logs in `out/perf/gates-c11-first-run/`
for the first run and `out/perf/gates-c11-first-engine/` for the next two):
the first run failed all three build gates on `test/es7/bigint-asintn.js`
(above), with the sanitizers green. After that test's message was corrected
the jit gate passed (full-JIT `975/0`) and the other two ran every test
green with a count one above the pins (`2158 / 0` against a pin of 2157,
`2210 / 0` against 2209): I had moved `test` and `debug` by one for a file
with two entries, where every such file moves them by two. The pins were
corrected and the two gates passed. Then the mutation check found the second
shortcut, the engine changed, a second test file was added, and everything
ran again.

Pins: `test` `2156 -> 2160`, `debug` `2208 -> 2212`;
`check-fulljit` `662 -> 666` on the default selection and `973 -> 977` on
`--all-jit-suites`, variants `681/661/680 -> 685/665/684`: four entries, two
files, none with an exclusion tag. Linux `RECORDED_BASELINE`
`2992/2452 -> 2996/2456`, unverified locally as before.
`tools/build/check_fulljit.py` names the full-JIT pin in its own self-test and
moved with it; `tools/build/test_build_tools.py`: 130 OK.

**Performance.** Whole-suite interleaved A/B of the frozen C11 build against
the frozen C10 build (`ab-c11.txt`: 190 operations, geometric mean 0.9992, 0
checksum mismatches) and the smoke A/B (`smoke-c11.txt`: `8/8`, every reading
within 1.6%), in the loaded-machine conditions of C9 and C10. The change
removes code from two conversion functions; nothing in the suite converts a
Symbol wrapper, and nothing was expected to move.

19 operations read 3% or more apart and 8 of them 5% or more; between two
runs of the same code in C9's receipts the counts were 25 and 12. All eight,
and `arr.map.ints`, were then measured alone (11 repetitions;
`c11/solo-moved.txt`, `c11/solo-rest.txt`):

- `obj.keys` and `ta.indexOf.u8.absent` take a few hundredths of a
  millisecond; the second reads 44% apart between two runs of the same
  binary.
- `ta.new.zero.1m` reads 5.7 ms or 13.5 ms for the same binary.
- `ta.slice.i32.1m` reads +1.4%, `new.Function.small` +2.2%,
  `ta.set.f64.from.i32.1m` +1.8% and `ta.set.u8.from.i32.1m` +2.3%, where
  the suite had +6.7%, -10.9%, -14.1% and -7.8%.
- The two `arr.map` operations are stable in every pair, in milliseconds per
  operation:

| Operation | round-4 reference | C9 | C10 | C11 |
|---|---:|---:|---:|---:|
| `arr.map.ints` | 40.5 | 41.1 | 42.2-42.4 | 40.4 |
| `arr.map.objs` | 22.5-22.6 | 23.0 | 23.0-23.1 | 22.7 |

So the C10 build is 4.7% and 2.3% slower than the reference on them, and the
C11 build has them back at the reference's speed. In C10's receipts the two
read +3.4% and +3.6% in the suite and were filed under the band; that was
wrong, and C10's section carries the erratum.

**Why they moved: code placement, not the change.** Between the C10 and the
C11 library every function from `JavascriptConversion::LongToDouble` on, in
that file and in every file linked after it, is 204 bytes earlier in the C11
one (`nm -n`; 13,391 text symbols). A build of the C11 sources with a
never-called function of exactly 204 bytes appended to
`JavascriptConversion.cpp` puts that code back at its C10 addresses and
reads like the C10 build: `arr.map.ints` 0.0% from C10 and 4.1% slower than
C11, `arr.map.objs` +0.4% and +2.1% (`c11/layout-a.txt`). With 212 or 220
bytes instead, `arr.map.ints` reads like C11 (`c11/layout-b.txt`), and so it
does in five builds with 1,200 to 4,800 bytes there (`c11/pad-same-tu.txt`)
and in two with a counter added to a store function (`c11/pad-map.txt`).
`arr.map.objs` reads like C10 at 204 and 220 bytes, between the two at 212,
like C11 in five of those seven builds and past C10's reading in two. So
the +4.7% of the C10 build and the recovery in the C11 build are one
alignment effect on code that neither change touched. Which function, and
what it is aligned against, I have not found; nothing is credited to the
change on their account. The same experiment would say whether the 8% on
the two `apply` operations in C10's section is placement as well; it has not
been run.

**The conditions of these receipts (added with C12).** A probe process of this
work ran orphaned on one of the machine's ten cores from 00:15 to 03:51 that
night: a run on a build of the tree that no longer exists, most likely a
mutant of the mutation check (one of them makes a conversion loop forever),
whose shell I lost. The final gates of C11, its Test262 run and the receipts
above were all taken with it. The probe does not hang on any kept build: 60
runs on each of the frozen C11 and C12 builds and on the tree's three
profiles, none above half a second. The whole-suite A/B was taken again
without it (`ab-c11-retaken.txt`): geometric mean 1.0015 over all 190
operations (0.9992 in the first run; 1.0004 and 0.9982 over the 181 that take
a tenth of a millisecond or more), 0 checksum mismatches, 14 operations at 3%
or more apart (19 in the first run). The two `arr.map` operations are at the
same milliseconds as before (`arr.map.ints` 41.8 to 40.4, `arr.map.objs`
23.5 to 22.6), `ta.set.f64.from.i32.1m` reads +0.2% where the first run had
-14.1%, and 24 operations moved by 3% or more between the two runs of the
same pair. The conclusions above stand.

**Open item found here: Number, String and Date wrappers.** `ToPrimitive`
has three more cases guarded by the side-effect flags only: a Number, a
String or a Date wrapper is unwrapped, or converted by the stock rule,
unless the flag is set, so a prototype chain that supplies the methods
without a definition is not consulted. With a Proxy as the wrapper's own
prototype, handing out `toString` and `valueOf` from its `get` trap
(`c11/wrappers-through-a-proxy{-v8,-before,-after}.txt`, 33 lines): 15 lines
differ from V8 on the fixed build, 6 for Number, 6 for String and 3 for Date
wrappers; 21 before it, the other 6 being the Symbol wrapper's. With the
Proxy handing out `@@toPrimitive` instead
(`c11/toprimitive-through-a-proxy{-v8,-before,-after}.txt`, 45 lines): 7
differ after the fix, 11 before. When the method is defined on an object, so
that the flag is set (`c11/toprimitive-through-a-proxy-defined{-v8,-before,
-after}.txt`, 40 lines), every line matches V8 on both builds but the Symbol
wrapper's two before the fix, which were the `ToString` shortcut.

A Proxy is not needed. A wrapper whose own prototype was re-pointed, to an
empty object, to `null` or to an array, is converted the same wrong way
(`c11/wrapper-prototypes{-v8,-before,-after}.txt`, 83 lines: Number 12,
String 7 and Date 1 differ, before the fix and after it alike), because
`Object.prototype`'s `valueOf` and `toString` are then what the chain
supplies. So each shortcut holds only while the wrapper's prototype chain is
the original one, and the flags say nothing about that. A chain that still
leads to the original prototype (an object made with
`Object.create(Number.prototype)`) is converted rightly. Boolean and BigInt wrappers
have no such case and matched V8 throughout, as did ordinary objects, arrays
and functions with the same prototype: `MethodCallToPrimitive` skips the
lookup of `@@toPrimitive` only when the object and its prototype chain are
known to hold no special property, and that check turns back at a Proxy
(`PrototypeChainCache::CheckProtoChainInternal`). The engine had all of this
before this work. Not changed here: it is a different set of sites, with a
cost of their own to measure, and it should be its own change with these
probes as its tests.

### C12. A SharedArrayBuffer takes the prototype of its constructor's realm

**Found** in the triage of the full Test262 run (2 scenarios:
`SharedArrayBuffer/proto-from-ctor-realm.js`) and classified there as open;
fixed here as the next diagnosed item, the one with a failing test.

**Required.** GetPrototypeFromConstructor (ECMA-262 `spec.html`, local copy):
a new object's prototype is `newTarget.prototype` when that is an object, and
otherwise the intrinsic default prototype *of the realm of the constructor*
(GetFunctionRealm, which follows bound functions and proxies to their
target). So `Reflect.construct(SharedArrayBuffer, [], C)`, with `C` a
function of another realm whose `prototype` is `null`, gives an object whose
prototype is that realm's `SharedArrayBuffer.prototype`.

**What happened.** The realm fallback came into the engine with `7e50c538e`
("b2 cross-realm 1/3: GetPrototypeFromConstructor realm fallback"):
`JavascriptOperators::OrdinaryCreateFromConstructor` resolves the
counterpart intrinsic through a table, and `ArrayBuffer`'s constructor, which
reads `newTarget.prototype` before it allocates so that an allocation failure
comes after any user code, was given the same fallback on its own path. The
`SharedArrayBuffer` constructor has the same early lookup and was not given
it: it used `newTarget.prototype` when that was an object, and otherwise left
the buffer on the current realm's prototype. The table already held
`SharedArrayBuffer.prototype`; nothing else was missing.

Measured against V8 (`c12/sab-proto-from-ctor{-v8,-before,-after}.txt`, 16
lines), 6 lines differed before the fix: a foreign newTarget whose
`prototype` is `null`, `5` or `undefined`, a bound function of the other
realm, a Proxy of a foreign function, and the growable form of the first.
Everything else matched, before and after: an explicit prototype object of
either realm, the other realm's `SharedArrayBuffer` as the newTarget, every
same-realm shape, and the same shapes with `ArrayBuffer`.

**Change.** `lib/Runtime/Library/SharedArrayBuffer.cpp`, after the
allocation: the branch `ArrayBuffer`'s constructor has. When
`newTarget.prototype` was not an object, the realm of the newTarget supplies
the counterpart of this realm's `SharedArrayBuffer.prototype`. Thirteen
lines. `new SharedArrayBuffer(n)` does not enter it, because its newTarget's
prototype is an object.

**Tests.** `test/es6/crossRealmSemantics.js`, the in-tree test of the realm
fallback, checks a list of builtins, the typed-array and `ArrayBuffer` group
and the bound and proxy shapes; `SharedArrayBuffer` was in none of the
three. It now is: with the other builtins, through a cross-realm newTarget
whose `prototype` is `null` and then with an explicit prototype object; in
the `ArrayBuffer` group, fixed and growable, with `instanceof` through both
realms and a same-realm newTarget that must keep this realm's prototype; and
in the bound and proxy shapes. Three of its eight subtests fail on the build
before the fix (`c12/crossRealmSemantics-test-before.txt`); it passes after,
in the default configuration and with the full JIT forced. The file needs the
unit-test framework, which Node does not have, so its expectations are V8's
answers to the same shapes in the probe.

**Mutation check** (`c12/mutations.txt`), one build per mutant:

| Mutant | `crossRealmSemantics.js` | the Test262 file | the probe |
|---|---|---|---|
| no fallback: the build before the fix | 3 of 8 subtests fail | 2 of 2 scenarios fail | 6 of 16 lines differ |
| the counterpart of `ArrayBuffer.prototype` instead | 3 of 8 fail | 2 of 2 fail | 7 of 16 differ |
| `newTarget.prototype` as an object is ignored | 1 of 8 fails | passes | 4 of 16 differ |
| the newTarget object's own context, not its target chain's | 1 of 8 fails | passes | 1 of 16 differs |
| the fix as committed | passes | passes | 0 of 16 |

Two mutants pass the Test262 file. Only the explicit-prototype check, which
the first group of the file gives every builtin, catches the third, and only
the proxy shape catches the fourth.

**Found while listing the other private readers.** Five more constructors
read `newTarget.prototype` themselves instead of going through
`OrdinaryCreateFromConstructor`. Those of `FinalizationRegistry`, `WeakRef`
and the `Intl` and `Temporal` objects ask the shared function for the realm.
The abstract `Iterator` constructor has a fallback of its own that takes the
realm from the newTarget *object*. A Proxy has the proxy's realm, not its
target's, so `Reflect.construct(Iterator, [], new Proxy(foreignFunction, {}))`
gives this realm's `Iterator.prototype` where V8 gives the other realm's
(`c12/iterator-proto-realm{-v8,-c12}.txt`, 9 lines, 2 differ; no Test262
test covers it, and the bound shape is right). It is one line, and its own
change: C13, below.)

**Gates for C12** (logs `out/perf/gates-c12/`), on the tree built from the
final sources, whose 17 code and data sections are those of the frozen build
`out/perf-c12-build/jit/` (dylib `f1df07d9b50a3202...`), all seven in one
run, at the first attempt:

| Gate | Result |
|---|---|
| `zig build check` (`test`) | exit 0: regression `2160/0` (es6 248, es7 140, TTBasic 145) |
| `zig build -Dprofile=debug-static check` | exit 0: regression `2212/0` (es6 253, es7 140, TTBasic 145) |
| `zig build -Dprofile=jit -Dwasm=true check check-fulljit check-wasm check-wasm-jit check-gcstress` | exit 0: full-JIT `977/0` on the all-suites selection, `check-native` PASS, feature suites `28/28`, `check-gcstress` PASS, metadata PASS, `check-wasm` `407/407`, `check-wasm-jit` `280/407` |
| `check-sanitize` on `test` and `jit -Dwasm=true`, ASan and UBSan | all exit 0: `37/37`, `37/37`, `35/35`, `35/35` |
| Full Test262, joined per scenario against `out/test262-c11-full` | `92,225 / 916 / 902 skipped` -> `92,222 / 919 / 902` of 93,141, on the frozen C12 build (its `summary.json` records the library's hash). Fail -> pass: the two scenarios of the Test262 file this fix is for, and two of the wall-clock flaky family. Pass -> fail: seven of that family (`Atomics/waitAsync/no-spurious-wakeup-*`), nine flips in it against a run taken while other jobs held the load average near 16. `ThrowTypeError/unique-per-realm-non-simple.js` is `CHANGED` as in every join. No other scenario differs |

No file or entry was added, so the pins are those of C11 and every count is
the one its gates gave. `crossRealmSemantics.js` ran in each of the three
configurations of the build gates and with the full JIT forced. The gates
and the Test262 run were still taken with the orphaned process of the C11
section running (found and killed at 03:51, the minute the run ended); the
receipts below were taken after it.

**Performance.** Whole-suite interleaved A/B of the frozen C12 build against
the frozen C11 build, twice (`ab-c12.txt`, `ab-c12-second.txt`: 190
operations each, 0 checksum mismatches), and the smoke A/B (`smoke-c12.txt`:
`8/8`, every reading within 3.2%); not a quiet machine (load averages in the
files), and no engine process of this work running. The change adds a branch
to the `SharedArrayBuffer` constructor that `new SharedArrayBuffer(n)` never
takes, and nothing in the suite reaches it; nothing was expected to move.

Over the 180 operations that take a tenth of a millisecond or more and are
not `ta.rab.create`, the geometric mean is 1.0007 in both runs. Over all 190
it is 1.0093 and 0.9827, and the difference between those numbers is the
lesson of these receipts:

- Nine operations take less than a tenth of a millisecond. In the first run
  two of them, `obj.keys` and `ta.indexOf.u8.absent`, read 67% and 211%
  apart and gave the run its +0.9 points; in the second they read 56% and
  73% apart the other way.
- `ta.rab.create` read 5.4 ms in one build and 1.7 ms in the other in the
  second run, as it does from run to run on one build (C9's receipts).
  Without it and the nine above, the two runs agree.
- In the first run `map.get.str.hit` (+8.0%), `set.has.str.hit` (+8.2%) and
  `map.get.str.miss` (+14.5%) read slower in the C12 build. Alone, with the
  rest of their section of the suite's file and in its order, the three read
  within 2.4% of each other, as either build reads against itself
  (`c12/solo-mapset2.txt`), and in the second whole-suite run within 1.5%.
- `re.exec.literal.global` reads +3.3% in both runs. Alone it is smaller
  but there, +2.0% and +1.2%, with the same binary against itself at ±0.2%
  (`c12/solo-regexp.txt`). It is placement, as the two `arr.map` operations
  were between C10 and C11: 88 bytes of never-called code after
  `SharedArrayBuffer::NewInstance` in the C11 sources put the code after it
  at its C12 addresses and read +2.7% against C11 and -0.4% against C12,
  with the Map and Set operations alike on all three (`c12/layout.txt`).

Between the two runs of the same pair 17 of those 180 operations moved by 3%
or more. Nothing is attributed to the change and nothing is debited to it.
To carry forward: the C12 build reads about 2% slower than the C11 build on
`re.exec.literal.global`, so the next build is compared against both; and
the geometric mean over all operations is only as good as its least reliable
members, so a receipt quotes the mean over the operations that take a tenth
of a millisecond or more.



### C13. The Iterator constructor takes the realm of a proxied newTarget from its target

**Found** while listing, for C12, the other constructors that read
`newTarget.prototype` themselves. No Test262 test reaches the shape; the
probe is the evidence.

**Required.** As for C12: when `newTarget.prototype` is not an object, the
abstract `Iterator` constructor gives an object on the `Iterator.prototype` of
the realm GetFunctionRealm finds for the newTarget, which is the target's
realm for a Proxy and for a bound function.

**What happened.** `JavascriptIterator::NewInstance` has a realm fallback of
its own, and it took the realm from the newTarget *object*. That is right
for an ordinary function and for a bound function made in its target's realm,
and wrong for a Proxy, which has the realm it was created in, and for a bound
function made through this realm's `bind`. So
`Reflect.construct(Iterator, [], new Proxy(foreignFunction, {}))` gave this
realm's `Iterator.prototype`. Three of the probe's ten lines differed from V8
(`c13/iterator-proto-realm{-v8,-before}.txt`): a Proxy of a foreign function,
a Proxy of a bound one, and a bound function made with this realm's `bind`.

**Change.** One line in `lib/Runtime/Library/JavascriptIterator.cpp`: the
realm comes from `JavascriptOperators::GetFunctionRealm`, the shared helper
that follows proxies and bound functions to their target, as every other
realm fallback does. The library's 17 code and data sections are the same
size as the C12 build's.

**Tests.** `test/es6/crossRealmSemantics.js` once more: `Iterator` joins the
builtins of the first group (a foreign newTarget whose `prototype` is `null`,
then an explicit prototype object), the second (the fallback, and a
same-realm newTarget that must keep this realm's `Iterator.prototype`), and
the bound and proxy shapes of the third. On the build before the fix one of
its eight subtests fails, on the proxy shape; the other new assertions hold
before and after and are there for the mutants. It passes after, in the
default configuration and with the full JIT forced. The expectations are
V8's answers to the same shapes in the probe.

**Mutation check** (`c13/mutations.txt`), one build per mutant:

| Mutant | `crossRealmSemantics.js` | the probe |
|---|---|---|
| the realm from the newTarget object itself: the build before the fix | 1 of 8 subtests fail | 3 of 10 lines differ |
| the fallback dropped | 3 of 8 fail | 6 of 10 differ |
| the other realm's `AsyncIteratorPrototype` instead | 3 of 8 fail | 6 of 10 differ |
| the fix as committed | passes | 0 of 10 |

**Gates for C13** (logs `out/perf/gates-c13/`), on the tree built from the
final sources, whose 17 code and data sections are those of the frozen build
`out/perf-c13-build/jit/` (dylib `927d7db38141bdb2...`), all seven in one
run, at the first attempt:

| Gate | Result |
|---|---|
| `zig build check` (`test`) | exit 0: regression `2160/0` (es6 248, es7 140, TTBasic 145) |
| `zig build -Dprofile=debug-static check` | exit 0: regression `2212/0` (es6 253, es7 140, TTBasic 145) |
| `zig build -Dprofile=jit -Dwasm=true check check-fulljit check-wasm check-wasm-jit check-gcstress` | exit 0: full-JIT `977/0` on the all-suites selection, `check-native` PASS, feature suites `28/28`, `check-gcstress` PASS, metadata PASS, `check-wasm` `407/407`, `check-wasm-jit` `280/407` |
| `check-sanitize` on `test` and `jit -Dwasm=true`, ASan and UBSan | all exit 0: `37/37`, `37/37`, `35/35`, `35/35` |
| Full Test262, joined per scenario against `out/test262-c12-full` | `92,222 / 919 / 902 skipped` -> `92,226 / 915 / 902` of 93,141, on the frozen C13 build (its `summary.json` records the library's hash). The fix has no scenario of its own and none changed: the eight flips are all in the wall-clock flaky family, six one way and two the other (`Atomics/waitAsync/no-spurious-wakeup-*`). `ThrowTypeError/unique-per-realm-non-simple.js` is `CHANGED` as in every join. No other scenario differs |

No file or entry was added, so the pins are those of C11. After the gates the
mutation check was run again with the ten-line probe; the source was restored
byte for byte and the tree's build has the frozen build's code sections again.

**Performance.** Whole-suite interleaved A/B of the frozen C13 build against
the frozen C12 build (`ab-c13.txt`: 190 operations, 0 checksum mismatches)
and the smoke A/B (`smoke-c13.txt`: `8/8`, every reading within 2.0%); not a
quiet machine (load averages in the files), no engine process of this work
running. The change replaces one call inside
`JavascriptIterator::NewInstance`, on a path no operation of the suite takes.

Over the 180 operations that take a tenth of a millisecond or more and are
not `ta.rab.create`, the geometric mean is 0.9994, the median difference
0.40% and its 90th percentile 1.8%; over all 190 it is 0.9969, the difference
being the operations under a tenth of a millisecond and `ta.rab.create`
again. Five of the 180 read 3% or more apart. Alone (`c13/solo-moved.txt`),
four of them read within 1.1% of each other, as either build reads against
itself: `arr.sort.objs.key` -4.9% in the suite and +1.0% and -0.1% alone;
`arr.indexOf.str.absent` +3.2% and -0.7% twice; `ta.ab.create4k` +3.2% and
+0.8%, -1.1%; `ta.set.u8.from.i32.1m` +3.0% and +0.5%, +0.1%. The fifth,
`ta.new.zero.1m`, is the operation that reads bimodally on one build (C11's
receipts): -17.1% in the suite, +9.7% and +5.6% alone, -5.2% against itself.

No function moved: between the two libraries all 33,477 symbols are at the
same address (`nm -n`), so the placement effects of the earlier sections
cannot appear here. Nothing is attributed to the change and nothing is
debited to it.



### Investigated, not fixed: `arguments.callee` for a non-simple parameter list in sloppy code

- **Required:** a non-simple parameter list gives an *unmapped* arguments
  object even in sloppy code, and its `callee` is the realm's restricted
  accessor (`%ThrowTypeError%`), as for strict code. V8 does this. Test262
  `ThrowTypeError/unique-per-realm-non-simple.js`.
- **What holds already:** the object is unmapped in every other respect
  (writing `arguments[0]` does not change the parameter; checked interpreted
  and JIT'd, identical to V8), and for strict functions `callee.get ====
  callee.set ==== the realm's %ThrowTypeError%`.
- **What does not:** for `function f(a = 0) { return arguments; }` in sloppy
  code, `callee` is a plain data property holding the function, and reading it
  returns the function instead of throwing.
- **Where the fix is not:** installing the accessor in
  `JavascriptOperators::FillScopeObject`'s unmapping branch (the path the
  interpreter's `letArgs` flag selects) had no effect, and instrumentation
  showed that branch is not executed for this case. The creation path that
  materialises this object was not found; the change was reverted rather than
  left in place. Whoever picks this up should start by breaking on
  `HeapArgumentsObject::ConvertToUnmappedArgumentsObject` for the function
  above.

### Historical checkpoint after C7

- This checkpoint used `879b1fcb6` (C7). The list below describes the
  outstanding work at that point, before C8-C13 and changes 7-8.
- For the next performance round the reference binary ("A") is the build of
  `879b1fcb6`, frozen in `out/perf-round3-reference/jit/`; its full Test262
  results (`out/test262-batche-full`, `92,210 / 931 / 902 skipped`) are the
  "before" for the next comparison. This supersedes the earlier historical checkpoints
  that named `out/perf-conformance/jit/`.
- Open out-of-spec items, all recorded above with what was established:
  `Object.create` on an array iterator; `SharedArrayBuffer` from another
  realm's constructor; `ToPrimitive` / `ToString` shortcuts for Symbol
  wrappers; `arguments.callee` for a non-simple parameter list in sloppy
  code; `Symbol().description` (needs a representation change); typed-array
  `[[Set]]` with an invalid canonical index on the prototype chain; and the
  two test-host detach-helper limitations.
- The performance candidates investigated before this work (JSON string
  escaping, `Array.from` / `TypedArray.from`, `set(jsArray)`) are unchanged
  and still queued.

## Round 3 log (performance work resumed after the conformance fixes)

Reference binary ("A") for this round: the build of `879b1fcb6`, the last
engine change of the conformance work, frozen in `out/perf-round3-reference/jit/`
(`ch` `190d760e2cdd2f39...`, dylib `0b9610b7cd8dbc6a3...`). Its full Test262
results (`out/test262-batche-full`, `92,210 / 931 / 902 skipped`) are the
"before" for the next comparison. Notes are appended as each candidate is
worked.

| # | Step | Outcome |
|---|---|---|
| 1 | Candidate survey on the reference (`tools/bench/micro/30_json.js`) | `JSON.stringify` of the string-heavy document 0.92 ms against 0.03 ms to parse the same document; the mixed document 6.6 ms, the number document 4.3 ms, the indented mixed document 7.8 ms |
| 2 | **Change 7 (JSON.stringify copies runs of characters that need no escaping)** | -37% on the string-heavy document; see below |
| 3 | Writing the change: two failed builds | my scripted edit left a duplicate helper and then a stray closing brace that ended `namespace Js` early; both were compile errors and were fixed before anything was measured. One "identical output" probe line printed during those failed builds came from the old binary and was not counted; the comparison was redone after a clean build |
| 4 | Writing the test: three wrong expectations, all caught before the engine ran them | (a) I had pinned DEL (U+007F) as escaped; `JSON.stringify` escapes only code units below U+0020. (b) a hard-coded output length was simply wrong; now computed. (c) an exhaustive 1,048,576-pair loop would have been far too slow in the debug gate; now a 64 x 64 sample with all four corners. One further mistyped literal (a lone high surrogate before a pair) was caught by validating the whole file under V8 with stubbed framework objects |

### Change 7 -- `JSON.stringify` copies runs of characters that need no escaping

**Code** (`lib/Runtime/Library/JSONStringBuilder.cpp`):
`EscapeAndAppendString` appended every code unit with its own out-of-line
`AppendCharacter` call. It now copies each maximal run of code units that would
have taken the final branch of its switch (U+0020 and above, other than `"` and
`\`, and not a surrogate) with one `AppendBuffer`, and handles every other code
unit exactly as before through the unchanged switch. The set of code units that
take the copy is defined by one predicate, `NeedsNoEscaping`, written to match
that branch and nothing else.

**Correctness.** The output is meant to be byte-identical to before, and was
checked that way: 7,329 dumped outputs (random strings over every character
class, every interesting code unit alone and leading / inside / trailing a
plain run, unpaired surrogates at run boundaries, 74,000-character runs and
30,000 alternating runs) compared byte for byte between the reference and the
candidate: identical. A 9,000-case checksum over random strings matches both
the reference and V8. Test262 `JSON`: `332 / 0`, unchanged.

**Performance** (interleaved A/B, median of 5; raw
`tools/bench/results/perf-updates/ab-round3-json-escape.txt`):

| Operation | Reference | Change 7 | Delta |
|---|---:|---:|---:|
| `JSON.stringify`, string-heavy document (4,000 strings, ~275 KB) | 0.92 ms | 0.58 ms | **-37%** |
| `JSON.stringify`, mixed document | 6.56 ms | 6.47 ms | -1.5% |
| `JSON.stringify`, number document | 4.30 ms | 4.27 ms | -0.6% |
| `JSON.stringify`, mixed document with 2-space indent | 7.78 ms | 7.88 ms | +1.3% |
| `JSON.parse` (four documents) | | | -2.6%..+1.0%, noise |

An estimate of mine was wrong here: writing this candidate up in round 2 I
expected "most of" the per-character cost to go away. The escape loop was
about a third of the string-heavy document's time; the rest is elsewhere
(the scanner pass over the same text, building the property list, the
structural characters). Where exactly is not yet measured: profiling this
document is the next step before touching `JSON.stringify` again.

**Test.** New `test/JSON/stringify-escape-runs.js` (rlexe: default): a
reference quoter written from the rules, compared with the engine on 1,500
random strings in four shapes (plain, in an array, indented, as a property
name); every BMP code unit alone and in a run (every second one above U+00FF
outside the surrogate ranges, all of the rest); a 64 x 64 sample of surrogate
pairs; and pinned outputs at the run boundaries. The whole file was first run
under V8 with stubbed framework objects: 3 bodies, 0 mismatches. It passes on
the reference binary and the candidate in interpreter, full JIT, default and
`-CollectGarbage` modes, so it pins existing behaviour. It takes 0.4 s on the
jit build, 4.2 s interpreted there, and 23.5 s in the `debug-static` build
interpreted (a first version with 6,000 random strings took 81 s there, which
would have hit the 60 s per-test limit of that gate; the volume was reduced
without changing what is covered).

Pins: `test` 2145 -> 2146, `debug` 2197 -> 2198 for the new entry; `fulljit`,
its variants and `--all-jit-suites` unchanged (JSON is in none of those
selections); Linux `RECORDED_BASELINE` 2981/2441 -> 2982/2442, unverified
locally as before. In-tree `JSON`, `es6`, `es7` suites: `399 / 0` and `384 / 0`.

**Gates for change 7** (candidate dylib from the build with the change; all run
on the same sources):

| Gate | Result |
|---|---|
| `zig build check` (`test`) | exit 0: regression `2146/0` |
| `zig build -Dprofile=debug-static check` | exit 0: regression `2198/0` |
| `zig build -Dprofile=jit -Dwasm=true check check-fulljit check-wasm check-wasm-jit check-gcstress` | exit 0: fulljit `968/0`, `check-wasm` `407/407`, `check-wasm-jit` `280/407`, `check-gcstress` PASS, metadata PASS, feature suites `28/28` |
| `check-sanitize` on `test` and `jit -Dwasm=true`, ASan and UBSan | all exit 0: `37/37`, `37/37`, `35/35`, `35/35` |
| Full Test262, joined per scenario against `879b1fcb6` | `92,210 / 931` -> `92,213 / 928` of 93,141; every flip is an `Atomics/waitAsync` timing case (6 one way, 3 the other); nothing else changed |
| Interleaved `check_perf_smoke.py` A/B (9 iterations, warmup 1) | PASS `8/8` (`round3-smoke-ab-json-escape.txt`) |
| `tools/build/test_build_tools.py` | 130 tests OK against the moved pins |

**Where the remaining time goes** (measured after the change, on both
binaries; same 4,000-string document; `Date.now()` has 1 ms resolution, so
only the figures above a few milliseconds per sample are quoted):

| | Reference | Change 7 |
|---|---:|---:|
| `JSON.stringify(strs)` with the result unused (the call-time walk: property list, escaped lengths) | 0.17-0.20 ms | 0.17 ms |
| the same, then materialising the text (the lazy build) | 0.83 ms | 0.43-0.47 ms |
| one 275 KB string, stringify and materialise (pure per-character cost) | 0.57 ms | 0.23 ms |

So the lazy build fell from about 0.63 ms to about 0.27 ms and is untouched by
nothing further yet; the call-time walk did not move, as expected. What is
left splits roughly 40 / 60 between the walk and the build. Two known
per-character passes remain: `JSONStringifier::CalculateStringElementLength`
(one table lookup and one add per character, at call time) and the run scan in
`EscapeAndAppendString` (five comparisons per character, in the build).
Lower bounds for each are not established; a profile of this document would
say whether another 0.1-0.2 ms is available here. I stopped at this change
because the other surveyed candidates have a larger upside for the same
effort (`Array.from` / `TypedArray.from` at 120 / 134 ns per element,
`TypedArray.set(jsArray)` at 13.9 ns per element) and turned to those next.
The four-suite benchmark receipts for this batch follow change 8.

| # | Step | Outcome |
|---|---|---|
| 5 | **Change 8 (`TypedArray.set` and the typed array constructor with a plain Array source)** -- three designs | -90% on the benchmark; see below |
| 6 | Design 1: read each element with the array's `DirectGetItemAt` | only -5%: on a large array that is a segment lookup per element (a B-tree find once the array has a segment map), as slow as the generic read it replaced |
| 7 | Design 2: walk the segments, re-locate after every generic element | dense sources -98%, but sources made of holes got *slower* (every other element a hole +29%, one element at the end +42%): each hole paid a re-location from the head. Rejected |
| 8 | Design 3 (kept): re-locate only when the generic read finds something | dense -98%, holey faster, all-hole sources +2.7% (see below) |
| 9 | Writing the code: four failed builds in a row | patch-on-patch edits left unbalanced parentheses, an undeclared variable, a use of the protected `GetSegmentMap`, a missing `inline` and a condition that was not the store condition. Each was a compile error or a failed assertion of my own script, and each rewrite was done as one whole block. No measurement from those builds was counted |
| 10 | The differential test found a real bug in the change | a hole inside a segment is stored as the engine's missing-item sentinel, and the first version tested that sentinel against "is this a number?" before screening it out, so holes were raw-stored as a *negative* NaN. The sentinel is now checked first and the bytes are pinned in the test |
| 11 | Four errors in the test, none of them engine bugs | (a) logging from prototype getters with `log.push` threw: `push` sets that index on the log, and with a setter-less accessor at the same index on `Array.prototype` the specification makes that store throw a `TypeError` (the engine's wording for it, "object is not extensible", is misleading, the behaviour is right). (b) an "unboxed array with a hole" was built *after* the prototype accessors existed, so it never got its own elements at those indices (a sloppy store against a setter-less accessor fails silently). (c) a fixed-length view's expected bytes were the opposite of what the reference binary produces. (d) two array-like "mirrors" did not model array truncation or growth. All corrected against the reference binary and the specification |
| 12 | Mutation check: "never re-read state after user code" | behaviour alone did not catch it: on the *source* side only under the JIT (unboxed arrays exist only there), and on the *target* side not at all, because a stale store into a shrunken or detached target lands outside anything a view can read and a resizable buffer's storage does not move on resize (checked). So the test cannot see it; a debug-only assertion can. Its first two versions were themselves wrong (one flagged an out-of-range but attached view, which must also not be stored into; one tested a flag instead of the store condition). The final one states the store condition itself and sits at every element of a fast stretch; with it the `debug-static` build stops the mutant in the target-change section and the full-JIT build stops it in the source-change section. The rlexe entry therefore has a full-JIT variant too |

### Change 8 -- `TypedArray.set` and the typed array constructor copy a plain Array from its segments

**Code** (`lib/Runtime/Library/TypedArray.cpp`, plus one small accessor,
`JavascriptArray::FindSegmentOfIndex`, in `JavascriptArray.{h,inl}`: the segment
lookup `DirectGetItemAt` does, without reading the element). `SetObject` and
`SetObjectNoDetachCheck` (the `set` method and the constructor's array-source
path) used one loop, `Get(src, k)` then `DirectSetItem`, for every element.
When the source is a `JavascriptArray` and the destination is not a BigInt
typed array, `CopyFromJavascriptArray` now walks the source's segments:

- an own element holding a number is written straight to the destination's
  raw buffer with the same element conversion `DirectSetItem` applies
  (the functions of change 5); unboxed int and float segments are read
  unboxed, nothing is boxed on the way;
- an own primitive (`undefined`, `null`, a string, a boolean) goes to
  `DirectSetItem` directly: its conversion runs no user code;
- a hole, an accessor, an object or a symbol takes the unchanged generic
  path (`Get` + `DirectSetItem`).

The generic path is the only place user code can run (a prototype getter,
`ToNumber` on an object), and it is also the only thing that can reshape the
source or the target. The loop relies on cached state (the source's segment
kind and segment pointer, the target's live length and buffer pointer) only
across a stretch with no generic read that *finds* something: a hole whose
generic read finds nothing (empty prototype chain) runs no user code, so a
run of holes is finished with the old loop and the walk goes on. Whenever a
generic read finds something, everything is read again before the next own
element is used. BigInt destinations and non-array sources keep the old loop
untouched.

**Correctness.** The store condition itself is asserted in debug builds for
every element of a fast stretch (step 12): a fast store needs an index within
the target's live length, which is zero once detached. A missed refresh would
otherwise be memory-unsafe without being observable.

**Performance.** Interleaved A/B, median of 5 (raw
`tools/bench/results/perf-updates/ab-round3-set-from-array.txt`), and the
probes `setarray.js` and `allholes.js` with their outputs
(`round3-probes/setarray-{reference,final}.txt`,
`round3-probes/allholes-{reference,final}.txt`), measured on the round-3
reference and re-measured on the C8 head, whose `TypedArray.cpp` is that of
change 8:

| Operation | Reference | Change 8 | Delta |
|---|---:|---:|---:|
| `Int32Array.set(jsArray)`: one `set` of 100,000 integers (micro operation `ta.set.jsarray.only.100k` is 60 sets: 82.72 -> 8.11 ms) | 1.38 ms | 0.135 ms | **-90%** |
| `ta.set.array.100k`: build the array with `push`, then `set` it (60 calls: 99.08 -> 24.59 ms) | 1.65 ms | 0.41 ms | -75% |
| 100,000 integers -> `Int32Array` (`setarray.js`, per element) | 12.5 ns | below the probe's 1 ms resolution | |
| doubles -> `Float64Array` (per element) | 15.75 ns | 2.25 ns | -86% |
| every other element a hole (`allholes.js`, per element) | 21.6 ns | 13.8 ns | -36% |
| one hole, then 99,999 numbers | 13.6 ns | 1.1 ns | -92% |
| an object every 10th element | 17.75 ns | 7.0 ns | -61% |
| `new Int32Array(ints)` (`setarray.js`, per element) | 11.5 ns | 0.25 ns | -98% |
| 100,000 holes, one element at the end (`allholes.js`) | 24.9 ns | 25.6 ns | **+2.8%** |
| 100,000 holes from `Array(N)` | 24.9 ns | 25.6 ns | +2.8% |

**Erratum, found in the verification pass.** The first version of this table,
and the commit message of `ca59fec71`, gave the first row as 13.8 -> 1.4 ms.
The micro operation runs 60 `set` calls and the harness reports the total, so
one set is 82.72 / 60 = 1.38 ms before and 8.11 / 60 = 0.135 ms after; 13.8
and 1.35 are the per-element figures in nanoseconds. I had divided by 6. The
ratio was right and the absolute figures were ten times too large. The other
per-element rows had quoted readings from intermediate runs that were not
committed (11.3 -> 0.5 for the constructor, 13.7 and 17.5 for two hole
shapes); the table now quotes committed receipts only. The original receipts
of this change (`round3-set-from-array-probe-*.txt`) agree with the
re-measurement within 0.25 ns.

The last two rows are the cost of the change on its degenerate input, an array
made of holes: the generic path per element is unchanged, and writing the hole
loop out explicitly (no lambda) made no difference (26.3 ns), so this is code
placement rather than extra work. It was consistent over three interleaved
rounds (25.0 -> 25.6 ns there, +2.7%) and is recorded rather than explained
away. Everything else in the two
micro files is inside the noise band (geomean of 130 operations -1.3%, 0
checksum mismatches); `new.Function.small` read +14% once and -2.2%, -0.6%,
+0.6% in three isolated interleaved rounds, i.e. the run-to-run variance of a
1 ms operation.

**Test.** New `test/typedarray/typedarray-set-from-array.js` (rlexe: default
and full JIT): the reference is the old generic path itself, an array-like
object with the same own data and accessor properties on `Array.prototype`,
compared byte for byte -- 600 random arrays into every numeric kind with and
without holes at random offsets, ten array shapes (holes at both ends,
alternating, far elements, 20,000 dense, long-then-hole, hole-then-long),
array kinds (literals, unboxed int and float arrays, frozen, cross-realm),
offsets and the `RangeError` cases, and the edge values of every destination
conversion. With user code the expectations are stated from the specification
and from the reference binary: holes under prototype data properties and
getters, accessors on the array, `ToNumber` once per element in order,
exceptions, and user code that truncates, grows or rewrites ahead in the
source, turns an unboxed array into an ordinary one during the copy, detaches
the target, or shrinks, regrows or puts a fixed view out of range. The file
passes on the reference binary in all four modes, so it pins existing
behaviour. Debug-build time: 25 s interpreted.

Pins: `test` 2146 -> 2148, `debug` 2198 -> 2200 for the two new entries;
`fulljit`, its variants and `--all-jit-suites` unchanged. Linux
`RECORDED_BASELINE` 2982/2442 -> 2984/2444, unverified locally as before.
In-tree `typedarray`, `es6`, `Array`, `JSON`: `459 / 0` and `443 / 0`.
Test262 `TypedArray/prototype/set`, `TypedArrayConstructors`, `TypedArray/from`,
`TypedArray/of`: `1720 / 4` before and after, no flips.

**Gates for change 8:**

| Gate | Result |
|---|---|
| `zig build check` (`test`) | exit 0: regression `2148/0` |
| `zig build -Dprofile=debug-static check` | exit 0: regression `2200/0` (the new test ran interpreted with the store-condition assertion active and passed) |
| `zig build -Dprofile=jit -Dwasm=true check check-fulljit check-wasm check-wasm-jit check-gcstress` | exit 0: fulljit `968/0`, `check-wasm` `407/407`, `check-wasm-jit` `280/407`, `check-gcstress` PASS, metadata PASS, feature suites `28/28` |
| `check-sanitize` on `test` and `jit -Dwasm=true`, ASan and UBSan | all exit 0: `37/37`, `37/37`, `35/35`, `35/35` |
| Full Test262, joined per scenario against the change-7 run | `92,213 / 928` -> `92,208 / 933` of 93,141. All eleven flips are `Atomics/waitAsync/no-spurious-wakeup-*` timing cases (8 one way, 3 the other); that family fails 14 of 202 in this run, inside the 10-18 band measured earlier; no other Atomics failure, nothing else changed |
| Interleaved `check_perf_smoke.py` A/B (9 iterations, warmup 1) | PASS `8/8` (`round3-smoke-ab-set-from-array.txt`) |

Operational note: the whole cycle (seven build gates, then the full Test262
run) no longer fits in the one-hour limit I had been giving the background
command. The first attempt was stopped after every build gate had passed and
the Test262 run had reached about 70,000 of 93,141 scenarios; the Test262 run
was repeated on its own (table above). Later cycles split the two.

### Batch receipts for round 3 so far (changes 7 and 8; head `ca59fec71`)

Four-suite totals, reference (`out/perf-round3-reference/jit`, dylib
`0b9610b7cd8dbc6a3...`) vs the batch (dylib `792808bb8063bdb9e...`), same
session, `--tier jit --iterations 5`, 64/64 on both (`Octane/zlib.js`
excluded as always). Raw: `round3-reference.json`, `round3-after.json` in
`tools/bench/results/perf-updates/`.

| Suite | Per-test geomean B/A | Sum of medians, reference -> batch |
|---|---:|---|
| SunSpider | first run 0.863; three alternating re-runs 1.005, 0.947, 0.981 | first run 170 -> 151 ms; re-runs 156 -> 156, 160 -> 154, 157 -> 157 |
| Kraken | 0.986 | 1921 -> 1902 ms |
| Octane | 1.029 (regexp.js +5.6%) | 555,511 -> 572,211 |
| JetStream | 1.002 | 3430 -> 3439 |

**The SunSpider first run was not a gain, and I did not record it as one.**
It read -14% with sixteen tests "faster", which is implausible on its face:
none of SunSpider's tests use `JSON.stringify` or typed-array `set`, and the
tests are 3-20 ms long at a 1 ms timer resolution, so nearly every difference
was a single tick. Three alternating re-runs of that suite alone
(`round3-sunspinner-alternating.json`) came out at 1.005, 0.947 and 0.981 with
the "faster" and "slower" test lists changing every round, and the one
suspicious test, `string-base64.js` (7 -> 4 ms in the receipt), at 4-5 ms on
*both* binaries in every re-run: the reference had a slow session. The
standard suites are neutral within their noise; the evidence for the two
changes is in the micro-benchmarks above, as in earlier rounds.

### Round 3, continued: where the array iterator's cost comes from

Worked on after the batch receipts above, starting from the `Array.from` /
`TypedArray.from` candidate. No engine change came out of this part; it
changed what the next candidates should be, and it produced one conformance
fix (C8, in the conformance section above the round 3 log).

| # | Step | Outcome |
|---|---|---|
| 13 | `Array.from` / `TypedArray.from` in isolation (`tools/bench/results/perf-updates/round3-probes/from.js`) | 111 / 108 ns per element. Two thirds of that is the iterator protocol itself: one array-iterator `next()` costs 70 ns, as much as a whole `for…of` step, and every `for…of`, spread and destructuring over an array pays it |
| 14 | First attribution, by reading the code: wrong | `JavascriptArrayIterator::EntryNext` is a dozen lines and the result object is a two-slot `DynamicObject`, so I took allocation and the builtin call to be the cost. They cannot be: a JS function that creates the same object costs 3.9 ns and a builtin call that returns an existing object 11 ns |
| 15 | Profiling, and why the first profiles misled | `sample` cannot unwind past a JIT frame here (every call graph ran into a stale `BailOutRecord` path), so only leaf frames were usable. They showed the `instanceof` slow path (`OP_IsInst`, an uncached `@@hasInstance` lookup, `EntrySymbolHasInstance`), and I did not believe them because the probe contains no `instanceof`. Bisection with one construct per run (`tools/bench/results/perf-updates/round3-probes/spin3.js`, outputs `spin3-{a,c,d,g}-reference-bundle.txt`; `tools/bench/results/perf-updates/round3-probes/spin2.js` isolated each construct for sampling) kept the cost tied to the array iterator's `next`: 67.9 ns, against 30.5 ns for the string iterator's `next`, 38.6 ns for the allocating `Object.create`, 11.2 ns for a builtin that does not allocate |
| 16 | LLDB on `OP_IsInst` (2000 hits ignored; then the registers, the frames and the code before the return address; `tools/bench/results/perf-updates/round3-probes/isinst_receipt.lldb`, `tools/bench/results/perf-updates/round3-probes/isinst_receipt.py`; outputs `isinst-lldb-{reference,final}-bundle.txt`) | three JIT-compiled frames: the script, a loop function, and a `ScriptFunction` called with `this` = the array, whose code performs `x instanceof F` and then a property fetch. `exhausted.next` is not `EntryNext`: it is a function compiled from the JS-builtins bundle |
| 17 | The configuration behind it | "JS-source built-ins are enabled by default", below |
| 18 | Switching the bundle off wholesale, measured on the same binary | rejected: a net loss (table below) |
| 19 | Checked and conformant, no change: `next()` on a detached or out-of-bounds typed array throws `TypeError` | the current specification calls `? ValidateTypedArrayBounds` there (I remembered an older edition that returned a done result); V8 throws; both of this engine's configurations throw (`tools/bench/results/perf-updates/round3-probes/iterdetached.js`, outputs `iterdetached-*`) |
| 20 | Reading the spread guard that asks the same "is this the default `values` function" question | out of specification in the default configuration: C8 |
| 21 | Writing the C8 test | The replacement `next` needed a reset before each spread form. Some helper calls also omitted the array. The two own `Math.max` / `Math.min` cases still spread `undefined` in the original receipts; all six assertions now pass the actual array. |
| 22 | Two lookups I got wrong first | a grep truncated with `head -12` hid the line that defines `ENABLE_JS_BUILTINS`, so for a while I concluded the feature was not compiled in; and a profile taken 5 s into a run sampled the interpreted warm-up loop rather than the code being timed |

#### JS-source built-ins are enabled by default

`lib/Common/CommonDefines.h:123` defines `ENABLE_JS_BUILTINS` (inherited from
upstream, `0b023ba02d`, 2018), which makes `DEFAULT_CONFIG_JsBuiltIn` true. So
in every profile of this build some library functions are JavaScript, compiled
from checked-in bytecode (`lib/Runtime/Library/InJavascript/JsBuiltIn*.bc.*.h`,
injected by `JsBuiltInEngineInterfaceExtensionObject`). `-JsBuiltIn-` switches
to the native implementations at run time. What the bundle provides, checked
against the source and by diffing `Object.getOwnPropertyNames` of the builtins
between the two configurations (`tools/bench/results/perf-updates/round3-probes/inventory.js`, outputs
`inventory-{reference,final}-{bundle,native}.txt`):

- three functions that **exist only with the bundle**: `Array.prototype.flat`,
  `Array.prototype.flatMap` and `Object.fromEntries`;
- `Array.prototype`: `indexOf`, `includes`, `entries`, `keys`, `values`,
  `@@iterator`, `filter`, `forEach`, `some`, `reduce`, `every`, each of which
  also has a native implementation that is installed only when the flag is off;
- the array iterator, for Arrays **and typed arrays**
  (`TypedArrayBase::GetKeysEntriesValuesHelper` calls the bundle's
  `CreateArrayIterator` when the flag is on);
- some `Math` functions: `max` and `min` are bundle code (verified through the
  spread guard of C8), `abs`, `round` and `trunc` are not.

How to tell which is which: not from the script surface. I first took "owns a
`prototype` property" as the mark of a bundle function because the iterator's
`next` has one (`function value() { [native code] }`), but the bundle's
*methods* such as `forEach` and `Math.max` do not, and `Function.prototype.toString`
prints `[native code]` for both kinds. What is reliable: the flag (`-JsBuiltIn-`),
the source (`IsJsBuiltInEnabled()` branches), and the debugger (a bundle
function's vtable is `Js::ScriptFunction`). The in-tree suite already runs a few
Array tests with `-JsBuiltIn-` (`array_indexOf.js`, `bug_gh5667.js`), so the
native implementations are not dead code, but the gates of this project have
otherwise only exercised the bundle.

The engine's guarded fast paths are alive in both configurations, because the
bundle's injection registers its own iterator prototype and `next` as the
"builtin" ones (`JsBuiltInEngineInterfaceExtensionObject::InitializePrototypes`).
I expected a null pointer there and was wrong.

**Per element, JIT'd, one binary and only the flag differs** (the round-3
reference `879b1fcb6`; receipts `tools/bench/results/perf-updates/round3-probes/iter2-reference-{bundle,native}.txt` and
`tools/bench/results/perf-updates/round3-probes/from-reference-{bundle,native}.txt`; the first readings, taken on the
change-8 head, were within 3 ns of these):

| Operation | Bundle (default) | `-JsBuiltIn-` (native) |
|---|---:|---:|
| array iterator `next()`, live (`iter2.js`) | 70.5 ns | 39.0 ns |
| array iterator `next()`, exhausted | 65.2 ns | 28.4 ns |
| `for…of` with `push` (`from.js`) | 72.0 ns | 40.0 ns |
| `Array.from(array)` | 114.0 ns | 74.5 ns |
| `Int32Array.from(array)` | 108.5 ns | 69.5 ns |

**Switching the whole bundle off is not a performance win.** Interleaved A/B,
same binary, only the flag differs (`tools/bench/results/perf-updates/round3-ab-jsbuiltin-off.txt`, 5 reps,
0 checksum mismatches; geomean of 188 operations **+2.4%, i.e. slower**). The
23 operations whose difference exceeds 4% and both error bars:

| Operation | Bundle | Native | |
|---|---:|---:|---:|
| `arr.some.objs` | 45.6 | 742.4 | native ×16.3 slower |
| `arr.reduce.ints` | 9.1 | 55.2 | ×6.1 |
| `arr.indexOf.str.absent` | 37.1 | 137.1 | ×3.7 |
| `arr.forEach.ints` | 15.4 | 33.4 | ×2.2 |
| `arr.filter.ints` | 34.5 | 67.5 | ×2.0 |
| `arr.filter.objs` | 24.4 | 40.8 | ×1.7 |
| `arr.indexOf.str.present` | 171.8 | 251.7 | ×1.5 |
| `arr.holey.indexOf` | 193.1 | 97.9 | native -49% |
| `ta.from.jsarray.only.100k` | 258.2 | 138.4 | -46% |
| `arr.from.jsarray.only.100k` | 693.5 | 446.6 | -36% |
| `ta.from.array.100k` | 226.2 | 145.8 | -36% |
| `arr.holey.forEach` | 52.5 | 34.4 | -35% |
| `arr.from.array` | 339.8 | 227.8 | -33% |

(`map.delete.readd`, `ta.rab.create`, `new.Function.small`, `ta.new.zero.1m`,
`eval.global.small` and the regular-expression operations also moved by 4-15%;
they are the known high-variance or timer-resolution operations and are not
attributed to the flag.) The bundle's JavaScript implementations of the
callback methods let the JIT inline them with their callbacks; the native ones
go through a generic call per element. So the bundle stays, and the
opportunity is narrower than "turn it off": only its **iterator** is slower
than the native code the tree already has.

**What this changes about the candidates.**

- The `Array.from` / `TypedArray.from` fast path designed earlier in this log
  is still valid, and cheaper to do than I thought: with the iterator at 70 ns
  a step, bypassing it is most of the win. Its guards compare against the
  functions the library registered, which in the default configuration are the
  bundle's.
- The larger lever is the iterator itself: 70 -> 38 ns per step for every
  `for…of`, spread, destructuring, `Array.from` and typed-array iteration in
  programs that never call `Array.from`, if the native array iterator is a
  conformant drop-in for the bundle's. That needs (a) the native
  `arrayIteratorPrototype`, `keys` / `values` / `entries` / `@@iterator` and
  the typed-array iterator entry point installed after the bundle's injection,
  and (b) evidence that the native iterator is as conformant. Not implemented
  in this session; (b) was measured, see "The native library as a whole".

**The native library as a whole is not a drop-in** (full Test262 with
`-JsBuiltIn-` on the reference binary `ca59fec71`, `out/perf/ch-native` wrapper
for the flag; `out/test262-round3-nativebuiltins-full`, joined against the
default-library run of the same binary; the two file lists are committed as
`tools/bench/results/perf-updates/round3-native-vs-bundle.json`):
`92,208 / 933` -> `92,067 / 1,074` of 93,141: **147 scenarios stop passing, 6
start** (76 and 3 test files). By cause:

| Cause | Files | Examples |
|---|---:|---|
| `flat`, `flatMap`, `fromEntries` do not exist natively | 65 | the `Array/prototype/flat*` and `Object/fromEntries` tests, and `Iterator/zipKeyed/padding-iteration.js`, which needs `fromEntries` |
| native `every`, `some`, `reduce` iterate past a typed array shrunk mid-iteration | 6 | `every/resizable-buffer-shrink-mid-iteration.js`: `[0, 2, undefined, undefined]` for `[0, 2]` |
| `Atomics/waitAsync` timing (3), the `ThrowTypeError` record (1), one syntax test (1) | 5 | the first is the flaky family (2 of its files passed natively and 3 failed); the syntax test, `let-newline-await-in-async-function.js`, is a parser test I could not attribute to the flag and did not investigate |

Fixed by the native library: `ArrayIteratorPrototype/next/non-own-slots.js` —
the open triage item above ("an object without own iterator slots is accepted
as an array iterator") is caused by the bundle's JavaScript iterator; the
native `EntryNext` checks the type and passes it.

So the flag stays on for three independent reasons: features that exist only
there, conformance of the callback methods on resizable buffers, and speed.
For the narrower candidate the evidence is favourable but indirect: with the
whole native library in use, **no test in any iterator-related directory
fails** (`for-of`, `ArrayIteratorPrototype`, `Array/prototype/keys|values|
entries`, typed-array iteration), and one is fixed. A change that installs
only the native iterator would still need its own full join, because it is a
combination Test262 has not run: the bundle's methods with the native iterator.

**Candidate, in priority order after this investigation.**

1. `Array.from` / `TypedArray.from` without the iterator protocol when the
   iterator method is the registered `values` function and `next` is
   unmodified (guards that work in both configurations, as C8 shows). Local,
   differential-testable against the old path. Expected: 111 -> a few ns per
   element for dense sources.
2. Native array iterator under the bundle: larger (70 -> 38 ns per step for
   every iteration), touches library initialisation in one configuration and
   the typed-array iterator entry point; needs the join described above.
3. `OP_IsInst`: every `instanceof` in JIT'd or interpreted code does an
   uncached `@@hasInstance` lookup and then calls that builtin, which performs
   the ordinary check (seen in every profile in this session). A fast path for
   the default `@@hasInstance` is a small change in `JavascriptOperators.cpp`,
   measurable, and independent of the bundle. Read, not measured or changed.
   What the reading established:

   - `EntrySymbolHasInstance` calls `constructor->HasInstance(instance,
     scriptContext, NULL)`: the engine's `instanceof` inline cache
     (`IsInstInlineCache`, one per site: instance type, function, result) is
     passed as null, so through the ordinary path it is never populated. It is
     populated only when `@@hasInstance` is `undefined`, and the JIT's fast
     path (`GenerateFastIsInst`) reads that cache, so a JIT'd `instanceof`
     site always calls the helper. The fix would be to perform the ordinary
     check in `OP_IsInst` itself when the method is the library's own
     `@@hasInstance` function (`ScriptContext::GetBuiltInLibraryFunction`),
     passing the cache.
   - A cache keyed on the instance's type could go stale when a link
     *between* the instance and the function's prototype is re-pointed, since
     that changes the link's type and not the instance's. Probed
     (`tools/bench/results/perf-updates/round3-probes/isinstcache.js`, outputs `isinstcache-*`): the branch that uses the cache gives the
     right answer there, interpreted and JIT-warmed, as does V8. The
     registered invalidation covers only the function's own `prototype` and
     `@@hasInstance`; I have not found what makes the middle-link case correct,
     and that must be understood before this cache is put on the ordinary
     path.

### Four-suite receipts for the head after the verification pass (`bbc0c3c19`)

Reference (`out/perf-round3-reference/jit/`, the build of `879b1fcb6`) against
the head, same session, `--tier jit --iterations 5`, 64/64 on both. Raw:
`tools/bench/results/perf-updates/round3-final-reference.json`, `tools/bench/results/perf-updates/round3-final-head.json`,
`tools/bench/results/perf-updates/round3-sunspinner-alternating-final.json`.

| Suite | Per-test geomean B/A | Sum of medians, reference -> head |
|---|---:|---|
| SunSpider | first run 0.991; three alternating re-runs 0.992, 0.960, 0.967 | first run 158 -> 155 ms; re-runs 163 -> 160, 164 -> 159, 160 -> 160 |
| Kraken | 0.979 | 1924 -> 1899 ms |
| Octane | 1.008 (`code-load.js` +5.2%) | 570,721 -> 576,022 |
| JetStream | 1.001 | 3442 -> 3445 |

The SunSpider first run read three tests 20-50% slower (`access-nsieve`,
`controlflow-recursive`, `crypto-sha1`). That is one tick each at the suite's
1 ms resolution: in three alternating re-runs those tests sit at the same
medians on both binaries (2-3, 5-6 and 3-4 ms) and the lists of faster and
slower tests change every round. The suites are neutral, as in the earlier
rounds. (The reference's own Octane sum is 570,721 in this session against
555,511 in the earlier receipt: the binaries vary between sessions by about as
much as they differ from each other, which is why every comparison here is
made within one session.)

### Historical checkpoint after round 3 and C13

- **Heads.** C8: `9c7751d9b`. The regression tests for C3, C4 and C7:
  `bbc0c3c19`, which changes tests and notes only; its engine is `9c7751d9b`'s.
  C9: `0a7e96742`. C10: `096b4efc8`. C11: `7dab05dad`. C12: `e7a93f3a8`.
  C13: `fc9b88b46`.
- **C13 reference build** (not the [integrated build](#integrated-results)), a frozen copy in
  `out/perf-c13-build/jit/` (dylib `927d7db38141bdb2...`), the build the C13
  gates and Test262 ran on. The C12 build it was measured against is
  `out/perf-c12-build/jit/` (dylib `f1df07d9b50a3202...`), the C11 build
  `out/perf-c11-build/jit/` (`3848aa3b8764aba2...`); the C10 build is
  `out/perf-c10-build/jit/` (`ddd155f6adb18991...`); the C9 build is
  `out/perf-c9-build/jit/` (`90fbd4d19f4f3861...`); the round-4 reference
  `out/perf-round4-reference/jit/` (`bc0e28680b28e617...`) stays the "before"
  of C9. Placement moved the two `arr.map` operations between the
  C10 and the C11 build and `re.exec.literal.global` between C11 and C12
  (C11's and C12's sections). The C13 build has every function at the
  address it has in the C12 build. When one of those three reads differently
  in the next comparison, measure it alone before writing it down:
  `c11/solo-moved-c11.js` and `c12/solo-regexp.js` are the files.
- **Test262 at C13.** `out/test262-c13-full`:
  `92,226 / 915 / 902 skipped` of 93,141, on the frozen C13 build (its
  `summary.json` records the library's hash). Compare `results.json` by
  `relative` and `scenario`, using `result.pass`.
  `Atomics/waitAsync/no-spurious-wakeup-*` fails 8-18 of 202 from run to run;
  a flip outside that family means something. `ThrowTypeError/unique-per-realm-
  non-simple.js` appears as `CHANGED` in every join: it fails both ways and
  only a temporary file name in its record differs.
- **Pins.** `test` `2160/0`; `debug` `2212/0`; `check-fulljit` `666/0` (default
  selection), variants `685/665/684`; `--all-jit-suites` observed `977/0`;
  `check-wasm` `407/407`; `check-wasm-jit` `280/407`; Linux
  `RECORDED_BASELINE` `2996/2456`, unverified until CI. Unchanged by C12 and
  C13, which add assertions to a file already registered.
- **Still open, out of specification**, each diagnosed where it is recorded:
  the items under "Classified in this pass, not fixed (open)" (four of the
  items listed there are fixed since: C9, C10, C11 and C12; C13 was found
  with C12); the
  unimplemented-feature families of the triage table; and the
  test-host detach-helper limitation. Three cards for the owner, none a test
  failure today. (1) `JsCreateSymbol(NULL)` still makes a symbol whose
  description is the empty string where `Symbol()` now has none; aligning it
  is two lines in `JsCreateSymbol` if that is wanted. (2) Found with C11: a
  Number, String or Date wrapper whose prototype chain supplies `toString`,
  `valueOf` or `@@toPrimitive` without a definition of such a property is
  converted by the stock rule instead (15 of 33 lines of
  `tools/bench/results/perf-updates/c11/wrappers-through-a-proxy.js`, 7 of
  45 of `c11/toprimitive-through-a-proxy.js` and, without any Proxy, 20 of
  83 of `c11/wrapper-prototypes.js` differ from V8); the probes are the
  tests for it. (3) Found with C11: a placement-sensitive hot path.
  `arr.map.ints` reads 40.4 ms or 42.3 ms depending on where the code after
  `JavascriptConversion.cpp` is linked (`c11/layout-a.txt`,
  `c11/layout-b.txt`); which loop it is has not been looked for.
- **Candidates, in the order I would take them.** (1) `Array.from` /
  `TypedArray.from` without the iterator protocol. (2) The native array
  iterator under the bundle; it needs its own full join, because the bundle's
  methods with the native iterator is a combination Test262 has not run.
  (3) `OP_IsInst` and its inline cache, once it is understood why a re-pointed
  middle link does not make the cache stale. Then the second pass of
  `JSON.stringify` (`CalculateStringElementLength`).
- **What this round added to the method**, each item paid for once:
  - Check a figure's unit against the harness before writing it down: the
    micro-benchmarks report the total over all iterations of an operation.
  - A number in the log must be re-derivable from a file in the repository;
    probes belong under `tools/bench/results/perf-updates/` with their outputs.
  - Read gate logs by their verdict lines: every checker prints deliberate
    `FAIL` lines while exercising its negative controls.
  - A whole gate cycle no longer fits a one-hour command; build gates and the
    full Test262 run are two commands. Clean up and launch in one command,
    never in two parallel ones.
  - The in-tree runner fails a test without a baseline unless it prints a line
    `pass` (or `passed`) and nothing else, and `ch` exits 0 on an uncaught
    exception, so a test's failure is detected through what it prints.
  - Binary layout is a lottery on this engine: a one-line change in an
    unrelated file moved `JSON.parse` of numbers by 5% (C8). When an operation
    in unchanged code moves by about that much in a per-change A/B, build the
    tree with only that line reverted before attributing it.
  - The JS-builtins bundle is on by default and its functions look native from
    script; before reasoning about a "builtin", establish which kind it is
    (the flag, the source, or the debugger).
  - When V8, the build before a fix and the build after it all disagree with a
    new expectation identically, the expectation is wrong; open the
    specification (`spec.html` in the ECMA-262 repository; the rendered pages
    build their text by script).
  - Watch the size of `.zig-cache`. A full recompile (any change to a header
    as widely included as `PropertyRecord.h`) writes about 20 GB per profile
    into it; after two days of this work it held 777 GB and the disk was
    full, and a link failed in `libtool` with "error writing file". Removing
    the entries older than the final sources freed 727 GB but left manifests
    in `.zig-cache/h` without their outputs, which makes `zig build` fail with
    "failed to spawn configure script ... FileNotFound"; the whole directory
    had to go (it is regenerable; the next build of a profile is a full one:
    `jit -Dwasm=true` took 271 s and 6 GB). Check `df` before a gate cycle on
    this machine. When C10 was gated, `out/jit/bin` was a full link of the
    C10 sources and differed from the frozen copy in the `LC_UUID`, the code
    signature and one 4-byte constant in `__const`, the compile-time hash
    `JsrtHelper.cpp` embeds; the frozen copy is the one that was gated and
    measured.
  - Build the narrower fix as a mutant. For C11 two narrower fixes passed the
    first test: one because the test file set the flag the narrower fix
    consulted (an object literal with a `toString` method sets it when the
    file is compiled), which then pointed at a second shortcut the diagnosis
    had missed. And give every run of a mutant engine a timeout: one mutant
    made a conversion loop forever, and the script that ran it waited an hour
    for it.
  - Never overwrite a signed executable in place on macOS (`cp` onto
    `out/jit/bin/ch`): the kernel kills it on every later run, with exit 137
    and no output, and a build that finds the file unchanged does not replace
    it. Remove the file and let the build install it again.
  - When one operation moves between two builds and the change cannot touch
    it, settle whether it is placement before writing it down either way:
    append a never-called function to the changed file, as long as what the
    change removed (`nm -n` on the two libraries gives that), build, and
    measure. For C11, 204 bytes brought the C10 reading of `arr.map.ints`
    back exactly and 212 did not.
  - A script that changes a source for an experiment must make the restoring
    build in its `finally` block, not after it. One of mine crashed between
    the two, and for a few minutes the tree's build was the experiment's; the
    comparison of code sections with the frozen build showed it.
  - When a commit teaches a shared helper a new rule and patches one caller's
    private copy of the lookup, list the other private copies before calling
    it done: `7e50c538e` patched `ArrayBuffer`'s early read of
    `newTarget.prototype` and missed `SharedArrayBuffer`'s, and the in-tree
    test of the realm fallback listed the builtins it checked without
    `SharedArrayBuffer`. C12 is the missing half.
  - Look for engines left running before a gate cycle or a receipt
    (`pgrep -fl bin/ch`), and give every ad-hoc probe run a timeout, not only
    the scripted ones. A probe run on a mutant lost its shell and kept one of
    the machine's ten cores for three and a half hours, through two gate
    cycles, a Test262 run and the C11 receipts. The interleaved A/B read the
    same without it; the load averages in those receipts count it.
  - Quote the geometric mean over the operations that take a tenth of a
    millisecond or more, and say so. Nine shorter operations and
    `ta.rab.create` moved the mean over all 190 by +0.9 and -1.7 points
    between two runs of the same pair (C12's receipts), over a mean of 1.0007
    on the other 180.
  - The sha256 of a dylib names a link, not a source tree. Linking the same
    object files again changes the `LC_UUID` and the code signature, so a
    rebuild of unchanged sources is a different file with the same 17 code and
    data sections (`tools/bench/results/perf-updates/c9/relink-check.txt`,
    `c9/codehash.py`). Copy a build to a frozen directory before any experiment
    touches the tree. The C9 build that ran the gates and Test262 was not
    copied and was replaced by a relink (see "Which binary" under C9).
