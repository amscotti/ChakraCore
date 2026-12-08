//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Deterministic inputs; each OP prints best-of-5 wall ms and a checksum.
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
  function randBytes(n, seed) { var r = lcg(seed), b = new Uint8Array(n); for (var i = 0; i < n; i++) b[i] = r() & 0xff; return b; }
  function taCs(ta) { var s = ta.length >>> 0; var n = ta.length; for (var i = 0; i < n; i += 997) s = (s + ta[i] * (i + 1)) | 0; return s; }
  function strCs(s) { var n = s.length, c = n; for (var i = 0; i < n; i += 997) c = (c * 31 + s.charCodeAt(i)) | 0; return (c ^ (s.charCodeAt(n > 0 ? n - 1 : 0) << 3)) | 0; }

  var N = 1 << 20; // 1 MiB of bytes
  var bytes1m = randBytes(N, 12345);
  var b64_1m = bytes1m.toBase64();           // ~1.4M chars
  var hex_1m = bytes1m.toHex();              // 2M chars
  var bytes64k = randBytes(1 << 16, 777);
  var b64_64k = bytes64k.toBase64();         // ~87K chars (> 1KB stack path)
  var b64_1k = randBytes(700, 99).toBase64();// ~934 chars decoded 700 bytes (<= 1024: stack path)

  bench("b64.decode.1m", 8, function () { return b64_1m; }, function (s) { return taCs(Uint8Array.fromBase64(s)); });
  bench("b64.decode.64k", 100, function () { return b64_64k; }, function (s) { return taCs(Uint8Array.fromBase64(s)); });
  bench("b64.decode.700b", 3000, function () { return b64_1k; }, function (s) { return taCs(Uint8Array.fromBase64(s)); });
  bench("b64.encode.1m", 8, function () { return bytes1m; }, function (b) { return strCs(b.toBase64()); });
  bench("b64.encode.64k", 100, function () { return bytes64k; }, function (b) { return strCs(b.toBase64()); });
  bench("hex.decode.1m", 8, function () { return hex_1m; }, function (s) { return taCs(Uint8Array.fromHex(s)); });
  bench("hex.encode.1m", 8, function () { return bytes1m; }, function (b) { return strCs(b.toHex()); });
  var target = new Uint8Array(N);
  bench("b64.setFromBase64.1m", 8, function () { return b64_1m; }, function (s) { target.setFromBase64(s); return taCs(target); });
  bench("hex.setFromHex.1m", 8, function () { return hex_1m; }, function (s) { target.setFromHex(s); return taCs(target); });

  print("### TIME: " + total.toFixed(2) + " ms (checksum=" + totalCs + ")");
})();
