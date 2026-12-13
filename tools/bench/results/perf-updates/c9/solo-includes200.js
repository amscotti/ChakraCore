//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
(function () {
  var MN = Date.now;
  var total = 0, totalCs = 0;
  var N = 1 << 20;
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
  var r = lcg(12345), i;
  var i32 = new Int32Array(N); for (i = 0; i < N; i++) i32[i] = r() | 0;
  i32[N - 1] = -123456789;
  bench("ta.indexOf.i32.absent", 200, function () { return i32; }, function (a) { return a.indexOf(-559038737); });
  bench("ta.includes.i32.absent", 200, function () { return i32; }, function (a) { return a.includes(-559038737); });
  bench("ta.includes.i32.end", 200, function () { return i32; }, function (a) { return a.includes(-123456789); });
  print("### TIME: " + total.toFixed(2) + " ms (checksum=" + totalCs + ")");
})();
