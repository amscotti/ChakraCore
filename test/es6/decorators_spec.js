//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

function assertEq(actual, expected, msg) {
    if (actual !== expected) {
        throw new Error("Expected " + String(expected) + ", got " + String(actual) + " (" + msg + ")");
    }
}

function assertTrue(cond, msg) {
    if (!cond) {
        throw new Error("Assertion failed: " + msg);
    }
}

function assertThrows(fn, ErrCtor, msg) {
    var threw = false;
    try {
        fn();
    } catch (e) {
        if (!(e instanceof ErrCtor) && !(e && e.name === ErrCtor.name)) {
            throw new Error("Expected " + ErrCtor.name + ", got " + e + " (" + msg + ")");
        }
        threw = true;
    }
    if (!threw) {
        throw new Error("Expected " + ErrCtor.name + " to be thrown (" + msg + ")");
    }
}

function assertArrayEq(actual, expected, msg) {
    assertEq(actual.length, expected.length, msg + " (length)");
    for (var i = 0; i < expected.length; i++) {
        assertEq(actual[i], expected[i], msg + " [" + i + "]");
    }
}

function maybeGC() {
    if (typeof CollectGarbage === "function") {
        CollectGarbage();
    }
}

// 1. Symbol.metadata descriptor and cross-realm identity.
(function testSymbolMetadataDescriptor() {
    assertEq(typeof Symbol.metadata, "symbol", "typeof Symbol.metadata");
    assertEq(String(Symbol.metadata), "Symbol(Symbol.metadata)", "Symbol.metadata string");
    assertEq(Symbol.keyFor(Symbol.metadata), undefined, "Symbol.metadata not in global registry");
    var desc = Object.getOwnPropertyDescriptor(Symbol, "metadata");
    assertEq(desc.writable, false, "Symbol.metadata writable");
    assertEq(desc.enumerable, false, "Symbol.metadata enumerable");
    assertEq(desc.configurable, false, "Symbol.metadata configurable");
    assertEq(desc.value, Symbol.metadata, "Symbol.metadata value");

    if (typeof WScript !== "undefined" && typeof WScript.LoadScript === "function") {
        var other = WScript.LoadScript("this.otherMeta = Symbol.metadata;", "samethread");
        assertEq(other.otherMeta, Symbol.metadata, "cross-realm Symbol.metadata identity");
    }
})();

// 2. Class & all element decorator kinds, metadata inheritance, and addInitializer order.
(function testAllKindsAndOrdering() {
    var log = [];
    var capturedAddInit = null;
    var symKey = Symbol("symMethod");

    function trace(label) {
        log.push(label);
        return label;
    }

    function classDec1(value, ctx) {
        assertEq(ctx.kind, "class", "classDec1 kind");
        assertEq(ctx.name, "Box", "classDec1 name");
        assertEq(ctx.static, undefined, "classDec1 has no static");
        assertEq(ctx.private, undefined, "classDec1 has no private");
        assertEq(ctx.access, undefined, "classDec1 has no access");
        ctx.metadata.c1 = true;
        ctx.addInitializer(function () {
            log.push("classInit1:" + this.tag);
        });
        log.push("apply:classDec1");
        maybeGC();
        return class extends value {
            static tag = "wrapped";
        };
    }

    function classDec2(value, ctx) {
        log.push("apply:classDec2");
        ctx.metadata.c2 = 2;
        ctx.addInitializer(function () {
            log.push("classInit2:" + this.tag);
        });
        capturedAddInit = ctx.addInitializer;
    }

    function methodDec(value, ctx) {
        assertEq(ctx.kind, "method", "methodDec kind");
        assertEq(ctx.name, symKey, "methodDec computed symbol name");
        assertEq(ctx.static, false, "methodDec static");
        assertEq(ctx.private, false, "methodDec private");
        assertEq(typeof ctx.access.has, "function", "methodDec access.has");
        assertEq(typeof ctx.access.get, "function", "methodDec access.get");
        assertEq(ctx.access.set, undefined, "methodDec has no access.set");
        ctx.addInitializer(function () {
            log.push("protoInit:method:" + ctx.access.has(this));
        });
        log.push("apply:methodDec");
        return function (x) {
            return value.call(this, x) + 10;
        };
    }

    function staticGetterDec(value, ctx) {
        assertEq(ctx.kind, "getter", "getter kind");
        assertEq(ctx.static, true, "getter static");
        assertEq(ctx.private, false, "getter private");
        assertEq(ctx.access.set, undefined, "getter has no set");
        ctx.addInitializer(function () {
            log.push("staticInit:getter:" + this.name + ":" + ctx.access.get(this));
        });
        log.push("apply:staticGetter");
        return function () {
            return value.call(this) + "!";
        };
    }

    function setterDec(value, ctx) {
        assertEq(ctx.kind, "setter", "setter kind");
        assertEq(ctx.name, "prop", "setter name");
        assertEq(typeof ctx.access.set, "function", "setter has set");
        assertEq(ctx.access.get, undefined, "setter has no get");
        log.push("apply:setter");
        return function (v) {
            return value.call(this, v * 2);
        };
    }

    function fieldDec(tag) {
        return function (value, ctx) {
            assertEq(value, undefined, "field dec receives undefined value");
            assertEq(ctx.kind, "field", "field kind");
            log.push("apply:field:" + tag);
            ctx.addInitializer(function () {
                log.push("protoInit:field:" + tag);
            });
            return function (initial) {
                log.push("fieldInit:" + tag + ":" + initial);
                return initial + "[" + tag + "]";
            };
        };
    }

    function accDec(value, ctx) {
        assertEq(ctx.kind, "accessor", "accessor kind");
        assertEq(typeof value.get, "function", "accessor value.get");
        assertEq(typeof value.set, "function", "accessor value.set");
        assertEq(typeof ctx.access.get, "function", "accessor access.get");
        assertEq(typeof ctx.access.set, "function", "accessor access.set");
        log.push("apply:accessor:" + ctx.name);
        ctx.metadata.hasAccessor = true;
        return {
            get: function () {
                return value.get.call(this) * 3;
            },
            set: function (v) {
                value.set.call(this, v + 1);
            },
            init: function (v) {
                log.push("accInit:" + v);
                return v + 5;
            }
        };
    }

    class Base {}
    Base[Symbol.metadata] = { inherited: "baseMeta" };

    var DecBox = (
        @(trace("eval:classDec1"), classDec1)
        @(trace("eval:classDec2"), classDec2)
        class Box extends (trace("eval:extends"), Base) {
            @(trace("eval:fieldA"), fieldDec("A1"))
            @(trace("eval:fieldA2"), fieldDec("A2"))
            a = (log.push("expr:a"), "init");

            @(trace("eval:staticGetter"), staticGetterDec)
            static get [(trace("key:staticGetter"), "ok")]() {
                return "ok";
            }

            @(trace("eval:method"), methodDec)
            [(trace("key:method"), symKey)](n) {
                return n * 2;
            }

            @(trace("eval:setter"), setterDec)
            set prop(v) {
                this._prop = v;
            }

            @(trace("eval:acc"), accDec)
            accessor count = (log.push("expr:count"), 10);

            static {
                log.push("staticBlock:" + (Box.tag === undefined) + ":" + this.name);
            }
        }
    );

    assertEq(Object.getPrototypeOf(DecBox[Symbol.metadata]).inherited, "baseMeta", "metadata inherits from superclass");
    assertEq(DecBox[Symbol.metadata].c1, true, "metadata from classDec1");
    assertEq(DecBox[Symbol.metadata].c2, 2, "metadata from classDec2");
    assertEq(DecBox[Symbol.metadata].hasAccessor, true, "metadata from element dec");

    var metaDesc = Object.getOwnPropertyDescriptor(DecBox, Symbol.metadata);
    assertEq(metaDesc.writable, true, "C[Symbol.metadata] writable");
    assertEq(metaDesc.enumerable, false, "C[Symbol.metadata] enumerable");
    assertEq(metaDesc.configurable, true, "C[Symbol.metadata] configurable");

    assertThrows(function () {
        capturedAddInit(function () {});
    }, TypeError, "addInitializer throws after decoration finishes");

    var inst = new DecBox();
    assertEq(inst[symKey](5), 20, "decorated computed method");
    assertEq(inst.a, "init[A2][A1]", "chained field decorators");
    inst.prop = 7;
    assertEq(inst._prop, 14, "decorated setter");
    assertEq(inst.count, 45, "decorated accessor init (10+5)*3");
    inst.count = 4;
    assertEq(inst.count, 15, "decorated accessor set (4+1) and get (*3)");
    assertEq(DecBox.ok === undefined, false, "static getter installed");
    assertEq(DecBox.ok, "ok!", "decorated static getter");

    assertArrayEq(log, [
        "eval:classDec1",
        "eval:classDec2",
        "eval:extends",
        "eval:fieldA",
        "eval:fieldA2",
        "eval:staticGetter",
        "key:staticGetter",
        "eval:method",
        "key:method",
        "eval:setter",
        "eval:acc",
        "apply:staticGetter",
        "apply:methodDec",
        "apply:setter",
        "apply:field:A2",
        "apply:field:A1",
        "apply:accessor:count",
        "apply:classDec2",
        "apply:classDec1",
        "staticInit:getter:Box:ok!",
        "staticBlock:false:Box",
        "classInit2:wrapped",
        "classInit1:wrapped",
        "protoInit:method:true",
        "expr:a",
        "fieldInit:A2:init",
        "fieldInit:A1:init[A2]",
        "protoInit:field:A2",
        "protoInit:field:A1",
        "expr:count",
        "accInit:10"
    ], "exact decorator evaluation, application, and initializer order");
})();

// 3. Private elements (methods, getters, setters, fields, auto-accessors) + Proxy callables + access helpers.
(function testPrivateDecoratedAndAutoAccessors() {
    var privAccess = {};

    function cap(name) {
        return function (v, ctx) {
            assertEq(ctx.private, true, "private flag for " + name);
            assertEq(ctx.name, name, "private name for " + name);
            privAccess[name] = ctx.access;
            return v;
        };
    }

    function doubleField(v, ctx) {
        privAccess[ctx.name] = ctx.access;
        return function (x) { return x * 2; };
    }

    function wrapPrivateMethod(v, ctx) {
        privAccess[ctx.name] = ctx.access;
        return new Proxy(v, {
            apply: function (target, thisArg, args) {
                return target.apply(thisArg, args) + 100;
            }
        });
    }

    function wrapPrivateAccessor(v, ctx) {
        privAccess[ctx.name] = ctx.access;
        return {
            get: function () { return v.get.call(this) + 1; },
            set: function (val) { v.set.call(this, val * 10); },
            init: function (val) { return val + 2; }
        };
    }

    class Secret {
        @doubleField #f = 5;
        @wrapPrivateMethod #m(n) { return n + 1; }
        @cap("#g") get #g() { return this.#f; }
        @cap("#s") set #s(v) { this.#f = v; }
        @wrapPrivateAccessor accessor #acc = 3;
        static accessor #sacc = 7;

        readAll() {
            return [this.#f, this.#m(10), this.#g, this.#acc, Secret.#sacc];
        }
        writeS(v) { this.#s = v; }
        static bumpSacc() { Secret.#sacc += 3; return Secret.#sacc; }
    }

    var s = new Secret();
    assertArrayEq(s.readAll(), [10, 111, 10, 6, 7], "private decorated elements initial values");
    s.writeS(42);
    assertEq(s.readAll()[2], 42, "private setter mutates private field");
    assertEq(Secret.bumpSacc(), 10, "static undecorated private auto-accessor");

    assertEq(privAccess["#f"].has(s), true, "access.has(#f) true");
    assertEq(privAccess["#f"].has({}), false, "access.has(#f) false on unrelated obj");
    assertEq(privAccess["#f"].get(s), 42, "access.get(#f)");
    privAccess["#f"].set(s, 99);
    assertEq(privAccess["#f"].get(s), 99, "access.set(#f)");

    assertEq(privAccess["#m"].has(s), true, "access.has(#m)");
    assertEq(privAccess["#m"].get(s).call(s, 1), 102, "access.get(#m) returns proxied method");

    assertEq(privAccess["#acc"].get(s), 6, "access.get(#acc) uses wrapped getter");
    privAccess["#acc"].set(s, 2);
    assertEq(privAccess["#acc"].get(s), 21, "access.set(#acc) uses wrapped setter (2*10 + 1)");

    assertThrows(function () { privAccess["#f"].get({}); }, TypeError, "private get on unbranded obj");
    assertThrows(function () { privAccess["#acc"].get({}); }, TypeError, "private accessor get on unbranded obj");
    assertThrows(function () { privAccess["#acc"].set({}, 1); }, TypeError, "private accessor set on unbranded obj");
    assertThrows(function () { privAccess["#f"].get(123); }, TypeError, "private get on primitive");

    // Non-extensible / sealed instances with private and public auto-accessors.
    function SealBase() {
        Object.seal(this);
        Object.preventExtensions(this);
    }
    class SealedSub extends SealBase {
        accessor #sealedPriv = 11;
        static accessor #sealedStatic = 22;
        getVal() { return this.#sealedPriv; }
        setVal(v) { this.#sealedPriv = v; }
    }
    var sub = new SealedSub();
    assertEq(sub.getVal(), 11, "private auto-accessor works on sealed super return");
    sub.setVal(33);
    assertEq(sub.getVal(), 33, "private auto-accessor updates on sealed instance");
})();

// 4. Contextual `accessor`, derived super() in arrow, anonymous class name, GC stress.
(function testContextualAccessorAndEdgeCases() {
    class C {
        accessor = 1;
        static accessor y = 4;
        accessor get = 5;
        accessor set = 6;
    }
    class C2 {
        accessor
        x = 2;
        accessor() { return 3; }
    }
    var c = new C();
    assertEq(c.accessor, 1, "own field named accessor");
    assertEq(C.y, 4, "static accessor y");
    assertEq(c.get, 5, "accessor named get");
    assertEq(c.set, 6, "accessor named set");
    var c2 = new C2();
    assertEq(c2.x, 2, "ASI field after accessor newline");
    assertEq(C2.prototype.accessor(), 3, "prototype method named accessor");

    var superLog = [];
    function recordProto(v, ctx) {
        ctx.addInitializer(function () {
            superLog.push("proto:" + this.kind);
        });
    }
    class Base {
        constructor() { this.kind = "base"; }
    }
    class DerivedWithArrow extends Base {
        @recordProto m() {}
        @recordProto accessor acc = (superLog.push("accInit"), 7);
        constructor(makeArrow) {
            var fn = () => super();
            maybeGC();
            fn();
            superLog.push("afterSuper");
        }
    }
    var d = new DerivedWithArrow(true);
    assertEq(d.acc, 7, "derived arrow super() runs auto-accessor");
    assertArrayEq(superLog, ["proto:base", "accInit", "proto:base", "afterSuper"], "arrow super() initializer order");

    // NamedEvaluation class expression context.name === "Anon", parenthesized === undefined, extends null metadata prototype === null.
    var anonName = "unset";
    function captureAnon(v, ctx) { anonName = ctx.name; }
    var Anon = @captureAnon class extends null {};
    assertEq(anonName, "Anon", "NamedEvaluation class expression context.name is Anon");
    assertEq(Object.getPrototypeOf(Anon[Symbol.metadata]), null, "extends null metadata has null proto");
    anonName = "unset";
    void (@captureAnon class extends null {});
    assertEq(anonName, undefined, "parenthesized anonymous class expression context.name is undefined");

    // Invalid superclass Symbol.metadata throws TypeError.
    function noop() {}
    class BadBase {}
    BadBase[Symbol.metadata] = 123;
    assertThrows(function () {
        @noop class BadSub extends BadBase {}
    }, TypeError, "non-object superclass[Symbol.metadata] throws TypeError");

    // Non-callable decorator, non-callable/non-object returns, new on addInitializer.
    assertThrows(function () { @(123) class Bad1 {} }, TypeError, "non-callable class decorator");
    assertThrows(function () { class Bad2 { @(123) m() {} } }, TypeError, "non-callable method decorator");
    assertThrows(function () { @(function () { return 42; }) class Bad3 {} }, TypeError, "non-callable class dec return");
    assertThrows(function () { class Bad4 { @(function () { return 42; }) m() {} } }, TypeError, "non-callable method dec return");
    assertThrows(function () { class Bad5 { @(function () { return 42; }) accessor a = 1; } }, TypeError, "non-object accessor dec return");
    assertThrows(function () { class Bad6 { @(function () { return { get: 1 }; }) accessor a = 1; } }, TypeError, "non-callable accessor get");
    assertThrows(function () { class Bad7 { @(function () { return { set: 1 }; }) accessor a = 1; } }, TypeError, "non-callable accessor set");
    assertThrows(function () { class Bad8 { @(function () { return { init: 1 }; }) accessor a = 1; } }, TypeError, "non-callable accessor init");
    assertThrows(function () { @(function (_, ctx) { new ctx.addInitializer(function () {}); }) class Bad9 {} }, TypeError, "new ctx.addInitializer throws TypeError");
    assertThrows(function () { class Bad10 { @(function (_, ctx) { ctx.addInitializer(123); }) m() {} } }, TypeError, "addInitializer non-callable throws");
})();

// 5. Decorator syntax and early error checks (eval + LoadModule).
(function testSyntaxAndEarlyErrors() {
    var invalidScripts = [
        "@dec ;",
        "@dec }",
        "@dec 123",
        "@(dec).foo class C {}",
        "@(dec)() class C {}",
        "@dec[k] class C {}",
        "@dec()() class C {}",
        "label: @dec class C {}",
        "class C { @dec constructor() {} }",
        "class C { @dec 'constructor'() {} }",
        "class C { @dec static {} }",
        "class C { @dec ; }",
        "class C { accessor x() {} }",
        "class C { accessor *x() {} }",
        "class C { accessor async x; }",
        "class C { \\u0061ccessor x = 1; }",
        "class C { @yield m() {} }",
        "function ok() { function d(v) { return v; } var yield = d; return @yield class Y {}; }",
        "function* g() { @yield class C {} }",
        "async function f() { @await class C {} }",
        "class C { static { @await class D {} } }"
    ];

    for (var i = 0; i < invalidScripts.length; i++) {
        (function (src) {
            assertThrows(function () { eval(src); }, SyntaxError, "invalid decorator syntax: " + src);
        })(invalidScripts[i]);
    }

    // Strict mode applies to class decorators (ES2025 11.2.2); parenthesized decorators in generator/async & private decorator access.
    eval("function* okG() { yield @((v) => v) class G {}; }");
    eval("async function okA() { return @(await Promise.resolve((v) => v)) class A {}; }");
    eval("class PrivOuter { static #d(v) { return v; } m() { return @PrivOuter.#d class Inner {}; } } new PrivOuter().m();");

    if (typeof WScript !== "undefined" && typeof WScript.LoadModule === "function") {
        WScript.LoadModule("function d(v, c) { c.metadata.m = c.name; return v; } export @d class E1 {}", "samethread");
        WScript.LoadModule("function d(v, c) { return v; } @d export class E2 {}", "samethread");
        WScript.LoadModule("function d(v, c) { if (c.name !== 'default') throw new Error('bad'); return v; } export default @d class {}", "samethread");
        WScript.LoadModule("function d(v, c) { if (c.name !== 'default') throw new Error('bad'); return v; } @d export default class {}", "samethread");
        WScript.LoadModule("function d(v, c) { if (c.name !== 'Named') throw new Error('bad'); return v; } @d export default class Named {}", "samethread");

        var invalidModules = [
            "@d export @d class E {}",
            "@d export default @d class {}",
            "@d export function f() {}",
            "@d export const x = 1;",
            "@d export default function() {}",
            "@d export default 42;"
        ];
        for (var j = 0; j < invalidModules.length; j++) {
            (function (modSrc) {
                assertThrows(function () {
                    WScript.LoadModule(modSrc, "samethread");
                }, SyntaxError, "invalid module decorator: " + modSrc);
            })(invalidModules[j]);
        }
    }
})();

// 6. Extended decorator list (>8 decorators) & GC pressure across repeated evaluations.
(function testManyDecoratorsAndGCStress() {
    var order = [];
    function mk(i) {
        return function (v, ctx) {
            order.push(i);
            if ((i & 3) === 0) {
                maybeGC();
            }
            return function () { return v.call(this) + i; };
        };
    }

    class Many {
        @mk(1) @mk(2) @mk(3) @mk(4) @mk(5)
        @mk(6) @mk(7) @mk(8) @mk(9) @mk(10)
        calc() { return 0; }
    }

    assertEq(new Many().calc(), 55, "10 decorators pack/append and chain");
    assertArrayEq(order, [10, 9, 8, 7, 6, 5, 4, 3, 2, 1], "reverse application order for >8 decorators");
})();

// 7. Elements install in textual source order after all 4 decorator passes.
(function testElementInstallSourceOrder() {
    function id(v) { return v; }

    @id
    class Overwrite {
        accessor x = 1;
        get x() { return 2; }
    }
    assertEq(new Overwrite().x, 2, "later getter overrides earlier accessor in source order");

    @id
    class KeyOrder {
        accessor a = 1;
        m() { return 42; }
    }
    assertArrayEq(Reflect.ownKeys(KeyOrder.prototype), ["constructor", "a", "m"], "decorated elements preserve source key order");

    // Verify a decorated method does not overwrite an earlier accessor's key position
    // and a later method overwrites an earlier accessor.
    @id
    class MethodOverAccessor {
        accessor y = 1;
        y() { return 9; }
    }
    assertEq(new MethodOverAccessor().y(), 9, "later method overrides earlier accessor in source order");
})();

print("PASS");
