//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft Corporation and contributors. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// Focused tests for W2.6: WebAssembly Reference Types (funcref/externref,
// multi-table, table.get/set/size/grow/fill/copy/init/elem.drop,
// ref.null/ref.is_null/ref.func + declared-func validation, typed select 0x1C
// + untyped select rejection, expression elem segments flags 4..7,
// WebAssembly.Table funcref/anyfunc/externref + optional init/grow/set value,
// WebAssembly.Global funcref/anyfunc/externref, W2.3a multi-value & W2.7a
// tail-call interop including >64-arg overflow, reentrant valueOf, CrossSite
// marshaling, GC/write-barrier stress, and -WasmReferenceTypes- opt-out).

function assert(cond, msg) {
  if (!cond) {
    throw new Error("FAIL: " + msg);
  }
}

function assertEq(actual, expected, msg) {
  if (Object.is(actual, expected)) {
    return;
  }
  throw new Error("FAIL: " + msg + " (actual=" + String(actual) + ", expected=" + String(expected) + ")");
}

function assertThrows(fn, ctor, msg) {
  let caught = null;
  try {
    fn();
  } catch (e) {
    caught = e;
  }
  assert(caught !== null, msg + " expected throw");
  assert(caught instanceof ctor, msg + " expected " + ctor.name + ", got " + caught);
  return caught;
}

// Self-contained WebAssembly binary builder (plain JS Arrays, no harness).
const kWasmStmt = 0x40;
const kWasmI32 = 0x7f;
const kWasmI64 = 0x7e;
const kWasmF32 = 0x7d;
const kWasmF64 = 0x7c;
const kWasmFuncRef = 0x70;
const kWasmExternRef = 0x6f;
const kFuncType = 0x60;

const kExtFunc = 0x00;
const kExtTable = 0x01;
const kExtMem = 0x02;
const kExtGlobal = 0x03;

const kExprUnreachable = 0x00;
const kExprNop = 0x01;
const kExprBlock = 0x02;
const kExprLoop = 0x03;
const kExprIf = 0x04;
const kExprElse = 0x05;
const kExprEnd = 0x0b;
const kExprBr = 0x0c;
const kExprBrIf = 0x0d;
const kExprReturn = 0x0f;
const kExprCall = 0x10;
const kExprCallIndirect = 0x11;
const kExprReturnCall = 0x12;
const kExprReturnCallIndirect = 0x13;
const kExprDrop = 0x1a;
const kExprSelect = 0x1b;
const kExprTypedSelect = 0x1c;
const kExprLocalGet = 0x20;
const kExprLocalSet = 0x21;
const kExprLocalTee = 0x22;
const kExprGlobalGet = 0x23;
const kExprGlobalSet = 0x24;
const kExprTableGet = 0x25;
const kExprTableSet = 0x26;
const kExprI32Const = 0x41;
const kExprI32Eqz = 0x45;
const kExprI32LtS = 0x48;
const kExprI32Add = 0x6a;
const kExprI32Sub = 0x6b;
const kExprRefNull = 0xd0;
const kExprRefIsNull = 0xd1;
const kExprRefFunc = 0xd2;
const kPrefixNumeric = 0xfc;
const kSubTableInit = 0x0c;
const kSubElemDrop = 0x0d;
const kSubTableCopy = 0x0e;
const kSubTableGrow = 0x0f;
const kSubTableSize = 0x10;
const kSubTableFill = 0x11;

function uleb(v) {
  const out = [];
  v = v >>> 0;
  do {
    let b = v & 0x7f;
    v >>>= 7;
    if (v !== 0) b |= 0x80;
    out.push(b);
  } while (v !== 0);
  return out;
}

function sleb(v) {
  const out = [];
  let more = true;
  while (more) {
    let b = v & 0x7f;
    v >>= 7;
    if ((v === 0 && (b & 0x40) === 0) || (v === -1 && (b & 0x40) !== 0)) {
      more = false;
    } else {
      b |= 0x80;
    }
    out.push(b);
  }
  return out;
}

function strBytes(s) {
  const out = uleb(s.length);
  for (let i = 0; i < s.length; i++) {
    out.push(s.charCodeAt(i) & 0xff);
  }
  return out;
}

function section(id, payload) {
  return [id].concat(uleb(payload.length), payload);
}

function createBuilder() {
  const types = [];
  const imports = [];
  const funcTypes = [];
  const funcBodies = [];
  const tables = [];
  const globals = [];
  const exportsList = [];
  let startFunc = -1;
  const elems = [];

  let importFuncCount = 0;
  let importTableCount = 0;
  let importGlobalCount = 0;

  return {
    addType(params, results) {
      const idx = types.length;
      types.push([kFuncType].concat(uleb(params.length), params, uleb(results.length), results));
      return idx;
    },
    addImportFunc(mod, name, typeIdx) {
      const idx = importFuncCount++;
      imports.push(strBytes(mod).concat(strBytes(name), [kExtFunc], uleb(typeIdx)));
      return idx;
    },
    addImportTable(mod, name, elemType, initial, maximum) {
      const idx = importTableCount++;
      const lim = maximum !== undefined
        ? [0x01].concat(uleb(initial), uleb(maximum))
        : [0x00].concat(uleb(initial));
      imports.push(strBytes(mod).concat(strBytes(name), [kExtTable, elemType], lim));
      return idx;
    },
    addImportGlobal(mod, name, valType, mutable) {
      const idx = importGlobalCount++;
      imports.push(strBytes(mod).concat(strBytes(name), [kExtGlobal, valType, mutable ? 1 : 0]));
      return idx;
    },
    addFunc(typeIdx, locals, body) {
      const idx = importFuncCount + funcTypes.length;
      funcTypes.push(typeIdx);
      const localBytes = uleb(locals.length);
      for (let i = 0; i < locals.length; i++) {
        localBytes.push(...uleb(locals[i][0]), locals[i][1]);
      }
      const fullBody = localBytes.concat(body, [kExprEnd]);
      funcBodies.push(uleb(fullBody.length).concat(fullBody));
      return idx;
    },
    addTable(elemType, initial, maximum) {
      const idx = importTableCount + tables.length;
      const lim = maximum !== undefined
        ? [0x01].concat(uleb(initial), uleb(maximum))
        : [0x00].concat(uleb(initial));
      tables.push([elemType].concat(lim));
      return idx;
    },
    addGlobal(valType, mutable, initExpr) {
      const idx = importGlobalCount + globals.length;
      globals.push([valType, mutable ? 1 : 0].concat(initExpr, [kExprEnd]));
      return idx;
    },
    addExport(name, kind, index) {
      exportsList.push(strBytes(name).concat([kind], uleb(index)));
    },
    setStart(funcIdx) {
      startFunc = funcIdx;
    },
    addRawElem(rawBytes) {
      elems.push(rawBytes);
    },
    addElemActive0(offsetExpr, funcIndices) {
      const payload = [0x00].concat(offsetExpr, [kExprEnd], uleb(funcIndices.length));
      for (let i = 0; i < funcIndices.length; i++) payload.push(...uleb(funcIndices[i]));
      elems.push(payload);
    },
    addElemPassiveIndices(funcIndices) {
      const payload = [0x01, 0x00].concat(uleb(funcIndices.length));
      for (let i = 0; i < funcIndices.length; i++) payload.push(...uleb(funcIndices[i]));
      elems.push(payload);
    },
    addElemActiveTableIndices(tableIdx, offsetExpr, funcIndices) {
      const payload = [0x02].concat(uleb(tableIdx), offsetExpr, [kExprEnd, 0x00], uleb(funcIndices.length));
      for (let i = 0; i < funcIndices.length; i++) payload.push(...uleb(funcIndices[i]));
      elems.push(payload);
    },
    addElemDeclarativeIndices(funcIndices) {
      const payload = [0x03, 0x00].concat(uleb(funcIndices.length));
      for (let i = 0; i < funcIndices.length; i++) payload.push(...uleb(funcIndices[i]));
      elems.push(payload);
    },
    addElemActive0Exprs(offsetExpr, exprList) {
      const payload = [0x04].concat(offsetExpr, [kExprEnd], uleb(exprList.length));
      for (let i = 0; i < exprList.length; i++) payload.push(...exprList[i], kExprEnd);
      elems.push(payload);
    },
    addElemPassiveExprs(elemType, exprList) {
      const payload = [0x05, elemType].concat(uleb(exprList.length));
      for (let i = 0; i < exprList.length; i++) payload.push(...exprList[i], kExprEnd);
      elems.push(payload);
    },
    addElemActiveTableExprs(tableIdx, offsetExpr, elemType, exprList) {
      const payload = [0x06].concat(uleb(tableIdx), offsetExpr, [kExprEnd, elemType], uleb(exprList.length));
      for (let i = 0; i < exprList.length; i++) payload.push(...exprList[i], kExprEnd);
      elems.push(payload);
    },
    addElemDeclarativeExprs(elemType, exprList) {
      const payload = [0x07, elemType].concat(uleb(exprList.length));
      for (let i = 0; i < exprList.length; i++) payload.push(...exprList[i], kExprEnd);
      elems.push(payload);
    },
    toBytes() {
      const out = [0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00];
      if (types.length) {
        const p = uleb(types.length);
        for (const t of types) p.push(...t);
        out.push(...section(1, p));
      }
      if (imports.length) {
        const p = uleb(imports.length);
        for (const im of imports) p.push(...im);
        out.push(...section(2, p));
      }
      if (funcTypes.length) {
        const p = uleb(funcTypes.length);
        for (const ft of funcTypes) p.push(...uleb(ft));
        out.push(...section(3, p));
      }
      if (tables.length) {
        const p = uleb(tables.length);
        for (const tb of tables) p.push(...tb);
        out.push(...section(4, p));
      }
      if (globals.length) {
        const p = uleb(globals.length);
        for (const g of globals) p.push(...g);
        out.push(...section(6, p));
      }
      if (exportsList.length) {
        const p = uleb(exportsList.length);
        for (const ex of exportsList) p.push(...ex);
        out.push(...section(7, p));
      }
      if (startFunc >= 0) {
        out.push(...section(8, uleb(startFunc)));
      }
      if (elems.length) {
        const p = uleb(elems.length);
        for (const el of elems) p.push(...el);
        out.push(...section(9, p));
      }
      if (funcBodies.length) {
        const p = uleb(funcBodies.length);
        for (const fb of funcBodies) p.push(...fb);
        out.push(...section(10, p));
      }
      return new Uint8Array(out);
    }
  };
}

function instantiate(bytes, imports) {
  return new WebAssembly.Instance(new WebAssembly.Module(bytes), imports);
}

function assertInvalid(bytes, msg) {
  assertEq(WebAssembly.validate(bytes), false, msg + " validate() should be false");
  assertThrows(() => new WebAssembly.Module(bytes), WebAssembly.CompileError, msg);
}

function maybeGC() {
  if (typeof CollectGarbage === "function") {
    CollectGarbage();
  }
}

// Probe whether -WasmReferenceTypes is enabled (default true; false under -WasmReferenceTypes-).
const refTypesEnabled = (function () {
  const b = createBuilder();
  const s = b.addType([], [kWasmExternRef]);
  const f = b.addFunc(s, [], [kExprRefNull, kWasmExternRef]);
  b.addExport("f", kExtFunc, f);
  return WebAssembly.validate(b.toBytes());
})();

if (!refTypesEnabled) {
  // Verify -WasmReferenceTypes- opt-out rejects reference types, multi-table,
  // typed select, table ops, expr elem segments, and new JS API forms.
  {
    const b = createBuilder();
    const s = b.addType([], [kWasmFuncRef]);
    b.addFunc(s, [], [kExprRefNull, kWasmFuncRef]);
    assertInvalid(b.toBytes(), "opt-out: funcref result");
  }
  {
    const b = createBuilder();
    b.addTable(kWasmFuncRef, 1);
    b.addTable(kWasmFuncRef, 1);
    assertInvalid(b.toBytes(), "opt-out: multi-table");
  }
  {
    const b = createBuilder();
    b.addTable(kWasmExternRef, 1);
    assertInvalid(b.toBytes(), "opt-out: externref table");
  }
  {
    const b = createBuilder();
    const s = b.addType([kWasmI32, kWasmI32, kWasmI32], [kWasmI32]);
    b.addFunc(s, [], [kExprLocalGet, 0, kExprLocalGet, 1, kExprLocalGet, 2, kExprTypedSelect, 1, kWasmI32]);
    assertInvalid(b.toBytes(), "opt-out: typed select");
  }
  {
    const b = createBuilder();
    b.addTable(kWasmFuncRef, 1);
    const s = b.addType([], [kWasmI32]);
    b.addFunc(s, [], [kPrefixNumeric, kSubTableSize, 0]);
    assertInvalid(b.toBytes(), "opt-out: table.size");
  }
  {
    const b = createBuilder();
    b.addTable(kWasmFuncRef, 1);
    b.addElemActive0Exprs([kExprI32Const, 0], [[kExprRefNull, kWasmFuncRef]]);
    assertInvalid(b.toBytes(), "opt-out: flag 4 expr elem");
  }
  assertThrows(() => new WebAssembly.Table({ element: "externref", initial: 1 }), TypeError, "opt-out: Table externref");
  assertThrows(() => new WebAssembly.Table({ element: "funcref", initial: 1 }), TypeError, "opt-out: Table funcref");
  const mvpTbl = new WebAssembly.Table({ element: "anyfunc", initial: 2 });
  assertThrows(() => mvpTbl.set(0), TypeError, "opt-out: 1-arg table.set");
  assertThrows(() => new WebAssembly.Global({ value: "externref" }), TypeError, "opt-out: Global externref");
  assertThrows(() => new WebAssembly.Global({ value: "funcref" }), TypeError, "opt-out: Global funcref");
  assertThrows(() => new WebAssembly.Global({ value: "anyfunc" }), TypeError, "opt-out: Global anyfunc");
  print("PASS (opt-out -WasmReferenceTypes-)");
} else {

// ============================================================================
// 1. funcref & externref basics, null vs undefined, JS<->WASM round-trips, JIT
// ============================================================================
(function testBasicRefsAndBoundaries() {
  const b = createBuilder();
  const sV_E = b.addType([], [kWasmExternRef]);
  const sV_F = b.addType([], [kWasmFuncRef]);
  const sE_E = b.addType([kWasmExternRef], [kWasmExternRef]);
  const sF_F = b.addType([kWasmFuncRef], [kWasmFuncRef]);
  const sE_I = b.addType([kWasmExternRef], [kWasmI32]);
  const sF_I = b.addType([kWasmFuncRef], [kWasmI32]);
  const sV_I = b.addType([], [kWasmI32]);

  const sEF_E = b.addType([kWasmExternRef, kWasmFuncRef], [kWasmExternRef]);
  // Imported JS callbacks MUST be declared before defined functions so indices match!
  const fImpExt = b.addImportFunc("env", "cbExt", sE_E);
  const fImpFn = b.addImportFunc("env", "cbFn", sF_F);

  const fNullExt = b.addFunc(sV_E, [], [kExprRefNull, kWasmExternRef]);
  const fNullFn = b.addFunc(sV_F, [], [kExprRefNull, kWasmFuncRef]);
  const fIdExt = b.addFunc(sE_E, [], [kExprLocalGet, 0]);
  const fIdFn = b.addFunc(sF_F, [], [kExprLocalGet, 0]);
  const fIsNullExt = b.addFunc(sE_I, [], [kExprLocalGet, 0, kExprRefIsNull]);
  const fIsNullFn = b.addFunc(sF_I, [], [kExprLocalGet, 0, kExprRefIsNull]);

  // Verify default-initialized ref locals are ref.null (is_null == 1).
  const fDefaultLocals = b.addFunc(sV_I, [[2, kWasmExternRef], [2, kWasmFuncRef]], [
    kExprLocalGet, 0, kExprRefIsNull,
    kExprLocalGet, 1, kExprRefIsNull, kExprI32Add,
    kExprLocalGet, 2, kExprRefIsNull, kExprI32Add,
    kExprLocalGet, 3, kExprRefIsNull, kExprI32Add
  ]);

  // Internal WASM-to-WASM call passing externref and funcref
  const fInnerExt = b.addFunc(sE_E, [], [kExprLocalGet, 0]);
  const fCallInternal = b.addFunc(sEF_E, [], [
    kExprLocalGet, 1, kExprRefIsNull, kExprDrop,
    kExprLocalGet, 0, kExprCall, fInnerExt
  ]);

  const fViaJsExt = b.addFunc(sE_E, [], [kExprLocalGet, 0, kExprCall, fImpExt]);
  const fViaJsFn = b.addFunc(sF_F, [], [kExprLocalGet, 0, kExprCall, fImpFn]);

  // Hot loop to trigger JIT compilation for ref locals, ref.is_null, and internal calls
  const sEI_I = b.addType([kWasmExternRef, kWasmI32], [kWasmI32]);
  const fHotNullLoop = b.addFunc(sEI_I, [[1, kWasmI32], [1, kWasmExternRef]], [
    // local 2 = acc, local 3 = tmp (starts null)
    kExprBlock, kWasmStmt,
      kExprLoop, kWasmStmt,
        kExprLocalGet, 1,
        kExprI32Eqz,
        kExprIf, kWasmStmt,
          kExprBr, 2,
        kExprEnd,
        kExprLocalGet, 0,
        kExprLocalSet, 3,
        kExprLocalGet, 2,
        kExprLocalGet, 3,
        kExprRefIsNull,
        kExprI32Add,
        kExprLocalSet, 2,
        kExprLocalGet, 1,
        kExprI32Const, 1,
        kExprI32Sub,
        kExprLocalSet, 1,
        kExprBr, 0,
      kExprEnd,
    kExprEnd,
    kExprLocalGet, 2
  ]);

  b.addExport("nullExt", kExtFunc, fNullExt);
  b.addExport("nullFn", kExtFunc, fNullFn);
  b.addExport("idExt", kExtFunc, fIdExt);
  b.addExport("idFn", kExtFunc, fIdFn);
  b.addExport("isNullExt", kExtFunc, fIsNullExt);
  b.addExport("isNullFn", kExtFunc, fIsNullFn);
  b.addExport("defaultLocals", kExtFunc, fDefaultLocals);
  b.addExport("callInternal", kExtFunc, fCallInternal);
  b.addExport("viaJsExt", kExtFunc, fViaJsExt);
  b.addExport("viaJsFn", kExtFunc, fViaJsFn);
  b.addExport("hotNullLoop", kExtFunc, fHotNullLoop);

  let badJsReturn = false;
  const inst = instantiate(b.toBytes(), {
    env: {
      cbExt(x) { return x; },
      cbFn(f) { return badJsReturn ? (() => 0) : f; }
    }
  });
  const ex = inst.exports;

  // Run multiple iterations to exercise both interpreter and FullJit tiers.
  const obj = { tag: "hello" };
  const sym = Symbol("ext");
  const arr = [1, 2, 3];
  const jsFn = function () { return 99; };
  const values = [
    null,
    undefined,
    false,
    true,
    0,
    -0,
    42,
    3.14159,
    NaN,
    Infinity,
    -Infinity,
    "",
    "wasm-ref",
    0n,
    123456789012345678901234567890n,
    sym,
    obj,
    arr,
    jsFn,
    ex.idExt
  ];

  for (let iter = 0; iter < 40; iter++) {
    assertEq(ex.nullExt(), null, "nullExt");
    assertEq(ex.nullFn(), null, "nullFn");
    assertEq(ex.defaultLocals(), 4, "defaultLocals all ref.null");

    // CRITICAL: null -> is_null==1; undefined and missing arg -> is_null==0!
    assertEq(ex.isNullExt(null), 1, "isNullExt(null)");
    assertEq(ex.isNullExt(undefined), 0, "isNullExt(undefined) MUST be non-null");
    assertEq(ex.isNullExt(), 0, "isNullExt() missing arg -> undefined -> non-null");
    assertEq(ex.idExt(), undefined, "idExt() missing arg -> undefined");
    assertEq(ex.isNullExt(0), 0, "isNullExt(0)");
    assertEq(ex.isNullExt(false), 0, "isNullExt(false)");
    assertEq(ex.isNullExt(""), 0, "isNullExt('')");
    assertEq(ex.isNullExt(obj), 0, "isNullExt(obj)");

    for (const v of values) {
      assertEq(ex.idExt(v), v, "idExt roundtrip");
      assertEq(ex.viaJsExt(v), v, "viaJsExt roundtrip");
      assertEq(ex.callInternal(v, null), v, "callInternal roundtrip");
    }

    assertEq(ex.isNullFn(null), 1, "isNullFn(null)");
    assertEq(ex.isNullFn(ex.nullFn), 0, "isNullFn(wasmFunc)");
    assertEq(ex.idFn(null), null, "idFn(null)");
    assertEq(ex.idFn(ex.nullFn), ex.nullFn, "idFn(wasmFunc)");
    assertEq(ex.viaJsFn(null), null, "viaJsFn(null)");
    assertEq(ex.viaJsFn(ex.idExt), ex.idExt, "viaJsFn(wasmFunc)");
    assertEq(ex.callInternal(obj, ex.idExt), obj, "callInternal with funcref");

    assertEq(ex.hotNullLoop(null, 20), 20, "hotNullLoop(null)");
    assertEq(ex.hotNullLoop(undefined, 20), 0, "hotNullLoop(undefined)");
    assertEq(ex.hotNullLoop(obj, 20), 0, "hotNullLoop(obj)");
  }

  // Invalid funcref arguments from JS must throw TypeError
  assertThrows(() => ex.idFn(), TypeError, "idFn() missing arg");
  assertThrows(() => ex.idFn(undefined), TypeError, "idFn(undefined)");
  assertThrows(() => ex.idFn(jsFn), TypeError, "idFn(jsFn)");
  assertThrows(() => ex.idFn({}), TypeError, "idFn({})");
  assertThrows(() => ex.idFn(0), TypeError, "idFn(0)");
  assertThrows(() => ex.idFn("f"), TypeError, "idFn('f')");

  // Invalid funcref returned by JS import must throw TypeError
  badJsReturn = true;
  assertThrows(() => ex.viaJsFn(null), TypeError, "JS import returning non-wasm func as funcref");
})();

// ============================================================================
// 2. Multi-table, call_indirect tableidx, table.get/set/size/grow/fill/copy/init
// ============================================================================
(function testMultiTableAndTableInstructions() {
  const b = createBuilder();
  const sV_I = b.addType([], [kWasmI32]);
  const sI_I = b.addType([kWasmI32], [kWasmI32]);
  const sI_F = b.addType([kWasmI32], [kWasmFuncRef]);
  const sIF_V = b.addType([kWasmI32, kWasmFuncRef], []);
  const sI_E = b.addType([kWasmI32], [kWasmExternRef]);
  const sIE_V = b.addType([kWasmI32, kWasmExternRef], []);
  const sEI_I = b.addType([kWasmExternRef, kWasmI32], [kWasmI32]);
  const sFI_I = b.addType([kWasmFuncRef, kWasmI32], [kWasmI32]);
  const sIEI_V = b.addType([kWasmI32, kWasmExternRef, kWasmI32], []);
  const sIII_V = b.addType([kWasmI32, kWasmI32, kWasmI32], []);
  const sV_V = b.addType([], []);

  // 3 tables:
  //   table 0: funcref [2, 6]
  //   table 1: funcref [3, 8]
  //   table 2: externref [2, 5]
  const t0 = b.addTable(kWasmFuncRef, 2, 6);
  const t1 = b.addTable(kWasmFuncRef, 3, 8);
  const t2 = b.addTable(kWasmExternRef, 2, 5);
  assertEq(t0, 0, "t0 idx");
  assertEq(t1, 1, "t1 idx");
  assertEq(t2, 2, "t2 idx");

  const f10 = b.addFunc(sV_I, [], [kExprI32Const, ...sleb(10)]);
  const f20 = b.addFunc(sV_I, [], [kExprI32Const, ...sleb(20)]);
  const f30 = b.addFunc(sV_I, [], [kExprI32Const, ...sleb(30)]);
  const f40 = b.addFunc(sV_I, [], [kExprI32Const, ...sleb(40)]);

  // Active elem 0 -> table 0 @ 0: [f10, f20]
  b.addElemActive0([kExprI32Const, 0], [f10, f20]);
  // Active elem 1 -> table 1 @ 1: [f30, f40] (flag 2)
  b.addElemActiveTableIndices(1, [kExprI32Const, 1], [f30, f40]);
  // Passive elem 2 (flag 1): [f40, f30, f20, f10]
  b.addElemPassiveIndices([f40, f30, f20, f10]);

  const fCallT0 = b.addFunc(sI_I, [], [kExprLocalGet, 0, kExprCallIndirect, sV_I, 0]);
  const fCallT1 = b.addFunc(sI_I, [], [kExprLocalGet, 0, kExprCallIndirect, sV_I, 1]);
  const fGetT0 = b.addFunc(sI_F, [], [kExprLocalGet, 0, kExprTableGet, 0]);
  const fSetT0 = b.addFunc(sIF_V, [], [kExprLocalGet, 0, kExprLocalGet, 1, kExprTableSet, 0]);
  const fGetT1 = b.addFunc(sI_F, [], [kExprLocalGet, 0, kExprTableGet, 1]);
  const fSetT1 = b.addFunc(sIF_V, [], [kExprLocalGet, 0, kExprLocalGet, 1, kExprTableSet, 1]);
  const fGetT2 = b.addFunc(sI_E, [], [kExprLocalGet, 0, kExprTableGet, 2]);
  const fSetT2 = b.addFunc(sIE_V, [], [kExprLocalGet, 0, kExprLocalGet, 1, kExprTableSet, 2]);

  const fSizeT0 = b.addFunc(sV_I, [], [kPrefixNumeric, kSubTableSize, 0]);
  const fSizeT1 = b.addFunc(sV_I, [], [kPrefixNumeric, kSubTableSize, 1]);
  const fSizeT2 = b.addFunc(sV_I, [], [kPrefixNumeric, kSubTableSize, 2]);

  const fGrowT0 = b.addFunc(sFI_I, [], [kExprLocalGet, 0, kExprLocalGet, 1, kPrefixNumeric, kSubTableGrow, 0]);
  const fGrowT2 = b.addFunc(sEI_I, [], [kExprLocalGet, 0, kExprLocalGet, 1, kPrefixNumeric, kSubTableGrow, 2]);
  const fFillT2 = b.addFunc(sIEI_V, [], [kExprLocalGet, 0, kExprLocalGet, 1, kExprLocalGet, 2, kPrefixNumeric, kSubTableFill, 2]);

  // Cross-table copy: t1 <- t0, and self-copy on t2
  const fCopyT0ToT1 = b.addFunc(sIII_V, [], [kExprLocalGet, 0, kExprLocalGet, 1, kExprLocalGet, 2, kPrefixNumeric, kSubTableCopy, 1, 0]);
  const fCopyT2Self = b.addFunc(sIII_V, [], [kExprLocalGet, 0, kExprLocalGet, 1, kExprLocalGet, 2, kPrefixNumeric, kSubTableCopy, 2, 2]);
  // table.init elem 2 -> table 1
  const fInitT1 = b.addFunc(sIII_V, [], [kExprLocalGet, 0, kExprLocalGet, 1, kExprLocalGet, 2, kPrefixNumeric, kSubTableInit, 2, 1]);
  const fDropElem2 = b.addFunc(sV_V, [], [kPrefixNumeric, kSubElemDrop, 2]);

  // JIT cache-invalidation check: check table.size, grow, check table.size & call_indirect in one function
  const fGrowAndCheck = b.addFunc(sV_I, [[1, kWasmI32]], [
    kPrefixNumeric, kSubTableSize, 0,
    kExprLocalSet, 0,
    kExprRefFunc, f30,
    kExprI32Const, 1,
    kPrefixNumeric, kSubTableGrow, 0,
    kExprDrop,
    // Call the newly grown slot (at oldSize) via call_indirect on table 0
    kExprLocalGet, 0,
    kExprCallIndirect, sV_I, 0,
    // Plus new table.size(0)
    kPrefixNumeric, kSubTableSize, 0,
    kExprI32Add
  ]);

  b.addExport("t0", kExtTable, 0);
  b.addExport("t1", kExtTable, 1);
  b.addExport("t2", kExtTable, 2);
  b.addExport("f10", kExtFunc, f10);
  b.addExport("f30", kExtFunc, f30);
  b.addExport("callT0", kExtFunc, fCallT0);
  b.addExport("callT1", kExtFunc, fCallT1);
  b.addExport("getT0", kExtFunc, fGetT0);
  b.addExport("setT0", kExtFunc, fSetT0);
  b.addExport("getT1", kExtFunc, fGetT1);
  b.addExport("setT1", kExtFunc, fSetT1);
  b.addExport("getT2", kExtFunc, fGetT2);
  b.addExport("setT2", kExtFunc, fSetT2);
  b.addExport("sizeT0", kExtFunc, fSizeT0);
  b.addExport("sizeT1", kExtFunc, fSizeT1);
  b.addExport("sizeT2", kExtFunc, fSizeT2);
  b.addExport("growT0", kExtFunc, fGrowT0);
  b.addExport("growT2", kExtFunc, fGrowT2);
  b.addExport("fillT2", kExtFunc, fFillT2);
  b.addExport("copyT0ToT1", kExtFunc, fCopyT0ToT1);
  b.addExport("copyT2Self", kExtFunc, fCopyT2Self);
  b.addExport("initT1", kExtFunc, fInitT1);
  b.addExport("dropElem2", kExtFunc, fDropElem2);
  b.addExport("growAndCheck", kExtFunc, fGrowAndCheck);

  const inst = instantiate(b.toBytes());
  const ex = inst.exports;

  // Initial sizes & contents
  assertEq(ex.sizeT0(), 2, "initial sizeT0");
  assertEq(ex.sizeT1(), 3, "initial sizeT1");
  assertEq(ex.sizeT2(), 2, "initial sizeT2");
  // WASM-defined externref table slots default to ref.null extern -> JS null
  assertEq(ex.getT2(0), null, "wasm externref table default slot 0 is null");
  assertEq(ex.getT2(1), null, "wasm externref table default slot 1 is null");

  // Hot calls to exercise both interpreter & FullJit
  for (let i = 0; i < 30; i++) {
    assertEq(ex.callT0(0), 10, "callT0(0)");
    assertEq(ex.callT0(1), 20, "callT0(1)");
    assertEq(ex.callT1(1), 30, "callT1(1)");
    assertEq(ex.callT1(2), 40, "callT1(2)");
  }
  assertThrows(() => ex.callT1(0), WebAssembly.RuntimeError, "callT1(0) uninitialized");
  assertThrows(() => ex.callT0(2), WebAssembly.RuntimeError, "callT0(2) OOB");

  // table.set & table.get on funcref and externref tables
  const oA = { id: "A" };
  const oB = { id: "B" };
  const oC = { id: "C" };
  ex.setT2(0, oA);
  ex.setT2(1, undefined);
  assertEq(ex.getT2(0), oA, "getT2(0) === oA");
  assertEq(ex.getT2(1), undefined, "getT2(1) === undefined (non-null externref!)");
  assertEq(ex.t2.get(0), oA, "JS t2.get(0)");
  assertEq(ex.t2.get(1), undefined, "JS t2.get(1)");

  // table.grow on externref table + max check returning -1 (not trapping!)
  assertEq(ex.growT2(oB, 2), 2, "growT2 by 2 returns old size 2");
  assertEq(ex.sizeT2(), 4, "sizeT2 is 4");
  assertEq(ex.getT2(2), oB, "grown slot 2 == oB");
  assertEq(ex.getT2(3), oB, "grown slot 3 == oB");
  assertEq(ex.growT2(oC, 2), -1, "growT2 past max returns -1");
  assertEq(ex.growT2(oC, 0xffffffff), -1, "growT2 u32 overflow returns -1");
  assertEq(ex.sizeT2(), 4, "sizeT2 unchanged after failed grow");
  assertEq(ex.growT2(oC, 1), 4, "growT2 to exact max 5");
  assertEq(ex.sizeT2(), 5, "sizeT2 is 5");
  assertEq(ex.getT2(4), oC, "grown slot 4 == oC");

  // table.fill + overlapping table.copy on externref table
  const oFill = { id: "fill" };
  ex.fillT2(1, oFill, 3); // [oA, oFill, oFill, oFill, oC]
  assertEq(ex.getT2(0), oA, "fill untouched 0");
  assertEq(ex.getT2(1), oFill, "fill 1");
  assertEq(ex.getT2(2), oFill, "fill 2");
  assertEq(ex.getT2(3), oFill, "fill 3");
  assertEq(ex.getT2(4), oC, "fill untouched 4");

  // Overlapping copy forward (dst > src): copy [0..3) -> [1..4)
  ex.setT2(1, oB);
  ex.setT2(2, oC);
  ex.copyT2Self(1, 0, 3); // [oA, oA, oB, oC, oC]
  assertEq(ex.getT2(0), oA, "overlap fwd 0");
  assertEq(ex.getT2(1), oA, "overlap fwd 1");
  assertEq(ex.getT2(2), oB, "overlap fwd 2");
  assertEq(ex.getT2(3), oC, "overlap fwd 3");
  // Overlapping copy backward (dst < src): copy [2..5) -> [0..3)
  ex.copyT2Self(0, 2, 3); // [oB, oC, oC, oC, oC]
  assertEq(ex.getT2(0), oB, "overlap bwd 0");
  assertEq(ex.getT2(1), oC, "overlap bwd 1");
  assertEq(ex.getT2(2), oC, "overlap bwd 2");

  // 0-length boundary checks: at exact size succeeds, past size traps
  ex.fillT2(5, oA, 0);
  ex.copyT2Self(5, 5, 0);
  assertThrows(() => ex.fillT2(6, oA, 0), WebAssembly.RuntimeError, "fill OOB len=0");
  assertThrows(() => ex.copyT2Self(6, 0, 0), WebAssembly.RuntimeError, "copy dst OOB len=0");
  assertThrows(() => ex.copyT2Self(0, 6, 0), WebAssembly.RuntimeError, "copy src OOB len=0");
  assertThrows(() => ex.getT2(5), WebAssembly.RuntimeError, "table.get OOB");
  assertThrows(() => ex.setT2(5, null), WebAssembly.RuntimeError, "table.set OOB");

  // Cross-table copy t0 -> t1
  ex.copyT0ToT1(0, 0, 2); // t1[0]=f10, t1[1]=f20, t1[2]=f40
  assertEq(ex.callT1(0), 10, "cross-table copy t1[0]");
  assertEq(ex.callT1(1), 20, "cross-table copy t1[1]");
  assertEq(ex.callT1(2), 40, "cross-table copy t1[2]");

  // table.init passive elem 2 -> table 1, then elem.drop
  ex.initT1(0, 1, 2); // elem2=[f40,f30,f20,f10], slice [1..3)=[f30,f20] -> t1[0..2)
  assertEq(ex.callT1(0), 30, "initT1[0]");
  assertEq(ex.callT1(1), 20, "initT1[1]");
  ex.dropElem2();
  ex.initT1(0, 0, 0); // 0-len after drop succeeds
  assertThrows(() => ex.initT1(0, 0, 1), WebAssembly.RuntimeError, "initT1 after drop traps");

  // growAndCheck: grow t0 from 2 -> 3 -> 4 -> 5 -> 6 (and exercise JIT no-stale-cache)
  assertEq(ex.growAndCheck(), 30 + 3, "growAndCheck #1");
  assertEq(ex.growAndCheck(), 30 + 4, "growAndCheck #2");
  assertEq(ex.growAndCheck(), 30 + 5, "growAndCheck #3");
  assertEq(ex.growAndCheck(), 30 + 6, "growAndCheck #4");
  assertEq(ex.sizeT0(), 6, "t0 reached max 6");
  assertEq(ex.growT0(null, 1), -1, "growT0 at max returns -1");
})();

// ============================================================================
// 3. ref.func, declared functions, expression elem segments (flags 4..7)
// ============================================================================
(function testRefFuncAndExprElemSegments() {
  const b = createBuilder();
  const sV_I = b.addType([], [kWasmI32]);
  const sI_I = b.addType([kWasmI32], [kWasmI32]);
  const sV_F = b.addType([], [kWasmFuncRef]);
  const sI_E = b.addType([kWasmI32], [kWasmExternRef]);
  const sIII_V = b.addType([kWasmI32, kWasmI32, kWasmI32], []);

  const gImpExt = b.addImportGlobal("env", "extInit", kWasmExternRef, false);
  const fImp = b.addImportFunc("env", "impFn", sV_I);

  b.addTable(kWasmFuncRef, 4, 8);   // table 0
  b.addTable(kWasmExternRef, 4, 8); // table 1

  const fViaExport = b.addFunc(sV_I, [], [kExprI32Const, ...sleb(101)]);
  const fViaGlobal = b.addFunc(sV_I, [], [kExprI32Const, ...sleb(102)]);
  const fViaActive4 = b.addFunc(sV_I, [], [kExprI32Const, ...sleb(103)]);
  const fViaPassive5 = b.addFunc(sV_I, [], [kExprI32Const, ...sleb(104)]);
  const fViaDecl7 = b.addFunc(sV_I, [], [kExprI32Const, ...sleb(105)]);
  const fViaDecl3 = b.addFunc(sV_I, [], [kExprI32Const, ...sleb(106)]);

  // Global init with ref.func declares fViaGlobal
  b.addGlobal(kWasmFuncRef, false, [kExprRefFunc, fViaGlobal]);

  // Flag 4: active on table 0 with funcref exprs
  b.addElemActive0Exprs([kExprI32Const, 0], [
    [kExprRefFunc, fViaActive4],
    [kExprRefNull, kWasmFuncRef],
    [kExprRefFunc, fImp]
  ]);
  // Flag 5: passive with funcref exprs (elem idx 1)
  b.addElemPassiveExprs(kWasmFuncRef, [
    [kExprRefFunc, fViaPassive5],
    [kExprRefNull, kWasmFuncRef]
  ]);
  // Flag 6: active on table 1 with externref exprs (global.get + ref.null) (elem idx 2)
  b.addElemActiveTableExprs(1, [kExprI32Const, 1], kWasmExternRef, [
    [kExprGlobalGet, gImpExt],
    [kExprRefNull, kWasmExternRef],
    [kExprGlobalGet, gImpExt]
  ]);
  // Flag 7: declarative with funcref exprs (elem idx 3)
  b.addElemDeclarativeExprs(kWasmFuncRef, [
    [kExprRefFunc, fViaDecl7]
  ]);
  // Flag 3: declarative with func indices (elem idx 4)
  b.addElemDeclarativeIndices([fViaDecl3]);
  // Flag 5: passive with externref exprs (elem idx 5)
  b.addElemPassiveExprs(kWasmExternRef, [
    [kExprGlobalGet, gImpExt],
    [kExprRefNull, kWasmExternRef]
  ]);

  const fGetAll = b.addFunc(sI_I, [], [
    // Store all declared funcs via ref.func + table.set and call via call_indirect
    kExprI32Const, 3,
    kExprLocalGet, 0,
    kExprI32Const, 0, kExprI32Sub, kExprI32Eqz,
    kExprIf, kWasmFuncRef,
      kExprRefFunc, fViaExport,
    kExprElse,
      kExprLocalGet, 0, kExprI32Const, 1, kExprI32Sub, kExprI32Eqz,
      kExprIf, kWasmFuncRef,
        kExprRefFunc, fViaGlobal,
      kExprElse,
        kExprLocalGet, 0, kExprI32Const, 2, kExprI32Sub, kExprI32Eqz,
        kExprIf, kWasmFuncRef,
          kExprRefFunc, fViaActive4,
        kExprElse,
          kExprLocalGet, 0, kExprI32Const, 3, kExprI32Sub, kExprI32Eqz,
          kExprIf, kWasmFuncRef,
            kExprRefFunc, fViaPassive5,
          kExprElse,
            kExprLocalGet, 0, kExprI32Const, 4, kExprI32Sub, kExprI32Eqz,
            kExprIf, kWasmFuncRef,
              kExprRefFunc, fViaDecl7,
            kExprElse,
              kExprRefFunc, fViaDecl3,
            kExprEnd,
          kExprEnd,
        kExprEnd,
      kExprEnd,
    kExprEnd,
    kExprTableSet, 0,
    kExprI32Const, 3,
    kExprCallIndirect, sV_I, 0
  ]);

  const fCallT0 = b.addFunc(sI_I, [], [kExprLocalGet, 0, kExprCallIndirect, sV_I, 0]);
  const fGetT1 = b.addFunc(sI_E, [], [kExprLocalGet, 0, kExprTableGet, 1]);
  const fInitT0FromElem1 = b.addFunc(sIII_V, [], [kExprLocalGet, 0, kExprLocalGet, 1, kExprLocalGet, 2, kPrefixNumeric, kSubTableInit, 1, 0]);
  const fInitT0FromDecl3 = b.addFunc(sIII_V, [], [kExprLocalGet, 0, kExprLocalGet, 1, kExprLocalGet, 2, kPrefixNumeric, kSubTableInit, 3, 0]);
  const fInitT1FromElem5 = b.addFunc(sIII_V, [], [kExprLocalGet, 0, kExprLocalGet, 1, kExprLocalGet, 2, kPrefixNumeric, kSubTableInit, 5, 1]);

  b.addExport("viaExport", kExtFunc, fViaExport);
  b.addExport("getAll", kExtFunc, fGetAll);
  b.addExport("callT0", kExtFunc, fCallT0);
  b.addExport("getT1", kExtFunc, fGetT1);
  b.addExport("initT0FromElem1", kExtFunc, fInitT0FromElem1);
  b.addExport("initT0FromDecl3", kExtFunc, fInitT0FromDecl3);
  b.addExport("initT1FromElem5", kExtFunc, fInitT1FromElem5);

  const marker = { origin: "imported-externref" };
  const inst = instantiate(b.toBytes(), {
    env: {
      extInit: marker,
      impFn() { return 777; }
    }
  });
  const ex = inst.exports;

  // Check active flag 4 on table 0
  assertEq(ex.callT0(0), 103, "flag 4 elem[0]");
  assertThrows(() => ex.callT0(1), WebAssembly.RuntimeError, "flag 4 elem[1] ref.null traps");
  assertEq(ex.callT0(2), 777, "flag 4 elem[2] imported func");

  // Check active flag 6 on table 1 (externref)
  assertEq(ex.getT1(0), null, "table 1 slot 0 default null");
  assertEq(ex.getT1(1), marker, "flag 6 slot 1 == marker");
  assertEq(ex.getT1(2), null, "flag 6 slot 2 == null");
  assertEq(ex.getT1(3), marker, "flag 6 slot 3 == marker");

  // Check all 6 declaration sources for ref.func
  for (let i = 0; i < 20; i++) {
    assertEq(ex.getAll(0), 101, "ref.func via export");
    assertEq(ex.getAll(1), 102, "ref.func via global");
    assertEq(ex.getAll(2), 103, "ref.func via active flag 4");
    assertEq(ex.getAll(3), 104, "ref.func via passive flag 5");
    assertEq(ex.getAll(4), 105, "ref.func via declarative flag 7");
    assertEq(ex.getAll(5), 106, "ref.func via declarative flag 3");
  }

  // Passive expr elem 1 -> table 0
  ex.initT0FromElem1(0, 0, 2);
  assertEq(ex.callT0(0), 104, "passive flag 5 funcref");
  assertThrows(() => ex.callT0(1), WebAssembly.RuntimeError, "passive flag 5 ref.null");

  // Passive expr elem 5 -> table 1 (externref)
  ex.initT1FromElem5(0, 0, 2);
  assertEq(ex.getT1(0), marker, "passive flag 5 externref marker");
  assertEq(ex.getT1(1), null, "passive flag 5 externref null");

  // Declarative flag 7 segment is pre-dropped: len==0 succeeds, len>0 traps
  ex.initT0FromDecl3(0, 0, 0);
  assertThrows(() => ex.initT0FromDecl3(0, 0, 1), WebAssembly.RuntimeError, "declarative flag 7 table.init traps");

  // Undeclared function in ref.func MUST fail validation
  {
    const bad = createBuilder();
    const sF = bad.addType([], [kWasmFuncRef]);
    const sV = bad.addType([], []);
    const fSecret = bad.addFunc(sV, [], []);
    const fUse = bad.addFunc(sF, [], [kExprRefFunc, fSecret]);
    bad.addExport("use", kExtFunc, fUse);
    assertInvalid(bad.toBytes(), "undeclared ref.func");
  }

  // Function referenced ONLY by start section is NOT declared (Wasm 2.0 spec)
  {
    const bad = createBuilder();
    const sF = bad.addType([], [kWasmFuncRef]);
    const sV = bad.addType([], []);
    const fStart = bad.addFunc(sV, [], []);
    const fUse = bad.addFunc(sF, [], [kExprRefFunc, fStart]);
    bad.setStart(fStart);
    bad.addExport("use", kExtFunc, fUse);
    assertInvalid(bad.toBytes(), "start-only function is NOT declared for ref.func");
  }
})();

// ============================================================================
// 4. Typed select (0x1C) & untyped select (0x1B) validation
// ============================================================================
(function testTypedSelect() {
  const b = createBuilder();
  const sEEI_E = b.addType([kWasmExternRef, kWasmExternRef, kWasmI32], [kWasmExternRef]);
  const sFFI_F = b.addType([kWasmFuncRef, kWasmFuncRef, kWasmI32], [kWasmFuncRef]);
  const sIII_I = b.addType([kWasmI32, kWasmI32, kWasmI32], [kWasmI32]);
  const sV_E = b.addType([], [kWasmExternRef]);

  const fSelExt = b.addFunc(sEEI_E, [], [
    kExprLocalGet, 0, kExprLocalGet, 1, kExprLocalGet, 2,
    kExprTypedSelect, 1, kWasmExternRef
  ]);
  const fSelFn = b.addFunc(sFFI_F, [], [
    kExprLocalGet, 0, kExprLocalGet, 1, kExprLocalGet, 2,
    kExprTypedSelect, 1, kWasmFuncRef
  ]);
  const fSelI32 = b.addFunc(sIII_I, [], [
    kExprLocalGet, 0, kExprLocalGet, 1, kExprLocalGet, 2,
    kExprTypedSelect, 1, kWasmI32
  ]);
  // Polymorphic unreachable followed by typed select pins output type to externref
  const fUnreachSel = b.addFunc(sV_E, [], [
    kExprUnreachable,
    kExprTypedSelect, 1, kWasmExternRef
  ]);

  b.addExport("selExt", kExtFunc, fSelExt);
  b.addExport("selFn", kExtFunc, fSelFn);
  b.addExport("selI32", kExtFunc, fSelI32);
  b.addExport("unreachSel", kExtFunc, fUnreachSel);

  const inst = instantiate(b.toBytes());
  const ex = inst.exports;
  const a = { n: 1 }, c = { n: 2 };
  for (let i = 0; i < 30; i++) {
    assertEq(ex.selExt(a, c, 1), a, "selExt true");
    assertEq(ex.selExt(a, c, 0), c, "selExt false");
    assertEq(ex.selExt(undefined, null, 1), undefined, "selExt undef vs null (true)");
    assertEq(ex.selExt(undefined, null, 0), null, "selExt undef vs null (false)");
    assertEq(ex.selFn(ex.selExt, ex.selFn, 1), ex.selExt, "selFn true");
    assertEq(ex.selFn(ex.selExt, ex.selFn, 0), ex.selFn, "selFn false");
    assertEq(ex.selFn(null, ex.selFn, 1), null, "selFn null true");
    assertEq(ex.selI32(11, 22, 1), 11, "selI32 true");
    assertEq(ex.selI32(11, 22, 0), 22, "selI32 false");
  }
  assertThrows(() => ex.unreachSel(), WebAssembly.RuntimeError, "unreachSel traps");

  // Untyped select (0x1B) on externref or funcref MUST fail validation
  {
    const bad = createBuilder();
    const s = bad.addType([kWasmExternRef, kWasmExternRef, kWasmI32], [kWasmExternRef]);
    bad.addFunc(s, [], [kExprLocalGet, 0, kExprLocalGet, 1, kExprLocalGet, 2, kExprSelect]);
    assertInvalid(bad.toBytes(), "untyped select on externref");
  }
  {
    const bad = createBuilder();
    const s = bad.addType([kWasmFuncRef, kWasmFuncRef, kWasmI32], [kWasmFuncRef]);
    bad.addFunc(s, [], [kExprLocalGet, 0, kExprLocalGet, 1, kExprLocalGet, 2, kExprSelect]);
    assertInvalid(bad.toBytes(), "untyped select on funcref");
  }
  // Typed select with arity != 1 MUST fail
  {
    const bad = createBuilder();
    const s = bad.addType([kWasmI32, kWasmI32, kWasmI32], [kWasmI32]);
    bad.addFunc(s, [], [kExprLocalGet, 0, kExprLocalGet, 1, kExprLocalGet, 2, kExprTypedSelect, 0]);
    assertInvalid(bad.toBytes(), "typed select arity 0");
  }
  {
    const bad = createBuilder();
    const s = bad.addType([kWasmI32, kWasmI32, kWasmI32], [kWasmI32]);
    bad.addFunc(s, [], [kExprLocalGet, 0, kExprLocalGet, 1, kExprLocalGet, 2, kExprTypedSelect, 2, kWasmI32, kWasmI32]);
    assertInvalid(bad.toBytes(), "typed select arity 2");
  }
  // Typed select with mismatched operand type MUST fail
  {
    const bad = createBuilder();
    const s = bad.addType([kWasmExternRef, kWasmFuncRef, kWasmI32], [kWasmExternRef]);
    bad.addFunc(s, [], [kExprLocalGet, 0, kExprLocalGet, 1, kExprLocalGet, 2, kExprTypedSelect, 1, kWasmExternRef]);
    assertInvalid(bad.toBytes(), "typed select funcref vs externref mismatch");
  }
})();

// ============================================================================
// 5. WebAssembly.Table JS API (anyfunc/funcref/externref, init/grow/set, reentrancy)
// ============================================================================
(function testTableJsApi() {
  // Build a helper module exporting a wasm function
  const bm = createBuilder();
  const sV_I = bm.addType([], [kWasmI32]);
  const f1 = bm.addFunc(sV_I, [], [kExprI32Const, ...sleb(42)]);
  const f2 = bm.addFunc(sV_I, [], [kExprI32Const, ...sleb(99)]);
  bm.addExport("f1", kExtFunc, f1);
  bm.addExport("f2", kExtFunc, f2);
  const helper = instantiate(bm.toBytes()).exports;

  // "anyfunc" defaults & 2nd arg; spec does not accept "funcref" descriptor strings
  assertThrows(() => new WebAssembly.Table({ element: "funcref", initial: 1 }), TypeError, "funcref descriptor rejected");
  const tf1 = new WebAssembly.Table({ element: "anyfunc", initial: 2, maximum: 5 });
  assertEq(tf1.length, 2, "tf1.length");
  assertEq(tf1.get(0), null, "tf1 default null");
  assertEq(tf1.get(1), null, "tf1 default null");

  const tf2 = new WebAssembly.Table({ element: "anyfunc", initial: 2, maximum: 5 }, helper.f1);
  assertEq(tf2.get(0), helper.f1, "tf2 ctor init[0]");
  assertEq(tf2.get(1), helper.f1, "tf2 ctor init[1]");

  // Ctor 2nd arg undefined on anyfunc defaults to null
  const tf3 = new WebAssembly.Table({ element: "anyfunc", initial: 1 }, undefined);
  assertEq(tf3.get(0), null, "anyfunc ctor undefined defaults to null");
  assertThrows(() => new WebAssembly.Table({ element: "anyfunc", initial: 1 }, () => 1), TypeError, "anyfunc ctor invalid value");

  // grow(delta) vs grow(delta, value) on funcref
  assertEq(tf2.grow(1), 2, "tf2.grow(1) 1-arg");
  assertEq(tf2.get(2), null, "tf2.grow(1) fills null");
  assertEq(tf2.grow(1, helper.f2), 3, "tf2.grow(1, f2)");
  assertEq(tf2.get(3), helper.f2, "tf2.grow(1, f2) fills f2");
  assertThrows(() => tf2.grow(1, undefined), TypeError, "funcref grow explicit undefined throws TypeError");
  assertThrows(() => tf2.grow(1, {}), TypeError, "funcref grow invalid value throws TypeError");

  // set(idx) vs set(idx, value) on funcref
  tf2.set(0);
  assertEq(tf2.get(0), null, "funcref 1-arg set resets to null");
  tf2.set(0, helper.f2);
  assertEq(tf2.get(0), helper.f2, "funcref 2-arg set");
  assertThrows(() => tf2.set(0, undefined), TypeError, "funcref set explicit undefined throws TypeError");
  assertThrows(() => tf2.set(0, {}), TypeError, "funcref set invalid value throws TypeError");

  // "externref" defaults & 2nd arg
  const te1 = new WebAssembly.Table({ element: "externref", initial: 2, maximum: 6 });
  assertEq(te1.get(0), undefined, "JS-created externref table defaults to undefined");
  assertEq(te1.get(1), undefined, "JS-created externref table defaults to undefined");

  const initObj = { x: 1 };
  const te2 = new WebAssembly.Table({ element: "externref", initial: 2, maximum: 6 }, initObj);
  assertEq(te2.get(0), initObj, "externref ctor init[0]");
  assertEq(te2.get(1), initObj, "externref ctor init[1]");

  assertEq(te2.grow(1), 2, "te2.grow(1)");
  assertEq(te2.get(2), undefined, "externref 1-arg grow fills undefined");
  assertEq(te2.grow(1, null), 3, "te2.grow(1, null)");
  assertEq(te2.get(3), null, "externref grow(1, null) fills null");
  assertEq(te2.grow(1, "hi"), 4, "te2.grow(1, 'hi')");
  assertEq(te2.get(4), "hi", "externref grow fills 'hi'");

  te2.set(0);
  assertEq(te2.get(0), undefined, "externref 1-arg set resets to undefined");
  te2.set(0, null);
  assertEq(te2.get(0), null, "externref set(0, null)");

  // Verify JS-created externref table imported into WASM sees undefined as non-null!
  {
    const bi = createBuilder();
    bi.addImportTable("env", "t", kWasmExternRef, 2, 6);
    const sI_I = bi.addType([kWasmI32], [kWasmI32]);
    const fCheckNull = bi.addFunc(sI_I, [], [kExprLocalGet, 0, kExprTableGet, 0, kExprRefIsNull]);
    bi.addExport("checkNull", kExtFunc, fCheckNull);
    const ii = instantiate(bi.toBytes(), { env: { t: te2 } });
    assertEq(ii.exports.checkNull(0), 1, "te2[0] == null -> ref.is_null == 1");
    assertEq(ii.exports.checkNull(2), 0, "te2[2] == undefined -> ref.is_null == 0");
    assertEq(ii.exports.checkNull(3), 1, "te2[3] == null -> ref.is_null == 1");
    assertEq(ii.exports.checkNull(4), 0, "te2[4] == 'hi' -> ref.is_null == 0");

    // Importing funcref table into externref import slot -> LinkError
    assertThrows(() => instantiate(bi.toBytes(), { env: { t: tf1 } }), WebAssembly.LinkError, "funcref table into externref import");
  }
  {
    const bi = createBuilder();
    bi.addImportTable("env", "t", kWasmFuncRef, 2, 6);
    assertThrows(() => instantiate(bi.toBytes(), { env: { t: te2 } }), WebAssembly.LinkError, "externref table into funcref import");
  }

  // Reentrant valueOf during Table.prototype.grow and Table.prototype.set
  {
    const tr = new WebAssembly.Table({ element: "externref", initial: 1, maximum: 5 });
    const reentVal = { tag: "reentrant" };
    // Inside delta.valueOf(), grow the table by 2 (1 -> 3). Then outer grow(1) should grow 3 -> 4 and return 3!
    const oldLen = tr.grow({
      valueOf() {
        tr.grow(2, "inner");
        return 1;
      }
    }, reentVal);
    assertEq(oldLen, 3, "reentrant grow saw updated length 3");
    assertEq(tr.length, 4, "reentrant grow final length 4");
    assertEq(tr.get(1), "inner", "inner grow slot 1");
    assertEq(tr.get(2), "inner", "inner grow slot 2");
    assertEq(tr.get(3), reentVal, "outer grow slot 3");

    // Inside set(indexObj, val), grow table from 4 -> 5 during index coercion so index 4 becomes valid!
    tr.set({
      valueOf() {
        tr.grow(1, "pre");
        return 4;
      }
    }, "post");
    assertEq(tr.length, 5, "reentrant set grew to 5");
    assertEq(tr.get(4), "post", "reentrant set wrote slot 4");
  }
})();

// ============================================================================
// 6. WebAssembly.Global (funcref/anyfunc/externref), live sharing, internal globals
// ============================================================================
(function testRefGlobals() {
  const bh = createBuilder();
  const sV_I = bh.addType([], [kWasmI32]);
  const fA = bh.addFunc(sV_I, [], [kExprI32Const, ...sleb(55)]);
  const fB = bh.addFunc(sV_I, [], [kExprI32Const, ...sleb(66)]);
  bh.addExport("fA", kExtFunc, fA);
  bh.addExport("fB", kExtFunc, fB);
  const helpers = instantiate(bh.toBytes()).exports;

  // JS API: externref & anyfunc (spec rejects "funcref" descriptor strings)
  const gExtDef = new WebAssembly.Global({ value: "externref", mutable: true });
  assertEq(gExtDef.value, undefined, "Global externref default is undefined");
  assertThrows(() => new WebAssembly.Global({ value: "funcref", mutable: true }), TypeError, "Global funcref descriptor rejected");
  const gFnDef = new WebAssembly.Global({ value: "anyfunc", mutable: true });
  assertEq(gFnDef.value, null, "Global anyfunc default is null");
  const gAnyDef = new WebAssembly.Global({ value: "anyfunc", mutable: false });
  assertEq(gAnyDef.value, null, "Global anyfunc default is null");

  assertThrows(() => new WebAssembly.Global({ value: "anyfunc" }, undefined), TypeError, "Global anyfunc explicit undefined");
  assertThrows(() => new WebAssembly.Global({ value: "anyfunc" }, () => 0), TypeError, "Global anyfunc JS func");
  assertThrows(() => { gFnDef.value = undefined; }, TypeError, "Global funcref setter undefined");
  assertThrows(() => { gFnDef.value = {}; }, TypeError, "Global funcref setter obj");
  assertThrows(() => { gAnyDef.value = null; }, TypeError, "immutable funcref global setter");

  const gExtImmut = new WebAssembly.Global({ value: "externref", mutable: false }, { imm: true });
  assertThrows(() => { gExtImmut.value = null; }, TypeError, "immutable externref global setter");

  gFnDef.value = helpers.fA;
  assertEq(gFnDef.value, helpers.fA, "gFnDef.value == fA");

  // Module with:
  //   g0: imported mutable externref Global
  //   g1: imported mutable funcref Global
  //   g2: imported immutable externref (plain JS value)
  //   g3: imported immutable funcref (plain JS value)
  //   g4: internal mutable externref (default ref.null)
  //   g5: internal mutable funcref (init ref.func fLocal)
  //   g6: exported mutable externref (default ref.null)
  const b = createBuilder();
  const g0 = b.addImportGlobal("env", "mutExt", kWasmExternRef, true);
  const g1 = b.addImportGlobal("env", "mutFn", kWasmFuncRef, true);
  const g2 = b.addImportGlobal("env", "immExt", kWasmExternRef, false);
  const g3 = b.addImportGlobal("env", "immFn", kWasmFuncRef, false);

  const sV_I2 = b.addType([], [kWasmI32]);
  const fLocal = b.addFunc(sV_I2, [], [kExprI32Const, ...sleb(88)]);
  const g4 = b.addGlobal(kWasmExternRef, true, [kExprRefNull, kWasmExternRef]);
  const g5 = b.addGlobal(kWasmFuncRef, true, [kExprRefFunc, fLocal]);
  const g6 = b.addGlobal(kWasmExternRef, true, [kExprRefNull, kWasmExternRef]);

  const sV_E = b.addType([], [kWasmExternRef]);
  const sE_V = b.addType([kWasmExternRef], []);
  const sV_F = b.addType([], [kWasmFuncRef]);
  const sF_V = b.addType([kWasmFuncRef], []);

  b.addExport("getMutExt", kExtFunc, b.addFunc(sV_E, [], [kExprGlobalGet, g0]));
  b.addExport("setMutExt", kExtFunc, b.addFunc(sE_V, [], [kExprLocalGet, 0, kExprGlobalSet, g0]));
  b.addExport("getMutFn", kExtFunc, b.addFunc(sV_F, [], [kExprGlobalGet, g1]));
  b.addExport("setMutFn", kExtFunc, b.addFunc(sF_V, [], [kExprLocalGet, 0, kExprGlobalSet, g1]));
  b.addExport("getImmExt", kExtFunc, b.addFunc(sV_E, [], [kExprGlobalGet, g2]));
  b.addExport("isNullImmExt", kExtFunc, b.addFunc(sV_I2, [], [kExprGlobalGet, g2, kExprRefIsNull]));
  b.addExport("getImmFn", kExtFunc, b.addFunc(sV_F, [], [kExprGlobalGet, g3]));
  b.addExport("getIntExt", kExtFunc, b.addFunc(sV_E, [], [kExprGlobalGet, g4]));
  b.addExport("setIntExt", kExtFunc, b.addFunc(sE_V, [], [kExprLocalGet, 0, kExprGlobalSet, g4]));
  b.addExport("getIntFn", kExtFunc, b.addFunc(sV_F, [], [kExprGlobalGet, g5]));
  b.addExport("setIntFn", kExtFunc, b.addFunc(sF_V, [], [kExprLocalGet, 0, kExprGlobalSet, g5]));
  b.addExport("expExt", kExtGlobal, g6);
  b.addExport("fLocal", kExtFunc, fLocal);

  const bytes = b.toBytes();
  const inst = instantiate(bytes, {
    env: {
      mutExt: gExtDef,
      mutFn: gFnDef,
      immExt: undefined,
      immFn: helpers.fB
    }
  });
  const ex = inst.exports;

  // Verify initial values + live JS<->WASM sharing across interpreter & JIT
  assertEq(ex.getImmExt(), undefined, "plain JS undefined global");
  assertEq(ex.isNullImmExt(), 0, "plain JS undefined global is non-null");
  assertEq(ex.getImmFn(), helpers.fB, "plain JS funcref global");
  assertEq(ex.getIntExt(), null, "internal externref global default null");
  assertEq(ex.getIntFn(), ex.fLocal, "internal funcref global init ref.func");
  assertEq(ex.expExt.value, null, "exported wasm externref global default null");

  for (let i = 0; i < 30; i++) {
    const o1 = { step: i, kind: "ext" };
    const o2 = { step: i, kind: "int" };
    ex.setMutExt(o1);
    assertEq(gExtDef.value, o1, "WASM->JS mutExt live");
    assertEq(ex.getMutExt(), o1, "WASM getMutExt");
    gExtDef.value = o2;
    assertEq(ex.getMutExt(), o2, "JS->WASM mutExt live");

    ex.setMutFn(helpers.fB);
    assertEq(gFnDef.value, helpers.fB, "WASM->JS mutFn live");
    gFnDef.value = helpers.fA;
    assertEq(ex.getMutFn(), helpers.fA, "JS->WASM mutFn live");

    ex.setIntExt(o1);
    assertEq(ex.getIntExt(), o1, "internal externref global get/set");
    ex.setIntFn(i % 2 === 0 ? null : helpers.fB);
    assertEq(ex.getIntFn(), i % 2 === 0 ? null : helpers.fB, "internal funcref global get/set");
  }

  // Invalid plain JS value for immutable funcref global import -> LinkError
  assertThrows(() => instantiate(bytes, {
    env: { mutExt: gExtDef, mutFn: gFnDef, immExt: null, immFn: () => 1 }
  }), WebAssembly.LinkError, "invalid plain JS funcref global import throws LinkError");

  // Type mismatch on mutable Global import -> LinkError
  assertThrows(() => instantiate(bytes, {
    env: { mutExt: gFnDef, mutFn: gFnDef, immExt: null, immFn: null }
  }), WebAssembly.LinkError, "funcref Global into externref Global import throws LinkError");
})();

// ============================================================================
// 7. W2.3a Multi-value & W2.7a Tail-call interop (including >64-arg overflow!)
// ============================================================================
(function testMultiValueAndTailCalls() {
  // 7a. Multi-value returning (externref, i32, funcref, externref) + JS import unpacking
  {
    const b = createBuilder();
    const sMV = b.addType([kWasmExternRef, kWasmI32, kWasmFuncRef, kWasmExternRef],
                          [kWasmExternRef, kWasmI32, kWasmFuncRef, kWasmExternRef]);
    const fImpMV = b.addImportFunc("env", "mv", sMV);
    const fSwap = b.addFunc(sMV, [], [
      kExprLocalGet, 3,
      kExprLocalGet, 1, kExprI32Const, 1, kExprI32Add,
      kExprLocalGet, 2,
      kExprLocalGet, 0
    ]);
    const fWrapInternal = b.addFunc(sMV, [], [
      kExprLocalGet, 0, kExprLocalGet, 1, kExprLocalGet, 2, kExprLocalGet, 3,
      kExprCall, fSwap
    ]);
    const fWrapJs = b.addFunc(sMV, [], [
      kExprLocalGet, 0, kExprLocalGet, 1, kExprLocalGet, 2, kExprLocalGet, 3,
      kExprCall, fImpMV
    ]);
    b.addExport("swap", kExtFunc, fSwap);
    b.addExport("wrapInternal", kExtFunc, fWrapInternal);
    b.addExport("wrapJs", kExtFunc, fWrapJs);

    const inst = instantiate(b.toBytes(), {
      env: {
        mv(a, n, f, b2) { return [b2, n + 10, f, a]; }
      }
    });
    const ex = inst.exports;
    const x = { k: "x" }, y = { k: "y" };
    for (let i = 0; i < 20; i++) {
      const r1 = ex.wrapInternal(x, 7, ex.swap, undefined);
      assertEq(r1.length, 4, "mv internal len");
      assertEq(r1[0], undefined, "mv internal [0]");
      assertEq(r1[1], 8, "mv internal [1]");
      assertEq(r1[2], ex.swap, "mv internal [2]");
      assertEq(r1[3], x, "mv internal [3]");

      const r2 = ex.wrapJs(null, 5, ex.wrapJs, y);
      assertEq(r2.length, 4, "mv js len");
      assertEq(r2[0], y, "mv js [0]");
      assertEq(r2[1], 15, "mv js [1]");
      assertEq(r2[2], ex.wrapJs, "mv js [2]");
      assertEq(r2[3], null, "mv js [3]");
    }
  }

  // 7b. O(1) tail calls (return_call & return_call_indirect on table 1!) with externref + funcref
  {
    const b = createBuilder();
    const sTC = b.addType([kWasmI32, kWasmExternRef, kWasmFuncRef], [kWasmExternRef]);
    b.addTable(kWasmExternRef, 1); // table 0 (externref!)
    b.addTable(kWasmFuncRef, 2);   // table 1 (funcref!)

    const fLoop = b.addFunc(sTC, [], [
      kExprLocalGet, 0,
      kExprI32Eqz,
      kExprIf, kWasmExternRef,
        kExprLocalGet, 1,
      kExprElse,
        kExprLocalGet, 0, kExprI32Const, 1, kExprI32Sub,
        kExprLocalGet, 1,
        kExprLocalGet, 2,
        kExprI32Const, 1, // table 1 slot 1 -> fStepIndirect
        kExprReturnCallIndirect, sTC, 1,
      kExprEnd
    ]);
    const fStepIndirect = b.addFunc(sTC, [], [
      kExprLocalGet, 0,
      kExprI32Eqz,
      kExprIf, kWasmExternRef,
        kExprLocalGet, 1,
      kExprElse,
        kExprLocalGet, 0, kExprI32Const, 1, kExprI32Sub,
        kExprLocalGet, 1,
        kExprLocalGet, 2,
        kExprReturnCall, fLoop,
      kExprEnd
    ]);

    b.addElemActiveTableIndices(1, [kExprI32Const, 0], [fLoop, fStepIndirect]);
    b.addExport("tc", kExtFunc, fLoop);

    const inst = instantiate(b.toBytes());
    const payload = { deep: true };
    // 20,000 mutual tail calls alternating return_call_indirect(table 1) & return_call
    assertEq(inst.exports.tc(20000, payload, inst.exports.tc), payload, "20k tail calls preserving externref");
    assertEq(inst.exports.tc(2000, undefined, null), undefined, "2k tail calls preserving undefined");
  }

  // 7c. >64-arg tail call overflow with 70 externref args (exercises Field(Var) Recycler overflow buffer!)
  {
    const N = 70;
    const b = createBuilder();
    const params = [kWasmI32];
    for (let i = 0; i < N; i++) params.push(kWasmExternRef);
    const sBig = b.addType(params, [kWasmExternRef]);

    // Rotate the 70 externref args by 1 each iteration for `count` iterations, return arg[1]
    const body = [
      kExprLocalGet, 0,
      kExprI32Eqz,
      kExprIf, kWasmExternRef,
        kExprLocalGet, 1,
      kExprElse,
        kExprLocalGet, 0, kExprI32Const, 1, kExprI32Sub
    ];
    for (let i = 1; i < N; i++) {
      body.push(kExprLocalGet, ...uleb(i + 1));
    }
    body.push(kExprLocalGet, 1); // wrap first ref to last
    body.push(kExprReturnCall, 0);
    body.push(kExprEnd);

    const fRot = b.addFunc(sBig, [], body);
    b.addExport("rot", kExtFunc, fRot);

    const inst = instantiate(b.toBytes());
    const refs = [];
    for (let i = 0; i < N; i++) refs.push({ idx: i });
    // After 700 + 13 = 713 rotations, index 13 lands at position 0!
    const res = inst.exports.rot(713, ...refs);
    assertEq(res, refs[13], ">64-arg tail call overflow preserved exact externref object");
  }
})();

// ============================================================================
// 8. CrossSite realm marshaling (if WScript.LoadScript is available)
// ============================================================================
(function testCrossSiteExternRef() {
  if (typeof WScript !== "undefined" && typeof WScript.LoadScript === "function") {
    const other = WScript.LoadScript("var crossObj = { realm: 'other', n: 123 };", "samethread");
    const b = createBuilder();
    const sE_E = b.addType([kWasmExternRef], [kWasmExternRef]);
    const sV_E = b.addType([], [kWasmExternRef]);
    const sE_V = b.addType([kWasmExternRef], []);
    b.addTable(kWasmExternRef, 2);
    const g = b.addGlobal(kWasmExternRef, true, [kExprRefNull, kWasmExternRef]);
    b.addExport("id", kExtFunc, b.addFunc(sE_E, [], [kExprLocalGet, 0]));
    b.addExport("put", kExtFunc, b.addFunc(sE_V, [], [
      kExprI32Const, 0, kExprLocalGet, 0, kExprTableSet, 0,
      kExprLocalGet, 0, kExprGlobalSet, g
    ]));
    b.addExport("getT", kExtFunc, b.addFunc(sV_E, [], [kExprI32Const, 0, kExprTableGet, 0]));
    b.addExport("getG", kExtFunc, b.addFunc(sV_E, [], [kExprGlobalGet, g]));

    const inst = instantiate(b.toBytes());
    const r = inst.exports.id(other.crossObj);
    assertEq(r.realm, "other", "CrossSite id.realm");
    assertEq(r.n, 123, "CrossSite id.n");
    inst.exports.put(other.crossObj);
    maybeGC();
    assertEq(inst.exports.getT().n, 123, "CrossSite table.get");
    assertEq(inst.exports.getG().realm, "other", "CrossSite global.get");
  }
})();

// ============================================================================
// 9. Heavy GC & Write-Barrier Stress (Tables, Internal/External Globals, JIT)
// ============================================================================
(function testGcAndWriteBarrierStress() {
  const b = createBuilder();
  const gExt = b.addImportGlobal("env", "g", kWasmExternRef, true);
  const gInt = b.addGlobal(kWasmExternRef, true, [kExprRefNull, kWasmExternRef]);
  b.addTable(kWasmExternRef, 16, 2048);

  const sIE_V = b.addType([kWasmI32, kWasmExternRef], []);
  const sI_E = b.addType([kWasmI32], [kWasmExternRef]);
  const sEI_I = b.addType([kWasmExternRef, kWasmI32], [kWasmI32]);
  const sIEI_V = b.addType([kWasmI32, kWasmExternRef, kWasmI32], []);
  const sIII_V = b.addType([kWasmI32, kWasmI32, kWasmI32], []);
  const sE_V = b.addType([kWasmExternRef], []);
  const sV_E = b.addType([], [kWasmExternRef]);

  b.addExport("tset", kExtFunc, b.addFunc(sIE_V, [], [kExprLocalGet, 0, kExprLocalGet, 1, kExprTableSet, 0]));
  b.addExport("tget", kExtFunc, b.addFunc(sI_E, [], [kExprLocalGet, 0, kExprTableGet, 0]));
  b.addExport("tgrow", kExtFunc, b.addFunc(sEI_I, [], [kExprLocalGet, 0, kExprLocalGet, 1, kPrefixNumeric, kSubTableGrow, 0]));
  b.addExport("tfill", kExtFunc, b.addFunc(sIEI_V, [], [kExprLocalGet, 0, kExprLocalGet, 1, kExprLocalGet, 2, kPrefixNumeric, kSubTableFill, 0]));
  b.addExport("tcopy", kExtFunc, b.addFunc(sIII_V, [], [kExprLocalGet, 0, kExprLocalGet, 1, kExprLocalGet, 2, kPrefixNumeric, kSubTableCopy, 0, 0]));
  b.addExport("gsetExt", kExtFunc, b.addFunc(sE_V, [], [kExprLocalGet, 0, kExprGlobalSet, gExt]));
  b.addExport("ggetExt", kExtFunc, b.addFunc(sV_E, [], [kExprGlobalGet, gExt]));
  b.addExport("gsetInt", kExtFunc, b.addFunc(sE_V, [], [kExprLocalGet, 0, kExprGlobalSet, gInt]));
  b.addExport("ggetInt", kExtFunc, b.addFunc(sV_E, [], [kExprGlobalGet, gInt]));

  const gObj = new WebAssembly.Global({ value: "externref", mutable: true });
  const inst = instantiate(b.toBytes(), { env: { g: gObj } });
  const ex = inst.exports;

  // Promote table & globals to old generation first, then store freshly allocated nursery objects!
  maybeGC();
  maybeGC();

  // Grow table repeatedly across multiple reallocations while storing fresh objects with NO JS roots!
  for (let round = 0; round < 8; round++) {
    const base = round * 64;
    if (base + 64 > 16) {
      assert(ex.tgrow({ seed: round, tag: "grow" }, 64) >= 0, "stress grow");
    }
    for (let i = 0; i < 64; i++) {
      // Fresh unrooted object stored ONLY inside WASM table / globals!
      ex.tset(base + i, { id: base + i, str: "obj_" + (base + i) });
    }
    ex.gsetExt({ kind: "extGlobal", round: round });
    ex.gsetInt({ kind: "intGlobal", round: round });

    // Churn nursery garbage + force GC
    let junk = [];
    for (let j = 0; j < 200; j++) junk.push({ j: j, s: "junk_" + j });
    junk = null;
    maybeGC();

    // Verify every stored object survived GC intact!
    for (let i = 0; i < 64; i++) {
      const o = ex.tget(base + i);
      assertEq(o.id, base + i, "survived table object id");
      assertEq(o.str, "obj_" + (base + i), "survived table object str");
    }
    assertEq(ex.ggetExt().round, round, "survived external global");
    assertEq(ex.ggetInt().round, round, "survived internal global");
  }

  // Test table.fill & table.copy write barriers with fresh objects
  ex.tfill(0, { filled: 999 }, 32);
  ex.tcopy(32, 0, 32);
  maybeGC();
  for (let i = 0; i < 64; i++) {
    assertEq(ex.tget(i).filled, 999, "survived fill+copy object");
  }
})();

// ============================================================================
// 9b. Loop-body JIT with live externref & funcref locals + table/global ops
// ============================================================================
(function testLoopBodyJitWithRefs() {
  const b = createBuilder();
  const gExt = b.addGlobal(kWasmExternRef, true, [kExprRefNull, kWasmExternRef]);
  b.addTable(kWasmExternRef, 4, 8);
  const sEEI_E = b.addType([kWasmExternRef, kWasmExternRef, kWasmI32], [kWasmExternRef]);
  // Loop `n` times, alternating local `cur` via typed select, writing/reading
  // table slot 0 & internal global gExt, and counting non-null iterations.
  const fLoop = b.addFunc(sEEI_E, [[1, kWasmExternRef], [1, kWasmI32]], [
    // local 3 = cur (starts null), local 4 = i (starts 0)
    kExprLocalGet, 0,
    kExprLocalSet, 3,
    kExprBlock, kWasmStmt,
      kExprLoop, kWasmStmt,
        kExprLocalGet, 4,
        kExprLocalGet, 2,
        kExprI32LtS,
        kExprI32Eqz,
        kExprIf, kWasmStmt,
          kExprBr, 2,
        kExprEnd,
        // cur = (i & 1) ? b : a (via local 4 - (local 4 >> 1 << 1) or simple select on cur==a)
        kExprI32Const, 0,
        kExprLocalGet, 3,
        kExprTableSet, 0,
        kExprI32Const, 0,
        kExprTableGet, 0,
        kExprGlobalSet, gExt,
        kExprGlobalGet, gExt,
        kExprLocalGet, 1,
        kExprLocalGet, 4,
        kExprI32Eqz,
        kExprTypedSelect, 1, kWasmExternRef,
        kExprLocalSet, 3,
        kExprLocalGet, 4,
        kExprI32Const, 1,
        kExprI32Add,
        kExprLocalSet, 4,
        kExprBr, 0,
      kExprEnd,
    kExprEnd,
    kExprLocalGet, 3
  ]);
  b.addExport("loopRefs", kExtFunc, fLoop);

  const inst = instantiate(b.toBytes());
  const a = { tag: "a" }, bObj = { tag: "b" };
  // First call with 5000 iterations triggers loop-body JIT mid-execution!
  assertEq(inst.exports.loopRefs(a, bObj, 5000), bObj, "loop-body JIT externref result (5000)");
  assertEq(inst.exports.loopRefs(a, bObj, 1), a, "loop-body JIT externref result (1)");
  assertEq(inst.exports.loopRefs(undefined, null, 2000), null, "loop-body JIT externref null (2000)");
  assertEq(inst.exports.loopRefs(undefined, bObj, 0), undefined, "loop-body JIT externref 0 iters");
})();

// ============================================================================
// 10. Additional Negative Validation Tests
// ============================================================================
(function testNegativeValidation() {
  // call_indirect targeting externref table -> CompileError
  {
    const b = createBuilder();
    const s = b.addType([], []);
    b.addTable(kWasmExternRef, 1);
    b.addFunc(s, [], [kExprI32Const, 0, kExprCallIndirect, s, 0]);
    assertInvalid(b.toBytes(), "call_indirect on externref table");
  }
  // return_call_indirect targeting externref table -> CompileError
  {
    const b = createBuilder();
    const s = b.addType([], []);
    b.addTable(kWasmExternRef, 1);
    b.addFunc(s, [], [kExprI32Const, 0, kExprReturnCallIndirect, s, 0]);
    assertInvalid(b.toBytes(), "return_call_indirect on externref table");
  }
  // table.copy between funcref and externref tables -> CompileError
  {
    const b = createBuilder();
    const s = b.addType([], []);
    b.addTable(kWasmFuncRef, 2);
    b.addTable(kWasmExternRef, 2);
    b.addFunc(s, [], [kExprI32Const, 0, kExprI32Const, 0, kExprI32Const, 1, kPrefixNumeric, kSubTableCopy, 0, 1]);
    assertInvalid(b.toBytes(), "table.copy funcref <- externref");
  }
  // table.init externref passive elem into funcref table -> CompileError
  {
    const b = createBuilder();
    const s = b.addType([], []);
    b.addTable(kWasmFuncRef, 2);
    b.addElemPassiveExprs(kWasmExternRef, [[kExprRefNull, kWasmExternRef]]);
    b.addFunc(s, [], [kExprI32Const, 0, kExprI32Const, 0, kExprI32Const, 1, kPrefixNumeric, kSubTableInit, 0, 0]);
    assertInvalid(b.toBytes(), "table.init externref elem -> funcref table");
  }
  // Active elem segment with funcref expr targeting externref table -> CompileError
  {
    const b = createBuilder();
    b.addTable(kWasmExternRef, 2);
    b.addElemActiveTableExprs(0, [kExprI32Const, 0], kWasmFuncRef, [[kExprRefNull, kWasmFuncRef]]);
    assertInvalid(b.toBytes(), "active funcref elem on externref table");
  }
  // OOB tableidx in table.get / table.set / table.size / table.grow / table.fill
  {
    const b = createBuilder();
    const s = b.addType([], [kWasmI32]);
    b.addFunc(s, [], [kPrefixNumeric, kSubTableSize, 0]);
    assertInvalid(b.toBytes(), "table.size with no tables");
  }
  {
    const b = createBuilder();
    const s = b.addType([kWasmI32], [kWasmExternRef]);
    b.addTable(kWasmExternRef, 1);
    b.addFunc(s, [], [kExprLocalGet, 0, kExprTableGet, 1]);
    assertInvalid(b.toBytes(), "table.get OOB tableidx");
  }
  // table.set wrong value type (externref into funcref table)
  {
    const b = createBuilder();
    const s = b.addType([kWasmExternRef], []);
    b.addTable(kWasmFuncRef, 1);
    b.addFunc(s, [], [kExprI32Const, 0, kExprLocalGet, 0, kExprTableSet, 0]);
    assertInvalid(b.toBytes(), "table.set externref into funcref table");
  }
  // table.grow wrong init type (funcref into externref table)
  {
    const b = createBuilder();
    const s = b.addType([], [kWasmI32]);
    b.addTable(kWasmExternRef, 1);
    b.addFunc(s, [], [kExprRefNull, kWasmFuncRef, kExprI32Const, 1, kPrefixNumeric, kSubTableGrow, 0]);
    assertInvalid(b.toBytes(), "table.grow funcref into externref table");
  }
  // ref.null invalid heaptype
  {
    const b = createBuilder();
    const s = b.addType([], [kWasmI32]);
    b.addFunc(s, [], [kExprRefNull, kWasmI32]);
    assertInvalid(b.toBytes(), "ref.null i32 invalid heaptype");
  }
  // ref.is_null on i32
  {
    const b = createBuilder();
    const s = b.addType([], [kWasmI32]);
    b.addFunc(s, [], [kExprI32Const, 0, kExprRefIsNull]);
    assertInvalid(b.toBytes(), "ref.is_null on i32");
  }
  // Invalid elem segment flags >= 8
  {
    const b = createBuilder();
    b.addTable(kWasmFuncRef, 1);
    b.addRawElem([0x08, 0x00, 0x00]);
    assertInvalid(b.toBytes(), "elem segment flag 8");
  }
})();

print("PASS");
}
