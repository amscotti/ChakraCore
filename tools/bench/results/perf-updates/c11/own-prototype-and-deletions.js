//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Each case runs first in its own process? No: one process, but nothing here ever assigns toString,
// valueOf or @@toPrimitive by setProperty or defineProperty before the cases that must not trip the
// engine's override flags. (Cases that do are at the end.)
var out = [];
function line(label, fn) { var v; try { v = JSON.stringify(fn()); } catch (e) { v = "throws " + e.name; } out.push(label + " -> " + v); }
// A. Symbol.prototype[@@toPrimitive] deleted, nothing else changed.
var stock = Symbol.prototype[Symbol.toPrimitive];
delete Symbol.prototype[Symbol.toPrimitive];
line("A1 deleted: o[wrapper] key name", function () { var o = {}; o[Object(Symbol("d"))] = 1; return Object.getOwnPropertyNames(o); });
line("A2 deleted: o[wrapper] symbols", function () { var o = {}; o[Object(Symbol("d"))] = 1; return Object.getOwnPropertySymbols(o).length; });
line("A3 deleted: `${wrapper}`", function () { return `${Object(Symbol("d"))}`; });
line("A4 deleted: wrapper == 123 (valueOf is stock)", function () { return Object(Symbol("d")) == 123; });
line("A5 deleted: Reflect.apply with wrapper as this arg? n/a; wrapper + ''", function () { return Object(Symbol("d")) + ""; });
line("A6 deleted: [] + [wrapper]", function () { return [Object(Symbol("d"))].join("|"); });
Symbol.prototype[Symbol.toPrimitive] = stock;
// B. A Symbol wrapper whose own prototype is an object literal with methods (no defineProperty, no assignment).
line("B1 own proto literal: `${wrapper}`", function () { var w = Object(Symbol("d")); Object.setPrototypeOf(w, { toString: function () { return "s"; }, valueOf: function () { 42; } }); return `${w}`; });
line("B2 own proto literal: String(wrapper)", function () { var w = Object(Symbol("d")); Object.setPrototypeOf(w, { toString: function () { return "s"; }, valueOf: function () { 42; } }); return String(w); });
line("B3 own proto literal, no methods: `${wrapper}` (TypeError expected)", function () { var w = Object(Symbol("d")); Object.setPrototypeOf(w, { x: 1 }); return `${w}`; });
line("B4 own proto literal, no methods: wrapper * 1", function () { var w = Object(Symbol("d")); Object.setPrototypeOf(w, { x: 1 }); return w * 1; });
line("B5 own proto Object.prototype: `${wrapper}` (TypeError expected: no toString)", function () { var w = Object(Symbol("d")); Object.setPrototypeOf(w, Object.prototype); return `${w}`; });
// C. The same shapes for a Number wrapper.
line("C1 Number, own proto literal: `${wrapper}`", function () { var w = Object(5); Object.setPrototypeOf(w, { toString: function () { return "s"; }, valueOf: function () { 42; } }); return `${w}`; });
line("C2 Number, own proto no methods: `${wrapper}` (TypeError expected)", function () { var w = Object(5); Object.setPrototypeOf(w, { x: 1 }); return `${w}`; });
line("C3 Number, own proto no methods: wrapper * 1", function () { var w = Object(5); Object.setPrototypeOf(w, { x: 1 }); return w * 1; });
// D. For a Date.
line("D1 Date, own proto literal: `${wrapper}`", function () { var w = new Date(0); Object.setPrototypeOf(w, { toString: function () { return "s"; }, valueOf: function () { 42; } }); return `${w}`; });
line("D2 Date, own proto no methods: date * 1", function () { var w = new Date(0); Object.setPrototypeOf(w, { x: 1 }); return w * 1; });
print(out.join("\n"));
