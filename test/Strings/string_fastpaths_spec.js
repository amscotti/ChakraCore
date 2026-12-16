//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

WScript.LoadScriptFile("../UnitTestFramework/UnitTestFramework.js");

function maybeGC() {
    if (typeof CollectGarbage === "function") {
        CollectGarbage();
    }
}

function refAsciiUpper(s) {
    let out = "";
    for (let i = 0; i < s.length; i++) {
        const c = s.charCodeAt(i);
        out += (c >= 0x61 && c <= 0x7a) ? String.fromCharCode(c - 32) : s[i];
    }
    return out;
}

function refAsciiLower(s) {
    let out = "";
    for (let i = 0; i < s.length; i++) {
        const c = s.charCodeAt(i);
        out += (c >= 0x41 && c <= 0x5a) ? String.fromCharCode(c + 32) : s[i];
    }
    return out;
}

const tests = [
    {
        name: "substr, substring, slice: lengths 0..65, len-1 CharStringCache, full span, and TaggedInt/coercion",
        body: function () {
            for (let len = 0; len <= 65; len++) {
                let ascii = "";
                let u16 = "";
                for (let i = 0; i < len; i++) {
                    ascii += String.fromCharCode(65 + (i % 26));
                    u16 += (i % 3 === 0) ? "\u4e2d" : (i % 3 === 1 ? "\ud83d\ude00"[i & 1] : String.fromCharCode(97 + (i % 26)));
                }
                for (const s of [ascii, u16]) {
                    assert.areEqual(s, s.slice(0));
                    assert.areEqual(s, s.slice(0, s.length));
                    assert.areEqual(s, s.substring(0));
                    assert.areEqual(s, s.substring(0, s.length));
                    assert.areEqual(s, s.substr(0));
                    assert.areEqual(s, s.substr(0, s.length));
                    assert.areEqual("", s.slice(len, len));
                    assert.areEqual("", s.slice(5, 2));
                    assert.areEqual("", s.substring(len, len));
                    assert.areEqual("", s.substr(len, 1));
                    assert.areEqual("", s.substr(0, -1));

                    if (len >= 1) {
                        for (const idx of [0, len >> 1, len - 1]) {
                            const ch = s[idx];
                            assert.areEqual(ch, s.slice(idx, idx + 1));
                            assert.areEqual(ch, s.substring(idx, idx + 1));
                            assert.areEqual(ch, s.substring(idx + 1, idx));
                            assert.areEqual(ch, s.substr(idx, 1));
                            assert.areEqual(ch, s.slice(idx - len, idx - len + 1 === 0 ? undefined : idx - len + 1));
                        }
                    }
                    if (len >= 4) {
                        const sub = s.slice(1, len - 1);
                        assert.areEqual(len - 2, sub.length);
                        assert.areEqual(s.substring(1, len - 1), sub);
                        assert.areEqual(s.substr(1, len - 2), sub);
                        assert.areEqual(s[2], sub.slice(1, 2));
                        assert.areEqual(s[2], sub.substr(1, 1));
                    }
                }
            }

            // NUL, 0x7f, surrogates, and edge indices
            const edge = "\u0000a\u007f\u0080\u4e2d\ud83d\ude00z";
            assert.areEqual("\u0000", edge.slice(0, 1));
            assert.areEqual("\u007f", edge.substr(2, 1));
            assert.areEqual("\u0080", edge.substring(3, 4));
            assert.areEqual("\ud83d", edge.slice(5, 6));
            assert.areEqual("\ude00", edge.slice(6, 7));
            assert.areEqual("z", edge.slice(-1));
            assert.areEqual(edge, edge.slice(undefined, undefined));
            assert.areEqual("a\u007f", edge.substring(3, 1));
            assert.areEqual(edge, edge.slice(-100, 100));
            assert.areEqual("", edge.substr(NaN, -5));
            assert.areEqual("\u0000a", edge.substr(NaN, 2));
            assert.areEqual(edge, edge.slice(0, Infinity));

            // Coercion & non-string receiver
            const obj = { toString() { return "hello world"; } };
            assert.areEqual("world", String.prototype.slice.call(obj, 6));
            assert.areEqual("llo", String.prototype.substr.call(obj, 2, 3));
            assert.areEqual("ell", String.prototype.substring.call(obj, 4, 1));

            // GC retention of SubString after dropping parent reference
            let retained = [];
            for (let k = 0; k < 50; k++) {
                const tag = "KEEP_" + k + "_END";
                let big = ("prefix_" + k + "_").repeat(30) + tag;
                retained.push(big.slice(big.length - tag.length, big.length - 2));
            }
            maybeGC();
            for (let k = 0; k < 50; k++) {
                const tag = "KEEP_" + k + "_END";
                assert.areEqual(tag.slice(0, tag.length - 2), retained[k]);
            }
        }
    },
    {
        name: "ConcatString & CompoundString: += loops, s = s + a + b chains, immutability, and GC",
        body: function () {
            // += across lengths 0..65 and >4096 pointer block chaining
            let acc = "";
            let expected = "";
            for (let i = 0; i <= 65; i++) {
                const piece = (i % 7 === 0)
                    ? ("long_piece_" + i + "\u4e2d\ud83d\ude00_")
                    : String.fromCharCode(97 + (i % 26));
                acc += piece;
                expected += piece;
            }
            assert.areEqual(expected, acc);

            // Large += loop exercising multiple 4096-byte chained blocks + snapshot immutability
            const words = ["a", "bc", "def", "consectetur", "adipiscing", "\u00e9\u4e2d", "\ud83d\ude00", "\u0000x"];
            let s = "";
            let snapshot500 = "";
            let expectedLen = 0;
            for (let i = 0; i < 2500; i++) {
                const w = words[i & 7];
                s += w;
                expectedLen += w.length;
                if (i === 500) {
                    snapshot500 = s;
                }
            }
            assert.areEqual(expectedLen, s.length);
            assert.areEqual("a", snapshot500.slice(0, 1));
            const snapLen = snapshot500.length;
            s += "_TAIL";
            assert.areEqual(snapLen, snapshot500.length);
            assert.areEqual(expectedLen + 5, s.length);
            maybeGC();
            assert.areEqual("_TAIL", s.slice(-5));
            assert.areEqual("a", snapshot500[0]);

            // s = s + a + b chain
            let chain = "";
            for (let i = 0; i < 2200; i++) {
                chain = chain + words[i & 7] + "-";
            }
            assert.isTrue(chain.length > 10000);
            maybeGC();
            assert.areEqual("a-bc-def-", chain.slice(0, 9));
            assert.areEqual("-", chain[chain.length - 1]);

            // Self-concatenation
            let self = "ab\u4e2d";
            for (let i = 0; i < 5; i++) {
                self += self;
            }
            assert.areEqual(3 * 32, self.length);
            assert.areEqual("ab\u4e2d", self.slice(0, 3));
            assert.areEqual("ab\u4e2d", self.slice(-3));
        }
    },
    {
        name: "repeat, padStart, padEnd: lengths 0..65, lazy threshold 2048, 5000+20000, and GC",
        body: function () {
            for (let n = 0; n <= 65; n++) {
                assert.areEqual(n, "x".repeat(n).length);
                assert.areEqual(n * 2, "a\ud83d".repeat(n).length);
                const ps = "Z".padStart(n + 1, "ab");
                const pe = "Z".padEnd(n + 1, "ab");
                assert.areEqual(n + 1, ps.length);
                assert.areEqual(n + 1, pe.length);
                assert.areEqual("Z", ps[ps.length - 1]);
                assert.areEqual("Z", pe[0]);
            }

            // Around lazy threshold (2048) and >65536 chunk boundary
            for (const count of [2047, 2048, 2049, 5000]) {
                const r1 = "a".repeat(count);
                assert.areEqual(count, r1.length);
                assert.areEqual("a", r1[0]);
                assert.areEqual("a", r1[count - 1]);

                const r3 = "abc".repeat(count);
                assert.areEqual(count * 3, r3.length);
                assert.areEqual("abcabc", r3.slice(0, 6));
                assert.areEqual("abcabc", r3.slice(-6));
            }

            const rBig = "xy".repeat(35000);
            assert.areEqual(70000, rBig.length);
            maybeGC();
            assert.areEqual("xyxy", rBig.slice(0, 4));
            assert.areEqual("xyxy", rBig.slice(-4));

            // repeat + padStart / padEnd with CompoundString/ConcatString base and non-ASCII filler
            const base = "abc".repeat(5000);
            const paddedStart = base.padStart(20000, "xy");
            const paddedEnd = base.padEnd(20001, "\u4e2d\ud83d\ude00");
            maybeGC();
            assert.areEqual(20000, paddedStart.length);
            assert.areEqual("xyxyxy", paddedStart.slice(0, 6));
            assert.areEqual("xyxyabcabc", paddedStart.slice(4996, 5006));
            assert.areEqual("abcabc", paddedStart.slice(-6));

            assert.areEqual(20001, paddedEnd.length);
            assert.areEqual("abcabc", paddedEnd.slice(0, 6));
            assert.areEqual("abc\u4e2d\ud83d\ude00", paddedEnd.slice(14997, 15003));
            assert.areEqual("\u4e2d\ud83d\ude00", paddedEnd.slice(-3));

            // Empty string padded to large length
            const emptyPad = "".padStart(5000, "123");
            assert.areEqual(5000, emptyPad.length);
            assert.areEqual("123123", emptyPad.slice(0, 6));
            assert.areEqual("12", emptyPad.slice(-2));
        }
    },
    {
        name: "toUpperCase and toLowerCase: SIMD ASCII lengths 0..65 and non-ASCII/surrogate boundary offsets",
        body: function () {
            // Construct mixed ASCII string containing boundary chars around A-Z and a-z
            const pool = "aAzZ@[`{\u0000\u007f09!_mMnN";
            for (let len = 0; len <= 65; len++) {
                let s = "";
                for (let i = 0; i < len; i++) {
                    s += pool[i % pool.length];
                }
                assert.areEqual(refAsciiUpper(s), s.toUpperCase(), "toUpperCase len=" + len);
                assert.areEqual(refAsciiLower(s), s.toLowerCase(), "toLowerCase len=" + len);
            }

            // Place non-ASCII / surrogate pair at every offset 0..65 inside 72-char and 140-char strings
            for (const totalLen of [72, 140]) {
                for (let pos = 0; pos <= 65; pos++) {
                    for (const marker of ["\u0080", "\u00e9", "\u00df", "\u4e2d", "\ud83d\ude00", "\ud800"]) {
                        const s = "aB".repeat(pos >> 1) + ((pos & 1) ? "c" : "") + marker + "Xy".repeat((totalLen - pos) >> 1);
                        const up = s.toUpperCase();
                        const lo = s.toLowerCase();
                        assert.isTrue(up.indexOf(marker === "\u00e9" ? "\u00c9" : (marker === "\u00df" ? "SS" : marker)) >= 0, "upper marker pos=" + pos);
                        assert.areEqual(refAsciiUpper(s.slice(0, pos)), up.slice(0, pos), "upper prefix pos=" + pos);
                        assert.areEqual(refAsciiLower(s.slice(0, pos)), lo.slice(0, pos), "lower prefix pos=" + pos);
                    }
                }
            }

            // Large ASCII 200+ chars & non-ASCII at final index (verifies zero past-end SIMD reads)
            const longAscii = "Hello, World! 0123456789 [azAZ`{]\u0000\u007f".repeat(10);
            assert.areEqual(refAsciiUpper(longAscii), longAscii.toUpperCase());
            assert.areEqual(refAsciiLower(longAscii), longAscii.toLowerCase());

            const tailNonAscii = "abcDEF".repeat(30) + "\u00e9";
            assert.areEqual("ABCDEF".repeat(30) + "\u00c9", tailNonAscii.toUpperCase());
            assert.areEqual("abcdef".repeat(30) + "\u00e9", tailNonAscii.toLowerCase());

            // Virtual ConcatString / SubString input under GC
            let v = "";
            for (let i = 0; i < 40; i++) v += (i & 1) ? "AbCd" : "eFgH";
            const sub = v.slice(3, v.length - 3);
            const subUp = sub.toUpperCase();
            const subLo = sub.toLowerCase();
            maybeGC();
            assert.areEqual(refAsciiUpper(sub), subUp);
            assert.areEqual(refAsciiLower(sub), subLo);
        }
    },
    {
        name: "trim, trimStart, trimEnd: ASCII + Unicode whitespace, non-whitespace bounds, len 0..65, and GC",
        body: function () {
            const wsChars = [
                "\u0009", "\u000a", "\u000b", "\u000c", "\u000d", "\u0020",
                "\u00a0", "\u1680", "\u2000", "\u2005", "\u200a",
                "\u2028", "\u2029", "\u202f", "\u205f", "\u3000", "\ufeff"
            ];
            const nonWsChars = ["\u0000", "\u0008", "\u000e", "\u001f", "\u0021", "\u007f", "\u0085", "\u009f", "\u180e", "\u200b", "\ud83d\ude00"];

            for (const w of wsChars) {
                assert.areEqual("", w.trim());
                assert.areEqual("", (w + w + w).trim());
                assert.areEqual("a", (w + "a" + w).trim());
                assert.areEqual("a" + w, (w + "a" + w).trimStart());
                assert.areEqual(w + "a", (w + "a" + w).trimEnd());
                assert.areEqual("\u4e2d", (w + "\u4e2d" + w).trim());
            }

            for (const nw of nonWsChars) {
                const s = nw + "x" + nw;
                assert.areEqual(s, s.trim());
                assert.areEqual(s, s.trimStart());
                assert.areEqual(s, s.trimEnd());
                assert.areEqual(nw, ("  " + nw + "  ").trim());
            }

            // Lengths 0..65 with leading/trailing ASCII spaces and mixed whitespace
            for (let len = 0; len <= 65; len++) {
                const body = "x".repeat(len);
                const padded = "   \t" + body + "\n  ";
                assert.areEqual(body, padded.trim());
                assert.areEqual(len === 0 ? "" : (body + "\n  "), padded.trimStart());
                assert.areEqual(len === 0 ? "" : ("   \t" + body), padded.trimEnd());
            }

            // Long space runs + GC retention
            const longTrimmed = (" ".repeat(100) + "CORE_PAYLOAD_\u4e2d\ud83d\ude00" + " ".repeat(100)).trim();
            maybeGC();
            assert.areEqual("CORE_PAYLOAD_\u4e2d\ud83d\ude00", longTrimmed);
        }
    }
];

testRunner.runTests(tests, { verbose: WScript.Arguments[0] != "summary" });
