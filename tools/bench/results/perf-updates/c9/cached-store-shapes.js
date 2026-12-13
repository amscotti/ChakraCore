//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
function own(o, k) { return Object.prototype.hasOwnProperty.call(o, k); }
function mk() { var t = new Int32Array(2), o = Object.create(t); return { t: t, o: o }; }
var out = [];
// A. the key literal is also used as a property name in the same function, so the constant is a property string
(function () { var x = {}; x["1.5"] = 1; var k = "1.5", s = mk(); s.o[k] = 5; out.push("A property-string key '1.5' via variable: " + own(s.o, "1.5")); })();
(function () { var x = {}; x["-1"] = 1; var k = "-1", s = mk(); s.o[k] = 5; out.push("B property-string key '-1' via variable: " + own(s.o, "-1")); })();
(function () { var x = {}; x["-0"] = 1; var k = "-0", s = mk(); s.o[k] = 5; out.push("C property-string key '-0' via variable: " + own(s.o, "-0")); })();
(function () { var x = {}; x["5"] = 1; var k = "5", s = mk(); s.o[k] = 5; out.push("D property-string key '5' via variable: " + own(s.o, "5")); })();
// B. literal directly in the brackets, after the same literal was used as a property name
(function () { var x = {}; x["1.5"] = 1; var s = mk(); s.o["1.5"] = 5; out.push("E literal '1.5' in brackets: " + own(s.o, "1.5")); })();
// C. the same store site run twice (the second time a property string exists)
(function () { var s1 = mk(), s2 = mk(); s1.o["1.5"] = 5; s2.o["1.5"] = 5; out.push("F literal twice, two sites' results: " + own(s1.o, "1.5") + "," + own(s2.o, "1.5")); })();
// D. proxy in the chain, non-integer key, proxy without traps (SetPropertyWPCacheKind recursion)
(function () { var t = new Int32Array(2), target = Object.create(t), p = new Proxy(target, {}), o = Object.create(p), s = mk();
  var t2 = new Int32Array(2); Object.setPrototypeOf(target, t2); o["1.5"] = 5; out.push("G proxy then typed array, key '1.5': " + own(o, "1.5") + "," + own(target, "1.5")); })();
// E. for-in over an object with a numeric-looking key gives a plain string
(function () { var k, s = mk(); for (k in { "1.5": 1 }) { } s.o[k] = 5; out.push("H for-in key '1.5': " + own(s.o, "1.5")); })();
print(out.join("\n"));
