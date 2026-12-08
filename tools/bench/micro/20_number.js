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
  function strCs(s) { var n = s.length, c = 0; for (var i = 0; i < n; i++) c = (c * 31 + s.charCodeAt(i)) | 0; return (c ^ n) | 0; }

  var r = lcg(4242);
  var K = 4096;
  // Mixed populations, each of length K:
  var smallInts = new Array(K);      // 0..9999 (fast-path candidate)
  var ints = new Array(K);           // full 31-bit ints
  var typical = new Array(K);        // "typical" doubles with ~15-17 sig digits
  var precise = new Array(K);        // doubles requiring 17 digits
  var tiny = new Array(K);           // small magnitudes 1e-8 .. 1e-3
  var huge = new Array(K);           // 1e15 .. 1e300
  var specials = new Array(K);       // NaN/Infinity/-0 mix
  for (var i = 0; i < K; i++) {
    smallInts[i] = r() % 10000;
    ints[i] = (r() | 0);
    typical[i] = (r() / 4294967296) * 1e6 - 5e5;
    precise[i] = (r() * 4294967296 + r()) / 1e10; // many digits
    tiny[i] = (r() + 1) / 4294967296 / 1e3;
    huge[i] = Math.pow(10, (r() % 280) - 20) * (1 + (r() / 4294967296));
    specials[i] = (i % 7 === 0) ? NaN : (i % 7 === 1) ? Infinity : (i % 7 === 2) ? -0 : (i % 7 === 3) ? 1e21 : (i % 7 === 4) ? 1e-7 : (i % 7 === 5) ? 123456789012345680000 : -1.5;
  }
  function all(arr, f) { var c = 0; for (var i = 0; i < K; i++) c = (c + strCs(f(arr[i]))) | 0; return c; }

  bench("num.tostr.smallInt", 40, function () { return smallInts; }, function (a) { return all(a, function (x) { return String(x); }); });
  bench("num.tostr.int31", 40, function () { return ints; }, function (a) { return all(a, function (x) { return String(x); }); });
  bench("num.tostr.typical", 40, function () { return typical; }, function (a) { return all(a, function (x) { return String(x); }); });
  bench("num.tostr.precise", 40, function () { return precise; }, function (a) { return all(a, function (x) { return String(x); }); });
  bench("num.tostr.tiny", 40, function () { return tiny; }, function (a) { return all(a, function (x) { return String(x); }); });
  bench("num.tostr.huge", 40, function () { return huge; }, function (a) { return all(a, function (x) { return String(x); }); });
  bench("num.tostr.special", 40, function () { return specials; }, function (a) { return all(a, function (x) { return String(x); }); });
  bench("num.toFixed2", 40, function () { return typical; }, function (a) { return all(a, function (x) { return x.toFixed(2); }); });
  bench("num.toFixed6.int", 40, function () { return ints; }, function (a) { return all(a, function (x) { return x.toFixed(6); }); });
  bench("num.toExp3", 40, function () { return typical; }, function (a) { return all(a, function (x) { return x.toExponential(3); }); });
  bench("num.toPrec10", 40, function () { return typical; }, function (a) { return all(a, function (x) { return x.toPrecision(10); }); });
  bench("num.tostr.radix36", 40, function () { return smallInts; }, function (a) { return all(a, function (x) { return x.toString(36); }); });
  bench("num.tostr.radix16", 40, function () { return ints; }, function (a) { return all(a, function (x) { return x.toString(16); }); });

  // Parsing
  var typicalStr = new Array(K), tinyStr = new Array(K), hugeStr = new Array(K), intStr = new Array(K);
  for (i = 0; i < K; i++) { typicalStr[i] = String(typical[i]); tinyStr[i] = String(tiny[i]); hugeStr[i] = String(huge[i]); intStr[i] = String(ints[i]); }
  function parseAll(arr) { var c = 0; for (var i = 0; i < K; i++) c = (c + Math.round(Number(arr[i]) * 1000)) | 0; return c; }
  bench("num.parse.typical", 40, function () { return typicalStr; }, parseAll);
  bench("num.parse.tiny", 40, function () { return tinyStr; }, parseAll);
  bench("num.parse.huge", 40, function () { return hugeStr; }, parseAll);
  bench("num.parseInt31", 40, function () { return intStr; }, parseAll);
  function pfAll(arr) { var c = 0; for (var i = 0; i < K; i++) c = (c + Math.round(parseFloat(arr[i]) * 1000)) | 0; return c; }
  bench("num.parseFloat.typical", 40, function () { return typicalStr; }, pfAll);

  print("### TIME: " + total.toFixed(2) + " ms (checksum=" + totalCs + ")");
})();
