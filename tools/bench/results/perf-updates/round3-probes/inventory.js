//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
var sets = { "Array.prototype": Array.prototype, "Math": Math, "Object": Object, "Array": Array, "Reflect": Reflect, "JSON": JSON, "String.prototype": String.prototype, "Number": Number, "Function.prototype": Function.prototype };
var out = [];
for (var k in sets) out.push(k + "=" + Object.getOwnPropertyNames(sets[k]).sort().join(","));
print(out.join("\n"));
