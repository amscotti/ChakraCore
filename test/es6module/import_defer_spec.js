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

function assertArrayEq(actual, expected, msg) {
    assertEq(actual.length, expected.length, msg + " (length)");
    for (let i = 0; i < expected.length; i++) {
        assertEq(actual[i], expected[i], msg + " (index " + i + ")");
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

let badModuleIdx = 0;
async function assertModuleSyntaxError(code, msg) {
    const name = "defer_bad_mod_" + (++badModuleIdx);
    WScript.RegisterModuleSource(name, code);
    let err;
    await import(name).catch(e => { err = e; });
    if (!(err instanceof SyntaxError)) {
        throw new Error(msg + ": expected SyntaxError, got " + err);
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

// 1. Contextual `defer` identifier and static/dynamic syntax rules.
{
    let defer = 42;
    assertEq(defer, 42, "contextual defer variable");
    function deferFn(defer) { return defer + 1; }
    assertEq(deferFn(9), 10, "contextual defer parameter");

    WScript.RegisterModuleSource("defer_ctx_target", "export default 'defVal'; export const defer = 'namedDefer';");
    WScript.RegisterModuleSource("defer_ctx_consumer", `
        import defer from "defer_ctx_target";
        import { defer as namedDefer } from "defer_ctx_target";
        if (defer !== "defVal") throw new Error("import defer default failed");
        if (namedDefer !== "namedDefer") throw new Error("import { defer } failed");
    `);
    assertScriptSyntaxError('import.defer;', "bare import.defer");
    assertScriptSyntaxError('const x = import.defer;', "import.defer property value");
    assertScriptSyntaxError('import.defer`defer_ctx_target`;', "tagged template import.defer");
    assertScriptSyntaxError('new import.defer("defer_ctx_target");', "new import.defer");
    assertScriptSyntaxError('import.defer("defer_ctx_target") = 1;', "import.defer assignment target");
}

// 2. Sync deferral, dependency ordering, and ModuleNamespace exotic behavior.
globalThis.__deferLog = [];
WScript.RegisterModuleSource("defer_dep", `
    globalThis.__deferLog.push("dep");
    export const depVal = 10;
`);
WScript.RegisterModuleSource("defer_mod", `
    import { depVal } from "defer_dep";
    globalThis.__deferLog.push("mod");
    export const x = depVal + 5;
    export const then = "exportedThen";
    export default 99;
`);
    WScript.RegisterModuleSource("defer_user_only", `
    import defer * as ns from "defer_mod";
    import defer * as ns2 from "defer_mod";

    if (ns !== ns2) throw new Error("deferred namespace identity mismatch");
    if (ns[Symbol.toStringTag] !== "Deferred Module") throw new Error("wrong toStringTag");
    const tagDesc = Object.getOwnPropertyDescriptor(ns, Symbol.toStringTag);
    if (!tagDesc || tagDesc.value !== "Deferred Module" || tagDesc.writable || tagDesc.enumerable || tagDesc.configurable) {
        throw new Error("wrong Symbol.toStringTag descriptor");
    }

    // Non-triggering operations:
    const sym = Symbol("k");
    if (ns[sym] !== undefined || (sym in ns) || !(delete ns[sym])) throw new Error("symbol ops failed");
    if (Object.getOwnPropertyDescriptor(ns, sym) !== undefined) throw new Error("symbol getOwnPropertyDescriptor");
    if (Reflect.defineProperty(ns, sym, { value: 1 }) !== false) throw new Error("symbol defineProperty");
    if (Reflect.defineProperty(ns, "then", { value: 1 }) !== false) throw new Error("then defineProperty");
    if (ns.then !== undefined || ("then" in ns) || !(delete ns.then)) throw new Error("then ops failed");
    if (Object.getOwnPropertyDescriptor(ns, "then") !== undefined) throw new Error("then getOwnPropertyDescriptor");
    if (Object.getPrototypeOf(ns) !== null || Object.isExtensible(ns)) throw new Error("proto/extensibility");
    if (Object.preventExtensions(ns) !== ns) throw new Error("preventExtensions");
    if (Reflect.set(ns, "x", 1) !== false) throw new Error("Reflect.set on ns");
    const child = Object.create(ns);
    if (Reflect.set(child, "x", 1) !== false || Object.prototype.hasOwnProperty.call(child, "x")) throw new Error("child set on ns proto");

    // GC must preserve un-triggered deferred namespace and module slots.
    if (typeof CollectGarbage === "function") {
        CollectGarbage();
    }

    if (globalThis.__deferLog.length !== 0) {
        throw new Error("non-triggering ops evaluated module: " + globalThis.__deferLog.join(","));
    }

    // Trigger evaluation via super[key] = val and property read.
    let superTriggered = false;
    class A { constructor() { return ns; } }
    class B extends A {
        constructor() {
            super();
            const k = "x";
            super[k] = 123;
        }
    }
    try { new B(); } catch (e) { superTriggered = (e instanceof TypeError); }
    if (!superTriggered) throw new Error("super[k] = 123 should throw TypeError");
    if (globalThis.__deferLog.join(",") !== "dep,mod") {
        throw new Error("expected dep,mod evaluation order, got " + globalThis.__deferLog.join(","));
    }
    if (ns.x !== 15 || ns.default !== 99 || ns.then !== undefined) {
        throw new Error("unexpected triggered property values");
    }
    globalThis.__deferUserNs = ns;
`);

// 3. OwnPropertyKeys, seal, freeze, numeric index triggers, and separate eager ns identity.
WScript.RegisterModuleSource("defer_keys_target", `
    globalThis.__deferKeysCount = (globalThis.__deferKeysCount || 0) + 1;
    export const b = 2;
    export const a = 1;
`);
WScript.RegisterModuleSource("defer_keys_user", `
    import defer * as ns from "defer_keys_target";
    if (globalThis.__deferKeysCount) throw new Error("evaluated too early");
    const keys = Reflect.ownKeys(ns);
    if (globalThis.__deferKeysCount !== 1) throw new Error("Reflect.ownKeys did not trigger");
    if (keys.length !== 3 || keys[0] !== "a" || keys[1] !== "b" || keys[2] !== Symbol.toStringTag) {
        throw new Error("unexpected ownKeys: " + String(keys));
    }
    if (Object.isFrozen(ns) || !Object.isSealed(ns)) throw new Error("frozen/sealed mismatch");
`);

WScript.RegisterModuleSource("defer_num_target", `
    globalThis.__deferNumTriggered = true;
    export const z = 1;
`);
WScript.RegisterModuleSource("defer_num_user", `
    import defer * as ns from "defer_num_target";
    if (ns[424242] !== undefined || !globalThis.__deferNumTriggered) {
        throw new Error("numeric property access did not trigger evaluation");
    }
`);

// 4. Error propagation, reentrancy, TDZ, TLA transitive deps, and dynamic import.defer().
WScript.RegisterModuleSource("defer_tla_leaf", `
    globalThis.__tlaLog.push("tla-start");
    await 0;
    globalThis.__tlaLog.push("tla-end");
    export const leaf = "leafVal";
`);
WScript.RegisterModuleSource("defer_tla_mid", `
    import { leaf } from "defer_tla_leaf";
    globalThis.__tlaLog.push("mid");
    export const mid = leaf + "+mid";
`);
WScript.RegisterModuleSource("defer_tla_self_cycle", `
    import defer * as selfNs from "defer_tla_self_cycle";
    await 0;
    let err;
    try { selfNs.v; } catch (e) { err = e; }
    if (!(err instanceof TypeError)) {
        throw new Error("expected TypeError reading own deferred ns during async eval, got " + err);
    }
    export const v = 7;
`);
WScript.RegisterModuleSource("defer_throws", `
    const sentinel = { code: "DEFER_ERR" };
    throw sentinel;
`);
WScript.RegisterModuleSource("defer_tdz", `
    import * as ns from "defer_tdz";
    class A { constructor() { return ns; } }
    class B extends A { constructor() { super(); super.tdzVar = 1; } }
    let err;
    try { new B(); } catch (e) { err = e; }
    if (!(err instanceof ReferenceError)) {
        throw new Error("expected ReferenceError for super.tdzVar, got " + err);
    }
    export let tdzVar = 10;
`);

WScript.RegisterModuleSource("defer_jit_target", `
    globalThis.__jitTargetEvaluations = (globalThis.__jitTargetEvaluations || 0) + 1;
    export const val = 55;
`);

async function runAsyncTests() {
    await import("defer_ctx_consumer");
    await import("defer_user_only");
    assertArrayEq(globalThis.__deferLog, ["dep", "mod"], "deferred sync module evaluated once on trigger");
    await import("defer_keys_user");
    await import("defer_num_user");
    await import("defer_tdz");
    await assertModuleSyntaxError('import defer x from "defer_ctx_target";', "import defer default");
    await assertModuleSyntaxError('import defer { defer } from "defer_ctx_target";', "import defer named");
    await assertModuleSyntaxError('import defer * from "defer_ctx_target";', "import defer * without as");
    await assertModuleSyntaxError('export defer * as ns from "defer_ctx_target";', "export defer");
    await assertModuleSyntaxError('import defer\n* as ns from "defer_ctx_target";', "import defer LineTerminator");

    // Abrupt ToString(specifier) rejects promise cleanly.
    let badSpecErr;
    await import.defer({ toString() { throw new RangeError("bad spec"); } }).catch(e => { badSpecErr = e; });
    assertEq(badSpecErr instanceof RangeError, true, "ToString abrupt rejection");

    // Dynamic import.defer with TLA transitive dependency.
    globalThis.__tlaLog = [];
    const midNs = await import.defer("defer_tla_mid");
    assertEq(midNs[Symbol.toStringTag], "Deferred Module", "dynamic import.defer toStringTag");
    assertArrayEq(globalThis.__tlaLog, ["tla-start", "tla-end"], "TLA dep evaluated, sync mid deferred");
    assertEq(midNs.mid, "leafVal+mid", "triggered mid module");
    assertArrayEq(globalThis.__tlaLog, ["tla-start", "tla-end", "mid"], "mid evaluated on trigger");

    // Self-access during evaluating-async throws TypeError.
    await import("defer_tla_self_cycle");

    // Module throwing during eager import can still be import.defer-ed later and rethrows same error on trigger.
    let err1, err2;
    await import("defer_throws").catch(e => { err1 = e; });
    assertEq(err1.code, "DEFER_ERR", "eager error captured");
    const errNs = await import.defer("defer_throws");
    try { errNs.x; } catch (e) { err2 = e; }
    assertEq(err2, err1, "deferred namespace rethrows exact cached error");

    // Dynamic import.defer with JSON import attributes.
    const jsonNs = await import.defer("./importattrs-fixture.json", { with: { type: "json" } });
    assertEq(jsonNs[Symbol.toStringTag], "Deferred Module", "json deferred namespace toStringTag");
    assertEq(jsonNs.default.answer, 42, "json deferred namespace default export");

    // Static vs dynamic deferred identity vs eager namespace.
    const dynUserModNs = await import.defer("defer_mod");
    assertEq(dynUserModNs, globalThis.__deferUserNs, "static and dynamic deferred ns share identity");
    const eagerModNs = await import("defer_mod");
    assertEq(dynUserModNs !== eagerModNs, true, "deferred and eager ns are distinct");

    // JIT hot loop over import.defer + namespace property reads + GC.
    for (let i = 0; i < 100; i++) {
        const jns = await import.defer("defer_jit_target");
        if (i === 0) {
            assertEq(globalThis.__jitTargetEvaluations, undefined, "not evaluated in loop iter 0 before read");
            if (typeof CollectGarbage === "function") {
                CollectGarbage();
            }
        }
        assertEq(jns.val, 55, "JIT loop deferred read");
    }
    assertEq(globalThis.__jitTargetEvaluations, 1, "JIT loop evaluated target once");

    // Arrow / class / eval expression contexts.
    const arrowDefer = () => import.defer("defer_jit_target");
    assertEq((await arrowDefer()).val, 55, "arrow import.defer");
    assertEq((await eval('import.defer("defer_jit_target")')).val, 55, "eval import.defer");
}

runAsyncTests().then(() => {
    WScript.Echo("PASS");
}, (err) => {
    WScript.Echo("FAIL: " + (err && err.stack ? err.stack : err));
    throw err;
});
