//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft Corporation and contributors. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// Focused regression suite for WASM 2.0 Wave R1 review remediation fixes.
// Runs standalone under ChakraCore (default, -NoNative, -ForceNative, -CollectGarbage)
// and Node.js v26+ for oracle parity.

(function () {
    "use strict";

    var log = (typeof print === "function") ? print : console.log;

    function assert(cond, msg) {
        if (!cond) {
            throw new Error("ASSERTION FAILED: " + msg);
        }
    }

    function assertEq(actual, expected, msg) {
        if (actual !== expected) {
            throw new Error("ASSERTION FAILED: " + msg + " (expected=" + expected + ", actual=" + actual + ")");
        }
    }

    function assertThrows(fn, ErrorCtor, msg) {
        var threw = false;
        var err = null;
        try {
            fn();
        } catch (e) {
            threw = true;
            err = e;
        }
        if (!threw) {
            throw new Error("ASSERTION FAILED: expected " + ErrorCtor.name + " for " + msg + ", but did not throw");
        }
        if (!(err instanceof ErrorCtor)) {
            throw new Error("ASSERTION FAILED: expected " + ErrorCtor.name + " for " + msg + ", got " + (err ? err.name + ": " + err.message : err));
        }
        return err;
    }

    // Minimal WASM binary encoder helpers
    function u32leb(v) {
        v = v >>> 0;
        var out = [];
        do {
            var b = v & 0x7f;
            v >>>= 7;
            if (v !== 0) {
                b |= 0x80;
            }
            out.push(b);
        } while (v !== 0);
        return out;
    }

    function s32leb(v) {
        v = v | 0;
        var out = [];
        var more = true;
        while (more) {
            var b = v & 0x7f;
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

    function s64leb(n) {
        // Handles safe JS integers (up to +/- 2^52)
        var neg = n < 0;
        var bi = BigInt(n);
        var out = [];
        while (true) {
            var b = Number(bi & 0x7fn);
            bi >>= 7n;
            if ((bi === 0n && (b & 0x40) === 0) || (bi === -1n && (b & 0x40) !== 0)) {
                out.push(b);
                break;
            }
            out.push(b | 0x80);
        }
        return out;
    }

    function strBytes(s) {
        var out = u32leb(s.length);
        for (var i = 0; i < s.length; ++i) {
            out.push(s.charCodeAt(i) & 0xff);
        }
        return out;
    }

    function flatten(arrs) {
        var total = 0;
        for (var i = 0; i < arrs.length; ++i) {
            total += arrs[i].length;
        }
        var out = new Array(total);
        var pos = 0;
        for (var j = 0; j < arrs.length; ++j) {
            var a = arrs[j];
            for (var k = 0; k < a.length; ++k) {
                out[pos++] = a[k];
            }
        }
        return out;
    }

    function vec(items) {
        return flatten([u32leb(items.length)].concat(items));
    }

    function section(id, payload) {
        return flatten([[id], u32leb(payload.length), payload]);
    }

    function funcType(params, results) {
        return flatten([[0x60], u32leb(params.length), params, u32leb(results.length), results]);
    }

    function encodeBody(localGroups, code) {
        var locals = [u32leb(localGroups.length)];
        for (var i = 0; i < localGroups.length; ++i) {
            locals.push(u32leb(localGroups[i][0]));
            locals.push([localGroups[i][1]]);
        }
        var body = flatten(locals.concat([code, [0x0b]]));
        return flatten([u32leb(body.length), body]);
    }

    function makeModule(sections) {
        var header = [0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00];
        return new Uint8Array(flatten([header].concat(sections)));
    }

    var T_I32 = 0x7f;
    var T_I64 = 0x7e;
    var T_F32 = 0x7d;
    var T_V128 = 0x7b;
    var T_FUNCREF = 0x70;

    function v128ConstI32(a, b, c, d) {
        var buf = new ArrayBuffer(16);
        var dv = new DataView(buf);
        dv.setInt32(0, a, true);
        dv.setInt32(4, b, true);
        dv.setInt32(8, c, true);
        dv.setInt32(12, d, true);
        var bytes = new Uint8Array(buf);
        var out = [0xfd, 0x0c];
        for (var i = 0; i < 16; ++i) {
            out.push(bytes[i]);
        }
        return out;
    }

    function v128Load(align, offset) {
        return flatten([[0xfd, 0x00], u32leb(align), u32leb(offset)]);
    }

    function v128Store(align, offset) {
        return flatten([[0xfd, 0x0b], u32leb(align), u32leb(offset)]);
    }

    function i32x4Extract(lane) {
        return [0xfd, 0x1b, lane];
    }

    function f32x4Min() {
        return [0xfd, 0xe8, 0x01];
    }

    function f32x4Max() {
        return [0xfd, 0xe9, 0x01];
    }

    // -------------------------------------------------------------------------
    // 1. P0 #1 & #2: v128.load / v128.store signed-offset OOB & 0-page SIGSEGV
    // -------------------------------------------------------------------------
    function testV128MemargOffsetOOB() {
        function makeMemOobModule(pages) {
            return makeModule([
                section(1, vec([
                    funcType([T_I32], [T_I32]),
                    funcType([T_I32], [])
                ])),
                section(3, vec([
                    u32leb(0), u32leb(1),
                    u32leb(0), u32leb(1),
                    u32leb(0), u32leb(1),
                    u32leb(0)
                ])),
                section(5, vec([[0x00].concat(u32leb(pages))])),
                section(7, vec([
                    flatten([strBytes("ldNeg16"), [0x00], u32leb(0)]),
                    flatten([strBytes("stNeg16"), [0x00], u32leb(1)]),
                    flatten([strBytes("ldNeg256"), [0x00], u32leb(2)]),
                    flatten([strBytes("stNeg256"), [0x00], u32leb(3)]),
                    flatten([strBytes("ldOff16"), [0x00], u32leb(4)]),
                    flatten([strBytes("stOff16"), [0x00], u32leb(5)]),
                    flatten([strBytes("ldOffMax"), [0x00], u32leb(6)])
                ])),
                section(10, vec([
                    // ldNeg16(idx): v128.load offset=0xFFFFFFF0 (idx) -> lane 0
                    encodeBody([], flatten([[0x20, 0x00], v128Load(0, 0xFFFFFFF0), i32x4Extract(0)])),
                    // stNeg16(idx): v128.store offset=0xFFFFFFF0 (idx, const)
                    encodeBody([], flatten([[0x20, 0x00], v128ConstI32(1, 2, 3, 4), v128Store(0, 0xFFFFFFF0)])),
                    // ldNeg256(idx): v128.load offset=0xFFFFFF00 (idx) -> lane 0
                    encodeBody([], flatten([[0x20, 0x00], v128Load(0, 0xFFFFFF00), i32x4Extract(0)])),
                    // stNeg256(idx): v128.store offset=0xFFFFFF00 (idx, const)
                    encodeBody([], flatten([[0x20, 0x00], v128ConstI32(5, 6, 7, 8), v128Store(0, 0xFFFFFF00)])),
                    // ldOff16(idx): v128.load offset=16 (idx) -> lane 0
                    encodeBody([], flatten([[0x20, 0x00], v128Load(0, 16), i32x4Extract(0)])),
                    // stOff16(idx): v128.store offset=16 (idx, const)
                    encodeBody([], flatten([[0x20, 0x00], v128ConstI32(0x11223344, 0x55667788, 0x12345678, 0x76543210), v128Store(0, 16)])),
                    // ldOffMax(idx): v128.load offset=0xFFFFFFFF (idx) -> lane 0
                    encodeBody([], flatten([[0x20, 0x00], v128Load(0, 0xFFFFFFFF), i32x4Extract(0)]))
                ]))
            ]);
        }

        // 0-page memory: must trap with RuntimeError, never SIGSEGV
        var inst0 = new WebAssembly.Instance(new WebAssembly.Module(makeMemOobModule(0)));
        var e0 = inst0.exports;
        for (var i = 0; i < 40; ++i) {
            assertThrows(function () { e0.ldNeg16(0); }, WebAssembly.RuntimeError, "0-page ld offset=0xFFFFFFF0");
            assertThrows(function () { e0.stNeg16(0); }, WebAssembly.RuntimeError, "0-page st offset=0xFFFFFFF0");
            assertThrows(function () { e0.ldNeg256(240); }, WebAssembly.RuntimeError, "0-page ld offset=0xFFFFFF00 idx=240");
            assertThrows(function () { e0.stNeg256(240); }, WebAssembly.RuntimeError, "0-page st offset=0xFFFFFF00 idx=240");
            assertThrows(function () { e0.ldOffMax(0); }, WebAssembly.RuntimeError, "0-page ld offset=0xFFFFFFFF");
            assertThrows(function () { e0.ldOff16(0); }, WebAssembly.RuntimeError, "0-page ld offset=16");
        }

        // 1-page memory: signed-offset underflow and wraparound must trap; exact boundary must pass
        var inst1 = new WebAssembly.Instance(new WebAssembly.Module(makeMemOobModule(1)));
        var e1 = inst1.exports;
        // Warm up valid in-bounds access at exact end of page (offset=16, idx=65504 -> [65520..65536))
        for (var j = 0; j < 200; ++j) {
            e1.stOff16(65504);
            assertEq(e1.ldOff16(65504), 0x11223344, "1-page exact boundary load/store");
        }
        assertThrows(function () { e1.ldOff16(65505); }, WebAssembly.RuntimeError, "1-page ld 1B past end");
        assertThrows(function () { e1.stOff16(65505); }, WebAssembly.RuntimeError, "1-page st 1B past end");
        assertThrows(function () { e1.ldOff16(0xFFFFFFF0); }, WebAssembly.RuntimeError, "1-page ld idx=0xFFFFFFF0 offset=16");
        assertThrows(function () { e1.stOff16(0xFFFFFFF0); }, WebAssembly.RuntimeError, "1-page st idx=0xFFFFFFF0 offset=16");

        for (var k = 0; k < 40; ++k) {
            assertThrows(function () { e1.ldNeg16(0); }, WebAssembly.RuntimeError, "1-page ld offset=0xFFFFFFF0 idx=0");
            assertThrows(function () { e1.stNeg16(0); }, WebAssembly.RuntimeError, "1-page st offset=0xFFFFFFF0 idx=0");
            assertThrows(function () { e1.ldNeg256(240); }, WebAssembly.RuntimeError, "1-page ld offset=0xFFFFFF00 idx=240");
            assertThrows(function () { e1.stNeg256(240); }, WebAssembly.RuntimeError, "1-page st offset=0xFFFFFF00 idx=240");
            assertThrows(function () { e1.ldNeg256(256); }, WebAssembly.RuntimeError, "1-page ld offset=0xFFFFFF00 idx=256");
            assertThrows(function () { e1.stNeg256(256); }, WebAssembly.RuntimeError, "1-page st offset=0xFFFFFF00 idx=256");
            assertThrows(function () { e1.ldOffMax(0); }, WebAssembly.RuntimeError, "1-page ld offset=0xFFFFFFFF idx=0");
            assertThrows(function () { e1.ldOffMax(1); }, WebAssembly.RuntimeError, "1-page ld offset=0xFFFFFFFF idx=1");
        }
    }

    // -------------------------------------------------------------------------
    // 2. P0 #3: ARM64 JIT TySimd128* offset hoisting (3 triggers)
    // -------------------------------------------------------------------------
    function testV128OffsetHoisting() {
        // Trigger 1: unaligned v128.load/store offset=257 and large offset=65552 (> 65520)
        var modUnaligned = makeModule([
            section(1, vec([funcType([T_I32], [T_I32])])),
            section(3, vec([u32leb(0), u32leb(0)])),
            section(5, vec([[0x00, 0x02]])), // 2 pages = 131072 B
            section(7, vec([
                flatten([strBytes("rw257"), [0x00], u32leb(0)]),
                flatten([strBytes("rw65552"), [0x00], u32leb(1)])
            ])),
            section(10, vec([
                encodeBody([], flatten([
                    [0x20, 0x00], v128ConstI32(11, 22, 33, 44), v128Store(0, 257),
                    [0x20, 0x00], v128Load(0, 257), i32x4Extract(0),
                    [0x20, 0x00], v128Load(0, 257), i32x4Extract(3),
                    [0x6a]
                ])),
                encodeBody([], flatten([
                    [0x20, 0x00], v128ConstI32(101, 202, 303, 404), v128Store(0, 65552),
                    [0x20, 0x00], v128Load(0, 65552), i32x4Extract(1),
                    [0x20, 0x00], v128Load(0, 65552), i32x4Extract(2),
                    [0x6a]
                ]))
            ]))
        ]);
        var instU = new WebAssembly.Instance(new WebAssembly.Module(modUnaligned));
        for (var i = 0; i < 200; ++i) {
            assertEq(instU.exports.rw257(i & 15), 55, "v128.load/store offset=257");
            assertEq(instU.exports.rw65552(i & 15), 505, "v128.load/store offset=65552");
        }

        // Trigger 2: 4,100 internal v128 globals (global 4099 byte offset > 65520)
        var numGlobals = 4100;
        var globalEntries = new Array(numGlobals);
        for (var g = 0; g < numGlobals; ++g) {
            globalEntries[g] = flatten([[T_V128, 0x01], v128ConstI32(g, g + 1, g + 2, g + 3), [0x0b]]);
        }
        var modGlobals = makeModule([
            section(1, vec([funcType([T_I32], [T_I32])])),
            section(3, vec([u32leb(0)])),
            section(6, vec(globalEntries)),
            section(7, vec([flatten([strBytes("touch"), [0x00], u32leb(0)])])),
            section(10, vec([
                encodeBody([], flatten([
                    // Set global 4099 = v128(1000, 2000, 3000, 4000)
                    v128ConstI32(1000, 2000, 3000, 4000),
                    [0x24], u32leb(4099),
                    // Read global 4099 lane 0 + lane 3 + global 4096 lane 2 + param 0
                    [0x23], u32leb(4099), i32x4Extract(0),
                    [0x23], u32leb(4099), i32x4Extract(3), [0x6a],
                    [0x23], u32leb(4096), i32x4Extract(2), [0x6a],
                    [0x20, 0x00], [0x6a]
                ]))
            ]))
        ]);
        var instG = new WebAssembly.Instance(new WebAssembly.Module(modGlobals));
        for (var gi = 0; gi < 200; ++gi) {
            assertEq(instG.exports.touch(gi), 1000 + 4000 + 4098 + gi, "4100 v128 globals");
        }

        // Trigger 3: 4,150 live v128 locals (stack spill slot > 65520 B via LegalizeSymOffset).
        // Verify ALL 4 lanes (low 8B AND high 8B) survive spills with zero 16B->8B truncation!
        var numLocals = 4150;
        var codeParts = [];
        // Initialize every local with distinct low & high 64-bit halves
        for (var l = 0; l < numLocals; ++l) {
            codeParts.push(v128ConstI32(l + 1, l + 2, (l + 3) * 3, (l + 4) * 5));
            codeParts.push([0x21]);
            codeParts.push(u32leb(l + 1)); // local 0 is i32 param
        }
        // Keep all locals live across the spill zone and sum all 4 lanes of selected indices
        var checkIndices = [0, 1, 2048, 4095, 4096, 4148, 4149];
        var expectedSum = 0;
        codeParts.push([0x20, 0x00]); // start with param 0
        for (var ci = 0; ci < checkIndices.length; ++ci) {
            var idx = checkIndices[ci];
            for (var lane = 0; lane < 4; ++lane) {
                codeParts.push([0x20]);
                codeParts.push(u32leb(idx + 1));
                codeParts.push(i32x4Extract(lane));
                codeParts.push([0x6a]);
            }
            expectedSum = (expectedSum + (idx + 1) + (idx + 2) + (idx + 3) * 3 + (idx + 4) * 5) | 0;
        }
        var modLocals = makeModule([
            section(1, vec([funcType([T_I32], [T_I32])])),
            section(3, vec([u32leb(0)])),
            section(7, vec([flatten([strBytes("spills"), [0x00], u32leb(0)])])),
            section(10, vec([
                encodeBody([[numLocals, T_V128]], flatten(codeParts))
            ]))
        ]);
        var instL = new WebAssembly.Instance(new WebAssembly.Module(modLocals));
        for (var li = 0; li < 20; ++li) {
            assertEq(instL.exports.spills(li), (expectedSum + li) | 0, "4150 live v128 locals full 16B spill integrity");
        }
    }

    // -------------------------------------------------------------------------
    // 3. P1 #4: f32x4.min / f32x4.max WASM 2.0 sNaN quieting & NaN canonicalization
    // -------------------------------------------------------------------------
    function testF32x4MinMaxNaN() {
        var mod = makeModule([
            section(1, vec([funcType([T_I32, T_I32], [T_I32])])),
            section(3, vec([u32leb(0), u32leb(0)])),
            section(7, vec([
                flatten([strBytes("minBits"), [0x00], u32leb(0)]),
                flatten([strBytes("maxBits"), [0x00], u32leb(1)])
            ])),
            section(10, vec([
                // minBits(aBits, bBits): i32x4.splat -> f32x4.min -> i32x4.extract_lane 0
                encodeBody([], flatten([
                    [0x20, 0x00, 0xfd, 0x11], // i32x4.splat
                    [0x20, 0x01, 0xfd, 0x11], // i32x4.splat
                    f32x4Min(),
                    i32x4Extract(0)
                ])),
                encodeBody([], flatten([
                    [0x20, 0x00, 0xfd, 0x11],
                    [0x20, 0x01, 0xfd, 0x11],
                    f32x4Max(),
                    i32x4Extract(0)
                ]))
            ]))
        ]);
        var inst = new WebAssembly.Instance(new WebAssembly.Module(mod));
        var ONE = 0x3f800000;
        var POS_ZERO = 0x00000000;
        var NEG_ZERO = 0x80000000 | 0;
        var SNAN = 0x7f800001;
        var QNAN_CANON = 0x7fc00000;

        function checkQuietNaN(bits, label) {
            var u = bits >>> 0;
            // Must be quiet NaN (exponent 0xff, quiet bit 0x00400000 set), never unquieted sNaN or 0xFFFFFFFF
            assert((u & 0x7fc00000) === 0x7fc00000, label + " must be quiet NaN, got 0x" + u.toString(16));
            assert(u !== (SNAN >>> 0), label + " must quiet sNaN");
            assert(u !== 0xFFFFFFFF, label + " must not produce all-ones 0xFFFFFFFF");
        }

        for (var i = 0; i < 200; ++i) {
            checkQuietNaN(inst.exports.minBits(SNAN, ONE), "f32x4.min(sNaN, 1.0)");
            checkQuietNaN(inst.exports.minBits(ONE, SNAN), "f32x4.min(1.0, sNaN)");
            checkQuietNaN(inst.exports.maxBits(SNAN, ONE), "f32x4.max(sNaN, 1.0)");
            checkQuietNaN(inst.exports.maxBits(ONE, SNAN), "f32x4.max(1.0, sNaN)");

            var minQ = inst.exports.minBits(QNAN_CANON, ONE) >>> 0;
            var maxQ = inst.exports.maxBits(QNAN_CANON, ONE) >>> 0;
            assertEq(minQ, QNAN_CANON, "f32x4.min(canonNaN, 1.0) canonical NaN");
            assertEq(maxQ, QNAN_CANON, "f32x4.max(canonNaN, 1.0) canonical NaN");

            assertEq(inst.exports.minBits(NEG_ZERO, POS_ZERO) >>> 0, NEG_ZERO >>> 0, "f32x4.min(-0, +0)");
            assertEq(inst.exports.minBits(POS_ZERO, NEG_ZERO) >>> 0, NEG_ZERO >>> 0, "f32x4.min(+0, -0)");
            assertEq(inst.exports.maxBits(NEG_ZERO, POS_ZERO) >>> 0, POS_ZERO >>> 0, "f32x4.max(-0, +0)");
            assertEq(inst.exports.maxBits(POS_ZERO, NEG_ZERO) >>> 0, POS_ZERO >>> 0, "f32x4.max(+0, -0)");
        }
    }

    // -------------------------------------------------------------------------
    // 4. P1 #5 & #6: Imported v128 return + internal multi-value calls/tail calls returning v128
    // -------------------------------------------------------------------------
    function testV128ImportAndMultiValue() {
        // Producer module exporting:
        //   makeVec(i32) -> v128
        //   makeMulti(i32) -> (v128, i32)
        //   makeMultiWithSideEffect() -> (i32, v128) (writes mem[0] = 77 if executed)
        var producerBytes = makeModule([
            section(1, vec([
                funcType([T_I32], [T_V128]),
                funcType([T_I32], [T_V128, T_I32]),
                funcType([], [T_I32, T_V128])
            ])),
            section(3, vec([u32leb(0), u32leb(1), u32leb(2)])),
            section(5, vec([[0x00, 0x01]])),
            section(7, vec([
                flatten([strBytes("makeVec"), [0x00], u32leb(0)]),
                flatten([strBytes("makeMulti"), [0x00], u32leb(1)]),
                flatten([strBytes("sideEffect"), [0x00], u32leb(2)]),
                flatten([strBytes("mem"), [0x02], u32leb(0)])
            ])),
            section(10, vec([
                // makeVec(x): replace lane 0 with x, lane 3 with x+100
                encodeBody([], flatten([
                    v128ConstI32(0, 22, 33, 0),
                    [0x20, 0x00, 0xfd, 0x1c, 0x00], // i32x4.replace_lane 0
                    [0x20, 0x00, 0x41], s32leb(100), [0x6a, 0xfd, 0x1c, 0x03] // i32x4.replace_lane 3
                ])),
                // makeMulti(x): returns (v128(x+1, x+2, x+3, x+4), x+50)
                encodeBody([], flatten([
                    v128ConstI32(0, 0, 0, 0),
                    [0x20, 0x00, 0x41, 0x01, 0x6a, 0xfd, 0x1c, 0x00],
                    [0x20, 0x00, 0x41, 0x02, 0x6a, 0xfd, 0x1c, 0x01],
                    [0x20, 0x00, 0x41, 0x03, 0x6a, 0xfd, 0x1c, 0x02],
                    [0x20, 0x00, 0x41, 0x04, 0x6a, 0xfd, 0x1c, 0x03],
                    [0x20, 0x00, 0x41], s32leb(50), [0x6a]
                ])),
                // sideEffect(): mem[0] = 77; return (1, v128(0))
                encodeBody([], flatten([
                    [0x41, 0x00, 0x41], s32leb(77), [0x36, 0x02, 0x00],
                    [0x41, 0x01],
                    v128ConstI32(1, 2, 3, 4)
                ]))
            ]))
        ]);
        var producer = new WebAssembly.Instance(new WebAssembly.Module(producerBytes));

        // Direct JS call to exported multi-value with v128 throws TypeError without running side effects
        assertThrows(function () { producer.exports.makeMulti(5); }, TypeError, "JS call exported ()->(v128,i32)");
        assertThrows(function () { producer.exports.sideEffect(); }, TypeError, "JS call exported ()->(i32,v128)");
        assertEq(new Uint8Array(producer.exports.mem.buffer)[0], 0, "exported (i32,v128) must throw before body");

        // Consumer module importing makeVec & makeMulti, testing:
        //   - direct call to imported v128-returning function
        //   - return_call to imported v128-returning function (via helper)
        //   - direct call to imported (v128, i32) function
        //   - internal multi-value call & return_call returning (i32, v128, i64, v128)
        var consumerBytes = makeModule([
            section(1, vec([
                funcType([T_I32], [T_V128]),                 // type 0
                funcType([T_I32], [T_V128, T_I32]),          // type 1
                funcType([T_I32], [T_I32]),                  // type 2
                funcType([T_I32], [T_I32, T_V128, T_I64, T_V128]) // type 3
            ])),
            section(2, vec([
                flatten([strBytes("m"), strBytes("makeVec"), [0x00], u32leb(0)]),   // func 0
                flatten([strBytes("m"), strBytes("makeMulti"), [0x00], u32leb(1)])  // func 1
            ])),
            section(3, vec([
                u32leb(2), // func 2: callImpVec
                u32leb(0), // func 3: tailImpVec (return_call 0)
                u32leb(2), // func 4: callTailImpVec
                u32leb(2), // func 5: callImpMulti
                u32leb(3), // func 6: localMultiLeaf
                u32leb(3), // func 7: localMultiTail (return_call 6)
                u32leb(2)  // func 8: callLocalMultiTail
            ])),
            section(7, vec([
                flatten([strBytes("callImpVec"), [0x00], u32leb(2)]),
                flatten([strBytes("callTailImpVec"), [0x00], u32leb(4)]),
                flatten([strBytes("callImpMulti"), [0x00], u32leb(5)]),
                flatten([strBytes("callLocalMultiTail"), [0x00], u32leb(8)])
            ])),
            section(10, vec([
                // func 2: callImpVec(x) -> lane0 + lane1 + lane2 + lane3
                encodeBody([[1, T_V128]], flatten([
                    [0x20, 0x00, 0x10, 0x00, 0x22, 0x01], i32x4Extract(0),
                    [0x20, 0x01], i32x4Extract(1), [0x6a],
                    [0x20, 0x01], i32x4Extract(2), [0x6a],
                    [0x20, 0x01], i32x4Extract(3), [0x6a]
                ])),
                // func 3: tailImpVec(x) -> return_call 0
                encodeBody([], [0x20, 0x00, 0x12, 0x00]),
                // func 4: callTailImpVec(x) -> call 3 -> extract lane 0 + lane 3
                encodeBody([[1, T_V128]], flatten([
                    [0x20, 0x00, 0x10, 0x03, 0x22, 0x01], i32x4Extract(0),
                    [0x20, 0x01], i32x4Extract(3), [0x6a]
                ])),
                // func 5: callImpMulti(x) -> call 1 -> (v128, i32) -> sum all 4 lanes + i32
                encodeBody([[1, T_V128], [1, T_I32]], flatten([
                    [0x20, 0x00, 0x10, 0x01],
                    [0x21, 0x02], // i32
                    [0x21, 0x01], // v128
                    [0x20, 0x01], i32x4Extract(0),
                    [0x20, 0x01], i32x4Extract(1), [0x6a],
                    [0x20, 0x01], i32x4Extract(2), [0x6a],
                    [0x20, 0x01], i32x4Extract(3), [0x6a],
                    [0x20, 0x02], [0x6a]
                ])),
                // func 6: localMultiLeaf(x) -> (x+10, v128(1,2,3,4), i64(1000), v128(10,20,30,40))
                encodeBody([], flatten([
                    [0x20, 0x00, 0x41, 0x0a, 0x6a],
                    v128ConstI32(1, 2, 3, 4),
                    [0x42], s64leb(1000),
                    v128ConstI32(10, 20, 30, 40)
                ])),
                // func 7: localMultiTail(x) -> return_call 6
                encodeBody([], [0x20, 0x00, 0x12, 0x06]),
                // func 8: callLocalMultiTail(x) -> call 7 -> sum all slots including both high/low v128 halves
                encodeBody([[1, T_I32], [2, T_V128], [1, T_I64]], flatten([
                    [0x20, 0x00, 0x10, 0x07],
                    [0x21, 0x03], // v2
                    [0x21, 0x04], // i64
                    [0x21, 0x02], // v1
                    [0x21, 0x01], // i32
                    [0x20, 0x01],
                    [0x20, 0x02], i32x4Extract(0), [0x6a],
                    [0x20, 0x02], i32x4Extract(3), [0x6a],
                    [0x20, 0x04, 0xa7], [0x6a], // i32.wrap_i64
                    [0x20, 0x03], i32x4Extract(0), [0x6a],
                    [0x20, 0x03], i32x4Extract(2), [0x6a],
                    [0x20, 0x03], i32x4Extract(3), [0x6a]
                ]))
            ]))
        ]);
        var consumerMod = new WebAssembly.Module(consumerBytes);

        // WASM-to-WASM linking must succeed and preserve all 128 bits
        var linked = new WebAssembly.Instance(consumerMod, { m: producer.exports });
        for (var i = 0; i < 50; ++i) {
            assertEq(linked.exports.callImpVec(i), i + 22 + 33 + (i + 100), "WASM->WASM imported v128 return");
            assertEq(linked.exports.callTailImpVec(i), i + (i + 100), "WASM->WASM tail-call imported v128 return");
            assertEq(linked.exports.callImpMulti(i), (i + 1) + (i + 2) + (i + 3) + (i + 4) + (i + 50), "WASM->WASM imported (v128, i32) return");
            assertEq(linked.exports.callLocalMultiTail(i), (i + 10) + 1 + 4 + 1000 + 10 + 30 + 40, "internal multi-value tail call (i32, v128, i64, v128)");
        }

        // JS import returning v128 or (v128, i32) must link, and throw TypeError at runtime WITHOUT invoking JS
        var jsCalled = false;
        var jsLinked = new WebAssembly.Instance(consumerMod, {
            m: {
                makeVec: function () { jsCalled = true; return 0; },
                makeMulti: function () { jsCalled = true; return [0, 0]; }
            }
        });
        assertThrows(function () { jsLinked.exports.callImpVec(1); }, TypeError, "JS import returning v128 throws TypeError");
        assertEq(jsCalled, false, "JS import returning v128 must not invoke JS callback");
        assertThrows(function () { jsLinked.exports.callTailImpVec(1); }, TypeError, "JS import tail-call returning v128 throws TypeError");
        assertEq(jsCalled, false, "JS import tail-call returning v128 must not invoke JS callback");
        assertThrows(function () { jsLinked.exports.callImpMulti(1); }, TypeError, "JS import returning (v128, i32) throws TypeError");
        assertEq(jsCalled, false, "JS import returning (v128, i32) must not invoke JS callback");
    }

    // -------------------------------------------------------------------------
    // 5. P1 #7: Bulk-memory active element/data OOB RuntimeError & ordering
    // -------------------------------------------------------------------------
    function testBulkMemoryActiveOOBOrdering() {
        // Test A: active elem 0 in-bounds, active elem 1 OOB, active data 0 in-bounds.
        // Per WASM 2.0 section 4.5.3: elements run BEFORE data; elem 1 traps RuntimeError;
        // elem 0 write is retained; data 0 write does NOT happen!
        var tblA = new WebAssembly.Table({ element: "anyfunc", initial: 2 });
        var memA = new WebAssembly.Memory({ initial: 1 });
        var modA = makeModule([
            section(1, vec([funcType([], [T_I32])])),
            section(2, vec([
                flatten([strBytes("e"), strBytes("t"), [0x01, T_FUNCREF, 0x00], u32leb(2)]),
                flatten([strBytes("e"), strBytes("m"), [0x02, 0x00], u32leb(1)])
            ])),
            section(3, vec([u32leb(0)])),
            section(9, vec([
                // elem 0: active table 0, offset 0, [func 0]
                flatten([[0x00, 0x41, 0x00, 0x0b], vec([u32leb(0)])]),
                // elem 1: active table 0, offset 5 (OOB!), [func 0]
                flatten([[0x00, 0x41, 0x05, 0x0b], vec([u32leb(0)])])
            ])),
            section(10, vec([encodeBody([], [0x41, 0x2a])])),
            section(11, vec([
                // data 0: active mem 0, offset 0, [0x5a]
                flatten([[0x00, 0x41, 0x00, 0x0b], u32leb(1), [0x5a]])
            ]))
        ]);
        assertThrows(function () {
            new WebAssembly.Instance(new WebAssembly.Module(modA), { e: { t: tblA, m: memA } });
        }, WebAssembly.RuntimeError, "active elem OOB throws RuntimeError");
        assert(tblA.get(0) !== null, "prior in-bounds elem write must be retained after OOB elem trap");
        assertEq(tblA.get(0)(), 42, "retained elem func returns 42");
        assertEq(new Uint8Array(memA.buffer)[0], 0, "data segment must NOT run when earlier elem segment trapped");

        // Test B: active elem 0 in-bounds, active data 0 in-bounds (0x5a), active data 1 OOB.
        // Traps RuntimeError; BOTH elem 0 and data 0 writes are retained!
        var tblB = new WebAssembly.Table({ element: "anyfunc", initial: 2 });
        var memB = new WebAssembly.Memory({ initial: 1 });
        var modB = makeModule([
            section(1, vec([funcType([], [T_I32])])),
            section(2, vec([
                flatten([strBytes("e"), strBytes("t"), [0x01, T_FUNCREF, 0x00], u32leb(2)]),
                flatten([strBytes("e"), strBytes("m"), [0x02, 0x00], u32leb(1)])
            ])),
            section(3, vec([u32leb(0)])),
            section(9, vec([
                flatten([[0x00, 0x41, 0x00, 0x0b], vec([u32leb(0)])])
            ])),
            section(10, vec([encodeBody([], flatten([[0x41], s32leb(99)]))])),
            section(11, vec([
                flatten([[0x00, 0x41, 0x00, 0x0b], u32leb(1), [0x5a]]),
                flatten([[0x00, 0x41], s32leb(65536), [0x0b], u32leb(1), [0x77]])
            ]))
        ]);
        assertThrows(function () {
            new WebAssembly.Instance(new WebAssembly.Module(modB), { e: { t: tblB, m: memB } });
        }, WebAssembly.RuntimeError, "active data OOB throws RuntimeError");
        assert(tblB.get(0) !== null, "elem write retained when later data segment traps");
        assertEq(tblB.get(0)(), 99, "retained elem func returns 99");
        assertEq(new Uint8Array(memB.buffer)[0], 0x5a, "prior in-bounds data write retained when later data traps");

        // Test C: 0-length active element & data OOB vs exact end
        var modZeroElemOob = makeModule([
            section(4, vec([[T_FUNCREF, 0x00, 0x01]])),
            section(9, vec([[0x00, 0x41, 0x02, 0x0b, 0x00]])) // offset=2 > len=1, 0 elems
        ]);
        assertThrows(function () {
            new WebAssembly.Instance(new WebAssembly.Module(modZeroElemOob));
        }, WebAssembly.RuntimeError, "0-len active elem at offset > len traps");

        var modZeroElemEnd = makeModule([
            section(4, vec([[T_FUNCREF, 0x00, 0x01]])),
            section(9, vec([[0x00, 0x41, 0x01, 0x0b, 0x00]])) // offset=1 == len=1, 0 elems
        ]);
        new WebAssembly.Instance(new WebAssembly.Module(modZeroElemEnd));

        var modZeroDataOob = makeModule([
            section(5, vec([[0x00, 0x01]])),
            section(11, vec([flatten([[0x00, 0x41], s32leb(65537), [0x0b, 0x00]])]))
        ]);
        assertThrows(function () {
            new WebAssembly.Instance(new WebAssembly.Module(modZeroDataOob));
        }, WebAssembly.RuntimeError, "0-len active data at offset > byteLength traps");
    }

    // -------------------------------------------------------------------------
    // 6. P1 #8: Table maximum <= UINT32_MAX & unbounded import LinkError
    // -------------------------------------------------------------------------
    function testTableLimitsAndLinking() {
        var tBigMax = new WebAssembly.Table({ element: "anyfunc", initial: 0, maximum: 0xFFFFFFFF });
        assertEq(tBigMax.length, 0, "Table maximum=0xFFFFFFFF initial length");
        assertEq(tBigMax.grow(1), 0, "Table maximum=0xFFFFFFFF grow(1)");
        assertEq(tBigMax.length, 1, "Table maximum=0xFFFFFFFF post-grow length");

        // Module with (table 0 4294967295 funcref) must compile & instantiate
        var modBigTable = makeModule([
            section(4, vec([flatten([[T_FUNCREF, 0x01], u32leb(0), u32leb(0xFFFFFFFF)])]))
        ]);
        new WebAssembly.Instance(new WebAssembly.Module(modBigTable));

        // Module importing (table 1 10000000 funcref)
        var modImportBounded = makeModule([
            section(2, vec([
                flatten([strBytes("e"), strBytes("t"), [0x01, T_FUNCREF, 0x01], u32leb(1), u32leb(10000000)])
            ]))
        ]);
        var modBounded = new WebAssembly.Module(modImportBounded);

        // Unbounded JS Table imported into bounded import (max=10000000) MUST throw LinkError
        var tUnbounded = new WebAssembly.Table({ element: "anyfunc", initial: 1 });
        assertThrows(function () {
            new WebAssembly.Instance(modBounded, { e: { t: tUnbounded } });
        }, WebAssembly.LinkError, "unbounded table into bounded (max=10000000) import throws LinkError");

        // Bounded JS Table with max=10000000 fits bounded import (max=10000000)
        var tExact = new WebAssembly.Table({ element: "anyfunc", initial: 1, maximum: 10000000 });
        new WebAssembly.Instance(modBounded, { e: { t: tExact } });

        // Bounded JS Table with max=10000001 exceeds bounded import (max=10000000) -> LinkError
        var tTooBig = new WebAssembly.Table({ element: "anyfunc", initial: 1, maximum: 10000001 });
        assertThrows(function () {
            new WebAssembly.Instance(modBounded, { e: { t: tTooBig } });
        }, WebAssembly.LinkError, "table max=10000001 into import max=10000000 throws LinkError");

        // Bounded JS Table fits unbounded import (table 1 funcref)
        var modImportUnbounded = makeModule([
            section(2, vec([
                flatten([strBytes("e"), strBytes("t"), [0x01, T_FUNCREF, 0x00], u32leb(1)])
            ]))
        ]);
        new WebAssembly.Instance(new WebAssembly.Module(modImportUnbounded), { e: { t: tExact } });
        new WebAssembly.Instance(new WebAssembly.Module(modImportUnbounded), { e: { t: tUnbounded } });
    }

    // -------------------------------------------------------------------------
    // 7. P1 #13: 20-byte element DoS & truncated section pre-allocation guards
    // -------------------------------------------------------------------------
    function testBinaryReaderDoSGuards() {
        // 20-byte module: elem section flags=5, funcref, numElem=10000000, 1 ref.null func; end
        var dosElemExpr = makeModule([
            section(9, flatten([[0x01, 0x05, T_FUNCREF], u32leb(10000000), [0xd0, T_FUNCREF, 0x0b]]))
        ]);
        assertThrows(function () {
            new WebAssembly.Module(dosElemExpr);
        }, WebAssembly.CompileError, "20-byte elem expr DoS throws CompileError");

        // flags=0 numElem=10000000 truncated
        var dosElemIdx = makeModule([
            section(4, vec([[T_FUNCREF, 0x00, 0x01]])),
            section(9, flatten([[0x01, 0x00, 0x41, 0x00, 0x0b], u32leb(10000000), [0x00]]))
        ]);
        assertThrows(function () {
            new WebAssembly.Module(dosElemIdx);
        }, WebAssembly.CompileError, "truncated elem idx DoS throws CompileError");

        // Truncated type section declaring 1,000,000 types
        var dosTypes = makeModule([
            section(1, flatten([u32leb(1000000), [0x60, 0x00, 0x00]]))
        ]);
        assertThrows(function () {
            new WebAssembly.Module(dosTypes);
        }, WebAssembly.CompileError, "truncated type section throws CompileError");

        // Truncated export section declaring 100,000 exports
        var dosExports = makeModule([
            section(7, flatten([u32leb(100000), [0x01, 0x61, 0x00, 0x00]]))
        ]);
        assertThrows(function () {
            new WebAssembly.Module(dosExports);
        }, WebAssembly.CompileError, "truncated export section throws CompileError");

        // Truncated br_table declaring 65,000 targets
        var dosBrTable = makeModule([
            section(1, vec([funcType([], [])])),
            section(3, vec([u32leb(0)])),
            section(10, vec([
                encodeBody([], flatten([[0x41, 0x00, 0x0e], u32leb(65000), [0x00]]))
            ]))
        ]);
        assertThrows(function () {
            new WebAssembly.Module(dosBrTable);
        }, WebAssembly.CompileError, "truncated br_table throws CompileError");
    }

    // -------------------------------------------------------------------------
    // 8. WASM P2s: grown Memory import & immutable v128 global LinkError
    // -------------------------------------------------------------------------
    function testWasmP2s() {
        // Grown Memory import (initial=0, grown to 1) satisfies (memory 1)
        var mem = new WebAssembly.Memory({ initial: 0, maximum: 2 });
        assertEq(mem.grow(1), 0, "grow 0->1 returns 0");
        var modImportMem1 = makeModule([
            section(1, vec([funcType([], [T_I32])])),
            section(2, vec([flatten([strBytes("e"), strBytes("m"), [0x02, 0x00], u32leb(1)])])),
            section(3, vec([u32leb(0)])),
            section(7, vec([flatten([strBytes("sz"), [0x00], u32leb(0)])])),
            section(10, vec([encodeBody([], [0x3f, 0x00])]))
        ]);
        var instMem = new WebAssembly.Instance(new WebAssembly.Module(modImportMem1), { e: { m: mem } });
        assertEq(instMem.exports.sz(), 1, "grown memory import reports size 1");

        // Importing non-WebAssembly.Global JS value for immutable v128 global throws LinkError
        var modImpV128Global = makeModule([
            section(2, vec([flatten([strBytes("e"), strBytes("g"), [0x03, T_V128, 0x00]])]))
        ]);
        var modG = new WebAssembly.Module(modImpV128Global);
        assertThrows(function () {
            new WebAssembly.Instance(modG, { e: { g: 0 } });
        }, WebAssembly.LinkError, "raw number for immutable v128 global throws LinkError");
        assertThrows(function () {
            new WebAssembly.Instance(modG, { e: { g: {} } });
        }, WebAssembly.LinkError, "plain object for immutable v128 global throws LinkError");
    }

    // -------------------------------------------------------------------------
    // 9. br_if / br_table to (loop (param ...)) must not clobber live params
    // -------------------------------------------------------------------------
    function testBranchToLoopParams() {
        // (func (export "f") (param i32) (result i32)
        //   (i32.const 10)
        //   (loop (param i32) (result i32)
        //     (i32.const 99)
        //     (local.get 0)
        //     (br_if 0)
        //     (drop)))
        var modBrIf = makeModule([
            section(1, vec([funcType([T_I32], [T_I32])])),
            section(3, vec([u32leb(0)])),
            section(7, vec([flatten([strBytes("f"), [0x00], u32leb(0)])])),
            section(10, vec([encodeBody([], [
                0x41, 0x0a,
                0x03, 0x00,
                0x41, 0xe3, 0x00,
                0x20, 0x00,
                0x0d, 0x00,
                0x1a,
                0x0b
            ])]))
        ]);
        var instBrIf = new WebAssembly.Instance(new WebAssembly.Module(modBrIf));
        assertEq(instBrIf.exports.f(0), 10, "br_if not-taken must preserve loop param");

        // (func (export "g") (param i32) (result i32 i32)
        //   (block $B (result i32 i32)
        //     (i32.const 10)
        //     (i32.const 20)
        //     (loop $L (param i32 i32) (result i32 i32)
        //       (i32.const 99)
        //       (local.get 0)
        //       (br_table $L $B))))
        var modBrTable = makeModule([
            section(1, vec([
                funcType([T_I32], [T_I32, T_I32]),
                funcType([], [T_I32, T_I32]),
                funcType([T_I32, T_I32], [T_I32, T_I32])
            ])),
            section(3, vec([u32leb(0)])),
            section(7, vec([flatten([strBytes("g"), [0x00], u32leb(0)])])),
            section(10, vec([encodeBody([], [
                0x02, 0x01,       // block (type 1: [] -> [i32, i32])
                0x41, 0x0a,       // i32.const 10
                0x41, 0x14,       // i32.const 20
                0x03, 0x02,       // loop (type 2: [i32, i32] -> [i32, i32])
                0x41, 0xe3, 0x00, // i32.const 99
                0x20, 0x00,       // local.get 0
                0x0e, 0x01, 0x00, 0x01, // br_table [0 ($L)] default 1 ($B)
                0x0b,             // end loop
                0x0b              // end block
            ])]))
        ]);
        var instBrTable = new WebAssembly.Instance(new WebAssembly.Module(modBrTable));
        var res = instBrTable.exports.g(1);
        assertEq(res[0], 20, "br_table to outer block must preserve yieldValue[0]");
        assertEq(res[1], 99, "br_table to outer block must preserve yieldValue[1]");
    }

    testV128MemargOffsetOOB();
    testV128OffsetHoisting();
    testF32x4MinMaxNaN();
    testV128ImportAndMultiValue();
    testBulkMemoryActiveOOBOrdering();
    testTableLimitsAndLinking();
    testBinaryReaderDoSGuards();
    testWasmP2s();
    testBranchToLoopParams();

    log("PASS");
})();
