//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// Focused regression tests for Pass 1 JIT backend fixes:
// - P0-1: ImportCall / ImportCallWithOptions in JITted async & generator functions (top-level & loop body)
// - P0-2: LdFuncExpr inside JITted generator/async loop bodies (must unwrap GeneratorVirtualScriptFunction)
// - P0-3: Unsigned branch lowering in GenerateFastArrayIsIn & TryGenerateFastArrayPushPop
// - P1-4: TypeofElem with pre-op implicit-call bailout when dst aliases base or index
// - P1-5 & P2-1: TryGenerateFastArrayPushPop SimpleJit profiling skip + CallIFixed callee identity check
// - P2-2: 64-bit MOV_TRUNC zero-extension in GenerateFastCharAt (Math.floor/ceil/round(-1.0))

function assertSame(actual, expected, msg) {
    if (!Object.is(actual, expected)) {
        throw new Error(msg + ": expected " + String(expected) + ", got " + String(actual));
    }
}

const pending = [];

// ============================================================================
// 1. P0-1: import() / import(spec, opts) in JITted async and generator funcs
// ============================================================================

async function asyncImportCall(spec, withOpts) {
    if (withOpts) {
        return await import(spec, { with: {} });
    }
    return await import(spec);
}

async function asyncLoopImportCall(n, spec) {
    let last = null;
    for (let i = 0; i < n; i++) {
        // Keep loop free of await so loop body itself can be JIT-compiled.
        last = (i & 1) ? import(spec, { with: {} }) : import(spec);
    }
    return await last;
}

function* genImportCall(spec, withOpts) {
    const p = withOpts ? import(spec, { with: {} }) : import(spec);
    yield p;
}

function* genLoopImportCall(n, spec) {
    let last = null;
    for (let i = 0; i < n; i++) {
        last = (i & 1) ? import(spec, { with: {} }) : import(spec);
    }
    yield last;
}

for (let i = 0; i < 600; i++) {
    const p1 = asyncImportCall("./opus_pass1_missing_" + (i & 3) + ".mjs", (i & 1) === 1);
    const g1 = genImportCall("./opus_pass1_missing_g_" + (i & 3) + ".mjs", (i & 1) === 1).next().value;
    if (i === 599) {
        pending.push(p1.then(
            () => { throw new Error("asyncImportCall unexpectedly resolved"); },
            (e) => { if (!(e instanceof Error)) throw new Error("Expected Error from asyncImportCall"); }
        ));
        pending.push(g1.then(
            () => { throw new Error("genImportCall unexpectedly resolved"); },
            (e) => { if (!(e instanceof Error)) throw new Error("Expected Error from genImportCall"); }
        ));
    } else {
        p1.catch(() => {});
        g1.catch(() => {});
    }
}

for (let i = 0; i < 50; i++) {
    const pLoopAsync = asyncLoopImportCall(300, "./opus_pass1_loop_a_" + (i & 1) + ".mjs");
    const pLoopGen = genLoopImportCall(300, "./opus_pass1_loop_g_" + (i & 1) + ".mjs").next().value;
    if (i === 49) {
        pending.push(pLoopAsync.then(
            () => { throw new Error("asyncLoopImportCall unexpectedly resolved"); },
            (e) => { if (!(e instanceof Error)) throw new Error("Expected Error from asyncLoopImportCall"); }
        ));
        pending.push(pLoopGen.then(
            () => { throw new Error("genLoopImportCall unexpectedly resolved"); },
            (e) => { if (!(e instanceof Error)) throw new Error("Expected Error from genLoopImportCall"); }
        ));
    } else {
        pLoopAsync.catch(() => {});
        pLoopGen.catch(() => {});
    }
}

// ============================================================================
// 2. P0-2: LdFuncExpr inside JITted generator / async loop bodies
// ============================================================================

let leakedAsync = null;
const namedAsyncFn = async function namedAsyncTarget(val) {
    for (let i = 0; i < 2000; i++) {
        leakedAsync = namedAsyncTarget;
    }
    await 0;
    return val + 1;
};

let leakedGen = null;
const namedGenFn = function* namedGenTarget(val) {
    for (let i = 0; i < 2000; i++) {
        leakedGen = namedGenTarget;
    }
    yield val * 2;
    return val + 3;
};

for (let i = 0; i < 20; i++) {
    const p = namedAsyncFn(i);
    assertSame(leakedAsync, namedAsyncFn, "leakedAsync must equal namedAsyncFn");
    if (i === 19) {
        pending.push(p.then((res) => {
            assertSame(res, 20, "namedAsyncFn(19) result");
            return leakedAsync(41).then((res2) => {
                assertSame(res2, 42, "calling leakedAsync(41)");
            });
        }));
    } else {
        p.catch(() => {});
    }

    const it = namedGenFn(i);
    assertSame(it.next().value, i * 2, "namedGenFn yield");
    assertSame(leakedGen, namedGenFn, "leakedGen must equal namedGenFn");
    if (i === 19) {
        const it2 = leakedGen(7);
        assertSame(it2.next().value, 14, "calling leakedGen(7) yield");
        assertSame(it2.next().value, 10, "calling leakedGen(7) return");
    }
}

// ============================================================================
// 3. P1-4: TypeofElem with pre-op implicit-call bailout & dst aliasing
// ============================================================================

function typeofAliasBaseLoop(a, warmArr) {
    let out = "";
    for (let i = 0; i < 2; i++) {
        // Warm array check hoisting in loop so TypeofElem can get BailOutOnImplicitCallsPreOp.
        const keep = warmArr[0];
        if (keep === -999999) return "impossible";
        a = typeof a[0];
        out = a;
        a = warmArr;
    }
    return out;
}

function typeofAliasIndexLoop(arr, idx, warmArr) {
    let out = "";
    for (let i = 0; i < 2; i++) {
        const keep = warmArr[0];
        if (keep === -999999) return "impossible";
        idx = typeof arr[idx];
        out = idx;
        idx = 0;
    }
    return out;
}

const warmArr = [10, 20, 30];
for (let i = 0; i < 1000; i++) {
    assertSame(typeofAliasBaseLoop([1, 2], warmArr), "number", "warm typeofAliasBaseLoop");
    assertSame(typeofAliasIndexLoop(warmArr, 1, warmArr), "number", "warm typeofAliasIndexLoop");
}

let proxyBaseGets = 0;
const proxyBase = new Proxy({ 0: true }, {
    get(target, prop) {
        if (prop === "0") {
            proxyBaseGets++;
        }
        return target[prop];
    }
});
assertSame(typeofAliasBaseLoop(proxyBase, warmArr), "number", "typeofAliasBaseLoop with proxy -> warmArr");
assertSame(proxyBaseGets, 1, "proxyBase trap called once");

function typeofAliasBaseSingle(a, warm) {
    let r = "";
    for (let k = 0; k < 2; k++) {
        const h = warm[0];
        if (h === -999999) return "impossible";
        if (k === 0) {
            a = typeof a[0];
            r = a;
        }
    }
    return r;
}
for (let i = 0; i < 1000; i++) {
    assertSame(typeofAliasBaseSingle([1], warmArr), "number", "warm typeofAliasBaseSingle");
}
assertSame(typeofAliasBaseSingle(proxyBase, warmArr), "boolean", "typeofAliasBaseSingle with proxy");

let getterIdxHits = 0;
const getterIdxObj = {
    get 1() {
        getterIdxHits++;
        return "ok";
    },
    0: 77
};
assertSame(typeofAliasIndexLoop(getterIdxObj, 1, warmArr), "number", "typeofAliasIndexLoop with getter then idx=0");
assertSame(getterIdxHits, 1, "getterIdxObj[1] trap called once");

function typeofAliasIndexSingle(arr, idx, warm) {
    let r = "";
    for (let k = 0; k < 2; k++) {
        const h = warm[0];
        if (h === -999999) return "impossible";
        if (k === 0) {
            idx = typeof arr[idx];
            r = idx;
        }
    }
    return r;
}
for (let i = 0; i < 1000; i++) {
    assertSame(typeofAliasIndexSingle(warmArr, 1, warmArr), "number", "warm typeofAliasIndexSingle");
}
assertSame(typeofAliasIndexSingle(getterIdxObj, 1, warmArr), "string", "typeofAliasIndexSingle with getter on index 1");

// Callable / non-callable Proxy element inside a regular JS array (typeofInstr HelperOp_Typeof).
const callableProxy = new Proxy(function () {}, {});
const objectProxy = new Proxy({}, {});
const proxyInArray = [callableProxy, objectProxy];
assertSame(typeofAliasBaseSingle(proxyInArray, warmArr), "function", "typeofAliasBaseSingle callable proxy in array");
assertSame(typeofAliasIndexSingle(proxyInArray, 1, warmArr), "object", "typeofAliasIndexSingle object proxy in array");

// ============================================================================
// 4. P0-3, P1-5 & P2-1: Array push/pop across SimpleJit->FullJit + reverse/join + holey `in`
// ============================================================================

function pushPopHot(a) {
    let sum = 0;
    for (let i = 0; i < 2000; i++) {
        a.push(i);
        sum += a.pop();
    }
    return sum;
}
assertSame(pushPopHot([1, 2]), 1999 * 1000, "pushPopHot NativeIntArray");
assertSame(pushPopHot(["a", "b"]), 1999 * 1000, "pushPopHot VarArray");

let customPushCalls = 0;
const customPushArr = [1, 2];
customPushArr.push = function (v) {
    customPushCalls++;
    return Array.prototype.push.call(this, v + 10);
};
assertSame(pushPopHot(customPushArr), 1999 * 1000 + 2000 * 10, "pushPopHot overridden push");
assertSame(customPushCalls, 2000, "overridden push invoked");

function pushPopVarArray(a, val) {
    a.push(val);
    return a.pop();
}
const varArr = [{ x: 1 }];
for (let i = 0; i < 1500; i++) {
    assertSame(pushPopVarArray(varArr, { x: i }).x, i, "pushPopVarArray");
}

function fixedReverseJoin(a) {
    a.reverse();
    a.join(",");
    return a[0];
}
const revArr = [1, 2, 3];
for (let i = 0; i < 1500; i++) {
    const r = fixedReverseJoin(revArr);
    assertSame(r, (i & 1) === 0 ? 3 : 1, "fixedReverseJoin");
}

function holeyIn(a, idx) {
    return idx in a;
}
const holey = [10, , 30];
for (let i = 0; i < 2000; i++) {
    const idx = i & 3;
    assertSame(holeyIn(holey, idx), idx === 0 || idx === 2, "holeyIn");
}

// ============================================================================
// 5. P2-2: Math.floor/ceil/round(-1.0) into charCodeAt / charAt (MOV_TRUNC)
// ============================================================================

function charFromFloor(s, x) {
    const idx = Math.floor(x);
    return s.charCodeAt(idx);
}
function charStrFromCeil(s, x) {
    const idx = Math.ceil(x);
    return s.charAt(idx);
}
function charFromRound(s, x) {
    const idx = Math.round(x);
    return s.charCodeAt(idx);
}

for (let i = 0; i < 1500; i++) {
    assertSame(charFromFloor("abcd", (i & 3) + 0.5), 97 + (i & 3), "warm charFromFloor");
    assertSame(charStrFromCeil("abcd", (i & 3) - 0.5), "abcd"[i & 3], "warm charStrFromCeil");
    assertSame(charFromRound("abcd", (i & 3) + 0.1), 97 + (i & 3), "warm charFromRound");
}

assertSame(Number.isNaN(charFromFloor("abcd", -1.0)), true, "charFromFloor(-1.0) must be NaN");
assertSame(Number.isNaN(charFromFloor("abcd", -0.5)), true, "charFromFloor(-0.5) must be NaN");
assertSame(charStrFromCeil("abcd", -1.0), "", "charStrFromCeil(-1.0) must be empty");
assertSame(charStrFromCeil("abcd", -0.1), "a", "charStrFromCeil(-0.1) is 0");
assertSame(Number.isNaN(charFromRound("abcd", -1.0)), true, "charFromRound(-1.0) must be NaN");
assertSame(Number.isNaN(charFromRound("abcd", -0.6)), true, "charFromRound(-0.6) must be NaN");

Promise.all(pending).then(() => {
    print("PASS");
});
