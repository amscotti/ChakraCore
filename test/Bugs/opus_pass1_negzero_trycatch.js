//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// Focused regressions for:
// - P1-1: BackwardPass -0 propagation across BrTrue_A/BrFalse_A and Ld_A in try/catch/finally
//         with writeThroughSymbolsSet.
// - P1-2: FlowGraph::MergePredBlocksValueMaps skipping ProcessValueKills on loop landing pads
//         with loop-level implicit calls (!ImplicitCallFlagsAllowOpts(implicitCallsLoop)).

function assertSame(actual, expected, msg) {
    if (!Object.is(actual, expected)) {
        throw new Error(msg + ": expected " + String(expected) + ", got " + String(actual));
    }
}

// ============================================================================
// P1-1: Negative-zero preservation across try/catch/finally
// ============================================================================

function negZeroMulExplicitThrow(a, b, doThrow) {
    a = a | 0;
    b = b | 0;
    var r = 1;
    try {
        r = a * b;
        if (r) return r;
        if (doThrow) throw 1;
        return 0;
    } catch (e) {
        return 1 / r;
    }
}

function negZeroMulImplicitThrow(a, b, obj) {
    a = a | 0;
    b = b | 0;
    var r = 1;
    try {
        r = a * b;
        if (r) return r;
        obj.x;
        return 0;
    } catch (e) {
        return 1 / r;
    }
}

function negZeroRemExplicitThrow(a, b, doThrow) {
    a = a | 0;
    b = b | 0;
    var r = 1;
    try {
        r = a % b;
        if (r) return r;
        if (doThrow) throw 1;
        return 0;
    } catch (e) {
        return 1 / r;
    }
}

function negZeroRemImplicitThrow(a, b, obj) {
    a = a | 0;
    b = b | 0;
    var r = 1;
    try {
        r = a % b;
        if (r) return r;
        return obj.x;
    } catch (e) {
        return 1 / r;
    }
}

function negZeroUnboxedExplicitThrow(a, b, doThrow) {
    let r = 1;
    try {
        r = a * b;
        if (r) return r;
        if (doThrow) throw 1;
        return 0;
    } catch (e) {
        return 1 / r;
    }
}

function negZeroTryFinally(a, b, obj) {
    a = a | 0;
    b = b | 0;
    var r = 1;
    var observed = 0;
    try {
        r = a * b;
        if (r) return r;
        obj.x;
        return 0;
    } finally {
        observed = 1 / r;
        if (obj === null) {
            // Re-throw a sentinel carrying the observed value so caller can verify it.
            throw observed;
        }
    }
}

function negZeroNestedTryFinallyCatch(a, b, obj) {
    a = a | 0;
    b = b | 0;
    var r = 1;
    var observed = 0;
    try {
        try {
            r = a * b;
            if (r) return r;
            obj.x;
        } finally {
            observed = 1 / r;
        }
    } catch (e) {
        return observed;
    }
    return 0;
}

function negZeroLdACopyTested(a, b, obj) {
    a = a | 0;
    b = b | 0;
    var r = 1;
    try {
        var r2 = a * b;
        r = r2;
        if (r2) return r2;
        return obj.x;
    } catch (e) {
        return 1 / r;
    }
}

function negZeroLdACopyCaptured(a, b, obj) {
    a = a | 0;
    b = b | 0;
    var r = 1;
    var r2 = 1;
    try {
        r = a * b;
        r2 = r;
        if (r) return r;
        return obj.x;
    } catch (e) {
        return 1 / r2;
    }
}

function negZeroLdACopyExplicitThrow(a, b, doThrow) {
    a = a | 0;
    b = b | 0;
    var r = 1;
    var r2 = 1;
    try {
        r = a * b;
        r2 = r;
        if (r) return r;
        if (doThrow) throw 1;
        return 0;
    } catch (e) {
        return 1 / r2;
    }
}

function negZeroBitOrLastUseThrow(a, b, doThrow) {
    a = a | 0;
    b = b | 0;
    var r = 1;
    try {
        r = a * b;
        var t = r | 0;
        if (doThrow) throw 1;
        return t;
    } catch (e) {
        return 1 / r;
    }
}

function negZeroBrTrueExplicitThrow(a, b, doThrow) {
    a = a | 0;
    b = b | 0;
    var r = 1;
    try {
        r = a * b;
        if (!r) {
            if (doThrow) throw 1;
            return 0;
        }
        return r;
    } catch (e) {
        return 1 / r;
    }
}

// Warm up with non-zero and +0 cases (plus occasional throw so throw block is profiled).
for (var i = 0; i < 600; i++) {
    var nz = (i & 1) ? 2 : 0;
    var doThrowWarm = (i === 10);
    assertSame(negZeroMulExplicitThrow(1, nz, doThrowWarm), nz ? 2 : (doThrowWarm ? Infinity : 0), "warm mul explicit");
    assertSame(negZeroMulImplicitThrow(1, nz, { x: 0 }), nz ? 2 : 0, "warm mul implicit");
    assertSame(negZeroRemExplicitThrow(1 + (i & 1), 2, false), (i & 1) ? 0 : 1, "warm rem explicit");
    assertSame(negZeroRemImplicitThrow(1 + (i & 1), 2, { x: 0 }), (i & 1) ? 0 : 1, "warm rem implicit");
    assertSame(negZeroUnboxedExplicitThrow(1, nz, doThrowWarm), nz ? 2 : (doThrowWarm ? Infinity : 0), "warm unboxed");
    assertSame(negZeroTryFinally(1, nz, { x: 0 }), nz ? 2 : 0, "warm tryFinally");
    assertSame(negZeroNestedTryFinallyCatch(1, nz, { x: 0 }), nz ? 2 : 0, "warm nestedTryFinallyCatch");
    assertSame(negZeroLdACopyTested(1, nz, { x: 0 }), nz ? 2 : 0, "warm ldaTested");
    assertSame(negZeroLdACopyCaptured(1, nz, { x: 0 }), nz ? 2 : 0, "warm ldaCaptured");
    assertSame(negZeroLdACopyExplicitThrow(1, nz, doThrowWarm), nz ? 2 : (doThrowWarm ? Infinity : 0), "warm ldaExplicit");
    assertSame(negZeroBitOrLastUseThrow(1, nz, doThrowWarm), doThrowWarm ? Infinity : (nz ? 2 : 0), "warm bitorThrow");
    assertSame(negZeroBrTrueExplicitThrow(1, nz, doThrowWarm), nz ? 2 : (doThrowWarm ? Infinity : 0), "warm brTrue");
}

function callTryFinallyAndCatch(a, b, obj) {
    try {
        return negZeroTryFinally(a, b, obj);
    } catch (e) {
        return e;
    }
}

for (var j = 0; j < 200; j++) {
    // (-1) * 0 === -0 => 1 / r === -Infinity
    assertSame(negZeroMulExplicitThrow(-1, 0, true), -Infinity, "mul explicit (-1)*0");
    assertSame(negZeroMulExplicitThrow(0, -1, true), -Infinity, "mul explicit 0*(-1)");
    assertSame(negZeroMulExplicitThrow(1, 0, true), Infinity, "mul explicit 1*0");

    assertSame(negZeroMulImplicitThrow(-1, 0, null), -Infinity, "mul implicit (-1)*0");
    assertSame(negZeroMulImplicitThrow(0, -1, null), -Infinity, "mul implicit 0*(-1)");
    assertSame(negZeroMulImplicitThrow(1, 0, null), Infinity, "mul implicit 1*0");

    // -1 % 1 === -0 => 1 / r === -Infinity
    assertSame(negZeroRemExplicitThrow(-1, 1, true), -Infinity, "rem explicit (-1)%1");
    assertSame(negZeroRemExplicitThrow(1, 1, true), Infinity, "rem explicit 1%1");
    assertSame(negZeroRemImplicitThrow(-1, 1, null), -Infinity, "rem implicit (-1)%1");
    assertSame(negZeroRemImplicitThrow(1, 1, null), Infinity, "rem implicit 1%1");

    assertSame(negZeroUnboxedExplicitThrow(-1, 0, true), -Infinity, "unboxed (-1)*0");
    assertSame(negZeroUnboxedExplicitThrow(0, -1, true), -Infinity, "unboxed 0*(-1)");

    assertSame(callTryFinallyAndCatch(-1, 0, null), -Infinity, "try/finally (-1)*0");
    assertSame(callTryFinallyAndCatch(0, -1, null), -Infinity, "try/finally 0*(-1)");
    assertSame(callTryFinallyAndCatch(1, 0, null), Infinity, "try/finally 1*0");

    assertSame(negZeroNestedTryFinallyCatch(-1, 0, null), -Infinity, "nested try/finally/catch (-1)*0");
    assertSame(negZeroNestedTryFinallyCatch(0, -1, null), -Infinity, "nested try/finally/catch 0*(-1)");

    assertSame(negZeroLdACopyTested(-1, 0, null), -Infinity, "lda tested (-1)*0");
    assertSame(negZeroLdACopyTested(0, -1, null), -Infinity, "lda tested 0*(-1)");
    assertSame(negZeroLdACopyCaptured(-1, 0, null), -Infinity, "lda captured (-1)*0");
    assertSame(negZeroLdACopyCaptured(0, -1, null), -Infinity, "lda captured 0*(-1)");
    assertSame(negZeroLdACopyExplicitThrow(-1, 0, true), -Infinity, "lda explicit (-1)*0");
    assertSame(negZeroLdACopyExplicitThrow(0, -1, true), -Infinity, "lda explicit 0*(-1)");

    assertSame(negZeroBitOrLastUseThrow(-1, 0, true), -Infinity, "bitor lastuse (-1)*0");
    assertSame(negZeroBitOrLastUseThrow(0, -1, true), -Infinity, "bitor lastuse 0*(-1)");

    assertSame(negZeroBrTrueExplicitThrow(-1, 0, true), -Infinity, "brTrue (-1)*0");
    assertSame(negZeroBrTrueExplicitThrow(0, -1, true), -Infinity, "brTrue 0*(-1)");
}

// ============================================================================
// P1-2: Landing-pad value kills when loop has loop-level implicit calls
// ============================================================================

function loopImplicitCallsValueOf(n, obj) {
    var arr = [10, 20, 30, 40];
    var sum = arr[0]; // validated definite JS array in single-predecessor entry path
    if (n > 0) {
        // Single-predecessor landing pad into loop with loop-level implicit call (valueOf)
        for (var i = 0; i < n; i++) {
            sum += arr[i & 3] | 0;
            sum += obj + 1;
        }
    }
    return sum;
}

function loopImplicitCallsGetterAndMutate(n, makeEvil) {
    var arr = [1, 2, 3, 4];
    var sum = arr[1]; // validated definite JS array before landing pad
    var holder = makeEvil
        ? {
              get prop() {
                  arr.length = 0;
                  return 5;
              }
          }
        : { prop: 5 };
    if (n > 0) {
        for (var i = 0; i < n; i++) {
            var v = arr[i & 3];
            sum += (v === undefined) ? 0 : v;
            sum += holder.prop;
        }
    }
    return sum;
}

function loopImplicitCallsValueOfMutate(n, shouldMutate) {
    var arr = [2, 4, 6, 8];
    var first = arr[0];
    var sum = first;
    var box = {
        valueOf: function () {
            if (shouldMutate) {
                arr[1] = 100;
            }
            return 3;
        }
    };
    if (n > 0) {
        for (var i = 0; i < n; i++) {
            sum += arr[i & 3] | 0;
            sum += box + 0;
        }
    }
    return sum;
}

var pureValueOf = {
    valueOf: function () {
        return 1;
    }
};

for (var k = 0; k < 400; k++) {
    assertSame(loopImplicitCallsValueOf(2, pureValueOf), 44, "loopImplicitCallsValueOf warm");
    assertSame(loopImplicitCallsGetterAndMutate(2, (k & 7) === 0), (k & 7) === 0 ? 13 : 15, "loopImplicitCallsGetterAndMutate warm");
    assertSame(loopImplicitCallsValueOfMutate(2, (k & 7) === 0), (k & 7) === 0 ? 110 : 14, "loopImplicitCallsValueOfMutate warm");
}

for (var m = 0; m < 100; m++) {
    assertSame(loopImplicitCallsValueOf(4, pureValueOf), 118, "loopImplicitCallsValueOf post");
    assertSame(loopImplicitCallsGetterAndMutate(4, true), 23, "loopImplicitCallsGetterAndMutate true");
    assertSame(loopImplicitCallsGetterAndMutate(4, false), 32, "loopImplicitCallsGetterAndMutate false");
    assertSame(loopImplicitCallsValueOfMutate(4, true), 130, "loopImplicitCallsValueOfMutate true");
    assertSame(loopImplicitCallsValueOfMutate(4, false), 34, "loopImplicitCallsValueOfMutate false");
}

print("PASS");
