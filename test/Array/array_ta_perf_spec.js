//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// Spec, edge-case, GC/barrier, and reentrancy tests for Array and TypedArray perf paths.
// Prints "pass" on success and throws on any mismatch.

var failures = [];
var checks = 0;

function assertEq(label, actual, expected) {
    checks++;
    if (actual !== expected) {
        if (typeof actual === "number" && typeof expected === "number" &&
            actual !== actual && expected !== expected) {
            return;
        }
        failures.push(label + ": got " + String(actual) + ", expected " + String(expected));
    }
}

function assertSameValue(label, actual, expected) {
    checks++;
    if (actual !== expected) {
        if (actual !== actual && expected !== expected) {
            return;
        }
        failures.push(label + ": got " + String(actual) + ", expected " + String(expected));
        return;
    }
    if (actual === 0 && (1 / actual) !== (1 / expected)) {
        failures.push(label + ": signed zero mismatch: got " + (1 / actual) + ", expected " + (1 / expected));
    }
}

function assertThrows(label, fn, ctor) {
    checks++;
    var threw = false;
    try {
        fn();
    } catch (e) {
        threw = true;
        if (ctor && !(e instanceof ctor)) {
            failures.push(label + ": wrong error type " + e);
        }
    }
    if (!threw) {
        failures.push(label + ": expected exception, none thrown");
    }
}

function assertArraySame(label, actual, expected) {
    assertEq(label + ".isArray", Array.isArray(actual), true);
    assertEq(label + ".length", actual.length, expected.length);
    for (var i = 0; i < expected.length; i++) {
        var hasA = i in actual;
        var hasE = i in expected;
        assertEq(label + "[" + i + "] in", hasA, hasE);
        if (hasA && hasE) {
            assertSameValue(label + "[" + i + "]", actual[i], expected[i]);
        }
    }
}

function detachBuffer(ab) {
    if (typeof ArrayBuffer !== "undefined" && ArrayBuffer.prototype &&
        typeof ab === "object" && ab !== null) {
        if (typeof structuredClone === "function") {
            try { structuredClone(ab, { transfer: [ab] }); return true; } catch (e) {}
        }
        if (typeof $ !== "undefined" && typeof $.detachArrayBuffer === "function") {
            $.detachArrayBuffer(ab);
            return true;
        }
        if (typeof WScript !== "undefined" && typeof WScript.DetachArrayBuffer === "function") {
            WScript.DetachArrayBuffer(ab);
            return true;
        }
    }
    return false;
}

// 1. Array.prototype.push / pop JIT & runtime semantics (including int32 overflow warmup)
(function testPushPop() {
    function sumPushPop(iters) {
        var a = [];
        var s = 0;
        for (var i = 0; i < iters; i++) a.push(i);
        for (var i = 0; i < iters; i++) s += a.pop();
        return s;
    }
    // Warm up to overflow int32 sum (> 2^31) and exercise JIT CallI/CallIFixed fast paths.
    var s1 = sumPushPop(70000);
    assertEq("pushPop.sum1", s1, 70000 * 69999 / 2);
    var s2 = sumPushPop(70000);
    assertEq("pushPop.sum2", s2, 70000 * 69999 / 2);

    // Push/pop sentinel -524286 (NativeIntArray::MissingItem), float, object, undefined
    function pushOne(arr, v) { arr.push(v); }
    function popOne(arr) { return arr.pop(); }
    var ni = [1, 2, 3];
    for (var k = 0; k < 200; k++) {
        pushOne(ni, k);
        assertEq("pushPop.warm." + k, popOne(ni), k);
    }
    pushOne(ni, -524286);
    assertEq("pushPop.sentinel", popOne(ni), -524286);
    pushOne(ni, 1.5);
    assertEq("pushPop.float", popOne(ni), 1.5);
    var obj = { tag: 77 };
    pushOne(ni, obj);
    assertEq("pushPop.obj", popOne(ni), obj);
    pushOne(ni, undefined);
    assertEq("pushPop.undef", popOne(ni), undefined);
    assertEq("pushPop.emptyPop", popOne([]), undefined);

    // Holey pop falling through to Array.prototype
    var h = [10, , ];
    h.length = 2;
    Object.defineProperty(Array.prototype, 1, {
        configurable: true,
        get: function () { return 999; }
    });
    try {
        assertEq("pushPop.holeProtoGet", popOne(h), 999);
    } finally {
        delete Array.prototype[1];
    }

    // Frozen / sealed / non-extensible arrays must respect ES2025 invariants after warmup
    var frozen = Object.freeze([1, 2, 3]);
    assertThrows("pushPop.frozenPush", function () { "use strict"; frozen.push(4); }, TypeError);
    assertThrows("pushPop.frozenPop", function () { "use strict"; frozen.pop(); }, TypeError);
    var sealed = Object.seal([1, 2]);
    assertThrows("pushPop.sealedPush", function () { "use strict"; sealed.push(3); }, TypeError);

    // Overriding Array.prototype.push / pop after JIT warmup must be observed
    var patchedArr = [1, 2];
    for (var k = 0; k < 200; k++) {
        pushOne(patchedArr, 3);
        popOne(patchedArr);
    }
    var origPush = Array.prototype.push;
    var origPop = Array.prototype.pop;
    var called = 0;
    Array.prototype.push = function (x) { called += x; return this.length; };
    Array.prototype.pop = function () { called += 1000; return -1; };
    try {
        pushOne(patchedArr, 5);
        assertEq("pushPop.patchedPop", popOne(patchedArr), -1);
        assertEq("pushPop.patchedCalls", called, 1005);
    } finally {
        Array.prototype.push = origPush;
        Array.prototype.pop = origPop;
    }
})();

// 2. Holey & dense forEach (in operator + runtime prototype/mutation checks)
(function testForEach() {
    function runForEach(arr) {
        var sum = 0;
        arr.forEach(function (v, idx) {
            sum += v + idx;
        });
        return sum;
    }

    var holeyInt = new Array(3000);
    for (var i = 0; i < holeyInt.length; i += 3) holeyInt[i] = i;
    var holeyFloat = new Array(3000);
    for (var i = 0; i < holeyFloat.length; i += 3) holeyFloat[i] = i + 0.5;
    var holeyVar = new Array(3000);
    for (var i = 0; i < holeyVar.length; i += 3) holeyVar[i] = (i & 1) ? { v: i } : i;

    for (var w = 0; w < 30; w++) {
        var r1 = runForEach(holeyInt);
        var r2 = runForEach(holeyFloat);
        assertEq("forEach.holeyInt", r1, 2997 * 1000);
        assertEq("forEach.holeyFloat", r2, 2997 * 1000 + 500);
    }

    // Var array holey sum
    var varSeen = 0;
    holeyVar.forEach(function (v) {
        varSeen += (typeof v === "object") ? v.v : v;
    });
    assertEq("forEach.holeyVar", varSeen, 2997 * 500);

    // Sparse tail / multi-segment holey array
    var sparse = [];
    sparse[0] = 1;
    sparse[50000] = 2;
    sparse[50005] = 3;
    var sparseList = [];
    for (var w = 0; w < 100; w++) {
        sparseList.length = 0;
        sparse.forEach(function (v, i) { sparseList.push(i + ":" + v); });
    }
    assertEq("forEach.sparse", sparseList.join(","), "0:1,50000:2,50005:3");

    // Mutate prototype after JIT warmup
    var probe = [1, , 3];
    for (var w = 0; w < 200; w++) runForEach(probe);
    Array.prototype[1] = 20;
    try {
        assertEq("forEach.arrayProtoElem", runForEach(probe), 1 + 0 + 20 + 1 + 3 + 2);
    } finally {
        delete Array.prototype[1];
    }

    Object.prototype[1] = 30;
    try {
        assertEq("forEach.objectProtoElem", runForEach(probe), 1 + 0 + 30 + 1 + 3 + 2);
    } finally {
        delete Object.prototype[1];
    }

    // Object.setPrototypeOf after JIT warmup
    var reproto = [1, , 3];
    for (var w = 0; w < 200; w++) runForEach(reproto);
    Object.setPrototypeOf(reproto, { 1: 40, forEach: Array.prototype.forEach });
    assertEq("forEach.setPrototypeOf", runForEach(reproto), 1 + 0 + 40 + 1 + 3 + 2);

    // Shrinking, growing, and type transition during forEach
    var shrinkArr = [1, 2, 3, 4, 5];
    var visited = [];
    shrinkArr.forEach(function (v, idx) {
        visited.push(v);
        if (idx === 0) shrinkArr.length = 2; // removes indices 2, 3, 4
        if (idx === 1) shrinkArr.push(99, 100, 101, 102); // indices 2,3,4 (< orig len 5) added; index 5 (>= 5) must NOT be visited
    });
    assertEq("forEach.shrinkGrow", visited.join(","), "1,2,99,100,101");

    var shrinkOnly = [1, 2, 3, 4, 5];
    var visitedShrink = [];
    shrinkOnly.forEach(function (v, idx) {
        visitedShrink.push(v);
        if (idx === 0) shrinkOnly.length = 2;
    });
    assertEq("forEach.shrinkOnly", visitedShrink.join(","), "1,2");

    var morphArr = [1, 2, 3, 4];
    var morphSum = 0;
    morphArr.forEach(function (v, idx, a) {
        morphSum += v;
        if (idx === 0) a[1] = 2.5;
        if (idx === 1) a[2] = { x: 3 };
        if (idx === 2) Object.defineProperty(a, 3, { get: function () { return 40; } });
    });
    assertEq("forEach.morph", morphSum, 1 + 2.5 + "[object Object]" + 40);
})();

// 3. Array.prototype.lastIndexOf fast path
(function testLastIndexOf() {
    var ints = [];
    for (var i = 0; i < 1000; i++) ints.push(i);
    assertEq("lastIndexOf.int.absent", ints.lastIndexOf(-1), -1);
    assertEq("lastIndexOf.int.first", ints.lastIndexOf(0), 0);
    assertEq("lastIndexOf.int.last", ints.lastIndexOf(999), 999);
    assertEq("lastIndexOf.int.negFrom", ints.lastIndexOf(500, -100), 500);
    assertEq("lastIndexOf.int.negFromMiss", ints.lastIndexOf(950, -100), -1);
    assertEq("lastIndexOf.int.tooNeg", ints.lastIndexOf(0, -10000), -1);
    assertEq("lastIndexOf.int.negZero", [0].lastIndexOf(-0), 0);

    var floats = [1.5, -0.0, NaN, 2.5, 1.5];
    assertEq("lastIndexOf.float.hit", floats.lastIndexOf(1.5), 4);
    assertEq("lastIndexOf.float.negZero", floats.lastIndexOf(+0), 1);
    assertEq("lastIndexOf.float.NaN", floats.lastIndexOf(NaN), -1);

    // MissingItem sentinel in NativeIntArray vs VarArray
    var withSentinel = [1, -524286, 3];
    assertEq("lastIndexOf.sentinel", withSentinel.lastIndexOf(-524286), 1);

    // Holey array with prototype value
    var holey = [1, , 3];
    Array.prototype[1] = 77;
    try {
        assertEq("lastIndexOf.protoHole", holey.lastIndexOf(77), 1);
    } finally {
        delete Array.prototype[1];
    }

    // Reentrancy via fromIndex valueOf mutating length & elements
    var mut = [10, 20, 30];
    var r = mut.lastIndexOf(30, {
        valueOf: function () {
            mut.length = 1;
            return 2;
        }
    });
    assertEq("lastIndexOf.reentrantFromIndex", r, -1);
})();

// 4. Array.prototype.concat fast path + species / isConcatSpreadable / holes / GC
(function testConcat() {
    var a1 = [1, 2, 3];
    var a2 = [4, 5, 6];
    assertArraySame("concat.intInt", a1.concat(a2), [1, 2, 3, 4, 5, 6]);

    var f1 = [1.5, 2.5];
    assertArraySame("concat.intFloat", a1.concat(f1), [1, 2, 3, 1.5, 2.5]);
    assertArraySame("concat.floatInt", f1.concat(a1), [1.5, 2.5, 1, 2, 3]);

    // Holes + prototype getter
    var h1 = [1, , 3];
    var h2 = [, 5];
    assertArraySame("concat.holes", h1.concat(h2), [1, , 3, , 5]);

    Array.prototype[1] = 888;
    try {
        assertArraySame("concat.protoHole", h1.concat([4]), [1, 888, 3, 4]);
    } finally {
        delete Array.prototype[1];
    }

    // @@isConcatSpreadable
    var nonSpreadable = [7, 8];
    nonSpreadable[Symbol.isConcatSpreadable] = false;
    assertArraySame("concat.nonSpreadable", [1].concat(nonSpreadable), [1, nonSpreadable]);

    var spreadObj = { 0: "a", 2: "c", length: 3 };
    spreadObj[Symbol.isConcatSpreadable] = true;
    var spreadRes = [].concat(spreadObj);
    assertEq("concat.spreadObj.len", spreadRes.length, 3);
    assertEq("concat.spreadObj.0", spreadRes[0], "a");
    assertEq("concat.spreadObj.1", 1 in spreadRes, false);
    assertEq("concat.spreadObj.2", spreadRes[2], "c");

    // @@species subclass
    class MyArr extends Array {}
    var sub = new MyArr(1, 2);
    var subOut = sub.concat([3, 4]);
    assertEq("concat.species", subOut instanceof MyArr, true);
    assertArraySame("concat.speciesEls", subOut, [1, 2, 3, 4]);

    // Getter on element during concat mutating second argument
    var gSrc = [1];
    var second = [10, 20];
    Object.defineProperty(gSrc, 1, {
        get: function () {
            second[0] = 999;
            return 2;
        }
    });
    assertArraySame("concat.getterMut", gSrc.concat(second), [1, 2, 999, 20]);

    // Large concat under GC pressure keeping object graphs alive
    var bigA = [];
    var bigB = [];
    for (var i = 0; i < 600; i++) {
        bigA.push({ idx: i });
        bigB.push({ idx: 1000 + i });
    }
    var joined = bigA.concat(bigB);
    assertEq("concat.gc.len", joined.length, 1200);
    assertEq("concat.gc.0", joined[0].idx, 0);
    assertEq("concat.gc.1199", joined[1199].idx, 1599);
})();

// 5. TypedArray.prototype.set bulk conversion + edge cases
(function testTypedArraySet() {
    var N = 2055; // unaligned tail length + multi-chunk NEON coverage
    var f32 = new Float32Array(N);
    var f64 = new Float64Array(N);
    for (var i = 0; i < N; i++) f32[i] = i * 0.25 - 100.5;
    f64.set(f32);
    for (var i = 0; i < N; i++) {
        assertSameValue("ta.set.f64<-f32[" + i + "]", f64[i], f32[i]);
    }

    var f32Back = new Float32Array(N);
    f32Back.set(f64);
    for (var i = 0; i < N; i++) {
        assertSameValue("ta.set.f32<-f64[" + i + "]", f32Back[i], f32[i]);
    }

    // Float64 -> Int32 / Uint32 / Int16 / Uint8 / Uint8Clamped with NaN, Inf, -0, out-of-range
    var edgeSrc = new Float64Array([
        0, -0, 1.9, -1.9, 2147483647.0, 2147483647.9, 2147483648.0,
        -2147483648.0, -2147483648.9, 4294967295.0, 4294967296.0,
        Infinity, -Infinity, NaN, -NaN
    ]);
    var expectedI32 = [0, 0, 1, -1, 2147483647, 2147483647, -2147483648, -2147483648, -2147483648, -1, 0, 0, 0, 0, 0];
    var i32Out = new Int32Array(edgeSrc.length);
    i32Out.set(edgeSrc);
    for (var i = 0; i < expectedI32.length; i++) {
        assertEq("ta.set.i32Edge[" + i + "]", i32Out[i], expectedI32[i]);
    }

    var largeF64 = new Float64Array(N);
    for (var i = 0; i < N; i++) largeF64[i] = (i % 7 === 0) ? 2147483649.0 : (i - 500) * 1.25;
    var largeI32 = new Int32Array(N);
    largeI32.set(largeF64);
    for (var i = 0; i < N; i++) {
        var exp = (i % 7 === 0) ? -2147483647 : ((i - 500) * 1.25) | 0;
        assertEq("ta.set.largeI32[" + i + "]", largeI32[i], exp);
    }

    var largeU32 = new Uint32Array(N);
    largeU32.set(largeF64);
    for (var i = 0; i < N; i++) {
        var expU = ((i % 7 === 0) ? 2147483649 : (((i - 500) * 1.25) | 0)) >>> 0;
        assertEq("ta.set.largeU32[" + i + "]", largeU32[i], expU);
    }

    // NaN payload preservation/canonicalization across Float32 <-> Float64
    var nanBuf = new ArrayBuffer(16);
    var nanU32 = new Uint32Array(nanBuf);
    var nanF32 = new Float32Array(nanBuf);
    nanU32[0] = 0x7FC01234; // positive NaN with payload
    nanU32[1] = 0xFFC05678; // negative NaN with payload
    nanU32[2] = 0x80000000; // -0.0
    nanU32[3] = 0x3F800000; // 1.0
    var nanF64 = new Float64Array(4);
    nanF64.set(nanF32);
    assertEq("ta.set.nan0", isNaN(nanF64[0]), true);
    assertEq("ta.set.nan1", isNaN(nanF64[1]), true);
    assertSameValue("ta.set.negZero", nanF64[2], -0.0);
    assertSameValue("ta.set.one", nanF64[3], 1.0);

    // Overlapping same-buffer set in both directions
    var overlapBuf = new ArrayBuffer(64);
    var overlapF32 = new Float32Array(overlapBuf, 0, 8);
    var overlapF64 = new Float64Array(overlapBuf, 8, 6);
    for (var i = 0; i < 8; i++) overlapF32[i] = i + 1;
    overlapF64.set(overlapF32.subarray(0, 6));
    for (var i = 0; i < 6; i++) assertEq("ta.set.overlap[" + i + "]", overlapF64[i], i + 1);

    // OOB RangeError & Detached buffer TypeError
    assertThrows("ta.set.oob", function () { new Int32Array(2).set(new Int32Array(3)); }, RangeError);
    var dBuf = new ArrayBuffer(16);
    var dDst = new Int32Array(dBuf);
    if (detachBuffer(dBuf)) {
        assertThrows("ta.set.detachedDst", function () { dDst.set([1, 2]); }, TypeError);
        var dSrc = new Float64Array(dBuf);
        assertThrows("ta.set.detachedSrc", function () { new Int32Array(2).set(dSrc); }, TypeError);
    }

    if (typeof SharedArrayBuffer !== "undefined") {
        var sab = new SharedArrayBuffer(32);
        var sF32 = new Float32Array(sab);
        for (var i = 0; i < sF32.length; i++) sF32[i] = i + 0.5;
        var outSab = new Float64Array(sF32.length);
        outSab.set(sF32);
        for (var i = 0; i < sF32.length; i++) assertEq("ta.set.sab[" + i + "]", outSab[i], i + 0.5);
    }
})();

// 6. TypedArray.prototype.sort (radix/counting/NaN/-0.0 invariants)
(function testTypedArraySort() {
    // Int32 large radix sort
    var i32 = new Int32Array(1200);
    for (var i = 0; i < i32.length; i++) {
        i32[i] = ((i * 1103515245 + 12345) | 0);
    }
    i32[0] = -2147483648;
    i32[1] = 2147483647;
    i32[2] = -1;
    i32[3] = 0;
    i32.sort();
    assertEq("ta.sort.i32.min", i32[0], -2147483648);
    assertEq("ta.sort.i32.max", i32[i32.length - 1], 2147483647);
    for (var i = 1; i < i32.length; i++) {
        if (i32[i - 1] > i32[i]) {
            failures.push("ta.sort.i32 order at " + i + ": " + i32[i - 1] + " > " + i32[i]);
            break;
        }
    }
    checks++;

    // Int8/Uint8/Uint8Clamped/Uint32 sorts
    var u8 = new Uint8Array(300);
    for (var i = 0; i < u8.length; i++) u8[i] = (299 - i) & 255;
    u8.sort();
    for (var i = 1; i < u8.length; i++) {
        if (u8[i - 1] > u8[i]) { failures.push("ta.sort.u8 order at " + i); break; }
    }
    checks++;

    var i8 = new Int8Array(300);
    for (var i = 0; i < i8.length; i++) i8[i] = ((i * 73) & 255) - 128;
    i8.sort();
    for (var i = 1; i < i8.length; i++) {
        if (i8[i - 1] > i8[i]) { failures.push("ta.sort.i8 order at " + i); break; }
    }
    checks++;

    // Float64 / Float32 -0.0 < +0.0 and NaN at end
    var f64 = new Float64Array(100);
    for (var i = 0; i < f64.length; i++) f64[i] = (i % 2 === 0 ? -1 : 1) * (100 - i);
    f64[5] = NaN;
    f64[10] = +0.0;
    f64[15] = -0.0;
    f64[20] = -Infinity;
    f64[25] = Infinity;
    f64[30] = -NaN;
    f64[35] = +0.0;
    f64[40] = -0.0;
    f64.sort();
    assertEq("ta.sort.f64.negInf", f64[0], -Infinity);
    assertEq("ta.sort.f64.posInf", f64[f64.length - 3], Infinity);
    assertEq("ta.sort.f64.nan1", isNaN(f64[f64.length - 2]), true);
    assertEq("ta.sort.f64.nan2", isNaN(f64[f64.length - 1]), true);
    var zeroIdx = [];
    for (var i = 0; i < f64.length; i++) {
        if (f64[i] === 0) zeroIdx.push(1 / f64[i]);
    }
    assertEq("ta.sort.f64.zeros", zeroIdx.join(","), "-Infinity,-Infinity,Infinity,Infinity");

    var f32 = new Float32Array([+0.0, NaN, -0.0, -1.5, 2.5, -Infinity, Infinity, -NaN, -0.0, +0.0]);
    f32.sort();
    assertEq("ta.sort.f32[0]", f32[0], -Infinity);
    assertEq("ta.sort.f32[1]", f32[1], -1.5);
    assertSameValue("ta.sort.f32[2]", f32[2], -0.0);
    assertSameValue("ta.sort.f32[3]", f32[3], -0.0);
    assertSameValue("ta.sort.f32[4]", f32[4], +0.0);
    assertSameValue("ta.sort.f32[5]", f32[5], +0.0);
    assertEq("ta.sort.f32[6]", f32[6], 2.5);
    assertEq("ta.sort.f32[7]", f32[7], Infinity);
    assertEq("ta.sort.f32[8]", isNaN(f32[8]), true);
    assertEq("ta.sort.f32[9]", isNaN(f32[9]), true);

    // Custom comparator path still respected
    var custom = new Int32Array([1, 2, 3, 4]);
    custom.sort(function (a, b) { return b - a; });
    assertEq("ta.sort.custom", Array.prototype.join.call(custom, ","), "4,3,2,1");

    // SharedArrayBuffer sort snapshot coverage
    if (typeof SharedArrayBuffer !== "undefined") {
        var sabI32 = new Int32Array(new SharedArrayBuffer(512));
        for (var i = 0; i < sabI32.length; i++) sabI32[i] = ((sabI32.length - i) * ((i & 1) ? -1 : 1));
        sabI32.sort();
        for (var i = 1; i < sabI32.length; i++) {
            if (sabI32[i - 1] > sabI32[i]) { failures.push("ta.sort.sabI32 order at " + i); break; }
        }
        checks++;

        var sabF64 = new Float64Array(new SharedArrayBuffer(1024));
        for (var i = 0; i < sabF64.length; i++) sabF64[i] = (sabF64.length - i) * ((i & 1) ? -0.5 : 0.5);
        sabF64[3] = NaN;
        sabF64[7] = -0.0;
        sabF64[9] = +0.0;
        sabF64.sort();
        assertEq("ta.sort.sabF64.nanEnd", isNaN(sabF64[sabF64.length - 1]), true);
        var sabZeroIdx = [];
        for (var i = 0; i < sabF64.length - 1; i++) {
            if (sabF64[i] === 0) sabZeroIdx.push(1 / sabF64[i]);
        }
        assertEq("ta.sort.sabF64.zeros", sabZeroIdx.join(","), "-Infinity,Infinity");
    }
})();

if (failures.length > 0) {
    throw new Error(failures.length + " of " + checks + " checks failed:\n" + failures.join("\n"));
}
print("pass");
