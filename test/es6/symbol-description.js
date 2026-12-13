//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// Symbol.prototype.description returns a symbol's [[Description]]: the string it was created
// with, or undefined for Symbol() and Symbol(undefined). Symbol("") has the empty string.
// The engine could not tell the two apart: a symbol keeps its description as the name of a
// property record, and Symbol() used to get one named by the empty string, as Symbol("") does,
// so the getter returned "" for both. The record now says whether the symbol has a description.
// Expected values are V8's (Node 26.5), with the same case code run there.

var failures = [], checks = 0;
function show(v) { return v === undefined ? "undefined" : JSON.stringify(v); }
function expect(label, fn, expected) {
    checks++;
    var actual;
    try { actual = fn(); } catch (e) { failures.push(label + ": threw " + e.name + " (" + e.message + "), expected " + show(expected)); return; }
    if (show(actual) !== show(expected)) { failures.push(label + ": got " + show(actual) + ", expected " + show(expected)); }
}
function expectThrows(label, fn) {
    checks++;
    try { var result = fn(); } catch (e) {
        if (e instanceof TypeError) { return; }
        failures.push(label + ": threw " + e.name + " instead of TypeError"); return;
    }
    failures.push(label + ": returned " + show(result) + ", expected TypeError");
}

// 1. No description.
expect("Symbol().description", function () { return Symbol().description; }, undefined);
expect("typeof Symbol().description", function () { return typeof Symbol().description; }, "undefined");
expect("Symbol(undefined).description", function () { return Symbol(undefined).description; }, undefined);
expect("Symbol(void 0).description", function () { return Symbol(void 0).description; }, undefined);
expect("Symbol(...[]).description (no argument at all)", function () { return Symbol.apply(null, []).description; }, undefined);
expect("Symbol('', undefined).description: a second argument is ignored", function () { return Symbol("", undefined).description; }, "");
expect("Symbol(undefined, 'x').description", function () { return Symbol(undefined, "x").description; }, undefined);

// 2. The empty string is a description.
expect("Symbol('').description", function () { return Symbol("").description; }, "");
expect("typeof Symbol('').description", function () { return typeof Symbol("").description; }, "string");
expect("Symbol('').description is not undefined", function () { return Symbol("").description === undefined; }, false);
expect("Symbol().description is not the empty string", function () { return Symbol().description === ""; }, false);
expect("Symbol().description !== Symbol('').description", function () { return Symbol().description === Symbol("").description; }, false);
expect("Symbol([]).description: ToString([]) is the empty string", function () { return Symbol([]).description; }, "");
expect("Symbol([undefined]).description: ToString([undefined]) is the empty string", function () { return Symbol([undefined]).description; }, "");

// 3. Descriptions are the ToString of the argument.
expect("Symbol('x').description", function () { return Symbol("x").description; }, "x");
expect("Symbol(null).description", function () { return Symbol(null).description; }, "null");
expect("Symbol(1).description", function () { return Symbol(1).description; }, "1");
expect("Symbol(true).description", function () { return Symbol(true).description; }, "true");
expect("Symbol(-0).description", function () { return Symbol(-0).description; }, "0");
expect("Symbol({toString}).description: toString runs once", function () { var calls = 0, d = Symbol({ toString: function () { calls++; return "made"; } }).description; return [d, calls]; }, ["made", 1]);
expectThrows("Symbol(Symbol()) throws: a symbol cannot be converted to a string", function () { Symbol(Symbol()); });
expectThrows("Symbol(Symbol('x')) throws", function () { Symbol(Symbol("x")); });
expect("the argument is converted once, before anything else", function () { var log = []; Symbol({ toString: function () { log.push("toString"); return "d"; } }); return log.join(); }, "toString");

// 4. Wrappers.
expect("Object(Symbol()).description", function () { return Object(Symbol()).description; }, undefined);
expect("Object(Symbol(undefined)).description", function () { return Object(Symbol(undefined)).description; }, undefined);
expect("Object(Symbol('')).description", function () { return Object(Symbol("")).description; }, "");
expect("Object(Symbol('x')).description", function () { return Object(Symbol("x")).description; }, "x");

// 5. The getter itself.
var descriptor = Object.getOwnPropertyDescriptor(Symbol.prototype, "description");
expect("the property is an accessor", function () { return [typeof descriptor.get, typeof descriptor.set]; }, ["function", "undefined"]);
expect("accessor attributes", function () { return [descriptor.enumerable, descriptor.configurable]; }, [false, true]);
expect("getter name", function () { return descriptor.get.name; }, "get description");
expect("getter.call(Symbol())", function () { return descriptor.get.call(Symbol()); }, undefined);
expect("getter.call(Symbol('x'))", function () { return descriptor.get.call(Symbol("x")); }, "x");
expect("getter.call(Object(Symbol()))", function () { return descriptor.get.call(Object(Symbol())); }, undefined);
expect("getter.call(Object(Symbol('')))", function () { return descriptor.get.call(Object(Symbol(""))); }, "");
expectThrows("getter.call({})", function () { descriptor.get.call({}); });
expectThrows("getter.call('x')", function () { descriptor.get.call("x"); });
expectThrows("getter.call(undefined)", function () { descriptor.get.call(undefined); });
expectThrows("getter.call(null)", function () { descriptor.get.call(null); });
expect("(1).description is an ordinary missing property, not the getter", function () { return (1).description; }, undefined);
expectThrows("getter.call(1)", function () { descriptor.get.call(1); });

// 6. Symbols the engine creates have their description.
expect("well-known symbols", function () { return [Symbol.iterator.description, Symbol.toStringTag.description, Symbol.hasInstance.description, Symbol.matchAll.description, Symbol.asyncIterator.description]; }, ["Symbol.iterator", "Symbol.toStringTag", "Symbol.hasInstance", "Symbol.matchAll", "Symbol.asyncIterator"]);
expect("every well-known symbol has a description", function () { return Object.getOwnPropertyNames(Symbol).filter(function (n) { return typeof Symbol[n] === "symbol"; }).every(function (n) { return Symbol[n].description === "Symbol." + n; }); }, true);
expect("Symbol.for('k').description", function () { return Symbol.for("round3-description-k").description; }, "round3-description-k");
expect("Symbol.for('').description", function () { return Symbol.for("").description; }, "");
expect("Symbol.for(undefined).description", function () { return Symbol.for(undefined).description; }, "undefined");
expect("Symbol.keyFor still finds the key", function () { var s = Symbol.for("round3-description-k"); return [Symbol.keyFor(s), s === Symbol.for("round3-description-k")]; }, ["round3-description-k", true]);
expect("Symbol.keyFor(Symbol())", function () { return Symbol.keyFor(Symbol()); }, undefined);

// 7. Nothing else about the two symbols changes.
expect("String(Symbol()) and String(Symbol(''))", function () { return [String(Symbol()), String(Symbol(""))]; }, ["Symbol()", "Symbol()"]);
expect("toString()", function () { return [Symbol().toString(), Symbol("").toString(), Symbol("x").toString()]; }, ["Symbol()", "Symbol()", "Symbol(x)"]);
expect("typeof", function () { return [typeof Symbol(), typeof Symbol("")]; }, ["symbol", "symbol"]);
expect("two Symbol() are distinct, and distinct from Symbol('')", function () { var a = Symbol(), b = Symbol(), c = Symbol(""); return [a === b, a === c, b === c, a === a]; }, [false, false, false, true]);
expect("description does not affect identity: a works as a property key", function () { var s = Symbol(), o = {}; o[s] = 1; var t = Symbol(""); o[t] = 2; return [o[s], o[t], Object.getOwnPropertySymbols(o).length, Object.getOwnPropertySymbols(o)[0] === s]; }, [1, 2, 2, true]);
expect("value equality", function () { return [Symbol() == Symbol(), Symbol("a").toString() === Symbol("a").toString()]; }, [false, true]);
expect("JSON.stringify skips symbol values", function () { return JSON.stringify({ a: Symbol(), b: 1 }); }, '{"b":1}');
expect("Object.prototype.toString", function () { return Object.prototype.toString.call(Symbol()); }, "[object Symbol]");

// 8. Another realm's symbols: the getter runs where the symbol lives.
var other = WScript.LoadScript("this.Symbol", 'samethread');
expect("other realm: Symbol().description", function () { return other.Symbol().description; }, undefined);
expect("other realm: Symbol('').description", function () { return other.Symbol("").description; }, "");
expect("other realm: Object(Symbol()).description", function () { return other.Object(other.Symbol()).description; }, undefined);
expect("other realm: our getter on their symbol", function () { return descriptor.get.call(other.Symbol()); }, undefined);
expect("other realm: their getter on our symbol", function () { return other.Object.getOwnPropertyDescriptor(other.Symbol.prototype, "description").get.call(Symbol("here")); }, "here");

// 9. Another script context of the same runtime. A symbol is one property record that every context
// maps to a symbol of its own, so a symbol made there keeps its (missing) description when it
// arrives here as a value and when it arrives only as the name of a property of an object of
// that context. WScript.LoadScript(code, 'samethread') returns the global object of the new
// context; the code leaves its objects in globalThis.made.
var made = WScript.LoadScript([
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
    "this.made;"].join("\n"), 'samethread').made;
function described(symbols) { var out = []; for (var i = 0; i < symbols.length; i++) { out.push(symbols[i].description === undefined ? "undefined" : symbols[i].description); } return out; }
expect("their symbol as a value", function () { return made.sym.description; }, undefined);
expect("their Symbol('') as a value", function () { return made.empty.description; }, "");
expect("their boxed symbol", function () { return made.box.description; }, undefined);
expect("made there by a call from here", function () { return made.make().description; }, undefined);
expect("String() of their symbols", function () { return [String(made.sym), String(made.empty)]; }, ["Symbol()", "Symbol()"]);
expect("names of their object: getOwnPropertySymbols", function () { return described(Object.getOwnPropertySymbols(made.plain)); }, ["undefined", ""]);
expect("their object's names through a proxy made here", function () { return described(Object.getOwnPropertySymbols(new Proxy(made.plain, {}))); }, ["undefined", ""]);
expect("names of their array", function () { return described(Object.getOwnPropertySymbols(made.arr)); }, ["undefined"]);
expect("names of their function", function () { return described(Object.getOwnPropertySymbols(made.fn)); }, ["undefined"]);
expect("names of the descriptors object of their object", function () { return described(Object.getOwnPropertySymbols(Object.getOwnPropertyDescriptors(made.plain))); }, ["undefined", ""]);
expect("names of an object they made at our request", function () { return described(Object.getOwnPropertySymbols(made.makeWith())); }, ["undefined"]);
expect("their names through a proxy made there", function () { return described(Object.getOwnPropertySymbols(made.keysProxy(made.plain))); }, ["undefined", ""]);
var mine = Symbol(), mineEmpty = Symbol(""), local = {};
local[mine] = 1; local[mineEmpty] = 2;
expect("our object's names, listed there", function () { return described(made.getKeys(local)); }, ["undefined", ""]);
expect("our object behind a proxy made there, listed here", function () { return described(Object.getOwnPropertySymbols(made.keysProxy(local))); }, ["undefined", ""]);
expect("their object with our symbol as a key", function () { var o = made.Object.create(null); o[mine] = 9; return described(Object.getOwnPropertySymbols(o)); }, ["undefined"]);
expect("their symbols as keys of our object", function () { var o = {}; o[made.sym] = 1; o[made.empty] = 2; return described(Object.getOwnPropertySymbols(o)); }, ["undefined", ""]);

// 10. Warmed up: the callers are JIT-compiled.
function warmed() { return [Symbol().description, Symbol("").description, Object(Symbol()).description, Symbol(undefined).description]; }
var ok = true;
for (var i = 0; i < 400; i++) { var r = warmed(); if (!(r[0] === undefined && r[1] === "" && r[2] === undefined && r[3] === undefined)) { ok = false; break; } }
expect("after 400 rounds", function () { return ok; }, true);

// SetFunctionName distinguishes an absent description from an empty string.
function checkNames(label, key, name) {
    expect(label, function () {
        var pair = Object.getOwnPropertyDescriptor({ get [key]() {}, set [key](v) {} }, key);
        return [({ [key]() {} })[key].name, ({ [key]: function () {} })[key].name,
                pair.get.name, pair.set.name];
    }, [name, name, "get " + name, "set " + name]);
}
checkNames("no description", Symbol(), "");
checkNames("empty description", Symbol(""), "[]");
checkNames("empty registered description", Symbol.for(""), "[]");
checkNames("other realm empty description", made.empty, "[]");
checkNames("nonempty description", Symbol("x"), "[x]");

// Symbol.prototype.description must return a plain string, not a PropertyString backed by the Symbol's PropertyRecord.
(function () {
    var s1 = Symbol("foo"), d1 = s1.description, o1 = {};
    o1[d1] = 42;
    expect("description key writes string property", function () {
        return [typeof d1, d1 === "foo", o1["foo"], o1[s1], Object.keys(o1).join(","), Object.getOwnPropertySymbols(o1).length];
    }, ["string", true, 42, undefined, "foo", 0]);

    var s2 = Symbol(""), d2 = s2.description, o2 = {};
    o2[d2] = 99;
    expect("empty description key writes empty string property", function () {
        return [d2 === "", o2[""], o2[s2], Object.keys(o2).join(","), Object.getOwnPropertySymbols(o2).length];
    }, [true, 99, undefined, "", 0]);
})();

if (failures.length) {
    throw new Error(failures.length + " of " + checks + " checks failed:\n" + failures.join("\n"));
}
print("pass");
