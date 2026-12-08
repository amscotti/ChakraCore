//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

WScript.LoadScriptFile("..\\UnitTestFramework\\UnitTestFramework.js");

// %TypedArray%.prototype.set with a typed-array source of another element
// kind converts the raw elements instead of boxing each one. This file checks
// every source and destination kind, with hostile values, against a reference
// copy, byte for byte. The reference is the per-element copy
// (dst[offset + i] = src[i]) for the kinds that convert element by element,
// and a bitwise copy for the pairs set() already copies with memmove.

var kinds = [Int8Array, Uint8Array, Uint8ClampedArray, Int16Array, Uint16Array, Int32Array, Uint32Array,
    Float32Array, Float64Array, Float16Array, BigInt64Array, BigUint64Array];
var isFloat = [false, false, false, false, false, false, false, true, true, true, false, false];
var isBigInt = [false, false, false, false, false, false, false, false, false, false, true, true];

var s0 = 0x9E3779B9 >>> 0, s1 = 0x85EBCA6B >>> 0;
function rnd32() {
    var t = (s0 ^ (s0 << 11)) >>> 0;
    s0 = s1;
    s1 = (s1 ^ (s1 >>> 19) ^ (t ^ (t >>> 8))) >>> 0;
    return s1 >>> 0;
}

var floatSpecials = [0, -0, 1.5, 2.5, 0.5, 254.5, 127.5, 128.5, 65535.5, 2147483647.5, 2147483648, 4294967295,
    4294967296, 9007199254740991, 1e300, -1e300, Infinity, -Infinity, NaN, 5e-324, 1.1754943508222875e-38,
    65504, 65520, 0.1, 1 / 3, -2147483648.5, -4294967296.5];
var intSpecials = [-1, 0, 1, 127, 128, 255, 256, 32767, 32768, 65535, 65536, 2147483647, 2147483648,
    4294967295, 4294967296, -2147483648, -2147483649, -4294967296];
var bigSpecials = [0n, 1n, -1n, 9223372036854775807n, -9223372036854775808n, 18446744073709551615n,
    -18446744073709551616n];

// Random bit patterns written through raw views: NaNs with arbitrary payloads
// (quiet and signaling), infinities, -0 and subnormals are all present.
function makeSource(c, n) {
    var ta = new kinds[c](n);
    var i;
    switch (c) {
        case 0: case 1: case 2:
            var u8 = new Uint8Array(ta.buffer, ta.byteOffset, n); for (i = 0; i < n; i++) u8[i] = rnd32(); break;
        case 3: case 4: case 9:
            var u16 = new Uint16Array(ta.buffer, ta.byteOffset, n); for (i = 0; i < n; i++) u16[i] = rnd32(); break;
        case 5: case 6: case 7:
            var u32 = new Uint32Array(ta.buffer, ta.byteOffset, n); for (i = 0; i < n; i++) u32[i] = rnd32(); break;
        case 8:
            u32 = new Uint32Array(ta.buffer, ta.byteOffset, n * 2); for (i = 0; i < n * 2; i++) u32[i] = rnd32(); break;
        default:
            for (i = 0; i < n; i++) ta[i] = (BigInt(rnd32()) << 32n) | BigInt(rnd32());
    }
    var special = isBigInt[c] ? bigSpecials : (isFloat[c] ? floatSpecials : intSpecials);
    for (i = 0; i < special.length && i < n; i++) { ta[i] = special[i]; }
    return ta;
}

// The pairs set() copies bitwise: the same kind, or integer kinds of the same
// element size (except Int8 into Uint8Clamped, which clamps negatives).
function isBitwiseCopy(sc, dc) {
    if (sc === dc) { return true; }
    if (isFloat[sc] || isFloat[dc] || isBigInt[sc] || isBigInt[dc]) { return false; }
    return kinds[sc].BYTES_PER_ELEMENT === kinds[dc].BYTES_PER_ELEMENT && !(sc === 0 && dc === 2);
}

function hex(bytes, from, to) {
    var s = "";
    for (var i = from; i < to && i < bytes.length; i++) { s += (bytes[i] < 16 ? "0" : "") + bytes[i].toString(16) + " "; }
    return s;
}

// 'got' is filled through set(); 'want' through the reference copy. Both
// start as the same sentinel pattern so untouched bytes are detectable. The
// buffers must end up identical, or both operations must throw a TypeError
// (a BigInt kind with a number kind) without touching anything.
function compare(src, dc, got, want, offset, bitwise, label) {
    var n = src.length;
    new Uint8Array(got.buffer).fill(0xAB);
    new Uint8Array(want.buffer).fill(0xAB);
    var gotError = null, wantError = null, i;
    try { got.set(src, offset); } catch (e) { gotError = e; }
    try {
        if (bitwise) {
            new Uint8Array(want.buffer, want.byteOffset + offset * kinds[dc].BYTES_PER_ELEMENT, n * kinds[dc].BYTES_PER_ELEMENT)
                .set(new Uint8Array(src.buffer, src.byteOffset, n * kinds[dc].BYTES_PER_ELEMENT));
        } else {
            for (i = 0; i < n; i++) { want[offset + i] = src[i]; }
        }
    } catch (e) { wantError = e; }

    var a = new Uint8Array(got.buffer), b = new Uint8Array(want.buffer);
    if (gotError || wantError) {
        assert.isTrue(gotError !== null && wantError !== null, label + ": set threw " + gotError + " but the reference copy did not (or vice versa)");
        assert.isTrue(gotError instanceof TypeError && wantError instanceof TypeError, label + ": expected TypeError, got " + gotError + " / " + wantError);
        for (i = 0; i < b.length; i++) { assert.areEqual(0xAB, b[i], label + ": reference copy touched byte " + i + " before throwing"); }
        for (i = 0; i < a.length; i++) { assert.areEqual(0xAB, a[i], label + ": set touched byte " + i + " before throwing"); }
        return;
    }
    for (i = 0; i < a.length; i++) {
        if (a[i] !== b[i]) {
            assert.fail(label + ": byte " + i + " differs (element " + ((i - got.byteOffset) / kinds[dc].BYTES_PER_ELEMENT - offset) +
                "): set wrote ..." + hex(a, i - 8, i + 9) + "... reference wrote ..." + hex(b, i - 8, i + 9));
        }
    }
}

function checkPair(sc, dc, n, offset) {
    var src = makeSource(sc, n);
    var got = new kinds[dc](n + offset + 2), want = new kinds[dc](n + offset + 2);
    compare(src, dc, got, want, offset, isBitwiseCopy(sc, dc), kinds[sc].name + " -> " + kinds[dc].name + " n=" + n + " offset=" + offset);
}

var tests = [
    {
        name: "set from every typed-array kind into every kind matches the reference copy, byte for byte",
        body: function () {
            var lengths = [0, 1, 2, 7, 33, 333], offsets = [0, 1, 3];
            for (var sc = 0; sc < kinds.length; sc++) {
                for (var dc = 0; dc < kinds.length; dc++) {
                    for (var t = 0; t < lengths.length; t++) {
                        checkPair(sc, dc, lengths[t], offsets[(sc + dc + t) % offsets.length]);
                    }
                }
            }
        }
    },
    {
        name: "large cross-kind copies",
        body: function () {
            // 16383 elements span several pages of every kind; the reference copy runs
            // one element at a time, so this size keeps the debug build under the suite timeout.
            var pairs = [[5, 8], [8, 6], [7, 9], [1, 5], [6, 0], [9, 7], [8, 1], [4, 8], [3, 6], [7, 8], [8, 7], [0, 2], [2, 4]];
            for (var p = 0; p < pairs.length; p++) {
                checkPair(pairs[p][0], pairs[p][1], 16383, 5);
            }
        }
    },
    {
        name: "source and destination views over the same buffer",
        body: function () {
            for (var sc = 0; sc < kinds.length; sc++) {
                for (var dc = 0; dc < kinds.length; dc++) {
                    var n = 40, sb = kinds[sc].BYTES_PER_ELEMENT, db = kinds[dc].BYTES_PER_ELEMENT;
                    var src = makeSource(sc, n);
                    var buffer = new ArrayBuffer(n * sb + 16 + (n + 1) * db);
                    new Uint8Array(buffer, 0, n * sb).set(new Uint8Array(src.buffer, src.byteOffset, n * sb));
                    var view = new kinds[sc](buffer, 0, n);
                    var got = new kinds[dc](buffer, n * sb + 16, n + 1), want = new kinds[dc](n + 1);
                    var gotError = null, wantError = null, i;
                    new Uint8Array(got.buffer, got.byteOffset, got.byteLength).fill(0xAB);
                    new Uint8Array(want.buffer).fill(0xAB);
                    try { got.set(view, 1); } catch (e) { gotError = e; }
                    try {
                        if (isBitwiseCopy(sc, dc)) {
                            new Uint8Array(want.buffer, want.byteOffset + db, n * db).set(new Uint8Array(buffer, 0, n * db));
                        } else {
                            for (i = 0; i < n; i++) { want[1 + i] = view[i]; }
                        }
                    } catch (e) { wantError = e; }
                    var label = "same buffer " + kinds[sc].name + " -> " + kinds[dc].name;
                    if (gotError || wantError) {
                        assert.isTrue(gotError instanceof TypeError && wantError instanceof TypeError, label + ": both throw TypeError");
                        continue;
                    }
                    var a = new Uint8Array(got.buffer, got.byteOffset, got.byteLength), b = new Uint8Array(want.buffer);
                    // Skip the first element of both: 'want' has no leading sentinel element.
                    for (i = db; i < b.length; i++) { assert.areEqual(b[i], a[i], label + " byte " + i); }
                    var gap = new Uint8Array(buffer, n * sb, 16);
                    for (i = 0; i < 16; i++) { assert.areEqual(0, gap[i], label + " gap byte " + i); }
                }
            }
        }
    },
    {
        name: "NaN elements are stored as the canonical quiet NaN of the same sign, like the per-element copy",
        body: function () {
            function bytesOf(ta) { return hex(new Uint8Array(ta.buffer, ta.byteOffset, ta.byteLength), 0, ta.byteLength); }
            function checkFloatDest(dc, src) {
                var got = new kinds[dc](1), want = new kinds[dc](1);
                got.set(src); want[0] = src[0];
                assert.areEqual(bytesOf(want), bytesOf(got), "NaN " + src.constructor.name + " -> " + kinds[dc].name);
                return bytesOf(got);
            }
            // Quiet NaNs with payloads, a negative quiet NaN and two signaling NaNs.
            var payloads32 = [[1, 0, 192, 127], [255, 255, 191, 127], [0, 0, 254, 255], [1, 0, 128, 127], [0, 0, 129, 127]];
            for (var i = 0; i < payloads32.length; i++) {
                var f32 = new Float32Array(1); new Uint8Array(f32.buffer).set(payloads32[i]);
                assert.isTrue(Number.isNaN(f32[0]), "pattern " + i + " is a NaN");
                var negative = payloads32[i][3] === 255;
                assert.areEqual(negative ? "00 00 00 00 00 00 f8 ff " : "00 00 00 00 00 00 f8 7f ", checkFloatDest(8, f32), "float32 NaN " + i + " -> float64");
                var copied32 = new Float32Array(1); copied32.set(f32);
                assert.areEqual(bytesOf(f32), bytesOf(copied32), "float32 -> float32 memmove keeps the NaN bits");
                // Float16::ToBits maps every NaN to the quiet NaN pattern with the same sign.
                assert.areEqual(negative ? "00 fe " : "00 7e ", checkFloatDest(9, f32), "float32 NaN " + i + " -> float16");
                var i32 = new Int32Array(1); i32.set(f32); assert.areEqual(0, i32[0], "NaN -> Int32 is 0");
                var u8c = new Uint8ClampedArray(1); u8c.set(f32); assert.areEqual(0, u8c[0], "NaN -> Uint8Clamped is 0");
            }
            for (i = 0; i < 64; i++) {
                var f64 = new Float64Array(1);
                new Uint32Array(f64.buffer).set([rnd32(), 0x7ff00000 | (1 + (rnd32() & 0xffffe)) | (i & 1 ? 0x80000000 : 0)]);
                assert.isTrue(Number.isNaN(f64[0]), "random NaN is NaN");
                checkFloatDest(7, f64); checkFloatDest(9, f64);
                // The same kind is a memmove and must stay bit-exact.
                var copied = new Float64Array(1); copied.set(f64);
                assert.areEqual(bytesOf(f64), bytesOf(copied), "float64 -> float64 memmove keeps the NaN bits");
            }
            // Float16 NaN patterns (sign and payload bits) into the other float kinds; same kind stays bit-exact.
            for (i = 0; i < 64; i++) {
                var f16 = new Float16Array(1); new Uint16Array(f16.buffer)[0] = 0x7c01 | (rnd32() & 0x3fe) | (i & 1 ? 0x8000 : 0);
                assert.isTrue(Number.isNaN(f16[0]), "random half NaN is NaN");
                checkFloatDest(7, f16); checkFloatDest(8, f16);
                var copied16 = new Float16Array(1); copied16.set(f16);
                assert.areEqual(bytesOf(f16), bytesOf(copied16), "float16 -> float16 memmove keeps the NaN bits");
            }
        }
    },
    {
        name: "negative zero, infinities and out-of-range values convert element by element",
        body: function () {
            var f64 = new Float64Array([-0, 0, Infinity, -Infinity, 1.5, 2.5, -1.5, -2.5, 254.5, 127.5, 300, -300, 1e300, 2147483648, 4294967296, -2147483649]);
            var expected = {
                Int8Array: [0, 0, 0, 0, 1, 2, -1, -2, -2, 127, 44, -44, 0, 0, 0, -1],
                Uint8Array: [0, 0, 0, 0, 1, 2, 255, 254, 254, 127, 44, 212, 0, 0, 0, 255],
                Uint8ClampedArray: [0, 0, 255, 0, 2, 2, 0, 0, 254, 128, 255, 0, 255, 255, 255, 0],
                Int16Array: [0, 0, 0, 0, 1, 2, -1, -2, 254, 127, 300, -300, 0, 0, 0, -1],
                Uint16Array: [0, 0, 0, 0, 1, 2, 65535, 65534, 254, 127, 300, 65236, 0, 0, 0, 65535],
                Int32Array: [0, 0, 0, 0, 1, 2, -1, -2, 254, 127, 300, -300, 0, -2147483648, 0, 2147483647],
                Uint32Array: [0, 0, 0, 0, 1, 2, 4294967295, 4294967294, 254, 127, 300, 4294966996, 0, 2147483648, 0, 2147483647]
            };
            var ctors = { Int8Array: Int8Array, Uint8Array: Uint8Array, Uint8ClampedArray: Uint8ClampedArray, Int16Array: Int16Array,
                Uint16Array: Uint16Array, Int32Array: Int32Array, Uint32Array: Uint32Array };
            for (var name in expected) {
                var dst = new ctors[name](f64.length); dst.set(f64);
                assert.areEqual(expected[name].join(","), Array.prototype.join.call(dst, ","), "Float64Array -> " + name);
            }
            var f32 = new Float32Array(1); f32.set(f64.subarray(0, 1)); assert.areEqual(-Infinity, 1 / f32[0], "-0 survives Float64 -> Float32");
            var f16 = new Float16Array(1); f16.set(f64.subarray(0, 1)); assert.areEqual(-Infinity, 1 / f16[0], "-0 survives Float64 -> Float16");
            var back = new Float64Array(1); back.set(f16); assert.areEqual(-Infinity, 1 / back[0], "-0 survives Float16 -> Float64");
            var f16two = new Float16Array(2); f16two.set(f64.subarray(4, 6));
            assert.areEqual("1.5,2.5", Array.prototype.join.call(f16two, ","), "Float64 -> Float16 values");
            var i8 = new Int8Array([-1, 128, 300, 5]), u8c = new Uint8ClampedArray(4);
            u8c.set(i8); assert.areEqual("0,0,44,5", Array.prototype.join.call(u8c, ","), "Int8 -> Uint8Clamped clamps negatives (128 is -128 as Int8)");
            var u32 = new Uint32Array([4294967295, 2147483648, 7]), i32 = new Int32Array(3);
            i32.set(u32); assert.areEqual("-1,-2147483648,7", Array.prototype.join.call(i32, ","), "Uint32 -> Int32 wraps");
            var u8 = new Uint8Array(3); u8.set(u32); assert.areEqual("255,0,7", Array.prototype.join.call(u8, ","), "Uint32 -> Uint8 wraps");
            // A float source into integer kinds truncates toward zero; no rounding.
            var f = new Float64Array([1.9, -1.9, 254.9, -0.9]), t = new Int8Array(4); t.set(f);
            assert.areEqual("1,-1,-2,0", Array.prototype.join.call(t, ","), "Float64 -> Int8 truncates");
        }
    },
    {
        name: "resizable buffers, offsets, and the errors set must still raise",
        body: function () {
            // Length-tracking source and destination views on resizable buffers.
            var rab1 = new ArrayBuffer(16, { maxByteLength: 64 }), src = new Int32Array(rab1), i;
            for (i = 0; i < 4; i++) { src[i] = i * 1000 + 7; }
            var rab2 = new ArrayBuffer(32, { maxByteLength: 256 }), dst = new Float64Array(rab2);
            dst.set(src, 0);
            assert.areEqual("7,1007,2007,3007", Array.prototype.join.call(dst, ","), "length-tracking Int32 -> length-tracking Float64");
            rab1.resize(64); for (i = 4; i < 16; i++) { src[i] = -i; }
            rab2.resize(160);
            dst.set(src, 2);
            assert.areEqual(7, dst[2], "offset into a grown destination"); assert.areEqual(-15, dst[17], "last element after grow");
            var fixed = new Float32Array(rab2, 0, 16); fixed.set(src.subarray(0, 16));
            assert.areEqual(-15, fixed[15], "length-tracking source into a fixed Float32 view");
            // Fixed-length views on one resizable buffer.
            var rab3 = new ArrayBuffer(64, { maxByteLength: 128 }), from = new Uint16Array(rab3, 0, 8), to = new Int16Array(rab3, 16, 8);
            for (i = 0; i < 8; i++) { from[i] = 60000 + i; }
            to.set(from); assert.areEqual("-5536,-5535,-5534,-5533", Array.prototype.join.call(to.subarray(0, 4), ","), "same resizable buffer, different views");
            rab3.resize(32);
            to.set(from); assert.areEqual(-5529, to[7], "after a shrink both views are still in bounds");
            assert.throws(function () { to.set(from, 1); }, RangeError, "offset + source length > destination length");
            assert.throws(function () { dst.set(src.subarray(0, 2), -1); }, RangeError, "negative offset");
            assert.throws(function () { dst.set(src, dst.length); }, RangeError, "offset == length with a non-empty source");
            dst.set(src.subarray(0, 0), dst.length);
            // A view that is out of bounds after a shrink is rejected before anything is read or written.
            rab3.resize(8);
            assert.throws(function () { to.set(from); }, TypeError, "out-of-bounds destination");
            assert.throws(function () { from.set(to); }, TypeError, "out-of-bounds source");
            rab3.resize(64);
            // The offset coercion can detach either array: TypeError, as before.
            var buf = new ArrayBuffer(32), d = new Int32Array(buf), s = new Int32Array([1, 2, 3]);
            assert.throws(function () { d.set(s, { valueOf: function () { WScript.SerializeObject(buf, [buf]); return 0; } }); }, TypeError, "destination detached during the offset coercion");
            var buf2 = new ArrayBuffer(32), d2 = new Int32Array(buf2), s2 = new Int32Array(buf2, 8, 2);
            assert.throws(function () { d2.set(s2, { valueOf: function () { WScript.SerializeObject(buf2, [buf2]); return 0; } }); }, TypeError, "source detached during the offset coercion");
            // A destination that is too short is left untouched.
            var small = new Int32Array([9, 9, 9]);
            assert.throws(function () { small.set(s, 1); }, RangeError, "too short");
            assert.areEqual("9,9,9", Array.prototype.join.call(small, ","), "untouched after RangeError");
            small.set(s, 0); assert.areEqual("1,2,3", Array.prototype.join.call(small, ","), "exact fit");
            assert.areEqual(undefined, small.set(s.subarray(0, 0), 3), "empty source at the end");
            var roomy = new Int32Array([9, 9, 9, 9, 9]); roomy.set(s, 1.9);
            assert.areEqual("9,1,2,3,9", Array.prototype.join.call(roomy, ","), "fractional offset truncates to 1");
        }
    }
];

testRunner.runTests(tests, { verbose: WScript.Arguments[0] != "summary" });
