//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

WScript.LoadScriptFile("..\\UnitTestFramework\\UnitTestFramework.js");

// Array.prototype.indexOf / includes / slice / splice and the typed-array
// methods that share JavascriptArray::GetFromIndex, with a start argument
// below the int64 range. Converting such a double to int64 was undefined
// behaviour (it happened to produce 0 on ARM64 and x64); the start now clamps
// to 0 before any conversion. Expected values were generated with V8.

var a = [1, 2, 3, 2, 1], t = new Int32Array([1, 2, 3, 2, 1]);
var below = [-Infinity, -Number.MAX_VALUE, -1e300, -Math.pow(2, 63), -Math.pow(2, 63) - 1e15, -Math.pow(2, 80), -Math.pow(2, 62)];

function join(x) { return Array.prototype.join.call(x, ","); }

var tests = [
    {
        name: "a start below the int64 range is 0 for indexOf, includes and lastIndexOf, on arrays and typed arrays",
        body: function () {
            for (var i = 0; i < below.length; i++) {
                var v = below[i], label = "start " + v;
                assert.areEqual(1, a.indexOf(2, v), label + " array indexOf");
                assert.areEqual(true, a.includes(2, v), label + " array includes");
                assert.areEqual(-1, a.lastIndexOf(2, v), label + " array lastIndexOf");
                assert.areEqual(-1, a.indexOf(9, v), label + " array indexOf absent");
                assert.areEqual(false, a.includes(9, v), label + " array includes absent");
                assert.areEqual(1, t.indexOf(2, v), label + " typed indexOf");
                assert.areEqual(true, t.includes(2, v), label + " typed includes");
                assert.areEqual(-1, t.lastIndexOf(2, v), label + " typed lastIndexOf");
                assert.areEqual(0, [2, 1, 2].indexOf(2, v), label + " match at 0");
                assert.areEqual(-1, [2, 1, 2].lastIndexOf(2, v), label + " lastIndexOf match at 0 is below the start");
            }
        }
    },
    {
        name: "slice, splice and subarray with a start below the int64 range",
        body: function () {
            assert.areEqual("1,2,3,2,1", join(a.slice(-Infinity)), "slice(-Infinity)");
            assert.areEqual("1,2,3,2,1", join(a.slice(-1e300)), "slice(-1e300)");
            assert.areEqual("", join(a.slice(-1e300, -1e300)), "slice(-1e300, -1e300)");
            assert.areEqual("1,2,3,2,1", join(a.slice(-Infinity, Infinity)), "slice(-Infinity, Infinity)");
            assert.areEqual("1,2", join(a.slice(-Infinity, 2)), "slice(-Infinity, 2)");
            assert.areEqual("1,2,3,2,1", join(t.slice(-Infinity)), "typed slice(-Infinity)");
            assert.areEqual("1,2", join(t.slice(-1e300, 2)), "typed slice(-1e300, 2)");
            assert.areEqual("1,2", join(t.subarray(-Infinity, 2)), "subarray(-Infinity, 2)");
            assert.areEqual(5, t.subarray(-1e300).length, "subarray(-1e300).length");
            assert.areEqual(20, t.subarray(-Infinity).byteLength, "subarray(-Infinity).byteLength");

            var b = a.slice();
            assert.areEqual("", join(b.splice(-Infinity, 0)), "splice(-Infinity, 0) removes nothing");
            assert.areEqual("1,2,3,2,1", join(b), "untouched");
            assert.areEqual("1", join(b.splice(-1e300, 1)), "splice(-1e300, 1) removes the first element");
            assert.areEqual("2,3,2,1", join(b), "after removing the first element");
            assert.areEqual("", join(b.splice(-Infinity, 0, 9)), "splice(-Infinity, 0, 9) inserts at 0");
            assert.areEqual("9,2,3,2,1", join(b), "after inserting at 0");
            assert.areEqual("9,2", join(b.splice(-1e300, 2, 7, 8)), "splice(-1e300, 2, 7, 8) replaces the first two");
            assert.areEqual("7,8,3,2,1", join(b), "after replacing the first two");
        }
    },
    {
        name: "positive and near-boundary starts, and coerced start values",
        body: function () {
            assert.areEqual(-1, a.indexOf(2, Infinity), "indexOf(2, Infinity)");
            assert.areEqual(false, a.includes(2, Infinity), "includes(2, Infinity)");
            assert.areEqual(3, a.lastIndexOf(2, Infinity), "lastIndexOf(2, Infinity)");
            assert.areEqual(-1, a.lastIndexOf(2, -Infinity), "lastIndexOf(2, -Infinity)");
            assert.areEqual("", join(a.slice(Infinity)), "slice(Infinity)");
            assert.areEqual("", join(a.slice(Infinity, -Infinity)), "slice(Infinity, -Infinity)");
            // The adjacent binary64 values have different spacing across -2^63.
            assert.areEqual(1, a.indexOf(2, -Math.pow(2, 63) + 1024), "indexOf just inside the int64 range");
            assert.areEqual(1, a.indexOf(2, -Math.pow(2, 63) - 2048), "indexOf just outside the int64 range");
            assert.areEqual(3, a.indexOf(2, -3), "indexOf(-3)");
            assert.areEqual("2,1", join(a.slice(-2)), "slice(-2)");
            assert.areEqual(1, a.indexOf(2, { valueOf: function () { return -Infinity; } }), "valueOf returning -Infinity");
            assert.areEqual(1, Array.prototype.indexOf.call({ 0: 1, 1: 2, length: 2 }, 2, -Infinity), "generic object indexOf");
            assert.areEqual(true, Array.prototype.includes.call({ 0: 1, 1: 2, length: 2 }, 2, -1e300), "generic object includes");
        }
    }
];

testRunner.runTests(tests, { verbose: WScript.Arguments[0] != "summary" });
