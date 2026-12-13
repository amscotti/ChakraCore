//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
function attempt(label, fn) { try { print(label + " -> " + JSON.stringify(fn())); } catch (e) { print(label + " -> " + e.name + ": " + String(e.message).slice(0, 44)); } }
function collect() { return Array.prototype.slice.call(arguments); }
var a = [1, 2, 3];
var cases = [
  ["values           ", Array.prototype.values, "[1,2,3]"],
  ["keys             ", Array.prototype.keys, "[0,1,2]"],
  ["entries          ", Array.prototype.entries, "[[0,1],[1,2],[2,3]]"],
  ["forEach          ", Array.prototype.forEach, "TypeError"],
  ["indexOf          ", Array.prototype.indexOf, "TypeError"],
  ["filter           ", Array.prototype.filter, "TypeError"],
  ["some             ", Array.prototype.some, "TypeError"],
  ["reduce           ", Array.prototype.reduce, "TypeError"],
  ["every            ", Array.prototype.every, "TypeError"],
  ["includes         ", Array.prototype.includes, "TypeError"],
  ["Math.abs         ", Math.abs, "TypeError"],
  ["Math.max         ", Math.max, "TypeError"],
  ["Math.min         ", Math.min, "TypeError"],
  ["Math.round       ", Math.round, "TypeError"],
  ["Math.trunc       ", Math.trunc, "TypeError"],
];
for (var i = 0; i < cases.length; i++) {
  var name = cases[i][0], fn = cases[i][1], expect = cases[i][2];
  a[Symbol.iterator] = fn;
  var callResult, newArrayResult;
  try { callResult = JSON.stringify(collect(...a)); } catch (e) { callResult = e.name; }
  try { newArrayResult = JSON.stringify([...a]); } catch (e) { newArrayResult = e.name; }
  print(name + " spec " + expect.padEnd(24) + " | f(...a): " + callResult.padEnd(24) + " | [...a]: " + newArrayResult);
}
