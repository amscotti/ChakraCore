//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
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
function strict(f) { return function (s, log) { "use strict"; f(s, log); }; }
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
line("22 o has its own accessor for '5': setter runs with this = o    ", function () { var s = fresh(), got = null; Object.defineProperty(s.o, "5", { set: function (v) { got = [this === s.o, v]; }, configurable: true, writable: true }); s.o[5] = 7; return [got, own(s.o, "5")]; });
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
print(out.join("\n"));
