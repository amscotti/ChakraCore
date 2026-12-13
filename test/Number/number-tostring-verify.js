//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

WScript.LoadScriptFile("..\\UnitTestFramework\\UnitTestFramework.js");

// Differential verification of the double-to-string formatters:
//   String(x) / Number.prototype.toString   (shortest round trip)
//   Number.prototype.toFixed / toExponential / toPrecision (requested digits)
//
// The engine formats with std::to_chars (Ryu) and keeps the legacy digit
// generator as the reference. Run with -VerifyNumberToString (as
// test/Number/rlexe.xml does) the engine checks every result in this file in
// process: the requested-digit formats must be byte-identical to the legacy
// exact formatter, and the shortest strings must round trip, be shortest and,
// where the legacy generator disagrees, be the candidate closest to the exact
// value (the ES2021 Number::toString rule; the legacy generator picks the
// farther candidate in about 14% of cases, which is why this file must not be
// run with -LegacyNumberToString). Without the flag the test is still meaningful:
// the curated cases pin the ECMAScript rules and the corpus hash pins the
// complete output, byte-identical to Node/V8.
//
// Corpus (deterministic, no Math.random): random 64-bit patterns, typical
// magnitudes, dyadic rationals (the only source of exact ties), decimal
// fractions, powers of ten and two with their immediate neighbours, subnormals
// and small fixed-point values. Pass "stress" as the second script argument
// (-args summary stress -endargs) for a 50x larger corpus.

var kcorpusDefault = 150000;
var kcorpusStress = 7500000;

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
    var hi = hiPart(v), lo = loPart(v);
    if (lo === 0xFFFFFFFF) { hi = (hi + 1) >>> 0; lo = 0; } else { lo = (lo + 1) >>> 0; }
    return fromParts(hi, lo);
}
function nextDown(v) {
    var hi = hiPart(v), lo = loPart(v);
    if (lo === 0) { hi = (hi - 1) >>> 0; lo = 0xFFFFFFFF; } else { lo = (lo - 1) >>> 0; }
    return fromParts(hi, lo);
}

// xorshift64* style generator over two 32-bit words.
var s0 = 0x9E3779B9 >>> 0, s1 = 0x7F4A7C15 >>> 0;
function rnd32() {
    var t = (s0 ^ (s0 << 11)) >>> 0;
    s0 = s1;
    s1 = (s1 ^ (s1 >>> 19) ^ (t ^ (t >>> 8))) >>> 0;
    return s1 >>> 0;
}

function pow10(e) {
    // The corpus hash must not depend on platform libm rounding.
    return Number("1e" + e);
}
function pow2(e) {
    if (e < -1022) {
        // Subnormals encode 2^(e+1074) in the significand, with exponent zero.
        var bit = e + 1074;
        return bit < 32 ? fromParts(0, 1 << bit) : fromParts(1 << (bit - 32), 0);
    }
    return fromParts((e + 1023) << 20, 0);
}
function zeros(n) {
    var s = "";
    while (n-- > 0) {
        s += "0";
    }
    return s;
}

// The i-th corpus value, always finite and non-zero.
function corpusValue(i) {
    switch (i % 8) {
        case 0: { // random 64-bit pattern
            var v;
            do { v = fromParts(rnd32(), rnd32()); } while (v !== v || v === Infinity || v === -Infinity || v === 0);
            return v;
        }
        case 1: { // typical magnitudes 1e-18 .. 1e6
            var e = (rnd32() % 81) - 60;
            return fromParts(((1023 + e) << 20) | (rnd32() & 0x000FFFFF), rnd32());
        }
        case 2: { // dyadic rationals k / 2^j with k odd: exact halves, quarters, ...
            var j = 1 + (rnd32() % 40);
            var k = ((rnd32() % 0xFFFFF) | 1);
            return k * pow2(-j);
        }
        case 3: { // decimal fractions k / 10^e
            var e3 = rnd32() % 21;
            return (rnd32() % 1000000000) * pow10(-e3);
        }
        case 4: { // 10^k and its immediate neighbours
            var k4 = (rnd32() % 616) - 307;
            var v4 = pow10(k4);
            var n4 = rnd32() % 4;
            for (var q = 0; q < n4; q++) { v4 = nextUp(v4); }
            if (rnd32() & 1) { v4 = 1 / v4; }  // 10^-k, exactly the reciprocal power when exact
            return (v4 !== v4 || v4 === 0 || v4 === Infinity) ? 1 : v4;
        }
        case 5: { // 2^k and its immediate neighbours
            var k5 = (rnd32() % 2098) - 1074;
            var v5 = pow2(k5);
            var n5 = rnd32() % 4;
            for (var q5 = 0; q5 < n5; q5++) { v5 = nextUp(v5); }
            return v5;
        }
        case 6: { // subnormals and the smallest normal exponents
            var lo6 = rnd32() | 1;
            var hi6 = (rnd32() % 70) << 20;
            var v6 = fromParts(hi6, (hi6 === 0) ? lo6 : rnd32());
            return (v6 === 0) ? fromParts(0, 1) : v6;
        }
        default: { // small fixed-point values n.nn
            return (rnd32() % 100000) / 100;
        }
    }
}

var kfixedDigits = [0, 1, 2, 3, 6, 7, 10, 15, 20, 21, 50, 100];
var kexpDigits = [0, 1, 2, 5, 10, 17, 20, 100];
var kprecDigits = [1, 2, 3, 6, 10, 15, 17, 21, 50, 100];

// Formats corpus values and returns [checks, hash, totalChars].
function runCorpus(count) {
    var hash = 0x811C9DC5 | 0, checks = 0, total = 0;
    function feed(s) {
        var n = s.length;
        total += n;
        for (var i = 0; i < n; i++) {
            hash = (hash ^ s.charCodeAt(i)) * 16777619 | 0;
        }
        checks++;
    }
    for (var i = 0; i < count; i++) {
        var v = corpusValue(i);
        feed(String(v));
        feed(String(-v));
        feed(v.toFixed(kfixedDigits[i % kfixedDigits.length]));
        feed(v.toExponential(kexpDigits[i % kexpDigits.length]));
        feed(v.toPrecision(kprecDigits[i % kprecDigits.length]));
        if (i % 5 === 0) {
            feed(v.toExponential());
            feed((-v).toExponential());
        }
        if (i % 7 === 0) {
            var f = (rnd32() % 101);
            feed((-v).toFixed(f));
            feed(v.toPrecision(1 + (rnd32() % 100)));
        }
        if (i % 11 === 0) {
            feed((-v).toFixed(kfixedDigits[(i / 11) % kfixedDigits.length]));
            feed((-v).toPrecision(kprecDigits[(i / 11) % kprecDigits.length]));
        }
    }
    return [checks, hash, total];
}

var tests = [
    {
        name: "String(x) produces the shortest string that round trips",
        body: function () {
            var cases = [
                [0.1, "0.1"], [0.2, "0.2"], [0.3, "0.3"], [0.1 + 0.2, "0.30000000000000004"],
                [1 / 3, "0.3333333333333333"], [2 / 3, "0.6666666666666666"],
                [1.5, "1.5"], [2.5, "2.5"], [0.5, "0.5"], [0.25, "0.25"], [0.125, "0.125"],
                [123456789, "123456789"], [123456789012345680000, "123456789012345680000"],
                [1e20, "100000000000000000000"], [1e21, "1e+21"], [1e-7, "1e-7"], [1e-6, "0.000001"],
                [9007199254740992, "9007199254740992"], [9007199254740994, "9007199254740994"],
                [5e-324, "5e-324"], [1e-323, "1e-323"], [2.2250738585072014e-308, "2.2250738585072014e-308"],
                [1.7976931348623157e308, "1.7976931348623157e+308"], [2.3e-308, "2.3e-308"],
                [1e23, "1e+23"], [8.98846567431158e307, "8.98846567431158e+307"],
                [1.2345678901234568e-300, "1.2345678901234568e-300"],
                [4.185580496821357e298, "4.185580496821357e+298"],
                [0.000001, "0.000001"], [0.0000001, "1e-7"], [100, "100"], [-0, "0"],
                [4503599627370495.5, "4503599627370495.5"], [1.0000000000000002, "1.0000000000000002"],
                [0.9999999999999999, "0.9999999999999999"], [2 ** 53, "9007199254740992"],
                [-(2 ** 53), "-9007199254740992"], [1 / 7, "0.14285714285714285"],
                // Exact ties between two shortest candidates: ES2021 picks the even one.
                [10694567779171.4375, "10694567779171.438"], [2157650929720019.75, "2157650929720019.8"],
                [119203313249328.875, "119203313249328.88"], [-221364604677061.875, "-221364604677061.88"],
                // The closest candidate, not the truncated one.
                [Math.LOG2E, "1.4426950408889634"], [2 ** -132, "1.8367099231598242e-40"],
                [Math.PI / 2, "1.5707963267948966"], [Number.MAX_VALUE / 10, "1.7976931348623158e+307"],
                [Math.fround(10.1), "10.100000381469727"], [1 / 124, "0.008064516129032258"]
            ];
            for (var i = 0; i < cases.length; i++) {
                assert.areEqual(cases[i][1], String(cases[i][0]), "String(" + cases[i][0] + ")");
                assert.areEqual(cases[i][1], cases[i][0].toString(), "toString(" + cases[i][0] + ")");
                assert.areEqual(cases[i][0], Number(cases[i][1]), "round trip " + cases[i][1]);
            }
            // Every neighbour of a power of ten round trips through String.
            for (var k = -307; k <= 308; k += 7) {
                var v = pow10(k);
                for (var n = 0; n < 5; n++) {
                    assert.areEqual(v, Number(String(v)), "round trip 10^" + k + " + " + n + " ulp");
                    v = nextUp(v);
                }
            }
        }
    },
    {
        name: "toFixed rounds the exact value half up (larger n) and formats zero and signs",
        body: function () {
            var cases = [
                [0.5, 0, "1"], [1.5, 0, "2"], [2.5, 0, "3"], [3.5, 0, "4"], [0.05, 1, "0.1"],
                [1.25, 1, "1.3"], [2.25, 1, "2.3"], [0.125, 2, "0.13"], [0.375, 2, "0.38"],
                [2.675, 2, "2.67"], [1.005, 2, "1.00"], [8.575, 2, "8.57"], [1.45, 1, "1.4"],
                [1.55, 1, "1.6"], [1.35, 1, "1.4"], [123.456, 2, "123.46"], [0, 2, "0.00"],
                [-0, 2, "0.00"], [-0.5, 0, "-1"], [-0.4, 0, "-0"], [-1.25, 1, "-1.3"],
                [1e21, 2, "1e+21"], [-1e21, 2, "-1e+21"], [0.1, 20, "0.10000000000000000555"],
                [34376060434654027776, 2, "34376060434654027776.00"],
                [0.615, 2, "0.61"], [1.0050000000000001, 17, "1.00500000000000012"],
                [5e-324, 2, "0.00"], [5e-324, 100, "0." + zeros(100)], [1e-100, 100, "0." + zeros(99) + "1"], [2.5e-101, 100, "0." + zeros(100)],
                [4.9e-324, 2, "0.00"], [1e-7, 7, "0.0000001"], [1e-7, 6, "0.000000"], [2.5e-7, 6, "0.000000"],
                [9.5, 0, "10"], [99.5, 0, "100"], [0.05, 0, "0"], [2500.5, 0, "2501"],
                [-2.345, 2, "-2.35"], [1.7976931348623157e308, 100, "1.7976931348623157e+308"]
            ];
            for (var i = 0; i < cases.length; i++) {
                assert.areEqual(cases[i][2], cases[i][0].toFixed(cases[i][1]),
                    cases[i][0] + ".toFixed(" + cases[i][1] + ")");
            }
        }
    },
    {
        name: "toExponential and toPrecision round the exact value half up",
        body: function () {
            var cases = [
                [1.25, 1, "1.3e+0"], [0.5, 0, "5e-1"], [9.5, 0, "1e+1"], [123.456, 2, "1.23e+2"],
                [0.1, 16, "1.0000000000000001e-1"], [5e-324, 1, "4.9e-324"], [5e-324, 0, "5e-324"],
                [-1.25, 1, "-1.3e+0"], [0, 3, "0.000e+0"], [-0, 0, "0e+0"], [1e21, 2, "1.00e+21"],
                [1.7976931348623157e308, 20, "1.79769313486231570815e+308"], [77.7, 0, "8e+1"],
                [1.2345e27, 4, "1.2345e+27"], [0.000001234, 2, "1.23e-6"], [99.95, 1, "1.0e+2"],
                [8.5e21, 0, "9e+21"]
            ];
            for (var i = 0; i < cases.length; i++) {
                assert.areEqual(cases[i][2], cases[i][0].toExponential(cases[i][1]),
                    cases[i][0] + ".toExponential(" + cases[i][1] + ")");
            }
            var prec = [
                [99.5, 2, "1.0e+2"], [99.9, 2, "1.0e+2"], [15, 1, "2e+1"], [1500, 1, "2e+3"],
                [250, 1, "3e+2"], [0.000001234, 2, "0.0000012"], [123.456, 6, "123.456"],
                [0.1, 1, "0.1"], [0.5, 1, "0.5"], [12.5, 2, "13"], [1.25, 2, "1.3"], [0.125, 2, "0.13"],
                [2.675, 3, "2.67"], [1.005, 4, "1.005"], [1.2345e27, 4, "1.234e+27"], [1.2345e27, 5, "1.2345e+27"],
                [-12.5, 2, "-13"], [0, 3, "0.00"], [-0, 1, "0"], [5e-324, 3, "4.94e-324"],
                [1.7976931348623157e308, 21, "1.79769313486231570815e+308"], [0.1, 21, "0.100000000000000005551"],
                [123.456, 1, "1e+2"], [123.456, 2, "1.2e+2"], [123456, 4, "1.235e+5"], [0.000012345, 5, "0.000012345"],
                [1e21, 5, "1.0000e+21"], [77.7, 1, "8e+1"], [0.07, 1, "0.07"], [1.115, 2, "1.1"],
                [1.125, 2, "1.1"], [1.135, 2, "1.1"], [0.5, 1, "0.5"], [250, 1, "3e+2"], [9.5, 1, "1e+1"],
                [0.995, 2, "0.99"], [0.005, 1, "0.005"], [0.05, 1, "0.05"], [2.5e-7, 7, "2.500000e-7"],
                [2.5e21, 1, "3e+21"], [4.5e21, 1, "5e+21"], [1.25e21, 2, "1.3e+21"], [1.5e22, 1, "2e+22"]
            ];
            for (var i = 0; i < prec.length; i++) {
                assert.areEqual(prec[i][2], prec[i][0].toPrecision(prec[i][1]),
                    prec[i][0] + ".toPrecision(" + prec[i][1] + ")");
            }
            // No-argument forms use the shortest digits.
            assert.areEqual("1.5e+1", (15).toExponential());
            assert.areEqual(String(1.25), (1.25).toPrecision());
            assert.areEqual("1.25e+0", (1.25).toExponential());
        }
    },
    {
        name: "corpus of doubles formats byte-identically to V8 and passes the differential check",
        body: function () {
            for (var e = -1074, expected = Number.MIN_VALUE; e <= -1022; ++e, expected *= 2) {
                assert.areEqual(expected, pow2(e), "binary power " + e);
            }
            var stress = WScript.Arguments.length > 1 && WScript.Arguments[1] === "stress";
            var count = stress ? kcorpusStress : kcorpusDefault;
            var r = runCorpus(count);
            // Pins: ChakraCore (std::to_chars) and Node/V8 print the identical
            // corpus, 44,006,496 strings for the stress corpus.
            if (stress)
            {
                assert.areEqual(44006496, r[0], "formatted values (stress corpus)");
                assert.areEqual(1337225172, r[1], "corpus hash (stress)");
                assert.areEqual(1044684331, r[2], "corpus characters (stress)");
            }
            else
            {
                assert.areEqual(880132, r[0], "formatted values (default corpus)");
                assert.areEqual(1522990960, r[1], "corpus hash");
                assert.areEqual(20894369, r[2], "corpus characters");
            }
        }
    }
];

testRunner.runTests(tests, { verbose: WScript.Arguments[0] != "summary" });
