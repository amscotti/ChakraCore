//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft Corporation and contributors. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// Standalone tests for WebAssembly Extended Constant Expressions (-WasmExtendedConst).

function uleb(v) {
    var out = [];
    do {
        var b = v & 0x7f;
        v >>>= 7;
        if (v !== 0) b |= 0x80;
        out.push(b);
    } while (v !== 0);
    return out;
}

function sleb32(v) {
    v |= 0;
    var out = [];
    while (true) {
        var b = v & 0x7f;
        v >>= 7;
        if ((v === 0 && (b & 0x40) === 0) || (v === -1 && (b & 0x40) !== 0)) {
            out.push(b);
            return out;
        }
        out.push(b | 0x80);
    }
}

// Encode a 64-bit signed integer given as (lo32, hi32) unsigned 32-bit halves.
function sleb64(lo, hi) {
    lo >>>= 0;
    hi >>>= 0;
    var out = [];
    for (var i = 0; i < 10; ++i) {
        var b = lo & 0x7f;
        var newLo = ((lo >>> 7) | (hi << 25)) >>> 0;
        var newHi = (hi >> 7) >>> 0;
        var done = (newLo === 0 && newHi === 0 && (b & 0x40) === 0) ||
                   (newLo === 0xffffffff && newHi === 0xffffffff && (b & 0x40) !== 0);
        lo = newLo;
        hi = newHi;
        if (done) {
            out.push(b);
            return out;
        }
        out.push(b | 0x80);
    }
    throw new Error("sleb64 overflow");
}

function strBytes(s) {
    var out = uleb(s.length);
    for (var i = 0; i < s.length; ++i) out.push(s.charCodeAt(i));
    return out;
}

function section(id, payload) {
    return [id].concat(uleb(payload.length), payload);
}

function moduleBytes(sections) {
    var bytes = [0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00];
    for (var i = 0; i < sections.length; ++i) {
        bytes = bytes.concat(sections[i]);
    }
    return new Uint8Array(bytes);
}

// Opcodes & types
var T_I32 = 0x7f;
var T_I64 = 0x7e;
var T_F32 = 0x7d;
var T_F64 = 0x7c;
var T_FUNCREF = 0x70;
var T_FUNC = 0x60;

var OP_END = 0x0b;
var OP_NOP = 0x01;
var OP_CALL_INDIRECT = 0x11;
var OP_LOCAL_GET = 0x20;
var OP_GLOBAL_GET = 0x23;
var OP_I32_LOAD8_U = 0x2d;
var OP_I32_CONST = 0x41;
var OP_I64_CONST = 0x42;
var OP_F32_CONST = 0x43;
var OP_I32_CTZ = 0x68;
var OP_I32_ADD = 0x6a;
var OP_I32_SUB = 0x6b;
var OP_I32_MUL = 0x6c;
var OP_I32_DIV_S = 0x6d;
var OP_I64_ADD = 0x7c;
var OP_I64_SUB = 0x7d;
var OP_I64_MUL = 0x7e;
var OP_I64_SHR_U = 0x88;
var OP_F32_ADD = 0x92;
var OP_I32_WRAP_I64 = 0xa7;

function assertEq(actual, expected, msg) {
    if (actual !== expected) {
        throw new Error("FAIL [" + msg + "]: expected " + expected + ", got " + actual);
    }
}

function assertCompileError(bytes, label) {
    if (WebAssembly.validate(bytes) !== false) {
        throw new Error("FAIL [" + label + "]: WebAssembly.validate unexpectedly returned true");
    }
    var threw = false;
    try {
        new WebAssembly.Module(bytes);
    } catch (e) {
        if (!(e instanceof WebAssembly.CompileError)) {
            throw new Error("FAIL [" + label + "]: expected CompileError, got " + e);
        }
        threw = true;
    }
    if (!threw) {
        throw new Error("FAIL [" + label + "]: new WebAssembly.Module unexpectedly succeeded");
    }
}

function makeGlobalModule(valType, initExprBytes, imports) {
    var sections = [];
    if (imports && imports.length > 0) {
        var impPayload = uleb(imports.length);
        for (var i = 0; i < imports.length; ++i) {
            var imp = imports[i];
            impPayload = impPayload.concat(strBytes(imp.mod), strBytes(imp.name), [0x03, imp.type, imp.mut ? 1 : 0]);
        }
        sections.push(section(2, impPayload));
    }
    var globPayload = [1, valType, 0].concat(initExprBytes);
    sections.push(section(6, globPayload));
    return moduleBytes(sections);
}

var modeDisabled = (typeof WScript !== "undefined" && WScript.Arguments && WScript.Arguments.indexOf("disabled") >= 0);

// Basic i32.add global module used for flag-on / flag-off probe.
var probeAddBytes = makeGlobalModule(
    T_I32,
    [OP_I32_CONST].concat(sleb32(10), [OP_I32_CONST], sleb32(32), [OP_I32_ADD, OP_END]),
    null
);

if (modeDisabled) {
    // Under -WasmExtendedConst-, extended const ops must be rejected, while MVP const still works.
    assertCompileError(probeAddBytes, "disabled: i32.add in global init");
    var mvpBytes = makeGlobalModule(T_I32, [OP_I32_CONST].concat(sleb32(7), [OP_END]), null);
    assertEq(WebAssembly.validate(mvpBytes), true, "disabled: MVP i32.const still valid");
    print("PASSED");
} else {
    assertEq(WebAssembly.validate(probeAddBytes), true, "default-on: i32.add valid");

    // 1. i32 & i64 {add, sub, mul}, wrapping overflow, imported immutable globals, nested/chained exprs.
    (function testGlobalInitializers() {
        // Imports: env.a = 100 (i32), env.b = 7 (i32)
        var typeSec = section(1, [
            1,
            T_FUNC, 0, 1, T_I32 // type 0: () -> i32
        ]);
        var importSec = section(2, [
            2
        ].concat(
            strBytes("env"), strBytes("a"), [0x03, T_I32, 0],
            strBytes("env"), strBytes("b"), [0x03, T_I32, 0]
        ));

        // Globals (indices 2..13):
        // g2: i32 = 10 + 32 = 42
        // g3: i32 = 10 - 32 = -22
        // g4: i32 = 6 * 7 = 42
        // g5: i32 = (env.a + env.b) * (env.a - env.b) = 107 * 93 = 9951
        // g6: i32 wrapping add = 0x7fffffff + 1 = -2147483648
        // g7: i32 wrapping sub = -0x80000000 - 1 = 2147483647
        // g8: i32 wrapping mul = 0x10000 * 0x10000 = 0
        // g9: i64 = (0x00000001_00000002 + 0x00000003_ffffffff) = 0x00000005_00000001
        // g10: i64 = (0x00000005_00000000 - 0x00000000_00000001) = 0x00000004_ffffffff
        // g11: i64 = (0x00000000_00010001 * 0x00000000_00010000) = 0x00000001_00010000
        // g12: i64 wrapping add = 0x7fffffff_ffffffff + 1 = 0x80000000_00000000
        // g13: i64 wrapping sub = 0x80000000_00000000 - 1 = 0x7fffffff_ffffffff
        // g14: i64 wrapping mul = 0x00000001_00000000 * 0x00000001_00000000 = 0
        // g15: deep nested i32 (> 40 instructions to test stack/buffer spill): sum of 1..25 = 325
        var g2 = [T_I32, 0, OP_I32_CONST].concat(sleb32(10), [OP_I32_CONST], sleb32(32), [OP_I32_ADD, OP_END]);
        var g3 = [T_I32, 0, OP_I32_CONST].concat(sleb32(10), [OP_I32_CONST], sleb32(32), [OP_I32_SUB, OP_END]);
        var g4 = [T_I32, 0, OP_I32_CONST].concat(sleb32(6), [OP_I32_CONST], sleb32(7), [OP_I32_MUL, OP_END]);
        var g5 = [T_I32, 0,
            OP_GLOBAL_GET, 0, OP_GLOBAL_GET, 1, OP_I32_ADD,
            OP_GLOBAL_GET, 0, OP_GLOBAL_GET, 1, OP_I32_SUB,
            OP_I32_MUL, OP_END];
        var g6 = [T_I32, 0, OP_I32_CONST].concat(sleb32(0x7fffffff), [OP_I32_CONST], sleb32(1), [OP_I32_ADD, OP_END]);
        var g7 = [T_I32, 0, OP_I32_CONST].concat(sleb32(-0x80000000), [OP_I32_CONST], sleb32(1), [OP_I32_SUB, OP_END]);
        var g8 = [T_I32, 0, OP_I32_CONST].concat(sleb32(0x10000), [OP_I32_CONST], sleb32(0x10000), [OP_I32_MUL, OP_END]);
        var g9 = [T_I64, 0, OP_I64_CONST].concat(sleb64(0x00000002, 0x00000001), [OP_I64_CONST], sleb64(0xffffffff, 0x00000003), [OP_I64_ADD, OP_END]);
        var g10 = [T_I64, 0, OP_I64_CONST].concat(sleb64(0x00000000, 0x00000005), [OP_I64_CONST], sleb64(0x00000001, 0x00000000), [OP_I64_SUB, OP_END]);
        var g11 = [T_I64, 0, OP_I64_CONST].concat(sleb64(0x00010001, 0x00000000), [OP_I64_CONST], sleb64(0x00010000, 0x00000000), [OP_I64_MUL, OP_END]);
        var g12 = [T_I64, 0, OP_I64_CONST].concat(sleb64(0xffffffff, 0x7fffffff), [OP_I64_CONST], sleb64(0x00000001, 0x00000000), [OP_I64_ADD, OP_END]);
        var g13 = [T_I64, 0, OP_I64_CONST].concat(sleb64(0x00000000, 0x80000000), [OP_I64_CONST], sleb64(0x00000001, 0x00000000), [OP_I64_SUB, OP_END]);
        var g14 = [T_I64, 0, OP_I64_CONST].concat(sleb64(0x00000000, 0x00000001), [OP_I64_CONST], sleb64(0x00000000, 0x00000001), [OP_I64_MUL, OP_END]);

        // Deeply nested (right-heavy stack depth > 32 to exercise heap-spill path):
        // push 1, 2, ..., 40 then 39 i32.adds -> sum = 40 * 41 / 2 = 820
        var g15 = [T_I32, 0];
        for (var k = 1; k <= 40; ++k) {
            g15.push(OP_I32_CONST);
            g15 = g15.concat(sleb32(k));
        }
        for (var k = 0; k < 39; ++k) {
            g15.push(OP_I32_ADD);
        }
        g15.push(OP_END);

        // Mutable global initialized by extended const
        var g16 = [T_I32, 1, OP_GLOBAL_GET, 0, OP_I32_CONST].concat(sleb32(23), [OP_I32_ADD, OP_END]);

        var globals = [g2, g3, g4, g5, g6, g7, g8, g9, g10, g11, g12, g13, g14, g15, g16];
        var globalPayload = uleb(globals.length);
        for (var i = 0; i < globals.length; ++i) globalPayload = globalPayload.concat(globals[i]);
        var globalSec = section(6, globalPayload);

        // Export getter functions for all globals (i64 globals return lo and hi via separate functions).
        var getters = [
            { name: "g2", body: [0, OP_GLOBAL_GET, 2, OP_END] },
            { name: "g3", body: [0, OP_GLOBAL_GET, 3, OP_END] },
            { name: "g4", body: [0, OP_GLOBAL_GET, 4, OP_END] },
            { name: "g5", body: [0, OP_GLOBAL_GET, 5, OP_END] },
            { name: "g6", body: [0, OP_GLOBAL_GET, 6, OP_END] },
            { name: "g7", body: [0, OP_GLOBAL_GET, 7, OP_END] },
            { name: "g8", body: [0, OP_GLOBAL_GET, 8, OP_END] },
            { name: "g9lo", body: [0, OP_GLOBAL_GET, 9, OP_I32_WRAP_I64, OP_END] },
            { name: "g9hi", body: [0, OP_GLOBAL_GET, 9, OP_I64_CONST].concat(sleb64(32, 0), [OP_I64_SHR_U, OP_I32_WRAP_I64, OP_END]) },
            { name: "g10lo", body: [0, OP_GLOBAL_GET, 10, OP_I32_WRAP_I64, OP_END] },
            { name: "g10hi", body: [0, OP_GLOBAL_GET, 10, OP_I64_CONST].concat(sleb64(32, 0), [OP_I64_SHR_U, OP_I32_WRAP_I64, OP_END]) },
            { name: "g11lo", body: [0, OP_GLOBAL_GET, 11, OP_I32_WRAP_I64, OP_END] },
            { name: "g11hi", body: [0, OP_GLOBAL_GET, 11, OP_I64_CONST].concat(sleb64(32, 0), [OP_I64_SHR_U, OP_I32_WRAP_I64, OP_END]) },
            { name: "g12lo", body: [0, OP_GLOBAL_GET, 12, OP_I32_WRAP_I64, OP_END] },
            { name: "g12hi", body: [0, OP_GLOBAL_GET, 12, OP_I64_CONST].concat(sleb64(32, 0), [OP_I64_SHR_U, OP_I32_WRAP_I64, OP_END]) },
            { name: "g13lo", body: [0, OP_GLOBAL_GET, 13, OP_I32_WRAP_I64, OP_END] },
            { name: "g13hi", body: [0, OP_GLOBAL_GET, 13, OP_I64_CONST].concat(sleb64(32, 0), [OP_I64_SHR_U, OP_I32_WRAP_I64, OP_END]) },
            { name: "g14lo", body: [0, OP_GLOBAL_GET, 14, OP_I32_WRAP_I64, OP_END] },
            { name: "g14hi", body: [0, OP_GLOBAL_GET, 14, OP_I64_CONST].concat(sleb64(32, 0), [OP_I64_SHR_U, OP_I32_WRAP_I64, OP_END]) },
            { name: "g15", body: [0, OP_GLOBAL_GET, 15, OP_END] },
            { name: "g16", body: [0, OP_GLOBAL_GET, 16, OP_END] }
        ];

        var funcPayload = uleb(getters.length);
        var expPayload = uleb(getters.length);
        var codePayload = uleb(getters.length);
        for (var i = 0; i < getters.length; ++i) {
            funcPayload.push(0);
            expPayload = expPayload.concat(strBytes(getters[i].name), [0x00], uleb(i));
            codePayload = codePayload.concat(uleb(getters[i].body.length), getters[i].body);
        }

        var bytes = moduleBytes([
            typeSec,
            importSec,
            section(3, funcPayload),
            globalSec,
            section(7, expPayload),
            section(10, codePayload)
        ]);

        var mod = new WebAssembly.Module(bytes);
        var inst = new WebAssembly.Instance(mod, { env: { a: 100, b: 7 } });
        var ex = inst.exports;

        assertEq(ex.g2(), 42, "i32.add");
        assertEq(ex.g3(), -22, "i32.sub");
        assertEq(ex.g4(), 42, "i32.mul");
        assertEq(ex.g5(), 9951, "nested imported globals");
        assertEq(ex.g6(), -2147483648, "i32.add wrap");
        assertEq(ex.g7(), 2147483647, "i32.sub wrap");
        assertEq(ex.g8(), 0, "i32.mul wrap");
        assertEq(ex.g9lo() >>> 0, 1, "i64.add carry lo");
        assertEq(ex.g9hi() >>> 0, 5, "i64.add carry hi");
        assertEq(ex.g10lo() >>> 0, 0xffffffff, "i64.sub borrow lo");
        assertEq(ex.g10hi() >>> 0, 4, "i64.sub borrow hi");
        assertEq(ex.g11lo() >>> 0, 0x00010000, "i64.mul lo");
        assertEq(ex.g11hi() >>> 0, 1, "i64.mul hi");
        assertEq(ex.g12lo() >>> 0, 0, "i64.add wrap lo");
        assertEq(ex.g12hi() >>> 0, 0x80000000, "i64.add wrap hi");
        assertEq(ex.g13lo() >>> 0, 0xffffffff, "i64.sub wrap lo");
        assertEq(ex.g13hi() >>> 0, 0x7fffffff, "i64.sub wrap hi");
        assertEq(ex.g14lo() >>> 0, 0, "i64.mul wrap lo");
        assertEq(ex.g14hi() >>> 0, 0, "i64.mul wrap hi");
        assertEq(ex.g15(), 820, "deep nested 40-deep sum");
        assertEq(ex.g16(), 123, "mutable global extended init");

        // Re-instantiate same module with different imported global values.
        var inst2 = new WebAssembly.Instance(mod, { env: { a: 10, b: 3 } });
        assertEq(inst2.exports.g5(), 91, "re-instantiated imported globals");
        assertEq(inst2.exports.g16(), 33, "re-instantiated mutable global");
    })();

    // 2. Data segment offset & element segment offset using extended-const + imported globals.
    (function testDataAndElementOffsets() {
        var typeSec = section(1, [
            2,
            T_FUNC, 0, 1, T_I32,          // type 0: () -> i32
            T_FUNC, 1, T_I32, 1, T_I32    // type 1: (i32) -> i32
        ]);
        var importSec = section(2, [
            2
        ].concat(
            strBytes("env"), strBytes("base"), [0x03, T_I32, 0],
            strBytes("env"), strBytes("stride"), [0x03, T_I32, 0]
        ));
        var funcSec = section(3, [4, 0, 0, 1, 1]);
        var tableSec = section(4, [1, T_FUNCREF, 0, 16]);
        var memSec = section(5, [1, 0, 1]);
        var exportSec = section(7, [2].concat(
            strBytes("load"), [0x00, 2],
            strBytes("call"), [0x00, 3]
        ));
        // Element segment at offset = (env.base + 1) * 2 - 1: with base=2 => offset = 5
        var elemOffsetExpr = [
            OP_GLOBAL_GET, 0, OP_I32_CONST, 1, OP_I32_ADD,
            OP_I32_CONST, 2, OP_I32_MUL,
            OP_I32_CONST, 1, OP_I32_SUB,
            OP_END
        ];
        var elemSec = section(9, [1, 0].concat(elemOffsetExpr, [2, 0, 1]));

        // Functions:
        // f0: () -> 111
        // f1: () -> 222
        // f2(addr): i32.load8_u(addr)
        // f3(idx): call_indirect type 0 (idx)
        var b0 = [0, OP_I32_CONST].concat(sleb32(111), [OP_END]);
        var b1 = [0, OP_I32_CONST].concat(sleb32(222), [OP_END]);
        var b2 = [0, OP_LOCAL_GET, 0, OP_I32_LOAD8_U, 0, 0, OP_END];
        var b3 = [0, OP_LOCAL_GET, 0, OP_CALL_INDIRECT, 0, 0, OP_END];
        var codeSec = section(10, [4].concat(
            uleb(b0.length), b0,
            uleb(b1.length), b1,
            uleb(b2.length), b2,
            uleb(b3.length), b3
        ));

        // Data segment at offset = env.base * env.stride + 8: with base=2, stride=16 => offset = 40
        var dataOffsetExpr = [
            OP_GLOBAL_GET, 0, OP_GLOBAL_GET, 1, OP_I32_MUL,
            OP_I32_CONST, 8, OP_I32_ADD,
            OP_END
        ];
        var dataSec = section(11, [1, 0].concat(dataOffsetExpr, [4, 0xde, 0xad, 0xbe, 0xef]));

        var bytes = moduleBytes([typeSec, importSec, funcSec, tableSec, memSec, exportSec, elemSec, codeSec, dataSec]);
        var inst = new WebAssembly.Instance(new WebAssembly.Module(bytes), { env: { base: 2, stride: 16 } });

        assertEq(inst.exports.load(39), 0, "data before offset");
        assertEq(inst.exports.load(40), 0xde, "data byte 0");
        assertEq(inst.exports.load(41), 0xad, "data byte 1");
        assertEq(inst.exports.load(42), 0xbe, "data byte 2");
        assertEq(inst.exports.load(43), 0xef, "data byte 3");
        assertEq(inst.exports.load(44), 0, "data after segment");

        assertEq(inst.exports.call(5), 111, "elem offset 5 -> f0");
        assertEq(inst.exports.call(6), 222, "elem offset 6 -> f1");
    })();

    // 3. Negative validation cases.
    (function testNegativeValidation() {
        // 3a. Locally-defined immutable global cannot be referenced by global.get in init_expr.
        var localGlobalRef = moduleBytes([
            section(6, [
                2,
                T_I32, 0, OP_I32_CONST, 5, OP_END,
                T_I32, 0, OP_GLOBAL_GET, 0, OP_I32_CONST, 1, OP_I32_ADD, OP_END
            ])
        ]);
        assertCompileError(localGlobalRef, "local immutable global in init_expr");

        // 3b. Locally-defined mutable global cannot be referenced.
        var localMutGlobalRef = moduleBytes([
            section(6, [
                2,
                T_I32, 1, OP_I32_CONST, 5, OP_END,
                T_I32, 0, OP_GLOBAL_GET, 0, OP_I32_CONST, 1, OP_I32_ADD, OP_END
            ])
        ]);
        assertCompileError(localMutGlobalRef, "local mutable global in init_expr");

        // 3c. Type mismatch in binary op: i32.const + i64.const -> i32.add
        var typeMismatchOp = makeGlobalModule(
            T_I32,
            [OP_I32_CONST, 1, OP_I64_CONST, 2, OP_I32_ADD, OP_END],
            null
        );
        assertCompileError(typeMismatchOp, "mixed i32/i64 operands to i32.add");

        // 3d. Result type mismatch: i64.add for i32 global
        var resultTypeMismatch = makeGlobalModule(
            T_I32,
            [OP_I64_CONST, 1, OP_I64_CONST, 2, OP_I64_ADD, OP_END],
            null
        );
        assertCompileError(resultTypeMismatch, "i64.add result for i32 global");

        // 3e. Data segment offset returning i64 instead of i32
        var badDataOffsetType = moduleBytes([
            section(5, [1, 0, 1]),
            section(11, [1, 0, OP_I64_CONST, 1, OP_I64_CONST, 2, OP_I64_ADD, OP_END, 1, 0xaa])
        ]);
        assertCompileError(badDataOffsetType, "i64.add data segment offset");

        // 3f. Stack underflow
        var underflow = makeGlobalModule(T_I32, [OP_I32_CONST, 1, OP_I32_ADD, OP_END], null);
        assertCompileError(underflow, "stack underflow in i32.add");

        // 3g. Extra value left on stack
        var extraStack = makeGlobalModule(T_I32, [OP_I32_CONST, 1, OP_I32_CONST, 2, OP_END], null);
        assertCompileError(extraStack, "non-empty extra value on stack");

        // 3h. Empty init_expr
        var emptyExpr = makeGlobalModule(T_I32, [OP_END], null);
        assertCompileError(emptyExpr, "empty init_expr");

        // 3i. Disallowed ops: i32.div_s, nop, i32.ctz, f32.add, local.get
        assertCompileError(makeGlobalModule(T_I32, [OP_I32_CONST, 4, OP_I32_CONST, 2, OP_I32_DIV_S, OP_END], null), "disallowed i32.div_s");
        assertCompileError(makeGlobalModule(T_I32, [OP_NOP, OP_I32_CONST, 1, OP_END], null), "disallowed nop");
        assertCompileError(makeGlobalModule(T_I32, [OP_I32_CONST, 1, OP_I32_CTZ, OP_END], null), "disallowed i32.ctz");
        assertCompileError(makeGlobalModule(T_F32, [OP_F32_CONST, 0, 0, 0, 0, OP_F32_CONST, 0, 0, 0, 0, OP_F32_ADD, OP_END], null), "disallowed f32.add");
        assertCompileError(makeGlobalModule(T_I32, [OP_LOCAL_GET, 0, OP_END], null), "disallowed local.get");

        // 3j. Missing end opcode
        var missingEnd = makeGlobalModule(T_I32, [OP_I32_CONST, 1, OP_I32_CONST, 2, OP_I32_ADD], null);
        assertCompileError(missingEnd, "missing end opcode");
    })();

    print("PASSED");
}
