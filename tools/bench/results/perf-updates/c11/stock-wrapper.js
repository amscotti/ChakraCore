//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Stock configuration, fresh process. A Symbol wrapper used where a string or a property key is wanted.
function line(label, fn) { var v; try { v = String(fn()); } catch (e) { v = "throws " + e.name; } print(label + " -> " + v); }
line("String(Object(Symbol('e')))", function () { return String(Object(Symbol("e"))); });
line("`${Object(Symbol('e'))}`", function () { return `${Object(Symbol("e"))}`; });
line("[Object(Symbol('e'))].join('')", function () { return [Object(Symbol("e"))].join(""); });
line("o[Object(Symbol('e'))] = 1", function () { var o = {}; o[Object(Symbol("e"))] = 1; return "ok"; });
line("({ [Object(Symbol('e'))]: 1 })", function () { return "ok"; });
line("Object.defineProperty(o, Object(Symbol('e')), {value: 1})", function () { return "ok"; });
line("Reflect.set(o, Object(Symbol('e')), 1)", function () { return "ok"; });
line("o[Object(Symbol('e'))] (read)", function () { var o = {}; return o[Object(Symbol("e"))]; });
line("+Object(Symbol('e'))", function () { return +Object(Symbol("e")); });
line("Object(Symbol('e')) * 1", function () { return Object(Symbol("e")) * 1; });
line("Object(Symbol('e')) == Object(Symbol('e'))", function () { return Object(Symbol("e")) == Object(Symbol("e")); });
line("Object(Symbol('e')) == 1", function () { return Object(Symbol("e")) == 1; });
line("JSON.stringify(Object(Symbol('e')))", function () { return JSON.stringify(Object(Symbol("e"))); });
line("Number(Object(Symbol('e')))", function () { return Number(Object(Symbol("e"))); });
line("Object(Symbol('e')).toString()", function () { return Object(Symbol("e")).toString(); });
line("Object(Symbol('e')).valueOf() === symbol", function () { var s = Symbol("e"); return Object(s).valueOf() === s; });
line("Object(Symbol('e')) == 'Symbol(e)'", function () { return Object(Symbol("e")) == "Symbol(e)"; });
line("[Object(Symbol('e'))] == 'Symbol(e)' (array to string via join?)", function () { return [Object(Symbol("e"))] == "Symbol(e)"; });
line("'' + [Object(Symbol('e'))]", function () { return "" + [Object(Symbol("e"))]; });
line("new Error(Object(Symbol('e'))).message", function () { return new Error(Object(Symbol("e"))).message; });
line("`x${Object(Symbol('e'))}y`", function () { return `x${Object(Symbol("e"))}y`; });
