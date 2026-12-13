//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// A typed array in an object's prototype chain: what a store of a canonical numeric index does.
// Specification ([[Set]]): with another receiver, an index that is not a valid integer index of
// the typed array returns true and creates nothing; a valid index creates a data property on the
// receiver with the value as given. The first engine that differs from V8 is the bug:
// an index past the length, or any index after detach, created a property on the receiver.
function own(o, k) { return Object.prototype.hasOwnProperty.call(o, k); }
function line(label, fn) { var v; try { v = JSON.stringify(fn()); } catch (e) { v = "throws " + e.name; } print(label.padEnd(72) + "-> " + v); }
function ta() { return new Int32Array(2); }

line("o[0] = '7': own on o, typeof o[0], the typed array unchanged", function () { var t = ta(), o = Object.create(t); o[0] = "7"; return [own(o, "0"), typeof o[0], t[0]]; });
line("o[1] = {valueOf -> 42}: own, the object itself, valueOf calls", function () { var t = ta(), c = 0, o = Object.create(t); o[1] = { valueOf: function () { c++; return 42; } }; return [own(o, "1"), typeof o[1], c]; });
line("o[5] = 5, one index past the length: own on o (specification: false)", function () { var t = ta(), o = Object.create(t); o[5] = 5; return own(o, "5"); });
line("strict o[5] = 5: no throw, own on o (specification: false)", function () { var t = ta(), o = Object.create(t); return (function () { "use strict"; o[5] = 5; return ["no throw", own(o, "5")]; })(); });
line("o[5] = {valueOf -> 42}: valueOf calls (specification: 0)", function () { var t = ta(), c = 0, o = Object.create(t); o[5] = { valueOf: function () { c++; return 42; } }; return c; });
line("o['-1'] = 5 / o['1.5'] = 5: own on o", function () { var t = ta(), o = Object.create(t); o["-1"] = 5; o["1.5"] = 5; return [own(o, "-1"), own(o, "1.5")]; });
line("o[0] = 5 after the buffer is detached: own on o (specification: false)", function () { var t = ta(), o = Object.create(t); t.buffer.transfer(); o[0] = 5; return [own(o, "0"), t.length]; });
line("Reflect.set(t, '5', 5, {}) / ('0', '5', {}): result, receiver", function () { var t = ta(), r5 = {}, r0 = {}; return [Reflect.set(t, "5", 5, r5), own(r5, "5"), Reflect.set(t, "0", "5", r0), typeof r0[0]]; });
line("Reflect.set(t, '5', {valueOf}, proxy): result, own, valueOf calls", function () { var t = ta(), c = 0, p = new Proxy({}, {}); var res = Reflect.set(t, "5", { valueOf: function () { c++; return 1; } }, p); return [res, own(p, "5"), c]; });
line("accessor for '5' on Int32Array.prototype; o[5] = 7: accessor runs, own on o", function () {
  var hit = 0, t = ta(), o = Object.create(t);
  Object.defineProperty(Int32Array.prototype, "5", { get: function () { hit++; return 1; }, set: function () { hit += 10; }, configurable: true });
  var threw = "";
  try { o[5] = 7; } catch (e) { threw = e.name; }
  var out = [threw || "no throw", hit, own(o, "5")];
  delete Int32Array.prototype[5];
  return out; });
line("strict: t[5] = 6 on the typed array itself: no throw, no property", function () { var t = ta(); return (function () { "use strict"; t[5] = 6; return ["no throw", own(t, "5")]; })(); });
line("BigInt64Array in the chain: o[0] = 1n / o[5] = 1n: own on o", function () { var t = new BigInt64Array(1), a = Object.create(t), b = Object.create(t); a[0] = 1n; b[5] = 1n; return [own(a, "0"), String(a[0]), own(b, "5")]; });
