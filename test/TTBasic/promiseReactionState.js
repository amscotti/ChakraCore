//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

function stackSummary()
{
    var raw = ttdGetAsyncStackTrace();
    if (typeof raw !== "string")
    {
        return "none";
    }
    var nodes = JSON.parse(raw);
    var parts = [];
    for (var i = 0; i < nodes.length; ++i)
    {
        var frames = nodes[i].callFrames;
        var summary = "";
        if (frames.length > 0)
        {
            var f = frames[0];
            var url = f.url || "";
            var slash = Math.max(url.lastIndexOf("/"), url.lastIndexOf("\\"));
            if (slash >= 0)
            {
                url = url.substring(slash + 1);
            }
            summary = url + ":" + f.lineNumber + ":" + f.columnNumber + ":" + (f.functionName || "");
        }
        parts.push(nodes[i].description + ":" + frames.length + ":" + summary);
    }
    return parts.join(";");
}

ttdSetAsyncStackTraceDepth(5);
var d = Promise.withResolvers();
ttdSetContinuationPreservedEmbedderData({ tag: "ctx-A" });
d.promise.then(function (v) {
    var c = ttdGetContinuationPreservedEmbedderData();
    telemetryLog("handler v=" + v + " cped=" + (c && c.tag) + " stack=" + stackSummary(), true);
});
ttdSetContinuationPreservedEmbedderData(undefined);
WScript.SetTimeout(step1, 20);

function step1()
{
    ttdSetAsyncStackTraceDepth(5);
    d.resolve(42);
    WScript.SetTimeout(step2, 30);
}

function step2()
{
    telemetryLog("step2", true);
    emitTTDLog(ttdLogURI);
}
