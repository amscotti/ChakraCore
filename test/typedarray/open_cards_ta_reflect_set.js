//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// Regression coverage for T1.2 TypedArray / Reflect.set / %TypedArray%.prototype.{join,toLocaleString}:
// - e4-B1 / B9-8 / e10-4.4: TypedArray [[Set]] canonical-numeric-index conversion & Receiver handling
// - B9-7: TypedArray index descriptors are configurable: true (except immutable buffers)
// - B9-8: Proxy-set-delegation cascade & Reflect.defineProperty delegation on TypedArray targets
// - B8-6: %TypedArray%.prototype.toLocaleString(locales, options) forwarding

function assertEq(actual, expected, msg) {
    if (actual !== expected) {
        throw new Error(msg + ": expected " + String(expected) + ", got " + String(actual));
    }
}

function assertFalse(val, msg) {
    assertEq(val, false, msg);
}

function assertTrue(val, msg) {
    assertEq(val, true, msg);
}

function hasOwn(o, k) {
    return Object.prototype.hasOwnProperty.call(o, k);
}

// 1. B9-7: TypedArray index property descriptor is configurable: true.
(function testIndexDescriptorConfigurable() {
    var ta = new Uint8Array([7, 8]);
    var d = Object.getOwnPropertyDescriptor(ta, "0");
    assertEq(d.value, 7, "desc.value");
    assertTrue(d.writable, "desc.writable");
    assertTrue(d.enumerable, "desc.enumerable");
    assertTrue(d.configurable, "desc.configurable");
    assertEq(Object.getOwnPropertyDescriptor(ta, "5"), undefined, "oob desc");
    assertEq(Object.getOwnPropertyDescriptor(ta, "-0"), undefined, "-0 desc");
})();

// 2. e4-B1 / B9-8 / e10-4.4: ES2025 10.4.5.5 [[Set]] conversion and return values.
(function testCanonicalNumericIndexSet() {
    var keys = ["-0", "1.1", "Infinity", "-1", "NaN", "5", "4294967296"];
    for (var i = 0; i < keys.length; i++) {
        var k = keys[i];
        var ta = new Uint8Array(2);
        var converted = 0;
        var v = { valueOf: function () { converted++; return 9; } };
        var r = Reflect.set(ta, k, v);
        assertTrue(r, "Reflect.set(ta, " + k + ", v) returns true");
        assertEq(converted, 1, "Reflect.set(ta, " + k + ", v) converts once when receiver === target");
        assertFalse(hasOwn(ta, k), "ta does not gain own " + k);

        // Distinct receiver: !IsValidIntegerIndex returns true WITHOUT converting V.
        var recv = {};
        var converted2 = 0;
        var v2 = { valueOf: function () { converted2++; return 9; } };
        var r2 = Reflect.set(ta, k, v2, recv);
        assertTrue(r2, "Reflect.set(ta, " + k + ", v, recv) returns true");
        assertEq(converted2, 0, "Reflect.set(ta, " + k + ", v, recv) must not convert V for " + k);
        assertFalse(hasOwn(recv, k), "recv does not gain own " + k);
    }

    // String-object key on direct assignment & Reflect.set.
    var taStr = new Uint8Array(2);
    var cStr = 0;
    taStr[new String("-0")] = { valueOf: function () { cStr++; return 3; } };
    assertEq(cStr, 1, "ta[new String('-0')] converts once");
    assertFalse(hasOwn(taStr, "-0"), "ta[new String('-0')] creates no property");

    var cStr2 = 0;
    assertTrue(Reflect.set(taStr, new String("-0"), { valueOf: function () { cStr2++; return 3; } }), "Reflect.set(ta, new String('-0'))");
    assertEq(cStr2, 1, "Reflect.set(ta, new String('-0')) converts once");

    // Distinct receiver with valid integer index: creates data property on receiver without converting V.
    var taValid = new Uint8Array([1, 2]);
    var recvValid = {};
    var cValid = 0;
    var ok = Reflect.set(taValid, "0", { valueOf: function () { cValid++; return 42; } }, recvValid);
    assertTrue(ok, "Reflect.set(ta, '0', v, recv)");
    assertEq(cValid, 0, "distinct receiver valid index does not convert V");
    assertTrue(hasOwn(recvValid, "0"), "distinct receiver gains own '0'");
    assertEq(typeof recvValid[0], "object", "distinct receiver stores original V");
    assertEq(taValid[0], 1, "ta[0] unchanged");

    // BigInt64Array.
    var bi = new BigInt64Array(2);
    var cBi = 0;
    assertTrue(Reflect.set(bi, "-0", { valueOf: function () { cBi++; return 7n; } }), "BigInt64Array -0");
    assertTrue(Reflect.set(bi, 5, { valueOf: function () { cBi++; return 7n; } }), "BigInt64Array 5");
    assertEq(cBi, 2, "BigInt64Array same-receiver conversions");
    var cBiRecv = 0;
    var rBi = {};
    assertTrue(Reflect.set(bi, "-0", { valueOf: function () { cBiRecv++; return 7n; } }, rBi), "BigInt64Array -0 distinct recv");
    assertEq(cBiRecv, 0, "BigInt64Array distinct recv skips ToBigInt");

    // Float16Array (if present).
    if (typeof Float16Array === "function") {
        var f16 = new Float16Array([1, 2]);
        var cF16 = 0;
        assertTrue(Reflect.set(f16, "-0", { valueOf: function () { cF16++; return 2.5; } }), "Float16Array -0");
        assertTrue(Reflect.set(f16, 0, { valueOf: function () { cF16++; return 2.5; } }), "Float16Array 0");
        assertEq(cF16, 2, "Float16Array conversions");
        assertEq(f16[0], 2.5, "Float16Array[0] updated");
    }
})();

// 3. B9-8: Proxy-set-delegation cascade and Reflect.defineProperty on Proxy(TypedArray).
(function testProxySetDelegationCascade() {
    var ta = new Uint8Array([1, 2]);
    var p = new Proxy(ta, {});

    assertTrue(Reflect.set(p, "-0", 9), "Reflect.set(proxy, '-0', 9)");
    assertTrue(Reflect.set(p, "5", 9), "Reflect.set(proxy, '5', 9)");
    assertTrue(Reflect.set(p, "0", 9), "Reflect.set(proxy, '0', 9)");
    assertEq(ta[0], 9, "proxy Reflect.set wrote ta[0]");

    p["0"] = 12;
    assertEq(ta[0], 12, "proxy['0'] = 12 wrote ta[0]");

    var cProxy = 0;
    assertTrue(Reflect.set(p, "0", { valueOf: function () { cProxy++; return 15; } }, p), "Reflect.set(proxy, '0', v, proxy)");
    assertEq(cProxy, 1, "proxy receiver converted value once");
    assertEq(ta[0], 15, "ta[0] updated to 15");

    // Direct Reflect.set(ta, '0', v, proxy) delegates to proxy.[[DefineOwnProperty]].
    assertTrue(Reflect.set(ta, "0", 21, p), "Reflect.set(ta, '0', 21, proxy)");
    assertEq(ta[0], 21, "ta[0] updated via proxy receiver");

    assertTrue(Reflect.defineProperty(p, "0", { value: 33 }), "Reflect.defineProperty(proxy, '0', {value})");
    assertEq(ta[0], 33, "ta[0] updated via defineProperty");
    assertTrue(Reflect.defineProperty(p, "0", { configurable: true, writable: true, enumerable: true, value: 44 }), "Reflect.defineProperty full matching desc");
    assertEq(ta[0], 44, "ta[0] updated to 44");
    assertFalse(Reflect.defineProperty(p, "5", { value: 9 }), "Reflect.defineProperty(proxy, '5', {value}) returns false");

    // BigInt64Array via Proxy.
    var bi = new BigInt64Array([1n, 2n]);
    var pb = new Proxy(bi, {});
    assertTrue(Reflect.set(pb, "0", 9n), "Reflect.set(proxy(BigInt64Array), '0', 9n)");
    assertEq(bi[0], 9n, "bi[0] updated to 9n");
    assertTrue(Reflect.defineProperty(pb, "0", { value: 11n }), "Reflect.defineProperty(proxy(BigInt64Array), '0', {value: 11n})");
    assertEq(bi[0], 11n, "bi[0] updated to 11n");

    // Immutable ArrayBuffer TypedArray via Proxy (ChakraCore extension).
    if (typeof ArrayBuffer.prototype.transferToImmutable === "function") {
        var ab = new ArrayBuffer(4);
        new Uint8Array(ab)[0] = 7;
        var imm = ab.transferToImmutable();
        var ita = new Uint8Array(imm);
        var ip = new Proxy(ita, {});
        assertFalse(Reflect.set(ita, "0", 9), "immutable ta Reflect.set returns false");
        assertFalse(Reflect.set(ip, "0", 9), "immutable proxy(ta) Reflect.set returns false");
        assertTrue(Reflect.defineProperty(ip, "0", { value: 7 }), "immutable proxy(ta) defineProperty same value succeeds");
        assertFalse(Reflect.defineProperty(ip, "0", { value: 9 }), "immutable proxy(ta) defineProperty different value returns false");
        assertFalse(Reflect.defineProperty(ip, "5", { value: 9 }), "immutable proxy(ta) defineProperty OOB returns false");
    }
})();

// 4. TypedArray.prototype.join length capture and toLocaleString(locales, options) forwarding.
(function testTypedArrayJoinAndToLocaleString() {
    var ta = new Float64Array([1234.5, 2000.25]);
    assertEq(ta.toLocaleString("de-DE", { minimumFractionDigits: 2 }), "1.234,50,2.000,25", "Float64Array.toLocaleString de-DE");

    var bi = new BigInt64Array([1234n]);
    assertEq(bi.toLocaleString("de-DE"), "1.234", "BigInt64Array.toLocaleString de-DE");

    if (typeof ArrayBuffer.prototype.resize === "function") {
        var rab = new ArrayBuffer(4, { maxByteLength: 8 });
        var rta = new Uint8Array(rab);
        rta[0] = 1; rta[1] = 2; rta[2] = 3; rta[3] = 4;
        var evil = { toString: function () { rab.resize(1); return "."; } };
        assertEq(rta.join(evil), "1...", "TypedArray.prototype.join captures length before separator ToString");
    }
})();

// 5. Warmed JIT checks for TypedArray Proxy / Reflect.set paths.
(function testJitWarmup() {
    function setViaReflect(target, k, v, recv) {
        return Reflect.set(target, k, v, recv);
    }
    var ta = new Uint8Array([1, 2]);
    var p = new Proxy(ta, {});
    var c = 0;
    for (var i = 0; i < 400; i++) {
        assertTrue(setViaReflect(p, "0", i & 255, p), "JIT proxy Reflect.set valid");
        assertTrue(setViaReflect(ta, "-0", { valueOf: function () { c++; return 1; } }, {}), "JIT ta Reflect.set -0 distinct recv");
    }
    assertEq(c, 0, "JIT distinct recv never converts V for -0");
    assertEq(ta[0], 399 & 255, "JIT proxy wrote final element");
})();

(typeof print === "function" ? print : console.log)("pass");
