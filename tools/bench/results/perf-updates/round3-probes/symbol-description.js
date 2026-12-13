//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
function line(label, fn) { var v; try { v = JSON.stringify(fn()); } catch (e) { v = "throws " + e.name; } print(label.padEnd(58) + "-> " + v); }
line("Symbol().description === undefined            ", function () { return Symbol().description === undefined; });
line("Symbol(undefined).description === undefined   ", function () { return Symbol(undefined).description === undefined; });
line("Symbol('').description === ''                 ", function () { return Symbol("").description === ""; });
line("Symbol('undefined').description               ", function () { return Symbol("undefined").description; });
line("String(Symbol()) / String(Symbol(''))         ", function () { return [String(Symbol()), String(Symbol(""))]; });
line("description of a wrapper                      ", function () { return [Object(Symbol()).description === undefined, Object(Symbol("x")).description]; });
line("getter on a non-Symbol                        ", function () { return Object.getOwnPropertyDescriptor(Symbol.prototype, "description").get.call("x"); });
line("JSON.stringify([Symbol(), Symbol('')])        ", function () { return JSON.stringify([Symbol(), Symbol("")]); });
line("Symbol().description keyFor / descriptions eq ", function () { return [Symbol().description, Symbol("").description, Symbol().description === Symbol("").description]; });
