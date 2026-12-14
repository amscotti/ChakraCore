//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

WScript.LoadScriptFile("../UnitTestFramework/UnitTestFramework.js");

const tests = [
    {
        name: "repeat: empty string, zero, one, and small/odd/even counts",
        body: function () {
            assert.areEqual("".repeat(0), "");
            assert.areEqual("".repeat(1), "");
            assert.areEqual("".repeat(100), "");
            assert.areEqual("".repeat(1e12), "");

            assert.areEqual("abc".repeat(0), "");
            assert.areEqual("abc".repeat(0.9), "");
            assert.areEqual("abc".repeat(-0), "");
            assert.areEqual("abc".repeat(-0.5), "");
            assert.areEqual("abc".repeat(NaN), "");
            assert.areEqual("abc".repeat(null), "");
            assert.areEqual("abc".repeat(false), "");
            assert.areEqual("abc".repeat(undefined), "");
            assert.areEqual("abc".repeat(1), "abc");
            assert.areEqual("abc".repeat(true), "abc");
            assert.areEqual("abc".repeat("2"), "abcabc");

            // 1-char string across powers and non-powers of two
            for (const n of [2, 3, 4, 5, 7, 8, 9, 15, 16, 17, 31, 32, 33, 63, 64, 65]) {
                const res = "z".repeat(n);
                assert.areEqual(res.length, n);
                assert.areEqual(res[0], "z");
                assert.areEqual(res[n - 1], "z");
            }

            // Multi-char string across doubling boundaries
            const counts = [2, 3, 4, 5, 6, 7, 8, 9, 13, 15, 16, 17, 31, 32, 33, 127, 128, 129];
            for (const n of counts) {
                const res = "abC".repeat(n);
                assert.areEqual(res.length, 3 * n);
                assert.areEqual(res.slice(0, 3), "abC");
                assert.areEqual(res.slice(res.length - 3), "abC");
                let expected = "";
                for (let i = 0; i < n; i++) expected += "abC";
                assert.areEqual(res, expected);
            }
        }
    },
    {
        name: "padStart and padEnd: empty, default-space, 1-char, and multi-char fillers",
        body: function () {
            assert.areEqual("".padStart(0), "");
            assert.areEqual("".padEnd(0), "");
            assert.areEqual("".padStart(0, "xy"), "");
            assert.areEqual("".padEnd(0, "xy"), "");
            assert.areEqual("".padStart(5), "     ");
            assert.areEqual("".padEnd(5), "     ");
            assert.areEqual("".padStart(1, "x"), "x");
            assert.areEqual("".padEnd(1, "x"), "x");
            assert.areEqual("".padStart(5, "xy"), "xyxyx");
            assert.areEqual("".padEnd(5, "xy"), "xyxyx");

            // Default space filler (omitted and explicit undefined)
            assert.areEqual("abc".padStart(), "abc");
            assert.areEqual("abc".padEnd(), "abc");
            assert.areEqual("abc".padStart(undefined), "abc");
            assert.areEqual("abc".padEnd(undefined), "abc");
            assert.areEqual("abc".padStart(2), "abc");
            assert.areEqual("abc".padEnd(2), "abc");
            assert.areEqual("abc".padStart(3), "abc");
            assert.areEqual("abc".padEnd(3), "abc");
            assert.areEqual("abc".padStart(6), "   abc");
            assert.areEqual("abc".padEnd(6), "abc   ");
            assert.areEqual("abc".padStart(6, undefined), "   abc");
            assert.areEqual("abc".padEnd(6, undefined), "abc   ");

            // Explicit 1-char filler
            assert.areEqual("abc".padStart(7, "0"), "0000abc");
            assert.areEqual("abc".padEnd(7, "0"), "abc0000");

            // Empty filler returns original string
            assert.areEqual("abc".padStart(10, ""), "abc");
            assert.areEqual("abc".padEnd(10, ""), "abc");

            // Multi-char fillers: < fillerLen, == fillerLen, divisible, non-divisible
            assert.areEqual("abc".padStart(4, "xyz"), "xabc");
            assert.areEqual("abc".padEnd(4, "xyz"), "abcx");
            assert.areEqual("abc".padStart(5, "123456"), "12abc");
            assert.areEqual("abc".padEnd(5, "123456"), "abc12");
            assert.areEqual("abc".padStart(6, "xyz"), "xyzabc");
            assert.areEqual("abc".padEnd(6, "xyz"), "abcxyz");
            assert.areEqual("abc".padStart(7, "xy"), "xyxyabc");
            assert.areEqual("abc".padEnd(7, "xy"), "abcxyxy");
            assert.areEqual("abc".padStart(8, "xyz"), "xyzxyabc");
            assert.areEqual("abc".padEnd(8, "xyz"), "abcxyzxy");
            assert.areEqual("abc".padStart(14, "12345"), "12345123451abc");
            assert.areEqual("abc".padEnd(14, "12345"), "abc12345123451");
        }
    },
    {
        name: "repeat, padStart, padEnd: surrogates, non-ASCII, and embedded NUL",
        body: function () {
            const smile = "\uD83D\uDE00";
            assert.areEqual(smile.repeat(3), "\uD83D\uDE00\uD83D\uDE00\uD83D\uDE00");
            assert.areEqual("a".padStart(4, smile), "\uD83D\uDE00\uD83Da");
            assert.areEqual("a".padEnd(4, smile), "a\uD83D\uDE00\uD83D");
            assert.areEqual("a".padStart(5, smile), "\uD83D\uDE00\uD83D\uDE00a");
            assert.areEqual("a".padEnd(5, smile), "a\uD83D\uDE00\uD83D\uDE00");

            // Unpaired surrogates
            assert.areEqual("\uD800".repeat(4), "\uD800\uD800\uD800\uD800");
            assert.areEqual("x".padStart(4, "\uDC00"), "\uDC00\uDC00\uDC00x");
            assert.areEqual("x".padEnd(4, "\uDC00"), "x\uDC00\uDC00\uDC00");

            // Embedded NUL characters
            const nul = "a\u0000b";
            const repNul = nul.repeat(3);
            assert.areEqual(repNul.length, 9);
            assert.areEqual(repNul, "a\u0000ba\u0000ba\u0000b");
            assert.areEqual("Z".padStart(6, "\u0000x"), "\u0000x\u0000x\u0000Z");
            assert.areEqual("Z".padEnd(6, "\u0000x"), "Z\u0000x\u0000x\u0000");
            assert.areEqual("Z".padStart(5, "\u0000"), "\u0000\u0000\u0000\u0000Z");
        }
    },
    {
        name: "repeat, padStart, padEnd: large counts and non-divisible large paddings",
        body: function () {
            const r = "abc".repeat(5000);
            assert.areEqual(r.length, 15000);
            assert.areEqual(r.slice(0, 9), "abcabcabc");
            assert.areEqual(r.slice(14991), "abcabcabc");
            assert.areEqual(r.charCodeAt(7501), "b".charCodeAt(0));

            const ps = r.padStart(20000, "xy");
            assert.areEqual(ps.length, 20000);
            assert.areEqual(ps.slice(0, 6), "xyxyxy");
            assert.areEqual(ps.slice(4994, 5006), "xyxyxyabcabc");
            assert.areEqual(ps.slice(19994), "abcabc");

            const pe = r.padEnd(20001, "xyz");
            assert.areEqual(pe.length, 20001);
            assert.areEqual(pe.slice(0, 6), "abcabc");
            assert.areEqual(pe.slice(14997, 15007), "abcxyzxyzx");
            assert.areEqual(pe.slice(19995), "xyzxyz");

            const peOdd = r.padEnd(20000, "xyz");
            assert.areEqual(peOdd.length, 20000);
            assert.areEqual(peOdd.slice(19994), "zxyzxy");

            const psDefault = "tail".padStart(10000);
            assert.areEqual(psDefault.length, 10000);
            assert.areEqual(psDefault[0], " ");
            assert.areEqual(psDefault[9995], " ");
            assert.areEqual(psDefault.slice(9996), "tail");

            const pe1 = "head".padEnd(10000, "q");
            assert.areEqual(pe1.length, 10000);
            assert.areEqual(pe1.slice(0, 5), "headq");
            assert.areEqual(pe1[9999], "q");
        }
    },
    {
        name: "repeat, padStart, padEnd: RangeError overflow bounds",
        body: function () {
            assert.throws(() => "a".repeat(-1), RangeError);
            assert.throws(() => "a".repeat(-1.5), RangeError);
            assert.throws(() => "a".repeat(-Infinity), RangeError);
            assert.throws(() => "a".repeat(Infinity), RangeError);
            assert.throws(() => "a".repeat(0x40000000), RangeError);
            assert.throws(() => "a".repeat(0x3fffffff), RangeError);
            assert.throws(() => "ab".repeat(0x20000000), RangeError);
            assert.throws(() => "abc".repeat(0x20000000), RangeError);

            assert.throws(() => "a".padStart(0x40000000), RangeError);
            assert.throws(() => "a".padEnd(0x40000000), RangeError);
            assert.throws(() => "a".padStart(0x3fffffff, "x"), RangeError);
            assert.throws(() => "a".padEnd(0x3fffffff, "xy"), RangeError);
            assert.throws(() => "a".padStart(0x7fffffff, "x"), RangeError);
            assert.throws(() => "a".padEnd(Infinity, "x"), RangeError);
            assert.throws(() => "".padStart(0x40000000, "x"), RangeError);
            assert.throws(() => "".padEnd(0x3fffffff, "x"), RangeError);
        }
    },
    {
        name: "padStart and padEnd: ES2025 evaluation order and observable coercions",
        body: function () {
            // 1. RequireObjectCoercible(this) before maxLength/fillString
            const order1 = [];
            assert.throws(() => {
                String.prototype.padStart.call(
                    null,
                    { valueOf() { order1.push("len"); return 5; } },
                    { toString() { order1.push("fill"); return "x"; } }
                );
            }, TypeError);
            assert.areEqual(order1.length, 0);

            // 2. ToString(this) -> ToLength(maxLength) -> ToString(fillString)
            const order2 = [];
            const res2 = String.prototype.padStart.call(
                { toString() { order2.push("this"); return "a"; } },
                { valueOf() { order2.push("len"); return 4; } },
                { toString() { order2.push("fill"); return "xy"; } }
            );
            assert.areEqual(res2, "xyxa");
            assert.areEqual(order2.join(","), "this,len,fill");

            // 3. maxLength <= this.length skips ToString(fillString)
            const order3 = [];
            const res3 = String.prototype.padEnd.call(
                { toString() { order3.push("this"); return "abcd"; } },
                { valueOf() { order3.push("len"); return 4; } },
                { toString() { order3.push("fill"); throw new Error("must not run"); } }
            );
            assert.areEqual(res3, "abcd");
            assert.areEqual(order3.join(","), "this,len");

            // 4. Empty fillString returns S even when maxLength > MaxCharLength (no RangeError)
            assert.areEqual("abc".padStart(1e15, ""), "abc");
            assert.areEqual("abc".padEnd(1e15, { toString() { return ""; } }), "abc");

            // 5. ToString(fillString) throws before RangeError when maxLength > MaxCharLength
            assert.throws(() => {
                "abc".padStart(1e15, { toString() { throw new TypeError("filler-boom"); } });
            }, TypeError);
            assert.throws(() => {
                "abc".padEnd(1e15, Symbol("s"));
            }, TypeError);

            // 6. Symbol in this / maxLength throws TypeError
            assert.throws(() => String.prototype.padStart.call(Symbol("this"), 5), TypeError);
            assert.throws(() => "a".padStart(Symbol("len"), "x"), TypeError);

            // 7. Non-string fillString coercion
            assert.areEqual("a".padStart(5, 12), "1212a");
            assert.areEqual("a".padEnd(5, null), "anull");
            assert.areEqual("a".padStart(6, false), "falsea");
        }
    },
    {
        name: "repeat, padStart, padEnd: virtual strings (ConcatString / SubString) under GC stress",
        body: function () {
            for (let i = 0; i < 60; i++) {
                // Build non-finalized SubString and ConcatString inputs
                const base = ("prefix-" + "abcde".repeat(20) + "-suffix");
                const subMain = base.slice(7, 57); // length 50
                const subFill = ("0123" + "WXYZ" + "4567").slice(4, 8); // "WXYZ"
                const concatMain = ("p" + (i & 1 ? "q" : "r")) + ("s" + "t");
                const concatFill = ("m" + "n") + ("o" + (i % 3));

                const rep = subMain.repeat(3);
                assert.areEqual(rep.length, 150);
                assert.areEqual(rep.slice(0, 10), "abcdeabcde");
                assert.areEqual(rep.slice(140), "abcdeabcde");

                const ps = subMain.padStart(83, subFill);
                assert.areEqual(ps.length, 83);
                assert.areEqual(ps.slice(0, 33), "WXYZWXYZWXYZWXYZWXYZWXYZWXYZWXYZW");
                assert.areEqual(ps.slice(33, 43), "abcdeabcde");

                const pe = concatMain.padEnd(25, concatFill);
                assert.areEqual(pe.length, 25);
                assert.areEqual(pe.slice(0, 4), concatMain);
                assert.areEqual(pe.slice(4, 8), concatFill);
            }
        }
    }
];

testRunner.runTests(tests, { verbose: WScript.Arguments[0] != "summary" });
