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
  var r = lcg(31337);
  var N = 100000;
  var ints = new Array(N); for (var i = 0; i < N; i++) ints[i] = r() % 1000003;
  var intsSorted = ints.slice().sort(function (a, b) { return a - b; });
  var floats = new Array(N); for (i = 0; i < N; i++) floats[i] = (r() / 4294967296) * 1000;
  var objs = new Array(N); for (i = 0; i < N; i++) objs[i] = { x: r() % 1000, y: "s" + (r() % 100), z: r() / 4294967296 };
  var strs = new Array(N); for (i = 0; i < N; i++) strs[i] = "s" + (r() % 100000);
  var holey = new Array(N); for (i = 0; i < N; i += 3) holey[i] = i;
  var present = ints[ints.length - 1];
  var absent = -7;

  bench("arr.indexOf.int.present", 400, function () { return ints; }, function (a) { return a.indexOf(present); });
  bench("arr.indexOf.int.absent", 400, function () { return ints; }, function (a) { return a.indexOf(absent); });
  bench("arr.includes.int.absent", 400, function () { return ints; }, function (a) { return a.includes(absent); });
  bench("arr.indexOf.str.absent", 300, function () { return strs; }, function (a) { return a.indexOf("nope"); });
  bench("arr.indexOf.str.present", 300, function () { return strs; }, function (a) { return a.indexOf(strs[strs.length - 1]); });
  bench("arr.lastIndexOf.int.absent", 60, function () { return ints; }, function (a) { return a.lastIndexOf(absent); });
  bench("arr.join.ints", 60, function () { return ints; }, function (a) { return a.join(",").length; });
  bench("arr.join.strs", 40, function () { return strs; }, function (a) { return a.join(",").length % 100000; });
  bench("arr.join.mixed", 40, function () { return objs; }, function (a) { var parts = new Array(a.length); for (var i = 0; i < a.length; i++) parts[i] = (i % 3 === 0) ? a[i].y : a[i].x; return parts.join("|").length % 100000; });
  bench("arr.join.emptySep", 60, function () { return ints; }, function (a) { return a.join("").length % 100000; });
  bench("arr.slice.full", 300, function () { return ints; }, function (a) { return a.slice().length; });
  bench("arr.slice.half", 300, function () { return ints; }, function (a) { return a.slice(1000, 60000).length; });
  bench("arr.concat", 60, function () { return ints; }, function (a) { return a.concat(a.slice(0, 1000)).length; });
  bench("arr.map.ints", 20, function () { return ints; }, function (a) { var b = a.map(function (x) { return x + 1; }); return b[5]; });
  bench("arr.filter.ints", 20, function () { return ints; }, function (a) { return a.filter(function (x) { return (x & 1) === 0; }).length; });
  bench("arr.forEach.ints", 20, function () { return ints; }, function (a) { var s = 0; a.forEach(function (x) { s += x; }); return s | 0; });
  bench("arr.reduce.ints", 20, function () { return ints; }, function (a) { return a.reduce(function (p, x) { return p + x; }, 0) | 0; });
  bench("arr.map.objs", 12, function () { return objs; }, function (a) { var b = a.map(function (o) { return o.x; }); return b[5]; });
  bench("arr.filter.objs", 12, function () { return objs; }, function (a) { return a.filter(function (o) { return o.x > 500; }).length; });
  bench("arr.find.objs", 300, function () { return objs; }, function (a) { return a.find(function (o) { return o.x === 999; }).x; });
  bench("arr.some.objs", 300, function () { return objs; }, function (a) { return a.some(function (o) { return o.x === -1; }) ? 1 : 0; });
  bench("arr.push.pop.1e6", 4, function () { return []; }, function (a) { for (var i = 0; i < 1000000; i++) a.push(i); var s = 0; for (i = 0; i < 1000000; i++) s += a.pop(); return s | 0; });
  bench("arr.shift.100k", 2, function () { return null; }, function () { var a = []; for (var i = 0; i < 100000; i++) a.push(i); var s = 0; for (i = 0; i < 100000; i++) s += a.shift(); return s | 0; });
  bench("arr.unshift.100k", 1, function () { return null; }, function () { var a = []; for (var i = 0; i < 100000; i++) a.unshift(i); return a[0]; });
  bench("arr.sort.ints.default", 3, function () { return ints; }, function (a) { return a.slice().sort()[0]; });
  bench("arr.sort.ints.comparator", 3, function () { return ints; }, function (a) { return a.slice().sort(function (x, y) { return x - y; })[0]; });
  bench("arr.sort.floats.comparator", 3, function () { return floats; }, function (a) { return a.slice().sort(function (x, y) { return x - y; })[0]; });
  bench("arr.sort.strs.default", 3, function () { return strs; }, function (a) { return a.slice().sort()[0]; });
  bench("arr.sort.objs.key", 3, function () { return objs; }, function (a) { return a.slice().sort(function (p, q) { return p.x - q.x; })[0].x; });
  bench("arr.reverse.100k", 300, function () { return ints; }, function (a) { return a.slice().reverse()[0]; });
  bench("arr.holey.forEach", 20, function () { return holey; }, function (a) { var s = 0; a.forEach(function (x) { s += x; }); return s | 0; });
  bench("arr.holey.indexOf", 60, function () { return holey; }, function (a) { return a.indexOf(-1); });
  bench("arr.from.array", 30, function () { return ints; }, function (a) { return Array.from(a).length; });
  bench("arr.spread.copy", 40, function () { return ints; }, function (a) { var b = [].concat(a); return b.length; });
  bench("arr.forof.ints", 20, function () { return ints; }, function (a) { var s = 0; for (var i = 0, n = a.length; i < n; i++) s += a[i]; return s | 0; });

  print("### TIME: " + total.toFixed(2) + " ms (checksum=" + totalCs + ")");
})();
