//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

WScript.LoadScriptFile("..\\UnitTestFramework\\UnitTestFramework.js");

var results = [];
function check(cond, msg) {
    if (!cond) {
        throw new Error("FAIL: " + msg);
    }
}

// 1. Deep synchronous chain construction + async drain
(function testDeepChain() {
    var p = Promise.resolve(0);
    for (var i = 0; i < 1500; i++) {
        p = p.then(function (v) { return v + 1; });
    }
    p.then(function (v) {
        results.push("deep:" + v);
    });
})();

// 2. Multiple reactions on same pending and settled promises preserve FIFO order
(function testFifoMultipleReactions() {
    var resolveFn;
    var p = new Promise(function (res) { resolveFn = res; });
    var order = [];
    p.then(function (v) { order.push("a:" + v); return v + 1; });
    p.then(function (v) { order.push("b:" + v); return v + 2; });
    p.then(function (v) { order.push("c:" + v); });
    resolveFn(10);

    var settled = Promise.resolve("ok");
    settled.then(function (v) { order.push("s1:" + v); });
    settled.then(function (v) { order.push("s2:" + v); });

    Promise.resolve().then(function () {
        Promise.resolve().then(function () {
            results.push("fifo:" + order.join(","));
        });
    });
})();

// 3. Rejection propagation, throwing handlers, and pass-through Identity/Thrower
(function testRejectionAndThrower() {
    Promise.reject("boom")
        .then(function () { return "unreachable"; })
        .then(undefined, undefined)
        .catch(function (e) { return "caught:" + e; })
        .then(function (v) {
            throw new Error(v + "!");
        })
        .then(null, function (err) {
            results.push("rej:" + err.message);
        });
})();

// 4. Thenable resolution and Promise.resolve unwrapping
(function testThenable() {
    var p = Promise.resolve(42);
    check(Promise.resolve(p) === p, "Promise.resolve(stockPromise) returns identity");

    var thenable = {
        then: function (resolve) {
            resolve("from-thenable");
        }
    };
    Promise.resolve(thenable).then(function (v) {
        results.push("thenable:" + v);
    });
})();

// 5. SpeciesConstructor guard invalidation tests (own constructor, prototype, Promise.prototype.constructor, Promise[Symbol.species], subclass)
(function testSpeciesGuards() {
    // 5a. Own constructor property on promise instance
    var callsOwn = 0;
    function CustomP(exec) {
        callsOwn++;
        return new Promise(exec);
    }
    CustomP[Symbol.species] = CustomP;
    var pOwn = Promise.resolve(1);
    pOwn.constructor = CustomP;
    pOwn.then(function (v) { return v + 1; }).then(function (v) {
        results.push("ownCtor:" + callsOwn + ":" + v);
    });

    // 5b. Subclass Promise
    var subCalls = 0;
    class SubPromise extends Promise {
        constructor(exec) {
            subCalls++;
            super(exec);
        }
    }
    SubPromise.resolve(5).then(function (v) { return v * 3; }).then(function (v) {
        results.push("sub:" + subCalls + ":" + v);
    });

    // 5c. Mutated Promise.prototype.constructor
    var origDesc = Object.getOwnPropertyDescriptor(Promise.prototype, "constructor");
    var protoCalls = 0;
    function ProtoCtor(exec) {
        protoCalls++;
        return new Promise(exec);
    }
    ProtoCtor[Symbol.species] = ProtoCtor;
    Promise.prototype.constructor = ProtoCtor;
    var pProto = Promise.resolve(7).then(function (v) { return v + 2; });
    Promise.prototype.constructor = origDesc.value;
    pProto.then(function (v) {
        results.push("protoCtor:" + protoCalls + ":" + v);
    });

    // 5d. Mutated Promise[Symbol.species]
    var origSpecies = Object.getOwnPropertyDescriptor(Promise, Symbol.species);
    var speciesCalls = 0;
    function SpeciesCtor(exec) {
        speciesCalls++;
        return new Promise(exec);
    }
    Object.defineProperty(Promise, Symbol.species, {
        configurable: true,
        get: function () { return SpeciesCtor; }
    });
    var pSp = Promise.resolve(8).then(function (v) { return v + 3; });
    Object.defineProperty(Promise, Symbol.species, origSpecies);
    pSp.then(function (v) {
        results.push("species:" + speciesCalls + ":" + v);
    });
})();

// 6. GC pressure while pending reactions are attached
(function testGcSafety() {
    var res;
    var p = new Promise(function (r) { res = r; });
    var tail = p;
    for (var i = 0; i < 100; i++) {
        tail = tail.then(function (v) { return v + 1; });
    }
    if (typeof CollectGarbage === "function") {
        CollectGarbage();
    }
    res(1000);
    if (typeof CollectGarbage === "function") {
        CollectGarbage();
    }
    tail.then(function (v) {
        results.push("gc:" + v);
    });
})();

// 7. Async/await on stock fast-path promises
(async function testAsyncAwait() {
    var a = await Promise.resolve(11);
    var b = await Promise.resolve(a).then(function (x) { return x + 31; });
    results.push("async:" + b);
})();

// Final assertion after microtasks drain
WScript.SetTimeout(function () {
    var map = {};
    for (var i = 0; i < results.length; i++) {
        var parts = results[i].split(":");
        map[parts[0]] = results[i];
    }
    check(map["deep"] === "deep:1500", "deep mismatch: " + map["deep"]);
    check(map["fifo"] === "fifo:a:10,b:10,c:10,s1:ok,s2:ok", "fifo mismatch: " + map["fifo"]);
    check(map["rej"] === "rej:caught:boom!", "rej mismatch: " + map["rej"]);
    check(map["thenable"] === "thenable:from-thenable", "thenable mismatch: " + map["thenable"]);
    check(map["ownCtor"] === "ownCtor:1:2", "ownCtor mismatch: " + map["ownCtor"]);
    check(map["sub"] === "sub:3:15", "sub mismatch: " + map["sub"]);
    check(map["protoCtor"] === "protoCtor:1:9", "protoCtor mismatch: " + map["protoCtor"]);
    check(map["species"] === "species:1:11", "species mismatch: " + map["species"]);
    check(map["gc"] === "gc:1100", "gc mismatch: " + map["gc"]);
    check(map["async"] === "async:42", "async mismatch: " + map["async"]);
    WScript.Echo("PASS");
}, 0);
