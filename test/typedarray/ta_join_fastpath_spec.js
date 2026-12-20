//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

function assertEq(actual, expected, msg) {
    if (actual !== expected) {
        throw new Error(msg + ": expected " + JSON.stringify(expected) + ", got " + JSON.stringify(actual));
    }
}

function assertThrowsTypeError(fn, msg) {
    try {
        fn();
    } catch (e) {
        if (!(e instanceof TypeError)) {
            throw new Error(msg + ": expected TypeError, got " + e.name + ": " + e.message);
        }
        return;
    }
    throw new Error(msg + ": expected TypeError, did not throw");
}

function refJoin(ta, sep) {
    return Array.prototype.join.call(ta, sep);
}

// 1. All 7 integer TypedArray types with boundary values & separators.
(function testAllSevenIntegerTypes() {
    const cases = [
        { Ctor: Uint8Array, vals: [0, 1, 9, 10, 99, 100, 199, 255] },
        { Ctor: Uint8ClampedArray, vals: [-5, 0, 1, 9, 10, 99, 100, 255, 300] },
        { Ctor: Int8Array, vals: [-128, -100, -99, -10, -9, -1, 0, 1, 9, 10, 99, 100, 127] },
        { Ctor: Uint16Array, vals: [0, 1, 9, 10, 99, 100, 999, 1000, 9999, 10000, 65535] },
        { Ctor: Int16Array, vals: [-32768, -10000, -1000, -100, -10, -1, 0, 1, 10, 100, 1000, 32767] },
        { Ctor: Uint32Array, vals: [0, 1, 9, 10, 99, 100, 999, 1000, 999999, 1000000, 2147483647, 2147483648, 4294967295] },
        { Ctor: Int32Array, vals: [-2147483648, -2147483647, -1000000000, -100000, -100, -10, -1, 0, 1, 10, 100, 100000, 2147483647] },
    ];

    const seps = [undefined, ",", "", "|", " :: ", "\u2603", ["a", "b", "c", "d"].join("-")];

    for (const { Ctor, vals } of cases) {
        const ta = new Ctor(vals);
        for (const sep of seps) {
            assertEq(ta.join(sep), refJoin(ta, sep), Ctor.name + " sep=" + String(sep));
        }

        // Empty (0-elem)
        const empty = new Ctor(0);
        assertEq(empty.join(), "", Ctor.name + " empty default");
        assertEq(empty.join("::"), "", Ctor.name + " empty ::");

        // Single (1-elem)
        const single = new Ctor([vals[0]]);
        assertEq(single.join(), String(single[0]), Ctor.name + " single default");
        assertEq(single.join("::"), String(single[0]), Ctor.name + " single ::");

        // Two elements (minimum for fast path)
        const pair = new Ctor([vals[0], vals[vals.length - 1]]);
        assertEq(pair.join(), refJoin(pair, undefined), Ctor.name + " pair default");
        assertEq(pair.join(""), refJoin(pair, ""), Ctor.name + " pair empty sep");
        assertEq(pair.join(" <-> "), refJoin(pair, " <-> "), Ctor.name + " pair multi sep");

        // Subarray with non-zero byteOffset
        if (ta.length >= 4) {
            const sub = ta.subarray(2, ta.length - 1);
            assertEq(sub.join(","), refJoin(sub, ","), Ctor.name + " subarray");
        }
    }
})();

// 2. Large arrays (including 100k Uint8Array matching benchmark + Int32Array with INT32_MIN).
(function testLargeArrays() {
    const N = 100000;
    const u8 = new Uint8Array(N);
    let expectedLen = N - 1; // commas
    for (let i = 0; i < N; i++) {
        const v = (i * 73 + 17) & 0xff;
        u8[i] = v;
        expectedLen += (v < 10) ? 1 : (v < 100) ? 2 : 3;
    }
    const joinedU8 = u8.join(",");
    assertEq(joinedU8.length, expectedLen, "u8 100k length");
    assertEq(joinedU8.slice(0, 20), refJoin(u8.subarray(0, 10), ",").slice(0, 20), "u8 100k prefix");
    const tailRef = refJoin(u8.subarray(N - 10), ",");
    assertEq(joinedU8.slice(joinedU8.length - tailRef.length), tailRef, "u8 100k suffix");

    const u8NoSep = u8.join("");
    assertEq(u8NoSep.length, expectedLen - (N - 1), "u8 100k empty sep length");

    const i32 = new Int32Array(10000);
    for (let i = 0; i < i32.length; i++) {
        i32[i] = (i % 3 === 0) ? -2147483648 : (i % 3 === 1) ? 2147483647 : -i;
    }
    assertEq(i32.join("|"), refJoin(i32, "|"), "i32 10k join");
})();

// 3. Side-effecting separator.toString(): detaching the ArrayBuffer.
(function testSeparatorDetachesBuffer() {
    const u8 = new Uint8Array([10, 20, 30, 40]);
    const s = u8.join({
        toString() {
            u8.buffer.transfer();
            return ",";
        }
    });
    assertEq(s, ",,,", "detached during separator.toString (comma)");

    const i32 = new Int32Array([1, 2, 3]);
    const sEmpty = i32.join({
        toString() {
            i32.buffer.transfer();
            return "";
        }
    });
    assertEq(sEmpty, "", "detached during separator.toString (empty sep)");

    const single = new Uint16Array([42]);
    const sSingle = single.join({
        toString() {
            single.buffer.transfer();
            return ",";
        }
    });
    assertEq(sSingle, "", "detached single elem");

    const empty = new Int8Array(0);
    const sZero = empty.join({
        toString() {
            empty.buffer.transfer();
            return ",";
        }
    });
    assertEq(sZero, "", "detached empty");

    // Already detached before call -> TypeError
    assertThrowsTypeError(() => u8.join(","), "already detached throws TypeError");

    // Separator throws -> propagates
    const live = new Uint8Array([1, 2, 3]);
    let caught = false;
    try {
        live.join({ toString() { throw new RangeError("boom"); } });
    } catch (e) {
        caught = (e instanceof RangeError && e.message === "boom");
    }
    assertEq(caught, true, "separator toString exception propagates");
})();

// 4. Side-effecting separator.toString(): ResizableArrayBuffer shrink & grow.
(function testResizableArrayBufferSideEffects() {
    // 4a. Length-tracking view shrinks partially (5 -> 2): "10,20,,,"
    {
        const rab = new ArrayBuffer(5, { maxByteLength: 16 });
        const ta = new Uint8Array(rab);
        ta.set([10, 20, 30, 40, 50]);
        const res = ta.join({
            toString() {
                rab.resize(2);
                return ",";
            }
        });
        assertEq(res, "10,20,,,", "length-tracking RAB partial shrink");
    }

    // 4b. Length-tracking view shrinks to 1 element (4 -> 1): "100,,,"
    {
        const rab = new ArrayBuffer(16, { maxByteLength: 32 });
        const ta = new Int32Array(rab);
        ta.set([-2147483648, 2, 3, 4]);
        const res = ta.join({
            toString() {
                rab.resize(4);
                return "|";
            }
        });
        assertEq(res, "-2147483648|||", "length-tracking RAB shrink to 1 elem");
    }

    // 4c. Length-tracking view shrinks to 0 bytes (3 -> 0): ",,"
    {
        const rab = new ArrayBuffer(6, { maxByteLength: 16 });
        const ta = new Uint16Array(rab);
        ta.set([100, 200, 300]);
        const res = ta.join({
            toString() {
                rab.resize(0);
                return ",";
            }
        });
        assertEq(res, ",,", "length-tracking RAB shrink to 0");
    }

    // 4d. Length-tracking view shrinks with empty separator: ""
    {
        const rab = new ArrayBuffer(4, { maxByteLength: 16 });
        const ta = new Int8Array(rab);
        ta.set([-128, -1, 1, 127]);
        const res = ta.join({
            toString() {
                rab.resize(0);
                return "";
            }
        });
        assertEq(res, "", "length-tracking RAB shrink to 0 empty sep");
    }

    // 4e. Fixed-length view becomes OOB when RAB shrinks below byteOffset + byteLength
    {
        const rab = new ArrayBuffer(16, { maxByteLength: 32 });
        const fixed = new Int16Array(rab, 4, 4); // bytes [4, 12)
        fixed.set([-32768, 0, 123, 32767]);
        const res = fixed.join({
            toString() {
                rab.resize(10); // fixed view is now OOB!
                return ":";
            }
        });
        assertEq(res, ":::", "fixed RAB view becomes OOB");
    }

    // 4f. Length-tracking view grows during separator.toString() (2 -> 5): only captured 2 joined
    {
        const rab = new ArrayBuffer(2, { maxByteLength: 16 });
        const ta = new Uint8Array(rab);
        ta.set([7, 8]);
        const res = ta.join({
            toString() {
                rab.resize(5);
                new Uint8Array(rab).set([7, 8, 9, 10, 11]);
                return ",";
            }
        });
        assertEq(res, "7,8", "length-tracking RAB grows during separator.toString");
    }

    // 4g. Fixed-length view already OOB before join throws TypeError
    {
        const rab = new ArrayBuffer(8, { maxByteLength: 16 });
        const fixed = new Uint8Array(rab, 4, 4);
        rab.resize(2);
        assertThrowsTypeError(() => fixed.join(","), "already OOB throws TypeError");
    }
})();

// 5. SharedArrayBuffer-backed TypedArrays (and non-integer TypedArrays unaffected).
(function testSharedArrayBufferAndNonInteger() {
    if (typeof SharedArrayBuffer === "function") {
        const sab = new SharedArrayBuffer(16);
        const i32 = new Int32Array(sab);
        i32[0] = -2147483648;
        i32[1] = 0;
        i32[2] = 42;
        i32[3] = 2147483647;
        assertEq(i32.join(","), "-2147483648,0,42,2147483647", "SAB Int32Array join");

        const u8 = new Uint8Array(sab, 0, 4);
        assertEq(u8.join("-"), refJoin(u8, "-"), "SAB Uint8Array join");
    }

    const f64 = new Float64Array([1.5, NaN, -0, Infinity, -Infinity]);
    assertEq(f64.join(","), "1.5,NaN,0,Infinity,-Infinity", "Float64Array join");

    const b64 = new BigInt64Array([-1n, 0n, 9007199254740993n]);
    assertEq(b64.join(","), "-1,0,9007199254740993", "BigInt64Array join");
})();

// 6. Small-int String(i) cache correctness (0..10005 + negatives + GC).
(function testSmallIntStringCache() {
    for (let pass = 0; pass < 3; pass++) {
        for (let i = -5; i <= 10005; i++) {
            assertEq(String(i), i.toString(10), "String(" + i + ") pass " + pass);
        }
        if (typeof CollectGarbage === "function") {
            CollectGarbage();
        }
    }
})();

print("PASS");
