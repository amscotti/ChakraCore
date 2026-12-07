//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#pragma once

#include "ChakraCore.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <thread>
#include <vector>

#define JSRT_AC_CHECK(cond, msg)                                              \
    do                                                                        \
    {                                                                         \
        if (!(cond))                                                          \
        {                                                                     \
            fprintf(stderr, "JSRT_AC_FAIL (%s:%d): %s\n",                     \
                    __FILE__, __LINE__, (msg));                               \
            return 1;                                                         \
        }                                                                     \
    } while (0)

#define JSRT_AC_CHECK_EC(cmd)                                                 \
    do                                                                        \
    {                                                                         \
        JsErrorCode ac_ec = (cmd);                                            \
        if (ac_ec != JsNoError)                                               \
        {                                                                     \
            fprintf(stderr, "JSRT_AC_FAIL (%s:%d): %s returned 0x%x\n",       \
                    __FILE__, __LINE__, #cmd, (unsigned int)ac_ec);           \
            return 1;                                                         \
        }                                                                     \
    } while (0)

namespace JsrtAsyncContextTests
{
    struct MicrotaskQueue
    {
        std::vector<JsValueRef> tasks;
    };

    static void CHAKRA_CALLBACK EnqueueMicrotask(JsValueRef task, void* callbackState)
    {
        MicrotaskQueue* q = static_cast<MicrotaskQueue*>(callbackState);
        if (q == nullptr || task == JS_INVALID_REFERENCE)
        {
            abort();
        }
        if (JsAddRef(task, nullptr) != JsNoError)
        {
            abort();
        }
        q->tasks.push_back(task);
    }

    static int DrainMicrotasks(MicrotaskQueue* q)
    {
        JsValueRef global = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsGetGlobalObject(&global));
        while (!q->tasks.empty())
        {
            std::vector<JsValueRef> batch;
            batch.swap(q->tasks);
            for (size_t i = 0; i < batch.size(); i++)
            {
                JsValueRef unused = JS_INVALID_REFERENCE;
                JsErrorCode ec = JsCallFunction(batch[i], &global, 1, &unused);
                JsRelease(batch[i], nullptr);
                if (ec != JsNoError)
                {
                    for (size_t j = i + 1; j < batch.size(); j++)
                    {
                        JsRelease(batch[j], nullptr);
                    }
                    return 1;
                }
            }
        }
        return 0;
    }

    static void ClearMicrotasks(MicrotaskQueue* q)
    {
        for (size_t i = 0; i < q->tasks.size(); i++)
        {
            JsRelease(q->tasks[i], nullptr);
        }
        q->tasks.clear();
    }

    static JsValueRef CHAKRA_CALLBACK NativeGetCtx(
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
        JsValueRef data = JS_INVALID_REFERENCE;
        if (JsGetContinuationPreservedEmbedderData(&data) != JsNoError)
        {
            return JS_INVALID_REFERENCE;
        }
        return data;
    }

    static JsValueRef CHAKRA_CALLBACK NativeSetCtx(
        JsValueRef callee,
        bool isConstructCall,
        JsValueRef* arguments,
        unsigned short argumentCount,
        void* callbackState)
    {
        (void)callee;
        (void)isConstructCall;
        (void)callbackState;
        JsValueRef value = (argumentCount > 1) ? arguments[1] : JS_INVALID_REFERENCE;
        JsSetContinuationPreservedEmbedderData(value);
        JsValueRef undef = JS_INVALID_REFERENCE;
        JsGetUndefinedValue(&undef);
        return undef;
    }

    static JsValueRef CHAKRA_CALLBACK NativeRunWithCtx(
        JsValueRef callee,
        bool isConstructCall,
        JsValueRef* arguments,
        unsigned short argumentCount,
        void* callbackState)
    {
        (void)callee;
        (void)isConstructCall;
        (void)callbackState;
        if (argumentCount < 3)
        {
            return JS_INVALID_REFERENCE;
        }
        JsValueRef prev = JS_INVALID_REFERENCE;
        if (JsGetContinuationPreservedEmbedderData(&prev) != JsNoError)
        {
            return JS_INVALID_REFERENCE;
        }
        if (JsSetContinuationPreservedEmbedderData(arguments[1]) != JsNoError)
        {
            return JS_INVALID_REFERENCE;
        }
        JsValueRef undef = JS_INVALID_REFERENCE;
        JsGetUndefinedValue(&undef);
        JsValueRef result = JS_INVALID_REFERENCE;
        JsErrorCode ec = JsCallFunction(arguments[2], &undef, 1, &result);
        JsSetContinuationPreservedEmbedderData(prev);
        if (ec != JsNoError)
        {
            return JS_INVALID_REFERENCE;
        }
        return result;
    }

    static int InstallAsyncContextHelpers()
    {
        JsValueRef global = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsGetGlobalObject(&global));

        struct Entry
        {
            const char* name;
            JsNativeFunction fn;
        };
        const Entry entries[] = {
            { "__getCtx", NativeGetCtx },
            { "__setCtx", NativeSetCtx },
            { "__runWithCtx", NativeRunWithCtx }
        };
        for (size_t i = 0; i < sizeof(entries) / sizeof(entries[0]); i++)
        {
            JsPropertyIdRef pid = JS_INVALID_REFERENCE;
            JsValueRef nameStr = JS_INVALID_REFERENCE;
            JsValueRef fnVal = JS_INVALID_REFERENCE;
            JSRT_AC_CHECK_EC(JsCreatePropertyId(entries[i].name, strlen(entries[i].name), &pid));
            JSRT_AC_CHECK_EC(JsCreateString(entries[i].name, strlen(entries[i].name), &nameStr));
            JSRT_AC_CHECK_EC(JsCreateNamedFunction(nameStr, entries[i].fn, nullptr, &fnVal));
            JSRT_AC_CHECK_EC(JsSetProperty(global, pid, fnVal, true));
        }
        return 0;
    }

    static int RunUtf8(const char* script, JsValueRef* outResult = nullptr)
    {
        JsValueRef fname = JS_INVALID_REFERENCE;
        JsValueRef src = JS_INVALID_REFERENCE;
        JsValueRef res = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsCreateString("async-ctx-test.js", 17, &fname));
        JSRT_AC_CHECK_EC(JsCreateString(script, strlen(script), &src));
        JSRT_AC_CHECK_EC(JsRun(src, JS_SOURCE_CONTEXT_NONE, fname, JsParseScriptAttributeNone, &res));
        if (outResult != nullptr)
        {
            *outResult = res;
        }
        return 0;
    }

    static int CopyJsString(JsValueRef val, std::string* out)
    {
        size_t len = 0;
        JSRT_AC_CHECK_EC(JsCopyString(val, nullptr, 0, &len));
        out->assign(len, '\0');
        if (len > 0)
        {
            JSRT_AC_CHECK_EC(JsCopyString(val, &((*out)[0]), len, nullptr));
        }
        return 0;
    }

    static int GetGlobalString(const char* name, std::string* out)
    {
        JsValueRef global = JS_INVALID_REFERENCE;
        JsPropertyIdRef pid = JS_INVALID_REFERENCE;
        JsValueRef val = JS_INVALID_REFERENCE;
        JsValueRef strVal = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsGetGlobalObject(&global));
        JSRT_AC_CHECK_EC(JsCreatePropertyId(name, strlen(name), &pid));
        JSRT_AC_CHECK_EC(JsGetProperty(global, pid, &val));
        JSRT_AC_CHECK_EC(JsConvertValueToString(val, &strVal));
        return CopyJsString(strVal, out);
    }

#if defined(__clang__) || defined(__GNUC__)
    __attribute__((noinline))
#endif
    static void ScrubStack()
    {
        volatile unsigned char buf[16384];
        for (size_t i = 0; i < sizeof(buf); i++)
        {
            buf[i] = 0;
        }
    }

    static int TestBasicSlotAndErrorPaths()
    {
        JsValueRef data = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK(JsGetContinuationPreservedEmbedderData(&data) == JsErrorNoCurrentContext,
            "JsGetContinuationPreservedEmbedderData without context must return JsErrorNoCurrentContext");
        JSRT_AC_CHECK(JsSetContinuationPreservedEmbedderData(JS_INVALID_REFERENCE) == JsErrorNoCurrentContext,
            "JsSetContinuationPreservedEmbedderData without context must return JsErrorNoCurrentContext");
        JSRT_AC_CHECK(JsSetPromiseHook(nullptr, nullptr) == JsErrorNoCurrentContext,
            "JsSetPromiseHook without context must return JsErrorNoCurrentContext");

        JsRuntimeHandle rt1 = JS_INVALID_RUNTIME_HANDLE;
        JsContextRef ctx1 = JS_INVALID_REFERENCE;
        JsContextRef ctx2 = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt1));
        JSRT_AC_CHECK_EC(JsCreateContext(rt1, &ctx1));
        JSRT_AC_CHECK_EC(JsCreateContext(rt1, &ctx2));
        JSRT_AC_CHECK_EC(JsSetCurrentContext(ctx1));

        JSRT_AC_CHECK(JsGetContinuationPreservedEmbedderData(nullptr) == JsErrorNullArgument,
            "JsGetContinuationPreservedEmbedderData(nullptr) must return JsErrorNullArgument");

        JsValueRef undef = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsGetUndefinedValue(&undef));

        // Initial value is undefined.
        JSRT_AC_CHECK_EC(JsGetContinuationPreservedEmbedderData(&data));
        bool eq = false;
        JSRT_AC_CHECK_EC(JsStrictEquals(data, undef, &eq));
        JSRT_AC_CHECK(eq, "default continuation data must be undefined");

        // Store object and verify strict equality.
        JsValueRef obj1 = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsCreateObject(&obj1));
        JSRT_AC_CHECK_EC(JsSetContinuationPreservedEmbedderData(obj1));
        JSRT_AC_CHECK_EC(JsGetContinuationPreservedEmbedderData(&data));
        JSRT_AC_CHECK_EC(JsStrictEquals(data, obj1, &eq));
        JSRT_AC_CHECK(eq, "get must return stored object");

        // Store tagged int primitive.
        JsValueRef intVal = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsIntToNumber(12345, &intVal));
        JSRT_AC_CHECK_EC(JsSetContinuationPreservedEmbedderData(intVal));
        JSRT_AC_CHECK_EC(JsGetContinuationPreservedEmbedderData(&data));
        JSRT_AC_CHECK_EC(JsStrictEquals(data, intVal, &eq));
        JSRT_AC_CHECK(eq, "get must return stored tagged int");

        // Store null.
        JsValueRef nullVal = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsGetNullValue(&nullVal));
        JSRT_AC_CHECK_EC(JsSetContinuationPreservedEmbedderData(nullVal));
        JSRT_AC_CHECK_EC(JsGetContinuationPreservedEmbedderData(&data));
        JSRT_AC_CHECK_EC(JsStrictEquals(data, nullVal, &eq));
        JSRT_AC_CHECK(eq, "get must return stored null");

        // Clear with nullptr -> returns undefined.
        JSRT_AC_CHECK_EC(JsSetContinuationPreservedEmbedderData(JS_INVALID_REFERENCE));
        JSRT_AC_CHECK_EC(JsGetContinuationPreservedEmbedderData(&data));
        JSRT_AC_CHECK_EC(JsStrictEquals(data, undef, &eq));
        JSRT_AC_CHECK(eq, "clearing with nullptr must yield undefined");

        // Store object, clear with undefined -> returns undefined.
        JSRT_AC_CHECK_EC(JsSetContinuationPreservedEmbedderData(obj1));
        JSRT_AC_CHECK_EC(JsSetContinuationPreservedEmbedderData(undef));
        JSRT_AC_CHECK_EC(JsGetContinuationPreservedEmbedderData(&data));
        JSRT_AC_CHECK_EC(JsStrictEquals(data, undef, &eq));
        JSRT_AC_CHECK(eq, "clearing with undefined must yield undefined");

        // Per-runtime (cross-context) CPED propagation within same runtime (marshaled on read).
        JSRT_AC_CHECK_EC(JsSetContinuationPreservedEmbedderData(obj1));
        JSRT_AC_CHECK_EC(JsSetCurrentContext(ctx2));
        JSRT_AC_CHECK_EC(JsGetContinuationPreservedEmbedderData(&data));
        JSRT_AC_CHECK_EC(JsStrictEquals(data, obj1, &eq));
        JSRT_AC_CHECK(eq, "ctx2 must observe runtime CPED (marshaled obj1) from ctx1");

        JsValueRef obj2 = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsCreateObject(&obj2));
        JSRT_AC_CHECK_EC(JsSetContinuationPreservedEmbedderData(obj2));
        JSRT_AC_CHECK_EC(JsSetCurrentContext(ctx1));
        JSRT_AC_CHECK_EC(JsGetContinuationPreservedEmbedderData(&data));
        JSRT_AC_CHECK_EC(JsStrictEquals(data, obj2, &eq));
        JSRT_AC_CHECK(eq, "ctx1 must observe updated runtime CPED (marshaled obj2) from ctx2");

        // Cross-runtime isolation and foreign-runtime value rejection.
        JsRuntimeHandle rt2 = JS_INVALID_RUNTIME_HANDLE;
        JsContextRef foreignCtx = JS_INVALID_REFERENCE;
        JsValueRef foreignObj = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt2));
        JSRT_AC_CHECK_EC(JsCreateContext(rt2, &foreignCtx));
        JSRT_AC_CHECK_EC(JsSetCurrentContext(foreignCtx));
        JsValueRef foreignUndef = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsGetUndefinedValue(&foreignUndef));
        JSRT_AC_CHECK_EC(JsGetContinuationPreservedEmbedderData(&data));
        JSRT_AC_CHECK_EC(JsStrictEquals(data, foreignUndef, &eq));
        JSRT_AC_CHECK(eq, "separate runtime rt2 CPED slot must be isolated from rt1");
        JSRT_AC_CHECK_EC(JsCreateObject(&foreignObj));
        JSRT_AC_CHECK_EC(JsAddRef(foreignObj, nullptr));

        JSRT_AC_CHECK_EC(JsSetCurrentContext(ctx1));
        JSRT_AC_CHECK(JsSetContinuationPreservedEmbedderData(foreignObj) == JsErrorWrongRuntime,
            "foreign runtime object must be rejected with JsErrorWrongRuntime");
        JSRT_AC_CHECK_EC(JsGetContinuationPreservedEmbedderData(&data));
        JSRT_AC_CHECK_EC(JsStrictEquals(data, obj2, &eq));
        JSRT_AC_CHECK(eq, "failed cross-runtime set must not overwrite slot");

        JSRT_AC_CHECK_EC(JsSetCurrentContext(foreignCtx));
        JSRT_AC_CHECK_EC(JsRelease(foreignObj, nullptr));
        JSRT_AC_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
        JSRT_AC_CHECK_EC(JsDisposeRuntime(rt2));
        JSRT_AC_CHECK_EC(JsDisposeRuntime(rt1));
        return 0;
    }

    static int TestAsyncLocalStorageDeepAwaitAndInterleaving()
    {
        JsRuntimeHandle rt = JS_INVALID_RUNTIME_HANDLE;
        JsContextRef ctx = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt));
        JSRT_AC_CHECK_EC(JsCreateContext(rt, &ctx));
        JSRT_AC_CHECK_EC(JsSetCurrentContext(ctx));

        MicrotaskQueue queue;
        JSRT_AC_CHECK_EC(JsSetPromiseContinuationCallback(EnqueueMicrotask, &queue));
        JSRT_AC_CHECK(InstallAsyncContextHelpers() == 0, "InstallAsyncContextHelpers failed");

        const char* script =
            "function defer() {\n"
            "  let resolve, reject;\n"
            "  const promise = new Promise((res, rej) => { resolve = res; reject = rej; });\n"
            "  return { promise, resolve, reject };\n"
            "}\n"
            "const gates = {\n"
            "  A1: defer(), A2: defer(),\n"
            "  B1: defer(), B2: defer(),\n"
            "  C1: defer(), C2: defer(),\n"
            "  J1: defer(), J2: defer()\n"
            "};\n"
            "const trace = [];\n"
            "function tag() { const c = __getCtx(); return c ? c.id : 'NONE'; }\n"
            "async function level3(g1, g2) {\n"
            "  trace.push('L3-pre:' + tag());\n"
            "  const v1 = await g1.promise;\n"
            "  trace.push('L3-mid:' + tag() + ':' + v1);\n"
            "  const v2 = await g2.promise;\n"
            "  trace.push('L3-post:' + tag() + ':' + v2);\n"
            "  return v1 + v2;\n"
            "}\n"
            "async function level2(g1, g2) {\n"
            "  const sum = await level3(g1, g2);\n"
            "  trace.push('L2:' + tag() + ':' + sum);\n"
            "  return sum * 10;\n"
            "}\n"
            "async function level1(g1, g2) {\n"
            "  const res = await level2(g1, g2);\n"
            "  trace.push('L1:' + tag() + ':' + res);\n"
            "  return res;\n"
            "}\n"
            "let pA, pB, pC, pAll, pRace;\n"
            "__runWithCtx({ id: 'A' }, () => { pA = level1(gates.A1, gates.A2); });\n"
            "__runWithCtx({ id: 'B' }, () => { pB = level1(gates.B1, gates.B2); });\n"
            "__runWithCtx({ id: 'C' }, () => { pC = level1(gates.C1, gates.C2); });\n"
            "__runWithCtx({ id: 'JOIN' }, () => {\n"
            "  pAll = (async () => {\n"
            "    const vals = await Promise.all([gates.J1.promise, gates.J2.promise]);\n"
            "    trace.push('ALL:' + tag() + ':' + vals.join('+'));\n"
            "  })();\n"
            "  pRace = (async () => {\n"
            "    const first = await Promise.race([gates.J1.promise, gates.J2.promise]);\n"
            "    trace.push('RACE:' + tag() + ':' + first);\n"
            "  })();\n"
            "});\n"
            "var __afterStartTag = tag();\n";

        JSRT_AC_CHECK(RunUtf8(script) == 0, "setup script failed");
        std::string afterStart;
        JSRT_AC_CHECK(GetGlobalString("__afterStartTag", &afterStart) == 0, "read __afterStartTag");
        JSRT_AC_CHECK(afterStart == "NONE", "slot must be NONE after __runWithCtx");

        // Set a decoy outer store while resolving out-of-order and draining microtasks
        // to prove reactions isolate from and restore the outer slot.
        JsValueRef decoy = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK(RunUtf8("({ id: 'OUTER-DECOY' })", &decoy) == 0, "create decoy");
        JSRT_AC_CHECK_EC(JsAddRef(decoy, nullptr));
        JSRT_AC_CHECK_EC(JsSetContinuationPreservedEmbedderData(decoy));

        const char* steps[] = {
            "gates.B1.resolve(2);",
            "gates.C1.resolve(3);",
            "gates.A1.resolve(1);",
            "gates.C2.resolve(30);",
            "gates.J2.resolve('second');",
            "gates.A2.resolve(10);",
            "gates.J1.resolve('first');",
            "gates.B2.resolve(20);"
        };
        for (size_t i = 0; i < sizeof(steps) / sizeof(steps[0]); i++)
        {
            JSRT_AC_CHECK(RunUtf8(steps[i]) == 0, "step resolve failed");
            JSRT_AC_CHECK(DrainMicrotasks(&queue) == 0, "drain microtasks failed");
            JsValueRef current = JS_INVALID_REFERENCE;
            bool eq = false;
            JSRT_AC_CHECK_EC(JsGetContinuationPreservedEmbedderData(&current));
            JSRT_AC_CHECK_EC(JsStrictEquals(current, decoy, &eq));
            JSRT_AC_CHECK(eq, "outer decoy store must be preserved across microtask drain");
        }

        JSRT_AC_CHECK(RunUtf8("var __joined = trace.join('|');") == 0, "join trace");
        std::string joined;
        JSRT_AC_CHECK(GetGlobalString("__joined", &joined) == 0, "read __joined");

        const std::string expected =
            "L3-pre:A|L3-pre:B|L3-pre:C|"
            "L3-mid:B:2|"
            "L3-mid:C:3|"
            "L3-mid:A:1|"
            "L3-post:C:30|L2:C:33|L1:C:330|"
            "RACE:JOIN:second|"
            "L3-post:A:10|L2:A:11|L1:A:110|"
            "ALL:JOIN:first+second|"
            "L3-post:B:20|L2:B:22|L1:B:220";
        if (joined != expected)
        {
            fprintf(stderr, "Trace mismatch:\n  got:  %s\n  want: %s\n", joined.c_str(), expected.c_str());
            JSRT_AC_CHECK(false, "interleaved deep await trace mismatch");
        }

        JSRT_AC_CHECK_EC(JsSetContinuationPreservedEmbedderData(JS_INVALID_REFERENCE));
        JSRT_AC_CHECK_EC(JsRelease(decoy, nullptr));
        JSRT_AC_CHECK_EC(JsSetPromiseContinuationCallback(nullptr, nullptr));
        ClearMicrotasks(&queue);
        JSRT_AC_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
        JSRT_AC_CHECK_EC(JsDisposeRuntime(rt));
        return 0;
    }

    static int TestForAwaitAndAsyncGenerators()
    {
        JsRuntimeHandle rt = JS_INVALID_RUNTIME_HANDLE;
        JsContextRef ctx = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt));
        JSRT_AC_CHECK_EC(JsCreateContext(rt, &ctx));
        JSRT_AC_CHECK_EC(JsSetCurrentContext(ctx));

        MicrotaskQueue queue;
        JSRT_AC_CHECK_EC(JsSetPromiseContinuationCallback(EnqueueMicrotask, &queue));
        JSRT_AC_CHECK(InstallAsyncContextHelpers() == 0, "InstallAsyncContextHelpers failed");

        const char* script =
            "function defer() {\n"
            "  let resolve, reject;\n"
            "  const promise = new Promise((res, rej) => { resolve = res; reject = rej; });\n"
            "  return { promise, resolve, reject };\n"
            "}\n"
            "function tag() { const c = __getCtx(); return c ? c.id : 'NONE'; }\n"
            "const g1 = defer(), g2 = defer(), s1 = defer(), s2 = defer();\n"
            "const log = [];\n"
            "async function* makeGen() {\n"
            "  log.push('gen-start:' + tag());\n"
            "  const x = await g1.promise;\n"
            "  log.push('gen-after1:' + tag());\n"
            "  yield x;\n"
            "  const y = await g2.promise;\n"
            "  log.push('gen-after2:' + tag());\n"
            "  yield y;\n"
            "  log.push('gen-end:' + tag());\n"
            "}\n"
            "__runWithCtx({ id: 'GEN' }, () => {\n"
            "  (async () => {\n"
            "    for await (const item of makeGen()) {\n"
            "      log.push('body:' + tag() + ':' + item);\n"
            "    }\n"
            "    log.push('after-for-await:' + tag());\n"
            "  })();\n"
            "});\n"
            "__runWithCtx({ id: 'SYNC-ITER' }, () => {\n"
            "  (async () => {\n"
            "    for await (const item of [s1.promise, s2.promise]) {\n"
            "      log.push('sync-body:' + tag() + ':' + item);\n"
            "    }\n"
            "    log.push('sync-done:' + tag());\n"
            "  })();\n"
            "});\n";

        JSRT_AC_CHECK(RunUtf8(script) == 0, "for-await setup failed");
        JSRT_AC_CHECK(DrainMicrotasks(&queue) == 0, "initial drain failed");
        JSRT_AC_CHECK(RunUtf8("s1.resolve('p1'); g1.resolve(10);") == 0, "step 1 failed");
        JSRT_AC_CHECK(DrainMicrotasks(&queue) == 0, "drain 1 failed");
        JSRT_AC_CHECK(RunUtf8("g2.resolve(20); s2.resolve('p2');") == 0, "step 2 failed");
        JSRT_AC_CHECK(DrainMicrotasks(&queue) == 0, "drain 2 failed");

        JSRT_AC_CHECK(RunUtf8("var __genLog = log.join('|');") == 0, "join genLog");
        std::string genLog;
        JSRT_AC_CHECK(GetGlobalString("__genLog", &genLog) == 0, "read __genLog");

        JSRT_AC_CHECK(genLog.find("gen-start:GEN") != std::string::npos, "missing gen-start:GEN");
        JSRT_AC_CHECK(genLog.find("gen-after1:GEN") != std::string::npos, "missing gen-after1:GEN");
        JSRT_AC_CHECK(genLog.find("body:GEN:10") != std::string::npos, "missing body:GEN:10");
        JSRT_AC_CHECK(genLog.find("gen-after2:GEN") != std::string::npos, "missing gen-after2:GEN");
        JSRT_AC_CHECK(genLog.find("body:GEN:20") != std::string::npos, "missing body:GEN:20");
        JSRT_AC_CHECK(genLog.find("gen-end:GEN") != std::string::npos, "missing gen-end:GEN");
        JSRT_AC_CHECK(genLog.find("after-for-await:GEN") != std::string::npos, "missing after-for-await:GEN");
        JSRT_AC_CHECK(genLog.find("sync-body:SYNC-ITER:p1") != std::string::npos, "missing sync-body:SYNC-ITER:p1");
        JSRT_AC_CHECK(genLog.find("sync-body:SYNC-ITER:p2") != std::string::npos, "missing sync-body:SYNC-ITER:p2");
        JSRT_AC_CHECK(genLog.find("sync-done:SYNC-ITER") != std::string::npos, "missing sync-done:SYNC-ITER");
        JSRT_AC_CHECK(genLog.find("NONE") == std::string::npos, "unexpected NONE store in for-await trace");

        JSRT_AC_CHECK_EC(JsSetPromiseContinuationCallback(nullptr, nullptr));
        ClearMicrotasks(&queue);
        JSRT_AC_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
        JSRT_AC_CHECK_EC(JsDisposeRuntime(rt));
        return 0;
    }

    static int TestThenCatchFinallyRejectAndThenables()
    {
        JsRuntimeHandle rt = JS_INVALID_RUNTIME_HANDLE;
        JsContextRef ctx = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt));
        JSRT_AC_CHECK_EC(JsCreateContext(rt, &ctx));
        JSRT_AC_CHECK_EC(JsSetCurrentContext(ctx));

        MicrotaskQueue queue;
        JSRT_AC_CHECK_EC(JsSetPromiseContinuationCallback(EnqueueMicrotask, &queue));
        JSRT_AC_CHECK(InstallAsyncContextHelpers() == 0, "InstallAsyncContextHelpers failed");

        const char* script =
            "function defer() {\n"
            "  let resolve, reject;\n"
            "  const promise = new Promise((res, rej) => { resolve = res; reject = rej; });\n"
            "  return { promise, resolve, reject };\n"
            "}\n"
            "function tag() { const c = __getCtx(); return c ? c.id : 'NONE'; }\n"
            "const r1 = defer(), r2 = defer(), finGate = defer(), baseGate = defer();\n"
            "const out = [];\n"
            // 1. try { await rejected } catch
            "__runWithCtx({ id: 'TRY-CATCH' }, () => {\n"
            "  (async () => {\n"
            "    try {\n"
            "      await r1.promise;\n"
            "    } catch (e) {\n"
            "      out.push('caught:' + tag() + ':' + e.message);\n"
            "      const next = await r2.promise;\n"
            "      out.push('after-catch-await:' + tag() + ':' + next);\n"
            "    }\n"
            "  })();\n"
            "});\n"
            // 2. .then / .catch / .finally with async finally + throwing handler
            "__runWithCtx({ id: 'CHAIN' }, () => {\n"
            "  baseGate.promise\n"
            "    .then(v => { out.push('then1:' + tag() + ':' + v); throw new Error('chain-err'); })\n"
            "    .catch(e => { out.push('catch1:' + tag() + ':' + e.message); return 'recovered'; })\n"
            "    .finally(() => { out.push('finally1:' + tag()); return finGate.promise; })\n"
            "    .then(v => { out.push('after-finally:' + tag() + ':' + v); });\n"
            "});\n"
            // 3. Custom thenable (resolving + nested + throwing)
            "__runWithCtx({ id: 'THENABLE' }, () => {\n"
            "  const nestedThenable = {\n"
            "    then(resolve) { out.push('nested-thenable:' + tag()); resolve(99); }\n"
            "  };\n"
            "  const customThenable = {\n"
            "    then(resolve) { out.push('custom-thenable:' + tag()); resolve(nestedThenable); }\n"
            "  };\n"
            "  (async () => {\n"
            "    const v = await customThenable;\n"
            "    out.push('after-thenable:' + tag() + ':' + v);\n"
            "  })();\n"
            "  const throwingThenable = {\n"
            "    then() { out.push('throw-thenable:' + tag()); throw new Error('t-boom'); }\n"
            "  };\n"
            "  Promise.resolve(throwingThenable).catch(e => {\n"
            "    out.push('catch-throw-thenable:' + tag() + ':' + e.message);\n"
            "  });\n"
            "});\n"
            // 4. Uncontexted reaction must NOT inherit outer slot and enterWith inside must NOT leak out
            "const unctxGate = defer();\n"
            "unctxGate.promise.then(() => {\n"
            "  out.push('unctx-before:' + tag());\n"
            "  __setCtx({ id: 'MUTATED-INSIDE' });\n"
            "  out.push('unctx-after:' + tag());\n"
            "});\n"
            // 5. Atomics.waitAsync propagation (if SharedArrayBuffer available)
            "let waitAsyncIa = null;\n"
            "if (typeof SharedArrayBuffer === 'function' && typeof Atomics === 'object' && Atomics.waitAsync) {\n"
            "  waitAsyncIa = new Int32Array(new SharedArrayBuffer(4));\n"
            "  __runWithCtx({ id: 'WAIT-ASYNC' }, () => {\n"
            "    const w = Atomics.waitAsync(waitAsyncIa, 0, 0);\n"
            "    w.value.then(v => { out.push('waitAsync:' + tag() + ':' + v); });\n"
            "  });\n"
            "}\n";

        JSRT_AC_CHECK(RunUtf8(script) == 0, "then/catch/thenable setup failed");

        JsValueRef outerSentinel = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK(RunUtf8("({ id: 'OUTER-SENTINEL' })", &outerSentinel) == 0, "create sentinel");
        JSRT_AC_CHECK_EC(JsAddRef(outerSentinel, nullptr));
        JSRT_AC_CHECK_EC(JsSetContinuationPreservedEmbedderData(outerSentinel));

        JSRT_AC_CHECK(DrainMicrotasks(&queue) == 0, "drain thenables failed");
        JSRT_AC_CHECK(RunUtf8("r1.reject(new Error('fail1')); baseGate.resolve(7); unctxGate.resolve();") == 0, "resolve step 1");
        JSRT_AC_CHECK(DrainMicrotasks(&queue) == 0, "drain step 1");
        JSRT_AC_CHECK(RunUtf8("r2.resolve('ok2'); finGate.resolve('ignored'); if (waitAsyncIa) Atomics.notify(waitAsyncIa, 0, 1);") == 0, "resolve step 2");
        JSRT_AC_CHECK(DrainMicrotasks(&queue) == 0, "drain step 2");

        // Verify outer sentinel remained untouched throughout all drains, throws, and enterWith mutations!
        JsValueRef cur = JS_INVALID_REFERENCE;
        bool eq = false;
        JSRT_AC_CHECK_EC(JsGetContinuationPreservedEmbedderData(&cur));
        JSRT_AC_CHECK_EC(JsStrictEquals(cur, outerSentinel, &eq));
        JSRT_AC_CHECK(eq, "outer sentinel must survive throwing reactions, thenables, and __setCtx inside reaction");

        JSRT_AC_CHECK(RunUtf8("var __out = out.join('|'); var __hasWaitAsync = waitAsyncIa !== null ? 'yes' : 'no';") == 0, "join out");
        std::string outStr;
        std::string hasWaitAsync;
        JSRT_AC_CHECK(GetGlobalString("__out", &outStr) == 0, "read __out");
        JSRT_AC_CHECK(GetGlobalString("__hasWaitAsync", &hasWaitAsync) == 0, "read __hasWaitAsync");

        JSRT_AC_CHECK(outStr.find("caught:TRY-CATCH:fail1") != std::string::npos, "missing caught:TRY-CATCH:fail1");
        JSRT_AC_CHECK(outStr.find("after-catch-await:TRY-CATCH:ok2") != std::string::npos, "missing after-catch-await:TRY-CATCH:ok2");
        JSRT_AC_CHECK(outStr.find("then1:CHAIN:7") != std::string::npos, "missing then1:CHAIN:7");
        JSRT_AC_CHECK(outStr.find("catch1:CHAIN:chain-err") != std::string::npos, "missing catch1:CHAIN:chain-err");
        JSRT_AC_CHECK(outStr.find("finally1:CHAIN") != std::string::npos, "missing finally1:CHAIN");
        JSRT_AC_CHECK(outStr.find("after-finally:CHAIN:recovered") != std::string::npos, "missing after-finally:CHAIN:recovered");
        JSRT_AC_CHECK(outStr.find("custom-thenable:THENABLE") != std::string::npos, "missing custom-thenable:THENABLE");
        JSRT_AC_CHECK(outStr.find("nested-thenable:THENABLE") != std::string::npos, "missing nested-thenable:THENABLE");
        JSRT_AC_CHECK(outStr.find("after-thenable:THENABLE:99") != std::string::npos, "missing after-thenable:THENABLE:99");
        JSRT_AC_CHECK(outStr.find("throw-thenable:THENABLE") != std::string::npos, "missing throw-thenable:THENABLE");
        JSRT_AC_CHECK(outStr.find("catch-throw-thenable:THENABLE:t-boom") != std::string::npos, "missing catch-throw-thenable:THENABLE:t-boom");
        JSRT_AC_CHECK(outStr.find("unctx-before:NONE") != std::string::npos, "uncontexted reaction leaked outer sentinel");
        JSRT_AC_CHECK(outStr.find("unctx-after:MUTATED-INSIDE") != std::string::npos, "missing unctx-after:MUTATED-INSIDE");
        if (hasWaitAsync == "yes")
        {
            JSRT_AC_CHECK(outStr.find("waitAsync:WAIT-ASYNC:ok") != std::string::npos, "missing waitAsync:WAIT-ASYNC:ok");
        }

        JSRT_AC_CHECK_EC(JsSetContinuationPreservedEmbedderData(JS_INVALID_REFERENCE));
        JSRT_AC_CHECK_EC(JsRelease(outerSentinel, nullptr));
        JSRT_AC_CHECK_EC(JsSetPromiseContinuationCallback(nullptr, nullptr));
        ClearMicrotasks(&queue);
        JSRT_AC_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
        JSRT_AC_CHECK_EC(JsDisposeRuntime(rt));
        return 0;
    }

    struct GcStoreTracker
    {
        unsigned int magic;
        int finalizeCount;
    };

    static void CHAKRA_CALLBACK GcStoreFinalizer(void* data)
    {
        GcStoreTracker* tracker = static_cast<GcStoreTracker*>(data);
        if (tracker == nullptr || tracker->magic != 0xC0FFEE42U)
        {
            abort();
        }
        tracker->finalizeCount++;
    }

    static void CHAKRA_CALLBACK NoopFinalizer(void*)
    {
    }

#if defined(__clang__) || defined(__GNUC__)
    __attribute__((noinline))
#endif
    static int CreateStoreAndAttachPendingReaction(
        GcStoreTracker* tracker,
        JsWeakRef* outWeakRef)
    {
        // Advance same SmallFinalizableHeapBlock bucket past page slot 0 so stale
        // stack slots cannot conservatively pin storeObj.
        for (int i = 0; i < 8; i++)
        {
            JsValueRef filler = JS_INVALID_REFERENCE;
            JSRT_AC_CHECK_EC(JsCreateExternalObject(nullptr, NoopFinalizer, &filler));
        }

        JsValueRef storeObj = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsCreateExternalObject(tracker, GcStoreFinalizer, &storeObj));
        JsPropertyIdRef tagPid = JS_INVALID_REFERENCE;
        JsValueRef tagVal = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsCreatePropertyId("tag", 3, &tagPid));
        JSRT_AC_CHECK_EC(JsCreateString("gc-alive-store", 14, &tagVal));
        JSRT_AC_CHECK_EC(JsSetProperty(storeObj, tagPid, tagVal, true));
        JSRT_AC_CHECK_EC(JsCreateWeakReference(storeObj, outWeakRef));

        // Put store ONLY into the continuation-preserved slot, register a pending
        // reaction that reads it, then immediately clear the ScriptContext slot!
        JSRT_AC_CHECK_EC(JsSetContinuationPreservedEmbedderData(storeObj));
        JSRT_AC_CHECK(RunUtf8(
            "__gcPromise.then(function() {\n"
            "  var c = __getCtx();\n"
            "  __gcObserved = (c && c.tag) ? c.tag : 'MISSING';\n"
            "});") == 0, "attach gc reaction failed");
        JSRT_AC_CHECK_EC(JsSetContinuationPreservedEmbedderData(JS_INVALID_REFERENCE));
        return 0;
    }

#if defined(__clang__) || defined(__GNUC__)
    __attribute__((noinline))
#endif
    static int CreateStoreInSlotOnly(
        GcStoreTracker* tracker,
        JsWeakRef* outWeakRef)
    {
        for (int i = 0; i < 8; i++)
        {
            JsValueRef filler = JS_INVALID_REFERENCE;
            JSRT_AC_CHECK_EC(JsCreateExternalObject(nullptr, NoopFinalizer, &filler));
        }
        JsValueRef storeObj = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsCreateExternalObject(tracker, GcStoreFinalizer, &storeObj));
        JSRT_AC_CHECK_EC(JsCreateWeakReference(storeObj, outWeakRef));
        JSRT_AC_CHECK_EC(JsSetContinuationPreservedEmbedderData(storeObj));
        return 0;
    }

#if defined(__clang__) || defined(__GNUC__)
    __attribute__((noinline))
#endif
    static int CreateStoreAndEnqueueThenable(
        GcStoreTracker* tracker,
        JsWeakRef* outWeakRef)
    {
        for (int i = 0; i < 8; i++)
        {
            JsValueRef filler = JS_INVALID_REFERENCE;
            JSRT_AC_CHECK_EC(JsCreateExternalObject(nullptr, NoopFinalizer, &filler));
        }
        JsValueRef storeObj = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsCreateExternalObject(tracker, GcStoreFinalizer, &storeObj));
        JsPropertyIdRef tagPid = JS_INVALID_REFERENCE;
        JsValueRef tagVal = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsCreatePropertyId("tag", 3, &tagPid));
        JSRT_AC_CHECK_EC(JsCreateString("gc-thenable-store", 17, &tagVal));
        JSRT_AC_CHECK_EC(JsSetProperty(storeObj, tagPid, tagVal, true));
        JSRT_AC_CHECK_EC(JsCreateWeakReference(storeObj, outWeakRef));

        JSRT_AC_CHECK_EC(JsSetContinuationPreservedEmbedderData(storeObj));
        JSRT_AC_CHECK(RunUtf8(
            "Promise.resolve({\n"
            "  then: function(res) {\n"
            "    var c = __getCtx();\n"
            "    __gcThenableObserved = (c && c.tag) ? c.tag : 'MISSING';\n"
            "    res(1);\n"
            "  }\n"
            "});") == 0, "enqueue gc thenable failed");
        JSRT_AC_CHECK_EC(JsSetContinuationPreservedEmbedderData(JS_INVALID_REFERENCE));
        return 0;
    }

    static int TestGcRetentionAndNoLeakStressImpl()
    {
        // Declare trackers BEFORE CleanupGuard so ~CleanupGuard disposes rt
        // (and runs any pending GcStoreFinalizers) BEFORE trackers leave scope
        // even on early failure returns!
        GcStoreTracker reactionTracker = { 0xC0FFEE42U, 0 };
        GcStoreTracker slotTracker = { 0xC0FFEE42U, 0 };
        GcStoreTracker thenableTracker = { 0xC0FFEE42U, 0 };

        struct GcRuntimeGuard
        {
            JsRuntimeHandle rt = JS_INVALID_RUNTIME_HANDLE;
            MicrotaskQueue queue;
            bool hasContext = false;
            bool hasCallback = false;
            ~GcRuntimeGuard()
            {
                if (hasCallback && hasContext)
                {
                    (void)JsSetPromiseContinuationCallback(nullptr, nullptr);
                }
                if (hasContext)
                {
                    ClearMicrotasks(&queue);
                    (void)JsSetCurrentContext(JS_INVALID_REFERENCE);
                }
                if (rt != JS_INVALID_RUNTIME_HANDLE)
                {
                    (void)JsDisposeRuntime(rt);
                }
            }
        } guard;

        JsContextRef ctx = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &guard.rt));
        JsRuntimeHandle rt = guard.rt;
        JSRT_AC_CHECK_EC(JsCreateContext(rt, &ctx));
        JSRT_AC_CHECK_EC(JsSetCurrentContext(ctx));
        guard.hasContext = true;

        JSRT_AC_CHECK_EC(JsSetPromiseContinuationCallback(EnqueueMicrotask, &guard.queue));
        guard.hasCallback = true;
        JSRT_AC_CHECK(InstallAsyncContextHelpers() == 0, "InstallAsyncContextHelpers failed");

        // Part A: Pending reaction solely roots the store object across multiple GCs,
        // and releases it cleanly after settlement + drain.
        JSRT_AC_CHECK(RunUtf8(
            "var __gcResolve;\n"
            "var __gcPromise = new Promise(function(r) { __gcResolve = r; });\n"
            "var __gcObserved = 'UNSET';") == 0, "gc promise setup failed");

        JsWeakRef reactionWeak = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK(CreateStoreAndAttachPendingReaction(&reactionTracker, &reactionWeak) == 0,
            "CreateStoreAndAttachPendingReaction failed");

        ScrubStack();
        for (int i = 0; i < 5; i++)
        {
            JSRT_AC_CHECK_EC(JsCollectGarbage(rt));
        }

        // Must still be alive while promise is pending!
        JsValueRef weakVal = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsGetWeakReferenceValue(reactionWeak, &weakVal));
        JSRT_AC_CHECK(weakVal != JS_INVALID_REFERENCE, "store must remain alive via pending reaction");
        JSRT_AC_CHECK(reactionTracker.finalizeCount == 0, "store must not finalize while reaction is pending");
        weakVal = JS_INVALID_REFERENCE;

        // Settle the promise (moves reaction into queued task) and GC again BEFORE draining!
        JSRT_AC_CHECK(RunUtf8("__gcResolve(1); __gcPromise = null; __gcResolve = null;") == 0, "settle gc promise");
        ScrubStack();
        for (int i = 0; i < 5; i++)
        {
            JSRT_AC_CHECK_EC(JsCollectGarbage(rt));
        }
        JSRT_AC_CHECK_EC(JsGetWeakReferenceValue(reactionWeak, &weakVal));
        JSRT_AC_CHECK(weakVal != JS_INVALID_REFERENCE, "store must remain alive via queued reaction task");
        JSRT_AC_CHECK(reactionTracker.finalizeCount == 0, "store must not finalize while reaction task is queued");
        weakVal = JS_INVALID_REFERENCE;

        // Drain microtask and verify the live store was restored!
        JSRT_AC_CHECK(DrainMicrotasks(&guard.queue) == 0, "drain gc reaction failed");
        std::string observed;
        JSRT_AC_CHECK(GetGlobalString("__gcObserved", &observed) == 0, "read __gcObserved");
        JSRT_AC_CHECK(observed == "gc-alive-store", "reaction did not observe live store after GC");

        // Now nothing roots storeObj -> must be collected on subsequent GC!
        ScrubStack();
        for (int i = 0; i < 5; i++)
        {
            JSRT_AC_CHECK_EC(JsCollectGarbage(rt));
        }
        JSRT_AC_CHECK_EC(JsGetWeakReferenceValue(reactionWeak, &weakVal));
        JSRT_AC_CHECK(weakVal == JS_INVALID_REFERENCE, "store leaked after reaction settled and drained");
        JSRT_AC_CHECK(reactionTracker.finalizeCount == 1, "store finalizer must run exactly once after drain");

        // Part B: ThreadContext slot itself roots an otherwise-unreferenced object across GC,
        // and releases it once cleared.
        JsWeakRef slotWeak = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK(CreateStoreInSlotOnly(&slotTracker, &slotWeak) == 0, "CreateStoreInSlotOnly failed");
        ScrubStack();
        for (int i = 0; i < 5; i++)
        {
            JSRT_AC_CHECK_EC(JsCollectGarbage(rt));
        }
        JSRT_AC_CHECK_EC(JsGetWeakReferenceValue(slotWeak, &weakVal));
        JSRT_AC_CHECK(weakVal != JS_INVALID_REFERENCE, "CPED slot must keep store alive across GC");
        JSRT_AC_CHECK(slotTracker.finalizeCount == 0, "slot store must not finalize while stored");
        weakVal = JS_INVALID_REFERENCE;

        JSRT_AC_CHECK_EC(JsSetContinuationPreservedEmbedderData(JS_INVALID_REFERENCE));
        ScrubStack();
        for (int i = 0; i < 5; i++)
        {
            JSRT_AC_CHECK_EC(JsCollectGarbage(rt));
        }
        JSRT_AC_CHECK_EC(JsGetWeakReferenceValue(slotWeak, &weakVal));
        JSRT_AC_CHECK(weakVal == JS_INVALID_REFERENCE, "cleared CPED slot must not leak store");
        JSRT_AC_CHECK(slotTracker.finalizeCount == 1, "cleared slot store must finalize once");

        // Part C: Pending ResolveThenableTaskFunction solely roots its captured store across GC,
        // and releases it after running.
        JSRT_AC_CHECK(RunUtf8("var __gcThenableObserved = 'UNSET';") == 0, "init __gcThenableObserved");
        JsWeakRef thenableWeak = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK(CreateStoreAndEnqueueThenable(&thenableTracker, &thenableWeak) == 0,
            "CreateStoreAndEnqueueThenable failed");
        ScrubStack();
        for (int i = 0; i < 5; i++)
        {
            JSRT_AC_CHECK_EC(JsCollectGarbage(rt));
        }
        JSRT_AC_CHECK_EC(JsGetWeakReferenceValue(thenableWeak, &weakVal));
        JSRT_AC_CHECK(weakVal != JS_INVALID_REFERENCE, "queued thenable task must keep store alive across GC");
        JSRT_AC_CHECK(thenableTracker.finalizeCount == 0, "thenable store must not finalize before task runs");
        weakVal = JS_INVALID_REFERENCE;

        JSRT_AC_CHECK(DrainMicrotasks(&guard.queue) == 0, "drain gc thenable failed");
        std::string thenableObserved;
        JSRT_AC_CHECK(GetGlobalString("__gcThenableObserved", &thenableObserved) == 0, "read __gcThenableObserved");
        JSRT_AC_CHECK(thenableObserved == "gc-thenable-store", "thenable did not observe live store after GC");

        ScrubStack();
        for (int i = 0; i < 5; i++)
        {
            JSRT_AC_CHECK_EC(JsCollectGarbage(rt));
        }
        JSRT_AC_CHECK_EC(JsGetWeakReferenceValue(thenableWeak, &weakVal));
        JSRT_AC_CHECK(weakVal == JS_INVALID_REFERENCE, "thenable store leaked after task drained");
        JSRT_AC_CHECK(thenableTracker.finalizeCount == 1, "thenable store must finalize once after drain");
        return 0;
    }

    static int TestGcRetentionAndNoLeakStress()
    {
        // Run on a fresh std::thread with zero dyld startup frames above the stack
        // so conservative stack scanning cannot falsely pin newly mapped Recycler pages.
        int result = 1;
        std::thread worker([&result]() {
            result = TestGcRetentionAndNoLeakStressImpl();
        });
        worker.join();
        return result;
    }

    struct HookEvent
    {
        JsPromiseHookType type;
        JsValueRef promise;
        JsValueRef parentPromise;
        JsPromiseState observedState;
        bool stateQueryOk;
    };

    struct HookLog
    {
        unsigned int magic;
        std::vector<HookEvent> events;
        bool testReentrancy;
        int reentrantCalls;
    };

    static void CHAKRA_CALLBACK OnPromiseHook(
        JsPromiseHookType type,
        JsValueRef promise,
        JsValueRef parentPromise,
        void* callbackState)
    {
        HookLog* log = static_cast<HookLog*>(callbackState);
        if (log == nullptr || log->magic != 0xB16B00B5U)
        {
            abort();
        }
        HookEvent ev;
        ev.type = type;
        ev.promise = promise;
        ev.parentPromise = parentPromise;
        ev.observedState = JsPromiseStatePending;
        ev.stateQueryOk = (JsGetPromiseState(promise, &ev.observedState) == JsNoError);

        if (promise != JS_INVALID_REFERENCE)
        {
            if (JsAddRef(promise, nullptr) != JsNoError)
            {
                abort();
            }
        }
        if (parentPromise != JS_INVALID_REFERENCE)
        {
            if (JsAddRef(parentPromise, nullptr) != JsNoError)
            {
                abort();
            }
        }
        log->events.push_back(ev);

        if (log->testReentrancy && type == JsPromiseHookInit)
        {
            log->reentrantCalls++;
            // Reentrant promise creation + unhandled exception inside hook must neither
            // recurse infinitely nor corrupt outer execution.
            JsValueRef innerP = JS_INVALID_REFERENCE;
            JsValueRef innerRes = JS_INVALID_REFERENCE;
            JsValueRef innerRej = JS_INVALID_REFERENCE;
            (void)JsCreatePromise(&innerP, &innerRes, &innerRej);

            JsValueRef fname = JS_INVALID_REFERENCE;
            JsValueRef src = JS_INVALID_REFERENCE;
            if (JsCreateString("hook-inner.js", 13, &fname) == JsNoError &&
                JsCreateString("throw new Error('hook-inner-boom');", 35, &src) == JsNoError)
            {
                JsValueRef unused = JS_INVALID_REFERENCE;
                // Deliberately ignore JsErrorScriptException to test engine exception save/restore!
                (void)JsRun(src, JS_SOURCE_CONTEXT_NONE, fname, JsParseScriptAttributeNone, &unused);
            }
        }
    }

    static void ReleaseHookLog(HookLog* log)
    {
        for (size_t i = 0; i < log->events.size(); i++)
        {
            if (log->events[i].promise != JS_INVALID_REFERENCE)
            {
                JsRelease(log->events[i].promise, nullptr);
            }
            if (log->events[i].parentPromise != JS_INVALID_REFERENCE)
            {
                JsRelease(log->events[i].parentPromise, nullptr);
            }
        }
        log->events.clear();
    }

    static bool SameJsVal(JsValueRef a, JsValueRef b)
    {
        if (a == JS_INVALID_REFERENCE || b == JS_INVALID_REFERENCE)
        {
            return a == b;
        }
        bool eq = false;
        return JsStrictEquals(a, b, &eq) == JsNoError && eq;
    }

    static int TestPromiseHookLifecycle()
    {
        JsRuntimeHandle rt = JS_INVALID_RUNTIME_HANDLE;
        JsContextRef ctx = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt));
        JSRT_AC_CHECK_EC(JsCreateContext(rt, &ctx));
        JSRT_AC_CHECK_EC(JsSetCurrentContext(ctx));

        MicrotaskQueue queue;
        JSRT_AC_CHECK_EC(JsSetPromiseContinuationCallback(EnqueueMicrotask, &queue));

        HookLog log;
        log.magic = 0xB16B00B5U;
        log.testReentrancy = false;
        log.reentrantCalls = 0;

        JSRT_AC_CHECK_EC(JsSetPromiseHook(OnPromiseHook, &log));

        // 1. Exact Init (with parent chaining) -> Resolve (once!) -> Before -> Resolve -> After.
        const char* chainScript =
            "var __r1;\n"
            "var __p1 = new Promise(function(res) { __r1 = res; });\n"
            "var __p2 = __p1.then(function(v) { return v + 1; });\n"
            "var __p3 = __p2.then(function(v) { return v * 2; });\n"
            "__r1(10);\n"
            "__r1(999);\n"; // second resolve must NOT fire Resolve hook again
        JSRT_AC_CHECK(RunUtf8(chainScript) == 0, "chainScript failed");
        JSRT_AC_CHECK(DrainMicrotasks(&queue) == 0, "chain drain failed");

        JsValueRef global = JS_INVALID_REFERENCE;
        JsPropertyIdRef pid1 = JS_INVALID_REFERENCE, pid2 = JS_INVALID_REFERENCE, pid3 = JS_INVALID_REFERENCE;
        JsValueRef p1 = JS_INVALID_REFERENCE, p2 = JS_INVALID_REFERENCE, p3 = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsGetGlobalObject(&global));
        JSRT_AC_CHECK_EC(JsCreatePropertyId("__p1", 4, &pid1));
        JSRT_AC_CHECK_EC(JsCreatePropertyId("__p2", 4, &pid2));
        JSRT_AC_CHECK_EC(JsCreatePropertyId("__p3", 4, &pid3));
        JSRT_AC_CHECK_EC(JsGetProperty(global, pid1, &p1));
        JSRT_AC_CHECK_EC(JsGetProperty(global, pid2, &p2));
        JSRT_AC_CHECK_EC(JsGetProperty(global, pid3, &p3));

        // Expected exact 10 events:
        // 0: Init(p1, NULL)
        // 1: Init(p2, p1)
        // 2: Init(p3, p2)
        // 3: Resolve(p1, NULL) [fulfilled]
        // 4: Before(p2, NULL)
        // 5: Resolve(p2, NULL) [fulfilled]
        // 6: After(p2, NULL)
        // 7: Before(p3, NULL)
        // 8: Resolve(p3, NULL) [fulfilled]
        // 9: After(p3, NULL)
        JSRT_AC_CHECK(log.events.size() == 10, "expected exactly 10 lifecycle events for p1->p2->p3");
        for (size_t i = 0; i < log.events.size(); i++)
        {
            JSRT_AC_CHECK(log.events[i].stateQueryOk, "JsGetPromiseState inside hook must succeed");
        }
        JSRT_AC_CHECK(log.events[0].type == JsPromiseHookInit && SameJsVal(log.events[0].promise, p1) && log.events[0].parentPromise == JS_INVALID_REFERENCE && log.events[0].observedState == JsPromiseStatePending, "event 0 Init(p1, NULL)");
        JSRT_AC_CHECK(log.events[1].type == JsPromiseHookInit && SameJsVal(log.events[1].promise, p2) && SameJsVal(log.events[1].parentPromise, p1) && log.events[1].observedState == JsPromiseStatePending, "event 1 Init(p2, p1)");
        JSRT_AC_CHECK(log.events[2].type == JsPromiseHookInit && SameJsVal(log.events[2].promise, p3) && SameJsVal(log.events[2].parentPromise, p2) && log.events[2].observedState == JsPromiseStatePending, "event 2 Init(p3, p2)");
        JSRT_AC_CHECK(log.events[3].type == JsPromiseHookResolve && SameJsVal(log.events[3].promise, p1) && log.events[3].parentPromise == JS_INVALID_REFERENCE && log.events[3].observedState == JsPromiseStateFulfilled, "event 3 Resolve(p1)");
        JSRT_AC_CHECK(log.events[4].type == JsPromiseHookBefore && SameJsVal(log.events[4].promise, p2) && log.events[4].parentPromise == JS_INVALID_REFERENCE, "event 4 Before(p2)");
        JSRT_AC_CHECK(log.events[5].type == JsPromiseHookResolve && SameJsVal(log.events[5].promise, p2) && log.events[5].observedState == JsPromiseStateFulfilled, "event 5 Resolve(p2)");
        JSRT_AC_CHECK(log.events[6].type == JsPromiseHookAfter && SameJsVal(log.events[6].promise, p2), "event 6 After(p2)");
        JSRT_AC_CHECK(log.events[7].type == JsPromiseHookBefore && SameJsVal(log.events[7].promise, p3), "event 7 Before(p3)");
        JSRT_AC_CHECK(log.events[8].type == JsPromiseHookResolve && SameJsVal(log.events[8].promise, p3) && log.events[8].observedState == JsPromiseStateFulfilled, "event 8 Resolve(p3)");
        JSRT_AC_CHECK(log.events[9].type == JsPromiseHookAfter && SameJsVal(log.events[9].promise, p3), "event 9 After(p3)");

        ReleaseHookLog(&log);

        // 2. Throwing reaction MUST still fire Resolve (rejected) and After!
        const char* throwScript =
            "var __pThrow = __p1.then(function() { throw new Error('reaction-boom'); });\n"
            "var __pCaught = __pThrow.catch(function(e) { return e.message; });\n";
        JSRT_AC_CHECK(RunUtf8(throwScript) == 0, "throwScript failed");
        JSRT_AC_CHECK(DrainMicrotasks(&queue) == 0, "throw drain failed");

        JsPropertyIdRef pidThrow = JS_INVALID_REFERENCE, pidCaught = JS_INVALID_REFERENCE;
        JsValueRef pThrow = JS_INVALID_REFERENCE, pCaught = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsCreatePropertyId("__pThrow", 8, &pidThrow));
        JSRT_AC_CHECK_EC(JsCreatePropertyId("__pCaught", 9, &pidCaught));
        JSRT_AC_CHECK_EC(JsGetProperty(global, pidThrow, &pThrow));
        JSRT_AC_CHECK_EC(JsGetProperty(global, pidCaught, &pCaught));

        // 0: Init(pThrow, p1)
        // 1: Init(pCaught, pThrow)
        // 2: Before(pThrow)
        // 3: Resolve(pThrow) [rejected]
        // 4: After(pThrow)
        // 5: Before(pCaught)
        // 6: Resolve(pCaught) [fulfilled]
        // 7: After(pCaught)
        JSRT_AC_CHECK(log.events.size() == 8, "expected 8 events for throwing reaction + catch");
        JSRT_AC_CHECK(log.events[0].type == JsPromiseHookInit && SameJsVal(log.events[0].promise, pThrow) && SameJsVal(log.events[0].parentPromise, p1), "throw event 0 Init(pThrow, p1)");
        JSRT_AC_CHECK(log.events[1].type == JsPromiseHookInit && SameJsVal(log.events[1].promise, pCaught) && SameJsVal(log.events[1].parentPromise, pThrow), "throw event 1 Init(pCaught, pThrow)");
        JSRT_AC_CHECK(log.events[2].type == JsPromiseHookBefore && SameJsVal(log.events[2].promise, pThrow), "throw event 2 Before(pThrow)");
        JSRT_AC_CHECK(log.events[3].type == JsPromiseHookResolve && SameJsVal(log.events[3].promise, pThrow) && log.events[3].observedState == JsPromiseStateRejected, "throw event 3 Resolve(pThrow) rejected");
        JSRT_AC_CHECK(log.events[4].type == JsPromiseHookAfter && SameJsVal(log.events[4].promise, pThrow), "throw event 4 After(pThrow) even on throw");
        JSRT_AC_CHECK(log.events[5].type == JsPromiseHookBefore && SameJsVal(log.events[5].promise, pCaught), "throw event 5 Before(pCaught)");
        JSRT_AC_CHECK(log.events[6].type == JsPromiseHookResolve && SameJsVal(log.events[6].promise, pCaught) && log.events[6].observedState == JsPromiseStateFulfilled, "throw event 6 Resolve(pCaught)");
        JSRT_AC_CHECK(log.events[7].type == JsPromiseHookAfter && SameJsVal(log.events[7].promise, pCaught), "throw event 7 After(pCaught)");

        ReleaseHookLog(&log);

        // 3. Async/await balanced Before/After and parent chaining.
        JSRT_AC_CHECK(RunUtf8(
            "var __asyncGateResolve;\n"
            "var __asyncGate = new Promise(function(r) { __asyncGateResolve = r; });\n"
            "async function __af() { return (await __asyncGate) + 5; }\n"
            "var __afRes = __af();\n"
            "__asyncGateResolve(37);\n") == 0, "async hook script failed");
        JSRT_AC_CHECK(DrainMicrotasks(&queue) == 0, "async hook drain failed");

        int beforeCount = 0;
        int afterCount = 0;
        int depth = 0;
        bool sawParent = false;
        for (size_t i = 0; i < log.events.size(); i++)
        {
            if (log.events[i].type == JsPromiseHookInit && log.events[i].parentPromise != JS_INVALID_REFERENCE)
            {
                sawParent = true;
            }
            else if (log.events[i].type == JsPromiseHookBefore)
            {
                beforeCount++;
                depth++;
            }
            else if (log.events[i].type == JsPromiseHookAfter)
            {
                afterCount++;
                depth--;
                JSRT_AC_CHECK(depth >= 0, "After without matching Before");
            }
        }
        JSRT_AC_CHECK(beforeCount > 0 && beforeCount == afterCount && depth == 0, "Before/After must be strictly paired in async/await");
        JSRT_AC_CHECK(sawParent, "await internal promise must report parentPromise in Init");

        ReleaseHookLog(&log);

        // 4. Reentrant hook creating a promise and throwing an unhandled exception inside the hook.
        log.testReentrancy = true;
        JsValueRef reentResult = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK(RunUtf8("var __rp = Promise.resolve(123); __rp;", &reentResult) == 0,
            "outer script must succeed despite reentrant promise & exception in hook");
        JSRT_AC_CHECK(log.reentrantCalls == 1, "reentrant Init inside hook must be suppressed (called once)");
        bool hasEx = false;
        JSRT_AC_CHECK_EC(JsHasException(&hasEx));
        JSRT_AC_CHECK(!hasEx, "exception thrown inside hook must not leak to outer script");
        log.testReentrancy = false;

        ReleaseHookLog(&log);

        // 5. Promise subclass allocating helper promise before super(executor) must NOT steal parentPromise.
        const char* subClassScript =
            "class SubPromise extends Promise {\n"
            "  constructor(executor) {\n"
            "    globalThis.__subHelper = new Promise(function() {});\n"
            "    super(executor);\n"
            "  }\n"
            "}\n"
            "var __subP1 = new SubPromise(function(r) { r(7); });\n"
            "var __subP2 = __subP1.then(function(v) { return v + 1; });\n";
        JSRT_AC_CHECK(RunUtf8(subClassScript) == 0, "subClassScript failed");
        JSRT_AC_CHECK(DrainMicrotasks(&queue) == 0, "subClass drain failed");
        {
            JsPropertyIdRef pidSub1 = JS_INVALID_REFERENCE, pidSub2 = JS_INVALID_REFERENCE, pidHelper = JS_INVALID_REFERENCE;
            JsValueRef sub1 = JS_INVALID_REFERENCE, sub2 = JS_INVALID_REFERENCE, helper = JS_INVALID_REFERENCE;
            JSRT_AC_CHECK_EC(JsCreatePropertyId("__subP1", 7, &pidSub1));
            JSRT_AC_CHECK_EC(JsCreatePropertyId("__subP2", 7, &pidSub2));
            JSRT_AC_CHECK_EC(JsCreatePropertyId("__subHelper", 11, &pidHelper));
            JSRT_AC_CHECK_EC(JsGetProperty(global, pidSub1, &sub1));
            JSRT_AC_CHECK_EC(JsGetProperty(global, pidSub2, &sub2));
            JSRT_AC_CHECK_EC(JsGetProperty(global, pidHelper, &helper));

            bool sawSub2InitWithSub1 = false;
            bool helperStoleParent = false;
            for (size_t i = 0; i < log.events.size(); i++)
            {
                if (log.events[i].type == JsPromiseHookInit)
                {
                    if (SameJsVal(log.events[i].promise, sub2) && SameJsVal(log.events[i].parentPromise, sub1))
                    {
                        sawSub2InitWithSub1 = true;
                    }
                    if (SameJsVal(log.events[i].promise, helper) && log.events[i].parentPromise != JS_INVALID_REFERENCE)
                    {
                        helperStoleParent = true;
                    }
                }
            }
            JSRT_AC_CHECK(sawSub2InitWithSub1, "subclass chained promise Init must report parentPromise == __subP1");
            JSRT_AC_CHECK(!helperStoleParent, "helper promise allocated before super() must NOT steal parentPromise");
        }
        ReleaseHookLog(&log);

        // 6. Clean unhook with JsSetPromiseHook(NULL, NULL) produces zero subsequent events.
        JSRT_AC_CHECK_EC(JsSetPromiseHook(nullptr, nullptr));
        JSRT_AC_CHECK(RunUtf8("Promise.resolve(1).then(function(x) { return x + 1; });") == 0, "post-unhook script failed");
        JSRT_AC_CHECK(DrainMicrotasks(&queue) == 0, "post-unhook drain failed");
        JSRT_AC_CHECK(log.events.empty(), "unhooked context must emit zero promise hook events");

        JSRT_AC_CHECK_EC(JsSetPromiseContinuationCallback(nullptr, nullptr));
        ClearMicrotasks(&queue);
        JSRT_AC_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
        JSRT_AC_CHECK_EC(JsDisposeRuntime(rt));
        return 0;
    }

    static int TestPromiseStateAndResultInspection()
    {
        JsRuntimeHandle rt = JS_INVALID_RUNTIME_HANDLE;
        JsContextRef ctx = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt));
        JSRT_AC_CHECK_EC(JsCreateContext(rt, &ctx));
        JSRT_AC_CHECK_EC(JsSetCurrentContext(ctx));

        JsValueRef undef = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsGetUndefinedValue(&undef));

        // 1. Pending -> Fulfilled with integer 42.
        JsValueRef p = JS_INVALID_REFERENCE, res = JS_INVALID_REFERENCE, rej = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsCreatePromise(&p, &res, &rej));

        JsPromiseState state = JsPromiseStateFulfilled;
        JsValueRef result = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsGetPromiseState(p, &state));
        JSRT_AC_CHECK(state == JsPromiseStatePending, "fresh promise must be JsPromiseStatePending");
        JSRT_AC_CHECK(JsGetPromiseResult(p, &result) == JsErrorPromisePending,
            "pending promise result must return JsErrorPromisePending");
        JSRT_AC_CHECK(result == JS_INVALID_REFERENCE, "pending result out-param must be JS_INVALID_REFERENCE");

        JsValueRef fortyTwo = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsIntToNumber(42, &fortyTwo));
        JsValueRef callArgs[2] = { undef, fortyTwo };
        JsValueRef unused = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsCallFunction(res, callArgs, 2, &unused));

        JSRT_AC_CHECK_EC(JsGetPromiseState(p, &state));
        JSRT_AC_CHECK(state == JsPromiseStateFulfilled, "resolved promise must be JsPromiseStateFulfilled");
        JSRT_AC_CHECK_EC(JsGetPromiseResult(p, &result));
        int intVal = 0;
        JSRT_AC_CHECK_EC(JsNumberToInt(result, &intVal));
        JSRT_AC_CHECK(intVal == 42, "fulfilled result must equal 42");

        // 2. Fulfilled with undefined (result must still be JsNoError + undefined).
        JsValueRef pUndef = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK(RunUtf8("Promise.resolve(undefined);", &pUndef) == 0, "Promise.resolve(undefined)");
        JSRT_AC_CHECK_EC(JsGetPromiseState(pUndef, &state));
        JSRT_AC_CHECK(state == JsPromiseStateFulfilled, "Promise.resolve(undefined) must be fulfilled");
        JSRT_AC_CHECK_EC(JsGetPromiseResult(pUndef, &result));
        JSRT_AC_CHECK(SameJsVal(result, undef), "fulfilled undefined result must equal undefined");

        // 3. Pending -> Rejected with string reason, and rejected with undefined.
        JsValueRef pRej = JS_INVALID_REFERENCE, res2 = JS_INVALID_REFERENCE, rej2 = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsCreatePromise(&pRej, &res2, &rej2));
        JsValueRef reasonStr = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsCreateString("bad-input", 9, &reasonStr));
        JsValueRef rejArgs[2] = { undef, reasonStr };
        JSRT_AC_CHECK_EC(JsCallFunction(rej2, rejArgs, 2, &unused));

        JSRT_AC_CHECK_EC(JsGetPromiseState(pRej, &state));
        JSRT_AC_CHECK(state == JsPromiseStateRejected, "rejected promise must be JsPromiseStateRejected");
        JSRT_AC_CHECK_EC(JsGetPromiseResult(pRej, &result));
        std::string reasonOut;
        JSRT_AC_CHECK(CopyJsString(result, &reasonOut) == 0, "copy rejection reason");
        JSRT_AC_CHECK(reasonOut == "bad-input", "rejection reason must be 'bad-input'");

        JsValueRef pRejUndef = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK(RunUtf8("Promise.reject(undefined);", &pRejUndef) == 0, "Promise.reject(undefined)");
        JSRT_AC_CHECK_EC(JsGetPromiseState(pRejUndef, &state));
        JSRT_AC_CHECK(state == JsPromiseStateRejected, "Promise.reject(undefined) must be rejected");
        JSRT_AC_CHECK_EC(JsGetPromiseResult(pRejUndef, &result));
        JSRT_AC_CHECK(SameJsVal(result, undef), "rejected undefined result must equal undefined");

        // 4. Non-promise & invalid arguments.
        JsValueRef plainObj = JS_INVALID_REFERENCE;
        JsValueRef proxyToPromise = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsCreateObject(&plainObj));
        JSRT_AC_CHECK(RunUtf8("new Proxy(Promise.resolve(1), {});", &proxyToPromise) == 0, "proxy promise");

        JsValueRef nonPromises[] = { plainObj, fortyTwo, undef, proxyToPromise, JS_INVALID_REFERENCE };
        for (size_t i = 0; i < sizeof(nonPromises) / sizeof(nonPromises[0]); i++)
        {
            JSRT_AC_CHECK(JsGetPromiseState(nonPromises[i], &state) == JsErrorInvalidArgument,
                "JsGetPromiseState on non-promise must return JsErrorInvalidArgument");
            JSRT_AC_CHECK(JsGetPromiseResult(nonPromises[i], &result) == JsErrorInvalidArgument,
                "JsGetPromiseResult on non-promise must return JsErrorInvalidArgument");
        }

        JSRT_AC_CHECK(JsGetPromiseState(p, nullptr) == JsErrorNullArgument,
            "JsGetPromiseState(p, nullptr) must return JsErrorNullArgument");
        JSRT_AC_CHECK(JsGetPromiseResult(p, nullptr) == JsErrorNullArgument,
            "JsGetPromiseResult(p, nullptr) must return JsErrorNullArgument");

        JSRT_AC_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
        JSRT_AC_CHECK_EC(JsDisposeRuntime(rt));
        return 0;
    }

    static int TestCrossContextCpedAndPromiseHook()
    {
        JsRuntimeHandle rt = JS_INVALID_RUNTIME_HANDLE;
        JsContextRef ctxA = JS_INVALID_REFERENCE;
        JsContextRef ctxB = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt));
        JSRT_AC_CHECK_EC(JsCreateContext(rt, &ctxA));
        JSRT_AC_CHECK_EC(JsCreateContext(rt, &ctxB));

        MicrotaskQueue queue;
        HookLog logA;
        logA.magic = 0xB16B00B5U;
        logA.testReentrancy = false;
        logA.reentrantCalls = 0;
        HookLog logB;
        logB.magic = 0xB16B00B5U;
        logB.testReentrancy = false;
        logB.reentrantCalls = 0;

        // Setup ctxA: pending promise __pA and __resolveA
        JSRT_AC_CHECK_EC(JsSetCurrentContext(ctxA));
        JSRT_AC_CHECK_EC(JsSetPromiseContinuationCallback(EnqueueMicrotask, &queue));
        JSRT_AC_CHECK_EC(JsSetPromiseHook(OnPromiseHook, &logA));
        JSRT_AC_CHECK(RunUtf8(
            "var __resolveA;\n"
            "var __pA = new Promise(function(r) { __resolveA = r; });") == 0,
            "ctxA pending promise setup failed");
        JsValueRef globalA = JS_INVALID_REFERENCE;
        JsPropertyIdRef pidPA = JS_INVALID_REFERENCE;
        JsValueRef pA = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsGetGlobalObject(&globalA));
        JSRT_AC_CHECK_EC(JsCreatePropertyId("__pA", 4, &pidPA));
        JSRT_AC_CHECK_EC(JsGetProperty(globalA, pidPA, &pA));
        JSRT_AC_CHECK_EC(JsAddRef(pA, nullptr));

        // Setup ctxB: install helpers + promise hook, attach reaction to ctxA's pending __pA
        // with ctxB's Promise as species constructor and ctxB's CPED active!
        JSRT_AC_CHECK_EC(JsSetCurrentContext(ctxB));
        JSRT_AC_CHECK_EC(JsSetPromiseContinuationCallback(EnqueueMicrotask, &queue));
        JSRT_AC_CHECK_EC(JsSetPromiseHook(OnPromiseHook, &logB));
        JSRT_AC_CHECK(InstallAsyncContextHelpers() == 0, "ctxB InstallAsyncContextHelpers failed");

        JsValueRef globalB = JS_INVALID_REFERENCE;
        JsPropertyIdRef pidFromA = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsGetGlobalObject(&globalB));
        JSRT_AC_CHECK_EC(JsCreatePropertyId("__pFromA", 8, &pidFromA));
        JSRT_AC_CHECK_EC(JsSetProperty(globalB, pidFromA, pA, true));

        JSRT_AC_CHECK(RunUtf8(
            "var __obsB = 'UNSET';\n"
            "var __storeB = { tag: 'cross-ctx-cped-ok' };\n"
            "__pFromA.constructor = Promise;\n"
            "__setCtx(__storeB);\n"
            "var __childB = __pFromA.then(function(v) {\n"
            "  var c = __getCtx();\n"
            "  __obsB = (c && c.tag) ? (c.tag + ':' + v) : 'MISSING';\n"
            "  return v + 1;\n"
            "});\n"
            "__setCtx(undefined);\n") == 0,
            "ctxB cross-context then registration failed");

        JsPropertyIdRef pidChildB = JS_INVALID_REFERENCE;
        JsValueRef childB = JS_INVALID_REFERENCE;
        JSRT_AC_CHECK_EC(JsCreatePropertyId("__childB", 8, &pidChildB));
        JSRT_AC_CHECK_EC(JsGetProperty(globalB, pidChildB, &childB));
        JSRT_AC_CHECK_EC(JsAddRef(childB, nullptr));

        // Settle __pA in ctxA (where EntryReactionTaskFunction will run in ctxA) and drain!
        JSRT_AC_CHECK_EC(JsSetCurrentContext(ctxA));
        JSRT_AC_CHECK(RunUtf8("__resolveA(41);") == 0, "ctxA resolve failed");
        JSRT_AC_CHECK(DrainMicrotasks(&queue) == 0, "cross-context drain failed");

        // Verify ctxB callback observed ctxB's CPED and ctxB's hook received Init/Before/Resolve/After for childB!
        JSRT_AC_CHECK_EC(JsSetCurrentContext(ctxB));
        std::string obsB;
        JSRT_AC_CHECK(GetGlobalString("__obsB", &obsB) == 0, "read __obsB");
        JSRT_AC_CHECK(obsB == "cross-ctx-cped-ok:41", "cross-context reaction must preserve ctxB CPED");

        bool bSawInit = false, bSawBefore = false, bSawResolve = false, bSawAfter = false;
        for (size_t i = 0; i < logB.events.size(); i++)
        {
            if (SameJsVal(logB.events[i].promise, childB))
            {
                if (logB.events[i].type == JsPromiseHookInit && SameJsVal(logB.events[i].parentPromise, pA)) bSawInit = true;
                if (logB.events[i].type == JsPromiseHookBefore) bSawBefore = true;
                if (logB.events[i].type == JsPromiseHookResolve) bSawResolve = true;
                if (logB.events[i].type == JsPromiseHookAfter) bSawAfter = true;
            }
        }
        JSRT_AC_CHECK(bSawInit, "ctxB hook must receive Init(childB, pA)");
        JSRT_AC_CHECK(bSawBefore, "ctxB hook must receive Before(childB)");
        JSRT_AC_CHECK(bSawResolve, "ctxB hook must receive Resolve(childB)");
        JSRT_AC_CHECK(bSawAfter, "ctxB hook must receive After(childB)");

        // Verify ctxA's hook did NOT fire Before/After for ctxB's childB!
        for (size_t i = 0; i < logA.events.size(); i++)
        {
            if (SameJsVal(logA.events[i].promise, childB))
            {
                JSRT_AC_CHECK(logA.events[i].type != JsPromiseHookBefore && logA.events[i].type != JsPromiseHookAfter,
                    "ctxA hook must NOT fire Before/After for ctxB child promise");
            }
        }

        // Cleanup
        ReleaseHookLog(&logB);
        JSRT_AC_CHECK_EC(JsSetPromiseHook(nullptr, nullptr));
        JSRT_AC_CHECK_EC(JsSetPromiseContinuationCallback(nullptr, nullptr));
        JSRT_AC_CHECK_EC(JsRelease(childB, nullptr));

        JSRT_AC_CHECK_EC(JsSetCurrentContext(ctxA));
        ReleaseHookLog(&logA);
        JSRT_AC_CHECK_EC(JsSetPromiseHook(nullptr, nullptr));
        JSRT_AC_CHECK_EC(JsSetPromiseContinuationCallback(nullptr, nullptr));
        JSRT_AC_CHECK_EC(JsRelease(pA, nullptr));
        ClearMicrotasks(&queue);

        JSRT_AC_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
        JSRT_AC_CHECK_EC(JsDisposeRuntime(rt));
        return 0;
    }

    static int RunAll()
    {
        if (TestBasicSlotAndErrorPaths() != 0)
        {
            return 1;
        }
        if (TestAsyncLocalStorageDeepAwaitAndInterleaving() != 0)
        {
            return 1;
        }
        if (TestForAwaitAndAsyncGenerators() != 0)
        {
            return 1;
        }
        if (TestThenCatchFinallyRejectAndThenables() != 0)
        {
            return 1;
        }
        if (TestGcRetentionAndNoLeakStress() != 0)
        {
            return 1;
        }
        if (TestPromiseHookLifecycle() != 0)
        {
            return 1;
        }
        if (TestCrossContextCpedAndPromiseHook() != 0)
        {
            return 1;
        }
        if (TestPromiseStateAndResultInspection() != 0)
        {
            return 1;
        }
        return 0;
    }
}
