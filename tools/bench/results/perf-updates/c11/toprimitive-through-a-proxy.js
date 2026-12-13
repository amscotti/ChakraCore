//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Fresh process: nothing here defines a property named toString, valueOf, @@toPrimitive or
// @@toStringTag on any object. An object's prototype chain contains a Proxy whose get trap hands
// out @@toPrimitive. ToPrimitive must fetch @@toPrimitive from the object, for every kind of
// object, and call it with the hint. V8: every line is "p:<hint>" (the equality line: false).
function line(label, fn) { var v; try { v = String(fn()); } catch (e) { v = "throws " + e.name; } print(label + " -> " + v); }
var prim = function (hint) { return "p:" + hint; };
var viaGet = { get: function (t, k) { return k === Symbol.toPrimitive ? prim : undefined; }, has: function () { return false; } };
function conv(label, o) {
  line(label + ": `${o}`", function () { return `${o}`; });
  line(label + ": String(o)", function () { return String(o); });
  line(label + ": o * 1", function () { return o * 1; });
  line(label + ": '' + o", function () { return "" + o; });
  line(label + ": o == 42", function () { return o == 42; });
}
var proxy = new Proxy({}, viaGet);
conv("plain object", Object.setPrototypeOf({}, proxy));
conv("plain object, proxy two links up", Object.create(Object.setPrototypeOf({}, proxy)));
conv("array", Object.setPrototypeOf([], proxy));
conv("function", Object.setPrototypeOf(function () {}, proxy));
conv("Symbol wrapper", Object.setPrototypeOf(Object(Symbol("d")), proxy));
conv("Number wrapper", Object.setPrototypeOf(Object(5), proxy));
conv("String wrapper", Object.setPrototypeOf(Object("q"), proxy));
conv("Boolean wrapper", Object.setPrototypeOf(Object(true), proxy));
conv("BigInt wrapper", Object.setPrototypeOf(Object(7n), proxy));
