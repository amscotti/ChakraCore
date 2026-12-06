//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft Corporation and contributors. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// Standalone tests for WebAssembly Bulk-Memory Part B (W2.2):
// DataCount section (12), active/passive/declarative data & element segments,
// memory.init (0xFC 0x08), data.drop (0xFC 0x09), table.init (0xFC 0x0C),
// elem.drop (0xFC 0x0D), table.copy (0xFC 0x0E), GlobOpt invalidation,
// and GC / write-barrier lifetime invariants.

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

function funcBody(locals, instrs) {
    var body = locals.concat(instrs, [0x0b]);
    return uleb(body.length).concat(body);
}

var T_I32 = 0x7f;
var T_I64 = 0x7e;
var T_F32 = 0x7d;
var T_F64 = 0x7c;
var T_FUNCREF = 0x70;
var T_FUNC = 0x60;
var T_VOID = 0x40;

var OP_UNREACHABLE = 0x00;
var OP_LOOP = 0x03;
var OP_END = 0x0b;
var OP_BR_IF = 0x0d;
var OP_CALL_INDIRECT = 0x11;
var OP_LOCAL_GET = 0x20;
var OP_LOCAL_SET = 0x21;
var OP_LOCAL_TEE = 0x22;
var OP_GLOBAL_GET = 0x23;
var OP_I32_LOAD = 0x28;
var OP_I32_LOAD8_U = 0x2d;
var OP_I32_STORE = 0x36;
var OP_I32_CONST = 0x41;
var OP_I64_CONST = 0x42;
var OP_F32_CONST = 0x43;
var OP_F64_CONST = 0x44;
var OP_I32_LT_U = 0x49;
var OP_I32_ADD = 0x6a;
var OP_I32_SUB = 0x6b;
var OP_PREFIX_FC = 0xfc;

function opMemInit(dataIdx) {
    return [OP_PREFIX_FC, 0x08].concat(uleb(dataIdx), [0x00]);
}
function opDataDrop(dataIdx) {
    return [OP_PREFIX_FC, 0x09].concat(uleb(dataIdx));
}
function opTableInit(elemIdx, tableIdx) {
    return [OP_PREFIX_FC, 0x0c].concat(uleb(elemIdx), uleb(tableIdx === undefined ? 0 : tableIdx));
}
function opElemDrop(elemIdx) {
    return [OP_PREFIX_FC, 0x0d].concat(uleb(elemIdx));
}
function opTableCopy(dstTable, srcTable) {
    return [OP_PREFIX_FC, 0x0e].concat(uleb(dstTable === undefined ? 0 : dstTable), uleb(srcTable === undefined ? 0 : srcTable));
}

function activeData0(offset, data) {
    return [0x00, OP_I32_CONST].concat(sleb32(offset), [OP_END], uleb(data.length), data);
}
function passiveData(data) {
    return [0x01].concat(uleb(data.length), data);
}
function activeData2(memIdx, offset, data) {
    return [0x02].concat(uleb(memIdx), [OP_I32_CONST], sleb32(offset), [OP_END], uleb(data.length), data);
}

function activeElem0(offset, funcIndices) {
    var out = [0x00, OP_I32_CONST].concat(sleb32(offset), [OP_END], uleb(funcIndices.length));
    for (var i = 0; i < funcIndices.length; ++i) out = out.concat(uleb(funcIndices[i]));
    return out;
}
function passiveElem(funcIndices) {
    var out = [0x01, 0x00].concat(uleb(funcIndices.length));
    for (var i = 0; i < funcIndices.length; ++i) out = out.concat(uleb(funcIndices[i]));
    return out;
}
function activeElem2(tableIdx, offset, funcIndices) {
    var out = [0x02].concat(uleb(tableIdx), [OP_I32_CONST], sleb32(offset), [OP_END, 0x00], uleb(funcIndices.length));
    for (var i = 0; i < funcIndices.length; ++i) out = out.concat(uleb(funcIndices[i]));
    return out;
}
function declarativeElem(funcIndices) {
    var out = [0x03, 0x00].concat(uleb(funcIndices.length));
    for (var i = 0; i < funcIndices.length; ++i) out = out.concat(uleb(funcIndices[i]));
    return out;
}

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

function forceGC() {
    if (typeof CollectGarbage === "function") {
        CollectGarbage();
    }
    var junk = [];
    for (var i = 0; i < 4000; ++i) {
        junk.push({ a: i, b: [i, i + 1, i + 2] });
    }
    junk = null;
    if (typeof CollectGarbage === "function") {
        CollectGarbage();
    }
}

var args = (typeof WScript !== "undefined" && WScript.Arguments) ? WScript.Arguments : [];
var modeBulkDisabled = args.indexOf("disabled") >= 0;

if (modeBulkDisabled) {
    // Under -WasmBulkMemory-, DataCount section, passive/flags>=1 segments, and all 5 opcodes must be rejected.
    var modDataCount = moduleBytes([
        section(12, [0])
    ]);
    assertCompileError(modDataCount, "disabled: DataCount section rejected");

    var modPassiveData = moduleBytes([
        section(5, [1, 0, 1]),
        section(11, [1].concat(passiveData([1, 2])))
    ]);
    assertCompileError(modPassiveData, "disabled: passive data segment rejected");

    var modActiveData2 = moduleBytes([
        section(5, [1, 0, 1]),
        section(11, [1].concat(activeData2(0, 0, [1, 2])))
    ]);
    assertCompileError(modActiveData2, "disabled: active data flags=2 rejected");

    var modPassiveElem = moduleBytes([
        section(1, [1, T_FUNC, 0, 0]),
        section(3, [1, 0]),
        section(4, [1, T_FUNCREF, 0, 1]),
        section(9, [1].concat(passiveElem([0]))),
        section(10, [1].concat(funcBody([0], [])))
    ]);
    assertCompileError(modPassiveElem, "disabled: passive elem segment rejected");

    var modDeclElem = moduleBytes([
        section(1, [1, T_FUNC, 0, 0]),
        section(3, [1, 0]),
        section(9, [1].concat(declarativeElem([0]))),
        section(10, [1].concat(funcBody([0], [])))
    ]);
    assertCompileError(modDeclElem, "disabled: declarative elem segment rejected");

    var modTableCopy = moduleBytes([
        section(1, [1, T_FUNC, 3, T_I32, T_I32, T_I32, 0]),
        section(3, [1, 0]),
        section(4, [1, T_FUNCREF, 0, 4]),
        section(10, [1].concat(funcBody([0], [OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2].concat(opTableCopy(0, 0)))))
    ]);
    assertCompileError(modTableCopy, "disabled: table.copy rejected");

    var modElemDrop = moduleBytes([
        section(1, [1, T_FUNC, 0, 0]),
        section(3, [1, 0]),
        section(4, [1, T_FUNCREF, 0, 1]),
        section(9, [1].concat(activeElem0(0, [0]))),
        section(10, [1].concat(funcBody([0], opElemDrop(0))))
    ]);
    assertCompileError(modElemDrop, "disabled: elem.drop rejected");

    print("PASSED");
} else {
    // 1. memory.init & data.drop: active (flags 0 & 2), passive (flags 1), bitset index >= 8, bounds, hot JIT.
    (function testMemoryInitAndDataDrop() {
        var segs = [
            activeData0(0, [0xaa, 0xbb, 0xcc]),               // 0: active flags=0
            passiveData([0x10, 0x11, 0x12, 0x13, 0x14, 0x15]), // 1: passive
            activeData2(0, 8, [0xdd, 0xee]),                  // 2: active flags=2
            passiveData([]),                                  // 3: empty passive
            passiveData([0x41]),                              // 4
            passiveData([0x42]),                              // 5
            passiveData([0x43]),                              // 6
            passiveData([0x44]),                              // 7
            passiveData([0x45]),                              // 8 (second byte of bitset)
            passiveData([0x99, 0x88, 0x77])                   // 9 (second byte of bitset)
        ];
        var dataPayload = uleb(segs.length);
        for (var i = 0; i < segs.length; ++i) dataPayload = dataPayload.concat(segs[i]);

        var typeSec = section(1, [
            3,
            T_FUNC, 3, T_I32, T_I32, T_I32, 0, // 0: (dst, src, len) -> ()
            T_FUNC, 0, 0,                      // 1: () -> ()
            T_FUNC, 1, T_I32, 1, T_I32         // 2: (addr) -> i32
        ]);
        var funcSec = section(3, [
            10,
            0, // 0: init0 (active0)
            0, // 1: init1 (passive1)
            0, // 2: init2 (active2)
            0, // 3: init3 (empty passive)
            0, // 4: init9 (passive9, bitset byte 1)
            1, // 5: drop0
            1, // 6: drop1
            1, // 7: drop9
            2, // 8: load8
            1  // 9: drop2
        ]);
        var memSec = section(5, [1, 0, 1]);
        var expSec = section(7, [11].concat(
            strBytes("mem"), [0x02, 0],
            strBytes("init0"), [0x00, 0],
            strBytes("init1"), [0x00, 1],
            strBytes("init2"), [0x00, 2],
            strBytes("init3"), [0x00, 3],
            strBytes("init9"), [0x00, 4],
            strBytes("drop0"), [0x00, 5],
            strBytes("drop1"), [0x00, 6],
            strBytes("drop9"), [0x00, 7],
            strBytes("load8"), [0x00, 8],
            strBytes("drop2"), [0x00, 9]
        ));
        var dataCountSec = section(12, uleb(segs.length));
        var codeSec = section(10, [10].concat(
            funcBody([0], [OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2].concat(opMemInit(0))),
            funcBody([0], [OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2].concat(opMemInit(1))),
            funcBody([0], [OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2].concat(opMemInit(2))),
            funcBody([0], [OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2].concat(opMemInit(3))),
            funcBody([0], [OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2].concat(opMemInit(9))),
            funcBody([0], opDataDrop(0)),
            funcBody([0], opDataDrop(1)),
            funcBody([0], opDataDrop(9)),
            funcBody([0], [OP_LOCAL_GET, 0, OP_I32_LOAD8_U, 0, 0]),
            funcBody([0], opDataDrop(2))
        ));
        var dataSec = section(11, dataPayload);

        var mod = new WebAssembly.Module(moduleBytes([typeSec, funcSec, memSec, expSec, dataCountSec, codeSec, dataSec]));
        var inst = new WebAssembly.Instance(mod);
        var ex = inst.exports;
        var u8 = new Uint8Array(ex.mem.buffer);
        var pageLen = 65536;

        // Active segments (flags 0 and flags 2) were written at instantiation.
        assertEq(u8[0], 0xaa, "active0[0]");
        assertEq(u8[1], 0xbb, "active0[1]");
        assertEq(u8[2], 0xcc, "active0[2]");
        assertEq(u8[3], 0x00, "active0 after");
        assertEq(u8[8], 0xdd, "active2[0]");
        assertEq(u8[9], 0xee, "active2[1]");

        // Active segments are auto-dropped at instantiation: len==0 && src==0 succeeds, len>0 or src>0 traps.
        ex.init0(0, 0, 0);
        ex.init0(pageLen, 0, 0);
        assertTraps(function() { ex.init0(0, 0, 1); }, "active0 auto-dropped len>0");
        assertTraps(function() { ex.init0(0, 1, 0); }, "active0 auto-dropped src>0");
        assertTraps(function() { ex.init0(pageLen + 1, 0, 0); }, "active0 auto-dropped dst>memLen");
        ex.drop0(); // double drop on auto-dropped active segment is a no-op
        ex.init2(0, 0, 0);
        assertTraps(function() { ex.init2(0, 0, 1); }, "active2 auto-dropped len>0");
        ex.drop2();

        // Passive segment 1 can be initialized multiple times (full & partial slices).
        ex.init1(32, 0, 6);
        for (var i = 0; i < 6; ++i) assertEq(u8[32 + i], 0x10 + i, "passive1 full " + i);
        ex.init1(64, 2, 3);
        assertEq(u8[64], 0x12, "passive1 slice[0]");
        assertEq(u8[65], 0x13, "passive1 slice[1]");
        assertEq(u8[66], 0x14, "passive1 slice[2]");
        assertEq(u8[67], 0x00, "passive1 slice after");

        // Boundary len == 0 checks on passive1 (size 6) and empty passive3 (size 0).
        ex.init1(pageLen, 6, 0);
        ex.init3(0, 0, 0);
        ex.init3(pageLen, 0, 0);
        assertTraps(function() { ex.init1(pageLen + 1, 0, 0); }, "passive1 dst>memLen len==0");
        assertTraps(function() { ex.init1(0, 7, 0); }, "passive1 src>srcLen len==0");
        assertTraps(function() { ex.init1(pageLen, 0, 1); }, "passive1 dst+len>memLen");
        assertTraps(function() { ex.init1(0, 5, 2); }, "passive1 src+len>srcLen");
        assertTraps(function() { ex.init1(0xffffffff, 0, 1); }, "passive1 dst u32 wrap");
        assertTraps(function() { ex.init1(0, 0xffffffff, 1); }, "passive1 src u32 wrap");
        assertTraps(function() { ex.init1(0x80000000, 0, 0x80000001); }, "passive1 dst+len u32 wrap");
        assertTraps(function() { ex.init3(0, 1, 0); }, "empty passive3 src==1 len==0");
        assertTraps(function() { ex.init3(0, 0, 1); }, "empty passive3 len==1");

        // Hot-loop to force FullJIT tier-up on memory.init & data.drop.
        for (var iter = 0; iter < 1500; ++iter) {
            var dstOff = 256 + (iter & 31);
            ex.init1(dstOff, 1, 4);
            if (ex.load8(dstOff + 3) !== 0x14) {
                throw new Error("FAIL [hot memory.init iter " + iter + "]");
            }
            ex.init9(512, 0, 3);
            if (ex.load8(514) !== 0x77) {
                throw new Error("FAIL [hot memory.init seg9 iter " + iter + "]");
            }
        }
        assertTraps(function() { ex.init1(0, 7, 0); }, "post-JIT passive1 src OOB");

        // Drop passive1 & passive9 (second bitset byte), verify double-drop and post-drop semantics.
        ex.drop1();
        ex.drop1();
        ex.init1(0, 0, 0);
        ex.init1(pageLen, 0, 0);
        assertTraps(function() { ex.init1(0, 0, 1); }, "post-drop passive1 len>0");
        assertTraps(function() { ex.init1(0, 1, 0); }, "post-drop passive1 src>0");

        // Dropping passive1 must NOT affect passive9; then drop passive9.
        ex.init9(600, 0, 3);
        assertEq(u8[600], 0x99, "seg9 unaffected by drop1");
        ex.drop9();
        ex.drop9();
        ex.init9(0, 0, 0);
        assertTraps(function() { ex.init9(0, 0, 1); }, "post-drop seg9 len>0");
    })();

    // 2. Zero-page memory with memory.init (null backing buffer UBSan safety) + passive data without memory.
    (function testZeroPageAndNoMemory() {
        var mod0 = new WebAssembly.Module(moduleBytes([
            section(1, [1, T_FUNC, 3, T_I32, T_I32, T_I32, 0]),
            section(3, [1, 0]),
            section(5, [1, 0, 0]), // 0-page memory
            section(7, [1].concat(strBytes("init"), [0x00, 0])),
            section(12, [1]),
            section(10, [1].concat(funcBody([0], [OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2].concat(opMemInit(0))))),
            section(11, [1].concat(passiveData([1, 2, 3])))
        ]));
        var inst0 = new WebAssembly.Instance(mod0);
        for (var i = 0; i < 200; ++i) {
            inst0.exports.init(0, 0, 0);
            inst0.exports.init(0, 3, 0);
        }
        assertTraps(function() { inst0.exports.init(1, 0, 0); }, "0-page memory.init dst=1");
        assertTraps(function() { inst0.exports.init(0, 4, 0); }, "0-page memory.init src=4");
        assertTraps(function() { inst0.exports.init(0, 0, 1); }, "0-page memory.init len=1");

        // Module with NO memory at all can still declare passive data and call data.drop!
        var modNoMem = new WebAssembly.Module(moduleBytes([
            section(1, [1, T_FUNC, 0, 0]),
            section(3, [1, 0]),
            section(7, [1].concat(strBytes("drop"), [0x00, 0])),
            section(12, [1]),
            section(10, [1].concat(funcBody([0], opDataDrop(0)))),
            section(11, [1].concat(passiveData([0xde, 0xad])))
        ]));
        var instNoMem = new WebAssembly.Instance(modNoMem);
        for (var i = 0; i < 200; ++i) instNoMem.exports.drop();
    })();

    // 3. table.init, elem.drop, table.copy: active (flags 0 & 2), passive (1), declarative (3),
    //    imports (JS + Wasm), overlap directions, null copy, bitset index >= 8, hot JIT.
    (function testTableInitElemDropAndCopy() {
        // Imported Wasm function from a helper module returning 900.
        var providerMod = new WebAssembly.Module(moduleBytes([
            section(1, [1, T_FUNC, 0, 1, T_I32]),
            section(3, [1, 0]),
            section(7, [1].concat(strBytes("f"), [0x00, 0])),
            section(10, [1].concat(funcBody([0], [OP_I32_CONST].concat(sleb32(900)))))
        ]));
        var providerWasmFn = new WebAssembly.Instance(providerMod).exports.f;
        var importedJsFn = function() { return 800; };

        // Function indices:
        //   0: import env.jsFn   -> 800
        //   1: import env.wasmFn -> 900
        //   2..5: local funcs returning 10, 20, 30, 40
        //   6: callTable(idx) -> i32
        //   7: tInit0(dst, src, len)  (active0)
        //   8: tInit1(dst, src, len)  (passive1)
        //   9: tInit2(dst, src, len)  (active2)
        //  10: tInit3(dst, src, len)  (declarative3)
        //  11: tInit9(dst, src, len)  (passive9, bitset byte 1)
        //  12: eDrop0()
        //  13: eDrop1()
        //  14: eDrop3()
        //  15: eDrop9()
        //  16: tCopy(dst, src, len)
        var typeSec = section(1, [
            4,
            T_FUNC, 0, 1, T_I32,               // 0: () -> i32
            T_FUNC, 1, T_I32, 1, T_I32,        // 1: (i32) -> i32
            T_FUNC, 3, T_I32, T_I32, T_I32, 0, // 2: (i32, i32, i32) -> ()
            T_FUNC, 0, 0                       // 3: () -> ()
        ]);
        var impSec = section(2, [2].concat(
            strBytes("env"), strBytes("jsFn"), [0x00, 0],
            strBytes("env"), strBytes("wasmFn"), [0x00, 0]
        ));
        var funcSec = section(3, [
            15,
            0, 0, 0, 0, // 2..5
            1,          // 6: callTable
            2, 2, 2, 2, 2, // 7..11: tInit*
            3, 3, 3, 3, // 12..15: eDrop*
            2           // 16: tCopy
        ]);
        var tableSec = section(4, [1, T_FUNCREF, 0, 12]);
        var expSec = section(7, [12].concat(
            strBytes("tbl"), [0x01, 0],
            strBytes("callTable"), [0x00, 6],
            strBytes("tInit0"), [0x00, 7],
            strBytes("tInit1"), [0x00, 8],
            strBytes("tInit2"), [0x00, 9],
            strBytes("tInit3"), [0x00, 10],
            strBytes("tInit9"), [0x00, 11],
            strBytes("eDrop0"), [0x00, 12],
            strBytes("eDrop1"), [0x00, 13],
            strBytes("eDrop3"), [0x00, 14],
            strBytes("eDrop9"), [0x00, 15],
            strBytes("tCopy"), [0x00, 16]
        ));
        var elemSegs = [
            activeElem0(0, [2, 3]),             // 0: active0 -> tbl[0]=10, tbl[1]=20
            passiveElem([0, 1, 2, 3, 4, 5]),    // 1: passive -> [800, 900, 10, 20, 30, 40]
            activeElem2(0, 2, [4]),             // 2: active2 -> tbl[2]=30
            declarativeElem([2, 3, 4]),         // 3: declarative (auto-dropped, does not write table)
            passiveElem([2]),                   // 4
            passiveElem([3]),                   // 5
            passiveElem([4]),                   // 6
            passiveElem([5]),                   // 7
            passiveElem([0]),                   // 8 (bitset byte 1)
            passiveElem([5, 4, 1])              // 9 (bitset byte 1) -> [40, 30, 900]
        ];
        var elemPayload = uleb(elemSegs.length);
        for (var i = 0; i < elemSegs.length; ++i) elemPayload = elemPayload.concat(elemSegs[i]);
        var elemSec = section(9, elemPayload);

        var codeSec = section(10, [15].concat(
            funcBody([0], [OP_I32_CONST].concat(sleb32(10))),
            funcBody([0], [OP_I32_CONST].concat(sleb32(20))),
            funcBody([0], [OP_I32_CONST].concat(sleb32(30))),
            funcBody([0], [OP_I32_CONST].concat(sleb32(40))),
            funcBody([0], [OP_LOCAL_GET, 0, OP_CALL_INDIRECT, 0, 0]),
            funcBody([0], [OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2].concat(opTableInit(0, 0))),
            funcBody([0], [OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2].concat(opTableInit(1, 0))),
            funcBody([0], [OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2].concat(opTableInit(2, 0))),
            funcBody([0], [OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2].concat(opTableInit(3, 0))),
            funcBody([0], [OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2].concat(opTableInit(9, 0))),
            funcBody([0], opElemDrop(0)),
            funcBody([0], opElemDrop(1)),
            funcBody([0], opElemDrop(3)),
            funcBody([0], opElemDrop(9)),
            funcBody([0], [OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2].concat(opTableCopy(0, 0)))
        ));

        var mod = new WebAssembly.Module(moduleBytes([typeSec, impSec, funcSec, tableSec, expSec, elemSec, codeSec]));
        var inst = new WebAssembly.Instance(mod, { env: { jsFn: importedJsFn, wasmFn: providerWasmFn } });
        var ex = inst.exports;

        // Verify active0 and active2 initialized tbl[0..2]; tbl[3] remains null (declarative3 did NOT write).
        assertEq(ex.callTable(0), 10, "activeElem0[0]");
        assertEq(ex.callTable(1), 20, "activeElem0[1]");
        assertEq(ex.callTable(2), 30, "activeElem2[0]");
        assertEq(ex.tbl.get(3), null, "slot 3 uninitialized");
        assertTraps(function() { ex.callTable(3); }, "call uninitialized slot 3");

        // Active & declarative segments auto-dropped at instantiation.
        ex.tInit0(0, 0, 0);
        ex.tInit0(12, 0, 0);
        assertTraps(function() { ex.tInit0(0, 0, 1); }, "activeElem0 auto-dropped len>0");
        assertTraps(function() { ex.tInit0(0, 1, 0); }, "activeElem0 auto-dropped src>0");
        ex.eDrop0();

        ex.tInit2(0, 0, 0);
        assertTraps(function() { ex.tInit2(0, 0, 1); }, "activeElem2 auto-dropped len>0");

        ex.tInit3(0, 0, 0);
        ex.tInit3(12, 0, 0);
        assertTraps(function() { ex.tInit3(0, 0, 1); }, "declarativeElem3 auto-dropped len>0");
        assertTraps(function() { ex.tInit3(0, 1, 0); }, "declarativeElem3 auto-dropped src>0");
        ex.eDrop3();

        // Passive segment 1: initialize tbl[3..8] with [800, 900, 10, 20, 30, 40].
        ex.tInit1(3, 0, 6);
        assertEq(ex.callTable(3), 800, "passiveElem1 imported JS fn");
        assertEq(ex.callTable(4), 900, "passiveElem1 imported Wasm fn");
        assertEq(ex.callTable(5), 10, "passiveElem1 local 10");
        assertEq(ex.callTable(6), 20, "passiveElem1 local 20");
        assertEq(ex.callTable(7), 30, "passiveElem1 local 30");
        assertEq(ex.callTable(8), 40, "passiveElem1 local 40");
        assertEq(ex.tbl.get(9), null, "slot 9 still null");

        // table.init bounds checks (len==0, exact end, past end, u32 wraparound).
        ex.tInit1(12, 6, 0);
        assertTraps(function() { ex.tInit1(13, 0, 0); }, "tInit1 dst>tableLen len==0");
        assertTraps(function() { ex.tInit1(0, 7, 0); }, "tInit1 src>segLen len==0");
        assertTraps(function() { ex.tInit1(10, 0, 3); }, "tInit1 dst+len>tableLen");
        assertTraps(function() { ex.tInit1(0, 4, 3); }, "tInit1 src+len>segLen");
        assertTraps(function() { ex.tInit1(0xffffffff, 0, 1); }, "tInit1 dst u32 wrap");
        assertTraps(function() { ex.tInit1(0, 0xffffffff, 1); }, "tInit1 src u32 wrap");

        // table.copy: non-overlapping low->high & high->low.
        // tbl[3..8] is [800, 900, 10, 20, 30, 40].
        ex.tCopy(9, 6, 3); // tbl[9..11] = [20, 30, 40]
        assertEq(ex.callTable(9), 20, "tCopy non-overlap [9]");
        assertEq(ex.callTable(10), 30, "tCopy non-overlap [10]");
        assertEq(ex.callTable(11), 40, "tCopy non-overlap [11]");

        // table.copy: overlapping forward (dst > src) -> MUST copy backward!
        // Reset tbl[0..5] = [800, 900, 10, 20, 30, 40].
        ex.tInit1(0, 0, 6);
        ex.tCopy(2, 0, 4); // tbl[2..5] should become [800, 900, 10, 20]; tbl[0..1] stay [800, 900].
        assertEq(ex.callTable(0), 800, "tCopy overlap fwd [0]");
        assertEq(ex.callTable(1), 900, "tCopy overlap fwd [1]");
        assertEq(ex.callTable(2), 800, "tCopy overlap fwd [2]");
        assertEq(ex.callTable(3), 900, "tCopy overlap fwd [3]");
        assertEq(ex.callTable(4), 10, "tCopy overlap fwd [4]");
        assertEq(ex.callTable(5), 20, "tCopy overlap fwd [5]");

        // table.copy: overlapping backward (dst < src) -> MUST copy forward!
        ex.tInit1(0, 0, 6); // [800, 900, 10, 20, 30, 40]
        ex.tCopy(0, 2, 4);  // tbl[0..3] should become [10, 20, 30, 40]; tbl[4..5] stay [30, 40].
        assertEq(ex.callTable(0), 10, "tCopy overlap bwd [0]");
        assertEq(ex.callTable(1), 20, "tCopy overlap bwd [1]");
        assertEq(ex.callTable(2), 30, "tCopy overlap bwd [2]");
        assertEq(ex.callTable(3), 40, "tCopy overlap bwd [3]");
        assertEq(ex.callTable(4), 30, "tCopy overlap bwd [4]");
        assertEq(ex.callTable(5), 40, "tCopy overlap bwd [5]");

        // table.copy: self-copy (dst == src).
        ex.tCopy(0, 0, 6);
        assertEq(ex.callTable(0), 10, "tCopy self [0]");
        assertEq(ex.callTable(3), 40, "tCopy self [3]");

        // table.copy: copying null overwrites non-null entries cleanly.
        ex.tbl.set(11, null);
        ex.tCopy(0, 11, 1);
        assertEq(ex.tbl.get(0), null, "tCopy null overwrote slot 0");
        assertTraps(function() { ex.callTable(0); }, "call copied null slot");

        // table.copy bounds & overflow checks.
        ex.tCopy(12, 12, 0);
        ex.tCopy(12, 0, 0);
        ex.tCopy(0, 12, 0);
        assertTraps(function() { ex.tCopy(13, 0, 0); }, "tCopy dst>len len==0");
        assertTraps(function() { ex.tCopy(0, 13, 0); }, "tCopy src>len len==0");
        assertTraps(function() { ex.tCopy(12, 0, 1); }, "tCopy dst+len>len");
        assertTraps(function() { ex.tCopy(0, 12, 1); }, "tCopy src+len>len");
        assertTraps(function() { ex.tCopy(0xffffffff, 0, 1); }, "tCopy dst u32 wrap");
        assertTraps(function() { ex.tCopy(0, 0xffffffff, 1); }, "tCopy src u32 wrap");
        assertTraps(function() { ex.tCopy(0x80000000, 0, 0x80000001); }, "tCopy dst+len u32 wrap");

        // Hot-loop to force FullJIT tier-up on table.init, table.copy, elem.drop.
        for (var iter = 0; iter < 1500; ++iter) {
            ex.tInit1(0, 2, 4);
            ex.tCopy(4, 0, 4);
            if (ex.callTable(7) !== 40) {
                throw new Error("FAIL [hot table.init/copy iter " + iter + "]");
            }
            ex.tInit9(8, 0, 3);
            if (ex.callTable(10) !== 900) {
                throw new Error("FAIL [hot table.init seg9 iter " + iter + "]");
            }
        }
        assertTraps(function() { ex.tCopy(13, 0, 0); }, "post-JIT tCopy OOB");

        // Drop passive1 & passive9 (second bitset byte), verify double-drop and post-drop semantics.
        ex.eDrop1();
        ex.eDrop1();
        ex.tInit1(0, 0, 0);
        ex.tInit1(12, 0, 0);
        assertTraps(function() { ex.tInit1(0, 0, 1); }, "post-drop passiveElem1 len>0");
        assertTraps(function() { ex.tInit1(0, 1, 0); }, "post-drop passiveElem1 src>0");

        // Passive9 still usable after drop1; then drop9.
        ex.tInit9(0, 0, 3);
        assertEq(ex.callTable(0), 40, "elem9 unaffected by eDrop1");
        ex.eDrop9();
        ex.eDrop9();
        ex.tInit9(0, 0, 0);
        assertTraps(function() { ex.tInit9(0, 0, 1); }, "post-drop elem9 len>0");

        // Module with 0-length table (null m_values UBSan test) + module with NO table using passive/declarative elem & elem.drop.
        var modZeroTbl = new WebAssembly.Module(moduleBytes([
            section(1, [2, T_FUNC, 0, 0, T_FUNC, 3, T_I32, T_I32, T_I32, 0]),
            section(3, [3, 0, 1, 1]),
            section(4, [1, T_FUNCREF, 0, 0]),
            section(7, [2].concat(strBytes("tInit"), [0x00, 1], strBytes("tCopy"), [0x00, 2])),
            section(9, [1].concat(passiveElem([0]))),
            section(10, [3].concat(
                funcBody([0], []),
                funcBody([0], [OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2].concat(opTableInit(0, 0))),
                funcBody([0], [OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2].concat(opTableCopy(0, 0)))
            ))
        ]));
        var instZeroTbl = new WebAssembly.Instance(modZeroTbl);
        for (var i = 0; i < 200; ++i) {
            instZeroTbl.exports.tInit(0, 0, 0);
            instZeroTbl.exports.tInit(0, 1, 0);
            instZeroTbl.exports.tCopy(0, 0, 0);
        }
        assertTraps(function() { instZeroTbl.exports.tInit(0, 0, 1); }, "0-len table init len=1");
        assertTraps(function() { instZeroTbl.exports.tCopy(1, 0, 0); }, "0-len table copy dst=1");

        var modNoTbl = new WebAssembly.Module(moduleBytes([
            section(1, [1, T_FUNC, 0, 0]),
            section(3, [2, 0, 0]),
            section(7, [1].concat(strBytes("dropAll"), [0x00, 1])),
            section(9, [2].concat(passiveElem([0]), declarativeElem([0]))),
            section(10, [2].concat(
                funcBody([0], []),
                funcBody([0], opElemDrop(0).concat(opElemDrop(1)))
            ))
        ]));
        var instNoTbl = new WebAssembly.Instance(modNoTbl);
        for (var i = 0; i < 200; ++i) instNoTbl.exports.dropAll();
    })();

    // 4. GlobOpt CSE & Loop-Hoist invalidation across memory.init + duplicate ExtendArg_A chains.
    (function testGlobOptInvalidation() {
        var typeSec = section(1, [
            2,
            T_FUNC, 1, T_I32, 1, T_I32, // 0: (addr/iters) -> i32
            T_FUNC, 2, T_I32, T_I32, 1, T_I32 // 1: (dst, src) -> i32
        ]);
        var funcSec = section(3, [4, 0, 0, 1, 0]);
        var tableSec = section(4, [1, T_FUNCREF, 0, 8]);
        var memSec = section(5, [1, 0, 1]);
        var expSec = section(7, [4].concat(
            strBytes("loadInitReload"), [0x00, 0],
            strBytes("loopInitReload"), [0x00, 1],
            strBytes("dupInitAndCopy"), [0x00, 2],
            strBytes("callee"), [0x00, 3]
        ));
        var elemSec = section(9, [1].concat(passiveElem([3, 3, 3, 3])));
        var dataCountSec = section(12, [2]);

        // f0(addr): store 0x11223344, before=load(addr), memory.init 0 (addr, 0, 4), after=load(addr), return after - before
        var b0 = funcBody([1, 1, T_I32], [
            OP_LOCAL_GET, 0, OP_I32_CONST].concat(sleb32(0x11223344), [OP_I32_STORE, 2, 0,
            OP_LOCAL_GET, 0, OP_I32_LOAD, 2, 0, OP_LOCAL_SET, 1,
            OP_LOCAL_GET, 0, OP_I32_CONST, 0, OP_I32_CONST, 4], opMemInit(0), [
            OP_LOCAL_GET, 0, OP_I32_LOAD, 2, 0,
            OP_LOCAL_GET, 1, OP_I32_SUB
        ]));

        // f1(n): loop i=0..n-1: memory.init 1 (0, i, 1); sum += load8_u(0)
        var b1 = funcBody([1, 2, T_I32], [
            OP_LOOP, T_VOID,
                OP_I32_CONST, 0, OP_LOCAL_GET, 1, OP_I32_CONST, 1].concat(opMemInit(1), [
                OP_LOCAL_GET, 2, OP_I32_CONST, 0, OP_I32_LOAD8_U, 0, 0, OP_I32_ADD, OP_LOCAL_SET, 2,
                OP_LOCAL_GET, 1, OP_I32_CONST, 1, OP_I32_ADD, OP_LOCAL_TEE, 1,
                OP_LOCAL_GET, 0, OP_I32_LT_U, OP_BR_IF, 0,
            OP_END,
            OP_LOCAL_GET, 2
        ]));

        // f2(dst, src): back-to-back memory.init, table.init, table.copy with identical operand registers
        // to stress ExtendArg_A CopyProp protection in GlobOpt.
        var b2 = funcBody([0], [
            OP_LOCAL_GET, 0, OP_I32_CONST, 0, OP_I32_CONST, 4].concat(opMemInit(0),
            [OP_LOCAL_GET, 0, OP_I32_CONST, 0, OP_I32_CONST, 4], opMemInit(0),
            [OP_I32_CONST, 0, OP_I32_CONST, 0, OP_I32_CONST, 2], opTableInit(0, 0),
            [OP_I32_CONST, 0, OP_I32_CONST, 0, OP_I32_CONST, 2], opTableInit(0, 0),
            [OP_I32_CONST, 2, OP_I32_CONST, 0, OP_I32_CONST, 2], opTableCopy(0, 0),
            [OP_I32_CONST, 2, OP_I32_CONST, 0, OP_I32_CONST, 2], opTableCopy(0, 0),
            [OP_LOCAL_GET, 0, OP_I32_LOAD, 2, 0,
             OP_LOCAL_GET, 0, OP_I32_LOAD, 2, 0, OP_I32_CONST, 2, OP_CALL_INDIRECT, 0, 0,
             OP_I32_ADD]
        ));

        // f3(x): return x + 7
        var b3 = funcBody([0], [OP_LOCAL_GET, 0, OP_I32_CONST, 7, OP_I32_ADD]);

        var codeSec = section(10, [4].concat(b0, b1, b2, b3));
        var seqBytes = [];
        for (var k = 0; k < 64; ++k) seqBytes.push(k);
        var dataSec = section(11, [2].concat(
            passiveData([0x78, 0x56, 0x34, 0x12]), // little-endian 0x12345678
            passiveData(seqBytes)
        ));

        var inst = new WebAssembly.Instance(new WebAssembly.Module(moduleBytes([
            typeSec, funcSec, tableSec, memSec, expSec, elemSec, dataCountSec, codeSec, dataSec
        ])));
        var ex = inst.exports;

        var expectedDiff = (0x12345678 - 0x11223344) | 0;
        for (var i = 0; i < 1500; ++i) {
            assertEq(ex.loadInitReload(16), expectedDiff, "loadInitReload iter " + i);
            assertEq(ex.dupInitAndCopy(32, 0), (0x12345678 + (0x12345678 + 7)) | 0, "dupInitAndCopy iter " + i);
        }
        // sum of 0..63 = 2016
        for (var i = 0; i < 200; ++i) {
            assertEq(ex.loopInitReload(64), 2016, "loopInitReload iter " + i);
        }
    })();

    // 5. Exported-function-only GC lifetime + write-barrier stress + mixed global alignment test.
    (function testExportedFunctionLifetimeAndMixedGlobals() {
        var fns = (function createDetachedExports() {
            var typeSec = section(1, [
                3,
                T_FUNC, 3, T_I32, T_I32, T_I32, 0, // 0: (dst, src, len) -> ()
                T_FUNC, 1, T_I32, 1, T_I32,        // 1: (idx) -> i32
                T_FUNC, 0, 1, T_I32                // 2: () -> i32
            ]);
            var funcSec = section(3, [
                7,
                0, // 0: memInit
                1, // 1: load8
                0, // 2: tblInit
                0, // 3: tblCopy
                1, // 4: callTbl
                2, // 5: ret123
                2  // 6: checkGlobals
            ]);
            var tableSec = section(4, [1, T_FUNCREF, 0, 16]);
            var memSec = section(5, [1, 0, 1]);
            // Mixed globals (i32, i64, f32, f64) exercise GetGlobalsByteSize / GetModuleEnvironmentSize alignment
            // with the added WebAssemblyInstanceState slot.
            var globSec = section(6, [
                4,
                T_I32, 1, OP_I32_CONST].concat(sleb32(111), [OP_END,
                T_I64, 1, OP_I64_CONST], sleb32(222), [OP_END,
                T_F32, 1, OP_F32_CONST, 0x00, 0x00, 0x80, 0x3f, OP_END,
                T_F64, 1, OP_F64_CONST, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xf0, 0x3f, OP_END
            ]));
            var expSec = section(7, [6].concat(
                strBytes("memInit"), [0x00, 0],
                strBytes("load8"), [0x00, 1],
                strBytes("tblInit"), [0x00, 2],
                strBytes("tblCopy"), [0x00, 3],
                strBytes("callTbl"), [0x00, 4],
                strBytes("checkGlobals"), [0x00, 6]
            ));
            var elemSec = section(9, [1].concat(passiveElem([5, 6])));
            var dataCountSec = section(12, [1]);
            var codeSec = section(10, [7].concat(
                funcBody([0], [OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2].concat(opMemInit(0))),
                funcBody([0], [OP_LOCAL_GET, 0, OP_I32_LOAD8_U, 0, 0]),
                funcBody([0], [OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2].concat(opTableInit(0, 0))),
                funcBody([0], [OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2].concat(opTableCopy(0, 0))),
                funcBody([0], [OP_LOCAL_GET, 0, OP_CALL_INDIRECT, 2, 0]),
                funcBody([0], [OP_I32_CONST].concat(sleb32(123))),
                funcBody([0], [OP_GLOBAL_GET, 0])
            ));
            var dataBytes = [];
            for (var i = 0; i < 256; ++i) dataBytes.push((i * 7 + 3) & 0xff);
            var dataSec = section(11, [1].concat(passiveData(dataBytes)));

            var raw = moduleBytes([typeSec, funcSec, tableSec, memSec, globSec, expSec, elemSec, dataCountSec, codeSec, dataSec]);
            var mod = new WebAssembly.Module(raw);
            var inst = new WebAssembly.Instance(mod);
            var ex = inst.exports;
            return {
                memInit: ex.memInit,
                load8: ex.load8,
                tblInit: ex.tblInit,
                tblCopy: ex.tblCopy,
                callTbl: ex.callTbl,
                checkGlobals: ex.checkGlobals
            };
        })();

        // Drop all references to raw bytes, Module, Instance, Memory, Table and force multiple GCs!
        forceGC();

        assertEq(fns.checkGlobals(), 111, "mixed globals aligned after GC");

        for (var round = 0; round < 6; ++round) {
            fns.memInit(round * 32, 0, 32);
            for (var j = 0; j < 32; ++j) {
                assertEq(fns.load8(round * 32 + j), (j * 7 + 3) & 0xff, "post-GC memInit round " + round + " byte " + j);
            }
            fns.tblInit(round, 0, 2);
            fns.tblCopy(round + 4, round, 2);
            forceGC();
            assertEq(fns.callTbl(round + 4), 123, "post-GC table.copy[0] round " + round);
            assertEq(fns.callTbl(round + 5), 111, "post-GC table.copy[1] round " + round);
        }
    })();

    // 6. DataCount section ordering, non-minimal LEB128 0xFC sub-opcodes, and negative compile validation.
    (function testValidationAndSectionOrdering() {
        // Valid: DataCount == 0 with absent Data section.
        var validDc0NoData = moduleBytes([
            section(12, [0])
        ]);
        assertEq(WebAssembly.validate(validDc0NoData), true, "DataCount=0 without Data section valid");

        // Valid: Non-minimal LEB128 0xFC sub-opcodes for memory.init (8), table.init (12), table.copy (14).
        var paddedMod = new WebAssembly.Module(moduleBytes([
            section(1, [2, T_FUNC, 3, T_I32, T_I32, T_I32, 0, T_FUNC, 0, 1, T_I32]),
            section(3, [4, 0, 0, 0, 1]),
            section(4, [1, T_FUNCREF, 0, 4]),
            section(5, [1, 0, 1]),
            section(7, [4].concat(
                strBytes("mem"), [0x02, 0],
                strBytes("mi"), [0x00, 0],
                strBytes("ti"), [0x00, 1],
                strBytes("tc"), [0x00, 2]
            )),
            section(9, [1].concat(passiveElem([3]))),
            section(12, [1]),
            section(10, [4].concat(
                funcBody([0], [OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2, OP_PREFIX_FC, 0x88, 0x00, 0x00, 0x00]),
                funcBody([0], [OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2, OP_PREFIX_FC, 0x8c, 0x00, 0x00, 0x00]),
                funcBody([0], [OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2, OP_PREFIX_FC, 0x8e, 0x00, 0x00, 0x00]),
                funcBody([0], [OP_I32_CONST, 42])
            )),
            section(11, [1].concat(passiveData([0x5a])))
        ]));
        var paddedInst = new WebAssembly.Instance(paddedMod);
        paddedInst.exports.mi(0, 0, 1);
        assertEq(new Uint8Array(paddedInst.exports.mem.buffer)[0], 0x5a, "non-minimal LEB128 memory.init");
        paddedInst.exports.ti(0, 0, 1);
        paddedInst.exports.tc(1, 0, 1);

        // Invalid: DataCount != Data.count (missing Data section, too few, too many).
        assertCompileError(moduleBytes([section(12, [1])]), "DataCount=1 with missing Data section");
        assertCompileError(moduleBytes([
            section(12, [2]),
            section(11, [1].concat(passiveData([1])))
        ]), "DataCount=2 vs Data=1");
        assertCompileError(moduleBytes([
            section(12, [1]),
            section(11, [2].concat(passiveData([1]), passiveData([2])))
        ]), "DataCount=1 vs Data=2");

        // Invalid: Wrong section ordering for DataCount (12).
        assertCompileError(moduleBytes([
            section(1, [1, T_FUNC, 0, 0]),
            section(3, [1, 0]),
            section(10, [1].concat(funcBody([0], []))),
            section(12, [0]) // DataCount after Code!
        ]), "DataCount after Code");
        assertCompileError(moduleBytes([
            section(1, [1, T_FUNC, 0, 0]),
            section(3, [1, 0]),
            section(4, [1, T_FUNCREF, 0, 1]),
            section(12, [0]), // DataCount before Element!
            section(9, [1].concat(passiveElem([0]))),
            section(10, [1].concat(funcBody([0], [])))
        ]), "DataCount before Element");
        assertCompileError(moduleBytes([
            section(12, [0]),
            section(12, [0]) // Duplicate DataCount!
        ]), "Duplicate DataCount");

        // Invalid: memory.init / data.drop without DataCount section (including in unreachable code).
        assertCompileError(moduleBytes([
            section(1, [1, T_FUNC, 3, T_I32, T_I32, T_I32, 0]),
            section(3, [1, 0]),
            section(5, [1, 0, 1]),
            section(10, [1].concat(funcBody([0], [OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2].concat(opMemInit(0))))),
            section(11, [1].concat(passiveData([1])))
        ]), "memory.init without DataCount");
        assertCompileError(moduleBytes([
            section(1, [1, T_FUNC, 0, 0]),
            section(3, [1, 0]),
            section(10, [1].concat(funcBody([0], [OP_UNREACHABLE].concat(opDataDrop(0))))),
            section(11, [1].concat(passiveData([1])))
        ]), "unreachable data.drop without DataCount");

        // Invalid: segment index OOB.
        assertCompileError(moduleBytes([
            section(1, [1, T_FUNC, 3, T_I32, T_I32, T_I32, 0]),
            section(3, [1, 0]),
            section(5, [1, 0, 1]),
            section(12, [1]),
            section(10, [1].concat(funcBody([0], [OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2].concat(opMemInit(1))))),
            section(11, [1].concat(passiveData([1])))
        ]), "memory.init dataIdx OOB");
        assertCompileError(moduleBytes([
            section(1, [1, T_FUNC, 0, 0]),
            section(3, [1, 0]),
            section(12, [1]),
            section(10, [1].concat(funcBody([0], opDataDrop(1)))),
            section(11, [1].concat(passiveData([1])))
        ]), "data.drop dataIdx OOB");
        assertCompileError(moduleBytes([
            section(1, [1, T_FUNC, 3, T_I32, T_I32, T_I32, 0]),
            section(3, [1, 0]),
            section(4, [1, T_FUNCREF, 0, 1]),
            section(9, [1].concat(passiveElem([0]))),
            section(10, [1].concat(funcBody([0], [OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2].concat(opTableInit(1, 0)))))
        ]), "table.init elemIdx OOB");
        assertCompileError(moduleBytes([
            section(1, [1, T_FUNC, 0, 0]),
            section(3, [1, 0]),
            section(9, [1].concat(passiveElem([0]))),
            section(10, [1].concat(funcBody([0], opElemDrop(1))))
        ]), "elem.drop elemIdx OOB");

        // Invalid: missing memory / table, non-zero memIdx / tableIdx, invalid segment flags / elemkind, wrong operand types.
        assertCompileError(moduleBytes([
            section(1, [1, T_FUNC, 3, T_I32, T_I32, T_I32, 0]),
            section(3, [1, 0]),
            section(12, [1]),
            section(10, [1].concat(funcBody([0], [OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2].concat(opMemInit(0))))),
            section(11, [1].concat(passiveData([1])))
        ]), "memory.init without memory");
        assertCompileError(moduleBytes([
            section(1, [1, T_FUNC, 3, T_I32, T_I32, T_I32, 0]),
            section(3, [1, 0]),
            section(5, [1, 0, 1]),
            section(12, [1]),
            section(10, [1].concat(funcBody([0], [OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2, OP_PREFIX_FC, 0x08, 0x00, 0x01]))),
            section(11, [1].concat(passiveData([1])))
        ]), "memory.init reserved byte != 0");
        assertCompileError(moduleBytes([
            section(1, [1, T_FUNC, 3, T_I32, T_I32, T_I32, 0]),
            section(3, [1, 0]),
            section(9, [1].concat(passiveElem([0]))),
            section(10, [1].concat(funcBody([0], [OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2].concat(opTableInit(0, 0)))))
        ]), "table.init without table");
        assertCompileError(moduleBytes([
            section(1, [1, T_FUNC, 3, T_I32, T_I32, T_I32, 0]),
            section(3, [1, 0]),
            section(4, [1, T_FUNCREF, 0, 1]),
            section(9, [1].concat(passiveElem([0]))),
            section(10, [1].concat(funcBody([0], [OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2].concat(opTableInit(0, 1)))))
        ]), "table.init tableIdx != 0");
        assertCompileError(moduleBytes([
            section(1, [1, T_FUNC, 3, T_I32, T_I32, T_I32, 0]),
            section(3, [1, 0]),
            section(10, [1].concat(funcBody([0], [OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2].concat(opTableCopy(0, 0)))))
        ]), "table.copy without table");
        assertCompileError(moduleBytes([
            section(1, [1, T_FUNC, 3, T_I32, T_I32, T_I32, 0]),
            section(3, [1, 0]),
            section(4, [1, T_FUNCREF, 0, 1]),
            section(10, [1].concat(funcBody([0], [OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2].concat(opTableCopy(1, 0)))))
        ]), "table.copy dstTableIdx != 0");
        assertCompileError(moduleBytes([
            section(1, [1, T_FUNC, 3, T_I32, T_I32, T_I32, 0]),
            section(3, [1, 0]),
            section(4, [1, T_FUNCREF, 0, 1]),
            section(10, [1].concat(funcBody([0], [OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2].concat(opTableCopy(0, 1)))))
        ]), "table.copy srcTableIdx != 0");
        assertCompileError(moduleBytes([
            section(5, [1, 0, 1]),
            section(11, [1, 0x03, 0x00]) // invalid data flags=3
        ]), "invalid data flags=3");
        assertCompileError(moduleBytes([
            section(5, [1, 0, 1]),
            section(11, [1].concat(activeData2(1, 0, [1]))) // active data flags=2 memIdx=1
        ]), "active data flags=2 memIdx=1");
        assertCompileError(moduleBytes([
            section(1, [1, T_FUNC, 0, 0]),
            section(3, [1, 0]),
            section(4, [1, T_FUNCREF, 0, 1]),
            section(9, [1, 0x04, 0x00]), // invalid elem flags=4
            section(10, [1].concat(funcBody([0], [])))
        ]), "invalid elem flags=4");
        assertCompileError(moduleBytes([
            section(1, [1, T_FUNC, 0, 0]),
            section(3, [1, 0]),
            section(4, [1, T_FUNCREF, 0, 1]),
            section(9, [1, 0x01, 0x01, 0x00]), // invalid elemkind=0x01
            section(10, [1].concat(funcBody([0], [])))
        ]), "invalid passive elemkind=0x01");
        assertCompileError(moduleBytes([
            section(1, [1, T_FUNC, 3, T_I64, T_I32, T_I32, 0]),
            section(3, [1, 0]),
            section(5, [1, 0, 1]),
            section(12, [1]),
            section(10, [1].concat(funcBody([0], [OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2].concat(opMemInit(0))))),
            section(11, [1].concat(passiveData([1])))
        ]), "memory.init wrong dst type i64");
        assertCompileError(moduleBytes([
            section(1, [1, T_FUNC, 3, T_I32, T_I64, T_I32, 0]),
            section(3, [1, 0]),
            section(4, [1, T_FUNCREF, 0, 1]),
            section(9, [1].concat(passiveElem([0]))),
            section(10, [1].concat(funcBody([0], [OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2].concat(opTableInit(0, 0)))))
        ]), "table.init wrong src type i64");
        assertCompileError(moduleBytes([
            section(1, [1, T_FUNC, 3, T_I32, T_I32, T_I64, 0]),
            section(3, [1, 0]),
            section(4, [1, T_FUNCREF, 0, 1]),
            section(10, [1].concat(funcBody([0], [OP_LOCAL_GET, 0, OP_LOCAL_GET, 1, OP_LOCAL_GET, 2].concat(opTableCopy(0, 0)))))
        ]), "table.copy wrong len type i64");
    })();

    print("PASSED");
}
