//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Timeline of the small JSON round-trip (the suite's obj.json.roundtrip.small): time of each successive
// block of 5000 round-trips, in a fresh process (run 1) and after the keyed-store operation of the suite
// has run in the same process (run 2). Each round-trip is JSON.parse(JSON.stringify({a:1,b:"s",c:[1,2,3]})).
// Usage: ch this-file.js -args <blocks> -endargs
var blocks = +(WScript.Arguments.length ? WScript.Arguments(0) : 40);
function MN() { return WScript.monotonicNow ? WScript.monotonicNow() : Date.now(); }
function roundtrip() { return JSON.parse(JSON.stringify({ a: 1, b: "s", c: [1, 2, 3] })).c[1]; }
function timeline(label) {
  var out = [], cs = 0;
  for (var b = 0; b < blocks; b++) {
    var t0 = MN();
    for (var i = 0; i < 5000; i++) cs += roundtrip();
    out.push((MN() - t0).toFixed(2));
  }
  print(label + ": " + out.join(" ") + "  (checksum " + cs + ")");
}
timeline("run 1, fresh process          ");
// The keyed-store operation as the suite runs it: 3 warm-ups and 5 rounds of 20 x 20000 keyed stores.
var protos = []; for (var i = 0; i < 8; i++) protos.push({ a: i, b: "x", c: 1.5, d: { e: 1 }, m: function () { return this.a; } });
var objs = new Array(20000); for (i = 0; i < objs.length; i++) objs[i] = Object.create(protos[i & 7]);
for (i = 0; i < objs.length; i++) { objs[i].own = i; objs[i]["p" + (i % 100)] = i; }
function keyedStores(a) { for (var i = 0; i < a.length; i++) a[i]["p" + (i % 100)] = i + 1; return a[5].own; }
var best = Infinity, cs2 = 0;
for (var r = 0; r < 8; r++) { var t0 = MN(); for (var k = 0; k < 20; k++) cs2 = keyedStores(objs); var dt = MN() - t0; if (dt < best) best = dt; }
print("keyed stores: best of 8 rounds " + best.toFixed(2) + " ms (checksum " + cs2 + ")");
timeline("run 2, after the keyed stores");
