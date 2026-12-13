//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Six operations of the suite alone in one file: the five that read 3% or more apart between the C12
// and the C13 build in ab-c13.txt, and one control. bench() definitions cut verbatim from
// tools/bench/micro; data built as there (same seeds, same order of draws).
(function () {
  var MN = (typeof WScript !== "undefined" && WScript.monotonicNow)
    ? function () { return WScript.monotonicNow(); } : function () { return Date.now(); };
  var total = 0, totalCs = 0;
  function bench(name, iters, setup, fn) {
    var ctx = setup();
    for (var w = 0; w < 3; w++) fn(ctx);
    var best = Infinity, cs = 0;
    for (var r = 0; r < 5; r++) {
      var t0 = MN();
      for (var i = 0; i < iters; i++) cs = fn(ctx);
      var dt = MN() - t0;
      if (dt < best) best = dt;
    }
    print("OP " + name + " " + best.toFixed(3) + " " + cs);
    total += best; totalCs = (totalCs + cs) | 0;
  }
  function lcg(seed) { var s = seed >>> 0; return function () { s = (s * 1664525 + 1013904223) >>> 0; return s; }; }
  var r = lcg(5150);
  var i;
  var N = 1 << 20; // 1M elements
  var i32 = new Int32Array(N); for (i = 0; i < N; i++) i32[i] = r() | 0;
  var f64 = new Float64Array(N); for (i = 0; i < N; i++) f64[i] = (r() / 4294967296) * 100;
  var u8 = new Uint8Array(N); for (i = 0; i < N; i++) u8[i] = r() & 0xff;
  var r2 = lcg(4242), u8dst = new Uint8Array(N), i32dst = new Int32Array(N), f32dst = new Float32Array(N), f64dst = new Float64Array(N), f32src = new Float32Array(N);
  for (i = 0; i < N; i++) f32src[i] = (r2() / 4294967296) * 100 - 50;
  bench("ta.set.u8.from.i32.1m", 60, function () { return i32; }, function (a) { u8dst.set(a); return u8dst[7]; });
  bench("ta.set.i32.from.u8.1m", 60, function () { return u8; }, function (a) { i32dst.set(a); return i32dst[7]; });
  bench("ta.new.zero.1m", 60, function () { return null; }, function () { return new Int32Array(N).length; });
  bench("ta.ab.create4k", 5000, function () { return null; }, function () { return new ArrayBuffer(4096).byteLength; });
  var r3 = lcg(31337);
  var M = 100000;
  var ints = new Array(M); for (var a = 0; a < M; a++) ints[a] = r3() % 1000003;
  var floats = new Array(M); for (a = 0; a < M; a++) floats[a] = (r3() / 4294967296) * 1000;
  var objs = new Array(M); for (a = 0; a < M; a++) objs[a] = { x: r3() % 1000, y: "s" + (r3() % 100), z: r3() / 4294967296 };
  var strs = new Array(M); for (a = 0; a < M; a++) strs[a] = "s" + (r3() % 100000);
  bench("arr.indexOf.str.absent", 300, function () { return strs; }, function (a) { return a.indexOf("nope"); });
  bench("arr.sort.objs.key", 3, function () { return objs; }, function (a) { return a.slice().sort(function (p, q) { return p.x - q.x; })[0].x; });
  print("### TIME: " + total.toFixed(2) + " ms (checksum=" + totalCs + ")");
})();
