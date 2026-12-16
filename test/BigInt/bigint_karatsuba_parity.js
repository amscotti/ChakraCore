//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

if (this.WScript && this.WScript.LoadScriptFile) {
    this.WScript.LoadScriptFile("..\\UnitTestFramework\\UnitTestFramework.js");
}

function makePattern(limbs, seed) {
    // Build a deterministic `limbs`-limb (64-bit limb width) BigInt with varied bit patterns
    // and guaranteed non-zero top limb.
    var s = seed >>> 0;
    var acc = 0n;
    for (var i = limbs - 1; i >= 0; i--) {
        s = (Math.imul(s, 1664525) + 1013904223) >>> 0;
        var hi = BigInt(s);
        s = (Math.imul(s, 1664525) + 1013904223) >>> 0;
        var lo = BigInt(s);
        var limb = (hi << 32n) | lo;
        if (i === limbs - 1 && limb === 0n) {
            limb = 1n;
        }
        acc = (acc << 64n) | limb;
    }
    return acc;
}

function splitChunkMulReference(a, b) {
    // Independent oracle using 16-limb (1024-bit) chunks so every sub-product
    // stays well below the Karatsuba threshold (32 limbs on both 32/64-bit).
    var chunkBits = 1024n;
    var mask = (1n << chunkBits) - 1n;
    var aChunks = [];
    var bChunks = [];
    var t = a < 0n ? -a : a;
    while (t > 0n) {
        aChunks.push(t & mask);
        t >>= chunkBits;
    }
    t = b < 0n ? -b : b;
    while (t > 0n) {
        bChunks.push(t & mask);
        t >>= chunkBits;
    }
    var total = 0n;
    for (var i = 0; i < aChunks.length; i++) {
        if (aChunks[i] === 0n) continue;
        var row = 0n;
        for (var j = 0; j < bChunks.length; j++) {
            if (bChunks[j] === 0n) continue;
            row += (aChunks[i] * bChunks[j]) << (BigInt(j) * chunkBits);
        }
        total += row << (BigInt(i) * chunkBits);
    }
    return (a < 0n) !== (b < 0n) && total !== 0n ? -total : total;
}

var tests = [
    {
        name: "All-ones carry propagation across 1..512 limbs",
        body: function () {
            for (var n = 1; n <= 512; n++) {
                // Sample densely around thresholds and powers of two, step elsewhere.
                if (n > 80 && (n < 120 || n > 136) && (n < 248 || n > 264) && (n < 504) && (n % 17 !== 0)) {
                    continue;
                }
                var bits = BigInt(n * 64);
                var allOnes = (1n << bits) - 1n;
                var sq = allOnes * allOnes;
                var expectedSq = (1n << (bits * 2n)) - (1n << (bits + 1n)) + 1n;
                assert.strictEqual(expectedSq, sq, "allOnes^2 at limbs=" + n);

                var plusOne = allOnes + 2n; // 2^bits + 1
                var diffSq = allOnes * plusOne;
                var expectedDiffSq = (1n << (bits * 2n)) - 1n;
                assert.strictEqual(expectedDiffSq, diffSq, "(2^k-1)*(2^k+1) at limbs=" + n);
            }
        }
    },
    {
        name: "Threshold boundary -1/0/+1 parity against 16-limb chunked schoolbook oracle",
        body: function () {
            var boundaries = [
                15, 16, 17,
                30, 31, 32, 33, 34,
                47, 48, 49,
                62, 63, 64, 65, 66,
                95, 96, 97,
                127, 128, 129
            ];
            for (var i = 0; i < boundaries.length; i++) {
                var la = boundaries[i];
                var a = makePattern(la, 1000 + i * 7);
                for (var j = i; j < boundaries.length; j++) {
                    var lb = boundaries[j];
                    // Test every pair near 32/64 and diagonal/asymmetric pairs elsewhere
                    if (la !== lb && !(la >= 30 && la <= 34 && lb >= 30 && lb <= 34) &&
                        !(la >= 62 && la <= 66 && lb >= 62 && lb <= 66) &&
                        lb !== la + 1 && lb !== la * 2 && lb !== la * 2 - 1 && lb !== la * 2 + 1) {
                        continue;
                    }
                    var b = makePattern(lb, 2000 + j * 13);
                    var prod = a * b;
                    var ref = splitChunkMulReference(a, b);
                    assert.strictEqual(ref, prod, "parity " + la + "x" + lb);
                    assert.strictEqual(prod, b * a, "commutativity " + la + "x" + lb);
                }
            }
        }
    },
    {
        name: "Dense 1..512 limb algebraic identities and divisibility parity",
        body: function () {
            for (var n = 1; n <= 512; n++) {
                var a = makePattern(n, 3000 + n);
                var b = makePattern(n, 7000 + n * 3);
                var p = a * b;
                assert.strictEqual(p, b * a, "commute n=" + n);
                assert.strictEqual(b, p / a, "div inverse n=" + n);
                assert.strictEqual(0n, p % a, "mod zero n=" + n);

                if (n <= 96 || n % 16 === 0 || n >= 505) {
                    var c = makePattern(n, 11000 + n * 5);
                    assert.strictEqual(a * (b + c), p + a * c, "distributivity n=" + n);
                }
            }
        }
    },
    {
        name: "Highly asymmetric operands and sparse middle-zero splits",
        body: function () {
            var asymmetricPairs = [
                [1, 500], [3, 500], [500, 3],
                [15, 500], [31, 500], [32, 500], [33, 500],
                [500, 31], [500, 32], [500, 33],
                [64, 500], [500, 64],
                [100, 199], [100, 200], [100, 201],
                [128, 512], [512, 128]
            ];
            for (var i = 0; i < asymmetricPairs.length; i++) {
                var la = asymmetricPairs[i][0];
                var lb = asymmetricPairs[i][1];
                var a = makePattern(la, 50000 + i * 11);
                var b = makePattern(lb, 60000 + i * 17);
                var p = a * b;
                assert.strictEqual(p, b * a, "asymmetric commute " + la + "x" + lb);
                assert.strictEqual(b, p / a, "asymmetric div " + la + "x" + lb);
                assert.strictEqual(0n, p % a, "asymmetric mod " + la + "x" + lb);
                if (la <= 130 && lb <= 210) {
                    assert.strictEqual(splitChunkMulReference(a, b), p, "asymmetric oracle " + la + "x" + lb);
                }
            }

            // Sparse operands whose low or high half trims to 0 or 1 limb inside Karatsuba
            var s1 = (1n << 4096n) + 1n;
            var s2 = (1n << 4096n) - 1n;
            assert.strictEqual((1n << 8192n) - 1n, s1 * s2, "sparse diff of squares");

            var s3 = (1n << 3200n) + (3n << 1600n) + 7n;
            var s4 = (1n << 6400n) + (5n << 3200n) + 11n;
            assert.strictEqual(splitChunkMulReference(s3, s4), s3 * s4, "sparse multi-term");
            assert.strictEqual(s3 * s4, s4 * s3, "sparse multi-term commute");
        }
    },
    {
        name: "Signed combinations and canonical zero (never -0n)",
        body: function () {
            var a = makePattern(65, 9101);
            var b = makePattern(97, 9202);
            var pos = a * b;

            assert.strictEqual(pos, (-a) * (-b));
            assert.strictEqual(-pos, (-a) * b);
            assert.strictEqual(-pos, a * (-b));
            assert.strictEqual(0n, a * 0n);
            assert.strictEqual(0n, (-a) * 0n);
            assert.strictEqual(0n, 0n * (-b));
            assert.strictEqual("0", (a * 0n).toString());
            assert.strictEqual("0", ((-a) * 0n).toString());
            assert.strictEqual("0", (0n * (-b)).toString());
            assert.strictEqual(-1n, ((-a) * 0n) - 1n);
            assert.strictEqual(1n, 1n - (0n * (-b)));
        }
    },
    {
        name: "Exponentiation ** exercising Karatsuba",
        body: function () {
            var base = (1n << 2048n) + 3n;
            var sq = base * base;
            var p3 = sq * base;
            var p5 = p3 * sq;
            assert.strictEqual(sq, base ** 2n);
            assert.strictEqual(p3, base ** 3n);
            assert.strictEqual(p5, base ** 5n);
            assert.strictEqual(-p3, (-base) ** 3n);
            assert.strictEqual(sq, (-base) ** 2n);

            var allOnes = (1n << 512n) - 1n;
            var a2 = allOnes * allOnes;
            assert.strictEqual(a2 * a2, allOnes ** 4n);

            var p10k = 3n ** 10000n;
            var p5k = 3n ** 5000n;
            assert.strictEqual(p5k * p5k, p10k, "3n**10000n square identity");
        }
    },
    {
        name: "Overflow RangeError bounds before and after multiply",
        body: function () {
            var has64BitCap = false;
            try {
                var probe = 1n << 536870912n;
                assert.strictEqual(1n, probe >> 536870912n);
                probe = null;
                has64BitCap = true;
            } catch (e) {
                assert.strictEqual(true, e instanceof RangeError);
            }

            var maxExp = has64BitCap ? 1073741823n : 536870911n;
            var halfExp = has64BitCap ? 536870912n : 268435456n;

            // Pre-check overflow
            var halfPlus = (1n << halfExp) + 1n;
            assert.throws(function () { return halfPlus * halfPlus; }, RangeError);

            // Post-check overflow: passes minResultBits <= BigIntMaxResultBitCount(), overflows on exact product
            var nearMax = (1n << maxExp) - 1n;
            assert.throws(function () { return nearMax * 3n; }, RangeError);
        }
    },
    {
        name: "GC stability and stack-overflow recovery around Karatsuba",
        body: function () {
            var a = makePattern(128, 12345);
            var b = makePattern(128, 67890);
            var expected = splitChunkMulReference(a, b);

            for (var i = 0; i < 10; i++) {
                var r = a * b;
                assert.strictEqual(expected, r, "GC loop iter=" + i);
                if (typeof CollectGarbage === "function") {
                    CollectGarbage();
                }
            }

            // Exhaust JS call stack before multiplying to exercise PROBE_STACK unwinding
            var sawStackError = false;
            function dive(depth) {
                if (depth > 0) {
                    return dive(depth - 1) + 1n;
                }
                return a * b;
            }
            try {
                dive(1000000);
            } catch (e) {
                sawStackError = (e instanceof Error);
            }
            assert.strictEqual(true, sawStackError, "expected stack overflow or error on deep recursion");
            assert.strictEqual(expected, a * b, "Karatsuba still accurate after stack overflow unwind");
        }
    }
];

testRunner.runTests(tests, { verbose: WScript.Arguments[0] != "summary" });
