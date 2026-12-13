//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

WScript.LoadScriptFile("..\\UnitTestFramework\\UnitTestFramework.js");

// %TypedArray%.prototype.set (and the typed array constructor) with a plain
// Array source. The engine copies own elements straight from the array's
// segments: numbers are stored without boxing, primitives (undefined, null,
// strings, booleans) go through the ordinary store, and only holes, accessors
// and objects take the generic element path (Get + ToNumber), which is also
// the only place user code can run.
//
// For sources without side effects the reference is the generic path itself:
// an array-like object with the same own data and accessor properties on
// Array.prototype, copied with set(). Its result must be identical byte for
// byte. Cases with user code state what the specification makes observable:
// every element is still read left to right, and a store lands unless the
// target is detached or the index is out of range at that moment.

var ctors = [Int8Array, Uint8Array, Uint8ClampedArray, Int16Array, Uint16Array, Int32Array, Uint32Array,
    Float32Array, Float64Array, Float16Array];
var allCtors = ctors.concat([BigInt64Array, BigUint64Array]);

// The array-like object whose generic copy is the reference for 'arr'.
function mirrorOf(arr) {
    var obj = Object.create(Array.prototype);
    var names = Object.getOwnPropertyNames(arr);
    for (var i = 0; i < names.length; i++) {
        var d = Object.getOwnPropertyDescriptor(arr, names[i]);
        if (names[i] === "length") {
            // An array's length is writable but not configurable; the mirror needs the value only.
            Object.defineProperty(obj, "length", { value: d.value, writable: true, enumerable: false, configurable: true });
        } else {
            Object.defineProperty(obj, names[i], d);
        }
    }
    return obj;
}

function bytesOf(ta) { return Array.prototype.join.call(new Uint8Array(ta.buffer, ta.byteOffset, ta.byteLength), ","); }
function joinOf(ta) { return Array.prototype.join.call(ta, ","); }

// set(arr, offset) into a fresh typed array, twice: once from the array and
// once from its mirror. Both must give the same bytes (and the same exception).
function checkSame(label, TA, arr, length, offset) {
    var viaArray = new TA(length), viaMirror = new TA(length);
    var r1, e1 = null, r2, e2 = null;
    try { r1 = viaArray.set(arr, offset); } catch (e) { e1 = e; }
    try { r2 = viaMirror.set(mirrorOf(arr), offset); } catch (e) { e2 = e; }
    if (e1 !== null || e2 !== null) {
        assert.isTrue(e1 !== null && e2 !== null, label + ": only one path threw: " + (e1 && e1.message) + " / " + (e2 && e2.message));
        assert.areEqual(String(e1.message), String(e2.message), label + ": same exception");
    } else {
        assert.areEqual(undefined, r1, label + ": set returns undefined");
    }
    assert.areEqual(bytesOf(viaMirror), bytesOf(viaArray), label + ": same bytes (array " + joinOf(viaArray) + ", mirror " + joinOf(viaMirror) + ")");
    return viaArray;
}

var s0 = 0x9E3779B9 >>> 0, s1 = 0x85EBCA6B >>> 0;
function rnd32() {
    var t = (s0 ^ (s0 << 11)) >>> 0;
    s0 = s1;
    s1 = (s1 ^ (s1 >>> 19) ^ (t ^ (t >>> 8))) >>> 0;
    return s1 >>> 0;
}

// Side-effect-free values of every kind DirectSetItem converts.
function valuePool(r) {
    switch (r() % 32) {
        case 0: return (r() | 0);
        case 1: return (r() % 256) - 128;
        case 2: return r() >>> 0;
        case 3: return r() * 4294967296 + r();
        case 4: return (r() / 4294967296) * 2000 - 1000;
        case 5: return -0;
        case 6: return NaN;
        case 7: return Infinity;
        case 8: return -Infinity;
        case 9: return 2147483648;
        case 10: return 4294967295;
        case 11: return 1.5;
        case 12: return 2.5;
        case 13: return 254.5;
        case 14: return 300;
        case 15: return -300;
        case 16: return undefined;
        case 17: return null;
        case 18: return true;
        case 19: return false;
        case 20: return "17";
        case 21: return "-3";
        case 22: return "1e3";
        case 23: return "";
        case 24: return " 5 ";
        case 25: return "abc";
        case 26: return [5];
        case 27: return function () { };
        case 28: return 0.1;
        case 29: return 65504;
        case 30: return 1.1754943508222875e-38;
        default: return Number.MIN_SAFE_INTEGER + (r() % 1000);
    }
}

// A random array of n elements; each index is a hole with the given chance (in percent).
function randomArray(n, holeChance) {
    var arr = [];
    for (var i = 0; i < n; i++) {
        if ((rnd32() % 100) < holeChance) { continue; }
        arr[i] = valuePool(rnd32);
    }
    arr.length = n;
    return arr;
}

function nativeIntArray(n) { var a = []; for (var i = 0; i < n; i++) { a[i] = i; } return a; }
function nativeFloatArray(n) { var a = []; for (var i = 0; i < n; i++) { a[i] = i + 0.5; } return a; }

var tests = [
    {
        name: "random arrays into every numeric typed array kind match the generic path byte for byte",
        body: function () {
            for (var trial = 0; trial < 600; trial++) {
                var n = rnd32() % 45, TA = ctors[rnd32() % ctors.length], offset = rnd32() % 3;
                var arr = randomArray(n, rnd32() % 5 === 0 ? 45 : 0);
                checkSame("trial " + trial + " " + TA.name + " n=" + n + " offset=" + offset, TA, arr, n + offset, offset);
            }
        }
    },
    {
        name: "array shapes: dense, holes at both ends, alternating, one far element, many segments",
        body: function () {
            var shapes = {
                dense: [1, 2, 3, 4, 5],
                headHole: [, 2, 3, 4],
                tailHole: [1, 2, 3, , ,],
                middleHole: [1, 2, , , 5, 6],
                alternating: [1, , 3, , 5, , 7],
                oneFarElement: (function () { var a = []; a[3000] = 9; a.length = 3001; return a; })(),
                twoFarApart: (function () { var a = []; a[0] = 1; a[5000] = 2; a[12000] = 3; a.length = 12001; return a; })(),
                denseLong: (function () { var a = []; for (var i = 0; i < 20000; i++) { a[i] = (i * 3) | 0; } return a; })(),
                longThenHole: (function () { var a = []; for (var i = 0; i < 5000; i++) { a[i] = i; } a.length = 5100; return a; })(),
                holeThenLong: (function () { var a = []; for (var i = 3000; i < 8000; i++) { a[i] = -i; } a.length = 8000; return a; })()
            };
            for (var name in shapes) {
                for (var c = 0; c < ctors.length; c++) {
                    checkSame(name + " -> " + ctors[c].name, ctors[c], shapes[name], shapes[name].length + 2, 2);
                }
            }
        }
    },
    {
        name: "array kinds: literals, unboxed int and float arrays, frozen arrays, cross-realm arrays",
        body: function () {
            function literal() { return [1, 2, 3, 4, 5]; }
            for (var w = 0; w < 4000; w++) { literal(); nativeIntArray(64); nativeFloatArray(64); } // let the JIT specialise the builders
            var kinds = { literal: literal(), nativeInt: nativeIntArray(5000), nativeFloat: nativeFloatArray(5000), frozen: Object.freeze([1, 2, 3]) };
            var realm = WScript.LoadScript("var a = []; for (var i = 0; i < 2000; i++) { a[i] = i * 2; } a", "samethread");
            kinds.crossRealm = realm;
            for (var name in kinds) {
                for (var c = 0; c < ctors.length; c++) {
                    checkSame(name + " -> " + ctors[c].name, ctors[c], kinds[name], kinds[name].length + 1, 1);
                }
            }
            var unboxedIntHole = nativeIntArray(5000); delete unboxedIntHole[2500];
            checkSame("unboxed int array with a hole", Int32Array, unboxedIntHole, 5000, 0);
            var unboxedFloatHole = nativeFloatArray(5000); delete unboxedFloatHole[2500];
            checkSame("unboxed float array with a hole", Float64Array, unboxedFloatHole, 5000, 0);
        }
    },
    {
        name: "offsets, exact fit, sources too long, empty sources",
        body: function () {
            var arr = [1, 2, 3, 4, 5];
            for (var c = 0; c < ctors.length; c++) {
                var got = checkSame("set(arr, 2) " + ctors[c].name, ctors[c], arr, 7, 2);
                assert.areEqual("0,0,1,2,3,4,5", joinOf(got), "offset 2 " + ctors[c].name);
                var exact = checkSame("exact fit " + ctors[c].name, ctors[c], arr, 5, 0);
                assert.areEqual("1,2,3,4,5", joinOf(exact), "exact fit " + ctors[c].name);
            }
            var ta = new Int32Array([9, 9, 9, 9]);
            assert.throws(function () { ta.set(arr, 1); }, RangeError, "offset + source length > length");
            assert.throws(function () { ta.set(arr, 4); }, RangeError, "offset == length with a non-empty source");
            assert.throws(function () { ta.set(arr, -1); }, RangeError, "negative offset");
            assert.areEqual("9,9,9,9", joinOf(ta), "untouched after the RangeErrors");
            assert.areEqual(undefined, ta.set([], 4), "an empty source at the end fits");
            assert.throws(function () { ta.set([], 5); }, RangeError, "even an empty source needs the offset within the length");
            checkSame("empty array", Float64Array, [], 3, 0);
            assert.areEqual("", joinOf(new Int32Array([])), "empty array through the constructor");
        }
    },
    {
        name: "holes read through the prototype chain",
        body: function () {
            var arr = []; arr[0] = 1; arr[2] = 3; arr[5] = 6; // holes at 1, 3, 4
            var result = checkSame("holes, empty prototype chain", Int32Array, arr, 6, 0);
            assert.areEqual("1,0,3,0,0,6", joinOf(result), "holes are undefined, so 0 in an Int32Array");
            var f = new Float64Array(6); f.set(arr);
            assert.isTrue(Number.isNaN(f[1]) && Number.isNaN(f[3]) && Number.isNaN(f[4]), "and NaN in a Float64Array");
            // The very bytes: the first differential run of this change stored holes as a
            // negative NaN, because the missing-item sentinel was not screened before the
            // "is this a number" test.
            var holeFirst = new Float32Array(6); holeFirst.set([, 2, 3, 4], 1);
            assert.areEqual("0,0,192,127", Array.prototype.join.call(new Uint8Array(holeFirst.buffer, 4, 4), ","), "a hole is the same +NaN as undefined");
            var holeMiddle = new Float32Array(6); holeMiddle.set([1, , 3], 1);
            assert.areEqual("0,0,192,127", Array.prototype.join.call(new Uint8Array(holeMiddle.buffer, 8, 4), ","), "a hole inside a segment");

            // A data property on Array.prototype fills matching holes.
            Object.defineProperty(Array.prototype, 3, { value: 33, writable: true, configurable: true });
            try {
                result = checkSame("hole under an Array.prototype data property", Int32Array, arr, 6, 0);
                assert.areEqual("1,0,3,33,0,6", joinOf(result), "the prototype's data property is read");
            } finally { delete Array.prototype[3]; }
            var restored = new Int32Array(6); restored.set(arr);
            assert.areEqual("1,0,3,0,0,6", joinOf(restored), "prototype restored");

            // An accessor on Array.prototype runs once for each matching hole, in index order.
            // Two traps for this test, both from the specification: with an accessor at index 1
            // on Array.prototype, logging through log.push would itself throw (push sets that
            // index on the log), so the log is a string; and an array created while such an
            // accessor exists never gets its own element at that index (a sloppy store against
            // a setter-less accessor fails silently), so the array is built first.
            var unboxed = nativeIntArray(3000);
            delete unboxed[1];
            var log = "";
            Object.defineProperty(Array.prototype, 4, { get: function () { log += "get 4;"; return 44; }, configurable: true });
            Object.defineProperty(Array.prototype, 1, { get: function () { log += "get 1;"; return 11; }, configurable: true });
            try {
                var t = new Int32Array(6);
                log = ""; t.set(arr);
                assert.areEqual("get 1;get 4;", log, "prototype getters ran once each, in index order");
                assert.areEqual("1,11,3,0,44,6", joinOf(t), "their results are stored");
                // The same through a later offset, and for an unboxed array with a hole.
                t = new Int32Array(3001);
                log = ""; t.set(unboxed, 1);
                assert.areEqual("get 1;", log, "getter for the unboxed array's hole");
                assert.areEqual(11, t[2], "stored at the offset");
                assert.areEqual(4, t[5], "its own element 4 is read, not the prototype's");
                assert.areEqual(2999, t[3000], "its last element");
            } finally { delete Array.prototype[1]; delete Array.prototype[4]; }
        }
    },
    {
        name: "accessor properties on the array itself",
        body: function () {
            var log = [];
            var arr = [1, 2, 3, 4, 5];
            Object.defineProperty(arr, 1, { get: function () { log.push("g1"); return 20; }, configurable: true });
            Object.defineProperty(arr, 3, { get: function () { log.push("g3"); return 40; }, configurable: true });
            // Accessors are copied by reference into the mirror, so both paths call the same functions.
            var mirror = mirrorOf(arr);
            var viaArray = new Int32Array(5), viaMirror = new Int32Array(5);
            log.length = 0; viaArray.set(arr); var logArray = log.join(";");
            log.length = 0; viaMirror.set(mirror); var logMirror = log.join(";");
            assert.areEqual("g1;g3", logArray, "array: each getter ran once, in order");
            assert.areEqual(logArray, logMirror, "the generic path did the same");
            assert.areEqual(bytesOf(viaMirror), bytesOf(viaArray), "same stored bytes");
            assert.areEqual("1,20,3,40,5", joinOf(viaArray), "getter results are stored");

            // A setter-only accessor reads as undefined.
            Object.defineProperty(arr, 2, { set: function () { }, configurable: true });
            assert.areEqual("1,20,0,40,5", joinOf((function () { var t = new Int32Array(5); t.set(arr); return t; })()), "a setter-only accessor reads as undefined");

            // A getter that throws propagates; earlier elements were stored.
            var arr2 = [1, 2, 3, 4];
            Object.defineProperty(arr2, 2, { get: function () { throw new URIError("getter"); } });
            var t2 = new Int32Array([9, 9, 9, 9]);
            assert.throws(function () { t2.set(arr2); }, URIError, "getter exception propagates");
            assert.areEqual("1,2,9,9", joinOf(t2), "elements before it were stored, later ones not");
        }
    },
    {
        name: "objects: ToNumber runs once per element, in order; exceptions propagate",
        body: function () {
            var log = [];
            function tagged(i, v) { return { valueOf: function () { log.push(i); return v; } }; }
            var arr = [tagged(0, 1), 2, tagged(2, 3), tagged(3, 4.7), "5", null, undefined, true];
            var t = new Int32Array(8);
            log.length = 0; t.set(arr);
            assert.areEqual("0,2,3", log.join(","), "valueOf called once per object, in order");
            assert.areEqual("1,2,3,4,5,0,0,1", joinOf(t), "stored");

            var arr2 = [1, 2, { valueOf: function () { throw new RangeError("boom"); } }, 4];
            var t2 = new Int32Array([9, 9, 9, 9]);
            assert.throws(function () { t2.set(arr2); }, RangeError, "a valueOf exception propagates");
            assert.areEqual("1,2,9,9", joinOf(t2), "elements before it were stored, later ones not");

            assert.throws(function () { new Int32Array(1).set([Symbol("s")]); }, TypeError, "Symbol");
            assert.throws(function () { new Int32Array(1).set([1n]); }, TypeError, "BigInt into a numeric typed array");
            // BigInt sources for BigInt destinations never take the fast path.
            var big = new BigInt64Array([9n, 9n]);
            assert.throws(function () { big.set([1, 2]); }, TypeError, "numbers into a BigInt typed array");
            big.set([1n, -2n]);
            assert.areEqual("1,-2", joinOf(big), "BigInts into a BigInt typed array");
            assert.throws(function () { new BigInt64Array([1]); }, TypeError, "constructor: numbers into a BigInt typed array");
            assert.areEqual("3,-4", joinOf(new BigInt64Array([3n, -4n])), "constructor: BigInts");

            // Non-writable and non-configurable elements are simply read.
            var out = new Int32Array(3); out.set(Object.freeze([1, 2, 3]));
            assert.areEqual("1,2,3", joinOf(out), "frozen source");
            var sealed = Object.seal([5, 6]); Object.defineProperty(sealed, 0, { writable: false });
            out = new Int32Array(2); out.set(sealed);
            assert.areEqual("5,6", joinOf(out), "a non-writable element is read");
        }
    },
    {
        name: "user code during the copy changes the source",
        body: function () {
            // Truncating: later indices are holes, so undefined.
            var arr = [1, 2, { valueOf: function () { arr.length = 1; return 7; } }, 4, 5];
            var out = new Int32Array(5); out.set(arr);
            assert.areEqual("1,2,7,0,0", joinOf(out), "source truncated by valueOf");

            // Growing does not extend the copy: the length was captured first.
            var g = [1, 2, { valueOf: function () { g.push(99, 99); return 3; } }, 4];
            out = new Int32Array(4); out.set(g);
            assert.areEqual("1,2,3,4", joinOf(out), "the captured length bounds the copy");

            // Elements replaced ahead of the copy are read with their new values.
            var r = [1, 2, { valueOf: function () { r[3] = 40; r[4] = 50; return 3; } }, 4, 5];
            out = new Int32Array(5); out.set(r);
            assert.areEqual("1,2,3,40,50", joinOf(out), "replaced ahead");

            // An unboxed int array that user code turns into an ordinary array during the copy:
            // a prototype getter on its hole stores an object and a string further along.
            for (var w = 0; w < 3000; w++) { nativeIntArray(16); }
            var native = nativeIntArray(5000);
            delete native[1000];
            Object.defineProperty(Array.prototype, 1000, {
                get: function () {
                    native[3000] = { valueOf: function () { return -1; } };
                    native[1001] = "40";
                    return 1000;
                },
                configurable: true
            });
            try {
                out = new Int32Array(5000); out.set(native);
            } finally { delete Array.prototype[1000]; }
            assert.areEqual(1000, out[1000], "the getter's result");
            assert.areEqual(40, out[1001], "the string stored during the copy");
            assert.areEqual(-1, out[3000], "the object stored during the copy");
            assert.areEqual(0, out[0], "elements before");
            assert.areEqual(4999, out[4999], "elements after");
            assert.areEqual(1002, out[1002], "element right after the changed ones");
        }
    },
    {
        name: "user code during the copy changes the target: detach, shrink, grow",
        body: function () {
            // Detach: the remaining elements are still read and converted, their stores dropped.
            var conversions = 0;
            var buf = new ArrayBuffer(5 * 4), ta = new Int32Array(buf);
            var arr = [1, 2, { valueOf: function () { WScript.SerializeObject(buf, [buf]); return 3; } },
                { valueOf: function () { conversions++; return 4; } }, 5];
            ta.set(arr);
            assert.areEqual(1, conversions, "an element after the detach is still converted (observable)");
            assert.areEqual(0, ta.length, "detached");

            // Shrink a length-tracking view on a resizable buffer: later stores land only within the new length.
            var rab = new ArrayBuffer(8 * 4, { maxByteLength: 64 }), t2 = new Int32Array(rab);
            t2.set([1, 2, { valueOf: function () { rab.resize(16); return 3; } }, 4, 5]);
            assert.areEqual(4, t2.length, "shrunk to 4 elements");
            assert.areEqual("1,2,3,4", joinOf(t2), "elements within the new length were stored, the fifth dropped");

            // Shrink, then grow again, during the copy: the store converted while the view was
            // short is dropped, the next ones land once it is long again. (Expected bytes are
            // what the generic path produced before this change.)
            rab = new ArrayBuffer(8 * 4, { maxByteLength: 64 }); t2 = new Int32Array(rab); t2.fill(7);
            t2.set([1, { valueOf: function () { rab.resize(4); return 2; } }, { valueOf: function () { rab.resize(32); return 3; } }, 4]);
            assert.areEqual(8, t2.length, "8 elements after growing back");
            assert.areEqual("1,0,3,4,0,0,0,0", joinOf(t2), "second store dropped, third and fourth stored");

            // A fixed-length view that is out of range while an element is converted: that store
            // is dropped, and the next ones land when the view is back in range.
            var rab2 = new ArrayBuffer(16, { maxByteLength: 64 }), fixed = new Int32Array(rab2, 0, 4);
            fixed[1] = 8;
            fixed.set([1, { valueOf: function () { rab2.resize(4); return 2; } }, { valueOf: function () { rab2.resize(16); return 3; } }, 4]);
            // A hole whose prototype chain has a Proxy whose handler.get getter runs
            // user JS and returns undefined still makes GetItem return false; the copy
            // must refresh target buffer, bounds, and source segment on resume.
            var pBuf = new ArrayBuffer(16);
            var pTa = new Uint32Array(pBuf);
            var pArr = [1, , 20, 30];
            Object.setPrototypeOf(pArr, new Proxy({}, {
                get: function () { return undefined; },
                get get() { pBuf.transfer(); return undefined; }
            }));
            pTa.set(pArr);
            assert.areEqual(0, pTa.length, "proxy trap getter detaching target does not UAF");

            var pRab = new ArrayBuffer(16, { maxByteLength: 32 });
            var pRabTa = new Uint32Array(pRab);
            var pRabArr = [1, , 0x11111111, 0x22222222];
            Object.setPrototypeOf(pRabArr, new Proxy({}, {
                get get() { pRab.resize(4); return undefined; }
            }));
            pRabTa.set(pRabArr);
            pRab.resize(16);
            assert.areEqual("1,0,0,0", joinOf(pRabTa), "proxy trap getter shrinking rab drops trailing writes");

            var pSegArr = [1, 2, 20, 30];
            delete pSegArr[1];
            var pSegTa = new Int32Array(4);
            Object.setPrototypeOf(pSegArr, new Proxy({}, {
                get get() {
                    pSegArr[2] = 999.5;
                    pSegArr[3] = { valueOf: function () { return 777; } };
                    return undefined;
                }
            }));
            pSegTa.set(pSegArr);
            assert.areEqual("1,0,999,777", joinOf(pSegTa), "proxy trap getter mutating segment refreshes source");
        }
    },
    {
        name: "the constructor copies the same way as set",
        body: function () {
            var arr = [1, 2.9, "3", null, undefined, true, -0, NaN];
            for (var c = 0; c < ctors.length; c++) {
                var viaCtor = new ctors[c](arr), viaSet = new ctors[c](arr.length); viaSet.set(mirrorOf(arr));
                assert.areEqual(bytesOf(viaSet), bytesOf(viaCtor), ctors[c].name + ": constructor and set agree");
            }
            var holes = []; holes[0] = 1; holes[3] = 4;
            assert.areEqual("1,NaN,NaN,4", joinOf(new Float64Array(holes)), "constructor: holes are undefined");
            var big = [];
            for (var i = 0; i < 300000; i++) { big[i] = (i * 7) | 0; }
            var copied = new Int32Array(big);
            assert.areEqual(300000, copied.length, "length");
            assert.areEqual((7000 * 7) | 0, copied[7000], "element past many segment boundaries");
            assert.areEqual((299999 * 7) | 0, copied[299999], "last element");
            var longHoley = []; longHoley[250000] = 5; longHoley.length = 260000;
            var lh = new Int32Array(longHoley);
            assert.areEqual(5, lh[250000], "the far element");
            assert.areEqual(0, lh[0] + lh[259999], "holes are 0");
            // JIT-warmed builders give unboxed arrays; the constructor path handles them too.
            for (var w = 0; w < 3000; w++) { new Int32Array(nativeIntArray(8)); new Float64Array(nativeFloatArray(8)); }
            var ni = new Int32Array(nativeIntArray(4000)), nf = new Float64Array(nativeFloatArray(4000));
            assert.areEqual("0,1,2,3", Array.prototype.join.call(ni.subarray(0, 4), ","), "unboxed int array through the constructor");
            assert.areEqual("0.5,1.5,2.5,3.5", Array.prototype.join.call(nf.subarray(0, 4), ","), "unboxed float array through the constructor");
        }
    },
    {
        name: "values at the edges of every destination conversion match the generic path",
        body: function () {
            var edge = [0, -0, 1, -1, 127, 128, 255, 256, 32767, 32768, 65535, 65536, 2147483647, 2147483648, 4294967295, 4294967296,
                2.5, 1.5, -1.5, -2.5, 254.5, 127.5, 300, -300, 1e300, NaN, Infinity, -Infinity, 5e-324, 1.1754943508222875e-38,
                65504, 65520, 0.1, 1 / 3, Number.MAX_SAFE_INTEGER, -(2 ** 53)];
            for (var c = 0; c < ctors.length; c++) {
                var viaSet = new ctors[c](edge.length); viaSet.set(edge);
                var viaMirror = new ctors[c](edge.length); viaMirror.set(mirrorOf(edge));
                assert.areEqual(bytesOf(viaMirror), bytesOf(viaSet), ctors[c].name + ": edge values");
                assert.areEqual(bytesOf(viaSet), bytesOf(new ctors[c](edge)), ctors[c].name + ": edge values through the constructor");
            }
        }
    }
];

testRunner.runTests(tests, { verbose: WScript.Arguments[0] != "summary" });
