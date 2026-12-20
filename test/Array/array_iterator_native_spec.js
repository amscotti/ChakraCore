//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

function assertEq(actual, expected, msg) {
    if (actual !== expected) {
        throw new Error(msg + ": expected " + String(expected) + ", got " + String(actual));
    }
}

function assertDeepEq(actual, expected, msg) {
    var a = JSON.stringify(actual);
    var b = JSON.stringify(expected);
    if (a !== b) {
        throw new Error(msg + ": expected " + b + ", got " + a);
    }
}

function assertThrowsTypeError(fn, msg, expectedSubstr) {
    try {
        fn();
    } catch (e) {
        if (!(e instanceof TypeError)) {
            throw new Error(msg + ": expected TypeError, got " + e.name + ": " + e.message);
        }
        if (expectedSubstr !== undefined && String(e.message).indexOf(expectedSubstr) === -1) {
            throw new Error(msg + ": expected message containing '" + expectedSubstr + "', got '" + e.message + "'");
        }
        return;
    }
    throw new Error(msg + ": expected TypeError, did not throw");
}

// 1. Own internal slots check (ES2025 23.1.5.2.1 %ArrayIteratorPrototype%.next).
(function testOwnSlots() {
    for (var iter of [[0].values(), [0].keys(), [0].entries(), new Int32Array([0]).values()]) {
        var derived = Object.create(iter);
        assertThrowsTypeError(function () { derived.next(); }, "Object.create(iter).next()", "Array Iterator");
        var proxyIter = new Proxy(iter, {});
        assertThrowsTypeError(function () { proxyIter.next(); }, "new Proxy(iter, {}).next()", "Array Iterator");
    }
    var proto = Object.getPrototypeOf([].values());
    assertThrowsTypeError(function () { proto.next.call(Object.create(proto)); }, "Object.create(proto)");
    assertThrowsTypeError(function () { proto.next.call({}); }, "{}");
    assertThrowsTypeError(function () { proto.next.call(null); }, "null");
    assertThrowsTypeError(function () { proto.next.call(undefined); }, "undefined");
    assertThrowsTypeError(function () { proto.next.call(42); }, "number");

    // Changing prototype of a genuine iterator keeps its own internal slots valid.
    var reProto = [7, 8].values();
    Object.setPrototypeOf(reProto, {});
    assertDeepEq(proto.next.call(reProto), { value: 7, done: false }, "re-prototyped iter step 0");
    assertDeepEq(proto.next.call(reProto), { value: 8, done: false }, "re-prototyped iter step 1");
    assertDeepEq(proto.next.call(reProto), { value: undefined, done: true }, "re-prototyped iter done");
})();

// 2. Intrinsic identity, descriptors, non-constructability.
(function testIntrinsics() {
    assertEq(Array.prototype.values, Array.prototype[Symbol.iterator], "values === @@iterator");
    var proto = Object.getPrototypeOf([].values());
    assertEq(Object.getPrototypeOf([].keys()), proto, "keys prototype");
    assertEq(Object.getPrototypeOf([].entries()), proto, "entries prototype");
    assertEq(Object.getPrototypeOf(new Int32Array(1).values()), proto, "TypedArray values prototype");
    assertEq(proto[Symbol.toStringTag], "Array Iterator", "@@toStringTag");
    assertEq(proto.next.name, "next", "next.name");
    assertEq(proto.next.length, 0, "next.length");
    for (var fn of [Array.prototype.keys, Array.prototype.values, Array.prototype.entries, proto.next]) {
        assertThrowsTypeError(function () { new fn(); }, "new " + fn.name);
        assertThrowsTypeError(function () { Reflect.construct(fn, []); }, "Reflect.construct target " + fn.name);
    }
})();

// 3. Sparse arrays, prototype getters, shrinking/growing length, ES5 arrays, CopyOnAccess.
(function testArrayMutationAndSparse() {
    // CopyOnAccess literal array.
    assertDeepEq([...[10, 20, 30].values()], [10, 20, 30], "CopyOnAccess values");
    assertDeepEq([...[10, 20, 30].keys()], [0, 1, 2], "CopyOnAccess keys");
    assertDeepEq([...[10, 20, 30].entries()], [[0, 10], [1, 20], [2, 30]], "CopyOnAccess entries");

    // Sparse array with prototype getter mutating length.
    var protoDesc = Object.getOwnPropertyDescriptor(Array.prototype, 1);
    try {
        var sparse = [1, , 3, 4];
        Object.defineProperty(Array.prototype, 1, {
            configurable: true,
            get: function () {
                this.length = 2;
                return 99;
            }
        });
        assertDeepEq([...sparse], [1, 99], "sparse proto getter shrinks length");
    } finally {
        if (protoDesc) {
            Object.defineProperty(Array.prototype, 1, protoDesc);
        } else {
            delete Array.prototype[1];
        }
    }

    // Exhausted iterator stays done even if array grows later.
    var grow = [1];
    var it = grow.values();
    assertDeepEq(it.next(), { value: 1, done: false }, "grow step 0");
    assertDeepEq(it.next(), { value: undefined, done: true }, "grow exhausted");
    grow.push(2, 3);
    assertDeepEq(it.next(), { value: undefined, done: true }, "grow stays exhausted");

    // ES5Array (own accessor property).
    var es5 = [1, 2];
    Object.defineProperty(es5, 0, {
        get: function () { return 42; }
    });
    assertDeepEq([...es5.entries()], [[0, 42], [1, 2]], "ES5Array entries");

    // Array-like object with >2^32 length.
    var huge = { length: 4294967298, 0: "a", 1: "b" };
    var hugeIt = Array.prototype.entries.call(huge);
    assertDeepEq(hugeIt.next(), { value: [0, "a"], done: false }, "huge step 0");
    assertDeepEq(hugeIt.next(), { value: [1, "b"], done: false }, "huge step 1");
    assertDeepEq(hugeIt.next(), { value: [2, undefined], done: false }, "huge step 2");
})();

// 4. TypedArray RAB/GSAB resize, out-of-bounds, and detached ArrayBuffer.
(function testTypedArrayAndBuffers() {
    var ab = new ArrayBuffer(8, { maxByteLength: 16 });
    var fixed = new Int32Array(ab, 0, 2);
    fixed[0] = 10;
    fixed[1] = 20;
    var it = fixed.values();
    assertDeepEq(it.next(), { value: 10, done: false }, "RAB fixed step 0");
    ab.resize(4);
    assertThrowsTypeError(function () { it.next(); }, "RAB fixed OOB next throws");
    ab.resize(8);
    assertDeepEq(it.next(), { value: 0, done: false }, "RAB fixed back in bounds resumes");
    assertDeepEq(it.next(), { value: undefined, done: true }, "RAB fixed done");

    var tracking = new Int32Array(ab);
    var it2 = tracking.values();
    assertDeepEq(it2.next(), { value: 10, done: false }, "RAB tracking step 0");
    ab.resize(4);
    assertDeepEq(it2.next(), { value: undefined, done: true }, "RAB tracking shrunk past index");
    ab.resize(8);
    assertDeepEq(it2.next(), { value: undefined, done: true }, "RAB tracking stays exhausted");

    // Detached via Array.prototype.values.call(ta) and transfer().
    if (typeof ArrayBuffer.prototype.transfer === "function") {
        var ab2 = new ArrayBuffer(8);
        var ta2 = new Int32Array(ab2);
        var it3 = Array.prototype.values.call(ta2);
        ab2.transfer();
        assertThrowsTypeError(function () { it3.next(); }, "detached TypedArray next throws");
    }

    // BigInt64Array.
    var bta = new BigInt64Array([1n, -2n]);
    var bit = bta.values();
    assertEq(bit.next().value, 1n, "BigInt64Array step 0");
    assertEq(bit.next().value, -2n, "BigInt64Array step 1");
    assertEq(bit.next().done, true, "BigInt64Array done");
})();

// 5. Cross-realm Array and BigInt64Array iteration.
(function testCrossRealm() {
    var other = WScript.LoadScript(
        "var arr = [7, 8];\n" +
        "var ta = new Int32Array([9, 10]);\n" +
        "var bta = new BigInt64Array([11n, 12n]);\n",
        "samethread"
    );
    assertDeepEq([...Array.prototype.values.call(other.arr)], [7, 8], "cross-realm Array");
    assertDeepEq([...Array.prototype.values.call(other.ta)], [9, 10], "cross-realm Int32Array");
    var proto = Object.getPrototypeOf([].values());
    var otherIter = other.arr.values();
    assertDeepEq(proto.next.call(otherIter), { value: 7, done: false }, "cross-realm next.call step 0");
    assertDeepEq(proto.next.call(otherIter), { value: 8, done: false }, "cross-realm next.call step 1");
    assertDeepEq(proto.next.call(otherIter), { value: undefined, done: true }, "cross-realm next.call done");
    var crossBig = [...Array.prototype.values.call(other.bta)];
    assertEq(crossBig.length, 2, "cross-realm BigInt64Array length");
    assertEq(crossBig[0], 11n, "cross-realm BigInt64Array[0]");
    assertEq(crossBig[1], 12n, "cross-realm BigInt64Array[1]");
})();

// 6. Warmed JIT loop + GC pressure + completed iterator releases iterable.
(function testWarmedAndGC() {
    function sumArray(a) {
        var s = 0;
        for (var v of a) {
            s += v;
        }
        return s;
    }
    var arr = [1, 2, 3, 4, 5];
    var total = 0;
    for (var i = 0; i < 500; i++) {
        total += sumArray(arr);
    }
    assertEq(total, 7500, "warmed for-of sum");

    if (typeof CollectGarbage === "function") {
        // GC before the first step keeps the iterable rooted in the iterator.
        var beforeFirst = (function () {
            var temp = [11, 22];
            return temp.entries();
        })();
        CollectGarbage();
        assertDeepEq(beforeFirst.next(), { value: [0, 11], done: false }, "GC before first step 0");
        assertDeepEq(beforeFirst.next(), { value: [1, 22], done: false }, "GC before first step 1");

        // Independent iterators over the same array keep separate positions.
        var shared = [31, 32, 33];
        var first = shared.values();
        var second = shared.values();
        assertDeepEq(first.next(), { value: 31, done: false }, "independent first step 0");
        assertDeepEq(second.next(), { value: 31, done: false }, "independent second step 0");
        assertDeepEq(first.next(), { value: 32, done: false }, "independent first step 1");
        assertDeepEq(second.next(), { value: 32, done: false }, "independent second step 1");

        // GC mid-iteration keeps live iterable alive and valid.
        var midIter = (function () {
            var temp = [10, 20, 30];
            return temp.values();
        })();
        assertDeepEq(midIter.next(), { value: 10, done: false }, "GC mid-iter step 0");
        CollectGarbage();
        assertDeepEq(midIter.next(), { value: 20, done: false }, "GC mid-iter step 1");
        assertDeepEq(midIter.next(), { value: 30, done: false }, "GC mid-iter step 2");
        assertDeepEq(midIter.next(), { value: undefined, done: true }, "GC mid-iter done");
        CollectGarbage();
        assertDeepEq(midIter.next(), { value: undefined, done: true }, "GC exhausted stays done");
    }
    print("pass");
})();
