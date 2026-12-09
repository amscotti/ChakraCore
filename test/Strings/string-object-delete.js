//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// A String exotic object owns a non-configurable property for each index below
// its length. OrdinaryDelete then returns false for those (and a strict-mode
// `delete` throws a TypeError); every other property deletes as on an ordinary
// object. The engine returned true for a character index.

var failures = [], checks = 0;
function show(v) { return typeof v === "string" ? JSON.stringify(v) : String(v); }
function expect(label, fn, expected) {
    checks++;
    var actual;
    try { actual = fn(); } catch (e) { failures.push(label + ": threw " + e.name + " (" + e.message + "), expected " + show(expected)); return; }
    if (!Object.is(actual, expected)) { failures.push(label + ": got " + show(actual) + ", expected " + show(expected)); }
}
function expectThrows(label, fn) {
    checks++;
    try { var result = fn(); } catch (e) {
        if (e instanceof TypeError) { return; }
        failures.push(label + ": threw " + e.name + " instead of TypeError"); return;
    }
    failures.push(label + ": returned " + show(result) + ", expected TypeError");
}
function strictDelete(obj, key) { "use strict"; return delete obj[key]; }

// 1. Sloppy mode.
var s = new String("abc");
expect("delete s[0]", function () { return delete s[0]; }, false);
expect("the character is still there", function () { return s[0]; }, "a");
expect("delete s[2]", function () { return delete s[2]; }, false);
expect("delete s[3], past the length", function () { return delete s[3]; }, true);
expect("delete s.length", function () { return delete s.length; }, false);
expect("delete s['0']", function () { return delete s["0"]; }, false);
expect("delete s['1']", function () { return delete s["1"]; }, false);
expect("delete s['00']", function () { return delete s["00"]; }, true);
expect("delete s['-0']", function () { return delete s["-0"]; }, true);
expect("delete s['1.5']", function () { return delete s[1.5]; }, true);
expect("delete s[NaN]", function () { return delete s[NaN]; }, true);
expect("delete s[Infinity]", function () { return delete s[Infinity]; }, true);
expect("delete an absent named property", function () { return delete s.absent; }, true);
s.added = 1;
expect("delete an added property", function () { return delete s.added; }, true);
expect("the added property is gone", function () { return s.added; }, undefined);
expect("the string is intact", function () { return s.toString(); }, "abc");
expect("the length is intact", function () { return s.length; }, 3);
expect("own property names", function () { return Object.getOwnPropertyNames(s).join(","); }, "0,1,2,length");
expect("the index is still non-configurable", function () { return Object.getOwnPropertyDescriptor(s, 0).configurable; }, false);

// 2. Strict mode.
expectThrows("strict: delete s[0]", function () { strictDelete(s, 0); });
expectThrows("strict: delete s['2']", function () { strictDelete(s, "2"); });
expectThrows("strict: delete s.length", function () { strictDelete(s, "length"); });
expect("strict: delete s[3]", function () { return strictDelete(s, 3); }, true);
expect("strict: delete s.absent", function () { return strictDelete(s, "absent"); }, true);

// 3. Other shapes.
var empty = new String("");
expect("empty string: delete e[0]", function () { return delete empty[0]; }, true);
var two = new String("\u00e9\u20ac");
expect("two characters: delete t[1]", function () { return delete two[1]; }, false);
expect("two characters: delete t[2]", function () { return delete two[2]; }, true);
class Derived extends String {}
var d = new Derived("hi");
expect("subclass instance: delete d[1]", function () { return delete d[1]; }, false);
expect("subclass instance: delete d[2]", function () { return delete d[2]; }, true);
d.extra = 5;
expect("subclass instance: delete an added property", function () { return delete d.extra; }, true);
var long = new String(new Array(301).join("x"));   // 300 characters
expect("long string: length", function () { return long.length; }, 300);
expect("long string: delete index 299", function () { return delete long[299]; }, false);
expect("long string: delete index 300", function () { return delete long[300]; }, true);

// 4. Reflect.deleteProperty.
expect("Reflect: 0", function () { return Reflect.deleteProperty(s, 0); }, false);
expect("Reflect: '0'", function () { return Reflect.deleteProperty(s, "0"); }, false);
expect("Reflect: 2.0", function () { return Reflect.deleteProperty(s, 2.0); }, false);
expect("Reflect: 3", function () { return Reflect.deleteProperty(s, 3); }, true);
expect("Reflect: 'length'", function () { return Reflect.deleteProperty(s, "length"); }, false);
expect("Reflect: 'absent'", function () { return Reflect.deleteProperty(s, "absent"); }, true);
expectThrows("Reflect: a non-object target", function () { Reflect.deleteProperty("abc", 0); });

// 5. Through a proxy whose target is a String object.
var p = new Proxy(s, {});
expect("proxy without traps: Reflect.deleteProperty(p, 0)", function () { return Reflect.deleteProperty(p, 0); }, false);
expect("proxy without traps: delete p[1]", function () { return delete p[1]; }, false);
expect("proxy without traps: delete p.length", function () { return delete p.length; }, false);
expect("proxy without traps: delete p.absent", function () { return delete p.absent; }, true);
var forwarding = new Proxy(s, { deleteProperty: function (t, k) { return Reflect.deleteProperty(t, k); } });
expect("forwarding proxy: Reflect.deleteProperty(f, 0)", function () { return Reflect.deleteProperty(forwarding, 0); }, false);
expect("forwarding proxy: Reflect.deleteProperty(f, 9)", function () { return Reflect.deleteProperty(forwarding, 9); }, true);
var claims = new Proxy(s, { deleteProperty: function () { return true; } });
expectThrows("proxy whose trap says true for a non-configurable index", function () { Reflect.deleteProperty(claims, 0); });

// 6. Warmed up: the callers are JIT-compiled.
function warmed() {
    var o = new String("abcd"), strictThrew = false;
    var a = delete o[1], b = delete o[9], c = Reflect.deleteProperty(o, 2);
    try { strictDelete(o, 3); } catch (e) { strictThrew = e instanceof TypeError; }
    return a === false && b === true && c === false && strictThrew;
}
var ok = true;
for (var i = 0; i < 400; i++) { if (!warmed()) { ok = false; break; } }
expect("after 400 rounds", function () { return ok; }, true);

if (failures.length) {
    throw new Error(failures.length + " of " + checks + " checks failed:\n" + failures.join("\n"));
}
print("pass");
