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

// 1. TypedArray.from dense & holey JavascriptArray sources.
(function testFromJavascriptArrays() {
    // CopyOnAccess literal.
    var taCoa = Int32Array.from([1, 2, 3, -524286]);
    assertEq(taCoa.length, 4, "coa len");
    assertEq(taCoa[3], -524286, "coa[3]");

    // Dense NativeIntArray -> Int8 / Uint8Clamped / Int32 / Float64 / Float16.
    var ints = [];
    for (var i = 0; i < 150; i++) ints.push(i - 20);
    var u8c = Uint8ClampedArray.from(ints);
    assertEq(u8c.length, 150, "u8c len");
    assertEq(u8c[0], 0, "u8c clamped low");
    assertEq(u8c[20], 0, "u8c zero");
    assertEq(u8c[149], 129, "u8c[149]");

    var f16 = Float16Array.from(ints);
    assertEq(f16[0], -20, "f16[0]");
    assertEq(f16[149], 129, "f16[149]");

    // Dense NativeFloatArray -> Int32Array / Float64Array.
    var flts = [1.9, -2.9, NaN, Infinity, -0];
    var i32 = Int32Array.from(flts);
    assertEq(i32[0], 1, "i32 trunc");
    assertEq(i32[1], -2, "i32 neg trunc");
    assertEq(i32[2], 0, "i32 NaN -> 0");
    assertEq(i32[3], 0, "i32 Inf -> 0");
    assertEq(i32[4], 0, "i32 -0 -> 0");

    var f64 = Float64Array.from(flts);
    assertSameValue(f64[2], NaN, "f64 NaN");
    assertSameValue(f64[4], -0, "f64 -0");

    // Holey arrays -> 0 for int, NaN for float, TypeError for BigInt64Array.
    var holey = [, 42, , -7, ,];
    var hi32 = Int32Array.from(holey);
    assertEq(hi32.join(","), "0,42,0,-7,0", "holey Int32Array");

    var hf32 = Float32Array.from(holey);
    assertSameValue(hf32[0], NaN, "holey Float32Array[0]");
    assertEq(hf32[1], 42, "holey Float32Array[1]");
    assertSameValue(hf32[2], NaN, "holey Float32Array[2]");

    var hf16 = Float16Array.from(holey);
    assertSameValue(hf16[0], NaN, "holey Float16Array[0]");
    assertEq(hf16[1], 42, "holey Float16Array[1]");

    assertThrowsTypeError(function () { BigInt64Array.from(holey); }, "holey BigInt64Array throws");
    assertThrowsTypeError(function () { BigInt64Array.from([1, 2]); }, "number -> BigInt64Array throws");
    assertThrowsTypeError(function () { Int32Array.from([1n, 2n]); }, "BigInt -> Int32Array throws");
    assertThrowsTypeError(function () { Int32Array.from([Symbol("x")]); }, "Symbol -> Int32Array throws");

    // BigInt64Array from dense BigInt array and numeric string array.
    var bi = BigInt64Array.from([10n, -20n, "30"]);
    assertEq(bi[0], 10n, "BigInt64Array[0]");
    assertEq(bi[1], -20n, "BigInt64Array[1]");
    assertEq(bi[2], 30n, "BigInt64Array[2]");
})();

// 2. TypedArray.from TypedArray sources (including BigInt & detached/OOB).
(function testFromTypedArrays() {
    var srcI32 = new Int32Array([-1, 0, 300]);
    var dstU8c = Uint8ClampedArray.from(srcI32);
    assertEq(dstU8c.join(","), "0,0,255", "Uint8ClampedArray.from(Int32Array)");

    var dstF64 = Float64Array.from(srcI32);
    assertEq(dstF64.join(","), "-1,0,300", "Float64Array.from(Int32Array)");

    var srcB64 = new BigInt64Array([-1n, 5n]);
    var dstBU64 = BigUint64Array.from(srcB64);
    assertEq(dstBU64[0], 18446744073709551615n, "BigUint64Array.from(BigInt64Array)[0]");
    assertEq(dstBU64[1], 5n, "BigUint64Array.from(BigInt64Array)[1]");

    assertThrowsTypeError(function () { BigInt64Array.from(srcI32); }, "BigInt64Array.from(Int32Array) throws");
    assertThrowsTypeError(function () { Int32Array.from(srcB64); }, "Int32Array.from(BigInt64Array) throws");

    var det = new Int32Array(4);
    det.buffer.transfer();
    assertThrowsTypeError(function () { Int32Array.from(det); }, "Int32Array.from(detached) throws");

    var rab = new ArrayBuffer(16, { maxByteLength: 32 });
    var oob = new Int32Array(rab, 8, 2);
    rab.resize(4);
    assertThrowsTypeError(function () { Int32Array.from(oob); }, "Int32Array.from(oob) throws");
})();

// 3. Reentrancy, iterator overrides, object coercion snapshotting, prototype getters, custom ctor.
(function testGuardsAndSnapshot() {
    // Object element valueOf mutating later elements must NOT be seen (IteratorToList snapshot).
    var src = [
        { valueOf: function () { src[2] = 999; src.length = 1; return 10; } },
        20,
        30
    ];
    var res = Int32Array.from(src);
    assertEq(res.join(","), "10,20,30", "object valueOf mutation isolated by snapshot");

    // Same for BigInt64Array with object valueOf.
    var bsrc = [
        { valueOf: function () { bsrc[1] = 999n; return 5n; } },
        6n
    ];
    var bres = BigInt64Array.from(bsrc);
    assertEq(bres[0] === 5n && bres[1] === 6n, true, "BigInt object valueOf isolated by snapshot");

    // Custom constructor mutating source array inside ctor must NOT affect captured values.
    var src2 = [1, 2, 3];
    var customCtor = function (len) {
        src2[1] = 888;
        return new Int32Array(len);
    };
    var res2 = Int32Array.from.call(customCtor, src2);
    assertEq(res2.join(","), "1,2,3", "custom ctor mutation isolated");

    // Prototype getter on hole index.
    try {
        Object.defineProperty(Array.prototype, 1, {
            configurable: true,
            get: function () { return 55; }
        });
        assertEq(Int32Array.from([1, , 3]).join(","), "1,55,3", "proto getter on hole");
    } finally {
        delete Array.prototype[1];
    }

    // Overridden %ArrayIteratorPrototype%.next.
    var iterProto = Object.getPrototypeOf([][Symbol.iterator]());
    var origNext = iterProto.next;
    try {
        var nextCalls = 0;
        iterProto.next = function () {
            nextCalls++;
            return origNext.call(this);
        };
        assertEq(Int32Array.from([7, 8]).join(","), "7,8", "iterProto.next override");
        assertEq(nextCalls, 3, "iterProto.next call count");
    } finally {
        iterProto.next = origNext;
    }

    // Own [Symbol.iterator] getter mutating source.
    var mutArr = [1, 2, 3];
    Object.defineProperty(mutArr, Symbol.iterator, {
        configurable: true,
        get: function () {
            mutArr.length = 2;
            mutArr[0] = 42;
            return Array.prototype[Symbol.iterator];
        }
    });
    assertEq(Int32Array.from(mutArr).join(","), "42,2", "getter mutates source");

    // Reentrant mapFn shrinking source / detaching target.
    var mapSrc = [1, 2, 3];
    var mapRes = Int32Array.from(mapSrc, function (v, k) {
        if (k === 0) mapSrc[1] = 777;
        return v + 10;
    });
    assertEq(mapRes.join(","), "11,12,13", "mapFn mutation after IteratorToList");

    // Reentrant mapFn detaching a TypedArray source buffer after IteratorToList.
    var taSrc = new Int32Array([4, 5, 6]);
    var taMapRes = Int32Array.from(taSrc, function (v, k) {
        if (k === 0) taSrc.buffer.transfer();
        return v * 2;
    });
    assertEq(taMapRes.join(","), "8,10,12", "mapFn detaching TypedArray source after IteratorToList");

    // Non-iterable array converted to ES5Array via defineProperty inside mapFn.
    var es5Src = [1, 2, 3];
    es5Src[Symbol.iterator] = undefined;
    var es5Res = Uint8Array.from(es5Src, function (v, k) {
        if (k === 0) Object.defineProperty(es5Src, 1, { configurable: true, get: function () { return 99; } });
        return v;
    });
    assertEq(es5Res.join(","), "1,99,3", "ES5Array getter observed during TypedArray.from");

    // Throwing mapFn on iterable path exercises GuestArenaScratch RAII release.
    for (var i = 0; i < 16; i++) {
        var threw = false;
        try {
            Uint8Array.from([1, 2, 3], function () { throw new Error("boom"); });
        } catch (e) {
            threw = true;
        }
        assertEq(threw, true, "throwing iterable mapFn propagates");
    }
    for (var j = 0; j < 16; j++) {
        var threwFilter = false;
        try {
            new Uint8Array(64).filter(function () { throw new Error("filter boom"); });
        } catch (e) {
            threwFilter = true;
        }
        assertEq(threwFilter, true, "throwing filter callback propagates");
    }
})();
print("pass");
