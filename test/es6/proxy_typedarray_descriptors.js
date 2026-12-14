//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// Regression coverage for Proxy -> TypedArray descriptor and internal method forwarding (ES2025 10.4.5 / 10.5):
// - DefineOwnPropertyDescriptor forwarding to DefineOwnPropertyForTypedArray
// - GetPropertyQuery / GetPropertyReferenceQuery numeric index no-proto lookup (e.g. destructuring)
// - PreventExtensions / Seal / Freeze on RAB and length-tracking GSAB TypedArray targets
// - Detached, shrunk RAB, immutable buffer, BigInt64Array, Float16Array, nested Proxy, and trap invariants

function assertEq(actual, expected, msg) {
    if (actual !== expected) {
        throw new Error(msg + ": expected " + String(expected) + ", got " + String(actual));
    }
}

function assertTrue(val, msg) {
    assertEq(val, true, msg);
}

function assertFalse(val, msg) {
    assertEq(val, false, msg);
}

function assertArrayEq(actual, expected, msg) {
    assertEq(actual.length, expected.length, msg + " length");
    for (var i = 0; i < expected.length; i++) {
        assertEq(actual[i], expected[i], msg + "[" + i + "]");
    }
}

function assertThrows(fn, ErrCtor, msg) {
    var threw = false;
    try {
        fn();
    } catch (e) {
        if (e instanceof ErrCtor) {
            threw = true;
        } else {
            throw new Error(msg + ": expected " + ErrCtor.name + ", got " + e);
        }
    }
    if (!threw) {
        throw new Error(msg + ": expected " + ErrCtor.name + ", did not throw");
    }
}

function hasOwn(o, k) {
    return Object.prototype.hasOwnProperty.call(o, k);
}

// 1. No-trap [[DefineOwnProperty]] on fixed-length TypedArray targets.
(function testNoTrapDefineProperty() {
    var ta = new Int32Array([10, 20]);
    var p = new Proxy(ta, {});

    // Non-configurable / non-writable / non-enumerable / accessor descriptors must return false (not throw).
    assertFalse(Reflect.defineProperty(p, "0", { configurable: false }), "Reflect.defineProperty configurable:false");
    assertFalse(Reflect.defineProperty(p, "0", { writable: false }), "Reflect.defineProperty writable:false");
    assertFalse(Reflect.defineProperty(p, "0", { enumerable: false }), "Reflect.defineProperty enumerable:false");
    assertFalse(Reflect.defineProperty(p, "0", { get: function () { return 1; } }), "Reflect.defineProperty accessor");

    // Attribute rejection must happen before converting value.
    assertFalse(Reflect.defineProperty(p, "0", {
        configurable: false,
        value: { valueOf: function () { throw new Error("should-not-run"); } }
    }), "configurable:false rejects before value conversion");

    assertThrows(function () {
        Object.defineProperty(p, "0", { configurable: false });
    }, TypeError, "Object.defineProperty configurable:false throws");

    // Compatible value/attribute definitions succeed and mutate the backing TypedArray.
    assertTrue(Reflect.defineProperty(p, "0", { value: 99 }), "Reflect.defineProperty {value:99}");
    assertEq(ta[0], 99, "ta[0] updated to 99");
    assertTrue(Reflect.defineProperty(p, "0", {
        configurable: true,
        writable: true,
        enumerable: true,
        value: 7
    }), "Reflect.defineProperty full matching attributes");
    assertEq(ta[0], 7, "ta[0] updated to 7");

    // Out-of-bounds and canonical numeric index strings return false and create no own property.
    var badKeys = ["5", "-0", "-1", "1.5", "NaN", "Infinity", "-Infinity", "4294967295", "4294967296"];
    for (var i = 0; i < badKeys.length; i++) {
        var k = badKeys[i];
        assertFalse(Reflect.defineProperty(p, k, { value: 1 }), "Reflect.defineProperty bad key " + k);
        assertFalse(hasOwn(ta, k), "no own property created for " + k);
        assertThrows(function () {
            Object.defineProperty(p, k, { value: 1 });
        }, TypeError, "Object.defineProperty bad key " + k);
    }

    // Non-numeric string and symbol expandos still work on extensible targets.
    var sym = Symbol("s");
    assertTrue(Reflect.defineProperty(p, "foo", { value: 123, configurable: true, writable: true, enumerable: true }), "expando string");
    assertTrue(Reflect.defineProperty(p, sym, { value: 456, configurable: true }), "expando symbol");
    assertEq(ta.foo, 123, "ta.foo");
    assertEq(ta[sym], 456, "ta[sym]");

    // BigInt64Array.
    var bi = new BigInt64Array([10n, 20n]);
    var pb = new Proxy(bi, {});
    assertFalse(Reflect.defineProperty(pb, "0", { configurable: false }), "BigInt64Array configurable:false");
    assertTrue(Reflect.defineProperty(pb, "0", { value: 99n }), "BigInt64Array value:99n");
    assertEq(bi[0], 99n, "bi[0] updated");
    assertThrows(function () { Reflect.defineProperty(pb, "0", { value: 1 }); }, TypeError, "BigInt64Array number value throws");
    assertFalse(Reflect.defineProperty(pb, "-0", { value: 1n }), "BigInt64Array -0");

    // Float16Array (when supported).
    if (typeof Float16Array === "function") {
        var f16 = new Float16Array([1.5, 2.5]);
        var pf = new Proxy(f16, {});
        assertFalse(Reflect.defineProperty(pf, "0", { configurable: false }), "Float16Array configurable:false");
        assertTrue(Reflect.defineProperty(pf, "0", { value: 3.5 }), "Float16Array value:3.5");
        assertEq(f16[0], 3.5, "f16[0] updated");
    }

    // Nested Proxy(Proxy(ta)).
    var pp = new Proxy(new Proxy(ta, {}), {});
    assertFalse(Reflect.defineProperty(pp, "0", { configurable: false }), "nested proxy configurable:false");
    assertFalse(Reflect.defineProperty(pp, "-0", { value: 1 }), "nested proxy -0");
    assertTrue(Reflect.defineProperty(pp, "0", { value: 42 }), "nested proxy value:42");
    assertEq(ta[0], 42, "nested proxy mutated ta[0]");
})();

// 2. [[GetOwnProperty]], [[Get]], [[HasProperty]], [[Delete]], [[OwnPropertyKeys]] with prototype pollution.
(function testInternalMethodsWithPrototypeKeys() {
    var ta = new Int32Array([10, 20]);
    Object.defineProperty(ta, "exp", { value: "own", writable: true, enumerable: true, configurable: true });
    var sym = Symbol("ownSym");
    ta[sym] = "symVal";
    var p = new Proxy(ta, {});

    Object.prototype[5] = "proto5";
    Object.prototype["-0"] = "proto-0";
    Object.prototype["-1"] = "proto-1";
    Object.prototype["1.5"] = "proto1.5";
    Object.prototype["NaN"] = "protoNaN";
    Object.prototype["4294967295"] = "protoMax32";
    Object.prototype["4294967296"] = "protoOver32";
    try {
        var d0 = Reflect.getOwnPropertyDescriptor(p, "0");
        assertEq(d0.value, 10, "gOPD 0 value");
        assertTrue(d0.writable, "gOPD 0 writable");
        assertTrue(d0.enumerable, "gOPD 0 enumerable");
        assertTrue(d0.configurable, "gOPD 0 configurable");

        // Destructuring uses PropertyId-based GetPropertyQuery on Proxy.
        var { 0: x0, 5: x5 } = p;
        assertEq(x0, 10, "destructure {0:x0}");
        assertEq(x5, undefined, "destructure {5:x5} ignores Object.prototype[5]");

        var nestedP = new Proxy(p, {});
        var { 5: nx5 } = nestedP;
        assertEq(nx5, undefined, "nested destructure {5:nx5} ignores Object.prototype[5]");

        var keys = ["5", "-0", "-1", "1.5", "NaN", "4294967295", "4294967296"];
        for (var i = 0; i < keys.length; i++) {
            var k = keys[i];
            assertEq(Reflect.getOwnPropertyDescriptor(p, k), undefined, "gOPD " + k);
            assertEq(p[k], undefined, "p[" + k + "]");
            assertEq(Reflect.get(p, k), undefined, "Reflect.get " + k);
            assertFalse(k in p, k + " in p");
            assertFalse(Reflect.has(p, k), "Reflect.has " + k);
            assertFalse(hasOwn(p, k), "hasOwn " + k);
            assertTrue(Reflect.deleteProperty(p, k), "Reflect.deleteProperty " + k);
        }

        assertEq(p[0], 10, "p[0]");
        assertEq(p["0"], 10, "p['0']");
        assertTrue("0" in p, "'0' in p");
        assertTrue(hasOwn(p, "0"), "hasOwn '0'");
        assertFalse(Reflect.deleteProperty(p, "0"), "Reflect.deleteProperty '0' false");
        assertThrows(function () { "use strict"; return delete p[0]; }, TypeError, "strict delete p[0]");
        assertThrows(function () { "use strict"; return delete p["0"]; }, TypeError, "strict delete p['0']");
        assertTrue((function () { "use strict"; return delete p["-0"]; })(), "strict delete p['-0']");
        assertTrue((function () { "use strict"; return delete p[5]; })(), "strict delete p[5]");

        assertArrayEq(Reflect.ownKeys(p), ["0", "1", "exp", sym], "Reflect.ownKeys");
        assertArrayEq(Object.getOwnPropertyNames(p), ["0", "1", "exp"], "Object.getOwnPropertyNames");
        assertArrayEq(Object.getOwnPropertySymbols(p), [sym], "Object.getOwnPropertySymbols");
        assertArrayEq(Object.keys(p), ["0", "1", "exp"], "Object.keys");
    } finally {
        delete Object.prototype[5];
        delete Object.prototype["-0"];
        delete Object.prototype["-1"];
        delete Object.prototype["1.5"];
        delete Object.prototype["NaN"];
        delete Object.prototype["4294967295"];
        delete Object.prototype["4294967296"];
    }

    var forInKeys = [];
    for (var fk in p) {
        forInKeys.push(fk);
    }
    assertArrayEq(forInKeys, ["0", "1", "exp"], "for-in keys");
})();

// 3. [[Set]] forwarding and receiver interactions.
(function testSetForwarding() {
    var ta = new Int32Array([1, 2]);
    var p = new Proxy(ta, {});

    assertTrue(Reflect.set(p, "0", 5), "Reflect.set p '0'");
    assertEq(ta[0], 5, "ta[0] == 5");
    assertTrue(Reflect.set(ta, "0", 77, p), "Reflect.set(ta, '0', 77, p)");
    assertEq(ta[0], 77, "ta[0] == 77 via proxy receiver");
    assertTrue(Reflect.set(ta, "-0", 88, p), "Reflect.set(ta, '-0', 88, p)");
    assertFalse(hasOwn(ta, "-0"), "ta does not gain '-0'");

    var plain = { "0": 1, "-0": 1 };
    assertTrue(Reflect.set(plain, "0", 9, p), "Reflect.set(plain, '0', 9, p)");
    assertEq(ta[0], 9, "ta[0] == 9 via plain->proxy");
    assertFalse(Reflect.set(plain, "-0", 9, p), "Reflect.set(plain, '-0', 9, p) returns false");
    assertFalse(hasOwn(ta, "-0"), "ta does not gain '-0' via plain->proxy");

    // Distinct plain receiver with Proxy(ta) target.
    var recv = {};
    var converted = 0;
    var objVal = { valueOf: function () { converted++; return 123; } };
    assertTrue(Reflect.set(p, "0", objVal, recv), "Reflect.set(p, '0', objVal, recv)");
    assertEq(converted, 0, "distinct receiver skips valueOf");
    assertEq(typeof recv[0], "object", "distinct receiver stores original object");
    assertEq(ta[0], 9, "ta[0] unchanged");
    assertTrue(Reflect.set(p, "5", objVal, recv), "Reflect.set(p, '5', objVal, recv)");
    assertEq(converted, 0, "distinct receiver OOB skips valueOf");
    assertFalse(hasOwn(recv, "5"), "distinct receiver does not gain OOB '5'");
})();

// 4. Proxy traps and invariant checks on TypedArray targets.
(function testProxyTrapsAndInvariants() {
    var ta = new Int32Array([1, 2]);

    // defineProperty trap invariants.
    var pDefTrue = new Proxy(ta, { defineProperty: function () { return true; } });
    assertThrows(function () { Reflect.defineProperty(pDefTrue, "0", { configurable: false }); }, TypeError, "trap defineProperty configurable:false on existing configurable");
    assertThrows(function () { Reflect.defineProperty(pDefTrue, "5", { configurable: false }); }, TypeError, "trap defineProperty configurable:false on missing");
    assertTrue(Reflect.defineProperty(pDefTrue, "0", { writable: false }), "trap defineProperty writable:false on configurable:true");
    assertTrue(Reflect.defineProperty(pDefTrue, "5", { value: 1 }), "trap defineProperty OOB value:1");

    var pDefFalse = new Proxy(ta, { defineProperty: function () { return false; } });
    assertFalse(Reflect.defineProperty(pDefFalse, "0", { value: 9 }), "trap defineProperty false Reflect");
    assertThrows(function () { Object.defineProperty(pDefFalse, "0", { value: 9 }); }, TypeError, "trap defineProperty false Object");

    // gOPD / deleteProperty traps on extensible TA.
    assertEq(Reflect.getOwnPropertyDescriptor(new Proxy(ta, { getOwnPropertyDescriptor: function () { return undefined; } }), "0"), undefined, "gOPD undef on extensible TA");
    assertThrows(function () {
        Reflect.getOwnPropertyDescriptor(new Proxy(ta, {
            getOwnPropertyDescriptor: function () { return { value: 1, writable: true, enumerable: true, configurable: false }; }
        }), "0");
    }, TypeError, "gOPD non-configurable on extensible TA");
    assertTrue(Reflect.deleteProperty(new Proxy(ta, { deleteProperty: function () { return true; } }), "0"), "deleteProperty trap true on extensible TA");

    // Seal / freeze fail on non-empty fixed TA via proxy.
    assertThrows(function () { Object.seal(new Proxy(ta, {})); }, TypeError, "Object.seal(Proxy(ta))");
    assertThrows(function () { Object.freeze(new Proxy(ta, {})); }, TypeError, "Object.freeze(Proxy(ta))");
    assertFalse(Object.isSealed(new Proxy(ta, {})), "Object.isSealed after failed seal");
    assertFalse(Object.isFrozen(new Proxy(ta, {})), "Object.isFrozen after failed freeze");

    // Non-extensible fixed TA invariants.
    var taNE = new Int32Array([1, 2]);
    assertTrue(Reflect.preventExtensions(taNE), "preventExtensions fixed TA");
    assertThrows(function () { Reflect.ownKeys(new Proxy(taNE, { ownKeys: function () { return ["1"]; } })); }, TypeError, "ownKeys omit on non-ext TA");
    assertThrows(function () { Reflect.ownKeys(new Proxy(taNE, { ownKeys: function () { return ["0", "1", "2"]; } })); }, TypeError, "ownKeys extra on non-ext TA");
    assertArrayEq(Reflect.ownKeys(new Proxy(taNE, { ownKeys: function () { return ["0", "1"]; } })), ["0", "1"], "ownKeys exact on non-ext TA");
    assertThrows(function () { Reflect.getOwnPropertyDescriptor(new Proxy(taNE, { getOwnPropertyDescriptor: function () { return undefined; } }), "0"); }, TypeError, "gOPD undef on non-ext TA");
    assertThrows(function () { Reflect.deleteProperty(new Proxy(taNE, { deleteProperty: function () { return true; } }), "0"); }, TypeError, "deleteProperty true on non-ext TA");
    assertThrows(function () { Reflect.has(new Proxy(taNE, { has: function () { return false; } }), "0"); }, TypeError, "has false on non-ext TA");
})();

// 5. Resizable ArrayBuffer (RAB) and Growable SharedArrayBuffer (GSAB) via Proxy.
if (typeof ArrayBuffer.prototype.resize === "function") {
    (function testResizableArrayBufferProxy() {
        var rab = new ArrayBuffer(8, { maxByteLength: 16 });
        var rta = new Int32Array(rab);
        rta[0] = 11;
        rta[1] = 22;
        var rp = new Proxy(rta, {});

        assertFalse(Reflect.preventExtensions(rp), "RAB length-tracking preventExtensions false");
        assertTrue(Reflect.isExtensible(rp), "RAB length-tracking stays extensible");
        assertThrows(function () { Object.preventExtensions(rp); }, TypeError, "RAB Object.preventExtensions throws");
        assertThrows(function () { Object.seal(rp); }, TypeError, "RAB Object.seal throws");
        assertThrows(function () { Object.freeze(rp); }, TypeError, "RAB Object.freeze throws");

        // 0-length RAB still cannot be made non-extensible / sealed / frozen.
        var rab0 = new ArrayBuffer(0, { maxByteLength: 8 });
        var rp0 = new Proxy(new Int32Array(rab0), {});
        assertFalse(Reflect.preventExtensions(rp0), "RAB0 preventExtensions false");
        assertTrue(Reflect.isExtensible(rp0), "RAB0 stays extensible");
        assertThrows(function () { Object.seal(rp0); }, TypeError, "RAB0 Object.seal throws");
        assertThrows(function () { Object.freeze(rp0); }, TypeError, "RAB0 Object.freeze throws");

        // Fixed-length RAB view is also non-preventable (RAB can shrink).
        var rtaFixed = new Int32Array(rab, 0, 1);
        var rpFixed = new Proxy(rtaFixed, {});
        assertFalse(Reflect.preventExtensions(rpFixed), "RAB fixed-length preventExtensions false");
        assertTrue(Reflect.isExtensible(rpFixed), "RAB fixed-length stays extensible");

        // Nested Proxy over RAB TA.
        var rpp = new Proxy(rp, {});
        assertFalse(Reflect.preventExtensions(rpp), "nested RAB preventExtensions false");
        assertThrows(function () { Object.seal(rpp); }, TypeError, "nested RAB Object.seal throws");

        // preventExtensions trap on RAB proxy.
        assertThrows(function () {
            Reflect.preventExtensions(new Proxy(rta, { preventExtensions: function () { return true; } }));
        }, TypeError, "RAB preventExtensions trap true throws");
        assertFalse(Reflect.preventExtensions(new Proxy(rta, {
            preventExtensions: function (t) { return Reflect.preventExtensions(t); }
        })), "RAB preventExtensions trap forwarding");

        // Shrink RAB to 0 -> view goes out of bounds.
        rab.resize(0);
        Object.prototype[0] = "proto0";
        try {
            assertEq(rp[0], undefined, "shrunk RAB rp[0]");
            assertEq(Reflect.get(rp, "0"), undefined, "shrunk RAB Reflect.get");
            var { 0: shrunkVal } = rp;
            assertEq(shrunkVal, undefined, "shrunk RAB destructure");
            assertFalse("0" in rp, "shrunk RAB '0' in rp");
            assertEq(Reflect.getOwnPropertyDescriptor(rp, "0"), undefined, "shrunk RAB gOPD");
            assertArrayEq(Reflect.ownKeys(rp), [], "shrunk RAB ownKeys");
            assertTrue(Reflect.deleteProperty(rp, "0"), "shrunk RAB deleteProperty");
            assertFalse(Reflect.defineProperty(rp, "0", { value: 1 }), "shrunk RAB defineProperty value");
            assertFalse(Reflect.defineProperty(rp, "0", { configurable: false }), "shrunk RAB defineProperty configurable:false");
        } finally {
            delete Object.prototype[0];
        }

        // Grow RAB back -> elements become valid again.
        rab.resize(12);
        assertArrayEq(Reflect.ownKeys(rp), ["0", "1", "2"], "regrown RAB ownKeys");
        assertTrue(Reflect.defineProperty(rp, "2", { value: 33 }), "regrown RAB defineProperty");
        assertEq(rta[2], 33, "regrown rta[2]");
    })();
}

if (typeof SharedArrayBuffer === "function") {
    (function testGrowableSharedArrayBufferProxy() {
        var gsab;
        try {
            gsab = new SharedArrayBuffer(8, { maxByteLength: 16 });
        } catch (e) {
            gsab = null;
        }
        if (gsab) {
            var gtaLen = new Int32Array(gsab);
            var gtaFix = new Int32Array(gsab, 0, 1);
            assertFalse(Reflect.preventExtensions(new Proxy(gtaLen, {})), "GSAB length-tracking preventExtensions false");
            assertTrue(Reflect.isExtensible(gtaLen), "GSAB length-tracking stays extensible");
            assertTrue(Reflect.preventExtensions(new Proxy(gtaFix, {})), "GSAB fixed-length preventExtensions true");
            assertFalse(Reflect.isExtensible(gtaFix), "GSAB fixed-length becomes non-extensible");
        }
    })();
}

// 6. Detached TypedArray via Proxy.
if (typeof ArrayBuffer.prototype.transfer === "function") {
    (function testDetachedTypedArrayProxy() {
        var ab = new ArrayBuffer(8);
        var ta = new Int32Array(ab);
        ab.transfer();
        var p = new Proxy(ta, {});

        Object.prototype[0] = "proto0";
        try {
            assertEq(p[0], undefined, "detached p[0]");
            assertEq(Reflect.get(p, "0"), undefined, "detached Reflect.get");
            var { 0: dv } = p;
            assertEq(dv, undefined, "detached destructure");
            assertFalse("0" in p, "detached '0' in p");
            assertEq(Reflect.getOwnPropertyDescriptor(p, "0"), undefined, "detached gOPD");
            assertArrayEq(Reflect.ownKeys(p), [], "detached ownKeys");
            assertTrue(Reflect.deleteProperty(p, "0"), "detached deleteProperty");
            assertTrue((function () { "use strict"; return delete p[0]; })(), "detached strict delete p[0]");
            assertFalse(Reflect.defineProperty(p, "0", { value: 1 }), "detached defineProperty value");
            assertFalse(Reflect.defineProperty(p, "0", { configurable: false }), "detached defineProperty configurable:false");
        } finally {
            delete Object.prototype[0];
        }

        assertTrue(Reflect.preventExtensions(p), "detached preventExtensions true");
        assertFalse(Reflect.isExtensible(p), "detached becomes non-extensible");
        assertTrue(Object.isSealed(p), "detached isSealed after preventExtensions");
        assertTrue(Object.isFrozen(p), "detached isFrozen after preventExtensions");

        // valueOf detaching mid-defineProperty.
        var ab2 = new ArrayBuffer(8);
        var ta2 = new Int32Array(ab2);
        var p2 = new Proxy(ta2, {});
        assertTrue(Reflect.defineProperty(p2, "0", {
            value: { valueOf: function () { ab2.transfer(); return 42; } }
        }), "valueOf detaching mid-defineProperty returns true per IntegerIndexedElementSet");

        // Detached RAB TypedArray cannot be made non-extensible.
        if (typeof ArrayBuffer.prototype.resize === "function") {
            var rab = new ArrayBuffer(8, { maxByteLength: 16 });
            var rta = new Int32Array(rab);
            rab.transfer();
            var rp = new Proxy(rta, {});
            assertFalse(Reflect.preventExtensions(rp), "detached RAB proxy preventExtensions false");
            assertTrue(Reflect.isExtensible(rp), "detached RAB proxy stays extensible");
        }
    })();
}

// 7. Immutable ArrayBuffer TypedArray via Proxy (ChakraCore extension).
if (typeof ArrayBuffer.prototype.transferToImmutable === "function") {
    (function testImmutableArrayBufferProxy() {
        var ab = new ArrayBuffer(8);
        new Int32Array(ab)[0] = 7;
        new Int32Array(ab)[1] = 8;
        var imm = ab.transferToImmutable();
        var ita = new Int32Array(imm);
        var ip = new Proxy(ita, {});

        var d0 = Reflect.getOwnPropertyDescriptor(ip, "0");
        assertEq(d0.value, 7, "immutable gOPD 0 value");
        assertFalse(d0.writable, "immutable gOPD 0 writable:false");
        assertTrue(d0.enumerable, "immutable gOPD 0 enumerable:true");
        assertFalse(d0.configurable, "immutable gOPD 0 configurable:false");

        assertTrue(Reflect.defineProperty(ip, "0", { value: 7 }), "immutable defineProperty SameValue");
        assertTrue(Reflect.defineProperty(ip, "0", { configurable: false }), "immutable defineProperty configurable:false");
        assertFalse(Reflect.defineProperty(ip, "0", { configurable: true }), "immutable defineProperty configurable:true");
        assertFalse(Reflect.defineProperty(ip, "0", { writable: true }), "immutable defineProperty writable:true");
        assertFalse(Reflect.defineProperty(ip, "0", { value: 9 }), "immutable defineProperty different value");
        assertFalse(Reflect.defineProperty(ip, "5", { value: 9 }), "immutable defineProperty OOB");
        assertFalse(Reflect.defineProperty(ip, "-0", { value: 9 }), "immutable defineProperty -0");

        assertFalse(Reflect.set(ip, "0", 9), "immutable Reflect.set");
        assertFalse(Reflect.deleteProperty(ip, "0"), "immutable Reflect.deleteProperty");
        assertThrows(function () {
            Reflect.ownKeys(new Proxy(ita, { ownKeys: function () { return ["0"]; } }));
        }, TypeError, "immutable ownKeys omitting non-configurable index throws");

        assertEq(Object.seal(ip), ip, "Object.seal(immutable Proxy) succeeds");
        assertEq(Object.freeze(ip), ip, "Object.freeze(immutable Proxy) succeeds");
    })();
}

// 8. Warmed JIT checks.
(function testJitWarmup() {
    function defConfigFalse(proxy, key) {
        return Reflect.defineProperty(proxy, key, { configurable: false });
    }
    function readOOB(proxy) {
        var { 5: v } = proxy;
        return v;
    }
    var ta = new Int32Array([1, 2]);
    var p = new Proxy(ta, {});
    Object.prototype[5] = "proto5";
    try {
        for (var i = 0; i < 400; i++) {
            assertFalse(defConfigFalse(p, "0"), "JIT Reflect.defineProperty configurable:false");
            assertEq(readOOB(p), undefined, "JIT destructure OOB");
        }
    } finally {
        delete Object.prototype[5];
    }
})();

(typeof print === "function" ? print : console.log)("pass");
