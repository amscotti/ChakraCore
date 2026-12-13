//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
var out = [];
function line(label, fn) { var v; try { v = String(fn()); } catch (e) { v = "throws " + e.name; } out.push(label + " -> " + v); }
// Fresh process. Deletions only: @@toPrimitive and toString removed from Symbol.prototype.
delete Symbol.prototype[Symbol.toPrimitive];
delete Symbol.prototype.toString;
line("key of Object(Symbol()) (names,symbols)", function () { var o = {}; o[Object(Symbol("d"))] = 1; return Object.getOwnPropertyNames(o).length + "," + Object.getOwnPropertySymbols(o).length; });
line("`${Object(Symbol())}`", function () { return `${Object(Symbol("d"))}`; });
line("+Object(Symbol())", function () { return +Object(Symbol("d")); });
line("Object(Symbol()) == Object(Symbol())", function () { return Object(Symbol("d")) == Object(Symbol("d")); });
print(out.join("\n"));
