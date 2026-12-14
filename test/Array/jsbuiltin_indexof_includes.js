//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

function assertEq(actual, expected, msg) {
    if (actual !== expected) {
        throw new Error(msg + ": expected " + String(expected) + ", got " + String(actual));
    }
}

function assertThrowsTypeError(fn, msg) {
    var threw = false;
    try {
        fn();
    } catch (e) {
        if (!(e instanceof TypeError)) {
            throw new Error(msg + ": expected TypeError, got " + String(e));
        }
        threw = true;
    }
    if (!threw) {
        throw new Error(msg + ": expected TypeError, did not throw");
    }
}

// 1. Function metadata & non-constructability.
(function testFunctionShape() {
    assertEq(Array.prototype.indexOf.length, 1, "indexOf.length");
    assertEq(Array.prototype.indexOf.name, "indexOf", "indexOf.name");
    assertEq(Array.prototype.includes.length, 1, "includes.length");
    assertEq(Array.prototype.includes.name, "includes", "includes.name");

    assertThrowsTypeError(function () { new Array.prototype.indexOf(); }, "new indexOf");
    assertThrowsTypeError(function () { new Array.prototype.includes(); }, "new includes");
    assertThrowsTypeError(function () { Reflect.construct(Array.prototype.indexOf, []); }, "Reflect.construct indexOf");
    assertThrowsTypeError(function () { Reflect.construct(Array.prototype.includes, []); }, "Reflect.construct includes");
})();

// 2. Receiver ToObject, null/undefined throw before fromIndex, and len === 0 short-circuit.
(function testReceiverAndShortCircuit() {
    var badFrom = { valueOf: function () { throw new Error("should not coerce"); } };
    assertThrowsTypeError(function () { Array.prototype.indexOf.call(null, 1, badFrom); }, "null this indexOf");
    assertThrowsTypeError(function () { Array.prototype.indexOf.call(undefined, 1, badFrom); }, "undefined this indexOf");
    assertThrowsTypeError(function () { Array.prototype.includes.call(null, 1, badFrom); }, "null this includes");
    assertThrowsTypeError(function () { Array.prototype.includes.call(undefined, 1, badFrom); }, "undefined this includes");

    assertEq([].indexOf(1, badFrom), -1, "empty indexOf short-circuits");
    assertEq([].includes(1, badFrom), false, "empty includes short-circuits");

    var longStr = "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
    assertEq(Array.prototype.indexOf.call(longStr, "Z"), 61, "string primitive indexOf");
    assertEq(Array.prototype.indexOf.call(longStr, "?"), -1, "string primitive indexOf absent");
    assertEq(Array.prototype.includes.call(longStr, "Z"), true, "string primitive includes");
    assertEq(Array.prototype.includes.call(longStr, "?"), false, "string primitive includes absent");
    assertEq(Array.prototype.indexOf.call(12345, 1), -1, "number primitive indexOf");
    assertEq(Array.prototype.includes.call(true, undefined), false, "boolean primitive includes");
})();

// 3. Large (> 32) holey, dense, float, sparse, and 2^31+ arrays.
(function testLargeHoleyAndDense() {
    var denseInts = new Array(100);
    for (var i = 0; i < 100; i++) denseInts[i] = i * 2;
    assertEq(denseInts.indexOf(0), 0, "denseInts indexOf 0");
    assertEq(denseInts.indexOf(198), 99, "denseInts indexOf 198");
    assertEq(denseInts.indexOf(3), -1, "denseInts indexOf absent");
    assertEq(denseInts.includes(198), true, "denseInts includes 198");
    assertEq(denseInts.includes(3), false, "denseInts includes absent");
    assertEq(denseInts.includes(undefined), false, "denseInts includes undefined");

    var holeyInts = new Array(120);
    for (var j = 0; j < 120; j += 3) holeyInts[j] = j;
    assertEq(holeyInts.indexOf(0), 0, "holeyInts indexOf 0");
    assertEq(holeyInts.indexOf(117), 117, "holeyInts indexOf 117");
    assertEq(holeyInts.indexOf(117, 118), -1, "holeyInts indexOf past");
    assertEq(holeyInts.indexOf(117, -3), 117, "holeyInts indexOf negative fromIndex");
    assertEq(holeyInts.indexOf(-524286), -1, "holeyInts indexOf IntMissingItemPattern");
    assertEq(holeyInts.includes(-524286), false, "holeyInts includes IntMissingItemPattern");
    assertEq(holeyInts.indexOf(undefined), -1, "holeyInts indexOf undefined");
    assertEq(holeyInts.includes(undefined), true, "holeyInts includes undefined");
    assertEq(holeyInts.includes(117), true, "holeyInts includes 117");
    assertEq(holeyInts.includes(1.5), false, "holeyInts includes 1.5");

    var holeyFloats = new Array(100);
    holeyFloats[10] = 1.5;
    holeyFloats[50] = -0;
    holeyFloats[90] = NaN;
    assertEq(holeyFloats.indexOf(0), 50, "holeyFloats indexOf(0) matches -0");
    assertEq(holeyFloats.indexOf(NaN), -1, "holeyFloats indexOf(NaN)");
    assertEq(holeyFloats.includes(NaN), true, "holeyFloats includes(NaN)");
    assertEq(holeyFloats.includes(0), true, "holeyFloats includes(0)");
    assertEq(holeyFloats.includes(undefined), true, "holeyFloats includes(undefined)");

    var holeyFloatNoNaN = new Array(80);
    holeyFloatNoNaN[40] = 2.25;
    assertEq(holeyFloatNoNaN.includes(NaN), false, "holeyFloatNoNaN includes(NaN)");

    var sparse = [];
    for (var s = 0; s < 100; s++) sparse[s * 1000] = "s" + s;
    assertEq(sparse.indexOf("s99"), 99000, "sparse indexOf");
    assertEq(sparse.indexOf("nope"), -1, "sparse indexOf absent");
    assertEq(sparse.indexOf(undefined), -1, "sparse indexOf undefined");
    assertEq(sparse.includes("s99"), true, "sparse includes");
    assertEq(sparse.includes("nope"), false, "sparse includes absent");
    assertEq(sparse.includes(undefined), true, "sparse includes undefined");
    sparse[50005] = undefined;
    assertEq(sparse.indexOf(undefined), 50005, "sparse explicit undefined");

    var big = [];
    big[0x80000000] = "hi";
    assertEq(big.indexOf("hi", 0x80000000), 0x80000000, "big indexOf >= 2^31");
    assertEq(big.includes("hi", 0x80000000), true, "big includes >= 2^31");
    assertEq(big.includes(undefined, 0x7FFFFFF0), true, "big includes hole >= 2^31");
})();

// 4. fromIndex coercion mutations (length shrink, ES5 conversion, hole creation, proto mutation).
(function testFromIndexMutations() {
    // Dense array shrunk during fromIndex coercion.
    var d1 = new Array(80);
    for (var i = 0; i < 80; i++) d1[i] = i;
    assertEq(d1.indexOf(75, {
        valueOf: function () { d1.length = 10; return 0; }
    }), -1, "dense shrunk indexOf");

    var d2 = new Array(80);
    for (var j = 0; j < 80; j++) d2[j] = j;
    assertEq(d2.includes(undefined, {
        valueOf: function () { d2.length = 10; return 0; }
    }), true, "dense shrunk includes(undefined) sees trailing holes up to captured len");

    // Holey array shrunk during fromIndex coercion with proto property in truncated tail.
    try {
        Array.prototype[60] = 4242;
        var h1 = new Array(80);
        h1[5] = 1;
        assertEq(h1.indexOf(4242, {
            valueOf: function () { h1.length = 10; return 0; }
        }), 60, "holey shrunk sees Array.prototype[60]");
    } finally {
        delete Array.prototype[60];
    }

    // fromIndex converts array to ES5Array.
    var m1 = new Array(80);
    m1[0] = 1;
    assertEq(m1.indexOf(999, {
        valueOf: function () {
            Object.defineProperty(m1, 55, { configurable: true, get: function () { return 999; } });
            return 0;
        }
    }), 55, "fromIndex converts to ES5Array indexOf");

    var m2 = new Array(80);
    m2[0] = 1;
    assertEq(m2.includes(888, {
        valueOf: function () {
            Object.defineProperty(m2, 55, { configurable: true, get: function () { return 888; } });
            return 0;
        }
    }), true, "fromIndex converts to ES5Array includes");

    // fromIndex installs prototype getter on hole.
    try {
        var h2 = new Array(80);
        h2[0] = 1;
        assertEq(h2.includes(555, {
            valueOf: function () {
                Object.defineProperty(Array.prototype, 65, { configurable: true, get: function () { return 555; } });
                return 0;
            }
        }), true, "fromIndex installs proto getter includes");
    } finally {
        delete Array.prototype[65];
    }
})();

// 5. Prototype indexed properties/getters on holes (length > 32) and non-Array array-likes.
(function testPrototypeAndArrayLike() {
    try {
        var getterCalls = 0;
        Object.defineProperty(Array.prototype, 50, {
            configurable: true,
            get: function () {
                getterCalls++;
                return "proto50";
            }
        });
        var arr = new Array(80);
        arr[0] = "start";
        assertEq(arr.indexOf("proto50"), 50, "large holey indexOf hits proto getter");
        assertEq(getterCalls, 1, "getter called once on indexOf");
        assertEq(arr.includes("proto50"), true, "large holey includes hits proto getter");
        assertEq(getterCalls, 2, "getter called once on includes");
    } finally {
        delete Array.prototype[50];
    }

    // Object.prototype indexed property on hole.
    try {
        Object.prototype[70] = "objProto70";
        var arr2 = new Array(80);
        arr2[1] = "x";
        assertEq(arr2.indexOf("objProto70"), 70, "Object.prototype[70] indexOf");
        assertEq(arr2.includes("objProto70"), true, "Object.prototype[70] includes");
    } finally {
        delete Object.prototype[70];
    }

    // Array-like object with length getter (called once) & fromIndex (coerced once).
    var lenReads = 0;
    var fromReads = 0;
    var arrayLike = {
        0: "a",
        60: "target",
        get length() { lenReads++; return 80; }
    };
    var fromObj = { valueOf: function () { fromReads++; return 10; } };
    assertEq(Array.prototype.indexOf.call(arrayLike, "target", fromObj), 60, "arrayLike indexOf");
    assertEq(lenReads, 1, "arrayLike indexOf reads length once");
    assertEq(fromReads, 1, "arrayLike indexOf coerces fromIndex once");
    assertEq(Array.prototype.includes.call(arrayLike, "target", fromObj), true, "arrayLike includes");
    assertEq(lenReads, 2, "arrayLike includes reads length once");
    assertEq(fromReads, 2, "arrayLike includes coerces fromIndex once");

    // TypedArray via Array.prototype.{indexOf,includes}.call.
    var ta = new Int32Array(80);
    ta[65] = 12345;
    assertEq(Array.prototype.indexOf.call(ta, 12345), 65, "TypedArray via Array.prototype.indexOf");
    assertEq(Array.prototype.includes.call(ta, 12345), true, "TypedArray via Array.prototype.includes");

    // Proxy around array: length trap called once, has/get traps respected.
    var proxyLenGets = 0;
    var proxyHasCount = 0;
    var underlying = new Array(50);
    underlying[45] = "found";
    var p = new Proxy(underlying, {
        get: function (t, prop, r) {
            if (prop === "length") proxyLenGets++;
            return Reflect.get(t, prop, r);
        },
        has: function (t, prop) {
            proxyHasCount++;
            return Reflect.has(t, prop);
        }
    });
    assertEq(Array.prototype.indexOf.call(p, "found"), 45, "Proxy indexOf");
    assertEq(proxyLenGets, 1, "Proxy indexOf gets length once");
    assertEq(proxyHasCount, 46, "Proxy indexOf invokes has trap 46 times");
    assertEq(Array.prototype.includes.call(p, "found"), true, "Proxy includes");
    assertEq(proxyLenGets, 2, "Proxy includes gets length once");
})();

// 6. Cross-realm holey array fallback & correctness.
(function testCrossRealm() {
    if (typeof WScript !== "undefined" && typeof WScript.LoadScript === "function") {
        var other = WScript.LoadScript("var a = new Array(80); a[70] = 777; a;", "samethread");
        assertEq(Array.prototype.indexOf.call(other.a, 777), 70, "cross-realm holey indexOf");
        assertEq(Array.prototype.includes.call(other.a, 777), true, "cross-realm holey includes");
        assertEq(Array.prototype.includes.call(other.a, undefined), true, "cross-realm holey includes(undefined)");
        assertEq(Array.prototype.indexOf.call(other.a, undefined), -1, "cross-realm holey indexOf(undefined)");
    }
})();

print("pass");
