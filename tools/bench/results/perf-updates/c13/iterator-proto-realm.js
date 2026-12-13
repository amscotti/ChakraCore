//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// The [[Prototype]] of an object made by the abstract Iterator constructor with a newTarget of
// another script context: newTarget.prototype when it is an object, else that realm's
// Iterator.prototype, the realm being the one GetFunctionRealm finds (through proxies and bound
// functions). Each line prints its check's value.
var other = WScript.LoadScript('', 'samethread');
function line(label, fn) { var v; try { v = fn(); } catch (e) { v = "throws " + e.name; } print(label + " -> " + v); }
function foreignCtor(protoValue) { var c = new other.Function(); c.prototype = protoValue; return c; }
function check(newTarget, expected) { var o = Reflect.construct(Iterator, [], newTarget); return [Object.getPrototypeOf(o) === expected, o instanceof other.Iterator, o instanceof Iterator].join(","); }
line("foreign newTarget, prototype false: proto is other's Iterator.prototype, instanceof other, instanceof here", function () { return check(foreignCtor(false), other.Iterator.prototype); });
line("foreign newTarget, prototype null", function () { return check(foreignCtor(null), other.Iterator.prototype); });
line("proxy of a foreign function with prototype false", function () { return check(new Proxy(foreignCtor(false), {}), other.Iterator.prototype); });
line("bound other.Function (no prototype)", function () { return check(other.Function.bind(null), other.Iterator.prototype); });
line("bound function made with this realm's bind on a foreign function", function () { return check(Reflect.apply(Function.prototype.bind, other.Function, [null]), other.Iterator.prototype); });
line("proxy of a bound other.Function", function () { return check(new Proxy(other.Function.bind(null), {}), other.Iterator.prototype); });
line("revoked proxy as newTarget", function () { var c = foreignCtor(false), p = Proxy.revocable(c, {}); p.revoke(); return check(p.proxy, other.Iterator.prototype); });
line("foreign newTarget, prototype an object of this realm", function () { var o = {}; return Object.getPrototypeOf(Reflect.construct(Iterator, [], foreignCtor(o))) === o; });
line("same realm, newTarget with prototype null", function () { var F = new Function(); F.prototype = null; return check(F, Iterator.prototype); });
line("same realm, subclass", function () { var S = new Function("return class extends Iterator {}")(); var o = new S(); return [Object.getPrototypeOf(o) === S.prototype, o instanceof Iterator].join(","); });
