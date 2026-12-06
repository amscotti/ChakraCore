//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft Corporation and contributors. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// Focused tests for W2.7a: WebAssembly tail calls (0x12 return_call,
// 0x13 return_call_indirect) with O(1)-stack interpreter trampoline,
// multi-value tail calls (W2.3a), >64-slot Recycler overflow buffer,
// cross-module & JS import tail calls, JIT/loop-body gating & cross-tier
// interop, runtime traps mid-chain, and validation/opt-out errors.
// Intentionally does NOT pass WScript.Flag("-WasmTailCall").

function assert(cond, msg) {
  if (!cond) {
    throw new Error("FAIL: " + msg);
  }
}

function assertEq(actual, expected, msg) {
  if (Object.is(actual, expected)) {
    return;
  }
  throw new Error("FAIL: " + msg + " (actual=" + actual + ", expected=" + expected + ")");
}

function assertArrayEq(actual, expected, msg) {
  assert(Array.isArray(actual), msg + " expected Array, got " + typeof actual);
  assertEq(actual.length, expected.length, msg + " length");
  for (let i = 0; i < expected.length; i++) {
    assertEq(actual[i], expected[i], msg + "[" + i + "]");
  }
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

// Minimal self-contained WebAssembly binary builder (plain Arrays, no harness).
const kWasmStmt = 0x40;
const kWasmI32 = 0x7f;
const kWasmI64 = 0x7e;
const kWasmF32 = 0x7d;
const kWasmF64 = 0x7c;
const kFuncType = 0x60;
const kAnyFunc = 0x70;
const kExtFunc = 0x00;
const kExtTable = 0x01;
const kExtMem = 0x02;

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
const kExprGetLocal = 0x20;
const kExprSetLocal = 0x21;
const kExprGetGlobal = 0x23;
const kExprSetGlobal = 0x24;
const kExprI32Load = 0x28;
const kExprI32Store = 0x36;
const kExprI32Const = 0x41;
const kExprI64Const = 0x42;
const kExprF32Const = 0x43;
const kExprF64Const = 0x44;
const kExprI32Eqz = 0x45;
const kExprI32Eq = 0x46;
const kExprI32LtS = 0x48;
const kExprI32GtS = 0x4a;
const kExprI32Add = 0x6a;
const kExprI32Sub = 0x6b;
const kExprI32Mul = 0x6c;
const kExprI32DivS = 0x6d;
const kExprI32And = 0x71;
const kExprI32Xor = 0x73;
const kExprI64Add = 0x7c;
const kExprI64Sub = 0x7d;
const kExprI64Xor = 0x85;
const kExprI64Shl = 0x86;
const kExprI64ShrU = 0x88;
const kExprF32Add = 0x92;
const kExprF64Add = 0xa0;
const kExprI32WrapI64 = 0xa7;
const kExprI64ExtendSI32 = 0xac;
const kExprI64ExtendUI32 = 0xad;
const kExprF32ConvertSI32 = 0xb2;
const kExprF64ConvertSI32 = 0xb7;
const kExprI32ReinterpretF32 = 0xbc;
const kExprI64ReinterpretF64 = 0xbd;

function uleb(v) {
  const out = [];
  let x = v >>> 0;
  do {
    let b = x & 0x7f;
    x >>>= 7;
    if (x !== 0) b |= 0x80;
    out.push(b);
  } while (x !== 0);
  return out;
}

function sleb32(v) {
  const out = [];
  let x = v | 0;
  let more = true;
  while (more) {
    let b = x & 0x7f;
    x >>= 7;
    if ((x === 0 && (b & 0x40) === 0) || (x === -1 && (b & 0x40) !== 0)) {
      more = false;
    } else {
      b |= 0x80;
    }
    out.push(b);
  }
  return out;
}

function f32Bytes(v) {
  const buf = new ArrayBuffer(4);
  new Float32Array(buf)[0] = v;
  const u8 = new Uint8Array(buf);
  return [u8[0], u8[1], u8[2], u8[3]];
}

function f64Bytes(v) {
  const buf = new ArrayBuffer(8);
  new Float64Array(buf)[0] = v;
  const u8 = new Uint8Array(buf);
  return [u8[0], u8[1], u8[2], u8[3], u8[4], u8[5], u8[6], u8[7]];
}

function encodeStr(s) {
  const out = uleb(s.length);
  for (let i = 0; i < s.length; i++) {
    out.push(s.charCodeAt(i) & 0x7f);
  }
  return out;
}

function section(id, payload) {
  return [id].concat(uleb(payload.length), payload);
}

function createBuilder() {
  const types = [];
  const imports = [];
  const funcs = [];
  const globals = [];
  const exports = [];
  let tableConfig = null; // { min, max, isImported }
  const elemSegs = [];    // { offset, elems }
  let memConfig = null;   // { min, max, isImported }
  let importedFuncCount = 0;

  return {
    addType(params, results) {
      const idx = types.length;
      types.push({ params, results });
      return idx;
    },
    addImportFunc(mod, name, typeIdx) {
      const idx = importedFuncCount++;
      imports.push({ kind: kExtFunc, mod, name, typeIdx });
      return idx;
    },
    addImportTable(mod, name, min, max) {
      imports.push({ kind: kExtTable, mod, name, min, max });
      tableConfig = { min, max, isImported: true };
    },
    addImportMemory(mod, name, min, max) {
      imports.push({ kind: kExtMem, mod, name, min, max });
      memConfig = { min, max, isImported: true };
    },
    addMemory(min, max, exportName) {
      memConfig = { min, max, isImported: false };
      if (exportName) {
        exports.push({ name: exportName, kind: kExtMem, idx: 0 });
      }
    },
    addTable(min, max, exportName) {
      tableConfig = { min, max, isImported: false };
      if (exportName) {
        exports.push({ name: exportName, kind: kExtTable, idx: 0 });
      }
    },
    addElemSegment(offset, elems) {
      elemSegs.push({ offset, elems });
    },
    addGlobal(type, mutable, initExpr) {
      const idx = globals.length;
      globals.push({ type, mutable, initExpr });
      return idx;
    },
    addFunc(typeIdx, locals, body, exportName) {
      const idx = importedFuncCount + funcs.length;
      funcs.push({ typeIdx, locals, body });
      if (exportName) {
        exports.push({ name: exportName, kind: kExtFunc, idx });
      }
      return idx;
    },
    exportFunc(idx, name) {
      exports.push({ name, kind: kExtFunc, idx });
    },
    toBytes() {
      let bytes = [0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00];

      if (types.length > 0) {
        let p = uleb(types.length);
        for (let i = 0; i < types.length; i++) {
          const t = types[i];
          p = p.concat([kFuncType], uleb(t.params.length), t.params, uleb(t.results.length), t.results);
        }
        bytes = bytes.concat(section(1, p));
      }

      if (imports.length > 0) {
        let p = uleb(imports.length);
        for (let i = 0; i < imports.length; i++) {
          const imp = imports[i];
          p = p.concat(encodeStr(imp.mod), encodeStr(imp.name), [imp.kind]);
          if (imp.kind === kExtFunc) {
            p = p.concat(uleb(imp.typeIdx));
          } else if (imp.kind === kExtTable) {
            p.push(kAnyFunc);
            if (imp.max !== undefined) {
              p = p.concat([1], uleb(imp.min), uleb(imp.max));
            } else {
              p = p.concat([0], uleb(imp.min));
            }
          } else if (imp.kind === kExtMem) {
            if (imp.max !== undefined) {
              p = p.concat([1], uleb(imp.min), uleb(imp.max));
            } else {
              p = p.concat([0], uleb(imp.min));
            }
          }
        }
        bytes = bytes.concat(section(2, p));
      }

      if (funcs.length > 0) {
        let p = uleb(funcs.length);
        for (let i = 0; i < funcs.length; i++) {
          p = p.concat(uleb(funcs[i].typeIdx));
        }
        bytes = bytes.concat(section(3, p));
      }

      if (tableConfig && !tableConfig.isImported) {
        let p = [1, kAnyFunc];
        if (tableConfig.max !== undefined) {
          p = p.concat([1], uleb(tableConfig.min), uleb(tableConfig.max));
        } else {
          p = p.concat([0], uleb(tableConfig.min));
        }
        bytes = bytes.concat(section(4, p));
      }

      if (memConfig && !memConfig.isImported) {
        let p = [1];
        if (memConfig.max !== undefined) {
          p = p.concat([1], uleb(memConfig.min), uleb(memConfig.max));
        } else {
          p = p.concat([0], uleb(memConfig.min));
        }
        bytes = bytes.concat(section(5, p));
      }

      if (globals.length > 0) {
        let p = uleb(globals.length);
        for (let i = 0; i < globals.length; i++) {
          const g = globals[i];
          p = p.concat([g.type, g.mutable ? 1 : 0], g.initExpr, [kExprEnd]);
        }
        bytes = bytes.concat(section(6, p));
      }

      if (exports.length > 0) {
        let p = uleb(exports.length);
        for (let i = 0; i < exports.length; i++) {
          const e = exports[i];
          p = p.concat(encodeStr(e.name), [e.kind], uleb(e.idx));
        }
        bytes = bytes.concat(section(7, p));
      }

      if (elemSegs.length > 0) {
        let p = uleb(elemSegs.length);
        for (let i = 0; i < elemSegs.length; i++) {
          const seg = elemSegs[i];
          p = p.concat([0, kExprI32Const], sleb32(seg.offset), [kExprEnd], uleb(seg.elems.length));
          for (let j = 0; j < seg.elems.length; j++) {
            p = p.concat(uleb(seg.elems[j]));
          }
        }
        bytes = bytes.concat(section(9, p));
      }

      if (funcs.length > 0) {
        let p = uleb(funcs.length);
        for (let i = 0; i < funcs.length; i++) {
          const f = funcs[i];
          let body = uleb(f.locals.length);
          for (let j = 0; j < f.locals.length; j++) {
            body = body.concat(uleb(f.locals[j][0]), [f.locals[j][1]]);
          }
          body = body.concat(f.body, [kExprEnd]);
          p = p.concat(uleb(body.length), body);
        }
        bytes = bytes.concat(section(10, p));
      }

      return new Uint8Array(bytes);
    },
    instantiate(importsObj) {
      return new WebAssembly.Instance(new WebAssembly.Module(this.toBytes()), importsObj || {});
    }
  };
}

// Optional opt-out verification when invoked with:
//   ch -WasmTailCall- test/wasm/tail_call.js -args expect-disabled
if (typeof WScript !== "undefined" && WScript.Arguments &&
    WScript.Arguments.length > 0 && WScript.Arguments[0] === "expect-disabled") {
  const bDirect = createBuilder();
  const s0 = bDirect.addType([], [kWasmI32]);
  const fTarget = bDirect.addFunc(s0, [], [kExprI32Const, 7]);
  bDirect.addFunc(s0, [], [kExprReturnCall].concat(uleb(fTarget)), "direct");
  const bytesDirect = bDirect.toBytes();
  assertEq(WebAssembly.validate(bytesDirect), false, "return_call must fail validate under -WasmTailCall-");
  assertThrows(() => new WebAssembly.Module(bytesDirect), WebAssembly.CompileError, "return_call compile under -WasmTailCall-");

  const bInd = createBuilder();
  const s1 = bInd.addType([], [kWasmI32]);
  const fT = bInd.addFunc(s1, [], [kExprI32Const, 9]);
  bInd.addTable(1, 1);
  bInd.addElemSegment(0, [fT]);
  bInd.addFunc(s1, [], [kExprI32Const, 0, kExprReturnCallIndirect].concat(uleb(s1), [0]), "ind");
  const bytesInd = bInd.toBytes();
  assertEq(WebAssembly.validate(bytesInd), false, "return_call_indirect must fail validate under -WasmTailCall-");
  assertThrows(() => new WebAssembly.Module(bytesInd), WebAssembly.CompileError, "return_call_indirect compile under -WasmTailCall-");

  print("PASS (disabled)");
  WScript.Quit(0);
}

// ---------------------------------------------------------------------------
// 1. 100,000-deep self-recursion (return_call): i32, void, i64 (wrapped),
//    f32, f64, plus 0-arg hops. Proves O(1) stack.
// ---------------------------------------------------------------------------
(function testDeepSelfRecursion() {
  const b = createBuilder();
  const sigII_I = b.addType([kWasmI32, kWasmI32], [kWasmI32]);
  const sigI_V = b.addType([kWasmI32], []);
  const sigV_I = b.addType([], [kWasmI32]);
  const sigIL_L = b.addType([kWasmI32, kWasmI64], [kWasmI64]);
  const sigI_I = b.addType([kWasmI32], [kWasmI32]);
  const sigIF_F = b.addType([kWasmI32, kWasmF32], [kWasmF32]);
  const sigID_D = b.addType([kWasmI32, kWasmF64], [kWasmF64]);

  const gCounter = b.addGlobal(kWasmI32, true, [kExprI32Const, 0]);

  // f0: sum_i32(n, acc) = n == 0 ? acc : return_call sum_i32(n - 1, acc + n)
  const fSumI32 = b.addFunc(sigII_I, [], [
    kExprGetLocal, 0,
    kExprI32Eqz,
    kExprIf, kWasmStmt,
      kExprGetLocal, 1,
      kExprReturn,
    kExprEnd,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprGetLocal, 1, kExprGetLocal, 0, kExprI32Add,
    kExprReturnCall, 0
  ], "sumI32");

  // f1: count_void(n): if n == 0 return; gCounter++; return_call count_void(n - 1)
  const fCountVoid = b.addFunc(sigI_V, [], [
    kExprGetLocal, 0,
    kExprI32Eqz,
    kExprIf, kWasmStmt,
      kExprReturn,
    kExprEnd,
    kExprGetGlobal, gCounter, kExprI32Const, 1, kExprI32Add, kExprSetGlobal, gCounter,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprReturnCall, 1
  ], "countVoid");

  // f2: getCounter() -> i32
  b.addFunc(sigV_I, [], [kExprGetGlobal, gCounter], "getCounter");

  // f3: sum_i64(n, acc) -> i64
  const fSumI64 = b.addFunc(sigIL_L, [], [
    kExprGetLocal, 0,
    kExprI32Eqz,
    kExprIf, kWasmStmt,
      kExprGetLocal, 1,
      kExprReturn,
    kExprEnd,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprGetLocal, 1, kExprGetLocal, 0, kExprI64ExtendSI32, kExprI64Add,
    kExprReturnCall, 3
  ]);

  // f4: wrapSumI64(n) -> low32(sum_i64(n, 0)) ^ high32(sum_i64(n, 0))
  b.addFunc(sigI_I, [[1, kWasmI64]], [
    kExprGetLocal, 0,
    kExprI64Const, 0,
    kExprCall, fSumI64,
    kExprSetLocal, 1,
    kExprGetLocal, 1, kExprI32WrapI64,
    kExprGetLocal, 1, kExprI64Const, 32, kExprI64ShrU, kExprI32WrapI64,
    kExprI32Xor
  ], "wrapSumI64");

  // f5: sum_f32(n, acc) -> f32
  b.addFunc(sigIF_F, [], [
    kExprGetLocal, 0,
    kExprI32Eqz,
    kExprIf, kWasmStmt,
      kExprGetLocal, 1,
      kExprReturn,
    kExprEnd,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprGetLocal, 1, kExprF32Const].concat(f32Bytes(0.25), [kExprF32Add,
    kExprReturnCall, 5
  ]), "sumF32");

  // f6: sum_f64(n, acc) -> f64
  b.addFunc(sigID_D, [], [
    kExprGetLocal, 0,
    kExprI32Eqz,
    kExprIf, kWasmStmt,
      kExprGetLocal, 1,
      kExprReturn,
    kExprEnd,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprGetLocal, 1, kExprGetLocal, 0, kExprF64ConvertSI32, kExprF64Add,
    kExprReturnCall, 6
  ], "sumF64");

  // f7: zeroArgLeaf() -> i32; f8: zeroArgHop() -> return_call zeroArgLeaf()
  const fZeroLeaf = b.addFunc(sigV_I, [], [kExprI32Const].concat(sleb32(12345)));
  b.addFunc(sigV_I, [], [kExprReturnCall].concat(uleb(fZeroLeaf)), "zeroArgHop");

  const inst = b.instantiate();
  const N = 100000;
  // sum(1..100000) = 5000050000; wrapped to signed i32 = (5000050000 | 0) = 705082704
  const expectedSum32 = (5000050000 | 0);
  assertEq(inst.exports.sumI32(N, 0), expectedSum32, "100k self return_call sumI32");

  inst.exports.countVoid(N);
  assertEq(inst.exports.getCounter(), N, "100k self return_call void");

  // 5000050000 = 0x1_2A06_B550 -> low=0x2A06B550, high=1 -> xor=0x2A06B551
  const low32 = (5000050000 >>> 0) | 0;
  const high32 = Math.floor(5000050000 / 4294967296) | 0;
  assertEq(inst.exports.wrapSumI64(N), (low32 ^ high32) | 0, "100k self return_call i64");

  assertEq(inst.exports.sumF32(40000, 0), 10000.0, "40k self return_call f32");
  assertEq(inst.exports.sumF64(N, 0), 5000050000.0, "100k self return_call f64");
  assertEq(inst.exports.zeroArgHop(), 12345, "0-arg return_call");
})();

// ---------------------------------------------------------------------------
// 2. 100,000-deep mutual recursion: direct return_call, indirect
//    return_call_indirect, and 3-way mixed direct + indirect ring.
// ---------------------------------------------------------------------------
(function testDeepMutualRecursion() {
  const b = createBuilder();
  const sigI_I = b.addType([kWasmI32], [kWasmI32]);
  const sigII_I = b.addType([kWasmI32, kWasmI32], [kWasmI32]);

  // Direct mutual: even(0)=1, even(n)=return_call odd(n-1); odd(0)=0, odd(n)=return_call even(n-1)
  const fEven = 0;
  const fOdd = 1;
  b.addFunc(sigI_I, [], [
    kExprGetLocal, 0, kExprI32Eqz,
    kExprIf, kWasmStmt, kExprI32Const, 1, kExprReturn, kExprEnd,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprReturnCall, fOdd
  ], "even");
  b.addFunc(sigI_I, [], [
    kExprGetLocal, 0, kExprI32Eqz,
    kExprIf, kWasmStmt, kExprI32Const, 0, kExprReturn, kExprEnd,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprReturnCall, fEven
  ], "odd");

  // Indirect mutual through table slots 0 (evenInd) and 1 (oddInd)
  const fEvenInd = b.addFunc(sigI_I, [], [
    kExprGetLocal, 0, kExprI32Eqz,
    kExprIf, kWasmStmt, kExprI32Const, 1, kExprReturn, kExprEnd,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprI32Const, 1,
    kExprReturnCallIndirect, sigI_I, 0
  ], "evenInd");
  const fOddInd = b.addFunc(sigI_I, [], [
    kExprGetLocal, 0, kExprI32Eqz,
    kExprIf, kWasmStmt, kExprI32Const, 0, kExprReturn, kExprEnd,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprI32Const, 0,
    kExprReturnCallIndirect, sigI_I, 0
  ], "oddInd");

  // 3-way mixed ring: ringA -> return_call ringB -> return_call_indirect ringC -> return_call ringA
  // Table slot 2 = ringC
  const fRingA = 4;
  const fRingB = 5;
  const fRingC = 6;
  b.addFunc(sigII_I, [], [
    kExprGetLocal, 0, kExprI32Eqz,
    kExprIf, kWasmStmt, kExprGetLocal, 1, kExprReturn, kExprEnd,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprGetLocal, 1, kExprI32Const, 1, kExprI32Add,
    kExprReturnCall, fRingB
  ], "ringA");
  b.addFunc(sigII_I, [], [
    kExprGetLocal, 0, kExprI32Eqz,
    kExprIf, kWasmStmt, kExprGetLocal, 1, kExprReturn, kExprEnd,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprGetLocal, 1, kExprI32Const, 2, kExprI32Add,
    kExprI32Const, 2,
    kExprReturnCallIndirect, sigII_I, 0
  ], "ringB");
  b.addFunc(sigII_I, [], [
    kExprGetLocal, 0, kExprI32Eqz,
    kExprIf, kWasmStmt, kExprGetLocal, 1, kExprReturn, kExprEnd,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprGetLocal, 1, kExprI32Const, 3, kExprI32Add,
    kExprReturnCall, fRingA
  ], "ringC");

  b.addTable(3, 3);
  b.addElemSegment(0, [fEvenInd, fOddInd, fRingC]);

  const inst = b.instantiate();
  assertEq(inst.exports.even(100000), 1, "100k mutual direct even(100000)");
  assertEq(inst.exports.even(100001), 0, "100k mutual direct even(100001)");
  assertEq(inst.exports.odd(100001), 1, "100k mutual direct odd(100001)");
  assertEq(inst.exports.evenInd(100000), 1, "100k mutual indirect evenInd(100000)");
  assertEq(inst.exports.evenInd(100001), 0, "100k mutual indirect evenInd(100001)");
  assertEq(inst.exports.oddInd(100001), 1, "100k mutual indirect oddInd(100001)");
  // 99999 = 33333 * (1 + 2 + 3) = 199998
  assertEq(inst.exports.ringA(99999, 0), 199998, "100k 3-way mixed direct+indirect ring");
})();

// ---------------------------------------------------------------------------
// 3. Cross-module tail calls: direct return_call to imported WASM function
//    AND mutual cross-module return_call_indirect over a shared Table with
//    distinct per-module globals and memories.
// ---------------------------------------------------------------------------
(function testCrossModuleTailCalls() {
  const sharedTable = new WebAssembly.Table({ initial: 4, maximum: 4, element: "anyfunc" });

  // Module B: own global gB (init 10) + own memory; exports directB and pingB (table slot 1).
  const bB = createBuilder();
  const sigB = bB.addType([kWasmI32, kWasmI32], [kWasmI32]);
  const sigBMv = bB.addType([kWasmI32, kWasmF64], [kWasmI32, kWasmF64]);
  bB.addImportTable("env", "tbl", 4, 4);
  bB.addMemory(1, 1, "memB");
  const gB = bB.addGlobal(kWasmI32, true, [kExprI32Const, 10]);

  // f0: directB(n, acc): countdown using self return_call, reading gB
  bB.addFunc(sigB, [], [
    kExprGetLocal, 0, kExprI32Eqz,
    kExprIf, kWasmStmt,
      kExprGetLocal, 1, kExprGetGlobal, gB, kExprI32Add,
      kExprReturn,
    kExprEnd,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprGetLocal, 1, kExprI32Const, 2, kExprI32Add,
    kExprReturnCall, 0
  ], "directB");

  // f1: pingB(n, acc): increments memB[0], then return_call_indirect slot 0 (ModA's pingA)
  const fPingB = bB.addFunc(sigB, [], [
    kExprGetLocal, 0, kExprI32Eqz,
    kExprIf, kWasmStmt,
      kExprGetLocal, 1, kExprGetGlobal, gB, kExprI32Add,
      kExprReturn,
    kExprEnd,
    kExprI32Const, 0,
    kExprI32Const, 0, kExprI32Load, 2, 0, kExprI32Const, 1, kExprI32Add,
    kExprI32Store, 2, 0,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprGetLocal, 1, kExprI32Const, 3, kExprI32Add,
    kExprI32Const, 0,
    kExprReturnCallIndirect, sigB, 0
  ], "pingB");

  // f2: mvB(n, d) -> (n + gB, d + 0.5)
  bB.addFunc(sigBMv, [], [
    kExprGetLocal, 0, kExprGetGlobal, gB, kExprI32Add,
    kExprGetLocal, 1, kExprF64Const].concat(f64Bytes(0.5), [kExprF64Add
  ]), "mvB");

  bB.addElemSegment(1, [fPingB]);
  const instB = bB.instantiate({ env: { tbl: sharedTable } });

  // Module A: imports directB and mvB from ModB + sharedTable; own global gA (init 100) + own memory
  const bA = createBuilder();
  const sigA = bA.addType([kWasmI32, kWasmI32], [kWasmI32]);
  const sigAMv = bA.addType([kWasmI32, kWasmF64], [kWasmI32, kWasmF64]);
  const impDirectB = bA.addImportFunc("modB", "directB", sigA);
  const impMvB = bA.addImportFunc("modB", "mvB", sigAMv);
  bA.addImportTable("env", "tbl", 4, 4);
  bA.addMemory(1, 1, "memA");
  const gA = bA.addGlobal(kWasmI32, true, [kExprI32Const].concat(sleb32(100)));

  // f1: callCrossDirect(n, acc) -> return_call impDirectB(n, acc + gA)
  bA.addFunc(sigA, [], [
    kExprGetLocal, 0,
    kExprGetLocal, 1, kExprGetGlobal, gA, kExprI32Add,
    kExprReturnCall, impDirectB
  ], "callCrossDirect");

  // f2: pingA(n, acc): increments memA[0], then return_call_indirect slot 1 (ModB's pingB)
  const fPingA = bA.addFunc(sigA, [], [
    kExprGetLocal, 0, kExprI32Eqz,
    kExprIf, kWasmStmt,
      kExprGetLocal, 1, kExprGetGlobal, gA, kExprI32Add,
      kExprReturn,
    kExprEnd,
    kExprI32Const, 0,
    kExprI32Const, 0, kExprI32Load, 2, 0, kExprI32Const, 1, kExprI32Add,
    kExprI32Store, 2, 0,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprGetLocal, 1, kExprI32Const, 1, kExprI32Add,
    kExprI32Const, 1,
    kExprReturnCallIndirect, sigA, 0
  ], "pingA");

  // f4: callCrossMv(x, d) -> return_call impMvB(x + gA, d + 1.0)
  bA.addFunc(sigAMv, [], [
    kExprGetLocal, 0, kExprGetGlobal, gA, kExprI32Add,
    kExprGetLocal, 1, kExprF64Const].concat(f64Bytes(1.0), [kExprF64Add,
    kExprReturnCall, impMvB
  ]), "callCrossMv");

  bA.addElemSegment(0, [fPingA]);
  const instA = bA.instantiate({
    modB: { directB: instB.exports.directB, mvB: instB.exports.mvB },
    env: { tbl: sharedTable }
  });

  // Direct cross-module: acc starts at 5 + gA(100) = 105, 50000 hops of +2 = 100105, + gB(10) = 100115
  assertEq(instA.exports.callCrossDirect(50000, 5), 100115, "cross-module direct return_call");
  assertArrayEq(instA.exports.callCrossMv(7, 2.25), [117, 3.75], "cross-module multi-value return_call");

  // Mutual cross-module indirect over shared table: 100,000 hops (50k ModA + 50k ModB), ends in ModA (+100)
  // sum = 50000 * 1 + 50000 * 3 + 100 = 200100
  assertEq(instA.exports.pingA(100000, 0), 200100, "100k cross-module mutual return_call_indirect");
  const memAView = new Int32Array(instA.exports.memA.buffer);
  const memBView = new Int32Array(instB.exports.memB.buffer);
  assertEq(memAView[0], 50000, "ModA memory count after 100k cross-module hops");
  assertEq(memBView[0], 50000, "ModB memory count after 100k cross-module hops");
})();

// ---------------------------------------------------------------------------
// 4. Multi-value tail calls (W2.3a): 2, 3, and 5 mixed results (i32/i64/f32/f64),
//    varying intermediate parameter signatures, indirect multi-value tail calls,
//    and internal I_CallMulti caller invoking multi-value tail-calling callee.
// ---------------------------------------------------------------------------
(function testMultiValueTailCalls() {
  const b = createBuilder();
  const sigPair = b.addType([kWasmI32, kWasmI32, kWasmF64], [kWasmI32, kWasmF64]);
  const sigTripleInA = b.addType([kWasmI32], [kWasmI32, kWasmF32, kWasmF64]);
  const sigTripleInB = b.addType([kWasmI32, kWasmI64, kWasmF64], [kWasmI32, kWasmF32, kWasmF64]);
  const sigTripleInC = b.addType([kWasmF32, kWasmI32], [kWasmI32, kWasmF32, kWasmF64]);
  const sigFive = b.addType([kWasmI32, kWasmI32], [kWasmI32, kWasmI32, kWasmF32, kWasmF64, kWasmI32]);
  const sigI64Multi = b.addType([kWasmI32, kWasmI64], [kWasmI32, kWasmI64, kWasmF64]);
  const sigI_ID = b.addType([kWasmI32], [kWasmI32, kWasmF64]);

  // f0: mvPair(n, ai, ad) -> (i32, f64), 100k hops
  b.addFunc(sigPair, [], [
    kExprGetLocal, 0, kExprI32Eqz,
    kExprIf, kWasmStmt,
      kExprGetLocal, 1,
      kExprGetLocal, 2,
      kExprReturn,
    kExprEnd,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprGetLocal, 1, kExprI32Const, 1, kExprI32Add,
    kExprGetLocal, 2, kExprF64Const].concat(f64Bytes(0.5), [kExprF64Add,
    kExprReturnCall, 0
  ]), "mvPair");

  // f1, f2, f3: heterogeneous param signatures all returning (i32, f32, f64)
  // f1(x:i32) -> return_call f2(x+1, i64(x)*1 + 1000, f64(x)+0.25)
  // f2(a:i32, b:i64, c:f64) -> return_call_indirect slot 0 (f3(f32(a)+0.5, i32(b)+a))
  // f3(f:f32, k:i32) -> (k, f, f64(k) + 0.75)
  const fTripleC = 3;
  const fTripleB = 2;
  b.addFunc(sigTripleInA, [], [
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Add,
    kExprGetLocal, 0, kExprI64ExtendSI32, kExprI64Const].concat(sleb32(1000), [kExprI64Add,
    kExprGetLocal, 0, kExprF64ConvertSI32, kExprF64Const]).concat(f64Bytes(0.25), [kExprF64Add,
    kExprReturnCall, fTripleB
  ]), "mvTripleChain");

  b.addFunc(sigTripleInB, [], [
    kExprGetLocal, 0, kExprF32ConvertSI32, kExprF32Const].concat(f32Bytes(0.5), [kExprF32Add,
    kExprGetLocal, 1, kExprI32WrapI64, kExprGetLocal, 0, kExprI32Add,
    kExprI32Const, 0,
    kExprReturnCallIndirect, sigTripleInC, 0
  ]));

  b.addFunc(sigTripleInC, [], [
    kExprGetLocal, 1,
    kExprGetLocal, 0,
    kExprGetLocal, 1, kExprF64ConvertSI32, kExprF64Const].concat(f64Bytes(0.75), [kExprF64Add
  ]));

  // f4: mvFive(n, seed) -> 5 mixed values after n tail hops
  b.addFunc(sigFive, [], [
    kExprGetLocal, 0, kExprI32Eqz,
    kExprIf, kWasmStmt,
      kExprGetLocal, 1,
      kExprGetLocal, 1, kExprI32Const, 10, kExprI32Add,
      kExprGetLocal, 1, kExprF32ConvertSI32, kExprF32Const].concat(f32Bytes(0.25), [kExprF32Add,
      kExprGetLocal, 1, kExprF64ConvertSI32, kExprF64Const]).concat(f64Bytes(0.125), [kExprF64Add,
      kExprGetLocal, 1, kExprI32Const, 3, kExprI32Mul,
      kExprReturn,
    kExprEnd,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprGetLocal, 1, kExprI32Const, 1, kExprI32Add,
    kExprReturnCall, 4
  ]), "mvFive");

  // f5: internal multi-value tail call returning (i32, i64, f64)
  const fI64Multi = b.addFunc(sigI64Multi, [], [
    kExprGetLocal, 0, kExprI32Eqz,
    kExprIf, kWasmStmt,
      kExprGetLocal, 1, kExprI32WrapI64,
      kExprGetLocal, 1,
      kExprGetLocal, 1, kExprI32WrapI64, kExprF64ConvertSI32,
      kExprReturn,
    kExprEnd,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprGetLocal, 1, kExprI64Const].concat(sleb32(100000), [kExprI64Add,
    kExprReturnCall, 5
  ]));

  // f6: caller via I_CallMulti unpacking (i32, i64, f64) -> returns (low^high, f64)
  b.addFunc(sigI_ID, [[1, kWasmI32], [1, kWasmI64], [1, kWasmF64]], [
    kExprGetLocal, 0,
    kExprI64Const, 7,
    kExprCall, fI64Multi,
    kExprSetLocal, 3,
    kExprSetLocal, 2,
    kExprSetLocal, 1,
    kExprGetLocal, 1,
    kExprGetLocal, 2, kExprI64Const, 32, kExprI64ShrU, kExprI32WrapI64,
    kExprI32Xor,
    kExprGetLocal, 3
  ], "mvI64Caller");

  b.addTable(1, 1);
  b.addElemSegment(0, [fTripleC]);

  const inst = b.instantiate();
  assertArrayEq(inst.exports.mvPair(100000, 0, 0.0), [100000, 50000.0], "100k 2-result multi-value return_call");
  assertArrayEq(inst.exports.mvTripleChain(41), [1083, 42.5, 1083.75], "3-result heterogeneous multi-value chain");
  assertArrayEq(inst.exports.mvFive(5000, 7), [5007, 5017, 5007.25, 5007.125, 15021], "5-result mixed multi-value tail call");

  // 50000 * 100000 + 7 = 5000000007 -> low = (5000000007 | 0), high = 1
  const val64 = 5000000007;
  const lo = (val64 >>> 0) | 0;
  const hi = Math.floor(val64 / 4294967296) | 0;
  assertArrayEq(inst.exports.mvI64Caller(50000), [(lo ^ hi) | 0, lo], "50k internal I_CallMulti -> (i32, i64, f64) tail call");
})();

// ---------------------------------------------------------------------------
// 5. >64-argument overflow buffer:
//    - Exact inline boundary: 63 args (64 Var slots)
//    - Exact overflow boundary: 64 args (65 Var slots)
//    - 70 mixed args (i32, f32, f64, i64) across 10,000 hops
//    - Alternating 70-arg <-> 2-arg <-> 0-arg hops across 10,000 iterations
//      (verifying trailing-slot zeroing & Recycler overflow buffer reuse under GC)
// ---------------------------------------------------------------------------
(function testLargeArgOverflow() {
  const b2 = createBuilder();
  const sigWrap = b2.addType([kWasmI32, kWasmI32], [kWasmI32]);

  function addWidePair(numArgs, mixed, exportName) {
    const params = [kWasmI32];
    for (let i = 1; i < numArgs; i++) {
      if (mixed) {
        const m = i % 4;
        params.push(m === 1 ? kWasmI32 : m === 2 ? kWasmF32 : m === 3 ? kWasmF64 : kWasmI64);
      } else {
        params.push(kWasmI32);
      }
    }
    const sigWide = b2.addType(params, [kWasmI32]);

    // Base case: sum all params (converted/wrapped to i32)
    let baseBody = [kExprI32Const, 0];
    for (let i = 1; i < numArgs; i++) {
      baseBody = baseBody.concat([kExprGetLocal].concat(uleb(i)));
      if (params[i] === kWasmI64) {
        baseBody.push(kExprI32WrapI64);
      } else if (params[i] === kWasmF32) {
        baseBody.push(kExprI32ReinterpretF32);
      } else if (params[i] === kWasmF64) {
        baseBody.push(kExprI64ReinterpretF64, kExprI32WrapI64);
      }
      baseBody.push(kExprI32Add);
    }
    baseBody.push(kExprReturn);

    // Recursive step: decrement n, increment arg 1 (i32), forward all other args unchanged
    let stepArgs = [kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub];
    for (let i = 1; i < numArgs; i++) {
      stepArgs = stepArgs.concat([kExprGetLocal].concat(uleb(i)));
      if (i === 1) {
        stepArgs.push(kExprI32Const, 1, kExprI32Add);
      } else if (i === numArgs - 1 && params[i] === kWasmI32) {
        stepArgs.push(kExprI32Const, 1, kExprI32Add);
      }
    }

    return { params, sigWide, baseBody, stepArgs, exportName };
  }

  let nextFuncIdx = 0;
  function emitWide(numArgs, mixed, exportName) {
    const spec = addWidePair(numArgs, mixed, exportName);
    const wideIdx = nextFuncIdx++;
    const body = [
      kExprGetLocal, 0, kExprI32Eqz,
      kExprIf, kWasmStmt
    ].concat(spec.baseBody, [kExprEnd], spec.stepArgs, [kExprReturnCall], uleb(wideIdx));
    const actualWide = b2.addFunc(spec.sigWide, [], body);
    assertEq(actualWide, wideIdx, "wideIdx sync");

    // Wrapper: populates arg 0 = n, arg i = f(seed, i) -> return_call wide(...)
    let wrapBody = [kExprGetLocal, 0];
    for (let i = 1; i < numArgs; i++) {
      const t = spec.params[i];
      if (t === kWasmI32) {
        wrapBody = wrapBody.concat([kExprGetLocal, 1, kExprI32Const], sleb32(i), [kExprI32Add]);
      } else if (t === kWasmI64) {
        wrapBody = wrapBody.concat([kExprGetLocal, 1, kExprI32Const], sleb32(i), [kExprI32Add, kExprI64ExtendSI32]);
      } else if (t === kWasmF32) {
        wrapBody = wrapBody.concat([kExprGetLocal, 1, kExprI32Const], sleb32(i), [kExprI32Add, kExprF32ConvertSI32]);
      } else if (t === kWasmF64) {
        wrapBody = wrapBody.concat([kExprGetLocal, 1, kExprI32Const], sleb32(i), [kExprI32Add, kExprF64ConvertSI32]);
      }
    }
    wrapBody = wrapBody.concat([kExprReturnCall], uleb(wideIdx));
    nextFuncIdx++;
    b2.addFunc(sigWrap, [], wrapBody, exportName);
  }

  emitWide(63, false, "wide63");      // exact inline boundary: 64 Var slots
  emitWide(64, false, "wide64");      // exact overflow boundary: 65 Var slots
  emitWide(70, true,  "wide70Mixed"); // 70 mixed i32/f32/f64/i64 args (71 Var slots)

  // Alternating 70-arg <-> 2-arg <-> 0-arg trampoline stress
  const params70 = [kWasmI32];
  for (let i = 1; i < 70; i++) params70.push(kWasmI32);
  const sig70 = b2.addType(params70, [kWasmI32]);
  const sig2 = b2.addType([kWasmI32, kWasmI32], [kWasmI32]);
  const sig0 = b2.addType([], [kWasmI32]);

  const fAltZero = nextFuncIdx++;
  const fAltWide = nextFuncIdx++;
  const fAltNarrow = nextFuncIdx++;

  // fAltZero() -> returns 777
  b2.addFunc(sig0, [], [kExprI32Const].concat(sleb32(777)));

  // fAltWide(n, a1..a69): if n == 0 return a1 + a69; else return_call fAltNarrow(n - 1, a1 + a69)
  b2.addFunc(sig70, [], [
    kExprGetLocal, 0, kExprI32Eqz,
    kExprIf, kWasmStmt,
      kExprGetLocal, 1, kExprGetLocal].concat(uleb(69), [kExprI32Add,
      kExprReturn,
    kExprEnd,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprGetLocal, 1, kExprGetLocal]).concat(uleb(69), [kExprI32Add,
    kExprReturnCall], uleb(fAltNarrow)));

  // fAltNarrow(n, acc): if n == 0 return_call fAltZero(); else return_call fAltWide(n - 1, acc, 0, ..., 1)
  let narrowBody = [
    kExprGetLocal, 0, kExprI32Eqz,
    kExprIf, kWasmStmt,
      kExprReturnCall
  ].concat(uleb(fAltZero), [kExprEnd,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprGetLocal, 1
  ]);
  for (let i = 2; i < 69; i++) {
    narrowBody.push(kExprI32Const, i & 7);
  }
  narrowBody = narrowBody.concat([kExprI32Const, 1, kExprReturnCall], uleb(fAltWide));
  b2.addFunc(sig2, [], narrowBody, "altEntry");

  const inst = b2.instantiate();

  function expectedWide(numArgs, mixed, hops, seed) {
    let sum = 0;
    const f32Arr = new Float32Array(1);
    const u32F32 = new Uint32Array(f32Arr.buffer);
    const f64Arr = new Float64Array(1);
    const u32F64 = new Uint32Array(f64Arr.buffer);
    for (let i = 1; i < numArgs; i++) {
      const t = mixed ? (i % 4) : 1;
      let val = (seed + i) | 0;
      if (i === 1) val = (val + hops) | 0;
      else if (i === numArgs - 1 && t === 1) val = (val + hops) | 0;
      if (t === 1 || t === 0) {
        sum = (sum + val) | 0;
      } else if (t === 2) {
        f32Arr[0] = val;
        sum = (sum + (u32F32[0] | 0)) | 0;
      } else if (t === 3) {
        f64Arr[0] = val;
        sum = (sum + (u32F64[0] | 0)) | 0;
      }
    }
    return sum;
  }

  assertEq(inst.exports.wide63(1000, 5), expectedWide(63, false, 1000, 5), "63-arg exact inline boundary");
  assertEq(inst.exports.wide64(1000, 5), expectedWide(64, false, 1000, 5), "64-arg exact overflow boundary");
  assertEq(inst.exports.wide70Mixed(10000, 3), expectedWide(70, true, 10000, 3), "70-arg mixed overflow across 10k hops");

  // Alternating 70 <-> 2 args for 10,000 hops (even n stops in fAltNarrow -> fAltZero -> 777;
  // odd n = 9999 stops in fAltWide after 5000 increments of +1 => seed + 5000).
  assertEq(inst.exports.altEntry(10000, 10), 777, "10k alternating 70<->2<->0 hops ending at 0-arg");
  assertEq(inst.exports.altEntry(9999, 10), 5010, "10k alternating 70<->2 hops ending at 70-arg");
})();

// ---------------------------------------------------------------------------
// 6. Tail-calling JS imports: single & multi-value (direct & indirect),
//    reentrant JS calling back into WASM + memory.grow + GC pressure,
//    throwing JS exceptions, and invalid multi-value arity TypeError.
// ---------------------------------------------------------------------------
(function testTailCallJsImports() {
  const b = createBuilder();
  const sigI_I = b.addType([kWasmI32], [kWasmI32]);
  const sigD_D = b.addType([kWasmF64], [kWasmF64]);
  const sigI_V = b.addType([kWasmI32], []);
  const sigI_IFD = b.addType([kWasmI32], [kWasmI32, kWasmF32, kWasmF64]);

  const impSingleI = b.addImportFunc("js", "singleI", sigI_I);
  const impSingleD = b.addImportFunc("js", "singleD", sigD_D);
  const impVoid = b.addImportFunc("js", "voidFn", sigI_V);
  const impMulti = b.addImportFunc("js", "multiFn", sigI_IFD);
  const impMultiBad = b.addImportFunc("js", "multiBad", sigI_IFD);
  const impReentrant = b.addImportFunc("js", "reentrant", sigI_I);
  const impThrow = b.addImportFunc("js", "throwFn", sigI_I);

  b.addMemory(1, 10, "mem");

  // Countdown 5000 hops then return_call JS import
  const fCountToSingleI = b.addFunc(sigI_I, [], [
    kExprGetLocal, 0, kExprI32Eqz,
    kExprIf, kWasmStmt,
      kExprI32Const, 21,
      kExprReturnCall, impSingleI,
    kExprEnd,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprReturnCall, 7
  ], "tailSingleI");

  b.addFunc(sigD_D, [], [kExprGetLocal, 0, kExprReturnCall, impSingleD], "tailSingleD");
  b.addFunc(sigI_V, [], [kExprGetLocal, 0, kExprReturnCall, impVoid], "tailVoid");
  b.addFunc(sigI_IFD, [], [kExprGetLocal, 0, kExprReturnCall, impMulti], "tailMulti");
  b.addFunc(sigI_IFD, [], [kExprGetLocal, 0, kExprReturnCall, impMultiBad], "tailMultiBad");

  // Indirect tail-call into JS imports via table slots [0=impSingleI, 1=impMulti]
  b.addFunc(sigI_I, [], [
    kExprGetLocal, 0,
    kExprI32Const, 0,
    kExprReturnCallIndirect, sigI_I, 0
  ], "tailIndJsSingle");

  b.addFunc(sigI_IFD, [], [
    kExprGetLocal, 0,
    kExprI32Const, 1,
    kExprReturnCallIndirect, sigI_IFD, 0
  ], "tailIndJsMulti");

  // Deep countdown -> return_call impReentrant(depth)
  const fReenterChain = b.addFunc(sigI_I, [], [
    kExprGetLocal, 0, kExprI32Eqz,
    kExprIf, kWasmStmt,
      kExprI32Const, 5,
      kExprReturnCall, impReentrant,
    kExprEnd,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprReturnCall, 14
  ], "tailReentrant");

  // Inner countdown called by reentrant JS
  const fInnerCount = b.addFunc(sigI_I, [], [
    kExprGetLocal, 0, kExprI32Eqz,
    kExprIf, kWasmStmt,
      kExprI32Const, 0, kExprI32Load, 2, 0,
      kExprReturn,
    kExprEnd,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprReturnCall, 15
  ], "innerCount");

  // Deep countdown -> return_call impThrow
  const fThrowChain = b.addFunc(sigI_I, [], [
    kExprGetLocal, 0, kExprI32Eqz,
    kExprIf, kWasmStmt,
      kExprI32Const, 1,
      kExprReturnCall, impThrow,
    kExprEnd,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprReturnCall, 16
  ], "tailThrow");

  b.addTable(2, 2);
  b.addElemSegment(0, [impSingleI, impMulti]);

  let voidSeen = 0;
  let instRef = null;
  let reenterDepth = 0;

  const inst = b.instantiate({
    js: {
      singleI(x) { return { valueOf() { return x * 2; } }; },
      singleD(x) { return x + 0.75; },
      voidFn(x) { voidSeen += x; },
      multiFn(x) {
        return (function* () {
          yield x + 1;
          yield x + 0.5;
          yield x + 0.125;
        })();
      },
      multiBad(x) { return [x, x + 1]; }, // wrong arity (2 != 3)
      reentrant(k) {
        reenterDepth++;
        // Allocate temporary JS objects to exercise GC across reentrant trampolines
        const trash = [];
        for (let i = 0; i < 64; i++) trash.push({ i, k });
        if (reenterDepth === 1) {
          instRef.exports.mem.grow(1);
          new Int32Array(instRef.exports.mem.buffer)[0] = 98765;
          const sub = instRef.exports.tailReentrant(2000);
          reenterDepth--;
          return sub + k;
        }
        const inner = instRef.exports.innerCount(5000);
        reenterDepth--;
        return inner + k;
      },
      throwFn(x) {
        throw new RangeError("js-tail-boom-" + x);
      }
    }
  });
  instRef = inst;

  assertEq(inst.exports.tailSingleI(5000), 42, "5k hops -> return_call JS singleI");
  assertEq(inst.exports.tailSingleD(3.5), 4.25, "return_call JS singleD");
  inst.exports.tailVoid(19);
  assertEq(voidSeen, 19, "return_call JS voidFn");
  assertArrayEq(inst.exports.tailMulti(10), [11, 10.5, 10.125], "return_call JS multi-value generator");
  assertThrows(() => inst.exports.tailMultiBad(10), TypeError, "return_call JS multi-value wrong arity");
  assertEq(inst.exports.tailIndJsSingle(33), 66, "return_call_indirect JS single");
  assertArrayEq(inst.exports.tailIndJsMulti(20), [21, 20.5, 20.125], "return_call_indirect JS multi-value");
  // Reentrant: outer -> 5k hops -> JS(depth=1, grows mem, mem[0]=98765) -> 2k hops -> JS(depth=2) -> 5k hops -> 98765 + 5 + 5 = 98775
  assertEq(inst.exports.tailReentrant(5000), 98775, "reentrant JS import via return_call + memory.grow");
  const err = assertThrows(() => inst.exports.tailThrow(5000), RangeError, "5k hops -> return_call throwing JS");
  assertEq(err.message, "js-tail-boom-1", "throwing JS import message preserved");
  // Instance stays healthy after JS throw
  assertEq(inst.exports.tailSingleI(100), 42, "post-throw return_call still works");
})();

// ---------------------------------------------------------------------------
// 7. Cross-tier JIT interop & loop-body JIT gating:
//    - Warmed JIT-compiled caller -> tail-calling callee (i32, i64, f32, f64, void;
//      direct call & call_indirect)
//    - Tail-calling caller -> warmed JIT-compiled leaf callee
//    - Tail-calling function containing a hot loop (verifies GenerateLoopBody gating)
// ---------------------------------------------------------------------------
(function testJitCrossTierInterop() {
  const b = createBuilder();
  const sigI_I = b.addType([kWasmI32], [kWasmI32]);
  const sigII_I = b.addType([kWasmI32, kWasmI32], [kWasmI32]);
  const sigIL_L = b.addType([kWasmI32, kWasmI64], [kWasmI64]);
  const sigIF_F = b.addType([kWasmI32, kWasmF32], [kWasmF32]);
  const sigID_D = b.addType([kWasmI32, kWasmF64], [kWasmF64]);
  const sigI_V = b.addType([kWasmI32], []);
  const sigI_D = b.addType([kWasmI32], [kWasmF64]);
  const sigI_F = b.addType([kWasmI32], [kWasmF32]);

  const gSide = b.addGlobal(kWasmI32, true, [kExprI32Const, 0]);

  // f0: tailI32(n, acc) -> i32 (has return_call -> gated out of JIT)
  const fTailI32 = b.addFunc(sigII_I, [], [
    kExprGetLocal, 0, kExprI32Eqz,
    kExprIf, kWasmStmt, kExprGetLocal, 1, kExprReturn, kExprEnd,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprGetLocal, 1, kExprI32Const, 3, kExprI32Sub,
    kExprReturnCall, 0
  ]);

  // f1: tailI64(n, acc) -> i64
  const fTailI64 = b.addFunc(sigIL_L, [], [
    kExprGetLocal, 0, kExprI32Eqz,
    kExprIf, kWasmStmt, kExprGetLocal, 1, kExprReturn, kExprEnd,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprGetLocal, 1, kExprI64Const].concat(sleb32(0x12345), [kExprI64Add,
    kExprReturnCall, 1
  ]));

  // f2: tailF32(n, acc) -> f32
  const fTailF32 = b.addFunc(sigIF_F, [], [
    kExprGetLocal, 0, kExprI32Eqz,
    kExprIf, kWasmStmt, kExprGetLocal, 1, kExprReturn, kExprEnd,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprGetLocal, 1, kExprF32Const].concat(f32Bytes(-0.5), [kExprF32Add,
    kExprReturnCall, 2
  ]));

  // f3: tailF64(n, acc) -> f64
  const fTailF64 = b.addFunc(sigID_D, [], [
    kExprGetLocal, 0, kExprI32Eqz,
    kExprIf, kWasmStmt, kExprGetLocal, 1, kExprReturn, kExprEnd,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprGetLocal, 1, kExprF64Const].concat(f64Bytes(1.25), [kExprF64Add,
    kExprReturnCall, 3
  ]));

  // f4: tailVoid(n) -> void
  const fTailVoid = b.addFunc(sigI_V, [], [
    kExprGetLocal, 0, kExprI32Eqz,
    kExprIf, kWasmStmt, kExprReturn, kExprEnd,
    kExprGetGlobal, gSide, kExprI32Const, 1, kExprI32Add, kExprSetGlobal, gSide,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprReturnCall, 4
  ]);

  // f5..f9: JIT-eligible callers (no tail calls!) calling f0..f4 directly & indirectly
  b.addFunc(sigI_I, [], [
    kExprGetLocal, 0, kExprI32Const, 10,
    kExprCall, fTailI32,
    kExprGetLocal, 0, kExprI32Const, 5, kExprI32Const, 0,
    kExprCallIndirect, sigII_I, 0,
    kExprI32Add
  ], "jitCallerI32");

  b.addFunc(sigI_I, [[1, kWasmI64]], [
    kExprGetLocal, 0, kExprI64Const, 1,
    kExprCall, fTailI64,
    kExprSetLocal, 1,
    kExprGetLocal, 1, kExprI32WrapI64,
    kExprGetLocal, 1, kExprI64Const, 32, kExprI64ShrU, kExprI32WrapI64,
    kExprI32Xor
  ], "jitCallerI64");

  b.addFunc(sigI_F, [], [
    kExprGetLocal, 0, kExprF32Const].concat(f32Bytes(100.0), [
    kExprCall, fTailF32
  ]), "jitCallerF32");

  b.addFunc(sigI_D, [], [
    kExprGetLocal, 0, kExprF64Const].concat(f64Bytes(-0.5), [
    kExprCall, fTailF64
  ]), "jitCallerF64");

  b.addFunc(sigI_I, [], [
    kExprGetLocal, 0,
    kExprCall, fTailVoid,
    kExprGetGlobal, gSide
  ], "jitCallerVoid");

  // f10: JIT-eligible leaf function (warmed up via JS first so FullJit compiles it!)
  const fJitLeaf = b.addFunc(sigII_I, [], [
    kExprGetLocal, 0, kExprGetLocal, 1, kExprI32Mul, kExprI32Const, 7, kExprI32Add
  ], "jitLeaf");

  // f11: tail-calling function that counts down 20k hops and ends by tail-calling fJitLeaf
  const fTailToJitLeaf = b.addFunc(sigII_I, [], [
    kExprGetLocal, 0, kExprI32Eqz,
    kExprIf, kWasmStmt,
      kExprGetLocal, 1, kExprI32Const, 3,
      kExprReturnCall, fJitLeaf,
    kExprEnd,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprGetLocal, 1, kExprI32Const, 1, kExprI32Add,
    kExprReturnCall, 11
  ], "tailToJitLeaf");

  // f12: tail-calling function with a hot loop (verifies loop-body JIT gating)
  b.addFunc(sigII_I, [[1, kWasmI32]], [
    kExprGetLocal, 0, kExprI32Eqz,
    kExprIf, kWasmStmt, kExprGetLocal, 1, kExprReturn, kExprEnd,
    kExprI32Const, 0, kExprSetLocal, 2,
    kExprLoop, kWasmStmt,
      kExprGetLocal, 2, kExprI32Const, 1, kExprI32Add, kExprSetLocal, 2,
      kExprGetLocal, 2, kExprI32Const].concat(sleb32(50), [kExprI32LtS,
      kExprBrIf, 0,
    kExprEnd,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprGetLocal, 1, kExprGetLocal, 2, kExprI32Add,
    kExprReturnCall, 12
  ]), "tailWithHotLoop");

  // f13: 70-arg overflow target; f14: tail-calling bridge; f15: JIT caller -> f14 -> f13
  const params70Jit = [];
  for (let i = 0; i < 70; i++) params70Jit.push(kWasmI32);
  const sig70Jit = b.addType(params70Jit, [kWasmI32]);
  const fWide70Target = b.addFunc(sig70Jit, [], [
    kExprGetLocal, 0, kExprI32Eqz,
    kExprIf, kWasmStmt,
      kExprGetLocal, 1, kExprGetLocal].concat(uleb(69), [kExprI32Add,
      kExprReturn,
    kExprEnd,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprGetLocal, 1, kExprI32Const, 1, kExprI32Add
  ]).concat((function () {
    let mid = [];
    for (let i = 2; i < 70; i++) mid = mid.concat([kExprGetLocal], uleb(i));
    return mid;
  })(), [kExprReturnCall, 13]));

  let bridgeBody = [kExprGetLocal, 0, kExprGetLocal, 1];
  for (let i = 2; i < 69; i++) bridgeBody.push(kExprI32Const, 0);
  bridgeBody = bridgeBody.concat([kExprI32Const, 42, kExprReturnCall], uleb(fWide70Target));
  const fTailWideBridge = b.addFunc(sigII_I, [], bridgeBody);

  b.addFunc(sigII_I, [], [
    kExprGetLocal, 0, kExprGetLocal, 1, kExprCall, fTailWideBridge
  ], "jitCallerWide70");

  b.addTable(1, 1);
  b.addElemSegment(0, [fTailI32]);

  const inst = b.instantiate();

  // Warm up JIT leaf first so it compiles under FullJit
  for (let i = 0; i < 60; i++) {
    assertEq(inst.exports.jitLeaf(i, 3), i * 3 + 7, "warm jitLeaf");
  }
  // Now tail-call the JIT-compiled leaf after 20k hops
  assertEq(inst.exports.tailToJitLeaf(20000, 1), 20001 * 3 + 7, "20k hops -> return_call JIT-compiled leaf");

  // Warm up all JIT-compiled callers -> tail-calling callees
  let expectedSide = 0;
  for (let i = 0; i < 40; i++) {
    const n = (i === 39) ? 20000 : (10 + i);
    const expI32 = ((10 - 3 * n) + (5 - 3 * n)) | 0;
    assertEq(inst.exports.jitCallerI32(n), expI32, "jitCallerI32(" + n + ")");

    const v64 = 1 + n * 0x12345;
    const lo = (v64 >>> 0) | 0;
    const hi = Math.floor(v64 / 4294967296) | 0;
    assertEq(inst.exports.jitCallerI64(n), (lo ^ hi) | 0, "jitCallerI64(" + n + ")");

    assertEq(inst.exports.jitCallerF32(n), Math.fround(100.0 - 0.5 * n), "jitCallerF32(" + n + ")");
    assertEq(inst.exports.jitCallerF64(n), -0.5 + 1.25 * n, "jitCallerF64(" + n + ")");

    expectedSide += n;
    assertEq(inst.exports.jitCallerVoid(n), expectedSide, "jitCallerVoid(" + n + ")");
  }

  for (let i = 0; i < 20; i++) {
    const hops = (i === 19) ? 2000 : 10;
    assertEq(inst.exports.jitCallerWide70(hops, i), i + hops + 42, "jitCallerWide70(" + hops + ")");
  }

  // Hot loop inside tail-calling function (exercises GenerateLoopBody gating)
  assertEq(inst.exports.tailWithHotLoop(200, 0), 10000, "hot loop inside tail-calling function");
})();

// ---------------------------------------------------------------------------
// 8. Runtime traps mid-chain: unreachable, div-by-zero, OOB table index,
//    uninitialized null table slot, and indirect signature mismatch.
// ---------------------------------------------------------------------------
(function testRuntimeTrapsMidChain() {
  const b = createBuilder();
  const sigI_I = b.addType([kWasmI32], [kWasmI32]);
  const sigII_I = b.addType([kWasmI32, kWasmI32], [kWasmI32]);
  const sigI_F = b.addType([kWasmI32], [kWasmF32]);

  // f0: ok(n) -> n
  const fOk = b.addFunc(sigI_I, [], [kExprGetLocal, 0], "ok");
  // f1: trapUnreachable(n): countdown 5k then unreachable
  b.addFunc(sigI_I, [], [
    kExprGetLocal, 0, kExprI32Eqz,
    kExprIf, kWasmStmt, kExprUnreachable, kExprEnd,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprReturnCall, 1
  ], "trapUnreachable");

  // f2: trapDivZero(n): countdown 5k then 1 / 0
  b.addFunc(sigI_I, [], [
    kExprGetLocal, 0, kExprI32Eqz,
    kExprIf, kWasmStmt, kExprI32Const, 1, kExprI32Const, 0, kExprI32DivS, kExprReturn, kExprEnd,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprReturnCall, 2
  ], "trapDivZero");

  // f3: wrongParamSig(a, b) -> a + b (placed at table slot 2)
  const fWrongParam = b.addFunc(sigII_I, [], [kExprGetLocal, 0, kExprGetLocal, 1, kExprI32Add]);
  // f4: wrongResultSig(a) -> f32 (placed at table slot 3)
  const fWrongRes = b.addFunc(sigI_F, [], [kExprGetLocal, 0, kExprF32ConvertSI32]);

  // f5: indirectTrap(n, slot): countdown n then return_call_indirect slot (sigI_I)
  b.addFunc(sigII_I, [], [
    kExprGetLocal, 0, kExprI32Eqz,
    kExprIf, kWasmStmt,
      kExprI32Const].concat(sleb32(99), [
      kExprGetLocal, 1,
      kExprReturnCallIndirect, sigI_I, 0,
    kExprEnd,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprGetLocal, 1,
    kExprReturnCall, 5
  ]), "indirectTrap");

  // Table size 4: slot 0 = fOk, slot 1 = null (uninitialized!), slot 2 = fWrongParam, slot 3 = fWrongRes
  b.addTable(4, 4);
  b.addElemSegment(0, [fOk]);
  b.addElemSegment(2, [fWrongParam, fWrongRes]);

  const inst = b.instantiate();
  assertEq(inst.exports.indirectTrap(5000, 0), 99, "valid indirect after 5k hops");
  assertThrows(() => inst.exports.trapUnreachable(5000), WebAssembly.RuntimeError, "unreachable mid-chain");
  assertThrows(() => inst.exports.trapDivZero(5000), WebAssembly.RuntimeError, "div-by-zero mid-chain");
  assertThrows(() => inst.exports.indirectTrap(5000, 4), WebAssembly.RuntimeError, "OOB table index mid-chain");
  assertThrows(() => inst.exports.indirectTrap(5000, -1), WebAssembly.RuntimeError, "negative OOB table index mid-chain");
  assertThrows(() => inst.exports.indirectTrap(5000, 1), WebAssembly.RuntimeError, "null table slot mid-chain");
  assertThrows(() => inst.exports.indirectTrap(5000, 2), WebAssembly.RuntimeError, "indirect param signature mismatch mid-chain");
  assertThrows(() => inst.exports.indirectTrap(5000, 3), WebAssembly.RuntimeError, "indirect result signature mismatch mid-chain");

  // Confirm clean trampoline state after all traps
  assertEq(inst.exports.indirectTrap(5000, 0), 99, "post-trap indirect return_call still works");
})();

// ---------------------------------------------------------------------------
// 9. Compile-time validation, polymorphic stack, unconsumed operands, and
//    decoding error tests.
// ---------------------------------------------------------------------------
(function testValidationAndPolymorphism() {
  // 9a. Valid: unconsumed operands on stack before return_call & return_call_indirect
  //     (exercises LIFO temp register release in WasmByteCodeGenerator).
  {
    const b = createBuilder();
    const sigI_I = b.addType([kWasmI32], [kWasmI32]);
    const fId = b.addFunc(sigI_I, [], [kExprGetLocal, 0]);
    b.addTable(1, 1);
    b.addElemSegment(0, [fId]);
    b.addFunc(sigI_I, [], [
      kExprI32Const, 11,
      kExprI64Const, 22,
      kExprF64Const].concat(f64Bytes(3.5), [
      kExprGetLocal, 0,
      kExprReturnCall, fId
    ]), "unconsumedDirect");
    b.addFunc(sigI_I, [], [
      kExprI32Const, 11,
      kExprI64Const, 22,
      kExprGetLocal, 0,
      kExprI32Const, 0,
      kExprReturnCallIndirect, sigI_I, 0
    ], "unconsumedIndirect");
    // Valid: return_call inside a block with a DIFFERENT result type (f64 vs func i32)
    b.addFunc(sigI_I, [], [
      kExprBlock, kWasmF64,
        kExprGetLocal, 0,
        kExprReturnCall, fId,
      kExprEnd,
      kExprDrop,
      kExprI32Const, 0
    ], "inDifferentBlock");
    // Valid: polymorphic stack after return_call (i32.add pops 2 polymorphic i32s, leaves i32)
    b.addFunc(sigI_I, [], [
      kExprGetLocal, 0,
      kExprReturnCall, fId,
      kExprI32Add
    ], "polyAfter");
    // Valid: unreachable then return_call with matching result type
    b.addFunc(sigI_I, [], [
      kExprUnreachable,
      kExprReturnCall, fId
    ], "afterUnreachable");

    const inst = b.instantiate();
    assertEq(inst.exports.unconsumedDirect(77), 77, "unconsumedDirect");
    assertEq(inst.exports.unconsumedIndirect(88), 88, "unconsumedIndirect");
    assertEq(inst.exports.inDifferentBlock(55), 55, "inDifferentBlock");
    assertEq(inst.exports.polyAfter(66), 66, "polyAfter");
    assertThrows(() => inst.exports.afterUnreachable(1), WebAssembly.RuntimeError, "afterUnreachable traps");
  }

  function assertInvalid(bytes, label) {
    assertEq(WebAssembly.validate(bytes), false, "validate must reject: " + label);
    assertThrows(() => new WebAssembly.Module(bytes), WebAssembly.CompileError, "compile must reject: " + label);
  }

  // 9b. Mismatched return arity: void -> i32
  {
    const b = createBuilder();
    const sV = b.addType([], []);
    const sI = b.addType([], [kWasmI32]);
    const fI = b.addFunc(sI, [], [kExprI32Const, 1]);
    b.addFunc(sV, [], [kExprReturnCall, fI]);
    assertInvalid(b.toBytes(), "return_call void -> i32");
  }

  // 9c. Mismatched return arity: i32 -> void
  {
    const b = createBuilder();
    const sV = b.addType([], []);
    const sI = b.addType([], [kWasmI32]);
    const fV = b.addFunc(sV, [], [kExprNop]);
    b.addFunc(sI, [], [kExprReturnCall, fV]);
    assertInvalid(b.toBytes(), "return_call i32 -> void");
  }

  // 9d. Mismatched return types: i32 -> f32
  {
    const b = createBuilder();
    const sI = b.addType([], [kWasmI32]);
    const sF = b.addType([], [kWasmF32]);
    const fF = b.addFunc(sF, [], [kExprF32Const].concat(f32Bytes(1.0)));
    b.addFunc(sI, [], [kExprReturnCall, fF]);
    assertInvalid(b.toBytes(), "return_call i32 -> f32");
  }

  // 9e. Mismatched multi-value return arity: (i32) -> (i32, i32)
  {
    const b = createBuilder();
    const s1 = b.addType([], [kWasmI32]);
    const s2 = b.addType([], [kWasmI32, kWasmI32]);
    const f2 = b.addFunc(s2, [], [kExprI32Const, 1, kExprI32Const, 2]);
    b.addFunc(s1, [], [kExprReturnCall, f2]);
    assertInvalid(b.toBytes(), "return_call (i32) -> (i32, i32)");
  }

  // 9f. Mismatched multi-value return type order: (i32, f64) -> (f64, i32)
  {
    const b = createBuilder();
    const sA = b.addType([], [kWasmI32, kWasmF64]);
    const sB = b.addType([], [kWasmF64, kWasmI32]);
    const fB = b.addFunc(sB, [], [kExprF64Const].concat(f64Bytes(1.0), [kExprI32Const, 2]));
    b.addFunc(sA, [], [kExprReturnCall, fB]);
    assertInvalid(b.toBytes(), "return_call (i32, f64) -> (f64, i32)");
  }

  // 9g. Mismatched return signature even after unreachable!
  {
    const b = createBuilder();
    const sI = b.addType([], [kWasmI32]);
    const sD = b.addType([], [kWasmF64]);
    const fD = b.addFunc(sD, [], [kExprF64Const].concat(f64Bytes(1.0)));
    b.addFunc(sI, [], [kExprUnreachable, kExprReturnCall, fD]);
    assertInvalid(b.toBytes(), "unreachable + mismatched return_call result");
  }

  // 9h. Invalid polymorphic trailing type after return_call: leaves f32 for i32 func
  {
    const b = createBuilder();
    const sI = b.addType([], [kWasmI32]);
    const fI = b.addFunc(sI, [], [kExprI32Const, 1]);
    b.addFunc(sI, [], [kExprReturnCall, fI, kExprF32Const].concat(f32Bytes(1.5)));
    assertInvalid(b.toBytes(), "trailing f32 after return_call in i32 func");
  }

  // 9i. Mismatched callee argument type
  {
    const b = createBuilder();
    const sI_I = b.addType([kWasmI32], [kWasmI32]);
    const sV_I = b.addType([], [kWasmI32]);
    const fTarget = b.addFunc(sI_I, [], [kExprGetLocal, 0]);
    b.addFunc(sV_I, [], [kExprF32Const].concat(f32Bytes(1.0), [kExprReturnCall, fTarget]));
    assertInvalid(b.toBytes(), "return_call wrong argument type");
  }

  // 9j. Missing callee argument
  {
    const b = createBuilder();
    const sI_I = b.addType([kWasmI32], [kWasmI32]);
    const sV_I = b.addType([], [kWasmI32]);
    const fTarget = b.addFunc(sI_I, [], [kExprGetLocal, 0]);
    b.addFunc(sV_I, [], [kExprReturnCall, fTarget]);
    assertInvalid(b.toBytes(), "return_call missing argument");
  }

  // 9k. return_call out-of-bounds funcidx
  {
    const b = createBuilder();
    const sV = b.addType([], []);
    b.addFunc(sV, [], [kExprReturnCall, 99]);
    assertInvalid(b.toBytes(), "return_call OOB funcidx");
  }

  // 9l. return_call_indirect with no table
  {
    const b = createBuilder();
    const sV = b.addType([], []);
    b.addFunc(sV, [], [kExprI32Const, 0, kExprReturnCallIndirect, sV, 0]);
    assertInvalid(b.toBytes(), "return_call_indirect without table");
  }

  // 9m. return_call_indirect with invalid tableidx != 0
  {
    const b = createBuilder();
    const sV = b.addType([], []);
    b.addTable(1, 1);
    b.addFunc(sV, [], [kExprI32Const, 0, kExprReturnCallIndirect, sV, 1]);
    assertInvalid(b.toBytes(), "return_call_indirect tableidx != 0");
  }

  // 9n. return_call_indirect with mismatched result signature
  {
    const b = createBuilder();
    const sI = b.addType([], [kWasmI32]);
    const sF = b.addType([], [kWasmF32]);
    b.addTable(1, 1);
    b.addFunc(sI, [], [kExprI32Const, 0, kExprReturnCallIndirect, sF, 0]);
    assertInvalid(b.toBytes(), "return_call_indirect result mismatch");
  }

  // 9o. return_call_indirect with OOB typeidx
  {
    const b = createBuilder();
    const sV = b.addType([], []);
    b.addTable(1, 1);
    b.addFunc(sV, [], [kExprI32Const, 0, kExprReturnCallIndirect, 7, 0]);
    assertInvalid(b.toBytes(), "return_call_indirect OOB typeidx");
  }
})();

print("PASS");
