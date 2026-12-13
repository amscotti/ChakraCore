//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
function show(label, fn) { try { print(label.padEnd(66) + "-> " + fn()); } catch (e) { print(label.padEnd(66) + "-> " + e.name); } }
function F() {}
function G() {}
function setup() {
    var mid = Object.create(F.prototype);        // mid -> F.prototype
    var o = Object.create(mid);                   // o -> mid -> F.prototype
    return { mid: mid, o: o };
}
// 1. the ordinary path (builtin @@hasInstance): the chain is cut between o and F.prototype
var s = setup();
show("ordinary: o instanceof F before", function () { return s.o instanceof F; });
Object.setPrototypeOf(s.mid, null);
show("ordinary: after setPrototypeOf(mid, null)   (spec: false)", function () { return s.o instanceof F; });
// 2. the same with the function's own @@hasInstance set to undefined: the path that uses the inline cache
var H = function () {}; H.prototype = {};
var t = (function () { var mid = Object.create(H.prototype); var o = Object.create(mid); return { mid: mid, o: o }; }());
H[Symbol.hasInstance] = undefined;
show("undefined handler: o instanceof H before", function () { return t.o instanceof H; });
Object.setPrototypeOf(t.mid, null);
show("undefined handler: after setPrototypeOf(mid, null)   (spec: false)", function () { return t.o instanceof H; });
// 3. warmed, JIT-compiled call site, undefined handler
function K() {} K.prototype = {};
K[Symbol.hasInstance] = undefined;
var u = (function () { var mid = Object.create(K.prototype); var o = Object.create(mid); return { mid: mid, o: o }; }());
function chk(x) { return x instanceof K; }
var first = chk(u.o), warm = [];
for (var i = 0; i < 400; i++) warm.push(chk(u.o));
Object.setPrototypeOf(u.mid, null);
var after = [];
for (var i = 0; i < 5; i++) after.push(chk(u.o));
print("JIT-warmed, undefined handler: before " + first + "; after the cut (spec: false): " + after.join(","));
// 4. the function's prototype is replaced (must be handled: invalidation exists)
function L() {} L.prototype = {}; L[Symbol.hasInstance] = undefined;
var v = new L();
function chkL(x) { return x instanceof L; }
var a = chkL(v); L.prototype = {}; var b = chkL(v);
print("undefined handler: new L() before " + a + ", after L.prototype = {} (spec: false): " + b);
// 5. a fresh instance after the cut: a new object of the same type is not stale (spec: false)
var w = Object.create(s.mid);
show("fresh object under the cut link, ordinary path (spec: false)", function () { return w instanceof F; });
