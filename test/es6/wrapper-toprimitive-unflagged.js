//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// Number, String, and Date wrappers are converted through ToPrimitive like any other object:
// @@toPrimitive is looked up on the object and its prototype chain, and when absent,
// OrdinaryToPrimitive fetches and invokes valueOf and toString on each conversion (hint "number"
// for omitted/default and number hints; hint "string" for string hint; Date.prototype[@@toPrimitive]
// treats "default" as "string").
//
// This file defines or deletes no property named toString, valueOf, or @@toPrimitive anywhere in
// the outer realm so optimizationOverrides.GetSideEffects() remains unset, exercising the fast
// path and verifying that replaced prototypes, Proxy prototypes, and cross-realm objects bypass it.
// Its companion, wrapper-toprimitive-conversion.js, covers definitions, accessors, and deletions.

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
function box(value, prototype) {
    var w = Object(value);
    if (prototype !== undefined) { Object.setPrototypeOf(w, prototype); }
    return w;
}
function dateWithProto(ms, prototype) {
    var d = new Date(ms);
    if (prototype !== undefined) { Object.setPrototypeOf(d, prototype); }
    return d;
}
function names(o) { return Object.getOwnPropertyNames(o); }

// 1. Stock wrappers with unmodified prototype chains.
expect("stock Number: template literal", function () { return `${Object(5)}`; }, "5");
expect("stock Number: String()", function () { return String(Object(5)); }, "5");
expect("stock Number: * 1", function () { return Object(5) * 1; }, 5);
expect("stock Number: '' + w", function () { return "" + Object(5); }, "5");
expect("stock Number: -0 preserves -0 in * 1 and '0' in String()", function () {
    return [Object.is(new Number(-0) * 1, -0), String(new Number(-0))];
}, [true, "0"]);
expect("stock Number: NaN", function () { return [String(new Number(NaN)), Number.isNaN(new Number(NaN) * 1)]; }, ["NaN", true]);

expect("stock String: template literal", function () { return `${Object("q")}`; }, "q");
expect("stock String: String()", function () { return String(Object("q")); }, "q");
expect("stock String: * 1", function () { return Number.isNaN(Object("q") * 1); }, true);
expect("stock String: '' + w", function () { return "" + Object("q"); }, "q");
expect("stock String: empty new String()", function () { return [String(new String()), new String() * 1]; }, ["", 0]);

expect("stock Date: Date - Date", function () { return new Date(100) - new Date(40); }, 60);
expect("stock Date: w * 1", function () { return new Date(1234) * 1; }, 1234);
expect("stock Date: '' + d matches d.toString()", function () { var d = new Date(0); return "" + d === d.toString(); }, true);
expect("stock Date: `${d}` matches d.toString()", function () { var d = new Date(0); return `${d}` === d.toString(); }, true);
expect("stock Date: NaN invalid date", function () { var d = new Date(NaN); return [Number.isNaN(d * 1), String(d)]; }, [true, "Invalid Date"]);

// 2. Replaced prototypes (no property named toString / valueOf / @@toPrimitive anywhere).
expect("Number, proto {}: template, *, '', String", function () {
    return [`${box(5, {})}`, Number.isNaN(box(5, {}) * 1), "" + box(5, {}), String(box(5, {}))];
}, ["[object Number]", true, "[object Number]", "[object Number]"]);
expect("String, proto {}: template, *, '', String", function () {
    return [`${box("q", {})}`, Number.isNaN(box("q", {}) * 1), "" + box("q", {}), String(box("q", {}))];
}, ["[object String]", true, "[object String]", "[object String]"]);
expect("Date, proto {}: template, *, '', String", function () {
    return [`${dateWithProto(0, {})}`, Number.isNaN(dateWithProto(0, {}) * 1), "" + dateWithProto(0, {}), String(dateWithProto(0, {}))];
}, ["[object Date]", true, "[object Date]", "[object Date]"]);
expect("Date - Date, proto {}", function () {
    return Number.isNaN(dateWithProto(0, {}) - dateWithProto(0, {}));
}, true);

expectThrows("Number, proto null: template throws TypeError", function () { `${box(5, null)}`; }, TypeError);
expectThrows("Number, proto null: * 1 throws TypeError", function () { box(5, null) * 1; }, TypeError);
expectThrows("Number, proto null: '' + w throws TypeError", function () { "" + box(5, null); }, TypeError);
expectThrows("Number, proto null: String() throws TypeError", function () { String(box(5, null)); }, TypeError);
expectThrows("String, proto null: template throws TypeError", function () { `${box("q", null)}`; }, TypeError);
expectThrows("String, proto null: * 1 throws TypeError", function () { box("q", null) * 1; }, TypeError);
expectThrows("String, proto null: '' + w throws TypeError", function () { "" + box("q", null); }, TypeError);
expectThrows("String, proto null: String() throws TypeError", function () { String(box("q", null)); }, TypeError);
expectThrows("Date, proto null: template throws TypeError", function () { `${dateWithProto(0, null)}`; }, TypeError);
expectThrows("Date, proto null: * 1 throws TypeError", function () { dateWithProto(0, null) * 1; }, TypeError);
expectThrows("Date, proto null: '' + d throws TypeError", function () { "" + dateWithProto(0, null); }, TypeError);
expectThrows("Date, proto null: String() throws TypeError", function () { String(dateWithProto(0, null)); }, TypeError);

expect("Number, proto inherits Number.prototype", function () {
    var p = Object.create(Number.prototype);
    return [`${box(5, p)}`, box(5, p) * 1, "" + box(5, p), String(box(5, p))];
}, ["5", 5, "5", "5"]);
expect("String, proto inherits String.prototype", function () {
    var p = Object.create(String.prototype);
    return [`${box("q", p)}`, Number.isNaN(box("q", p) * 1), "" + box("q", p), String(box("q", p))];
}, ["q", true, "q", "q"]);
expect("Date, proto inherits Date.prototype", function () {
    var p = Object.create(Date.prototype);
    return [dateWithProto(10, p) - dateWithProto(4, p), "" + dateWithProto(0, p) === new Date(0).toString()];
}, [6, true]);

expect("Number, proto []", function () {
    return [`${box(5, [])}`, box(5, []) * 1, "" + box(5, []), String(box(5, []))];
}, ["", 0, "", ""]);
expect("String, proto []", function () {
    return [`${box("q", [])}`, Number.isNaN(box("q", []) * 1), "" + box("q", []), String(box("q", []))];
}, ["q", true, "q", "q"]);

// Built-in prototype itself repointed to {} (then restored).
expect("Number.prototype repointed to {} affects Object.prototype fallback? No, still finds own valueOf/toString; repointed Object.prototype? Checked via Date -> null", function () {
    var origProto = Object.getPrototypeOf(Number.prototype);
    try {
        Object.setPrototypeOf(Number.prototype, {});
        return [`${Object(5)}`, Object(5) * 1];
    } finally {
        Object.setPrototypeOf(Number.prototype, origProto);
    }
}, ["5", 5]);

// 3. Proxy prototypes handing out toString, valueOf, and @@toPrimitive via get trap.
var stringMethod = function () { return "s"; };
var numberMethod = function () { return 42; };
var primitiveMethod = function (hint) {
    if (typeof CollectGarbage === "function") { CollectGarbage(); }
    return "p:" + hint;
};
function proxyProto(withToPrimitive) {
    var handler = {
        get: function (target, key) {
            if (typeof CollectGarbage === "function") { CollectGarbage(); }
            return key === "toString" ? stringMethod
                : key === "valueOf" ? numberMethod
                : (withToPrimitive && key === Symbol.toPrimitive) ? primitiveMethod
                : undefined;
        },
        has: function () { return false; }
    };
    return new Proxy({}, handler);
}

[
    ["Number", 5],
    ["String", "q"]
].forEach(function (pair) {
    var kind = pair[0], val = pair[1];
    expect(kind + " proxy proto: template literal", function () { return `${box(val, proxyProto(false))}`; }, "s");
    expect(kind + " proxy proto: String()", function () { return String(box(val, proxyProto(false))); }, "s");
    expect(kind + " proxy proto: * 1", function () { return box(val, proxyProto(false)) * 1; }, 42);
    expect(kind + " proxy proto: == 42", function () { return box(val, proxyProto(false)) == 42; }, true);
    expect(kind + " proxy proto: [w].join('')", function () { return [box(val, proxyProto(false))].join(""); }, "s");
    expect(kind + " proxy proto: '' + w", function () { return "" + box(val, proxyProto(false)); }, "42");
    expect(kind + " proxy proto: property key", function () { var o = {}; o[box(val, proxyProto(false))] = 1; return names(o); }, ["s"]);
    expect(kind + " proxy proto with @@toPrimitive", function () {
        var w = box(val, proxyProto(true));
        return [`${w}`, String(w), Number.isNaN(w * 1), "" + w, w == 42, w == "p:default"];
    }, ["p:string", "p:string", true, "p:default", false, true]);
    expect(kind + " proxy two links up with @@toPrimitive", function () {
        var w = box(val, Object.create(proxyProto(true)));
        return [`${w}`, Number.isNaN(w * 1), "" + w];
    }, ["p:string", true, "p:default"]);
});

expect("Date proxy proto: methods", function () {
    var d1 = dateWithProto(0, proxyProto(false));
    var d2 = dateWithProto(0, proxyProto(false));
    var d3 = dateWithProto(0, proxyProto(false));
    return [`${d1}`, d2 * 1, "" + d3, d2 == 42];
}, ["s", 42, "42", true]);
expect("Date proxy proto: with @@toPrimitive", function () {
    var d = dateWithProto(0, proxyProto(true));
    return [`${d}`, Number.isNaN(d * 1), "" + d, d == "p:default"];
}, ["p:string", true, "p:default", true]);

// Built-in prototype chain containing a Proxy (Number.prototype.__proto__ -> Proxy).
expect("Number.prototype.__proto__ as Proxy with @@toPrimitive", function () {
    var origProto = Object.getPrototypeOf(Number.prototype);
    try {
        Object.setPrototypeOf(Number.prototype, proxyProto(true));
        var w = Object(5);
        return [`${w}`, Number.isNaN(w * 1), "" + w];
    } finally {
        Object.setPrototypeOf(Number.prototype, origProto);
    }
}, ["p:string", true, "p:default"]);

// 4. Cross-realm objects (ChakraCore WScript.LoadScript).
if (typeof WScript !== "undefined" && typeof WScript.LoadScript === "function") {
    var other = WScript.LoadScript(
        'function makeProxy() { ' +
        '  var ts = function () { return "xs"; }, vo = function () { return 77; }; ' +
        '  return new Proxy({}, { get: function (t, k) { return k === "toString" ? ts : k === "valueOf" ? vo : undefined; } }); ' +
        '}',
        "samethread"
    );

    expect("cross-realm stock Number/String/Date", function () {
        var n = new other.Number(5), s = new other.String("q"), d = new other.Date(1234);
        return [`${n}`, n * 1, `${s}`, Number.isNaN(s * 1), d * 1, "" + d === d.toString()];
    }, ["5", 5, "q", true, 1234, true]);

    expect("local wrappers repointed to other.Object.prototype", function () {
        var n = box(5, other.Object.prototype);
        var s = box("q", other.Object.prototype);
        var d = dateWithProto(0, other.Object.prototype);
        return [`${n}`, Number.isNaN(n * 1), `${s}`, Number.isNaN(s * 1), `${d}`, Number.isNaN(d * 1), "" + d];
    }, ["[object Number]", true, "[object String]", true, "[object Date]", true, "[object Date]"]);

    expect("local wrappers repointed to other realm Proxy", function () {
        var p = other.makeProxy();
        var n = box(5, p), s = box("q", p), d = dateWithProto(0, p);
        return [`${n}`, n * 1, `${s}`, s * 1, `${d}`, d * 1, "" + d];
    }, ["xs", 77, "xs", 77, "xs", 77, "77"]);

    expect("other realm prototypes mutated via other.eval without flagging outer realm", function () {
        other.eval(
            'var ts = "to" + "String", vo = "val" + "ueOf"; ' +
            'Number.prototype[ts] = function () { return "other-ns"; }; ' +
            'Number.prototype[vo] = function () { return 91; }; ' +
            'String.prototype[ts] = function () { return "other-ss"; }; ' +
            'Object.defineProperty(Date.prototype, Symbol.toPrimitive, { value: function (h) { return "other-d:" + h; }, configurable: true });'
        );
        var n = new other.Number(5), s = new other.String("q"), d = new other.Date(0);
        return [`${n}`, n * 1, "" + n, `${s}`, `${d}`, Number.isNaN(d * 1), "" + d];
    }, ["other-ns", 91, "91", "other-ss", "other-d:string", true, "other-d:default"]);
}

// 5. Warmed up: JIT-compiled callers, still unflagged in outer realm.
function warmedString(w) { return `${w}`; }
function warmedNumber(w) { return w * 1; }
function warmedAdd(w) { return "" + w; }
var ok = true;
for (var i = 0; i < 400; i++) {
    var nw = box(5, proxyProto(false));
    var sw = box("q", {});
    var dw = dateWithProto(0, proxyProto(true));
    if (warmedString(nw) !== "s" || warmedNumber(nw) !== 42 || warmedAdd(nw) !== "42" ||
        warmedString(sw) !== "[object String]" || !Number.isNaN(warmedNumber(sw)) ||
        warmedString(dw) !== "p:string" || warmedAdd(dw) !== "p:default" ||
        warmedString(Object(7)) !== "7" || warmedNumber(Object(7)) !== 7) {
        ok = false;
        break;
    }
}
expect("after 400 JIT rounds", function () { return ok; }, true);

if (failures.length) {
    throw new Error(failures.length + " of " + checks + " checks failed:\n" + failures.join("\n"));
}
print("pass");
