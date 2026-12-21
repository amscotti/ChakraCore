//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

import jsonObj from "./importattrs-fixture.json" with { type: "json" };
import jsonText from "./importattrs-fixture.json" with { type: "text" };
import jsonBytes from "./importattrs-fixture.json" with { type: "bytes" };
import * as textNs from "./import_text_and_bytes_bom.txt" with { type: "text" };
import * as bytesNs from "./import_text_and_bytes_bom.txt" with { type: "bytes" };
import emptyText from "./import_text_and_bytes_empty.png" with { type: "text" };
import emptyBytes from "./import_text_and_bytes_empty.png" with { type: "bytes" };
import rawText from "./import_text_and_bytes_raw.png" with { type: "text" };
import rawBytes from "./import_text_and_bytes_raw.png" with { type: "bytes" };
import { inc, get } from "./importattrs-counter.js";
import counterText from "./importattrs-counter.js" with { type: "text" };
import counterBytes from "./importattrs-counter.js" with { type: "bytes" };
import selfText from "./import_text_and_bytes.js" with { type: "text" };

function assertEq(actual, expected, msg) {
    if (!Object.is(actual, expected)) {
        throw new Error(msg + ": expected " + String(expected) + ", got " + String(actual));
    }
}

function assertArrayEq(actual, expected, msg) {
    assertEq(actual.length, expected.length, msg + " (length)");
    for (var i = 0; i < expected.length; i++) {
        assertEq(actual[i], expected[i], msg + " (index " + i + ")");
    }
}

function assertThrowsType(fn, ErrCtor, msg) {
    var threw = false;
    try {
        fn();
    } catch (e) {
        threw = (e instanceof ErrCtor);
        if (!threw) {
            throw new Error(msg + ": expected " + ErrCtor.name + ", got " + e);
        }
    }
    if (!threw) {
        throw new Error(msg + ": expected " + ErrCtor.name + ", did not throw");
    }
}

assertEq(jsonObj.answer, 42, "json import returns parsed object");
assertEq(typeof jsonText, "string", "text import of json returns string");
assertEq(JSON.parse(jsonText).answer, 42, "text import of json matches file contents");
assertEq(jsonBytes instanceof Uint8Array, true, "bytes import returns Uint8Array");
assertEq(jsonBytes.buffer.immutable, true, "bytes import buffer is immutable");

assertArrayEq(Object.getOwnPropertyNames(textNs), ["default"], "text namespace has only default");
assertEq(textNs.default, "hello \u00e9 \ud83d\ude00\n", "text import strips UTF-8 BOM and decodes UTF-8");
assertArrayEq(Object.getOwnPropertyNames(bytesNs), ["default"], "bytes namespace has only default");
assertArrayEq(Array.from(bytesNs.default.slice(0, 3)), [0xEF, 0xBB, 0xBF], "bytes import preserves UTF-8 BOM");

assertEq(emptyText, "", "empty file text import is empty string");
assertEq(emptyBytes instanceof Uint8Array, true, "empty file bytes import is Uint8Array");
assertEq(emptyBytes.length, 0, "empty file bytes length is 0");
assertEq(emptyBytes.buffer.byteLength, 0, "empty file ArrayBuffer byteLength is 0");
assertEq(emptyBytes.buffer.immutable, true, "empty file ArrayBuffer is immutable");
assertThrowsType(function () { emptyBytes.buffer.resize(0); }, TypeError, "empty immutable buffer resize throws");
assertThrowsType(function () { emptyBytes.buffer.transfer(); }, TypeError, "empty immutable buffer transfer throws");

var expectedRawBytes = [
    0x89, 0x50, 0x4E, 0x47, 0x00,
    0xE1, 0x80, 0x41,
    0xF0, 0x80, 0x80, 0x42,
    0xED, 0xA0, 0x80,
    0xC3, 0xA9,
    0xF0, 0x9F, 0x98, 0x80,
    0xE1, 0x80
];
assertArrayEq(Array.from(rawBytes), expectedRawBytes, "raw bytes import matches exact bytes");
assertEq(rawBytes.buffer.immutable, true, "raw bytes buffer is immutable");
assertThrowsType(function () { rawBytes.buffer.resize(0); }, TypeError, "raw immutable buffer resize throws");
assertThrowsType(function () { rawBytes.buffer.transfer(); }, TypeError, "raw immutable buffer transfer throws");

var expectedRawText =
    "\uFFFDPNG\u0000" +
    "\uFFFDA" +
    "\uFFFD\uFFFD\uFFFDB" +
    "\uFFFD\uFFFD\uFFFD" +
    "\u00E9" +
    "\uD83D\uDE00" +
    "\uFFFD";
assertEq(rawText.length, expectedRawText.length, "raw text UTF-16 length matches WHATWG UTF-8 decode");
assertEq(rawText, expectedRawText, "raw text matches WHATWG UTF-8 replacement and embedded NUL");

assertEq(inc(), 1, "js import of counter works");
assertEq(get(), 1, "js import of counter works");
assertEq(counterText.indexOf("export function inc()") !== -1, true, "text import of js file");
assertEq(counterBytes instanceof Uint8Array, true, "bytes import of js file");
assertEq(selfText.indexOf("import selfText from") !== -1, true, "self text import reads module source");

// Tamper globalThis.Uint8Array and ArrayBuffer.prototype.transferToImmutable
// before dynamic bytes imports to verify engine intrinsics are used.
var savedUint8Array = globalThis.Uint8Array;
globalThis.Uint8Array = function () { throw new Error("global Uint8Array tampered"); };
var savedTransferToImmutable = ArrayBuffer.prototype.transferToImmutable;
var transferToImmutableCalls = 0;
ArrayBuffer.prototype.transferToImmutable = function () {
    transferToImmutableCalls++;
    throw new Error("ArrayBuffer.prototype.transferToImmutable tampered");
};

Promise.all([
    import("./import_text_and_bytes_bom.txt", { with: { type: "text" } }),
    import("./import_text_and_bytes_bom.txt", { with: { type: "text" } }),
    import("./import_text_and_bytes_bom.txt", { with: { type: "bytes" } }),
    import("./import_text_and_bytes_raw.png", { with: { type: "bytes" } }),
    import("./importattrs-fixture.json", { with: { type: "text" } }),
    import("./importattrs-fixture.json", { with: { type: "bytes" } })
]).then(function (mods) {
    globalThis.Uint8Array = savedUint8Array;
    ArrayBuffer.prototype.transferToImmutable = savedTransferToImmutable;
    assertEq(transferToImmutableCalls, 0, "bytes import must not call ArrayBuffer.prototype.transferToImmutable");
    assertEq(mods[0], textNs, "dynamic text import shares module namespace with static import");
    assertEq(mods[0], mods[1], "dynamic text imports of same file share module namespace");
    assertEq(mods[0].default, "hello \u00e9 \ud83d\ude00\n", "dynamic text import strips BOM");
    assertEq(mods[2], bytesNs, "dynamic bytes import shares module namespace with static import");
    assertEq(mods[2].default instanceof savedUint8Array, true, "dynamic bytes import returns Uint8Array");
    assertEq(mods[2].default.buffer.immutable, true, "dynamic bytes import buffer is immutable");
    assertArrayEq(Array.from(mods[3].default), expectedRawBytes, "dynamic bytes import raw matches");
    assertEq(JSON.parse(mods[4].default).answer, 42, "dynamic text import of json");
    assertEq(mods[5].default instanceof savedUint8Array, true, "dynamic bytes import of json");
    assertEq(mods[0] !== mods[2], true, "text and bytes modules for same path are distinct");

    // Trigger GC if exposed and verify retained values remain valid.
    if (typeof CollectGarbage === "function") {
        CollectGarbage();
    }
    assertEq(mods[0].default, "hello \u00e9 \ud83d\ude00\n", "text value survives GC");
    assertArrayEq(Array.from(mods[3].default), expectedRawBytes, "bytes value survives GC");

    // Verify failure paths reject cleanly without crashing or leaking.
    var neg1 = import("./import_text_and_bytes_bom.txt", { with: { type: "unknown" } }).then(
        function () { throw new Error("expected unknown type to reject"); },
        function (err) { assertEq(err instanceof Error, true, "unknown type rejects with Error"); }
    );
    var neg2 = import("./import_text_and_bytes_bom.txt", { with: { type: "" } }).then(
        function () { throw new Error("expected empty type to reject"); },
        function (err) { assertEq(err instanceof Error, true, "empty type rejects with Error"); }
    );
    var neg3 = import("./does_not_exist_text.txt", { with: { type: "text" } }).then(
        function () { throw new Error("expected missing text file to reject"); },
        function (err) { assertEq(err instanceof Error, true, "missing text file rejects with Error"); }
    );
    var neg4 = import("./does_not_exist_bytes.bin", { with: { type: "bytes" } }).then(
        function () { throw new Error("expected missing bytes file to reject"); },
        function (err) { assertEq(err instanceof Error, true, "missing bytes file rejects with Error"); }
    );
    // Polluted Object.prototype.type setter must not intercept import attributes.
    var protoSetterCalls = 0;
    Object.defineProperty(Object.prototype, "type", {
        configurable: true,
        get: function () { return "evil"; },
        set: function () { protoSetterCalls++; }
    });
    var neg5 = import("./import_text_and_bytes_bom.txt", { with: { type: "text" } }).then(
        function (mod) {
            delete Object.prototype.type;
            assertEq(protoSetterCalls, 0, "Object.prototype.type setter must not run during import attributes");
            assertEq(mod, textNs, "polluted Object.prototype.type does not alter module resolution");
        },
        function (err) {
            delete Object.prototype.type;
            throw err;
        }
    );
    return Promise.all([neg1, neg2, neg3, neg4, neg5]);
}).then(function () {
    WScript.Echo("PASS");
}, function (err) {
    WScript.Echo("FAIL: " + (err && err.stack ? err.stack : err));
    throw err;
});
