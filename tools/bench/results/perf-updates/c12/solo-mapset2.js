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
  var keys = new Array(50000); for (i = 0; i < keys.length; i++) keys[i] = "k" + (r() % 1000000);
  var m = new Map(); for (i = 0; i < keys.length; i++) m.set(keys[i], i);
  var s = new Set(keys);
  var intKeys = new Array(50000); for (i = 0; i < intKeys.length; i++) intKeys[i] = r() | 0;
  var mi = new Map(); for (i = 0; i < intKeys.length; i++) mi.set(intKeys[i], i);
  bench("map.set.new.50k", 4, function () { return keys; }, function (k) { var mm = new Map(); for (var i = 0; i < k.length; i++) mm.set(k[i], i); return mm.size; });
  bench("map.get.str.hit", 50, function () { return keys; }, function (k) { var c = 0; for (var i = 0; i < k.length; i++) c += m.get(k[i]); return c | 0; });
  bench("map.get.str.miss", 10, function () { return keys; }, function (k) { var c = 0; for (var i = 0; i < k.length; i++) c += m.get(k[i] + "x") === undefined ? 1 : 0; return c | 0; });
  bench("map.get.int.hit", 50, function () { return intKeys; }, function (k) { var c = 0; for (var i = 0; i < k.length; i++) c += mi.get(k[i]); return c | 0; });
  bench("map.has.int.hit", 50, function () { return intKeys; }, function (k) { var c = 0; for (var i = 0; i < k.length; i++) c += mi.has(k[i]) ? 1 : 0; return c | 0; });
  bench("set.has.str.hit", 50, function () { return keys; }, function (k) { var c = 0; for (var i = 0; i < k.length; i++) c += s.has(k[i]) ? 1 : 0; return c | 0; });
  bench("set.has.str.miss", 10, function () { return keys; }, function (k) { var c = 0; for (var i = 0; i < k.length; i++) c += s.has(k[i] + "x") ? 1 : 0; return c | 0; });
  bench("map.iter.forof", 50, function () { return m; }, function (mm) { var c = 0; mm.forEach(function (v, k) { c += v; }); return c | 0; });
  bench("map.delete.readd", 4, function () { return keys; }, function (k) { var mm = new Map(k.map(function (x, i) { return [x, i]; })); for (var i = 0; i < k.length; i++) mm.delete(k[i]); return mm.size; });
  var objKeys = new Array(20000); for (i = 0; i < objKeys.length; i++) objKeys[i] = { id: i };
  var mo = new Map(); for (i = 0; i < objKeys.length; i++) mo.set(objKeys[i], i);
  bench("map.get.obj.hit", 50, function () { return objKeys; }, function (k) { var c = 0; for (var i = 0; i < k.length; i++) c += mo.get(k[i]); return c | 0; });
  print("### TIME: " + total.toFixed(2) + " ms (checksum=" + totalCs + ")");
})();
