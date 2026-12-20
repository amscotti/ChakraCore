//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

WScript.LoadScriptFile("../UnitTestFramework/UnitTestFramework.js");

function makeRepeat(ch, n) {
    return ch.repeat(n);
}

// Reference scalar implementations to cross-check SIMD paths exhaustively.
function refIndexOf(hay, needle, fromIndex) {
    const hLen = hay.length;
    const nLen = needle.length;
    let pos = fromIndex === undefined ? 0 : Number(fromIndex);
    if (isNaN(pos)) pos = 0;
    else pos = Math.trunc(pos);
    if (pos < 0) pos = 0;
    if (pos > hLen) pos = hLen;
    if (nLen === 0) return pos;
    for (let i = pos; i + nLen <= hLen; i++) {
        let ok = true;
        for (let j = 0; j < nLen; j++) {
            if (hay.charCodeAt(i + j) !== needle.charCodeAt(j)) {
                ok = false;
                break;
            }
        }
        if (ok) return i;
    }
    return -1;
}

function refLastIndexOf(hay, needle, fromIndex) {
    const hLen = hay.length;
    const nLen = needle.length;
    if (nLen > hLen) return -1;
    let pos = hLen;
    if (fromIndex !== undefined) {
        const num = Number(fromIndex);
        if (!isNaN(num)) {
            pos = Math.trunc(num);
            if (pos < 0) pos = 0;
            if (pos > hLen) pos = hLen;
        }
    }
    if (pos > hLen - nLen) pos = hLen - nLen;
    if (nLen === 0) return pos;
    for (let i = pos; i >= 0; i--) {
        let ok = true;
        for (let j = 0; j < nLen; j++) {
            if (hay.charCodeAt(i + j) !== needle.charCodeAt(j)) {
                ok = false;
                break;
            }
        }
        if (ok) return i;
    }
    return -1;
}

const tests = [
    {
        name: "Empty strings and empty needle edge cases",
        body: function () {
            assert.areEqual(0, "".indexOf(""));
            assert.areEqual(0, "".indexOf("", 0));
            assert.areEqual(0, "".indexOf("", -5));
            assert.areEqual(0, "".indexOf("", 5));
            assert.areEqual(0, "".indexOf("", NaN));
            assert.areEqual(0, "".indexOf("", Infinity));
            assert.areEqual(-1, "".indexOf("a"));
            assert.areEqual(-1, "".indexOf("ab"));
            assert.areEqual(true, "".includes(""));
            assert.areEqual(false, "".includes("a"));

            assert.areEqual(0, "".lastIndexOf(""));
            assert.areEqual(0, "".lastIndexOf("", 0));
            assert.areEqual(0, "".lastIndexOf("", -5));
            assert.areEqual(0, "".lastIndexOf("", 5));
            assert.areEqual(0, "".lastIndexOf("", NaN));
            assert.areEqual(0, "".lastIndexOf("", Infinity));
            assert.areEqual(-1, "".lastIndexOf("a"));
            assert.areEqual(-1, "".lastIndexOf("ab"));

            const s = "abcdef";
            assert.areEqual(0, s.indexOf(""));
            assert.areEqual(3, s.indexOf("", 3));
            assert.areEqual(6, s.indexOf("", 100));
            assert.areEqual(0, s.indexOf("", -10));
            assert.areEqual(6, s.lastIndexOf(""));
            assert.areEqual(3, s.lastIndexOf("", 3));
            assert.areEqual(0, s.lastIndexOf("", -10));
            assert.areEqual(6, s.lastIndexOf("", NaN));
            assert.areEqual(6, s.lastIndexOf("", Infinity));
        }
    },
    {
        name: "Boundary lengths 0..64 and hit offsets 0/7/8/15/16/31/32/last-char",
        body: function () {
            const offsets = [0, 1, 6, 7, 8, 9, 15, 16, 17, 31, 32, 33, 47, 48, 63, 64];
            const needleLens = [1, 2, 3, 4, 7, 8, 9, 15, 16, 17, 31, 32, 33];

            for (let len = 0; len <= 68; len++) {
                const base = makeRepeat("a", len);
                // Absent single & multi-char needles at every length 0..68
                assert.areEqual(-1, base.indexOf("z"));
                assert.areEqual(-1, base.indexOf("zz"));
                assert.areEqual(-1, base.indexOf("az"));
                assert.areEqual(-1, base.indexOf("za"));
                assert.areEqual(-1, base.lastIndexOf("z"));
                assert.areEqual(-1, base.lastIndexOf("zz"));
                assert.areEqual(-1, base.lastIndexOf("az"));
                assert.areEqual(-1, base.lastIndexOf("za"));
                assert.areEqual(false, base.includes("z"));
                assert.areEqual(false, base.includes("az"));
            }

            // Test hits at specific boundary offsets inside 72-char and 140-char haystacks
            for (const totalLen of [35, 72, 140]) {
                for (const off of offsets) {
                    if (off >= totalLen) continue;
                    // 1-char hit at off
                    const chars1 = new Array(totalLen).fill("a");
                    chars1[off] = "X";
                    const hay1 = chars1.join("");
                    assert.areEqual(off, hay1.indexOf("X"), "1-char forward off=" + off);
                    assert.areEqual(off, hay1.lastIndexOf("X"), "1-char backward off=" + off);
                    assert.areEqual(true, hay1.includes("X"));

                    // Last-char hit
                    const charsLast = new Array(totalLen).fill("a");
                    charsLast[totalLen - 1] = "Y";
                    const hayLast = charsLast.join("");
                    assert.areEqual(totalLen - 1, hayLast.indexOf("Y"));
                    assert.areEqual(totalLen - 1, hayLast.lastIndexOf("Y"));

                    // Multi-char needles placed at off
                    for (const nLen of needleLens) {
                        if (off + nLen > totalLen) continue;
                        const needle = "B" + makeRepeat("c", Math.max(0, nLen - 2)) + (nLen > 1 ? "D" : "");
                        const hay = makeRepeat("a", off) + needle + makeRepeat("a", totalLen - off - nLen);
                        assert.areEqual(off, hay.indexOf(needle), "multi off=" + off + " nLen=" + nLen);
                        assert.areEqual(off, hay.lastIndexOf(needle), "multi rev off=" + off + " nLen=" + nLen);
                        assert.areEqual(true, hay.includes(needle));
                        // Near-miss: flip last char of needle
                        const nearLast = needle.slice(0, -1) + "Z";
                        assert.areEqual(-1, hay.indexOf(nearLast));
                        assert.areEqual(-1, hay.lastIndexOf(nearLast));
                        // Near-miss: flip first char of needle
                        const nearFirst = "Z" + needle.slice(1);
                        assert.areEqual(-1, hay.indexOf(nearFirst));
                        assert.areEqual(-1, hay.lastIndexOf(nearFirst));
                        // Near-miss: flip middle char of needle (same first & last)
                        if (nLen >= 3) {
                            const sameEnds = "B" + makeRepeat("c", nLen - 2) + "B";
                            const haySame = makeRepeat("a", off) + sameEnds + makeRepeat("a", totalLen - off - nLen);
                            assert.areEqual(off, haySame.indexOf(sameEnds));
                            assert.areEqual(off, haySame.lastIndexOf(sameEnds));
                            const midFlip = "B" + makeRepeat("c", (nLen - 2) >> 1) + "Q" + makeRepeat("c", nLen - 3 - ((nLen - 2) >> 1)) + "B";
                            if (midFlip.length === nLen) {
                                assert.areEqual(-1, haySame.indexOf(midFlip));
                                assert.areEqual(-1, haySame.lastIndexOf(midFlip));
                            }
                        }
                    }
                }
            }
        }
    },
    {
        name: "Embedded NUL, high UTF-16 BMP code units, and surrogate pairs",
        body: function () {
            const hay = "\u0000".repeat(17) + "\u00e9\u4e2d\uffff\ud83d\ude00" + "\u0000".repeat(33) + "\ud83d\ude00\uffff\u0000";
            assert.areEqual(0, hay.indexOf("\u0000"));
            assert.areEqual(hay.length - 1, hay.lastIndexOf("\u0000"));
            assert.areEqual(17, hay.indexOf("\u00e9\u4e2d\uffff"));
            assert.areEqual(17, hay.lastIndexOf("\u00e9\u4e2d\uffff"));
            assert.areEqual(20, hay.indexOf("\ud83d\ude00"));
            assert.areEqual(hay.length - 4, hay.lastIndexOf("\ud83d\ude00"));
            // Lone surrogate code unit search (UTF-16 code-unit semantics per ES spec)
            assert.areEqual(20, hay.indexOf("\ud83d"));
            assert.areEqual(21, hay.indexOf("\ude00"));
            assert.areEqual(hay.length - 4, hay.lastIndexOf("\ud83d"));
            assert.areEqual(hay.length - 3, hay.lastIndexOf("\ude00"));
            // Absent high BMP / NUL-containing pattern
            assert.areEqual(-1, hay.indexOf("\u0000\u4e2d\u0000"));
            assert.areEqual(-1, hay.lastIndexOf("\u0000\u4e2d\u0000"));
            assert.areEqual(-1, hay.indexOf("\ufffe"));
            assert.areEqual(-1, hay.lastIndexOf("\ufffe"));
            assert.areEqual(true, hay.includes("\uffff\ud83d\ude00"));
            assert.areEqual(false, hay.includes("\ud83d\ud83d"));
        }
    },
    {
        name: "fromIndex clamping, negative, NaN, Infinity, -Infinity, and cross-check",
        body: function () {
            const hay = "ab\u0000cd\u4e2defghijklmnopqrstuvwxyz0123456789ab\u0000cd\u4e2def";
            const needles = ["a", "ab", "\u0000cd\u4e2d", "ef", "xyz", "missing", "0123456789ab\u0000cd\u4e2def", ""];
            const froms = [undefined, null, -100, -1, -0, 0, 1, 7, 8, 15, 16, 31, 32, hay.length - 1, hay.length, hay.length + 10, NaN, Infinity, -Infinity];

            for (const n of needles) {
                for (const f of froms) {
                    assert.areEqual(refIndexOf(hay, n, f), hay.indexOf(n, f), `indexOf(${JSON.stringify(n)}, ${f})`);
                    assert.areEqual(refLastIndexOf(hay, n, f), hay.lastIndexOf(n, f), `lastIndexOf(${JSON.stringify(n)}, ${f})`);
                }
            }
        }
    },
    {
        name: "Adversarial periodic and repetitive inputs (Two-Way fallback)",
        body: function () {
            const h1 = "a".repeat(5000) + "b";
            assert.areEqual(-1, h1.indexOf("a".repeat(200) + "c"));
            assert.areEqual(4800, h1.indexOf("a".repeat(200) + "b"));
            assert.areEqual(4800, h1.lastIndexOf("a".repeat(200) + "b"));
            assert.areEqual(0, h1.indexOf("a".repeat(200)));
            assert.areEqual(4800, h1.lastIndexOf("a".repeat(200)));

            const chunk = "ab".repeat(120) + "ac";
            const h2 = chunk.repeat(20) + "ab".repeat(130);
            const n2 = "ab".repeat(130);
            assert.areEqual(chunk.length * 20, h2.indexOf(n2));
            assert.areEqual(chunk.length * 20, h2.lastIndexOf(n2));
            assert.areEqual(-1, h2.indexOf("ab".repeat(131)));
            assert.areEqual(-1, h2.lastIndexOf("ab".repeat(131)));

            // Periodic UTF-16 non-ASCII needle
            const uNeedle = "\u0100\u0101".repeat(80);
            const uHay = ("\u0100\u0101".repeat(79) + "\u0100\u0102").repeat(15) + uNeedle + "\u0100\u0101";
            assert.areEqual((79 * 2 + 2) * 15, uHay.indexOf(uNeedle));
            assert.areEqual((79 * 2 + 2) * 15 + 2, uHay.lastIndexOf(uNeedle));
        }
    },
    {
        name: "Virtual ConcatString and SubString haystacks and needles",
        body: function () {
            let concatHay = "prefix_";
            for (let i = 0; i < 40; i++) {
                concatHay += (i === 25 ? "NEEDLE_\u4e2d\ud83d\ude00_" : "chunk" + i + "_");
            }
            const subHay = concatHay.slice(3, concatHay.length - 2);
            const concatNeedle = ("NEEDLE_" + "\u4e2d") + "\ud83d\ude00_";
            const idx = subHay.indexOf(concatNeedle);
            assert.isTrue(idx > 0);
            assert.areEqual(idx, subHay.lastIndexOf(concatNeedle));
            assert.areEqual(true, subHay.includes(concatNeedle));
            assert.areEqual(-1, subHay.indexOf(concatNeedle + "absent"));
        }
    },
    {
        name: "String.prototype.split fast paths and edge cases",
        body: function () {
            assert.areEqual(["a", "b", "c"], "a,b,c".split(","));
            assert.areEqual(["", "a", "", "b", ""], ",a,,b,".split(","));
            assert.areEqual(["", ""], ",".split(","));
            assert.areEqual([""], "".split(","));
            assert.areEqual([], "".split(""));
            assert.areEqual(["a", "b", "c"], "abc".split(""));
            assert.areEqual(["a", "b"], "abc".split("", 2));
            assert.areEqual([], "a,b,c".split(",", 0));
            assert.areEqual(["a"], "a,b,c".split(",", 1));
            assert.areEqual(["a", "b"], "a,b,c".split(",", 2));
            assert.areEqual(["a,b,c"], "a,b,c".split(undefined));
            assert.areEqual(["a,b,c"], "a,b,c".split("missing"));

            // Long 1-char split (>512 chars) across SIMD boundaries
            const words = [];
            for (let i = 0; i < 300; i++) words.push("w" + (i % 17));
            const joined = words.join(" ");
            assert.areEqual(words, joined.split(" "));
            assert.areEqual(words.slice(0, 5), joined.split(" ", 5));

            // Multi-char separator with UTF-16 & NUL
            const uJoined = words.slice(0, 40).join("\u0000\u4e2d");
            assert.areEqual(words.slice(0, 40), uJoined.split("\u0000\u4e2d"));

            // Symbol.split protocol still respected
            const customSep = {
                [Symbol.split](str, lim) { return ["custom", str, lim]; }
            };
            assert.areEqual(["custom", "abc", 2], "abc".split(customSep, 2));
        }
    },
    {
        name: "RegExp split hoisted input base/owner survives GC and representation mutation",
        body: function () {
            assert.areEqual("function", typeof RegExp.prototype[Symbol.split]);
            const base = "0000a--b---c--d--e0000";
            const sub = base.substring(4, base.length - 4);
            const dash = String.fromCharCode(45, 45);
            const rope = "a" + dash + "b---c--d--e";
            let execCalls = 0;
            class MutatingRegExp extends RegExp {
                exec(str) {
                    execCalls++;
                    // normalize() calls SubString::GetSz (detaches the original
                    // owner); holder[str] may cache a PropertyRecord on a rope.
                    str.normalize();
                    const holder = {};
                    holder[str] = execCalls;
                    if (typeof CollectGarbage === "function") {
                        CollectGarbage();
                    }
                    return super.exec(str);
                }
            }
            const re = new MutatingRegExp("--+", "g");
            assert.areEqual(["a", "b", "c", "d"], re[Symbol.split](sub, 4), "SubString split with limit");
            assert.areEqual(["a", "b", "c", "d", "e"], re[Symbol.split](rope), "rope split");
            const cap = new MutatingRegExp("(--+)", "g");
            assert.areEqual(["a", "--", "b", "---", "c", "--", "d", "--", "e"], cap[Symbol.split](sub), "captures on SubString");
            const emoji = String.fromCodePoint(0x1F600);
            const uRe = new MutatingRegExp("(--+)", "gu");
            assert.areEqual(
                ["a" + emoji, "--", "b", "--", emoji + "c"],
                uRe[Symbol.split]("a" + emoji + "--b--" + emoji + "c"),
                "unicode split stepping");
            assert.isTrue(execCalls > 0, "exec callback ran");
        }
    },
    {
        name: "String.prototype.replace and replaceAll literal & substitution edge cases",
        body: function () {
            // Long literal replacement without $
            const longRep = "XYZ_LONG_REPLACEMENT_1234567890";
            assert.areEqual("aa" + longRep + "ccbb", "aabbccbb".replace("bb", longRep));
            assert.areEqual("aa" + longRep + "cc" + longRep, "aabbccbb".replaceAll("bb", longRep));
            assert.areEqual(longRep + "abc", "abc".replace("", longRep));
            assert.areEqual(longRep + "a" + longRep + "b" + longRep, "ab".replaceAll("", longRep));

            // $ substitutions preserved in both replace & replaceAll
            assert.areEqual("a[x|a|b_x_b|$1]b_x_b", "axb_x_b".replace("x", "[$&|$`|$'|$1]"));
            assert.areEqual("a[x|a|bxc|$1]b[x|axb|c|$1]c", "axbxc".replaceAll("x", "[$&|$`|$'|$1]"));
            assert.areEqual("a$b", "axb".replace("x", "$$"));
            assert.areEqual("a$b$c", "axbxc".replaceAll("x", "$$"));
            assert.areEqual("[]a[]b[]", "ab".replaceAll("", "[$&]"));

            // Zero matches still coerces non-callable replaceValue, never invokes callable
            let coerced = 0;
            const repObj = { toString() { coerced++; return "R"; } };
            assert.areEqual("hello", "hello".replaceAll("zzz", repObj));
            assert.areEqual(1, coerced);
            assert.areEqual("hello", "hello".replaceAll("zzz", function () { throw new Error("must not run"); }));

            // Non-global RegExp in replaceAll throws TypeError
            assert.throws(() => "abc".replaceAll(/a/, "b"), TypeError);

            // Functional replacer in replaceAll
            const log = [];
            const res = "foo_bar_foo".replaceAll("foo", function (m, off, s) {
                log.push([m, off, s]);
                return String(off);
            });
            assert.areEqual("0_bar_8", res);
            assert.areEqual(2, log.length);

            // Symbol.replace protocol still respected
            const customRepl = {
                [Symbol.replace](str, rep) { return str + ":" + rep; }
            };
            assert.areEqual("abc:def", "abc".replace(customRepl, "def"));
            assert.areEqual("abc:def", "abc".replaceAll(customRepl, "def"));

            // High-count (>64 matches) replaceAll (spills stackPositions to temp arena)
            const many = ("x" + "a".repeat(20)).repeat(100);
            const replaced = many.replaceAll("x", "YZ");
            assert.areEqual(("YZ" + "a".repeat(20)).repeat(100), replaced);
        }
    }
];

testRunner.runTests(tests, { verbose: WScript.Arguments[0] != "summary" });
