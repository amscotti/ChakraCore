//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// Verify Wave 2b conformance fixes:
// 1. %ThrowTypeError% identity on unmapped arguments of non-simple parameter lists (incl. JIT bailout).
// 2. ModuleNamespace super-set TDZ ReferenceError vs prototype setter vs direct ns.foo TypeError.
// 3. SuperCall argument evaluation & IsConstructor before OrdinaryCreateFromConstructor(newTarget).
// 4. Compound/update/logical assignment on super.x (EmitLoad knopDot LdSuperFld).

var failures = [];

function check(cond, msg) {
    if (!cond) {
        failures.push(msg);
        print("wave2b_non_simple_args_and_super FAIL: " + msg);
    }
}

// 1. ThrowTypeError on non-simple parameter lists without eval / scope object.
(function testNonSimpleThrowTypeError() {
    var ThrowTypeError = Object.getOwnPropertyDescriptor(function () {
        "use strict";
        return arguments;
    }(), "callee").get;

    function nonSimpleDefault(a = 0) {
        return arguments;
    }
    function nonSimpleDestruct({ x } = { x: 1 }) {
        return arguments;
    }
    function nonSimpleRest(...rest) {
        return arguments;
    }
    function nonSimpleBailout(a = 0, trigger) {
        var args = arguments;
        if (trigger && trigger.bailout) {
            return Object.getOwnPropertyDescriptor(args, "callee");
        }
        return args.length;
    }

    [nonSimpleDefault(10), nonSimpleDestruct(), nonSimpleRest(1, 2)].forEach(function (args, idx) {
        var desc = Object.getOwnPropertyDescriptor(args, "callee");
        check(desc && desc.get === ThrowTypeError, "case " + idx + " callee.get === ThrowTypeError");
        check(desc && desc.set === ThrowTypeError, "case " + idx + " callee.set === ThrowTypeError");
        check(desc.configurable === false && desc.enumerable === false, "case " + idx + " callee attrs");
    });

    // Warm JIT and trigger bailout with StackArgOpt active.
    for (var i = 0; i < 200; i++) {
        nonSimpleBailout(i, null);
    }
    var bailedDesc = nonSimpleBailout(42, { bailout: true });
    check(bailedDesc && bailedDesc.get === ThrowTypeError && bailedDesc.set === ThrowTypeError,
        "JIT bailout non-simple arguments callee === ThrowTypeError");

    // Cross-realm %ThrowTypeError% must still match same-realm ThrowTypeError, not another realm's.
    var otherRealm = WScript.LoadScript(
        'var ThrowTypeErrorOther = Object.getOwnPropertyDescriptor(function(){ "use strict"; return arguments; }(), "callee").get;' +
        'function otherNonSimple(a = 0) { return arguments; }',
        "samethread"
    );
    var otherDesc = Object.getOwnPropertyDescriptor(otherRealm.otherNonSimple(), "callee");
    check(otherDesc.get === otherRealm.ThrowTypeErrorOther && otherDesc.get !== ThrowTypeError,
        "per-realm ThrowTypeError preserved for non-simple params");
})();

// 3. SuperCall argument evaluation and IsConstructor before newTarget.prototype read.
(function testSuperCallOrder() {
    function runOrderTests() {
        var log = [];
        class NullSub extends null {
            constructor(a) {
                log.push("before-super");
                super(a);
            }
        }
        var proxyNT = new Proxy(function () {}, {
            get(target, key, receiver) {
                log.push("nt.get:" + String(key));
                return Reflect.get(target, key, receiver);
            }
        });
        var threw = false;
        try {
            Reflect.construct(NullSub, [{ valueOf() { log.push("arg"); return 1; } }], proxyNT);
        } catch (e) {
            threw = (e instanceof TypeError);
        }
        // Note: super(a) evaluates the argument expression `a` (not valueOf), so pass a getter/function call or verify with spread.
        check(threw, "extends null super(a) throws TypeError");
        check(log.join(",") === "before-super", "extends null must not read newTarget.prototype: " + log.join(","));

        // With spread / side-effecting argument expression:
        var log2 = [];
        class NullSubSpread extends null {
            constructor(fn) {
                super(fn());
            }
        }
        var threw2 = false;
        try {
            Reflect.construct(NullSubSpread, [function () { log2.push("arg-eval"); return 7; }], proxyNT);
        } catch (e) {
            threw2 = (e instanceof TypeError);
        }
        check(threw2, "extends null super(fn()) throws TypeError");
        check(log2.join(",") === "arg-eval", "arg-eval runs before IsConstructor and without prototype read: " + log2.join(","));

        // ES5 base constructor: argument side-effect runs BEFORE newTarget.prototype read, which runs ONCE.
        var log3 = [];
        function Es5Base(v) {
            log3.push("base:" + v);
        }
        class DerivedFromEs5 extends Es5Base {
            constructor(fn) {
                super(fn());
            }
        }
        var protoReadCount = 0;
        var protoObj = Object.create(DerivedFromEs5.prototype);
        var nt3 = new Proxy(function () {}, {
            get(target, key) {
                if (key === "prototype") {
                    protoReadCount++;
                    log3.push("nt.prototype#" + protoReadCount);
                    return protoObj;
                }
                return Reflect.get(target, key);
            }
        });
        var inst = Reflect.construct(DerivedFromEs5, [function () { log3.push("arg-eval"); return 99; }], nt3);
        check(Object.getPrototypeOf(inst) === protoObj, "instance inherits nt3.prototype");
        check(log3.join(",") === "arg-eval,nt.prototype#1,base:99",
            "ES5 super(fn()) order: " + log3.join(","));
    }

    for (var i = 0; i < 60; i++) {
        runOrderTests();
    }
})();

// 4. Compound/update/logical assignment on super.x (B5-2).
(function testSuperCompoundDot() {
    function runCompoundTests() {
        var events = [];
        class Base {
            get x() {
                events.push(["get", this === sub]);
                return this._x;
            }
            set x(v) {
                events.push(["set", this === sub, v]);
                this._x = v;
            }
            get falsy() {
                events.push(["get-falsy", this === sub]);
                return 0;
            }
            set falsy(v) {
                events.push(["set-falsy", this === sub, v]);
                this._falsy = v;
            }
        }
        class Sub extends Base {
            constructor() {
                super();
                this._x = 10;
                this._falsy = 0;
            }
            incAssign() {
                return (super.x += 5);
            }
            postInc() {
                return super.x++;
            }
            preInc() {
                return ++super.x;
            }
            logOrAssign() {
                return (super.falsy ||= 77);
            }
        }
        var sub = new Sub();
        check(sub.incAssign() === 15 && sub._x === 15, "super.x += 5");
        check(sub.postInc() === 15 && sub._x === 16, "super.x++");
        check(sub.preInc() === 17 && sub._x === 17, "++super.x");
        check(sub.logOrAssign() === 77 && sub._falsy === 77, "super.falsy ||= 77");
        check(events.every(function (e) { return e[1] === true; }),
            "all super.x compound getters/setters receive instance this");
        check(Base.prototype._x === undefined && Base.prototype._falsy === undefined,
            "Base.prototype was not mutated");

        // Uninitialized derived `this` throws ReferenceError before RHS runs.
        var rhsRan = false;
        class BadThis extends Base {
            constructor() {
                super.x += (rhsRan = true, 1);
            }
        }
        var threwRef = false;
        try {
            new BadThis();
        } catch (e) {
            threwRef = (e instanceof ReferenceError);
        }
        check(threwRef && !rhsRan, "super.x += rhs throws ReferenceError before RHS when this uninitialized");
    }

    for (var i = 0; i < 60; i++) {
        runCompoundTests();
    }
})();

// 2. ModuleNamespace super-set TDZ vs prototype accessor vs direct ns.foo = 14.
WScript.RegisterModuleSource("wave2b_ns_tdz.js",
    'import * as ns from "wave2b_ns_tdz.js";\n' +
    'var results = {};\n' +
    'class A1 { constructor() { return ns; } }\n' +
    'class B1 extends A1 { constructor() { super(); super.foo = 14; } }\n' +
    'try { new B1(); results.tdz = "no-throw"; } catch (e) { results.tdz = e.name; }\n' +
    'var accVal = 0;\n' +
    'class A2 { constructor() { return ns; } set foo(v) { accVal = v; } }\n' +
    'class B2 extends A2 { constructor() { super(); super.foo = 14; } }\n' +
    'new B2();\n' +
    'results.accVal = accVal;\n' +
    'try { ns.foo = 14; results.direct = "no-throw"; } catch (e) { results.direct = e.name; }\n' +
    'results.reflectDirect = Reflect.set(ns, "foo", 14);\n' +
    'export let foo = 42;\n' +
    'class A3 { constructor() { return ns; } }\n' +
    'class B3Same extends A3 { constructor() { super(); super.foo = 42; } }\n' +
    'try { new B3Same(); results.initSame = "ok"; } catch (e) { results.initSame = e.name; }\n' +
    'class B3Diff extends A3 { constructor() { super(); super.foo = 14; } }\n' +
    'try { new B3Diff(); results.initDiff = "no-throw"; } catch (e) { results.initDiff = e.name; }\n' +
    'results.reflectSame = Reflect.set(A3.prototype, "foo", 42, ns);\n' +
    'results.reflectDiff = Reflect.set(A3.prototype, "foo", 14, ns);\n' +
    'export { results };\n'
);

import("wave2b_ns_tdz.js").then(function (mod) {
    var r = mod.results;
    check(r.tdz === "ReferenceError", "super.foo = 14 on TDZ ns throws ReferenceError, got " + r.tdz);
    check(r.accVal === 14, "super.foo = 14 with prototype setter calls setter (14), got " + r.accVal);
    check(r.direct === "TypeError", "direct ns.foo = 14 throws TypeError, got " + r.direct);
    check(r.reflectDirect === false, "Reflect.set(ns, 'foo', 14) === false");
    check(r.initSame === "ok", "super.foo = 42 on initialized export === 42 succeeds, got " + r.initSame);
    check(r.initDiff === "TypeError", "super.foo = 14 on initialized export === 42 throws TypeError, got " + r.initDiff);
    check(r.reflectSame === true, "Reflect.set(A.prototype, 'foo', 42, ns) === true");
    check(r.reflectDiff === false, "Reflect.set(A.prototype, 'foo', 14, ns) === false");

    if (failures.length > 0) {
        WScript.Quit(1);
    }
    print("pass");
}, function (err) {
    print("wave2b_non_simple_args_and_super UNHANDLED: " + err);
    WScript.Quit(1);
});
