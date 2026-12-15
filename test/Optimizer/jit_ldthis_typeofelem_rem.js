//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// Focused regression tests for:
// 1. Profiled LdThis + TryReplaceLdLen preserving array/string types on this/params
// 2. TypeofElem fast paths across VarArray, NativeInt/FloatArray, TypedArray, String, arguments
// 3. Variable-divisor Rem_A -> Rem_I4 specialization with 0/MIN_INT/-0 bailouts & runtime pow2 fast path

function assertEqual(actual, expected, msg) {
    if (!Object.is(actual, expected)) {
        throw new Error(msg + ": expected " + String(expected) + ", got " + String(actual));
    }
}

// --- 1. LdThis + TryReplaceLdLen ---
Array.prototype.sumPrefix = function (limit) {
    var total = 0;
    for (var i = 0; i < this.length; i++) {
        if (i >= limit) break;
        total += this[i];
    }
    return total;
};

var arr1 = [1, 2, 3, 4, 5];
for (var i = 0; i < 600; i++) {
    assertEqual(arr1.sumPrefix(10), 15, "arr sumPrefix");
}

// Polymorphic receivers after Array-only warmup.
assertEqual(Array.prototype.sumPrefix.call("1234", 10), "01234", "string receiver this.length");
assertEqual(Array.prototype.sumPrefix.call({ length: 3, 0: 10, 1: 20, 2: 30 }, 10), 60, "plain object this.length");
var getterHits = 0;
var getterObj = {
    get length() {
        getterHits++;
        return 2;
    },
    0: 4,
    1: 7
};
assertEqual(Array.prototype.sumPrefix.call(getterObj, 10), 11, "getter length on this");
assertEqual(getterHits, 3, "getter invoked once per check");
Number.prototype[0] = 9;
try {
    assertEqual(Array.prototype.sumPrefix.call(123, 10), 0, "boxed primitive this.length");
} finally {
    delete Number.prototype[0];
}

// Param arr.length mutation in loop.
function sumWithMutation(a, cutAt) {
    var s = 0;
    for (var i = 0; i < a.length; i++) {
        s += a[i];
        if (i === cutAt) {
            a.length = 0;
        }
    }
    return s;
}
for (var i = 0; i < 600; i++) {
    assertEqual(sumWithMutation([1, 2, 3, 4], 99), 10, "warm param length");
}
assertEqual(sumWithMutation([5, 6, 7, 8], 1), 11, "length mutated mid-loop");
assertEqual(sumWithMutation({ length: 2, 0: 3, 1: 4 }, 99), 7, "param plain object length");

// --- 2. TypeofElem ---
function typeofElemVar(a, idx) {
    return typeof a[idx];
}

function typeofElemEqString(a, idx) {
    return typeof a[idx] === "string" ? 1 : 0;
}

function typeofElemAliasBase(a, idx) {
    a = typeof a[idx];
    return a;
}

function typeofElemAliasIdx(a, idx) {
    idx = typeof a[idx];
    return idx;
}

function typeofNativeInt(a, idx) {
    return typeof a[idx];
}

function typeofNativeFloat(a, idx) {
    return typeof a[idx];
}

function typeofNativeNegConst(a) {
    return typeof a[-1];
}

function typeofNativeProp(a, k) {
    return typeof a[k];
}

function typeofTyped(ta, idx) {
    return typeof ta[idx];
}

function typeofStr(s, idx) {
    return typeof s[idx];
}

function typeofStackArgs(idx) {
    return typeof arguments[idx];
}
function callStackArgs(idx) {
    return typeofStackArgs(idx, 42, "hello", {});
}

var mixed = [1, "str", {}, null, undefined, true, function () {}];
var nativeInt = [10, 20, 30, 40];
nativeInt.foo = "hello";
var nativeSym = Symbol("s");
nativeInt[nativeSym] = true;
var nativeFlt = [1.5, 2.5, NaN, -0];
nativeFlt.foo = { x: 1 };
var i32 = new Int32Array([1, 2, 3, 4]);
var f64 = new Float64Array([1.5, NaN, -0, Infinity]);

for (var w = 0; w < 1000; w++) {
    var k = w & 7;
    var expectedVar = ["number", "string", "object", "object", "undefined", "boolean", "function", "undefined"][k];
    assertEqual(typeofElemVar(mixed, k), expectedVar, "mixed var typeof");
    assertEqual(typeofElemEqString(mixed, k), k === 1 ? 1 : 0, "mixed eq string");
    assertEqual(typeofElemAliasBase(mixed, 1), "string", "alias base");
    assertEqual(typeofElemAliasIdx(mixed, 1), "string", "alias idx");
    assertEqual(typeofNativeInt(nativeInt, w & 3), "number", "nativeInt");
    assertEqual(typeofNativeFloat(nativeFlt, w & 3), "number", "nativeFloat");
    assertEqual(typeofNativeNegConst(nativeInt), "undefined", "nativeInt const -1");
    assertEqual(typeofNativeNegConst(nativeFlt), "undefined", "nativeFloat const -1");
    assertEqual(typeofNativeProp(nativeInt, "foo"), "string", "nativeInt string prop");
    assertEqual(typeofNativeProp(nativeFlt, "foo"), "object", "nativeFloat string prop");
    assertEqual(typeofNativeProp(nativeInt, nativeSym), "boolean", "nativeInt symbol prop");
    assertEqual(typeofNativeProp(nativeInt, "missingProp"), "undefined", "nativeInt missing prop");
    assertEqual(typeofTyped(i32, w & 3), "number", "i32 typed");
    assertEqual(typeofTyped(f64, w & 3), "number", "f64 typed");
    assertEqual(typeofStr("abcd", w & 7), (w & 7) < 4 ? "string" : "undefined", "string elem");
    assertEqual(callStackArgs(w & 3), ["number", "number", "string", "object"][w & 3], "stack args");
}

// OOB, holes, prototype fallback, throwing getters, detached TypedArray.
assertEqual(typeofNativeInt(nativeInt, 10), "undefined", "nativeInt OOB");
assertEqual(typeofNativeFloat(nativeFlt, -1), "undefined", "nativeFloat neg idx");
assertEqual(typeofTyped(i32, -1), "undefined", "typed neg idx");
assertEqual(typeofTyped(f64, 99), "undefined", "typed OOB");

var gappyInt = [1, , 3];
var gappyFlt = [1.5, , 3.5];
Array.prototype[1] = "fromProto";
try {
    assertEqual(typeofNativeInt(gappyInt, 1), "string", "hole hits proto on NativeIntArray");
    assertEqual(typeofNativeFloat(gappyFlt, 1), "string", "hole hits proto on NativeFloatArray");
    assertEqual(typeofElemVar(mixed, 7), "undefined", "VarArray OOB");
} finally {
    delete Array.prototype[1];
}

var es5Arr = [1, 2];
Object.defineProperty(es5Arr, 0, { get: function () { return "getterVal"; } });
assertEqual(typeofElemVar(es5Arr, 0), "string", "ES5Array getter on TypeofElem");

Object.defineProperty(Array.prototype, 1, {
    configurable: true,
    get: function () { return true; }
});
try {
    assertEqual(typeofElemVar([1, , 3], 1), "boolean", "VarArray hole hits proto getter");
} finally {
    delete Array.prototype[1];
}

// --- 3. Rem_A -> Rem_I4 variable divisor & runtime pow2 fast path ---
function remVar(x, d) {
    return x % d;
}

function remVarIndex(arr, x, d) {
    return arr[x % d];
}

function remAlias(x, d) {
    x = x % d;
    return x;
}

var tbl = [10, 20, 30, 40, 50, 60, 70, 80];
// Warm up starting with 0 % 8 on iteration 0 so ProfiledRemainder sees nLeft == 0 first.
for (var i = 0; i < 600; i++) {
    assertEqual(remVar(i, 8), i & 7, "warm remVar pow2");
    assertEqual(remVar(i, 3), i % 3, "warm remVar non-pow2");
    assertEqual(remVarIndex(tbl, i, 8), tbl[i & 7], "warm remVarIndex");
    assertEqual(remAlias(i, 8), i & 7, "warm remAlias");
}

var remCases = [
    [0, 8, 0],
    [0, 3, 0],
    [-0, 8, -0],
    [-1, 8, -1],
    [-8, 8, -0],
    [-6, 3, -0],
    [-5, 3, -2],
    [-5, -4, -1],
    [5, -4, 1],
    [1, 0, NaN],
    [0, 0, NaN],
    [-2147483648, -1, -0],
    [-2147483648, 2048, -0],
    [-2147483648, 3, -2],
    [2147483647, 2048, 2047],
    [5.5, 2, 1.5],
    ["7", "3", 1]
];

for (var r = 0; r < 250; r++) {
    for (var j = 0; j < remCases.length; j++) {
        var c = remCases[j];
        assertEqual(remVar(c[0], c[1]), c[2], "remVar r=" + r + " j=" + j);
        assertEqual(remAlias(c[0], c[1]), c[2], "remAlias r=" + r + " j=" + j);
    }
    assertEqual(remVarIndex(tbl, -16, 8), tbl[0], "remVarIndex -16 % 8");
}

// Re-check repeated div-by-zero rejit stability.
for (var z = 0; z < 300; z++) {
    assertEqual(remVar(z, 0), NaN, "repeated div by 0");
}

// --- 4. Inlined asm.js module-global access (LdAsmJsEnv) & unprofiled Rem_A ---
(function testInlinedAsmJsEnvAndUnprofiledRem() {
    var mod = (function (stdlib, foreign, heap) {
        "use asm";
        var g = 17;
        function leaf(x) {
            x = x | 0;
            g = (g + 1) | 0;
            return ((x % 7) + g) | 0;
        }
        function driver(n) {
            n = n | 0;
            var i = 0;
            var acc = 0;
            for (i = 0; (i | 0) < (n | 0); i = (i + 1) | 0) {
                acc = (acc + (leaf(i) | 0)) | 0;
            }
            return acc | 0;
        }
        return { driver: driver };
    })(this, {}, new ArrayBuffer(0x10000));

    var sum = 0;
    for (var k = 0; k < 200; k++) {
        sum = (sum + mod.driver(200)) | 0;
    }
    assertEqual(sum !== 0, true, "asm.js inlined LdAsmJsEnv sum");

    function coldRem(a, b) {
        return a % b;
    }
    function hotCaller(n, takeBranch) {
        var s = 0;
        for (var i = 0; i < n; i++) {
            s += i;
            if (takeBranch) {
                s += coldRem(i, (i & 3) + 1);
            }
        }
        return s;
    }
    for (var w = 0; w < 500; w++) {
        hotCaller(50, false);
    }
    assertEqual(hotCaller(20, true), 215, "inlined cold Rem_A");
})();

print("PASS");
