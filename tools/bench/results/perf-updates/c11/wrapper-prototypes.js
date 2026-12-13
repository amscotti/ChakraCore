//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Fresh process: nothing here defines a property named toString, valueOf or @@toPrimitive.
// Number, String and Date wrappers whose prototype chain is not the original one, so that the
// stock methods are gone or come from elsewhere. ToPrimitive must consult the chain that is
// there. V8: with the original prototype the value or the date text; with any other prototype
// that lacks the methods, the valueOf and toString of Object.prototype, so an object from valueOf
// and "[object <kind>]" from toString.
function line(label, fn) { var v; try { v = String(fn()); } catch (e) { v = "throws " + e.name; } print(label + " -> " + v); }
function conv(label, w) {
  line(label + ": `${w}`", function () { return `${w}`; });
  line(label + ": w * 1", function () { return w * 1; });
  line(label + ": '' + w", function () { return "" + w; });
  line(label + ": String(w)", function () { return String(w); });
}
function shapes(kind, value) {
  conv(kind + ", original prototype", Object(value));
  conv(kind + ", prototype {}", Object.setPrototypeOf(Object(value), {}));
  conv(kind + ", prototype null", Object.setPrototypeOf(Object(value), null));
  conv(kind + ", prototype that inherits the original one", Object.setPrototypeOf(Object(value), Object.create(Object.getPrototypeOf(Object(value)))));
  conv(kind + ", prototype []", Object.setPrototypeOf(Object(value), []));
}
shapes("Number", 5);
shapes("String", "q");
shapes("Boolean", true);
shapes("BigInt", 7n);
function dateShapes() {
  conv("Date, original prototype", new Date(0));
  conv("Date, prototype {}", Object.setPrototypeOf(new Date(0), {}));
  conv("Date, prototype null", Object.setPrototypeOf(new Date(0), null));
  conv("Date, prototype that inherits the original one", Object.setPrototypeOf(new Date(0), Object.create(Date.prototype)));
}
var d0 = new Date(0), d1 = new Date(0);
line("Date - Date with the original prototype", function () { return d1 - d0; });
Object.setPrototypeOf(d0, Object.create(Date.prototype)); Object.setPrototypeOf(d1, Object.create(Date.prototype));
line("Date - Date, prototype that inherits the original one", function () { return d1 - d0; });
Object.setPrototypeOf(d0, {}); Object.setPrototypeOf(d1, {});
line("Date - Date, prototype {}", function () { return d1 - d0; });
