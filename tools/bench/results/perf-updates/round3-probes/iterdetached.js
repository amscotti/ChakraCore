//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
function show(label, fn) { try { var r = fn(); print(label.padEnd(52) + "-> " + JSON.stringify(r)); } catch (e) { print(label.padEnd(52) + "-> throws " + e.name); } }
var ab = new ArrayBuffer(16), ta = new Int32Array(ab), it = ta[Symbol.iterator]();
it.next();
show("array: next() after the array shrank below the index", function () { var a = [1, 2, 3, 4], i = a[Symbol.iterator](); i.next(); a.length = 1; var r = i.next(); return [r.value, r.done]; });
show("typed array: next() after detach (spec: done)", function () { ab.transfer(); var r = it.next(); return [r.value, r.done]; });
var rab = new ArrayBuffer(64, { maxByteLength: 256 }), tv = new Int32Array(rab, 64 - 16), i2 = tv[Symbol.iterator]();
show("typed array on a RAB: next() after shrink (spec: done)", function () { rab.resize(8); var r = i2.next(); return [r.value, r.done]; });
var gsab = new SharedArrayBuffer(64, { maxByteLength: 256 }), sv = new Int32Array(gsab, 32), i3 = sv[Symbol.iterator]();
show("typed array on a GSAB: next() after shrink (spec: done)", function () { gsab.grow(128); var r = i3.next(); return [r.value, r.done]; });
show("next() borrowed and called on a plain object", function () { var n = [].values().next; var r; try { r = n.call({}); } catch (e) { return "throws " + e.name; } return [r.value, r.done]; });
show("next() with this undefined", function () { var n = [].values().next; try { n(); } catch (e) { return "throws " + e.name; } return "returned"; });
show("typed array, length tracking view over RAB: iteration", function () { var b = new ArrayBuffer(40, { maxByteLength: 200 }), t = new Int32Array(b), r = []; t[0] = 7; for (var v of t) r.push(v); return r; });
