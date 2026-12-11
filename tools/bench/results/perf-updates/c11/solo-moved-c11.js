//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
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

  var N = 1 << 20;
  var i32 = new Int32Array(N); for (var i = 0; i < N; i++) i32[i] = r() | 0;
  var f64 = new Float64Array(N); var u8dst = new Uint8Array(N); var dst = new Int32Array(N);
  var M = 100000;
  var ints = new Array(M); for (i = 0; i < M; i++) ints[i] = r() % 1000003;
  var objs = new Array(M); for (i = 0; i < M; i++) objs[i] = { x: r() % 1000, y: "s" + (r() % 100), z: r() / 4294967296 };
  bench("ta.set.f64.from.i32.1m", 60, function () { return i32; }, function (a) { f64.set(a); return f64[7]; });
  bench("ta.set.u8.from.i32.1m", 60, function () { return i32; }, function (a) { u8dst.set(a); return u8dst[7]; });
  bench("ta.fill.i32.1m", 60, function () { return dst; }, function (a) { a.fill(7); return a[0]; });
  bench("new.Function.small", 2000, function () { return null; }, function () { return new Function("a", "b", "return a + b")(1, 2); });
  bench("eval.global.small", 1000, function () { return null; }, function () { return eval("1 + 1"); });
  bench("arr.map.ints", 20, function () { return ints; }, function (a) { var b = a.map(function (x) { return x + 1; }); return b[5]; });
  bench("arr.map.objs", 12, function () { return objs; }, function (a) { var b = a.map(function (o) { return o.x; }); return b[5]; });
  bench("arr.forEach.ints", 20, function () { return ints; }, function (a) { var s = 0; a.forEach(function (x) { s += x; }); return s | 0; });
  print('### TIME: ' + total.toFixed(2) + ' ms (checksum=' + totalCs + ')');
})();
