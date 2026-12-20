//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

WScript.LoadScriptFile("..\\UnitTestFramework\\UnitTestFramework.js");

// The Array.prototype.join flat path handles tagged integers and nullish
// elements. Check it, generic fallbacks and the separate typed array path
// against a spec reference:
// a separator between every pair of consecutive elements, holes and
// undefined/null contributing "", and String(element) for everything else.

function referenceJoin(arr, sep) {
    var out = "";
    var n = arr.length;
    for (var i = 0; i < n; i++) {
        if (i > 0) { out += sep; }
        var v = arr[i];
        if (v === undefined || v === null) { continue; }
        out += String(v);
    }
    return out;
}

var s0 = 0x243F6A88 >>> 0, s1 = 0x85A308D3 >>> 0;
function rnd32() {
    var t = (s0 ^ (s0 << 11)) >>> 0;
    s0 = s1;
    s1 = (s1 ^ (s1 >>> 19) ^ (t ^ (t >>> 8))) >>> 0;
    return s1 >>> 0;
}
var ab = new ArrayBuffer(8), f64 = new Float64Array(ab), u32 = new Uint32Array(ab);
function randomDouble() {
    var kind = rnd32() % 10;
    if (kind === 0) { return NaN; }
    if (kind === 1) { return Infinity; }
    if (kind === 2) { return -Infinity; }
    if (kind === 3) { return -0; }
    if (kind === 4) { return 0; }
    u32[0] = rnd32(); u32[1] = rnd32();
    var v = f64[0];
    return (v !== v || v === Infinity || v === -Infinity) ? 0.5 : v;
}
function randomNumber() {
    switch (rnd32() % 8) {
        case 0: return (rnd32() | 0);
        case 1: return rnd32() % 1000;
        case 2: return -(rnd32() % 1000000);
        case 3: return -2147483648;
        case 4: return 2147483647;
        case 5: return Math.floor(randomDouble() * 1e6) + 0.5;
        case 6: return randomDouble();
        default: return (rnd32() % 21 === 0) ? 1e21 : (rnd32() / 4294967296) * 1e10;
    }
}
var fragments = ["a", "bc", "Lorem ipsum dolor sit amet", "\u00e9\u4e2d\ud83d\ude00", "x".repeat(300), "", " line\n", "\t'\"\\"];
function randomString() {
    var s = fragments[rnd32() % fragments.length];
    // Build a compound (rope) string half of the time.
    if (rnd32() & 1) { s = s + fragments[rnd32() % fragments.length]; }
    if (rnd32() & 1) { s = ("#" + s + "!").substring(1, s.length + 1); }
    return s;
}
function randomValue(kind) {
    switch (kind) {
        case 0: return randomNumber();
        case 1: return randomString();
        case 2: return undefined;
        case 3: return null;
        case 4: return true;
        case 5: return { toString: function () { return "obj"; } };
        case 6: return [1, 2];
        default: return randomNumber();
    }
}
var separators = ["", ",", "--", " | ", "sep".repeat(40), "\u4e2d", "\n", "'"];

// "-args summary gc -endargs" (with -CollectGarbage in rlexe.xml) shrinks the
// corpus so that a collection on every allocation still finishes quickly.
var gcMode = WScript.Arguments.length > 1 && WScript.Arguments[1] === "gc";
var ktrials = gcMode ? 60 : 4000;
var kmaxLen = gcMode ? 24 : 200;
var ktypedTrials = gcMode ? 4 : 60;

function checkArray(arr, sep, label) {
    var expected = referenceJoin(arr, sep);
    var actual = arr.join(sep);
    assert.areEqual(expected.length, actual.length, label + " length");
    assert.areEqual(expected, actual, label);
    // Array.prototype.join.call must agree (generic entry point).
    assert.areEqual(expected, Array.prototype.join.call(arr, sep), label + " (Array.prototype.join.call)");
    assert.areEqual("string", typeof actual, label + " typeof");
}

var tests = [
    {
        name: "join of number, string and mixed arrays matches the reference (flat and generic paths)",
        body: function () {
            var checked = 0;
            for (var trial = 0; trial < ktrials; trial++) {
                var n = 3 + (rnd32() % kmaxLen);
                var kinds = rnd32() % 5;
                var arr = [];
                for (var i = 0; i < n; i++) {
                    switch (kinds) {
                        case 0: arr.push(randomNumber()); break;                       // numbers only (int and float arrays)
                        case 1: arr.push(randomString()); break;                       // strings only
                        case 2: arr.push(randomValue(rnd32() % 4)); break;             // numbers, strings, undefined, null
                        case 3: arr.push((rnd32() % 5 === 0) ? undefined : randomNumber()); break;
                        default: arr.push((rnd32() % 4 === 0) ? randomString() : (rnd32() | 0)); break;
                    }
                }
                var sep = separators[rnd32() % separators.length];
                checkArray(arr, sep, "trial " + trial + " kinds " + kinds);
                checked += n;
            }
            assert.areEqual(true, checked > (gcMode ? 500 : 400000), "corpus size " + checked);
        }
    },
    {
        name: "join falls back correctly for holes, accessors, objects and symbols",
        body: function () {
            // Hole with nothing on the prototype chain contributes "".
            checkArray([1, , 3], ",", "trailing-less hole");
            checkArray([, ,], "-", "all holes");
            checkArray([, 1, , 2, , 3], ", ", "leading and inner holes");

            // Data property on Array.prototype is picked up for holes.
            assert.areEqual("a----c", ["a", , "c"].map(function (v) { return v; }).join("--"), "a preserved hole is an empty element between two separators");

            // Data property on Array.prototype is picked up for holes.
            Array.prototype[1] = "P";
            try {
                assert.areEqual("a,P,c", ["a", , "c"].join(","), "prototype data property");
            } finally {
                delete Array.prototype[1];
            }

            // Accessor on the prototype runs exactly once per hole and its value is used.
            var getterCalls = 0;
            Object.defineProperty(Array.prototype, "2", { get: function () { getterCalls++; return "G"; }, configurable: true });
            try {
                assert.areEqual("1,2,G,4", [1, 2, , 4].join(","), "prototype getter value");
                assert.areEqual(1, getterCalls, "prototype getter called once");
            } finally {
                delete Array.prototype[2];
            }

            // Objects stringify through toString exactly once.
            var toStringCalls = 0;
            var obj = { toString: function () { toStringCalls++; return "O"; } };
            assert.areEqual("1,O,3", [1, obj, 3].join(","), "object element");
            assert.areEqual(1, toStringCalls, "toString called once");
            var calls2 = 0;
            var po = { toString: function () { calls2++; return "<" + calls2 + ">"; } };
            assert.areEqual("a,<1>,<2>,b", ["a", po, po, "b"].join(","), "same object twice");
            assert.areEqual(2, calls2, "toString called once per position");

            // Symbol.toPrimitive is honoured (and forces the generic path).
            assert.areEqual("1;2;3", [1, { [Symbol.toPrimitive]: function () { return 2; } }, 3].join(";"), "Symbol.toPrimitive");
            // A symbol element throws TypeError, after earlier elements were stringified.
            assert.throws(function () { [1, "x", Symbol("s")].join(","); }, TypeError, "symbol element throws");

            // Booleans use the generic path.
            assert.areEqual("true,false,1", [true, false, 1].join(","), "booleans");
            // BigInt elements.
            assert.areEqual("1,2,3", [1n, 2n, 3n].join(","), "bigint elements");
        }
    },
    {
        name: "join reads inherited indices with Get only, including after a type change",
        body: function () {
            function check(a, sep, expected, keys) {
                var log = [];
                Object.setPrototypeOf(a, new Proxy({}, {
                    has: function () { throw new Error("unexpected HasProperty"); },
                    get: function (target, key, receiver) {
                        assert.isTrue(receiver === a);
                        log.push(key);
                        return 7;
                    }
                }));
                assert.areEqual(expected, Array.prototype.join.call(a, sep));
                assert.areEqual(keys, log.join());
            }
            check([,], ",", "7", "0");
            check([, ,], "", "77", "0,1");
            check([1.25, , 3.5], ",", "1.25,7,3.5", "1");
            var a = [, 2, , 4];
            Object.setPrototypeOf(a, new Proxy({}, {
                has: function () { throw new Error("unexpected HasProperty"); },
                get: function (t, key) {
                    if (key === "0") {
                        Object.defineProperty(a, 1, { get: function () { return "changed"; } });
                        if (typeof CollectGarbage === "function") { CollectGarbage(); }
                    }
                    return key;
                }
            }));
            assert.areEqual("0,changed,2,4", Array.prototype.join.call(a));
        }
    },
    {
        name: "join handles large arrays, -0, NaN, Infinity and boundary integers",
        body: function () {
            var kbig = gcMode ? 300 : 200000;
            var big = [];
            for (var i = 0; i < kbig; i++) { big.push((i * 7919) | 0); }
            checkArray(big, ",", kbig + " ints");
            checkArray(big, "", kbig + " ints, empty separator");
            var boundary = [1, 2, 3];
            boundary[1] = 2147483647;
            assert.areEqual("1,2147483647,3", boundary.join(","), "int32 outside a 31-bit tag");
            assert.areEqual("1.25,2.5,3.75", [1.25, 2.5, 3.75].join(","), "floating-point fallback");
            var bigStr = [];
            for (i = 0; i < kbig / 3; i++) { bigStr.push("item" + (i % 1000)); }
            checkArray(bigStr, "\n", "strings");

            var specials = [-0, 0, NaN, Infinity, -Infinity, -2147483648, 2147483647, 9007199254740992, 1e21, 5e-324, 1.7976931348623157e308, 0.1, 1 / 3, -1.5];
            checkArray(specials, "|", "special numbers");
            assert.areEqual("0", [-0].join(","), "-0 joins as 0");
            assert.areEqual("NaN,Infinity,-Infinity", [NaN, Infinity, -Infinity].join(","), "NaN and Infinity");
            assert.areEqual("1e+21", [1e21].join(","), "1e21");
        }
    },
    {
        name: "join of typed arrays matches the reference",
        body: function () {
            var ctors = [Int8Array, Uint8Array, Uint8ClampedArray, Int16Array, Uint16Array, Int32Array, Uint32Array, Float32Array, Float64Array];
            for (var c = 0; c < ctors.length; c++) {
                for (var trial = 0; trial < ktypedTrials; trial++) {
                    var n = 3 + (rnd32() % (gcMode ? 30 : 300));
                    var ta = new ctors[c](n);
                    for (var i = 0; i < n; i++) { ta[i] = randomNumber(); }
                    var sep = separators[rnd32() % separators.length];
                    checkArray(ta, sep, ctors[c].name + " trial " + trial);
                }
            }
            var f = new Float64Array([-0, NaN, Infinity, -Infinity, 0.1, 1e300, 5e-324]);
            assert.areEqual("0,NaN,Infinity,-Infinity,0.1,1e+300,5e-324", f.join(","), "Float64Array specials");
            assert.areEqual("44,255", new Uint8Array([300, -1]).join(","), "Uint8Array wraps");
            var rab = new ArrayBuffer(64, { maxByteLength: 128 });
            var tracking = new Int32Array(rab);
            for (var i = 0; i < 16; i++) { tracking[i] = i * 11; }
            checkArray(tracking, "-", "length-tracking view");
        }
    },
    {
        name: "join of array-like objects and short arrays is unchanged",
        body: function () {
            assert.areEqual("", [].join(","), "empty");
            assert.areEqual("1", [1].join(","), "one");
            assert.areEqual("1,2", [1, 2].join(","), "two");
            assert.areEqual("12", [1, 2].join(""), "two, empty separator");
            assert.areEqual("1,,2", [1, undefined, 2].join(","), "undefined in the middle");
            assert.areEqual(",1,", [undefined, 1, null].join(","), "undefined and null around");
            assert.areEqual("a,,b", ["a", , "b"].join(","), "hole in the middle");
            assert.areEqual("1,2", Array.prototype.join.call({ 0: 1, 1: 2, length: 2 }, ","), "array-like");
            assert.areEqual("1,,3", Array.prototype.join.call({ 0: 1, 2: 3, length: 3 }, ","), "array-like with a gap");
            assert.areEqual("1,2,", Array.prototype.join.call({ length: 3, 0: 1, 1: "2", 2: null }, ","), "array-like with null");
            // Length is captured before stringification; a getter that shrinks the array does not change the count.
            var arr = [1, 2, 3, 4];
            Object.defineProperty(arr, "1", { get: function () { arr.length = 1; return "x"; }, configurable: true });
            assert.areEqual("1,x,,", arr.join(","), "length captured before getters");
        }
    },
    {
        name: "join marshals cross-realm strings and array-likes in both directions",
        body: function () {
            if (typeof WScript === "undefined" || typeof WScript.LoadScript !== "function") { return; }
            var other = WScript.LoadScript(
                "var arr = ['one', 'two', 'three']; var two = ['left', 'right']; " +
                "var join = Array.prototype.join; " +
                "var obj = { length: 3, 0: 'alpha', 1: '', 2: 'beta' };", "samethread");
            assert.areEqual("one|two|three", Array.prototype.join.call(other.arr, "|"), "current join on foreign array");
            assert.areEqual("leftright", Array.prototype.join.call(other.two, ""), "current join short foreign array");
            assert.areEqual("alpha||beta", Array.prototype.join.call(other.obj, "|"), "current join foreign array-like");
            assert.areEqual("current1|current2", other.join.call(["current1", "current2"], "|"), "foreign join on current array");
            assert.areEqual("leftright", other.join.call(["left", "right"], ""), "foreign join short current array");
            assert.areEqual("left|right", other.join.call(other.two, "|"), "foreign join on foreign array");
            assert.areEqual("one,two,three", other.join.call(other.arr, ","), "foreign join on foreign array comma");
            var current = [other.arr[0], other.arr[1], "local"];
            assert.areEqual("one|two|local", current.join("|"), "current join with foreign elements");
            if (typeof CollectGarbage === "function") { CollectGarbage(); }
            assert.areEqual("one|two|three", Array.prototype.join.call(other.arr, "|"), "cross-realm join survives GC");
        }
    }
];

testRunner.runTests(tests, { verbose: WScript.Arguments[0] != "summary" });
