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
  var N = 1 << 20; // 1M elements
  var i32 = new Int32Array(N); for (i = 0; i < N; i++) i32[i] = r() | 0;
  var f64 = new Float64Array(N); for (i = 0; i < N; i++) f64[i] = (r() / 4294967296) * 100;
  var u8 = new Uint8Array(N); for (i = 0; i < N; i++) u8[i] = r() & 0xff;
  // --- Object property access ---
  var protos = []; for (i = 0; i < 8; i++) { protos.push({ a: i, b: "x", c: 1.5, d: { e: 1 }, m: function () { return this.a; } }); }
  var objs = new Array(20000); for (i = 0; i < objs.length; i++) objs[i] = Object.create(protos[i & 7]);
  for (i = 0; i < objs.length; i++) { objs[i].own = i; objs[i]["p" + (i % 100)] = i; }
  bench("ta.slice.i32.1m", 60, function () { return i32; }, function (a) { return a.slice().length; });
  bench("ta.indexOf.u8.absent", 100, function () { return u8; }, function (a) { return a.indexOf(254) + a.lastIndexOf(253); });
  bench("ta.new.zero.1m", 60, function () { return null; }, function () { return new Int32Array(N).length; });
  bench("obj.keys", 200, function () { return objs[3]; }, function (o) { return Object.keys(o).length; });
  print("### TIME: " + total.toFixed(2) + " ms (checksum=" + totalCs + ")");
})();
