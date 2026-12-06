//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// Focused standalone tests for W2.5:
// - WebAssembly.Global constructor, prototype, descriptors, value, valueOf, Symbol.toStringTag
// - Mutable global import/export and shared cross-instance state (Interpreter + FullJit + GlobOpt)
// - JS-BigInt-to-i64 across all JS <-> WASM boundaries (single-value, multi-value, globals, imports)
// - Reentrancy (valueOf calling memory.grow / mutating globals / re-entering WASM) and GC lifetime

function assert(cond, msg) {
  if (!cond) {
    throw new Error("Assertion failed: " + msg);
  }
}

function assertEq(actual, expected, msg) {
  if (!Object.is(actual, expected)) {
    throw new Error(
      "Assertion failed (" + msg + "): expected " + String(expected) +
      " (" + typeof expected + "), got " + String(actual) + " (" + typeof actual + ")"
    );
  }
}

function assertArrayEq(actual, expected, msg) {
  assert(Array.isArray(actual), msg + " (expected Array)");
  assertEq(actual.length, expected.length, msg + " (length)");
  for (let i = 0; i < expected.length; i++) {
    assertEq(actual[i], expected[i], msg + "[" + i + "]");
  }
}

function assertThrows(fn, ErrorCtor, msg) {
  let threw = false;
  let caught = null;
  try {
    fn();
  } catch (e) {
    threw = true;
    caught = e;
  }
  if (!threw) {
    throw new Error("Expected " + ErrorCtor.name + " to be thrown (" + msg + ")");
  }
  if (!(caught instanceof ErrorCtor)) {
    throw new Error(
      "Expected " + ErrorCtor.name + " (" + msg + "), got " +
      (caught && caught.constructor ? caught.constructor.name : typeof caught) + ": " + caught
    );
  }
  return caught;
}

// Minimal self-contained WebAssembly binary encoder
const kTypeI32 = 0x7f;
const kTypeI64 = 0x7e;
const kTypeF32 = 0x7d;
const kTypeF64 = 0x7c;
const kFuncType = 0x60;
const kExtFunc = 0x00;
const kExtMem = 0x02;
const kExtGlobal = 0x03;

const kExprLoop = 0x03;
const kExprEnd = 0x0b;
const kExprBrIf = 0x0d;
const kExprCall = 0x10;
const kExprDrop = 0x1a;
const kExprLocalGet = 0x20;
const kExprLocalSet = 0x21;
const kExprGlobalGet = 0x23;
const kExprGlobalSet = 0x24;
const kExprI32Load = 0x28;
const kExprI32Store = 0x36;
const kExprI32Const = 0x41;
const kExprI64Const = 0x42;
const kExprF32Const = 0x43;
const kExprF64Const = 0x44;
const kExprI32LtS = 0x48;
const kExprI32Add = 0x6a;
const kExprI64Add = 0x7c;
const kExprF32Add = 0x92;
const kExprF64Add = 0xa0;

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

function sleb64(v) {
  const out = [];
  let n = BigInt.asIntN(64, BigInt(v));
  let more = true;
  while (more) {
    let b = Number(n & 0x7fn);
    n >>= 7n;
    if ((n === 0n && (b & 0x40) === 0) || (n === -1n && (b & 0x40) !== 0)) {
      more = false;
    } else {
      b |= 0x80;
    }
    out.push(b);
  }
  return out;
}

function f32Bytes(v) {
  const ab = new ArrayBuffer(4);
  new Float32Array(ab)[0] = v;
  return Array.from(new Uint8Array(ab));
}

function f64Bytes(v) {
  const ab = new ArrayBuffer(8);
  new Float64Array(ab)[0] = v;
  return Array.from(new Uint8Array(ab));
}

function encodeStr(s) {
  const bytes = [];
  for (let i = 0; i < s.length; i++) {
    bytes.push(s.charCodeAt(i) & 0x7f);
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
  const memories = [];
  const globals = [];
  const exports = [];
  let importFuncCount = 0;
  let importGlobalCount = 0;

  return {
    addType(params, results) {
      const idx = types.length;
      types.push({ params, results });
      return idx;
    },
    addImportFunc(mod, name, typeIdx) {
      const idx = importFuncCount++;
      imports.push({ mod, name, kind: kExtFunc, typeIdx });
      return idx;
    },
    addImportMemory(mod, name, min, max) {
      imports.push({ mod, name, kind: kExtMem, min, max });
      return 0;
    },
    addImportGlobal(mod, name, valType, mutable) {
      const idx = importGlobalCount++;
      imports.push({ mod, name, kind: kExtGlobal, valType, mutable: mutable ? 1 : 0 });
      return idx;
    },
    addMemory(min, max) {
      memories.push({ min, max });
      return 0;
    },
    addGlobal(valType, mutable, initExprBytes) {
      const idx = importGlobalCount + globals.length;
      globals.push({ valType, mutable: mutable ? 1 : 0, init: initExprBytes });
      return idx;
    },
    addFunc(typeIdx, locals, body, exportName) {
      const idx = importFuncCount + funcs.length;
      funcs.push({ typeIdx, locals, body });
      if (exportName !== undefined) {
        exports.push({ name: exportName, kind: kExtFunc, idx });
      }
      return idx;
    },
    addExport(name, kind, idx) {
      exports.push({ name, kind, idx });
    },
    toBytes() {
      let bytes = [0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00];
      if (types.length > 0) {
        let p = uleb(types.length);
        for (const t of types) {
          p = p.concat([kFuncType], uleb(t.params.length), t.params, uleb(t.results.length), t.results);
        }
        bytes = bytes.concat(section(1, p));
      }
      if (imports.length > 0) {
        let p = uleb(imports.length);
        for (const imp of imports) {
          p = p.concat(encodeStr(imp.mod), encodeStr(imp.name), [imp.kind]);
          if (imp.kind === kExtFunc) {
            p = p.concat(uleb(imp.typeIdx));
          } else if (imp.kind === kExtMem) {
            p = imp.max !== undefined
              ? p.concat([1], uleb(imp.min), uleb(imp.max))
              : p.concat([0], uleb(imp.min));
          } else if (imp.kind === kExtGlobal) {
            p = p.concat([imp.valType, imp.mutable]);
          }
        }
        bytes = bytes.concat(section(2, p));
      }
      if (funcs.length > 0) {
        let p = uleb(funcs.length);
        for (const f of funcs) {
          p = p.concat(uleb(f.typeIdx));
        }
        bytes = bytes.concat(section(3, p));
      }
      if (memories.length > 0) {
        let p = uleb(memories.length);
        for (const m of memories) {
          p = m.max !== undefined
            ? p.concat([1], uleb(m.min), uleb(m.max))
            : p.concat([0], uleb(m.min));
        }
        bytes = bytes.concat(section(5, p));
      }
      if (globals.length > 0) {
        let p = uleb(globals.length);
        for (const g of globals) {
          p = p.concat([g.valType, g.mutable], g.init, [kExprEnd]);
        }
        bytes = bytes.concat(section(6, p));
      }
      if (exports.length > 0) {
        let p = uleb(exports.length);
        for (const e of exports) {
          p = p.concat(encodeStr(e.name), [e.kind], uleb(e.idx));
        }
        bytes = bytes.concat(section(7, p));
      }
      if (funcs.length > 0) {
        let p = uleb(funcs.length);
        for (const f of funcs) {
          let body = uleb(f.locals.length);
          for (const loc of f.locals) {
            body = body.concat(uleb(loc[0]), [loc[1]]);
          }
          body = body.concat(f.body, [kExprEnd]);
          p = p.concat(uleb(body.length), body);
        }
        bytes = bytes.concat(section(10, p));
      }
      return new Uint8Array(bytes);
    },
    compile() {
      return new WebAssembly.Module(this.toBytes());
    },
    instantiate(importObj) {
      return new WebAssembly.Instance(this.compile(), importObj || {});
    }
  };
}

// ===========================================================================
// 1. WebAssembly.Global constructor, prototype, descriptors, value/valueOf
// ===========================================================================
(function testGlobalApiSurface() {
  assertEq(typeof WebAssembly.Global, "function", "Global is function");
  assertEq(WebAssembly.Global.name, "Global", "Global.name");
  assertEq(WebAssembly.Global.length, 1, "Global.length");
  assertEq(Object.getPrototypeOf(WebAssembly.Global), Function.prototype, "Global proto is Function.prototype");

  const globalDesc = Object.getOwnPropertyDescriptor(WebAssembly, "Global");
  assertEq(globalDesc.writable, true, "Global writable");
  assertEq(globalDesc.enumerable, false, "Global non-enumerable");
  assertEq(globalDesc.configurable, true, "Global configurable");

  const protoDesc = Object.getOwnPropertyDescriptor(WebAssembly.Global, "prototype");
  assertEq(protoDesc.writable, false, "prototype non-writable");
  assertEq(protoDesc.enumerable, false, "prototype non-enumerable");
  assertEq(protoDesc.configurable, false, "prototype non-configurable");

  const ctorDesc = Object.getOwnPropertyDescriptor(WebAssembly.Global.prototype, "constructor");
  assertEq(ctorDesc.value, WebAssembly.Global, "prototype.constructor");
  assertEq(ctorDesc.writable, true, "constructor writable");
  assertEq(ctorDesc.enumerable, false, "constructor non-enumerable");
  assertEq(ctorDesc.configurable, true, "constructor configurable");

  const valueOfDesc = Object.getOwnPropertyDescriptor(WebAssembly.Global.prototype, "valueOf");
  assertEq(typeof valueOfDesc.value, "function", "valueOf fn");
  assertEq(valueOfDesc.value.name, "valueOf", "valueOf name");
  assertEq(valueOfDesc.value.length, 0, "valueOf length");
  assertEq(valueOfDesc.writable, true, "valueOf writable");
  assertEq(valueOfDesc.enumerable, true, "valueOf enumerable");
  assertEq(valueOfDesc.configurable, true, "valueOf configurable");

  const valDesc = Object.getOwnPropertyDescriptor(WebAssembly.Global.prototype, "value");
  assertEq(valDesc.enumerable, true, "value enumerable");
  assertEq(valDesc.configurable, true, "value configurable");
  assertEq(typeof valDesc.get, "function", "value getter fn");
  assertEq(valDesc.get.name, "get value", "value getter name");
  assertEq(valDesc.get.length, 0, "value getter length");
  assertEq(typeof valDesc.set, "function", "value setter fn");
  assertEq(valDesc.set.name, "set value", "value setter name");
  assertEq(valDesc.set.length, 1, "value setter length");

  // Must use new
  assertThrows(() => WebAssembly.Global({ value: "i32" }), TypeError, "call without new");
  assertThrows(() => new WebAssembly.Global(), TypeError, "missing descriptor");
  for (const badDesc of [undefined, null, false, true, 0, 1, NaN, "", "i32", Symbol(), {}]) {
    assertThrows(() => new WebAssembly.Global(badDesc), TypeError, "bad descriptor: " + String(badDesc));
  }
  for (const badType of ["v128", "i16", "i128", "f16", "u32", "u64", "i32\0", "ref", ""]) {
    assertThrows(() => new WebAssembly.Global({ value: badType }), TypeError, "bad value type: " + badType);
  }

  // Descriptor evaluation order: mutable -> value -> value.toString() -> init valueOf()
  const order = [];
  const gOrd = new WebAssembly.Global(
    {
      get value() {
        order.push("value");
        return { toString() { order.push("value.toString"); return "i64"; } };
      },
      get mutable() {
        order.push("mutable");
        return true;
      }
    },
    {
      valueOf() {
        order.push("init.valueOf");
        return 77n;
      }
    }
  );
  assertArrayEq(order, ["mutable", "value", "value.toString", "init.valueOf"], "WebIDL evaluation order");
  assertEq(gOrd.value, 77n, "ordered init value");
  assertEq(Object.prototype.toString.call(gOrd), "[object WebAssembly.Global]", "Symbol.toStringTag");
  assertEq(gOrd[Symbol.toStringTag], "WebAssembly.Global", "Symbol.toStringTag value");

  // Default values & explicit undefined
  assertEq(new WebAssembly.Global({ value: "i32" }).value, 0, "i32 default");
  assertEq(new WebAssembly.Global({ value: "i32" }, undefined).value, 0, "i32 explicit undefined");
  assertEq(new WebAssembly.Global({ value: "i64" }).value, 0n, "i64 default");
  assertEq(new WebAssembly.Global({ value: "i64" }, undefined).value, 0n, "i64 explicit undefined");
  assertEq(new WebAssembly.Global({ value: "f32" }).value, 0, "f32 default");
  assertEq(new WebAssembly.Global({ value: "f64" }).value, 0, "f64 default");

  // Coercions & wraparound
  assertEq(new WebAssembly.Global({ value: "i32" }, 0x100000001).value, 1, "i32 wrap");
  assertEq(new WebAssembly.Global({ value: "i32" }, -1).valueOf(), -1, "i32 valueOf");
  assertEq(new WebAssembly.Global({ value: "f32" }, 1.5).value, 1.5, "f32 exact");
  assertEq(new WebAssembly.Global({ value: "f32" }, 1.1).value, Math.fround(1.1), "f32 rounding");
  assertEq(new WebAssembly.Global({ value: "f64" }, -0).value, -0, "f64 -0");

  // i64 BigInt wraparound & edge cases
  const i64Cases = [
    [0n, 0n],
    [-1n, -1n],
    [0x7fffffffffffffffn, 0x7fffffffffffffffn],
    [-0x8000000000000000n, -0x8000000000000000n],
    [1n << 64n, 0n],
    [(1n << 64n) - 1n, -1n],
    [1n << 63n, -0x8000000000000000n],
    [-(1n << 63n) - 1n, 0x7fffffffffffffffn],
    [-(1n << 64n) + 42n, 42n],
    [(1n << 100n) + 0x123456789abcdef0n, 0x123456789abcdef0n],
    [true, 1n],
    [false, 0n],
    ["-9223372036854775808", -0x8000000000000000n],
    ["0xffffffffffffffff", -1n],
    [{ valueOf() { return -42n; } }, -42n]
  ];
  for (const [input, expected] of i64Cases) {
    const g = new WebAssembly.Global({ value: "i64", mutable: true }, input);
    assertEq(g.value, expected, "i64 ctor " + String(input));
    assertEq(g.valueOf(), expected, "i64 valueOf " + String(input));
  }

  // Non-BigInt i64 rejections
  for (const badI64 of [0, 1, -1, NaN, null, Symbol(), { valueOf() { return 5; } }]) {
    assertThrows(() => new WebAssembly.Global({ value: "i64" }, badI64), TypeError, "i64 ctor rejects " + String(badI64));
  }
  assertThrows(() => new WebAssembly.Global({ value: "i64" }, "not-a-bigint"), SyntaxError, "i64 ctor bad string");

  // Immutable setter MUST throw TypeError BEFORE coercing RHS
  for (const type of ["i32", "i64", "f32", "f64"]) {
    const imm = new WebAssembly.Global({ value: type, mutable: false });
    let coerced = false;
    const probe = {
      [Symbol.toPrimitive]() {
        coerced = true;
        return type === "i64" ? 1n : 1;
      },
      valueOf() {
        coerced = true;
        return type === "i64" ? 1n : 1;
      }
    };
    assertThrows(() => { imm.value = probe; }, TypeError, "immutable " + type + " setter throws");
    assertEq(coerced, false, "immutable " + type + " must not coerce RHS");
  }

  // Mutable setter missing arg & bad i64 value
  const mutI32 = new WebAssembly.Global({ value: "i32", mutable: true }, 10);
  assertThrows(() => valDesc.set.call(mutI32), TypeError, "setter without arg");
  mutI32.value = 99;
  assertEq(mutI32.value, 99, "mutI32 updated");

  const mutI64 = new WebAssembly.Global({ value: "i64", mutable: true }, 123n);
  assertThrows(() => { mutI64.value = undefined; }, TypeError, "mutI64 set undefined");
  assertThrows(() => { mutI64.value = 456; }, TypeError, "mutI64 set Number");
  assertEq(mutI64.value, 123n, "mutI64 unchanged after failed set");
  mutI64.value = -0x8000000000000000n;
  assertEq(mutI64.value, -0x8000000000000000n, "mutI64 updated to INT64_MIN");

  // Branding checks
  for (const badThis of [undefined, null, 0, "x", {}, WebAssembly.Global, WebAssembly.Global.prototype]) {
    assertThrows(() => valDesc.get.call(badThis), TypeError, "getter brand");
    assertThrows(() => valDesc.set.call(badThis, 0), TypeError, "setter brand");
    assertThrows(() => WebAssembly.Global.prototype.valueOf.call(badThis), TypeError, "valueOf brand");
  }

  // Subclassing
  class SubGlobal extends WebAssembly.Global {}
  const sg = new SubGlobal({ value: "i64", mutable: true }, 55n);
  assert(sg instanceof SubGlobal, "subclass instanceof SubGlobal");
  assert(sg instanceof WebAssembly.Global, "subclass instanceof WebAssembly.Global");
  assertEq(sg.value, 55n, "subclass get");
  sg.value = 88n;
  assertEq(sg.value, 88n, "subclass set");
})();

// ===========================================================================
// 2. Mutable Global Import/Export, Cross-Instance Sharing, Linking & GlobOpt
// ===========================================================================
(function testCrossInstanceSharingAndGlobOpt() {
  // Compile error: global.set on immutable global
  const badImm = createBuilder();
  const sigV_I = badImm.addType([kTypeI32], []);
  badImm.addGlobal(kTypeI32, false, [kExprI32Const, ...sleb32(1)]);
  badImm.addFunc(sigV_I, [], [kExprLocalGet, 0, kExprGlobalSet, 0], "bad");
  assertThrows(() => badImm.compile(), WebAssembly.CompileError, "global.set on immutable internal global");

  const badImmExt = createBuilder();
  const sigV_I2 = badImmExt.addType([kTypeI32], []);
  badImmExt.addImportGlobal("e", "g", kTypeI32, false);
  badImmExt.addFunc(sigV_I2, [], [kExprLocalGet, 0, kExprGlobalSet, 0], "bad");
  assertThrows(() => badImmExt.compile(), WebAssembly.CompileError, "global.set on immutable imported global");

  // Instance A exports mutable globals of all 4 types (plus duplicate export of gI32)
  const bA = createBuilder();
  const sigGetI32 = bA.addType([], [kTypeI32]);
  const sigSetI32 = bA.addType([kTypeI32], []);
  const sigGetI64 = bA.addType([], [kTypeI64]);
  const sigSetI64 = bA.addType([kTypeI64], []);
  const sigGetF32 = bA.addType([], [kTypeF32]);
  const sigSetF32 = bA.addType([kTypeF32], []);
  const sigGetF64 = bA.addType([], [kTypeF64]);
  const sigSetF64 = bA.addType([kTypeF64], []);

  const gI32 = bA.addGlobal(kTypeI32, true, [kExprI32Const, ...sleb32(10)]);
  const gI64 = bA.addGlobal(kTypeI64, true, [kExprI64Const, ...sleb64(100n)]);
  const gF32 = bA.addGlobal(kTypeF32, true, [kExprF32Const, ...f32Bytes(1.5)]);
  const gF64 = bA.addGlobal(kTypeF64, true, [kExprF64Const, ...f64Bytes(2.25)]);
  const gPriv = bA.addGlobal(kTypeI32, true, [kExprI32Const, ...sleb32(7)]);

  bA.addExport("gI32", kExtGlobal, gI32);
  bA.addExport("gI32Alias", kExtGlobal, gI32);
  bA.addExport("gI64", kExtGlobal, gI64);
  bA.addExport("gF32", kExtGlobal, gF32);
  bA.addExport("gF64", kExtGlobal, gF64);

  bA.addFunc(sigGetI32, [], [kExprGlobalGet, gI32], "getI32");
  bA.addFunc(sigSetI32, [], [kExprLocalGet, 0, kExprGlobalSet, gI32], "setI32");
  bA.addFunc(sigGetI64, [], [kExprGlobalGet, gI64], "getI64");
  bA.addFunc(sigSetI64, [], [kExprLocalGet, 0, kExprGlobalSet, gI64], "setI64");
  bA.addFunc(sigGetF32, [], [kExprGlobalGet, gF32], "getF32");
  bA.addFunc(sigSetF32, [], [kExprLocalGet, 0, kExprGlobalSet, gF32], "setF32");
  bA.addFunc(sigGetF64, [], [kExprGlobalGet, gF64], "getF64");
  bA.addFunc(sigSetF64, [], [kExprLocalGet, 0, kExprGlobalSet, gF64], "setF64");
  bA.addFunc(sigGetI32, [], [kExprGlobalGet, gPriv, kExprI32Const, 1, kExprI32Add, kExprGlobalSet, gPriv, kExprGlobalGet, gPriv], "incPriv");

  const instA = bA.instantiate();
  assert(instA.exports.gI32 instanceof WebAssembly.Global, "exported global is WebAssembly.Global");
  assertEq(instA.exports.gI32, instA.exports.gI32Alias, "duplicate export preserves identity");

  // Instance B imports A's globals + A's setters + a JS mutator, testing GlobOpt reload & alias invalidation
  const bB = createBuilder();
  const sV_V = bB.addType([], []);
  const sI32_I32 = bB.addType([kTypeI32], [kTypeI32]);
  const sI64_I64 = bB.addType([kTypeI64], [kTypeI64]);
  const sF32_F32 = bB.addType([kTypeF32], [kTypeF32]);
  const sF64_F64 = bB.addType([kTypeF64], [kTypeF64]);

  const fBumpFromA = bB.addImportFunc("a", "bumpA", sV_V);
  const fBumpFromJS = bB.addImportFunc("js", "bumpJS", sV_V);
  const bGI32 = bB.addImportGlobal("a", "gI32", kTypeI32, true);
  const bGI32Alias = bB.addImportGlobal("a", "gI32Alias", kTypeI32, true);
  const bGI64 = bB.addImportGlobal("a", "gI64", kTypeI64, true);
  const bGF32 = bB.addImportGlobal("a", "gF32", kTypeF32, true);
  const bGF64 = bB.addImportGlobal("a", "gF64", kTypeF64, true);
  bB.addExport("reexpI64", kExtGlobal, bGI64);

  // GlobOpt test 1: read gI32, call bumpA (which mutates gI32 in instA), read gI32 again,
  // call bumpJS (which mutates gI32.value from JS), read gI32 again -> return sum.
  bB.addFunc(sI32_I32, [[1, kTypeI32]], [
    kExprGlobalGet, bGI32,
    kExprLocalSet, 1,
    kExprCall, fBumpFromA,
    kExprLocalGet, 1,
    kExprGlobalGet, bGI32,
    kExprI32Add,
    kExprLocalSet, 1,
    kExprCall, fBumpFromJS,
    kExprLocalGet, 1,
    kExprGlobalGet, bGI32,
    kExprI32Add,
    kExprLocalGet, 0,
    kExprI32Add
  ], "reloadAcrossCalls");

  // GlobOpt test 2: aliased imports (bGI32 and bGI32Alias refer to the SAME WebAssembly.Global!)
  // Inside a loop: load bGI32, store to bGI32Alias, load bGI32 again. Must NOT CSE!
  bB.addFunc(sI32_I32, [[2, kTypeI32]], [
    kExprI32Const, 0, kExprLocalSet, 1, // i = 0
    kExprI32Const, 0, kExprLocalSet, 2, // acc = 0
    kExprLoop, 0x40,
      kExprGlobalGet, bGI32,
      kExprI32Const, 1,
      kExprI32Add,
      kExprGlobalSet, bGI32Alias,
      kExprLocalGet, 2,
      kExprGlobalGet, bGI32,
      kExprI32Add,
      kExprLocalSet, 2,
      kExprLocalGet, 1,
      kExprI32Const, 1,
      kExprI32Add,
      kExprLocalSet, 1,
      kExprLocalGet, 1,
      kExprLocalGet, 0,
      kExprI32LtS,
      kExprBrIf, 0,
    kExprEnd,
    kExprLocalGet, 2
  ], "aliasedLoop");

  // Mutate i64/f32/f64 shared globals in B
  bB.addFunc(sI64_I64, [], [
    kExprGlobalGet, bGI64,
    kExprLocalGet, 0,
    kExprI64Add,
    kExprGlobalSet, bGI64,
    kExprGlobalGet, bGI64
  ], "addI64");

  bB.addFunc(sF32_F32, [], [
    kExprGlobalGet, bGF32,
    kExprLocalGet, 0,
    kExprF32Add,
    kExprGlobalSet, bGF32,
    kExprGlobalGet, bGF32
  ], "addF32");

  bB.addFunc(sF64_F64, [], [
    kExprGlobalGet, bGF64,
    kExprLocalGet, 0,
    kExprF64Add,
    kExprGlobalSet, bGF64,
    kExprGlobalGet, bGF64
  ], "addF64");

  // Helper in A to bump gI32 by 10
  const bA2 = createBuilder();
  const sV = bA2.addType([], []);
  const gA2 = bA2.addImportGlobal("m", "g", kTypeI32, true);
  bA2.addFunc(sV, [], [kExprGlobalGet, gA2, kExprI32Const, 10, kExprI32Add, kExprGlobalSet, gA2], "bump");
  const instA2 = bA2.instantiate({ m: { g: instA.exports.gI32 } });

  const instB = bB.instantiate({
    a: {
      bumpA: instA2.exports.bump,
      gI32: instA.exports.gI32,
      gI32Alias: instA.exports.gI32,
      gI64: instA.exports.gI64,
      gF32: instA.exports.gF32,
      gF64: instA.exports.gF64
    },
    js: {
      bumpJS() {
        instA.exports.gI32.value += 100;
      }
    }
  });

  assertEq(instB.exports.reexpI64, instA.exports.gI64, "re-exported imported global keeps identity");

  // Warm up to hit FullJit + GlobOpt
  for (let iter = 0; iter < 150; iter++) {
    instA.exports.gI32.value = iter;
    const sum = instB.exports.reloadAcrossCalls(5);
    // reads: iter + (iter + 10) + (iter + 110) + 5 = 3*iter + 125
    assertEq(sum, 3 * iter + 125, "reloadAcrossCalls iter=" + iter);
    assertEq(instA.exports.getI32(), iter + 110, "instA sees mutated gI32 iter=" + iter);

    instA.exports.setI32(0);
    const loopSum = instB.exports.aliasedLoop(10);
    // 1 + 2 + ... + 10 = 55
    assertEq(loopSum, 55, "aliasedLoop iter=" + iter);
    assertEq(instA.exports.gI32.value, 10, "aliasedLoop final gI32 iter=" + iter);
  }

  // Verify i64/f32/f64 sharing across JS, A, and B
  instA.exports.setI64(0x7ffffffffffffff0n);
  assertEq(instA.exports.gI64.value, 0x7ffffffffffffff0n, "JS sees A setI64");
  assertEq(instB.exports.addI64(16n), -0x8000000000000000n, "B wraps i64 to INT64_MIN");
  assertEq(instA.exports.getI64(), -0x8000000000000000n, "A sees B i64 mutation");
  assertEq(instA.exports.gI64.value, -0x8000000000000000n, "JS sees B i64 mutation");
  instA.exports.gI64.value = -1n;
  assertEq(instA.exports.getI64(), -1n, "A sees JS i64 mutation");

  assertEq(instB.exports.addF32(2.5), 4.0, "f32 shared add");
  assertEq(instA.exports.getF32(), 4.0, "A sees f32 mutation");
  instA.exports.gF32.value = 10.25;
  assertEq(instA.exports.getF32(), 10.25, "A sees JS f32 mutation");

  assertEq(instB.exports.addF64(3.75), 6.0, "f64 shared add");
  assertEq(instA.exports.getF64(), 6.0, "A sees f64 mutation");
  instA.exports.gF64.value = -12.5;
  assertEq(instA.exports.getF64(), -12.5, "A sees JS f64 mutation");

  // Private internal global still works independently
  assertEq(instA.exports.incPriv(), 8, "internal private global 1");
  assertEq(instA.exports.incPriv(), 9, "internal private global 2");

  // Plain immutable i64 BigInt import + extended const expr initialization
  const bConst = createBuilder();
  const sGet64 = bConst.addType([], [kTypeI64]);
  const gImp64 = bConst.addImportGlobal("m", "g64", kTypeI64, false);
  const gDerived = bConst.addGlobal(kTypeI64, false, [kExprGlobalGet, gImp64, kExprI64Const, ...sleb64(10n), kExprI64Add]);
  bConst.addExport("g64", kExtGlobal, gImp64);
  bConst.addExport("derived", kExtGlobal, gDerived);
  bConst.addFunc(sGet64, [], [kExprGlobalGet, gDerived], "getDerived");

  const modConst = bConst.compile();
  const instPlain = new WebAssembly.Instance(modConst, { m: { g64: 0x1000000000000n } });
  assertEq(instPlain.exports.g64.value, 0x1000000000000n, "plain BigInt imported i64 global");
  assertEq(instPlain.exports.derived.value, 0x100000000000an, "derived i64 const expr global");
  assertEq(instPlain.exports.getDerived(), 0x100000000000an, "func reads derived i64 global");

  // LinkError checks
  assertThrows(() => new WebAssembly.Instance(modConst, { m: { g64: 42 } }), WebAssembly.LinkError, "Number for i64 global -> LinkError");
  assertThrows(() => new WebAssembly.Instance(modConst, { m: { g64: "42" } }), WebAssembly.LinkError, "String for i64 global -> LinkError");
  assertThrows(() => new WebAssembly.Instance(modConst, { m: { g64: new WebAssembly.Global({ value: "i64", mutable: true }, 1n) } }), WebAssembly.LinkError, "mutable Global for immutable import -> LinkError");
  assertThrows(() => new WebAssembly.Instance(modConst, { m: { g64: new WebAssembly.Global({ value: "i32", mutable: false }, 1) } }), WebAssembly.LinkError, "i32 Global for i64 import -> LinkError");

  const bMutImp = createBuilder();
  bMutImp.addImportGlobal("m", "g", kTypeI64, true);
  const modMutImp = bMutImp.compile();
  assertThrows(() => new WebAssembly.Instance(modMutImp, { m: { g: 5n } }), WebAssembly.LinkError, "primitive BigInt for mutable i64 import -> LinkError");
  assertThrows(() => new WebAssembly.Instance(modMutImp, { m: { g: new WebAssembly.Global({ value: "i64", mutable: false }, 5n) } }), WebAssembly.LinkError, "immutable Global for mutable import -> LinkError");
})();

// ===========================================================================
// 3. JS-BigInt-to-i64 across Exported Calls, JS Imports, and Multi-Value
// ===========================================================================
(function testBigIntBoundaries() {
  let lastImportArgType = null;
  let importBehavior = (x) => x + 1n;
  let multiImportBehavior = () => [7, 0x7fffffffffffffffn, -0x8000000000000000n];

  const b = createBuilder();
  const sigL_L = b.addType([kTypeI64], [kTypeI64]);
  const sigLL_L = b.addType([kTypeI64, kTypeI64], [kTypeI64]);
  const sigL_V = b.addType([kTypeI64], []);
  const sigV_V = b.addType([], []);
  const sigV_L = b.addType([], [kTypeI64]);
  const sigMultiRet = b.addType([kTypeI64], [kTypeI32, kTypeI64, kTypeI64]);
  const sigV_Multi = b.addType([], [kTypeI32, kTypeI64, kTypeI64]);

  const fImpL_L = b.addImportFunc("env", "roundtrip", sigL_L);
  const fImpV_L = b.addImportFunc("env", "getL", sigV_L);
  const fImpMulti = b.addImportFunc("env", "getMulti", sigV_Multi);

  b.addFunc(sigLL_L, [], [kExprLocalGet, 0, kExprLocalGet, 1, kExprI64Add], "add64");
  b.addFunc(sigL_L, [], [kExprLocalGet, 0, kExprCall, fImpL_L], "callJsRoundtrip");
  // Constant i64 arg to JS import (guards against GlobOpt ToVar -> TaggedInt bug!)
  b.addFunc(sigV_L, [], [kExprI64Const, ...sleb64(42n), kExprCall, fImpL_L], "callJsConst42");
  // Dropped i64 return from JS import (guards against DeadStore deleting ToBigInt side effect!)
  b.addFunc(sigV_V, [], [kExprCall, fImpV_L, kExprDrop], "dropJsI64");
  // Multi-value i64 export (BoxWasmMultiResult)
  b.addFunc(sigMultiRet, [], [
    kExprI32Const, ...sleb32(99),
    kExprLocalGet, 0,
    kExprLocalGet, 0, kExprI64Const, ...sleb64(1n), kExprI64Add
  ], "multiExport");
  // Multi-value i64 JS import unpacking (OP_UnpackMultiRet)
  b.addFunc(sigV_Multi, [], [kExprCall, fImpMulti], "multiImport");

  const inst = b.instantiate({
    env: {
      roundtrip(x) {
        lastImportArgType = typeof x;
        return importBehavior(x);
      },
      getL() {
        return importBehavior(0n);
      },
      getMulti() {
        return multiImportBehavior();
      }
    }
  });

  // Warm up single-value JS <-> WASM i64 calls (Interpreter + FullJit!)
  for (let i = 0; i < 150; i++) {
    const a = BigInt(i) * 0x100000001n;
    const c = -0x8000000000000000n + BigInt(i);
    assertEq(inst.exports.add64(a, c), BigInt.asIntN(64, a + c), "add64 iter=" + i);

    importBehavior = (x) => x + 5n;
    assertEq(inst.exports.callJsRoundtrip(a), BigInt.asIntN(64, a + 5n), "callJsRoundtrip iter=" + i);
    assertEq(lastImportArgType, "bigint", "JS import received BigInt iter=" + i);

    assertEq(inst.exports.callJsConst42(), 47n, "callJsConst42 iter=" + i);
    assertEq(lastImportArgType, "bigint", "const i64.const 42 passed as BigInt, not Number");
  }

  // Signed wraparound & invalid args on JS -> WASM export
  assertEq(inst.exports.add64(0x7fffffffffffffffn, 1n), -0x8000000000000000n, "export wrap INT64_MAX+1");
  assertEq(inst.exports.add64(1n << 64n, -1n), -1n, "export wrap 2**64 + -1");
  assertEq(inst.exports.add64({ valueOf() { return 10n; } }, "20"), 30n, "export valueOf + string BigInt");
  assertThrows(() => inst.exports.add64(1, 2n), TypeError, "export Number arg throws TypeError");
  assertThrows(() => inst.exports.add64(1n), TypeError, "export missing i64 arg throws TypeError");
  assertThrows(() => inst.exports.add64(undefined, 1n), TypeError, "export undefined i64 arg throws TypeError");
  assertThrows(() => inst.exports.add64(null, 1n), TypeError, "export null i64 arg throws TypeError");

  // Dropped i64 return from JS import MUST still coerce and run side effects / throw TypeError
  let droppedSideEffect = 0;
  importBehavior = () => ({ valueOf() { droppedSideEffect++; return 7n; } });
  for (let i = 0; i < 150; i++) {
    inst.exports.dropJsI64();
  }
  assertEq(droppedSideEffect, 150, "dropped i64 return ran valueOf in interp and FullJit");
  importBehavior = () => 123;
  assertThrows(() => inst.exports.dropJsI64(), TypeError, "dropped i64 return returning Number throws TypeError");

  // Multi-value i64 export (BoxWasmMultiResult)
  assertArrayEq(
    inst.exports.multiExport(0x7fffffffffffffffn),
    [99, 0x7fffffffffffffffn, -0x8000000000000000n],
    "multiExport i64 wraparound"
  );

  // Multi-value i64 import unpacking (OP_UnpackMultiRet)
  assertArrayEq(
    inst.exports.multiImport(),
    [7, 0x7fffffffffffffffn, -0x8000000000000000n],
    "multiImport array i64"
  );
  multiImportBehavior = function* () {
    yield 11;
    yield { valueOf() { return (1n << 64n) - 1n; } };
    yield "-9223372036854775808";
  };
  assertArrayEq(
    inst.exports.multiImport(),
    [11, -1n, -0x8000000000000000n],
    "multiImport generator + valueOf + string i64"
  );
  multiImportBehavior = () => [1, 2, 3n];
  assertThrows(() => inst.exports.multiImport(), TypeError, "multiImport Number for i64 throws TypeError");
})();

// ===========================================================================
// 4. Reentrancy (valueOf -> memory.grow + global mutation) & GC Lifetime
// ===========================================================================
(function testReentrancyAndGcLifetime() {
  const mem = new WebAssembly.Memory({ initial: 1, maximum: 16 });
  const sharedG = new WebAssembly.Global({ value: "i64", mutable: true }, 0n);
  let exportsRef = null;
  let growTargetPages = 2;
  let garbage = [];

  const b = createBuilder();
  const sV_L = b.addType([], [kTypeI64]);
  const sL_L = b.addType([kTypeI64], [kTypeI64]);
  const sI_L = b.addType([kTypeI32], [kTypeI64]);

  b.addImportMemory("env", "mem", 1, 16);
  const gIdx = b.addImportGlobal("env", "g", kTypeI64, true);
  const fImpGrow = b.addImportFunc("env", "growInValueOf", sV_L);

  b.addFunc(sL_L, [], [
    kExprGlobalGet, gIdx,
    kExprLocalGet, 0,
    kExprI64Add,
    kExprGlobalSet, gIdx,
    kExprGlobalGet, gIdx
  ], "addGlobal");

  // Calls JS import whose returned object's valueOf() grows memory AND mutates sharedG AND re-enters WASM.
  // After Conv_VTL / WasmBigIntToInt64 returns, reads BOTH linear memory at offset 65536 (new page!)
  // AND global.get gIdx (proving BuildHeapBufferReload + OpUseAllFields after ToBigInt in FullJit!).
  b.addFunc(sI_L, [[1, kTypeI64]], [
    kExprI32Const, 0, kExprLocalGet, 0, kExprI32Store, 2, 0,
    kExprCall, fImpGrow,
    kExprLocalSet, 1,
    // Read page 0 [0] and page 1 [65536] after grow in valueOf!
    kExprI32Const, 0, kExprI32Load, 2, 0,
    kExprI32Const, ...sleb32(65536), kExprI32Load, 2, 0,
    kExprI32Add,
    kExprDrop,
    // Combine coerced i64 + updated shared global + value written to grown page
    kExprLocalGet, 1,
    kExprGlobalGet, gIdx,
    kExprI64Add,
    kExprI32Const, ...sleb32(65536), kExprI32Load, 2, 0,
    // sign-extend i32 via 0xac (i64.extend_s/i32)
    0xac,
    kExprI64Add
  ], "runReentrant");

  const inst = b.instantiate({
    env: {
      mem: mem,
      g: sharedG,
      growInValueOf() {
        return {
          valueOf() {
            // Allocate garbage to stress GC during coercion
            garbage = new Array(64);
            for (let j = 0; j < 64; j++) {
              garbage[j] = { idx: j, s: "gc-reent-" + j };
            }
            while ((mem.buffer.byteLength >>> 16) < growTargetPages) {
              mem.grow(1);
            }
            const view = new Int32Array(mem.buffer);
            view[65536 >> 2] = 0x12345;
            // Mutate shared global via reentrant WASM call
            exportsRef.addGlobal(1000n);
            return 7n;
          }
        };
      }
    }
  });
  exportsRef = inst.exports;

  // Run enough iterations to cover both Interpreter and FullJit!
  for (let i = 0; i < 150; i++) {
    if (i === 50) growTargetPages = 4;
    if (i === 100) growTargetPages = 6;
    sharedG.value = BigInt(i);
    const res = inst.exports.runReentrant(i);
    // local1 (7n) + sharedG (BigInt(i) + 1000n) + mem[65536] (0x12345n)
    assertEq(res, 7n + BigInt(i) + 1000n + 0x12345n, "runReentrant iter=" + i);
  }

  // Reentrant valueOf on exported call arg mutating global and growing memory
  sharedG.value = 50n;
  const reentArg = {
    valueOf() {
      if ((mem.buffer.byteLength >>> 16) < 7) {
        mem.grow(1);
      }
      sharedG.value = 200n;
      return 25n;
    }
  };
  assertEq(inst.exports.addGlobal(reentArg), 225n, "reentrant arg valueOf");

  // Reentrant Global setter: valueOf mutates global, outer setter commits coerced value;
  // throwing valueOf leaves prior value intact.
  sharedG.value = 10n;
  sharedG.value = {
    valueOf() {
      sharedG.value = 999n;
      return 42n;
    }
  };
  assertEq(sharedG.value, 42n, "reentrant setter commits coerced value");
  assertThrows(() => {
    sharedG.value = { valueOf() { throw new RangeError("setter-boom"); } };
  }, RangeError, "throwing setter valueOf");
  assertEq(sharedG.value, 42n, "throwing setter preserves previous value");

  // GC lifetime test 1: drop Module, Instance, and JS Global ref; retain ONLY exported function
  let orphanFn = (function makeOrphanFn() {
    const b2 = createBuilder();
    const s = b2.addType([], [kTypeI64]);
    const g = b2.addGlobal(kTypeI64, true, [kExprI64Const, ...sleb64(500n)]);
    b2.addExport("g", kExtGlobal, g);
    b2.addFunc(s, [], [
      kExprGlobalGet, g,
      kExprI64Const, ...sleb64(1n),
      kExprI64Add,
      kExprGlobalSet, g,
      kExprGlobalGet, g
    ], "inc");
    const ins = b2.instantiate();
    return ins.exports.inc;
  })();

  // GC lifetime test 2: drop Module, Instance, and functions; retain ONLY exported Global
  let orphanGlobal = (function makeOrphanGlobal() {
    const b3 = createBuilder();
    const g = b3.addGlobal(kTypeI64, true, [kExprI64Const, ...sleb64(-900n)]);
    b3.addExport("g", kExtGlobal, g);
    const ins = b3.instantiate();
    return ins.exports.g;
  })();

  for (let i = 0; i < 200; i++) {
    const junk = new Array(128);
    for (let j = 0; j < 128; j++) junk[j] = { a: i, b: j };
    assertEq(orphanFn(), 501n + BigInt(i), "orphanFn survives GC iter=" + i);
    orphanGlobal.value = orphanGlobal.value + 1n;
    assertEq(orphanGlobal.value, -899n + BigInt(i), "orphanGlobal survives GC iter=" + i);
  }
})();

print("PASS");
