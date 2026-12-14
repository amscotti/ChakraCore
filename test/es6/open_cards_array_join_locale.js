//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// Regression coverage for T1.2 Array.prototype.join & Array.prototype.toLocaleString:
// - e10-4.3: Array.prototype.join performs ToObject(this) and LengthOfArrayLike(O) BEFORE ToString(separator)
// - B8-6: Array.prototype.toLocaleString forwards (locales, options) to each element's toLocaleString

function assertEq(actual, expected, msg) {
    if (actual !== expected) {
        throw new Error(msg + ": expected " + String(expected) + ", got " + String(actual));
    }
}

function assertThrows(fn, ErrCtor, msg) {
    var threw = false;
    try {
        fn();
    } catch (e) {
        if (e instanceof ErrCtor) {
            threw = true;
        } else {
            throw new Error(msg + ": expected " + ErrCtor.name + ", got " + e);
        }
    }
    if (!threw) {
        throw new Error(msg + ": expected " + ErrCtor.name + ", did not throw");
    }
}

// 1. e10-4.3: Array.prototype.join captures length before ToString(separator).
(function testJoinLengthCapture() {
    // Array shrinking during separator.toString().
    var a1 = [1, 2, 3];
    var r1 = a1.join({ toString: function () { a1.length = 1; return "."; } });
    assertEq(r1, "1..", "shrunk array preserves captured length");

    // Array shrinking to 0 during separator.toString().
    var a2 = [1, 2, 3];
    var r2 = a2.join({ toString: function () { a2.length = 0; return ","; } });
    assertEq(r2, ",,", "array shrunk to 0 preserves captured length 3");

    // Array growing during separator.toString().
    var a3 = [1, 2];
    var r3 = a3.join({ toString: function () { a3.push(3, 4); return ","; } });
    assertEq(r3, "1,2", "grown array uses captured length 2");

    // ES5Array (accessor element) shrinking during separator.toString().
    var a4 = [1, 2, 3];
    Object.defineProperty(a4, 0, { get: function () { return 10; }, configurable: true });
    var r4 = a4.join({ toString: function () { a4.length = 1; return "."; } });
    assertEq(r4, "10..", "ES5Array preserves captured length");

    // Array becomes ES5Array during separator.toString().
    var a5 = [1, 2, 3];
    var r5 = a5.join({
        toString: function () {
            Object.defineProperty(a5, 1, { get: function () { return 99; }, configurable: true });
            return "-";
        }
    });
    assertEq(r5, "1-99-3", "array converted to ES5Array during separator ToString");

    // Array-like getter order: length before separator.toString().
    var orderObj = [];
    var obj = {
        get length() { orderObj.push("len"); return 3; },
        0: "a", 1: "b", 2: "c"
    };
    var rObj = Array.prototype.join.call(obj, { toString: function () { orderObj.push("sep"); return "-"; } });
    assertEq(rObj, "a-b-c", "array-like join");
    assertEq(orderObj.join(","), "len,sep", "array-like length read before separator.toString()");

    // Primitive number this: ToObject + length read before separator.toString().
    var orderNum = [];
    Object.defineProperty(Number.prototype, "length", {
        configurable: true,
        get: function () { orderNum.push("len"); return 2; }
    });
    Object.defineProperty(Number.prototype, 0, { configurable: true, value: "x" });
    Object.defineProperty(Number.prototype, 1, { configurable: true, value: "y" });
    try {
        var rNum = Array.prototype.join.call(42, { toString: function () { orderNum.push("sep"); return "-"; } });
        assertEq(rNum, "x-y", "primitive number join");
        assertEq(orderNum.join(","), "len,sep", "Number.prototype.length read before separator.toString()");
    } finally {
        delete Number.prototype.length;
        delete Number.prototype[0];
        delete Number.prototype[1];
    }

    // null / undefined this throws TypeError BEFORE separator.toString() runs.
    var sepCalled = 0;
    var badSep = { toString: function () { sepCalled++; throw new RangeError("sep"); } };
    assertThrows(function () { Array.prototype.join.call(null, badSep); }, TypeError, "null this");
    assertThrows(function () { Array.prototype.join.call(undefined, badSep); }, TypeError, "undefined this");
    assertEq(sepCalled, 0, "separator.toString() not called for null/undefined this");

    // Primitive boolean / string / symbol / bigint ToObject before length/element getters.
    var boolOrder = [];
    Object.defineProperty(Boolean.prototype, "length", {
        configurable: true,
        get: function () { "use strict"; boolOrder.push("len:" + typeof this); return 1; }
    });
    Object.defineProperty(Boolean.prototype, 0, {
        configurable: true,
        get: function () { "use strict"; boolOrder.push("elem:" + typeof this); return String(this.valueOf()); }
    });
    try {
        var rBool = Array.prototype.join.call(true, {
            toString: function () { boolOrder.push("sep"); return "-"; }
        });
        assertEq(rBool, "true", "boolean primitive join");
        assertEq(boolOrder.join(","), "len:object,sep,elem:object", "Boolean strict getters observe object receiver in spec order");
    } finally {
        delete Boolean.prototype.length;
        delete Boolean.prototype[0];
    }

    // String primitive boxed via ToObject: own character indices and length.
    assertEq(Array.prototype.join.call("abc", "-"), "a-b-c", "string primitive join");

    // Number strict prototype getter also observes object receiver.
    var numStrict = [];
    Object.defineProperty(Number.prototype, "length", {
        configurable: true,
        get: function () { "use strict"; numStrict.push("len:" + typeof this); return 1; }
    });
    Object.defineProperty(Number.prototype, 0, {
        configurable: true,
        get: function () { "use strict"; numStrict.push("elem:" + typeof this); return String(this.valueOf()); }
    });
    try {
        assertEq(Array.prototype.join.call(7, { toString: function () { numStrict.push("sep"); return ","; } }), "7", "number strict getter join");
        assertEq(numStrict.join(","), "len:object,sep,elem:object", "Number strict getters observe object receiver");
    } finally {
        delete Number.prototype.length;
        delete Number.prototype[0];
    }

    // Symbol and BigInt primitives also pass object receiver to strict prototype getters.
    var symOrder = [];
    Object.defineProperty(Symbol.prototype, "length", {
        configurable: true,
        get: function () { "use strict"; symOrder.push("len:" + typeof this); return 1; }
    });
    Object.defineProperty(Symbol.prototype, 0, {
        configurable: true,
        get: function () { "use strict"; symOrder.push("elem:" + typeof this); return "sym"; }
    });
    try {
        assertEq(Array.prototype.join.call(Symbol("s"), { toString: function () { symOrder.push("sep"); return ","; } }), "sym", "symbol primitive join");
        assertEq(symOrder.join(","), "len:object,sep,elem:object", "Symbol strict getters observe object receiver");
    } finally {
        delete Symbol.prototype.length;
        delete Symbol.prototype[0];
    }

    var biOrder = [];
    Object.defineProperty(BigInt.prototype, "length", {
        configurable: true,
        get: function () { "use strict"; biOrder.push("len:" + typeof this); return 1; }
    });
    Object.defineProperty(BigInt.prototype, 0, {
        configurable: true,
        get: function () { "use strict"; biOrder.push("elem:" + typeof this); return "1n"; }
    });
    try {
        assertEq(Array.prototype.join.call(1n, { toString: function () { biOrder.push("sep"); return ","; } }), "1n", "bigint primitive join");
        assertEq(biOrder.join(","), "len:object,sep,elem:object", "BigInt strict getters observe object receiver");
    } finally {
        delete BigInt.prototype.length;
        delete BigInt.prototype[0];
    }
})();

// 2. B8-6: Array.prototype.toLocaleString(locales, options) forwarding.
(function testArrayToLocaleStringForwarding() {
    var seenDefault = [];
    var elemDefault = {
        toLocaleString: function () {
            seenDefault.push(arguments.length);
            return "ok";
        }
    };
    assertEq([elemDefault].toLocaleString(), "ok", "0-arg array toLocaleString");
    assertEq(seenDefault.length, 1, "element toLocaleString called once");
    assertEq(seenDefault[0], 2, "ECMA-402 passes 2 args (locales, options) even when omitted");

    var opts = { minimumFractionDigits: 2 };
    var seenForwarded = [];
    function mk(val) {
        return {
            toLocaleString: function (l, o) {
                seenForwarded.push([val, l, o === opts, arguments.length]);
                return String(val);
            }
        };
    }
    var r = [mk(1), null, undefined, , mk(2)].toLocaleString("de-DE", opts);
    assertEq(r, "1,,,,2", "null/undefined/holes stringify as empty");
    assertEq(seenForwarded.length, 2, "invoked on non-nullish elements");
    assertEq(seenForwarded[0].join(","), "1,de-DE,true,2", "first element got locales & options");
    assertEq(seenForwarded[1].join(","), "2,de-DE,true,2", "second element got locales & options");

    assertEq([1234.5].toLocaleString("de-DE", { minimumFractionDigits: 2 }), "1.234,50", "Number element uses forwarded locales/options");
})();

// 3. Warmed JIT checks for Array.prototype.join & toLocaleString.
(function testJitWarmup() {
    function doJoin(a, sep) {
        return a.join(sep);
    }
    for (var i = 0; i < 400; i++) {
        var arr = [1, 2, 3];
        assertEq(doJoin(arr, { toString: function () { arr.length = 1; return "."; } }), "1..", "JIT join length capture");
    }
})();

(typeof print === "function" ? print : console.log)("pass");
