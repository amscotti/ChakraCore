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
  var N = 100000;
  var ints = new Array(N); for (var i = 0; i < N; i++) ints[i] = r() % 1000003;
  var holey = new Array(N); for (i = 0; i < N; i += 3) holey[i] = i;
  bench("arr.reverse.100k", 300, function () { return ints; }, function (a) { return a.slice().reverse()[0]; });
  bench("arr.holey.forEach", 20, function () { return holey; }, function (a) { var s = 0; a.forEach(function (x) { s += x; }); return s | 0; });
  var words = ["lorem", "ipsum", "dolor", "sit", "amet", "consectetur", "adipiscing", "elit", "sed", "do", "eiusmod", "tempor", "incididunt", "ut", "labore", "et", "dolore", "magna", "aliqua"];
  var parts = new Array(30000); for (i = 0; i < parts.length; i++) parts[i] = words[r() % words.length] + " ";
  var text = parts.join("");
  bench("re.match.words", 20, function () { return text; }, function (t) { return t.match(/\w+/g).length; });
  bench("re.split", 50, function () { return text; }, function (t) { return t.split(/[ ,]+/).length; });
  print('### TIME: ' + total.toFixed(2) + ' ms (checksum=' + totalCs + ')');
})();
