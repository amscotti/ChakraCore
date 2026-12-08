# Micro-benchmarks (performance investigation)

Deterministic micro-benchmarks that isolate native runtime paths. Each file
prints one `OP <name> <best-of-5 ms> <checksum>` line per operation and exactly
one `### TIME:` marker, so the files run under `tools/bench/run.py`-style
harnesses and under the interleaved A/B runner:

    python3 tools/bench/ab.py --a <reference ch> --b <candidate ch> --reps 5 tools/bench/micro/*.js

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
| `50_array.js` | `Array.prototype` builtins |
| `60_misc.js` | typed arrays, `Map`/`Set`, `RegExp`, objects, exceptions, calls |

Receipts and the investigation record: [doc/performance-updates.md](../../doc/performance-updates.md).
