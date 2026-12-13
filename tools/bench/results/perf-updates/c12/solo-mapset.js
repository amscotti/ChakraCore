//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Ten operations of the suite alone in one file: the three Map / Set operations that read 8% or more
// apart between the C11 and the C12 build in ab-c12.txt, three more of that family, and four that
// did not move. Their bench() definitions are cut verbatim from tools/bench/micro; the data is built
// as there (same seeds; the object array is built without the number arrays that precede it in
// 50_array.js, so its values differ and its shape does not).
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
  var dst = new Int32Array(1 << 20);
  var keys = new Array(50000); for (i = 0; i < keys.length; i++) keys[i] = "k" + (r() % 1000000);
  var m = new Map(); for (i = 0; i < keys.length; i++) m.set(keys[i], i);
  var s = new Set(keys);
  var intKeys = new Array(50000); for (i = 0; i < intKeys.length; i++) intKeys[i] = r() | 0;
  var mi = new Map(); for (i = 0; i < intKeys.length; i++) mi.set(intKeys[i], i);
  var r2 = lcg(2024);
  var words = ["lorem", "ipsum", "dolor", "sit", "amet", "consectetur", "adipiscing", "elit", "sed", "do", "eiusmod", "tempor", "incididunt", "ut", "labore", "et", "dolore", "magna", "aliqua"];
  var parts = new Array(30000);
  for (var j = 0; j < parts.length; j++) parts[j] = words[r2() % words.length] + ((j % 9 === 0) ? ".\n" : (j % 5 === 0) ? ", " : " ");
  var text = parts.join("");
  var r3 = lcg(31337);
  var N = 100000;
  var ints = new Array(N); for (var a = 0; a < N; a++) ints[a] = r3() % 1000003;
  var objs = new Array(N); for (a = 0; a < N; a++) objs[a] = { x: r3() % 1000, y: "s" + (r3() % 100), z: r3() / 4294967296 };
  bench("map.get.str.hit", 50, function () { return keys; }, function (k) { var c = 0; for (var i = 0; i < k.length; i++) c += m.get(k[i]); return c | 0; });
  bench("map.get.str.miss", 10, function () { return keys; }, function (k) { var c = 0; for (var i = 0; i < k.length; i++) c += m.get(k[i] + "x") === undefined ? 1 : 0; return c | 0; });
  bench("map.get.int.hit", 50, function () { return intKeys; }, function (k) { var c = 0; for (var i = 0; i < k.length; i++) c += mi.get(k[i]); return c | 0; });
  bench("map.has.int.hit", 50, function () { return intKeys; }, function (k) { var c = 0; for (var i = 0; i < k.length; i++) c += mi.has(k[i]) ? 1 : 0; return c | 0; });
  bench("set.has.str.hit", 50, function () { return keys; }, function (k) { var c = 0; for (var i = 0; i < k.length; i++) c += s.has(k[i]) ? 1 : 0; return c | 0; });
  bench("set.has.str.miss", 10, function () { return keys; }, function (k) { var c = 0; for (var i = 0; i < k.length; i++) c += s.has(k[i] + "x") ? 1 : 0; return c | 0; });
  bench("str.slice.parts", 400, function () { return text; }, function (s) { var c = 0; for (var i = 0; i < 100; i++) c = (c + s.slice(i * 500, i * 500 + 400).length + s[i * 1000].charCodeAt(0)) | 0; return c; });
  bench("arr.some.objs", 300, function () { return objs; }, function (a) { return a.some(function (o) { return o.x === -1; }) ? 1 : 0; });
  bench("ta.fill.i32.1m", 60, function () { return dst; }, function (a) { a.fill(7); return a[0]; });
  bench("arr.map.ints", 20, function () { return ints; }, function (a) { var b = a.map(function (x) { return x + 1; }); return b[5]; });
  print("### TIME: " + total.toFixed(2) + " ms (checksum=" + totalCs + ")");
})();
