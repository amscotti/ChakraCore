//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

function assertEq(actual, expected, msg) {
    if (!Object.is(actual, expected)) {
        throw new Error(msg + ": expected " + String(expected) + ", got " + String(actual));
    }
}

function assertArrayEq(actual, expected, msg) {
    assertEq(actual.length, expected.length, msg + " (length)");
    for (let i = 0; i < expected.length; i++) {
        assertEq(actual[i], expected[i], msg + " [" + i + "]");
    }
}

let badIdx = 0;
async function assertModuleSyntaxError(code, msg) {
    const name = "p3b_esm_syntax_" + (++badIdx);
    WScript.RegisterModuleSource(name, code);
    let err;
    await import(name).catch(e => { err = e; });
    if (!(err instanceof SyntaxError)) {
        throw new Error(msg + ": expected SyntaxError, got " + err);
    }
}

// 3B-5: Deferred namespace with export const then = 42.
WScript.RegisterModuleSource("p3b_then_only", `
    export const then = 42;
`);
WScript.RegisterModuleSource("p3b_then_and_a", `
    export const then = 42;
    export const a = 1;
`);
WScript.RegisterModuleSource("p3b_then_user", `
    import defer * as nsOnly from "p3b_then_only";
    import defer * as nsBoth from "p3b_then_and_a";

    if (nsOnly.then !== undefined) throw new Error("nsOnly.then should be undefined");
    if ("then" in nsOnly) throw new Error("'then' in nsOnly should be false");
    if (Object.getOwnPropertyDescriptor(nsOnly, "then") !== undefined) throw new Error("nsOnly own desc then");

    if (Object.keys(nsOnly).length !== 0) throw new Error("Object.keys(nsOnly) should be empty");
    if (Object.entries(nsOnly).length !== 0) throw new Error("Object.entries(nsOnly) should be empty");
    if (Object.values(nsOnly).length !== 0) throw new Error("Object.values(nsOnly) should be empty");
    if (Object.keys({ ...nsOnly }).length !== 0) throw new Error("spread nsOnly should be empty");
    for (const k in nsOnly) {
        throw new Error("for..in nsOnly yielded unexpected key: " + k);
    }
    const ownOnly = Reflect.ownKeys(nsOnly);
    if (ownOnly.length !== 1 || ownOnly[0] !== Symbol.toStringTag) {
        throw new Error("Reflect.ownKeys(nsOnly) unexpected: " + String(ownOnly));
    }
    if (!Object.isFrozen(nsOnly)) throw new Error("Object.isFrozen(nsOnly) should be true");
    if (Object.freeze(nsOnly) !== nsOnly) throw new Error("Object.freeze(nsOnly) should return nsOnly");

    if (Object.keys(nsBoth).join(",") !== "a") throw new Error("Object.keys(nsBoth) should be ['a']");
    if (Object.entries(nsBoth).length !== 1 || Object.entries(nsBoth)[0][0] !== "a" || Object.entries(nsBoth)[0][1] !== 1) {
        throw new Error("Object.entries(nsBoth) mismatch");
    }
    const spreadBoth = { ...nsBoth };
    if ("then" in spreadBoth || spreadBoth.a !== 1) throw new Error("spread nsBoth mismatch");
    const ownBoth = Reflect.ownKeys(nsBoth);
    if (ownBoth.length !== 2 || ownBoth[0] !== "a" || ownBoth[1] !== Symbol.toStringTag) {
        throw new Error("Reflect.ownKeys(nsBoth) unexpected: " + String(ownBoth));
    }
    if (Object.isFrozen(nsBoth)) throw new Error("Object.isFrozen(nsBoth) should be false");
    let freezeThrew = false;
    try { Object.freeze(nsBoth); } catch (e) { freezeThrew = (e instanceof TypeError); }
    if (!freezeThrew) throw new Error("Object.freeze(nsBoth) should throw TypeError");
`);

// 3B-6: Valid multi-line `import source\nfrom "..."`, `import source\n, ...`, and `import\nsource\ny from "<module source>"`
WScript.RegisterModuleSource("p3b_src_ident_target", `
    export default "defVal";
    export const named = "namedVal";
`);
WScript.RegisterModuleSource("p3b_src_ident_user", `
    import source
    from "p3b_src_ident_target";
    if (source !== "defVal") throw new Error("import source\\nfrom failed: " + source);
`);
WScript.RegisterModuleSource("p3b_src_comma_user", `
    import source
    , { named } from "p3b_src_ident_target";
    if (source !== "defVal" || named !== "namedVal") throw new Error("import source\\n, failed");
`);
WScript.RegisterModuleSource("p3b_src_multiline_phase_user", `
    import
    source
    y from "<module source>";
    import
    source
    from from "<module source>";
    if (typeof y !== "object" || y !== from) {
        throw new Error("multiline import source phase failed");
    }
`);

// 3B-10: import.source() does not trigger ResolveExternalModuleDependencies for unrequested dependencies.
WScript.RegisterModuleSource("p3b_src_only_target", `
    import { dep } from "p3b_later_dep";
    export const x = dep + 1;
`);
WScript.RegisterModuleSource("p3b_src_then_static_target", `
    import { tdep } from "p3b_static_transitive_dep";
    export const val = tdep * 2;
`);
WScript.RegisterModuleSource("p3b_static_importer", `
    import { val } from "p3b_src_then_static_target";
    globalThis.__p3bStaticVal = val;
`);
WScript.RegisterModuleSource("p3b_m_zero_deps_after_source", `
    export const mx = 10;
`);
WScript.RegisterModuleSource("p3b_n_second_dep", `
    export const ny = 32;
`);
WScript.RegisterModuleSource("p3b_two_import_parent", `
    import { mx } from "p3b_m_zero_deps_after_source";
    import { ny } from "p3b_n_second_dep";
    export const sum = mx + ny;
`);

async function runTests() {
    // 3B-5
    await import("p3b_then_user");

    // 3B-6: multi-line valid cases (ImportDeclaration : import source ImportedBinding FromClause has no [no LineTerminator here])
    await import("p3b_src_ident_user");
    await import("p3b_src_comma_user");
    await import("p3b_src_multiline_phase_user");
    await assertModuleSyntaxError(`import defer\n* as ns from "p3b_then_only";`, "import defer\\n* must still throw SyntaxError");

    // 3B-1: NewAwaitObject prototype null & InitFld for import.source / import.defer / super[expr] = val
    let leakedDone;
    let leakedValue;
    Object.defineProperty(Object.prototype, "done", {
        set(v) { leakedDone = this; },
        configurable: true
    });
    Object.defineProperty(Object.prototype, "value", {
        set(v) { leakedValue = this; },
        configurable: true
    });
    try {
        let srcErr;
        await import.source("p3b_then_only").catch(e => { srcErr = e; });
        if (!(srcErr instanceof SyntaxError)) {
            throw new Error("3B-1 import.source with Object.prototype.done setter expected SyntaxError, got " + srcErr);
        }
        assertEq(leakedDone, undefined, "Object.prototype.done setter must not run for import.source");
        assertEq(leakedValue, undefined, "Object.prototype.value setter must not run for import.source");

        const defNs = await import.defer("p3b_then_only");
        assertEq(defNs[Symbol.toStringTag], "Deferred Module", "import.defer works with Object.prototype.value setter");
        assertEq(leakedValue, undefined, "Object.prototype.value setter must not run for import.defer");

        class Base {}
        class Sub extends Base {
            setProp(k, v) {
                super[k] = v;
            }
        }
        const sub = new Sub();
        sub.setProp("foo", 777);
        assertEq(sub.foo, 777, "super[expr] = val sets property on receiver");
        assertEq(leakedDone, undefined, "Object.prototype.done setter must not run for super[expr] = val");
        assertEq(leakedValue, undefined, "Object.prototype.value setter must not run for super[expr] = val");

        // Also verify non-writable Object.prototype.done does not synchronously throw in import.source().
        Object.defineProperty(Object.prototype, "done", {
            value: 0,
            writable: false,
            configurable: true
        });
        let strictSrcErr;
        await (async () => {
            "use strict";
            await import.source("p3b_then_only").catch(e => { strictSrcErr = e; });
        })();
        if (!(strictSrcErr instanceof SyntaxError)) {
            throw new Error("3B-1 strict non-writable Object.prototype.done expected async SyntaxError rejection");
        }
    } finally {
        delete Object.prototype.done;
        delete Object.prototype.value;
    }

    // 3B-7: WebAssembly.Module.prototype inherits %AbstractModuleSource%.prototype[Symbol.toStringTag]
    if (typeof WebAssembly === "object" && typeof WebAssembly.Module === "function") {
        assertEq(
            Object.prototype.hasOwnProperty.call(WebAssembly.Module.prototype, Symbol.toStringTag),
            false,
            "WebAssembly.Module.prototype must not own Symbol.toStringTag"
        );
        assertEq(
            Object.prototype.toString.call(WebAssembly.Module.prototype),
            "[object Object]",
            "Object.prototype.toString.call(WebAssembly.Module.prototype)"
        );
        assertEq(
            Object.prototype.toString.call(Object.create(WebAssembly.Module.prototype)),
            "[object Object]",
            "Object.prototype.toString.call(Object.create(WebAssembly.Module.prototype))"
        );
        // Minimal valid WASM module: magic + version 1
        const wasmBytes = new Uint8Array([0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00]);
        const wasmMod = new WebAssembly.Module(wasmBytes);
        assertEq(
            Object.prototype.toString.call(wasmMod),
            "[object WebAssembly.Module]",
            "WebAssembly.Module instance inherits [Symbol.toStringTag]"
        );
    }

    // 3B-10: import.source() rejects without resolving transitive deps, leaving module clean for later import() AND static import
    let sourcePhaseErr;
    await import.source("p3b_src_only_target").catch(e => { sourcePhaseErr = e; });
    if (!(sourcePhaseErr instanceof SyntaxError)) {
        throw new Error("3B-10 expected SyntaxError from import.source on JS module, got " + sourcePhaseErr);
    }
    WScript.RegisterModuleSource("p3b_later_dep", `
        export const dep = 99;
    `);
    const laterNs = await import("p3b_src_only_target");
    assertEq(laterNs.x, 100, "3B-10 subsequent import() succeeds after import.source() skipped eager dep fetch");

    let staticSourceErr;
    await import.source("p3b_src_then_static_target").catch(e => { staticSourceErr = e; });
    if (!(staticSourceErr instanceof SyntaxError)) {
        throw new Error("3B-10 expected SyntaxError from import.source on static-target module");
    }
    assertEq(globalThis.__p3bTransitiveEvaluated, undefined, "3B-10 transitive dep must not be fetched/evaluated on import.source()");
    WScript.RegisterModuleSource("p3b_static_transitive_dep", `
        globalThis.__p3bTransitiveEvaluated = true;
        export const tdep = 21;
    `);
    await import("p3b_static_importer");
    assertEq(globalThis.__p3bTransitiveEvaluated, true, "3B-10 static import after import.source() fetches and evaluates transitive dep");
    assertEq(globalThis.__p3bStaticVal, 42, "3B-10 static import after import.source() resolves exported value");

    let mZeroErr;
    await import.source("p3b_m_zero_deps_after_source").catch(e => { mZeroErr = e; });
    if (!(mZeroErr instanceof SyntaxError)) {
        throw new Error("3B-10 expected SyntaxError from import.source on zero-dep module");
    }
    const twoNs = await import("p3b_two_import_parent");
    assertEq(twoNs.sum, 42, "3B-10 2-import parent (M_zero_deps_after_source + N) resolves both siblings");
}

runTests().then(() => {
    print("PASS");
}, (err) => {
    print("FAIL: " + (err && err.stack ? err.stack : err));
    throw err;
});
