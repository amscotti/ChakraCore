//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// Verify Wave 2b async-generator yield / yield* semantics:
// - `yield*` over an async iterator does NOT unwrap promises yielded via innerResult.value.
// - `yield*` return(thenable) tick ordering matches ES2025 AsyncGeneratorYield + AsyncGeneratorUnwrapYieldResumption.
// - `yield` (both with expr and bare `yield;`) awaits before yielding without double-awaiting.

var failures = [];

function check(cond, msg) {
    if (!cond) {
        failures.push(msg);
        print("wave2b_asyncgen_yield_star FAIL: " + msg);
    }
}

var tasks = [];

function addCase(name, fn) {
    tasks.push(fn().catch(function (err) {
        check(false, name + " rejected: " + (err && err.stack ? err.stack : err));
    }));
}

addCase("yield* does not unwrap innerResult.value promise", async function () {
    var innerPromise = Promise.resolve("unwrapped");
    var asyncIter = {
        [Symbol.asyncIterator]() { return this; },
        next() {
            return { done: false, value: innerPromise };
        }
    };
    async function* agf() {
        yield* asyncIter;
    }
    var r = await agf().next();
    check(r.value === innerPromise && r.done === false,
        "yield* must yield innerPromise directly without unwrapping");
});

addCase("yield* return(thenable) tick ordering", async function () {
    var actual = [];
    var asyncIter = {
        [Symbol.asyncIterator]() { return this; },
        next() { return { done: false }; },
        get return() { actual.push("get return"); }
    };
    async function* agf() {
        actual.push("start");
        yield* asyncIter;
        actual.push("unreachable");
    }

    var pTicks = Promise.resolve(0)
        .then(() => actual.push("tick 1"))
        .then(() => actual.push("tick 2"))
        .then(() => actual.push("tick 3"));

    var it = agf();
    var pNext = it.next();
    var pRet = it.return({
        get then() {
            actual.push("get then");
        }
    });

    await pTicks;
    await pNext;
    await pRet;
    check(
        actual.join(",") === "start,tick 1,get then,tick 2,get return,get then,tick 3",
        "unexpected tick log: " + actual.join(",")
    );
});

addCase("bare yield and yield expr microtask ticks + try/catch", async function () {
    var log = [];
    async function* agf() {
        log.push("a");
        yield;
        log.push("b");
        try {
            yield {
                get then() {
                    throw new Error("yield-then-err");
                }
            };
        } catch (e) {
            log.push("caught:" + e.message);
        }
        return "done";
    }

    var g = agf();
    var r1 = await g.next();
    check(r1.value === undefined && r1.done === false, "bare yield result");
    var r2 = await g.next();
    check(r2.value === "done" && r2.done === true, "post-catch return");
    check(log.join(",") === "a,b,caught:yield-then-err", "log=" + log.join(","));
});

Promise.all(tasks).then(function () {
    if (failures.length > 0) {
        WScript.Quit(1);
    }
    print("pass");
}, function (err) {
    print("wave2b_asyncgen_yield_star UNHANDLED: " + err);
    WScript.Quit(1);
});
