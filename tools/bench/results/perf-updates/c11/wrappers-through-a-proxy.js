//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Fresh process: no object ever receives a property named toString, valueOf or @@toPrimitive here.
// Wrappers of each kind whose own prototype is a Proxy that hands out toString and valueOf from its
// get trap. ToPrimitive must consult the wrapper's prototype chain for every kind of wrapper.
function line(label, fn) { var v; try { v = String(fn()); } catch (e) { v = "throws " + e.name; } print(label + " -> " + v); }
var ts = function () { return "s"; }, vo = function () { return 42; };
var prim = function (hint) { return "p:" + hint; };
var handler = { get: function (t, k) { return k === "toString" ? ts : k === "valueOf" ? vo : k === Symbol.toPrimitive ? prim : undefined; }, has: function () { return false; } };
function wrap(v, withPrim) { var w = Object(v); Object.setPrototypeOf(w, new Proxy({}, withPrim ? handler : { get: function (t, k) { return k === "toString" ? ts : k === "valueOf" ? vo : undefined; } })); return w; }
function both(label, value) {
  line(label + ": `${w}`", function () { return `${wrap(value)}`; });
  line(label + ": String(w)", function () { return String(wrap(value)); });
  line(label + ": w * 1", function () { return wrap(value) * 1; });
  line(label + ": w == 42", function () { return wrap(value) == 42; });
  line(label + ": [w].join('')", function () { return [wrap(value)].join(""); });
  line(label + ": with @@toPrimitive on the proxy: `${w}` and w * 1", function () { var w = wrap(value, true); return `${w}` + "," + (w * 1); });
}
both("Symbol", Symbol("d"));
both("Number", 5);
both("String", "q");
both("Boolean", true);
both("BigInt", 7n);
line("Date: `${w}` with proxy methods", function () { var w = new Date(0); Object.setPrototypeOf(w, new Proxy({}, { get: function (t, k) { return k === "toString" ? ts : k === "valueOf" ? vo : undefined; } })); return `${w}`; });
line("Date: w * 1 with proxy methods", function () { var w = new Date(0); Object.setPrototypeOf(w, new Proxy({}, { get: function (t, k) { return k === "toString" ? ts : k === "valueOf" ? vo : undefined; } })); return w * 1; });
line("Date: with @@toPrimitive on the proxy: `${w}` and w * 1", function () { var w = new Date(0); Object.setPrototypeOf(w, new Proxy({}, handler)); return `${w}` + "," + (w * 1); });
