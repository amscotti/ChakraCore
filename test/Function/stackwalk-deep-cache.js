//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// Focused regression for JavascriptStackWalker / IsNativeAddress / CustomHeap
// caching invariants: deep eval recursion to overflow, Error.stack accuracy
// across deep/inlined frames, nested arrow super() in derived constructors,
// cross-ScriptContext stack walks, and Function.caller traversal.

function assert(cond, msg) {
    if (!cond) {
        throw new Error("Assertion failed: " + (msg || ""));
    }
}

function assertEq(actual, expected, msg) {
    if (actual !== expected) {
        throw new Error((msg || "Mismatch") + ": expected " + expected + ", got " + actual);
    }
}

// 1. Deep recursive direct eval to stack overflow (mirrors FuncBody.bug232281).
(function testDeepEvalOverflow() {
    var depth = 0;
    function recurseEval() {
        depth++;
        eval("  ");
        recurseEval();
    }
    var caught = null;
    try {
        recurseEval();
    } catch (e) {
        caught = e;
    }
    assert(caught instanceof Error, "expected Error on stack overflow");
    assertEq(caught.message, "Out of stack space", "overflow message");
    assert(depth > 100, "expected deep recursion before overflow, got " + depth);
})();

// 2. Deep Error.stack capture with large stackTraceLimit across warmed/inlined frames.
(function testDeepErrorStack() {
    var prevLimit = Error.stackTraceLimit;
    try {
        Error.stackTraceLimit = 600;
        function leafStack() {
            return new Error("boom").stack;
        }
        function midA(n) {
            if (n <= 0) {
                return leafStack();
            }
            return midB(n - 1);
        }
        function midB(n) {
            return midA(n - 1);
        }

        // Warm up so JIT + inlining can engage, then verify full stack trace.
        for (var i = 0; i < 20; i++) {
            var stack = midA(200);
            var lines = stack.split("\n");
            assert(lines.length >= 202, "expected >= 202 stack lines, got " + lines.length);
            assert(lines[1].indexOf("leafStack") !== -1, "top frame must be leafStack: " + lines[1]);
            assert(lines[2].indexOf("midA") !== -1 || lines[2].indexOf("midB") !== -1,
                "second frame must be midA/midB: " + lines[2]);
            assert(lines[200].indexOf("midA") !== -1 || lines[200].indexOf("midB") !== -1,
                "deep frame must be midA/midB: " + lines[200]);
        }
    } finally {
        Error.stackTraceLimit = prevLimit;
    }
})();

// 3. Deep stack walk from nested arrow eval("super...") in derived method and constructor.
(function testDeepArrowSuperEval() {
    class Base {
        constructor(v) {
            this.v = v;
        }
        getVal() {
            return this.v;
        }
    }
    class DerivedWithField extends Base {
        field = 10;
        constructor(v) {
            var arrow = () => eval("super(v)");
            function hop(n) {
                if (n > 0) {
                    return hop(n - 1);
                }
                return arrow();
            }
            hop(120);
        }
    }
    class Derived extends Base {
        constructor(v) {
            super(v);
            this.after = 10 + eval("super.getVal()");
        }
        deepMethod(n) {
            var arrow = () => eval("super.getVal()");
            function walk(k) {
                if (k > 0) {
                    return walk(k - 1);
                }
                return arrow();
            }
            return walk(n);
        }
    }

    for (var i = 0; i < 20; i++) {
        var threwSyntax = false;
        try {
            new DerivedWithField(32);
        } catch (e) {
            threwSyntax = e instanceof SyntaxError;
        }
        assert(threwSyntax, "deep arrow eval('super') in derived field ctor must throw SyntaxError");

        var d = new Derived(32);
        assertEq(d.after, 42, "derived ctor field + super.getVal");
        assertEq(d.deepMethod(150), 32, "derived deep arrow super.getVal");
    }
})();

// 4. Cross-ScriptContext stack walk (caller + Error.stack + cross-realm direct eval syntax).
(function testCrossContextStackWalk() {
    if (typeof WScript === "undefined" || typeof WScript.LoadScript !== "function") {
        return;
    }
    var other = WScript.LoadScript(
        "var globalFlag = 'other';\n" +
        "function callBack(fn, n) {\n" +
        "    if (n > 0) return callBack(fn, n - 1);\n" +
        "    return fn();\n" +
        "}\n" +
        "function getOtherEval() { return eval; }\n",
        "samethread"
    );

    var prevLimit = Error.stackTraceLimit;
    try {
        Error.stackTraceLimit = 200;
        function localLeaf() {
            return new Error("cross").stack;
        }
        function localRec(n) {
            if (n > 0) {
                return other.callBack(function () { return localRec(n - 1); }, 3);
            }
            return localLeaf();
        }
        for (var i = 0; i < 15; i++) {
            var s = localRec(12);
            assert(s.indexOf("localLeaf") !== -1, "localLeaf in cross-context stack");
            assert(s.indexOf("callBack") !== -1, "callBack in cross-context stack");
            assert(s.indexOf("localRec") !== -1, "localRec in cross-context stack");
        }

        // Cross-realm eval called with direct-eval syntax must still be indirect eval.
        var otherEval = other.getOtherEval();
        var localSecret = "local";
        (function () {
            var localSecret = "inner";
            var res = otherEval("typeof localSecret");
            assertEq(res, "undefined", "cross-realm eval must execute in target global scope");
        })();
    } finally {
        Error.stackTraceLimit = prevLimit;
    }
})();

// 5. Sloppy Function.caller traversal across deep recursive frames.
(function testFunctionCallerWalk() {
    function inner(n) {
        if (n > 0) {
            return outer(n - 1);
        }
        var c = inner.caller;
        assertEq(c, outer, "inner.caller must be outer");
        return c.caller === inner ? 1 : 0;
    }
    function outer(n) {
        return inner(n);
    }
    for (var i = 0; i < 20; i++) {
        assertEq(outer(150), 1, "deep caller chain");
    }
})();

print("pass");
