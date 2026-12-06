//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft Corporation and contributors. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// Focused tests for W2.3a: default-on -WasmMultiValue, internal WASM->WASM
// multi-value call & call_indirect, JIT caller gating, and WASM->JS imported
// multi-value iterable unpacking (reentrancy, memory.grow, errors, GC stress).
// Intentionally does NOT pass WScript.Flag("-WasmMultiValue").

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
const kExtMem = 0x02;

const kExprLoop = 0x03;
const kExprIf = 0x04;
const kExprEnd = 0x0b;
const kExprBr = 0x0c;
const kExprReturn = 0x0f;
const kExprCall = 0x10;
const kExprCallIndirect = 0x11;
const kExprDrop = 0x1a;
const kExprGetLocal = 0x20;
const kExprSetLocal = 0x21;
const kExprI32Load = 0x28;
const kExprI32Store = 0x36;
const kExprI32Const = 0x41;
const kExprI64Const = 0x42;
const kExprF32Const = 0x43;
const kExprF64Const = 0x44;
const kExprI32Eqz = 0x45;
const kExprI32LtS = 0x48;
const kExprI32Add = 0x6a;
const kExprI32Sub = 0x6b;
const kExprI32Mul = 0x6c;
const kExprI32Xor = 0x73;
const kExprI64Add = 0x7c;
const kExprI64Ior = 0x84;
const kExprI64Shl = 0x86;
const kExprI64ShrU = 0x88;
const kExprF32Add = 0x92;
const kExprF32Sub = 0x93;
const kExprF64Add = 0xa0;
const kExprF64Mul = 0xa2;
const kExprI32WrapI64 = 0xa7;
const kExprI64ExtendI32S = 0xac;
const kExprF32ConvertI32S = 0xb2;
const kExprF64ConvertI32S = 0xb7;
const kExprF64PromoteF32 = 0xbb;

function uleb(v) {
  const out = [];
  let n = v >>> 0;
  do {
    let b = n & 0x7f;
    n >>>= 7;
    if (n !== 0) b |= 0x80;
    out.push(b);
  } while (n !== 0);
  return out;
}

function sleb32(v) {
  const out = [];
  let n = v | 0;
  while (true) {
    const b = n & 0x7f;
    n >>= 7;
    if ((n === 0 && (b & 0x40) === 0) || (n === -1 && (b & 0x40) !== 0)) {
      out.push(b);
      return out;
    }
    out.push(b | 0x80);
  }
}

function i32Const(v) {
  return [kExprI32Const].concat(sleb32(v));
}

function f32Bytes(v) {
  const buf = new ArrayBuffer(4);
  new Float32Array(buf)[0] = v;
  return Array.from(new Uint8Array(buf));
}

function f64Bytes(v) {
  const buf = new ArrayBuffer(8);
  new Float64Array(buf)[0] = v;
  return Array.from(new Uint8Array(buf));
}

function encodeStr(s) {
  const bytes = [];
  for (let i = 0; i < s.length; i++) {
    bytes.push(s.charCodeAt(i) & 0xff);
  }
  return uleb(bytes.length).concat(bytes);
}

function section(id, payload) {
  return [id].concat(uleb(payload.length), payload);
}

function createBuilder() {
  const types = [];
  const imports = [];
  const funcs = [];
  const exports = [];
  const tableElems = [];
  let numImportedFuncs = 0;

  return {
    addType(params, results) {
      types.push({ params: params, results: results });
      return types.length - 1;
    },
    addImportFunc(mod, name, typeIdx) {
      imports.push({ kind: kExtFunc, mod: mod, name: name, typeIdx: typeIdx });
      return numImportedFuncs++;
    },
    addImportMemory(mod, name, min, max) {
      imports.push({ kind: kExtMem, mod: mod, name: name, min: min, max: max });
    },
    addFunc(typeIdx, locals, body, exportName) {
      const idx = numImportedFuncs + funcs.length;
      funcs.push({ typeIdx: typeIdx, locals: locals, body: body });
      if (exportName !== undefined) {
        exports.push({ name: exportName, kind: kExtFunc, idx: idx });
      }
      return idx;
    },
    addExportFunc(name, idx) {
      exports.push({ name: name, kind: kExtFunc, idx: idx });
    },
    setTable(indices) {
      for (let i = 0; i < indices.length; i++) {
        tableElems.push(indices[i]);
      }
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

      if (tableElems.length > 0) {
        const p = [1, kAnyFunc, 1].concat(uleb(tableElems.length), uleb(tableElems.length));
        bytes = bytes.concat(section(4, p));
      }

      if (exports.length > 0) {
        let p = uleb(exports.length);
        for (let i = 0; i < exports.length; i++) {
          const e = exports[i];
          p = p.concat(encodeStr(e.name), [e.kind], uleb(e.idx));
        }
        bytes = bytes.concat(section(7, p));
      }

      if (tableElems.length > 0) {
        let p = [1, 0, kExprI32Const, 0, kExprEnd].concat(uleb(tableElems.length));
        for (let i = 0; i < tableElems.length; i++) {
          p = p.concat(uleb(tableElems[i]));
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
//   ch -WasmMultiValue- test/wasm/multivalue_internal.js -args expect-disabled
if (typeof WScript !== "undefined" && WScript.Arguments &&
    WScript.Arguments.length > 0 && WScript.Arguments[0] === "expect-disabled") {
  const b = createBuilder();
  const sig = b.addType([], [kWasmI32, kWasmI32]);
  b.addFunc(sig, [], [kExprI32Const, 1, kExprI32Const, 2], "pair");
  const bytes = b.toBytes();
  assertEq(WebAssembly.validate(bytes), false, "multi-value must fail validate under -WasmMultiValue-");
  assertThrows(() => new WebAssembly.Module(bytes), WebAssembly.CompileError, "multi-value compile under -WasmMultiValue-");
  print("PASS (disabled)");
  WScript.Quit(0);
}

// ---------------------------------------------------------------------------
// 1. Internal WASM->WASM call & call_indirect: 2, 3, and 5 mixed results,
//    chained calls, live multi-value temps on stack, recursion, JIT callers.
// ---------------------------------------------------------------------------
(function testInternalCalls() {
  const b = createBuilder();

  const sigII_I = b.addType([kWasmI32, kWasmI32], [kWasmI32]);
  const sigI_I = b.addType([kWasmI32], [kWasmI32]);
  const sigPairII = b.addType([kWasmI32], [kWasmI32, kWasmI32]);
  const sigPairII_II = b.addType([kWasmI32, kWasmI32], [kWasmI32, kWasmI32]);
  const sigTripleIFD = b.addType([kWasmI32], [kWasmI32, kWasmF32, kWasmF64]);
  const sigFiveMixed = b.addType([kWasmI32], [kWasmI32, kWasmI64, kWasmF32, kWasmF64, kWasmI32]);
  const sigFiveOut = b.addType([kWasmI32], [kWasmI32, kWasmI32, kWasmI32, kWasmF32, kWasmF64, kWasmI32]);
  const sigFiveOutInd = b.addType([kWasmI32, kWasmI32], [kWasmI32, kWasmI32, kWasmI32, kWasmF32, kWasmF64, kWasmI32]);
  const sigConsumeThree = b.addType([kWasmI32, kWasmF32, kWasmF64], [kWasmF64, kWasmI32]);
  const sigChainedOut = b.addType([kWasmI32], [kWasmF64, kWasmI32]);
  const sigI64Pair = b.addType([kWasmI32], [kWasmI64, kWasmI64]);

  // fn 0: pair(x) -> (x + 1, x * 3)
  const fnPair = b.addFunc(sigPairII, [], [
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Add,
    kExprGetLocal, 0, kExprI32Const, 3, kExprI32Mul,
  ], "pair");

  // fn 1: triple(x) -> (x + 10, f32(x) + 0.5, f64(x) * 2.25)
  const fnTriple = b.addFunc(sigTripleIFD, [], [].concat(
    [kExprGetLocal, 0, kExprI32Const, 10, kExprI32Add],
    [kExprGetLocal, 0, kExprF32ConvertI32S, kExprF32Const], f32Bytes(0.5), [kExprF32Add],
    [kExprGetLocal, 0, kExprF64ConvertI32S, kExprF64Const], f64Bytes(2.25), [kExprF64Mul]
  ), "triple");

  // fn 2: fiveMixed(x) -> (x + 1, (int64(x) << 33) | 0x55AA, f32(-x) - 0.25, f64(x) + 0.125, x ^ 0x5A)
  const fnFive = b.addFunc(sigFiveMixed, [], [].concat(
    [kExprGetLocal, 0, kExprI32Const, 1, kExprI32Add],
    [kExprGetLocal, 0, kExprI64ExtendI32S, kExprI64Const, 33, kExprI64Shl],
    [kExprI64Const, 0xaa, 0xab, 0x01, kExprI64Ior],
    [kExprI32Const, 0, kExprGetLocal, 0, kExprI32Sub, kExprF32ConvertI32S, kExprF32Const], f32Bytes(0.25), [kExprF32Sub],
    [kExprGetLocal, 0, kExprF64ConvertI32S, kExprF64Const], f64Bytes(0.125), [kExprF64Add],
    [kExprGetLocal, 0], i32Const(0x5a), [kExprI32Xor]
  ));

  // fn 3: consumeThree(a:i32, b:f32, c:f64) -> (c + f64(b) + f64(a), a * 2)
  const fnConsumeThree = b.addFunc(sigConsumeThree, [], [
    kExprGetLocal, 2,
    kExprGetLocal, 1, kExprF64PromoteF32, kExprF64Add,
    kExprGetLocal, 0, kExprF64ConvertI32S, kExprF64Add,
    kExprGetLocal, 0, kExprI32Const, 2, kExprI32Mul,
  ]);

  // fn 4: recursive fibPair(n) -> (fib(n), fib(n + 1))
  const fnFibPair = b.addFunc(sigPairII, [[2, kWasmI32]], [
    kExprGetLocal, 0, kExprI32Eqz,
    kExprIf, kWasmStmt,
      kExprI32Const, 0,
      kExprI32Const, 1,
      kExprReturn,
    kExprEnd,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprCall, 4,
    kExprSetLocal, 2, // fib(n)
    kExprSetLocal, 1, // fib(n-1)
    kExprGetLocal, 2,
    kExprGetLocal, 1, kExprGetLocal, 2, kExprI32Add,
  ], "fibPair");

  // fn 5: recursive i64 pair: (sum(1..n), sum(1..n) << 32)
  const fnI64Pair = b.addFunc(sigI64Pair, [[2, kWasmI64]], [
    kExprGetLocal, 0, kExprI32Eqz,
    kExprIf, kWasmStmt,
      kExprI64Const, 0,
      kExprI64Const, 0,
      kExprReturn,
    kExprEnd,
    kExprGetLocal, 0, kExprI32Const, 1, kExprI32Sub,
    kExprCall, 5,
    kExprSetLocal, 2,
    kExprSetLocal, 1,
    kExprGetLocal, 1, kExprGetLocal, 0, kExprI64ExtendI32S, kExprI64Add,
    kExprGetLocal, 2,
    kExprGetLocal, 0, kExprI64ExtendI32S, kExprI64Const, 32, kExprI64Shl, kExprI64Add,
  ]);

  // fn 6: single-value dummy for signature mismatch test
  const fnSingle = b.addFunc(sigI_I, [], [kExprGetLocal, 0]);

  b.addFunc(sigI_I, [], [
    kExprGetLocal, 0,
    kExprCall, fnPair,
    kExprI32Add,
  ], "callPairDirect");

  b.addFunc(sigII_I, [[4, kWasmI32]], [].concat(
    [kExprGetLocal, 0, kExprCall, fnPair],
    [kExprGetLocal, 1, kExprCall, fnPair],
    [kExprSetLocal, 5, kExprSetLocal, 4, kExprSetLocal, 3, kExprSetLocal, 2],
    [kExprGetLocal, 2], i32Const(1), [kExprI32Mul],
    [kExprGetLocal, 3], i32Const(10), [kExprI32Mul, kExprI32Add],
    [kExprGetLocal, 4], i32Const(100), [kExprI32Mul, kExprI32Add],
    [kExprGetLocal, 5], i32Const(1000), [kExprI32Mul, kExprI32Add]
  ), "callPairTwoLive");

  b.addFunc(sigFiveOut, [[2, kWasmI32], [1, kWasmI64], [1, kWasmF32], [1, kWasmF64]], [
    kExprGetLocal, 0,
    kExprCall, fnFive,
    kExprSetLocal, 2,
    kExprSetLocal, 5,
    kExprSetLocal, 4,
    kExprSetLocal, 3,
    kExprSetLocal, 1,
    kExprGetLocal, 1,
    kExprGetLocal, 3, kExprI32WrapI64,
    kExprGetLocal, 3, kExprI64Const, 32, kExprI64ShrU, kExprI32WrapI64,
    kExprGetLocal, 4,
    kExprGetLocal, 5,
    kExprGetLocal, 2,
  ], "callFiveDirect");

  b.addFunc(sigChainedOut, [], [
    kExprGetLocal, 0,
    kExprCall, fnTriple,
    kExprCall, fnConsumeThree,
  ], "callChained");

  b.addFunc(sigPairII, [[2, kWasmI64]], [
    kExprGetLocal, 0,
    kExprCall, fnI64Pair,
    kExprSetLocal, 2,
    kExprSetLocal, 1,
    kExprGetLocal, 1, kExprI32WrapI64,
    kExprGetLocal, 2, kExprI64Const, 32, kExprI64ShrU, kExprI32WrapI64,
  ], "callI64Pair");

  b.setTable([fnPair, fnTriple, fnFive, fnSingle]);

  b.addFunc(sigPairII_II, [], [
    kExprGetLocal, 0,
    kExprGetLocal, 1,
    kExprCallIndirect, sigPairII, 0,
  ], "callPairIndirect");

  b.addFunc(sigFiveOutInd, [[2, kWasmI32], [1, kWasmI64], [1, kWasmF32], [1, kWasmF64]], [
    kExprGetLocal, 0,
    kExprGetLocal, 1,
    kExprCallIndirect, sigFiveMixed, 0,
    kExprSetLocal, 3,
    kExprSetLocal, 6,
    kExprSetLocal, 5,
    kExprSetLocal, 4,
    kExprSetLocal, 2,
    kExprGetLocal, 2,
    kExprGetLocal, 4, kExprI32WrapI64,
    kExprGetLocal, 4, kExprI64Const, 32, kExprI64ShrU, kExprI32WrapI64,
    kExprGetLocal, 5,
    kExprGetLocal, 6,
    kExprGetLocal, 3,
  ], "callFiveIndirect");

  const fnHotCaller = b.addFunc(sigI_I, [[2, kWasmI32]], [
    kExprLoop, kWasmStmt,
      kExprGetLocal, 1,
      kExprGetLocal, 0,
      kExprI32LtS,
      kExprIf, kWasmStmt,
        kExprGetLocal, 1,
        kExprCall, fnPair,
        kExprI32Add,
        kExprGetLocal, 1,
        kExprI32Const, 0,
        kExprCallIndirect, sigPairII, 0,
        kExprI32Sub,
        kExprI32Add,
        kExprGetLocal, 2,
        kExprI32Add,
        kExprSetLocal, 2,
        kExprGetLocal, 1, kExprI32Const, 1, kExprI32Add, kExprSetLocal, 1,
        kExprBr, 1,
      kExprEnd,
    kExprEnd,
    kExprGetLocal, 2,
  ], "hotCaller");

  b.addFunc(sigI_I, [], [
    kExprGetLocal, 0,
    kExprCall, fnHotCaller,
    kExprI32Const, 7,
    kExprI32Add,
  ], "jitOuterCaller");

  const exp = b.instantiate().exports;

  assertEq(exp.callPairDirect(5), (5 + 1) + (5 * 3), "callPairDirect(5)");
  assertEq(exp.callPairTwoLive(4, 7), 5 + 12 * 10 + 8 * 100 + 21 * 1000, "callPairTwoLive(4, 7)");
  assertArrayEq(exp.callFiveDirect(12), [13, 0x55aa, 24, -12.25, 12.125, 12 ^ 0x5a], "callFiveDirect(12)");
  assertArrayEq(exp.callFiveIndirect(12, 2), [13, 0x55aa, 24, -12.25, 12.125, 12 ^ 0x5a], "callFiveIndirect(12, 2)");
  assertArrayEq(exp.callChained(4), [27.5, 28], "callChained(4)");
  assertArrayEq(exp.fibPair(0), [0, 1], "fibPair(0)");
  assertArrayEq(exp.fibPair(10), [55, 89], "fibPair(10)");
  assertArrayEq(exp.fibPair(20), [6765, 10946], "fibPair(20)");
  assertArrayEq(exp.callI64Pair(100), [5050, 5050], "callI64Pair(100)");

  assertArrayEq(exp.callPairIndirect(9, 0), [10, 27], "callPairIndirect(9, 0)");
  assertThrows(() => exp.callPairIndirect(9, 1), WebAssembly.RuntimeError, "callPairIndirect sig mismatch (triple)");
  assertThrows(() => exp.callPairIndirect(9, 3), WebAssembly.RuntimeError, "callPairIndirect sig mismatch (single)");
  assertThrows(() => exp.callPairIndirect(9, 99), WebAssembly.RuntimeError, "callPairIndirect OOB");

  for (let rep = 0; rep < 20; rep++) {
    assertEq(exp.hotCaller(50), 50 * 51, "hotCaller(50) rep " + rep);
    assertEq(exp.jitOuterCaller(50), 50 * 51 + 7, "jitOuterCaller(50) rep " + rep);
  }
})();

// ---------------------------------------------------------------------------
// 2. Cross-module multi-value WASM function import (direct WasmScriptFunction)
// ---------------------------------------------------------------------------
(function testCrossModuleWasmImport() {
  const bA = createBuilder();
  const sigA = bA.addType([kWasmI32], [kWasmI32, kWasmF64, kWasmI32]);
  bA.addFunc(sigA, [], [].concat(
    [kExprGetLocal, 0, kExprI32Const, 3, kExprI32Add],
    [kExprGetLocal, 0, kExprF64ConvertI32S, kExprF64Const], f64Bytes(0.5), [kExprF64Add],
    [kExprGetLocal, 0, kExprI32Const, 7, kExprI32Mul]
  ), "produce");
  const instA = bA.instantiate();

  const bB = createBuilder();
  const sigB = bB.addType([kWasmI32], [kWasmI32, kWasmF64, kWasmI32]);
  const impIdx = bB.addImportFunc("a", "produce", sigB);
  bB.setTable([impIdx]);
  bB.addFunc(sigB, [], [kExprGetLocal, 0, kExprCall, impIdx], "viaDirect");
  bB.addFunc(sigB, [], [kExprGetLocal, 0, kExprI32Const, 0, kExprCallIndirect, sigB, 0], "viaIndirect");

  const instB = bB.instantiate({ a: { produce: instA.exports.produce } });
  assertArrayEq(instB.exports.viaDirect(6), [9, 6.5, 42], "cross-module direct");
  assertArrayEq(instB.exports.viaIndirect(6), [9, 6.5, 42], "cross-module indirect");
})();

// ---------------------------------------------------------------------------
// 3. WASM->JS imported multi-value return unpacking: Arrays, custom iterators,
//    generators, coercions, re-exported import thunks, error & arity checks.
// ---------------------------------------------------------------------------
(function testJsImportMultiValue() {
  let behavior = null;

  const b = createBuilder();
  const sigI_I = b.addType([kWasmI32], [kWasmI32]);
  const sigV_I = b.addType([], [kWasmI32]);
  const sigII = b.addType([kWasmI32], [kWasmI32, kWasmI32]);
  const sigIFD = b.addType([kWasmI32], [kWasmI32, kWasmF32, kWasmF64]);
  const sigIL = b.addType([], [kWasmI32, kWasmI64]);

  const impII = b.addImportFunc("env", "getII", sigII);
  const impIFD = b.addImportFunc("env", "getIFD", sigIFD);
  const impIL = b.addImportFunc("env", "getIL", sigIL);

  b.addExportFunc("reexportII", impII);
  b.addFunc(sigII, [], [kExprGetLocal, 0, kExprCall, impII], "callII");
  b.addFunc(sigI_I, [], [kExprGetLocal, 0, kExprCall, impII, kExprI32Add], "sumII");
  b.addFunc(sigIFD, [], [kExprGetLocal, 0, kExprCall, impIFD], "callIFD");
  b.addFunc(sigV_I, [], [kExprCall, impIL, kExprDrop], "callIL");

  const exp = b.instantiate({
    env: {
      getII(x) { return behavior(x); },
      getIFD(x) { return behavior(x); },
      getIL() { return behavior(); },
    }
  }).exports;

  behavior = (x) => [x + 1, x * 2];
  assertArrayEq(exp.callII(15), [16, 30], "JS import Array callII");
  assertEq(exp.sumII(15), 46, "JS import Array sumII");
  assertArrayEq(exp.reexportII(15), [16, 30], "JS import re-exported thunk");

  const coerceOrder = [];
  behavior = (x) => [
    { valueOf() { coerceOrder.push(0); return x + 100; } },
    { valueOf() { coerceOrder.push(1); return 1.5; } },
    "3.25",
  ];
  assertArrayEq(exp.callIFD(5), [105, 1.5, 3.25], "JS import mixed coercion");
  assertArrayEq(coerceOrder, [0, 1], "JS import coercion order");

  behavior = (x) => ({
    [Symbol.iterator]() {
      const vals = [x * 3, x - 4];
      let idx = 0;
      return {
        next() {
          if (idx < vals.length) {
            return { value: vals[idx++], done: false };
          }
          return { value: undefined, done: true };
        }
      };
    }
  });
  assertArrayEq(exp.callII(10), [30, 6], "JS import custom iterable");

  behavior = function*(x) {
    yield x + 7;
    yield 2.5;
    yield -9.75;
  };
  assertArrayEq(exp.callIFD(3), [10, 2.5, -9.75], "JS import generator");

  const nonIterables = [
    undefined,
    null,
    42,
    true,
    {},
    { [Symbol.iterator]: 123 },
    { [Symbol.iterator]() { return 99; } },
    { [Symbol.iterator]() { return { next: 42 }; } },
    { [Symbol.iterator]() { return { next() { return 7; } }; } },
  ];
  for (let i = 0; i < nonIterables.length; i++) {
    behavior = () => nonIterables[i];
    assertThrows(() => exp.callII(1), TypeError, "non-iterable #" + i);
  }

  behavior = () => [];
  assertThrows(() => exp.callII(1), TypeError, "under-length empty");
  behavior = () => [1];
  assertThrows(() => exp.callII(1), TypeError, "under-length 1 of 2");
  behavior = () => [1, 2];
  assertThrows(() => exp.callIFD(1), TypeError, "under-length 2 of 3");
  behavior = () => [1, 2, 3];
  assertThrows(() => exp.callII(1), TypeError, "over-length 3 of 2");

  let genClosed = false;
  behavior = function*() {
    try {
      let n = 0;
      while (true) {
        yield n++;
      }
    } finally {
      genClosed = true;
    }
  };
  assertThrows(() => exp.callII(1), TypeError, "infinite generator over-length");
  assertEq(genClosed, true, "infinite generator must be closed via IteratorClose");

  behavior = () => { throw new RangeError("import-boom"); };
  assertEq(assertThrows(() => exp.callII(1), RangeError, "throwing import").message, "import-boom", "import msg");

  behavior = () => ({ get [Symbol.iterator]() { throw new RangeError("iter-getter"); } });
  assertEq(assertThrows(() => exp.callII(1), RangeError, "throwing Symbol.iterator getter").message, "iter-getter", "iter msg");

  behavior = () => ({ [Symbol.iterator]() { return { next() { throw new RangeError("next-boom"); } }; } });
  assertEq(assertThrows(() => exp.callII(1), RangeError, "throwing next()").message, "next-boom", "next msg");

  behavior = () => ({
    [Symbol.iterator]() {
      let i = 0;
      return {
        next() {
          if (i++ === 0) return { done: false, value: 1 };
          return { done: false, get value() { throw new RangeError("value-getter"); } };
        }
      };
    }
  });
  assertEq(assertThrows(() => exp.callII(1), RangeError, "throwing value getter").message, "value-getter", "value msg");

  behavior = () => [1, { valueOf() { throw new RangeError("valueOf-boom"); } }];
  assertEq(assertThrows(() => exp.callII(1), RangeError, "throwing valueOf()").message, "valueOf-boom", "valueOf msg");

  behavior = () => [1, 2];
  assertThrows(() => exp.callIL(), TypeError, "i64 in multi-value JS import");
})();

// ---------------------------------------------------------------------------
// 4. Reentrant JS import calling back into WASM, growing memory, and GC stress
// ---------------------------------------------------------------------------
(function testReentrantMemoryGrowAndGc() {
  const mem = new WebAssembly.Memory({ initial: 1, maximum: 8 });
  let exportsRef = null;
  let garbage = [];

  const b = createBuilder();
  b.addImportMemory("env", "mem", 1, 8);
  const sigI_I = b.addType([kWasmI32], [kWasmI32]);
  const sigPairII = b.addType([kWasmI32], [kWasmI32, kWasmI32]);
  const sigTuple = b.addType([kWasmI32], [kWasmI32, kWasmF64, kWasmI32]);
  const sigRunOut = b.addType([kWasmI32], [kWasmI32, kWasmF64, kWasmI32, kWasmI32, kWasmI32]);
  const impGrowAndReturn = b.addImportFunc("env", "growAndReturn", sigTuple);

  b.addFunc(sigPairII, [], [
    kExprGetLocal, 0, kExprI32Const, 11, kExprI32Add,
    kExprGetLocal, 0, kExprI32Const, 22, kExprI32Add,
  ], "reentrantTarget");

  b.addFunc(sigRunOut, [[2, kWasmI32], [1, kWasmF64]], [].concat(
    i32Const(0), [kExprGetLocal, 0], i32Const(1000), [kExprI32Add, kExprI32Store, 2, 0],
    [kExprGetLocal, 0, kExprCall, impGrowAndReturn],
    [kExprSetLocal, 2, kExprSetLocal, 3, kExprSetLocal, 1],
    [kExprGetLocal, 1, kExprGetLocal, 3, kExprGetLocal, 2],
    i32Const(0), [kExprI32Load, 2, 0],
    i32Const(65536), [kExprI32Load, 2, 0]
  ), "runReentrant");

  const fnSingleMiddle = b.addFunc(sigI_I, [[2, kWasmI32]], [
    kExprGetLocal, 0,
    kExprCall, impGrowAndReturn,
    kExprSetLocal, 2,
    kExprDrop,
    kExprSetLocal, 1,
    kExprGetLocal, 1, kExprGetLocal, 2, kExprI32Add,
  ]);

  b.addFunc(sigI_I, [[1, kWasmI32]], [].concat(
    i32Const(0), [kExprGetLocal, 0, kExprI32Store, 2, 0],
    [kExprGetLocal, 0, kExprCall, fnSingleMiddle, kExprSetLocal, 1],
    i32Const(0), [kExprI32Load, 2, 0],
    i32Const(131072), [kExprI32Load, 2, 0],
    [kExprI32Add, kExprGetLocal, 1, kExprI32Add]
  ), "jitOuterMemGrow");

  let growTargetPages = 2;
  const inst = b.instantiate({
    env: {
      mem: mem,
      growAndReturn(x) {
        return {
          [Symbol.iterator]() {
            let step = 0;
            return {
              next() {
                garbage = new Array(32);
                for (let j = 0; j < 32; j++) {
                  garbage[j] = { tag: "mv", x: x + j };
                }
                if (step === 0) {
                  step++;
                  const re = exportsRef.reentrantTarget(x);
                  assertArrayEq(re, [x + 11, x + 22], "reentrantTarget inside iterator");
                  return { done: false, value: re[0] + re[1] };
                }
                if (step === 1) {
                  step++;
                  while ((mem.buffer.byteLength >>> 16) < growTargetPages) {
                    const prevPages = mem.grow(1);
                    assert(prevPages >= 1, "mem.grow(1) succeeded");
                  }
                  const view = new Int32Array(mem.buffer);
                  view[65536 >> 2] = 0x123456 + x;
                  if (mem.buffer.byteLength >= 196608) {
                    view[131072 >> 2] = 0x777 + x;
                  }
                  return { done: false, value: { valueOf() { return x + 0.5; } } };
                }
                if (step === 2) {
                  step++;
                  return { done: false, value: x * 5 };
                }
                return { done: true, value: undefined };
              }
            };
          }
        };
      }
    }
  });
  exportsRef = inst.exports;

  for (let i = 0; i < 200; i++) {
    const res = inst.exports.runReentrant(i);
    assertArrayEq(res, [(i + 11) + (i + 22), i + 0.5, i * 5, i + 1000, 0x123456 + i], "runReentrant(" + i + ")");
  }

  growTargetPages = 3;
  for (let i = 0; i < 20; i++) {
    const expected = i + (0x777 + i) + ((i + 11) + (i + 22) + i * 5);
    assertEq(inst.exports.jitOuterMemGrow(i), expected, "jitOuterMemGrow(" + i + ")");
  }
})();

print("PASS");
