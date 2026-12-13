//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Fresh process. A Symbol wrapper whose own prototype is a Proxy that hands out toString and valueOf
// from its get trap: no object ever gets a property with one of those names, so nothing switches the
// engine's shortcuts for wrappers off. ToPrimitive must still consult the wrapper's prototype chain.
function line(label, fn) { var v; try { v = String(fn()); } catch (e) { v = "throws " + e.name; } print(label + " -> " + v); }
var ts = function () { return "s"; }, vo = function () { return 42; };
var handler = { get: function (t, k) { return k === "toString" ? ts : k === "valueOf" ? vo : undefined; }, has: function () { return false; } };
function wrap() { var w = Object(Symbol("d")); Object.setPrototypeOf(w, new Proxy({}, handler)); return w; }
line("proxy prototype: `${w}` (hint string)", function () { return `${wrap()}`; });
line("proxy prototype: String(w)", function () { return String(wrap()); });
line("proxy prototype: w * 1 (hint number)", function () { return wrap() * 1; });
line("proxy prototype: w == 42 (hint default)", function () { return wrap() == 42; });
line("proxy prototype: +w", function () { return +wrap(); });
line("proxy prototype: property key", function () { var o = {}; o[wrap()] = 1; return Object.getOwnPropertyNames(o); });
line("proxy prototype: [w].join('')", function () { return [wrap()].join(""); });
line("proxy prototype: w + ''", function () { return wrap() + ""; });
