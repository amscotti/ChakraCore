//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Cross-context symbols without a description. A symbol created in another script context of the
// same runtime can reach this context as a value, or only as the name of a property of an object
// from there. In each case Symbol.prototype.description must be undefined for it.
//
// Hosts: ch and V8 alike. In ch a second context is made with WScript.LoadScript(code, 'samethread'),
// which returns that context's global object; the code leaves its objects in globalThis.made. In V8 the
// second context is vm.runInNewContext(code, {}), which returns the completion value, globalThis.made.
// Each prints one line per shape: "<label> -> <result>".
var inNode = typeof WScript === "undefined";
if (typeof print === "undefined") { globalThis.print = function (s) { console.log(s); }; }
var code = [
    "this.made = (function () {",
    "  var sym = Symbol(), empty = Symbol('');",
    "  var plain = {}; plain[sym] = 1; plain[empty] = 2;",
    "  var arr = []; arr[Symbol()] = 3;",
    "  var fn = function () {}; fn[Symbol()] = 4;",
    "  return {",
    "    sym: sym, empty: empty, box: Object(sym), plain: plain, arr: arr, fn: fn, Object: Object,",
    "    make: function () { return Symbol(); },",
    "    makeWith: function () { var o = {}; o[Symbol()] = 5; return o; },",
    "    keysProxy: function (target) { return new Proxy(target, { ownKeys: function (t) { return Reflect.ownKeys(t); } }); },",
    "    getKeys: function (target) { return Object.getOwnPropertySymbols(target); },",
    "  };",
    "})();",
    "this.made;"].join("\n");
var made = inNode ? require("vm").runInNewContext(code, {}) : WScript.LoadScript(code, 'samethread').made;
var out = [];
function line(label, fn) {
    var text;
    try { text = fn(); } catch (e) { text = "threw " + e.name; }
    out.push(label + " -> " + text);
}
function d(sym) { return sym.description === undefined ? "undefined" : JSON.stringify(sym.description); }
function ds(syms) { return "[" + syms.map(d).join(",") + "]"; }

// A. As a value.
line("A1 symbol made there, read here", function () { return d(made.sym); });
line("A2 Symbol('') made there", function () { return d(made.empty); });
line("A3 boxed there, read here", function () { return made.box.description === undefined ? "undefined" : JSON.stringify(made.box.description); });
line("A4 made there by a call from here", function () { return d(made.make()); });
line("A5 String() is unchanged", function () { return String(made.sym) + " " + String(made.empty); });

// B. Only as the name of a property of an object made there.
line("B1 getOwnPropertySymbols(plain)", function () { return ds(Object.getOwnPropertySymbols(made.plain)); });
line("B2 the same names through a proxy made here", function () { return ds(Object.getOwnPropertySymbols(new Proxy(made.plain, {}))); });
line("B3 an array from there", function () { return ds(Object.getOwnPropertySymbols(made.arr)); });
line("B4 a function from there", function () { return ds(Object.getOwnPropertySymbols(made.fn)); });
line("B5 getOwnPropertyDescriptors(plain): names of the result", function () { return ds(Object.getOwnPropertySymbols(Object.getOwnPropertyDescriptors(made.plain))); });
line("B6 an object made there at our request", function () { return ds(Object.getOwnPropertySymbols(made.makeWith())); });
line("B7 names through a proxy made there over it", function () { return ds(Object.getOwnPropertySymbols(made.keysProxy(made.plain))); });

// C. A symbol of this context as the name of a property of an object of this context, listed there.
var mine = Symbol(), mineEmpty = Symbol(""), local = {};
local[mine] = 1; local[mineEmpty] = 2;
line("C1 getOwnPropertySymbols(local) called there, read here", function () { return ds(made.getKeys(local)); });
line("C2 a proxy made there over our object, listed here", function () { return ds(Object.getOwnPropertySymbols(made.keysProxy(local))); });
line("C3 their object with our symbol as a key, listed here", function () { var o = made.Object.create(null); o[mine] = 9; return ds(Object.getOwnPropertySymbols(o)); });

// D. Their symbols as keys of our object, and registered symbols.
var o = {};
o[made.sym] = 1; o[made.empty] = 2;
line("D1 getOwnPropertySymbols(our object) here", function () { return ds(Object.getOwnPropertySymbols(o)); });
line("D2 Symbol.for('') and Symbol.for('x') are not affected", function () { return d(Symbol.for("")) + " " + d(Symbol.for("x")); });

print(out.join("\n"));
