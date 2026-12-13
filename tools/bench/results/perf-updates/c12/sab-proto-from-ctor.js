//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// The [[Prototype]] of a SharedArrayBuffer made with a newTarget of another script context
// (ES2025 10.1.14 GetPrototypeFromConstructor): newTarget.prototype when it is an object, else the
// SharedArrayBuffer.prototype of GetFunctionRealm(newTarget). Each line prints its check's value.
// A realm is a real second script context: WScript.LoadScript(s, 'samethread').
var other = WScript.LoadScript('', 'samethread');
function line(label, fn) { var v; try { v = fn(); } catch (e) { v = "throws " + e.name; } print(label + " -> " + v); }
function protoIs(ctor, args, newTarget, expected) { var o = Reflect.construct(ctor, args, newTarget); return [Object.getPrototypeOf(o) === expected, o.byteLength, o instanceof other.SharedArrayBuffer, o instanceof SharedArrayBuffer].join(","); }
function foreignCtor(protoValue) { var c = new other.Function(); c.prototype = protoValue; return c; }
var here = new Function(); here.prototype = null;

line("foreign newTarget, prototype null: proto is other's, byteLength, instanceof other, instanceof here", function () { return protoIs(SharedArrayBuffer, [8], foreignCtor(null), other.SharedArrayBuffer.prototype); });
line("foreign newTarget, prototype 5", function () { return protoIs(SharedArrayBuffer, [8], foreignCtor(5), other.SharedArrayBuffer.prototype); });
line("foreign newTarget, prototype undefined", function () { return protoIs(SharedArrayBuffer, [8], foreignCtor(undefined), other.SharedArrayBuffer.prototype); });
line("foreign newTarget, prototype an object of this realm", function () { var p = {}; return Object.getPrototypeOf(Reflect.construct(SharedArrayBuffer, [8], foreignCtor(p))) === p; });
line("foreign newTarget, prototype an object of the other realm", function () { var p = other.Object.create(null); return Object.getPrototypeOf(Reflect.construct(SharedArrayBuffer, [8], foreignCtor(p))) === p; });
line("other.SharedArrayBuffer as newTarget", function () { return protoIs(SharedArrayBuffer, [8], other.SharedArrayBuffer, other.SharedArrayBuffer.prototype); });
line("bound other.Function as newTarget (no prototype)", function () { var b = other.Function.bind(null); return protoIs(SharedArrayBuffer, [8], b, other.SharedArrayBuffer.prototype); });
line("Proxy of a foreign function with prototype false as newTarget", function () { var c = foreignCtor(false); return protoIs(SharedArrayBuffer, [8], new Proxy(c, {}), other.SharedArrayBuffer.prototype); });
line("foreign newTarget, growable", function () { var o = Reflect.construct(SharedArrayBuffer, [8, { maxByteLength: 16 }], foreignCtor(null)); return [Object.getPrototypeOf(o) === other.SharedArrayBuffer.prototype, o.byteLength, o.growable, o.maxByteLength].join(","); });
line("same realm, newTarget with prototype null", function () { return protoIs(SharedArrayBuffer, [8], here, SharedArrayBuffer.prototype); });
line("same realm, new SharedArrayBuffer(8)", function () { return protoIs(SharedArrayBuffer, [8], SharedArrayBuffer, SharedArrayBuffer.prototype); });
line("same realm, subclass", function () { var S = new Function("return class extends SharedArrayBuffer {}")(); var o = new S(8); return [Object.getPrototypeOf(o) === S.prototype, o.byteLength, o instanceof SharedArrayBuffer].join(","); });
line("subclass defined in the other realm", function () { var S = new other.Function("return class extends SharedArrayBuffer {}")(); var o = new S(8); return [Object.getPrototypeOf(o) === S.prototype, o.byteLength, o instanceof other.SharedArrayBuffer].join(","); });
line("Object.prototype.toString of the foreign-prototype one", function () { return Object.prototype.toString.call(Reflect.construct(SharedArrayBuffer, [8], foreignCtor(null))); });
line("Atomics.load on it", function () { var o = Reflect.construct(SharedArrayBuffer, [8], foreignCtor(null)); return Atomics.load(new Int32Array(o), 0); });
line("same shapes with ArrayBuffer, for comparison: null, bound, proxy", function () {
    return [protoIs(ArrayBuffer, [8], foreignCtor(null), other.ArrayBuffer.prototype), protoIs(ArrayBuffer, [8], other.Function.bind(null), other.ArrayBuffer.prototype), protoIs(ArrayBuffer, [8], new Proxy(foreignCtor(false), {}), other.ArrayBuffer.prototype)].join(" | ");
});
