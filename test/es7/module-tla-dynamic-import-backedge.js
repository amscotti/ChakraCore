//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// Verify e2 TLA dynamic-import back-edge cycle settlement:
// - Module A awaits and triggers dynamic import('./B') while evaluating-async,
//   where B statically imports A (and optionally awaits its own TLA).
// - Static TLA cycle (A <-> C) plus dynamic import('./B') where B imports C.
// - ModuleNamespace unambiguous re-export combining `export * as` and `import * as; export { foo }`.

var failures = [];

function check(cond, msg) {
    if (!cond) {
        failures.push(msg);
        print("module-tla-dynamic-import-backedge FAIL: " + msg);
    }
}

var tasks = [];

function addCase(name, fn) {
    tasks.push(fn().catch(function (err) {
        check(false, name + " rejected unexpectedly: " + (err && err.stack ? err.stack : err));
    }));
}

addCase("non-awaited dynamic import back-edge during TLA", async function () {
    globalThis.__tlaBackEdge1 = [];
    WScript.RegisterModuleSource("tla_be1_a.js",
        'await 0;\n' +
        'globalThis.__tlaBackEdge1.push("a1");\n' +
        'globalThis.__tlaBackEdge1_p = import("tla_be1_b.js").then(m => {\n' +
        '    globalThis.__tlaBackEdge1.push("a_got_b:" + m.x);\n' +
        '});\n' +
        'globalThis.__tlaBackEdge1.push("a2");\n'
    );
    WScript.RegisterModuleSource("tla_be1_b.js",
        'import "tla_be1_a.js";\n' +
        'globalThis.__tlaBackEdge1.push("b");\n' +
        'export const x = 42;\n'
    );

    await import("tla_be1_a.js");
    await globalThis.__tlaBackEdge1_p;
    check(
        globalThis.__tlaBackEdge1.join(",") === "a1,a2,b,a_got_b:42",
        "unexpected log1: " + globalThis.__tlaBackEdge1.join(",")
    );
});

addCase("dynamic import launched before TLA await with static back-edge", async function () {
    globalThis.__tlaBackEdge2 = [];
    WScript.RegisterModuleSource("tla_be2_a.js",
        'globalThis.__tlaBackEdge2_p = import("tla_be2_b.js").then(m => {\n' +
        '    globalThis.__tlaBackEdge2.push("a_got_b:" + m.val);\n' +
        '});\n' +
        'await 0;\n' +
        'globalThis.__tlaBackEdge2.push("a_after_await");\n'
    );
    WScript.RegisterModuleSource("tla_be2_b.js",
        'import "tla_be2_a.js";\n' +
        'await 0;\n' +
        'globalThis.__tlaBackEdge2.push("b_after_await");\n' +
        'export const val = 77;\n'
    );

    await import("tla_be2_a.js");
    await globalThis.__tlaBackEdge2_p;
    check(
        globalThis.__tlaBackEdge2.join(",") === "a_after_await,b_after_await,a_got_b:77",
        "unexpected log2: " + globalThis.__tlaBackEdge2.join(",")
    );
});

addCase("static TLA cycle plus dynamic import back-edge into cycle", async function () {
    globalThis.__tlaBackEdge3 = [];
    WScript.RegisterModuleSource("tla_be3_c.js",
        'import "tla_be3_a.js";\n' +
        'await 0;\n' +
        'globalThis.__tlaBackEdge3.push("c");\n'
    );
    WScript.RegisterModuleSource("tla_be3_a.js",
        'import "tla_be3_c.js";\n' +
        'await 0;\n' +
        'globalThis.__tlaBackEdge3.push("a1");\n' +
        'globalThis.__tlaBackEdge3_p = import("tla_be3_b.js").then(m => {\n' +
        '    globalThis.__tlaBackEdge3.push("got_b:" + m.x);\n' +
        '});\n' +
        'await 0;\n' +
        'globalThis.__tlaBackEdge3.push("a2");\n'
    );
    WScript.RegisterModuleSource("tla_be3_b.js",
        'import "tla_be3_c.js";\n' +
        'await 0;\n' +
        'globalThis.__tlaBackEdge3.push("b");\n' +
        'export const x = 99;\n'
    );

    await import("tla_be3_a.js");
    await globalThis.__tlaBackEdge3_p;
    check(
        globalThis.__tlaBackEdge3.join(",") === "c,a1,a2,b,got_b:99",
        "unexpected log3: " + globalThis.__tlaBackEdge3.join(",")
    );
});

addCase("unambiguous export * as + import * as re-export", async function () {
    WScript.RegisterModuleSource("ns_unambig_leaf.js", "export const v = 123;\n");
    WScript.RegisterModuleSource("ns_unambig_star.js", 'export * as foo from "ns_unambig_leaf.js";\n');
    WScript.RegisterModuleSource("ns_unambig_imp.js", 'import * as foo from "ns_unambig_leaf.js"; export { foo };\n');
    WScript.RegisterModuleSource("ns_unambig_top.js",
        'export * from "ns_unambig_star.js";\n' +
        'export * from "ns_unambig_imp.js";\n'
    );
    WScript.RegisterModuleSource("ns_unambig_entry.js",
        'import { foo } from "ns_unambig_top.js";\n' +
        'export const ok = (typeof foo === "object" && foo.v === 123);\n' +
        'export const nsRef = foo;\n'
    );

    var leaf = await import("ns_unambig_leaf.js");
    var entry = await import("ns_unambig_entry.js");
    check(entry.ok === true, "foo must resolve unambiguously");
    check(entry.nsRef === leaf, "foo must be identical to leaf namespace object");
});

Promise.all(tasks).then(function () {
    if (failures.length > 0) {
        WScript.Quit(1);
    }
    print("pass");
}, function (err) {
    print("module-tla-dynamic-import-backedge UNHANDLED: " + err);
    WScript.Quit(1);
});
