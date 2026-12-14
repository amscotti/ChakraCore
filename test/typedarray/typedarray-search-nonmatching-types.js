//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

WScript.LoadScriptFile("..\\UnitTestFramework\\UnitTestFramework.js");

function detach(buffer) {
    WScript.SerializeObject(buffer, [buffer]);
}

var numericCtors = [
    Int8Array, Uint8Array, Uint8ClampedArray,
    Int16Array, Uint16Array, Int32Array, Uint32Array,
    Float32Array, Float64Array, Float16Array
];

var bigIntCtors = [BigInt64Array, BigUint64Array];

var tests = [
    {
        name: "Non-matching primitive and object search values short-circuit after fromIndex coercion",
        body: function () {
            var sym = Symbol("ta");
            var poisonSearch = {
                valueOf: function () { throw new Error("search valueOf must not run"); },
                toString: function () { throw new Error("search toString must not run"); }
            };
            var nonNumbers = [
                "0", "1", "", "NaN", "undefined",
                {}, poisonSearch, sym,
                new Number(0), new Number(1), new String("1"),
                0n, 1n, true, false, null, undefined, [], [1]
            ];

            for (var i = 0; i < numericCtors.length; i++) {
                var Ctor = numericCtors[i];
                var ta = new Ctor([0, 1, 2, 3]);
                for (var j = 0; j < nonNumbers.length; j++) {
                    var needle = nonNumbers[j];
                    assert.areEqual(-1, ta.indexOf(needle), Ctor.name + " indexOf nonNumber[" + j + "]");
                    assert.areEqual(-1, ta.indexOf(needle, 1), Ctor.name + " indexOf from 1");
                    assert.areEqual(-1, ta.indexOf(needle, -2), Ctor.name + " indexOf from -2");
                    assert.areEqual(-1, ta.indexOf(needle, 10), Ctor.name + " indexOf from 10");
                    assert.areEqual(false, ta.includes(needle), Ctor.name + " includes");
                    assert.areEqual(false, ta.includes(needle, 1), Ctor.name + " includes from 1");
                    assert.areEqual(false, ta.includes(needle, -2), Ctor.name + " includes from -2");
                    assert.areEqual(false, ta.includes(needle, 10), Ctor.name + " includes from 10");
                    assert.areEqual(-1, ta.lastIndexOf(needle), Ctor.name + " lastIndexOf");
                    assert.areEqual(-1, ta.lastIndexOf(needle, 2), Ctor.name + " lastIndexOf from 2");
                    assert.areEqual(-1, ta.lastIndexOf(needle, -2), Ctor.name + " lastIndexOf from -2");
                    assert.areEqual(-1, ta.lastIndexOf(needle, -10), Ctor.name + " lastIndexOf from -10");
                }
                // Omitted searchElement behaves as undefined.
                assert.areEqual(-1, ta.indexOf(), Ctor.name + " indexOf()");
                assert.areEqual(false, ta.includes(), Ctor.name + " includes()");
                assert.areEqual(-1, ta.lastIndexOf(), Ctor.name + " lastIndexOf()");
            }

            var nonBigInts = [
                0, 1, -0, NaN, Infinity,
                "0", "1", "1n", "",
                {}, poisonSearch, sym,
                new Number(1), Object(1n),
                true, false, null, undefined, [], [1n]
            ];

            for (var k = 0; k < bigIntCtors.length; k++) {
                var BCtor = bigIntCtors[k];
                var bta = new BCtor([0n, 1n, 2n, 3n]);
                for (var m = 0; m < nonBigInts.length; m++) {
                    var bNeedle = nonBigInts[m];
                    assert.areEqual(-1, bta.indexOf(bNeedle), BCtor.name + " indexOf");
                    assert.areEqual(-1, bta.indexOf(bNeedle, 1), BCtor.name + " indexOf from 1");
                    assert.areEqual(false, bta.includes(bNeedle), BCtor.name + " includes");
                    assert.areEqual(false, bta.includes(bNeedle, 1), BCtor.name + " includes from 1");
                    assert.areEqual(-1, bta.lastIndexOf(bNeedle), BCtor.name + " lastIndexOf");
                    assert.areEqual(-1, bta.lastIndexOf(bNeedle, 2), BCtor.name + " lastIndexOf from 2");
                }
                assert.areEqual(1, bta.indexOf(1n), BCtor.name + " matching BigInt indexOf");
                assert.areEqual(true, bta.includes(2n), BCtor.name + " matching BigInt includes");
                assert.areEqual(3, bta.lastIndexOf(3n), BCtor.name + " matching BigInt lastIndexOf");
            }
        }
    },
    {
        name: "fromIndex coercion order and side effects are preserved for non-matching search",
        body: function () {
            var ta = new Int32Array([1, 2, 3]);
            var bta = new BigInt64Array([1n, 2n, 3n]);
            var empty = new Int32Array(0);
            var calls = 0;

            assert.areEqual(-1, ta.indexOf("1", { valueOf: function () { calls++; return 0; } }));
            assert.areEqual(false, ta.includes("1", { valueOf: function () { calls++; return 0; } }));
            assert.areEqual(-1, ta.lastIndexOf("1", { valueOf: function () { calls++; return 2; } }));
            assert.areEqual(-1, bta.indexOf(1, { valueOf: function () { calls++; return 0; } }));
            assert.areEqual(false, bta.includes(1, { valueOf: function () { calls++; return 0; } }));
            assert.areEqual(-1, bta.lastIndexOf(1, { valueOf: function () { calls++; return 2; } }));
            assert.areEqual(6, calls, "fromIndex coerced once per call");

            // Empty TypedArray must return before coercing fromIndex.
            var throwingFromIndex = { valueOf: function () { throw new RangeError("should not run on empty"); } };
            assert.areEqual(-1, empty.indexOf("1", throwingFromIndex));
            assert.areEqual(false, empty.includes("1", throwingFromIndex));
            assert.areEqual(-1, empty.lastIndexOf("1", throwingFromIndex));

            // Non-empty TypedArray must throw from fromIndex even when search cannot match.
            assert.throws(function () { ta.indexOf("1", throwingFromIndex); }, RangeError);
            assert.throws(function () { ta.includes("1", throwingFromIndex); }, RangeError);
            assert.throws(function () { ta.lastIndexOf("1", throwingFromIndex); }, RangeError);
            assert.throws(function () { bta.indexOf(1, Symbol("bad")); }, TypeError);
            assert.throws(function () { bta.includes(1, Symbol("bad")); }, TypeError);
            assert.throws(function () { bta.lastIndexOf(1, Symbol("bad")); }, TypeError);
        }
    },
    {
        name: "Detached buffer during fromIndex coercion",
        body: function () {
            function makeAndTest(Ctor, search, method, fromVal, expected) {
                var ta = new Ctor(4);
                var fromObj = {
                    valueOf: function () {
                        detach(ta.buffer);
                        return fromVal;
                    }
                };
                assert.areEqual(expected, ta[method](search, fromObj),
                    Ctor.name + "." + method + "(" + String(search) + ", " + fromVal + ") after detach");
            }

            for (var i = 0; i < numericCtors.length; i++) {
                var Ctor = numericCtors[i];
                makeAndTest(Ctor, undefined, "indexOf", 0, -1);
                makeAndTest(Ctor, undefined, "lastIndexOf", 3, -1);
                makeAndTest(Ctor, undefined, "includes", 0, true);
                makeAndTest(Ctor, undefined, "includes", -1, true);
                makeAndTest(Ctor, undefined, "includes", 4, false);
                makeAndTest(Ctor, undefined, "includes", Infinity, false);
                makeAndTest(Ctor, "0", "includes", 0, false);
                makeAndTest(Ctor, null, "includes", 0, false);
                makeAndTest(Ctor, {}, "includes", 0, false);
                makeAndTest(Ctor, Symbol("x"), "includes", 0, false);
                makeAndTest(Ctor, new Number(0), "includes", 0, false);
                makeAndTest(Ctor, 0n, "includes", 0, false);
                makeAndTest(Ctor, 0, "includes", 0, false);
            }

            for (var k = 0; k < bigIntCtors.length; k++) {
                var BCtor = bigIntCtors[k];
                makeAndTest(BCtor, undefined, "indexOf", 0, -1);
                makeAndTest(BCtor, undefined, "lastIndexOf", 3, -1);
                makeAndTest(BCtor, undefined, "includes", 0, true);
                makeAndTest(BCtor, undefined, "includes", -1, true);
                makeAndTest(BCtor, undefined, "includes", 4, false);
                makeAndTest(BCtor, "0", "includes", 0, false);
                makeAndTest(BCtor, 0, "includes", 0, false);
                makeAndTest(BCtor, 0n, "includes", 0, false);
                makeAndTest(BCtor, Object(0n), "includes", 0, false);
            }
        }
    },
    {
        name: "Resizable ArrayBuffer shrunk or grown during fromIndex coercion",
        body: function () {
            // Length-tracking Int32Array
            var rab = new ArrayBuffer(16, { maxByteLength: 32 });
            var track = new Int32Array(rab);

            assert.areEqual(true, track.includes(undefined, { valueOf: function () { rab.resize(8); return 0; } }),
                "tracking shrink from 0 includes(undefined)");
            rab.resize(16);
            assert.areEqual(true, track.includes(undefined, { valueOf: function () { rab.resize(8); return 1; } }),
                "tracking shrink from 1 (< liveLength) includes(undefined)");
            rab.resize(16);
            assert.areEqual(true, track.includes(undefined, { valueOf: function () { rab.resize(8); return 3; } }),
                "tracking shrink from 3 (>= liveLength, < capturedLength) includes(undefined)");
            rab.resize(16);
            assert.areEqual(false, track.includes(undefined, { valueOf: function () { rab.resize(8); return 4; } }),
                "tracking shrink from 4 (== capturedLength) includes(undefined)");
            rab.resize(16);
            assert.areEqual(false, track.includes("0", { valueOf: function () { rab.resize(8); return 0; } }),
                "tracking shrink includes(\"0\")");
            rab.resize(16);
            assert.areEqual(-1, track.indexOf(undefined, { valueOf: function () { rab.resize(8); return 0; } }),
                "tracking shrink indexOf(undefined)");
            rab.resize(16);
            assert.areEqual(-1, track.lastIndexOf(undefined, { valueOf: function () { rab.resize(8); return 3; } }),
                "tracking shrink lastIndexOf(undefined)");
            rab.resize(16);
            assert.areEqual(false, track.includes(undefined, { valueOf: function () { rab.resize(32); return 0; } }),
                "tracking grow includes(undefined)");
            rab.resize(16);
            assert.areEqual(false, track.includes(undefined, { valueOf: function () { rab.resize(4); rab.resize(16); return 0; } }),
                "tracking shrink then regrow includes(undefined)");

            // Length-tracking BigInt64Array
            var brab = new ArrayBuffer(32, { maxByteLength: 64 });
            var btrack = new BigInt64Array(brab);
            assert.areEqual(true, btrack.includes(undefined, { valueOf: function () { brab.resize(16); return 0; } }),
                "BigInt tracking shrink includes(undefined)");
            brab.resize(32);
            assert.areEqual(false, btrack.includes(0, { valueOf: function () { brab.resize(16); return 0; } }),
                "BigInt tracking shrink includes(0)");
            brab.resize(32);
            assert.areEqual(-1, btrack.indexOf(undefined, { valueOf: function () { brab.resize(16); return 0; } }),
                "BigInt tracking shrink indexOf(undefined)");
            brab.resize(32);
            assert.areEqual(-1, btrack.lastIndexOf(undefined, { valueOf: function () { brab.resize(16); return 3; } }),
                "BigInt tracking shrink lastIndexOf(undefined)");

            // Fixed-length view going out of bounds
            var rab2 = new ArrayBuffer(32, { maxByteLength: 64 });
            var fixed = new Int32Array(rab2, 16, 4);
            assert.areEqual(true, fixed.includes(undefined, { valueOf: function () { rab2.resize(8); return 0; } }),
                "fixed OOB from 0 includes(undefined)");
            rab2.resize(32);
            assert.areEqual(false, fixed.includes(undefined, { valueOf: function () { rab2.resize(8); return 4; } }),
                "fixed OOB from 4 includes(undefined)");
            rab2.resize(32);
            assert.areEqual(false, fixed.includes("0", { valueOf: function () { rab2.resize(8); return 0; } }),
                "fixed OOB includes(\"0\")");
            rab2.resize(32);
            assert.areEqual(-1, fixed.indexOf(undefined, { valueOf: function () { rab2.resize(8); return 0; } }),
                "fixed OOB indexOf(undefined)");
            rab2.resize(32);
            assert.areEqual(-1, fixed.lastIndexOf(undefined, { valueOf: function () { rab2.resize(8); return 3; } }),
                "fixed OOB lastIndexOf(undefined)");
        }
    },
    {
        name: "Cross-realm undefined matches includes(undefined) after detach",
        body: function () {
            if (typeof WScript !== "undefined" && WScript.LoadScript) {
                var other = WScript.LoadScript("var undef = undefined;", "samethread");
                var ta = new Int32Array(4);
                assert.areEqual(false, ta.includes(other.undef), "cross-realm undefined on attached TA");
                assert.areEqual(true, ta.includes(other.undef, {
                    valueOf: function () { detach(ta.buffer); return 0; }
                }), "cross-realm undefined on detached TA");
            }
        }
    }
];

testRunner.runTests(tests, { verbose: WScript.Arguments[0] != "summary" });
