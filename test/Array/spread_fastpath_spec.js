//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// Spec and ownership tests for Array / call spread fast paths.
// Prints "pass" on success and throws on any mismatch.

var failures = [];
var checks = 0;

function assertEq(label, actual, expected) {
    checks++;
    if (actual !== expected) {
        if (typeof actual === "number" && typeof expected === "number" &&
            actual !== actual && expected !== expected) {
            return;
        }
        failures.push(label + ": got " + String(actual) + ", expected " + String(expected));
    }
}

function assertSameValue(label, actual, expected) {
    checks++;
    if (actual !== expected) {
        if (actual !== actual && expected !== expected) {
            return;
        }
        failures.push(label + ": got " + String(actual) + ", expected " + String(expected));
        return;
    }
    if (actual === 0 && (1 / actual) !== (1 / expected)) {
        failures.push(label + ": signed zero mismatch");
    }
}

function assertArraySame(label, actual, expected) {
    assertEq(label + ".isArray", Array.isArray(actual), true);
    assertEq(label + ".length", actual.length, expected.length);
    for (var i = 0; i < expected.length; i++) {
        if (i in expected) {
            assertEq(label + "[" + i + "] in", i in actual, true);
            assertSameValue(label + "[" + i + "]", actual[i], expected[i]);
        } else {
            assertEq(label + "[" + i + "] hole", i in actual, false);
        }
    }
}

function assertThrows(label, ErrorCtor, fn) {
    checks++;
    try {
        var res = fn();
        failures.push(label + ": returned " + String(res) + ", expected " + ErrorCtor.name);
    } catch (e) {
        if (!(e instanceof ErrorCtor)) {
            failures.push(label + ": threw " + e.name + " (" + e.message + "), expected " + ErrorCtor.name);
        }
    }
}

function collect() {
    return Array.prototype.slice.call(arguments);
}

// 1. Snapshot order: [...a, mutateA()] must snapshot a BEFORE mutateA() runs.
(function testSnapshotOrder() {
    function makeInt() { var a = [1, 2, 3, 4]; a.push(5); return a; }
    function makeFloat() { var a = [1.5, -0, NaN, Infinity]; a.push(2.5); return a; }
    function makeVar() { var a = [{ x: 1 }, "s", true, null, undefined]; return a; }

    var a1 = makeInt();
    var r1 = [...a1, (a1[0] = 99, a1.push(6), 100)];
    assertArraySame("snapshot int mutate+push", r1, [1, 2, 3, 4, 5, 100]);
    assertArraySame("snapshot int source mutated", a1, [99, 2, 3, 4, 5, 6]);

    var a2 = makeInt();
    var r2 = [...a2, (a2.length = 1, 77)];
    assertArraySame("snapshot int truncate", r2, [1, 2, 3, 4, 5, 77]);

    var a3 = makeInt();
    var r3 = [...a3, (delete a3[2], 88)];
    assertArraySame("snapshot int delete", r3, [1, 2, 3, 4, 5, 88]);

    var a4 = makeInt();
    var r4 = [...a4, (a4[1] = 1.25, a4[2] = "str", 55)];
    assertArraySame("snapshot int->float->var transition", r4, [1, 2, 3, 4, 5, 55]);

    var a5 = makeFloat();
    var r5 = [...a5, (a5[1] = 42, a5.pop(), "end")];
    assertArraySame("snapshot float mutate", r5, [1.5, -0, NaN, Infinity, 2.5, "end"]);

    var a6 = makeVar();
    var r6 = [...a6, (a6[0] = "changed", a6.length = 0, "done")];
    assertEq("snapshot var obj identity", r6[0].x, 1);
    assertArraySame("snapshot var tail", r6.slice(1), ["s", true, null, undefined, "done"]);

    var order = [];
    var a7 = [10, 20];
    var r7 = [
        (order.push("first"), "F"),
        ...(order.push("spreadEval"), a7),
        (order.push("mutate"), a7[0] = 999, "L")
    ];
    assertArraySame("mixed eval order result", r7, ["F", 10, 20, "L"]);
    assertArraySame("mixed eval order trace", order, ["first", "spreadEval", "mutate"]);

    // Call spread snapshot order: fn(...a, mutateA())
    var a8 = [7, 8, 9];
    var rc = collect(...a8, (a8[1] = -1, a8.push(10), 11));
    assertArraySame("call spread snapshot order", rc, [7, 8, 9, 11]);
})();

// 2. Dense arrays across sizes (0, inline <= 64, out-of-line > 64) and kinds.
(function testDenseKindsAndSizes() {
    var sizes = [0, 1, 2, 3, 15, 64, 65, 200, 2000];
    for (var s = 0; s < sizes.length; s++) {
        var n = sizes[s];
        var ints = [];
        var floats = [];
        var vars = [];
        for (var i = 0; i < n; i++) {
            ints.push((i % 2 === 0) ? i : -i);
            floats.push(i === 0 ? -0 : (i % 7 === 0 ? NaN : i + 0.25));
            vars.push({ idx: i });
        }

        var cInts = [...ints];
        assertArraySame("dense int size=" + n, cInts, ints);
        cInts[0] = -999999;
        cInts.push(123456);
        assertEq("dense int copy independence size=" + n, ints.length, n);
        if (n > 0) {
            assertEq("dense int source[0] untouched size=" + n, ints[0], 0);
        }

        var cFloats = [...floats];
        assertArraySame("dense float size=" + n, cFloats, floats);
        cFloats.push("converted");
        assertEq("dense float copy independence size=" + n, floats.length, n);

        var cVars = [...vars];
        assertArraySame("dense var size=" + n, cVars, vars);
        cVars.push("extra");
        assertEq("dense var copy independence size=" + n, vars.length, n);

        // Call spread on small and medium sizes
        if (n <= 200) {
            assertArraySame("call spread int size=" + n, collect(...ints), ints);
            assertArraySame("call spread float size=" + n, collect(...floats), floats);
            assertArraySame("call spread var size=" + n, collect(...vars), vars);
        }
    }

    // CopyOnAccess literal arrays
    var coa = [10, 20, 30, 40, 50];
    var coaCopy = [...coa];
    assertArraySame("CopyOnAccess spread", coaCopy, [10, 20, 30, 40, 50]);
    coa[0] = 11;
    assertEq("CopyOnAccess copy independent", coaCopy[0], 10);

    // Int32 boundary values and Float64 special values
    var intEdges = [-2147483648, -1, 0, 1, 2147483647];
    assertArraySame("int32 edges", [...intEdges], intEdges);
    var floatEdges = [-Infinity, -1.7976931348623157e+308, -5e-324, -0, 0, NaN, Infinity];
    assertArraySame("float64 edges", [...floatEdges], floatEdges);
})();

// 3. Mixed literals, multiple spreads, empty spreads, and elisions (holes).
(function testMixedMultipleAndElisions() {
    var emptyInt = [];
    var emptyFloat = [1.5]; emptyFloat.length = 0;
    var ints = [1, 2, 3];
    var floats = [4.5, -0, NaN];
    var objs = [{ a: 1 }, "z"];

    assertArraySame("empty int spread", [...emptyInt], []);
    assertArraySame("empty float spread", [...emptyFloat], []);
    assertArraySame("multi empty spread", [...emptyInt, ...emptyFloat, ...[]], []);
    assertArraySame("empty+val+empty", [...emptyInt, 9, ...emptyFloat], [9]);
    assertArraySame("mixed int+float+obj", [0, ...ints, 99, ...floats, ...objs, 100], [0, 1, 2, 3, 99, 4.5, -0, NaN, objs[0], "z", 100]);

    var withHoles = [, ...ints, , ...objs, ,];
    var expectedWithHoles = [, 1, 2, 3, , objs[0], "z", ,];
    assertArraySame("mixed with holes", withHoles, expectedWithHoles);

    var leadingHoleEmpty = [, ...emptyInt];
    assertEq("leading hole + empty len", leadingHoleEmpty.length, 1);
    assertEq("leading hole + empty 0 in", 0 in leadingHoleEmpty, false);

    var trailingHoleEmpty = [...emptyInt, ,];
    assertEq("empty + trailing hole len", trailingHoleEmpty.length, 1);
    assertEq("empty + trailing hole 0 in", 0 in trailingHoleEmpty, false);

    // Multi-spread of large dense arrays
    var big1 = [];
    var big2 = [];
    for (var i = 0; i < 500; i++) {
        big1.push(i);
        big2.push(i + 0.5);
    }
    var bigMixed = [-1, ...big1, -2, ...big2, -3];
    assertEq("bigMixed length", bigMixed.length, 1003);
    assertEq("bigMixed[0]", bigMixed[0], -1);
    assertEq("bigMixed[500]", bigMixed[500], 499);
    assertEq("bigMixed[501]", bigMixed[501], -2);
    assertEq("bigMixed[502]", bigMixed[502], 0.5);
    assertEq("bigMixed[1002]", bigMixed[1002], -3);
})();

// 4. Custom Symbol.iterator, getter Symbol.iterator mutating receiver, and %ArrayIteratorPrototype%.next.
(function testCustomIteratorsAndGetters() {
    // Getter for [Symbol.iterator] that mutates the array from dense to holey/different values.
    var getterMutate = [1, 2, 3, 4];
    Object.defineProperty(getterMutate, Symbol.iterator, {
        configurable: true,
        get: function () {
            delete this[1];
            this[0] = 100;
            this.push(5);
            return Array.prototype.values;
        }
    });
    assertArraySame("Symbol.iterator getter mutates array", [...getterMutate], [100, undefined, 3, 4, 5]);
    assertArraySame("call spread Symbol.iterator getter mutates", collect(...[1, 2, 3].map(function (x) { return x; })), [1, 2, 3]);

    // Custom Array.prototype[Symbol.iterator]
    var origDesc = Object.getOwnPropertyDescriptor(Array.prototype, Symbol.iterator);
    try {
        Array.prototype[Symbol.iterator] = function () {
            var i = this.length;
            var self = this;
            return {
                next: function () {
                    i--;
                    return i >= 0 ? { value: self[i], done: false } : { value: undefined, done: true };
                }
            };
        };
        assertArraySame("custom Array.prototype[Symbol.iterator]", [...[1, 2, 3]], [3, 2, 1]);
        assertArraySame("custom Array.prototype[Symbol.iterator] mixed", [0, ...[1, 2], 9], [0, 2, 1, 9]);
        assertArraySame("custom Array.prototype[Symbol.iterator] call", collect(...[1, 2, 3]), [3, 2, 1]);
    } finally {
        Object.defineProperty(Array.prototype, Symbol.iterator, origDesc);
    }

    // Custom %ArrayIteratorPrototype%.next (including getter & deletion)
    var iterProto = Object.getPrototypeOf([][Symbol.iterator]());
    var nextDesc = Object.getOwnPropertyDescriptor(iterProto, "next");
    try {
        iterProto.next = function () { return { value: undefined, done: true }; };
        assertArraySame("replaced ArrayIteratorPrototype.next", [...[1, 2, 3]], []);

        var calls = 0;
        Object.defineProperty(iterProto, "next", {
            configurable: true,
            get: function () {
                calls++;
                return function () { return { value: undefined, done: true }; };
            }
        });
        assertArraySame("getter ArrayIteratorPrototype.next", [...[1, 2, 3]], []);
        assertEq("getter ArrayIteratorPrototype.next invoked", calls >= 1, true);
    } finally {
        Object.defineProperty(iterProto, "next", nextDesc);
    }

    // Deleted %ArrayIteratorPrototype%.next inheriting from Object.prototype.next
    try {
        delete iterProto.next;
        Object.prototype.next = function () { return { value: undefined, done: true }; };
        assertArraySame("deleted next -> Object.prototype.next", [...[1, 2, 3]], []);
    } finally {
        delete Object.prototype.next;
        Object.defineProperty(iterProto, "next", nextDesc);
    }

    // Non-callable Symbol.iterator throws TypeError
    var bad = [1, 2, 3];
    bad[Symbol.iterator] = 123;
    assertThrows("non-callable Symbol.iterator", TypeError, function () { return [...bad]; });
})();

// 5. Holey / sparse arrays with prototype elements & getters.
(function testHoleyAndSparsePrototypeGetters() {
    var holey = [10, , 30];
    var proto = [];
    Object.setPrototypeOf(holey, proto);
    var getterLog = [];
    Object.defineProperty(proto, 1, {
        configurable: true,
        get: function () {
            getterLog.push("proto[1]");
            holey[2] = 300;
            return 20;
        }
    });
    assertArraySame("holey with proto getter", [...holey], [10, 20, 300]);
    assertArraySame("holey proto getter log", getterLog, ["proto[1]"]);

    // Trailing hole via Array(3)
    var sparse = new Array(3);
    sparse[0] = 1;
    var apDesc = Object.getOwnPropertyDescriptor(Array.prototype, 2);
    try {
        Object.defineProperty(Array.prototype, 2, {
            configurable: true,
            get: function () { return 99; }
        });
        assertArraySame("Array(3) trailing hole on Array.prototype", [...sparse], [1, undefined, 99]);
        assertEq("spread fills holes as concrete elements", 1 in [...sparse], true);
    } finally {
        if (apDesc) {
            Object.defineProperty(Array.prototype, 2, apDesc);
        } else {
            delete Array.prototype[2];
        }
    }

    // ES5Array (accessor on own index)
    var es5 = [1, 2, 3];
    Object.defineProperty(es5, 1, {
        configurable: true,
        get: function () { es5[2] = 33; return 22; }
    });
    assertArraySame("ES5Array getter", [...es5], [1, 22, 33]);
})();

// 6. TypedArray, Proxy, and Cross-Realm arrays.
(function testTypedArrayProxyCrossRealm() {
    var i8 = new Int8Array([-128, 0, 127]);
    var u8c = new Uint8ClampedArray([0, 255, 42]);
    var i32 = new Int32Array([-100000, 0, 100000]);
    var f64 = new Float64Array([-0, NaN, 3.5]);
    var emptyTa = new Int32Array(0);

    assertArraySame("Int8Array spread", [...i8], [-128, 0, 127]);
    assertArraySame("Uint8ClampedArray spread", [...u8c], [0, 255, 42]);
    assertArraySame("Int32Array spread", [...i32], [-100000, 0, 100000]);
    assertArraySame("Float64Array spread", [...f64], [-0, NaN, 3.5]);
    assertArraySame("empty TypedArray spread", [...emptyTa], []);
    assertArraySame("mixed TypedArray spread", ["a", ...i32, "b"], ["a", -100000, 0, 100000, "b"]);
    assertArraySame("call TypedArray spread", collect(...f64), [-0, NaN, 3.5]);

    // Proxy around an array
    var trapLog = [];
    var target = [10, 20, 30];
    var proxy = new Proxy(target, {
        get: function (t, prop, receiver) {
            trapLog.push(String(prop));
            return Reflect.get(t, prop, receiver);
        }
    });
    assertArraySame("Proxy array spread", [...proxy], [10, 20, 30]);
    assertEq("Proxy trapped Symbol(Symbol.iterator)", trapLog.indexOf("Symbol(Symbol.iterator)") !== -1, true);
    assertArraySame("Proxy call spread", collect(...proxy), [10, 20, 30]);

    // Cross-realm arrays and cross-realm iterators
    var other = WScript.LoadScript(
        "var xInt = [1, 2, 3];\n" +
        "var xFloat = [1.5, -0, NaN];\n" +
        "var xObj = [{ k: 'v' }, 'hello'];\n" +
        "var xEmpty = [];\n",
        "samethread"
    );
    assertArraySame("cross-realm int", [...other.xInt], [1, 2, 3]);
    assertArraySame("cross-realm float", [...other.xFloat], [1.5, -0, NaN]);
    assertEq("cross-realm obj[0].k", [...other.xObj][0].k, "v");
    assertEq("cross-realm obj[1]", [...other.xObj][1], "hello");
    assertArraySame("cross-realm empty", [...other.xEmpty], []);
    assertArraySame("cross-realm mixed", [0, ...other.xInt, 4], [0, 1, 2, 3, 4]);
    assertArraySame("cross-realm call spread", collect(...other.xInt), [1, 2, 3]);
})();

// 7. JIT warmup + GC stress across spread paths.
(function testJitAndGcStress() {
    function copyInt(a) { return [...a]; }
    function copyFloat(a) { return [...a]; }
    function copyVar(a) { return [...a]; }
    function copyMixed(a, b) { return [0, ...a, 1, ...b, 2]; }
    function callInt(a) { return collect(...a); }
    function callFloat(a) { return collect(...a); }

    var ints = [];
    var floats = [];
    var objs = [];
    for (var i = 0; i < 120; i++) {
        ints.push(i);
        floats.push(i + 0.5);
        objs.push({ v: i });
    }

    for (var iter = 0; iter < 500; iter++) {
        var r1 = copyInt(ints);
        var r2 = copyFloat(floats);
        var r3 = copyVar(objs);
        var r4 = copyMixed(ints, floats);
        var r5 = callInt(ints);
        var r6 = callFloat(floats);
        if (iter === 0 || iter === 499) {
            assertEq("jit r1 len", r1.length, 120);
            assertEq("jit r1[119]", r1[119], 119);
            assertEq("jit r2[119]", r2[119], 119.5);
            assertEq("jit r3[119].v", r3[119].v, 119);
            assertEq("jit r4 len", r4.length, 243);
            assertEq("jit r5[119]", r5[119], 119);
            assertEq("jit r6[119]", r6[119], 119.5);
        }
    }

    // GC pressure with live snapshots held across allocations
    var kept = [];
    for (var g = 0; g < 150; g++) {
        var src = [];
        for (var j = 0; j < 200; j++) {
            src.push({ id: g * 1000 + j });
        }
        var snap = [...src, (src.length = 0, { id: -g })];
        if (g % 10 === 0) {
            kept.push(snap);
        }
    }
    for (var k = 0; k < kept.length; k++) {
        assertEq("gc kept[" + k + "] len", kept[k].length, 201);
        assertEq("gc kept[" + k + "][0].id", kept[k][0].id, k * 10000);
        assertEq("gc kept[" + k + "][200].id", kept[k][200].id, -(k * 10));
    }
})();

if (failures.length > 0) {
    throw new Error(failures.length + " of " + checks + " checks failed:\n" + failures.join("\n"));
}
print("pass");
