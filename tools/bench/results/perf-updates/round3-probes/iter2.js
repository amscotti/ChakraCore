//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
var N = 100000, MN = Date.now;
function best(label, iters, f) { var b = Infinity, cs; for (var rep = 0; rep < 9; rep++) { var t0 = MN(); for (var i = 0; i < iters; i++) cs = f(); var dt = MN() - t0; if (dt < b) b = dt; } print(label + ": " + (b / iters * 1e6 / N).toFixed(1) + " ns/call  (" + cs + ")"); }
var arr = []; for (var i = 0; i < N; i++) arr.push(i);
var exhausted = [][Symbol.iterator]();
best("next() on an exhausted iterator (call + result object)", 100, function () { var n; for (var i = 0; i < N; i++) n = exhausted.next(); return n.done; });
best("next() on a live array iterator                        ", 100, function () { var it = arr[Symbol.iterator](), n; while (!(n = it.next()).done) { } return n.done; });
function jsIdentity(x) { return x; }
best("JS function call, identity                             ", 100, function () { var c = 0; for (var i = 0; i < N; i++) c += jsIdentity(i); return c; });
best("Object.is(a, b) (builtin)                              ", 100, function () { var c = 0; for (var i = 0; i < N; i++) c += Object.is(i, i) ? 1 : 0; return c; });
best("Number.isInteger(x) (builtin)                          ", 100, function () { var c = 0; for (var i = 0; i < N; i++) c += Number.isInteger(i) ? 1 : 0; return c; });
best("Math.max(x, 1) (builtin, likely intrinsic)             ", 100, function () { var c = 0; for (var i = 0; i < N; i++) c += Math.max(i, 1); return c; });
var one = [1];
best("[1].indexOf(1) (builtin with loop)                     ", 100, function () { var c = 0; for (var i = 0; i < N; i++) c += one.indexOf(1); return c; });
best("arr.length (property)                                  ", 100, function () { var c = 0; for (var i = 0; i < N; i++) c += arr.length; return c; });
best("arr.valueOf() (builtin method on an array)             ", 100, function () { var c = 0; for (var i = 0; i < N; i++) c += arr.valueOf().length === N ? 0 : 1; return c; });
best("Object.create(null) (allocating builtin)               ", 20, function () { for (var i = 0; i < N; i++) sink = Object.create(null); return 0; });
var sink;
