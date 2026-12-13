//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
var N = 100000, MN = Date.now;
function best(label, iters, setup, f) { var src = setup(), b = Infinity, cs; for (var rep = 0; rep < 7; rep++) { var t0 = MN(); for (var i = 0; i < iters; i++) cs = f(src); var dt = MN() - t0; if (dt < b) b = dt; } print(label + ": " + (b / iters * 1e6 / N).toFixed(1) + " ns/element  (" + cs + ")"); }
function mkVars() { var a = []; for (var i = 0; i < N; i++) a.push(i); return a; }
function mkNative() { var a = []; for (var i = 0; i < N; i++) a[i] = i; return a; }
for (var w = 0; w < 200; w++) { mkNative(); }   // let the JIT specialise the native builder
var vars = mkVars(), native = mkNative();
function id(x) { return x; }
best("Array.from(plain array of ints)            ", 20, function () { return vars; }, function (s) { var r = Array.from(s); return r[N - 1]; });
best("Array.from(native int array)               ", 20, function () { return native; }, function (s) { var r = Array.from(s); return r[N - 1]; });
best("Array.from(plain array, identity map fn)   ", 10, function () { return vars; }, function (s) { var r = Array.from(s, id); return r[N - 1]; });
best("manual: for-of loop with push (the protocol)", 20, function () { return vars; }, function (s) { var r = []; for (var x of s) r.push(x); return r[N - 1]; });
best("manual: iterator next() into a result var   ", 20, function () { return vars; }, function (s) { var it = s[Symbol.iterator](), n, c = 0; while (!(n = it.next()).done) c += n.value; return c; });
best("manual: indexed loop with push (no protocol)", 20, function () { return vars; }, function (s) { var r = []; for (var i = 0; i < s.length; i++) r.push(s[i]); return r[N - 1]; });
best("arr.slice()                                 ", 20, function () { return vars; }, function (s) { var r = s.slice(); return r[N - 1]; });
best("Int32Array.from(plain array)                ", 20, function () { return vars; }, function (s) { var r = Int32Array.from(s); return r[N - 1]; });
best("new Int32Array(plain array)                 ", 20, function () { return vars; }, function (s) { var r = new Int32Array(s); return r[N - 1]; });
best("Int32Array.from(plain array, identity map)  ", 10, function () { return vars; }, function (s) { var r = Int32Array.from(s, id); return r[N - 1]; });
