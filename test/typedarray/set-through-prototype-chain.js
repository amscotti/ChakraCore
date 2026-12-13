//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// A store that reaches a typed array through an object's prototype chain.
//
// Integer-indexed [[Set]] (P, V, Receiver) of a typed array O, reached by OrdinarySet:
//   - an immutable buffer returns false, whatever the index;
//   - if the receiver is O itself (Reflect.set(object, key, value, O)), O's own store runs and converts
//     the value once, even for an index it cannot store;
//   - otherwise an index that is not a valid integer index of O (past its length, a detached buffer,
//     a view that is out of bounds, "-1", "1.5") returns true and creates nothing, without converting V;
//   - otherwise OrdinarySet goes on and creates a data property on the receiver with V as given.
// The engine used to end every such store by adding the property to the receiver, whichever way the
// store was written: element, property, cached property, Reflect.set, Object.assign, through a proxy,
// on a primitive receiver, and in JIT-compiled code.
//
// Every expectation is V8's (Node 26.5), produced by running this file's own case code there. The
// immutable-buffer cases cannot run on V8: theirs is the proposal's text ("If
// IsImmutableBuffer(O.[[ViewedArrayBuffer]]) is true, return false"), and they are skipped where the
// feature is absent.

function own(o, k) { return Object.prototype.hasOwnProperty.call(o, k); }
var out = [];
function line(label, fn) { var v; try { v = JSON.stringify(fn()); } catch (e) { v = "throws " + e.name; } out.push(label + " -> " + v); }
function fresh() { var t = new Int32Array(2); var o = Object.create(t); return { t: t, o: o }; }
function store(label, act, observe) {
  var s = fresh(), log = [];
  try { act(s, log); } catch (e) { log.push("throws " + e.name); }
  try { log = log.concat(observe ? observe(s) : ["own5:" + own(s.o, "5"), "own0:" + own(s.o, "0")]); } catch (e) { log.push("observe throws " + e.name); }
  line(label, function () { return log; });
}

store("01 int literal key: o[5] = 7                               ", function (s) { s.o[5] = 7; });
store("02 string literal key: o['5'] = 7                          ", function (s) { s.o["5"] = 7; });
store("03 runtime string key: o[k] = 7, k = '5'                   ", function (s) { s.k = "5"; s.o[s.k] = 7; });
store("04 Reflect.set(o, '5', 7)                                  ", function (s) { s.r = Reflect.set(s.o, "5", 7); }, function (s) { return [s.r, own(s.o, "5")]; });
store("05 Reflect.set(o, '5', 7, o)                               ", function (s) { s.r = Reflect.set(s.o, "5", 7, s.o); }, function (s) { return [s.r, own(s.o, "5")]; });
store("06 Reflect.set(t, '5', 7, o)                               ", function (s) { s.r = Reflect.set(s.t, "5", 7, s.o); }, function (s) { return [s.r, own(s.o, "5"), own(s.t, "5")]; });
store("07 valid: Reflect.set(t, '0', '5', o)                      ", function (s) { s.r = Reflect.set(s.t, "0", "5", s.o); }, function (s) { return [s.r, own(s.o, "0"), typeof s.o[0], s.t[0]]; });
store("08 valid: o['0'] = '7'                                     ", function (s) { s.o["0"] = "7"; }, function (s) { return [own(s.o, "0"), typeof s.o[0], s.t[0]]; });
store("09 valid: o[k] = '7', k = '0'                              ", function (s) { s.k = "0"; s.o[s.k] = "7"; }, function (s) { return [own(s.o, "0"), typeof s.o[0], s.t[0]]; });
store("09b valid: o[0] = '7' (int key)                            ", function (s) { s.o[0] = "7"; }, function (s) { return [own(s.o, "0"), typeof s.o[0], s.t[0]]; });
store("11 valueOf calls: o[0] = {valueOf} (valid)                 ", function (s) { s.c = 0; s.o[0] = { valueOf: function () { s.c++; return 1; } }; }, function (s) { return [s.c, typeof s.o[0]]; });
store("25 frozen o: o[0] = 5 sloppy / strict (valid)              ", function (s) { Object.freeze(s.o); s.o[0] = 5; s.a = own(s.o, "0"); }, function (s) { var b = ""; try { strict(function (x) { x.o2 = 0; })(s); } catch (e) {} var f = fresh(); Object.freeze(f.o); try { (function () { "use strict"; f.o[0] = 5; })(); } catch (e) { b = e.name; } return [s.a, b || "no throw"]; });
line("10 valueOf calls: o[5] = {valueOf} (invalid)                  ", function () { var s = fresh(), c = 0; s.o[5] = { valueOf: function () { c++; return 1; } }; return [c, own(s.o, "5")]; });
line("11 valueOf calls for o[0] = {valueOf}: valid index               ", function () { var s = fresh(), c = 0; s.o[0] = { valueOf: function () { c++; return 1; } }; return [c, typeof s.o[0]]; });
line("12 o[2] = 5, o[4294967295] = 5, o[-0]...: one past, far           ", function () { var s = fresh(); s.o[2] = 5; s.o[4294967295] = 5; s.o["4294967296"] = 5; return [own(s.o, "2"), own(s.o, "4294967295"), own(s.o, "4294967296")]; });
line("13 strict o[5] = 5                                             ", function () { var s = fresh(); return (function () { "use strict"; s.o[5] = 5; return ["no throw", own(s.o, "5")]; })(); });
line("14 strict o[k] = 5, k = '5'                                    ", function () { var s = fresh(); s.k = "5"; return (function () { "use strict"; s.o[s.k] = 5; return ["no throw", own(s.o, "5")]; })(); });
line("15 strict Reflect.set(o, '5', 5)                               ", function () { var s = fresh(); return (function () { "use strict"; return [Reflect.set(s.o, "5", 5), own(s.o, "5")]; })(); });
line("16 detached: o[0] = 5, Reflect.set(t, '0', 5, o), o['0'] = 5    ", function () { var s = fresh(); s.t.buffer.transfer(); s.o[0] = 5; var a = own(s.o, "0"); var r = Reflect.set(s.t, "0", 5, s.o); s.o["0"] = 5; return [a, r, own(s.o, "0")]; });
line("17 detached: Reflect.set(t, '0', 5, {}) returns                 ", function () { var s = fresh(); s.t.buffer.transfer(); var r = {}; var res = Reflect.set(s.t, "0", 5, r); return [res, own(r, "0")]; });
line("18 length-tracking view, buffer shrunk to 0: o[0] = 5          ", function () { var rab = new ArrayBuffer(8, { maxByteLength: 16 }), t = new Int32Array(rab), o = Object.create(t); rab.resize(0); o[0] = 5; return [t.length, own(o, "0")]; });
line("19 fixed view out of bounds after shrink: o[0] = 5              ", function () { var rab = new ArrayBuffer(16, { maxByteLength: 32 }), t = new Int32Array(rab, 8), o = Object.create(t); rab.resize(4); o[0] = 5; return [t.length, own(o, "0")]; });
line("20 accessor for '5' on Int32Array.prototype: runs? own?         ", function () {
  var hit = 0, s = fresh();
  Object.defineProperty(Int32Array.prototype, "5", { get: function () { hit += 1; return 1; }, set: function () { hit += 10; }, configurable: true });
  var threw = ""; try { s.o[5] = 7; } catch (e) { threw = e.name; }
  delete Int32Array.prototype[5]; return [threw || "no throw", hit, own(s.o, "5")]; });
line("21 non-writable data '5' on Int32Array.prototype: own? throw?   ", function () {
  var s = fresh(), threw = "";
  Object.defineProperty(Int32Array.prototype, "5", { value: 1, writable: false, configurable: true });
  try { (function () { "use strict"; s.o[5] = 7; })(); } catch (e) { threw = e.name; }
  var r = [threw || "no throw", own(s.o, "5")]; delete Int32Array.prototype[5]; return r; });
line("22 o has its own accessor for '5': setter runs with this = o    ", function () { var s = fresh(), got = null; Object.defineProperty(s.o, "5", { set: function (v) { got = [this === s.o, v]; }, configurable: true }); s.o[5] = 7; return [got, own(s.o, "5")]; });
line("23 o has its own writable data '5': assigned                    ", function () { var s = fresh(); Object.defineProperty(s.o, "5", { value: 0, writable: true, configurable: true, enumerable: true }); s.o[5] = 7; return [s.o[5], own(s.o, "5")]; });
line("24 frozen o: o[5] = 5 sloppy / strict                           ", function () { var s = fresh(); Object.freeze(s.o); var a = (function () { s.o[5] = 5; return own(s.o, "5"); })(); var b = ""; try { (function () { "use strict"; s.o[5] = 5; })(); } catch (e) { b = e.name; } return [a, b || "no throw"]; });
line("26 o -> x (plain) -> t: o[5] = 5, o[0] = 5                      ", function () { var s = fresh(), x = Object.create(s.t), o = Object.create(x); o[5] = 5; var a = own(o, "5"); o[0] = 5; return [a, own(o, "0"), own(x, "0")]; });
line("27 o -> t1 (len 1) -> t2 (len 8): o[5] = 5, o[0] = 5            ", function () { var t2 = new Int32Array(8), t1 = Object.setPrototypeOf(new Int32Array(1), t2), o = Object.create(t1); o[5] = 5; var a = own(o, "5"); o[0] = 5; return [a, own(o, "0")]; });
line("28 o -> x (accessor '5') -> t: setter runs                      ", function () { var s = fresh(), hit = 0, x = Object.create(s.t); Object.defineProperty(x, "5", { set: function () { hit++; }, get: function () { return 1; }, configurable: true }); var o = Object.create(x); o[5] = 7; return [hit, own(o, "5")]; });
line("29 o -> t -> y (accessor '5' after the typed array): runs?      ", function () { var s = fresh(), hit = 0, y = Object.create(Object.prototype); Object.defineProperty(y, "5", { set: function () { hit++; }, get: function () { return 1; }, configurable: true }); Object.setPrototypeOf(s.t, y); var o = Object.create(s.t); o[5] = 7; var r = [hit, own(o, "5")]; Object.setPrototypeOf(s.t, Int32Array.prototype); return r; });
line("30 o -> proxy (logs) -> t: traps called for o[5] = 5            ", function () {
  var s = fresh(), log = [];
  var p = new Proxy(Object.create(s.t), { getOwnPropertyDescriptor: function (t, k) { log.push("gopd"); return Reflect.getOwnPropertyDescriptor(t, k); }, defineProperty: function (t, k, d) { log.push("def"); return Reflect.defineProperty(t, k, d); }, set: function (t, k, v, r) { log.push("set"); return Reflect.set(t, k, v, r); } });
  var o = Object.create(p); o[5] = 5; var a = own(o, "5");
  o[0] = 5; var b = own(o, "0");
  return [a, b, log.join(",")]; });
line("31 proxy of o: p[5] = 5, p[0] = 5 (no traps)                    ", function () { var s = fresh(), p = new Proxy(s.o, {}); p[5] = 5; var a = own(s.o, "5"); p[0] = 5; return [a, own(s.o, "0")]; });
line("32 array with t as prototype: a[5] = 5, a[0] = 5                ", function () { var s = fresh(), a = []; Object.setPrototypeOf(a, s.t); a[5] = 5; var x = [own(a, "5"), a.length]; a[0] = 5; return x.concat([own(a, "0"), a[0], a.length]); });
line("33 compound: o[5] += 1, o[5]++                                 ", function () { var s = fresh(); s.o[5] += 1; var a = own(s.o, "5"); var r = s.o[5]++; return [a, r, own(s.o, "5")]; });
line("34 Object.assign(o, {5: 1, 0: 2})                              ", function () { var s = fresh(); Object.assign(s.o, { 5: 1, 0: 2 }); return [own(s.o, "5"), own(s.o, "0"), s.o[0]]; });
line("35 '-1', '1.5', 'NaN' as int-path? o['-1'] etc.                 ", function () { var s = fresh(); s.o["-1"] = 5; s.o["1.5"] = 5; s.o["NaN"] = 5; s.o["Infinity"] = 5; s.o["-0"] = 5; return [own(s.o, "-1"), own(s.o, "1.5"), own(s.o, "NaN"), own(s.o, "Infinity"), own(s.o, "-0"), own(s.o, "0")]; });
line("36 BigInt64Array(1) in the chain: o[5] = 1n, o[0] = 1n         ", function () { var t = new BigInt64Array(1), o = Object.create(t); o[5] = 1n; var a = own(o, "5"); o[0] = 1n; return [a, own(o, "0"), String(o[0])]; });
line("37 after the stores the typed arrays are unchanged              ", function () { var s = fresh(); s.o[5] = 5; s.o[0] = 5; return [s.t[0], s.t[5], s.t.length]; });
line("38 JIT-warmed function: 400 fresh receivers, o[5] = 5           ", function () { var created = 0; function f(o) { o[5] = 5; } for (var i = 0; i < 400; i++) { var s = fresh(); f(s.o); created += own(s.o, "5") ? 1 : 0; } return [created]; });
line("39 JIT-warmed: Reflect.set(o, '5', 5) x400                      ", function () { var created = 0; function f(o) { return Reflect.set(o, "5", 5); } var res = true; for (var i = 0; i < 400; i++) { var s = fresh(); res = f(s.o) && res; created += own(s.o, "5") ? 1 : 0; } return [res, created]; });
line("40 JIT-warmed: o[k] = 5, k = '5' x400                           ", function () { var created = 0; function f(o, k) { o[k] = 5; } for (var i = 0; i < 400; i++) { var s = fresh(); f(s.o, "5"); created += own(s.o, "5") ? 1 : 0; } return [created]; });
line("41 JIT-warmed: same receiver 400 times, o[5] = 5                ", function () { var s = fresh(); function f(o) { o[5] = 5; } for (var i = 0; i < 400; i++) f(s.o); return [own(s.o, "5")]; });
line("42 JIT-warmed valid: o[0] = 5 x400 creates on each receiver     ", function () { var created = 0; function f(o) { o[0] = 5; } for (var i = 0; i < 400; i++) { var s = fresh(); f(s.o); created += own(s.o, "0") && s.o[0] === 5 ? 1 : 0; } return [created]; });
line("44 receiver o, object t: Reflect.set(t, '5', 5, o) then t own? ", function () { var s = fresh(); Reflect.set(s.t, "5", 5, s.o); return [own(s.t, "5"), own(s.o, "5")]; });

// Keys that reach the cached property store: a key whose literal the function also uses as a property
// name (a property string), a literal in brackets after such use, a for-in key, and a proxy in front
// of the typed array.
function usedAsPropertyNameThenStored(key) {
    return function () {
        return (function () { var x = {}; x[key] = 1; var k = key, s = fresh(); s.o[k] = 5; return [own(s.o, key)]; })();
    };
}
line("cached store: key '1.5' through a variable, the literal also a property name", usedAsPropertyNameThenStored("1.5"));
line("cached store: key '-1' through a variable, the literal also a property name", usedAsPropertyNameThenStored("-1"));
line("cached store: key '-0' through a variable, the literal also a property name", usedAsPropertyNameThenStored("-0"));
line("cached store: key '5' through a variable, the literal also a property name", usedAsPropertyNameThenStored("5"));
line("cached store: literal '1.5' in brackets after being used as a property name", function () {
    return (function () { var x = {}; x["1.5"] = 1; var s = fresh(); s.o["1.5"] = 5; return [own(s.o, "1.5")]; })();
});
line("cached store: the same site stored to twice", function () {
    return (function () { var s1 = fresh(), s2 = fresh(); s1.o["1.5"] = 5; s2.o["1.5"] = 5; return [own(s1.o, "1.5"), own(s2.o, "1.5")]; })();
});
line("cached store: proxy in front of the typed array, key '1.5'", function () {
    var t = new Int32Array(2), target = Object.create(t), p = new Proxy(target, {}), o = Object.create(p), s = fresh();
    Object.setPrototypeOf(target, s.t); o["1.5"] = 5;
    return [own(o, "1.5"), own(target, "1.5")];
});
line("cached store: key '1.5' from a for-in loop", function () {
    return (function () { var k, s = fresh(); for (k in { "1.5": 1 }) { } s.o[k] = 5; return [own(s.o, "1.5")]; })();
});

// Primitive receivers: the typed array sits behind Number.prototype's or String.prototype's prototype.
line("primitive: strict (5)[5] = 1 with a typed array behind Number.prototype", function () {
    var t = new Int32Array(2), save = Object.getPrototypeOf(Number.prototype), r;
    Object.setPrototypeOf(Number.prototype, t);
    try { r = (function () { "use strict"; (5)[5] = 1; return "ok"; })(); } catch (e) { r = "throws " + e.name; }
    Object.setPrototypeOf(Number.prototype, save);
    return [r];
});
line("primitive: strict (5)[0] = 1 (valid index)", function () {
    var t = new Int32Array(2), save = Object.getPrototypeOf(Number.prototype), r;
    Object.setPrototypeOf(Number.prototype, t);
    try { r = (function () { "use strict"; (5)[0] = 1; return "ok"; })(); } catch (e) { r = "throws " + e.name; }
    Object.setPrototypeOf(Number.prototype, save);
    return [r, t[0]];
});
line("primitive: strict 'ab'[5] = 1 with a typed array behind String.prototype", function () {
    var t = new Int32Array(2), save = Object.getPrototypeOf(String.prototype), r;
    Object.setPrototypeOf(String.prototype, t);
    try { r = (function () { "use strict"; "ab"[5] = 1; return "ok"; })(); } catch (e) { r = "throws " + e.name; }
    Object.setPrototypeOf(String.prototype, save);
    return [r];
});
line("primitive: strict (5)['-1'] = 1, typed array behind Number.prototype", function () {
    var t = new Int32Array(2), save = Object.getPrototypeOf(Number.prototype), r;
    Object.setPrototypeOf(Number.prototype, t);
    try { r = (function () { "use strict"; (5)["-1"] = 1; return "ok"; })(); } catch (e) { r = "throws " + e.name; }
    Object.setPrototypeOf(Number.prototype, save);
    return [r];
});
line("primitive: sloppy (5)['-1'] = 1", function () {
    var t = new Int32Array(2), save = Object.getPrototypeOf(Number.prototype), r;
    Object.setPrototypeOf(Number.prototype, t);
    try { r = (function () { (5)["-1"] = 1; return "ok"; })(); } catch (e) { r = "throws " + e.name; }
    Object.setPrototypeOf(Number.prototype, save);
    return [r];
});
line("primitive: strict 'ab'['0'] = 1 (valid), typed array behind String.prototype", function () {
    var t = new Int32Array(2), save = Object.getPrototypeOf(String.prototype), r;
    Object.setPrototypeOf(String.prototype, t);
    try { r = (function () { "use strict"; "ab"["0"] = 1; return "ok"; })(); } catch (e) { r = "throws " + e.name; }
    Object.setPrototypeOf(String.prototype, save);
    return [r, t[0]];
});

// The receiver itself is the typed array: Reflect.set(object, key, value, typedArray). The typed array's
// own store then runs and converts the value once, even for an index it cannot store.
function counting() { return { calls: 0, valueOf: function () { this.calls++; return 42; } }; }
line("same receiver: Reflect.set(o, 100, value, t), index out of bounds", function () { var t = new Int32Array(10), o = Object.create(t), v = counting(), r = Reflect.set(o, 100, v, t); return [r, v.calls, own(o, "100"), t[100]]; });
line("same receiver: Reflect.set(o, 5, value, t), one index past the length", function () { var t = new Int32Array(2), o = Object.create(t), v = counting(), r = Reflect.set(o, 5, v, t); return [r, v.calls, t[5]]; });
line("same receiver: Reflect.set(o, 0, value, t), valid index stores into the typed array", function () { var t = new Int32Array(2), o = Object.create(t), v = counting(), r = Reflect.set(o, 0, v, t); return [r, v.calls, t[0], own(o, "0")]; });
line("same receiver: Reflect.set(o, '-1', value, t)", function () { var t = new Int32Array(2), o = Object.create(t), v = counting(), r = Reflect.set(o, "-1", v, t); return [r, v.calls, own(o, "-1")]; });
line("same receiver: Reflect.set(o, '1.5', value, t)", function () { var t = new Int32Array(2), o = Object.create(t), v = counting(), r = Reflect.set(o, "1.5", v, t); return [r, v.calls, own(o, "1.5")]; });
line("same receiver: Reflect.set(o, 0, value, t) after the buffer is detached", function () { var t = new Int32Array(2), o = Object.create(t), v = counting(); t.buffer.transfer(); return [Reflect.set(o, 0, v, t), v.calls, own(o, "0")]; });
line("same receiver: BigInt typed array given a number", function () { var t = new BigInt64Array(2), o = Object.create(t), r; try { r = Reflect.set(o, 0, 1, t); } catch (e) { r = "throws " + e.name; } return [r, String(t[0]), own(o, "0")]; });
line("same receiver: BigInt typed array, index out of bounds", function () { var t = new BigInt64Array(2), o = Object.create(t); return [Reflect.set(o, 5, 1n, t), String(t[5]), own(o, "5")]; });
line("same receiver: valueOf detaches the buffer", function () { var t = new Int32Array(2), o = Object.create(t), r; try { r = Reflect.set(o, 0, { valueOf: function () { t.buffer.transfer(); return 1; } }, t); } catch (e) { r = "throws " + e.name; } return [r]; });
line("same receiver: valueOf throws a RangeError", function () { var t = new Int32Array(2), o = Object.create(t), r; try { r = Reflect.set(o, 100, { valueOf: function () { throw new RangeError("x"); } }, t); } catch (e) { r = "throws " + e.name; } return [r, own(o, "100")]; });
line("the receiver of a plain assignment is the object itself: o[5] = value", function () { var t = new Int32Array(2), o = Object.create(t), v = counting(); o[5] = v; return [v.calls, own(o, "5")]; });

// Immutable buffers: valid canonical indices have [[Writable]]: false and fail the store;
// invalid indices with a distinct receiver return true without defining anything (matching Reflect.set).
// V8 has no immutable buffers, so these expectations come from the proposal's text; store() hands
// its case a fresh ordinary typed array, so these cases build their own immutable view.
var immutableSupported = typeof ArrayBuffer.prototype.transferToImmutable === "function";
if (immutableSupported)
{
    function immutable() { var t = new Int32Array(new ArrayBuffer(16).transferToImmutable()); return { t: t, o: Object.create(t) }; }
    store("immutable: o[0] = 5 (valid) sloppy", function (s) { s.im = immutable(); s.im.o[0] = 5; }, function (s) { return [own(s.im.o, "0"), s.im.t[0]]; });
    store("immutable: o[0] = 5 (valid) strict", function (s) { s.im = immutable(); (function () { "use strict"; s.im.o[0] = 5; })(); }, function (s) { return [own(s.im.o, "0"), s.im.t[0]]; });
    store("immutable: o[5] = 5 (invalid) sloppy", function (s) { s.im = immutable(); s.im.o[5] = 5; }, function (s) { return [own(s.im.o, "5")]; });
    store("immutable: o[5] = 5 (invalid) strict", function (s) { s.im = immutable(); (function () { "use strict"; s.im.o[5] = 5; })(); }, function (s) { return [own(s.im.o, "5")]; });
}

var expected = {
    "01 int literal key: o[5] = 7": "[\"own5:false\",\"own0:false\"]",
    "02 string literal key: o['5'] = 7": "[\"own5:false\",\"own0:false\"]",
    "03 runtime string key: o[k] = 7, k = '5'": "[\"own5:false\",\"own0:false\"]",
    "04 Reflect.set(o, '5', 7)": "[true,false]",
    "05 Reflect.set(o, '5', 7, o)": "[true,false]",
    "06 Reflect.set(t, '5', 7, o)": "[true,false,false]",
    "07 valid: Reflect.set(t, '0', '5', o)": "[true,true,\"string\",0]",
    "08 valid: o['0'] = '7'": "[true,\"string\",0]",
    "09 valid: o[k] = '7', k = '0'": "[true,\"string\",0]",
    "09b valid: o[0] = '7' (int key)": "[true,\"string\",0]",
    "11 valueOf calls: o[0] = {valueOf} (valid)": "[0,\"object\"]",
    "25 frozen o: o[0] = 5 sloppy / strict (valid)": "[false,\"TypeError\"]",
    "10 valueOf calls: o[5] = {valueOf} (invalid)": "[0,false]",
    "11 valueOf calls for o[0] = {valueOf}: valid index": "[0,\"object\"]",
    "12 o[2] = 5, o[4294967295] = 5, o[-0]...: one past, far": "[false,false,false]",
    "13 strict o[5] = 5": "[\"no throw\",false]",
    "14 strict o[k] = 5, k = '5'": "[\"no throw\",false]",
    "15 strict Reflect.set(o, '5', 5)": "[true,false]",
    "16 detached: o[0] = 5, Reflect.set(t, '0', 5, o), o['0'] = 5": "[false,true,false]",
    "17 detached: Reflect.set(t, '0', 5, {}) returns": "[true,false]",
    "18 length-tracking view, buffer shrunk to 0: o[0] = 5": "[0,false]",
    "19 fixed view out of bounds after shrink: o[0] = 5": "[0,false]",
    "20 accessor for '5' on Int32Array.prototype: runs? own?": "[\"no throw\",0,false]",
    "21 non-writable data '5' on Int32Array.prototype: own? throw?": "[\"no throw\",false]",
    "22 o has its own accessor for '5': setter runs with this = o": "[[true,7],true]",
    "23 o has its own writable data '5': assigned": "[7,true]",
    "24 frozen o: o[5] = 5 sloppy / strict": "[false,\"no throw\"]",
    "26 o -> x (plain) -> t: o[5] = 5, o[0] = 5": "[false,true,false]",
    "27 o -> t1 (len 1) -> t2 (len 8): o[5] = 5, o[0] = 5": "[false,true]",
    "28 o -> x (accessor '5') -> t: setter runs": "[1,false]",
    "29 o -> t -> y (accessor '5' after the typed array): runs?": "[0,false]",
    "30 o -> proxy (logs) -> t: traps called for o[5] = 5": "[false,true,\"set,set\"]",
    "31 proxy of o: p[5] = 5, p[0] = 5 (no traps)": "[false,true]",
    "32 array with t as prototype: a[5] = 5, a[0] = 5": "[false,0,true,5,1]",
    "33 compound: o[5] += 1, o[5]++": "[false,null,false]",
    "34 Object.assign(o, {5: 1, 0: 2})": "[false,true,2]",
    "35 '-1', '1.5', 'NaN' as int-path? o['-1'] etc.": "[false,false,false,false,false,false]",
    "36 BigInt64Array(1) in the chain: o[5] = 1n, o[0] = 1n": "[false,true,\"1\"]",
    "37 after the stores the typed arrays are unchanged": "[0,null,2]",
    "38 JIT-warmed function: 400 fresh receivers, o[5] = 5": "[0]",
    "39 JIT-warmed: Reflect.set(o, '5', 5) x400": "[true,0]",
    "40 JIT-warmed: o[k] = 5, k = '5' x400": "[0]",
    "41 JIT-warmed: same receiver 400 times, o[5] = 5": "[false]",
    "42 JIT-warmed valid: o[0] = 5 x400 creates on each receiver": "[400]",
    "44 receiver o, object t: Reflect.set(t, '5', 5, o) then t own?": "[false,false]",
    "cached store: key '1.5' through a variable, the literal also a property name": "[false]",
    "cached store: key '-1' through a variable, the literal also a property name": "[false]",
    "cached store: key '-0' through a variable, the literal also a property name": "[false]",
    "cached store: key '5' through a variable, the literal also a property name": "[false]",
    "cached store: literal '1.5' in brackets after being used as a property name": "[false]",
    "cached store: the same site stored to twice": "[false,false]",
    "cached store: proxy in front of the typed array, key '1.5'": "[false,false]",
    "cached store: key '1.5' from a for-in loop": "[false]",
    "primitive: strict (5)[5] = 1 with a typed array behind Number.prototype": "[\"ok\"]",
    "primitive: strict (5)[0] = 1 (valid index)": "[\"throws TypeError\",0]",
    "primitive: strict 'ab'[5] = 1 with a typed array behind String.prototype": "[\"ok\"]",
    "primitive: strict (5)['-1'] = 1, typed array behind Number.prototype": "[\"ok\"]",
    "primitive: sloppy (5)['-1'] = 1": "[\"ok\"]",
    "primitive: strict 'ab'['0'] = 1 (valid), typed array behind String.prototype": "[\"throws TypeError\",0]",
    "same receiver: Reflect.set(o, 100, value, t), index out of bounds": "[true,1,false,null]",
    "same receiver: Reflect.set(o, 5, value, t), one index past the length": "[true,1,null]",
    "same receiver: Reflect.set(o, 0, value, t), valid index stores into the typed array": "[true,1,42,false]",
    "same receiver: Reflect.set(o, '-1', value, t)": "[true,1,false]",
    "same receiver: Reflect.set(o, '1.5', value, t)": "[true,1,false]",
    "same receiver: Reflect.set(o, 0, value, t) after the buffer is detached": "[true,1,false]",
    "same receiver: BigInt typed array given a number": "[\"throws TypeError\",\"0\",false]",
    "same receiver: BigInt typed array, index out of bounds": "[true,\"undefined\",false]",
    "same receiver: valueOf detaches the buffer": "[true]",
    "same receiver: valueOf throws a RangeError": "[\"throws RangeError\",false]",
    "the receiver of a plain assignment is the object itself: o[5] = value": "[0,false]",
    "immutable: o[0] = 5 (valid) sloppy": "[false,0]",
    "immutable: o[0] = 5 (valid) strict": "[\"throws TypeError\",false,0]",
    "immutable: o[5] = 5 (invalid) sloppy": "[false]",
    "immutable: o[5] = 5 (invalid) strict": "[false]",
};

var failures = [], checks = 0;
// A missing proxy set trap forwards to the typed array itself. Preserve the
// original receiver without consulting its descriptors for invalid indices.
var view = new Uint8Array(1);
var forwarded = Object.create(new Proxy(view, {}));
for (var key of ["5", "-1", "1.5", "0"]) {
    var setterCalls = 0;
    var receiverWithSetter = Object.defineProperty({}, key, { set: function () { ++setterCalls; } });
    if (Reflect.set(forwarded, key, 7, receiverWithSetter) !== (key !== "0") || setterCalls ||
        !Reflect.set(forwarded, key, "7") || own(forwarded, key) !== (key === "0") ||
        view[0] !== 0 || (key === "0" && forwarded[0] !== "7")) {
        failures.push("proxy forwarding to typed array: " + key);
    }
    checks++;
}
// A distinct receiver is consulted only for a valid index. In that case
// OrdinarySetWithOwnDescriptor defines a value; it never calls a receiver setter.
var target = Object.create(new Uint8Array(1));
for (var key of ["-1", "1.5", "5", "0"]) {
    var readOnly = Object.defineProperty({}, key, { value: 3 });
    var calls = 0;
    var accessor = Object.defineProperty({}, key, { set: function () { ++calls; } });
    if (Reflect.set(target, key, 7, readOnly) !== (key !== "0") || readOnly[key] !== 3 ||
        Reflect.set(target, key, 7, accessor) !== (key !== "0") || calls !== 0) {
        failures.push("distinct receiver descriptor: " + key);
    }
    checks++;
}
var traps = [];
var receiver = new Proxy({}, {
    getOwnPropertyDescriptor() {
        traps.push("get");
        if (typeof CollectGarbage === "function") { CollectGarbage(); }
    },
    defineProperty(t, k, desc) {
        traps.push("define");
        return Reflect.defineProperty(t, k, desc);
    },
    set() { throw new Error("must define, not set"); }
});
for (var key of ["-1", "1.5", "5"]) {
    if (!Reflect.set(target, key, 7, receiver) || traps.length !== 0) {
        failures.push("invalid index consulted proxy receiver: " + key);
    }
    checks++;
}
if (!Reflect.set(target, "0", "7", receiver) || receiver[0] !== "7" || traps.join() !== "get,define") {
    failures.push("distinct proxy receiver: " + traps);
}
checks++;
// TypedArrays whose prototype chain has only writable data properties (Reflect.construct or setPrototypeOf(null))
// must not bypass TypedArray [[Set]] via HasOnlyWritableDataProperties fast paths.
function NullProtoCtor() {}
NullProtoCtor.prototype = Object.create(null);
var customTa = Reflect.construct(Int8Array, [2], NullProtoCtor);
var customChild = Object.create(customTa);
customChild[5] = 42; customChild["-0"] = 42; customChild.NaN = 42;
if (customChild[5] !== undefined || customChild["-0"] !== undefined || customChild.NaN !== undefined || Object.keys(customChild).length !== 0) {
    failures.push("Reflect.construct null-proto bypassed TypedArray [[Set]]: " + JSON.stringify(Object.keys(customChild)));
}
checks++;
var arrChild = [1, 2];
var nullTa = new Int8Array(2);
Object.setPrototypeOf(nullTa, null);
Object.setPrototypeOf(arrChild, nullTa);
arrChild[5] = 42;
if (arrChild[5] !== undefined || arrChild.length !== 2) {
    failures.push("Array inheriting null-proto TypedArray bypassed [[Set]]: len=" + arrChild.length);
}
checks++;
if (typeof ArrayBuffer.prototype.transferToImmutable === "function") {
    var immNull = new Int8Array(new ArrayBuffer(4).transferToImmutable());
    Object.setPrototypeOf(immNull, null);
    var immChild = Object.create(immNull);
    var immStrictThrew = false;
    try { (function () { "use strict"; immChild[0] = 42; })(); } catch (e) { immStrictThrew = e instanceof TypeError; }
    if (!immStrictThrew || immChild[0] !== 0) {
        failures.push("strict write through null-proto immutable TypedArray did not throw");
    }
    checks++;
    // Distinct receiver + invalid canonical index on immutable TypedArray must return true and create nothing.
    var immWithProto = new Int8Array(new ArrayBuffer(2).transferToImmutable());
    if (!Reflect.set(immWithProto, 5, 1, {}) || !Reflect.set(Object.create(immWithProto), 5, 1, {}) || !Reflect.set(new Proxy(immWithProto, {}), 5, 1, {}) ||
        !Reflect.set(immNull, 5, 1, {}) || !Reflect.set(Object.create(immNull), 5, 1, {})) {
        failures.push("immutable TypedArray invalid index with distinct receiver returned false");
    }
    checks++;
}
for (var i = 0; i < out.length; i++)
{
    var separator = out[i].lastIndexOf(" -> "), label = out[i].slice(0, separator).trim(), actual = out[i].slice(separator + 4);
    checks++;
    if (!Object.prototype.hasOwnProperty.call(expected, label)) { failures.push(label + ": no expectation recorded"); }
    else if (actual !== expected[label]) { failures.push(label + ": got " + actual + ", expected " + expected[label]); }
}
if (failures.length)
{
    throw new Error(failures.length + " of " + checks + " checks failed:\n" + failures.join("\n"));
}
print("pass");
