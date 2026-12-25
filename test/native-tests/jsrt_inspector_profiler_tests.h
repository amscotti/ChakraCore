//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#pragma once

#include "ChakraCore.h"
#include <deque>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

#define JSRT_IP_CHECK(cond, msg)                                              \
    do                                                                        \
    {                                                                         \
        if (!(cond))                                                          \
        {                                                                     \
            fprintf(stderr, "JSRT_IP_FAIL (%s:%d): %s\n",                     \
                    __FILE__, __LINE__, (msg));                               \
            return 1;                                                         \
        }                                                                     \
    } while (0)

#define JSRT_IP_CHECK_EC(cmd)                                                 \
    do                                                                        \
    {                                                                         \
        JsErrorCode ip_ec = (cmd);                                            \
        if (ip_ec != JsNoError)                                               \
        {                                                                     \
            fprintf(stderr, "JSRT_IP_FAIL (%s:%d): %s returned 0x%x\n",       \
                    __FILE__, __LINE__, #cmd, (unsigned)ip_ec);               \
            return 1;                                                         \
        }                                                                     \
    } while (0)

namespace JsrtInspectorProfilerTests
{
#if defined(__clang__) || defined(__GNUC__)
    __attribute__((noinline))
#endif
    static void ScrubStack()
    {
        volatile unsigned char buf[8192];
        for (size_t i = 0; i < sizeof(buf); i++)
        {
            buf[i] = 0;
        }
    }

    static int RunScriptUtf8(const char* name, const char* script, JsSourceContext sourceContext, JsValueRef* outResult)
    {
        JsValueRef fname = JS_INVALID_REFERENCE;
        JsValueRef source = JS_INVALID_REFERENCE;
        JsValueRef result = JS_INVALID_REFERENCE;
        JSRT_IP_CHECK_EC(JsCreateString(name, strlen(name), &fname));
        JSRT_IP_CHECK_EC(JsCreateString(script, strlen(script), &source));
        JSRT_IP_CHECK_EC(JsRun(source, sourceContext, fname, JsParseScriptAttributeNone, &result));
        if (outResult != nullptr)
        {
            *outResult = result;
        }
        return 0;
    }

    static int CopyJsString(JsValueRef strVal, std::string* out)
    {
        size_t len = 0;
        JSRT_IP_CHECK_EC(JsCopyString(strVal, nullptr, 0, &len));
        out->assign(len, '\0');
        if (len > 0)
        {
            JSRT_IP_CHECK_EC(JsCopyString(strVal, &(*out)[0], len, nullptr));
        }
        return 0;
    }

    static int AddGlobalFunction(const char* name, JsNativeFunction fn, void* state)
    {
        JsValueRef global = JS_INVALID_REFERENCE;
        JsPropertyIdRef propId = JS_INVALID_REFERENCE;
        JsValueRef nameVal = JS_INVALID_REFERENCE;
        JsValueRef fnVal = JS_INVALID_REFERENCE;
        JSRT_IP_CHECK_EC(JsGetGlobalObject(&global));
        JSRT_IP_CHECK_EC(JsCreatePropertyId(name, strlen(name), &propId));
        JSRT_IP_CHECK_EC(JsCreateString(name, strlen(name), &nameVal));
        JSRT_IP_CHECK_EC(JsCreateNamedFunction(nameVal, fn, state, &fnVal));
        JSRT_IP_CHECK_EC(JsSetProperty(global, propId, fnVal, true));
        return 0;
    }

    // -------------------------------------------------------------------------
    // 1. JsDiagGetHeapStatistics
    // -------------------------------------------------------------------------
    static int TestHeapStatistics()
    {
        JsRuntimeHandle rt = JS_INVALID_RUNTIME_HANDLE;
        JsContextRef ctx = JS_INVALID_REFERENCE;
        JSRT_IP_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt));
        JSRT_IP_CHECK_EC(JsCreateContext(rt, &ctx));
        JSRT_IP_CHECK_EC(JsSetCurrentContext(ctx));

        // Argument & structSize validation
        JSRT_IP_CHECK(JsDiagGetHeapStatistics(rt, nullptr) == JsErrorNullArgument,
            "null stats pointer must return JsErrorNullArgument");

        JsDiagHeapStatistics badStats;
        memset(&badStats, 0, sizeof(badStats));
        JSRT_IP_CHECK(JsDiagGetHeapStatistics(rt, &badStats) == JsErrorInvalidArgument,
            "structSize == 0 must return JsErrorInvalidArgument");
        badStats.structSize = sizeof(size_t);
        JSRT_IP_CHECK(JsDiagGetHeapStatistics(rt, &badStats) == JsErrorInvalidArgument,
            "undersized structSize must return JsErrorInvalidArgument");

        // Verify custom memory limit reflects in heapSizeLimit
        const size_t kLimit = 256u * 1024u * 1024u;
        JSRT_IP_CHECK_EC(JsSetRuntimeMemoryLimit(rt, kLimit));

        JsDiagHeapStatistics before;
        memset(&before, 0, sizeof(before));
        before.structSize = sizeof(before);
        JSRT_IP_CHECK_EC(JsDiagGetHeapStatistics(rt, &before));
        JSRT_IP_CHECK(before.usedHeapSize > 0, "baseline usedHeapSize must be > 0");
        JSRT_IP_CHECK(before.totalHeapSize >= before.usedHeapSize, "totalHeapSize must be >= usedHeapSize");
        JSRT_IP_CHECK(before.reservedHeapSize >= before.totalHeapSize, "reservedHeapSize must be >= totalHeapSize");
        JSRT_IP_CHECK(before.heapSizeLimit == kLimit, "heapSizeLimit must match JsSetRuntimeMemoryLimit");
        JSRT_IP_CHECK(before.totalRuntimeMemoryUsage > 0, "totalRuntimeMemoryUsage must be > 0");

        // Allocate substantial JS objects + an ArrayBuffer and observe growth
        const char* allocScript =
            "var bigHolder = [];\n"
            "for (var i = 0; i < 40000; i++) {\n"
            "  bigHolder.push({ a: i, b: i + 1, c: 'str_' + i });\n"
            "}\n"
            "var bigBuffer = new ArrayBuffer(1024 * 1024);\n"
            "bigHolder.length;\n";
        JSRT_IP_CHECK(RunScriptUtf8("heap_alloc.js", allocScript, 1, nullptr) == 0,
            "alloc script failed");

        JsDiagHeapStatistics afterAlloc;
        memset(&afterAlloc, 0, sizeof(afterAlloc));
        afterAlloc.structSize = sizeof(afterAlloc);
        JSRT_IP_CHECK_EC(JsDiagGetHeapStatistics(rt, &afterAlloc));
        JSRT_IP_CHECK(afterAlloc.usedHeapSize > before.usedHeapSize,
            "usedHeapSize must grow after allocating 40k JS objects");
        JSRT_IP_CHECK(afterAlloc.externalMemoryBytes >= 1024u * 1024u,
            "externalMemoryBytes must track allocated 1 MiB ArrayBuffer");

        // Release references and collect garbage; verify heap stays bounded / shrinks
        JSRT_IP_CHECK(RunScriptUtf8("heap_free.js", "bigHolder = null; bigBuffer = null;", 2, nullptr) == 0,
            "free script failed");
        ScrubStack();
        JSRT_IP_CHECK_EC(JsCollectGarbage(rt));
        JSRT_IP_CHECK_EC(JsCollectGarbage(rt));

        JsDiagHeapStatistics afterGc;
        memset(&afterGc, 0, sizeof(afterGc));
        afterGc.structSize = sizeof(afterGc);
        JSRT_IP_CHECK_EC(JsDiagGetHeapStatistics(rt, &afterGc));
        JSRT_IP_CHECK(afterGc.usedHeapSize <= afterAlloc.usedHeapSize,
            "usedHeapSize must shrink or stay bounded after JsCollectGarbage");
        JSRT_IP_CHECK(afterGc.externalMemoryBytes < afterAlloc.externalMemoryBytes,
            "externalMemoryBytes must decrease after ArrayBuffer collection");

        // Verify JsAdjustExternalMemory is reflected in JsDiagGetHeapStatistics().externalMemoryBytes
        const int64_t kExternalDelta = 2 * 1024 * 1024;
        int64_t adjusted = 0;
        JSRT_IP_CHECK_EC(JsAdjustExternalMemory(rt, kExternalDelta, &adjusted));
        JSRT_IP_CHECK(adjusted == kExternalDelta, "JsAdjustExternalMemory +2 MiB return mismatch");

        JsDiagHeapStatistics afterAdjustUp;
        memset(&afterAdjustUp, 0, sizeof(afterAdjustUp));
        afterAdjustUp.structSize = sizeof(afterAdjustUp);
        JSRT_IP_CHECK_EC(JsDiagGetHeapStatistics(rt, &afterAdjustUp));
        JSRT_IP_CHECK(afterAdjustUp.externalMemoryBytes >= afterGc.externalMemoryBytes + static_cast<size_t>(kExternalDelta),
            "externalMemoryBytes must reflect positive JsAdjustExternalMemory delta");

        JSRT_IP_CHECK_EC(JsAdjustExternalMemory(rt, -kExternalDelta, &adjusted));
        JSRT_IP_CHECK(adjusted == 0, "JsAdjustExternalMemory -2 MiB return mismatch");

        JsDiagHeapStatistics afterAdjustDown;
        memset(&afterAdjustDown, 0, sizeof(afterAdjustDown));
        afterAdjustDown.structSize = sizeof(afterAdjustDown);
        JSRT_IP_CHECK_EC(JsDiagGetHeapStatistics(rt, &afterAdjustDown));
        JSRT_IP_CHECK(afterAdjustDown.externalMemoryBytes <= afterAdjustUp.externalMemoryBytes - static_cast<size_t>(kExternalDelta),
            "externalMemoryBytes must decrease after negative JsAdjustExternalMemory delta");

        JSRT_IP_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
        JSRT_IP_CHECK_EC(JsDisposeRuntime(rt));
        return 0;
    }

    // -------------------------------------------------------------------------
    // 2. JsDiagTakeHeapSnapshot
    // -------------------------------------------------------------------------
    struct SnapshotCollectState
    {
        std::string json;
        size_t chunkCount;
        size_t maxChunkBytes;
        bool abortAfterFirst;
        JsRuntimeHandle reentrantRuntime;
        JsErrorCode reentrantSnapEc;
        JsErrorCode reentrantGcEc;
    };

    static bool CHAKRA_CALLBACK SnapshotChunkCallback(
        const char* chunk,
        size_t chunkLength,
        void* callbackState)
    {
        SnapshotCollectState* st = static_cast<SnapshotCollectState*>(callbackState);
        if (st == nullptr || chunk == nullptr || chunkLength == 0)
        {
            return false;
        }
        st->chunkCount++;
        if (chunkLength > st->maxChunkBytes)
        {
            st->maxChunkBytes = chunkLength;
        }
        st->json.append(chunk, chunkLength);

        if (st->reentrantRuntime != JS_INVALID_RUNTIME_HANDLE && st->chunkCount == 1)
        {
            st->reentrantSnapEc = JsDiagTakeHeapSnapshot(st->reentrantRuntime, SnapshotChunkCallback, nullptr);
            st->reentrantGcEc = JsCollectGarbage(st->reentrantRuntime);
        }

        if (st->abortAfterFirst)
        {
            return false;
        }
        return true;
    }

    static int TestHeapSnapshot()
    {
        JsRuntimeHandle rt = JS_INVALID_RUNTIME_HANDLE;
        JsContextRef ctx = JS_INVALID_REFERENCE;
        JSRT_IP_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt));
        JSRT_IP_CHECK_EC(JsCreateContext(rt, &ctx));
        JSRT_IP_CHECK_EC(JsSetCurrentContext(ctx));

        // Null callback validation
        JSRT_IP_CHECK(JsDiagTakeHeapSnapshot(rt, nullptr, nullptr) == JsErrorNullArgument,
            "null chunkCallback must return JsErrorNullArgument");

        // Build diverse object graph including cycles, closures, arrays, Map, Set,
        // ArrayBuffer, TypedArray, getter with side effect, and Proxy with traps.
        const char* setupScript =
            "var getterInvokedCount = 0;\n"
            "var proxyTrapCount = 0;\n"
            "var snapshotRootObj = {\n"
            "  alphaProp: 'sentinel_alpha_value',\n"
            "  nested: { beta: 42 },\n"
            "  arr: [{ itemTag: 'array_elem_marker' }],\n"
            "  map: new Map([[{ mk: 1 }, 'map_val_marker']]),\n"
            "  set: new Set(['set_val_marker']),\n"
            "  ab: new ArrayBuffer(256),\n"
            "  u8: new Uint8Array(new ArrayBuffer(64)),\n"
            "  fn: (function makeClosure() {\n"
            "    var secret = { closureTag: 'closure_captured_marker' };\n"
            "    return function closureFn() { return secret; };\n"
            "  })(),\n"
            "  cycle: null\n"
            "};\n"
            "snapshotRootObj.cycle = snapshotRootObj;\n"
            "Object.defineProperty(snapshotRootObj, 'dangerGetter', {\n"
            "  enumerable: true,\n"
            "  get: function dangerGetterFn() { getterInvokedCount++; return 999; }\n"
            "});\n"
            "snapshotRootObj.dangerProxy = new Proxy({ proxiedTargetKey: 7 }, {\n"
            "  get: function() { proxyTrapCount++; return 1; },\n"
            "  ownKeys: function() { proxyTrapCount++; return []; },\n"
            "  getOwnPropertyDescriptor: function() { proxyTrapCount++; return undefined; },\n"
            "  getPrototypeOf: function() { proxyTrapCount++; return null; }\n"
            "});\n"
            "var __revObj = Proxy.revocable({ revokedKey: 1 }, {});\n"
            "__revObj.revoke();\n"
            "snapshotRootObj.revokedProxy = __revObj.proxy;\n"
            "var __revFn = Proxy.revocable(function revokedTargetFn() {}, {});\n"
            "snapshotRootObj.boundRevokedProxy = __revFn.proxy.bind(null);\n"
            "__revFn.revoke();\n"
            "snapshotRootObj.boundPrimNull = (function boundPrimTarget() {}).bind(null);\n"
            "snapshotRootObj.boundPrimBool = (function boundPrimBoolTarget() {}).bind(true);\n"
            "snapshotRootObj.surrogateBoundary = 'S'.repeat(255) + '\\uD83D\\uDE00' + 'after';\n"
            "snapshotRootObj.surrogateBoundary.indexOf('Z');\n"
            "true;\n";
        JSRT_IP_CHECK(RunScriptUtf8("snapshot_setup.js", setupScript, 10, nullptr) == 0,
            "snapshot setup script failed");

        // Stream full snapshot and verify reentrancy rejection on first chunk
        SnapshotCollectState fullState;
        fullState.chunkCount = 0;
        fullState.maxChunkBytes = 0;
        fullState.abortAfterFirst = false;
        fullState.reentrantRuntime = rt;
        fullState.reentrantSnapEc = JsNoError;
        fullState.reentrantGcEc = JsNoError;

        JSRT_IP_CHECK_EC(JsDiagTakeHeapSnapshot(rt, SnapshotChunkCallback, &fullState));
        JSRT_IP_CHECK(fullState.chunkCount > 0, "snapshot must emit at least one chunk");
        JSRT_IP_CHECK(fullState.maxChunkBytes <= 16384, "each snapshot chunk must be bounded to <= 16 KiB");
        JSRT_IP_CHECK(fullState.reentrantSnapEc == JsErrorHeapEnumInProgress,
            "reentrant JsDiagTakeHeapSnapshot must return JsErrorHeapEnumInProgress");
        JSRT_IP_CHECK(fullState.reentrantGcEc == JsErrorHeapEnumInProgress,
            "reentrant JsCollectGarbage during snapshot must return JsErrorHeapEnumInProgress");

        // Pass streamed JSON into JS, verify getters/traps NEVER fired, and validate schema via JSON.parse
        JsValueRef global = JS_INVALID_REFERENCE;
        JsPropertyIdRef snapPropId = JS_INVALID_REFERENCE;
        JsValueRef snapStrVal = JS_INVALID_REFERENCE;
        JSRT_IP_CHECK_EC(JsGetGlobalObject(&global));
        JSRT_IP_CHECK_EC(JsCreatePropertyId("__rawHeapSnapshot", strlen("__rawHeapSnapshot"), &snapPropId));
        JSRT_IP_CHECK_EC(JsCreateString(fullState.json.c_str(), fullState.json.size(), &snapStrVal));
        JSRT_IP_CHECK_EC(JsSetProperty(global, snapPropId, snapStrVal, true));

        const char* verifyScript =
            "(function() {\n"
            "  if (getterInvokedCount !== 0) return 'getter invoked: ' + getterInvokedCount;\n"
            "  if (proxyTrapCount !== 0) return 'proxy trap invoked: ' + proxyTrapCount;\n"
            "  var snap = JSON.parse(__rawHeapSnapshot);\n"
            "  if (!snap || !snap.snapshot || !snap.snapshot.meta) return 'missing snapshot.meta';\n"
            "  var meta = snap.snapshot.meta;\n"
            "  var nFields = meta.node_fields.length;\n"
            "  var eFields = meta.edge_fields.length;\n"
            "  if (nFields !== 7) return 'unexpected node_fields length: ' + nFields;\n"
            "  if (eFields !== 3) return 'unexpected edge_fields length: ' + eFields;\n"
            "  if (snap.nodes.length !== snap.snapshot.node_count * nFields) return 'nodes length mismatch';\n"
            "  if (snap.edges.length !== snap.snapshot.edge_count * eFields) return 'edges length mismatch';\n"
            "  if (snap.snapshot.node_count < 10 || snap.snapshot.edge_count < 10) return 'graph too small';\n"
            "  if (!Array.isArray(snap.strings) || snap.strings[0] !== '') return 'strings[0] must be empty';\n"
            "  var edgeSum = 0;\n"
            "  for (var i = 0; i < snap.snapshot.node_count; i++) {\n"
            "    edgeSum += snap.nodes[i * nFields + 4];\n"
            "  }\n"
            "  if (edgeSum !== snap.snapshot.edge_count) return 'node edge_count sum mismatch';\n"
            "  for (var j = 0; j < snap.snapshot.edge_count; j++) {\n"
            "    var toNode = snap.edges[j * eFields + 2];\n"
            "    if (toNode < 0 || toNode >= snap.nodes.length || (toNode % nFields) !== 0) {\n"
            "      return 'invalid edge to_node: ' + toNode;\n"
            "    }\n"
            "  }\n"
            "  var required = [\n"
            "    'snapshotRootObj',\n"
            "    'alphaProp',\n"
            "    'sentinel_alpha_value',\n"
            "    'array_elem_marker',\n"
            "    'map_val_marker',\n"
            "    'set_val_marker',\n"
            "    'closureFn',\n"
            "    'closure_captured_marker',\n"
            "    'get dangerGetter'\n"
            "  ];\n"
            "  for (var r = 0; r < required.length; r++) {\n"
            "    if (snap.strings.indexOf(required[r]) === -1) {\n"
            "      return 'missing expected string: ' + required[r];\n"
            "    }\n"
            "  }\n"
            "  // Verify 256-code-unit truncation did NOT split the surrogate pair at index 255.\n"
            "  var truncPrefix = 'S'.repeat(255);\n"
            "  var sawSurrogateStr = false;\n"
            "  for (var si = 0; si < snap.strings.length; si++) {\n"
            "    var sv = snap.strings[si];\n"
            "    if (sv.indexOf(truncPrefix) === 0) {\n"
            "      sawSurrogateStr = true;\n"
            "      var lastCode = sv.charCodeAt(sv.length - 1);\n"
            "      if (lastCode >= 0xD800 && lastCode <= 0xDBFF) {\n"
            "        return 'split trailing high surrogate: 0x' + lastCode.toString(16);\n"
            "      }\n"
            "    }\n"
            "  }\n"
            "  if (!sawSurrogateStr) return 'missing truncated surrogateBoundary string';\n"
            "  // Verify boundPrimNull/boundPrimBool did NOT emit spurious [[BoundThis]] Object edges.\n"
            "  var boundThisIdx = snap.strings.indexOf('[[BoundThis]]');\n"
            "  var boundPrimNullIdx = snap.strings.indexOf('boundPrimNull');\n"
            "  var boundPrimBoolIdx = snap.strings.indexOf('boundPrimBool');\n"
            "  if (boundPrimNullIdx === -1 || boundPrimBoolIdx === -1) return 'missing boundPrim props';\n"
            "  if (boundThisIdx !== -1) {\n"
            "    var nodeEdgeOffset = [];\n"
            "    var curE = 0;\n"
            "    for (var ni = 0; ni < snap.snapshot.node_count; ni++) {\n"
            "      nodeEdgeOffset.push(curE);\n"
            "      curE += snap.nodes[ni * nFields + 4];\n"
            "    }\n"
            "    for (var ei = 0; ei < snap.snapshot.edge_count; ei++) {\n"
            "      var ename = snap.edges[ei * eFields + 1];\n"
            "      if (ename === boundPrimNullIdx || ename === boundPrimBoolIdx) {\n"
            "        var targetNodeOrd = snap.edges[ei * eFields + 2] / nFields;\n"
            "        var startE = nodeEdgeOffset[targetNodeOrd];\n"
            "        var cntE = snap.nodes[targetNodeOrd * nFields + 4];\n"
            "        for (var k = 0; k < cntE; k++) {\n"
            "          if (snap.edges[(startE + k) * eFields + 1] === boundThisIdx) {\n"
            "            return 'spurious [[BoundThis]] edge on primitive boundThis';\n"
            "          }\n"
            "        }\n"
            "      }\n"
            "    }\n"
            "  }\n"
            "  return 'OK';\n"
            "})();\n";
        JsValueRef verifyVal = JS_INVALID_REFERENCE;
        JSRT_IP_CHECK(RunScriptUtf8("snapshot_verify.js", verifyScript, 11, &verifyVal) == 0,
            "snapshot verify script failed");
        std::string verifyStr;
        JSRT_IP_CHECK(CopyJsString(verifyVal, &verifyStr) == 0, "copy verify result failed");
        if (verifyStr != "OK")
        {
            fprintf(stderr, "Heap snapshot verification failed: %s\n", verifyStr.c_str());
            return 1;
        }

        // Leave a concurrent collection in progress, then abort on the first
        // chunk. JsDiagTakeHeapSnapshot must finish that collection and still
        // return JsErrorDiagUnableToPerformAction when the callback returns false.
        const char* abortAllocScript =
            "var abortKeep = [];\n"
            "for (var i = 0; i < 20000; i++) {\n"
            "  abortKeep.push({ i: i, s: 'abort_payload_' + i, a: [i, i + 1, i + 2] });\n"
            "}\n"
            "abortKeep.length;\n";
        JSRT_IP_CHECK(RunScriptUtf8("snapshot_abort_alloc.js", abortAllocScript, 13, nullptr) == 0,
            "snapshot abort allocation script failed");

        // Early callback-abort test (callback returns false on chunk 1)
        SnapshotCollectState abortState;
        abortState.chunkCount = 0;
        abortState.maxChunkBytes = 0;
        abortState.abortAfterFirst = true;
        abortState.reentrantRuntime = JS_INVALID_RUNTIME_HANDLE;
        abortState.reentrantSnapEc = JsNoError;
        abortState.reentrantGcEc = JsNoError;

        JsErrorCode abortEc = JsDiagTakeHeapSnapshot(rt, SnapshotChunkCallback, &abortState);
        JSRT_IP_CHECK(abortEc == JsErrorDiagUnableToPerformAction,
            "early callback abort must return JsErrorDiagUnableToPerformAction");
        JSRT_IP_CHECK(abortState.chunkCount == 1,
            "callback must not be invoked again after returning false");

        // Confirm runtime remains healthy after early abort
        JsValueRef postAbort = JS_INVALID_REFERENCE;
        JSRT_IP_CHECK(RunScriptUtf8("post_abort.js", "1 + 2", 12, &postAbort) == 0,
            "JS execution after aborted snapshot failed");
        int postAbortInt = 0;
        JSRT_IP_CHECK_EC(JsNumberToInt(postAbort, &postAbortInt));
        JSRT_IP_CHECK(postAbortInt == 3, "unexpected post-abort JS result");

        JSRT_IP_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
        JSRT_IP_CHECK_EC(JsDisposeRuntime(rt));
        return 0;
    }

    // -------------------------------------------------------------------------
    // 3. JsDiagStartCpuProfiler / JsDiagStopCpuProfiler
    // -------------------------------------------------------------------------
    static int TestCpuProfiler()
    {
        JsRuntimeHandle rt = JS_INVALID_RUNTIME_HANDLE;
        JsContextRef ctx = JS_INVALID_REFERENCE;
        JSRT_IP_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt));
        JSRT_IP_CHECK_EC(JsCreateContext(rt, &ctx));
        JSRT_IP_CHECK_EC(JsSetCurrentContext(ctx));

        // Stop with no current context must return JsErrorNoCurrentContext cleanly
        // (never hit Debug Assert inside GlobalAPIWrapper_NoRecord).
        JsValueRef noCtxOut = JS_INVALID_REFERENCE;
        JSRT_IP_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
        JSRT_IP_CHECK(JsDiagStopCpuProfiler(rt, &noCtxOut) == JsErrorNoCurrentContext,
            "stop with no current context must return JsErrorNoCurrentContext");
        JSRT_IP_CHECK_EC(JsSetCurrentContext(ctx));

        // Stop before start must fail cleanly
        JsValueRef badOut = JS_INVALID_REFERENCE;
        JSRT_IP_CHECK(JsDiagStopCpuProfiler(rt, &badOut) == JsErrorDiagUnableToPerformAction,
            "stop before start must return JsErrorDiagUnableToPerformAction");

        // Start profiler at 500 us interval
        JSRT_IP_CHECK_EC(JsDiagStartCpuProfiler(rt, 500));
        JSRT_IP_CHECK(JsDiagStartCpuProfiler(rt, 500) == JsErrorAlreadyProfilingContext,
            "double start must return JsErrorAlreadyProfilingContext");

        // Run a hot looping + recursive JS workload for >= 60ms
        const char* hotScript =
            "function recursiveLeaf(depth) {\n"
            "  if (depth <= 0) return 1;\n"
            "  return 1 + recursiveLeaf(depth - 1);\n"
            "}\n"
            "function hotCpuTarget() {\n"
            "  var deadline = Date.now() + 65;\n"
            "  var acc = 0;\n"
            "  while (Date.now() < deadline) {\n"
            "    for (var i = 0; i < 400; i++) {\n"
            "      acc = (acc + i * 3) & 0x7fffffff;\n"
            "    }\n"
            "    acc += recursiveLeaf(8);\n"
            "  }\n"
            "  return acc;\n"
            "}\n"
            "hotCpuTarget();\n";
        JSRT_IP_CHECK(RunScriptUtf8("cpu_hot.js", hotScript, 20, nullptr) == 0,
            "hot CPU workload failed");

        JsValueRef profileJsonVal = JS_INVALID_REFERENCE;
        JSRT_IP_CHECK_EC(JsDiagStopCpuProfiler(rt, &profileJsonVal));
        JSRT_IP_CHECK(profileJsonVal != JS_INVALID_REFERENCE, "profileJsonVal must be valid");

        // Validate Chrome DevTools Profiler.Profile JSON via JSON.parse inside JS
        JsValueRef global = JS_INVALID_REFERENCE;
        JsPropertyIdRef profPropId = JS_INVALID_REFERENCE;
        JSRT_IP_CHECK_EC(JsGetGlobalObject(&global));
        JSRT_IP_CHECK_EC(JsCreatePropertyId("__cpuProfileJson", strlen("__cpuProfileJson"), &profPropId));
        JSRT_IP_CHECK_EC(JsSetProperty(global, profPropId, profileJsonVal, true));

        const char* verifyProfScript =
            "(function() {\n"
            "  var p = JSON.parse(__cpuProfileJson);\n"
            "  if (!p || !Array.isArray(p.nodes) || p.nodes.length < 2) return 'missing nodes';\n"
            "  if (p.nodes[0].id !== 1 || p.nodes[0].callFrame.functionName !== '(root)') return 'bad root node';\n"
            "  if (typeof p.startTime !== 'number' || typeof p.endTime !== 'number') return 'bad timestamps';\n"
            "  if (p.endTime < p.startTime) return 'endTime < startTime';\n"
            "  if (!Array.isArray(p.samples) || p.samples.length === 0) return 'no samples captured';\n"
            "  if (!Array.isArray(p.timeDeltas) || p.samples.length !== p.timeDeltas.length) return 'timeDeltas mismatch';\n"
            "  var nodeMap = Object.create(null);\n"
            "  var totalHits = 0;\n"
            "  var foundHot = false;\n"
            "  for (var i = 0; i < p.nodes.length; i++) {\n"
            "    var n = p.nodes[i];\n"
            "    nodeMap[n.id] = n;\n"
            "    totalHits += n.hitCount;\n"
            "    if (n.callFrame && n.callFrame.functionName === 'hotCpuTarget') {\n"
            "      foundHot = true;\n"
            "    }\n"
            "  }\n"
            "  if (totalHits !== p.samples.length) return 'hitCount sum != samples.length';\n"
            "  for (var s = 0; s < p.samples.length; s++) {\n"
            "    if (!nodeMap[p.samples[s]]) return 'sample references unknown node id: ' + p.samples[s];\n"
            "    if (p.timeDeltas[s] < 0) return 'negative timeDelta';\n"
            "  }\n"
            "  if (!foundHot) return 'hotCpuTarget not found in callFrame.functionName';\n"
            "  return 'OK';\n"
            "})();\n";
        JsValueRef profVerifyVal = JS_INVALID_REFERENCE;
        JSRT_IP_CHECK(RunScriptUtf8("cpu_verify.js", verifyProfScript, 21, &profVerifyVal) == 0,
            "CPU profile verify script failed");
        std::string profVerifyStr;
        JSRT_IP_CHECK(CopyJsString(profVerifyVal, &profVerifyStr) == 0, "copy profile verify failed");
        if (profVerifyStr != "OK")
        {
            fprintf(stderr, "CPU profiler verification failed: %s\n", profVerifyStr.c_str());
            return 1;
        }

        // Verify start + dispose without explicit stop joins sampler thread cleanly (zero leaks/UAF)
        JSRT_IP_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
        JSRT_IP_CHECK_EC(JsDisposeRuntime(rt));

        for (int iter = 0; iter < 3; ++iter)
        {
            JsRuntimeHandle rt2 = JS_INVALID_RUNTIME_HANDLE;
            JsContextRef ctx2 = JS_INVALID_REFERENCE;
            JSRT_IP_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt2));
            JSRT_IP_CHECK_EC(JsCreateContext(rt2, &ctx2));
            JSRT_IP_CHECK_EC(JsSetCurrentContext(ctx2));
            JSRT_IP_CHECK_EC(JsDiagStartCpuProfiler(rt2, 0)); // default 1000 us
            JSRT_IP_CHECK(RunScriptUtf8("cpu_dispose.js", "var x = 0; for (var i = 0; i < 5000; i++) x += i; x;", 30 + iter, nullptr) == 0,
                "dispose workload failed");
            JSRT_IP_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
            JSRT_IP_CHECK_EC(JsDisposeRuntime(rt2));
        }

        return 0;
    }

    // -------------------------------------------------------------------------
    // 4. JsDiagSetAsyncStackTraceDepth / JsDiagGetAsyncStackTrace
    // -------------------------------------------------------------------------
    struct MicrotaskQueue
    {
        std::deque<JsValueRef> tasks;
    };

    static void CHAKRA_CALLBACK EnqueueMicrotask(JsValueRef task, void* callbackState)
    {
        MicrotaskQueue* q = static_cast<MicrotaskQueue*>(callbackState);
        if (q != nullptr && task != JS_INVALID_REFERENCE)
        {
            JsAddRef(task, nullptr);
            q->tasks.push_back(task);
        }
    }

    static int DrainMicrotasks(MicrotaskQueue* q)
    {
        JsValueRef global = JS_INVALID_REFERENCE;
        JSRT_IP_CHECK_EC(JsGetGlobalObject(&global));
        while (!q->tasks.empty())
        {
            JsValueRef task = q->tasks.front();
            q->tasks.pop_front();
            JsValueRef result = JS_INVALID_REFERENCE;
            JsErrorCode ec = JsCallFunction(task, &global, 1, &result);
            JsRelease(task, nullptr);
            JSRT_IP_CHECK_EC(ec);
        }
        return 0;
    }

    static JsValueRef CHAKRA_CALLBACK NativeCaptureAsyncStackTrace(
        JsValueRef callee,
        bool isConstructCall,
        JsValueRef* arguments,
        unsigned short argumentCount,
        void* callbackState)
    {
        (void)callee;
        (void)isConstructCall;
        (void)arguments;
        (void)argumentCount;
        (void)callbackState;
        JsValueRef traceStr = JS_INVALID_REFERENCE;
        if (JsDiagGetAsyncStackTrace(&traceStr) != JsNoError)
        {
            return JS_INVALID_REFERENCE;
        }
        return traceStr;
    }

    static int TestAsyncStackTraces()
    {
        JsRuntimeHandle rt = JS_INVALID_RUNTIME_HANDLE;
        JsContextRef ctx = JS_INVALID_REFERENCE;
        JSRT_IP_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt));
        JSRT_IP_CHECK_EC(JsCreateContext(rt, &ctx));
        JSRT_IP_CHECK_EC(JsSetCurrentContext(ctx));

        MicrotaskQueue queue;
        JSRT_IP_CHECK_EC(JsSetPromiseContinuationCallback(EnqueueMicrotask, &queue));
        JSRT_IP_CHECK(AddGlobalFunction("captureAsyncTrace", NativeCaptureAsyncStackTrace, nullptr) == 0,
            "failed to register captureAsyncTrace");

        // Null argument check
        JSRT_IP_CHECK(JsDiagGetAsyncStackTrace(nullptr) == JsErrorNullArgument,
            "null asyncStackTrace out param must return JsErrorNullArgument");

        const char* asyncChainDefs =
            "var capturedTraceJson = null;\n"
            "async function asyncLevel3() {\n"
            "  await Promise.resolve(3);\n"
            "  capturedTraceJson = captureAsyncTrace();\n"
            "  return 'done';\n"
            "}\n"
            "async function asyncLevel2() {\n"
            "  await Promise.resolve(2);\n"
            "  return await asyncLevel3();\n"
            "}\n"
            "async function asyncLevel1() {\n"
            "  await Promise.resolve(1);\n"
            "  return await asyncLevel2();\n"
            "}\n"
            "async function longAwaitLoop() {\n"
            "  for (var i = 0; i < 60; i++) {\n"
            "    await Promise.resolve(i);\n"
            "  }\n"
            "  capturedTraceJson = captureAsyncTrace();\n"
            "}\n";
        JSRT_IP_CHECK(RunScriptUtf8("async_chain.js", asyncChainDefs, 40, nullptr) == 0,
            "async chain definition script failed");

        // 4a. Default depth == 0 -> disabled, returns "[]"
        JSRT_IP_CHECK(RunScriptUtf8("async_run0.js", "capturedTraceJson = null; asyncLevel1();", 41, nullptr) == 0,
            "async run 0 failed");
        JSRT_IP_CHECK(DrainMicrotasks(&queue) == 0, "drain microtasks 0 failed");
        {
            JsValueRef res = JS_INVALID_REFERENCE;
            JSRT_IP_CHECK(RunScriptUtf8("async_chk0.js",
                "(function() { var a = JSON.parse(capturedTraceJson); return Array.isArray(a) && a.length === 0 ? 'OK' : capturedTraceJson; })();",
                42, &res) == 0, "async check 0 failed");
            std::string s;
            JSRT_IP_CHECK(CopyJsString(res, &s) == 0, "copy check 0 failed");
            JSRT_IP_CHECK(s == "OK", "depth 0 must return empty async stack trace []");
        }

        // 4b. Depth == 4 -> 3-level nested async/await captures all parent levels
        JSRT_IP_CHECK_EC(JsDiagSetAsyncStackTraceDepth(rt, 4));
        JSRT_IP_CHECK(RunScriptUtf8("async_run4.js", "capturedTraceJson = null; asyncLevel1();", 43, nullptr) == 0,
            "async run 4 failed");
        JSRT_IP_CHECK(DrainMicrotasks(&queue) == 0, "drain microtasks 4 failed");
        {
            const char* verifyDepth4 =
                "(function() {\n"
                "  var arr = JSON.parse(capturedTraceJson);\n"
                "  if (!Array.isArray(arr) || arr.length < 3) return 'expected >= 3 levels, got: ' + capturedTraceJson;\n"
                "  var names = [];\n"
                "  for (var i = 0; i < arr.length; i++) {\n"
                "    if (arr[i].description !== 'await') return 'expected await description, got: ' + arr[i].description;\n"
                "    if (!Array.isArray(arr[i].callFrames)) return 'missing callFrames';\n"
                "    for (var j = 0; j < arr[i].callFrames.length; j++) {\n"
                "      names.push(arr[i].callFrames[j].functionName);\n"
                "    }\n"
                "  }\n"
                "  if (names.indexOf('asyncLevel3') === -1) return 'missing asyncLevel3 in: ' + JSON.stringify(names);\n"
                "  if (names.indexOf('asyncLevel2') === -1) return 'missing asyncLevel2 in: ' + JSON.stringify(names);\n"
                "  if (names.indexOf('asyncLevel1') === -1) return 'missing asyncLevel1 in: ' + JSON.stringify(names);\n"
                "  return 'OK';\n"
                "})();\n";
            JsValueRef res = JS_INVALID_REFERENCE;
            JSRT_IP_CHECK(RunScriptUtf8("async_chk4.js", verifyDepth4, 44, &res) == 0, "async check 4 failed");
            std::string s;
            JSRT_IP_CHECK(CopyJsString(res, &s) == 0, "copy check 4 failed");
            if (s != "OK")
            {
                fprintf(stderr, "Async stack trace depth=4 check failed: %s\n", s.c_str());
                return 1;
            }
        }

        // 4c. Depth == 2 -> strictly caps returned chain at 2 levels
        JSRT_IP_CHECK_EC(JsDiagSetAsyncStackTraceDepth(rt, 2));
        JSRT_IP_CHECK(RunScriptUtf8("async_run2.js", "capturedTraceJson = null; asyncLevel1();", 45, nullptr) == 0,
            "async run 2 failed");
        JSRT_IP_CHECK(DrainMicrotasks(&queue) == 0, "drain microtasks 2 failed");
        {
            JsValueRef res = JS_INVALID_REFERENCE;
            JSRT_IP_CHECK(RunScriptUtf8("async_chk2.js",
                "(function() { var a = JSON.parse(capturedTraceJson); return Array.isArray(a) && a.length === 2 ? 'OK' : 'len=' + a.length; })();",
                46, &res) == 0, "async check 2 failed");
            std::string s;
            JSRT_IP_CHECK(CopyJsString(res, &s) == 0, "copy check 2 failed");
            JSRT_IP_CHECK(s == "OK", "depth 2 must strictly cap async stack trace length to 2");
        }

        // 4d. Long await loop stays bounded to maxDepth and survives GC cleanly
        JSRT_IP_CHECK_EC(JsDiagSetAsyncStackTraceDepth(rt, 4));
        JSRT_IP_CHECK(RunScriptUtf8("async_loop.js", "capturedTraceJson = null; longAwaitLoop();", 47, nullptr) == 0,
            "long await loop failed");
        JSRT_IP_CHECK(DrainMicrotasks(&queue) == 0, "drain microtasks loop failed");
        JSRT_IP_CHECK_EC(JsCollectGarbage(rt));
        {
            JsValueRef res = JS_INVALID_REFERENCE;
            JSRT_IP_CHECK(RunScriptUtf8("async_chk_loop.js",
                "(function() { var a = JSON.parse(capturedTraceJson); return Array.isArray(a) && a.length === 4 ? 'OK' : 'len=' + a.length; })();",
                48, &res) == 0, "async loop check failed");
            std::string s;
            JSRT_IP_CHECK(CopyJsString(res, &s) == 0, "copy loop check failed");
            JSRT_IP_CHECK(s == "OK", "long await loop must bound retained chain to depth 4");
        }

        // 4e. Disabling (depth == 0) turns off capture cleanly
        JSRT_IP_CHECK_EC(JsDiagSetAsyncStackTraceDepth(rt, 0));
        JSRT_IP_CHECK(RunScriptUtf8("async_run_off.js", "capturedTraceJson = null; asyncLevel1();", 49, nullptr) == 0,
            "async run off failed");
        JSRT_IP_CHECK(DrainMicrotasks(&queue) == 0, "drain microtasks off failed");
        {
            JsValueRef res = JS_INVALID_REFERENCE;
            JSRT_IP_CHECK(RunScriptUtf8("async_chk_off.js",
                "(function() { var a = JSON.parse(capturedTraceJson); return Array.isArray(a) && a.length === 0 ? 'OK' : capturedTraceJson; })();",
                50, &res) == 0, "async check off failed");
            std::string s;
            JSRT_IP_CHECK(CopyJsString(res, &s) == 0, "copy check off failed");
            JSRT_IP_CHECK(s == "OK", "re-disabling with depth 0 must return []");
        }

        JSRT_IP_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
        JSRT_IP_CHECK_EC(JsDisposeRuntime(rt));
        return 0;
    }

    static bool CHAKRA_CALLBACK NoopChunkCallback(
        const char*, size_t, void*)
    {
        return true;
    }

    struct BeforeCollectGuardState
    {
        JsRuntimeHandle rt = JS_INVALID_RUNTIME_HANDLE;
        bool fired = false;
        JsErrorCode adjustErr = JsErrorInvalidArgument;
        JsErrorCode snapErr = JsNoError;
        JsErrorCode startCpuErr = JsNoError;
        JsErrorCode stopCpuErr = JsNoError;
        JsErrorCode setAsyncErr = JsNoError;
    };

    static void CHAKRA_CALLBACK BeforeCollectGuardCallback(JsRef, void* callbackState)
    {
        BeforeCollectGuardState* st = static_cast<BeforeCollectGuardState*>(callbackState);
        if (st == nullptr || st->fired)
        {
            return;
        }
        st->fired = true;
        int64_t adjusted = 0;
        st->adjustErr = JsAdjustExternalMemory(st->rt, 4096, &adjusted);
        st->snapErr = JsDiagTakeHeapSnapshot(st->rt, NoopChunkCallback, nullptr);
        st->startCpuErr = JsDiagStartCpuProfiler(st->rt, 1000);
        JsValueRef profileJson = JS_INVALID_REFERENCE;
        st->stopCpuErr = JsDiagStopCpuProfiler(st->rt, &profileJson);
        st->setAsyncErr = JsDiagSetAsyncStackTraceDepth(st->rt, 4);
    }

    static int TestBeforeCollectGuards()
    {
        JsRuntimeHandle rt = JS_INVALID_RUNTIME_HANDLE;
        JsContextRef ctx = JS_INVALID_REFERENCE;
        JSRT_IP_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt));
        JSRT_IP_CHECK_EC(JsCreateContext(rt, &ctx));
        JSRT_IP_CHECK_EC(JsSetCurrentContext(ctx));

        BeforeCollectGuardState st;
        st.rt = rt;
        // Create the target from script so a host JsValueRef cannot remain in
        // a callee-saved register across JsCollectGarbage. Conservative scans
        // in debug-static otherwise keep the object alive and the callback
        // never runs. The later guard assertions are unchanged.
        JSRT_IP_CHECK(RunScriptUtf8("before_collect_create.js",
            "var __beforeCollectTarget = { marker: 1 };\n",
            3, nullptr) == 0, "before-collect create script failed");
        JsValueRef global = JS_INVALID_REFERENCE;
        JsPropertyIdRef targetId = JS_INVALID_REFERENCE;
        JsValueRef target = JS_INVALID_REFERENCE;
        JSRT_IP_CHECK_EC(JsGetGlobalObject(&global));
        JSRT_IP_CHECK_EC(JsCreatePropertyId("__beforeCollectTarget",
            strlen("__beforeCollectTarget"), &targetId));
        JSRT_IP_CHECK_EC(JsGetProperty(global, targetId, &target));
        JSRT_IP_CHECK_EC(JsSetObjectBeforeCollectCallback(target, &st, BeforeCollectGuardCallback));
        target = JS_INVALID_REFERENCE;
        JSRT_IP_CHECK(RunScriptUtf8("before_collect_drop.js",
            "__beforeCollectTarget = null;\n",
            4, nullptr) == 0, "before-collect drop script failed");
        for (int attempt = 0; attempt < 8 && !st.fired; ++attempt)
        {
            ScrubStack();
            JSRT_IP_CHECK_EC(JsCollectGarbage(rt));
        }
        JSRT_IP_CHECK(st.fired, "ObjectBeforeCollectCallback did not fire");
        JSRT_IP_CHECK(st.adjustErr == JsNoError, "JsAdjustExternalMemory inside before-collect must return JsNoError");
        JSRT_IP_CHECK(st.snapErr == JsErrorInObjectBeforeCollectCallback,
            "JsDiagTakeHeapSnapshot inside before-collect must return JsErrorInObjectBeforeCollectCallback");
        JSRT_IP_CHECK(st.startCpuErr == JsErrorInObjectBeforeCollectCallback,
            "JsDiagStartCpuProfiler inside before-collect must return JsErrorInObjectBeforeCollectCallback");
        JSRT_IP_CHECK(st.stopCpuErr == JsErrorInObjectBeforeCollectCallback,
            "JsDiagStopCpuProfiler inside before-collect must return JsErrorInObjectBeforeCollectCallback");
        JSRT_IP_CHECK(st.setAsyncErr == JsErrorInObjectBeforeCollectCallback,
            "JsDiagSetAsyncStackTraceDepth inside before-collect must return JsErrorInObjectBeforeCollectCallback");

        JSRT_IP_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
        JSRT_IP_CHECK_EC(JsDisposeRuntime(rt));
        return 0;
    }

    static int RunAll()
    {
        if (TestHeapStatistics() != 0)
        {
            fprintf(stderr, "JsrtInspectorProfilerTests: TestHeapStatistics FAILED\n");
            return 1;
        }
        if (TestHeapSnapshot() != 0)
        {
            fprintf(stderr, "JsrtInspectorProfilerTests: TestHeapSnapshot FAILED\n");
            return 1;
        }
        if (TestCpuProfiler() != 0)
        {
            fprintf(stderr, "JsrtInspectorProfilerTests: TestCpuProfiler FAILED\n");
            return 1;
        }
        if (TestAsyncStackTraces() != 0)
        {
            fprintf(stderr, "JsrtInspectorProfilerTests: TestAsyncStackTraces FAILED\n");
            return 1;
        }
        if (TestBeforeCollectGuards() != 0)
        {
            fprintf(stderr, "JsrtInspectorProfilerTests: TestBeforeCollectGuards FAILED\n");
            return 1;
        }
        return 0;
    }
}
