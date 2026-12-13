//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Fresh process: nothing sets toString, valueOf or @@toPrimitive on any object by assignment or
// defineProperty. A Symbol wrapper whose own prototype is an object literal: what does ToPrimitive
// with hint string give? (Seen through a property key, which is not the ToString shortcut.)
var w = Object(Symbol("d"));
Object.setPrototypeOf(w, { toString: function () { return "s"; }, valueOf: function () { return 42; } });
var o = {}; o[w] = 1;
print("key from wrapper with toString 's'      -> " + JSON.stringify(Object.getOwnPropertyNames(o)));
var w2 = Object(Symbol("d")); Object.setPrototypeOf(w2, { x: 1 });
var o2 = {}; o2[w2] = 1;
print("key from wrapper without toString/valueOf -> " + JSON.stringify(Object.getOwnPropertyNames(o2)));
var w3 = Object(Symbol("d")); Object.setPrototypeOf(w3, null);
try { var o3 = {}; o3[w3] = 1; print("key from wrapper with null prototype -> " + JSON.stringify(Object.getOwnPropertyNames(o3))); } catch (e) { print("key from wrapper with null prototype -> throws " + e.name); }
print("hint number, own proto literal: * 1     -> " + (w * 1));
print("hint default, own proto literal: == 42  -> " + (w == 42));
print("hint string through Array.join:         -> " + [w].join(""));
