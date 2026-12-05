//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// Regression test for jit-debug 0-bytecode WASM FunctionBody entry validity
// (AsmJsDefaultEntryThunk alongside AsmJsExternalEntryPoint) and AsmJsJitCall
// callee-saved register preservation across WASM -> JS import callbacks.

if (typeof WebAssembly === "object") {
    // Minimal module:
    // (module
    //   (import "m" "cb" (func $cb (param i32) (result i32)))
    //   (func $add1 (export "add1") (param i32) (result i32)
    //     (i32.add (local.get 0) (i32.const 1)))
    //   (func $callCb (export "callCb") (param i32) (result i32)
    //     (i32.add (call $add1 (call $cb (local.get 0))) (i32.const 10))))
    var bytes = new Uint8Array([
        0x00, 0x61, 0x73, 0x6d, // magic
        0x01, 0x00, 0x00, 0x00, // version
        // Type section (1): 1 type: (i32) -> i32
        0x01, 0x06, 0x01, 0x60, 0x01, 0x7f, 0x01, 0x7f,
        // Import section (2): m.cb : func type 0
        0x02, 0x08, 0x01, 0x01, 0x6d, 0x02, 0x63, 0x62, 0x00, 0x00,
        // Function section (3): 2 funcs of type 0 (func 1 = add1, func 2 = callCb)
        0x03, 0x03, 0x02, 0x00, 0x00,
        // Export section (7): "add1" -> 1, "callCb" -> 2
        0x07, 0x11, 0x02,
        0x04, 0x61, 0x64, 0x64, 0x31, 0x00, 0x01,
        0x06, 0x63, 0x61, 0x6c, 0x6c, 0x43, 0x62, 0x00, 0x02,
        // Code section (10)
        0x0a, 0x15, 0x02,
        // func 1 ($add1): local.get 0, i32.const 1, i32.add, end
        0x07, 0x00, 0x20, 0x00, 0x41, 0x01, 0x6a, 0x0b,
        // func 2 ($callCb): local.get 0, call 0 ($cb), call 1 ($add1), i32.const 10, i32.add, end
        0x0b, 0x00, 0x20, 0x00, 0x10, 0x00, 0x10, 0x01, 0x41, 0x0a, 0x6a, 0x0b
    ]);

    var mod = new WebAssembly.Module(bytes);
    var cb = function (x) {
        return (x * 3) | 0;
    };
    var inst = new WebAssembly.Instance(mod, { m: { cb: cb } });

    function drive(n) {
        var a = n + 1;
        var b = n + 2;
        var c = n + 3;
        var d = n + 4;
        var e = n + 5;
        var f = n + 6;
        var res = inst.exports.callCb(n);
        if (res !== ((n * 3) + 11)) {
            throw new Error("unexpected wasm result: " + res);
        }
        return a + b + c + d + e + f + res;
    }

    for (var i = 0; i < 200; i++) {
        var got = drive(i);
        var exp = (6 * i + 21) + ((i * 3) + 11);
        if (got !== exp) {
            throw new Error("callee-saved / wasm mismatch at i=" + i + ": " + got + " !== " + exp);
        }
    }
    if (inst.exports.add1(41) !== 42) {
        throw new Error("add1 mismatch");
    }

    // 1. Mutual recursion stack-overflow unwind ($a -> $b -> $a) across AsmJsJitCall/interpreter frames.
    var recMod = new WebAssembly.Module(new Uint8Array([
        0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00,
        0x01, 0x04, 0x01, 0x60, 0x00, 0x00,
        0x03, 0x03, 0x02, 0x00, 0x00,
        0x07, 0x05, 0x01, 0x01, 0x61, 0x00, 0x00,
        0x0a, 0x0b, 0x02,
        0x04, 0x00, 0x10, 0x01, 0x0b,
        0x04, 0x00, 0x10, 0x00, 0x0b
    ]));
    var recInst = new WebAssembly.Instance(recMod);
    (function testMutualRecOverflow(g1, g2, g3, g4) {
        var caught = null;
        try {
            recInst.exports.a();
        } catch (e) {
            caught = e;
        }
        if (!(caught instanceof Error)) {
            throw new Error("expected Error on mutual recursion overflow, got: " + caught);
        }
        if (g1 !== 101 || g2 !== 202 || g3 !== 303 || g4 !== 404) {
            throw new Error("caller locals corrupted after stack-overflow unwind");
        }
    })(101, 202, 303, 404);

    // 2. Deep reentrant WASM -> JS import -> WASM (80 levels) + thrown JS error unwind.
    var deepMod = new WebAssembly.Module(new Uint8Array([
        0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00,
        0x01, 0x06, 0x01, 0x60, 0x01, 0x7f, 0x01, 0x7f,
        0x02, 0x08, 0x01, 0x01, 0x6d, 0x02, 0x72, 0x65, 0x00, 0x00,
        0x03, 0x02, 0x01, 0x00,
        0x07, 0x05, 0x01, 0x01, 0x73, 0x00, 0x01,
        0x0a, 0x08, 0x01, 0x06, 0x00, 0x20, 0x00, 0x10, 0x00, 0x0b
    ]));
    var deepInst = null;
    var deepVisited = 0;
    var deepShouldThrow = false;
    deepInst = new WebAssembly.Instance(deepMod, {
        m: {
            re: function (n) {
                var a = n + 10;
                var b = n + 20;
                var c = n + 30;
                deepVisited++;
                if (n <= 0) {
                    if (deepShouldThrow) {
                        throw new Error("deep-import-throw");
                    }
                    return 0;
                }
                var r = deepInst.exports.s(n - 1);
                if (a !== n + 10 || b !== n + 20 || c !== n + 30) {
                    throw new Error("import locals corrupted");
                }
                return r + 1;
            }
        }
    });
    // Warm up cleanly before exercising the deep unwind.
    if (deepInst.exports.s(5) !== 5) {
        throw new Error("unexpected warmup return value");
    }
    (function testDeepReentrantThrow(k1, k2, k3, k4) {
        var err = null;
        deepVisited = 0;
        deepShouldThrow = true;
        try {
            deepInst.exports.s(80);
        } catch (e) {
            err = e;
        } finally {
            deepShouldThrow = false;
        }
        if (!(err instanceof Error) || err.message !== "deep-import-throw") {
            throw new Error("unexpected deep unwind error: " + (err && err.message));
        }
        if (deepVisited !== 81) {
            throw new Error("unexpected reentrant depth count: " + deepVisited);
        }
        if (k1 !== 11 || k2 !== 22 || k3 !== 33 || k4 !== 44) {
            throw new Error("caller locals corrupted after deep reentrant throw");
        }
    })(11, 22, 33, 44);

    // 3. Stack-overflow args: 8 i32 params (slots 3..10 crossing [sp + 64]).
    var sum8Mod = new WebAssembly.Module(new Uint8Array([
        0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00,
        0x01, 0x0d, 0x01, 0x60, 0x08, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x01, 0x7f,
        0x03, 0x02, 0x01, 0x00,
        0x07, 0x08, 0x01, 0x04, 0x73, 0x75, 0x6d, 0x38, 0x00, 0x00,
        0x0a, 0x30, 0x01, 0x2e, 0x00,
        0x20, 0x00,
        0x20, 0x01, 0x41, 0x02, 0x6c, 0x6a,
        0x20, 0x02, 0x41, 0x03, 0x6c, 0x6a,
        0x20, 0x03, 0x41, 0x04, 0x6c, 0x6a,
        0x20, 0x04, 0x41, 0x05, 0x6c, 0x6a,
        0x20, 0x05, 0x41, 0x06, 0x6c, 0x6a,
        0x20, 0x06, 0x41, 0x07, 0x6c, 0x6a,
        0x20, 0x07, 0x41, 0x08, 0x6c, 0x6a,
        0x0b
    ]));
    var sum8Inst = new WebAssembly.Instance(sum8Mod);
    for (var s = 0; s < 50; s++) {
        var gotSum8 = sum8Inst.exports.sum8(s + 1, s + 2, s + 3, s + 4, s + 5, s + 6, s + 7, s + 8);
        var expSum8 =
            (s + 1) +
            2 * (s + 2) +
            3 * (s + 3) +
            4 * (s + 4) +
            5 * (s + 5) +
            6 * (s + 6) +
            7 * (s + 7) +
            8 * (s + 8);
        if (gotSum8 !== expSum8) {
            throw new Error("sum8 overflow-arg mismatch at s=" + s + ": " + gotSum8 + " !== " + expSum8);
        }
    }

    // 4. Large unsigned/negative memory offset (i32.load offset=4294967295) HoistIndirOffsetAsAdd width.
    var badLoadMod = new WebAssembly.Module(new Uint8Array([
        0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00,
        0x01, 0x06, 0x01, 0x60, 0x01, 0x7f, 0x01, 0x7f,
        0x03, 0x02, 0x01, 0x00,
        0x05, 0x03, 0x01, 0x00, 0x01,
        0x07, 0x0b, 0x01, 0x07, 0x62, 0x61, 0x64, 0x4c, 0x6f, 0x61, 0x64, 0x00, 0x00,
        0x0a, 0x0d, 0x01, 0x0b, 0x00, 0x20, 0x00, 0x28, 0x02, 0xff, 0xff, 0xff, 0xff, 0x0f, 0x0b
    ]));
    var badLoadInst = new WebAssembly.Instance(badLoadMod);
    for (var b = 0; b < 5; b++) {
        var oobErr = null;
        try {
            badLoadInst.exports.badLoad(0);
        } catch (e) {
            oobErr = e;
        }
        if (!(oobErr instanceof WebAssembly.RuntimeError)) {
            throw new Error("expected WebAssembly.RuntimeError on badLoad, got: " + oobErr);
        }
    }
}

print("PASS");
