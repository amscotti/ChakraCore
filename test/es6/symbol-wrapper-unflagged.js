//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors.
// All rights reserved.
// Licensed under the MIT License. See LICENSE.txt in the LICENSE file in the project root for license information.
//-------------------------------------------------------------------------------------------------------

// A Symbol wrapper is converted like any other object: ToPrimitive looks @@toPrimitive up on the
// wrapper's prototype chain and, when there is none to call, falls back to OrdinaryToPrimitive.
// Symbol.prototype's own @@toPrimitive returns the symbol for every hint, so with it in place every
// conversion of a wrapper throws a TypeError, as it would for the symbol.
//
// The engine used to unwrap a Symbol wrapper to its symbol in ToPrimitive unless a side-effect flag
// was set in the context, and in ToString whatever the flag said. That flag is set by the definition of a
// property named toString, valueOf or @@toPrimitive, at compile time for an object literal or at run
// time for an assignment. So this file defines no such property anywhere, not even in a branch that
// is never run; reading or calling one is fine. It is the only place where the behaviour with the
// flag unset can be checked. Its companion, symbol-wrapper-conversion.js, covers everything that
// needs such definitions.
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

// 1. The default configuration, with the flag unset: Symbol.prototype as it comes.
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
// Calling the methods is not defining them: reading a property does not set the flag.
expect("default: the wrapper's own toString() and valueOf()", function () { var s = Symbol("d"), w = box(s); return [w.toString(), String(s), w.valueOf() === s]; }, ["Symbol(d)", "Symbol(d)", true]);

// 2. A wrapper whose own prototype is a Proxy that hands the methods out from its get trap: nothing
//    ever receives a property with one of those names, and ToPrimitive must still consult it.
var stringMethod = function () { return "s"; }, numberMethod = function () { return 42; }, primitiveMethod = function (hint) { return "p:" + hint; };
function throughProxy(value, withToPrimitive) {
    var handler = { get: function (target, key) { return key === "toString" ? stringMethod : key === "valueOf" ? numberMethod : (withToPrimitive && key === Symbol.toPrimitive) ? primitiveMethod : undefined; } };
    return box(value, new Proxy({}, handler));
}
expect("proxy prototype: template literal", function () { return `${throughProxy(Symbol("d"))}`; }, "s");
expect("proxy prototype: String()", function () { return String(throughProxy(Symbol("d"))); }, "s");
expect("proxy prototype: * 1", function () { return throughProxy(Symbol("d")) * 1; }, 42);
expect("proxy prototype: == 42", function () { return throughProxy(Symbol("d")) == 42; }, true);
expect("proxy prototype: == 's'", function () { return throughProxy(Symbol("d")) == "s"; }, false);
expect("proxy prototype: +wrapper", function () { return +throughProxy(Symbol("d")); }, 42);
expect("proxy prototype: property key", function () { var o = {}; o[throughProxy(Symbol("d"))] = 1; return names(o); }, ["s"]);
expect("proxy prototype: [wrapper].join", function () { return [throughProxy(Symbol("d"))].join(""); }, "s");
expect("proxy prototype: wrapper + ''", function () { return throughProxy(Symbol("d")) + ""; }, "42");
expect("proxy prototype with @@toPrimitive: template literal", function () { return `${throughProxy(Symbol("d"), true)}`; }, "p:string");
expect("proxy prototype with @@toPrimitive: * 1", function () { return throughProxy(Symbol("d"), true) * 1; }, NaN);
expect("proxy prototype with @@toPrimitive: == 'p:default'", function () { return throughProxy(Symbol("d"), true) == "p:default"; }, true);

// 3. Warmed up: the callers are JIT-compiled, still with the flag unset.
function warmedString(w) { return `${w}`; }
function warmedNumber(w) { return w * 1; }
function warmedStockThrows(w) { try { `${w}`; return false; } catch (e) { return e instanceof TypeError; } }
var ok = true;
for (var i = 0; i < 400; i++) {
    try {
        if (warmedString(throughProxy(Symbol("d"))) !== "s" || warmedNumber(throughProxy(Symbol("d"))) !== 42 || !warmedStockThrows(box(Symbol("e")))) { ok = false; break; }
    } catch (e) { ok = false; break; }
}
expect("after 400 rounds", function () { return ok; }, true);

if (failures.length) {
    throw new Error(failures.length + " of " + checks + " checks failed:\n" + failures.join("\n"));
}
print("pass");
