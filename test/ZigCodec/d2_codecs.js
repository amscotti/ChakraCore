//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Focused regression test for Option D2 Pattern A freestanding Zig codecs:
//   D2.1 strtod.zig      (IH-5 subnormal/midpoint, >20 sig digits, Temporal Duration, separators, BigInt)
//   D2.2 utf8_codec.zig  (SIMD ASCII/UTF-8/CESU-8/surrogates/eval/RegExp/Wasm UTF-8 validation)
//   D2.3 uri_codec.zig   (encodeURI/encodeURIComponent/decodeURI/decodeURIComponent + GC pinning)

function assertEq(actual, expected, msg) {
    if (!Object.is(actual, expected)) {
        throw new Error("ASSERT FAIL [" + msg + "]: got " + String(actual) + ", expected " + String(expected));
    }
}

function assertThrows(fn, errCtor, msg) {
    var threw = false;
    try {
        fn();
    } catch (e) {
        threw = true;
        if (!(e instanceof errCtor)) {
            throw new Error("ASSERT FAIL [" + msg + "]: wrong error type " + e);
        }
    }
    if (!threw) {
        throw new Error("ASSERT FAIL [" + msg + "]: expected " + errCtor.name);
    }
}

// ---------------------------------------------------------------------------
// 1. D2.1: strtod (IH-5 / GR-FE16, Temporal exact precision, JS syntax parity)
// ---------------------------------------------------------------------------
(function testStrtod() {
    // IH-5 subnormal midpoint between 5e-324 (1 ULP) and 1e-323 (2 ULP)
    assertEq(Number("7.41098468761869816264e-324"), 5e-324, "IH-5 subnormal lo");
    assertEq(Number("7.41098468761869816265e-324"), 1e-323, "IH-5 subnormal hi");

    // 54-digit exact tie & tie+eps between 1.0 and 1.0 + 2^-52
    assertEq(1.00000000000000011102230246251565404236316680908203125, 1.0, "exact tie-to-even 1.0");
    assertEq(1.00000000000000011102230246251565404236316680908203126 > 1.0, true, "above tie rounds up");

    // >768-digit sticky bit breaking exact tie upward
    var sticky = "1.00000000000000011102230246251565404236316680908203125" + "0".repeat(900) + "1";
    assertEq(Number(sticky) > 1.0, true, "955-digit sticky bit rounds up");
    assertEq(JSON.parse(sticky) > 1.0, true, "JSON.parse 955-digit sticky bit");

    // Exact 3 Temporal.Duration failing values (now exact binary64)
    assertEq(8692288669465520_373_761, 8.692288669465521e+21, "Temporal 22-digit separator literal");
    assertEq(Number("7825.5182402891027777777777"), 7825.518240289103, "Temporal 26-digit decimal");

    // Zero, -0, huge exponent on zero, Infinity, canonical NaN
    assertEq(Number("-0"), -0, "Number(-0)");
    assertEq(Number("-0.0"), -0, "Number(-0.0)");
    assertEq(Number("-0e99999999999999"), -0, "Number(-0e huge)");
    assertEq(Number("0e99999999999999"), 0, "Number(0e huge)");
    assertEq(Number("-1e-500"), -0, "Number(-1e-500)");
    assertEq(Number("1e400"), Infinity, "Number(1e400)");
    assertEq(Number("-1e400"), -Infinity, "Number(-1e400)");
    assertEq(Number("+Infinity"), Infinity, "Number(+Infinity)");
    assertEq(Number("-Infinity"), -Infinity, "Number(-Infinity)");
    assertEq(Number("inf"), NaN, "Number(inf) is NaN");
    assertEq(Number("NaN"), NaN, "Number(NaN) is NaN");
    assertEq(Number("-."), NaN, "Number(-.) is NaN");
    assertEq(Number("."), NaN, "Number(.) is NaN");

    // parseFloat rollback, 0x stop, leading zeros
    assertEq(parseFloat("1e+abc"), 1, "parseFloat exponent rollback");
    assertEq(parseFloat("1.5e-"), 1.5, "parseFloat exp minus rollback");
    assertEq(parseFloat("0x10"), 0, "parseFloat 0x stops at x");
    assertEq(parseFloat("000123.5xyz"), 123.5, "parseFloat leading zeros");
    assertEq(Number("0x10"), 16, "Number 0x10");
    assertEq(Number("0b1010"), 10, "Number 0b1010");
    assertEq(Number("0o77"), 63, "Number 0o77");

    // Numeric separators + BigInt literals (Scanner / StrToDbl integration)
    assertEq(1_000_000.0_5e1_0, 1000000.05e10, "numeric separators int/frac/exp");
    assertEq(0.0_1, 0.01, "0.0_1 separator");
    assertEq(0n, BigInt(0), "0n BigInt");
    assertEq(1_000_000n, BigInt(1000000), "1_000_000n BigInt");
    assertEq(1e5, 100000, "1e5 int-valued scientific");
    assertThrows(function () { eval("0_1"); }, SyntaxError, "0_1 must be SyntaxError");
    assertThrows(function () { eval("0._1"); }, SyntaxError, "0._1 must be SyntaxError");
    assertThrows(function () { eval("1__2"); }, SyntaxError, "1__2 must be SyntaxError");
    assertThrows(function () { eval("1e_2"); }, SyntaxError, "1e_2 must be SyntaxError");

    // Wave R2: >1e8 leading zeros / trailing int digits + offsetting exponent must not saturate & cancel
    assertEq(Number("0." + "0".repeat(100000005) + "1e+100000500"), Infinity, "1e8 frac-zero + exp saturation must be Infinity");
    assertEq(Number("1" + "0".repeat(100000020) + "e-100000020"), 1, "1e8 int-digit + neg-exp saturation must be 1");
    assertEq(Number("00000000001234567890123456789"), 1.2345678901234568e+18, "leading zeros + 19 digits");
    assertEq(Number("0.00000000001234567890123456789"), 1.2345678901234568e-11, "leading frac zeros + 19 digits");
})();

// ---------------------------------------------------------------------------
// 2. D2.2: utf8_codec (SIMD ASCII, BMP, supplementary plane, CESU-8, Wasm)
// ---------------------------------------------------------------------------
(function testUtf8() {
    // Roundtrip strings across SIMD 16-byte boundaries via eval / Function.toString / RegExp
    for (var n = 0; n <= 48; n++) {
        var prefix = "a".repeat(n);
        var s = prefix + "\u00E9\u4E2D\uD83D\uDE00" + prefix;
        var re = new RegExp(s);
        assertEq(re.source, s, "RegExp UTF-8/CESU-8 roundtrip len=" + n);
        var fn = eval("(function() { return " + JSON.stringify(s) + "; })");
        assertEq(fn(), s, "eval UTF-8/CESU-8 roundtrip len=" + n);
    }

    // Lone surrogates and non-characters U+FFFF / U+FDD0 preserved across eval
    var edge = "\uD800|\uDC00|\uFFFF|\uFFFE|\uFDD0|\uFFFD";
    var fnEdge = new Function("return " + JSON.stringify(edge) + ";");
    assertEq(fnEdge(), edge, "lone surrogates and non-chars roundtrip");

    // WebAssembly invalid UTF-8 export name triggers CompileError via doThrowOnInvalidWCHARs
    if (typeof WebAssembly === "object" && typeof WebAssembly.Module === "function") {
        // Minimal module with 1 export whose name is invalid UTF-8 [0xFF]
        var badWasm = new Uint8Array([
            0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00,
            0x01, 0x04, 0x01, 0x60, 0x00, 0x00,
            0x03, 0x02, 0x01, 0x00,
            0x07, 0x05, 0x01, 0x01, 0xff, 0x00, 0x00,
            0x0a, 0x04, 0x01, 0x02, 0x00, 0x0b
        ]);
        assertThrows(function () { new WebAssembly.Module(badWasm); }, WebAssembly.CompileError, "Wasm invalid UTF-8 export");
    }
})();

// ---------------------------------------------------------------------------
// 3. D2.3: uri_codec (encode/decode URI + Component, SIMD, reserved casing, GC)
// ---------------------------------------------------------------------------
(function testUri() {
    // Zero-alloc fast path (unchanged input)
    var plain = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_.!~*'()";
    assertEq(encodeURIComponent(plain), plain, "encodeURIComponent unescaped identity");
    assertEq(encodeURI(plain + ";/?:@&=+$,#"), plain + ";/?:@&=+$,#", "encodeURI reserved+unescaped identity");
    assertEq(decodeURI(plain + "%2f%3F%23"), plain + "%2f%3F%23", "decodeURI reserved-only identity & case preserved");

    // Reserved hex casing preservation alongside decoded chars
    assertEq(decodeURI("prefix_%2f_%2F_%20_suffix"), "prefix_%2f_%2F_ _suffix", "decodeURI preserves %2f/%2F casing");
    assertEq(decodeURIComponent("prefix_%2f_%2F_%20_suffix"), "prefix_/_/_ _suffix", "decodeURIComponent decodes %2f/%2F");

    // Supplementary plane surrogate pair roundtrip across SIMD 16-unit boundaries
    for (var n = 0; n <= 40; n++) {
        var pad = "A".repeat(n);
        var u = pad + "\u0000\u007F\u0080\u07FF\u0800\uD7FF\uE000\uFFFF\uD800\uDC00\uDBFF\uDFFF" + pad;
        var enc = encodeURIComponent(u);
        assertEq(decodeURIComponent(enc), u, "URI component roundtrip len=" + n);
        var encUri = encodeURI(u + ";/?:@&=+$,#");
        assertEq(decodeURI(encUri), u + ";/?:@&=+$,#", "URI full roundtrip len=" + n);
    }

    // Strict URIError on lone surrogates (encode)
    assertThrows(function () { encodeURI("\uD800"); }, URIError, "encodeURI lone high surrogate");
    assertThrows(function () { encodeURI("\uDC00"); }, URIError, "encodeURI lone low surrogate");
    assertThrows(function () { encodeURIComponent("\uD800a"); }, URIError, "encodeURIComponent high+ascii");
    assertThrows(function () { encodeURIComponent("\uDC00\uD800"); }, URIError, "encodeURIComponent reversed surrogates");

    // Strict URIError on bad hex, overlong UTF-8, UTF-8 surrogates, > U+10FFFF (decode)
    var badDecodes = [
        "%", "%2", "%2G", "%G2", "%80",
        "%C0%AF", "%C1%BF", "%E0%80%AF", "%F0%80%80%AF",
        "%ED%A0%80", "%ED%BF%BF", "%F4%90%80%80", "%F8%80%80%80%80", "%C2%00"
    ];
    for (var i = 0; i < badDecodes.length; i++) {
        (function (s) {
            assertThrows(function () { decodeURI(s); }, URIError, "decodeURI bad: " + s);
            assertThrows(function () { decodeURIComponent(s); }, URIError, "decodeURIComponent bad: " + s);
        })(badDecodes[i]);
    }

    // GC pressure loop exercising ENTER_PINNED_SCOPE across RecyclerNewArrayLeaf
    for (var iter = 0; iter < 500; iter++) {
        var dyn = ("item_" + iter + " ").repeat(8) + "\uD83D\uDE80";
        var e = encodeURIComponent(dyn);
        var d = decodeURIComponent(e);
        if (d !== dyn) throw new Error("GC pinning roundtrip mismatch at iter=" + iter);
    }

    // Wave R2: Real URL punctuation identity + dense %20 / consecutive %XX SIMD @ctz sweeps
    var realUrl = "https://api.example.com:8443/v2/users/alice_smith-42/repos?page=1&sort=a+b,c;d=e#frag!~*'()";
    assertEq(encodeURI(realUrl), realUrl, "encodeURI real URL identity");
    assertEq(decodeURI(encodeURI(realUrl)), realUrl, "decodeURI real URL roundtrip");
    assertEq(decodeURIComponent(encodeURIComponent(realUrl)), realUrl, "encode/decodeURIComponent real URL roundtrip");

    var denseEsc = "hello%20world%20caf%C3%A9%F0%9F%98%80%20%20end".repeat(16);
    assertEq(encodeURIComponent(decodeURIComponent(denseEsc)), denseEsc, "dense %20 + consecutive UTF-8 roundtrip");

    // Wave R2: PEM 76-char multiline Base64 & mid-group whitespace roundtrip
    if (typeof Uint8Array.fromBase64 === "function") {
        var bytes = new Uint8Array(192);
        for (var bi = 0; bi < bytes.length; bi++) bytes[bi] = (bi * 29 + 7) & 0xFF;
        var b64 = bytes.toBase64();
        var pem = "";
        for (var pi = 0; pi < b64.length; pi += 76) {
            pem += b64.slice(pi, pi + 76) + "\n";
        }
        var back = Uint8Array.fromBase64("  \r\n" + pem + "\t ");
        assertEq(back.length, bytes.length, "PEM fromBase64 length");
        for (var bj = 0; bj < bytes.length; bj++) {
            assertEq(back[bj], bytes[bj], "PEM fromBase64 byte " + bj);
        }
        var midSpaced = "";
        for (var mi = 0; mi < b64.length; mi += 10) {
            midSpaced += b64.slice(mi, mi + 10) + " ";
        }
        var target = new Uint8Array(50);
        var res = target.setFromBase64(midSpaced);
        assertEq(res.written, 48, "mid-spaced setFromBase64 partial written (16 complete 3-byte chunks)");
        for (var bk = 0; bk < 48; bk++) {
            assertEq(target[bk], bytes[bk], "mid-spaced setFromBase64 byte " + bk);
        }
    }

    // Wave R2: Mixed ASCII + non-ASCII identifier lookup exercising bounded zig_utf8_chars_are_equal
    var idSrc = "var obj = {};\n";
    for (var pos = 0; pos < 16; pos++) {
        var ident = "a".repeat(pos) + "\u00E9" + "b".repeat(20 - pos);
        idSrc += "obj." + ident + " = " + pos + ";\n";
    }
    idSrc += "obj;";
    var idObj = eval(idSrc);
    for (var pos2 = 0; pos2 < 16; pos2++) {
        var ident2 = "a".repeat(pos2) + "\u00E9" + "b".repeat(20 - pos2);
        assertEq(idObj[ident2], pos2, "UTF-8 identifier hash match pos=" + pos2);
    }
})();

print("PASS");
