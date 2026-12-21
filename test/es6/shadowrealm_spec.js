//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

WScript.LoadScriptFile("..\\UnitTestFramework\\UnitTestFramework.js");

function maybeGC() {
    if (typeof CollectGarbage === "function") {
        CollectGarbage();
    }
}

var asyncResults = [];
var asyncFailures = [];

var tests = [
    {
        name: "ShadowRealm constructor, prototype, and cross-realm Reflect.construct",
        body: function () {
            assert.isTrue(typeof ShadowRealm === "function", "ShadowRealm global should exist");
            assert.areEqual(0, ShadowRealm.length, "ShadowRealm.length === 0");
            assert.areEqual("ShadowRealm", ShadowRealm.name, "ShadowRealm.name");
            assert.areEqual("ShadowRealm", ShadowRealm.prototype[Symbol.toStringTag], "toStringTag");
            assert.areEqual(1, ShadowRealm.prototype.evaluate.length, "evaluate.length === 1");
            assert.areEqual(2, ShadowRealm.prototype.importValue.length, "importValue.length === 2");

            assert.throws(function () {
                ShadowRealm();
            }, TypeError, "ShadowRealm requires new");

            var realm = new ShadowRealm();
            assert.areEqual(Object.getPrototypeOf(realm), ShadowRealm.prototype);
            assert.areEqual("[object ShadowRealm]", Object.prototype.toString.call(realm));

            var other = WScript.LoadScript("function Other() {} Other.prototype = null; var OtherSR = ShadowRealm;", "samethread");
            var crossInstance = Reflect.construct(ShadowRealm, [], other.Other);
            assert.areEqual(Object.getPrototypeOf(crossInstance), other.ShadowRealm.prototype,
                "cross-realm Reflect.construct with non-object prototype uses newTarget's realm prototype");

            var Boom = Object.defineProperty((function () {}).bind(), "prototype", {
                get: function () { throw new RangeError("boom"); }
            });
            assert.throws(function () {
                Reflect.construct(ShadowRealm, [], Boom);
            }, RangeError, "newTarget.prototype getter error propagates directly");
        }
    },
    {
        name: "ShadowRealm.prototype.evaluate semantics and isolation",
        body: function () {
            var realm = new ShadowRealm();

            assert.throws(function () { realm.evaluate.call({}, "1"); }, TypeError);
            assert.throws(function () { realm.evaluate(123); }, TypeError);
            assert.throws(function () { realm.evaluate({ toString: function () { throw new RangeError("nope"); } }); }, TypeError);

            assert.areEqual(42, realm.evaluate("21 + 21"));
            assert.areEqual(undefined, realm.evaluate(""));
            assert.areEqual(null, realm.evaluate("null"));
            assert.areEqual(true, realm.evaluate("!false"));
            assert.areEqual("hello", realm.evaluate("'hel' + 'lo'"));
            assert.areEqual(9007199254740993n, realm.evaluate("9007199254740991n + 2n"));
            assert.areEqual(Symbol.for("sr.sym"), realm.evaluate("Symbol.for('sr.sym')"));

            assert.areEqual("undefined", realm.evaluate("typeof WScript"));
            assert.isTrue(realm.evaluate("this === globalThis"));
            assert.isTrue(realm.evaluate("var globalX = 99; globalThis.globalX === 99"));
            assert.areEqual(99, realm.evaluate("globalX"));
            assert.isTrue(realm.evaluate("(function () { return this !== undefined; })()"),
                "evaluate should not force strict mode");

            assert.throws(function () { realm.evaluate("({})"); }, TypeError, "object cannot cross boundary");
            assert.throws(function () { realm.evaluate("[1, 2]"); }, TypeError, "array cannot cross boundary");

            assert.throws(function () { realm.evaluate("var x = ;"); }, SyntaxError, "parse error throws caller SyntaxError");
            var caughtSyntax = null;
            try {
                realm.evaluate("function (");
            } catch (e) {
                caughtSyntax = e;
            }
            assert.isTrue(caughtSyntax instanceof SyntaxError);
            assert.areEqual(Object.getPrototypeOf(caughtSyntax), SyntaxError.prototype);

            var caughtRuntime = null;
            try {
                realm.evaluate("throw new RangeError('inner');");
            } catch (e) {
                caughtRuntime = e;
            }
            assert.isTrue(caughtRuntime instanceof TypeError, "runtime completion converts to caller TypeError");
            assert.areEqual(Object.getPrototypeOf(caughtRuntime), TypeError.prototype);
        }
    },
    {
        name: "WrappedFunction callable boundary, metadata, proxy/revocation, and nested realms",
        body: function () {
            var realmA = new ShadowRealm();
            var realmB = new ShadowRealm();

            var fn = realmA.evaluate(
                "function greet(a, b) { return a + ':' + b + ':' + (typeof this); } greet"
            );
            var strictFn = realmA.evaluate(
                "'use strict'; function strictGreet(a, b) { return a + ':' + b + ':' + (typeof this); } strictGreet"
            );
            assert.areEqual(Object.getPrototypeOf(fn), Function.prototype);
            assert.areEqual(2, fn.length);
            assert.areEqual("greet", fn.name);
            assert.areEqual("hi:7:object", fn("hi", 7));
            assert.areEqual("hi:7:undefined", strictFn("hi", 7));
            assert.areEqual("hi:7:number", strictFn.call(42, "hi", 7));

            assert.throws(function () { new fn(); }, TypeError, "WrappedFunction is not a constructor");
            assert.throws(function () { fn({}, 1); }, TypeError, "non-callable object argument throws caller TypeError");
            assert.throws(function () { fn.call({}, "a", "b"); }, TypeError, "non-callable object thisArg throws caller TypeError");

            var customMeta = realmA.evaluate(
                "Object.defineProperties(() => {}, { length: { value: Infinity }, name: { value: 123 } })"
            );
            assert.areEqual(Infinity, customMeta.length);
            assert.areEqual("", customMeta.name);

            assert.throws(function () {
                realmA.evaluate(
                    "var f = () => {}; Object.defineProperty(f, 'length', { get() { throw new RangeError('len'); } }); f"
                );
            }, TypeError, "CopyNameAndLength abrupt completion maps to caller TypeError");

            var rev = realmA.evaluate("globalThis.rev = Proxy.revocable((x) => x + 1, {}); globalThis.rev.proxy");
            assert.areEqual(11, rev(10));
            realmA.evaluate("globalThis.rev.revoke()");
            assert.throws(function () { rev(10); }, TypeError, "calling wrapped revoked proxy throws caller TypeError");

            var outerCallback = function (n) { return n * 3; };
            var compose = realmA.evaluate("(cb) => (x) => cb(x) + 1");
            var innerWrap = compose(outerCallback);
            assert.areEqual(16, innerWrap(5));

            var forwardToB = realmB.evaluate("(f) => (v) => f(v) + 100");
            var crossNested = forwardToB(innerWrap);
            assert.areEqual(116, crossNested(5));

            var errFromOuter = realmA.evaluate("(cb) => () => { cb({}); }");
            var errCatcher = realmA.evaluate("(cb) => { try { cb(); } catch (e) { return e instanceof TypeError; } return false; }");
            assert.isTrue(errCatcher(errFromOuter(function () {})),
                "WrappedFunction failure inside realmA creates TypeError in realmA");
        }
    },
    {
        name: "ShadowRealm GC lifetime, cross-realm retention, and cycle collection",
        body: function () {
            var fnOnly = (function () {
                var ephemeral = new ShadowRealm();
                return ephemeral.evaluate("var n = 0; function inc(d) { n += d; return n; } inc");
            })();
            for (var i = 0; i < 4; i++) {
                maybeGC();
            }
            assert.areEqual(5, fnOnly(5));
            assert.areEqual(12, fnOnly(7));

            var survivingFromSubRealm = (function () {
                var sub = WScript.LoadScript("var make = () => new ShadowRealm();", "samethread");
                var sr = sub.make();
                return sr.evaluate("var s = 10; () => ++s");
            })();
            for (var j = 0; j < 4; j++) {
                maybeGC();
            }
            assert.areEqual(11, survivingFromSubRealm());

            (function () {
                var sr1 = new ShadowRealm();
                var sr2 = new ShadowRealm();
                var f1 = sr1.evaluate("var ref = null; (x) => { ref = x; return 1; }");
                var f2 = sr2.evaluate("var ref = null; (x) => { ref = x; return 2; }");
                f1(f2);
                f2(f1);
            })();
            maybeGC();
            maybeGC();
        }
    },
    {
        name: "ShadowRealm.prototype.importValue validation, isolation, and async settlement",
        body: function () {
            var realm1 = new ShadowRealm();
            var realm2 = new ShadowRealm();
            globalThis.__srRealmTag = "OUTER";
            realm1.evaluate("globalThis.__srRealmTag = 'REALM1';");
            realm2.evaluate("globalThis.__srRealmTag = 'REALM2';");

            WScript.RegisterModuleSource("sr_counter.js",
                "let c = 0;\n" +
                "export function next() { c += 1; return c; }\n" +
                "export function getTag() { return globalThis.__srRealmTag; }\n" +
                "export const answer = 42;\n" +
                "export const obj = { hidden: true };\n" +
                "export default function defFn(x) { return x * 2; }\n" +
                "export { answer as '0' };\n" +
                "export { tdzVal };\n" +
                "const tdzVal = 7;"
            );
            WScript.RegisterModuleSource("sr_bad_eval.js", "throw new RangeError('mod eval boom');");
            WScript.RegisterModuleSource("sr_tdz.js",
                "export function poke() {}\n" +
                "export let notYet = undefined;\n" +
                "throw new Error('early');\n"
            );

            assert.throws(function () { realm1.importValue.call({}, "sr_counter.js", "answer"); }, TypeError);
            assert.throws(function () {
                realm1.importValue({ toString: function () { throw new RangeError("spec"); } }, 123);
            }, RangeError, "ToString(specifier) runs before exportName string check");
            assert.throws(function () {
                realm1.importValue("sr_counter.js", 123);
            }, TypeError, "non-string exportName throws TypeError synchronously");
            assert.throws(function () {
                realm1.importValue("sr_counter.js", Symbol("x"));
            }, TypeError, "symbol exportName throws TypeError synchronously");

            Promise.all([
                realm1.importValue("sr_counter.js", "answer"),
                realm1.importValue("sr_counter.js", "default"),
                realm1.importValue("sr_counter.js", "0"),
                realm1.importValue("sr_counter.js", "next"),
                realm2.importValue("sr_counter.js", "next"),
                realm1.importValue("sr_counter.js", "getTag"),
                realm2.importValue("sr_counter.js", "getTag")
            ]).then(function (vals) {
                assert.areEqual(42, vals[0]);
                assert.throws(function () { vals[1](7); }, TypeError,
                    "calling WrappedFunction as array element passes Array thisArg which throws TypeError");
                var defFn = vals[1];
                var next1 = vals[3];
                var next2 = vals[4];
                var tag1 = vals[5];
                var tag2 = vals[6];
                assert.areEqual(14, defFn(7));
                assert.areEqual(42, vals[2]);
                assert.areEqual(1, next1());
                assert.areEqual(2, next1());
                assert.areEqual(1, next2(), "realm2 module state must be isolated from realm1");
                assert.areEqual("REALM1", tag1(), "imported module must see realm1 globalThis");
                assert.areEqual("REALM2", tag2(), "imported module must see realm2 globalThis");
                asyncResults.push("ok_imports");
            }).catch(function (err) {
                asyncFailures.push("ok_imports: " + err);
            });

            realm1.importValue("sr_counter.js", "missing").then(function () {
                asyncFailures.push("missing_export unexpectedly resolved");
            }, function (err) {
                assert.isTrue(err instanceof TypeError);
                assert.areEqual(Object.getPrototypeOf(err), TypeError.prototype);
                asyncResults.push("missing_export_rejected");
            });

            realm1.importValue("sr_counter.js", "obj").then(function () {
                asyncFailures.push("obj_export unexpectedly resolved");
            }, function (err) {
                assert.isTrue(err instanceof TypeError);
                asyncResults.push("obj_export_rejected");
            });

            realm1.importValue("sr_bad_eval.js", "x").then(function () {
                asyncFailures.push("bad_eval unexpectedly resolved");
            }, function (err) {
                assert.isTrue(err instanceof TypeError);
                asyncResults.push("bad_eval_rejected");
            });

            realm1.importValue("sr_nonexistent_module_xyz.js", "x").then(function () {
                asyncFailures.push("nonexistent unexpectedly resolved");
            }, function (err) {
                assert.isTrue(err instanceof TypeError);
                asyncResults.push("nonexistent_rejected");
            });

            WScript.LoadModule(
                "import { answer } from 'sr_counter.js';\n" +
                "const modRealm = new ShadowRealm();\n" +
                "modRealm.importValue('sr_counter.js', 'answer').then(function (v) {\n" +
                "    if (v !== 42 || answer !== 42) throw new Error('module importValue mismatch');\n" +
                "    asyncResults.push('module_caller_ok');\n" +
                "}).catch(function (e) { asyncFailures.push('module_caller: ' + e); });",
                "samethread"
            );
        }
    },
    {
        name: "ShadowRealm.prototype.importValue bytes module uses target realm intrinsics",
        body: function () {
            WScript.RegisterModuleSource("sr_host_bytes_fixture.bin", "ABC");
            WScript.RegisterModuleSource(
                "sr_host_bytes_consumer.js",
                "import bytes from 'sr_host_bytes_fixture.bin' with { type: 'bytes' };\n" +
                "export const ok =\n" +
                "    bytes instanceof Uint8Array &&\n" +
                "    Object.getPrototypeOf(bytes) === Uint8Array.prototype &&\n" +
                "    bytes.constructor === Uint8Array &&\n" +
                "    bytes.buffer instanceof ArrayBuffer &&\n" +
                "    Object.getPrototypeOf(bytes.buffer) === ArrayBuffer.prototype &&\n" +
                "    bytes.buffer.immutable === true &&\n" +
                "    bytes.length === 3 &&\n" +
                "    bytes[0] === 65 && bytes[1] === 66 && bytes[2] === 67;\n"
            );

            var realm = new ShadowRealm();
            var savedTransferToImmutable = ArrayBuffer.prototype.transferToImmutable;
            var transferCalls = 0;
            ArrayBuffer.prototype.transferToImmutable = function () {
                transferCalls++;
                throw new Error("tampered transferToImmutable");
            };
            function restoreArrayBufferPrototype() {
                ArrayBuffer.prototype.transferToImmutable = savedTransferToImmutable;
            }

            realm.importValue("sr_host_bytes_consumer.js", "ok").then(function (ok) {
                restoreArrayBufferPrototype();
                assert.areEqual(true, ok, "bytes import must be a Uint8Array of the ShadowRealm realm");
                assert.areEqual(0, transferCalls, "bytes import must not invoke mutable ArrayBuffer.prototype.transferToImmutable");
                asyncResults.push("bytes_module_ok");
            }, function (err) {
                restoreArrayBufferPrototype();
                asyncFailures.push("bytes_module: " + err);
            });
        }
    },
    {
        name: "WrappedFunction with >32 callable arguments keeps wrapped args rooted across GC",
        body: function () {
            var realm = new ShadowRealm();
            var sumWrapped = realm.evaluate(
                "(function () { var s = 0; for (var i = 0; i < arguments.length; i++) { var f = arguments[i]; s += f(); } return s; })"
            );
            var fns = [];
            for (var i = 1; i <= 40; i++) {
                (function (n) {
                    var fn = function () { return n; };
                    Object.defineProperty(fn, "name", {
                        configurable: true,
                        get: function () {
                            if (typeof CollectGarbage === "function" && (n % 8 === 0)) {
                                CollectGarbage();
                            }
                            return "fn" + n;
                        }
                    });
                    fns.push(fn);
                })(i);
            }
            assert.areEqual(820, sumWrapped.apply(undefined, fns), "40 wrapped callable args survive GC");
        }
    }
];

testRunner.runTests(tests, { verbose: WScript.Arguments[0] != "summary" });

var expected = [
    "ok_imports",
    "missing_export_rejected",
    "obj_export_rejected",
    "bad_eval_rejected",
    "nonexistent_rejected",
    "module_caller_ok",
    "bytes_module_ok"
];
var attempts = 0;
function checkAsyncResults() {
    if (asyncFailures.length > 0) {
        throw new Error("Async ShadowRealm failures: " + asyncFailures.join("; "));
    }
    var missing = null;
    for (var i = 0; i < expected.length; i++) {
        if (asyncResults.indexOf(expected[i]) === -1) {
            missing = expected[i];
            break;
        }
    }
    if (missing === null) {
        return;
    }
    if (++attempts < 200) {
        WScript.SetTimeout(checkAsyncResults, 25);
        return;
    }
    throw new Error("Missing async ShadowRealm result: " + missing);
}
WScript.SetTimeout(checkAsyncResults, 25);
