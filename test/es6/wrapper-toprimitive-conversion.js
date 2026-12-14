//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// Number, String, and Date wrapper ToPrimitive conversion with own/inherited/deleted
// toString, valueOf, and [Symbol.toPrimitive], non-callable/object-returning @@toPrimitive,
// Proxy targets with defined @@toPrimitive, cross-realm TypeError realm checks, and JIT callers.

var failures = [], checks = 0;
function show(v) { return v === undefined ? "undefined" : typeof v === "number" && Object.is(v, -0) ? "-0" : JSON.stringify(v); }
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

// 1. Own toString, valueOf, and [Symbol.toPrimitive] on Number, String, Date wrappers.
expect("Number own toString and valueOf", function () {
    var w = new Number(5);
    Object.defineProperty(w, "toString", { value: function () { return "own-ns"; } });
    Object.defineProperty(w, "valueOf", { value: function () { return 99; } });
    return [`${w}`, String(w), w * 1, "" + w, w == 99];
}, ["own-ns", "own-ns", 99, "99", true]);

expect("String own toString and valueOf", function () {
    var w = new String("q");
    w.toString = function () { return "own-ss"; };
    w.valueOf = function () { return 77; };
    return [`${w}`, String(w), w * 1, "" + w, w == 77];
}, ["own-ss", "own-ss", 77, "77", true]);

expect("Date own toString and valueOf (stock @@toPrimitive delegates to OrdinaryToPrimitive)", function () {
    var d = new Date(0);
    d.toString = function () { return "own-ds"; };
    d.valueOf = function () { return 55; };
    return [`${d}`, String(d), d * 1, "" + d, d == "own-ds", d == 55];
}, ["own-ds", "own-ds", 55, "own-ds", true, false]);

expect("Number/String/Date own [Symbol.toPrimitive]", function () {
    var n = new Number(5), s = new String("q"), d = new Date(0);
    var prim = function (hint) {
        if (typeof CollectGarbage === "function") { CollectGarbage(); }
        return this.tag + ":" + hint;
    };
    n.tag = "N"; s.tag = "S"; d.tag = "D";
    Object.defineProperty(n, Symbol.toPrimitive, { value: prim, configurable: true });
    Object.defineProperty(s, Symbol.toPrimitive, { value: prim, configurable: true });
    Object.defineProperty(d, Symbol.toPrimitive, { value: prim, configurable: true });
    return [`${n}`, "" + n, Number.isNaN(n * 1), `${s}`, "" + s, `${d}`, "" + d];
}, ["N:string", "N:default", true, "S:string", "S:default", "D:string", "D:default"]);

expect("null/undefined @@toPrimitive falls back to OrdinaryToPrimitive", function () {
    var n = Object(5), s = Object("q"), d = new Date(0);
    Object.defineProperty(n, Symbol.toPrimitive, { value: undefined, configurable: true });
    Object.defineProperty(s, Symbol.toPrimitive, { value: null, configurable: true });
    Object.defineProperty(d, Symbol.toPrimitive, { value: undefined, configurable: true });
    return [`${n}`, n * 1, `${s}`, "" + s, d * 1, "" + d];
}, ["5", 5, "q", "q", 0, "0"]);

// 2. Non-callable or object-returning [Symbol.toPrimitive] throws TypeError.
[new Number(5), new String("q"), new Date(0)].forEach(function (w, idx) {
    Object.defineProperty(w, Symbol.toPrimitive, { value: 42, configurable: true });
    expectThrows("non-callable @@toPrimitive #" + idx + " string", function () { String(w); }, TypeError);
    expectThrows("non-callable @@toPrimitive #" + idx + " number", function () { +w; }, TypeError);
    Object.defineProperty(w, Symbol.toPrimitive, { value: function () { return {}; }, configurable: true });
    expectThrows("object-returning @@toPrimitive #" + idx + " string", function () { `${w}`; }, TypeError);
    expectThrows("object-returning @@toPrimitive #" + idx + " default", function () { "" + w; }, TypeError);
});

// 3. Proxy target with own [Symbol.toPrimitive] (toprimitive-through-a-proxy-defined pattern).
expect("Proxy target with own @@toPrimitive for Number/String/Date", function () {
    var prim = function (hint) { return "p:" + hint; };
    var proxy = new Proxy(Object.defineProperty({}, Symbol.toPrimitive, { value: prim, enumerable: false }), {});
    var n = Object.setPrototypeOf(Object(5), proxy);
    var s = Object.setPrototypeOf(Object("q"), proxy);
    var d = Object.setPrototypeOf(new Date(0), proxy);
    return [`${n}`, "" + n, Number.isNaN(n * 1), `${s}`, "" + s, `${d}`, "" + d];
}, ["p:string", "p:default", true, "p:string", "p:default", "p:string", "p:default"]);

// 4. Prototype deletions one at a time, with restoration.
expect("Number.prototype valueOf then toString deleted", function () {
    var voDesc = Object.getOwnPropertyDescriptor(Number.prototype, "valueOf");
    var tsDesc = Object.getOwnPropertyDescriptor(Number.prototype, "toString");
    try {
        var r1 = [delete Number.prototype.valueOf, Object(5) == "5", `${Object(5)}`, Object(5) * 1];
        var r2 = [delete Number.prototype.toString, `${Object(5)}`, Number.isNaN(Object(5) * 1), Object(5) == "[object Number]"];
        return r1.concat(r2);
    } finally {
        Object.defineProperty(Number.prototype, "valueOf", voDesc);
        Object.defineProperty(Number.prototype, "toString", tsDesc);
    }
}, [true, true, "5", 5, true, "[object Number]", true, true]);

expect("String.prototype toString then valueOf deleted", function () {
    var tsDesc = Object.getOwnPropertyDescriptor(String.prototype, "toString");
    var voDesc = Object.getOwnPropertyDescriptor(String.prototype, "valueOf");
    try {
        // Without String.prototype.toString, hint "string" inherits Object.prototype.toString ("[object String]"),
        // whereas hint "default" ("number") still reaches String.prototype.valueOf ("q").
        var r1 = [delete String.prototype.toString, `${Object("q")}`, String(Object("q")), "" + Object("q")];
        var r2 = [delete String.prototype.valueOf, `${Object("q")}`, "" + Object("q"), Number.isNaN(Object("q") * 1), Object("q") == "[object String]"];
        return r1.concat(r2);
    } finally {
        Object.defineProperty(String.prototype, "toString", tsDesc);
        Object.defineProperty(String.prototype, "valueOf", voDesc);
    }
}, [true, "[object String]", "[object String]", "q", true, "[object String]", "[object String]", true, true]);

expect("Date.prototype @@toPrimitive, valueOf, toString deleted one at a time", function () {
    var tpDesc = Object.getOwnPropertyDescriptor(Date.prototype, Symbol.toPrimitive);
    var voDesc = Object.getOwnPropertyDescriptor(Date.prototype, "valueOf");
    var tsDesc = Object.getOwnPropertyDescriptor(Date.prototype, "toString");
    var expectedStr = new Date(0).toString();
    function checkAfterTp() {
        var d = new Date(0);
        return ["" + d, d + 10, d * 1, `${d}` === expectedStr];
    }
    function checkAfterVo() {
        var d = new Date(0);
        return [("" + d) === expectedStr, Number.isNaN(d * 1)];
    }
    function checkAfterTs() {
        var d = new Date(0);
        return [`${d}`, "" + d, Number.isNaN(d * 1)];
    }
    try {
        var delTp = delete Date.prototype[Symbol.toPrimitive];
        // Without @@toPrimitive, omitted hint becomes "number" -> valueOf() is called first.
        var afterTp = [delTp].concat(checkAfterTp());
        var delVo = delete Date.prototype.valueOf;
        // Without valueOf, OrdinaryToPrimitive("number") falls back to toString().
        var afterVo = [delVo].concat(checkAfterVo());
        var delTs = delete Date.prototype.toString;
        var afterTs = [delTs].concat(checkAfterTs());
        return afterTp.concat(afterVo, afterTs);
    } finally {
        Object.defineProperty(Date.prototype, Symbol.toPrimitive, tpDesc);
        Object.defineProperty(Date.prototype, "valueOf", voDesc);
        Object.defineProperty(Date.prototype, "toString", tsDesc);
    }
}, [true, "0", 10, 0, true, true, true, true, true, "[object Date]", "[object Date]", true]);

// 5. OrdinaryToPrimitive accessor fetch & call counts on Number/String/Date.
expect("OrdinaryToPrimitive fetch/call order and counts when @@toPrimitive absent", function () {
    var tpDesc = Object.getOwnPropertyDescriptor(Date.prototype, Symbol.toPrimitive);
    var voDesc = Object.getOwnPropertyDescriptor(Date.prototype, "valueOf");
    var tsDesc = Object.getOwnPropertyDescriptor(Date.prototype, "toString");
    var log = [];
    try {
        delete Date.prototype[Symbol.toPrimitive];
        Object.defineProperty(Date.prototype, "valueOf", {
            get: function () { log.push("get-vo"); return function () { log.push("call-vo"); return 42; }; },
            configurable: true
        });
        Object.defineProperty(Date.prototype, "toString", {
            get: function () { log.push("get-ts"); return function () { log.push("call-ts"); return "ds"; }; },
            configurable: true
        });
        var d = new Date(0);
        var a = "" + d;
        var b = `${d}`;
        var c = d * 1;
        return [a, b, c, log.join(",")];
    } finally {
        Object.defineProperty(Date.prototype, Symbol.toPrimitive, tpDesc);
        Object.defineProperty(Date.prototype, "valueOf", voDesc);
        Object.defineProperty(Date.prototype, "toString", tsDesc);
    }
}, ["42", "ds", 42, "get-vo,call-vo,get-ts,call-ts,get-vo,call-vo"]);

// 6. Replaced prototype returning objects from both valueOf and toString throws TypeError.
[Object(5), Object("q"), new Date(0)].forEach(function (w, idx) {
    Object.setPrototypeOf(w, { valueOf: function () { return {}; }, toString: function () { return {}; } });
    expectThrows("both methods return object #" + idx + " string", function () { String(w); }, TypeError);
    expectThrows("both methods return object #" + idx + " number", function () { +w; }, TypeError);
    expectThrows("both methods return object #" + idx + " default", function () { "" + w; }, TypeError);
});

// 7. Cross-realm OrdinaryToPrimitive failure throws TypeError in caller's realm.
if (typeof WScript !== "undefined" && typeof WScript.LoadScript === "function") {
    var other = WScript.LoadScript("", "samethread");
    expect("cross-realm null-proto wrapper throws TypeError in caller's realm", function () {
        var items = [new other.Number(5), new other.String("q"), new other.Date(0)];
        var results = [];
        for (var i = 0; i < items.length; i++) {
            Object.setPrototypeOf(items[i], null);
            try {
                String(items[i]);
                results.push("no-throw");
            } catch (e) {
                results.push((e instanceof TypeError) && !(e instanceof other.TypeError));
            }
            try {
                items[i] + "";
                results.push("no-throw");
            } catch (e) {
                results.push((e instanceof TypeError) && !(e instanceof other.TypeError));
            }
        }
        return results;
    }, [true, true, true, true, true, true]);
}

// 8. Warmed JIT loop.
function warmStr(w) { return `${w}`; }
function warmNum(w) { return w * 1; }
function warmAdd(w) { return "" + w; }
var ok = true;
var customProto = { toString: function () { return "cs"; }, valueOf: function () { return 19; } };
for (var i = 0; i < 400; i++) {
    var wn = Object.setPrototypeOf(new Number(5), customProto);
    var ws = Object.setPrototypeOf(new String("q"), customProto);
    var wd = Object.setPrototypeOf(new Date(0), customProto);
    if (warmStr(wn) !== "cs" || warmNum(wn) !== 19 || warmAdd(wn) !== "19" ||
        warmStr(ws) !== "cs" || warmNum(ws) !== 19 || warmAdd(ws) !== "19" ||
        warmStr(wd) !== "cs" || warmNum(wd) !== 19 || warmAdd(wd) !== "19") {
        ok = false;
        break;
    }
}
expect("after 400 JIT rounds", function () { return ok; }, true);

if (failures.length) {
    throw new Error(failures.length + " of " + checks + " checks failed:\n" + failures.join("\n"));
}
print("pass");
