//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
function own(o, k) { return Object.prototype.hasOwnProperty.call(o, k); }
function out(label, fn) { var v; try { v = JSON.stringify(fn()); } catch (e) { v = "throws " + e.name; } print(label.padEnd(78) + "-> " + v); }
function counter() { return { valueOf: function () { this.calls = (this.calls || 0) + 1; return 42; } }; }
out("Reflect.set(o, 100, value, t): receiver is the typed array, index out of bounds", function () { var t = new Int32Array(10), o = Object.create(t), v = counter(), r = Reflect.set(o, 100, v, t); return [r, v.calls, own(o, "100"), t[100]]; });
out("Reflect.set(o, 5, value, t): receiver is the typed array, past length 2      ", function () { var t = new Int32Array(2), o = Object.create(t), v = counter(), r = Reflect.set(o, 5, v, t); return [r, v.calls, t[5]]; });
out("Reflect.set(o, 0, value, t): receiver is the typed array, valid index        ", function () { var t = new Int32Array(2), o = Object.create(t), v = counter(), r = Reflect.set(o, 0, v, t); return [r, v.calls, t[0], own(o, "0")]; });
out("Reflect.set(o, '-1', value, t): receiver is the typed array, '-1'           ", function () { var t = new Int32Array(2), o = Object.create(t), v = counter(), r = Reflect.set(o, "-1", v, t); return [r, v.calls, own(o, "-1")]; });
out("Reflect.set(o, '1.5', value, t)                                           ", function () { var t = new Int32Array(2), o = Object.create(t), v = counter(), r = Reflect.set(o, "1.5", v, t); return [r, v.calls, own(o, "1.5")]; });
out("Reflect.set(o, 0, value, t) after detach                                  ", function () { var t = new Int32Array(2), o = Object.create(t), v = counter(); t.buffer.transfer(); return [Reflect.set(o, 0, v, t), v.calls, own(o, "0")]; });
out("Reflect.set(o, 0, 1n, bigintT) with a number (TypeError before/after?)     ", function () { var t = new BigInt64Array(2), o = Object.create(t), r; try { r = Reflect.set(o, 0, 1, t); } catch (e) { r = "throws " + e.name; } return [r, String(t[0]), own(o, "0")]; });
out("Reflect.set(o, 5, 1n, bigintT): out of bounds, receiver is the typed array  ", function () { var t = new BigInt64Array(2), o = Object.create(t); return [Reflect.set(o, 5, 1n, t), String(t[5]), own(o, "5")]; });
out("valueOf that detaches: Reflect.set(o, 0, {valueOf: detach}, t)             ", function () { var t = new Int32Array(2), o = Object.create(t), r; try { r = Reflect.set(o, 0, { valueOf: function () { t.buffer.transfer(); return 1; } }, t); } catch (e) { r = "throws " + e.name; } return [r]; });
out("valueOf that throws: Reflect.set(o, 100, {valueOf: throw}, t)              ", function () { var t = new Int32Array(2), o = Object.create(t), r; try { r = Reflect.set(o, 100, { valueOf: function () { throw new RangeError("x"); } }, t); } catch (e) { r = "throws " + e.name; } return [r, own(o, "100")]; });
out("strict: o[k] = value cannot make the receiver the typed array (sanity)     ", function () { var t = new Int32Array(2), o = Object.create(t), v = counter(); o[5] = v; return [v.calls, own(o, "5")]; });
