//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

WScript.LoadScriptFile("..\\UnitTestFramework\\UnitTestFramework.js");

// %TypedArray%.prototype.indexOf / includes / lastIndexOf: when the search
// value is a number primitive the engine scans the raw elements instead of
// boxing every element; every other case takes the generic loop. This file
// checks both against a plain-Array reference (same algorithms on the same
// values), over every typed array kind, search value kind and fromIndex shape.

var ctors = [Int8Array, Uint8Array, Uint8ClampedArray, Int16Array, Uint16Array, Int32Array,
    Uint32Array, Float32Array, Float64Array, Float16Array, BigInt64Array, BigUint64Array];

var s0 = 0xA5A5A5A5 >>> 0, s1 = 0x12345678 >>> 0;
function rnd32() {
    var t = (s0 ^ (s0 << 11)) >>> 0;
    s0 = s1;
    s1 = (s1 ^ (s1 >>> 19) ^ (t ^ (t >>> 8))) >>> 0;
    return s1 >>> 0;
}
var ab = new ArrayBuffer(8), f64 = new Float64Array(ab), u32 = new Uint32Array(ab);
function randomDouble() {
    switch (rnd32() % 12) {
        case 0: return NaN;
        case 1: return Infinity;
        case 2: return -Infinity;
        case 3: return -0;
        case 4: return 0;
        case 5: return 1e300;
        case 6: return 5e-324;
        case 7: return rnd32() | 0;
        case 8: return -(rnd32() % 100000);
        case 9: return 4294967296 + rnd32();
        default: u32[0] = rnd32(); u32[1] = rnd32(); return f64[0];
    }
}
function randomValue() {
    switch (rnd32() % 10) {
        case 0: return rnd32() | 0;
        case 1: return (rnd32() % 61) - 30;
        case 2: return randomDouble();
        case 3: return undefined;
        case 4: return null;
        case 5: return true;
        case 6: return "7";
        case 7: return { x: 1 };
        case 8: return 3n;
        default: return (rnd32() % 70000) - 35000;
    }
}
var fromIndexes = [undefined, 0, 1, 3, 8, 1000, -1, -4, -9, -1000, NaN, 2.9, -2.9, Infinity, -Infinity, "2", true];

// Values that can be stored: numbers (and values that ToNumber converts) for
// the numeric arrays, BigInts for the BigInt arrays.
function randomNumberValue() {
    switch (rnd32() % 8) {
        case 0: return rnd32() | 0;
        case 1: return (rnd32() % 61) - 30;
        case 2: return randomDouble();
        case 3: return undefined;
        case 4: return null;
        case 5: return "7";
        case 6: return true;
        default: return (rnd32() % 70000) - 35000;
    }
}

function toInteger(v) { // ToIntegerOrInfinity for the test's own reference
    if (v === undefined) { return 0; }
    var n = Number(v);
    if (n !== n) { return 0; }
    if (n === 0) { return 0; }
    return n < 0 ? -Math.floor(-n) : Math.floor(n);
}
function refIndexOf(a, search, fromIndex) {
    var len = a.length, k = toInteger(fromIndex);
    if (k === Infinity) { return -1; }
    k = k === -Infinity || k < 0 ? Math.max(len + k, 0) : k;
    for (; k >= 0 && k < len; k++) { if (a[k] === search) { return k; } }
    return -1;
}
function refIncludes(a, search, fromIndex) {
    var len = a.length, k = toInteger(fromIndex);
    if (k === Infinity) { return false; }
    k = k === -Infinity || k < 0 ? Math.max(len + k, 0) : k;
    for (; k >= 0 && k < len; k++) {
        var v = a[k];
        if (v === search || (v !== v && search !== search)) { return true; }
    }
    return false;
}
function refLastIndexOf(a, search, fromIndex) {
    var len = a.length, k = toInteger(fromIndex);
    if (k === -Infinity || len === 0) { return -1; }
    k = k === Infinity ? len - 1 : k;
    k = k >= 0 ? Math.min(k, len - 1) : len + k;
    for (; k >= 0 && k < len; k--) { if (a[k] === search) { return k; } }
    return -1;
}

function checkAll(ta, fromIndex, label) {
    var copy = Array.from(ta, function (v) { return v; });
    for (var r = 0; r < 30; r++) {
        var search = randomValue();
        assert.areEqual(refIndexOf(copy, search, fromIndex), ta.indexOf(search, fromIndex), label + " indexOf " + search);
        assert.areEqual(refIncludes(copy, search, fromIndex), ta.includes(search, fromIndex), label + " includes " + search);
        assert.areEqual(refLastIndexOf(copy, search, fromIndex), ta.lastIndexOf(search, fromIndex), label + " lastIndexOf " + search);
    }
    // The elements themselves, both as the stored number and as a plain number.
    for (var i = 0; i < ta.length; i += 3) {
        var e = ta[i];
        assert.areEqual(refIndexOf(copy, e, fromIndex), ta.indexOf(e, fromIndex), label + " indexOf element " + i);
        assert.areEqual(refIncludes(copy, e, fromIndex), ta.includes(e, fromIndex), label + " includes element " + i);
        assert.areEqual(refLastIndexOf(copy, e, fromIndex), ta.lastIndexOf(e, fromIndex), label + " lastIndexOf element " + i);
    }
}

var tests = [
    {
        name: "indexOf / includes / lastIndexOf of every typed array kind match the reference for number and non-number searches",
        body: function () {
            for (var c = 0; c < ctors.length; c++) {
                for (var trial = 0; trial < 40; trial++) {
                    var n = 1 + (rnd32() % 30);
                    var ta = new ctors[c](n);
                    var isBigInt = c >= 10;
                    for (var i = 0; i < n; i++) { ta[i] = isBigInt ? BigInt(rnd32() % 50) : randomNumberValue(); }
                    // Sprinkle in the interesting float values.
                    if (c >= 7 && c <= 9 && n > 2) { ta[0] = NaN; ta[1] = -0; ta[2] = 1 / 3; }
                    if (rnd32() % 4 === 0) { checkAll(ta, undefined, ctors[c].name + " trial " + trial); }
                    else { checkAll(ta, fromIndexes[rnd32() % fromIndexes.length], ctors[c].name + " trial " + trial); }
                }
            }
        }
    },
    {
        name: "signed zero, NaN, out-of-range and wrapped values, and fromIndex edge cases",
        body: function () {
            var f = new Float64Array([-0, 1, NaN, 3, -0]);
            assert.areEqual(0, f.indexOf(-0), "indexOf -0 matches +0 first");
            assert.areEqual(0, f.indexOf(0), "indexOf +0 matches -0");
            assert.areEqual(4, f.lastIndexOf(-0), "lastIndexOf -0");
            assert.areEqual(-1, f.indexOf(NaN), "indexOf NaN");
            assert.areEqual(true, f.includes(NaN), "includes NaN");
            assert.areEqual(false, new Int32Array([1, 2]).includes(NaN), "includes NaN on integers");
            assert.areEqual(-1, new Int32Array([0, 0]).indexOf(NaN), "indexOf NaN on integers");

            var i8 = new Int8Array([-1, 128, 300, 5]);
            assert.areEqual(1, i8.indexOf(-128), "wrapped 128 is -128");
            assert.areEqual(-1, i8.indexOf(128), "128 is not an element");
            assert.areEqual(-1, i8.indexOf(300), "300 is not an element");
            assert.areEqual(2, i8.indexOf(44), "300 wraps to 44");
            assert.areEqual(3, i8.indexOf(5.0), "5.0 matches 5");
            assert.areEqual(-1, i8.indexOf(5.5), "5.5 matches nothing");
            assert.areEqual(-1, i8.indexOf(2 ** 40), "out of range");
            assert.areEqual(-1, i8.indexOf(1e300), "huge");
            assert.areEqual(-2, i8.indexOf(Infinity) + i8.indexOf(-Infinity), "infinities never match integer elements");

            var u8c = new Uint8ClampedArray([-1, 300, 1.5, 254.6]);
            assert.areEqual(0, u8c.indexOf(0), "clamped -1 is 0");
            assert.areEqual(1, u8c.indexOf(255), "clamped 300 is 255");
            assert.areEqual(2, u8c.indexOf(2), "clamped 1.5 is 2");
            assert.areEqual(-1, u8c.indexOf(1.5), "1.5 is not an element");
            assert.areEqual(3, u8c.lastIndexOf(255), "254.6 rounds to 255");

            var u32 = new Uint32Array([4294967295, 2147483648, 7]);
            assert.areEqual(0, u32.indexOf(4294967295), "uint32 max");
            assert.areEqual(1, u32.indexOf(2147483648), "above int31");
            assert.areEqual(-1, u32.indexOf(-1), "-1 is not 4294967295");
            assert.areEqual(2, u32.indexOf(7), "7");

            var f32 = new Float32Array([0.1, 1 / 3, 1e40]);
            assert.areEqual(-1, f32.indexOf(0.1), "the stored float32 0.1 is not the double 0.1");
            assert.areEqual(0, f32.indexOf(Math.fround(0.1)), "fround(0.1) matches the stored float32");
            assert.areEqual(1, f32.indexOf(Math.fround(1 / 3)), "fround(1/3) matches");
            assert.areEqual(-1, f32.indexOf(1 / 3), "double 1/3 does not match the float32 value");
            assert.areEqual(2, f32.indexOf(Infinity), "1e40 overflows to Infinity");

            var f16 = new Float16Array([1.5, 65504, -0.5]);
            assert.areEqual(0, f16.indexOf(1.5), "half 1.5");
            assert.areEqual(1, f16.indexOf(65504), "largest finite half");
            assert.areEqual(2, f16.indexOf(-0.5), "-0.5");
            assert.areEqual(-1, f16.indexOf(1.1), "1.1 is not representable");
            assert.areEqual(0, f16.indexOf(Math.f16round ? Math.f16round(1.5) : 1.5), "f16round");

            var big = new BigInt64Array([1n, -2n]);
            assert.areEqual(-1, big.indexOf(1), "number never matches a BigInt element");
            assert.areEqual(false, big.includes(-2), "includes number");
            assert.areEqual(-1, big.lastIndexOf(1), "lastIndexOf number");
            assert.areEqual(0, big.indexOf(1n), "BigInt search takes the generic path");
            assert.areEqual(1, big.lastIndexOf(-2n), "BigInt lastIndexOf");

            // fromIndex shapes
            var a = new Int32Array([1, 2, 3, 2, 1]);
            assert.areEqual(1, a.indexOf(2), "no fromIndex");
            assert.areEqual(3, a.indexOf(2, 2), "positive fromIndex");
            assert.areEqual(-1, a.indexOf(2, -1), "negative fromIndex near the end");
            assert.areEqual(3, a.indexOf(2, -2), "negative fromIndex");
            assert.areEqual(-1, a.indexOf(2, 5), "fromIndex == length");
            assert.areEqual(-1, a.indexOf(2, Infinity), "Infinity");
            assert.areEqual(1, a.indexOf(2, -Infinity), "-Infinity clamps to 0");
            assert.areEqual(1, a.indexOf(2, NaN), "NaN fromIndex is 0");
            assert.areEqual(1, a.indexOf(2, 1.9), "fractional fromIndex floors");
            assert.areEqual(1, a.indexOf(2, -100), "very negative fromIndex clamps to 0");
            assert.areEqual(true, a.includes(2, -2), "includes negative fromIndex");
            assert.areEqual(false, a.includes(2, 4), "includes fromIndex == length");
            assert.areEqual(3, a.lastIndexOf(2), "lastIndexOf default");
            assert.areEqual(1, a.lastIndexOf(2, 2), "lastIndexOf fromIndex");
            assert.areEqual(3, a.lastIndexOf(2, 100), "lastIndexOf clamps beyond the end");
            assert.areEqual(-1, a.lastIndexOf(2, 0), "lastIndexOf 0");
            assert.areEqual(3, a.lastIndexOf(2, -1), "lastIndexOf negative");
            assert.areEqual(-1, a.lastIndexOf(2, -5), "lastIndexOf -length");
            assert.areEqual(-1, a.lastIndexOf(2, -6), "lastIndexOf beyond -length");
            assert.areEqual(-1, a.lastIndexOf(2, NaN), "lastIndexOf NaN fromIndex is +0, so only index 0 is searched");
            assert.areEqual(3, a.lastIndexOf(2, Infinity), "lastIndexOf Infinity is len - 1");
            assert.areEqual(-1, new Int32Array(0).indexOf(2), "empty");
            assert.areEqual(false, new Int32Array(0).includes(2), "empty includes");
            assert.areEqual(-1, new Int32Array(3).lastIndexOf(undefined), "lastIndexOf undefined is -1");
            assert.areEqual(false, new Int32Array([1, 2]).includes(undefined), "includes undefined");
            assert.areEqual(-1, new Int32Array([1, 2]).indexOf("1"), "string search");
            assert.areEqual(-1, new Int32Array([1, 2]).indexOf(null), "null search");
            assert.areEqual(false, new Int32Array([1, 2]).includes(true), "boolean search");
            assert.areEqual(0, Array.prototype.indexOf.call(new Int32Array([4, 5]), 4), "Array.prototype.indexOf.call on a typed array");
            assert.areEqual(true, Array.prototype.includes.call(new Int32Array([4, 5]), 5), "Array.prototype.includes.call on a typed array");
            assert.areEqual(1, Array.prototype.lastIndexOf.call(new Int32Array([4, 5]), 5), "Array.prototype.lastIndexOf.call on a typed array");
            // A boxed number is not a number primitive.
            assert.areEqual(-1, new Int32Array([4]).indexOf(new Number(4)), "boxed number");
            // fromIndex coercion runs user code first (valueOf), then the search runs.
            var calls = 0;
            assert.areEqual(1, new Int32Array([4, 5]).indexOf(5, { valueOf: function () { calls++; return 1; } }), "valueOf fromIndex");
            assert.areEqual(1, calls, "valueOf called once");
        }
    },
    {
        name: "detach and resize during argument evaluation keep the generic semantics",
        body: function () {
            // The typed array is validated first; the fromIndex coercion can detach the buffer
            // (WScript.SerializeObject with a transfer list is how this host detaches). Every
            // element then reads as undefined, which never equals a number: Test262
            // detached-buffer-during-fromIndex-* expects these results, not a throw. Each
            // assertion needs its own buffer: a detached typed array fails ValidateTypedArray.
            function detaching(ta, fromIndex) {
                return { valueOf: function () { WScript.SerializeObject(ta.buffer, [ta.buffer]); return fromIndex; } };
            }
            function newThree() { var t = new Int32Array(new ArrayBuffer(16)); t[0] = 1; t[1] = 2; t[2] = 3; return t; }
            var d1 = newThree(), d2 = newThree(), d3 = newThree(), d4 = newThree(), d5 = newThree();
            assert.areEqual(-1, d1.indexOf(2, detaching(d1, 0)), "indexOf after detach in fromIndex");
            assert.areEqual(false, d2.includes(2, detaching(d2, 0)), "includes after detach in fromIndex");
            assert.areEqual(-1, d3.lastIndexOf(2, detaching(d3, 2)), "lastIndexOf after detach in fromIndex");
            assert.areEqual(true, d4.includes(undefined, detaching(d4, 0)), "includes(undefined) after detach reads undefined");
            assert.areEqual(-1, d5.indexOf(undefined, detaching(d5, 0)), "indexOf(undefined) after detach skips the holes");
            assert.throws(function () { d3.includes(2); }, TypeError, "sanity: d3 is really detached");
            // Shrinking a resizable buffer in fromIndex: the captured length is longer than the live one.
            var rab = new ArrayBuffer(32, { maxByteLength: 64 });
            var track = new Int32Array(rab);
            for (var i = 0; i < 8; i++) { track[i] = i + 1; }
            assert.areEqual(-1, track.indexOf(8, { valueOf: function () { rab.resize(16); return 0; } }), "indexOf element beyond the shrunk length");
            assert.areEqual(3, track.indexOf(4, { valueOf: function () { rab.resize(16); return 0; } }), "indexOf element inside the shrunk length");
            assert.areEqual(-1, track.lastIndexOf(8, { valueOf: function () { rab.resize(16); return 7; } }), "lastIndexOf beyond the shrunk length");
            assert.areEqual(2, track.lastIndexOf(3, { valueOf: function () { rab.resize(16); return 7; } }), "lastIndexOf inside the shrunk length");
            rab.resize(32);
            for (i = 0; i < 8; i++) { track[i] = i + 1; }
            // Growing: the captured length still bounds the search.
            assert.areEqual(-1, track.subarray(0, 4).indexOf(6, { valueOf: function () { return 0; } }), "fixed-length view does not see beyond its length");
            assert.areEqual(true, track.includes(8), "tracking view sees the whole buffer again");

            // Out-of-bounds view on a shrunk buffer reads everything as undefined.
            var rab2 = new ArrayBuffer(32, { maxByteLength: 64 });
            var fixed = new Int32Array(rab2, 16, 4);
            fixed[0] = 9;
            assert.areEqual(-1, fixed.indexOf(9, { valueOf: function () { rab2.resize(8); return 0; } }), "indexOf on an out-of-bounds view");
            assert.throws(function () { fixed.includes(9, { valueOf: function () { rab2.resize(8); return 0; } }); }, TypeError, "includes on an out-of-bounds view");
            var rab3 = new ArrayBuffer(32, { maxByteLength: 64 }); var fixed3 = new Int32Array(rab3, 16, 4); fixed3[0] = 9;
            assert.areEqual(false, fixed3.includes(9, { valueOf: function () { rab3.resize(8); return 0; } }), "includes on an out-of-bounds view");
            // includes(undefined) is true once the view is out of bounds: the generic loop reads undefined.
            rab2.resize(32);
            assert.areEqual(true, fixed.includes(undefined, { valueOf: function () { rab2.resize(8); return 0; } }), "includes undefined on an out-of-bounds view");
        }
    }
];

testRunner.runTests(tests, { verbose: WScript.Arguments[0] != "summary" });
