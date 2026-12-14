//-------------------------------------------------------------------------------------------------------
// Copyright (C) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

function assertSame(actual, expected, msg) {
    if (actual !== expected) {
        throw new Error("FAIL: " + msg + " (expected " + String(expected) + ", got " + String(actual) + ")");
    }
}

function assertThrows(fn, ErrCtor, msg) {
    var threw = false;
    try {
        fn();
    } catch (e) {
        threw = true;
        if (ErrCtor && !(e instanceof ErrCtor)) {
            throw new Error("FAIL: " + msg + " threw wrong error type: " + e);
        }
    }
    if (!threw) {
        throw new Error("FAIL: " + msg + " did not throw");
    }
}

// 1. Primitive LHS must NOT invoke C.prototype getter (ES2025 7.3.21 OrdinaryHasInstance step 3)
(function testPrimitivePrototypeGetter() {
    var primitives = [undefined, null, true, false, 0, -0, 1.5, NaN, "", "abc", Symbol("s"), 1n];

    var getterCalls = 0;
    var nonCtor = () => {};
    Object.defineProperty(nonCtor, "prototype", {
        configurable: true,
        get: function () {
            getterCalls++;
            throw new Error("prototype getter called");
        }
    });

    for (var i = 0; i < primitives.length; i++) {
        assertSame(primitives[i] instanceof nonCtor, false, "primitive instanceof nonCtor #" + i);
        assertSame(Function.prototype[Symbol.hasInstance].call(nonCtor, primitives[i]), false, "direct @@hasInstance primitive #" + i);
    }
    assertSame(getterCalls, 0, "primitive LHS must never invoke prototype getter");
    assertThrows(function () { return ({}) instanceof nonCtor; }, Error, "object LHS invokes prototype getter");
    assertSame(getterCalls, 1, "object LHS invoked prototype getter once");

    // Callable Proxy with prototype getter
    var proxyCalls = 0;
    var proxyFn = new Proxy(function () {}, {
        get: function (t, p) {
            if (p === "prototype") {
                proxyCalls++;
                throw new Error("proxy prototype trap");
            }
            return Reflect.get(t, p);
        }
    });
    for (var j = 0; j < primitives.length; j++) {
        assertSame(primitives[j] instanceof proxyFn, false, "primitive instanceof proxyFn #" + j);
        assertSame(Function.prototype[Symbol.hasInstance].call(proxyFn, primitives[j]), false, "direct @@hasInstance proxyFn primitive #" + j);
    }
    assertSame(proxyCalls, 0, "primitive LHS must not trigger proxy prototype trap");
    assertThrows(function () { return ({}) instanceof proxyFn; }, Error, "object LHS triggers proxy prototype trap");
    assertSame(proxyCalls, 1, "object LHS triggered proxy prototype trap once");

    // Non-callable Proxy throws TypeError even for primitive LHS
    var nonCallableProxy = new Proxy({}, {});
    assertThrows(function () { return 0 instanceof nonCallableProxy; }, TypeError, "0 instanceof non-callable proxy");
    assertThrows(function () { return ({}) instanceof nonCallableProxy; }, TypeError, "obj instanceof non-callable proxy");

    // Revoked callable Proxy: instanceof throws on GetMethod, direct Function.prototype[@@hasInstance] returns false on primitive
    var rev = Proxy.revocable(function () {}, {});
    rev.revoke();
    assertThrows(function () { return 0 instanceof rev.proxy; }, TypeError, "0 instanceof revoked proxy");
    assertSame(Function.prototype[Symbol.hasInstance].call(rev.proxy, 0), false, "direct @@hasInstance revoked proxy primitive");
    assertThrows(function () { return Function.prototype[Symbol.hasInstance].call(rev.proxy, {}); }, TypeError, "direct @@hasInstance revoked proxy object");

    // Function.prototype itself with prototype getter
    var fnProtoCalls = 0;
    Object.defineProperty(Function.prototype, "prototype", {
        configurable: true,
        get: function () {
            fnProtoCalls++;
            throw new Error("Function.prototype.prototype getter");
        }
    });
    try {
        for (var k = 0; k < primitives.length; k++) {
            assertSame(primitives[k] instanceof Function.prototype, false, "primitive instanceof Function.prototype #" + k);
        }
        assertSame(fnProtoCalls, 0, "Function.prototype.prototype getter not called for primitives");
        assertThrows(function () { return ({}) instanceof Function.prototype; }, Error, "object instanceof Function.prototype invokes getter");
        assertSame(fnProtoCalls, 1, "Function.prototype.prototype getter called once for object");
    } finally {
        delete Function.prototype.prototype;
    }
})();

// 2. Symbol.hasInstance lookup order: own, inherited, null/undefined, BoundFunction, Proxy
(function testSymbolHasInstanceLookup() {
    // null and undefined Symbol.hasInstance fall back to OrdinaryHasInstance (ES2025 13.10.2 / GetMethod)
    function CtorNull() {}
    Object.defineProperty(CtorNull, Symbol.hasInstance, { configurable: true, value: null });
    assertSame(new CtorNull() instanceof CtorNull, true, "CtorNull fallback true");
    assertSame(({}) instanceof CtorNull, false, "CtorNull fallback false");
    assertSame(0 instanceof CtorNull, false, "CtorNull fallback primitive");

    var nonCallableNull = {};
    Object.defineProperty(nonCallableNull, Symbol.hasInstance, { value: null });
    assertThrows(function () { return ({}) instanceof nonCallableNull; }, TypeError, "non-callable with null @@hasInstance throws");

    Object.defineProperty(CtorNull, Symbol.hasInstance, { configurable: true, value: undefined });
    assertSame(new CtorNull() instanceof CtorNull, true, "CtorNull undefined fallback true");

    // BoundFunction: own [Symbol.hasInstance] MUST be checked BEFORE unwrapping [[BoundTargetFunction]]
    function TargetFn() {}
    var boundWithOwn = TargetFn.bind();
    var boundLog = [];
    Object.defineProperty(boundWithOwn, Symbol.hasInstance, {
        configurable: true,
        value: function (v) {
            boundLog.push(this === boundWithOwn);
            return v === 42;
        }
    });
    assertSame(42 instanceof boundWithOwn, true, "boundWithOwn own @@hasInstance true");
    assertSame(0 instanceof boundWithOwn, false, "boundWithOwn own @@hasInstance false");
    assertSame(new TargetFn() instanceof boundWithOwn, false, "boundWithOwn overrides target prototype check");
    assertSame(boundLog.length, 3, "boundWithOwn @@hasInstance called 3 times");
    assertSame(boundLog[0] && boundLog[1] && boundLog[2], true, "boundWithOwn this === boundWithOwn");

    // BoundFunction without own [Symbol.hasInstance] delegates to InstanceofOperator(O, target)
    var targetCalls = 0;
    Object.defineProperty(TargetFn, Symbol.hasInstance, {
        configurable: true,
        value: function (v) {
            targetCalls++;
            return this === TargetFn && v === 7;
        }
    });
    var boundNoOwn = TargetFn.bind();
    var boundNested = boundNoOwn.bind();
    assertSame(7 instanceof boundNoOwn, true, "boundNoOwn delegates to TargetFn @@hasInstance");
    assertSame(7 instanceof boundNested, true, "boundNested delegates to TargetFn @@hasInstance");
    assertSame(boundNoOwn[Symbol.hasInstance](7), true, "direct boundNoOwn[@@hasInstance](7)");
    assertSame(boundNested[Symbol.hasInstance](7), true, "direct boundNested[@@hasInstance](7)");
    assertSame(boundNoOwn[Symbol.hasInstance](), false, "direct boundNoOwn[@@hasInstance]() 0 args");
    Object.defineProperty(TargetFn, Symbol.hasInstance, {
        configurable: true,
        value: function (v) {
            targetCalls++;
            return v === undefined;
        }
    });
    assertSame(boundNoOwn[Symbol.hasInstance](), true, "direct boundNoOwn[@@hasInstance]() 0 args delegates undefined");
    assertSame(targetCalls, 6, "TargetFn @@hasInstance called 6 times");

    // BoundFunction with custom prototype providing [Symbol.hasInstance]
    var boundProtoOverride = (function () {}).bind();
    Object.setPrototypeOf(boundProtoOverride, {
        [Symbol.hasInstance]: function (v) { return this === boundProtoOverride && v === "ok"; }
    });
    assertSame("ok" instanceof boundProtoOverride, true, "boundProtoOverride inherited @@hasInstance");
    assertSame("no" instanceof boundProtoOverride, false, "boundProtoOverride inherited @@hasInstance false");

    // BoundFunction wrapping a Proxy
    var proxyLog = [];
    var inner = function () {};
    Object.defineProperty(inner, Symbol.hasInstance, {
        configurable: true,
        value: function (v) { return v === "px"; }
    });
    var pTarget = new Proxy(inner, {
        get: function (t, prop) {
            if (prop === Symbol.hasInstance) {
                proxyLog.push("hasInstance");
            }
            return Reflect.get(t, prop);
        }
    });
    var boundProxy = pTarget.bind();
    assertSame("px" instanceof boundProxy, true, "boundProxy delegates to proxy @@hasInstance");
    assertSame(boundProxy[Symbol.hasInstance]("px"), true, "direct boundProxy[@@hasInstance]");
    assertSame(proxyLog.length, 2, "proxy get trap hit for Symbol.hasInstance through BoundFunction");

    // Inherited [Symbol.hasInstance] via AsyncFunctionPrototype / GeneratorFunctionPrototype
    async function af() {}
    var afProto = Object.getPrototypeOf(af);
    Object.defineProperty(afProto, Symbol.hasInstance, {
        configurable: true,
        value: function (v) { return v === 99; }
    });
    try {
        assertSame(99 instanceof af, true, "async function inherits AsyncFunction.prototype[@@hasInstance]");
        assertSame(1 instanceof af, false, "async function inherits AsyncFunction.prototype[@@hasInstance] false");
    } finally {
        delete afProto[Symbol.hasInstance];
    }
})();

// 3. Inline cache invalidation across JIT loops
(function testInlineCacheAndJitInvalidation() {
    // 3a. Mutating F.prototype in a JIT loop
    function C1() {}
    var obj1 = new C1();
    function checkC1(x) {
        return x instanceof C1;
    }
    for (var i = 0; i < 4000; i++) {
        var expected = i < 2000;
        assertSame(checkC1(obj1), expected, "C1.prototype mutation i=" + i);
        if (i === 1999) {
            C1.prototype = {};
        }
    }

    // 3b. Redefining F.prototype as a getter in a JIT loop
    var getterFn = () => {};
    Object.defineProperty(getterFn, "prototype", {
        configurable: true,
        writable: true,
        value: Object.prototype
    });
    var plain = {};
    function checkGetterFn(x) {
        return x instanceof getterFn;
    }
    var protoHits = 0;
    for (var i = 0; i < 4000; i++) {
        var r = checkGetterFn(plain);
        assertSame(r, i < 2000, "getterFn.prototype -> getter i=" + i);
        if (i === 1999) {
            Object.defineProperty(getterFn, "prototype", {
                configurable: true,
                get: function () {
                    protoHits++;
                    return {};
                }
            });
        }
    }
    assertSame(protoHits, 2000, "getter invoked on every post-mutation JIT iteration");

    // Mixed primitive + object in warmed JIT loop must not invoke prototype getter on primitive
    var mixedHits = 0;
    var mixedFn = () => {};
    Object.defineProperty(mixedFn, "prototype", {
        get: function () {
            mixedHits++;
            return Array.prototype;
        }
    });
    function checkMixed(x) {
        return x instanceof mixedFn;
    }
    for (var i = 0; i < 4000; i++) {
        assertSame(checkMixed(i), false, "mixed primitive in JIT loop i=" + i);
    }
    assertSame(mixedHits, 0, "primitive JIT loop never called prototype getter");
    assertSame(checkMixed([]), true, "object after primitive JIT loop calls prototype getter");
    assertSame(mixedHits, 1, "object call incremented mixedHits once");

    // 3c. Adding F[Symbol.hasInstance] via data property, accessor, and deleting it in a JIT loop
    function C2() {}
    var c2Inst = new C2();
    function checkC2(x) {
        return x instanceof C2;
    }
    for (var i = 0; i < 6000; i++) {
        var r2 = checkC2(0);
        if (i < 2000) {
            assertSame(r2, false, "C2 default primitive i=" + i);
        } else if (i < 4000) {
            assertSame(r2, true, "C2 custom @@hasInstance data i=" + i);
        } else {
            assertSame(r2, false, "C2 deleted @@hasInstance i=" + i);
        }
        if (i === 1999) {
            Object.defineProperty(C2, Symbol.hasInstance, {
                configurable: true,
                value: function () { return true; }
            });
        } else if (i === 3999) {
            delete C2[Symbol.hasInstance];
        }
    }
    assertSame(checkC2(c2Inst), true, "C2 restored default works for object");

    // 3d. Adding F[Symbol.hasInstance] as an accessor (SetAccessors) in a JIT loop
    function C3() {}
    var c3Obj = {};
    var c3GetterCalls = 0;
    function checkC3(x) {
        return x instanceof C3;
    }
    for (var i = 0; i < 4000; i++) {
        var r3 = checkC3(c3Obj);
        assertSame(r3, i >= 2000, "C3 accessor @@hasInstance i=" + i);
        if (i === 1999) {
            Object.defineProperty(C3, Symbol.hasInstance, {
                configurable: true,
                get: function () {
                    c3GetterCalls++;
                    return function () { return true; };
                }
            });
        }
    }
    assertSame(c3GetterCalls, 2000, "C3 accessor @@hasInstance invalidated JIT IC");

    // 3e. Mutating Object.setPrototypeOf(F, protoWithHasInstance) in a JIT loop
    function C4() {}
    var c4Obj = {};
    function checkC4(x) {
        return x instanceof C4;
    }
    for (var i = 0; i < 4000; i++) {
        assertSame(checkC4(c4Obj), i >= 2000, "C4 setPrototypeOf i=" + i);
        if (i === 1999) {
            Object.setPrototypeOf(C4, {
                [Symbol.hasInstance]: function () { return true; }
            });
        }
    }

    // 3f. Subclass: mutating Base[Symbol.hasInstance] invalidates Sub's JIT IC
    class Base {}
    class Sub extends Base {}
    var subInst = new Sub();
    function checkSub(x) {
        return x instanceof Sub;
    }
    for (var i = 0; i < 4000; i++) {
        assertSame(checkSub(subInst), i < 2000, "Sub extends Base i=" + i);
        if (i === 1999) {
            Object.defineProperty(Base, Symbol.hasInstance, {
                configurable: true,
                value: function () { return false; }
            });
        }
    }

    // 3g. Subclass: Object.setPrototypeOf(Base, ...) invalidates Sub's JIT IC
    class Base2 {}
    class Sub2 extends Base2 {}
    var sub2Inst = new Sub2();
    function checkSub2(x) {
        return x instanceof Sub2;
    }
    for (var i = 0; i < 4000; i++) {
        assertSame(checkSub2(sub2Inst), i < 2000, "Sub2 setPrototypeOf(Base2) i=" + i);
        if (i === 1999) {
            Object.setPrototypeOf(Base2, {
                [Symbol.hasInstance]: function () { return false; }
            });
        }
    }

    // 3h. Instance prototype mutation (Object.setPrototypeOf(obj, ...)) in a JIT loop
    function C5() {}
    var mutObj = new C5();
    function checkMutObj(x) {
        return x instanceof C5;
    }
    for (var i = 0; i < 4000; i++) {
        assertSame(checkMutObj(mutObj), i < 2000, "mutObj setPrototypeOf i=" + i);
        if (i === 1999) {
            Object.setPrototypeOf(mutObj, Object.prototype);
        }
    }

    // 3i. Polymorphic constructor & class constructor IC in JIT loop
    class ClsA {}
    class ClsB {}
    var clsA = new ClsA();
    var clsB = new ClsB();
    function checkPoly(x, C) {
        return x instanceof C;
    }
    for (var i = 0; i < 4000; i++) {
        if ((i & 1) === 0) {
            assertSame(checkPoly(clsA, ClsA), true, "poly ClsA");
        } else {
            assertSame(checkPoly(clsB, ClsB), true, "poly ClsB");
        }
    }
})();

// 4. Cross-realm instanceof (ChakraCore WScript samethread)
if (typeof WScript !== "undefined" && typeof WScript.LoadScript === "function") {
    var other = WScript.LoadScript("function OtherCtor() {} var otherInst = new OtherCtor(); var otherArrow = () => {};", "samethread");
    assertSame(other.otherInst instanceof other.OtherCtor, true, "cross-realm instanceof true");
    assertSame(({}) instanceof other.OtherCtor, false, "cross-realm instanceof false");
    assertSame(0 instanceof other.otherArrow, false, "cross-realm primitive instanceof arrow");
    assertThrows(function () { return ({}) instanceof other.otherArrow; }, other.TypeError, "cross-realm object instanceof arrow throws realm TypeError");
}

if (typeof WScript !== "undefined" && typeof WScript.Echo === "function") {
    WScript.Echo("Passed");
}
