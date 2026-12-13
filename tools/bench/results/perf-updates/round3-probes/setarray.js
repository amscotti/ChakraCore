//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
var N = 100000, MN = Date.now;
function best(label, iters, f) { var b = Infinity, cs; for (var rep = 0; rep < 7; rep++) { var t0 = MN(); for (var i = 0; i < iters; i++) cs = f(); var dt = MN() - t0; if (dt < b) b = dt; } print(label + ": " + (b / iters * 1e6 / N).toFixed(2) + " ns/element  (" + cs + ")"); }
var ints = []; for (var i = 0; i < N; i++) ints.push(i | 0);
var doubles = []; for (var i = 0; i < N; i++) doubles.push(i + 0.5);
var mixed = []; for (var i = 0; i < N; i++) mixed.push(i % 10 === 0 ? { valueOf: function () { return 1; } } : i);
var holey = []; for (var i = 0; i < N; i++) { if (i % 2 === 0) holey.push(i); else holey.length++; }   // every other element a hole
var sparse = []; sparse[N - 1] = 1;                                                                  // one element at the end
var i32 = new Int32Array(N), f64 = new Float64Array(N), u8c = new Uint8ClampedArray(N);
best("set(ints)      -> Int32Array  ", 40, function () { i32.set(ints); return i32[N - 1]; });
best("set(doubles)   -> Float64Array", 40, function () { f64.set(doubles); return f64[N - 1]; });
best("set(holey)     -> Int32Array  ", 40, function () { i32.set(holey); return i32[N - 1]; });
best("set(sparse)    -> Int32Array  ", 20, function () { i32.set(sparse); return i32[N - 1]; });
best("set(mixed objs)-> Int32Array  ", 10, function () { i32.set(mixed); return i32[N - 1]; });
best("new Int32Array(ints)          ", 40, function () { return new Int32Array(ints)[N - 1]; });
