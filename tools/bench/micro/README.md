# Micro-benchmarks (performance investigation)

Deterministic micro-benchmarks that isolate native runtime paths. Each file
prints one `OP <name> <best-of-5 ms> <checksum>` line per operation and exactly
one `### TIME:` marker, so the files run under `tools/bench/run.py`-style
harnesses and under the interleaved A/B runner:

    mise exec -- python3 tools/bench/ab.py --a "$A" --b "$B" --reps 5 tools/bench/micro/*.js

Run from the repository root. Set `A` and `B` to the reference and candidate
`ch` paths, each with its matching engine library. Use the same scripts and
flags for both. Times are totals for the operation's iteration count, not
per-call latencies. The runner compares medians: `B/A < 1` means faster.
`--only arr.spread.copy` filters the report, not the work executed by the
script. Exit 1 indicates a run failure or a checksum difference. When
comparing with the legacy number formatter, verify changed decimal strings
against `test/Number/number-tostring-verify.js` before accepting a mismatch.

Inputs never use `Math.random`; checksums make a run double as a differential
test between two binaries. Keep checksums O(n/997) samples for large results:
a checksum that walks a large string in the interpreter costs more than the
code under test.

| File | Area |
|---|---|
| `10_u8a_codecs.js` | `Uint8Array` Base64 / Hex encode and decode (`lib/ZigCodec`) |
| `20_number.js` | `String(x)`, `toFixed`, `toExponential`, `toPrecision`, number parsing |
| `30_json.js` | `JSON.parse`, `JSON.stringify` |
| `40_string.js` | `String.prototype` search, split, case, concat |
| `50_array.js` | `Array.prototype` builtins, `[...a]` and `for...of` |
| `60_misc.js` | typed arrays, `Map`/`Set`, `RegExp`, objects, exceptions, calls |

Historical results through C13 used `concat` for `arr.spread.copy`, an
indexed loop for `arr.forof.ints`, and two successful searches for
`ta.indexOf.u8.absent`. Those timings are not comparable to the current
tests. The byte-search input now excludes both needles (254 and 253);
the checksum is `-2`. Two older labels in `60_misc.js` still describe
proxies for other operations: `map.iter.forof` uses `Map.forEach` and
`argspread.call.100k` uses `apply`.

[Performance results and reproduction steps](../../../doc/performance-updates.md#integrated-results)
