//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// Spreading an Array must run the array's own iterator method. The engine may
// read a dense array directly only when that method is the built-in values
// function and the array iterator's next is unmodified; every other iterator
// method has to be called. With JS built-ins enabled, "compiled from the same
// library code as values" was mistaken for "is values", so keys, entries,
// forEach, Math.max and another realm's values were all skipped and the
// array's own elements were spread instead.
//
// Expected values follow GetIterator and IteratorToList (call the method, then
// iterate what it returns; a non-object result is a TypeError) and match V8.
// The file is registered with the default library and with -JsBuiltIn-, so it
// pins both implementations of Array.prototype. It prints "pass" on success
// (the runner's rule for a test without a baseline) and throws otherwise.

function collect() { return Array.prototype.slice.call(arguments); }
function C() { this.args = Array.prototype.slice.call(arguments); }

var failures = [], checks = 0;
function show(v) { return JSON.stringify(v); }
function expect(label, fn, expected) {
    checks++;
    var actual;
    try { actual = show(fn()); } catch (e) { actual = "threw " + e.name; }
    if (actual !== show(expected)) {
        failures.push(label + ": got " + actual + ", expected " + show(expected));
    }
}
function expectThrows(label, fn) {
    checks++;
    try {
        var result = fn();
    } catch (e) {
        if (e instanceof TypeError) { return; }
        failures.push(label + ": threw " + e.name + " (" + e.message + ") instead of TypeError");
        return;
    }
    failures.push(label + ": returned " + show(result) + ", expected TypeError");
}
function dense() { return [1, 2, 3]; }
function allForms(label, a, expected) {
    expect(label + " f(...a)", function () { return collect(...a); }, expected);
    expect(label + " [...a]", function () { return [...a]; }, expected);
    expect(label + " new C(...a)", function () { return new C(...a).args; }, expected);
}
function allFormsThrow(label, a) {
    expectThrows(label + " f(...a)", function () { collect(...a); });
    expectThrows(label + " [...a]", function () { return [...a]; });
    expectThrows(label + " new C(...a)", function () { return new C(...a); });
}

// 1. A function that is not values, installed as the iterator method of a dense array.
var wrong = ["forEach", "indexOf", "filter", "some", "reduce", "every", "includes"];
var i, name, a;
for (i = 0; i < wrong.length; i++) {
    name = wrong[i];
    a = dense();
    a[Symbol.iterator] = Array.prototype[name];
    allFormsThrow("own " + name, a);
}
a = dense();
a[Symbol.iterator] = Math.max;
allFormsThrow("own Math.max", a);
a = dense();
a[Symbol.iterator] = Math.min;
allFormsThrow("own Math.min", a);

// 2. Other iterator methods of the same library run and produce their own elements.
a = dense();
a[Symbol.iterator] = Array.prototype.keys;
allForms("own keys", a, [0, 1, 2]);
a = dense();
a[Symbol.iterator] = Array.prototype.entries;
allForms("own entries", a, [[0, 1], [1, 2], [2, 3]]);

// 3. The same on Array.prototype: every array is affected.
var iteratorDesc = Object.getOwnPropertyDescriptor(Array.prototype, Symbol.iterator);
try {
    Object.defineProperty(Array.prototype, Symbol.iterator, { value: Array.prototype.keys, writable: true, enumerable: false, configurable: true });
    allForms("Array.prototype keys", dense(), [0, 1, 2]);
    Object.defineProperty(Array.prototype, Symbol.iterator, { value: Array.prototype.forEach, writable: true, enumerable: false, configurable: true });
    allFormsThrow("Array.prototype forEach", dense());
    Object.defineProperty(Array.prototype, Symbol.iterator, { value: Math.max, writable: true, enumerable: false, configurable: true });
    allFormsThrow("Array.prototype Math.max", dense());
} finally {
    Object.defineProperty(Array.prototype, Symbol.iterator, iteratorDesc);
}

// 4. Another realm's values function is not this realm's: it is called, with
//    the iterator of its own realm.
var other = WScript.LoadScript(
    "var proto = Object.getPrototypeOf([][Symbol.iterator]());\n" +
    "var n = 0;\n" +
    "proto.next = function () {\n" +
    "    if (n > 2) { n = 0; }\n" +
    "    n++; return n <= 2 ? { value: 'X' + n, done: false } : { value: undefined, done: true };\n" +
    "};\n", 'samethread');
a = dense();
a[Symbol.iterator] = other.Array.prototype.values;
allForms("other realm's values", a, ["X1", "X2"]);

// 5. Controls: values is still the array's values, and the paths that must not be skipped.
allForms("default iterator", dense(), [1, 2, 3]);
a = dense();
a[Symbol.iterator] = Array.prototype.values;
allForms("own values", a, [1, 2, 3]);
a = dense();
a[Symbol.iterator] = function () { return [this === a ? "Z" : "this"][Symbol.iterator](); };
allForms("user function", a, ["Z"]);

var proto = Object.getPrototypeOf([][Symbol.iterator]()), nextDesc = Object.getOwnPropertyDescriptor(proto, "next");
try {
    var n = 0;
    proto.next = function () {
        if (n > 2) { n = 0; }
        n++; return n <= 2 ? { value: 'Y' + n, done: false } : { value: undefined, done: true };
    };
    allForms("replaced next", dense(), ["Y1", "Y2"]);
} finally {
    Object.defineProperty(proto, "next", nextDesc);
}
allForms("restored next", dense(), [1, 2, 3]);

// 6. A typed array's spread follows its iterator method too.
var ta = new Int32Array([1, 2, 3]);
ta[Symbol.iterator] = Array.prototype.keys;
expect("typed array keys", function () { return collect(...ta); }, [0, 1, 2]);

// Default values must validate the view; a custom iterator is still authoritative.
var buffer = new ArrayBuffer(4, { maxByteLength: 4 });
var fixed = new Uint8Array(buffer, 0, 4);
var tracking = new Uint8Array(buffer, 2);
buffer.resize(2);
allFormsThrow("shrunken fixed view", fixed);
allForms("empty tracking view at end", tracking, []);
buffer.resize(1);
allFormsThrow("tracking view past end", tracking);
fixed[Symbol.iterator] = function () { return [42][Symbol.iterator](); };
allForms("custom iterator on shrunken view", fixed, [42]);
delete fixed[Symbol.iterator];
buffer.resize(4);
allForms("fixed view back in bounds", fixed, [0, 0, 0, 0]);

// 7. Warmed up: the callers are JIT-compiled and the library functions have run often.
function warmedKeys() { var b = dense(); b[Symbol.iterator] = Array.prototype.keys; return collect(...b); }
function warmedValues() { var b = dense(); return collect(...b); }
var ok = true;
for (i = 0; i < 400; i++) {
    if (show(warmedKeys()) !== show([0, 1, 2]) || show(warmedValues()) !== show([1, 2, 3])) { ok = false; break; }
}
expect("after 400 rounds", function () { return ok; }, true);

if (failures.length) {
    throw new Error(failures.length + " of " + checks + " checks failed:\n" + failures.join("\n"));
}
print("pass");
