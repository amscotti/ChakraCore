//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// Verify ES2025 10.4.4.7 CreateUnmappedArgumentsObject step 8 on the
// ConvertToUnmappedArgumentsObject path (non-simple parameter list functions
// that materialize a scope object with formals, e.g. via eval or cached scope):
// "callee" must use the realm's %ThrowTypeError% intrinsic as a non-configurable,
// non-enumerable getter/setter accessor, matching strict-mode arguments.

var failures = [];

function check(cond, msg) {
    if (!cond) {
        failures.push(msg);
        print("arguments-non-simple-callee-throwtypeerror FAIL: " + msg);
    }
}

var ThrowTypeError = Object.getOwnPropertyDescriptor(function () {
    "use strict";
    return arguments;
}(), "callee").get;

check(typeof ThrowTypeError === "function", "strict arguments.callee.get is a function");

function verifyUnmappedCallee(args, label, realmTTE, realmTypeError) {
    var expectedTTE = realmTTE || ThrowTypeError;
    var expectedTypeError = realmTypeError || TypeError;
    var desc = Object.getOwnPropertyDescriptor(args, "callee");
    check(desc !== undefined, label + ": descriptor exists");
    if (!desc) {
        return;
    }
    check(desc.get === expectedTTE, label + ": desc.get === %ThrowTypeError%");
    check(desc.set === expectedTTE, label + ": desc.set === %ThrowTypeError%");
    check(desc.enumerable === false, label + ": desc.enumerable === false");
    check(desc.configurable === false, label + ": desc.configurable === false");
    check(!("value" in desc), label + ": accessor descriptor has no value");

    var threwGet = false;
    try {
        void args.callee;
    } catch (e) {
        threwGet = (e instanceof expectedTypeError);
    }
    check(threwGet, label + ": reading arguments.callee throws TypeError");

    var threwSet = false;
    try {
        args.callee = 1;
    } catch (e) {
        threwSet = (e instanceof expectedTypeError);
    }
    check(threwSet, label + ": setting arguments.callee in sloppy mode throws TypeError");
    check(delete args.callee === false, label + ": delete arguments.callee returns false");
}

function defaultParamEval(a = 0) {
    eval("");
    a = 99;
    check(arguments[0] === 10, "defaultParamEval unmapped read");
    arguments[0] = 77;
    check(a === 99, "defaultParamEval unmapped write");
    return arguments;
}

function restParamEval(...rest) {
    eval("");
    return arguments;
}

function destructObjEval({ a }) {
    eval("");
    return arguments;
}

function destructEmptyEval({}) {
    eval("");
    return arguments;
}

function destructArrEval([a]) {
    eval("");
    return arguments;
}

function defaultCapturesArgsEval(a = arguments) {
    eval("");
    return a;
}

function closureCapturesParamEval(a = 0) {
    eval("");
    return function () { return a; };
}

function* genDefaultEval(a = 0) {
    eval("");
    return arguments;
}

async function asyncDefaultEval(a = 0) {
    eval("");
    return arguments;
}

async function* asyncGenDefaultEval(a = 0) {
    eval("");
    return arguments;
}

(function () {
    "use strict";
    function strictNonSimpleEval(a = 0) {
        eval("");
        return arguments;
    }
    verifyUnmappedCallee(strictNonSimpleEval(5), "strictNonSimpleEval");
})();

for (var iter = 0; iter < 50; iter++) {
    verifyUnmappedCallee(defaultParamEval(10), "defaultParamEval#" + iter);
    verifyUnmappedCallee(restParamEval(1, 2), "restParamEval#" + iter);
    verifyUnmappedCallee(destructObjEval({ a: 1 }), "destructObjEval#" + iter);
    verifyUnmappedCallee(destructEmptyEval({}), "destructEmptyEval#" + iter);
    verifyUnmappedCallee(destructArrEval([1]), "destructArrEval#" + iter);
    verifyUnmappedCallee(defaultCapturesArgsEval(), "defaultCapturesArgsEval#" + iter);
    verifyUnmappedCallee((function (a = 0) { eval(""); void function () { return a; }; return arguments; })(1), "closureCapturesParamEval#" + iter);
    verifyUnmappedCallee(genDefaultEval(1).next().value, "genDefaultEval#" + iter);
}
void closureCapturesParamEval;

var asyncCases = Promise.all([
    asyncDefaultEval(1).then(function (a) { verifyUnmappedCallee(a, "asyncDefaultEval"); }),
    asyncGenDefaultEval(1).next().then(function (r) { verifyUnmappedCallee(r.value, "asyncGenDefaultEval"); })
]);

if (typeof WScript !== "undefined" && typeof WScript.LoadScript === "function") {
    var other = WScript.LoadScript(
        "var otherTTE = Object.getOwnPropertyDescriptor(function () { 'use strict'; return arguments; }(), 'callee').get;\n" +
        "var otherTypeError = TypeError;\n" +
        "function otherEvalNonSimple(a = 0) { eval(''); return arguments; }\n",
        "samethread"
    );
    check(other.otherTTE !== ThrowTypeError, "cross-realm %ThrowTypeError% must be distinct");
    var crossDesc = Object.getOwnPropertyDescriptor(other.otherEvalNonSimple(1), "callee");
    check(crossDesc.get === other.otherTTE && crossDesc.set === other.otherTTE, "cross-realm eval non-simple uses callee realm %ThrowTypeError%");
    verifyUnmappedCallee(other.otherEvalNonSimple(1), "cross-realm otherEvalNonSimple", other.otherTTE, other.otherTypeError);
}

asyncCases.then(function () {
    if (typeof CollectGarbage === "function") {
        CollectGarbage();
    }
    if (failures.length > 0) {
        WScript.Quit(1);
    }
    print("pass");
}, function (err) {
    print("arguments-non-simple-callee-throwtypeerror UNHANDLED: " + err);
    WScript.Quit(1);
});
