//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Time of each successive block of 100,000 calls of f3.apply(null, [1, 2, 3]) (the suite's fn.apply.array.100k).
// Usage: ch this-file.js -args <blocks> -endargs
var blocks = +(WScript.Arguments.length ? WScript.Arguments[0] : 30);
function MN() { return WScript.monotonicNow ? WScript.monotonicNow() : Date.now(); }
function f3(a, b, c) { return a + b + c; }
var a = [1, 2, 3], out = [], c = 0;
for (var b = 0; b < blocks; b++) { var t0 = MN(); for (var i = 0; i < 100000; i++) c += f3.apply(null, a); out.push((MN() - t0).toFixed(2)); }
print("apply, ms per 100,000 calls: " + out.join(" ") + "  (checksum " + c + ")");
var protos = []; for (var i = 0; i < 8; i++) protos.push({ a: i, b: "x", c: 1.5, d: { e: 1 }, m: function () { return this.a; } });
var objs = new Array(20000); for (i = 0; i < objs.length; i++) objs[i] = Object.create(protos[i & 7]);
for (i = 0; i < objs.length; i++) { objs[i].own = i; objs[i]["p" + (i % 100)] = i; }
out = []; c = 0;
for (b = 0; b < blocks; b++) { var t1 = MN(); for (var r = 0; r < 10; r++) c += Object.prototype.hasOwnProperty.call(objs[b * 10 + r], "own") ? 1 : 0; out.push((MN() - t1).toFixed(2)); }
print("hasOwnProperty x2000, ms per block: " + out.join(" ") + "  (checksum " + c + ")");
