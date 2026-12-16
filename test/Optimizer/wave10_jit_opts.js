//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// Regression & bailout tests for Wave 10 JIT backend optimizations:
// 1. OP_ImportCall / OP_ImportCallWithOptions lowering in top-level, inlined, loop-body, and async functions
// 2. Negative-zero (-0) elimination vs preservation across BrTrue_A / BrFalse_A (||, &&, ?:, if)
// 3. Preemptive rejit & bound-check / array-access / polymorphic type-check bailout convergence

function assertSame(actual, expected, msg) {
    if (!Object.is(actual, expected)) {
        throw new Error(msg + ": expected " + String(expected) + ", got " + String(actual));
    }
}

// ============================================================================
// 1. OP_ImportCall / OP_ImportCallWithOptions JIT lowering & inlining
// ============================================================================

function importNoOptsInlinee(spec) {
    return import(spec);
}

function importWithOptsInlinee(spec, opts) {
    return import(spec, opts);
}

function callerInlinedImports(spec, opts) {
    var p1 = importNoOptsInlinee(spec);
    var p2 = importWithOptsInlinee(spec, opts);
    return [p1, p2];
}

async function asyncImportWithOptions(spec, opts) {
    return import(spec, opts);
}

function loopImportWithOptions(count, spec, opts) {
    var last = null;
    for (var i = 0; i < count; i++) {
        last = importWithOptsInlinee(spec, opts);
    }
    return last;
}

function directLoopImport(count, spec, opts) {
    var lastNoOpts = null;
    var lastWithOpts = null;
    for (var i = 0; i < count; i++) {
        lastNoOpts = import(spec);
        lastWithOpts = import(spec, opts);
    }
    return [lastNoOpts, lastWithOpts];
}

async function directLoopAsyncImport(count, spec, opts) {
    var last = null;
    for (var i = 0; i < count; i++) {
        last = import(spec, opts);
    }
    return last;
}

var asyncResults = [];
var pendingChecks = [];
var badOpts = { with: 123 };
var throwingOpts = {
    get with() {
        throw new RangeError("options-with-getter");
    }
};

// Warm up and JIT compile direct, inlined, async, and loop-body import() calls.
for (var i = 0; i < 600; i++) {
    var pair = callerInlinedImports("./wave10_nonexistent_" + (i & 3) + ".mjs", { with: { type: "json" } });
    if (!(pair[0] instanceof Promise) || !(pair[1] instanceof Promise)) {
        throw new Error("Expected Promise from inlined import()");
    }
    // Suppress unhandled rejection while verifying rejection semantics on last iteration.
    if (i === 599) {
        pendingChecks.push(pair[0].catch(function (e) { asyncResults.push("noopts-rejected:" + (e instanceof Error)); }));
        pendingChecks.push(pair[1].catch(function (e) { asyncResults.push("withopts-rejected:" + (e instanceof Error)); }));
    } else {
        pair[0].catch(function () {});
        pair[1].catch(function () {});
    }

    var pBad = importWithOptsInlinee("./wave10_nonexistent.json", badOpts);
    pendingChecks.push(pBad.then(
        function () { asyncResults.push("badOpts-resolved"); },
        function (e) { if (!(e instanceof TypeError)) asyncResults.push("badOpts-wrong-err:" + e); }
    ));

    var pThrow = importWithOptsInlinee("./wave10_nonexistent.json", throwingOpts);
    pendingChecks.push(pThrow.then(
        function () { asyncResults.push("throwingOpts-resolved"); },
        function (e) { if (!(e instanceof RangeError)) asyncResults.push("throwingOpts-wrong-err:" + e); }
    ));
}

var loopPromise = loopImportWithOptions(600, "./wave10_loop_nonexistent.json", { with: { type: "json" } });
pendingChecks.push(loopPromise.catch(function (e) { asyncResults.push("loop-rejected:" + (e instanceof Error)); }));

pendingChecks.push(
    asyncImportWithOptions("./wave10_async_nonexistent.json", { with: { type: "json" } })
        .catch(function (e) { asyncResults.push("async-rejected:" + (e instanceof Error)); })
);

var directLoopPair = directLoopImport(600, "./wave10_direct_loop.json", { with: { type: "json" } });
pendingChecks.push(directLoopPair[0].catch(function (e) { asyncResults.push("directloop-noopts-rejected:" + (e instanceof Error)); }));
pendingChecks.push(directLoopPair[1].catch(function (e) { asyncResults.push("directloop-withopts-rejected:" + (e instanceof Error)); }));

pendingChecks.push(
    directLoopAsyncImport(600, "./wave10_direct_loop_async.json", { with: { type: "json" } })
        .catch(function (e) { asyncResults.push("directloop-async-rejected:" + (e instanceof Error)); })
);

// ============================================================================
// 2. Negative-zero (-0) elimination vs preservation across branches
// ============================================================================

function roundOrFallback(x) {
    return Math.round(x) || 32;
}

function roundAndFallback(x) {
    return (Math.round(x) && 7) || 32;
}

function roundIfElse(x) {
    var r = Math.round(x);
    if (r) {
        return r;
    }
    return 32;
}

function roundTernary(x) {
    var r = Math.round(x);
    return r ? r : 32;
}

function floorOrFallback(x) {
    return Math.floor(x) || 32;
}

function mulNegZeroOrFallback(x) {
    return (x * -1) || 32;
}

// These functions DO observe -0 on the zero path and MUST preserve -0!
function roundZeroObservedInFalseBranch(x) {
    var r = Math.round(x);
    if (!r) {
        return 1 / r;
    }
    return r;
}

function roundZeroObservedBeforeOr(x) {
    var r = Math.round(x);
    var inv = 1 / r;
    return r || inv;
}

function roundZeroObservedEqCheck(x) {
    var r = Math.round(x);
    return (r === 0) ? (1 / r) : r;
}

function floorZeroObserved(x) {
    var r = Math.floor(x);
    if (!r) {
        return 1 / r;
    }
    return r;
}

function ceilZeroObserved(x) {
    var r = Math.ceil(x);
    if (!r) {
        return 1 / r;
    }
    return r;
}

function mulNegZeroObserved(x) {
    var r = x * -1;
    if (!r) {
        return 1 / r;
    }
    return r;
}

function subZeroOrFallback(a, b) {
    return (a - b) || 32;
}

function subZeroObserved(a, b) {
    var r = a - b;
    if (!r) {
        return 1 / r;
    }
    return r;
}

// Warmup with positive inputs first to trigger int32 specialization of Math.round/floor/ceil/mul/sub.
for (var w = 0; w < 600; w++) {
    var v = (w % 7) + 0.25;
    assertSame(roundOrFallback(v), (w % 7) === 0 ? 32 : (w % 7), "warm roundOrFallback");
    assertSame(roundAndFallback(v), (w % 7) === 0 ? 32 : 7, "warm roundAndFallback");
    assertSame(roundIfElse(v), (w % 7) === 0 ? 32 : (w % 7), "warm roundIfElse");
    assertSame(roundTernary(v), (w % 7) === 0 ? 32 : (w % 7), "warm roundTernary");
    assertSame(floorOrFallback(v), (w % 7) === 0 ? 32 : (w % 7), "warm floorOrFallback");
    assertSame(mulNegZeroOrFallback((w % 5) + 1), -((w % 5) + 1), "warm mulNegZeroOrFallback");
    assertSame(roundZeroObservedInFalseBranch(v), (w % 7) === 0 ? Infinity : (w % 7), "warm roundZeroObservedInFalseBranch");
    assertSame(roundZeroObservedBeforeOr(v), (w % 7) === 0 ? Infinity : (w % 7), "warm roundZeroObservedBeforeOr");
    assertSame(roundZeroObservedEqCheck(v), (w % 7) === 0 ? Infinity : (w % 7), "warm roundZeroObservedEqCheck");
    assertSame(floorZeroObserved(v), (w % 7) === 0 ? Infinity : (w % 7), "warm floorZeroObserved");
    assertSame(ceilZeroObserved((w % 7) === 0 ? 0 : (w % 7) - 0.5), (w % 7) === 0 ? Infinity : (w % 7), "warm ceilZeroObserved");
    assertSame(mulNegZeroObserved((w % 5) + 1), -((w % 5) + 1), "warm mulNegZeroObserved");
    assertSame(subZeroOrFallback((w % 5) + 1, 0), (w % 5) + 1, "warm subZeroOrFallback");
    assertSame(subZeroObserved((w % 5) + 1, 0), (w % 5) + 1, "warm subZeroObserved");
}

// Now feed -0 producers repeatedly through JITted code.
for (var r = 0; r < 300; r++) {
    assertSame(roundOrFallback(-0.25), 32, "roundOrFallback(-0.25)");
    assertSame(roundOrFallback(-0.5), 32, "roundOrFallback(-0.5)");
    assertSame(roundOrFallback(-0), 32, "roundOrFallback(-0)");
    assertSame(roundOrFallback(0.25), 32, "roundOrFallback(0.25)");
    assertSame(roundOrFallback(0.75), 1, "roundOrFallback(0.75)");
    assertSame(roundOrFallback(-1.5), -1, "roundOrFallback(-1.5)");
    assertSame(roundOrFallback(NaN), 32, "roundOrFallback(NaN)");
    assertSame(roundOrFallback(Infinity), Infinity, "roundOrFallback(Infinity)");
    assertSame(roundOrFallback(2147483647.5), 2147483648, "roundOrFallback(INT32_MAX+0.5)");

    assertSame(roundAndFallback(-0.25), 32, "roundAndFallback(-0.25)");
    assertSame(roundAndFallback(1.2), 7, "roundAndFallback(1.2)");

    assertSame(roundIfElse(-0.25), 32, "roundIfElse(-0.25)");
    assertSame(roundIfElse(2.2), 2, "roundIfElse(2.2)");

    assertSame(roundTernary(-0.25), 32, "roundTernary(-0.25)");
    assertSame(roundTernary(-2.2), -2, "roundTernary(-2.2)");

    assertSame(floorOrFallback(-0.0), 32, "floorOrFallback(-0)");
    assertSame(floorOrFallback(0.9), 32, "floorOrFallback(0.9)");
    assertSame(floorOrFallback(-0.1), -1, "floorOrFallback(-0.1)");

    assertSame(mulNegZeroOrFallback(0), 32, "mulNegZeroOrFallback(0)");
    assertSame(mulNegZeroOrFallback(-0), 32, "mulNegZeroOrFallback(-0)");
    assertSame(mulNegZeroOrFallback(3), -3, "mulNegZeroOrFallback(3)");

    assertSame(roundZeroObservedInFalseBranch(-0.25), -Infinity, "roundZeroObservedInFalseBranch(-0.25)");
    assertSame(roundZeroObservedInFalseBranch(-0.5), -Infinity, "roundZeroObservedInFalseBranch(-0.5)");
    assertSame(roundZeroObservedInFalseBranch(-0), -Infinity, "roundZeroObservedInFalseBranch(-0)");
    assertSame(roundZeroObservedInFalseBranch(0.25), Infinity, "roundZeroObservedInFalseBranch(0.25)");

    assertSame(roundZeroObservedBeforeOr(-0.25), -Infinity, "roundZeroObservedBeforeOr(-0.25)");
    assertSame(roundZeroObservedBeforeOr(0.25), Infinity, "roundZeroObservedBeforeOr(0.25)");

    assertSame(roundZeroObservedEqCheck(-0.25), -Infinity, "roundZeroObservedEqCheck(-0.25)");
    assertSame(roundZeroObservedEqCheck(0.25), Infinity, "roundZeroObservedEqCheck(0.25)");

    assertSame(floorZeroObserved(-0), -Infinity, "floorZeroObserved(-0)");
    assertSame(floorZeroObserved(0.25), Infinity, "floorZeroObserved(0.25)");

    assertSame(ceilZeroObserved(-0.25), -Infinity, "ceilZeroObserved(-0.25)");
    assertSame(ceilZeroObserved(-0), -Infinity, "ceilZeroObserved(-0)");

    assertSame(mulNegZeroObserved(0), -Infinity, "mulNegZeroObserved(0)");
    assertSame(mulNegZeroObserved(-0), Infinity, "mulNegZeroObserved(-0)");

    assertSame(subZeroOrFallback(-0, 0), 32, "subZeroOrFallback(-0, 0)");
    assertSame(subZeroObserved(-0, 0), -Infinity, "subZeroObserved(-0, 0)");
    assertSame(subZeroObserved(0, 0), Infinity, "subZeroObserved(0, 0)");
}

// ============================================================================
// 3. Preemptive rejit, bound-check hoisting, array access, & polymorphic shapes
// ============================================================================

function writePacketFields(pkt, v0, v1, v2, v3) {
    var a = pkt.payload;
    var n = 4;
    for (var i = 0; i < n; i++) {
        a[i] = (i === 0) ? v0 : (i === 1) ? v1 : (i === 2) ? v2 : v3;
    }
    return a.length;
}

var bigPkt = { payload: new Array(8) };
for (var i = 0; i < 600; i++) {
    assertSame(writePacketFields(bigPkt, i, i + 1, i + 2, i + 3), 8, "warm writePacketFields");
}
// Trigger BailOutOnFailedHoistedBoundCheck repeatedly via short/empty arrays.
for (var i = 0; i < 200; i++) {
    var shortPkt = { payload: new Array(i & 3) };
    assertSame(writePacketFields(shortPkt, 10, 20, 30, 40), 4, "short writePacketFields");
    assertSame(shortPkt.payload[0], 10, "shortPkt[0]");
    assertSame(shortPkt.payload[3], 40, "shortPkt[3]");
}

function readNeighbor(arr, idx) {
    var sum = 0;
    for (var k = 0; k < 2; k++) {
        var v = arr[idx - 1];
        sum += (v === undefined) ? 1 : v;
    }
    return sum;
}

var denseArr = [10, 20, 30, 40, 50];
for (var i = 0; i < 600; i++) {
    assertSame(readNeighbor(denseArr, (i % 4) + 1), denseArr[i % 4] * 2, "warm readNeighbor");
}
for (var i = 0; i < 200; i++) {
    assertSame(readNeighbor(denseArr, 0), 2, "oob negative readNeighbor");
    assertSame(readNeighbor(denseArr, 2), 40, "in-bounds readNeighbor");
}

function ShapeA(x) { this.x = x; this.tag = 1; }
ShapeA.prototype.compute = function (y) { return this.x + y + this.tag; };
function ShapeB(x) { this.a = 0; this.x = x; this.tag = 2; }
ShapeB.prototype.compute = function (y) { return this.x * 2 + y + this.tag; };
function ShapeC(x) { this.a = 0; this.b = 0; this.x = x; this.tag = 3; }
ShapeC.prototype.compute = function (y) { return this.x * 3 + y + this.tag; };
function ShapeD(x) { this.x = x; this.c = 4; this.tag = 4; }
ShapeD.prototype.compute = function (y) { return this.x + this.c + y; };

function polyDriver(objs) {
    var total = 0;
    for (var i = 0; i < objs.length; i++) {
        total += objs[i].compute(i);
    }
    return total;
}

var monoList = [];
for (var i = 0; i < 32; i++) {
    monoList.push(new ShapeA(i));
}
for (var i = 0; i < 400; i++) {
    assertSame(polyDriver(monoList), 1024, "mono polyDriver");
}
var polyList = [new ShapeA(1), new ShapeB(2), new ShapeC(3), new ShapeD(4)];
for (var i = 0; i < 200; i++) {
    assertSame(polyDriver(polyList), 34, "poly polyDriver");
}

function sumMixedArray(arr) {
    var acc = 0;
    for (var i = 0; i < arr.length; i++) {
        var v = arr[i];
        if (v !== undefined) {
            acc += v;
        }
    }
    return acc;
}

var nativeInt = [1, 2, 3, 4];
for (var i = 0; i < 600; i++) {
    assertSame(sumMixedArray(nativeInt), 10, "warm nativeInt");
}
var sparseArr = [1, , 3, 4];
var arrayLike = { 0: 2, 1: 4, 2: 6, length: 3 };
for (var i = 0; i < 200; i++) {
    assertSame(sumMixedArray(sparseArr), 8, "sparse sumMixedArray");
    assertSame(sumMixedArray(arrayLike), 12, "arrayLike sumMixedArray");
}

// ============================================================================
// 4. Zero-branch lowering (CBZ/CBNZ/TBZ/TBNZ) & tag-check lowering edge cases
// ============================================================================

function zeroCompareBranches(x) {
    var a = (x === 0) ? 10 : 20;
    var b = (x !== 0) ? 30 : 40;
    var c = (0 === x) ? 50 : 60;
    var d = (0 !== x) ? 70 : 80;
    var e = (x < 0) ? -1 : 1;
    var f = (x >= 0) ? 2 : -2;
    return a + b + c + d + e + f;
}

function mixedVarPairMath(a, b) {
    return (a + b) - (a - b);
}

function mixedFloatLoad(x, y) {
    return (x * 1.5) + y;
}

function mixedThisLoad(v) {
    return this.x + v;
}

for (var i = 0; i < 600; i++) {
    var n = (i % 5) - 2;
    var expectedZero = (n === 0) ? (10 + 40 + 50 + 80 + 1 + 2) : ((n < 0) ? (20 + 30 + 60 + 70 - 1 - 2) : (20 + 30 + 60 + 70 + 1 + 2));
    assertSame(zeroCompareBranches(n | 0), expectedZero, "zeroCompareBranches");
    assertSame(mixedVarPairMath(i, 3), 6, "warm mixedVarPairMath");
    assertSame(mixedFloatLoad(i, 0.5), i * 1.5 + 0.5, "warm mixedFloatLoad");
    assertSame(mixedThisLoad.call({ x: i }, 7), i + 7, "warm mixedThisLoad");
}

assertSame(zeroCompareBranches(0), 183, "zero 0");
assertSame(zeroCompareBranches(-2147483648), 177, "zero INT32_MIN");
assertSame(zeroCompareBranches(2147483647), 183, "zero INT32_MAX");
assertSame(mixedVarPairMath(1.5, 2.5), 5, "mixedVarPairMath float");
assertSame(mixedVarPairMath(10, "4"), 98, "mixedVarPairMath str");
assertSame(mixedFloatLoad(2, 0.5), 3.5, "mixedFloatLoad int+float");
assertSame(mixedFloatLoad(2.5, 1), 4.75, "mixedFloatLoad float+int");
assertSame(mixedThisLoad.call(42, 8), NaN, "mixedThisLoad primitive this");

Promise.all(pendingChecks).then(function () {
    var expected = [
        "noopts-rejected:true",
        "withopts-rejected:true",
        "loop-rejected:true",
        "async-rejected:true",
        "directloop-noopts-rejected:true",
        "directloop-withopts-rejected:true",
        "directloop-async-rejected:true"
    ];
    for (var k = 0; k < expected.length; k++) {
        if (asyncResults.indexOf(expected[k]) === -1) {
            throw new Error("Missing async import result: " + expected[k] + " (got " + asyncResults.join(",") + ")");
        }
    }
    for (var k = 0; k < asyncResults.length; k++) {
        if (asyncResults[k].indexOf("badOpts-") === 0 || asyncResults[k].indexOf("throwingOpts-") === 0) {
            throw new Error("Unexpected async import result: " + asyncResults[k]);
        }
    }
    print("PASS");
});
