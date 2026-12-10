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

  // --- Object property access ---
  var protos = []; for (i = 0; i < 8; i++) { protos.push({ a: i, b: "x", c: 1.5, d: { e: 1 }, m: function () { return this.a; } }); }
  var objs = new Array(20000); for (i = 0; i < objs.length; i++) objs[i] = Object.create(protos[i & 7]);
  for (i = 0; i < objs.length; i++) { objs[i].own = i; objs[i]["p" + (i % 100)] = i; }
  bench("obj.read.proto-chain", 100, function () { return objs; }, function (a) { var c = 0; for (var i = 0; i < a.length; i++) c += a[i].c; return c | 0; });
  bench("obj.write.keyed", 20, function () { return objs; }, function (a) { for (var i = 0; i < a.length; i++) a[i]["p" + (i % 100)] = i + 1; return a[5].own; });
  bench("obj.hasOwn", 200, function () { return objs; }, function (a) { var c = 0; for (var i = 0; i < 2000; i++) c += Object.prototype.hasOwnProperty.call(a[i], "own") ? 1 : 0; return c; });
  // Timeline of the round-trip closure in this context (after the three operations above): ms per block of 5000.
  (function () {
    var blocks = +(WScript.Arguments.length ? WScript.Arguments[0] : 40), out = [];
    for (var b = 0; b < blocks; b++) { var t0 = MN(); for (var i = 0; i < 5000; i++) totalCs = JSON.parse(JSON.stringify({ a: 1, b: "s", c: [1, 2, 3] })).c[1]; out.push((MN() - t0).toFixed(2)); }
    print("round-trip timeline, ms per 5000: " + out.join(" "));
  })();

  bench("obj.literal.small", 20000, function () { return null; }, function () { return ({ x: 1, y: 2, z: 3 }).z; });
  bench("obj.assign", 1000, function () { return objs[3]; }, function (o) { return Object.keys(Object.assign({}, o, { q: 1 })).length; });
  bench("obj.defineprop", 400, function () { return null; }, function () { var o = {}; for (var i = 0; i < 100; i++) Object.defineProperty(o, "p" + i, { value: i, writable: true, enumerable: true, configurable: true }); return o.p99; });
  print('### TIME: ' + total.toFixed(2) + ' ms (checksum=' + totalCs + ')');
})();
