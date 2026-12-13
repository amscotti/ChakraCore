//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Runs a ch-host test on Node with the two host objects the in-tree tests use: print, and
// WScript.LoadScript(code, 'samethread'), which in ch returns the global object of a new script
// context of the same runtime. Usage: node run-on-node.js <test.js>
var vm = require("vm"), fs = require("fs"), path = require("path");
globalThis.print = function (s) { console.log(s); };
globalThis.WScript = {
  LoadScript: function (code) { var sb = {}; vm.createContext(sb); var g = vm.runInContext("globalThis", sb); vm.runInContext(code, sb); return g; },
  Arguments: [],
};
try { (0, eval)(fs.readFileSync(process.argv[2], "utf8")); } catch (e) { console.log(e.name + ": " + e.message.split("\n").slice(0, 12).join("\n")); process.exitCode = 1; }
