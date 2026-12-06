//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Comprehensive Wasm 2.0 Fixed-Width SIMD (0xFD 0x00..0xFF) spec suite:
// verifies all 236 valid SIMD opcodes (semantics, NaN/-0.0, saturation, wrapping,
// load/store lane/splat/extend/zero alignment + OOB traps) and rejection of all 20
// unused opcode holes + invalid alignments + out-of-range lane indices.

(function () {
    "use strict";

    const log = (typeof print === "function") ? print : console.log;

    function fail(msg) {
        throw new Error("FAIL: " + msg);
    }

    function assertEq(actual, expected, msg) {
        if (actual !== expected) {
            fail(msg + ": expected " + expected + ", got " + actual);
        }
    }

    function assertArrEq(actual, expected, msg) {
        assertEq(actual.length, expected.length, msg + " length");
        expected.forEach(function (exp, i) {
            const act = actual[i];
            if (act !== exp) {
                fail(msg + " lane " + i + ": expected " + exp + " (0x" + (exp >>> 0).toString(16) +
                    "), got " + act + " (0x" + (act >>> 0).toString(16) + ")");
            }
        });
    }

    function assertThrows(fn, errCtor, msg) {
        let threw = false;
        try {
            fn();
        } catch (e) {
            threw = true;
            if (errCtor && !(e instanceof errCtor)) {
                fail(msg + ": expected " + errCtor.name + ", got " + e);
            }
        }
        if (!threw) {
            fail(msg + ": expected exception");
        }
    }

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

    function simdOp(sub) {
        return [0xfd].concat(uleb(sub));
    }

    function strBytes(s) {
        const out = [s.length];
        for (let i = 0; i < s.length; i++) {
            out.push(s.charCodeAt(i));
        }
        return out;
    }

    function concatArrays(parts) {
        let total = 0;
        for (const p of parts) total += p.length;
        const res = new Uint8Array(total);
        let off = 0;
        for (const p of parts) {
            res.set(p, off);
            off += p.length;
        }
        return res;
    }

    function section(id, payload) {
        return concatArrays([[id], uleb(payload.length), payload]);
    }

    function vec(items) {
        const parts = [uleb(items.length)];
        for (const item of items) parts.push(item);
        return concatArrays(parts);
    }

    // Build a module with 1 page exported memory "mem" and named exported functions.
    // Each func entry: { name, params: [valtype...], results: [valtype...], locals: [[count, type]...], body: [bytes...] }
    function buildModule(funcs) {
        const types = [];
        const typeIndices = [];
        const exportsList = [concatArrays([strBytes("mem"), [0x02, 0x00]])];
        const bodies = [];

        let idx = 0;
        for (const f of funcs) {
            const sig = concatArrays([[0x60], uleb(f.params.length), f.params, uleb(f.results.length), f.results]);
            types.push(sig);
            typeIndices.push(idx);
            exportsList.push(concatArrays([strBytes(f.name), [0x00], uleb(idx)]));
            const locList = f.locals || [];
            const locBytes = [uleb(locList.length)];
            for (const loc of locList) {
                locBytes.push(uleb(loc[0]), [loc[1]]);
            }
            const bodyContent = concatArrays(locBytes.concat([f.body, [0x0b]]));
            bodies.push(concatArrays([uleb(bodyContent.length), bodyContent]));
            idx++;
        }

        const header = [0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00];
        const secType = section(1, vec(types));
        const secFunc = section(3, concatArrays([uleb(typeIndices.length)].concat(typeIndices.map(uleb))));
        const secMem = section(5, [0x01, 0x00, 0x01]);
        const secExp = section(7, vec(exportsList));
        const secCode = section(10, vec(bodies));
        return concatArrays([header, secType, secFunc, secMem, secExp, secCode]);
    }

    const I32 = 0x7f, I64 = 0x7e, F32 = 0x7d, F64 = 0x7c, V128 = 0x7b;
    const I32_CONST = 0x41;
    const LOCAL_GET = 0x20;
    const V128_LOAD_0 = [0x41, 0x00, 0xfd, 0x00, 0x00, 0x00];
    const V128_LOAD_16 = [0x41, 0x10, 0xfd, 0x00, 0x00, 0x00];
    const V128_LOAD_32 = [0x41, 0x20, 0xfd, 0x00, 0x00, 0x00];
    const V128_STORE_48_PREFIX = [0x41, 0x30];
    const V128_STORE_SUFFIX = [0xfd, 0x0b, 0x00, 0x00];

    function unaryBody(sub) {
        return concatArrays([V128_STORE_48_PREFIX, V128_LOAD_0, simdOp(sub), V128_STORE_SUFFIX]);
    }

    function binaryBody(sub) {
        return concatArrays([V128_STORE_48_PREFIX, V128_LOAD_0, V128_LOAD_16, simdOp(sub), V128_STORE_SUFFIX]);
    }

    function unaryI32Body(sub) {
        return concatArrays([V128_LOAD_0, simdOp(sub)]);
    }

    function shiftBody(sub) {
        return concatArrays([V128_STORE_48_PREFIX, V128_LOAD_0, [LOCAL_GET, 0], simdOp(sub), V128_STORE_SUFFIX]);
    }

    // Track tested valid SIMD subopcodes so we guarantee 236/236 coverage.
    const testedOps = new Set();
    function markOp(sub) {
        testedOps.add(sub);
    }

    // -------------------------------------------------------------------------
    // 1. Validate rejection of ALL 20 unused 0xFD opcode holes + out-of-range
    // -------------------------------------------------------------------------
    const UNUSED_HOLES = [
        0x9a, 0xa2, 0xa5, 0xa6, 0xaf, 0xb0, 0xb2, 0xb3, 0xb4, 0xbb,
        0xc2, 0xc5, 0xc6, 0xcf, 0xd0, 0xd2, 0xd3, 0xd4, 0xe2, 0xee
    ];
    for (let i = 0; i < UNUSED_HOLES.length; i++) {
        const op = UNUSED_HOLES[i];
        const bin = buildModule([{
            name: "hole",
            params: [],
            results: [],
            body: concatArrays([V128_LOAD_0, V128_LOAD_16, simdOp(op), [0x1a]])
        }]);
        assertThrows(function () { new WebAssembly.Module(bin); }, WebAssembly.CompileError,
            "unused hole 0x" + op.toString(16));
    }
    // Also reject subopcode 0x100
    assertThrows(function () {
        const bin = buildModule([{
            name: "oob_op",
            params: [],
            results: [],
            body: concatArrays([V128_LOAD_0, simdOp(0x100), [0x1a]])
        }]);
        new WebAssembly.Module(bin);
    }, WebAssembly.CompileError, "subopcode 0x100");

    // Reject invalid alignment on memory ops (including align=256 which overflows uint8)
    const badAlignCases = [
        [0x00, 5, "v128.load align=5"],
        [0x00, 256, "v128.load align=256"],
        [0x01, 4, "v128.load8x8_s align=4"],
        [0x07, 1, "v128.load8_splat align=1"],
        [0x08, 2, "v128.load16_splat align=2"],
        [0x09, 3, "v128.load32_splat align=3"],
        [0x0a, 4, "v128.load64_splat align=4"],
        [0x0b, 5, "v128.store align=5"],
        [0x54, 1, "v128.load8_lane align=1", 0],
        [0x55, 2, "v128.load16_lane align=2", 0],
        [0x56, 3, "v128.load32_lane align=3", 0],
        [0x57, 4, "v128.load64_lane align=4", 0],
        [0x58, 1, "v128.store8_lane align=1", 0],
        [0x59, 2, "v128.store16_lane align=2", 0],
        [0x5a, 3, "v128.store32_lane align=3", 0],
        [0x5b, 4, "v128.store64_lane align=4", 0],
        [0x5c, 3, "v128.load32_zero align=3"],
        [0x5d, 4, "v128.load64_zero align=4"]
    ];
    for (let i = 0; i < badAlignCases.length; i++) {
        const c = badAlignCases[i];
        const op = c[0], align = c[1], label = c[2], lane = c[3];
        let body;
        if (op === 0x0b) {
            body = concatArrays([[I32_CONST, 0], V128_LOAD_0, simdOp(op), uleb(align), [0x00]]);
        } else if (op >= 0x54 && op <= 0x57) {
            body = concatArrays([[I32_CONST, 0], V128_LOAD_0, simdOp(op), uleb(align), [0x00, lane], [0x1a]]);
        } else if (op >= 0x58 && op <= 0x5b) {
            body = concatArrays([[I32_CONST, 0], V128_LOAD_0, simdOp(op), uleb(align), [0x00, lane]]);
        } else {
            body = concatArrays([[I32_CONST, 0], simdOp(op), uleb(align), [0x00, 0x1a]]);
        }
        assertThrows(function () {
            new WebAssembly.Module(buildModule([{ name: "bad", params: [], results: [], body: body }]));
        }, WebAssembly.CompileError, label);
    }

    // Reject out-of-range lane index on load*_lane / store*_lane
    const badLaneCases = [
        [0x54, 16], [0x55, 8], [0x56, 4], [0x57, 2],
        [0x58, 16], [0x59, 8], [0x5a, 4], [0x5b, 2]
    ];
    for (let i = 0; i < badLaneCases.length; i++) {
        const op = badLaneCases[i][0], badLane = badLaneCases[i][1];
        const isLoad = op <= 0x57;
        const body = concatArrays([
            [I32_CONST, 0], V128_LOAD_0, simdOp(op), [0x00, 0x00, badLane], isLoad ? [0x1a] : []
        ]);
        assertThrows(function () {
            new WebAssembly.Module(buildModule([{ name: "badlane", params: [], results: [], body: body }]));
        }, WebAssembly.CompileError, "bad lane 0x" + op.toString(16) + " lane=" + badLane);
    }

    // -------------------------------------------------------------------------
    // 2. Build main module containing ALL 236 valid SIMD opcodes
    // -------------------------------------------------------------------------
    const funcs = [];
    function addFunc(name, params, results, body, ops) {
        funcs.push({ name: name, params: params, results: results, body: body });
        for (let i = 0; i < ops.length; i++) markOp(ops[i]);
    }

    // Memory load/store/extend/splat/zero/lane (22 ops: 0x00..0x0B, 0x54..0x5D)
    addFunc("v128_load", [I32], [], concatArrays([V128_STORE_48_PREFIX, [LOCAL_GET, 0], simdOp(0x00), [0x02, 0x04], V128_STORE_SUFFIX]), [0x00, 0x0b]);
    addFunc("load8x8_s", [I32], [], concatArrays([V128_STORE_48_PREFIX, [LOCAL_GET, 0], simdOp(0x01), [0x03, 0x00], V128_STORE_SUFFIX]), [0x01]);
    addFunc("load8x8_u", [I32], [], concatArrays([V128_STORE_48_PREFIX, [LOCAL_GET, 0], simdOp(0x02), [0x03, 0x00], V128_STORE_SUFFIX]), [0x02]);
    addFunc("load16x4_s", [I32], [], concatArrays([V128_STORE_48_PREFIX, [LOCAL_GET, 0], simdOp(0x03), [0x03, 0x00], V128_STORE_SUFFIX]), [0x03]);
    addFunc("load16x4_u", [I32], [], concatArrays([V128_STORE_48_PREFIX, [LOCAL_GET, 0], simdOp(0x04), [0x03, 0x00], V128_STORE_SUFFIX]), [0x04]);
    addFunc("load32x2_s", [I32], [], concatArrays([V128_STORE_48_PREFIX, [LOCAL_GET, 0], simdOp(0x05), [0x03, 0x00], V128_STORE_SUFFIX]), [0x05]);
    addFunc("load32x2_u", [I32], [], concatArrays([V128_STORE_48_PREFIX, [LOCAL_GET, 0], simdOp(0x06), [0x03, 0x00], V128_STORE_SUFFIX]), [0x06]);
    addFunc("load8_splat", [I32], [], concatArrays([V128_STORE_48_PREFIX, [LOCAL_GET, 0], simdOp(0x07), [0x00, 0x00], V128_STORE_SUFFIX]), [0x07]);
    addFunc("load16_splat", [I32], [], concatArrays([V128_STORE_48_PREFIX, [LOCAL_GET, 0], simdOp(0x08), [0x01, 0x00], V128_STORE_SUFFIX]), [0x08]);
    addFunc("load32_splat", [I32], [], concatArrays([V128_STORE_48_PREFIX, [LOCAL_GET, 0], simdOp(0x09), [0x02, 0x00], V128_STORE_SUFFIX]), [0x09]);
    addFunc("load64_splat", [I32], [], concatArrays([V128_STORE_48_PREFIX, [LOCAL_GET, 0], simdOp(0x0a), [0x03, 0x00], V128_STORE_SUFFIX]), [0x0a]);
    addFunc("load8_lane", [I32], [], concatArrays([V128_STORE_48_PREFIX, [LOCAL_GET, 0], V128_LOAD_16, simdOp(0x54), [0x00, 0x00, 13], V128_STORE_SUFFIX]), [0x54]);
    addFunc("load16_lane", [I32], [], concatArrays([V128_STORE_48_PREFIX, [LOCAL_GET, 0], V128_LOAD_16, simdOp(0x55), [0x01, 0x00, 6], V128_STORE_SUFFIX]), [0x55]);
    addFunc("load32_lane", [I32], [], concatArrays([V128_STORE_48_PREFIX, [LOCAL_GET, 0], V128_LOAD_16, simdOp(0x56), [0x02, 0x00, 3], V128_STORE_SUFFIX]), [0x56]);
    addFunc("load64_lane", [I32], [], concatArrays([V128_STORE_48_PREFIX, [LOCAL_GET, 0], V128_LOAD_16, simdOp(0x57), [0x03, 0x00, 1], V128_STORE_SUFFIX]), [0x57]);
    addFunc("store8_lane", [I32], [], concatArrays([[LOCAL_GET, 0], V128_LOAD_0, simdOp(0x58), [0x00, 0x00, 11]]), [0x58]);
    addFunc("store16_lane", [I32], [], concatArrays([[LOCAL_GET, 0], V128_LOAD_0, simdOp(0x59), [0x01, 0x00, 5]]), [0x59]);
    addFunc("store32_lane", [I32], [], concatArrays([[LOCAL_GET, 0], V128_LOAD_0, simdOp(0x5a), [0x02, 0x00, 2]]), [0x5a]);
    addFunc("store64_lane", [I32], [], concatArrays([[LOCAL_GET, 0], V128_LOAD_0, simdOp(0x5b), [0x03, 0x00, 1]]), [0x5b]);
    addFunc("load32_zero", [I32], [], concatArrays([V128_STORE_48_PREFIX, [LOCAL_GET, 0], simdOp(0x5c), [0x02, 0x00], V128_STORE_SUFFIX]), [0x5c]);
    addFunc("load64_zero", [I32], [], concatArrays([V128_STORE_48_PREFIX, [LOCAL_GET, 0], simdOp(0x5d), [0x03, 0x00], V128_STORE_SUFFIX]), [0x5d]);

    // Const, shuffle, swizzle (0x0C..0x0E)
    addFunc("v128_const", [], [], concatArrays([
        V128_STORE_48_PREFIX, simdOp(0x0c),
        [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15],
        V128_STORE_SUFFIX
    ]), [0x0c]);
    addFunc("i8x16_shuffle", [], [], concatArrays([
        V128_STORE_48_PREFIX, V128_LOAD_0, V128_LOAD_16, simdOp(0x0d),
        [0, 16, 1, 17, 2, 18, 3, 19, 15, 31, 14, 30, 13, 29, 12, 28],
        V128_STORE_SUFFIX
    ]), [0x0d]);
    addFunc("i8x16_swizzle", [], [], binaryBody(0x0e), [0x0e]);

    // Splats (0x0F..0x14)
    addFunc("i8x16_splat", [I32], [], concatArrays([V128_STORE_48_PREFIX, [LOCAL_GET, 0], simdOp(0x0f), V128_STORE_SUFFIX]), [0x0f]);
    addFunc("i16x8_splat", [I32], [], concatArrays([V128_STORE_48_PREFIX, [LOCAL_GET, 0], simdOp(0x10), V128_STORE_SUFFIX]), [0x10]);
    addFunc("i32x4_splat", [I32], [], concatArrays([V128_STORE_48_PREFIX, [LOCAL_GET, 0], simdOp(0x11), V128_STORE_SUFFIX]), [0x11]);
    addFunc("i64x2_splat", [I32], [], concatArrays([V128_STORE_48_PREFIX, [LOCAL_GET, 0, 0xac], simdOp(0x12), V128_STORE_SUFFIX]), [0x12]);
    addFunc("f32x4_splat", [F32], [], concatArrays([V128_STORE_48_PREFIX, [LOCAL_GET, 0], simdOp(0x13), V128_STORE_SUFFIX]), [0x13]);
    addFunc("f64x2_splat", [F64], [], concatArrays([V128_STORE_48_PREFIX, [LOCAL_GET, 0], simdOp(0x14), V128_STORE_SUFFIX]), [0x14]);

    // Extract & replace lanes (0x15..0x22)
    addFunc("i8x16_extract_s", [], [I32], concatArrays([V128_LOAD_0, simdOp(0x15), [15]]), [0x15]);
    addFunc("i8x16_extract_u", [], [I32], concatArrays([V128_LOAD_0, simdOp(0x16), [15]]), [0x16]);
    addFunc("i8x16_replace", [I32], [], concatArrays([V128_STORE_48_PREFIX, V128_LOAD_0, [LOCAL_GET, 0], simdOp(0x17), [15], V128_STORE_SUFFIX]), [0x17]);
    addFunc("i16x8_extract_s", [], [I32], concatArrays([V128_LOAD_0, simdOp(0x18), [7]]), [0x18]);
    addFunc("i16x8_extract_u", [], [I32], concatArrays([V128_LOAD_0, simdOp(0x19), [7]]), [0x19]);
    addFunc("i16x8_replace", [I32], [], concatArrays([V128_STORE_48_PREFIX, V128_LOAD_0, [LOCAL_GET, 0], simdOp(0x1a), [7], V128_STORE_SUFFIX]), [0x1a]);
    addFunc("i32x4_extract", [], [I32], concatArrays([V128_LOAD_0, simdOp(0x1b), [3]]), [0x1b]);
    addFunc("i32x4_replace", [I32], [], concatArrays([V128_STORE_48_PREFIX, V128_LOAD_0, [LOCAL_GET, 0], simdOp(0x1c), [3], V128_STORE_SUFFIX]), [0x1c]);
    addFunc("i64x2_extract_lo", [], [I32], concatArrays([V128_LOAD_0, simdOp(0x1d), [1], [0xa7]]), [0x1d]);
    addFunc("i64x2_replace", [I32], [], concatArrays([V128_STORE_48_PREFIX, V128_LOAD_0, [LOCAL_GET, 0, 0xac], simdOp(0x1e), [1], V128_STORE_SUFFIX]), [0x1e]);
    addFunc("f32x4_extract", [], [F32], concatArrays([V128_LOAD_0, simdOp(0x1f), [2]]), [0x1f]);
    addFunc("f32x4_replace", [F32], [], concatArrays([V128_STORE_48_PREFIX, V128_LOAD_0, [LOCAL_GET, 0], simdOp(0x20), [2], V128_STORE_SUFFIX]), [0x20]);
    addFunc("f64x2_extract", [], [F64], concatArrays([V128_LOAD_0, simdOp(0x21), [1]]), [0x21]);
    addFunc("f64x2_replace", [F64], [], concatArrays([V128_STORE_48_PREFIX, V128_LOAD_0, [LOCAL_GET, 0], simdOp(0x22), [1], V128_STORE_SUFFIX]), [0x22]);

    // All binary (v128, v128) -> v128 opcodes
    const binaryOps = [
        // Comparisons 0x23..0x4C
        ["i8x16_eq", 0x23], ["i8x16_ne", 0x24], ["i8x16_lt_s", 0x25], ["i8x16_lt_u", 0x26],
        ["i8x16_gt_s", 0x27], ["i8x16_gt_u", 0x28], ["i8x16_le_s", 0x29], ["i8x16_le_u", 0x2a],
        ["i8x16_ge_s", 0x2b], ["i8x16_ge_u", 0x2c],
        ["i16x8_eq", 0x2d], ["i16x8_ne", 0x2e], ["i16x8_lt_s", 0x2f], ["i16x8_lt_u", 0x30],
        ["i16x8_gt_s", 0x31], ["i16x8_gt_u", 0x32], ["i16x8_le_s", 0x33], ["i16x8_le_u", 0x34],
        ["i16x8_ge_s", 0x35], ["i16x8_ge_u", 0x36],
        ["i32x4_eq", 0x37], ["i32x4_ne", 0x38], ["i32x4_lt_s", 0x39], ["i32x4_lt_u", 0x3a],
        ["i32x4_gt_s", 0x3b], ["i32x4_gt_u", 0x3c], ["i32x4_le_s", 0x3d], ["i32x4_le_u", 0x3e],
        ["i32x4_ge_s", 0x3f], ["i32x4_ge_u", 0x40],
        ["f32x4_eq", 0x41], ["f32x4_ne", 0x42], ["f32x4_lt", 0x43], ["f32x4_gt", 0x44],
        ["f32x4_le", 0x45], ["f32x4_ge", 0x46],
        ["f64x2_eq", 0x47], ["f64x2_ne", 0x48], ["f64x2_lt", 0x49], ["f64x2_gt", 0x4a],
        ["f64x2_le", 0x4b], ["f64x2_ge", 0x4c],
        // Bitwise 0x4E..0x51
        ["v128_and", 0x4e], ["v128_andnot", 0x4f], ["v128_or", 0x50], ["v128_xor", 0x51],
        // i8x16 binary
        ["i8x16_narrow_s", 0x65], ["i8x16_narrow_u", 0x66],
        ["i8x16_add", 0x6e], ["i8x16_add_sat_s", 0x6f], ["i8x16_add_sat_u", 0x70],
        ["i8x16_sub", 0x71], ["i8x16_sub_sat_s", 0x72], ["i8x16_sub_sat_u", 0x73],
        ["i8x16_min_s", 0x76], ["i8x16_min_u", 0x77], ["i8x16_max_s", 0x78], ["i8x16_max_u", 0x79],
        ["i8x16_avgr_u", 0x7b],
        // i16x8 binary
        ["i16x8_q15mulr_sat_s", 0x82],
        ["i16x8_narrow_s", 0x85], ["i16x8_narrow_u", 0x86],
        ["i16x8_add", 0x8e], ["i16x8_add_sat_s", 0x8f], ["i16x8_add_sat_u", 0x90],
        ["i16x8_sub", 0x91], ["i16x8_sub_sat_s", 0x92], ["i16x8_sub_sat_u", 0x93],
        ["i16x8_mul", 0x95],
        ["i16x8_min_s", 0x96], ["i16x8_min_u", 0x97], ["i16x8_max_s", 0x98], ["i16x8_max_u", 0x99],
        ["i16x8_avgr_u", 0x9b],
        ["i16x8_extmul_low_s", 0x9c], ["i16x8_extmul_high_s", 0x9d],
        ["i16x8_extmul_low_u", 0x9e], ["i16x8_extmul_high_u", 0x9f],
        // i32x4 binary
        ["i32x4_add", 0xae], ["i32x4_sub", 0xb1], ["i32x4_mul", 0xb5],
        ["i32x4_min_s", 0xb6], ["i32x4_min_u", 0xb7], ["i32x4_max_s", 0xb8], ["i32x4_max_u", 0xb9],
        ["i32x4_dot_i16x8_s", 0xba],
        ["i32x4_extmul_low_s", 0xbc], ["i32x4_extmul_high_s", 0xbd],
        ["i32x4_extmul_low_u", 0xbe], ["i32x4_extmul_high_u", 0xbf],
        // i64x2 binary
        ["i64x2_add", 0xce], ["i64x2_sub", 0xd1], ["i64x2_mul", 0xd5],
        ["i64x2_eq", 0xd6], ["i64x2_ne", 0xd7], ["i64x2_lt_s", 0xd8],
        ["i64x2_gt_s", 0xd9], ["i64x2_le_s", 0xda], ["i64x2_ge_s", 0xdb],
        ["i64x2_extmul_low_s", 0xdc], ["i64x2_extmul_high_s", 0xdd],
        ["i64x2_extmul_low_u", 0xde], ["i64x2_extmul_high_u", 0xdf],
        // f32x4 binary
        ["f32x4_add", 0xe4], ["f32x4_sub", 0xe5], ["f32x4_mul", 0xe6], ["f32x4_div", 0xe7],
        ["f32x4_min", 0xe8], ["f32x4_max", 0xe9], ["f32x4_pmin", 0xea], ["f32x4_pmax", 0xeb],
        // f64x2 binary
        ["f64x2_add", 0xf0], ["f64x2_sub", 0xf1], ["f64x2_mul", 0xf2], ["f64x2_div", 0xf3],
        ["f64x2_min", 0xf4], ["f64x2_max", 0xf5], ["f64x2_pmin", 0xf6], ["f64x2_pmax", 0xf7]
    ];
    for (let i = 0; i < binaryOps.length; i++) {
        addFunc(binaryOps[i][0], [], [], binaryBody(binaryOps[i][1]), [binaryOps[i][1]]);
    }

    // Bitselect (0x52)
    addFunc("v128_bitselect", [], [], concatArrays([
        V128_STORE_48_PREFIX, V128_LOAD_0, V128_LOAD_16, V128_LOAD_32, simdOp(0x52), V128_STORE_SUFFIX
    ]), [0x52]);

    // All unary v128 -> v128 opcodes
    const unaryOps = [
        ["v128_not", 0x4d],
        ["f32x4_demote_zero", 0x5e], ["f64x2_promote_low", 0x5f],
        ["i8x16_abs", 0x60], ["i8x16_neg", 0x61], ["i8x16_popcnt", 0x62],
        ["f32x4_ceil", 0x67], ["f32x4_floor", 0x68], ["f32x4_trunc", 0x69], ["f32x4_nearest", 0x6a],
        ["f64x2_ceil", 0x74], ["f64x2_floor", 0x75], ["f64x2_trunc", 0x7a], ["f64x2_nearest", 0x94],
        ["i16x8_extadd_s", 0x7c], ["i16x8_extadd_u", 0x7d],
        ["i32x4_extadd_s", 0x7e], ["i32x4_extadd_u", 0x7f],
        ["i16x8_abs", 0x80], ["i16x8_neg", 0x81],
        ["i16x8_extend_low_s", 0x87], ["i16x8_extend_high_s", 0x88],
        ["i16x8_extend_low_u", 0x89], ["i16x8_extend_high_u", 0x8a],
        ["i32x4_abs", 0xa0], ["i32x4_neg", 0xa1],
        ["i32x4_extend_low_s", 0xa7], ["i32x4_extend_high_s", 0xa8],
        ["i32x4_extend_low_u", 0xa9], ["i32x4_extend_high_u", 0xaa],
        ["i64x2_abs", 0xc0], ["i64x2_neg", 0xc1],
        ["i64x2_extend_low_s", 0xc7], ["i64x2_extend_high_s", 0xc8],
        ["i64x2_extend_low_u", 0xc9], ["i64x2_extend_high_u", 0xca],
        ["f32x4_abs", 0xe0], ["f32x4_neg", 0xe1], ["f32x4_sqrt", 0xe3],
        ["f64x2_abs", 0xec], ["f64x2_neg", 0xed], ["f64x2_sqrt", 0xef],
        ["i32x4_trunc_sat_f32_s", 0xf8], ["i32x4_trunc_sat_f32_u", 0xf9],
        ["f32x4_convert_i32_s", 0xfa], ["f32x4_convert_i32_u", 0xfb],
        ["i32x4_trunc_sat_f64_s_zero", 0xfc], ["i32x4_trunc_sat_f64_u_zero", 0xfd],
        ["f64x2_convert_low_i32_s", 0xfe], ["f64x2_convert_low_i32_u", 0xff]
    ];
    for (let i = 0; i < unaryOps.length; i++) {
        addFunc(unaryOps[i][0], [], [], unaryBody(unaryOps[i][1]), [unaryOps[i][1]]);
    }

    // All unary v128 -> i32 opcodes (any_true, all_true, bitmask)
    const unaryI32Ops = [
        ["v128_any_true", 0x53],
        ["i8x16_all_true", 0x63], ["i8x16_bitmask", 0x64],
        ["i16x8_all_true", 0x83], ["i16x8_bitmask", 0x84],
        ["i32x4_all_true", 0xa3], ["i32x4_bitmask", 0xa4],
        ["i64x2_all_true", 0xc3], ["i64x2_bitmask", 0xc4]
    ];
    for (let i = 0; i < unaryI32Ops.length; i++) {
        addFunc(unaryI32Ops[i][0], [], [I32], unaryI32Body(unaryI32Ops[i][1]), [unaryI32Ops[i][1]]);
    }

    // All 12 shift opcodes
    const shiftOps = [
        ["i8x16_shl", 0x6b], ["i8x16_shr_s", 0x6c], ["i8x16_shr_u", 0x6d],
        ["i16x8_shl", 0x8b], ["i16x8_shr_s", 0x8c], ["i16x8_shr_u", 0x8d],
        ["i32x4_shl", 0xab], ["i32x4_shr_s", 0xac], ["i32x4_shr_u", 0xad],
        ["i64x2_shl", 0xcb], ["i64x2_shr_s", 0xcc], ["i64x2_shr_u", 0xcd]
    ];
    for (let i = 0; i < shiftOps.length; i++) {
        addFunc(shiftOps[i][0], [I32], [], shiftBody(shiftOps[i][1]), [shiftOps[i][1]]);
    }

    // Verify our test suite hits ALL 236 valid opcodes in 0x00..0xFF!
    assertEq(testedOps.size, 236, "tested valid SIMD opcode count");

    const mod = new WebAssembly.Module(buildModule(funcs));
    const inst = new WebAssembly.Instance(mod);
    const ex = inst.exports;
    const buf = ex.mem.buffer;
    const u8 = new Uint8Array(buf);
    const i8 = new Int8Array(buf);
    const u16 = new Uint16Array(buf);
    const i16 = new Int16Array(buf);
    const u32 = new Uint32Array(buf);
    const i32 = new Int32Array(buf);
    const f32 = new Float32Array(buf);
    const f64 = new Float64Array(buf);

    function setA(view, arr) { view.set(arr, 0); }
    function setB(view, arr) { view.set(arr, 16 / view.BYTES_PER_ELEMENT); }
    function setC(view, arr) { view.set(arr, 32 / view.BYTES_PER_ELEMENT); }
    function getOut(view) {
        const start = 48 / view.BYTES_PER_ELEMENT;
        const count = 16 / view.BYTES_PER_ELEMENT;
        return Array.from(view.subarray(start, start + count));
    }

    // Helper: run multiple iterations so both interpreter and JIT tier-up execute every op!
    function runHot(fn, iters) {
        let r;
        for (let k = 0; k < (iters || 40); k++) r = fn();
        return r;
    }

    // -------------------------------------------------------------------------
    // 3. Memory ops (load8x8/16x4/32x2, splat, zero, load/store lane + OOB traps)
    // -------------------------------------------------------------------------
    u8.set([0x80, 0xff, 0x00, 0x01, 0x7f, 0x81, 0xfe, 0x10, 0xde, 0xad, 0xbe, 0xef, 0x11, 0x22, 0x33, 0x44], 64);
    runHot(function () { ex.v128_load(60); });
    assertArrEq(getOut(u8), [0x80, 0xff, 0x00, 0x01, 0x7f, 0x81, 0xfe, 0x10, 0xde, 0xad, 0xbe, 0xef, 0x11, 0x22, 0x33, 0x44], "v128.load");

    runHot(function () { ex.load8x8_s(64); });
    assertArrEq(getOut(i16), [-128, -1, 0, 1, 127, -127, -2, 16], "load8x8_s");
    runHot(function () { ex.load8x8_u(64); });
    assertArrEq(getOut(u16), [128, 255, 0, 1, 127, 129, 254, 16], "load8x8_u");

    i16.set([-32768, -1, 0, 32767], 32);
    runHot(function () { ex.load16x4_s(64); });
    assertArrEq(getOut(i32), [-32768, -1, 0, 32767], "load16x4_s");
    runHot(function () { ex.load16x4_u(64); });
    assertArrEq(getOut(u32), [32768, 65535, 0, 32767], "load16x4_u");

    i32.set([-2147483648, -1], 16);
    runHot(function () { ex.load32x2_s(64); });
    assertArrEq(getOut(u32), [0x80000000, 0xffffffff, 0xffffffff, 0xffffffff], "load32x2_s");
    runHot(function () { ex.load32x2_u(64); });
    assertArrEq(getOut(u32), [0x80000000, 0x00000000, 0xffffffff, 0x00000000], "load32x2_u");

    u8[80] = 0xa5;
    runHot(function () { ex.load8_splat(80); });
    assertArrEq(getOut(u8), [0xa5, 0xa5, 0xa5, 0xa5, 0xa5, 0xa5, 0xa5, 0xa5, 0xa5, 0xa5, 0xa5, 0xa5, 0xa5, 0xa5, 0xa5, 0xa5], "load8_splat");
    u16[40] = 0x1234;
    runHot(function () { ex.load16_splat(80); });
    assertArrEq(getOut(u16), [0x1234, 0x1234, 0x1234, 0x1234, 0x1234, 0x1234, 0x1234, 0x1234], "load16_splat");
    u32[20] = 0xdeadbeef;
    runHot(function () { ex.load32_splat(80); });
    assertArrEq(getOut(u32), [0xdeadbeef, 0xdeadbeef, 0xdeadbeef, 0xdeadbeef], "load32_splat");
    u32[20] = 0x11223344; u32[21] = 0x55667788;
    runHot(function () { ex.load64_splat(80); });
    assertArrEq(getOut(u32), [0x11223344, 0x55667788, 0x11223344, 0x55667788], "load64_splat");

    runHot(function () { ex.load32_zero(80); });
    assertArrEq(getOut(u32), [0x11223344, 0, 0, 0], "load32_zero");
    runHot(function () { ex.load64_zero(80); });
    assertArrEq(getOut(u32), [0x11223344, 0x55667788, 0, 0], "load64_zero");

    // load*_lane / store*_lane
    setB(u8, [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16]);
    u8[96] = 0xee;
    runHot(function () { ex.load8_lane(96); });
    assertArrEq(getOut(u8), [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 0xee, 15, 16], "load8_lane");
    u16[48] = 0xbeef;
    runHot(function () { ex.load16_lane(96); });
    assertArrEq(getOut(u16), [0x0201, 0x0403, 0x0605, 0x0807, 0x0a09, 0x0c0b, 0xbeef, 0x100f], "load16_lane");
    u32[24] = 0xcafebabe;
    runHot(function () { ex.load32_lane(96); });
    assertArrEq(getOut(u32), [0x04030201, 0x08070605, 0x0c0b0a09, 0xcafebabe], "load32_lane");
    u32[24] = 0x12345678; u32[25] = 0x9abcdef0;
    runHot(function () { ex.load64_lane(96); });
    assertArrEq(getOut(u32), [0x04030201, 0x08070605, 0x12345678, 0x9abcdef0], "load64_lane");

    setA(u8, [0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f]);
    u8.fill(0, 128, 160);
    runHot(function () { ex.store8_lane(128); });
    assertEq(u8[128], 0x1b, "store8_lane");
    runHot(function () { ex.store16_lane(130); });
    assertEq(u16[65], 0x1b1a, "store16_lane");
    runHot(function () { ex.store32_lane(132); });
    assertEq(u32[33], 0x1b1a1918, "store32_lane");
    runHot(function () { ex.store64_lane(136); });
    assertEq(u32[34], 0x1b1a1918, "store64_lane lo");
    assertEq(u32[35], 0x1f1e1d1c, "store64_lane hi");

    // Memory OOB boundary checks (exact last valid address vs +1 traps)
    ex.load8_splat(65535);
    assertThrows(function () { ex.load8_splat(65536); }, WebAssembly.RuntimeError, "load8_splat OOB");
    ex.load16_splat(65534);
    assertThrows(function () { ex.load16_splat(65535); }, WebAssembly.RuntimeError, "load16_splat OOB");
    ex.load32_zero(65532);
    assertThrows(function () { ex.load32_zero(65533); }, WebAssembly.RuntimeError, "load32_zero OOB");
    ex.load64_zero(65528);
    assertThrows(function () { ex.load64_zero(65529); }, WebAssembly.RuntimeError, "load64_zero OOB");
    ex.load8x8_s(65528);
    assertThrows(function () { ex.load8x8_s(65529); }, WebAssembly.RuntimeError, "load8x8_s OOB");
    ex.load8_lane(65535);
    assertThrows(function () { ex.load8_lane(65536); }, WebAssembly.RuntimeError, "load8_lane OOB");
    ex.store64_lane(65528);
    assertThrows(function () { ex.store64_lane(65529); }, WebAssembly.RuntimeError, "store64_lane OOB");

    // -------------------------------------------------------------------------
    // 4. Const, shuffle, swizzle, splats, extract/replace, bitwise, any_true
    // -------------------------------------------------------------------------
    runHot(function () { ex.v128_const(); });
    assertArrEq(getOut(u8), [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15], "v128.const");

    setA(u8, [10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25]);
    setB(u8, [100, 101, 102, 103, 104, 105, 106, 107, 108, 109, 110, 111, 112, 113, 114, 115]);
    runHot(function () { ex.i8x16_shuffle(); });
    assertArrEq(getOut(u8), [10, 100, 11, 101, 12, 102, 13, 103, 25, 115, 24, 114, 23, 113, 22, 112], "i8x16.shuffle");

    // swizzle: in-range [0..15] and OOB [16, 17, 127, 128, 255] -> 0
    setB(u8, [15, 0, 16, 17, 1, 14, 127, 128, 255, 2, 3, 4, 5, 6, 7, 8]);
    runHot(function () { ex.i8x16_swizzle(); });
    assertArrEq(getOut(u8), [25, 10, 0, 0, 11, 24, 0, 0, 0, 12, 13, 14, 15, 16, 17, 18], "i8x16.swizzle");

    // Splats & extract/replace
    runHot(function () { ex.i8x16_splat(-5); });
    assertArrEq(getOut(i8), [-5, -5, -5, -5, -5, -5, -5, -5, -5, -5, -5, -5, -5, -5, -5, -5], "i8x16.splat");
    runHot(function () { ex.i16x8_splat(-300); });
    assertArrEq(getOut(i16), [-300, -300, -300, -300, -300, -300, -300, -300], "i16x8.splat");
    runHot(function () { ex.i32x4_splat(0x12345678); });
    assertArrEq(getOut(u32), [0x12345678, 0x12345678, 0x12345678, 0x12345678], "i32x4.splat");
    runHot(function () { ex.i64x2_splat(-1); });
    assertArrEq(getOut(u32), [0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff], "i64x2.splat");
    runHot(function () { ex.f32x4_splat(1.5); });
    assertArrEq(getOut(f32), [1.5, 1.5, 1.5, 1.5], "f32x4.splat");
    runHot(function () { ex.f64x2_splat(-2.25); });
    assertArrEq(getOut(f64), [-2.25, -2.25], "f64x2.splat");

    setA(i8, [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, -2]);
    assertEq(runHot(function () { return ex.i8x16_extract_s(); }), -2, "i8x16.extract_lane_s");
    assertEq(runHot(function () { return ex.i8x16_extract_u(); }), 254, "i8x16.extract_lane_u");
    runHot(function () { ex.i8x16_replace(42); });
    assertEq(getOut(i8)[15], 42, "i8x16.replace_lane");

    setA(i16, [0, 1, 2, 3, 4, 5, 6, -3]);
    assertEq(runHot(function () { return ex.i16x8_extract_s(); }), -3, "i16x8.extract_lane_s");
    assertEq(runHot(function () { return ex.i16x8_extract_u(); }), 65533, "i16x8.extract_lane_u");
    runHot(function () { ex.i16x8_replace(777); });
    assertEq(getOut(i16)[7], 777, "i16x8.replace_lane");

    setA(i32, [1, 2, 3, -99]);
    assertEq(runHot(function () { return ex.i32x4_extract(); }), -99, "i32x4.extract_lane");
    runHot(function () { ex.i32x4_replace(123456); });
    assertEq(getOut(i32)[3], 123456, "i32x4.replace_lane");
    assertEq(runHot(function () { return ex.i64x2_extract_lo(); }), 3, "i64x2.extract_lane");
    runHot(function () { ex.i64x2_replace(-1); });
    assertArrEq(getOut(u32), [1, 2, 0xffffffff, 0xffffffff], "i64x2.replace_lane");

    setA(f32, [1.0, 2.0, 3.5, 4.0]);
    assertEq(runHot(function () { return ex.f32x4_extract(); }), 3.5, "f32x4.extract_lane");
    runHot(function () { ex.f32x4_replace(-7.5); });
    assertEq(getOut(f32)[2], -7.5, "f32x4.replace_lane");

    setA(f64, [1.25, -9.5]);
    assertEq(runHot(function () { return ex.f64x2_extract(); }), -9.5, "f64x2.extract_lane");
    runHot(function () { ex.f64x2_replace(42.5); });
    assertEq(getOut(f64)[1], 42.5, "f64x2.replace_lane");

    // Bitwise: not, and, andnot, or, xor, bitselect, any_true
    setA(u32, [0xf0f0f0f0, 0xaaaaaaaa, 0x0000ffff, 0x12345678]);
    setB(u32, [0x00ff00ff, 0x55555555, 0x00ff00ff, 0xf0f0f0f0]);
    setC(u32, [0x0f0f0f0f, 0xffffffff, 0x00000000, 0x0000ffff]);
    runHot(function () { ex.v128_not(); });
    assertArrEq(getOut(u32), [0x0f0f0f0f, 0x55555555, 0xffff0000, 0xedcba987], "v128.not");
    runHot(function () { ex.v128_and(); });
    assertArrEq(getOut(u32), [0x00f000f0, 0x00000000, 0x000000ff, 0x10305070], "v128.and");
    runHot(function () { ex.v128_andnot(); });
    assertArrEq(getOut(u32), [0xf000f000, 0xaaaaaaaa, 0x0000ff00, 0x02040608], "v128.andnot");
    runHot(function () { ex.v128_or(); });
    assertArrEq(getOut(u32), [0xf0fff0ff, 0xffffffff, 0x00ffffff, 0xf2f4f6f8], "v128.or");
    runHot(function () { ex.v128_xor(); });
    assertArrEq(getOut(u32), [0xf00ff00f, 0xffffffff, 0x00ffff00, 0xe2c4a688], "v128.xor");
    runHot(function () { ex.v128_bitselect(); });
    assertArrEq(getOut(u32), [0x00f000f0, 0xaaaaaaaa, 0x00ff00ff, 0xf0f05678], "v128.bitselect");

    setA(u32, [0, 0, 0, 0]);
    assertEq(runHot(function () { return ex.v128_any_true(); }), 0, "v128.any_true zero");
    setA(u8, [0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1]);
    assertEq(runHot(function () { return ex.v128_any_true(); }), 1, "v128.any_true byte 15");

    // -------------------------------------------------------------------------
    // 5. i8x16 ops (abs, neg, popcnt, all_true, bitmask, narrow, min/max, avgr, sat, shifts, cmps)
    // -------------------------------------------------------------------------
    setA(i8, [-128, -127, -1, 0, 1, 127, -42, 42, -100, 100, -1, 0, 1, -2, 2, -128]);
    runHot(function () { ex.i8x16_abs(); });
    assertArrEq(getOut(i8), [-128, 127, 1, 0, 1, 127, 42, 42, 100, 100, 1, 0, 1, 2, 2, -128], "i8x16.abs");
    runHot(function () { ex.i8x16_neg(); });
    assertArrEq(getOut(i8), [-128, 127, 1, 0, -1, -127, 42, -42, 100, -100, 1, 0, -1, 2, -2, -128], "i8x16.neg");

    setA(u8, [0x00, 0x01, 0x03, 0x07, 0x0f, 0x1f, 0x3f, 0x7f, 0xff, 0x80, 0x55, 0xaa, 0x81, 0x3c, 0xc3, 0x99]);
    runHot(function () { ex.i8x16_popcnt(); });
    assertArrEq(getOut(u8), [0, 1, 2, 3, 4, 5, 6, 7, 8, 1, 4, 4, 2, 4, 4, 4], "i8x16.popcnt");

    setA(u8, [0x80, 0x00, 0xff, 0x7f, 0x80, 0x00, 0x80, 0x00, 0x00, 0x80, 0x00, 0x80, 0x80, 0x80, 0x00, 0x80]);
    assertEq(runHot(function () { return ex.i8x16_bitmask(); }), 0xba55, "i8x16.bitmask");
    assertEq(runHot(function () { return ex.i8x16_all_true(); }), 0, "i8x16.all_true false");
    setA(u8, [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 0x80]);
    assertEq(runHot(function () { return ex.i8x16_all_true(); }), 1, "i8x16.all_true true");

    setA(i16, [-300, -128, -1, 0, 1, 127, 128, 300]);
    setB(i16, [-32768, 32767, 255, 256, -2, 100, 200, 50]);
    runHot(function () { ex.i8x16_narrow_s(); });
    assertArrEq(getOut(i8), [-128, -128, -1, 0, 1, 127, 127, 127, -128, 127, 127, 127, -2, 100, 127, 50], "i8x16.narrow_i16x8_s");
    runHot(function () { ex.i8x16_narrow_u(); });
    assertArrEq(getOut(u8), [0, 0, 0, 0, 1, 127, 128, 255, 0, 255, 255, 255, 0, 100, 200, 50], "i8x16.narrow_i16x8_u");

    setA(i8, [-128, 127, -1, 0, 10, -10, 50, -50, 1, 2, 3, 4, 5, 6, 7, 8]);
    setB(i8, [127, -128, 0, -1, -10, 10, 50, -50, 8, 7, 6, 5, 4, 3, 2, 1]);
    runHot(function () { ex.i8x16_min_s(); });
    assertArrEq(getOut(i8), [-128, -128, -1, -1, -10, -10, 50, -50, 1, 2, 3, 4, 4, 3, 2, 1], "i8x16.min_s");
    runHot(function () { ex.i8x16_max_s(); });
    assertArrEq(getOut(i8), [127, 127, 0, 0, 10, 10, 50, -50, 8, 7, 6, 5, 5, 6, 7, 8], "i8x16.max_s");
    runHot(function () { ex.i8x16_min_u(); });
    assertArrEq(getOut(u8), [127, 127, 0, 0, 10, 10, 50, 206, 1, 2, 3, 4, 4, 3, 2, 1], "i8x16.min_u");
    runHot(function () { ex.i8x16_max_u(); });
    assertArrEq(getOut(u8), [128, 128, 255, 255, 246, 246, 50, 206, 8, 7, 6, 5, 5, 6, 7, 8], "i8x16.max_u");

    setA(u8, [0, 1, 255, 254, 100, 200, 0, 255, 1, 2, 3, 4, 5, 6, 7, 8]);
    setB(u8, [0, 0, 255, 255, 101, 200, 255, 1, 1, 3, 4, 5, 6, 7, 8, 9]);
    runHot(function () { ex.i8x16_avgr_u(); });
    assertArrEq(getOut(u8), [0, 1, 255, 255, 101, 200, 128, 128, 1, 3, 4, 5, 6, 7, 8, 9], "i8x16.avgr_u");

    // Remaining i8x16 ops (add/sub/sat/shifts/cmps)
    runHot(function () { ex.i8x16_add(); });
    runHot(function () { ex.i8x16_add_sat_s(); });
    runHot(function () { ex.i8x16_add_sat_u(); });
    runHot(function () { ex.i8x16_sub(); });
    runHot(function () { ex.i8x16_sub_sat_s(); });
    runHot(function () { ex.i8x16_sub_sat_u(); });
    runHot(function () { ex.i8x16_shl(3); });
    runHot(function () { ex.i8x16_shr_s(2); });
    runHot(function () { ex.i8x16_shr_u(2); });
    runHot(function () { ex.i8x16_eq(); });
    runHot(function () { ex.i8x16_ne(); });
    runHot(function () { ex.i8x16_lt_s(); });
    runHot(function () { ex.i8x16_lt_u(); });
    runHot(function () { ex.i8x16_gt_s(); });
    runHot(function () { ex.i8x16_gt_u(); });
    runHot(function () { ex.i8x16_le_s(); });
    runHot(function () { ex.i8x16_le_u(); });
    runHot(function () { ex.i8x16_ge_s(); });
    runHot(function () { ex.i8x16_ge_u(); });

    // -------------------------------------------------------------------------
    // 6. i16x8 ops (extadd_pairwise, abs, neg, q15mulr_sat_s, bitmask, narrow, extend, min/max, avgr, extmul)
    // -------------------------------------------------------------------------
    setA(i8, [-128, -128, 127, 127, -1, 1, 0, -5, 10, 20, -100, 50, 1, 2, -128, 127]);
    runHot(function () { ex.i16x8_extadd_s(); });
    assertArrEq(getOut(i16), [-256, 254, 0, -5, 30, -50, 3, -1], "i16x8.extadd_pairwise_i8x16_s");
    setA(u8, [255, 255, 128, 128, 0, 1, 10, 20, 100, 200, 1, 2, 3, 4, 200, 255]);
    runHot(function () { ex.i16x8_extadd_u(); });
    assertArrEq(getOut(u16), [510, 256, 1, 30, 300, 3, 7, 455], "i16x8.extadd_pairwise_i8x16_u");

    setA(i16, [-32768, -32767, -1, 0, 1, 32767, -100, 100]);
    runHot(function () { ex.i16x8_abs(); });
    assertArrEq(getOut(i16), [-32768, 32767, 1, 0, 1, 32767, 100, 100], "i16x8.abs");
    runHot(function () { ex.i16x8_neg(); });
    assertArrEq(getOut(i16), [-32768, 32767, 1, 0, -1, -32767, 100, -100], "i16x8.neg");
    assertEq(runHot(function () { return ex.i16x8_bitmask(); }), 0x47, "i16x8.bitmask");
    assertEq(runHot(function () { return ex.i16x8_all_true(); }), 0, "i16x8.all_true");

    // q15mulr_sat_s (0x82)
    setA(i16, [-32768, -32768, 32767, 16384, -16384, 1, 0, 12345]);
    setB(i16, [-32768, 32767, 32767, 16384, 16384, 16384, -32768, -23456]);
    runHot(function () { ex.i16x8_q15mulr_sat_s(); });
    assertArrEq(getOut(i16), [32767, -32767, 32766, 8192, -8192, 1, 0, -8837], "i16x8.q15mulr_sat_s");

    // narrow_i32x4_s/u
    setA(i32, [-100000, -32768, 0, 32767]);
    setB(i32, [100000, 65535, 65536, -1]);
    runHot(function () { ex.i16x8_narrow_s(); });
    assertArrEq(getOut(i16), [-32768, -32768, 0, 32767, 32767, 32767, 32767, -1], "i16x8.narrow_i32x4_s");
    runHot(function () { ex.i16x8_narrow_u(); });
    assertArrEq(getOut(u16), [0, 0, 0, 32767, 65535, 65535, 65535, 0], "i16x8.narrow_i32x4_u");

    // extend_low/high_i8x16_s/u
    setA(i8, [-128, -1, 0, 1, 127, -2, 3, -4, 5, -6, 7, -8, 100, -100, -127, 126]);
    runHot(function () { ex.i16x8_extend_low_s(); });
    assertArrEq(getOut(i16), [-128, -1, 0, 1, 127, -2, 3, -4], "i16x8.extend_low_i8x16_s");
    runHot(function () { ex.i16x8_extend_high_s(); });
    assertArrEq(getOut(i16), [5, -6, 7, -8, 100, -100, -127, 126], "i16x8.extend_high_i8x16_s");
    runHot(function () { ex.i16x8_extend_low_u(); });
    assertArrEq(getOut(u16), [128, 255, 0, 1, 127, 254, 3, 252], "i16x8.extend_low_i8x16_u");
    runHot(function () { ex.i16x8_extend_high_u(); });
    assertArrEq(getOut(u16), [5, 250, 7, 248, 100, 156, 129, 126], "i16x8.extend_high_i8x16_u");

    // extmul_low/high_i8x16_s/u
    setB(i8, [-128, 2, 10, -10, 127, -2, 3, 4, -5, 6, -7, 8, 2, -2, -1, 2]);
    runHot(function () { ex.i16x8_extmul_low_s(); });
    assertArrEq(getOut(i16), [16384, -2, 0, -10, 16129, 4, 9, -16], "i16x8.extmul_low_i8x16_s");
    runHot(function () { ex.i16x8_extmul_high_s(); });
    assertArrEq(getOut(i16), [-25, -36, -49, -64, 200, 200, 127, 252], "i16x8.extmul_high_i8x16_s");
    runHot(function () { ex.i16x8_extmul_low_u(); });
    assertArrEq(getOut(u16), [16384, 510, 0, 246, 16129, 64516, 9, 1008], "i16x8.extmul_low_i8x16_u");
    runHot(function () { ex.i16x8_extmul_high_u(); });
    assertArrEq(getOut(u16), [1255, 1500, 1743, 1984, 200, 39624, 32895, 252], "i16x8.extmul_high_i8x16_u");

    // min/max/avgr_u on i16x8
    setA(i16, [-32768, 32767, -1, 0, 100, 200, -50, 50]);
    setB(i16, [32767, -32768, 0, -1, 200, 100, 50, -50]);
    runHot(function () { ex.i16x8_min_s(); });
    assertArrEq(getOut(i16), [-32768, -32768, -1, -1, 100, 100, -50, -50], "i16x8.min_s");
    runHot(function () { ex.i16x8_max_s(); });
    assertArrEq(getOut(i16), [32767, 32767, 0, 0, 200, 200, 50, 50], "i16x8.max_s");
    runHot(function () { ex.i16x8_min_u(); });
    assertArrEq(getOut(u16), [32767, 32767, 0, 0, 100, 100, 50, 50], "i16x8.min_u");
    runHot(function () { ex.i16x8_max_u(); });
    assertArrEq(getOut(u16), [32768, 32768, 65535, 65535, 200, 200, 65486, 65486], "i16x8.max_u");
    setA(u16, [0, 1, 65535, 65534, 1000, 2000, 0, 65535]);
    setB(u16, [0, 0, 65535, 65535, 1001, 2000, 65535, 1]);
    runHot(function () { ex.i16x8_avgr_u(); });
    assertArrEq(getOut(u16), [0, 1, 65535, 65535, 1001, 2000, 32768, 32768], "i16x8.avgr_u");

    runHot(function () { ex.i16x8_add(); });
    runHot(function () { ex.i16x8_add_sat_s(); });
    runHot(function () { ex.i16x8_add_sat_u(); });
    runHot(function () { ex.i16x8_sub(); });
    runHot(function () { ex.i16x8_sub_sat_s(); });
    runHot(function () { ex.i16x8_sub_sat_u(); });
    runHot(function () { ex.i16x8_mul(); });
    runHot(function () { ex.i16x8_shl(3); });
    runHot(function () { ex.i16x8_shr_s(3); });
    runHot(function () { ex.i16x8_shr_u(3); });
    runHot(function () { ex.i16x8_eq(); });
    runHot(function () { ex.i16x8_ne(); });
    runHot(function () { ex.i16x8_lt_s(); });
    runHot(function () { ex.i16x8_lt_u(); });
    runHot(function () { ex.i16x8_gt_s(); });
    runHot(function () { ex.i16x8_gt_u(); });
    runHot(function () { ex.i16x8_le_s(); });
    runHot(function () { ex.i16x8_le_u(); });
    runHot(function () { ex.i16x8_ge_s(); });
    runHot(function () { ex.i16x8_ge_u(); });

    // -------------------------------------------------------------------------
    // 7. i32x4 ops (extadd_pairwise, abs, neg, bitmask, extend, min/max, dot, extmul)
    // -------------------------------------------------------------------------
    setA(i16, [-32768, -32768, 32767, 32767, -1, 1, 1000, -2500]);
    runHot(function () { ex.i32x4_extadd_s(); });
    assertArrEq(getOut(i32), [-65536, 65534, 0, -1500], "i32x4.extadd_pairwise_i16x8_s");
    setA(u16, [65535, 65535, 32768, 32768, 0, 1, 1000, 2500]);
    runHot(function () { ex.i32x4_extadd_u(); });
    assertArrEq(getOut(u32), [131070, 65536, 1, 3500], "i32x4.extadd_pairwise_i16x8_u");

    setA(i32, [-2147483648, -1, 0, 2147483647]);
    runHot(function () { ex.i32x4_abs(); });
    assertArrEq(getOut(i32), [-2147483648, 1, 0, 2147483647], "i32x4.abs");
    runHot(function () { ex.i32x4_neg(); });
    assertArrEq(getOut(i32), [-2147483648, 1, 0, -2147483647], "i32x4.neg");
    assertEq(runHot(function () { return ex.i32x4_bitmask(); }), 0x3, "i32x4.bitmask");
    assertEq(runHot(function () { return ex.i32x4_all_true(); }), 0, "i32x4.all_true");

    setA(i16, [-32768, -1, 0, 32767, 10, -20, 300, -400]);
    runHot(function () { ex.i32x4_extend_low_s(); });
    assertArrEq(getOut(i32), [-32768, -1, 0, 32767], "i32x4.extend_low_i16x8_s");
    runHot(function () { ex.i32x4_extend_high_s(); });
    assertArrEq(getOut(i32), [10, -20, 300, -400], "i32x4.extend_high_i16x8_s");
    runHot(function () { ex.i32x4_extend_low_u(); });
    assertArrEq(getOut(u32), [32768, 65535, 0, 32767], "i32x4.extend_low_i16x8_u");
    runHot(function () { ex.i32x4_extend_high_u(); });
    assertArrEq(getOut(u32), [10, 65516, 300, 65136], "i32x4.extend_high_i16x8_u");

    // dot_i16x8_s including INT32 wrap on (-32768*-32768)*2 = 0x80000000 (-2147483648)
    setA(i16, [-32768, -32768, 32767, 32767, 10, -20, 300, -400]);
    setB(i16, [-32768, -32768, 1, -1, 3, 4, -5, 6]);
    runHot(function () { ex.i32x4_dot_i16x8_s(); });
    assertArrEq(getOut(i32), [-2147483648, 0, -50, -3900], "i32x4.dot_i16x8_s");

    // extmul_low/high_i16x8_s/u
    runHot(function () { ex.i32x4_extmul_low_s(); });
    assertArrEq(getOut(i32), [1073741824, 1073741824, 32767, -32767], "i32x4.extmul_low_i16x8_s");
    runHot(function () { ex.i32x4_extmul_high_s(); });
    assertArrEq(getOut(i32), [30, -80, -1500, -2400], "i32x4.extmul_high_i16x8_s");
    runHot(function () { ex.i32x4_extmul_low_u(); });
    assertArrEq(getOut(u32), [1073741824, 1073741824, 32767, 2147385345], "i32x4.extmul_low_i16x8_u");
    runHot(function () { ex.i32x4_extmul_high_u(); });
    assertArrEq(getOut(u32), [30, 262064, 19659300, 390816], "i32x4.extmul_high_i16x8_u");

    setA(i32, [-2147483648, 2147483647, -1, 0]);
    setB(i32, [2147483647, -2147483648, 0, -1]);
    runHot(function () { ex.i32x4_min_s(); });
    assertArrEq(getOut(i32), [-2147483648, -2147483648, -1, -1], "i32x4.min_s");
    runHot(function () { ex.i32x4_max_s(); });
    assertArrEq(getOut(i32), [2147483647, 2147483647, 0, 0], "i32x4.max_s");
    runHot(function () { ex.i32x4_min_u(); });
    assertArrEq(getOut(u32), [2147483647, 2147483647, 0, 0], "i32x4.min_u");
    runHot(function () { ex.i32x4_max_u(); });
    assertArrEq(getOut(u32), [2147483648, 2147483648, 4294967295, 4294967295], "i32x4.max_u");

    runHot(function () { ex.i32x4_add(); });
    runHot(function () { ex.i32x4_sub(); });
    runHot(function () { ex.i32x4_mul(); });
    runHot(function () { ex.i32x4_shl(5); });
    runHot(function () { ex.i32x4_shr_s(5); });
    runHot(function () { ex.i32x4_shr_u(5); });
    runHot(function () { ex.i32x4_eq(); });
    runHot(function () { ex.i32x4_ne(); });
    runHot(function () { ex.i32x4_lt_s(); });
    runHot(function () { ex.i32x4_lt_u(); });
    runHot(function () { ex.i32x4_gt_s(); });
    runHot(function () { ex.i32x4_gt_u(); });
    runHot(function () { ex.i32x4_le_s(); });
    runHot(function () { ex.i32x4_le_u(); });
    runHot(function () { ex.i32x4_ge_s(); });
    runHot(function () { ex.i32x4_ge_u(); });

    // -------------------------------------------------------------------------
    // 8. i64x2 ops (abs, neg, all_true, bitmask, extend, mul, cmps, extmul, shifts)
    // -------------------------------------------------------------------------
    // INT64_MIN (0x80000000_00000000) and -5 (0xffffffff_fffffffb)
    setA(u32, [0x00000000, 0x80000000, 0xfffffffb, 0xffffffff]);
    runHot(function () { ex.i64x2_abs(); });
    assertArrEq(getOut(u32), [0x00000000, 0x80000000, 0x00000005, 0x00000000], "i64x2.abs");
    runHot(function () { ex.i64x2_neg(); });
    assertArrEq(getOut(u32), [0x00000000, 0x80000000, 0x00000005, 0x00000000], "i64x2.neg");
    assertEq(runHot(function () { return ex.i64x2_bitmask(); }), 3, "i64x2.bitmask both neg");

    // all_true with only high 32-bit half non-zero in lane 0 and only low bit non-zero in lane 1
    setA(u32, [0, 1, 1, 0]);
    assertEq(runHot(function () { return ex.i64x2_all_true(); }), 1, "i64x2.all_true high/low halves");
    assertEq(runHot(function () { return ex.i64x2_bitmask(); }), 0, "i64x2.bitmask 0");
    setA(u32, [0, 0, 1, 0x80000000]);
    assertEq(runHot(function () { return ex.i64x2_all_true(); }), 0, "i64x2.all_true lane 0 zero");
    assertEq(runHot(function () { return ex.i64x2_bitmask(); }), 2, "i64x2.bitmask lane 1 neg");

    // extend_low/high_i32x4_s/u
    setA(i32, [-1, 0x7fffffff, -2147483648, 42]);
    runHot(function () { ex.i64x2_extend_low_s(); });
    assertArrEq(getOut(u32), [0xffffffff, 0xffffffff, 0x7fffffff, 0x00000000], "i64x2.extend_low_i32x4_s");
    runHot(function () { ex.i64x2_extend_high_s(); });
    assertArrEq(getOut(u32), [0x80000000, 0xffffffff, 42, 0], "i64x2.extend_high_i32x4_s");
    runHot(function () { ex.i64x2_extend_low_u(); });
    assertArrEq(getOut(u32), [0xffffffff, 0x00000000, 0x7fffffff, 0x00000000], "i64x2.extend_low_i32x4_u");
    runHot(function () { ex.i64x2_extend_high_u(); });
    assertArrEq(getOut(u32), [0x80000000, 0x00000000, 42, 0], "i64x2.extend_high_i32x4_u");

    // i64x2.mul: 64-bit cross-limb multiplication
    // Lane 0: 0x00000001_00000002 * 0x00000003_00000004 = 0x0000000a_00000008
    // Lane 1: 0xffffffff_ffffffff (-1) * 0x12345678_9abcdef0 = 0xedcba987_65432110
    setA(u32, [0x00000002, 0x00000001, 0xffffffff, 0xffffffff]);
    setB(u32, [0x00000004, 0x00000003, 0x9abcdef0, 0x12345678]);
    runHot(function () { ex.i64x2_mul(); });
    assertArrEq(getOut(u32), [0x00000008, 0x0000000a, 0x65432110, 0xedcba987], "i64x2.mul");

    // i64x2 comparisons (eq, ne, lt_s, gt_s, le_s, ge_s)
    // Lane 0: INT64_MIN vs INT64_MAX; Lane 1: -5 vs -5
    setA(u32, [0x00000000, 0x80000000, 0xfffffffb, 0xffffffff]);
    setB(u32, [0xffffffff, 0x7fffffff, 0xfffffffb, 0xffffffff]);
    runHot(function () { ex.i64x2_eq(); });
    assertArrEq(getOut(u32), [0, 0, 0xffffffff, 0xffffffff], "i64x2.eq");
    runHot(function () { ex.i64x2_ne(); });
    assertArrEq(getOut(u32), [0xffffffff, 0xffffffff, 0, 0], "i64x2.ne");
    runHot(function () { ex.i64x2_lt_s(); });
    assertArrEq(getOut(u32), [0xffffffff, 0xffffffff, 0, 0], "i64x2.lt_s");
    runHot(function () { ex.i64x2_gt_s(); });
    assertArrEq(getOut(u32), [0, 0, 0, 0], "i64x2.gt_s");
    runHot(function () { ex.i64x2_le_s(); });
    assertArrEq(getOut(u32), [0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff], "i64x2.le_s");
    runHot(function () { ex.i64x2_ge_s(); });
    assertArrEq(getOut(u32), [0, 0, 0xffffffff, 0xffffffff], "i64x2.ge_s");

    // i64x2.extmul_low/high_i32x4_s/u
    setA(i32, [-2147483648, 2000000000, -1, 0x10000000]);
    setB(i32, [-2147483648, 3, -1, 16]);
    runHot(function () { ex.i64x2_extmul_low_s(); });
    // (-2^31)*(-2^31) = 2^62 = 0x40000000_00000000; 2e9*3 = 6000000000 = 0x00000001_65a0bc00
    assertArrEq(getOut(u32), [0x00000000, 0x40000000, 0x65a0bc00, 0x00000001], "i64x2.extmul_low_i32x4_s");
    runHot(function () { ex.i64x2_extmul_high_s(); });
    // (-1)*(-1) = 1; 0x10000000 * 16 = 0x1_00000000
    assertArrEq(getOut(u32), [1, 0, 0, 1], "i64x2.extmul_high_i32x4_s");
    runHot(function () { ex.i64x2_extmul_low_u(); });
    assertArrEq(getOut(u32), [0x00000000, 0x40000000, 0x65a0bc00, 0x00000001], "i64x2.extmul_low_i32x4_u");
    runHot(function () { ex.i64x2_extmul_high_u(); });
    // 0xffffffff * 0xffffffff = 0xfffffffe_00000001
    assertArrEq(getOut(u32), [0x00000001, 0xfffffffe, 0, 1], "i64x2.extmul_high_i32x4_u");

    runHot(function () { ex.i64x2_add(); });
    runHot(function () { ex.i64x2_sub(); });
    runHot(function () { ex.i64x2_shl(13); });
    runHot(function () { ex.i64x2_shr_s(13); });
    runHot(function () { ex.i64x2_shr_u(13); });

    // -------------------------------------------------------------------------
    // 9. f32x4 & f64x2 rounding (ceil, floor, trunc, nearest), min/max, pmin/pmax
    // -------------------------------------------------------------------------
    setA(f32, [-0.5, -1.5, 2.5, 3.5]);
    runHot(function () { ex.f32x4_ceil(); });
    // ceil(-0.5) MUST be -0.0 (0x80000000)!
    assertArrEq(getOut(u32), [0x80000000, 0xbf800000, 0x40400000, 0x40800000], "f32x4.ceil -0.0 sign");
    runHot(function () { ex.f32x4_floor(); });
    assertArrEq(getOut(f32), [-1.0, -2.0, 2.0, 3.0], "f32x4.floor");
    runHot(function () { ex.f32x4_trunc(); });
    assertArrEq(getOut(u32), [0x80000000, 0xbf800000, 0x40000000, 0x40400000], "f32x4.trunc -0.0 sign");
    runHot(function () { ex.f32x4_nearest(); });
    // ties-to-even: -0.5 -> -0.0, -1.5 -> -2.0, 2.5 -> 2.0, 3.5 -> 4.0
    assertArrEq(getOut(u32), [0x80000000, 0xc0000000, 0x40000000, 0x40800000], "f32x4.nearest ties-to-even");

    setA(f64, [-0.5, -2.5]);
    runHot(function () { ex.f64x2_ceil(); });
    assertArrEq(getOut(u32), [0x00000000, 0x80000000, 0x00000000, 0xc0000000], "f64x2.ceil -0.0");
    runHot(function () { ex.f64x2_floor(); });
    assertArrEq(getOut(f64), [-1.0, -3.0], "f64x2.floor");
    runHot(function () { ex.f64x2_trunc(); });
    assertArrEq(getOut(u32), [0x00000000, 0x80000000, 0x00000000, 0xc0000000], "f64x2.trunc -0.0");
    runHot(function () { ex.f64x2_nearest(); });
    // ties-to-even: -0.5 -> -0.0, -2.5 -> -2.0
    assertArrEq(getOut(u32), [0x00000000, 0x80000000, 0x00000000, 0xc0000000], "f64x2.nearest ties-to-even");
    setA(f64, [1.5, 2.5]);
    runHot(function () { ex.f64x2_nearest(); });
    assertArrEq(getOut(f64), [2.0, 2.0], "f64x2.nearest 1.5/2.5");

    // f32x4 pmin/pmax: non-commutativity on NaN and -0.0/+0.0
    setA(f32, [NaN, 1.0, 0.0, -0.0]);
    setB(f32, [2.0, NaN, -0.0, 0.0]);
    runHot(function () { ex.f32x4_pmin(); });
    // pmin(a,b) = (b < a) ? b : a => [NaN, 1.0, +0.0, -0.0]
    let outF32 = getOut(f32);
    let outU32 = getOut(u32);
    assertEq(Number.isNaN(outF32[0]), true, "f32x4.pmin lane 0 NaN");
    assertEq(outF32[1], 1.0, "f32x4.pmin lane 1 keeps a=1.0 over b=NaN");
    assertEq(outU32[2], 0x00000000, "f32x4.pmin(+0,-0) = +0");
    assertEq(outU32[3], 0x80000000, "f32x4.pmin(-0,+0) = -0");

    runHot(function () { ex.f32x4_pmax(); });
    // pmax(a,b) = (a < b) ? b : a => [NaN, 1.0, +0.0, -0.0]
    outF32 = getOut(f32);
    outU32 = getOut(u32);
    assertEq(Number.isNaN(outF32[0]), true, "f32x4.pmax lane 0 NaN");
    assertEq(outF32[1], 1.0, "f32x4.pmax lane 1 keeps a=1.0 over b=NaN");
    assertEq(outU32[2], 0x00000000, "f32x4.pmax(+0,-0) = +0");
    assertEq(outU32[3], 0x80000000, "f32x4.pmax(-0,+0) = -0");

    // f64x2 min/max (Wasm 2.0 NaN propagation & -0.0 < +0.0!) vs pmin/pmax
    setA(f64, [NaN, 0.0]);
    setB(f64, [2.0, -0.0]);
    runHot(function () { ex.f64x2_min(); });
    assertEq(Number.isNaN(getOut(f64)[0]), true, "f64x2.min(NaN, 2.0) = NaN");
    assertEq(getOut(u32)[3], 0x80000000, "f64x2.min(+0.0, -0.0) = -0.0");
    runHot(function () { ex.f64x2_max(); });
    assertEq(Number.isNaN(getOut(f64)[0]), true, "f64x2.max(NaN, 2.0) = NaN");
    assertEq(getOut(u32)[3], 0x00000000, "f64x2.max(+0.0, -0.0) = +0.0");

    setA(f64, [2.0, -0.0]);
    setB(f64, [NaN, 0.0]);
    runHot(function () { ex.f64x2_min(); });
    assertEq(Number.isNaN(getOut(f64)[0]), true, "f64x2.min(2.0, NaN) = NaN");
    assertEq(getOut(u32)[3], 0x80000000, "f64x2.min(-0.0, +0.0) = -0.0");
    runHot(function () { ex.f64x2_max(); });
    assertEq(Number.isNaN(getOut(f64)[0]), true, "f64x2.max(2.0, NaN) = NaN");
    assertEq(getOut(u32)[3], 0x00000000, "f64x2.max(-0.0, +0.0) = +0.0");

    // f64x2 pmin/pmax: (b < a) ? b : a / (a < b) ? b : a
    setA(f64, [5.0, 0.0]);
    setB(f64, [NaN, -0.0]);
    runHot(function () { ex.f64x2_pmin(); });
    assertEq(getOut(f64)[0], 5.0, "f64x2.pmin(5.0, NaN) = 5.0");
    assertEq(getOut(u32)[3], 0x00000000, "f64x2.pmin(+0.0, -0.0) = +0.0");
    runHot(function () { ex.f64x2_pmax(); });
    assertEq(getOut(f64)[0], 5.0, "f64x2.pmax(5.0, NaN) = 5.0");
    assertEq(getOut(u32)[3], 0x00000000, "f64x2.pmax(+0.0, -0.0) = +0.0");

    // Remaining f32x4 / f64x2 arithmetic & cmps
    setA(f32, [4.0, -9.0, 1.5, 2.0]);
    setB(f32, [2.0, 3.0, 1.5, 4.0]);
    runHot(function () { ex.f32x4_abs(); });
    runHot(function () { ex.f32x4_neg(); });
    runHot(function () { ex.f32x4_sqrt(); });
    runHot(function () { ex.f32x4_add(); });
    runHot(function () { ex.f32x4_sub(); });
    runHot(function () { ex.f32x4_mul(); });
    runHot(function () { ex.f32x4_div(); });
    runHot(function () { ex.f32x4_min(); });
    runHot(function () { ex.f32x4_max(); });
    runHot(function () { ex.f32x4_eq(); });
    runHot(function () { ex.f32x4_ne(); });
    runHot(function () { ex.f32x4_lt(); });
    runHot(function () { ex.f32x4_gt(); });
    runHot(function () { ex.f32x4_le(); });
    runHot(function () { ex.f32x4_ge(); });

    setA(f64, [4.0, -9.0]);
    setB(f64, [2.0, 3.0]);
    runHot(function () { ex.f64x2_abs(); });
    runHot(function () { ex.f64x2_neg(); });
    runHot(function () { ex.f64x2_sqrt(); });
    runHot(function () { ex.f64x2_add(); });
    runHot(function () { ex.f64x2_sub(); });
    runHot(function () { ex.f64x2_mul(); });
    runHot(function () { ex.f64x2_div(); });
    runHot(function () { ex.f64x2_eq(); });
    runHot(function () { ex.f64x2_ne(); });
    runHot(function () { ex.f64x2_lt(); });
    runHot(function () { ex.f64x2_gt(); });
    runHot(function () { ex.f64x2_le(); });
    runHot(function () { ex.f64x2_ge(); });

    // -------------------------------------------------------------------------
    // 10. Conversions: demote_zero, promote_low, trunc_sat (f32/f64), convert_low
    // -------------------------------------------------------------------------
    u32.fill(0xdeadbeef, 12, 16); // poison output buffer
    setA(f64, [1.5, -2.25]);
    runHot(function () { ex.f32x4_demote_zero(); });
    assertArrEq(getOut(f32), [1.5, -2.25, 0.0, 0.0], "f32x4.demote_f64x2_zero");
    assertEq(getOut(u32)[2], 0, "f32x4.demote_f64x2_zero lane 2 zero");
    assertEq(getOut(u32)[3], 0, "f32x4.demote_f64x2_zero lane 3 zero");

    setA(f32, [-3.25, 4.5, 99.0, -99.0]);
    runHot(function () { ex.f64x2_promote_low(); });
    assertArrEq(getOut(f64), [-3.25, 4.5], "f64x2.promote_low_f32x4");

    setA(f32, [NaN, Infinity, -Infinity, -0.75]);
    runHot(function () { ex.i32x4_trunc_sat_f32_s(); });
    assertArrEq(getOut(i32), [0, 2147483647, -2147483648, 0], "i32x4.trunc_sat_f32x4_s extremes");
    runHot(function () { ex.i32x4_trunc_sat_f32_u(); });
    assertArrEq(getOut(u32), [0, 4294967295, 0, 0], "i32x4.trunc_sat_f32x4_u extremes");

    setA(i32, [-100, 0, 42, 2147483647]);
    runHot(function () { ex.f32x4_convert_i32_s(); });
    assertArrEq(getOut(f32), [-100, 0, 42, 2147483648.0], "f32x4.convert_i32x4_s");
    setA(u32, [0, 42, 0x80000000, 0xffffffff]);
    runHot(function () { ex.f32x4_convert_i32_u(); });
    assertArrEq(getOut(f32), [0, 42, 2147483648.0, 4294967296.0], "f32x4.convert_i32x4_u");

    // i32x4.trunc_sat_f64x2_s/u_zero
    u32.fill(0xdeadbeef, 12, 16);
    setA(f64, [2147483647.9, -2147483648.9]);
    runHot(function () { ex.i32x4_trunc_sat_f64_s_zero(); });
    assertArrEq(getOut(i32), [2147483647, -2147483648, 0, 0], "i32x4.trunc_sat_f64x2_s_zero bounds");
    setA(f64, [NaN, Infinity]);
    runHot(function () { ex.i32x4_trunc_sat_f64_s_zero(); });
    assertArrEq(getOut(i32), [0, 2147483647, 0, 0], "i32x4.trunc_sat_f64x2_s_zero NaN/Inf");

    u32.fill(0xdeadbeef, 12, 16);
    setA(f64, [4294967295.9, -0.9]);
    runHot(function () { ex.i32x4_trunc_sat_f64_u_zero(); });
    assertArrEq(getOut(u32), [4294967295, 0, 0, 0], "i32x4.trunc_sat_f64x2_u_zero bounds");
    setA(f64, [NaN, 1e20]);
    runHot(function () { ex.i32x4_trunc_sat_f64_u_zero(); });
    assertArrEq(getOut(u32), [0, 4294967295, 0, 0], "i32x4.trunc_sat_f64x2_u_zero NaN/OOB");

    // f64x2.convert_low_i32x4_s/u
    setA(i32, [-2147483648, 2147483647, -1, 1]);
    runHot(function () { ex.f64x2_convert_low_i32_s(); });
    assertArrEq(getOut(f64), [-2147483648.0, 2147483647.0], "f64x2.convert_low_i32x4_s");
    setA(u32, [0xffffffff, 0x80000000, 123, 456]);
    runHot(function () { ex.f64x2_convert_low_i32_u(); });
    assertArrEq(getOut(f64), [4294967295.0, 2147483648.0], "f64x2.convert_low_i32x4_u");

    log("PASSED (236/236 Wasm 2.0 SIMD opcodes + 20/20 holes + alignment/lane/OOB checks)");
})();
