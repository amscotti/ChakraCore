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

  // --- Typed arrays ---
  var N = 1 << 20; // 1M elements
  var i32 = new Int32Array(N); for (i = 0; i < N; i++) i32[i] = r() | 0;
  var f64 = new Float64Array(N); for (i = 0; i < N; i++) f64[i] = (r() / 4294967296) * 100;
  var u8 = new Uint8Array(N); for (i = 0; i < N; i++) u8[i] = r() & 0xff;
  var dst = new Int32Array(N);
  // Typed-array search (raw-scan candidate): match at the very end (worst case), absent, NaN, lastIndexOf.
  var i8 = new Int8Array(N); for (i = 0; i < N; i++) i8[i] = (r() & 0xff) | 0x80;
  var u32 = new Uint32Array(N); for (i = 0; i < N; i++) u32[i] = (r() >>> 1) & 0x3fffffff;
  var f64nan = new Float64Array(N); for (i = 0; i < N; i++) f64nan[i] = (r() / 4294967296) * 100;
  i32[N - 1] = -123456789; f64[N - 1] = 98765.4321; u32[N - 1] = 3000000000; f64nan[N - 1] = NaN;
  // Cross-kind copies through the raw element conversion (was: box each element, convert, store).
  // Own PRNG and destination arrays, so every other op keeps its data unchanged.
  var r2 = lcg(4242), u8dst = new Uint8Array(N), i32dst = new Int32Array(N), f32dst = new Float32Array(N), f64dst = new Float64Array(N), f32src = new Float32Array(N);
  for (i = 0; i < N; i++) f32src[i] = (r2() / 4294967296) * 100 - 50;
  var rab = new ArrayBuffer(1 << 20, { maxByteLength: 2 << 20 });

  // --- Map / Set ---
  var keys = new Array(50000); for (i = 0; i < keys.length; i++) keys[i] = "k" + (r() % 1000000);
  var m = new Map(); for (i = 0; i < keys.length; i++) m.set(keys[i], i);
  var s = new Set(keys);
  var intKeys = new Array(50000); for (i = 0; i < intKeys.length; i++) intKeys[i] = r() | 0;
  var mi = new Map(); for (i = 0; i < intKeys.length; i++) mi.set(intKeys[i], i);
  var objKeys = new Array(20000); for (i = 0; i < objKeys.length; i++) objKeys[i] = { id: i };
  var mo = new Map(); for (i = 0; i < objKeys.length; i++) mo.set(objKeys[i], i);

  // --- RegExp ---
  var words = ["lorem", "ipsum", "dolor", "sit", "amet", "consectetur", "adipiscing", "elit", "sed", "do", "eiusmod", "tempor", "incididunt", "ut", "labore", "et", "dolore", "magna", "aliqua"];
  var parts = new Array(30000); for (i = 0; i < parts.length; i++) parts[i] = words[r() % words.length] + " ";
  var text = parts.join("");
  bench("re.exec.literal.global", 100, function () { return text; }, function (t) { var re = /dolor/g, c = 0, m; while ((m = re.exec(t)) !== null) c++; return c; });
  bench("re.exec.word.global", 20, function () { return text; }, function (t) { var re = /\w+/g, c = 0; while (re.exec(t) !== null) c++; return c; });
  bench("re.exec.class.global", 20, function () { return text; }, function (t) { var re = /[a-z]{4,}/g, c = 0; while (re.exec(t) !== null) c++; return c; });
  bench("re.test.absent", 200, function () { return text; }, function (t) { return /zzqqx/.test(t) ? 1 : 0; });
  bench("re.test.prefix", 500, function () { return text; }, function (t) { return /^lorem/.test(t) ? 1 : 0; });
  bench("re.match.words", 20, function () { return text; }, function (t) { return t.match(/\w+/g).length; });
  bench("re.replace.global", 20, function () { return text; }, function (t) { return t.replace(/o/g, "0").length; });
  bench("re.split", 50, function () { return text; }, function (t) { return t.split(/[ ,]+/).length; });
  bench("re.search", 200, function () { return text; }, function (t) { return t.search(/aliqua/); });
  var short = "user@example.com 2024-01-15 12:34:56 lorem ipsum dolor sit amet";
  bench("re.short.match", 3000, function () { return short; }, function (t) { return /(\d+)-(\d+)-(\d+)/.exec(t).length; });
  bench("re.new.compile", 20000, function () { return null; }, function () { return new RegExp("a+b*c").source.length; });
  print("### TIME: " + total.toFixed(2) + " ms (checksum=" + totalCs + ")");
})();
