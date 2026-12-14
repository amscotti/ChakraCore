//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Focused ES2025 regressions for parser & bytecode scope/assignment fixes:
// 1. Parameter-environment var-shadowing & sloppy eval var env in param scope
// 2. Annex B CallExpression AssignmentTargetType (sloppy runtime ReferenceError vs strict early SyntaxError)
// 3. Keyed destructuring evaluation order (ToPropertyKey before ResolveBinding/EmitReference)
// 4. First-line HTMLCloseComment (`-->`) in Script/eval vs Module / mid-line
// 5. `let\nawait` in async functions & `let\nyield` in generators
// 6. Tagged-template callsite object distinctness across repeated `eval` calls
// 7. Strict global unresolvable assignment, `var` init inside `with` after LHS resolve,
//    and `export default` ASI early SyntaxError.

function assertEq(actual, expected, msg) {
    if (actual !== expected) {
        throw new Error("Expected " + String(expected) + ", got " + String(actual) + " (" + msg + ")");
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

// 1. Parameter-environment var-shadowing & sloppy eval in param expressions.
(function testParamEnvVarShadowing() {
    function fn(a = eval("var x = 'inside'; x"), b = () => x) {
        assertEq(a, "inside", "eval inside param sees inner x");
        assertEq(b(), "inside", "param closure sees param-env x");
        var x = "body";
        assertEq(x, "body", "body var shadows param-env x");
        assertEq(b(), "inside", "param closure still sees param-env x after body var assignment");
        return x;
    }
    var x = "outer";
    assertEq(fn(), "body", "fn body var");
    assertEq(x, "outer", "outer var untouched by param eval");

    function* gen(a = eval("var gx = 'inside'; gx"), b = () => gx) {
        var gx = "body";
        yield b();
        yield gx;
    }
    var it = gen();
    assertEq(it.next().value, "inside", "generator param closure sees param eval var");
    assertEq(it.next().value, "body", "generator body var shadows param eval var");

    var obj = {
        m({ [eval("var mx = 'inner'")]: k } = {}, f = () => mx) {
            assertEq(mx, "inner", "method body sees param eval var when unshadowed");
            assertEq(f(), "inner", "method param closure sees param eval var");
        }
    };
    obj.m();

    function withPropInit({ p: ignored = eval("var px = 'inner'") }) {
        assertEq(px, "inner", "param property initializer eval var visible in body");
    }
    withPropInit({});
})();

// 2. Annex B CallExpression AssignmentTargetType.
(function testAnnexBCallAssignmentTarget() {
    var calls = 0;
    function f() {
        calls++;
        return { x: 1 };
    }

    assertThrows(function () { f() = (calls += 10); }, ReferenceError, "simple assignment CallExpression LHS throws ReferenceError in sloppy mode");
    assertEq(calls, 1, "simple assignment LHS evaluated before ReferenceError without evaluating RHS");

    calls = 0;
    assertThrows(function () { f() += 1; }, ReferenceError, "compound assignment CallExpression LHS");
    assertEq(calls, 1, "compound assignment evaluates call once before throwing");

    calls = 0;
    assertThrows(function () { ++f(); }, ReferenceError, "prefix update CallExpression");
    assertEq(calls, 1, "prefix update evaluates call once");

    calls = 0;
    assertThrows(function () { f()++; }, ReferenceError, "postfix update CallExpression");
    assertEq(calls, 1, "postfix update evaluates call once");

    calls = 0;
    assertThrows(function () { for (f() in { a: 1 }) {} }, ReferenceError, "for-in CallExpression LHS");
    assertEq(calls, 1, "for-in evaluates CallExpression LHS before throwing");

    calls = 0;
    assertThrows(function () { for (f() of [1]) {} }, ReferenceError, "for-of CallExpression LHS");
    assertEq(calls, 1, "for-of evaluates CallExpression LHS before throwing");

    // Nested strict eval must still reject CallExpression assignment target at parse time.
    assertThrows(function () { eval('"use strict"; f() = 1;'); }, SyntaxError, "strict simple assignment CallExpression LHS is SyntaxError");
    assertThrows(function () { eval('"use strict"; for (f() of [1]) {}'); }, SyntaxError, "strict for-of CallExpression LHS is SyntaxError");
})();

// 3. Keyed destructuring evaluation order (ToPropertyKey before LHS reference resolution).
(function testKeyedDestructuringOrder() {
    var log = [];
    var obj = { a: 42 };
    var key = {
        toString() {
            log.push("toString");
            delete obj.t;
            return "a";
        }
    };
    obj.t = 0;
    with (obj) {
        ({ [key]: t } = { a: 99 });
    }
    assertEq(log.join(","), "toString", "ToPropertyKey ran once");
    assertEq(t, 99, "deleted with property before reference resolution creates global t in sloppy mode");

    log = [];
    var obj2 = { a: 7, u: 0 };
    var key2 = {
        toString() {
            log.push("key2");
            delete obj2.u;
            return "a";
        }
    };
    with (obj2) {
        var { [key2]: u } = { a: 88 };
    }
    assertEq(log.join(","), "key2", "binding destructuring ToPropertyKey ran");
    assertEq(u, 88, "binding destructuring deleted with prop before ResolveBinding");
})();

// 4. First-line HTMLCloseComment (`-->`).
(function testFirstLineHtmlCloseComment() {
    assertEq(eval("--> comment\n42;"), 42, "--> on line 1 allowed in script/eval");
    assertEq(eval("   --> comment\n43;"), 43, "whitespace + --> on line 1 allowed");
    assertEq(eval("/* a */ /* b */--> comment\n44;"), 44, "delimited comments + --> on line 1 allowed");
    assertThrows(function () { eval("var z = 0; /* a */ --> comment"); }, SyntaxError, "delimited comment + --> after token is SyntaxError");
})();

// 5. `let\nawait` in async functions & `let\nyield` in generators.
(function testLetNewlineAwaitYield() {
    assertThrows(function () { new Function("async function f() { let\nawait 0; }"); }, SyntaxError, "let\\nawait 0 inside async function");
    assertThrows(function () { new Function("function* g() { let\nyield 0; }"); }, SyntaxError, "let\\nyield 0 inside generator");
    new Function("let\nyield = 1;");
    new Function("let\nawait = 1;");
})();

// 6. Tagged-template callsite caching across distinct `eval` calls vs inside same parse.
(function testTaggedTemplateEvalCallsite() {
    function tag(cs) {
        return cs;
    }
    var a = eval("tag`hello`");
    var b = eval("tag`hello`");
    if (a === b) {
        throw new Error("Distinct eval calls must produce distinct template callsite objects");
    }
    var pair = eval("function f() { return tag`same`; } [f(), f()]");
    assertEq(pair[0], pair[1], "Repeated calls to same ParseNode in one eval reuse cached callsite object");
})();

// 7. Singletons: strict global unresolvable assignment & `with` var init order & module export default ASI.
(function testSingletons() {
    assertThrows(function () {
        (function () {
            "use strict";
            _es2025_undecl_fn_123 = (globalThis._es2025_undecl_fn_123 = 5);
        })();
    }, ReferenceError, "strict function unresolvable global LHS throws ReferenceError even when RHS defines property");
    assertEq(globalThis._es2025_undecl_fn_123, 5, "RHS still executed after resolving unresolvable LHS reference in function");
    delete globalThis._es2025_undecl_fn_123;

    var wobj = { wtarget: 1 };
    with (wobj) {
        var wtarget = delete wobj.wtarget;
    }
    assertEq(wobj.wtarget, true, "PutValue used pre-initializer resolved wobj Reference and recreated property");
    assertEq(wtarget, undefined, "outer var binding untouched");

    if (typeof WScript !== "undefined" && WScript.LoadScript) {
        WScript.LoadScript(
            "'use strict'; var ok = false; try { _es2025_undecl_script_123 = (this._es2025_undecl_script_123 = 5); } catch (e) { ok = (e.name === 'ReferenceError' && this._es2025_undecl_script_123 === 5); } if (!ok) throw new Error('strict script global LHS check failed');",
            "samethread");
        // Global lexical (let) declared in parent script must stay resolvable in deferred strict functions.
        WScript.LoadScript(
            "'use strict'; let gCount = 0; let f = function NamedFn() { gCount++; NamedFn = 1; }; var err; try { f(); } catch (e) { err = e; } if (!err || err.name !== 'TypeError' || gCount !== 1) throw new Error('strict deferred global let write failed');",
            "samethread");
        assertThrows(function () {
            WScript.LoadScript("export default 1 let x = 2;", "samethread", "module");
        }, SyntaxError, "export default AssignmentExpression requires semicolon or ASI before `let`");
    }
})();

print("PASS");
