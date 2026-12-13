//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
var arr = [1, 2], it = arr[Symbol.iterator](), proto = Object.getPrototypeOf(it);
print("it.next is            : " + String(it.next).replace(/\s+/g, " ").slice(0, 90));
print("it.next own on proto  : " + Object.prototype.hasOwnProperty.call(proto, "next"));
print("proto is %ArrayIteratorPrototype%? " + (Object.getPrototypeOf([][Symbol.iterator]()) === proto));
print("Function.prototype.toString.call(it.next).length: " + Function.prototype.toString.call(it.next).length);
print("arr[Symbol.iterator]  : " + String(arr[Symbol.iterator]).slice(0, 70));
print("Array.prototype.values: " + String([].values).slice(0, 70));
print("map/set iterator next : " + String(new Map()[Symbol.iterator]().next).slice(0, 60));
var names = Object.getOwnPropertyNames(proto).join(",");
print("proto own names       : " + names);
var r = it.next();
print("result ctor/prototype : " + (r.constructor === Object) + " / " + (Object.getPrototypeOf(r) === Object.prototype));
