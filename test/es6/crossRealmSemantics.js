//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Focused regression tests for the B2 cross-realm lane (doc/e3-cross-realm.md):
//  - ES2025 10.1.14 GetPrototypeFromConstructor step 4b: default [[Prototype]]
//    from GetFunctionRealm(newTarget)'s realm (proxy/bound target chains).
//  - ES2025 10.5.12/10.5.13: proxy [[Call]]/[[Construct]] validation TypeErrors
//    and the trap arguments array belong to the CALLER's realm.
//  - Revocation preserves whether a proxy was constructable at creation.
//  - ES2025 10.4.2.4 ArraySetLength RangeError in the caller's realm.
//  - ES2025 7.2.2 IsArray on a revoked Proxy throws in the caller's realm
//    (JSON.stringify replacer path).
// A realm is a real second script context: WScript.LoadScript(s, 'samethread').

WScript.LoadScriptFile("..\\UnitTestFramework\\UnitTestFramework.js");

var other = WScript.LoadScript('', 'samethread');

var tests = [
    {
        name: "ProxyCreate preserves [[Construct]] through revocation and wrapping",
        body() {
            var calls = 0;
            var handler = { get construct() { ++calls; return function () { return { ok: true }; }; } };
            var arrow = Proxy.revocable(() => 1, {});
            var before = new Proxy(arrow.proxy, handler);
            arrow.revoke();
            var after = new Proxy(arrow.proxy, handler);
            for (var p of [before, after]) {
                assert.throws(() => Reflect.construct(p, []), TypeError);
                assert.throws(() => new p(), TypeError);
                assert.throws(() => Reflect.construct(Object, [], p), TypeError);
            }
            assert.areEqual(0, calls, "a non-constructor does not even look up the trap");
            var ctor = Proxy.revocable(new other.Function(), {});
            ctor.revoke();
            assert.isTrue(Reflect.construct(new Proxy(ctor.proxy, handler), []).ok);
            assert.areEqual(1, calls);
        }
    },
    {
        name: "Proxy traps may themselves be callable proxies",
        body() {
            var ctor = Proxy.revocable(function () {}, {});
            ctor.revoke();
            var handler = {
                construct: new Proxy(function (target, args, newTarget) {
                    assert.isTrue(this === handler && target === ctor.proxy && newTarget === p);
                    return { value: args[0] };
                }, {}),
                apply: new Proxy(function (target, receiver, args) {
                    if (typeof CollectGarbage === "function") { CollectGarbage(); }
                    return this === handler && receiver === w ? args[0] : "wrong receiver";
                }, {}),
                get: new Proxy(function (target, key) { return key; }, {})
            };
            var p = new Proxy(ctor.proxy, handler);
            assert.areEqual(42, new p(42).value);
            assert.areEqual("field", new Proxy({}, handler).field);
            var w = Object(Symbol());
            Object.defineProperty(w, Symbol.toPrimitive, { value: p });
            assert.areEqual("string", String(w));
            var trap = Proxy.revocable(function () {}, {});
            handler.apply = trap.proxy;
            trap.revoke();
            assert.throws(() => String(w), TypeError);
        }
    },
    {
        name: "SharedArrayBuffer resolves a revoked newTarget before allocating the data block",
        body() {
            for (var size of [0, Number.MAX_SAFE_INTEGER]) {
                var reads = 0;
                var r = Proxy.revocable(new other.Function(), {
                    get(target, key) {
                        assert.areEqual("prototype", key);
                        ++reads;
                        r.revoke();
                        return null;
                    }
                });
                assert.throws(() => Reflect.construct(SharedArrayBuffer, [size], r.proxy), TypeError);
                assert.areEqual(1, reads);
            }
        }
    },
    {
        name: "GetPrototypeFromConstructor realm fallback: builtins via cross-realm newTarget",
        body() {
            function C() {}
            var ctors = [WeakMap, WeakSet, Map, Set, Number, Boolean, Date, Promise, SharedArrayBuffer, Iterator];
            ctors.forEach(function (ctor) {
                var args = ctor === Promise ? [function () {}] : ctor === SharedArrayBuffer ? [8] : [];
                var c = new other.Function();
                c.prototype = null;
                var o = Reflect.construct(ctor, args, c);
                assert.isTrue(Object.getPrototypeOf(o) === other[ctor.name].prototype,
                    ctor.name + " default proto must come from the newTarget's realm");
                // newTarget.prototype as a plain object still wins
                c.prototype = C.prototype;
                var o2 = Reflect.construct(ctor, args, c);
                assert.isTrue(Object.getPrototypeOf(o2) === C.prototype, ctor.name + " explicit proto");
            });
        }
    },
    {
        name: "GetPrototypeFromConstructor realm fallback: TypedArray, ArrayBuffer, Array, errors",
        body() {
            var c = new other.Function();
            c.prototype = null;
            var ta = Reflect.construct(Uint8Array, [4], c);
            assert.isTrue(Object.getPrototypeOf(ta) === other.Uint8Array.prototype, "Uint8Array");
            var ab = Reflect.construct(ArrayBuffer, [8], c);
            assert.isTrue(Object.getPrototypeOf(ab) === other.ArrayBuffer.prototype, "ArrayBuffer");
            var arr = Reflect.construct(Array, [1], c);
            assert.isTrue(Object.getPrototypeOf(arr) === other.Array.prototype, "Array");
            var e = Reflect.construct(TypeError, [], c);
            assert.isTrue(Object.getPrototypeOf(e) === other.TypeError.prototype, "TypeError");
            var ae = Reflect.construct(AggregateError, [[], 'x'], c);
            assert.isTrue(Object.getPrototypeOf(ae) === other.AggregateError.prototype, "AggregateError");

            // SharedArrayBuffer reads newTarget.prototype before it allocates and, like
            // ArrayBuffer, falls back to the prototype of the newTarget's realm.
            var sab = Reflect.construct(SharedArrayBuffer, [8], c);
            assert.isTrue(Object.getPrototypeOf(sab) === other.SharedArrayBuffer.prototype, "SharedArrayBuffer");
            var growable = Reflect.construct(SharedArrayBuffer, [8, { maxByteLength: 16 }], c);
            assert.isTrue(Object.getPrototypeOf(growable) === other.SharedArrayBuffer.prototype, "growable SharedArrayBuffer");
            assert.areEqual(8, sab.byteLength, "SharedArrayBuffer byteLength");
            assert.areEqual(16, growable.maxByteLength, "growable SharedArrayBuffer maxByteLength");
            assert.isTrue(sab instanceof other.SharedArrayBuffer, "instanceof through the other realm");
            assert.isFalse(sab instanceof SharedArrayBuffer, "not an instance of this realm's SharedArrayBuffer");
            function Here() {}
            Here.prototype = null;
            assert.isTrue(Object.getPrototypeOf(Reflect.construct(SharedArrayBuffer, [8], Here)) === SharedArrayBuffer.prototype,
                "a newTarget of this realm keeps this realm's SharedArrayBuffer.prototype");

            // The abstract Iterator constructor has a fallback of its own.
            assert.isTrue(Object.getPrototypeOf(Reflect.construct(Iterator, [], c)) === other.Iterator.prototype, "Iterator");
            assert.isTrue(Object.getPrototypeOf(Reflect.construct(Iterator, [], Here)) === Iterator.prototype,
                "a newTarget of this realm keeps this realm's Iterator.prototype");
        }
    },
    {
        name: "GetFunctionRealm follows bound and proxy target chains",
        body() {
            // bound chain: bound of other-realm Function -> other's Date.prototype
            var bound = other.Function.bind(null);
            bound.prototype = undefined;
            var d = Reflect.construct(Date, [], bound);
            assert.isTrue(Object.getPrototypeOf(d) === other.Date.prototype, "bound newTarget realm");

            // proxy chain: realm2.Proxy(realm1.Function) -> realm1's Array.prototype
            var c = new other.Function();
            c.prototype = false;
            var p = new Proxy(c, {});
            var a = Reflect.construct(Array, [], p);
            assert.isTrue(Object.getPrototypeOf(a) === other.Array.prototype, "proxy newTarget realm");

            // SharedArrayBuffer takes the realm of a bound or a proxied newTarget the same way.
            assert.isTrue(Object.getPrototypeOf(Reflect.construct(SharedArrayBuffer, [8], bound)) === other.SharedArrayBuffer.prototype,
                "bound newTarget realm: SharedArrayBuffer");
            assert.isTrue(Object.getPrototypeOf(Reflect.construct(SharedArrayBuffer, [8], p)) === other.SharedArrayBuffer.prototype,
                "proxy newTarget realm: SharedArrayBuffer");

            // ...and so does the Iterator constructor's: its realm is the target's, not the proxy's.
            assert.isTrue(Object.getPrototypeOf(Reflect.construct(Iterator, [], bound)) === other.Iterator.prototype,
                "bound newTarget realm: Iterator");
            assert.isTrue(Object.getPrototypeOf(Reflect.construct(Iterator, [], p)) === other.Iterator.prototype,
                "proxy newTarget realm: Iterator");
        }
    },
    {
        name: "Proxy [[Call]]/[[Construct]] TypeErrors and arguments array use the caller's realm",
        body() {
            // NOTE: the handler closures stay in the main realm on purpose:
            // the caller-realm arguments array is spec-mandated to cross into
            // the trap's frame unmarshaled, which the debug build's
            // ValidateRegValue marshal check flags when the trap itself is in
            // the other realm (recorded residual in doc/e3-cross-realm.md).
            // The proxies themselves are allocated in the other realm, so the
            // realm selection under test is unchanged.
            var f = new other.Proxy(function () {}, { apply: function (_, __, args) { return args; } });
            var args = f(1, 2);
            assert.isTrue(args.constructor === Array, "apply trap args array from caller realm");
            assert.isTrue(Array.isArray(args) && args[0] === 1 && args[1] === 2, "apply trap args values");

            var g2 = new other.Proxy(function () {}, { construct: function (t, args) { return args; } });
            var cargs = new g2(3, 4);
            assert.isTrue(cargs.constructor === Array, "construct trap args array from caller realm");
            assert.isTrue(cargs[0] === 3 && cargs[1] === 4, "construct trap args values");

            // revoked proxy: [[Construct]] exists and throws caller-realm TypeError
            var rev = other.eval('(function(){ var r = Proxy.revocable(function(){}, {}); r.revoke(); return r; })()');
            var caught = null;
            try { new rev.proxy(); } catch (e) { caught = e; }
            assert.isTrue(caught !== null, "new revoked proxy throws");
            assert.isTrue(caught.constructor === TypeError, "revoked proxy construct TypeError from caller realm");
            // and via [[Call]]
            caught = null;
            try { rev.proxy(); } catch (e) { caught = e; }
            assert.isTrue(caught !== null && caught.constructor === TypeError, "revoked proxy call TypeError from caller realm");

            // trap returns a primitive from [[Construct]]: caller-realm TypeError
            var bad = new other.Proxy(function () {}, { construct: function () { return 5; } });
            caught = null;
            try { new bad(); } catch (e) { caught = e; }
            assert.isTrue(caught !== null && caught.constructor === TypeError, "construct trap non-object TypeError from caller realm");
        }
    },
    {
        name: "ArraySetLength RangeError is thrown in the caller's realm",
        body() {
            var arr = new other.Array();
            var caught = null;
            try { arr.length = 4294967296; } catch (e) { caught = e; }
            assert.isTrue(caught !== null, "array.length overflow throws");
            assert.isTrue(caught.constructor === RangeError, "RangeError from caller realm");
        }
    },
    {
        name: "IsArray on a revoked Proxy throws in the caller's realm (JSON replacer)",
        body() {
            var r = other.eval('(function(){ var rev = Proxy.revocable([], {}); rev.revoke(); return rev; })()');
            var caught = null;
            try { JSON.stringify({}, r.proxy); } catch (e) { caught = e; }
            assert.isTrue(caught !== null, "JSON.stringify with revoked replacer throws");
            assert.isTrue(caught.constructor === TypeError, "TypeError from caller realm");
        }
    },
    {
        name: "Indirect eval realm scoping (e3-R4): cross-realm eval at direct-eval position evaluates in callee realm as indirect eval",
        body() {
            other.eval('var x = "outside";');
            var otherEval = other.eval;
            function test() {
                var x = "inside";
                return otherEval("x");
            }
            assert.areEqual("outside", test(), "cross-realm eval call syntax evaluates in callee realm without capturing caller scope");

            // Also test when assigned to local 'eval' identifier (direct-eval syntax at call site)
            function test2() {
                var eval = otherEval;
                var x = "inside2";
                return eval("x");
            }
            assert.areEqual("outside", test2(), "direct-eval call syntax to cross-realm eval evaluates as indirect eval");
        }
    },
    {
        name: "Cross-realm derived constructor default prototype (e3-R3)",
        body() {
            class Base {}
            var f = new other.Function();
            f.prototype = null;
            var p = new Proxy(f, {});
            var d = Reflect.construct(Base, [], p);
            assert.isTrue(Object.getPrototypeOf(d) === other.Object.prototype, "Proxy newTarget default proto from newTarget realm");
        }
    },
    {
        name: "Cross-realm property strings work as property keys",
        body() {
            other.eval("var crossKey = 'crossProp'; var crossObj = { crossProp: 1 };");
            var key = other.crossKey;
            var obj = { crossProp: 1 };
            assert.areEqual(true, Object.prototype.hasOwnProperty.call(obj, key), "hasOwnProperty with cross-realm key");
            assert.areEqual(true, Object.hasOwn(obj, key), "Object.hasOwn with cross-realm key");
            assert.areEqual(true, Object.prototype.propertyIsEnumerable.call(obj, key), "propertyIsEnumerable with cross-realm key");
            assert.areEqual(1, Object.getOwnPropertyDescriptor(obj, key).value, "getOwnPropertyDescriptor with cross-realm key");
        }
    },
    {
        name: "Cross-realm SAB/Iterator prototypes marshal cleanly across realms",
        body() {
            other.eval("function FNull() {} FNull.prototype = null; var pNull = new Proxy(FNull, {});");
            var sab = Reflect.construct(SharedArrayBuffer, [8], other.FNull);
            var sabProto = Object.getPrototypeOf(sab);
            sabProto.crossProp = { x: 123 };
            assert.areEqual(8, sab.slice(0).byteLength, "cross-realm SharedArrayBuffer slice works");
            assert.areEqual(123, other.SharedArrayBuffer.prototype.crossProp.x, "cross-realm SAB prototype property visible");
            delete other.SharedArrayBuffer.prototype.crossProp;

            var it = Reflect.construct(Iterator, [], other.pNull);
            var itProto = Object.getPrototypeOf(it);
            assert.areEqual("2,3", itProto.map.call([1, 2].values(), function (x) { return x + 1; }).toArray().join(","), "cross-realm Iterator prototype map works");
        }
    },
];

testRunner.run(tests, { verbose: WScript.Arguments[0] != "summary" });
