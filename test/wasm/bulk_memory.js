//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft Corporation and contributors. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// Standalone tests for WebAssembly Bulk-Memory Part A:
// memory.copy (0xFC 0x0A) and memory.fill (0xFC 0x0B), plus prefixed u32 LEB128 decoding.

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

var T_I32 = 0x7f;
var T_I64 = 0x7e;
var T_F32 = 0x7d;
var T_FUNC = 0x60;
var T_VOID = 0x40;

var OP_LOOP = 0x03;
var OP_END = 0x0b;
var OP_BR_IF = 0x0d;
var OP_LOCAL_GET = 0x20;
var OP_LOCAL_SET = 0x21;
var OP_LOCAL_TEE = 0x22;
var OP_I32_LOAD = 0x28;
var OP_I32_LOAD8_U = 0x2d;
var OP_I32_STORE = 0x36;
var OP_I32_STORE8 = 0x3a;
var OP_MEM_GROW = 0x40;
var OP_I32_CONST = 0x41;
var OP_I64_CONST = 0x42;
var OP_I32_LT_U = 0x49;
var OP_I32_ADD = 0x6a;
var OP_PREFIX_FC = 0xfc;

function assertEq(actual, expected, msg) {
    if (actual !== expected) {
        throw new Error("FAIL [" + msg + "]: expected " + expected + ", got " + actual);
    }
}

function assertTraps(fn, label) {
    var trapped = false;
    try {
        fn();
    } catch (e) {
        if (!(e instanceof WebAssembly.RuntimeError)) {
            throw new Error("FAIL [" + label + "]: expected RuntimeError, got " + e);
        }
        trapped = true;
    }
    if (!trapped) {
        throw new Error("FAIL [" + label + "]: expected trap, but succeeded");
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

function makeSimpleBulkModule(initialPages, maxPages, copyBody, fillBody) {
    var typeSec = section(1, [
        3,
        T_FUNC, 3, T_I32, T_I32, T_I32, 0, // type 0: (i32, i32, i32) -> ()
        T_FUNC, 1, T_I32, 1, T_I32,        // type 1: (i32) -> i32
        T_FUNC, 2, T_I32, T_I32, 0         // type 2: (i32, i32) -> ()
    ]);
    var funcSec = section(3, [5, 0, 0, 1, 2, 1]);
    var memLimits = (maxPages !== null)
        ? [1].concat(uleb(initialPages), uleb(maxPages))
        : [0].concat(uleb(initialPages));
    var memSec = section(5, [1].concat(memLimits));
    var expSec = section(7, [6].concat(
        strBytes("mem"), [0x02, 0],
        strBytes("copy"), [0x00, 0],
        strBytes("fill"), [0x00, 1],
        strBytes("load8"), [0x00, 2],
        strBytes("store8"), [0x00, 3],
        strBytes("grow"), [0x00, 4]
    ));
    var bLoad8 = [0, OP_LOCAL_GET, 0, OP_I32_LOAD8_U, 0, 0, OP_END];
    var bStore8 = [0, OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_I32_STORE8, 0, 0, OP_END];
    var bGrow = [0, OP_LOCAL_GET, 0, OP_MEM_GROW, 0, OP_END];
    var codeSec = section(10, [5].concat(
        uleb(copyBody.length), copyBody,
        uleb(fillBody.length), fillBody,
        uleb(bLoad8.length), bLoad8,
        uleb(bStore8.length), bStore8,
        uleb(bGrow.length), bGrow
    ));
    return moduleBytes([typeSec, funcSec, memSec, expSec, codeSec]);
}

function makeNontrappingProbe() {
    var body = [0, OP_LOCAL_GET, 0, OP_PREFIX_FC, 0x00, OP_END];
    return moduleBytes([
        section(1, [1, T_FUNC, 1, T_F32, 1, T_I32]),
        section(3, [1, 0]),
        section(7, [1].concat(strBytes("trunc"), [0x00, 0])),
        section(10, [1].concat(uleb(body.length), body))
    ]);
}

var stdCopyBody = [0, OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2, OP_PREFIX_FC, 0x0a, 0x00, 0x00, OP_END];
var stdFillBody = [0, OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2, OP_PREFIX_FC, 0x0b, 0x00, OP_END];

var args = (typeof WScript !== "undefined" && WScript.Arguments) ? WScript.Arguments : [];
var modeBulkDisabled = args.indexOf("disabled") >= 0;
var modeNontrapDisabled = args.indexOf("nontrapping-disabled") >= 0;

if (modeBulkDisabled) {
    // Under -WasmBulkMemory-, memory.copy and memory.fill must be rejected,
    // while nontrapping 0xFC 0x00 must still validate.
    var copyOnly = moduleBytes([
        section(1, [1, T_FUNC, 3, T_I32, T_I32, T_I32, 0]),
        section(3, [1, 0]),
        section(5, [1, 0, 1]),
        section(10, [1].concat(uleb(stdCopyBody.length), stdCopyBody))
    ]);
    var fillOnly = moduleBytes([
        section(1, [1, T_FUNC, 3, T_I32, T_I32, T_I32, 0]),
        section(3, [1, 0]),
        section(5, [1, 0, 1]),
        section(10, [1].concat(uleb(stdFillBody.length), stdFillBody))
    ]);
    assertCompileError(copyOnly, "disabled: memory.copy");
    assertCompileError(fillOnly, "disabled: memory.fill");
    assertEq(WebAssembly.validate(makeNontrappingProbe()), true, "disabled: nontrapping 0xFC 0x00 still valid");
    print("PASSED");
} else if (modeNontrapDisabled) {
    // Under -WasmNontrapping-, 0xFC 0x00 is rejected while bulk-memory 0xFC 0x0A/0x0B still work.
    assertCompileError(makeNontrappingProbe(), "nontrapping-disabled: 0xFC 0x00 rejected");
    var inst = new WebAssembly.Instance(new WebAssembly.Module(makeSimpleBulkModule(1, 2, stdCopyBody, stdFillBody)));
    inst.exports.fill(0, 0x42, 4);
    assertEq(inst.exports.load8(3), 0x42, "nontrapping-disabled: memory.fill still works");
    print("PASSED");
} else {
    // 1. Core memory.fill and memory.copy semantics (hot calls exercise both interpreter and FullJIT).
    (function testCopyAndFillSemantics() {
        var mod = new WebAssembly.Module(makeSimpleBulkModule(1, 4, stdCopyBody, stdFillBody));
        var inst = new WebAssembly.Instance(mod);
        var ex = inst.exports;
        var u8 = new Uint8Array(ex.mem.buffer);
        var pageLen = 65536;

        // Basic fill & value truncation (val & 0xFF).
        ex.fill(10, 0x123456ab, 6);
        assertEq(u8[9], 0, "fill before range");
        for (var i = 10; i < 16; ++i) assertEq(u8[i], 0xab, "fill truncated byte " + i);
        assertEq(u8[16], 0, "fill after range");

        ex.fill(12, -1, 2);
        assertEq(u8[11], 0xab, "fill -1 before");
        assertEq(u8[12], 0xff, "fill -1 byte 0");
        assertEq(u8[13], 0xff, "fill -1 byte 1");
        assertEq(u8[14], 0xab, "fill -1 after");

        ex.fill(12, 0x100, 1);
        assertEq(u8[12], 0x00, "fill 0x100 truncates to 0x00");

        // Fill len == 0 boundaries.
        ex.fill(0, 0x77, 0);
        assertEq(u8[0], 0, "fill len 0 at 0 does not write");
        ex.fill(pageLen, 0x77, 0); // exact end valid
        assertTraps(function() { ex.fill(pageLen + 1, 0x77, 0); }, "fill len 0 past end");
        assertTraps(function() { ex.fill(pageLen, 0x77, 1); }, "fill 1 byte at end");
        assertTraps(function() { ex.fill(0xffffffff, 0x77, 1); }, "fill u32 overflow 0xffffffff+1");
        assertTraps(function() { ex.fill(0x80000000, 0x77, 0x80000001); }, "fill u32 overflow 0x80000000+0x80000001");
        assertTraps(function() { ex.fill(0xffffffff, 0x77, 0); }, "fill len 0 at 0xffffffff");

        // Non-overlapping copy (low -> high and high -> low).
        for (var i = 0; i < 16; ++i) ex.store8(100 + i, i + 1);
        ex.copy(200, 100, 16);
        for (var i = 0; i < 16; ++i) assertEq(u8[200 + i], i + 1, "copy low->high " + i);

        ex.copy(50, 200, 16);
        for (var i = 0; i < 16; ++i) assertEq(u8[50 + i], i + 1, "copy high->low " + i);

        // Overlapping forward copy (dst > src): must behave like memmove!
        for (var i = 0; i < 12; ++i) ex.store8(300 + i, 0x10 + i);
        ex.copy(304, 300, 8);
        // Expected at 300..311: [10,11,12,13, 10,11,12,13,14,15,16,17]
        for (var i = 0; i < 4; ++i) assertEq(u8[300 + i], 0x10 + i, "overlap fwd prefix " + i);
        for (var i = 0; i < 8; ++i) assertEq(u8[304 + i], 0x10 + i, "overlap fwd copied " + i);

        // Overlapping backward copy (dst < src).
        for (var i = 0; i < 12; ++i) ex.store8(400 + i, 0x20 + i);
        ex.copy(400, 404, 8);
        // Expected at 400..411: [24,25,26,27,28,29,2a,2b, 28,29,2a,2b]
        for (var i = 0; i < 8; ++i) assertEq(u8[400 + i], 0x24 + i, "overlap bwd copied " + i);
        for (var i = 8; i < 12; ++i) assertEq(u8[400 + i], 0x20 + i, "overlap bwd suffix " + i);

        // Self-overlap copy (dst == src).
        ex.copy(400, 400, 8);
        for (var i = 0; i < 8; ++i) assertEq(u8[400 + i], 0x24 + i, "overlap self " + i);

        // Copy boundary & overflow checks.
        ex.copy(pageLen, pageLen, 0); // exact end valid
        ex.copy(pageLen, 0, 0);
        ex.copy(0, pageLen, 0);
        ex.fill(pageLen - 1, 0x99, 1);
        ex.copy(0, pageLen - 1, 1);
        assertEq(ex.load8(0), 0x99, "copy last byte of page");

        assertTraps(function() { ex.copy(pageLen + 1, 0, 0); }, "copy len 0 dst past end");
        assertTraps(function() { ex.copy(0, pageLen + 1, 0); }, "copy len 0 src past end");
        assertTraps(function() { ex.copy(pageLen, 0, 1); }, "copy dst+len past end");
        assertTraps(function() { ex.copy(0, pageLen, 1); }, "copy src+len past end");
        assertTraps(function() { ex.copy(0xffffffff, 0, 1); }, "copy dst u32 overflow");
        assertTraps(function() { ex.copy(0, 0xffffffff, 1); }, "copy src u32 overflow");
        assertTraps(function() { ex.copy(0x80000000, 0, 0x80000001); }, "copy dst+len u32 wrap");
        assertTraps(function() { ex.copy(0, 0x80000000, 0x80000001); }, "copy src+len u32 wrap");
        assertTraps(function() { ex.copy(0xffffffff, 0xffffffff, 0); }, "copy len 0 both 0xffffffff");

        // Hot-loop invocation to ensure FullJIT lowering handles every case cleanly.
        for (var iter = 0; iter < 1500; ++iter) {
            var b = iter & 0xff;
            ex.fill(1024, b, 16);
            ex.copy(1040, 1024, 16);
            if (ex.load8(1055) !== b) {
                throw new Error("FAIL [hot loop iter " + iter + "]: expected " + b + ", got " + ex.load8(1055));
            }
        }
        // Traps also work after FullJIT tier-up!
        assertTraps(function() { ex.fill(pageLen + 1, 1, 0); }, "hot fill trap after JIT");
        assertTraps(function() { ex.copy(0, pageLen + 1, 0); }, "hot copy trap after JIT");
    })();

    // 2. Empty 0-page memory (null backing buffer UBSan test) + grow interaction.
    (function testZeroPageMemory() {
        var mod = new WebAssembly.Module(makeSimpleBulkModule(0, 2, stdCopyBody, stdFillBody));
        var inst = new WebAssembly.Instance(mod);
        var ex = inst.exports;

        for (var i = 0; i < 200; ++i) {
            ex.copy(0, 0, 0);
            ex.fill(0, 0xaa, 0);
        }
        assertTraps(function() { ex.copy(1, 0, 0); }, "0-page copy(1,0,0)");
        assertTraps(function() { ex.copy(0, 1, 0); }, "0-page copy(0,1,0)");
        assertTraps(function() { ex.copy(0, 0, 1); }, "0-page copy(0,0,1)");
        assertTraps(function() { ex.fill(1, 0xaa, 0); }, "0-page fill(1,0xaa,0)");
        assertTraps(function() { ex.fill(0, 0xaa, 1); }, "0-page fill(0,0xaa,1)");

        // Grow from 0 -> 1 page and verify bulk ops immediately see the new buffer.
        assertEq(ex.grow(1), 0, "grow 0 -> 1");
        ex.fill(0, 0x5c, 8);
        ex.copy(8, 0, 8);
        assertEq(ex.load8(15), 0x5c, "after grow copy+fill");
        assertTraps(function() { ex.fill(65537, 0, 0); }, "after grow bounds");
    })();

    // 3. GlobOpt CSE & Loop-Hoist invalidation test (load -> memory.fill/copy -> reload in FullJit).
    (function testGlobOptInvalidation() {
        var typeSec = section(1, [
            3,
            T_FUNC, 2, T_I32, T_I32, 1, T_I32, // type 0: (addr, byteVal) -> i32
            T_FUNC, 2, T_I32, T_I32, 1, T_I32, // type 1: (dst, src) -> i32
            T_FUNC, 1, T_I32, 1, T_I32         // type 2: (iters) -> i32
        ]);
        var funcSec = section(3, [4, 0, 1, 2, 1]);
        var memSec = section(5, [1, 0, 1]);
        var expSec = section(7, [4].concat(
            strBytes("loadFillReload"), [0x00, 0],
            strBytes("loadCopyReload"), [0x00, 1],
            strBytes("loopFillReload"), [0x00, 2],
            strBytes("dupCopyArgs"), [0x00, 3]
        ));

        // f0(addr, val):
        //   store 0x11223344 at addr
        //   before = i32.load(addr)
        //   memory.fill(addr, val, 4)
        //   after = i32.load(addr)   <-- MUST NOT be CSE'd with before!
        //   return after - before
        var b0 = [
            1, 1, T_I32, // 1 local: before (idx 2)
            OP_LOCAL_GET, 0, OP_I32_CONST].concat(sleb32(0x11223344), [OP_I32_STORE, 2, 0,
            OP_LOCAL_GET, 0, OP_I32_LOAD, 2, 0, OP_LOCAL_SET, 2,
            OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_I32_CONST, 4, OP_PREFIX_FC, 0x0b, 0x00,
            OP_LOCAL_GET, 0, OP_I32_LOAD, 2, 0,
            OP_LOCAL_GET, 2, 0x6b, // i32.sub
            OP_END
        ]);

        // f1(dst, src):
        //   store 0x01020304 at dst, 0x05060708 at src
        //   before = i32.load(dst)
        //   memory.copy(dst, src, 4)
        //   after = i32.load(dst)    <-- MUST NOT be CSE'd with before!
        //   return after - before
        var b1 = [
            1, 1, T_I32, // 1 local: before (idx 2)
            OP_LOCAL_GET, 0, OP_I32_CONST].concat(sleb32(0x01020304), [OP_I32_STORE, 2, 0,
            OP_LOCAL_GET, 1, OP_I32_CONST], sleb32(0x05060708), [OP_I32_STORE, 2, 0,
            OP_LOCAL_GET, 0, OP_I32_LOAD, 2, 0, OP_LOCAL_SET, 2,
            OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_I32_CONST, 4, OP_PREFIX_FC, 0x0a, 0x00, 0x00,
            OP_LOCAL_GET, 0, OP_I32_LOAD, 2, 0,
            OP_LOCAL_GET, 2, 0x6b, // i32.sub
            OP_END
        ]);

        // f2(iters): loop i = 0..iters-1:
        //   memory.fill(0, i, 4)
        //   sum += i32.load8_u(0)    <-- MUST NOT be loop-hoisted across memory.fill!
        var b2 = [
            1, 2, T_I32, // locals: i (idx 1), sum (idx 2)
            OP_LOOP, T_VOID,
                OP_I32_CONST, 0, OP_LOCAL_GET, 1, OP_I32_CONST, 4, OP_PREFIX_FC, 0x0b, 0x00,
                OP_LOCAL_GET, 2, OP_I32_CONST, 0, OP_I32_LOAD8_U, 0, 0, OP_I32_ADD, OP_LOCAL_SET, 2,
                OP_LOCAL_GET, 1, OP_I32_CONST, 1, OP_I32_ADD, OP_LOCAL_TEE, 1,
                OP_LOCAL_GET, 0, OP_I32_LT_U, OP_BR_IF, 0,
            OP_END,
            OP_LOCAL_GET, 2,
            OP_END
        ];

        // f3(dst, src): two back-to-back memory.copy calls with identical (dst, src, len) operands
        // to stress ExtendArg_A CopyProp / CSE handling in GlobOpt.
        var b3 = [
            0,
            OP_LOCAL_GET, 1, OP_I32_CONST].concat(sleb32(0x13572468), [OP_I32_STORE, 2, 0,
            OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_I32_CONST, 4, OP_PREFIX_FC, 0x0a, 0x00, 0x00,
            OP_LOCAL_GET, 1, OP_I32_CONST], sleb32(0x24681357), [OP_I32_STORE, 2, 0,
            OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_I32_CONST, 4, OP_PREFIX_FC, 0x0a, 0x00, 0x00,
            OP_LOCAL_GET, 0, OP_I32_LOAD, 2, 0,
            OP_END
        ]);

        var codeSec = section(10, [4].concat(
            uleb(b0.length), b0,
            uleb(b1.length), b1,
            uleb(b2.length), b2,
            uleb(b3.length), b3
        ));

        var inst = new WebAssembly.Instance(new WebAssembly.Module(moduleBytes([typeSec, funcSec, memSec, expSec, codeSec])));
        var ex = inst.exports;

        for (var i = 0; i < 1500; ++i) {
            var expectedFillDiff = (0x5a5a5a5a - 0x11223344) | 0;
            assertEq(ex.loadFillReload(64, 0x5a), expectedFillDiff, "loadFillReload iter " + i);
            var expectedCopyDiff = (0x05060708 - 0x01020304) | 0;
            assertEq(ex.loadCopyReload(128, 136), expectedCopyDiff, "loadCopyReload iter " + i);
            assertEq(ex.dupCopyArgs(160, 168), 0x24681357, "dupCopyArgs iter " + i);
        }
        // sum of 0..99 = 4950
        for (var i = 0; i < 200; ++i) {
            assertEq(ex.loopFillReload(100), 4950, "loopFillReload iter " + i);
        }
    })();

    // 4. Prefixed u32 LEB128 sub-opcode decoding tests.
    (function testPrefixedLeb128() {
        // Non-minimal 2-byte LEB128 sub-opcodes: 0xFC 0x8A 0x00 (10) and 0xFC 0x8B 0x00 (11).
        var paddedCopy = [0, OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2, OP_PREFIX_FC, 0x8a, 0x00, 0x00, 0x00, OP_END];
        var paddedFill = [0, OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2, OP_PREFIX_FC, 0x8b, 0x00, 0x00, OP_END];
        var inst = new WebAssembly.Instance(new WebAssembly.Module(makeSimpleBulkModule(1, 1, paddedCopy, paddedFill)));
        inst.exports.fill(0, 0x33, 4);
        inst.exports.copy(4, 0, 4);
        assertEq(inst.exports.load8(7), 0x33, "non-minimal LEB128 0xFC sub-opcodes");

        // Out-of-range sub-opcode 0xFC 0x80 0x02 (subop = 256) must NOT alias 0xFC 0x00!
        var badSubOp256 = moduleBytes([
            section(1, [1, T_FUNC, 1, T_F32, 1, T_I32]),
            section(3, [1, 0]),
            section(10, [1, 6, 0, OP_LOCAL_GET, 0, OP_PREFIX_FC, 0x80, 0x02, OP_END])
        ]);
        assertCompileError(badSubOp256, "0xFC sub-opcode 256 must not alias 0");
    })();

    // 5. Negative validation tests.
    (function testNegativeValidation() {
        function singleFuncMod(hasMem, paramTypes, body) {
            var sections = [
                section(1, [1, T_FUNC].concat(uleb(paramTypes.length), paramTypes, [0])),
                section(3, [1, 0])
            ];
            if (hasMem) sections.push(section(5, [1, 0, 1]));
            sections.push(section(10, [1].concat(uleb(body.length), body)));
            return moduleBytes(sections);
        }

        // Invalid memidx != 0
        assertCompileError(
            singleFuncMod(true, [T_I32, T_I32, T_I32], [0, OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2, OP_PREFIX_FC, 0x0a, 0x01, 0x00, OP_END]),
            "memory.copy dst memidx != 0"
        );
        assertCompileError(
            singleFuncMod(true, [T_I32, T_I32, T_I32], [0, OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2, OP_PREFIX_FC, 0x0a, 0x00, 0x01, OP_END]),
            "memory.copy src memidx != 0"
        );
        assertCompileError(
            singleFuncMod(true, [T_I32, T_I32, T_I32], [0, OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2, OP_PREFIX_FC, 0x0b, 0x01, OP_END]),
            "memory.fill memidx != 0"
        );

        // Missing memory 0
        assertCompileError(singleFuncMod(false, [T_I32, T_I32, T_I32], stdCopyBody), "memory.copy without memory");
        assertCompileError(singleFuncMod(false, [T_I32, T_I32, T_I32], stdFillBody), "memory.fill without memory");

        // Wrong operand types
        assertCompileError(
            singleFuncMod(true, [T_I64, T_I32, T_I32], stdCopyBody),
            "memory.copy i64 dst"
        );
        assertCompileError(
            singleFuncMod(true, [T_I32, T_I64, T_I32], stdFillBody),
            "memory.fill i64 val"
        );

        // Truncated immediates / missing end
        assertCompileError(
            singleFuncMod(true, [T_I32, T_I32, T_I32], [0, OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2, OP_PREFIX_FC, 0x0a, 0x00]),
            "memory.copy truncated immediates"
        );
        assertCompileError(
            singleFuncMod(true, [T_I32, T_I32, T_I32], [0, OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2, OP_PREFIX_FC, 0x0b, 0x00]),
            "memory.fill missing end"
        );
    })();

    print("PASSED");
}
