//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Deletions only (no assignment, no defineProperty): the stock methods removed from Symbol.prototype.
function line(label, fn) { var v; try { v = String(fn()); } catch (e) { v = "throws " + e.name; } out.push(label + " -> " + v); }
var out = [];
delete Symbol.prototype[Symbol.toPrimitive];
line("deleted @@toPrimitive only: key of a wrapper", function () { var o = {}; o[Object(Symbol("d"))] = 1; return Object.getOwnPropertyNames(o)[0]; });
line("deleted @@toPrimitive only: `${wrapper}`", function () { return `${Object(Symbol("d"))}`; });
delete Symbol.prototype.toString;
line("and toString: key of a wrapper", function () { var o = {}; o[Object(Symbol("d"))] = 1; return Object.getOwnPropertyNames(o)[0]; });
line("and toString: `${wrapper}`", function () { return `${Object(Symbol("d"))}`; });
line("and toString: wrapper * 1", function () { return Object(Symbol("d")) * 1; });
delete Symbol.prototype.valueOf;
line("and valueOf: `${wrapper}`", function () { return `${Object(Symbol("d"))}`; });
line("and valueOf: wrapper * 1", function () { return Object(Symbol("d")) * 1; });
line("and valueOf: +wrapper", function () { return +Object(Symbol("d")); });
line("and valueOf: wrapper == 7", function () { return Object(Symbol("d")) == 7; });
print(out.join("\n"));
