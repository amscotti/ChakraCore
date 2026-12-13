//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
var mode = WScript.Arguments.length ? WScript.Arguments[0] : "next";
var N = 200000, exhausted = [][Symbol.iterator](), arr = [], sink = 0;
for (var i = 0; i < N; i++) arr.push(i);
function jsMk(x) { return { value: x, done: false }; }
var a = {}, b = {}, r = exhausted.next();
var spin;
switch (mode) {
  case "next":     spin = function () { var m; for (var i = 0; i < N; i++) m = exhausted.next(); return m.done; }; break;
  case "live":     spin = function () { var it = arr[Symbol.iterator](), m, c = 0; while (!(m = it.next()).done) c += m.value; return c > 0; }; break;
  case "objlit":   spin = function () { var m; for (var i = 0; i < N; i++) m = {}; return typeof m === "object"; }; break;
  case "jsobj":    spin = function () { var m; for (var i = 0; i < N; i++) m = jsMk(i); return m.done; }; break;
  case "getdone":  spin = function () { var m; for (var i = 0; i < N; i++) m = r.done; return m; }; break;
  case "builtin":  spin = function () { var m; for (var i = 0; i < N; i++) m = Object.is(a, b); return m; }; break;
}
for (var k = 0; k < 10; k++) sink += spin() ? 1 : 0;
var t0 = Date.now(); for (var k = 0; k < 50; k++) sink += spin() ? 1 : 0; var dt = Date.now() - t0;
print(mode + ": " + (dt * 1e6 / (50 * N)).toFixed(1) + " ns per iteration");
var t1 = Date.now(); for (var k = 0; k < 5000; k++) sink += spin() ? 1 : 0; print("total " + (Date.now() - t1) + " ms; " + sink);
