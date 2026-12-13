//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
function own(o, k) { return Object.prototype.hasOwnProperty.call(o, k); }
function out(label, fn) { var v; try { v = JSON.stringify(fn()); } catch (e) { v = "throws " + e.name; } print(label.padEnd(60) + "-> " + v); }
if (typeof ArrayBuffer.prototype.transferToImmutable !== "function") { print("no transferToImmutable"); } else {
  function mk() { var t = new Int32Array(new ArrayBuffer(16).transferToImmutable()); return { t: t, o: Object.create(t) }; }
  out("immutable view in chain: o[0] = 5 (valid) sloppy   ", function () { var s = mk(); s.o[0] = 5; return [own(s.o, "0"), s.t[0]]; });
  out("immutable view in chain: o[0] = 5 (valid) strict   ", function () { var s = mk(); return (function () { "use strict"; s.o[0] = 5; return ["no throw", own(s.o, "0")]; })(); });
  out("immutable view in chain: o[5] = 5 (invalid) sloppy ", function () { var s = mk(); s.o[5] = 5; return [own(s.o, "5")]; });
  out("immutable view in chain: o[5] = 5 (invalid) strict ", function () { var s = mk(); return (function () { "use strict"; s.o[5] = 5; return ["no throw", own(s.o, "5")]; })(); });
  out("Reflect.set(t, '0', 5, o) / ('5', 5, o)            ", function () { var s = mk(), r1 = Reflect.set(s.t, "0", 5, s.o), r2 = Reflect.set(s.t, "5", 5, s.o); return [r1, r2, own(s.o, "0"), own(s.o, "5")]; });
  out("the view itself: t[0] = 5 sloppy / strict           ", function () { var s = mk(); s.t[0] = 5; var a = s.t[0]; var b = ""; try { (function () { "use strict"; s.t[0] = 5; })(); } catch (e) { b = e.name; } return [a, b || "no throw"]; });
}
