//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

WScript.LoadScriptFile("..\\UnitTestFramework\\UnitTestFramework.js");

var tests = [
    {
        name: "3A-1: CaptureStackTraceSetter uses own data property, respects freeze/non-extensible, and marshals CrossSite",
        body: function () {
            "use strict";

            // 1. Frozen descendant of captureStackTrace target throws TypeError without mutating prototype
            var proto = {};
            Error.captureStackTrace(proto);
            var origProtoStack = proto.stack;
            var frozenChild = Object.freeze(Object.create(proto));
            assert.throws(function () { frozenChild.stack = 42; }, TypeError);
            assert.areEqual(undefined, Object.getOwnPropertyDescriptor(frozenChild, "stack"));
            assert.areEqual(undefined, frozenChild.stack);
            assert.areEqual(origProtoStack, proto.stack);

            // 2. Non-extensible child without own stack also throws TypeError
            var nonExtChild = Object.preventExtensions(Object.create(proto));
            assert.throws(function () { nonExtChild.stack = "x"; }, TypeError);

            // 3. Extensible child defines own data property without mutating prototype StackTraceCache
            var extChild = Object.create(proto);
            extChild.stack = 99;
            var childDesc = Object.getOwnPropertyDescriptor(extChild, "stack");
            assert.areEqual(99, childDesc.value);
            assert.isTrue(childDesc.writable);
            assert.isTrue(childDesc.enumerable);
            assert.isTrue(childDesc.configurable);
            assert.areEqual(origProtoStack, proto.stack);

            // 4. Calling CaptureStackTraceSetter directly on an Error defines own data stack (never poisons StackTraceCache)
            var carrier = {};
            Error.captureStackTrace(carrier);
            var captureSetter = Object.getOwnPropertyDescriptor(carrier, "stack").set;

            var err = new Error("e1");
            captureSetter.call(err, 12345);
            assert.areEqual(12345, err.stack);
            var errOwnDesc = Object.getOwnPropertyDescriptor(err, "stack");
            assert.areEqual(12345, errOwnDesc.value);
            assert.isTrue(errOwnDesc.writable);
            assert.isTrue(errOwnDesc.enumerable);
            assert.isTrue(errOwnDesc.configurable);
            assert.isTrue(delete err.stack);
            assert.areEqual("string", typeof err.stack);
            assert.isTrue(err.stack.indexOf("Error: e1") === 0);

            // Frozen Error rejects CaptureStackTraceSetter
            var frozenErr = Object.freeze(new Error("frozen"));
            assert.throws(function () { captureSetter.call(frozenErr, "bad"); }, TypeError);
            assert.isTrue(frozenErr.stack.indexOf("Error: frozen") === 0);

            // 5. Cross-realm CrossSite marshaling for CaptureStackTraceSetter and FormatStackTrace cache
            var realmB = WScript.LoadScript(
                "function makeErr(m) { return new Error(m); }\n" +
                "function readStack(e) { return e.stack; }\n" +
                "function readStackProp(e) { return e.stack.secret; }\n",
                "samethread"
            );
            var errB = realmB.makeErr("cross");
            var rawObjA = { secret: 77 };
            captureSetter.call(errB, rawObjA);
            assert.areEqual(77, realmB.readStackProp(errB));
            assert.isTrue(delete errB.stack);
            var sFromA = errB.stack;
            var sFromB = realmB.readStack(errB);
            assert.isTrue(typeof sFromA === "string" && sFromA.indexOf("Error: cross") === 0);
            assert.areEqual(sFromA, sFromB);
        }
    },
    {
        name: "3A-2: Rethrow, captureStackTrace+throw, and EntryStackSetter preserve stack",
        body: function () {
            // 1. Rethrow preserves original throw stack
            function innerThrow() {
                throw new Error("boom");
            }
            function outerCatchRethrow() {
                try {
                    innerThrow();
                } catch (e) {
                    throw e;
                }
            }
            var caught = null;
            try {
                outerCatchRethrow();
            } catch (e) {
                caught = e;
            }
            assert.isTrue(caught !== null);
            assert.isTrue(caught.stack.indexOf("innerThrow") !== -1, "stack must keep innerThrow: " + caught.stack);

            // 2. Error.captureStackTrace + throw preserves captured stack and constructorOpt elision
            class SubError extends Error {
                constructor(msg) {
                    super(msg);
                    Error.captureStackTrace(this, SubError);
                }
            }
            function buildSub() {
                return new SubError("sub-msg");
            }
            function throwSub() {
                var e = buildSub();
                throw e;
            }
            var subCaught = null;
            try {
                throwSub();
            } catch (e) {
                subCaught = e;
            }
            assert.isTrue(subCaught !== null);
            assert.areEqual(-1, subCaught.stack.indexOf("SubError"), "SubError frame must remain elided: " + subCaught.stack);
            assert.isTrue(subCaught.stack.indexOf("buildSub") !== -1, "buildSub frame must remain: " + subCaught.stack);

            // 3. e.stack = 'custom'; throw e; delete e.stack preserves original stack
            function originFrame() {
                return new Error("redefined");
            }
            function rethrowAfterSet() {
                var e = originFrame();
                e.stack = "custom";
                throw e;
            }
            var redCaught = null;
            try {
                rethrowAfterSet();
            } catch (e) {
                redCaught = e;
            }
            assert.areEqual("custom", redCaught.stack);
            assert.isTrue(delete redCaught.stack);
            assert.isTrue(redCaught.stack.indexOf("originFrame") !== -1, "original construction stack preserved: " + redCaught.stack);
        }
    },
    {
        name: "3A-3: FormatStackTrace handles Object.create(null), {name, message}, and null-proto Error",
        body: function () {
            function captureHere(target) {
                Error.captureStackTrace(target);
            }

            // 1. Object.create(null) does not throw TypeError and defaults to "Error"
            var nullProto = Object.create(null);
            captureHere(nullProto);
            assert.isTrue(nullProto.stack.indexOf("Error\n") === 0 || nullProto.stack === "Error");
            assert.isTrue(nullProto.stack.indexOf("captureHere") !== -1);

            // 2. Plain object with name/message formats "Custom: boom" instead of "[object Object]"
            var namedObj = { name: "Custom", message: "boom" };
            captureHere(namedObj);
            assert.isTrue(namedObj.stack.indexOf("Custom: boom\n") === 0, "got: " + namedObj.stack);

            var emptyName = { name: "", message: "only-msg" };
            captureHere(emptyName);
            assert.isTrue(emptyName.stack.indexOf("only-msg\n") === 0, "got: " + emptyName.stack);

            // 3. Null-prototype Error instance falls back cleanly to name/message
            var nullProtoErr = new Error("detached");
            Object.setPrototypeOf(nullProtoErr, null);
            var getStack = Object.getOwnPropertyDescriptor(Error.prototype, "stack").get;
            var detachedStack = getStack.call(nullProtoErr);
            assert.isTrue(detachedStack.indexOf("Error: detached\n") === 0, "got: " + detachedStack);

            // 4. Error instance with custom toString override keeps working
            var customErr = new Error("ignored");
            customErr.toString = function () { return "CustomErrString"; };
            assert.isTrue(customErr.stack.indexOf("CustomErrString\n") === 0);
        }
    },
    {
        name: "3A-4: EntryCaptureStackTrace validates postDesc before mutating internal slots and skips eager formatting on configurable own stack",
        body: function () {
            // 1. Throwing after GetStackTraceLimit preserves original internal stack
            var err = new Error("orig");
            var orig = err.stack;
            var savedDesc = Object.getOwnPropertyDescriptor(Error, "stackTraceLimit");
            try {
                Object.defineProperty(Error, "stackTraceLimit", {
                    configurable: true,
                    get: function () {
                        Object.defineProperty(err, "stack", { value: "locked", writable: false, configurable: true });
                        return 10;
                    }
                });
                assert.throws(function () { Error.captureStackTrace(err); }, TypeError);
            } finally {
                Object.defineProperty(Error, "stackTraceLimit", savedDesc);
            }
            assert.areEqual("locked", err.stack);
            assert.isTrue(delete err.stack);
            assert.areEqual(orig, err.stack, "original internal stack must remain intact after failed captureStackTrace");

            // 2. Configurable writable own data stack is deleted lazily without calling name/message getters
            var err2 = new Error("lazy");
            err2.stack = "old-own";
            var nameGetterCalled = false;
            Object.defineProperty(err2, "name", {
                configurable: true,
                get: function () {
                    nameGetterCalled = true;
                    return "LazyName";
                }
            });
            Error.captureStackTrace(err2);
            assert.isFalse(nameGetterCalled, "captureStackTrace must not eagerly format configurable own stack");
            assert.isFalse(Object.prototype.hasOwnProperty.call(err2, "stack"));
            assert.isTrue(err2.stack.indexOf("LazyName: lazy") === 0);
            assert.isTrue(nameGetterCalled);
        }
    },
    {
        name: "3A-5: EntryCaptureStackTrace non-extensible with configurable own stack",
        body: function () {
            var o = Object.preventExtensions({ stack: "old" });
            Error.captureStackTrace(o);
            var desc = Object.getOwnPropertyDescriptor(o, "stack");
            assert.isTrue("get" in desc && "set" in desc);
            assert.isTrue(o.stack.indexOf("Error\n") === 0);

            // Reentrant delete + preventExtensions during stackTraceLimit getter throws TypeError
            var target = { stack: "old" };
            var savedDesc = Object.getOwnPropertyDescriptor(Error, "stackTraceLimit");
            try {
                Object.defineProperty(Error, "stackTraceLimit", {
                    configurable: true,
                    get: function () {
                        delete target.stack;
                        Object.preventExtensions(target);
                        return 10;
                    }
                });
                assert.throws(function () { Error.captureStackTrace(target); }, TypeError);
            } finally {
                Object.defineProperty(Error, "stackTraceLimit", savedDesc);
            }
        }
    },
    {
        name: "3A-6: Reentrant captureStackTrace in message getter and negative/NaN/-Infinity stackTraceLimit",
        body: function () {
            // 1. Reentrant Error.captureStackTrace inside message getter
            function helperElide(target) {
                Error.captureStackTrace(target, helperElide);
            }
            var e = new Error();
            var ran = false;
            Object.defineProperty(e, "message", {
                configurable: true,
                get: function () {
                    if (!ran) {
                        ran = true;
                        helperElide(e);
                    }
                    return "msg";
                }
            });
            var s = e.stack;
            assert.isTrue(s.indexOf("Error: msg") === 0);
            assert.areEqual(-1, s.indexOf("helperElide"));

            // 2. Negative, -Infinity, NaN stackTraceLimit yields 0 frames on Error.captureStackTrace
            var savedDesc = Object.getOwnPropertyDescriptor(Error, "stackTraceLimit");
            function captureWithLimit(lim) {
                Error.stackTraceLimit = lim;
                var target = { name: "Lim", message: "m" };
                Error.captureStackTrace(target);
                return target.stack;
            }
            try {
                assert.areEqual("Lim: m", captureWithLimit(-1));
                assert.areEqual("Lim: m", captureWithLimit(-3.5));
                assert.areEqual("Lim: m", captureWithLimit(-Infinity));
                assert.areEqual("Lim: m", captureWithLimit(NaN));
                assert.areEqual("Lim: m", captureWithLimit(0));
                assert.isTrue(captureWithLimit(Infinity).indexOf("\n") > 0);
            } finally {
                Object.defineProperty(Error, "stackTraceLimit", savedDesc);
            }
        }
    }
];

testRunner.runTests(tests, { verbose: WScript.Arguments[0] != "summary" });
