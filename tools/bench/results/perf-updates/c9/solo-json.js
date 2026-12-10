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

  var small = { a: 1, b: "s", c: [1, 2, 3] };
  var smallText = JSON.stringify(small);
  bench("json.literal.small", 5000, function () { return null; }, function () { return ({ a: 1, b: "s", c: [1, 2, 3] }).c[1]; });
  bench("json.stringify.small", 5000, function () { return small; }, function (o) { return JSON.stringify(o).length; });
  bench("json.parse.small", 5000, function () { return smallText; }, function (t) { return JSON.parse(t).c[1]; });
  bench("obj.json.roundtrip.small", 5000, function () { return null; }, function () { return JSON.parse(JSON.stringify({ a: 1, b: "s", c: [1, 2, 3] })).c[1]; });
  print('### TIME: ' + total.toFixed(2) + ' ms (checksum=' + totalCs + ')');
})();
