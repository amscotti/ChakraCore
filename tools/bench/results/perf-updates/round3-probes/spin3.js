//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
var mode = WScript.Arguments.length ? WScript.Arguments[0] : "a";
var N = 200000, exhausted = [][Symbol.iterator](), arr = [], sink = 0;
for (var i = 0; i < N; i++) arr.push(i);
function jsMk(x) { return { value: x, done: false }; }
var a = {}, nx = exhausted.next, sit = "abcdefghij".repeat(20000)[Symbol.iterator](), it2 = arr[Symbol.iterator]();
var spin;
switch (mode) {
  case "a": spin = function () { var m; for (var i = 0; i < N; i++) m = exhausted.next(); return 0; }; break;
  case "b": spin = function () { var m; for (var i = 0; i < N; i++) m = nx.call(exhausted); return 0; }; break;
  case "c": spin = function () { var m; for (var i = 0; i < N; i++) m = Object.getPrototypeOf(arr); return 0; }; break;
  case "d": spin = function () { var m; for (var i = 0; i < N; i++) m = Object.create(a); return 0; }; break;
  case "e": spin = function () { var m; for (var i = 0; i < N; i++) m = arr.slice(0, 1); return 0; }; break;
  case "f": spin = function () { var m, it = arr[Symbol.iterator](); for (var i = 0; i < 100; i++) m = it.next(); return 0; }; break;
  case "g": spin = function () { var m; for (var i = 0; i < N; i++) m = sit.next(); return 0; }; break;
  case "h": spin = function () { var m; for (var i = 0; i < N; i++) m = jsMk(i); return 0; }; break;
  case "i": spin = function () { var m; for (var i = 0; i < N; i++) m = arr.indexOf(i); return 0; }; break;
  case "j": spin = function () { var m; for (var i = 0; i < N; i++) m = arr.pop(); return 0; }; break;
}
for (var k = 0; k < 10; k++) sink += spin();
var t0 = Date.now(); for (var k = 0; k < 50; k++) sink += spin(); var dt = Date.now() - t0;
print(mode + ": " + (dt * 1e6 / (50 * N)).toFixed(1) + " ns per iteration");
