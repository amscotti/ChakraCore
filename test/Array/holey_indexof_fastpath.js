//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

function assertEq(actual, expected, msg) {
    if (actual !== expected) {
        throw new Error(msg + ": expected " + String(expected) + ", got " + String(actual));
    }
}

// 1. Holey NativeIntArray / NativeFloatArray / JavascriptArray indexOf & includes.
(function testHoleySegmentScan() {
    // NativeIntArray with holes.
    var hi = new Array(200);
    for (var i = 0; i < 200; i += 3) hi[i] = i;
    assertEq(hi.indexOf(-1), -1, "hi absent");
    assertEq(hi.indexOf(0), 0, "hi index 0");
    assertEq(hi.indexOf(198), 198, "hi index 198");
    assertEq(hi.indexOf(198, 198), 198, "hi fromIndex exact");
    assertEq(hi.indexOf(198, 199), -1, "hi fromIndex past");
    assertEq(hi.indexOf(undefined), -1, "hi indexOf(undefined) skips holes");
    assertEq(hi.includes(undefined), true, "hi includes(undefined) sees holes");
    assertEq(hi.includes(198), true, "hi includes(198)");
    assertEq(hi.includes(1.5), false, "hi includes(1.5)");
    // IntMissingItemPattern (-524286 == 0xFFF80002) must NOT match holes.
    assertEq(hi.indexOf(-524286), -1, "hi indexOf(-524286)");
    assertEq(hi.includes(-524286), false, "hi includes(-524286)");

    // NativeFloatArray with holes, -0, NaN.
    var hf = new Array(100);
    hf[10] = 1.5;
    hf[50] = -0;
    hf[90] = NaN;
    assertEq(hf.indexOf(0), 50, "hf indexOf(0) matches -0");
    assertEq(hf.indexOf(NaN), -1, "hf indexOf(NaN)");
    assertEq(hf.includes(NaN), true, "hf includes(NaN)");
    assertEq(hf.indexOf(undefined), -1, "hf indexOf(undefined)");
    assertEq(hf.includes(undefined), true, "hf includes(undefined)");

    // Holey NativeFloatArray with NO NaN elements: includes(NaN) must be false (holes != NaN).
    var hfNoNan = new Array(50);
    hfNoNan[5] = 2.5;
    assertEq(hfNoNan.includes(NaN), false, "hfNoNan includes(NaN) false");

    // Sparse multi-segment / BTree JavascriptArray (> 60 segments).
    var sp = [];
    for (var s = 0; s < 100; s++) {
        sp[s * 1000] = "v" + s;
    }
    assertEq(sp.indexOf("v99"), 99000, "sparse BTree indexOf");
    assertEq(sp.indexOf("v0", 1), -1, "sparse BTree fromIndex skips v0");
    assertEq(sp.indexOf("missing"), -1, "sparse BTree absent");
    assertEq(sp.indexOf(undefined), -1, "sparse BTree indexOf(undefined)");
    assertEq(sp.includes(undefined), true, "sparse BTree includes(undefined)");
    sp[50005] = undefined;
    assertEq(sp.indexOf(undefined), 50005, "sparse BTree explicit undefined");

    // Trailing hole only for includes(undefined).
    var trail = [1, 2];
    trail.length = 5;
    assertEq(trail.includes(undefined), true, "trailing hole includes(undefined)");
    assertEq(trail.includes(undefined, 4), true, "trailing hole fromIndex 4");
    assertEq(trail.indexOf(undefined), -1, "trailing hole indexOf(undefined)");

    // Large sparse index >= 2^31 must not sign-extend to negative int32.
    var big = [];
    big[0x80000000] = 42;
    assertEq(big.indexOf(42, 0x80000000), 0x80000000, "indexOf >= 2^31");
    assertEq(big.includes(42, 0x80000000), true, "includes >= 2^31");
})();

// 2. Guards: prototype getters on holes, fromIndex valueOf mutation.
(function testHoleyIndexOfGuards() {
    // Array.prototype getter on a hole index.
    try {
        var calls = 0;
        Object.defineProperty(Array.prototype, 3, {
            configurable: true,
            get: function () {
                calls++;
                return 777;
            }
        });
        var arr = [1, , , , 5];
        assertEq(arr.indexOf(777), 3, "proto getter match");
        assertEq(calls, 1, "proto getter called once");
        assertEq(arr.includes(777), true, "proto getter includes");
        assertEq(arr.lastIndexOf(777), 3, "proto getter lastIndexOf");
    } finally {
        delete Array.prototype[3];
    }

    // Object.prototype indexed property on hole.
    try {
        Object.prototype[2] = "fromObjProto";
        var arr2 = ["a", , , "d"];
        assertEq(arr2.indexOf("fromObjProto"), 2, "Object.prototype[2] match");
        assertEq(arr2.includes("fromObjProto"), true, "Object.prototype[2] includes");
    } finally {
        delete Object.prototype[2];
    }

    // fromIndex valueOf mutating array into ES5Array or setting element.
    var mut = [10, , 30];
    var idx = mut.indexOf(99, {
        valueOf: function () {
            Object.defineProperty(mut, 1, { configurable: true, get: function () { return 99; } });
            return 0;
        }
    });
    assertEq(idx, 1, "fromIndex valueOf converts to ES5Array");
})();
print("pass");
