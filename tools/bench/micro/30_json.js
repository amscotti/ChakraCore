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
  function strCs(s) { var n = s.length, c = n; for (var i = 0; i < n; i += 997) c = (c * 31 + s.charCodeAt(i)) | 0; return (c ^ (s.charCodeAt(n > 0 ? n - 1 : 0) << 3)) | 0; }

  var r = lcg(777);
  // Mixed document: array of records with nested objects, strings with escapes, numbers of varied shape.
  var words = ["alpha", "beta", "gamma", "delta", "epsilon", "zeta", "eta", "theta", "iota", "kappa"];
  var records = new Array(2000);
  for (var i = 0; i < records.length; i++) {
    records[i] = {
      id: i,
      name: words[r() % words.length] + "-" + (r() % 1000),
      tags: [words[r() % words.length], words[r() % words.length], words[r() % words.length]],
      score: (r() / 4294967296) * 100,
      count: r() | 0,
      big: r() * 4294967296 + r(),
      small: (r() + 1) / 4294967296,
      flag: (r() & 1) === 1,
      note: (i % 3 === 0) ? "quote \" backslash \\ newline \n tab \t unicode \u00e9 \u4e2d \ud83d\ude00 end" : null,
      nested: { x: r() % 360, y: r() % 360, z: (r() % 1000) / 10, deep: { a: 1, b: "two", c: [1, 2.5, -3, null, true, false] } }
    };
  }
  var mixedDoc = JSON.stringify(records);
  // Number-heavy document (financial-like): array of arrays of numbers.
  var nums = new Array(8000);
  for (i = 0; i < nums.length; i++) { nums[i] = [r() % 100000, (r() / 4294967296) * 1e3, -((r() % 10000) / 100), r() * 4294967296 + r()]; }
  var numDoc = JSON.stringify(nums);
  // String-heavy document.
  var strs = new Array(4000);
  for (i = 0; i < strs.length; i++) { strs[i] = words[r() % words.length] + " lorem ipsum dolor sit amet " + (r() % 100000) + " consectetur adipiscing elit"; }
  var strDoc = JSON.stringify(strs);
  // Deep nesting.
  var deep = 0; var deepObj = null; var stack = [];
  for (i = 0; i < 60; i++) { var o = { v: i, arr: [i, i + 1, i + 2] }; stack.push(o); if (deepObj) { o.child = deepObj; } deepObj = o; }
  var deepDoc = JSON.stringify(deepObj);

  function parseCs(doc) {
    var v = JSON.parse(doc); var c = v.length;
    for (var i = 0; i < v.length; i += 7) { var e = v[i]; c = (c + (typeof e === "object" ? (e.id | 0) + ((e.score * 10) | 0) : 0)) | 0; }
    return c;
  }
  bench("json.parse.mixed", 60, function () { return mixedDoc; }, parseCs);
  bench("json.parse.nums", 60, function () { return numDoc; }, parseCs);
  bench("json.parse.strs", 60, function () { return strDoc; }, parseCs);
  bench("json.parse.deep", 2000, function () { return deepDoc; }, function (d) { var v = JSON.parse(d), c = 0, o = v; while (o) { c = (c + o.v) | 0; o = o.child; } return c; });
  bench("json.stringify.mixed", 30, function () { return records; }, function (o) { return strCs(JSON.stringify(o)); });
  bench("json.stringify.nums", 30, function () { return nums; }, function (o) { return strCs(JSON.stringify(o)); });
  bench("json.stringify.strs", 30, function () { return strs; }, function (o) { return strCs(JSON.stringify(o)); });
  bench("json.stringify.indent2.mixed", 20, function () { return records; }, function (o) { return strCs(JSON.stringify(o, null, 2)); });
  bench("json.parse.reviver.mixed", 20, function () { return mixedDoc; }, function (d) {
    var n = 0; JSON.parse(d, function (k, v) { if (k === "id") n = (n + v) | 0; return v; }); return n; });
  // The string results of stringify are large; verify parse(stringify) roundtrip identity for the mixed doc.
  var rt = JSON.stringify(JSON.parse(mixedDoc));
  print("INFO mixedDoc chars=" + mixedDoc.length + " numDoc=" + numDoc.length + " strDoc=" + strDoc.length + " roundtrip=" + (rt === mixedDoc));

  print("### TIME: " + total.toFixed(2) + " ms (checksum=" + totalCs + ")");
})();
