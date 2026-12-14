//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// Regression test for ARM64 LowererMD::GenerateFastInlineBuiltInMathRound / FloorCeil
// FPSR-free NaN (FCMP+BVS) and int32 range checks (FCVTM/FCVTP 64-bit + CMP_SXTW).

function assertSameValue(actual, expected, msg) {
    if (!Object.is(actual, expected)) {
        throw new Error(msg + ": expected " + String(expected) + ", got " + String(actual));
    }
}

var dv = new DataView(new ArrayBuffer(8));
dv.setUint32(0, 0x7ff80000, false);
dv.setUint32(4, 0x00000000, false);
var posNaN = dv.getFloat64(0, false);

dv.setUint32(0, 0xfff80000, false);
dv.setUint32(4, 0x00000000, false);
var negNaN = dv.getFloat64(0, false);

var roundCases = [
    [0, 0],
    [-0, -0],
    [0.49999999999999994, 0],
    [0.5, 1],
    [-0.49999999999999994, -0],
    [-0.5, -0],
    [-0.5000000000000001, -1],
    [1.5, 2],
    [-1.5, -1],
    [NaN, NaN],
    [posNaN, NaN],
    [negNaN, NaN],
    [Infinity, Infinity],
    [-Infinity, -Infinity],
    [2147483647, 2147483647],
    [2147483647.4, 2147483647],
    [2147483647.5, 2147483648],
    [2147483648.0, 2147483648],
    [-2147483648, -2147483648],
    [-2147483648.5, -2147483648],
    [-2147483648.5000005, -2147483649],
    [-2147483649.0, -2147483649],
    [4503599627370495.5, 4503599627370496],
    [1e30, 1e30],
    [-1e30, -1e30]
];

function jitRound(x) {
    return Math.round(x);
}

function jitRoundInt(x) {
    return Math.round(x) | 0;
}

function jitRoundSharedBailout(x, flag) {
    var r = Math.round(x);
    return flag ? r + 1 : r + 2;
}

// Warm up on regular numbers first to specialize Math.round -> int32 dst.
for (var w = 0; w < 600; w++) {
    assertSameValue(jitRound((w % 7) + 0.25), (w % 7), "warm round");
    assertSameValue(jitRoundInt((w % 7) + 0.75), (w % 7) + 1, "warm round int");
    assertSameValue(jitRoundSharedBailout((w % 5) + 0.25, true), (w % 5) + 1, "warm shared");
}

for (var r = 0; r < 250; r++) {
    for (var i = 0; i < roundCases.length; i++) {
        var x = roundCases[i][0];
        var exp = roundCases[i][1];
        assertSameValue(jitRound(x), exp, "jitRound r=" + r + " i=" + i);
        assertSameValue(jitRoundInt(x), exp | 0, "jitRoundInt r=" + r + " i=" + i);
        assertSameValue(jitRoundSharedBailout(x, (r & 1) === 0), exp + ((r & 1) === 0 ? 1 : 2), "shared i=" + i);
    }
}

function loopRoundAndFloor(arr) {
    var out = new Array(arr.length);
    for (var i = 0; i < arr.length; i++) {
        var v = arr[i];
        out[i] = [Math.round(v), Math.floor(v), Math.ceil(v)];
    }
    return out;
}

var inputs = roundCases.map(function (c) { return c[0]; });
for (var k = 0; k < 500; k++) {
    var res = loopRoundAndFloor(inputs);
    for (var j = 0; j < inputs.length; j++) {
        assertSameValue(res[j][0], roundCases[j][1], "loop round j=" + j);
        assertSameValue(res[j][1], Math.floor(inputs[j]), "loop floor j=" + j);
        assertSameValue(res[j][2], Math.ceil(inputs[j]), "loop ceil j=" + j);
    }
}

print("PASS");
