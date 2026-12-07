//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// W2.4a focused tests:
//  1) v128 globals (mutable/immutable), v128.const init_expr, imported immutable v128 global init_expr
//  2) Odd & even GetGlobalOffset() alignment matrix with mixed i32/i64/f32/f64/v128 globals
//  3) Negative validation & JS boundary TypeError cases (immutable global.set, offsets, extended-const)
//  4) ARM64 JIT caller -> v128-signature callee parity (call, call_indirect, chained, recursive,
//     hot loop calling v128 callee under -Force:JitLoopBody, JS import with v128 signature)
//  5) Body-only SIMD loop mutating v128 globals + f64x2/i64x2 extract_lane under JIT & -Force:JitLoopBody

function assertEq(actual, expected, msg) {
    if (actual !== expected) {
        throw new Error("FAIL [" + msg + "]: expected " + expected + ", got " + actual);
    }
}

function assertThrows(fn, ctor, msg) {
    let threw = false;
    try {
        fn();
    } catch (e) {
        threw = true;
        if (ctor && !(e instanceof ctor)) {
            throw new Error("FAIL [" + msg + "]: expected " + ctor.name + ", got " + e);
        }
    }
    if (!threw) {
        throw new Error("FAIL [" + msg + "]: expected exception, none thrown");
    }
}

function u32leb(v) {
    v = v >>> 0;
    const out = [];
    do {
        let b = v & 0x7f;
        v >>>= 7;
        if (v !== 0) b |= 0x80;
        out.push(b);
    } while (v !== 0);
    return out;
}

function s32leb(v) {
    v = v | 0;
    const out = [];
    while (true) {
        const b = v & 0x7f;
        v >>= 7;
        if ((v === 0 && (b & 0x40) === 0) || (v === -1 && (b & 0x40) !== 0)) {
            out.push(b);
            break;
        }
        out.push(b | 0x80);
    }
    return out;
}

function s64leb(lo, hi) {
    // Emit 64-bit signed value given two 32-bit unsigned halves (little-endian).
    let a = lo >>> 0;
    let b = hi >>> 0;
    const out = [];
    for (let i = 0; i < 10; i++) {
        const byte = a & 0x7f;
        // Arithmetic right shift of 64-bit (b:a) by 7
        a = ((a >>> 7) | (b << 25)) >>> 0;
        b = (b >> 7) >>> 0;
        const sign = (byte & 0x40) !== 0;
        if ((!sign && a === 0 && b === 0) || (sign && a === 0xffffffff && b === 0xffffffff)) {
            out.push(byte);
            break;
        }
        out.push(byte | 0x80);
    }
    return out;
}

function strBytes(s) {
    const out = u32leb(s.length);
    for (let i = 0; i < s.length; i++) out.push(s.charCodeAt(i) & 0xff);
    return out;
}

function vec(items) {
    const out = u32leb(items.length);
    for (const item of items) out.push(...item);
    return out;
}

function section(id, payload) {
    return [id, ...u32leb(payload.length), ...payload];
}

function funcType(params, results) {
    return [0x60, ...vec(params.map(p => [p])), ...vec(results.map(r => [r]))];
}

function encodeBody(locals, bodyBytes) {
    const b = [...vec(locals), ...bodyBytes, 0x0b];
    return [...u32leb(b.length), ...b];
}

function i32Bytes(v) {
    return [v & 0xff, (v >>> 8) & 0xff, (v >>> 16) & 0xff, (v >>> 24) & 0xff];
}

function f32Bytes(val) {
    const ab = new ArrayBuffer(4);
    new DataView(ab).setFloat32(0, val, true);
    return Array.from(new Uint8Array(ab));
}

function f64Bytes(val) {
    const ab = new ArrayBuffer(8);
    new DataView(ab).setFloat64(0, val, true);
    return Array.from(new Uint8Array(ab));
}

function v128ConstI32(a, b, c, d) {
    return [0xfd, 0x0c, ...i32Bytes(a), ...i32Bytes(b), ...i32Bytes(c), ...i32Bytes(d)];
}

function v128ConstF64(a, b) {
    return [0xfd, 0x0c, ...f64Bytes(a), ...f64Bytes(b)];
}

function makeModule(sections) {
    const bytes = [0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00];
    for (const sec of sections) bytes.push(...sec);
    return new Uint8Array(bytes);
}

const T_I32 = 0x7f;
const T_I64 = 0x7e;
const T_F32 = 0x7d;
const T_F64 = 0x7c;
const T_V128 = 0x7b;
const T_FUNCREF = 0x70;

// SIMD sub-opcodes (u32 LEB128 for >= 0x80)
const OP_I32X4_SPLAT = [0xfd, 0x11];
const OP_I32X4_EXTRACT = lane => [0xfd, 0x1b, lane];
const OP_I32X4_REPLACE = lane => [0xfd, 0x1c, lane];
const OP_I64X2_EXTRACT = lane => [0xfd, 0x1d, lane];
const OP_F64X2_EXTRACT = lane => [0xfd, 0x21, lane];
const OP_V128_XOR = [0xfd, 0x51];
const OP_I32X4_ADD = [0xfd, 0xae, 0x01];
const OP_I32X4_MUL = [0xfd, 0xb5, 0x01];
const OP_F64X2_ADD = [0xfd, 0xf0, 0x01];

// ---------------------------------------------------------------------------
// Test 1: v128 globals (mutable/immutable) across odd and even GetGlobalOffset()
//         with mixed i32/i64/f32/f64/v128 globals
// ---------------------------------------------------------------------------
function runGlobalLayoutTest(extraDummyFuncs, includeScalars, label) {
    // GetGlobalOffset() = 2 + numImports + numWasmFuncs.
    // Varying extraDummyFuncs toggles parity (odd vs even GetGlobalOffset()).
    const types = [
        funcType([], [T_I32]),                 // 0: () -> i32
        funcType([T_I32], [T_I32]),            // 1: (i32) -> i32
        funcType([], [T_F64]),                 // 2: () -> f64
        funcType([T_I32, T_I32], []),          // 3: (i32, i32) -> ()
        funcType([], [])                       // 4: () -> ()
    ];

    const globals = [];
    let gV0, gV1, gV2, gI32, gI64a, gI64b, gF32, gF64;
    if (includeScalars) {
        gI32 = globals.length;
        globals.push([T_I32, 0x01, 0x41, ...s32leb(0x13572468), 0x0b]);
        gI64a = globals.length;
        globals.push([T_I64, 0x01, 0x42, ...s64leb(0x11223344, 0x55667788), 0x0b]);
        gI64b = globals.length;
        globals.push([T_I64, 0x00, 0x42, ...s64leb(0xdeadbeef, 0x01020304), 0x0b]);
        gF32 = globals.length;
        globals.push([T_F32, 0x01, 0x43, ...f32Bytes(3.5), 0x0b]);
        gF64 = globals.length;
        globals.push([T_F64, 0x00, 0x44, ...f64Bytes(-123.75), 0x0b]);
    }
    gV0 = globals.length;
    globals.push([T_V128, 0x00, ...v128ConstI32(10, 20, 30, 40), 0x0b]); // immutable
    gV1 = globals.length;
    globals.push([T_V128, 0x01, ...v128ConstI32(101, 202, 303, 404), 0x0b]); // mutable
    gV2 = globals.length;
    globals.push([T_V128, 0x01, ...v128ConstF64(1.25, -42.5), 0x0b]); // mutable f64x2

    const funcTypeIndices = [
        u32leb(1), // 0: readV0(lane) -> i32
        u32leb(1), // 1: readV1(lane) -> i32
        u32leb(3), // 2: bumpV1(delta, lane) -> ()
        u32leb(2), // 3: readV2Sum() -> f64
        u32leb(0)  // 4: checkScalars() -> i32
    ];
    for (let i = 0; i < extraDummyFuncs; i++) funcTypeIndices.push(u32leb(4));

    function makeReadLaneBody(gIdx) {
        return encodeBody([], [
            0x20, 0x00, 0x41, 0x00, 0x46, 0x04, T_I32,
                0x23, ...u32leb(gIdx), ...OP_I32X4_EXTRACT(0),
            0x05,
                0x20, 0x00, 0x41, 0x01, 0x46, 0x04, T_I32,
                    0x23, ...u32leb(gIdx), ...OP_I32X4_EXTRACT(1),
                0x05,
                    0x20, 0x00, 0x41, 0x02, 0x46, 0x04, T_I32,
                        0x23, ...u32leb(gIdx), ...OP_I32X4_EXTRACT(2),
                    0x05,
                        0x23, ...u32leb(gIdx), ...OP_I32X4_EXTRACT(3),
                    0x0b,
                0x0b,
            0x0b
        ]);
    }

    const bodies = [
        makeReadLaneBody(gV0),
        makeReadLaneBody(gV1),
        // bumpV1(delta, dummy): gV1 = gV1 + i32x4.splat(delta) + gV0; gV2 = gV2 + (0.5, 1.0)
        encodeBody([], [
            0x23, ...u32leb(gV1),
            0x20, 0x00, ...OP_I32X4_SPLAT,
            ...OP_I32X4_ADD,
            0x23, ...u32leb(gV0),
            ...OP_I32X4_ADD,
            0x24, ...u32leb(gV1),
            0x23, ...u32leb(gV2),
            ...v128ConstF64(0.5, 1.0),
            ...OP_F64X2_ADD,
            0x24, ...u32leb(gV2)
        ]),
        // readV2Sum() -> f64: extract(0) + extract(1)
        encodeBody([], [
            0x23, ...u32leb(gV2), ...OP_F64X2_EXTRACT(0),
            0x23, ...u32leb(gV2), ...OP_F64X2_EXTRACT(1),
            0xa0
        ]),
        // checkScalars() -> i32
        encodeBody([], includeScalars ? [
            0x23, ...u32leb(gI32), 0x41, ...s32leb(0x13572468), 0x46,
            0x23, ...u32leb(gI64a), 0x42, ...s64leb(0x11223344, 0x55667788), 0x51, 0x71,
            0x23, ...u32leb(gI64b), 0x42, ...s64leb(0xdeadbeef, 0x01020304), 0x51, 0x71,
            0x23, ...u32leb(gF32), 0x43, ...f32Bytes(3.5), 0x5b, 0x71,
            0x23, ...u32leb(gF64), 0x44, ...f64Bytes(-123.75), 0x61, 0x71
        ] : [0x41, 0x01])
    ];
    for (let i = 0; i < extraDummyFuncs; i++) bodies.push(encodeBody([], []));

    const modBytes = makeModule([
        section(1, vec(types)),
        section(3, vec(funcTypeIndices)),
        section(6, vec(globals)),
        section(7, vec([
            [...strBytes("readV0"), 0x00, ...u32leb(0)],
            [...strBytes("readV1"), 0x00, ...u32leb(1)],
            [...strBytes("bumpV1"), 0x00, ...u32leb(2)],
            [...strBytes("readV2Sum"), 0x00, ...u32leb(3)],
            [...strBytes("checkScalars"), 0x00, ...u32leb(4)]
        ])),
        section(10, vec(bodies))
    ]);

    const mod = new WebAssembly.Module(modBytes);
    const instA = new WebAssembly.Instance(mod);
    const instB = new WebAssembly.Instance(mod);

    for (let iter = 0; iter < 120; iter++) {
        assertEq(instA.exports.readV0(0), 10, label + " v0[0]");
        assertEq(instA.exports.readV0(1), 20, label + " v0[1]");
        assertEq(instA.exports.readV0(2), 30, label + " v0[2]");
        assertEq(instA.exports.readV0(3), 40, label + " v0[3]");
        assertEq(instA.exports.checkScalars(), 1, label + " scalars");
    }

    assertEq(instA.exports.readV1(0), 101, label + " init v1[0]");
    assertEq(instA.exports.readV1(3), 404, label + " init v1[3]");
    assertEq(instA.exports.readV2Sum(), -41.25, label + " init v2 sum");

    for (let i = 0; i < 60; i++) {
        instA.exports.bumpV1(1, 0);
    }
    // After 60 bumps: v1[k] += 60 * (1 + v0[k])
    assertEq(instA.exports.readV1(0), 101 + 60 * 11, label + " bumped v1[0]");
    assertEq(instA.exports.readV1(1), 202 + 60 * 21, label + " bumped v1[1]");
    assertEq(instA.exports.readV1(2), 303 + 60 * 31, label + " bumped v1[2]");
    assertEq(instA.exports.readV1(3), 404 + 60 * 41, label + " bumped v1[3]");
    assertEq(instA.exports.readV2Sum(), -41.25 + 60 * 1.5, label + " bumped v2 sum");
    assertEq(instA.exports.checkScalars(), 1, label + " scalars after v128 writes");

    // Separate instance must remain completely independent.
    assertEq(instB.exports.readV1(0), 101, label + " instB isolated v1[0]");
    assertEq(instB.exports.readV2Sum(), -41.25, label + " instB isolated v2");
}

// Cover even and odd GetGlobalOffset() with and without scalar globals.
runGlobalLayoutTest(0, false, "odd-offset-v128-only");   // 5 funcs -> GetGlobalOffset = 7 (odd)
runGlobalLayoutTest(1, false, "even-offset-v128-only");  // 6 funcs -> GetGlobalOffset = 8 (even)
runGlobalLayoutTest(0, true,  "odd-offset-mixed");       // 5 funcs -> GetGlobalOffset = 7 (odd)
runGlobalLayoutTest(1, true,  "even-offset-mixed");      // 6 funcs -> GetGlobalOffset = 8 (even)

// ---------------------------------------------------------------------------
// Test 2: Validation & JS boundary checks for v128 globals & init_expr
// ---------------------------------------------------------------------------
(function testGlobalValidationAndJsBoundary() {
    // 2a. global.set on immutable v128 global -> CompileError
    const setImmutV128 = makeModule([
        section(1, vec([funcType([], [])])),
        section(3, vec([u32leb(0)])),
        section(6, vec([[T_V128, 0x00, ...v128ConstI32(1, 2, 3, 4), 0x0b]])),
        section(10, vec([encodeBody([], [...v128ConstI32(5, 6, 7, 8), 0x24, 0x00])]))
    ]);
    assertThrows(() => new WebAssembly.Module(setImmutV128), WebAssembly.CompileError, "immutable v128 global.set");

    // 2b. global.set on immutable i32 global with matching type -> CompileError
    const setImmutI32 = makeModule([
        section(1, vec([funcType([], [])])),
        section(3, vec([u32leb(0)])),
        section(6, vec([[T_I32, 0x00, 0x41, 0x00, 0x0b]])),
        section(10, vec([encodeBody([], [0x41, 0x01, 0x24, 0x00])]))
    ]);
    assertThrows(() => new WebAssembly.Module(setImmutI32), WebAssembly.CompileError, "immutable i32 global.set");

    // 2c. v128.const as data segment offset -> CompileError
    const v128DataOffset = makeModule([
        section(5, vec([[0x00, 0x01]])),
        section(11, vec([[0x00, ...v128ConstI32(0, 0, 0, 0), 0x0b, 0x01, 0xaa]]))
    ]);
    assertThrows(() => new WebAssembly.Module(v128DataOffset), WebAssembly.CompileError, "v128.const data offset");

    // 2d. v128.const as element segment offset -> CompileError
    const v128ElemOffset = makeModule([
        section(1, vec([funcType([], [])])),
        section(3, vec([u32leb(0)])),
        section(4, vec([[T_FUNCREF, 0x00, 0x01]])),
        section(9, vec([[0x00, ...v128ConstI32(0, 0, 0, 0), 0x0b, 0x01, 0x00]])),
        section(10, vec([encodeBody([], [])]))
    ]);
    assertThrows(() => new WebAssembly.Module(v128ElemOffset), WebAssembly.CompileError, "v128.const elem offset");

    // 2e. v128.const in extended-const i32.add -> CompileError
    const v128InI32Add = makeModule([
        section(6, vec([[T_I32, 0x00, ...v128ConstI32(1, 0, 0, 0), 0x41, 0x01, 0x6a, 0x0b]]))
    ]);
    assertThrows(() => new WebAssembly.Module(v128InI32Add), WebAssembly.CompileError, "v128 in i32.add init_expr");

    // 2f. Type mismatch: i32.const for v128 global, v128.const for i32 global
    const i32ForV128 = makeModule([
        section(6, vec([[T_V128, 0x00, 0x41, 0x00, 0x0b]]))
    ]);
    assertThrows(() => new WebAssembly.Module(i32ForV128), WebAssembly.CompileError, "i32.const for v128 global");

    const v128ForI32 = makeModule([
        section(6, vec([[T_I32, 0x00, ...v128ConstI32(1, 2, 3, 4), 0x0b]]))
    ]);
    assertThrows(() => new WebAssembly.Module(v128ForI32), WebAssembly.CompileError, "v128.const for i32 global");

    // 2g. Truncated v128.const in init_expr -> CompileError
    const truncatedV128 = makeModule([
        section(6, vec([[T_V128, 0x00, 0xfd, 0x0c, 0x01, 0x02, 0x03, 0x0b]]))
    ]);
    assertThrows(() => new WebAssembly.Module(truncatedV128), WebAssembly.CompileError, "truncated v128.const init_expr");

    // 2h. JS WebAssembly.Global({value: "v128"}) throws TypeError; imported
    //     immutable v128 global with raw JS value throws LinkError.
    assertThrows(() => new WebAssembly.Global({ value: "v128" }), TypeError, "new WebAssembly.Global(v128) throws TypeError");
    assertThrows(() => new WebAssembly.Global({ value: "v128", mutable: true }), TypeError, "new WebAssembly.Global(mutable v128) throws TypeError");

    const importV128Global = makeModule([
        section(1, vec([funcType([T_I32], [T_I32])])),
        section(2, vec([[...strBytes("m"), ...strBytes("g"), 0x03, T_V128, 0x00]])),
        section(3, vec([u32leb(0), u32leb(0)])),
        section(6, vec([[T_V128, 0x01, 0x23, 0x00, 0x0b]])),
        section(7, vec([
            [...strBytes("getImp"), 0x00, ...u32leb(0)],
            [...strBytes("getCopy"), 0x00, ...u32leb(1)]
        ])),
        section(10, vec([
            encodeBody([], [0x23, 0x00, ...OP_I32X4_EXTRACT(0), 0x20, 0x00, 0x6a]),
            encodeBody([], [0x23, 0x01, ...OP_I32X4_EXTRACT(3), 0x20, 0x00, 0x6a])
        ]))
    ]);
    assertEq(WebAssembly.validate(importV128Global), true, "imported v128 global.get init_expr validates");
    const importMod = new WebAssembly.Module(importV128Global);
    assertThrows(() => new WebAssembly.Instance(importMod, { m: { g: 0 } }), WebAssembly.LinkError, "JS import of non-Global for v128 global throws LinkError");

    // 2i. Exported immutable & mutable v128 globals return WebAssembly.Global objects:
    //     JS .value read/write and .valueOf() throw TypeError, while WASM-to-WASM
    //     linking shares both immutable and mutable v128 globals across instances.
    const exportV128Global = makeModule([
        section(1, vec([funcType([], [T_I32]), funcType([T_I32], [])])),
        section(3, vec([u32leb(0), u32leb(1)])),
        section(6, vec([
            [T_V128, 0x00, ...v128ConstI32(11, 22, 33, 44), 0x0b],
            [T_V128, 0x01, ...v128ConstI32(100, 200, 300, 400), 0x0b]
        ])),
        section(7, vec([
            [...strBytes("gv"), 0x03, 0x00],
            [...strBytes("mgv"), 0x03, 0x01],
            [...strBytes("sumMut"), 0x00, ...u32leb(0)],
            [...strBytes("bumpMut"), 0x00, ...u32leb(1)]
        ])),
        section(10, vec([
            encodeBody([], [
                0x23, 0x01, ...OP_I32X4_EXTRACT(0),
                0x23, 0x01, ...OP_I32X4_EXTRACT(1), 0x6a,
                0x23, 0x01, ...OP_I32X4_EXTRACT(2), 0x6a,
                0x23, 0x01, ...OP_I32X4_EXTRACT(3), 0x6a
            ]),
            encodeBody([], [
                0x23, 0x01,
                0x20, 0x00, ...OP_I32X4_SPLAT,
                ...OP_I32X4_ADD,
                0x24, 0x01
            ])
        ]))
    ]);
    assertEq(WebAssembly.validate(exportV128Global), true, "exported v128 globals validate");
    const exportMod = new WebAssembly.Module(exportV128Global);
    const exportInst = new WebAssembly.Instance(exportMod);
    assertEq(exportInst.exports.gv instanceof WebAssembly.Global, true, "exported immutable v128 is WebAssembly.Global");
    assertEq(exportInst.exports.mgv instanceof WebAssembly.Global, true, "exported mutable v128 is WebAssembly.Global");
    assertThrows(() => exportInst.exports.gv.value, TypeError, "JS get .value on immutable v128 Global throws TypeError");
    assertThrows(() => exportInst.exports.gv.valueOf(), TypeError, "JS valueOf() on immutable v128 Global throws TypeError");
    assertThrows(() => { exportInst.exports.gv.value = 0; }, TypeError, "JS set .value on immutable v128 Global throws TypeError");
    assertThrows(() => exportInst.exports.mgv.value, TypeError, "JS get .value on mutable v128 Global throws TypeError");
    assertThrows(() => exportInst.exports.mgv.valueOf(), TypeError, "JS valueOf() on mutable v128 Global throws TypeError");
    assertThrows(() => { exportInst.exports.mgv.value = 0; }, TypeError, "JS set .value on mutable v128 Global throws TypeError");

    // Link immutable v128 global (both external read and global.get init_expr copy)
    const linkedImmut = new WebAssembly.Instance(importMod, { m: { g: exportInst.exports.gv } });
    for (let i = 0; i < 80; i++) {
        assertEq(linkedImmut.exports.getImp(i), 11 + i, "WASM-to-WASM immutable v128 global.get");
        assertEq(linkedImmut.exports.getCopy(i), 44 + i, "WASM-to-WASM immutable v128 init_expr copy");
    }

    // Link mutable v128 global and verify live sharing & cross-call reload in interpreter and JIT
    const importMutV128 = makeModule([
        section(1, vec([funcType([], [T_I32]), funcType([T_I32], [T_I32]), funcType([T_I32], [])])),
        section(2, vec([
            [...strBytes("m"), ...strBytes("mgv"), 0x03, T_V128, 0x01],
            [...strBytes("m"), ...strBytes("bump"), 0x00, ...u32leb(2)]
        ])),
        section(3, vec([u32leb(0), u32leb(1)])),
        section(7, vec([
            [...strBytes("readSum"), 0x00, ...u32leb(1)],
            [...strBytes("bumpAndReadDelta"), 0x00, ...u32leb(2)]
        ])),
        section(10, vec([
            encodeBody([], [
                0x23, 0x00, ...OP_I32X4_EXTRACT(0),
                0x23, 0x00, ...OP_I32X4_EXTRACT(1), 0x6a,
                0x23, 0x00, ...OP_I32X4_EXTRACT(2), 0x6a,
                0x23, 0x00, ...OP_I32X4_EXTRACT(3), 0x6a
            ]),
            // Read lane 0 before calling exportInst.bumpMut(d), then read lane 0 after
            // (verifies GlobOpt reloads external v128 global across calls)
            encodeBody([[1, T_I32]], [
                0x23, 0x00, ...OP_I32X4_EXTRACT(0),
                0x21, 0x01,
                0x20, 0x00,
                0x10, 0x00,
                0x23, 0x00, ...OP_I32X4_EXTRACT(0),
                0x20, 0x01,
                0x6b
            ])
        ]))
    ]);
    const importMutMod = new WebAssembly.Module(importMutV128);
    // Mismatched mutability must throw LinkError
    assertThrows(() => new WebAssembly.Instance(importMutMod, { m: { mgv: exportInst.exports.gv, bump: exportInst.exports.bumpMut } }), WebAssembly.LinkError, "immutable v128 for mutable import throws LinkError");
    const linkedMut = new WebAssembly.Instance(importMutMod, { m: { mgv: exportInst.exports.mgv, bump: exportInst.exports.bumpMut } });
    assertEq(linkedMut.exports.readSum(), 1000, "initial shared mutable v128 sum");
    for (let i = 1; i <= 80; i++) {
        assertEq(linkedMut.exports.bumpAndReadDelta(3), 3, "cross-call external v128 global reload");
        assertEq(exportInst.exports.sumMut(), 1000 + i * 12, "exporter sees updated shared v128");
        assertEq(linkedMut.exports.readSum(), 1000 + i * 12, "importer sees updated shared v128");
    }
})();

// ---------------------------------------------------------------------------
// Test 3: ARM64 JIT caller -> v128-signature callee ABI parity
//         (call, call_indirect, mixed args, chained, recursive, hot loop, JS import)
// ---------------------------------------------------------------------------
(function testScalarCallerToV128CalleeAbi() {
    const types = [
        funcType([T_V128, T_V128], [T_V128]),                                   // 0: (v128, v128) -> v128
        funcType([T_I32, T_V128, T_F64, T_V128, T_I64, T_V128], [T_V128]),      // 1: mixed 6 args -> v128
        funcType([], [T_V128]),                                                 // 2: () -> v128
        funcType([T_V128], [T_I32]),                                            // 3: (v128) -> i32
        funcType([T_V128, T_I32], [T_V128]),                                    // 4: recursive (v128, i32) -> v128
        funcType([T_I32, T_I32], [T_I32]),                                      // 5: scalar entry (i32, i32) -> i32
        funcType([T_I32], [T_I32]),                                             // 6: scalar entry (i32) -> i32
        funcType([T_I32], [T_F64])                                              // 7: scalar entry (i32) -> f64
    ];

    // Imports:
    // func 0: jsV128Param: (v128) -> i32
    const imports = [
        [...strBytes("env"), ...strBytes("jsV128Param"), 0x00, ...u32leb(3)]
    ];

    // Local functions (indices 1..11):
    // 1: v128Add(a, b) -> a + b                        [type 0]
    // 2: v128Xor(a, b) -> a ^ b                        [type 0]
    // 3: v128Mix(i, v0, d, v1, l, v2) -> v128          [type 1]
    // 4: v128ZeroArg() -> v128Const(7, 11, 13, 17)     [type 2]
    // 5: v128SumLanes(v) -> i32                        [type 3]
    // 6: v128Recur(v, depth) -> v128                   [type 4]
    // 7: testDirect(x, y) -> i32                       [type 5]
    // 8: testIndirect(idx, x) -> i32                   [type 5]
    // 9: testLoopCall(iters, seed) -> i32              [type 5]
    // 10: testImportParam(x) -> i32                    [type 6]
    // 11: testF64Extract(x) -> f64                     [type 7]
    const funcTypes = [
        u32leb(0), u32leb(0), u32leb(1), u32leb(2), u32leb(3), u32leb(4),
        u32leb(5), u32leb(5), u32leb(5), u32leb(6), u32leb(7)
    ];

    const bodies = [
        // 1: v128Add
        encodeBody([], [0x20, 0x00, 0x20, 0x01, ...OP_I32X4_ADD]),
        // 2: v128Xor
        encodeBody([], [0x20, 0x00, 0x20, 0x01, ...OP_V128_XOR]),
        // 3: v128Mix(i, v0, d, v1, l, v2): (v0 + v1) + v2 + splat(i + trunc(d) + wrap(l))
        encodeBody([], [
            0x20, 0x01, 0x20, 0x03, ...OP_I32X4_ADD,
            0x20, 0x05, ...OP_I32X4_ADD,
            0x20, 0x00,
            0x20, 0x02, 0xaa, // i32.trunc_f64_s
            0x6a,
            0x20, 0x04, 0xa7, // i32.wrap_i64
            0x6a,
            ...OP_I32X4_SPLAT,
            ...OP_I32X4_ADD
        ]),
        // 4: v128ZeroArg
        encodeBody([], [...v128ConstI32(7, 11, 13, 17)]),
        // 5: v128SumLanes(v)
        encodeBody([], [
            0x20, 0x00, ...OP_I32X4_EXTRACT(0),
            0x20, 0x00, ...OP_I32X4_EXTRACT(1), 0x6a,
            0x20, 0x00, ...OP_I32X4_EXTRACT(2), 0x6a,
            0x20, 0x00, ...OP_I32X4_EXTRACT(3), 0x6a
        ]),
        // 6: v128Recur(v, depth)
        encodeBody([], [
            0x20, 0x01, 0x45, 0x04, T_V128,
                0x20, 0x00,
            0x05,
                0x20, 0x00, ...v128ConstI32(1, 2, 3, 4), ...OP_I32X4_ADD,
                0x20, 0x01, 0x41, 0x01, 0x6b,
                0x10, ...u32leb(6),
            0x0b
        ]),
        // 7: testDirect(x, y): chains zeroArg -> mix -> add -> recur -> sumLanes
        encodeBody([[1, T_V128]], [
            0x10, ...u32leb(4), // (7, 11, 13, 17)
            0x21, 0x02,
            // v128Mix(x, local2, 2.0, splat(y), i64(3), local2)
            0x20, 0x00,
            0x20, 0x02,
            0x44, ...f64Bytes(2.0),
            0x20, 0x01, ...OP_I32X4_SPLAT,
            0x42, ...s64leb(3, 0),
            0x20, 0x02,
            0x10, ...u32leb(3),
            // + v128Add(res, v128Const(1, 1, 1, 1))
            ...v128ConstI32(1, 1, 1, 1),
            0x10, ...u32leb(1),
            // recur(res, 10)
            0x41, 0x0a,
            0x10, ...u32leb(6),
            // sumLanes
            0x10, ...u32leb(5)
        ]),
        // 8: testIndirect(idx, x): calls table[idx](v128Const(x,x+1,x+2,x+3), v128Const(5,6,7,8)) -> sumLanes
        encodeBody([], [
            0x20, 0x01, ...OP_I32X4_SPLAT, ...v128ConstI32(0, 1, 2, 3), ...OP_I32X4_ADD,
            ...v128ConstI32(5, 6, 7, 8),
            0x20, 0x00,
            0x11, ...u32leb(0), 0x00,
            0x10, ...u32leb(5)
        ]),
        // 9: testLoopCall(iters, seed): hot loop invoking v128Add & v128SumLanes
        encodeBody([[1, T_V128], [1, T_I32]], [
            0x20, 0x01, ...OP_I32X4_SPLAT, 0x21, 0x02, // acc = splat(seed)
            0x41, 0x00, 0x21, 0x03,                    // i = 0
            0x02, 0x40,                                // block
            0x03, 0x40,                                // loop
                0x20, 0x03, 0x20, 0x00, 0x4e, 0x0d, 0x01, // br_if 1 (i >= iters)
                0x20, 0x02, ...v128ConstI32(1, 2, 3, 4),
                0x10, ...u32leb(1),                    // v128Add
                0x21, 0x02,
                0x20, 0x03, 0x41, 0x01, 0x6a, 0x21, 0x03,
                0x0c, 0x00,
            0x0b,
            0x0b,
            0x20, 0x02, 0x10, ...u32leb(5)
        ]),
        // 10: testImportParam(x) -> calls jsV128Param(splat(x))
        encodeBody([], [0x20, 0x00, ...OP_I32X4_SPLAT, 0x10, ...u32leb(0)]),
        // 11: testF64Extract(x) -> f64x2.extract_lane(1) + f64x2.extract_lane(0) + i64x2.extract_lane(1)
        encodeBody([], [
            ...v128ConstF64(1.5, 2.25),
            ...OP_F64X2_EXTRACT(0),
            ...v128ConstF64(1.5, 2.25),
            ...OP_F64X2_EXTRACT(1),
            0xa0,
            ...v128ConstI32(10, 0, 20, 0),
            ...OP_I64X2_EXTRACT(1),
            0xb9, // f64.convert_i64_s
            0xa0,
            0x20, 0x00, 0xb7, // f64.convert_i32_s
            0xa0
        ])
    ];

    const modBytes = makeModule([
        section(1, vec(types)),
        section(2, vec(imports)),
        section(3, vec(funcTypes)),
        section(4, vec([[T_FUNCREF, 0x00, 0x03]])),
        section(7, vec([
            [...strBytes("v128SumLanes"), 0x00, ...u32leb(5)],
            [...strBytes("testDirect"), 0x00, ...u32leb(7)],
            [...strBytes("testIndirect"), 0x00, ...u32leb(8)],
            [...strBytes("testLoopCall"), 0x00, ...u32leb(9)],
            [...strBytes("testImportParam"), 0x00, ...u32leb(10)],
            [...strBytes("testF64Extract"), 0x00, ...u32leb(11)]
        ])),
        section(9, vec([[0x00, 0x41, 0x00, 0x0b, 0x03, ...u32leb(1), ...u32leb(2), ...u32leb(5)]])),
        section(10, vec(bodies))
    ]);

    const mod = new WebAssembly.Module(modBytes);
    const inst = new WebAssembly.Instance(mod, {
        env: {
            jsV128Param: () => 42
        }
    });

    // Warm up well past JIT tier-up threshold.
    for (let iter = 0; iter < 150; iter++) {
        const x = iter - 20;
        const y = iter * 3;
        // zeroArg=(7,11,13,17) sum=48; mix = 2*zeroArg + splat(y) + splat(x+2+3)
        // add (1,1,1,1) -> +4; recur(10) adds 10*(1+2+3+4)=100
        const expectedDirect = (2 * 48 + 4 * y + 4 * (x + 5) + 4 + 100) | 0;
        assertEq(inst.exports.testDirect(x, y), expectedDirect, "testDirect iter=" + iter);

        // indirect[0] = v128Add((x,x+1,x+2,x+3), (5,6,7,8)) -> 4*x + 6 + 26 = 4*x + 32
        assertEq(inst.exports.testIndirect(0, x), (4 * x + 32) | 0, "testIndirect add iter=" + iter);

        // indirect[1] = v128Xor((x,x+1,x+2,x+3), (5,6,7,8))
        const expectedXor = (((x ^ 5) + ((x + 1) ^ 6) + ((x + 2) ^ 7) + ((x + 3) ^ 8)) | 0);
        assertEq(inst.exports.testIndirect(1, x), expectedXor, "testIndirect xor iter=" + iter);

        assertEq(inst.exports.testF64Extract(x), 1.5 + 2.25 + 20 + x, "testF64Extract iter=" + iter);
    }

    // Type mismatch on call_indirect entry 2 (v128SumLanes has type 3 != type 0)
    assertThrows(() => inst.exports.testIndirect(2, 1), WebAssembly.RuntimeError, "call_indirect sig mismatch");

    // Hot loop calling v128 callee inside loop body (exercises GenerateLoopBody gate)
    for (let i = 0; i < 10; i++) {
        assertEq(inst.exports.testLoopCall(200, i), (4 * i + 200 * 10) | 0, "testLoopCall i=" + i);
    }

    // JS import with v128 param throws TypeError cleanly (no ARM64 JIT assert)
    for (let i = 0; i < 5; i++) {
        assertThrows(() => inst.exports.testImportParam(i), TypeError, "testImportParam TypeError");
    }

    // Cross-module Wasm->Wasm direct linking of imported (v128) -> i32 function
    const instLinked = new WebAssembly.Instance(mod, {
        env: {
            jsV128Param: inst.exports.v128SumLanes
        }
    });
    for (let i = 0; i < 120; i++) {
        assertEq(instLinked.exports.testImportParam(i - 10), (4 * (i - 10)) | 0, "cross-module v128 param i=" + i);
    }
})();

// ---------------------------------------------------------------------------
// Test 4: Body-only SIMD loop (JIT-eligible!) reading/writing mutable v128 global
//         Exercises ARM64 NEON JIT + -Force:JitLoopBody + v128 global slots
// ---------------------------------------------------------------------------
(function testBodyOnlySimdLoopWithV128Global() {
    const types = [
        funcType([T_I32, T_I32], [T_I32])
    ];
    const globals = [
        [T_V128, 0x01, ...v128ConstI32(1, 2, 3, 4), 0x0b]
    ];
    // run(iters, mulFactor) -> i32
    // loops iters times: g0 = (g0 * splat(mulFactor)) ^ v128Const(3,5,7,11) + v128Const(1,1,1,1)
    const body = encodeBody([[1, T_I32], [1, T_V128]], [
        0x41, 0x00, 0x21, 0x02,                       // i = 0
        0x20, 0x01, ...OP_I32X4_SPLAT, 0x21, 0x03,    // factor = splat(mulFactor)
        0x02, 0x40,                                   // block
        0x03, 0x40,                                   // loop
            0x20, 0x02, 0x20, 0x00, 0x4e, 0x0d, 0x01, // if i >= iters break
            0x23, 0x00,
            0x20, 0x03,
            ...OP_I32X4_MUL,
            ...v128ConstI32(3, 5, 7, 11),
            ...OP_V128_XOR,
            ...v128ConstI32(1, 1, 1, 1),
            ...OP_I32X4_ADD,
            0x24, 0x00,
            0x20, 0x02, 0x41, 0x01, 0x6a, 0x21, 0x02,
            0x0c, 0x00,
        0x0b,
        0x0b,
        0x23, 0x00, ...OP_I32X4_EXTRACT(0),
        0x23, 0x00, ...OP_I32X4_EXTRACT(1), 0x6a,
        0x23, 0x00, ...OP_I32X4_EXTRACT(2), 0x6a,
        0x23, 0x00, ...OP_I32X4_EXTRACT(3), 0x6a
    ]);

    const modBytes = makeModule([
        section(1, vec(types)),
        section(3, vec([u32leb(0)])),
        section(6, vec(globals)),
        section(7, vec([[...strBytes("run"), 0x00, 0x00]])),
        section(10, vec([body]))
    ]);

    const inst = new WebAssembly.Instance(new WebAssembly.Module(modBytes));
    let ref = [1, 2, 3, 4];
    const mask = [3, 5, 7, 11];
    function stepRef(iters, factor) {
        for (let t = 0; t < iters; t++) {
            for (let k = 0; k < 4; k++) {
                ref[k] = ((Math.imul(ref[k], factor) ^ mask[k]) + 1) | 0;
            }
        }
        return (ref[0] + ref[1] + ref[2] + ref[3]) | 0;
    }

    for (let call = 0; call < 30; call++) {
        const iters = 250;
        const factor = (call % 5) + 3;
        const expected = stepRef(iters, factor);
        assertEq(inst.exports.run(iters, factor), expected, "bodyOnlySimdLoop call=" + call);
    }
})();

print("PASSED");
