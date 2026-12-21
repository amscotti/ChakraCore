//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

function assertEq(actual, expected, msg) {
    if (actual !== expected) {
        throw new Error(msg + ": expected " + String(expected) + ", got " + String(actual));
    }
}

function assertSameValue(actual, expected, msg) {
    if (!Object.is(actual, expected)) {
        throw new Error(msg + ": expected " + String(expected) + ", got " + String(actual));
    }
}

function assertThrowsTypeError(fn, msg) {
    try {
        fn();
    } catch (e) {
        if (!(e instanceof TypeError)) {
            throw new Error(msg + ": expected TypeError, got " + e.name + ": " + e.message);
        }
        return;
    }
    throw new Error(msg + ": expected TypeError, did not throw");
}

// 1. Dense JavascriptArray / NativeIntArray / NativeFloatArray / CopyOnAccess.
(function testDenseArrays() {
    var empty = Array.from([]);
    assertEq(Array.isArray(empty), true, "empty isArray");
    assertEq(empty.length, 0, "empty length");

    // CopyOnAccess literal array.
    var coa = Array.from([10, 20, 30]);
    assertEq(coa.length, 3, "coa length");
    assertEq(coa[0], 10, "coa[0]");
    assertEq(coa[2], 30, "coa[2]");
    coa[0] = 99;
    assertEq(coa[0], 99, "coa copy independent");

    // Inline (<= 64) and out-of-line (> 64) NativeIntArray.
    for (var n of [1, 64, 65, 256]) {
        var ints = new Array(n);
        for (var i = 0; i < n; i++) ints[i] = i - 10;
        var out = Array.from(ints);
        assertEq(out.length, n, "ints len " + n);
        assertEq(out[0], -10, "ints[0] " + n);
        assertEq(out[n - 1], n - 11, "ints[last] " + n);
        assertEq(out !== ints, true, "ints fresh array " + n);
    }

    // NativeFloatArray with -0, NaN, Infinity.
    var flts = [1.5, -0, NaN, Infinity, -Infinity];
    var fltsOut = Array.from(flts);
    assertEq(fltsOut.length, 5, "flts len");
    assertEq(fltsOut[0], 1.5, "flts[0]");
    assertSameValue(fltsOut[1], -0, "flts[1] -0");
    assertSameValue(fltsOut[2], NaN, "flts[2] NaN");
    assertEq(fltsOut[3], Infinity, "flts[3]");
    assertEq(fltsOut[4], -Infinity, "flts[4]");

    // Var array (strings, objects, undefined, null).
    var mixed = ["a", { k: 1 }, undefined, null, true, 42];
    var mixedOut = Array.from(mixed);
    assertEq(mixedOut.length, 6, "mixed len");
    assertEq(mixedOut[0], "a", "mixed[0]");
    assertEq(mixedOut[1], mixed[1], "mixed[1] identity");
    assertEq(2 in mixedOut && mixedOut[2] === undefined, true, "mixed[2] undefined");
    assertEq(mixedOut[3], null, "mixed[3]");
    assertEq(mixedOut[4], true, "mixed[4]");
    assertEq(mixedOut[5], 42, "mixed[5]");
})();

// 2. Holey arrays convert holes to own undefined properties.
(function testHoleyArrays() {
    var holey = [1, , 3, ,];
    var res = Array.from(holey);
    assertEq(res.length, 4, "holey len");
    assertEq(res[0], 1, "holey[0]");
    assertEq(1 in res, true, "holey[1] must be own property");
    assertEq(res[1], undefined, "holey[1] undefined");
    assertEq(res[2], 3, "holey[2]");
    assertEq(3 in res, true, "holey[3] must be own property");
    assertEq(res[3], undefined, "holey[3] undefined");

    var sparse = new Array(200);
    sparse[0] = 7;
    sparse[120] = 8.5;
    sparse[199] = "end";
    var sparseOut = Array.from(sparse);
    assertEq(sparseOut.length, 200, "sparse len");
    assertEq(sparseOut[0], 7, "sparse[0]");
    assertEq(50 in sparseOut && sparseOut[50] === undefined, true, "sparse[50]");
    assertEq(sparseOut[120], 8.5, "sparse[120]");
    assertEq(sparseOut[199], "end", "sparse[199]");
})();

// 3. TypedArray sources (including IntMissingItemPattern -524286, Float16, BigInt64, detached/OOB).
(function testTypedArrays() {
    var i8 = new Int8Array([-128, 0, 127]);
    assertEq(Array.from(i8).join(","), "-128,0,127", "Int8Array");

    var u8c = new Uint8ClampedArray([0, 255]);
    assertEq(Array.from(u8c).join(","), "0,255", "Uint8ClampedArray");

    // -524286 == 0xFFF80002 (IntMissingItemPattern); must NOT become a hole!
    var i32 = new Int32Array([0, -524286, 2147483647, -2147483648]);
    var i32Out = Array.from(i32);
    assertEq(i32Out.length, 4, "i32 len");
    assertEq(1 in i32Out, true, "i32[1] not a hole");
    assertEq(i32Out[1], -524286, "i32[1] == -524286");
    assertEq(i32Out[2], 2147483647, "i32[2]");
    assertEq(i32Out[3], -2147483648, "i32[3]");

    var u32 = new Uint32Array([0, 0x80000000, 0xffffffff]);
    assertEq(Array.from(u32).join(","), "0,2147483648,4294967295", "Uint32Array");

    var f16 = new Float16Array([1.5, -0, NaN]);
    var f16Out = Array.from(f16);
    assertEq(f16Out[0], 1.5, "f16[0]");
    assertSameValue(f16Out[1], -0, "f16[1] -0");
    assertSameValue(f16Out[2], NaN, "f16[2] NaN");

    var f64 = new Float64Array([3.25, -0, NaN]);
    var f64Out = Array.from(f64);
    assertEq(f64Out[0], 3.25, "f64[0]");
    assertSameValue(f64Out[1], -0, "f64[1] -0");
    assertSameValue(f64Out[2], NaN, "f64[2] NaN");

    var b64 = new BigInt64Array([-9007199254740993n, 0n, 9007199254740993n]);
    var b64Out = Array.from(b64);
    assertEq(b64Out.length, 3, "BigInt64Array len");
    assertEq(b64Out[0], -9007199254740993n, "BigInt64Array[0]");
    assertEq(b64Out[2], 9007199254740993n, "BigInt64Array[2]");

    var bu64 = new BigUint64Array([0n, 18446744073709551615n]);
    assertEq(Array.from(bu64)[1], 18446744073709551615n, "BigUint64Array[1]");

    // Detached and OOB TypedArray must throw TypeError.
    var det = new Int32Array(4);
    det.buffer.transfer();
    assertThrowsTypeError(function () { Array.from(det); }, "detached TypedArray");

    var rab = new ArrayBuffer(16, { maxByteLength: 32 });
    var oob = new Int32Array(rab, 8, 2);
    rab.resize(4);
    assertThrowsTypeError(function () { Array.from(oob); }, "OOB TypedArray");
})();

// 4. Guards: overridden iterators, %ArrayIteratorPrototype%.next, proto getters, subclasses, reentrant mapFn.
(function testGuardsAndEdgeCases() {
    // Own [Symbol.iterator] getter mutating array before iteration.
    var mutArr = [1, 2, 3];
    Object.defineProperty(mutArr, Symbol.iterator, {
        configurable: true,
        get: function () {
            mutArr.length = 2;
            mutArr[0] = 77;
            return Array.prototype[Symbol.iterator];
        }
    });
    assertEq(Array.from(mutArr).join(","), "77,2", "getter mutates source");

    // Overridden Array.prototype[Symbol.iterator].
    var origArrayIter = Array.prototype[Symbol.iterator];
    try {
        Array.prototype[Symbol.iterator] = function () {
            var i = 0;
            return {
                next: function () {
                    return i < 2 ? { value: (i++) + 100, done: false } : { done: true };
                }
            };
        };
        assertEq(Array.from([1, 2, 3]).join(","), "100,101", "Array.prototype[@@iterator] override");
    } finally {
        Array.prototype[Symbol.iterator] = origArrayIter;
    }

    // Overridden %ArrayIteratorPrototype%.next.
    var iterProto = Object.getPrototypeOf([][Symbol.iterator]());
    var origNext = iterProto.next;
    try {
        var calls = 0;
        iterProto.next = function () {
            calls++;
            return origNext.call(this);
        };
        assertEq(Array.from([4, 5]).join(","), "4,5", "iterProto.next override values");
        assertEq(calls, 3, "iterProto.next override call count");
    } finally {
        iterProto.next = origNext;
    }

    // Prototype getter on hole index must fire.
    try {
        var getterCalls = 0;
        Object.defineProperty(Array.prototype, 1, {
            configurable: true,
            get: function () {
                getterCalls++;
                return "proto1";
            }
        });
        var holeRes = Array.from([10, , 30]);
        assertEq(getterCalls, 1, "Array.prototype[1] getter called");
        assertEq(holeRes.join(","), "10,proto1,30", "Array.prototype[1] getter value");
    } finally {
        delete Array.prototype[1];
    }

    // Object.prototype[2] on holey array.
    try {
        Object.defineProperty(Object.prototype, 2, {
            configurable: true,
            get: function () { return "obj2"; }
        });
        assertEq(Array.from([1, 2, , 4]).join(","), "1,2,obj2,4", "Object.prototype[2] getter");
    } finally {
        delete Object.prototype[2];
    }

    // Subclass / custom constructor and non-constructor this.
    function MyCtor() { this.custom = true; }
    var sub = Array.from.call(MyCtor, [1, 2]);
    assertEq(sub.custom, true, "custom ctor flag");
    assertEq(sub.length, 2, "custom ctor length");
    assertEq(sub[0] === 1 && sub[1] === 2, true, "custom ctor items");

    var plainThis = Array.from.call(undefined, [5, 6]);
    assertEq(Array.isArray(plainThis) && plainThis.join(",") === "5,6", true, "undefined this");

    // Array-like fallback when [Symbol.iterator] is undefined.
    var noIter = [9, 8];
    noIter[Symbol.iterator] = undefined;
    assertEq(Array.from(noIter).join(","), "9,8", "array-like fallback");

    // Reentrant mapFn shrinking source.
    var shrink = [1, 2, 3, 4];
    var mapped = Array.from(shrink, function (v, idx) {
        if (idx === 1) shrink.length = 2;
        return v * 10;
    });
    assertEq(mapped.join(","), "10,20", "reentrant mapFn shrink");

    // Non-iterable array converted to ES5Array via defineProperty inside mapFn.
    var es5Src = [1, 2, 3];
    es5Src[Symbol.iterator] = undefined;
    var es5Mapped = Array.from(es5Src, function (v, idx) {
        if (idx === 0) Object.defineProperty(es5Src, 1, { configurable: true, get: function () { return 99; } });
        return v;
    });
    assertEq(es5Mapped.join(","), "1,99,3", "ES5Array getter observed during Array.from");
})();
print("pass");
