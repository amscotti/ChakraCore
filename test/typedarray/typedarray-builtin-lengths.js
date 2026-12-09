//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

WScript.LoadScriptFile("..\\UnitTestFramework\\UnitTestFramework.js");

// The "length" property of every typed-array built-in function, with the
// attributes { [[Writable]]: false, [[Enumerable]]: false, [[Configurable]]: true }
// (ECMA-262, 17 ECMAScript Standard Built-in Objects). Two values used to be
// wrong in this engine: %TypedArray%.prototype.set was 2 and the abstract
// %TypedArray% constructor was 3. The required values come from the Test262
// files for these functions (TypedArray/prototype/set/length.js: 1;
// TypedArray/length.js, quoting the specification: "The length property of the
// %TypedArray% constructor function is 0"). Every expected value below was
// generated with V8 and agrees with the Test262 length.js tests.

var TypedArray = Object.getPrototypeOf(Int8Array);
var typedArrayPrototype = TypedArray.prototype;

function checkLength(f, expected, label) {
    assert.isTrue(typeof f === "function", label + " is a function");
    var d = Object.getOwnPropertyDescriptor(f, "length");
    assert.areEqual(expected, d.value, label + ".length");
    assert.areEqual(false, d.writable, label + ".length writable");
    assert.areEqual(false, d.enumerable, label + ".length enumerable");
    assert.areEqual(true, d.configurable, label + ".length configurable");
}

var tests = [
    {
        name: "%TypedArray%.prototype methods",
        body: function () {
            // value: number of named arguments in the specification heading
            var methods = {
                set: 1, subarray: 2, at: 1, copyWithin: 2, every: 1, fill: 1, filter: 1, find: 1, findIndex: 1,
                forEach: 1, indexOf: 1, join: 1, lastIndexOf: 1, map: 1, reduce: 1, reduceRight: 1, reverse: 0,
                slice: 2, some: 1, sort: 1, entries: 0, keys: 0, values: 0, includes: 1, toLocaleString: 0,
                toReversed: 0, toSorted: 1, with: 2
            };
            for (var name in methods) {
                checkLength(typedArrayPrototype[name], methods[name], "%TypedArray%.prototype." + name);
            }
            // Every concrete kind shares the same functions.
            var kinds = [Int8Array, Uint8Array, Uint8ClampedArray, Int16Array, Uint16Array, Int32Array, Uint32Array,
                Float32Array, Float64Array, Float16Array, BigInt64Array, BigUint64Array];
            for (var i = 0; i < kinds.length; i++) {
                assert.areEqual(typedArrayPrototype["set"], kinds[i].prototype["set"], kinds[i].name + ".prototype.set is the shared function");
            }
        }
    },
    {
        name: "Uint8Array.prototype methods, the accessors, and the statics",
        body: function () {
            checkLength(Uint8Array.prototype.toBase64, 0, "Uint8Array.prototype.toBase64");
            checkLength(Uint8Array.prototype.toHex, 0, "Uint8Array.prototype.toHex");
            checkLength(Uint8Array.prototype.setFromBase64, 1, "Uint8Array.prototype.setFromBase64");
            checkLength(Uint8Array.prototype.setFromHex, 1, "Uint8Array.prototype.setFromHex");
            checkLength(Uint8Array.fromBase64, 1, "Uint8Array.fromBase64");
            checkLength(Uint8Array.fromHex, 1, "Uint8Array.fromHex");

            var accessors = ["buffer", "byteLength", "byteOffset", "length"];
            for (var i = 0; i < accessors.length; i++) {
                var d = Object.getOwnPropertyDescriptor(typedArrayPrototype, accessors[i]);
                checkLength(d.get, 0, "get %TypedArray%.prototype." + accessors[i]);
                assert.areEqual("get " + accessors[i], d.get.name, "getter name for " + accessors[i]);
                assert.areEqual(undefined, d.set, "no setter for " + accessors[i]);
                assert.areEqual(false, d.enumerable, accessors[i] + " enumerable");
                assert.areEqual(true, d.configurable, accessors[i] + " configurable");
            }

            checkLength(TypedArray.from, 1, "%TypedArray%.from");
            checkLength(TypedArray.of, 0, "%TypedArray%.of");
        }
    },
    {
        name: "constructors",
        body: function () {
            // %TypedArray% ( ) takes no arguments; Int8Array ( object [ , byteOffset [ , length ] ] ) names three.
            checkLength(TypedArray, 0, "%TypedArray%");
            assert.areEqual("TypedArray", TypedArray.name, "%TypedArray%.name");
            var kinds = [Int8Array, Uint8Array, Uint8ClampedArray, Int16Array, Uint16Array, Int32Array, Uint32Array,
                Float32Array, Float64Array, Float16Array, BigInt64Array, BigUint64Array];
            for (var i = 0; i < kinds.length; i++) {
                checkLength(kinds[i], 3, kinds[i].name);
                assert.areEqual(TypedArray.prototype.set, kinds[i].prototype.set, "shared set on " + kinds[i].name);
            }
        }
    },
    {
        name: "Function.prototype.bind uses the length, and set still accepts one or two arguments",
        body: function () {
            var ta = new Int32Array(4);
            assert.areEqual(1, typedArrayPrototype.set.bind(ta).length, "set.bind(ta).length");
            assert.areEqual(0, typedArrayPrototype.set.bind(ta, [1]).length, "set.bind(ta, source).length");
            assert.areEqual(2, typedArrayPrototype.subarray.bind(ta).length, "subarray.bind(ta).length");

            // The change is to the property only: calling set is unchanged.
            assert.areEqual(undefined, ta.set([1, 2]), "set(source)");
            assert.areEqual("1,2,0,0", Array.prototype.join.call(ta, ","), "after set(source)");
            ta.set([7, 8], 2);
            assert.areEqual("1,2,7,8", Array.prototype.join.call(ta, ","), "after set(source, offset)");
            ta.set([5], 3);
            assert.areEqual(5, ta[3], "last element");
            assert.throws(function () { ta.set(); }, TypeError, "set() without a source");
            assert.throws(function () { ta.set([1, 2], 3); }, RangeError, "offset + source length > length");
            assert.areEqual(1, typedArrayPrototype.set.length, "length is unchanged by calls");
            // The property is configurable: once deleted it is gone (the lookup then
            // reaches Function.prototype.length, which is 0). Put it back afterwards.
            var setFunction = typedArrayPrototype.set;
            assert.areEqual(true, delete setFunction.length, "length is configurable");
            assert.areEqual(0, setFunction.length, "no own length left");
            Object.defineProperty(setFunction, "length", { value: 1, writable: false, enumerable: false, configurable: true });
            checkLength(typedArrayPrototype.set, 1, "%TypedArray%.prototype.set (restored)");
        }
    }
];

testRunner.runTests(tests, { verbose: WScript.Arguments[0] != "summary" });
