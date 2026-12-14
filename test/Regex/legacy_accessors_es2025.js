//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

function assert(cond, msg) {
    if (!cond) {
        throw new Error("Assertion failed: " + msg);
    }
}

function assertThrowsTypeError(fn, msg, ErrorCtor) {
    var ExpectedError = ErrorCtor || TypeError;
    var threw = false;
    try {
        fn();
    } catch (e) {
        if (e instanceof ExpectedError) {
            threw = true;
        } else {
            throw new Error(msg + " (expected TypeError, got " + e + ")");
        }
    }
    assert(threw, msg + " (did not throw)");
}

var writableProps = ["input", "$_"];
var readOnlyProps = [
    "lastMatch", "$&",
    "lastParen", "$+",
    "leftContext", "$`",
    "rightContext", "$'",
    "$1", "$2", "$3", "$4", "$5", "$6", "$7", "$8", "$9",
    "index"
];
var allProps = writableProps.concat(readOnlyProps);

// 1. Property descriptors, names, lengths, and non-enumerability
for (var i = 0; i < allProps.length; i++) {
    var prop = allProps[i];
    var desc = Object.getOwnPropertyDescriptor(RegExp, prop);
    assert(desc !== undefined, prop + " has own descriptor");
    assert(desc.enumerable === false, prop + " enumerable === false");
    assert(desc.configurable === true, prop + " configurable === true");
    assert(typeof desc.get === "function", prop + " getter is function");
    assert(desc.get.name === "get " + prop, prop + " getter name === 'get " + prop + "'");
    assert(desc.get.length === 0, prop + " getter length === 0");
    var getSrc = desc.get.toString();
    assert(getSrc.indexOf("[native code]") !== -1, prop + " getter toString includes [native code]");
    if (/^[A-Za-z_$][A-Za-z0-9_$]*$/.test(prop)) {
        assert(getSrc.indexOf("function get " + prop + "()") === 0, prop + " getter toString has identifier name");
    } else {
        assert(getSrc.indexOf(prop) === -1, prop + " non-identifier getter toString omits bare symbol name");
    }
    if (writableProps.indexOf(prop) !== -1) {
        assert(typeof desc.set === "function", prop + " setter is function");
        assert(desc.set.name === "set " + prop, prop + " setter name === 'set " + prop + "'");
        assert(desc.set.length === 1, prop + " setter length === 1");
    } else {
        assert(desc.set === undefined, prop + " setter === undefined");
    }
}

assert(Object.keys(RegExp).length === 0, "Object.keys(RegExp) is empty");
var forInKeys = [];
for (var k in RegExp) {
    forInKeys.push(k);
}
assert(forInKeys.length === 0, "for..in RegExp yields no own enumerable properties");

var ownNames = Object.getOwnPropertyNames(RegExp);
for (var i = 0; i < allProps.length; i++) {
    assert(ownNames.indexOf(allProps[i]) !== -1, "getOwnPropertyNames includes " + allProps[i]);
}

// 2. Receiver checks: non-RegExp, primitives, instances, prototype, subclass
class SubRegExp extends RegExp {}
var badReceivers = [undefined, null, {}, /a/, RegExp.prototype, 0, 1, "str", true, false, SubRegExp];

for (var i = 0; i < allProps.length; i++) {
    var prop = allProps[i];
    var desc = Object.getOwnPropertyDescriptor(RegExp, prop);
    assertThrowsTypeError(function () { desc.get(); }, prop + " unbound getter throws");
    for (var j = 0; j < badReceivers.length; j++) {
        (function (getter, recv, label) {
            assertThrowsTypeError(function () { getter.call(recv); }, label);
        })(desc.get, badReceivers[j], prop + " getter with bad receiver " + j);
    }
    assertThrowsTypeError(function () { return SubRegExp[prop]; }, "SubRegExp." + prop + " throws");
}

for (var i = 0; i < writableProps.length; i++) {
    var prop = writableProps[i];
    var desc = Object.getOwnPropertyDescriptor(RegExp, prop);
    assertThrowsTypeError(function () { desc.set("x"); }, prop + " unbound setter throws");
    for (var j = 0; j < badReceivers.length; j++) {
        (function (setter, recv, label) {
            assertThrowsTypeError(function () { setter.call(recv, "x"); }, label);
        })(desc.set, badReceivers[j], prop + " setter with bad receiver " + j);
    }
    assertThrowsTypeError(function () { SubRegExp[prop] = "x"; }, "SubRegExp." + prop + " = 'x' throws");
}

// 3. Cross-realm receiver checks & RegExp.prototype.compile realm/subclass checks
if (typeof WScript !== "undefined" && typeof WScript.LoadScript === "function") {
    var other = WScript.LoadScript("function makeRe(p) { return new RegExp(p); }", "samethread");
    for (var i = 0; i < allProps.length; i++) {
        (function (prop) {
            assertThrowsTypeError(function () {
                Reflect.get(RegExp, prop, other.RegExp);
            }, "Reflect.get(RegExp, " + prop + ", other.RegExp) throws");
        })(allProps[i]);
    }
    for (var i = 0; i < writableProps.length; i++) {
        (function (prop) {
            assertThrowsTypeError(function () {
                Reflect.set(RegExp, prop, "abc", other.RegExp);
            }, "Reflect.set(RegExp, " + prop + ", ..., other.RegExp) throws");
        })(writableProps[i]);
    }

    var otherRe = other.makeRe("(hi)");
    otherRe.exec("say hi!");
    assert(other.RegExp.lastMatch === "hi", "other.RegExp.lastMatch updated in other realm");
    assert(other.RegExp.$1 === "hi", "other.RegExp.$1 updated in other realm");

    assertThrowsTypeError(function () {
        RegExp.prototype.compile.call(otherRe, "x");
    }, "RegExp.prototype.compile.call(otherRe) throws TypeError");
    assertThrowsTypeError(function () {
        other.RegExp.prototype.compile.call(/a/, "x");
    }, "other.RegExp.prototype.compile.call(localRe) throws other.TypeError", other.TypeError);
    assert(otherRe.compile("yo") === otherRe, "otherRe.compile works in own realm");
}

var subInst = new SubRegExp("a");
assertThrowsTypeError(function () { subInst.compile("b"); }, "subclass.compile() throws TypeError");
assertThrowsTypeError(function () { RegExp.prototype.compile.call(subInst, "b"); }, "RegExp.prototype.compile.call(subclass) throws TypeError");

// 4. Setter ToString coercion, reentrancy, and GC retention
/(first)/.exec("first");
RegExp.input = 12345;
assert(RegExp.input === "12345" && RegExp.$_ === "12345", "input coerces number to string");
assertThrowsTypeError(function () { RegExp.input = Symbol("s"); }, "input rejects Symbol");

RegExp.input = {
    toString: function () {
        /(inner)/.exec("pre-inner-post");
        return "outer-input";
    }
};
assert(RegExp.input === "outer-input" && RegExp.$_ === "outer-input", "reentrant ToString sets input after inner match");
assert(RegExp.$1 === "inner", "reentrant inner match captures preserved");
assert(RegExp.leftContext === "pre-", "reentrant inner match leftContext preserved");
assert(RegExp.rightContext === "-post", "reentrant inner match rightContext preserved");

// Retain computed fields across GC pressure
/(gc1)(gc2)/.exec("AAgc1gc2BB");
for (var i = 0; i < 500; i++) {
    new Array(100);
}
if (typeof CollectGarbage === "function") {
    CollectGarbage();
}
assert(RegExp.input === "AAgc1gc2BB", "RegExp.input survives GC");
assert(RegExp.$1 === "gc1" && RegExp.$2 === "gc2", "RegExp.$1/$2 survive GC");
assert(RegExp.leftContext === "AA" && RegExp.rightContext === "BB", "contexts survive GC");

// 5. Configurable redefine and delete semantics (isolated in child realm if available, else tested on $9/$8)
var savedGetDollar9 = Object.getOwnPropertyDescriptor(RegExp, "$9").get;
Object.defineProperty(RegExp, "$8", {
    get: function () { return "custom8"; },
    configurable: true
});
assert(RegExp.$8 === "custom8", "redefined RegExp.$8 uses custom getter");
/(a)(b)(c)(d)(e)(f)(g)(h)(i)/.exec("abcdefghi");
assert(RegExp.$8 === "custom8", "match does not overwrite redefined RegExp.$8");

assert(delete RegExp.$9 === true, "delete RegExp.$9 returns true");
assert(!RegExp.hasOwnProperty("$9"), "$9 removed after delete");
assert(RegExp.$9 === undefined, "RegExp.$9 is undefined after delete");
/(1)(2)(3)(4)(5)(6)(7)(8)(9)/.exec("123456789");
assert(!RegExp.hasOwnProperty("$9"), "subsequent match does not resurrect deleted $9");
assert(savedGetDollar9.call(RegExp) === "9", "saved getter still reads internal [[RegExpParen9]]");

// Restore $8/$9 cleanly
Object.defineProperty(RegExp, "$8", { get: savedGetDollar9, enumerable: false, configurable: true });
print("PASS");
