//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
function own(o, k) { return Object.prototype.hasOwnProperty.call(o, k); }
function out(label, fn) { var v; try { v = JSON.stringify(fn()); } catch (e) { v = "throws " + e.name; } print(label.padEnd(62) + "-> " + v); }
out("strict (5).x = 1 (no typed array anywhere)                  ", function () { return (function () { "use strict"; (5).x = 1; return "ok"; })(); });
out("typed array as Number.prototype's prototype: strict (5)[5] = 1", function () {
  var t = new Int32Array(2), save = Object.getPrototypeOf(Number.prototype);
  Object.setPrototypeOf(Number.prototype, t);
  var r; try { r = (function () { "use strict"; (5)[5] = 1; return "ok"; })(); } catch (e) { r = "throws " + e.name; }
  var s; try { s = (function () { "use strict"; (5)[0] = 1; return "ok"; })(); } catch (e) { s = "throws " + e.name; }
  var u; try { u = (function () { (5)[5] = 1; return "ok"; })(); } catch (e) { u = "throws " + e.name; }
  Object.setPrototypeOf(Number.prototype, save); return [r, s, u, own(t, "0"), t[0]]; });
out("string receiver: 'ab'[5] = 1 strict with typed array behind  ", function () {
  var t = new Int32Array(2), save = Object.getPrototypeOf(String.prototype);
  Object.setPrototypeOf(String.prototype, t);
  var r; try { r = (function () { "use strict"; "ab"[5] = 1; return "ok"; })(); } catch (e) { r = "throws " + e.name; }
  var s; try { s = (function () { "use strict"; "ab"[1] = 1; return "ok"; })(); } catch (e) { s = "throws " + e.name; }
  Object.setPrototypeOf(String.prototype, save); return [r, s, t[1]]; });
