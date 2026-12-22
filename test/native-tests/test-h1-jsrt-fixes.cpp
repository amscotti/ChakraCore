//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Standalone native runner for Wave H1-A2 JsRT / ESM / Interrupt / SCA P0 bugfix tests
// and S4 JsRT hardening tests (J-P1-2 Dispose finalizers + BeforeCollect dedup, J-P1-8 module guards).

#include "jsrt_h1_fixes_tests.h"

namespace JsrtH1S4HardeningTests
{
    struct ReentrantFinalizeState
    {
        int callCount;
        bool ctxMatchedOnEntry;
        bool reentrantJsSucceeded;
        JsContextRef expectedCtx;
        JsContextRef switchToCtx;
        unsigned char bytes[32];
    };

    static void CHAKRA_CALLBACK ReentrantFinalizer(void* data)
    {
        ReentrantFinalizeState* st = static_cast<ReentrantFinalizeState*>(data);
        if (st == nullptr)
        {
            return;
        }
        st->callCount++;

        JsContextRef activeCtx = JS_INVALID_REFERENCE;
        if (JsGetCurrentContext(&activeCtx) == JsNoError && activeCtx == st->expectedCtx)
        {
            st->ctxMatchedOnEntry = true;
        }

        // Reenter JsRT from Dispose(): switch active context, allocate Recycler
        // objects, and execute JS, then intentionally leave switchToCtx current
        // so JsrtCallbackState must restore the caller's original context.
        if (st->switchToCtx != JS_INVALID_REFERENCE &&
            JsSetCurrentContext(st->switchToCtx) == JsNoError)
        {
            JsValueRef obj = JS_INVALID_REFERENCE;
            JsValueRef res = JS_INVALID_REFERENCE;
            if (JsCreateObject(&obj) == JsNoError &&
                JsrtH1FixesTests::EvalUtf8("40 + 2", "reentrant_dispose.js", &res) == 0)
            {
                int val = 0;
                if (JsNumberToInt(res, &val) == JsNoError && val == 42)
                {
                    st->reentrantJsSucceeded = true;
                }
            }
        }
    }

    struct InlineFinalizeHolder
    {
        ReentrantFinalizeState* target;
    };

    static void CHAKRA_CALLBACK InlineHolderFinalizer(void* slotData)
    {
        InlineFinalizeHolder* holder = static_cast<InlineFinalizeHolder*>(slotData);
        if (holder != nullptr)
        {
            ReentrantFinalizer(holder->target);
        }
    }

    struct TeardownCountState
    {
        int callCount;
        unsigned int magic;
        unsigned char bytes[16];
    };

    static void CHAKRA_CALLBACK TeardownCountFinalizer(void* data)
    {
        TeardownCountState* st = static_cast<TeardownCountState*>(data);
        if (st == nullptr || st->magic != 0x54454152u)
        {
            abort();
        }
        st->callCount++;
    }

    struct BeforeCollectState
    {
        int callCount;
        int orderTag;
    };

    static void CHAKRA_CALLBACK BeforeCollectCounterA(JsRef, void* state)
    {
        BeforeCollectState* st = static_cast<BeforeCollectState*>(state);
        if (st != nullptr)
        {
            st->callCount++;
        }
    }

    static void CHAKRA_CALLBACK BeforeCollectCounterB(JsRef, void* state)
    {
        BeforeCollectState* st = static_cast<BeforeCollectState*>(state);
        if (st != nullptr)
        {
            st->callCount++;
        }
    }

#if defined(__clang__) || defined(__GNUC__)
    __attribute__((noinline))
#endif
    static void ScrubTestStack()
    {
        volatile unsigned char buf[8192];
        for (size_t i = 0; i < sizeof(buf); i++)
        {
            buf[i] = 0;
        }
    }

    static int CollectUntilAllFinalized(
        JsRuntimeHandle rt,
        const int* const* counts,
        size_t numCounts,
        bool checkContext,
        JsContextRef expectedCtx,
        const char* label)
    {
        const int kMaxGcPasses = 16;
        for (int pass = 0; pass < kMaxGcPasses; pass++)
        {
            ScrubTestStack();
            JSRT_H1_CHECK_EC(JsCollectGarbage(rt));
            if (checkContext)
            {
                JsContextRef afterGcCtx = (expectedCtx == JS_INVALID_REFERENCE)
                    ? reinterpret_cast<JsContextRef>(1)
                    : JS_INVALID_REFERENCE;
                JSRT_H1_CHECK_EC(JsGetCurrentContext(&afterGcCtx));
                JSRT_H1_CHECK(afterGcCtx == expectedCtx,
                    "JsrtCallbackState must restore active context after Dispose finalizers");
            }

            bool allDone = true;
            for (size_t i = 0; i < numCounts; i++)
            {
                if (*counts[i] > 1)
                {
                    fprintf(stderr, "JSRT_H1 FAIL (%s:%d): %s duplicate finalizer (slot=%zu callCount=%d pass=%d)\n",
                        __FILE__, __LINE__, label, i, *counts[i], pass + 1);
                    return 1;
                }
                if (*counts[i] == 0)
                {
                    allDone = false;
                }
            }
            if (allDone)
            {
                return 0;
            }
        }

        for (size_t i = 0; i < numCounts; i++)
        {
            if (*counts[i] != 1)
            {
                fprintf(stderr, "JSRT_H1 FAIL (%s:%d): %s did not finalize exactly once after %d conservative GC passes (slot=%zu callCount=%d)\n",
                    __FILE__, __LINE__, label, kMaxGcPasses, i, *counts[i]);
                return 1;
            }
        }
        return 0;
    }

#define JSRT_H1_CHECK_COUNT_EQ(actual, expected, msg) \
    do { \
        int actual__ = (actual); \
        int expected__ = (expected); \
        if (actual__ != expected__) { \
            fprintf(stderr, "JSRT_H1 FAIL (%s:%d): %s (callCount=%d, expected=%d)\n", \
                __FILE__, __LINE__, (msg), actual__, expected__); \
            return 1; \
        } \
    } while (0)

#if defined(__clang__) || defined(__GNUC__)
    __attribute__((noinline))
#endif
    static JsErrorCode CreateUnrootedExternalObjectsForDispose(
        ReentrantFinalizeState* extObjState,
        ReentrantFinalizeState* inlineObjState,
        ReentrantFinalizeState* extAbState,
        ReentrantFinalizeState* detachedAbState)
    {
        for (int i = 0; i < 8; i++)
        {
            JsValueRef filler = JS_INVALID_REFERENCE;
            JsErrorCode ec = JsCreateObject(&filler);
            if (ec != JsNoError) return ec;
        }

        JsValueRef extObj = JS_INVALID_REFERENCE;
        JsErrorCode ec = JsCreateExternalObject(extObjState, ReentrantFinalizer, &extObj);
        if (ec != JsNoError) return ec;

        InlineFinalizeHolder inlineHolder = { inlineObjState };
        JsValueRef inlineObj = JS_INVALID_REFERENCE;
        ec = JsCreateTracedExternalObject(
            &inlineHolder,
            sizeof(inlineHolder),
            nullptr,
            InlineHolderFinalizer,
            JS_INVALID_REFERENCE,
            &inlineObj);
        if (ec != JsNoError) return ec;

        JsValueRef extAb = JS_INVALID_REFERENCE;
        ec = JsCreateExternalArrayBuffer(
            extAbState->bytes,
            static_cast<unsigned int>(sizeof(extAbState->bytes)),
            ReentrantFinalizer,
            extAbState,
            &extAb);
        if (ec != JsNoError) return ec;

        JsValueRef detachedAb = JS_INVALID_REFERENCE;
        ec = JsCreateExternalArrayBuffer(
            detachedAbState->bytes,
            static_cast<unsigned int>(sizeof(detachedAbState->bytes)),
            ReentrantFinalizer,
            detachedAbState,
            &detachedAb);
        if (ec != JsNoError) return ec;

        ec = JsDetachArrayBuffer(detachedAb);
        if (ec != JsNoError) return ec;

        extObj = JS_INVALID_REFERENCE;
        inlineObj = JS_INVALID_REFERENCE;
        extAb = JS_INVALID_REFERENCE;
        detachedAb = JS_INVALID_REFERENCE;
        return JsNoError;
    }

#if defined(__clang__) || defined(__GNUC__)
    __attribute__((noinline))
#endif
    static JsErrorCode RegisterDedupBeforeCollect(
        BeforeCollectState* stateA,
        BeforeCollectState* stateB,
        BeforeCollectState* stateC)
    {
        for (int i = 0; i < 8; i++)
        {
            JsValueRef filler = JS_INVALID_REFERENCE;
            JsErrorCode ec = JsCreateObject(&filler);
            if (ec != JsNoError) return ec;
        }

        JsValueRef obj = JS_INVALID_REFERENCE;
        JsErrorCode ec = JsCreateObject(&obj);
        if (ec != JsNoError) return ec;

        // Re-register identical (obj, cbA, stateA) 3 times -> must fire once.
        for (int i = 0; i < 3; i++)
        {
            ec = JsSetObjectBeforeCollectCallback(obj, stateA, BeforeCollectCounterA);
            if (ec != JsNoError) return ec;
        }
        // Distinct callbackState on the same object must be preserved.
        ec = JsSetObjectBeforeCollectCallback(obj, stateB, BeforeCollectCounterA);
        if (ec != JsNoError) return ec;
        // Distinct callback function on the same object & state must also be preserved.
        ec = JsSetObjectBeforeCollectCallback(obj, stateC, BeforeCollectCounterB);
        if (ec != JsNoError) return ec;

        return JsNoError;
    }

#if defined(__clang__) || defined(__GNUC__)
    __attribute__((noinline))
#endif
    static JsErrorCode RegisterUnregisterReregisterBeforeCollect(
        BeforeCollectState* stateA,
        BeforeCollectState* stateB)
    {
        for (int i = 0; i < 8; i++)
        {
            JsValueRef filler = JS_INVALID_REFERENCE;
            JsErrorCode ec = JsCreateObject(&filler);
            if (ec != JsNoError) return ec;
        }

        JsValueRef obj = JS_INVALID_REFERENCE;
        JsErrorCode ec = JsCreateObject(&obj);
        if (ec != JsNoError) return ec;

        // Register A twice, B twice, then unregister A, then re-register A twice.
        for (int i = 0; i < 2; i++)
        {
            ec = JsSetObjectBeforeCollectCallback(obj, stateA, BeforeCollectCounterA);
            if (ec != JsNoError) return ec;
            ec = JsSetObjectBeforeCollectCallback(obj, stateB, BeforeCollectCounterA);
            if (ec != JsNoError) return ec;
        }
        ec = JsSetObjectBeforeCollectCallback(obj, stateA, nullptr);
        if (ec != JsNoError) return ec;
        for (int i = 0; i < 2; i++)
        {
            ec = JsSetObjectBeforeCollectCallback(obj, stateA, BeforeCollectCounterA);
            if (ec != JsNoError) return ec;
        }
        return JsNoError;
    }

    static int TestDisposeFinalizerReentrancyAndCallbackState()
    {
        JsRuntimeHandle rt = JS_INVALID_RUNTIME_HANDLE;
        JsContextRef ctx1 = JS_INVALID_REFERENCE;
        JsContextRef ctx2 = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt));
        JSRT_H1_CHECK_EC(JsCreateContext(rt, &ctx1));
        JSRT_H1_CHECK_EC(JsCreateContext(rt, &ctx2));
        JSRT_H1_CHECK_EC(JsSetCurrentContext(ctx1));

        ReentrantFinalizeState extObjState = { 0, false, false, ctx1, ctx2, { 0 } };
        ReentrantFinalizeState inlineObjState = { 0, false, false, ctx1, ctx2, { 0 } };
        ReentrantFinalizeState extAbState = { 0, false, false, ctx1, ctx2, { 0 } };
        ReentrantFinalizeState detachedAbState = { 0, false, false, ctx1, ctx2, { 0 } };

        JSRT_H1_CHECK_EC(CreateUnrootedExternalObjectsForDispose(
            &extObjState, &inlineObjState, &extAbState, &detachedAbState));
        // Scrub directly from this frame so the dead callee frame (e.g.
        // CreateUnrootedExternalObjectsForDispose) is wiped with no gap.
        ScrubTestStack();
        const int* ctxCounts[] = {
            &extObjState.callCount,
            &inlineObjState.callCount,
            &extAbState.callCount,
            &detachedAbState.callCount
        };
        if (CollectUntilAllFinalized(rt, ctxCounts, 4, true, ctx1,
                "TestDisposeFinalizerReentrancyAndCallbackState(ctx1)") != 0)
        {
            (void)JsSetCurrentContext(JS_INVALID_REFERENCE);
            (void)JsDisposeRuntime(rt);
            return 1;
        }

        // Caller's active context ctx1 must be restored by JsrtCallbackState
        // even though every finalizer switched to ctx2 and returned without restoring.
        JsContextRef afterGcCtx = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsGetCurrentContext(&afterGcCtx));
        JSRT_H1_CHECK(afterGcCtx == ctx1, "JsrtCallbackState must restore ctx1 after Dispose finalizers");

        JSRT_H1_CHECK_COUNT_EQ(extObjState.callCount, 1, "external object finalizer must fire once");
        JSRT_H1_CHECK(extObjState.ctxMatchedOnEntry && extObjState.reentrantJsSucceeded,
            "external object Dispose must allow reentrant JS with ctx1 preserved");

        JSRT_H1_CHECK_COUNT_EQ(inlineObjState.callCount, 1, "inline external object finalizer must fire once");
        JSRT_H1_CHECK(inlineObjState.ctxMatchedOnEntry && inlineObjState.reentrantJsSucceeded,
            "inline external object Dispose must allow reentrant JS with ctx1 preserved");

        JSRT_H1_CHECK_COUNT_EQ(extAbState.callCount, 1, "external ArrayBuffer finalizer must fire once");
        JSRT_H1_CHECK(extAbState.ctxMatchedOnEntry && extAbState.reentrantJsSucceeded,
            "external ArrayBuffer Dispose must allow reentrant JS under JsrtCallbackState");

        JSRT_H1_CHECK_COUNT_EQ(detachedAbState.callCount, 1, "detached external ArrayBuffer finalizer must fire once");
        JSRT_H1_CHECK(detachedAbState.ctxMatchedOnEntry && detachedAbState.reentrantJsSucceeded,
            "detached external ArrayBuffer Dispose must allow reentrant JS under JsrtCallbackState");

        // Also test JsCollectGarbage with NO current context: finalizers still
        // run under JsrtCallbackState (switch to ctx2 inside callback, no crash).
        ReentrantFinalizeState noCtxObjState = { 0, false, false, JS_INVALID_REFERENCE, ctx2, { 0 } };
        ReentrantFinalizeState noCtxInlineState = { 0, false, false, JS_INVALID_REFERENCE, ctx2, { 0 } };
        ReentrantFinalizeState noCtxAbState = { 0, false, false, JS_INVALID_REFERENCE, ctx2, { 0 } };
        ReentrantFinalizeState noCtxDetachedAbState = { 0, false, false, JS_INVALID_REFERENCE, ctx2, { 0 } };
        JSRT_H1_CHECK_EC(CreateUnrootedExternalObjectsForDispose(
            &noCtxObjState, &noCtxInlineState, &noCtxAbState, &noCtxDetachedAbState));
        JSRT_H1_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
        ScrubTestStack();
        const int* noCtxCounts[] = {
            &noCtxObjState.callCount,
            &noCtxInlineState.callCount,
            &noCtxAbState.callCount,
            &noCtxDetachedAbState.callCount
        };
        if (CollectUntilAllFinalized(rt, noCtxCounts, 4, true, JS_INVALID_REFERENCE,
                "TestDisposeFinalizerReentrancyAndCallbackState(no-ctx)") != 0)
        {
            (void)JsSetCurrentContext(JS_INVALID_REFERENCE);
            (void)JsDisposeRuntime(rt);
            return 1;
        }
        JsContextRef afterNoCtxGcCtx = ctx2;
        JSRT_H1_CHECK_EC(JsGetCurrentContext(&afterNoCtxGcCtx));
        JSRT_H1_CHECK(afterNoCtxGcCtx == JS_INVALID_REFERENCE,
            "JsrtCallbackState must clear s_tlvSlot back to JS_INVALID_REFERENCE when originalJsrtContext is nullptr");
        JSRT_H1_CHECK_COUNT_EQ(noCtxObjState.callCount, 1, "no-context GC external object Dispose must fire once");
        JSRT_H1_CHECK(noCtxObjState.ctxMatchedOnEntry && noCtxObjState.reentrantJsSucceeded,
            "no-context GC external object Dispose must run reentrant JS cleanly");
        JSRT_H1_CHECK_COUNT_EQ(noCtxInlineState.callCount, 1, "no-context GC inline external object Dispose must fire once");
        JSRT_H1_CHECK(noCtxInlineState.ctxMatchedOnEntry && noCtxInlineState.reentrantJsSucceeded,
            "no-context GC inline external object Dispose must run reentrant JS cleanly");
        JSRT_H1_CHECK_COUNT_EQ(noCtxAbState.callCount, 1, "no-context GC external ArrayBuffer Dispose must fire once");
        JSRT_H1_CHECK(noCtxAbState.ctxMatchedOnEntry && noCtxAbState.reentrantJsSucceeded,
            "no-context GC external ArrayBuffer Dispose must run reentrant JS cleanly");
        JSRT_H1_CHECK_COUNT_EQ(noCtxDetachedAbState.callCount, 1, "no-context GC detached ArrayBuffer Dispose must fire once");
        JSRT_H1_CHECK(noCtxDetachedAbState.ctxMatchedOnEntry && noCtxDetachedAbState.reentrantJsSucceeded,
            "no-context GC detached ArrayBuffer Dispose must run reentrant JS cleanly");

        JSRT_H1_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
        JSRT_H1_CHECK_EC(JsDisposeRuntime(rt));
        return 0;
    }

    static int TestDisposeRuntimeWithLiveExternals()
    {
        JsRuntimeHandle rt = JS_INVALID_RUNTIME_HANDLE;
        JsContextRef ctx = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt));
        JSRT_H1_CHECK_EC(JsCreateContext(rt, &ctx));
        JSRT_H1_CHECK_EC(JsSetCurrentContext(ctx));

        TeardownCountState objState = { 0, 0x54454152u, { 0 } };
        TeardownCountState abState = { 0, 0x54454152u, { 0 } };
        TeardownCountState inlineMarker = { 0, 0x54454152u, { 0 } };
        struct InlineHolder { TeardownCountState* target; };
        InlineHolder inlineHolder = { &inlineMarker };

        JsValueRef extObj = JS_INVALID_REFERENCE;
        JsValueRef inlineObj = JS_INVALID_REFERENCE;
        JsValueRef extAb = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsCreateExternalObject(&objState, TeardownCountFinalizer, &extObj));
        JSRT_H1_CHECK_EC(JsCreateTracedExternalObject(
            &inlineHolder,
            sizeof(InlineHolder),
            nullptr,
            [](void* slot) {
                InlineHolder* h = static_cast<InlineHolder*>(slot);
                TeardownCountFinalizer(h->target);
            },
            JS_INVALID_REFERENCE,
            &inlineObj));
        JSRT_H1_CHECK_EC(JsCreateExternalArrayBuffer(
            abState.bytes,
            static_cast<unsigned int>(sizeof(abState.bytes)),
            TeardownCountFinalizer,
            &abState,
            &extAb));

        // Pin all three on global so they stay alive until JsDisposeRuntime.
        JsValueRef global = JS_INVALID_REFERENCE;
        JsPropertyIdRef p1 = JS_INVALID_REFERENCE;
        JsPropertyIdRef p2 = JS_INVALID_REFERENCE;
        JsPropertyIdRef p3 = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsGetGlobalObject(&global));
        JSRT_H1_CHECK_EC(JsCreatePropertyId("__liveExtObj", 12, &p1));
        JSRT_H1_CHECK_EC(JsCreatePropertyId("__liveInlineObj", 15, &p2));
        JSRT_H1_CHECK_EC(JsCreatePropertyId("__liveExtAb", 11, &p3));
        JSRT_H1_CHECK_EC(JsSetProperty(global, p1, extObj, true));
        JSRT_H1_CHECK_EC(JsSetProperty(global, p2, inlineObj, true));
        JSRT_H1_CHECK_EC(JsSetProperty(global, p3, extAb, true));

        // Run a GC first: live objects must NOT fire before runtime disposal.
        JSRT_H1_CHECK_EC(JsCollectGarbage(rt));
        JSRT_H1_CHECK(objState.callCount == 0 && inlineMarker.callCount == 0 && abState.callCount == 0,
            "live externals must not finalize before JsDisposeRuntime");

        extObj = JS_INVALID_REFERENCE;
        inlineObj = JS_INVALID_REFERENCE;
        extAb = JS_INVALID_REFERENCE;
        global = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
        JSRT_H1_CHECK_EC(JsDisposeRuntime(rt));

        JSRT_H1_CHECK(objState.callCount == 1, "live external object must finalize once on JsDisposeRuntime");
        JSRT_H1_CHECK(inlineMarker.callCount == 1, "live inline external object must finalize once on JsDisposeRuntime");
        JSRT_H1_CHECK(abState.callCount == 1, "live external ArrayBuffer must finalize once on JsDisposeRuntime");
        return 0;
    }

    static int TestBeforeCollectCallbackDedup()
    {
        JsRuntimeHandle rt = JS_INVALID_RUNTIME_HANDLE;
        JsContextRef ctx = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt));
        JSRT_H1_CHECK_EC(JsCreateContext(rt, &ctx));
        JSRT_H1_CHECK_EC(JsSetCurrentContext(ctx));

        BeforeCollectState stateA = { 0, 1 };
        BeforeCollectState stateB = { 0, 2 };
        BeforeCollectState stateC = { 0, 3 };
        JSRT_H1_CHECK_EC(RegisterDedupBeforeCollect(&stateA, &stateB, &stateC));
        ScrubTestStack();
        const int* dedupCounts[] = { &stateA.callCount, &stateB.callCount, &stateC.callCount };
        if (CollectUntilAllFinalized(rt, dedupCounts, 3, false, JS_INVALID_REFERENCE,
                "TestBeforeCollectCallbackDedup") != 0)
        {
            (void)JsSetCurrentContext(JS_INVALID_REFERENCE);
            (void)JsDisposeRuntime(rt);
            return 1;
        }

        JSRT_H1_CHECK_COUNT_EQ(stateA.callCount, 1,
            "duplicate (object, callback, callbackState) registration must fire once, not N times");
        JSRT_H1_CHECK_COUNT_EQ(stateB.callCount, 1,
            "distinct callbackState on same object must still fire once");
        JSRT_H1_CHECK_COUNT_EQ(stateC.callCount, 1,
            "distinct callback on same object must still fire once");

        BeforeCollectState stateA2 = { 0, 1 };
        BeforeCollectState stateB2 = { 0, 2 };
        JSRT_H1_CHECK_EC(RegisterUnregisterReregisterBeforeCollect(&stateA2, &stateB2));
        ScrubTestStack();
        const int* reregCounts[] = { &stateA2.callCount, &stateB2.callCount };
        if (CollectUntilAllFinalized(rt, reregCounts, 2, false, JS_INVALID_REFERENCE,
                "TestBeforeCollectCallbackDedup(rereg)") != 0)
        {
            (void)JsSetCurrentContext(JS_INVALID_REFERENCE);
            (void)JsDisposeRuntime(rt);
            return 1;
        }

        JSRT_H1_CHECK_COUNT_EQ(stateA2.callCount, 1,
            "re-registering after unregister must fire once");
        JSRT_H1_CHECK_COUNT_EQ(stateB2.callCount, 1,
            "unregistering stateA must not remove sibling stateB");

        // Also test dedup on live object cleared at JsDisposeRuntime teardown.
        JsValueRef liveObj = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsCreateObject(&liveObj));
        JsValueRef global = JS_INVALID_REFERENCE;
        JsPropertyIdRef prop = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsGetGlobalObject(&global));
        JSRT_H1_CHECK_EC(JsCreatePropertyId("__bcLive", 8, &prop));
        JSRT_H1_CHECK_EC(JsSetProperty(global, prop, liveObj, true));

        BeforeCollectState liveState = { 0, 4 };
        for (int i = 0; i < 4; i++)
        {
            JSRT_H1_CHECK_EC(JsSetObjectBeforeCollectCallback(liveObj, &liveState, BeforeCollectCounterA));
        }

        liveObj = JS_INVALID_REFERENCE;
        global = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
        JSRT_H1_CHECK_EC(JsDisposeRuntime(rt));
        JSRT_H1_CHECK(liveState.callCount == 1,
            "deduped live object BeforeCollect callback must fire once on JsDisposeRuntime");
        return 0;
    }

    static int TestModuleGuards()
    {
        JsRuntimeHandle rt = JS_INVALID_RUNTIME_HANDLE;
        JsContextRef ctx = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt));
        JSRT_H1_CHECK_EC(JsCreateContext(rt, &ctx));
        JSRT_H1_CHECK_EC(JsSetCurrentContext(ctx));

        // 1. Non-string specifier validation in JsInitializeModuleRecord
        JsValueRef intVal = JS_INVALID_REFERENCE;
        JsValueRef objVal = JS_INVALID_REFERENCE;
        JsValueRef undefVal = JS_INVALID_REFERENCE;
        JsValueRef boolVal = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsIntToNumber(42, &intVal));
        JSRT_H1_CHECK_EC(JsCreateObject(&objVal));
        JSRT_H1_CHECK_EC(JsGetUndefinedValue(&undefVal));
        JSRT_H1_CHECK_EC(JsGetTrueValue(&boolVal));

        JsValueRef nonStrings[] = { intVal, objVal, undefVal, boolVal };
        for (size_t i = 0; i < sizeof(nonStrings) / sizeof(nonStrings[0]); i++)
        {
            JsModuleRecord badMod = reinterpret_cast<JsModuleRecord>(0x1);
            JsErrorCode ec = JsInitializeModuleRecord(nullptr, nonStrings[i], &badMod);
            JSRT_H1_CHECK(ec == JsErrorInvalidArgument,
                "JsInitializeModuleRecord must reject non-string specifier with JsErrorInvalidArgument");
            JSRT_H1_CHECK(badMod == JS_INVALID_REFERENCE,
                "JsInitializeModuleRecord must clear out moduleRecord on error");
        }

        // Optional null/JS_INVALID_REFERENCE specifier remains valid.
        JsModuleRecord mod = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsInitializeModuleRecord(nullptr, JS_INVALID_REFERENCE, &mod));
        JSRT_H1_CHECK(mod != JS_INVALID_REFERENCE, "null specifier must initialize module");

        // 2. Non-string & null URL validation in JsSetModuleHostInfo(..., JsModuleHostInfo_Url, ...)
        JSRT_H1_CHECK(JsSetModuleHostInfo(mod, JsModuleHostInfo_Url, nullptr) == JsErrorInvalidArgument,
            "JsSetModuleHostInfo_Url(nullptr) must return JsErrorInvalidArgument");
        for (size_t i = 0; i < sizeof(nonStrings) / sizeof(nonStrings[0]); i++)
        {
            JsErrorCode ec = JsSetModuleHostInfo(mod, JsModuleHostInfo_Url, nonStrings[i]);
            JSRT_H1_CHECK(ec == JsErrorInvalidArgument,
                "JsSetModuleHostInfo_Url must reject non-string values with JsErrorInvalidArgument");
        }

        // Valid string URL succeeds and can be read back and parsed.
        JsValueRef validUrl = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsCreateString("https://example.test/mod.mjs", 28, &validUrl));
        JSRT_H1_CHECK_EC(JsSetModuleHostInfo(mod, JsModuleHostInfo_Url, validUrl));
        void* gotUrl = nullptr;
        JSRT_H1_CHECK_EC(JsGetModuleHostInfo(mod, JsModuleHostInfo_Url, &gotUrl));
        JSRT_H1_CHECK(gotUrl == validUrl, "JsGetModuleHostInfo_Url must return validated string");

        // 3. JsGetModuleNamespace guards (including no active context)
        JsValueRef ns = reinterpret_cast<JsValueRef>(0x1);
        JSRT_H1_CHECK(JsGetModuleNamespace(mod, &ns) == JsErrorModuleNotEvaluated && ns == JS_INVALID_REFERENCE,
            "unevaluated module must return JsErrorModuleNotEvaluated");

        // Evaluate a synthetic module to test JsGetModuleNamespace with and without active context.
        JsValueRef synthSpec = JS_INVALID_REFERENCE;
        JsValueRef expName = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsCreateString("test:ns-guard", 13, &synthSpec));
        JSRT_H1_CHECK_EC(JsCreateString("val", 3, &expName));
        JsModuleRecord synthMod = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsCreateSyntheticModuleRecord(
            synthSpec,
            &expName,
            1,
            [](JsModuleRecord m, void*) -> JsErrorCode {
                JsValueRef k = JS_INVALID_REFERENCE;
                JsValueRef v = JS_INVALID_REFERENCE;
                JsErrorCode ec = JsCreateString("val", 3, &k);
                if (ec != JsNoError) return ec;
                ec = JsIntToNumber(77, &v);
                if (ec != JsNoError) return ec;
                return JsSetSyntheticModuleExport(m, k, v);
            },
            nullptr,
            &synthMod));
        JsValueRef evalRes = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsModuleEvaluation(synthMod, &evalRes));

        // Active context: JsGetModuleNamespace succeeds.
        ns = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsGetModuleNamespace(synthMod, &ns));
        JSRT_H1_CHECK(ns != JS_INVALID_REFERENCE, "evaluated module namespace must be non-null");

        // Active context + invalid arguments:
        JSRT_H1_CHECK(JsGetModuleNamespace(synthMod, nullptr) == JsErrorNullArgument,
            "null moduleNamespace out-param must return JsErrorNullArgument");
        ns = reinterpret_cast<JsValueRef>(0x1);
        JSRT_H1_CHECK(JsGetModuleNamespace(objVal, &ns) == JsErrorInvalidArgument && ns == JS_INVALID_REFERENCE,
            "non-module requestModule must return JsErrorInvalidArgument");

        // Cross-runtime check:
        JsRuntimeHandle rt2 = JS_INVALID_RUNTIME_HANDLE;
        JsContextRef ctx2 = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt2));
        JSRT_H1_CHECK_EC(JsCreateContext(rt2, &ctx2));
        JSRT_H1_CHECK_EC(JsSetCurrentContext(ctx2));
        ns = reinterpret_cast<JsValueRef>(0x1);
        JSRT_H1_CHECK(JsGetModuleNamespace(synthMod, &ns) == JsErrorWrongRuntime && ns == JS_INVALID_REFERENCE,
            "cross-runtime JsGetModuleNamespace must return JsErrorWrongRuntime");

        // No active context: must fail cleanly with JsErrorNoCurrentContext!
        JSRT_H1_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
        ns = reinterpret_cast<JsValueRef>(0x1);
        JSRT_H1_CHECK(JsGetModuleNamespace(synthMod, &ns) == JsErrorNoCurrentContext && ns == JS_INVALID_REFERENCE,
            "JsGetModuleNamespace without active context must return JsErrorNoCurrentContext");

        JSRT_H1_CHECK_EC(JsDisposeRuntime(rt2));
        JSRT_H1_CHECK_EC(JsDisposeRuntime(rt));
        return 0;
    }

    static int RunAll()
    {
        if (TestDisposeFinalizerReentrancyAndCallbackState() != 0) return 1;
        if (TestDisposeRuntimeWithLiveExternals() != 0) return 1;
        if (TestBeforeCollectCallbackDedup() != 0) return 1;
        if (TestModuleGuards() != 0) return 1;
        return 0;
    }
}

#ifndef JSRT_H1_FIXES_LIB_ONLY
int main()
{
    if (JsrtH1FixesTests::RunAll() != 0)
    {
        return 1;
    }
    if (JsrtH1S4HardeningTests::RunAll() != 0)
    {
        return 1;
    }
    printf("PASS\n");
    return 0;
}
#endif
