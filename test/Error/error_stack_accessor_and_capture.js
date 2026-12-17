//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

WScript.LoadScriptFile("..\\UnitTestFramework\\UnitTestFramework.js");

var tests = [
    {
        name: "Error.prototype.stack accessor descriptor and non-constructibility",
        body: function () {
            var desc = Object.getOwnPropertyDescriptor(Error.prototype, "stack");
            assert.isTrue(desc !== undefined, "Error.prototype must have own stack descriptor");
            assert.isFalse("value" in desc, "stack descriptor must not have value");
            assert.isFalse("writable" in desc, "stack descriptor must not have writable");
            assert.isFalse(desc.enumerable, "Error.prototype.stack must not be enumerable");
            assert.isTrue(desc.configurable, "Error.prototype.stack must be configurable");
            assert.areEqual("function", typeof desc.get);
            assert.areEqual("function", typeof desc.set);
            assert.areNotEqual(desc.get, desc.set);

            assert.areEqual("get stack", desc.get.name);
            assert.areEqual(0, desc.get.length);
            assert.areEqual("set stack", desc.set.name);
            assert.areEqual(1, desc.set.length);

            assert.throws(function () { new desc.get(); }, TypeError);
            assert.throws(function () { new desc.set(""); }, TypeError);
            assert.throws(function () { Reflect.construct(desc.get, []); }, TypeError);
            assert.throws(function () { Reflect.construct(desc.set, [""]); }, TypeError);

            var nativeProtos = [
                EvalError.prototype,
                RangeError.prototype,
                ReferenceError.prototype,
                SyntaxError.prototype,
                TypeError.prototype,
                URIError.prototype,
                AggregateError.prototype,
                SuppressedError.prototype
            ];
            for (var i = 0; i < nativeProtos.length; ++i) {
                assert.areEqual(
                    undefined,
                    Object.getOwnPropertyDescriptor(nativeProtos[i], "stack"),
                    "NativeError prototype must not have own stack"
                );
            }
        }
    },
    {
        name: "Error instances have no own stack property and inherit from Error.prototype",
        body: function () {
            var instances = [
                new Error("e"),
                Error("e2"),
                new TypeError("te"),
                new RangeError("re"),
                new AggregateError([], "ae"),
                new SuppressedError("a", "b", "se")
            ];
            class SubError extends Error {}
            instances.push(new SubError("sub"));

            for (var i = 0; i < instances.length; ++i) {
                var err = instances[i];
                assert.isFalse(Object.prototype.hasOwnProperty.call(err, "stack"));
                assert.areEqual(undefined, Object.getOwnPropertyDescriptor(err, "stack"));
                assert.areEqual(-1, Object.keys(err).indexOf("stack"));
                assert.areEqual(-1, Object.getOwnPropertyNames(err).indexOf("stack"));
                assert.areEqual("string", typeof err.stack);
                assert.areEqual("{}", JSON.stringify(err));
            }
        }
    },
    {
        name: "get Error.prototype.stack validation, Proxy, prototype chain, and integrity levels",
        body: function () {
            var get = Object.getOwnPropertyDescriptor(Error.prototype, "stack").get;

            var nonObjects = [undefined, null, 0, 1, "", "s", true, false, Symbol("s"), BigInt(1)];
            for (var i = 0; i < nonObjects.length; ++i) {
                var val = nonObjects[i];
                assert.throws(function () { get.call(val); }, TypeError);
            }

            assert.areEqual(undefined, get.call({}));
            assert.areEqual(undefined, get.call(Error.prototype));
            assert.areEqual(undefined, get.call(TypeError.prototype));
            assert.areEqual(undefined, get.call(Object.create(Error.prototype)));
            assert.areEqual(undefined, get.call(Object.create(new Error("inner"))));
            assert.areEqual(undefined, Object.create(new Error("inner")).stack);

            // Proxy has no [[ErrorData]] and must not invoke traps
            var trapCalled = false;
            var p = new Proxy(new Error("inner"), {
                get: function () { trapCalled = true; return "bad"; },
                getOwnPropertyDescriptor: function () { trapCalled = true; return undefined; }
            });
            assert.areEqual(undefined, get.call(p));
            assert.isFalse(trapCalled);

            // PreventExtensions / seal / freeze before first .stack read
            var e1 = new Error("ext");
            Object.preventExtensions(e1);
            assert.areEqual("string", typeof e1.stack);
            assert.isTrue(e1.stack.indexOf("Error: ext") === 0);

            var e2 = new Error("frozen");
            Object.freeze(e2);
            assert.areEqual("string", typeof e2.stack);
            assert.isTrue(e2.stack.indexOf("Error: frozen") === 0);
        }
    },
    {
        name: "get Error.prototype.stack reentrancy, GC during ToString, and throwing getters",
        body: function () {
            var get = Object.getOwnPropertyDescriptor(Error.prototype, "stack").get;

            // GC and reentrant stack read inside custom toString
            var entered = false;
            var err = new Error("reentrant");
            err.toString = function () {
                if (typeof CollectGarbage === "function") {
                    CollectGarbage();
                }
                if (!entered) {
                    entered = true;
                    return "Outer(" + err.stack.split("\n")[0] + ")";
                }
                return "Inner";
            };
            var s = err.stack;
            assert.isTrue(s.indexOf("Outer(Inner)") === 0, "got: " + s);
            assert.areEqual(s, err.stack, "cached stack should remain stable");

            // Exception from name/message/toString propagates instead of being swallowed
            var errThrow = new Error("x");
            Object.defineProperty(errThrow, "name", {
                get: function () { throw new RangeError("boom-name"); }
            });
            assert.throws(function () { return errThrow.stack; }, RangeError);

            // Error.captureStackTrace called inside toString refreshes stack before formatting
            function captureHelper(target) {
                Error.captureStackTrace(target, captureHelper);
            }
            var errMut = new Error("mut");
            var mutated = false;
            errMut.toString = function () {
                if (!mutated) {
                    mutated = true;
                    captureHelper(errMut);
                }
                return "MutatedHeader";
            };
            var mutStack = get.call(errMut);
            assert.isTrue(mutStack.indexOf("MutatedHeader") === 0);
            assert.areEqual(-1, mutStack.indexOf("captureHelper"), "captureHelper must be elided");
        }
    },
    {
        name: "set Error.prototype.stack spec compliance and delete round-trip",
        body: function () {
            var desc = Object.getOwnPropertyDescriptor(Error.prototype, "stack");
            var get = desc.get;
            var set = desc.set;

            assert.throws(function () { set.call(undefined, "a"); }, TypeError);
            assert.throws(function () { set.call(null, "a"); }, TypeError);
            assert.throws(function () { set.call(123, "a"); }, TypeError);
            assert.throws(function () { set.call(Error.prototype, "a"); }, TypeError);
            assert.throws(function () { Error.prototype.stack = "a"; }, TypeError);

            var err = new Error("msg");
            assert.throws(function () { set.call(err); }, TypeError);
            assert.throws(function () { err.stack = undefined; }, TypeError);
            assert.throws(function () { err.stack = null; }, TypeError);
            assert.throws(function () { err.stack = 42; }, TypeError);
            assert.throws(function () { err.stack = new String("boxed"); }, TypeError);
            assert.areEqual("string", typeof get.call(err));

            var ret = set.call(err, "custom-stack");
            assert.areEqual(undefined, ret);
            var ownDesc = Object.getOwnPropertyDescriptor(err, "stack");
            assert.areEqual("custom-stack", ownDesc.value);
            assert.isTrue(ownDesc.writable);
            assert.isTrue(ownDesc.enumerable);
            assert.isTrue(ownDesc.configurable);
            assert.areEqual("custom-stack", err.stack);
            assert.areEqual("string", typeof get.call(err));

            assert.isTrue(delete err.stack);
            assert.isFalse(Object.prototype.hasOwnProperty.call(err, "stack"));
            assert.areEqual("string", typeof err.stack);

            // Non-extensible instance without own stack rejects setter
            var nonExt = Object.preventExtensions(new Error("ne"));
            assert.throws(function () { nonExt.stack = "fail"; }, TypeError);
            assert.isFalse(Object.prototype.hasOwnProperty.call(nonExt, "stack"));
        }
    },
    {
        name: "Error.captureStackTrace descriptor, target validation, and non-Error targets",
        body: function () {
            var desc = Object.getOwnPropertyDescriptor(Error, "captureStackTrace");
            assert.isTrue(desc !== undefined);
            assert.areEqual("function", typeof desc.value);
            assert.isTrue(desc.writable);
            assert.isFalse(desc.enumerable);
            assert.isTrue(desc.configurable);
            assert.areEqual("captureStackTrace", Error.captureStackTrace.name);
            assert.areEqual(2, Error.captureStackTrace.length);
            assert.throws(function () { new Error.captureStackTrace({}); }, TypeError);
            assert.throws(function () { Reflect.construct(Error.captureStackTrace, [{}]); }, TypeError);

            var capture = Error.captureStackTrace;
            var badTargets = [undefined, null, 0, "str", true, Symbol("x"), BigInt(2)];
            for (var i = 0; i < badTargets.length; ++i) {
                var bad = badTargets[i];
                assert.throws(function () { capture(bad); }, TypeError);
            }

            assert.throws(function () { capture(Object.preventExtensions({})); }, TypeError);
            var nonExtWithStack = Object.preventExtensions({ stack: "x" });
            assert.areEqual(undefined, capture(nonExtWithStack));
            assert.isTrue("get" in Object.getOwnPropertyDescriptor(nonExtWithStack, "stack"));
            assert.isTrue(nonExtWithStack.stack.indexOf("Error") === 0);
            assert.throws(function () { capture(new Proxy({}, {})); }, TypeError);

            var nc = {};
            Object.defineProperty(nc, "stack", { value: "locked", configurable: false, writable: true });
            assert.throws(function () { capture(nc); }, TypeError);

            var obj = {
                toString: function () { return "CustomObj: boom"; }
            };
            assert.areEqual(undefined, capture(obj));
            var objDesc = Object.getOwnPropertyDescriptor(obj, "stack");
            assert.isFalse(objDesc.enumerable);
            assert.isTrue(objDesc.configurable);
            assert.areEqual("function", typeof objDesc.get);
            assert.areEqual("function", typeof objDesc.set);
            assert.areNotEqual(objDesc.get, objDesc.set);
            assert.areEqual(0, objDesc.get.length);
            assert.areEqual(1, objDesc.set.length);
            assert.throws(function () { new objDesc.get(); }, TypeError);
            assert.throws(function () { new objDesc.set(""); }, TypeError);

            assert.isTrue(obj.stack.indexOf("CustomObj: boom") === 0);
            assert.isTrue(obj.stack.indexOf("\n") > 0);

            // Assignment override on non-Error object (including non-string) defines own data property
            obj.stack = "override";
            assert.areEqual("override", obj.stack);
            assert.isTrue("value" in Object.getOwnPropertyDescriptor(obj, "stack"));
            obj.stack = 123;
            assert.areEqual(123, obj.stack);

            // Second captureStackTrace resets cached/overridden stack
            capture(obj);
            assert.isTrue(typeof obj.stack === "string" && obj.stack.indexOf("CustomObj: boom") === 0);

            // Freeze non-Error target after captureStackTrace before reading .stack
            var objFreeze = { toString: function () { return "FrozenObj"; } };
            capture(objFreeze);
            Object.freeze(objFreeze);
            assert.isTrue(objFreeze.stack.indexOf("FrozenObj") === 0);
        }
    },
    {
        name: "Error.captureStackTrace on Error targets (extensible, non-extensible, overwritten)",
        body: function () {
            var eNonExt = Object.preventExtensions(new Error("non-ext-err"));
            function hideMe() {
                Error.captureStackTrace(eNonExt, hideMe);
            }
            hideMe();
            assert.isFalse(Object.prototype.hasOwnProperty.call(eNonExt, "stack"));
            assert.isTrue(eNonExt.stack.indexOf("Error: non-ext-err") === 0);
            assert.areEqual(-1, eNonExt.stack.indexOf("hideMe"));

            // Overwritten writable own data property updated cleanly (even when sealed)
            var eOverwritten = new Error("over");
            eOverwritten.stack = "manual";
            Object.seal(eOverwritten);
            function hideOver() {
                Error.captureStackTrace(eOverwritten, hideOver);
            }
            hideOver();
            assert.isTrue(eOverwritten.stack.indexOf("Error: over") === 0);
            assert.areEqual(-1, eOverwritten.stack.indexOf("hideOver"));

            // Non-writable own data property throws TypeError
            var eFrozen = new Error("frozen-own");
            eFrozen.stack = "locked";
            Object.freeze(eFrozen);
            assert.throws(function () { Error.captureStackTrace(eFrozen); }, TypeError);
        }
    },
    {
        name: "Error.captureStackTrace constructorOpt elision and Error.stackTraceLimit",
        body: function () {
            function frameInner(opt) {
                var o = { toString: function () { return "Elision"; } };
                Error.captureStackTrace(o, opt);
                return o;
            }
            function frameOuter(opt) {
                return frameInner(opt);
            }
            function notOnStack() {}

            var sInner = frameOuter(frameInner).stack;
            assert.areEqual(-1, sInner.indexOf("frameInner"));
            assert.isTrue(sInner.indexOf("frameOuter") !== -1);

            var sOuter = frameOuter(frameOuter).stack;
            assert.areEqual(-1, sOuter.indexOf("frameInner"));
            assert.areEqual(-1, sOuter.indexOf("frameOuter"));

            var sNonFunc = frameOuter(123).stack;
            assert.isTrue(sNonFunc.indexOf("frameInner") !== -1);
            assert.isTrue(sNonFunc.indexOf("frameOuter") !== -1);

            var sSelf = frameOuter(Error.captureStackTrace).stack;
            assert.isTrue(sSelf.indexOf("frameInner") !== -1);

            var sMissing = frameOuter(notOnStack).stack;
            assert.areEqual("Elision", sMissing);

            // Recursive constructorOpt elides only topmost matching frame
            function rec(n, opt) {
                if (n > 0) {
                    return rec(n - 1, opt);
                }
                var o = { toString: function () { return "Rec"; } };
                Error.captureStackTrace(o, opt);
                return o;
            }
            var sRec = rec(2, rec).stack;
            var recMatches = sRec.match(/\bat rec\b/g) || [];
            assert.areEqual(2, recMatches.length, "should elide only topmost rec frame: " + sRec);

            // Respects Error.stackTraceLimit and reentrant getter preventing extensions
            var savedLimit = Error.stackTraceLimit;
            try {
                Error.stackTraceLimit = 1;
                var oLim = frameOuter(null);
                var lines = oLim.stack.split("\n");
                assert.areEqual(2, lines.length, "header + 1 frame");

                Error.stackTraceLimit = 0;
                var oZero = frameOuter(null);
                assert.areEqual("Elision", oZero.stack);

                var mutTarget = {};
                Object.defineProperty(Error, "stackTraceLimit", {
                    get: function () {
                        Object.preventExtensions(mutTarget);
                        return 2;
                    },
                    configurable: true
                });
                assert.throws(function () { Error.captureStackTrace(mutTarget); }, TypeError);
            } finally {
                Object.defineProperty(Error, "stackTraceLimit", {
                    value: savedLimit,
                    writable: true,
                    enumerable: true,
                    configurable: true
                });
            }
        }
    }
];

testRunner.runTests(tests, { verbose: WScript.Arguments[0] != "summary" });
