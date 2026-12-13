//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// All-hole sources at a resolution the timer can resolve: 200 iterations of 100,000 holes.
var N = 100000, MN = Date.now;
function best(label, iters, mk, f) { var src = mk(), b = Infinity, cs; for (var rep = 0; rep < 7; rep++) { var t0 = MN(); for (var i = 0; i < iters; i++) cs = f(src); var dt = MN() - t0; if (dt < b) b = dt; } print(label + ": " + (b / iters * 1e6 / N).toFixed(2) + " ns/element (" + cs + ")"); }
var t = new Int32Array(N);
best("100,000 holes, one element at the end  ", 200, function () { var a = []; a[N - 1] = 1; return a; }, function (s) { t.set(s); return t[N - 1]; });
best("100,000 holes from Array(N)            ", 200, function () { return Array(N); }, function (s) { t.set(s); return t[0]; });
best("every other element a hole             ", 100, function () { var a = []; for (var i = 0; i < N; i += 2) a[i] = i; return a; }, function (s) { t.set(s); return t[N - 2]; });
best("hole, then 99,999 numbers (one stretch)", 200, function () { var a = []; for (var i = 1; i < N; i++) a[i] = i; return a; }, function (s) { t.set(s); return t[N - 1]; });
best("an object every 10th element           ", 40, function () { var a = []; for (var i = 0; i < N; i++) a[i] = i % 10 === 0 ? { valueOf: function () { return 1; } } : i; return a; }, function (s) { t.set(s); return t[N - 1]; });
