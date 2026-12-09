//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

WScript.LoadScriptFile("..\\UnitTestFramework\\UnitTestFramework.js");

// JSON.stringify writes each string through JSONStringBuilder::EscapeAndAppendString,
// which appends a run of characters that need no escaping in one copy and handles
// every other code unit one at a time: " and \ get a backslash, the five short
// escapes, every other code unit below 0x20 becomes \u00xx, an unpaired surrogate
// becomes \udxxx (well-formed JSON.stringify), and a surrogate pair is kept.
// This file compares the engine with a reference written directly from those rules
// over random strings, and pins the boundary outputs.

function hex4(codeUnit) { return ("000" + codeUnit.toString(16)).slice(-4); }

function quote(str) {
    var out = '"';
    for (var i = 0; i < str.length; i++) {
        var c = str.charCodeAt(i);
        if (c === 0x22) { out += '\\"'; }
        else if (c === 0x5c) { out += '\\\\'; }
        else if (c === 0x08) { out += '\\b'; }
        else if (c === 0x0c) { out += '\\f'; }
        else if (c === 0x0a) { out += '\\n'; }
        else if (c === 0x0d) { out += '\\r'; }
        else if (c === 0x09) { out += '\\t'; }
        else if (c < 0x20) { out += '\\u' + hex4(c); }
        else if (c >= 0xd800 && c <= 0xdbff) {
            var d = i + 1 < str.length ? str.charCodeAt(i + 1) : 0;
            if (d >= 0xdc00 && d <= 0xdfff) { out += str[i] + str[i + 1]; i++; }
            else { out += '\\u' + hex4(c); }
        }
        else if (c >= 0xdc00 && c <= 0xdfff) { out += '\\u' + hex4(c); }
        else { out += str[i]; }
    }
    return out + '"';
}

var s = 0x9E3779B9 >>> 0;
function r() { s ^= s << 23; s ^= s >>> 17; s ^= s << 5; s >>>= 0; return s; }

var pieces = [
    function () { return String.fromCharCode(0x20 + (r() % 0x5f)); },                        // plain ASCII, including " and \ and DEL
    function () { return String.fromCharCode(r() % 0x20); },                                 // control characters, including the five short escapes and NUL
    function () { return String.fromCharCode(0x80 + (r() % 0xd700)); },                      // BMP non-ASCII, including U+2028 / U+2029
    function () { return String.fromCharCode(0xd800 + (r() % 0x400), 0xdc00 + (r() % 0x400)); }, // a surrogate pair
    function () { return String.fromCharCode(0xd800 + (r() % 0x400)); },                      // a lone high surrogate
    function () { return String.fromCharCode(0xdc00 + (r() % 0x400)); },                      // a lone low surrogate
    function () { return "lorem ipsum".repeat(1 + (r() % 40)); }                             // long plain runs, with spaces
];

function randomString(maxLength) {
    var parts = [], n = r() % (maxLength + 1);
    for (var i = 0; i < n; i++) { parts.push(pieces[r() % pieces.length]()); }
    return parts.join("");
}

var tests = [
    {
        name: "JSON.stringify of random strings matches the reference quoter",
        body: function () {
            // 1500 strings x 4 forms; sized so the assert-enabled interpreted build stays well inside
            // the suite's 60 s per-test limit (6000 took 81 s there).
            for (var t = 0; t < 1500; t++) {
                var str = randomString(30);
                if ((r() & 3) === 0) { str = str.trim(); } // may end in a lone high surrogate
                assert.areEqual(quote(str), JSON.stringify(str), "string " + t + " (length " + str.length + ")");
                assert.areEqual("[" + quote(str) + "," + quote(str) + "]", JSON.stringify([str, str]), "array of string " + t);
                assert.areEqual("{\n  \"k\": " + quote(str) + "\n}", JSON.stringify({ k: str }, null, 2), "indented object with string " + t);
                assert.areEqual("{" + quote(str) + ":1}", JSON.stringify({ [str]: 1 }), "property name " + t);
            }
        }
    },
    {
        name: "every code unit on its own, and next to a plain run",
        body: function () {
            // Every second code unit of the BMP (all of 0x00-0xff and the surrogate ranges are
            // stepped one by one), alone and then leading, inside and trailing a run.
            for (var c = 0; c < 0x10000; c += (c < 0x100 || (c >= 0xd700 && c < 0xe100)) ? 1 : 2) {
                var ch = String.fromCharCode(c);
                assert.areEqual(quote(ch), JSON.stringify(ch), "alone U+" + c.toString(16));
                var str = ch + "abc" + ch + "def" + ch;
                assert.areEqual(quote(str), JSON.stringify(str), "in a run U+" + c.toString(16));
            }
            // A 64 x 64 sample of the 1,048,576 surrogate pairs, including all four corners.
            for (var hi = 0xd800; hi < 0xdc00; hi += 16) {
                for (var lo = 0xdc00; lo < 0xe000; lo += 16) {
                    var pair = String.fromCharCode(hi, lo);
                    assert.areEqual('"' + pair + '"', JSON.stringify(pair), "pair " + hi.toString(16) + " " + lo.toString(16));
                }
            }
        }
    },
    {
        name: "pinned outputs at the boundaries of the run copy",
        body: function () {
            assert.areEqual('""', JSON.stringify(""), "empty");
            assert.areEqual('"plain text"', JSON.stringify("plain text"), "plain run");
            assert.areEqual('"\\""', JSON.stringify("\""), "quote");
            assert.areEqual('"a\\"b"', JSON.stringify('a"b'), "quote inside a run");
            assert.areEqual('"\\\\"', JSON.stringify("\\"), "backslash");
            assert.areEqual('"a\\\\\\"b"', JSON.stringify('a\\"b'), "backslash and quote");
            assert.areEqual('"\\b\\f\\n\\r\\t"', JSON.stringify("\b\f\n\r\t"), "short escapes");
            assert.areEqual('"\\u0000\\u001f' + String.fromCharCode(0x7f) + '"', JSON.stringify("\0\x1f\x7f"), "NUL and US are escaped, DEL is not");
            assert.areEqual('"\\u0001abc\\u0002"', JSON.stringify("\x01abc\x02"), "controls around a run");
            assert.areEqual('"' + String.fromCharCode(0x2028, 0x2029) + '"', JSON.stringify("\u2028\u2029"), "line and paragraph separators are not escaped");
            assert.areEqual('"\ud83d\ude00"', JSON.stringify("\ud83d\ude00"), "surrogate pair");
            assert.areEqual('"a\ud83d\ude00b"', JSON.stringify("a\ud83d\ude00b"), "pair inside a run");
            assert.areEqual('"\\ud83d"', JSON.stringify("\ud83d"), "lone high surrogate");
            assert.areEqual('"\\ude00"', JSON.stringify("\ude00"), "lone low surrogate");
            assert.areEqual('"\\ud83d\ud83d\ude00"', JSON.stringify("\ud83d\ud83d\ude00"), "a lone high surrogate before a pair: escaped, then the pair");
            assert.areEqual('"\\ud83dx\\ude00"', JSON.stringify("\ud83dx\ude00"), "unpaired around a plain character");
            assert.areEqual('"abc\\ud83d"', JSON.stringify("abc\ud83d"), "lone high surrogate ending a run");
            assert.areEqual('"\\ude00abc"', JSON.stringify("\ude00abc"), "lone low surrogate starting a run");
            assert.areEqual('"\\u000b"', JSON.stringify("\x0b"), "vertical tab has no short escape");
            assert.areEqual('"\\u001f"', JSON.stringify(String.fromCharCode(31)), "last control character");
            assert.areEqual('" "', JSON.stringify(" "), "space is not escaped");
            // Long runs, far beyond any inline buffer: 70,000 plain characters and 30,000 alternating runs.
            var long = "abcdefghijklmnopqrstuvwxyz0123456789 ".repeat(2000); // 74,000 plain characters
            assert.areEqual(quote(long), JSON.stringify(long), "70,000-character plain run");
            var alternating = ('a"').repeat(30000);
            assert.areEqual(quote(alternating), JSON.stringify(alternating), "30,000 alternating runs");
            assert.areEqual(long.length + 2, JSON.stringify(long).length, "only the two quotes are added to a plain run");
        }
    }
];

testRunner.runTests(tests, { verbose: WScript.Arguments[0] != "summary" });
