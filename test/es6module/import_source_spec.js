//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

function assertEq(actual, expected, msg) {
    if (!Object.is(actual, expected)) {
        throw new Error(msg + ": expected " + String(expected) + ", got " + String(actual));
    }
}

function assertThrows(ErrCtor, fn, msg) {
    let threw = false;
    try {
        fn();
    } catch (e) {
        threw = true;
        if (!(e instanceof ErrCtor)) {
            throw new Error(msg + ": expected " + ErrCtor.name + ", got " + e);
        }
    }
    if (!threw) {
        throw new Error(msg + ": expected " + ErrCtor.name + ", did not throw");
    }
}

let badModIdx = 0;
async function assertModuleRejects(ErrCtor, code, msg) {
    const name = "source_bad_mod_" + (++badModIdx);
    WScript.RegisterModuleSource(name, code);
    let err;
    await import(name).catch(e => { err = e; });
    if (!(err instanceof ErrCtor)) {
        throw new Error(msg + ": expected " + ErrCtor.name + ", got " + err);
    }
}

function assertScriptSyntaxError(code, msg) {
    let threw = false;
    try {
        WScript.LoadScript(code, "samethread");
    } catch (e) {
        threw = (e && e.constructor && e.constructor.name === "SyntaxError");
        if (!threw) {
            throw new Error(msg + ": expected SyntaxError, got " + e);
        }
    }
    if (!threw) {
        throw new Error(msg + ": expected SyntaxError, did not throw");
    }
}

const AbstractModuleSource = WScript.GetModuleNamespace("<AbstractModuleSource>");

// 1. %AbstractModuleSource% intrinsic descriptors & WebAssembly.Module wiring.
{
    assertEq(typeof AbstractModuleSource, "function", "AbstractModuleSource is a function");
    assertEq(Object.getPrototypeOf(AbstractModuleSource), Function.prototype, "[[Prototype]] == Function.prototype");

    const lenDesc = Object.getOwnPropertyDescriptor(AbstractModuleSource, "length");
    assertEq(lenDesc.value, 0, "length value");
    assertEq(lenDesc.writable, false, "length writable");
    assertEq(lenDesc.enumerable, false, "length enumerable");
    assertEq(lenDesc.configurable, true, "length configurable");

    const nameDesc = Object.getOwnPropertyDescriptor(AbstractModuleSource, "name");
    assertEq(nameDesc.value, "AbstractModuleSource", "name value");
    assertEq(nameDesc.writable, false, "name writable");
    assertEq(nameDesc.enumerable, false, "name enumerable");
    assertEq(nameDesc.configurable, true, "name configurable");

    const protoDesc = Object.getOwnPropertyDescriptor(AbstractModuleSource, "prototype");
    assertEq(protoDesc.writable, false, "prototype writable");
    assertEq(protoDesc.enumerable, false, "prototype enumerable");
    assertEq(protoDesc.configurable, false, "prototype configurable");

    const proto = AbstractModuleSource.prototype;
    assertEq(Object.getPrototypeOf(proto), Object.prototype, "proto [[Prototype]] == Object.prototype");

    const ctorDesc = Object.getOwnPropertyDescriptor(proto, "constructor");
    assertEq(ctorDesc.value, AbstractModuleSource, "proto.constructor");
    assertEq(ctorDesc.writable, true, "proto.constructor writable");
    assertEq(ctorDesc.enumerable, false, "proto.constructor enumerable");
    assertEq(ctorDesc.configurable, true, "proto.constructor configurable");

    const tagDesc = Object.getOwnPropertyDescriptor(proto, Symbol.toStringTag);
    assertEq(tagDesc.enumerable, false, "toStringTag enumerable");
    assertEq(tagDesc.configurable, true, "toStringTag configurable");
    assertEq(tagDesc.set, undefined, "toStringTag setter");
    assertEq(typeof tagDesc.get, "function", "toStringTag getter");
    assertEq(tagDesc.get.call(undefined), undefined, "toStringTag on undefined");
    assertEq(tagDesc.get.call(42), undefined, "toStringTag on number");
    assertEq(tagDesc.get.call({}), undefined, "toStringTag on plain object");
    assertEq(tagDesc.get.call(proto), undefined, "toStringTag on prototype");

    assertThrows(TypeError, () => AbstractModuleSource(), "call AbstractModuleSource");
    assertThrows(TypeError, () => new AbstractModuleSource(), "new AbstractModuleSource");
    class SubAMS extends AbstractModuleSource {}
    assertThrows(TypeError, () => new SubAMS(), "subclass new AbstractModuleSource");

    if (typeof WebAssembly === "object" && typeof WebAssembly.Module === "function") {
        assertEq(Object.getPrototypeOf(WebAssembly.Module), AbstractModuleSource, "Wasm.Module [[Prototype]]");
        assertEq(Object.getPrototypeOf(WebAssembly.Module.prototype), proto, "Wasm.Module.prototype [[Prototype]]");
        const emptyWasm = new Uint8Array([0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00]);
        const wasmMod = new WebAssembly.Module(emptyWasm);
        assertEq(wasmMod instanceof AbstractModuleSource, true, "wasmMod instanceof AbstractModuleSource");
        assertEq(tagDesc.get.call(wasmMod), "WebAssembly.Module", "wasmMod [[ModuleSourceClassName]]");
        assertEq(tagDesc.get.call(WebAssembly.Module.prototype), undefined, "Wasm.Module.prototype has no slot");
        assertEq(Object.prototype.toString.call(wasmMod), "[object WebAssembly.Module]", "wasmMod toString");
    }
}

// 2. Contextual `source` identifier & dynamic import.source syntax checks.
{
    let source = 77;
    assertEq(source, 77, "contextual source variable");
    function f(source) { return source + 3; }
    assertEq(f(10), 13, "contextual source param");

    WScript.LoadScript("import.source('<module source>');", "samethread");
    assertScriptSyntaxError("import.source;", "bare import.source");
    assertScriptSyntaxError("const x = import.source;", "import.source value");
    assertScriptSyntaxError("typeof import.source;", "typeof import.source");
    assertScriptSyntaxError("typeof import.source.UNKNOWN;", "typeof import.source.UNKNOWN");
    assertScriptSyntaxError("import.UNKNOWN('<module source>');", "import.UNKNOWN()");
    assertScriptSyntaxError("import.source`x`;", "tagged template import.source");
    assertScriptSyntaxError("new import.source('<module source>');", "new import.source");
    assertScriptSyntaxError("new import.source('<module source>').p;", "new import.source prop");
    assertScriptSyntaxError("import.source();", "empty import.source()");
    assertScriptSyntaxError("import.source(...['<module source>']);", "rest arg import.source()");
    assertScriptSyntaxError("import.source('<module source>') = 1;", "assign import.source()");
    assertScriptSyntaxError("(import.source('<module source>')) = 1;", "assign paren import.source()");
}

// 3. Static `import source`, contextual default/binding names, re-exports, and namespaces.
globalThis.__sourceSideEffectCount = 0;
WScript.RegisterModuleSource("src_js_target", `
    globalThis.__sourceSideEffectCount++;
    export default "defaultVal";
    export const source = "namedSource";
`);

WScript.RegisterModuleSource("src_ctx_consumer", `
    import source from "src_js_target";
    import { source as namedSource } from "src_js_target";
    import source mod from "<module source>";
    import source source2 from "<module source>";
    import
    \u2028\u2029source
    \u2028\u2029from
    from "<module source>";
    import source sNested from "<module source>" with { type: "ignored" };

    if (source !== "defaultVal" || namedSource !== "namedSource") {
        throw new Error("contextual default/named import source failed");
    }
    if (typeof mod !== "object" || mod !== source2 || mod !== from) {
        throw new Error("module source identity mismatch");
    }
    if (typeof sNested !== "object") {
        throw new Error("module source with attributes failed");
    }
    globalThis.__staticModuleSource = mod;
`);

WScript.RegisterModuleSource("src_reexport_1", `
    import source mod from "<module source>";
    export { mod };
`);
WScript.RegisterModuleSource("src_reexport_2", `
    import source mod from "<module source>";
    export { mod };
`);
WScript.RegisterModuleSource("src_reexport_star", `
    export * from "src_reexport_1";
    export * from "src_reexport_2";
`);
WScript.RegisterModuleSource("src_reexport_consumer", `
    import { mod } from "src_reexport_star";
    import * as ns from "src_reexport_1";
    if (mod !== ns.mod || mod !== globalThis.__staticModuleSource) {
        throw new Error("re-exported module source mismatch");
    }
`);

WScript.RegisterModuleSource("src_js_source_import_fail", `
    import source bad from "src_js_target";
`);

async function runAsyncTests() {
    await import("src_ctx_consumer");
    assertEq(globalThis.__sourceSideEffectCount, 1, "src_js_target evaluated once");

    const ms = globalThis.__staticModuleSource;
    assertEq(ms instanceof AbstractModuleSource, true, "ms instanceof AbstractModuleSource");
    const proto = Object.getPrototypeOf(ms);
    if (proto === null) {
        throw new Error("ms prototype must not be null");
    }
    assertEq(Object.getPrototypeOf(proto), AbstractModuleSource.prototype, "ms proto chain");
    assertEq(ms[Symbol.toStringTag], "ModuleSource", "ms Symbol.toStringTag");
    assertEq(Object.getOwnPropertyDescriptor(AbstractModuleSource.prototype, Symbol.toStringTag).get.call(proto), undefined, "proto has no slot");

    await import("src_reexport_consumer");

    // Static syntax error checks.
    await assertModuleRejects(SyntaxError, 'import source * as ns from "<module source>";', "import source * as ns");
    await assertModuleRejects(SyntaxError, 'import source { a } from "<module source>";', "import source { a }");
    await assertModuleRejects(SyntaxError, 'import source a, { b } from "<module source>";', "import source a, { b }");
    await assertModuleRejects(SyntaxError, 'import a, source b from "<module source>";', "import a, source b");
    await assertModuleRejects(SyntaxError, 'export source x from "<module source>";', "export source");
    await assertModuleRejects(SyntaxError, 'import s\\u006furce x from "<module source>";', "escaped source keyword");

    // Source-phase import of JS source-text module must fail linking with SyntaxError
    // without re-evaluating src_js_target.
    WScript.RegisterModuleSource("src_js_no_eval", `
        globalThis.__noEvalCount = (globalThis.__noEvalCount || 0) + 1;
        export const v = 1;
    `);
    WScript.RegisterModuleSource("src_js_no_eval_consumer", `
        import source x from "src_js_no_eval";
    `);
    await assertModuleRejects(SyntaxError, 'import source x from "src_js_no_eval";', "static import source JS module");
    assertEq(globalThis.__noEvalCount || 0, 0, "static import source JS module must not evaluate target");

    // Dynamic import.source() on JS source-text module rejects with SyntaxError without evaluating it.
    let jsDynErr;
    await import.source("src_js_no_eval").catch(e => { jsDynErr = e; });
    assertEq(jsDynErr instanceof SyntaxError, true, "dynamic import.source JS module throws SyntaxError");
    assertEq(globalThis.__noEvalCount || 0, 0, "dynamic import.source JS module must not evaluate target");

    // Dynamic import.source() with ToString specifier and abrupt ToString.
    let toStringErr;
    await import.source({ toString() { return "src_js_no_eval"; } }).catch(e => { toStringErr = e; });
    assertEq(toStringErr instanceof SyntaxError, true, "ToString specifier -> SyntaxError");

    let abruptErr;
    await import.source({ toString() { throw new RangeError("bad spec"); } }).catch(e => { abruptErr = e; });
    assertEq(abruptErr instanceof RangeError, true, "abrupt ToString rejects promise");

    let optErr;
    await import.source("<module source>", 123).catch(e => { optErr = e; });
    assertEq(optErr instanceof TypeError, true, "non-object options rejects TypeError");

    // Dynamic import.source("<module source>") + GC + JIT hot loop.
    if (typeof CollectGarbage === "function") {
        CollectGarbage();
    }
    for (let i = 0; i < 50; ++i) {
        const dynMs = await import.source("<module source>");
        assertEq(dynMs, ms, "dynamic import.source identity in loop " + i);
    }
    if (typeof CollectGarbage === "function") {
        CollectGarbage();
    }
    assertEq(globalThis.__staticModuleSource instanceof AbstractModuleSource, true, "survives GC");

    print("PASS");
}

runAsyncTests().catch(e => {
    print("FAIL: " + (e && e.stack ? e.stack : e));
    throw e;
});
