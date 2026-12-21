//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

var syncLog = [];
function syncFirst() { syncLog.push("first"); }
function syncAdopt(v) { syncLog.push("adopt:" + v); }

var syncStack = new DisposableStack();
syncStack.defer(syncFirst);
syncStack.adopt("res", syncAdopt);
var movedSync = syncStack.move();

var asyncLog = [];
function asyncDispose()
{
    asyncLog.push("async");
    return Promise.resolve(7);
}
var asyncStack = new AsyncDisposableStack();
asyncStack.defer(asyncDispose);
var movedAsync = asyncStack.move();

// Cyclic stacks must snapshot/inflate without overflowing the C++ call stack.
var cyclicSync = new DisposableStack();
cyclicSync.use(cyclicSync);
var cyclicAsync = new AsyncDisposableStack();
cyclicAsync.use(cyclicAsync);

WScript.SetTimeout(step1, 20);

function step1()
{
    telemetryLog("step1 sync=" + syncStack.disposed + "/" + movedSync.disposed
        + " async=" + asyncStack.disposed + "/" + movedAsync.disposed, true);
    WScript.SetTimeout(step2, 20);
}

function step2()
{
    movedSync.dispose();
    telemetryLog("step2 sync=" + syncLog.join(","), true);
    movedAsync.disposeAsync().then(function () {
        telemetryLog("async=" + asyncLog.join(","), true);
        emitTTDLog(ttdLogURI);
    });
}
