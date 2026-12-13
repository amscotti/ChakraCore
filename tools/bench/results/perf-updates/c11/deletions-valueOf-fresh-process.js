//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
var out = [];
function line(label, fn) { var v; try { v = String(fn()); } catch (e) { v = "throws " + e.name; } out.push(label + " -> " + v); }
// Fresh process. Deletions only: @@toPrimitive and valueOf removed from Symbol.prototype.
delete Symbol.prototype[Symbol.toPrimitive];
delete Symbol.prototype.valueOf;
line("+Object(Symbol()) (hint number)", function () { return +Object(Symbol("d")); });
line("Object(Symbol()) * 1", function () { return Object(Symbol("d")) * 1; });
line("Object(Symbol()) == 7 (hint default)", function () { return Object(Symbol("d")) == 7; });
line("Object(Symbol()) == Object(Symbol())", function () { return Object(Symbol("d")) == Object(Symbol("d")); });
line("`${Object(Symbol())}`", function () { return `${Object(Symbol("d"))}`; });
line("key of Object(Symbol())", function () { var o = {}; o[Object(Symbol("d"))] = 1; return Object.getOwnPropertyNames(o).length + "," + Object.getOwnPropertySymbols(o).length; });
print(out.join("\n"));
