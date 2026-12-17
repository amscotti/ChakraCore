//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft Corporation and contributors. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// W7-JIT focused stress test for WASM multi-value JIT tier-up and capture:
// 1. Mixed i32/i64/f32/f64/funcref/externref returns + >8-arg stack overflow + dropped calls
// 2. Mixed scalar + v128 + funcref/externref returns + JS v128-result rejection
// 3. Nested direct + call_indirect multi-value calls + multi-value loop params + 12-result tuple
// 4. JS import iterable unpack (reentrant memory.grow, GC churn, IteratorClose errors)
// 5. Multi-value recursion, stack overflow, and mid-chain trap unwind recovery
// 6. Hot JITted WASM caller invoking interpreted multi-value WASM callees (0, 5, 8 params) via WasmMultiCallInterpreterStub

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

const kWasmStmt = 0x40;
const kWasmI32 = 0x7f;
const kWasmI64 = 0x7e;
const kWasmF32 = 0x7d;
const kWasmF64 = 0x7c;
const kWasmV128 = 0x7b;
const kWasmFuncRef = 0x70;
const kWasmExternRef = 0x6f;
const kFuncType = 0x60;

const kExprLoop = 0x03;
const kExprIf = 0x04;
const kExprEnd = 0x0b;
const kExprBrIf = 0x0d;
const kExprReturn = 0x0f;
const kExprCall = 0x10;
const kExprCallIndirect = 0x11;
const kExprReturnCall = 0x12;
const kExprDrop = 0x1a;
const kExprLocalGet = 0x20;
const kExprLocalSet = 0x21;
const kExprLocalTee = 0x22;
const kExprI32Load = 0x28;
const kExprI32Store = 0x36;
const kExprI32Const = 0x41;
const kExprI64Const = 0x42;
const kExprF32Const = 0x43;
const kExprF64Const = 0x44;
const kExprI32Eq = 0x46;
const kExprI32LeS = 0x4c;
const kExprI32GtS = 0x4a;
const kExprI32Add = 0x6a;
const kExprI32Sub = 0x6b;
const kExprI32Mul = 0x6c;
const kExprI32DivS = 0x6d;
const kExprI64Add = 0x7c;
const kExprF32Add = 0x92;
const kExprF64Add = 0xa0;
const kExprI32WrapI64 = 0xa7;
const kExprI64ExtendI32S = 0xac;
const kExprF64ConvertI32S = 0xb7;
const kExprF64PromoteF32 = 0xbb;
const kExprRefNull = 0xd0;
const kExprRefIsNull = 0xd1;
const kExprRefFunc = 0xd2;
const kSimdPrefix = 0xfd;

function uleb(n) {
  const out = [];
  do {
    let b = n & 0x7f;
    n >>>= 7;
    if (n !== 0) b |= 0x80;
    out.push(b);
  } while (n !== 0);
  return out;
}

function sleb(n) {
  const out = [];
  let more = true;
  while (more) {
    let b = n & 0x7f;
    n >>= 7;
    if ((n === 0 && (b & 0x40) === 0) || (n === -1 && (b & 0x40) !== 0)) {
      more = false;
    } else {
      b |= 0x80;
    }
    out.push(b);
  }
  return out;
}

function f32Bytes(v) {
  const b = new ArrayBuffer(4);
  new DataView(b).setFloat32(0, v, true);
  return Array.from(new Uint8Array(b));
}

function f64Bytes(v) {
  const b = new ArrayBuffer(8);
  new DataView(b).setFloat64(0, v, true);
  return Array.from(new Uint8Array(b));
}

function strBytes(s) {
  const out = uleb(s.length);
  for (let i = 0; i < s.length; i++) out.push(s.charCodeAt(i));
  return out;
}

function section(id, payload) {
  return [id, ...uleb(payload.length), ...payload];
}

function buildStressModule() {
  const types = [];
  function addType(params, results) {
    const idx = types.length;
    types.push([kFuncType, ...uleb(params.length), ...params, ...uleb(results.length), ...results]);
    return idx;
  }

  const tUnpack = addType([kWasmI32], [kWasmI32, kWasmI64, kWasmF32, kWasmF64, kWasmFuncRef, kWasmExternRef]);
  const tGcHook = addType([kWasmExternRef], [kWasmExternRef]);
  const tOther = addType([kWasmI32], [kWasmI32]);
  const tPair = addType([kWasmI32, kWasmI64], [kWasmI64, kWasmI32]);
  const tMix = addType(
    [kWasmI32, kWasmI64, kWasmF32, kWasmF64, kWasmFuncRef, kWasmExternRef],
    [kWasmExternRef, kWasmF64, kWasmI64, kWasmI32, kWasmFuncRef, kWasmF32]
  );
  const tMixDriver = addType(
    [kWasmI32, kWasmI64, kWasmF32, kWasmF64, kWasmExternRef],
    [kWasmExternRef, kWasmF64, kWasmI64, kWasmI32, kWasmFuncRef, kWasmF32]
  );
  const tManyArgs = addType(
    [kWasmI32, kWasmI32, kWasmI32, kWasmI32, kWasmI32, kWasmI32, kWasmI64, kWasmF64, kWasmExternRef],
    [kWasmI32, kWasmI64, kWasmF64, kWasmExternRef]
  );
  const tManyDriver = addType(
    [kWasmI32, kWasmI64, kWasmF64, kWasmExternRef],
    [kWasmI32, kWasmI64, kWasmF64, kWasmExternRef]
  );
  const tWide = addType(
    [kWasmI32],
    [kWasmI32, kWasmI32, kWasmI32, kWasmI64, kWasmF32, kWasmF64, kWasmI32, kWasmExternRef, kWasmFuncRef, kWasmI32, kWasmI64, kWasmF64]
  );
  const tLoop = addType([kWasmI32, kWasmF64], [kWasmI32, kWasmF64]);
  const tNested = addType([kWasmI32, kWasmI32, kWasmExternRef], [kWasmI64, kWasmI32, kWasmF64]);
  const tVecMix = addType([kWasmI32, kWasmF32, kWasmExternRef], [kWasmI32, kWasmV128, kWasmFuncRef, kWasmExternRef, kWasmF64]);
  const tRunVec = addType([kWasmI32, kWasmF32, kWasmExternRef], [kWasmI32, kWasmI32, kWasmExternRef, kWasmF64]);
  const tUnpackDriver = addType([kWasmI32, kWasmI32], [kWasmI32, kWasmI64, kWasmF32, kWasmF64, kWasmFuncRef, kWasmExternRef]);
  const tRecFib = addType([kWasmI32], [kWasmI32, kWasmI64]);
  const tDivZero = addType([kWasmI32], [kWasmI32, kWasmI64]);
  const tInterp0 = addType([], [kWasmI32, kWasmI64]);
  const tInterp5 = addType([kWasmI32, kWasmI64, kWasmF32, kWasmF64, kWasmI32], [kWasmI32, kWasmI64, kWasmF64]);
  const tInterp8 = addType(
    [kWasmI32, kWasmI32, kWasmI32, kWasmI32, kWasmI32, kWasmI32, kWasmI64, kWasmF64],
    [kWasmI32, kWasmI64, kWasmF64]
  );
  const tInterpCaller = addType([kWasmI32, kWasmF64], [kWasmI32, kWasmI64, kWasmF64]);

  // Function indices:
  // 0: import env.unpack (tUnpack)
  // 1: import env.gcHook (tGcHook)
  const fUnpackImp = 0;
  const fGcHookImp = 1;

  const funcTypes = [];
  const bodies = [];
  const exports = [];

  function addFunc(typeIdx, locals, body, exportName) {
    const idx = 2 + funcTypes.length;
    funcTypes.push(typeIdx);
    const localEnc = [];
    localEnc.push(...uleb(locals.length));
    for (const [cnt, ty] of locals) {
      localEnc.push(...uleb(cnt), ty);
    }
    const fullBody = [...localEnc, ...body, kExprEnd];
    bodies.push([...uleb(fullBody.length), ...fullBody]);
    if (exportName) {
      exports.push([...strBytes(exportName), 0x00, ...uleb(idx)]);
    }
    return idx;
  }

  // 2: otherSig
  const fOther = addFunc(tOther, [], [kExprLocalGet, 0, kExprI32Const, 1, kExprI32Add]);
  // 3: leafPair(i32, i64) -> (i64, i32)
  const fLeafPair = addFunc(tPair, [], [
    kExprLocalGet, 1, kExprLocalGet, 0, kExprI64ExtendI32S, kExprI64Add,
    kExprLocalGet, 0, kExprI32Const, 3, kExprI32Mul,
  ]);
  // 4: indirectPair(i32, i64) -> (i64, i32)
  const fIndirectPair = addFunc(tPair, [[1, kWasmI64], [1, kWasmI32]], [
    kExprLocalGet, 0, kExprI32Const, 2, kExprI32Add,
    kExprLocalGet, 1, kExprI64Const, 10, kExprI64Add,
    kExprCall, ...uleb(fLeafPair),
    kExprLocalSet, 3,
    kExprLocalSet, 2,
    kExprLocalGet, 2, ...sleb(100), // wrong opcode if used directly -> use kExprI64Const!
  ].slice(0, -2).concat([
    kExprI64Const, ...sleb(100), kExprI64Add,
    kExprLocalGet, 3, kExprI32Const, 7, kExprI32Add,
  ]));
  // 5: trapDiv(i32, i64) -> (i64, i32)
  const fTrapDiv = addFunc(tPair, [], [
    kExprLocalGet, 1,
    kExprI32Const, 42, kExprLocalGet, 0, kExprI32DivS,
  ]);
  // 6: mixCallee
  const fMixCallee = addFunc(tMix, [], [
    kExprLocalGet, 5, kExprCall, ...uleb(fGcHookImp),
    kExprLocalGet, 3, kExprF64Const, ...f64Bytes(1.25), kExprF64Add,
    kExprLocalGet, 1, kExprI64Const, 5, kExprI64Add,
    kExprLocalGet, 0, kExprI32Const, 11, kExprI32Add,
    kExprLocalGet, 4,
    kExprLocalGet, 2, kExprF32Const, ...f32Bytes(0.5), kExprF32Add,
  ], "mixCallee");
  // 7: mixDriver
  addFunc(tMixDriver, [], [
    kExprLocalGet, 0, kExprLocalGet, 1, kExprCall, ...uleb(fLeafPair),
    kExprDrop, kExprDrop,
    kExprLocalGet, 0, kExprLocalGet, 1, kExprLocalGet, 2, kExprLocalGet, 3,
    kExprRefFunc, ...uleb(fLeafPair),
    kExprLocalGet, 4,
    kExprCall, ...uleb(fMixCallee),
  ], "mixDriver");
  // 8: manyArgs
  const fManyArgs = addFunc(tManyArgs, [], [
    kExprLocalGet, 0, kExprLocalGet, 1, kExprI32Add,
    kExprLocalGet, 2, kExprLocalGet, 3, kExprI32Add,
    kExprLocalGet, 4, kExprLocalGet, 5, kExprI32Add,
    kExprI32Add, kExprI32Add,
    kExprLocalGet, 6, kExprI64Const, ...sleb(99), kExprI64Add,
    kExprLocalGet, 7, kExprF64Const, ...f64Bytes(2.5), kExprF64Add,
    kExprLocalGet, 8,
  ]);
  // 9: manyArgsDriver
  addFunc(tManyDriver, [], [
    kExprLocalGet, 0,
    kExprLocalGet, 0, kExprI32Const, 1, kExprI32Add,
    kExprLocalGet, 0, kExprI32Const, 2, kExprI32Add,
    kExprLocalGet, 0, kExprI32Const, 3, kExprI32Add,
    kExprLocalGet, 0, kExprI32Const, 4, kExprI32Add,
    kExprLocalGet, 0, kExprI32Const, 5, kExprI32Add,
    kExprLocalGet, 1,
    kExprLocalGet, 2,
    kExprLocalGet, 3,
    kExprCall, ...uleb(fManyArgs),
  ], "manyArgsDriver");
  // 10: wideHelper (12 results = 192B buffer)
  const fWideHelper = addFunc(tWide, [], [
    kExprLocalGet, 0,
    kExprLocalGet, 0, kExprI32Const, 1, kExprI32Add,
    kExprLocalGet, 0, kExprI32Const, 2, kExprI32Add,
    kExprLocalGet, 0, kExprI64ExtendI32S,
    kExprLocalGet, 0, 0xb2, // f32.convert_i32_s
    kExprLocalGet, 0, kExprF64ConvertI32S,
    kExprLocalGet, 0, kExprI32Const, 3, kExprI32Add,
    kExprRefNull, kWasmExternRef,
    kExprRefFunc, ...uleb(fIndirectPair),
    kExprLocalGet, 0, kExprI32Const, 4, kExprI32Add,
    kExprLocalGet, 0, kExprI64ExtendI32S, kExprI64Const, ...sleb(1000), kExprI64Add,
    kExprLocalGet, 0, kExprF64ConvertI32S, kExprF64Const, ...f64Bytes(0.25), kExprF64Add,
  ]);
  // 11: nestedChain(p0=n, p1=tableIdx, p2=ext) locals: 3=sumI64, 4=tag, 5=f1, 6=cur, 7=acc
  addFunc(tNested, [[1, kWasmI64], [1, kWasmI32], [1, kWasmF64], [1, kWasmI32], [1, kWasmF64]], [
    kExprLocalGet, 0, kExprCall, ...uleb(fWideHelper),
    kExprLocalSet, 5, // f1
    kExprDrop, kExprDrop, kExprDrop, kExprDrop, // r10, r9, r8, r7
    kExprLocalSet, 4, // tag
    kExprDrop, kExprDrop, // r5, r4
    kExprLocalSet, 3, // sumI64
    kExprDrop, kExprDrop, kExprDrop, // r2, r1, r0
    // call_indirect tPair (p0, sumI64, tableIdx)
    kExprLocalGet, 0, kExprLocalGet, 3, kExprLocalGet, 1,
    kExprCallIndirect, ...uleb(tPair), 0x00,
    kExprLocalGet, 4, kExprI32Add, kExprLocalSet, 4,
    kExprLocalSet, 3,
    // loop tLoop
    kExprLocalGet, 0, kExprLocalGet, 5,
    kExprLoop, ...sleb(tLoop),
      kExprLocalSet, 7,
      kExprLocalTee, 6,
      kExprI32Const, 1, kExprI32Sub,
      kExprLocalGet, 7, kExprLocalGet, 6, kExprF64ConvertI32S, kExprF64Add,
      kExprLocalGet, 6, kExprI32Const, 1, kExprI32GtS,
      kExprBrIf, 0,
    kExprEnd,
    kExprLocalSet, 5,
    kExprLocalGet, 4, kExprI32Add, kExprLocalSet, 4,
    kExprLocalGet, 3, kExprLocalGet, 4, kExprLocalGet, 5,
  ], "nestedChain");
  // 12: vecMix(i32, f32, externref) -> (i32, v128, funcref, externref, f64)
  const fVecMix = addFunc(tVecMix, [], [
    kExprLocalGet, 0, kExprI32Const, 7, kExprI32Add,
    kExprLocalGet, 0, kSimdPrefix, 0x11, // i32x4.splat
    kExprRefFunc, ...uleb(fLeafPair),
    kExprLocalGet, 2,
    kExprLocalGet, 1, kExprF64PromoteF32,
  ], "vecMixExport");
  // 13: runVecMix
  addFunc(tRunVec, [[1, kWasmI32], [1, kWasmV128], [1, kWasmFuncRef], [1, kWasmExternRef], [1, kWasmF64]], [
    kExprLocalGet, 0, kExprLocalGet, 1, kExprLocalGet, 2,
    kExprCall, ...uleb(fVecMix),
    kExprLocalSet, 7,
    kExprLocalSet, 6,
    kExprLocalSet, 5,
    kExprLocalSet, 4,
    kExprLocalSet, 3,
    kExprLocalGet, 3,
    kExprLocalGet, 4, kSimdPrefix, 0x1b, 2, // i32x4.extract_lane 2
    kExprI32Add,
    kExprLocalGet, 5, kExprRefIsNull, kExprI32Const, 0, kExprI32Eq,
    kExprLocalGet, 6,
    kExprLocalGet, 7,
  ], "runVecMix");
  // 14: unpackAndReadMem
  addFunc(tUnpackDriver, [[1, kWasmI32], [1, kWasmI64], [1, kWasmF32], [1, kWasmF64], [1, kWasmFuncRef], [1, kWasmExternRef]], [
    kExprI32Const, 0, kExprLocalGet, 1, kExprI32Store, 0x02, 0x00,
    kExprLocalGet, 0, kExprCall, ...uleb(fUnpackImp),
    kExprLocalSet, 7, kExprLocalSet, 6, kExprLocalSet, 5,
    kExprLocalSet, 4, kExprLocalSet, 3, kExprLocalSet, 2,
    kExprLocalGet, 2,
    kExprI32Const, 0, kExprI32Load, 0x02, 0x00,
    kExprI32Add,
    kExprLocalGet, 3, kExprLocalGet, 4, kExprLocalGet, 5, kExprLocalGet, 6, kExprLocalGet, 7,
  ], "unpackAndReadMem");
  // 15: recFib
  const fRecFib = addFunc(tRecFib, [[1, kWasmI32], [1, kWasmI64]], [
    kExprLocalGet, 0, kExprI32Const, 0, kExprI32LeS,
    kExprIf, kWasmStmt,
      kExprI32Const, 0, kExprI64Const, 1, kExprReturn,
    kExprEnd,
    kExprLocalGet, 0, kExprI32Const, 1, kExprI32Sub,
    kExprCall, ...uleb(15),
    kExprLocalSet, 2,
    kExprLocalSet, 1,
    kExprLocalGet, 2, kExprI32WrapI64,
    kExprLocalGet, 1, kExprI64ExtendI32S, kExprLocalGet, 2, kExprI64Add,
  ], "recFib");
  // 16: divZeroDirect
  addFunc(tDivZero, [], [
    kExprI32Const, ...sleb(100), kExprLocalGet, 0, kExprI32DivS,
    kExprI64Const, ...sleb(77),
  ], "divZeroDirect");
  // 17..22: interpreted multi-value callees (HasTailCall forces interpreter-only)
  const fLeaf0 = addFunc(tInterp0, [], [
    kExprI32Const, ...sleb(41),
    kExprI64Const, ...sleb(1000),
  ]);
  const fInterp0 = addFunc(tInterp0, [], [
    kExprReturnCall, ...uleb(fLeaf0),
  ]);
  const fLeaf5 = addFunc(tInterp5, [], [
    kExprLocalGet, 0, kExprLocalGet, 4, kExprI32Add,
    kExprLocalGet, 1, kExprI64Const, ...sleb(50), kExprI64Add,
    kExprLocalGet, 2, kExprF64PromoteF32, kExprLocalGet, 3, kExprF64Add,
  ]);
  const fInterp5 = addFunc(tInterp5, [], [
    kExprLocalGet, 0, kExprLocalGet, 1, kExprLocalGet, 2, kExprLocalGet, 3, kExprLocalGet, 4,
    kExprReturnCall, ...uleb(fLeaf5),
  ]);
  const fLeaf8 = addFunc(tInterp8, [], [
    kExprLocalGet, 0, kExprLocalGet, 1, kExprI32Add,
    kExprLocalGet, 2, kExprLocalGet, 3, kExprI32Add,
    kExprLocalGet, 4, kExprLocalGet, 5, kExprI32Add,
    kExprI32Add, kExprI32Add,
    kExprLocalGet, 6, kExprI64Const, ...sleb(200), kExprI64Add,
    kExprLocalGet, 7, kExprF64Const, ...f64Bytes(1.5), kExprF64Add,
  ]);
  const fInterp8 = addFunc(tInterp8, [], [
    kExprLocalGet, 0, kExprLocalGet, 1, kExprLocalGet, 2, kExprLocalGet, 3,
    kExprLocalGet, 4, kExprLocalGet, 5, kExprLocalGet, 6, kExprLocalGet, 7,
    kExprReturnCall, ...uleb(fLeaf8),
  ]);
  // 23: interpCaller(n, x) -> (9*n + 56, 2*n + 1560, 2*x + 3.25)
  // Locals: 2=r0i, 3=r0l, 4=r5i, 5=r5l, 6=r5d, 7=r8i, 8=r8l, 9=r8d
  addFunc(tInterpCaller, [
    [1, kWasmI32], [1, kWasmI64],
    [1, kWasmI32], [1, kWasmI64], [1, kWasmF64],
    [1, kWasmI32], [1, kWasmI64], [1, kWasmF64],
  ], [
    kExprCall, ...uleb(fInterp0),
    kExprLocalSet, 3,
    kExprLocalSet, 2,
    kExprLocalGet, 0,
    kExprLocalGet, 0, kExprI64ExtendI32S, kExprI64Const, ...sleb(10), kExprI64Add,
    kExprF32Const, ...f32Bytes(1.5),
    kExprLocalGet, 1,
    kExprLocalGet, 0, kExprI32Const, 2, kExprI32Mul,
    kExprCall, ...uleb(fInterp5),
    kExprLocalSet, 6,
    kExprLocalSet, 5,
    kExprLocalSet, 4,
    kExprLocalGet, 0,
    kExprLocalGet, 0, kExprI32Const, 1, kExprI32Add,
    kExprLocalGet, 0, kExprI32Const, 2, kExprI32Add,
    kExprLocalGet, 0, kExprI32Const, 3, kExprI32Add,
    kExprLocalGet, 0, kExprI32Const, 4, kExprI32Add,
    kExprLocalGet, 0, kExprI32Const, 5, kExprI32Add,
    kExprLocalGet, 0, kExprI64ExtendI32S, kExprI64Const, ...sleb(300), kExprI64Add,
    kExprLocalGet, 1, kExprF64Const, ...f64Bytes(0.25), kExprF64Add,
    kExprCall, ...uleb(fInterp8),
    kExprLocalSet, 9,
    kExprLocalSet, 8,
    kExprLocalSet, 7,
    kExprLocalGet, 2, kExprLocalGet, 4, kExprI32Add, kExprLocalGet, 7, kExprI32Add,
    kExprLocalGet, 3, kExprLocalGet, 5, kExprI64Add, kExprLocalGet, 8, kExprI64Add,
    kExprLocalGet, 6, kExprLocalGet, 9, kExprF64Add,
  ], "interpCaller");

  exports.push([...strBytes("mem"), 0x02, 0x00]);

  const typePayload = [...uleb(types.length), ...types.flat()];
  const importPayload = [
    2,
    ...strBytes("env"), ...strBytes("unpack"), 0x00, ...uleb(tUnpack),
    ...strBytes("env"), ...strBytes("gcHook"), 0x00, ...uleb(tGcHook),
  ];
  const funcPayload = [...uleb(funcTypes.length), ...funcTypes.flatMap(uleb)];
  const tablePayload = [1, kWasmFuncRef, 0x00, 4]; // table 0, min 4
  const memPayload = [1, 0x01, 1, 8]; // mem 0, min 1, max 8
  const exportPayload = [...uleb(exports.length), ...exports.flat()];
  const elemPayload = [
    2,
    // seg 0: active table 0, offset i32.const 0, func indices [fLeafPair, fIndirectPair, fTrapDiv, fOther]
    0x00, kExprI32Const, 0, kExprEnd, 4, ...uleb(fLeafPair), ...uleb(fIndirectPair), ...uleb(fTrapDiv), ...uleb(fOther),
    // seg 1: declarative (flags=3, elemkind=0x00, vec(funcidx)) for ref.func
    0x03, 0x00, 2, ...uleb(fLeafPair), ...uleb(fIndirectPair),
  ];
  const codePayload = [...uleb(bodies.length), ...bodies.flat()];

  return new Uint8Array([
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00,
    ...section(1, typePayload),
    ...section(2, importPayload),
    ...section(3, funcPayload),
    ...section(4, tablePayload),
    ...section(5, memPayload),
    ...section(7, exportPayload),
    ...section(9, elemPayload),
    ...section(10, codePayload),
  ]);
}

const mod = new WebAssembly.Module(buildStressModule());

let unpackMode = "normal";
let gcCounter = 0;
let objPin = { tag: "alive" };
let instance = null;

const imports = {
  env: {
    gcHook(ext) {
      if ((++gcCounter % 25) === 0 && typeof CollectGarbage === "function") {
        CollectGarbage();
      }
      return ext;
    },
    unpack(arg) {
      if (unpackMode === "grow") {
        let step = 0;
        const fn = instance.exports.mixCallee;
        const retained = { marker: arg };
        return {
          [Symbol.iterator]() {
            return {
              next() {
                step++;
                if (step === 1) return { value: arg + 10, done: false };
                if (step === 2) {
                  if (typeof CollectGarbage === "function") CollectGarbage();
                  return { value: BigInt(arg) + 1000n, done: false };
                }
                if (step === 3) {
                  instance.exports.mem.grow(1);
                  return { value: 2.5, done: false };
                }
                if (step === 4) {
                  if (typeof CollectGarbage === "function") CollectGarbage();
                  return { value: 6.75, done: false };
                }
                if (step === 5) return { value: fn, done: false };
                if (step === 6) return { value: retained, done: false };
                return { value: undefined, done: true };
              }
            };
          }
        };
      }
      if (unpackMode === "short") return [1, 2n];
      if (unpackMode === "long") return [1, 2n, 3.0, 4.0, null, null, 999];
      if (unpackMode === "nonIterable") return 12345;
      if (unpackMode === "badFuncRef") return [1, 2n, 3.0, 4.0, "not-a-funcref", null];
      if (unpackMode === "throwMid") {
        let s = 0;
        return {
          [Symbol.iterator]() {
            return {
              next() {
                if (++s === 3) throw new Error("mid-iter");
                return { value: s === 2 ? 2n : 1, done: false };
              }
            };
          }
        };
      }
      return [arg + 1, BigInt(arg) + 2n, 1.5, 2.25, instance.exports.mixCallee, objPin];
    }
  }
};

instance = new WebAssembly.Instance(mod, imports);
const exp = instance.exports;

for (let i = 0; i < 250; i++) {
  const token = { iter: i };
  const [rExt, rF64, rI64, rI32, rFn, rF32] = exp.mixDriver(i, BigInt(i) * 10n, 1.25, 3.5, token);
  assertEq(rExt, token, "mixDriver externref iter " + i);
  assertEq(rF64, 4.75, "mixDriver f64");
  assertEq(rI64, BigInt(i) * 10n + 5n, "mixDriver i64");
  assertEq(rI32, i + 11, "mixDriver i32");
  assert(typeof rFn === "function", "mixDriver funcref");
  assertEq(rF32, 1.75, "mixDriver f32");

  const [m0, m1, m2, m3] = exp.manyArgsDriver(i, 100n, 1.5, token);
  assertEq(m0, i * 6 + 15, "manyArgs i32");
  assertEq(m1, 199n, "manyArgs i64");
  assertEq(m2, 4.0, "manyArgs f64");
  assertEq(m3, token, "manyArgs externref");

  const [nI64, nI32, nF64] = exp.nestedChain(5, 1, token);
  assertEq(nI64, 122n, "nestedChain i64");
  assertEq(nI32, 36, "nestedChain i32");
  assertEq(nF64, 20.25, "nestedChain f64");

  const [vSum, vHasFn, vExt, vDbl] = exp.runVecMix(i, 2.5, token);
  assertEq(vSum, (i + 7) + i, "runVecMix v128 lane");
  assertEq(vHasFn, 1, "runVecMix funcref non-null");
  assertEq(vExt, token, "runVecMix externref");
  assertEq(vDbl, 2.5, "runVecMix f64");
}

assertThrows(() => exp.vecMixExport(1, 1.0, null), TypeError, "JS v128 multi-ret");

for (let i = 0; i < 150; i++) {
  unpackMode = i === 120 ? "grow" : "normal";
  const [u0, u1, u2, u3, u4, u5] = exp.unpackAndReadMem(i, 777 + i);
  if (i === 120) {
    assertEq(u0, (i + 10) + (777 + i), "unpack grown mem reload");
    assertEq(u1, BigInt(i) + 1000n, "unpack grown i64");
    assertEq(u2, 2.5, "unpack grown f32");
    assertEq(u3, 6.75, "unpack grown f64");
    assertEq(u4, exp.mixCallee, "unpack grown funcref");
    assertEq(u5.marker, i, "unpack grown externref survived GC");
  } else {
    assertEq(u0, (i + 1) + (777 + i), "unpack normal i32");
    assertEq(u1, BigInt(i) + 2n, "unpack normal i64");
    assertEq(u2, 1.5, "unpack normal f32");
    assertEq(u3, 2.25, "unpack normal f64");
    assertEq(u4, exp.mixCallee, "unpack normal funcref");
    assertEq(u5, objPin, "unpack normal externref");
  }
}

unpackMode = "short";
assertThrows(() => exp.unpackAndReadMem(1, 2), TypeError, "unpack short");
unpackMode = "long";
assertThrows(() => exp.unpackAndReadMem(1, 2), TypeError, "unpack long");
unpackMode = "nonIterable";
assertThrows(() => exp.unpackAndReadMem(1, 2), TypeError, "unpack non-iterable");
unpackMode = "badFuncRef";
assertThrows(() => exp.unpackAndReadMem(1, 2), TypeError, "unpack bad funcref");
unpackMode = "throwMid";
assertThrows(() => exp.unpackAndReadMem(1, 2), Error, "unpack user throw");
unpackMode = "normal";

for (let i = 0; i < 200; i++) {
  const [f10, f11] = exp.recFib(10);
  assertEq(f10, 55, "recFib(10).0");
  assertEq(f11, 89n, "recFib(10).1");
}

assertThrows(() => exp.divZeroDirect(0), WebAssembly.RuntimeError, "direct div0");
assertThrows(() => exp.nestedChain(0, 2, null), WebAssembly.RuntimeError, "indirect div0");
assertThrows(() => exp.nestedChain(0, 3, null), WebAssembly.RuntimeError, "indirect sig mismatch");
const soErr = assertThrows(() => exp.recFib(200000), Error, "deep multi-value recursion");
assert(/stack/i.test(soErr.message), "deep multi-value recursion message: " + soErr.message);

const [postF, postFNext] = exp.recFib(12);
assertEq(postF, 144, "post-overflow recFib(12).0");
assertEq(postFNext, 233n, "post-overflow recFib(12).1");
const [okI, okL] = exp.divZeroDirect(5);
assertEq(okI, 20, "post-trap divZeroDirect.0");
assertEq(okL, 77n, "post-trap divZeroDirect.1");

for (let i = 0; i < 250; i++) {
  const [ic0, ic1, ic2] = exp.interpCaller(i, i * 0.5);
  assertEq(ic0, 9 * i + 56, "interpCaller i32 iter " + i);
  assertEq(ic1, 2n * BigInt(i) + 1560n, "interpCaller i64 iter " + i);
  assertEq(ic2, i + 3.25, "interpCaller f64 iter " + i);
}

if (typeof CollectGarbage === "function") CollectGarbage();
print("PASS");
