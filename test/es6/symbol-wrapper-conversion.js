//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// A Symbol wrapper is converted like any other object. ToPrimitive looks @@toPrimitive up on the
// wrapper's prototype chain and, when there is none to call, falls back to OrdinaryToPrimitive:
// valueOf then toString for the number and default hints, toString then valueOf for the string
// hint, each fetched when it is called. Symbol.prototype's own @@toPrimitive returns the symbol for
// every hint, so with it in place every conversion of a wrapper throws a TypeError, as it would for
// the symbol.
//
// The engine had two shortcuts for Symbol wrappers that skipped all of that. In `ToString` the wrapper
// became its symbol's descriptive string, so `String(Object(Symbol('e')))`, a template literal,
// `Array.prototype.join` and `new Error(wrapper)` gave `"Symbol(e)"` where a `TypeError` is due, and
// with `@@toPrimitive` deleted and `toString` replaced the replacement did not run. In `ToPrimitive`
// the wrapper became its symbol unless a side-effect flag was set, and that flag is set by the
// definition of a property named toString, valueOf or @@toPrimitive. This file needs such
// definitions, so the flag is set in it from compile time on; the behaviour with the flag unset is
// covered by test/es6/symbol-wrapper-unflagged.js.
//
// Every expectation is V8's (Node 26.5); the file runs there through a shim that provides `print`.

var failures = [], checks = 0;
function show(v) { return v === undefined ? "undefined" : JSON.stringify(v); }
function expect(label, fn, expected) {
    checks++;
    var actual;
    try { actual = fn(); } catch (e) { failures.push(label + ": threw " + e.name + " (" + e.message + "), expected " + show(expected)); return; }
    if (show(actual) !== show(expected)) { failures.push(label + ": got " + show(actual) + ", expected " + show(expected)); }
}
function expectThrows(label, fn, name) {
    checks++;
    try { var result = fn(); } catch (e) {
        if (e instanceof name) { return; }
        failures.push(label + ": threw " + e.name + " instead of " + name.name); return;
    }
    failures.push(label + ": returned " + show(result) + ", expected " + name.name);
}
function box(value, prototype) { var w = Object(value); if (prototype !== undefined) { Object.setPrototypeOf(w, prototype); } return w; }
function names(o) { return Object.getOwnPropertyNames(o); }

// 1. The default configuration: Symbol.prototype as it comes.
expect("default: String(Symbol('d')) gives the text", function () { return String(Symbol("d")); }, "Symbol(d)");
expectThrows("default: String(Object(Symbol('d'))) throws TypeError", function () { String(box(Symbol("d"))); }, TypeError);
expectThrows("default: template literal throws TypeError", function () { `${box(Symbol("d"))}`; }, TypeError);
expectThrows("default: String(Object(Symbol())) throws TypeError", function () { String(box(Symbol())); }, TypeError);
expectThrows("default: [wrapper].join throws TypeError", function () { [box(Symbol("d"))].join(","); }, TypeError);
expectThrows("default: new Error(wrapper) throws TypeError", function () { new Error(box(Symbol("d"))); }, TypeError);
expectThrows("default: +wrapper throws TypeError", function () { +box(Symbol("d")); }, TypeError);
expectThrows("default: Number(wrapper) throws TypeError", function () { Number(box(Symbol("d"))); }, TypeError);
expectThrows("default: wrapper + '' throws TypeError", function () { box(Symbol("d")) + ""; }, TypeError);
expect("default: a property key from a wrapper is the symbol it wraps", function () { var s = Symbol("d"), o = {}; o[box(s)] = 1; return [names(o).length, Object.getOwnPropertySymbols(o)[0] === s, o[box(s)], o[s]]; }, [0, true, 1, 1]);
expect("default: Object(Symbol('a')) == Object(Symbol('a'))", function () { return box(Symbol("a")) == box(Symbol("a")); }, false);
expect("default: the wrapper's own toString() and valueOf()", function () { var s = Symbol("d"), w = box(s); return [w.toString(), String(s), w.valueOf() === s]; }, ["Symbol(d)", "Symbol(d)", true]);

// 2. A wrapper whose own prototype is an ordinary object.
var withMethods = { toString: function () { return "s"; }, valueOf: function () { return 42; } };
expect("own prototype with toString and valueOf: template literal", function () { return `${box(Symbol("d"), withMethods)}`; }, "s");
expect("own prototype with toString and valueOf: String()", function () { return String(box(Symbol("d"), withMethods)); }, "s");
expect("own prototype with toString and valueOf: join", function () { return [box(Symbol("d"), withMethods)].join("|"); }, "s");
expect("own prototype with toString and valueOf: property key", function () { var o = {}; o[box(Symbol("d"), withMethods)] = 1; return names(o); }, ["s"]);
expect("own prototype with toString and valueOf: * 1", function () { return box(Symbol("d"), withMethods) * 1; }, 42);
expect("own prototype with toString and valueOf: == 42", function () { return box(Symbol("d"), withMethods) == 42; }, true);
expect("own prototype with toString and valueOf: == 's'", function () { return box(Symbol("d"), withMethods) == "s"; }, false);
// With Symbol.prototype out of the chain there is no @@toStringTag "Symbol" either, so
// Object.prototype.toString names the wrapper as it names any ordinary object.
expect("own prototype without either (Object.prototype above): template literal", function () { return `${box(Symbol("d"), { x: 1 })}`; }, "[object Object]");
expect("own prototype without either: String()", function () { return String(box(Symbol("d"), { x: 1 })); }, "[object Object]");
expect("own prototype without either: +wrapper", function () { return +box(Symbol("d"), { x: 1 }); }, NaN);
expect("own prototype without either: property key", function () { var o = {}; o[box(Symbol("d"), { x: 1 })] = 1; return names(o); }, ["[object Object]"]);
expect("own prototype is Object.prototype: String()", function () { return String(box(Symbol("d"), Object.prototype)); }, "[object Object]");
expect("own prototype is Object.prototype: +wrapper", function () { return +box(Symbol("d"), Object.prototype); }, NaN);
expectThrows("own prototype is null: String() throws TypeError", function () { String(box(Symbol("d"), null)); }, TypeError);
expectThrows("own prototype is null: +wrapper throws TypeError", function () { +box(Symbol("d"), null); }, TypeError);
expectThrows("own prototype is null: property key throws TypeError", function () { var o = {}; o[box(Symbol("d"), null)] = 1; }, TypeError);
expect("own prototype has @@toPrimitive: called with the hint", function () { return `${box(Symbol("d"), { [Symbol.toPrimitive]: function (hint) { return "p:" + hint; } })}`; }, "p:string");
expect("own prototype has @@toPrimitive: number hint", function () { return box(Symbol("d"), { [Symbol.toPrimitive]: function (hint) { return "p:" + hint; } }) * 1; }, NaN);
expect("own prototype has @@toPrimitive: default hint", function () { return box(Symbol("d"), { [Symbol.toPrimitive]: function (hint) { return hint; } }) == "default"; }, true);

// 3. The original methods deleted from Symbol.prototype, one at a time.
var toPrimitiveDescriptor = Object.getOwnPropertyDescriptor(Symbol.prototype, Symbol.toPrimitive);
var stockValueOf = Symbol.prototype.valueOf, stockToString = Symbol.prototype.toString;
expect("delete Symbol.prototype[@@toPrimitive]", function () { return delete Symbol.prototype[Symbol.toPrimitive]; }, true);
expect("@@toPrimitive deleted: template literal is still the stock toString's text", function () { return `${box(Symbol("d"))}`; }, "Symbol(d)");
expect("@@toPrimitive deleted: String()", function () { return String(box(Symbol("d"))); }, "Symbol(d)");
expectThrows("@@toPrimitive deleted: +wrapper throws TypeError (the stock valueOf gives the symbol)", function () { +box(Symbol("d")); }, TypeError);
expect("@@toPrimitive deleted: property key", function () { var o = {}; o[box(Symbol("d"))] = 1; return [names(o), Object.getOwnPropertySymbols(o).length]; }, [["Symbol(d)"], 0]);
expect("delete Symbol.prototype.toString", function () { return delete Symbol.prototype.toString; }, true);
expect("toString deleted too: template literal", function () { return `${box(Symbol("d"))}`; }, "[object Symbol]");
expect("toString deleted too: String()", function () { return String(box(Symbol("d"))); }, "[object Symbol]");
expect("toString deleted too: [wrapper].join", function () { return [box(Symbol("d"))].join(""); }, "[object Symbol]");
expect("toString deleted too: property key", function () { var o = {}; o[box(Symbol("d"))] = 1; return names(o); }, ["[object Symbol]"]);
expectThrows("toString deleted too: +wrapper throws TypeError", function () { +box(Symbol("d")); }, TypeError);
expect("delete Symbol.prototype.valueOf", function () { return delete Symbol.prototype.valueOf; }, true);
expect("valueOf deleted too: template literal", function () { return `${box(Symbol("d"))}`; }, "[object Symbol]");
expect("valueOf deleted too: +wrapper is NaN", function () { return +box(Symbol("d")); }, NaN);
expect("valueOf deleted too: wrapper * 1 is NaN", function () { return box(Symbol("d")) * 1; }, NaN);
expect("valueOf deleted too: wrapper == 7", function () { return box(Symbol("d")) == 7; }, false);
expect("valueOf deleted too: wrapper == '[object Symbol]'", function () { return box(Symbol("d")) == "[object Symbol]"; }, true);
expect("valueOf deleted too: two wrappers are not equal", function () { return box(Symbol("d")) == box(Symbol("d")); }, false);
Object.defineProperty(Symbol.prototype, "toString", { value: stockToString, writable: true, enumerable: false, configurable: true });
Object.defineProperty(Symbol.prototype, "valueOf", { value: stockValueOf, writable: true, enumerable: false, configurable: true });
Object.defineProperty(Symbol.prototype, Symbol.toPrimitive, toPrimitiveDescriptor);

// 4. The steps of Test262 removed-symbol-wrapper-ordinary-toprimitive: @@toPrimitive deleted and
//    valueOf / toString replaced by accessors, so that each fetch and each call can be counted.
expect("delete Symbol.prototype[@@toPrimitive] (again)", function () { return delete Symbol.prototype[Symbol.toPrimitive]; }, true);
var valueOfGets = 0, valueOfCalls = 0, toStringGets = 0, toStringCalls = 0, valueOfFunction, toStringFunction;
Object.defineProperty(Symbol.prototype, "valueOf", { get: function () { valueOfGets++; return valueOfFunction; }, configurable: true });
Object.defineProperty(Symbol.prototype, "toString", { get: function () { toStringGets++; return toStringFunction; }, configurable: true });
valueOfFunction = function () { valueOfCalls++; return 123; };
toStringFunction = function () { toStringCalls++; return "foo"; };
expect("hint default: == 123", function () { return box(Symbol()) == 123; }, true);
expect("hint number: - 0", function () { return box(Symbol()) - 0; }, 123);
expect("hint number: * 1", function () { return box(Symbol()) * 1; }, 123);
expect("hint string: template literal", function () { return `${box(Symbol())}`; }, "foo");
expect("hint string: String()", function () { return String(box(Symbol())); }, "foo");
expect("hint string: [wrapper].join", function () { return [box(Symbol())].join(""); }, "foo");
expect("hint string: property key", function () { return ({ "123": 1, "Symbol()": 2, "foo": 3 })[box(Symbol())]; }, 3);
expect("fetches and calls so far: valueOf 3, toString 4", function () { return [valueOfGets, valueOfCalls, toStringGets, toStringCalls]; }, [3, 3, 4, 4]);
valueOfFunction = null;
expect("valueOf null, hint string: toString", function () { return `${box(Symbol())}`; }, "foo");
expect("valueOf null, hint string: String()", function () { return String(box(Symbol())); }, "foo");
expect("valueOf null, hint number: toString, then ToNumber", function () { return +box(Symbol()); }, NaN);
expect("valueOf null, hint number: * 1", function () { return box(Symbol()) * 1; }, NaN);
toStringFunction = function () { toStringCalls++; throw new RangeError("stop"); };
expectThrows("toString throws, hint string: the error propagates", function () { `${box(Symbol())}`; }, RangeError);
expectThrows("toString throws, valueOf null, hint number: the error propagates", function () { box(Symbol()) - 1; }, RangeError);
expect("valueOf was still fetched for the number hint", function () { return valueOfGets; }, 6);
toStringFunction = undefined;
expectThrows("neither method usable, hint number: TypeError", function () { +box(Symbol()); }, TypeError);
expectThrows("neither method usable, hint string: TypeError", function () { String(box(Symbol())); }, TypeError);
expectThrows("neither method usable, hint default: TypeError", function () { 1 + box(Symbol()); }, TypeError);
Object.defineProperty(Symbol.prototype, "toString", { value: stockToString, writable: true, enumerable: false, configurable: true });
Object.defineProperty(Symbol.prototype, "valueOf", { value: stockValueOf, writable: true, enumerable: false, configurable: true });
Object.defineProperty(Symbol.prototype, Symbol.toPrimitive, toPrimitiveDescriptor);

// 5. Warmed up: the callers are JIT-compiled.
function warmedString(w) { return `${w}`; }
function warmedNumber(w) { return w * 1; }
function warmedStockThrows(w) { try { `${w}`; return false; } catch (e) { return e instanceof TypeError; } }
var ok = true;
for (var i = 0; i < 400; i++) {
    var w = box(Symbol("d"), withMethods);
    if (warmedString(w) !== "s" || String(w) !== "s" || warmedNumber(w) !== 42 || !warmedStockThrows(box(Symbol("e")))) { ok = false; break; }
}
expect("after 400 rounds", function () { return ok; }, true);

expect("callable proxy as @@toPrimitive receives the wrapper and hint", function () {
    var w = Object(Symbol());
    var method = new Proxy(function (hint) {
        if (typeof CollectGarbage === "function") { CollectGarbage(); }
        return this === w ? hint : "wrong receiver";
    }, {});
    Object.defineProperty(w, Symbol.toPrimitive, { value: method });
    return String(w);
}, "string");
expect("proxy supplying a proxied @@toPrimitive preserves a symbol key", function () {
    var s = Symbol(), w = Object(s), o = {};
    var method = new Proxy(Symbol.prototype[Symbol.toPrimitive], {});
    Object.setPrototypeOf(w, new Proxy({}, { get: function () { return method; } }));
    o[w] = 42;
    return o[s];
}, 42);
expectThrows("proxy @@toPrimitive trap exceptions propagate", function () {
    var w = Object(Symbol());
    var method = new Proxy(function () {}, { apply: function () { throw new RangeError(); } });
    Object.defineProperty(w, Symbol.toPrimitive, { value: method });
    String(w);
}, RangeError);
expect("== invokes ToPrimitive on Symbol wrapper from both sides", function () {
    var s1 = Symbol("a"), s2 = Symbol("b"), w = Object(s1);
    Object.defineProperty(w, Symbol.toPrimitive, { value: function () { return "not-a-symbol"; }, configurable: true });
    var a = (s1 == w), b = (w == s1);
    Object.defineProperty(w, Symbol.toPrimitive, { value: function () { return s2; }, configurable: true });
    var c = (s2 == w), d = (w == s2);
    return [a, b, c, d];
}, [false, false, true, true]);
expect("computed accessor key [w] invokes ToPrimitive", function () {
    var s1 = Symbol("a"), w = Object(s1);
    Object.defineProperty(w, Symbol.toPrimitive, { value: function () { return "foo"; }, configurable: true });
    var o = { get [w]() { return 1; } };
    return [Object.getOwnPropertyNames(o).join(","), Object.getOwnPropertySymbols(o).length, o.foo];
}, ["foo", 0, 1]);

if (failures.length) {
    throw new Error(failures.length + " of " + checks + " checks failed:\n" + failures.join("\n"));
}
print("pass");
