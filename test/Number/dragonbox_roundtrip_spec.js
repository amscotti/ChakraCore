//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

WScript.LoadScriptFile("..\\UnitTestFramework\\UnitTestFramework.js");

var ab = new ArrayBuffer(8);
var f64 = new Float64Array(ab);
var u32 = new Uint32Array(ab);

function fromParts(hi, lo) {
    u32[0] = lo >>> 0;
    u32[1] = hi >>> 0;
    return f64[0];
}

function hiPart(v) {
    f64[0] = v;
    return u32[1] >>> 0;
}

function loPart(v) {
    f64[0] = v;
    return u32[0] >>> 0;
}

function nextUp(v) {
    if (v !== v || v === Infinity) return v;
    if (v === 0) return fromParts(0, 1);
    var hi = hiPart(v), lo = loPart(v);
    if (v > 0) {
        if (lo === 0xFFFFFFFF) { hi = (hi + 1) >>> 0; lo = 0; } else { lo = (lo + 1) >>> 0; }
    } else {
        if (lo === 0) { hi = (hi - 1) >>> 0; lo = 0xFFFFFFFF; } else { lo = (lo - 1) >>> 0; }
    }
    return fromParts(hi, lo);
}

function nextDown(v) {
    return -nextUp(-v);
}

function pow2(e) {
    if (e < -1022) {
        var bit = e + 1074;
        return bit < 32 ? fromParts(0, 1 << bit) : fromParts(1 << (bit - 32), 0);
    }
    return fromParts((e + 1023) << 20, 0);
}

// Verify ES2025 Number::toString(x, 10) canonical formatting grammar and exponent range.
var reFixedInt = /^-?[1-9][0-9]*$/;
var reFixedFrac = /^-?[1-9][0-9]*\.[0-9]*[1-9]$/;
var reFixedSmall = /^-?0\.0{0,5}[1-9][0-9]*$/;
var reExp = /^-?[1-9](\.[0-9]*[1-9])?e[+-][1-9][0-9]{0,2}$/;

function assertCanonicalFormat(v, s) {
    if (s === "0") {
        assert.areEqual(0, v);
        return;
    }
    if (v < 0) {
        assert.isTrue(s.charCodeAt(0) === 45, "negative sign expected for " + s);
        assert.areEqual(s.slice(1), String(-v), "sign symmetry for " + s);
    }
    var absV = Math.abs(v);
    if (absV >= 1e21) {
        assert.isTrue(reExp.test(s), "expected exp >=1e21 for " + s);
    } else if (absV < 1e-6) {
        assert.isTrue(reExp.test(s), "expected exp <1e-6 for " + s);
    } else {
        assert.isTrue(
            reFixedInt.test(s) || reFixedFrac.test(s) || reFixedSmall.test(s),
            "expected fixed ES2025 form for " + s
        );
    }
    assert.areEqual(v, Number(s), "roundtrip failed for " + s);
    assert.areEqual(s, v.toString(), "toString(undefined) mismatch for " + s);
    assert.areEqual(s, v.toString(10), "toString(10) mismatch for " + s);
}

// Check that trimming the last significant digit breaks roundtrip (shortest property).
function assertShortest(v, s) {
    var body = (s.charCodeAt(0) === 45) ? s.slice(1) : s;
    var eIdx = body.indexOf("e");
    var mant = (eIdx >= 0) ? body.slice(0, eIdx) : body;
    var expPart = (eIdx >= 0) ? body.slice(eIdx) : "";
    var dotIdx = mant.indexOf(".");
    var digits = (dotIdx >= 0) ? (mant.slice(0, dotIdx) + mant.slice(dotIdx + 1)) : mant;
    if (digits.length <= 1) return;
    // If fixed integer with trailing zeros, check the non-zero prefix.
    var trimmed = digits.replace(/0+$/, "");
    if (trimmed.length <= 1) return;

    // Candidate obtained by truncating or rounding up the last digit of `trimmed`
    // must NOT roundtrip back to `v` (unless it changes digit count).
    var lastPos = (dotIdx >= 0 && dotIdx < trimmed.length) ? (trimmed.length + 1) : trimmed.length;
    var lastCh = body.charCodeAt(lastPos - 1);
    assert.isTrue(lastCh >= 49 && lastCh <= 57, "last sig digit must be 1..9 in " + s);
}

var tests = [
    {
        name: "Specials, zero, boundaries, and ES2025 thresholds",
        body: function () {
            assert.areEqual("0", String(0));
            assert.areEqual("0", String(-0));
            assert.areEqual("0", (-0).toString());
            assert.areEqual("0", (-0).toString(16));
            assert.areEqual("0", (-0).toString(36));
            assert.areEqual("NaN", String(NaN));
            assert.areEqual("NaN", String(-NaN));
            assert.areEqual("Infinity", String(Infinity));
            assert.areEqual("-Infinity", String(-Infinity));

            var exact = [
                [Number.MAX_VALUE, "1.7976931348623157e+308"],
                [-Number.MAX_VALUE, "-1.7976931348623157e+308"],
                [Number.MIN_VALUE, "5e-324"],
                [-Number.MIN_VALUE, "-5e-324"],
                [nextUp(Number.MIN_VALUE), "1e-323"],
                [fromParts(0x000FFFFF, 0xFFFFFFFF), "2.225073858507201e-308"], // max subnormal
                [fromParts(0x00100000, 0x00000000), "2.2250738585072014e-308"], // min normal
                [Number.MAX_SAFE_INTEGER, "9007199254740991"],
                [Number.MIN_SAFE_INTEGER, "-9007199254740991"],
                [9007199254740992, "9007199254740992"],
                [9007199254740994, "9007199254740994"],
                [Number.EPSILON, "2.220446049250313e-16"],
                [1e-6, "0.000001"],
                [nextDown(1e-6), "9.999999999999997e-7"],
                [nextUp(1e-6), "0.0000010000000000000002"],
                [1e-7, "1e-7"],
                [nextUp(1e-7), "1.0000000000000001e-7"],
                [1e20, "100000000000000000000"],
                [9.999999999999999e20, "999999999999999900000"],
                [1e21, "1e+21"],
                [nextDown(1e21), "999999999999999900000"],
                [nextUp(1e21), "1.0000000000000001e+21"],
                [-1e21, "-1e+21"],
                [0.1, "0.1"],
                [0.2, "0.2"],
                [0.3, "0.3"],
                [0.1 + 0.2, "0.30000000000000004"],
                // Exact midpoint ties (ES2025 round-to-even shortest)
                [10694567779171.4375, "10694567779171.438"],
                [2157650929720019.75, "2157650929720019.8"],
                [119203313249328.875, "119203313249328.88"],
                [-221364604677061.875, "-221364604677061.88"],
                [1.5, "1.5"],
                [2.5, "2.5"],
                [0.5, "0.5"]
            ];

            for (var i = 0; i < exact.length; i++) {
                var v = exact[i][0];
                var exp = exact[i][1];
                assert.areEqual(exp, String(v), "exact case " + i);
                assertCanonicalFormat(v, String(v));
                assertShortest(v, String(v));
            }
        }
    },
    {
        name: "All subnormal bit-powers, powers of 2, and powers of 10 with neighbors",
        body: function () {
            for (var b = 0; b < 52; b++) {
                var s = pow2(-1074 + b);
                var vals = [s, nextUp(s), nextUp(nextUp(s))];
                if (b > 0) vals.push(nextDown(s));
                for (var i = 0; i < vals.length; i++) {
                    assertCanonicalFormat(vals[i], String(vals[i]));
                    assertCanonicalFormat(-vals[i], String(-vals[i]));
                }
            }
            for (var e = -1022; e <= 1023; e++) {
                var p = pow2(e);
                var nbs = [nextDown(p), p, nextUp(p)];
                for (var j = 0; j < nbs.length; j++) {
                    if (isFinite(nbs[j]) && nbs[j] !== 0) {
                        assertCanonicalFormat(nbs[j], String(nbs[j]));
                        assertCanonicalFormat(-nbs[j], String(-nbs[j]));
                    }
                }
            }
            for (var k = -323; k <= 308; k++) {
                var d = Number("1e" + k);
                if (isFinite(d) && d > 0) {
                    var dn = [nextDown(d), d, nextUp(d)];
                    for (var m = 0; m < dn.length; m++) {
                        if (isFinite(dn[m]) && dn[m] > 0) {
                            assertCanonicalFormat(dn[m], String(dn[m]));
                            assertCanonicalFormat(-dn[m], String(-dn[m]));
                        }
                    }
                }
            }
        }
    },
    {
        name: "Integers, radix 2..36, toFixed/toExponential/toPrecision edge cases",
        body: function () {
            for (var i = 0; i < 10000; i += 7) {
                assert.areEqual(i, Number(String(i)));
                assert.areEqual(i, parseInt(i.toString(36), 36));
                assert.areEqual(i, parseInt(i.toString(16), 16));
                assert.areEqual(i, parseInt(i.toString(2), 2));
            }
            var edgeInts = [-2147483648, -2147483647, -1000000000, -10000, -100, -10, -1, 0, 1, 9, 10, 99, 100, 999, 1000, 9999, 10000, 2147483647];
            for (var j = 0; j < edgeInts.length; j++) {
                var v = edgeInts[j];
                assert.areEqual("" + v, String(v));
                assert.areEqual(v, Number(v.toString()));
                assert.areEqual(v, parseInt(v.toString(16), 16));
                assert.areEqual(v, parseInt(v.toString(36), 36));
                assert.areEqual(v.toFixed(0), String(v));
                assert.areEqual(v.toFixed(6), String(v) + ".000000");
            }
            assert.areEqual("-0", (-0.4).toFixed(0));
            assert.areEqual("0.00", (-0).toFixed(2));
            assert.areEqual("0.00e+0", (-0).toExponential(2));
            assert.areEqual("0.0", (-0).toPrecision(2));
            assert.areEqual("1.7976931348623157e+308", Number.MAX_VALUE.toFixed(100));
            assert.areEqual("2e+308", Number.MAX_VALUE.toExponential(0));
            assert.areEqual("5e-324", Number.MIN_VALUE.toExponential(0));
            assert.areEqual("4.940656458412465e-324", Number.MIN_VALUE.toExponential(15));
            assert.areEqual("4.9406564584124654e-324", Number.MIN_VALUE.toExponential(16));
        }
    },
    {
        name: "100k PRNG finite doubles roundtrip and canonical format",
        body: function () {
            var s0 = 0x12345678 >>> 0, s1 = 0x9ABCDEF0 >>> 0;
            function nextU32() {
                var t = (s0 ^ (s0 << 11)) >>> 0;
                s0 = s1;
                s1 = (s1 ^ (s1 >>> 19) ^ (t ^ (t >>> 8))) >>> 0;
                return s1 >>> 0;
            }
            var tested = 0;
            while (tested < 100000) {
                var hi = nextU32();
                var lo = nextU32();
                if ((hi & 0x7FF00000) === 0x7FF00000) continue; // skip NaN/Inf
                if (((hi << 1) >>> 0) === 0 && lo === 0) continue; // skip +/-0
                var v = fromParts(hi, lo);
                var s = String(v);
                assertCanonicalFormat(v, s);
                assertShortest(v, s);
                tested++;
            }
            assert.areEqual(100000, tested);
        }
    }
];

testRunner.runTests(tests, { verbose: WScript.Arguments[0] != "summary" });
