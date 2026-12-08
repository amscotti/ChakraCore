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
  var r = lcg(2024);

  // ~200K char ASCII text with punctuation & spaces, built from words.
  var words = ["lorem", "ipsum", "dolor", "sit", "amet", "consectetur", "adipiscing", "elit", "sed", "do", "eiusmod", "tempor", "incididunt", "ut", "labore", "et", "dolore", "magna", "aliqua"];
  var parts = new Array(30000);
  for (var i = 0; i < parts.length; i++) parts[i] = words[r() % words.length] + ((i % 9 === 0) ? ".\n" : (i % 5 === 0) ? ", " : " ");
  var text = parts.join("");
  var up = text.toUpperCase();
  var wordsOnly = (function () { var a = []; for (i = 0; i < 20000; i++) a.push(words[r() % words.length]); return a; })();
  var joined = wordsOnly.join(" ");
  var needleMid = "dolor sit amet, consectetur adipiscing elit";
  var needleAbsent = "zzqqxx not present in the text at all";
  var needleEnd = text.substr(text.length - 40, 40);
  var u16 = (function () { var a = []; for (i = 0; i < wordsOnly.length; i++) a.push(wordsOnly[i] + "\u00e9\u4e2d\ud83d\ude00" + String.fromCharCode(0xd800 + (i & 0x3ff), 0xdc00 + (i & 0x3ff))); return a; })();
  var u16text = u16.join(" ");

  bench("str.indexOf.mid", 300, function () { return text; }, function (s) { return s.indexOf(needleMid); });
  bench("str.indexOf.absent", 100, function () { return text; }, function (s) { return s.indexOf(needleAbsent) + s.indexOf("labore") + s.indexOf("zz"); });
  bench("str.indexOf.end", 300, function () { return text; }, function (s) { return s.indexOf(needleEnd); });
  bench("str.lastIndexOf.absent", 100, function () { return text; }, function (s) { return s.lastIndexOf(needleAbsent); });
  bench("str.includes", 300, function () { return text; }, function (s) { return (s.includes(needleMid) ? 1 : 0) + (s.includes(needleAbsent) ? 2 : 0); });
  bench("str.split.words", 100, function () { return joined; }, function (s) { return strCs(s.split(" ").join("|")); });
  bench("str.split.regex", 50, function () { return text; }, function (s) { return strCs(s.split(/[ ,.\n]+/).join("|")); });
  bench("str.toLowerCase.ascii200k", 300, function () { return up; }, strCs);
  bench("str.toUpperCase.ascii200k", 300, function () { return text; }, strCs);
  bench("str.toLowerCase.u16", 200, function () { return u16text.toUpperCase(); }, strCs);
  bench("str.trim.long", 300, function () { return "   " + text + "   "; }, strCs);
  bench("str.substring.20k", 2000, function () { return text; }, function (s) { var c = 0; for (var i = 0; i < 50; i++) c = (c + s.substr(i * 1000, 500).length) | 0; return c; });
  bench("str.concat.+=.200k", 200, function () { return parts; }, function (p) { var s = ""; for (var i = 0; i < 2000; i++) s += p[i]; return s.length; });
  bench("str.concat.join.200k", 300, function () { return parts; }, function (p) { return p.join("").length; });
  bench("str.concat.pluschain", 500, function () { return words; }, function (w) { var s = ""; for (var i = 0; i < 2000; i++) s = s + w[i & 15] + "-"; return s.length; });
  bench("str.repeat.padStart", 300, function () { return "abc"; }, function (s) { return s.repeat(5000).padStart(20000, "xy").length; });
  bench("str.replace.fn", 50, function () { return text; }, function (s) { return strCs(s.replace(/o/g, function (m) { return "0"; })); });
  bench("str.replace.str.global", 50, function () { return text; }, function (s) { return strCs(s.replace(/o/g, "0")); });
  bench("str.match.words", 50, function () { return text; }, function (s) { return s.match(/\w+/g).length; });
  bench("str.charCodeAt.loop200k", 200, function () { return text; }, function (s) { var c = 0; for (var i = 0; i < s.length; i++) c = (c + s.charCodeAt(i)) | 0; return c; });
  bench("str.charAt.loop200k", 200, function () { return text; }, function (s) { var c = 0; for (var i = 0; i < s.length; i++) c = (c + s.charAt(i).charCodeAt(0)) | 0; return c; });
  bench("str.cmp.equal200k", 500, function () { return text; }, function (s) { return (s === text.substr(0)) ? 1 : 0; });
  bench("str.startsWith.endsWith", 500, function () { return text; }, function (s) { return (s.startsWith("lorem") ? 1 : 0) + (s.endsWith(needleEnd) ? 2 : 0) + s.startsWith("ipsum", 6); });
  bench("str.slice.parts", 400, function () { return text; }, function (s) { var c = 0; for (var i = 0; i < 100; i++) c = (c + s.slice(i * 500, i * 500 + 400).length + s[i * 1000].charCodeAt(0)) | 0; return c; });

  print("INFO text chars=" + text.length + " u16 chars=" + u16text.length);
  print("### TIME: " + total.toFixed(2) + " ms (checksum=" + totalCs + ")");
})();
