//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// How String.prototype's regexp-taking methods dispatch to a @@match / @@search /
// @@replace / @@split method.
//
// String.prototype.search ( regexpOrPattern ):
//   3. If regexpOrPattern is an Object, let searcher be ? GetMethod(regexpOrPattern, %Symbol.search%);
//      if it is not undefined, return ? Call(searcher, regexpOrPattern, « thisValue »).
//   4-6. Otherwise: string = ToString(thisValue); regexp = RegExpCreate(regexpOrPattern, undefined);
//        return Invoke(regexp, %Symbol.search%, « string »).
// replace, replaceAll and split have the same shape and pass two arguments,
// « thisValue, replaceValue » or « thisValue, limit »; matchAll passes one.
//
// So a method found on an Object argument (own or inherited) is called on that
// argument with the raw receiver, and the regexp the engine creates from
// anything else is invoked with the string. The fallbacks of match and search
// used to forward the original arguments, so a String wrapper or a number
// reached the created regexp's method unconverted; and replace and split used
// to pass one argument when the caller omitted the second.

var failures = [], checks = 0;
function show(v) { return typeof v === "string" ? JSON.stringify(v) : String(v); }
function expect(label, actual, expected) {
    checks++;
    if (!Object.is(actual, expected)) { failures.push(label + ": got " + show(actual) + ", expected " + show(expected)); }
}
function expectSame(label, actual, expected) {
    checks++;
    if (actual !== expected) { failures.push(label + ": got " + show(actual) + ", expected " + show(expected)); }
}
function expectThrows(label, fn) {
    checks++;
    try { var result = fn(); } catch (e) {
        if (e instanceof TypeError) { return; }
        failures.push(label + ": threw " + e.name + " instead of TypeError"); return;
    }
    failures.push(label + ": returned " + show(result) + ", expected TypeError");
}
function probe() {
    "use strict";
    probe.seen = { self: this, arg: arguments[0], argc: arguments.length };
    return "from the method";
}

var savedMatch = RegExp.prototype[Symbol.match], savedSearch = RegExp.prototype[Symbol.search];
var receivers = [
    ["String wrapper", new String("ab1c2"), "ab1c2"],
    ["number", 12345, "12345"],
    ["object with toString", { toString: function () { return "xy7z"; } }, "xy7z"],
    ["string primitive", "ab1c2", "ab1c2"]
];
// Arguments that take the RegExpCreate path, with the source of the regexp the engine creates.
// RegExpInitialize: an undefined pattern is the empty string, anything else is ToString of it.
var patterns = [["string", "7|1|2", "7|1|2"], ["number", 2, "2"], ["undefined", undefined, "(?:)"], ["null", null, "null"], ["object without a method", {}, "[object Object]"]];
var i, j, label, r, p, method;

// 1. RegExpCreate path: the created regexp's method gets the string, never the raw receiver.
try {
    for (i = 0; i < receivers.length; i++) {
        label = receivers[i][0]; r = receivers[i][1];
        for (j = 0; j < patterns.length; j++) {
            p = patterns[j];
            RegExp.prototype[Symbol.search] = probe;
            expectSame(label + ", " + p[0] + ": search returns the method's result", String.prototype.search.call(r, p[1]), "from the method");
            expectSame(label + ", " + p[0] + ": search got the string", probe.seen.arg, receivers[i][2]);
            expectSame(label + ", " + p[0] + ": search argument count", probe.seen.argc, 1);
            expectSame(label + ", " + p[0] + ": search this is a fresh regexp", probe.seen.self instanceof RegExp && probe.seen.self.source, p[2]);
            RegExp.prototype[Symbol.match] = probe;
            expectSame(label + ", " + p[0] + ": match returns the method's result", String.prototype.match.call(r, p[1]), "from the method");
            expectSame(label + ", " + p[0] + ": match got the string", probe.seen.arg, receivers[i][2]);
            expectSame(label + ", " + p[0] + ": match argument count", probe.seen.argc, 1);
            expectSame(label + ", " + p[0] + ": match this is a fresh regexp", probe.seen.self instanceof RegExp && probe.seen.self.source, p[2]);
        }
    }
} finally {
    RegExp.prototype[Symbol.match] = savedMatch; RegExp.prototype[Symbol.search] = savedSearch;
}

// 2. An Object argument with a method (own or inherited) is called with this = the argument and the raw receiver.
try {
    RegExp.prototype[Symbol.search] = probe;
    var given = /x/;
    for (i = 0; i < receivers.length; i++) {
        r = receivers[i][1];
        String.prototype.search.call(r, given);
        expectSame(receivers[i][0] + ": inherited method, this is the argument", probe.seen.self, given);
        expectSame(receivers[i][0] + ": inherited method, the raw receiver", probe.seen.arg, r);
        expectSame(receivers[i][0] + ": inherited method, argument count", probe.seen.argc, 1);
    }
} finally {
    RegExp.prototype[Symbol.search] = savedSearch;
}
function ownMethod(which, receiver) {
    var seen, searcher = {};
    searcher[which] = function (x) { "use strict"; seen = { self: this, arg: x, argc: arguments.length }; return searcher; };
    var result = which === Symbol.search ? String.prototype.search.call(receiver, searcher) : String.prototype.match.call(receiver, searcher);
    expectSame("own method: the method's return value is returned", result, searcher);
    expectSame("own method: this", seen.self, searcher);
    expectSame("own method: the raw receiver", seen.arg, receiver);
    expectSame("own method: argument count", seen.argc, 1);
}
ownMethod(Symbol.search, new String("ab1c2"));
ownMethod(Symbol.match, 12345);
ownMethod(Symbol.search, "ab1c2");

// 3. The receiver is not converted on that path: its toString is never run.
var toStringRuns = 0;
var awkward = { toString: function () { toStringRuns++; return "never"; } };
var looks = {}; looks[Symbol.search] = function (x) { return x === awkward ? "raw" : "converted"; };
expectSame("no ToString before an Object argument's method", String.prototype.search.call(awkward, looks), "raw");
expectSame("toString was not called", toStringRuns, 0);

// 4. A primitive argument never looks for a method on the primitive's prototype.
var getterRuns = 0;
function countingGetter() { getterRuns++; return function () { return "should not run"; }; }
function restore(obj, key, descriptor) { if (descriptor) { Object.defineProperty(obj, key, descriptor); } else { delete obj[key]; } }
var savedStringSearch = Object.getOwnPropertyDescriptor(String.prototype, Symbol.search);
var savedNumberMatch = Object.getOwnPropertyDescriptor(Number.prototype, Symbol.match);
try {
    Object.defineProperty(String.prototype, Symbol.search, { get: countingGetter, configurable: true });
    Object.defineProperty(Number.prototype, Symbol.match, { get: countingGetter, configurable: true });
    expect("primitive string argument", String.prototype.search.call("ab1c2", "1"), 2);
    expect("primitive number argument", String.prototype.match.call("ab1c2", 1)[0], "1");
    expectSame("no getter ran on a primitive's prototype", getterRuns, 0);
} finally {
    restore(String.prototype, Symbol.search, savedStringSearch);
    restore(Number.prototype, Symbol.match, savedNumberMatch);
}

// 5. The built-in methods on the created regexp still see the string.
expect("wrapper: search with a pattern", String.prototype.search.call(new String("ab1c2"), "c"), 3);
expect("number: match with a pattern", String.prototype.match.call(12345, "34")[0], "34");
expect("wrapper: search with undefined", String.prototype.search.call(new String("ab1c2"), undefined), 0);
expectSame("object with toString: match with a pattern", String.prototype.match.call({ toString: function () { return "xy7z"; } }, "7")[0], "7");

// 6. Exceptions from the method propagate.
RegExp.prototype[Symbol.search] = function () { throw new RangeError("from the method"); };
try {
    var name = "";
    try { String.prototype.search.call(new String("ab1c2"), "1"); } catch (e) { name = e.name; }
    expectSame("the method's exception propagates", name, "RangeError");
} finally {
    RegExp.prototype[Symbol.search] = savedSearch;
}

// 7. replace, replaceAll and split always pass their second argument, as undefined when omitted; matchAll one.
function argumentCase(label, call, expectedArgc, expectedSecond) {
    var seen;
    run.call = function () { "use strict"; seen = { argc: arguments.length, second: arguments.length > 1 ? arguments[1] : "absent", first: arguments[0], self: this }; return "from the method"; };
    var result = call(run.call);
    expectSame(label + ": the method's result is returned", result, "from the method");
    expectSame(label + ": argument count", seen.argc, expectedArgc);
    expectSame(label + ": second argument", seen.second, expectedSecond);
    return seen;
}
function run() { }
var wrapper = new String("abcb");
argumentCase("own @@replace, no second argument", function (m) { var o = {}; o[Symbol.replace] = m; return String.prototype.replace.call(wrapper, o); }, 2, undefined);
argumentCase("own @@replace with a second argument", function (m) { var o = {}; o[Symbol.replace] = m; return String.prototype.replace.call(wrapper, o, "X"); }, 2, "X");
argumentCase("own @@split, no limit", function (m) { var o = {}; o[Symbol.split] = m; return String.prototype.split.call(wrapper, o); }, 2, undefined);
argumentCase("own @@split with a limit", function (m) { var o = {}; o[Symbol.split] = m; return String.prototype.split.call(wrapper, o, 2); }, 2, 2);
expectSame("own @@replace gets the raw receiver and is called on its object", (function () {
    var o = {}, seen; o[Symbol.replace] = function (x) { "use strict"; seen = [x === wrapper, this === o]; return ""; };
    String.prototype.replace.call(wrapper, o); return seen.join();
}()), "true,true");
var savedReplace = RegExp.prototype[Symbol.replace], savedSplit = RegExp.prototype[Symbol.split];
try {
    RegExp.prototype[Symbol.replace] = function () { "use strict"; run.replaceSeen = { argc: arguments.length, second: arguments.length > 1 ? arguments[1] : "absent", first: arguments[0], self: this }; return 0; };
    var splitResult = [];
    RegExp.prototype[Symbol.split] = function () { "use strict"; run.splitSeen = { argc: arguments.length, second: arguments.length > 1 ? arguments[1] : "absent", first: arguments[0], self: this }; return splitResult; };
    var givenReplace = /b/, givenSplit = /b/;
    expectSame("inherited @@replace: result", "abcb".replace(givenReplace), 0);
    expectSame("inherited @@replace: argument count", run.replaceSeen.argc, 2);
    expectSame("inherited @@replace: second argument", run.replaceSeen.second, undefined);
    expectSame("inherited @@replace: this is the argument", run.replaceSeen.self, givenReplace);
    expectSame("inherited @@replace: first argument is the raw receiver", run.replaceSeen.first, "abcb");
    expectSame("inherited @@split: result is the method's return value", "abcb".split(givenSplit), splitResult);
    expectSame("inherited @@split: argument count", run.splitSeen.argc, 2);
    expectSame("inherited @@split: second argument", run.splitSeen.second, undefined);
    expectSame("inherited @@split: this is the argument", run.splitSeen.self, givenSplit);
} finally {
    RegExp.prototype[Symbol.replace] = savedReplace; RegExp.prototype[Symbol.split] = savedSplit;
}
var global = /b/g;
global[Symbol.replace] = function () { "use strict"; run.seen = { argc: arguments.length, second: arguments.length > 1 ? arguments[1] : "absent", first: arguments[0], self: this }; return "R"; };
expectSame("replaceAll with an own method: result", "abcb".replaceAll(global), "R");
expectSame("replaceAll: argument count", run.seen.argc, 2);
expectSame("replaceAll: second argument", run.seen.second, undefined);
expectSame("replaceAll: this is the argument", run.seen.self, global);
expectSame("replaceAll: first argument is the raw receiver", run.seen.first, "abcb");
global[Symbol.matchAll] = function () { "use strict"; run.seen = { argc: arguments.length, first: arguments[0], self: this }; return "A"; };
expectSame("matchAll with an own method: result", "abcb".matchAll(global), "A");
expectSame("matchAll: argument count", run.seen.argc, 1);
expectSame("matchAll: this is the argument", run.seen.self, global);
expectSame("matchAll: first argument is the raw receiver", run.seen.first, "abcb");
expectThrows("matchAll with a non-global regexp", function () { "abcb".matchAll(/b/); });
expectThrows("replaceAll with a non-global regexp", function () { "abcb".replaceAll(/b/); });

// 8. Warmed up: the callers are JIT-compiled.
function warmed() {
    var o = {}, seen;
    o[Symbol.split] = function () { seen = arguments.length; return []; };
    String.prototype.split.call("abcd", o);
    return String.prototype.search.call(new String("ab1c2"), "2") + "," + String.prototype.match.call(12345, "5")[0] + "," + seen;
}
var ok = true;
for (i = 0; i < 400; i++) { if (warmed() !== "4,5,2") { ok = false; break; } }
expect("after 400 rounds", ok, true);

// Warm a direct regexp call *before* replacing the prototype method, so
// optimized code takes the regexp helper's symbol fallback.
function hotSplit() { return "ab".split(/b/); }
for (i = 0; i < 5000; ++i) { hotSplit(); }
try {
    RegExp.prototype[Symbol.split] = function (input, limit) {
        return [arguments.length, input, limit];
    };
    var result = hotSplit();
    expectSame("hot @@split arity", result[0], 2);
    expectSame("hot @@split input", result[1], "ab");
    expectSame("hot @@split limit", result[2], undefined);
    expectSame("explicit UINT_MAX is not omitted", "ab".split(/b/, 4294967295)[2], 4294967295);
} finally {
    RegExp.prototype[Symbol.split] = savedSplit;
}

if (failures.length) {
    throw new Error(failures.length + " of " + checks + " checks failed:\n" + failures.join("\n"));
}
print("pass");
