//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

function assert(cond, msg) {
    if (!cond) {
        throw new Error("ASSERTION FAILED: " + msg);
    }
}

function assertEqual(actual, expected, msg) {
    if (!Object.is(actual, expected)) {
        throw new Error("ASSERTION FAILED (" + msg + "): expected " + String(expected) + ", got " + String(actual));
    }
}

function assertArrayEqual(actual, expected, msg) {
    assertEqual(actual.length, expected.length, msg + " length");
    for (var i = 0; i < expected.length; i++) {
        assertEqual(actual[i], expected[i], msg + "[" + i + "]");
    }
}

function gc() {
    if (typeof CollectGarbage === "function") {
        CollectGarbage();
    }
}

// 1. Map / Set: -0/+0/NaN/-NaN, TaggedInt vs Float64 vs BigInt, string lengths, delete/re-add, GC stress
(function testMapAndSet() {
    var dv = new DataView(new ArrayBuffer(8));
    dv.setUint32(0, 0xfff80000, false);
    dv.setUint32(4, 0x00000001, false);
    var negNaN = dv.getFloat64(0, false);
    assert(Number.isNaN(negNaN), "negNaN should be NaN");

    // SimpleVarMap -> ComplexVarMap transitions with -0/+0/NaN/-NaN
    var m = new Map();
    m.set(-0, "zero");
    assert(m.has(+0), "Map has(+0) after set(-0)");
    assert(m.has(-0), "Map has(-0) after set(-0)");
    assertEqual(m.get(+0), "zero", "Map get(+0)");
    m.forEach(function (v, k) {
        assertEqual(k, +0, "Map key -0 normalized to +0");
    });

    m.set(NaN, "nan1");
    assertEqual(m.get(negNaN), "nan1", "Map get(-NaN) matches +NaN");
    m.set(negNaN, "nan2");
    assertEqual(m.size, 2, "Map size after -NaN overwrite");
    assertEqual(m.get(NaN), "nan2", "Map get(NaN) after -NaN overwrite");

    // Force promotion to ComplexVarMap with string keys of varied lengths (0, 1, 2, 3, 4..8, >8, NUL)
    var strKeys = ["", "a", "ab", "abc", "abcd", "abcde", "abcdefgh", "abcdefghi_long_key_0123456789", "a\0b", "a\0c"];
    for (var i = 0; i < strKeys.length; i++) {
        m.set(strKeys[i], i + 100);
    }
    gc();
    for (var i = 0; i < strKeys.length; i++) {
        var rebuilt = strKeys[i].slice(0);
        if (strKeys[i].length > 2) {
            rebuilt = strKeys[i].slice(0, 2) + strKeys[i].slice(2);
        }
        assertEqual(m.get(rebuilt), i + 100, "Map lookup rebuilt string len=" + strKeys[i].length);
    }
    assert(!m.has("a\0d"), "Map embedded NUL miss");

    // Number vs BigInt vs String separation
    m.set(1, "int1");
    m.set(1n, "big1");
    m.set("1", "str1");
    var f1 = new Float64Array([1.0])[0];
    assertEqual(m.get(f1), "int1", "Map Float64(1.0) matches int 1");
    assertEqual(m.get(1n), "big1", "Map BigInt(1) distinct");
    assertEqual(m.get("1"), "str1", "Map String('1') distinct");

    // Delete & re-add insertion order, tombstones, compaction, and GC under mutation
    var m2 = new Map();
    for (var i = 0; i < 500; i++) {
        m2.set("k" + i, { idx: i });
    }
    gc();
    for (var i = 0; i < 450; i++) {
        assert(m2.delete("k" + i), "delete k" + i);
    }
    assertEqual(m2.size, 50, "Map size after 450 deletes");
    gc();
    for (var i = 0; i < 200; i++) {
        m2.set("k" + i, { idx: i + 1000 });
    }
    assertEqual(m2.size, 250, "Map size after re-add");
    var order = [];
    m2.forEach(function (v, k) {
        order.push(k);
        if (k === "k460") {
            m2.delete("k461");
            m2.set("k9999", { idx: 9999 });
            gc();
        }
    });
    assertEqual(order[0], "k450", "first remaining key in order");
    assert(order.indexOf("k461") === -1, "deleted during iteration skipped");
    assert(order.indexOf("k9999") !== -1, "added during iteration visited");
    assertEqual(m2.get("k10").idx, 1010, "re-added value intact after GC");

    m2.clear();
    assertEqual(m2.size, 0, "Map clear");
    m2.set("fresh", 42);
    assertEqual(m2.get("fresh"), 42, "Map reuse after clear");

    // Set tests: IntSet -> SimpleVarSet -> ComplexVarSet, -0/+0/NaN/-NaN, delete/re-add
    var s = new Set();
    s.add(10);
    s.add(20);
    s.add(-0);
    assert(s.has(+0), "Set has(+0)");
    s.forEach(function (v) {
        if (v === 0) {
            assertEqual(v, +0, "Set -0 normalized to +0");
        }
    });
    assert(s.delete(10), "Set delete from IntSet");
    assert(!s.has(10), "Set !has after delete");
    s.add(NaN);
    assert(s.has(negNaN), "Set has(-NaN)");
    s.add(negNaN);
    s.add("hello");
    s.add("hello_" + "world_long");
    gc();
    assert(s.has("hell" + "o"), "Set has rebuilt string");
    assert(s.has("hello_world_" + "long"), "Set has rebuilt long string");
    assert(s.delete("hello"), "Set delete string");
    assert(!s.has("hello"), "Set !has deleted string");
    s.add("hello");
    assert(s.has("hello"), "Set re-add string");

    // Map/Set constructor fast path vs overridden prototype adder
    var mCtor = new Map([["a", 1], [-0, 2], ["b", 3]]);
    assertEqual(mCtor.size, 3, "new Map(entries) size");
    assertEqual(mCtor.get(+0), 2, "new Map(entries) -0 normalized");

    if (typeof WScript !== "undefined" && typeof WScript.LoadScript === "function") {
        var otherRealm = WScript.LoadScript("var pairs = [['rx', { v: 11 }], ['ry', 22]];", "samethread");
        var mCross = new Map(otherRealm.pairs);
        assertEqual(mCross.size, 2, "cross-realm new Map size");
        assertEqual(mCross.get("rx").v, 11, "cross-realm new Map object value");
        assertEqual(mCross.get("ry"), 22, "cross-realm new Map primitive value");
    }
    var origSet = Map.prototype.set;
    var customCalls = 0;
    Map.prototype.set = function (k, v) {
        customCalls++;
        return origSet.call(this, k, v + 10);
    };
    try {
        var mCustom = new Map([["x", 5]]);
        assertEqual(customCalls, 1, "overridden Map.prototype.set invoked");
        assertEqual(mCustom.get("x"), 15, "overridden Map.prototype.set result");
    } finally {
        Map.prototype.set = origSet;
    }

    var origAdd = Set.prototype.add;
    var addCalls = 0;
    Set.prototype.add = function (v) {
        addCalls++;
        return origAdd.call(this, v * 2);
    };
    try {
        var sCustom = new Set([3, 4]);
        assertEqual(addCalls, 2, "overridden Set.prototype.add invoked");
        assert(sCustom.has(6) && sCustom.has(8), "overridden Set.prototype.add values");
    } finally {
        Set.prototype.add = origAdd;
    }
})();

// 2. Object: getOwnPropertyDescriptor, defineProperty, assign, keys with Proxy/getters/setters
(function testObjectOps() {
    var o = { a: 1, b: "two" };
    Object.defineProperty(o, "c", { value: 3, writable: false, enumerable: false, configurable: true });
    var getterVal = 42;
    Object.defineProperty(o, "acc", {
        get: function () { return getterVal; },
        set: function (v) { getterVal = v; },
        enumerable: true,
        configurable: true
    });

    var dA = Object.getOwnPropertyDescriptor(o, "a");
    assertEqual(dA.value, 1, "desc a.value");
    assertEqual(dA.writable, true, "desc a.writable");
    assertEqual(dA.enumerable, true, "desc a.enumerable");
    assertEqual(dA.configurable, true, "desc a.configurable");

    var dC = Object.getOwnPropertyDescriptor(o, "c");
    assertEqual(dC.value, 3, "desc c.value");
    assertEqual(dC.writable, false, "desc c.writable");
    assertEqual(dC.enumerable, false, "desc c.enumerable");
    assertEqual(dC.configurable, true, "desc c.configurable");

    var dAcc = Object.getOwnPropertyDescriptor(o, "acc");
    assert(typeof dAcc.get === "function" && typeof dAcc.set === "function", "desc acc getter/setter");
    assertEqual(Object.getOwnPropertyDescriptor(o, "missing"), undefined, "desc missing");

    // Plain PathTypeHandlerNoAttr fast path + non-existent + numeric + inherited
    var proto = { inherited: 99 };
    var plain = Object.create(proto);
    plain.x = 10;
    plain[0] = "zero";
    assertEqual(Object.getOwnPropertyDescriptor(plain, "inherited"), undefined, "inherited is not own");
    assertEqual(Object.getOwnPropertyDescriptor(plain, "x").value, 10, "plain own x");
    assertEqual(Object.getOwnPropertyDescriptor(plain, "0").value, "zero", "plain numeric string 0");
    assertEqual(Object.getOwnPropertyDescriptor(plain, 0).value, "zero", "plain TaggedInt key 0");
    Object.defineProperty(plain, 1, { value: "one", writable: true, enumerable: true, configurable: true });
    assertEqual(Object.getOwnPropertyDescriptor(plain, 1).value, "one", "defineProperty TaggedInt key 1");
    Object.defineProperty(plain, 1.5, { value: "frac", writable: true, enumerable: true, configurable: true });
    assertEqual(Object.getOwnPropertyDescriptor(plain, 1.5).value, "frac", "defineProperty TaggedFloat key 1.5");

    // Proxy trap for getOwnPropertyDescriptor & defineProperty & ownKeys
    var trapLog = [];
    var target = { p: 1 };
    var proxy = new Proxy(target, {
        getOwnPropertyDescriptor: function (t, k) {
            trapLog.push("gopd:" + String(k));
            return Reflect.getOwnPropertyDescriptor(t, k);
        },
        defineProperty: function (t, k, desc) {
            trapLog.push("def:" + String(k));
            return Reflect.defineProperty(t, k, desc);
        },
        ownKeys: function (t) {
            trapLog.push("ownKeys");
            return Reflect.ownKeys(t);
        }
    });
    assertEqual(Object.getOwnPropertyDescriptor(proxy, "p").value, 1, "proxy gopd");
    Object.defineProperty(proxy, "q", { value: 2, writable: true, enumerable: true, configurable: true });
    assertArrayEqual(Object.keys(proxy), ["p", "q"], "proxy Object.keys");
    assertArrayEqual(trapLog, ["gopd:p", "def:q", "ownKeys", "gopd:p", "gopd:q"], "proxy trap order");

    // defineProperty on non-extensible & non-configurable & array length
    var frozen = Object.freeze({ x: 1 });
    var threw = false;
    try {
        Object.defineProperty(frozen, "y", { value: 2 });
    } catch (e) {
        threw = e instanceof TypeError;
    }
    assert(threw, "defineProperty on frozen throws TypeError");

    // Object.assign with getter deleting subsequent source property + target setter + Symbols
    var sym = Symbol("s");
    var src = {
        get a() {
            delete this.b;
            return 100;
        },
        b: 200,
        c: 300
    };
    src[sym] = "symval";
    Object.defineProperty(src, "hidden", { value: 999, enumerable: false });
    var targetEvents = [];
    var dst = {
        set c(v) { targetEvents.push("set_c:" + v); }
    };
    Object.assign(dst, src, { d: 400 });
    assertEqual(dst.a, 100, "assign getter a");
    assert(!("b" in dst), "assign deleted b skipped");
    assertArrayEqual(targetEvents, ["set_c:300"], "assign invoked target setter");
    assertEqual(dst[sym], "symval", "assign copied Symbol");
    assert(!("hidden" in dst), "assign skipped non-enumerable");
    assertEqual(dst.d, 400, "assign second source");

    // Object.keys index ordering + GC stress
    var ordered = {};
    ordered.z = 1;
    ordered[10] = 2;
    ordered[2] = 3;
    ordered.a = 4;
    ordered[sym] = 5;
    gc();
    assertArrayEqual(Object.keys(ordered), ["2", "10", "z", "a"], "Object.keys ES2025 order");
})();

// 3. Date boundaries
(function testDateBoundaries() {
    var d0 = new Date(0);
    assertEqual(d0.getTime(), 0, "Date(0)");
    var dNeg0 = new Date(-0);
    assertEqual(dNeg0.getTime(), +0, "Date(-0) normalized to +0");
    var dMax = new Date(8640000000000000);
    assertEqual(dMax.getTime(), 8640000000000000, "Date max");
    var dMin = new Date(-8640000000000000);
    assertEqual(dMin.getTime(), -8640000000000000, "Date min");
    assert(Number.isNaN(new Date(8640000000000001).getTime()), "Date > max is NaN");
    assert(Number.isNaN(new Date(-8640000000000001).getTime()), "Date < min is NaN");
    var iso = new Date("2024-01-15T12:34:56.789Z");
    assertEqual(iso.getUTCFullYear(), 2024, "ISO year");
    assertEqual(iso.getUTCMonth(), 0, "ISO month");
    assertEqual(iso.getUTCDate(), 15, "ISO date");
    assertEqual(iso.getUTCHours(), 12, "ISO hours");
})();

// 4. JSON replacer / reviver / roundtrip
(function testJSON() {
    var obj = { a: 1, b: "txt", drop: 99, arr: [1, 2, 3], neg0: -0 };
    var str = JSON.stringify(obj, function (k, v) {
        if (k === "drop") return undefined;
        return v;
    });
    assertEqual(str, '{"a":1,"b":"txt","arr":[1,2,3],"neg0":0}', "JSON replacer");

    var parsed = JSON.parse(str, function (k, v) {
        if (k === "a") return v + 10;
        if (k === "b") return undefined;
        return v;
    });
    assertEqual(parsed.a, 11, "JSON reviver transformed a");
    assert(!("b" in parsed), "JSON reviver deleted b");
    assertArrayEqual(parsed.arr, [1, 2, 3], "JSON reviver arr");
    gc();
})();

// 5. Promise chains & species/constructor overrides
(function testPromises() {
    var p = Promise.resolve(0);
    for (var i = 0; i < 1200; i++) {
        p = p.then(function (v) { return v + 1; });
    }
    gc();

    var origSpeciesDesc = Object.getOwnPropertyDescriptor(Promise, Symbol.species);
    var speciesCalled = 0;
    function SubPromise(exec) {
        return new Promise(exec);
    }
    Object.defineProperty(Promise, Symbol.species, {
        get: function () {
            speciesCalled++;
            return SubPromise;
        },
        configurable: true
    });
    try {
        Promise.resolve(1).then(function (x) { return x + 1; });
        assertEqual(speciesCalled, 1, "overridden Promise[Symbol.species] invoked");
    } finally {
        Object.defineProperty(Promise, Symbol.species, origSpeciesDesc);
    }

    var origCtorDesc = Object.getOwnPropertyDescriptor(Promise.prototype, "constructor");
    var ctorGetterCalled = 0;
    Object.defineProperty(Promise.prototype, "constructor", {
        get: function () {
            ctorGetterCalled++;
            return Promise;
        },
        configurable: true
    });
    try {
        Promise.resolve(1).then(function (x) { return x; });
        assertEqual(ctorGetterCalled, 1, "overridden Promise.prototype.constructor getter invoked");
    } finally {
        Object.defineProperty(Promise.prototype, "constructor", origCtorDesc);
    }

    var chainDone = false;
    p.then(function (finalVal) {
        assertEqual(finalVal, 1200, "1200-step promise chain result");
        chainDone = true;
    });
})();

print("pass");
