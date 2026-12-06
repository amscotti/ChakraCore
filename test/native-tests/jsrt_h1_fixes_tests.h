//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Comprehensive native JsRT tests for Wave H1-A2 zero-ABI P0 fixes:
// 1. JsHasExternalData / JsGetExternalData / JsSetExternalData on live & revoked Proxy
// 2. JsGetPropertyIdSymbolIterator round-trip (Symbol.iterator property lookup & define)
// 3. JsCreateCustomExternalObject(nullptr interceptor), JsSetModuleHostInfo null/no-context,
//    JsIdle(nullptr), JsGetDataViewStorage on detached buffer, SetContextAPIWrapper SO restore
// 4. Context-free & cross-thread JsReleaseSharedArrayBufferContentHandle + null checks
// 5. JsDisableRuntimeExecution interrupting JS loop & Atomics.wait (Infinity + finite) +
//    JsGetAndClearException / JsGetAndClearExceptionWithMetadata while disabled
// 6. ESM export * of already-evaluated module in dynamic import(), host exception preservation
//    (JsSetException + JsModuleHostInfo_Exception), and null-module guard
// 7. JsVarSerializer / JsVarDeserializer: SAB round-trip via getSharedArrayBufferFromId,
//    transferable ArrayBuffer + DetachArrayBuffer, BigInt / BigIntObject / BigInt64Array /
//    BigUint64Array, unsupported types -> clean JS exception, corrupt/truncated streams ->
//    clean JS exception, and ExtendBuffer OOM -> JsErrorOutOfMemory (no process abort)

#pragma once

#include "ChakraCore.h"
#include <atomic>
#include <chrono>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <thread>
#include <vector>

#define JSRT_H1_CHECK(cond, msg) \
    do { \
        if (!(cond)) { \
            fprintf(stderr, "JSRT_H1 FAIL (%s:%d): %s\n", __FILE__, __LINE__, (msg)); \
            return 1; \
        } \
    } while (0)

#define JSRT_H1_CHECK_EC(expr) \
    do { \
        JsErrorCode ec__ = (expr); \
        if (ec__ != JsNoError) { \
            fprintf(stderr, "JSRT_H1 FAIL (%s:%d): %s returned 0x%x\n", \
                __FILE__, __LINE__, #expr, (unsigned)ec__); \
            return 1; \
        } \
    } while (0)

namespace JsrtH1FixesTests
{
    static int EvalUtf8(const char* source, const char* url, JsValueRef* outResult)
    {
        JsValueRef urlRef = JS_INVALID_REFERENCE;
        JsValueRef srcRef = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsCreateString(url, strlen(url), &urlRef));
        JSRT_H1_CHECK_EC(JsCreateString(source, strlen(source), &srcRef));
        JSRT_H1_CHECK_EC(JsRun(srcRef, JS_SOURCE_CONTEXT_NONE, urlRef, JsParseScriptAttributeNone, outResult));
        return 0;
    }

    static JsErrorCode EvalUtf8AllowError(const char* source, const char* url, JsSourceContext srcCtx, JsValueRef* outResult)
    {
        JsValueRef urlRef = JS_INVALID_REFERENCE;
        JsValueRef srcRef = JS_INVALID_REFERENCE;
        JsErrorCode ec = JsCreateString(url, strlen(url), &urlRef);
        if (ec != JsNoError) return ec;
        ec = JsCreateString(source, strlen(source), &srcRef);
        if (ec != JsNoError) return ec;
        return JsRun(srcRef, srcCtx, urlRef, JsParseScriptAttributeNone, outResult);
    }

    static bool ValueToStdString(JsValueRef val, std::string* out)
    {
        JsValueRef strVal = JS_INVALID_REFERENCE;
        if (JsConvertValueToString(val, &strVal) != JsNoError)
        {
            return false;
        }
        size_t len = 0;
        if (JsCopyString(strVal, nullptr, 0, &len) != JsNoError)
        {
            return false;
        }
        out->assign(len, '\0');
        if (len > 0 && JsCopyString(strVal, &(*out)[0], len, nullptr) != JsNoError)
        {
            return false;
        }
        return true;
    }

    // -------------------------------------------------------------------------
    // 1. Proxy / Revoked Proxy external data tests
    // -------------------------------------------------------------------------
    static int TestProxyExternalData()
    {
        JsRuntimeHandle rt = JS_INVALID_RUNTIME_HANDLE;
        JsContextRef ctx = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt));
        JSRT_H1_CHECK_EC(JsCreateContext(rt, &ctx));
        JSRT_H1_CHECK_EC(JsSetCurrentContext(ctx));

        int tag1 = 111;
        int tag2 = 222;
        JsValueRef extObj = JS_INVALID_REFERENCE;
        JsValueRef plainObj = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsCreateExternalObject(&tag1, nullptr, &extObj));
        JSRT_H1_CHECK_EC(JsCreateObject(&plainObj));

        JsValueRef global = JS_INVALID_REFERENCE;
        JsPropertyIdRef extProp = JS_INVALID_REFERENCE;
        JsPropertyIdRef plainProp = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsGetGlobalObject(&global));
        JSRT_H1_CHECK_EC(JsCreatePropertyId("__ext", 5, &extProp));
        JSRT_H1_CHECK_EC(JsCreatePropertyId("__plain", 7, &plainProp));
        JSRT_H1_CHECK_EC(JsSetProperty(global, extProp, extObj, true));
        JSRT_H1_CHECK_EC(JsSetProperty(global, plainProp, plainObj, true));

        JsValueRef liveProxy = JS_INVALID_REFERENCE;
        JsValueRef nestedProxy = JS_INVALID_REFERENCE;
        JsValueRef plainProxy = JS_INVALID_REFERENCE;
        JsValueRef revokedProxy = JS_INVALID_REFERENCE;
        JsValueRef nestedRevokedProxy = JS_INVALID_REFERENCE;

        JSRT_H1_CHECK(EvalUtf8("new Proxy(__ext, {})", "proxy1.js", &liveProxy) == 0, "liveProxy eval");
        JSRT_H1_CHECK(EvalUtf8("new Proxy(new Proxy(__ext, {}), {})", "proxy2.js", &nestedProxy) == 0, "nestedProxy eval");
        JSRT_H1_CHECK(EvalUtf8("new Proxy(__plain, {})", "proxy3.js", &plainProxy) == 0, "plainProxy eval");
        JSRT_H1_CHECK(EvalUtf8("(function(){ var r = Proxy.revocable(__ext, {}); r.revoke(); return r.proxy; })()", "proxy4.js", &revokedProxy) == 0, "revokedProxy eval");
        JSRT_H1_CHECK(EvalUtf8("(function(){ var r = Proxy.revocable(__ext, {}); var outer = new Proxy(r.proxy, {}); r.revoke(); return outer; })()", "proxy5.js", &nestedRevokedProxy) == 0, "nestedRevokedProxy eval");

        bool hasData = false;
        void* gotData = nullptr;

        // Live proxy to external object (previously infinite-looped in JsHasExternalData!)
        JSRT_H1_CHECK_EC(JsHasExternalData(liveProxy, &hasData));
        JSRT_H1_CHECK(hasData == true, "JsHasExternalData(liveProxy) should be true");
        JSRT_H1_CHECK_EC(JsGetExternalData(liveProxy, &gotData));
        JSRT_H1_CHECK(gotData == &tag1, "JsGetExternalData(liveProxy) should return &tag1");
        JSRT_H1_CHECK_EC(JsSetExternalData(liveProxy, &tag2));
        gotData = nullptr;
        JSRT_H1_CHECK_EC(JsGetExternalData(extObj, &gotData));
        JSRT_H1_CHECK(gotData == &tag2, "JsSetExternalData(liveProxy) should update target");

        // Nested proxy to external object
        hasData = false;
        JSRT_H1_CHECK_EC(JsHasExternalData(nestedProxy, &hasData));
        JSRT_H1_CHECK(hasData == true, "JsHasExternalData(nestedProxy) should be true");
        gotData = nullptr;
        JSRT_H1_CHECK_EC(JsGetExternalData(nestedProxy, &gotData));
        JSRT_H1_CHECK(gotData == &tag2, "JsGetExternalData(nestedProxy) should return &tag2");

        // Live proxy to plain object
        hasData = true;
        JSRT_H1_CHECK_EC(JsHasExternalData(plainProxy, &hasData));
        JSRT_H1_CHECK(hasData == false, "JsHasExternalData(plainProxy) should be false");
        gotData = &tag1;
        JSRT_H1_CHECK(JsGetExternalData(plainProxy, &gotData) == JsErrorInvalidArgument && gotData == nullptr,
            "JsGetExternalData(plainProxy) should return JsErrorInvalidArgument and null");

        // Revoked proxy (previously threw/null-deref'd inside BEGIN_JSRT_NO_EXCEPTION!)
        hasData = true;
        JSRT_H1_CHECK_EC(JsHasExternalData(revokedProxy, &hasData));
        JSRT_H1_CHECK(hasData == false, "JsHasExternalData(revokedProxy) should be false");
        gotData = &tag1;
        JSRT_H1_CHECK(JsGetExternalData(revokedProxy, &gotData) == JsErrorInvalidArgument && gotData == nullptr,
            "JsGetExternalData(revokedProxy) should return JsErrorInvalidArgument and null");
        JSRT_H1_CHECK(JsSetExternalData(revokedProxy, &tag1) == JsErrorInvalidArgument,
            "JsSetExternalData(revokedProxy) should return JsErrorInvalidArgument");

        // Nested proxy wrapping revoked proxy
        hasData = true;
        JSRT_H1_CHECK_EC(JsHasExternalData(nestedRevokedProxy, &hasData));
        JSRT_H1_CHECK(hasData == false, "JsHasExternalData(nestedRevokedProxy) should be false");
        gotData = &tag1;
        JSRT_H1_CHECK(JsGetExternalData(nestedRevokedProxy, &gotData) == JsErrorInvalidArgument && gotData == nullptr,
            "JsGetExternalData(nestedRevokedProxy) should return JsErrorInvalidArgument and null");
        JSRT_H1_CHECK(JsSetExternalData(nestedRevokedProxy, &tag1) == JsErrorInvalidArgument,
            "JsSetExternalData(nestedRevokedProxy) should return JsErrorInvalidArgument");

        JSRT_H1_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
        JSRT_H1_CHECK_EC(JsDisposeRuntime(rt));
        return 0;
    }

    // -------------------------------------------------------------------------
    // 2. JsGetPropertyIdSymbolIterator round-trip
    // -------------------------------------------------------------------------
    static int TestPropertyIdSymbolIterator()
    {
        JsRuntimeHandle rt = JS_INVALID_RUNTIME_HANDLE;
        JsContextRef ctx = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt));
        JSRT_H1_CHECK_EC(JsCreateContext(rt, &ctx));
        JSRT_H1_CHECK_EC(JsSetCurrentContext(ctx));

        JsPropertyIdRef symIterId = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsGetPropertyIdSymbolIterator(&symIterId));
        JSRT_H1_CHECK(symIterId != JS_INVALID_REFERENCE, "symIterId must be non-null");

        JsPropertyIdType idType = JsPropertyIdTypeString;
        JSRT_H1_CHECK_EC(JsGetPropertyIdType(symIterId, &idType));
        JSRT_H1_CHECK(idType == JsPropertyIdTypeSymbol, "symIterId must have symbol property ID type");

        JsValueRef symFromId = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsGetSymbolFromPropertyId(symIterId, &symFromId));

        JsValueRef jsSymIter = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK(EvalUtf8("Symbol.iterator", "sym.js", &jsSymIter) == 0, "Symbol.iterator eval");
        bool eq = false;
        JSRT_H1_CHECK_EC(JsStrictEquals(symFromId, jsSymIter, &eq));
        JSRT_H1_CHECK(eq == true, "JsGetSymbolFromPropertyId(symIterId) must strict-equal Symbol.iterator");

        // Look up [Symbol.iterator] on a JS Array and invoke it
        JsValueRef arr = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK(EvalUtf8("[10, 20, 30]", "arr.js", &arr) == 0, "array eval");
        JsValueRef iterMethod = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsGetProperty(arr, symIterId, &iterMethod));
        JsValueRef iterObj = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsCallFunction(iterMethod, &arr, 1, &iterObj));

        JsPropertyIdRef nextId = JS_INVALID_REFERENCE;
        JsPropertyIdRef valId = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsCreatePropertyId("next", 4, &nextId));
        JSRT_H1_CHECK_EC(JsCreatePropertyId("value", 5, &valId));
        JsValueRef nextFn = JS_INVALID_REFERENCE;
        JsValueRef step = JS_INVALID_REFERENCE;
        JsValueRef firstVal = JS_INVALID_REFERENCE;
        int firstInt = 0;
        JSRT_H1_CHECK_EC(JsGetProperty(iterObj, nextId, &nextFn));
        JSRT_H1_CHECK_EC(JsCallFunction(nextFn, &iterObj, 1, &step));
        JSRT_H1_CHECK_EC(JsGetProperty(step, valId, &firstVal));
        JSRT_H1_CHECK_EC(JsNumberToInt(firstVal, &firstInt));
        JSRT_H1_CHECK(firstInt == 10, "first element from Symbol.iterator lookup must be 10");

        // Define custom [Symbol.iterator] on an object using symIterId and spread in JS
        JsValueRef customObj = JS_INVALID_REFERENCE;
        JsValueRef customIterFn = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsCreateObject(&customObj));
        JSRT_H1_CHECK(EvalUtf8("(function() { var i = 0; return { next: function() { return i < 2 ? { value: 7 + i++, done: false } : { done: true }; } }; })", "iterfn.js", &customIterFn) == 0, "custom iter fn");
        JSRT_H1_CHECK_EC(JsSetProperty(customObj, symIterId, customIterFn, true));
        JsValueRef global = JS_INVALID_REFERENCE;
        JsPropertyIdRef customProp = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsGetGlobalObject(&global));
        JSRT_H1_CHECK_EC(JsCreatePropertyId("__customIterable", 16, &customProp));
        JSRT_H1_CHECK_EC(JsSetProperty(global, customProp, customObj, true));
        JsValueRef spreadRes = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK(EvalUtf8("[...__customIterable].join(',')", "spread.js", &spreadRes) == 0, "spread custom iterable");
        std::string spreadStr;
        JSRT_H1_CHECK(ValueToStdString(spreadRes, &spreadStr) && spreadStr == "7,8",
            "spreading object with Symbol.iterator set via JsGetPropertyIdSymbolIterator must yield '7,8'");

        JSRT_H1_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
        JSRT_H1_CHECK_EC(JsDisposeRuntime(rt));
        return 0;
    }

    // -------------------------------------------------------------------------
    // 3. CustomExternalObject(nullptr), SetModuleHostInfo guards, Idle(nullptr),
    //    DataViewStorage on detached buffer, SetContextAPIWrapper SO restore
    // -------------------------------------------------------------------------
    static JsErrorCode CHAKRA_CALLBACK DummyFetchModule(JsModuleRecord, JsValueRef, JsModuleRecord*)
    {
        return JsErrorInvalidArgument;
    }

    static JsErrorCode CHAKRA_CALLBACK DummyNotifyReady(JsModuleRecord, JsValueRef)
    {
        return JsNoError;
    }

    static int TestJsrtNullGuardsAndContextRestore()
    {
        // (a) JsSetModuleHostInfo with no active context
        JSRT_H1_CHECK(JsSetModuleHostInfo(nullptr, JsModuleHostInfo_FetchImportedModuleCallback, reinterpret_cast<void*>(&DummyFetchModule)) == JsErrorNoCurrentContext,
            "JsSetModuleHostInfo(nullptr, callback) with no current context must return JsErrorNoCurrentContext");
        JSRT_H1_CHECK(JsSetModuleHostInfo(nullptr, JsModuleHostInfo_Exception, nullptr) == JsErrorInvalidArgument,
            "JsSetModuleHostInfo(nullptr, Exception) must return JsErrorInvalidArgument");

        // (b) JsIdle(nullptr) on runtime without idle processing -> JsErrorIdleNotEnabled (not JsErrorNullArgument!)
        JsRuntimeHandle rt = JS_INVALID_RUNTIME_HANDLE;
        JsContextRef ctxA = JS_INVALID_REFERENCE;
        JsContextRef ctxB = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt));
        JSRT_H1_CHECK_EC(JsCreateContext(rt, &ctxA));
        JSRT_H1_CHECK_EC(JsCreateContext(rt, &ctxB));
        JSRT_H1_CHECK_EC(JsSetCurrentContext(ctxA));

        JSRT_H1_CHECK(JsIdle(nullptr) == JsErrorIdleNotEnabled,
            "JsIdle(nullptr) without idle attribute must return JsErrorIdleNotEnabled");

        // (c) JsSetModuleHostInfo with non-module JsValueRef -> JsErrorInvalidArgument
        JsValueRef plainObj = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsCreateObject(&plainObj));
        JSRT_H1_CHECK(JsSetModuleHostInfo(plainObj, JsModuleHostInfo_FetchImportedModuleCallback, reinterpret_cast<void*>(&DummyFetchModule)) == JsErrorInvalidArgument,
            "JsSetModuleHostInfo(nonModule) must return JsErrorInvalidArgument");

        // (d) JsCreateCustomExternalObject with nullptr getterSetterInterceptor
        int tag = 777;
        JsValueRef customExt = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsCreateCustomExternalObject(&tag, 0, nullptr, nullptr, nullptr, JS_INVALID_REFERENCE, &customExt));
        bool hasData = false;
        void* gotData = nullptr;
        JSRT_H1_CHECK_EC(JsHasExternalData(customExt, &hasData));
        JSRT_H1_CHECK(hasData == true, "CustomExternalObject must report external data");
        JSRT_H1_CHECK_EC(JsGetExternalData(customExt, &gotData));
        JSRT_H1_CHECK(gotData == &tag, "CustomExternalObject must return stored data");

        // (e) JsGetDataViewStorage on detached ArrayBuffer with non-zero byteOffset (zero UB!)
        JsValueRef dv = JS_INVALID_REFERENCE;
        JsValueRef ab = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK(EvalUtf8("var __dvAb = new ArrayBuffer(64); var __dv = new DataView(__dvAb, 16, 24); __dv;", "dv.js", &dv) == 0, "create DataView");
        JSRT_H1_CHECK(EvalUtf8("__dvAb", "dvab.js", &ab) == 0, "get dv ArrayBuffer");
        BYTE* dvPtr = nullptr;
        unsigned int dvLen = 0;
        JSRT_H1_CHECK_EC(JsGetDataViewStorage(dv, &dvPtr, &dvLen));
        JSRT_H1_CHECK(dvPtr != nullptr && dvLen == 24, "live DataView storage must be non-null length 24");
        JSRT_H1_CHECK_EC(JsDetachArrayBuffer(ab));
        dvPtr = reinterpret_cast<BYTE*>(0x1);
        dvLen = 999;
        JSRT_H1_CHECK_EC(JsGetDataViewStorage(dv, &dvPtr, &dvLen));
        JSRT_H1_CHECK(dvPtr == nullptr && dvLen == 0, "detached DataView storage must return nullptr and 0");

        // (f) SetContextAPIWrapper context restore on StackOverflow during JsModuleEvaluation
        //     Create module in ctxB, switch back to ctxA, evaluate ctxB's module with infinite recursion.
        JSRT_H1_CHECK_EC(JsSetCurrentContext(ctxB));
        JSRT_H1_CHECK_EC(JsSetModuleHostInfo(nullptr, JsModuleHostInfo_NotifyModuleReadyCallback, reinterpret_cast<void*>(&DummyNotifyReady)));
        JsValueRef specRef = JS_INVALID_REFERENCE;
        JsModuleRecord soMod = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsCreateString("so_mod.mjs", 10, &specRef));
        JSRT_H1_CHECK_EC(JsInitializeModuleRecord(nullptr, specRef, &soMod));
        const char* soCode = "function recurse() { return recurse(); } recurse();";
        JsValueRef parseErr = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsParseModuleSource(soMod, 100, reinterpret_cast<BYTE*>(const_cast<char*>(soCode)),
            static_cast<unsigned int>(strlen(soCode)), JsParseModuleSourceFlags_DataIsUTF8, &parseErr));

        // Switch current context to ctxA BEFORE evaluating ctxB's module!
        JSRT_H1_CHECK_EC(JsSetCurrentContext(ctxA));
        JsValueRef evalRes = JS_INVALID_REFERENCE;
        JsErrorCode evalEc = JsModuleEvaluation(soMod, &evalRes);
        JSRT_H1_CHECK(evalEc == JsErrorScriptException || evalEc == JsErrorOutOfMemory,
            "stack overflow in JsModuleEvaluation must return exception or OOM");
        JsContextRef afterCtx = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsGetCurrentContext(&afterCtx));
        JSRT_H1_CHECK(afterCtx == ctxA, "SetContextAPIWrapper must restore ctxA even after stack overflow");
        // Clear any pending exception on ctxA/ctxB
        bool hasExc = false;
        if (JsHasException(&hasExc) == JsNoError && hasExc)
        {
            JsValueRef ignoredExc = JS_INVALID_REFERENCE;
            JsGetAndClearException(&ignoredExc);
        }

        JSRT_H1_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
        JSRT_H1_CHECK_EC(JsDisposeRuntime(rt));

        // (g) JsIdle(nullptr) on runtime WITH idle processing -> JsNoError
        JsRuntimeHandle idleRt = JS_INVALID_RUNTIME_HANDLE;
        JsContextRef idleCtx = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeEnableIdleProcessing, nullptr, &idleRt));
        JSRT_H1_CHECK_EC(JsCreateContext(idleRt, &idleCtx));
        JSRT_H1_CHECK_EC(JsSetCurrentContext(idleCtx));
        JSRT_H1_CHECK_EC(JsIdle(nullptr));
        JSRT_H1_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
        JSRT_H1_CHECK_EC(JsDisposeRuntime(idleRt));

        return 0;
    }

    // -------------------------------------------------------------------------
    // 4. Context-free & cross-thread JsReleaseSharedArrayBufferContentHandle + null checks
    // -------------------------------------------------------------------------
    static int TestSharedArrayBufferHandleRelease()
    {
        // Null checks (no context needed for Release; Create checks null first)
        JSRT_H1_CHECK(JsReleaseSharedArrayBufferContentHandle(nullptr) == JsErrorInvalidArgument,
            "JsReleaseSharedArrayBufferContentHandle(nullptr) must return JsErrorInvalidArgument");
        JsValueRef dummySab = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK(JsCreateSharedArrayBufferWithSharedContent(nullptr, &dummySab) == JsErrorInvalidArgument,
            "JsCreateSharedArrayBufferWithSharedContent(nullptr) must return JsErrorInvalidArgument");

        JsRuntimeHandle rtA = JS_INVALID_RUNTIME_HANDLE;
        JsContextRef ctxA = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rtA));
        JSRT_H1_CHECK_EC(JsCreateContext(rtA, &ctxA));
        JSRT_H1_CHECK_EC(JsSetCurrentContext(ctxA));

        JsValueRef sabA = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK(EvalUtf8("var s = new SharedArrayBuffer(4096); new Uint32Array(s)[0] = 0x13572468; s;", "sab_a.js", &sabA) == 0, "create SAB A");

        JsSharedArrayBufferContentHandle h1 = nullptr;
        JsSharedArrayBufferContentHandle h2 = nullptr;
        JsSharedArrayBufferContentHandle h3 = nullptr;
        JSRT_H1_CHECK_EC(JsGetSharedArrayBufferContent(sabA, &h1));
        JSRT_H1_CHECK_EC(JsGetSharedArrayBufferContent(sabA, &h2));
        JSRT_H1_CHECK_EC(JsGetSharedArrayBufferContent(sabA, &h3));
        JSRT_H1_CHECK(h1 != nullptr && h1 == h2 && h2 == h3, "expected matching non-null SAB handles");

        // Clear current context and release h1 with NO active context!
        JSRT_H1_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
        JSRT_H1_CHECK_EC(JsReleaseSharedArrayBufferContentHandle(h1));

        // Transfer h2 into a second runtime B and verify shared bytes
        JsRuntimeHandle rtB = JS_INVALID_RUNTIME_HANDLE;
        JsContextRef ctxB = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rtB));
        JSRT_H1_CHECK_EC(JsCreateContext(rtB, &ctxB));
        JSRT_H1_CHECK_EC(JsSetCurrentContext(ctxB));

        JsValueRef sabB = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsCreateSharedArrayBufferWithSharedContent(h2, &sabB));
        JsValueRef globalB = JS_INVALID_REFERENCE;
        JsPropertyIdRef sabProp = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsGetGlobalObject(&globalB));
        JSRT_H1_CHECK_EC(JsCreatePropertyId("__sabB", 6, &sabProp));
        JSRT_H1_CHECK_EC(JsSetProperty(globalB, sabProp, sabB, true));
        JsValueRef readRes = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK(EvalUtf8("new Uint32Array(__sabB)[0] === 0x13572468", "sab_b.js", &readRes) == 0, "read SAB B");
        bool readOk = false;
        JSRT_H1_CHECK_EC(JsBooleanToBool(readRes, &readOk));
        JSRT_H1_CHECK(readOk == true, "SAB B must observe bytes written in SAB A");

        // Dispose BOTH runtimes while h2 and h3 still hold refs, then release them
        // on a completely separate non-JS OS thread (last release drops refCount -> 0
        // and frees the 4096-byte buffer + SharedContents without any Recycler!).
        JSRT_H1_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
        JSRT_H1_CHECK_EC(JsDisposeRuntime(rtB));
        JSRT_H1_CHECK_EC(JsDisposeRuntime(rtA));

        JsErrorCode bgEc1 = JsErrorFatal;
        JsErrorCode bgEc2 = JsErrorFatal;
        std::thread releaser([h2, h3, &bgEc1, &bgEc2]() {
            bgEc1 = JsReleaseSharedArrayBufferContentHandle(h2);
            bgEc2 = JsReleaseSharedArrayBufferContentHandle(h3);
        });
        releaser.join();
        JSRT_H1_CHECK(bgEc1 == JsNoError && bgEc2 == JsNoError,
            "cross-thread context-free JsReleaseSharedArrayBufferContentHandle must succeed");

        return 0;
    }

    // -------------------------------------------------------------------------
    // 5. JsDisableRuntimeExecution interrupting JS loop + Atomics.wait +
    //    JsGetAndClearException / JsGetAndClearExceptionWithMetadata while disabled
    // -------------------------------------------------------------------------
    struct InterruptSyncState
    {
        std::atomic<bool> entered;
        InterruptSyncState() : entered(false) {}
    };

    static JsValueRef CHAKRA_CALLBACK SignalEnteredCallback(
        JsValueRef, bool, JsValueRef*, unsigned short, void* callbackState)
    {
        InterruptSyncState* st = static_cast<InterruptSyncState*>(callbackState);
        st->entered.store(true, std::memory_order_release);
        JsValueRef undef = JS_INVALID_REFERENCE;
        JsGetUndefinedValue(&undef);
        return undef;
    }

    static int VerifyDisabledExceptionApis(JsRuntimeHandle rt)
    {
        bool isDisabled = false;
        JSRT_H1_CHECK_EC(JsIsRuntimeExecutionDisabled(rt, &isDisabled));
        JSRT_H1_CHECK(isDisabled == true, "runtime must be disabled");

        // Retrieve termination exception BEFORE JsEnableRuntimeExecution
        JsValueRef exc = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsGetAndClearException(&exc));
        JSRT_H1_CHECK(exc != JS_INVALID_REFERENCE, "JsGetAndClearException must return non-null error while disabled");
        JsValueType excType = JsUndefined;
        JSRT_H1_CHECK_EC(JsGetValueType(exc, &excType));
        JSRT_H1_CHECK(excType == JsError, "disabled termination exception must have JsError type");

        // Calling JsGetAndClearExceptionWithMetadata while STILL disabled must also succeed
        JsValueRef meta = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsGetAndClearExceptionWithMetadata(&meta));
        JSRT_H1_CHECK(meta != JS_INVALID_REFERENCE, "JsGetAndClearExceptionWithMetadata must return non-null metadata while disabled");
        JsValueType metaType = JsUndefined;
        JSRT_H1_CHECK_EC(JsGetValueType(meta, &metaType));
        JSRT_H1_CHECK(metaType == JsObject, "disabled exception metadata must have JsObject type");

        // Re-enable execution: termination exception is cleared, normal execution resumes
        JSRT_H1_CHECK_EC(JsEnableRuntimeExecution(rt));
        isDisabled = true;
        JSRT_H1_CHECK_EC(JsIsRuntimeExecutionDisabled(rt, &isDisabled));
        JSRT_H1_CHECK(isDisabled == false, "runtime must be enabled after JsEnableRuntimeExecution");
        bool hasExc = true;
        JSRT_H1_CHECK_EC(JsHasException(&hasExc));
        JSRT_H1_CHECK(hasExc == false, "termination exception must be cleared after JsEnableRuntimeExecution");

        // Now that execution is re-enabled, inspect the strings on the values we captured while disabled
        std::string excStr;
        JSRT_H1_CHECK(ValueToStdString(exc, &excStr) && excStr.find("terminated") != std::string::npos,
            "disabled termination exception string must mention 'terminated'");

        JsPropertyIdRef excProp = JS_INVALID_REFERENCE;
        JsValueRef metaExc = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsCreatePropertyId("exception", 9, &excProp));
        JSRT_H1_CHECK_EC(JsGetProperty(meta, excProp, &metaExc));
        std::string metaExcStr;
        JSRT_H1_CHECK(ValueToStdString(metaExc, &metaExcStr) && metaExcStr.find("terminated") != std::string::npos,
            "metadata.exception must mention 'terminated'");
        return 0;
    }

    static int TestDisableExecutionAndAtomicsWait()
    {
        // (a) Regular exception recorded BEFORE JsDisableRuntimeExecution
        {
            JsRuntimeHandle rt = JS_INVALID_RUNTIME_HANDLE;
            JsContextRef ctx = JS_INVALID_REFERENCE;
            JSRT_H1_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeAllowScriptInterrupt, nullptr, &rt));
            JSRT_H1_CHECK_EC(JsCreateContext(rt, &ctx));
            JSRT_H1_CHECK_EC(JsSetCurrentContext(ctx));

            JsValueRef ignored = JS_INVALID_REFERENCE;
            JSRT_H1_CHECK(EvalUtf8AllowError("throw new TypeError('before-disable');", "pre.js", JS_SOURCE_CONTEXT_NONE, &ignored) == JsErrorScriptException,
                "expected JsErrorScriptException");
            JSRT_H1_CHECK_EC(JsDisableRuntimeExecution(rt));

            // Should retrieve and clear the regular exception even while disabled
            JsValueRef exc = JS_INVALID_REFERENCE;
            JSRT_H1_CHECK_EC(JsGetAndClearException(&exc));
            JSRT_H1_CHECK(exc != JS_INVALID_REFERENCE, "must retrieve non-null pre-existing JS exception while disabled");
            JsValueType preType = JsUndefined;
            JSRT_H1_CHECK_EC(JsGetValueType(exc, &preType));
            JSRT_H1_CHECK(preType == JsError, "pre-existing exception must be JsError");

            // Now that the regular exception is cleared, disabled state returns termination error
            JSRT_H1_CHECK(VerifyDisabledExceptionApis(rt) == 0, "disabled termination checks failed");

            // Runtime is now enabled: verify captured pre-existing exception text
            std::string excStr;
            JSRT_H1_CHECK(ValueToStdString(exc, &excStr) && excStr.find("before-disable") != std::string::npos,
                "must preserve pre-existing JS exception message retrieved while disabled");

            JSRT_H1_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
            JSRT_H1_CHECK_EC(JsDisposeRuntime(rt));
        }

        // (b) Cross-thread interrupt of infinite JS loop AND blocking Atomics.wait (Infinity + finite)
        std::atomic<JsRuntimeHandle> workerRt(JS_INVALID_RUNTIME_HANDLE);
        std::atomic<bool> rtReady(false);
        InterruptSyncState loopSync;
        InterruptSyncState waitInfSync;
        InterruptSyncState waitFiniteSync;
        std::atomic<int> workerFailure(0);

        std::thread worker([&]() {
            JsRuntimeHandle rt = JS_INVALID_RUNTIME_HANDLE;
            JsContextRef ctx = JS_INVALID_REFERENCE;
            if (JsCreateRuntime(JsRuntimeAttributeAllowScriptInterrupt, nullptr, &rt) != JsNoError ||
                JsCreateContext(rt, &ctx) != JsNoError ||
                JsSetCurrentContext(ctx) != JsNoError)
            {
                workerFailure.store(1);
                rtReady.store(true, std::memory_order_release);
                return;
            }
            workerRt.store(rt, std::memory_order_release);
            rtReady.store(true, std::memory_order_release);

            JsValueRef global = JS_INVALID_REFERENCE;
            JsValueRef fnLoop = JS_INVALID_REFERENCE;
            JsValueRef fnWaitInf = JS_INVALID_REFERENCE;
            JsValueRef fnWaitFinite = JS_INVALID_REFERENCE;
            JsPropertyIdRef idLoop = JS_INVALID_REFERENCE;
            JsPropertyIdRef idWaitInf = JS_INVALID_REFERENCE;
            JsPropertyIdRef idWaitFinite = JS_INVALID_REFERENCE;

            if (JsGetGlobalObject(&global) != JsNoError ||
                JsCreateFunction(&SignalEnteredCallback, &loopSync, &fnLoop) != JsNoError ||
                JsCreateFunction(&SignalEnteredCallback, &waitInfSync, &fnWaitInf) != JsNoError ||
                JsCreateFunction(&SignalEnteredCallback, &waitFiniteSync, &fnWaitFinite) != JsNoError ||
                JsCreatePropertyId("__sigLoop", 9, &idLoop) != JsNoError ||
                JsCreatePropertyId("__sigWaitInf", 12, &idWaitInf) != JsNoError ||
                JsCreatePropertyId("__sigWaitFin", 12, &idWaitFinite) != JsNoError ||
                JsSetProperty(global, idLoop, fnLoop, true) != JsNoError ||
                JsSetProperty(global, idWaitInf, fnWaitInf, true) != JsNoError ||
                JsSetProperty(global, idWaitFinite, fnWaitFinite, true) != JsNoError)
            {
                workerFailure.store(2);
                JsSetCurrentContext(JS_INVALID_REFERENCE);
                JsDisposeRuntime(rt);
                return;
            }

            // 1) Infinite JS loop
            JsValueRef res = JS_INVALID_REFERENCE;
            JsErrorCode ec = EvalUtf8AllowError("__sigLoop(); var c = 0; while (true) { c++; }", "loop.js", 1, &res);
            if (ec != JsErrorScriptTerminated)
            {
                fprintf(stderr, "JSRT_H1 FAIL: infinite loop returned 0x%x instead of JsErrorScriptTerminated\n", (unsigned)ec);
                workerFailure.store(3);
            }
            if (workerFailure.load() == 0 && VerifyDisabledExceptionApis(rt) != 0)
            {
                workerFailure.store(4);
            }

            // 2) Blocking Atomics.wait(..., Infinity)
            if (workerFailure.load() == 0)
            {
                if (EvalUtf8("var __ia = new Int32Array(new SharedArrayBuffer(16));", "sab_init.js", &res) != 0)
                {
                    workerFailure.store(5);
                }
            }
            if (workerFailure.load() == 0)
            {
                ec = EvalUtf8AllowError("__sigWaitInf(); Atomics.wait(__ia, 0, 0, Infinity);", "wait_inf.js", 2, &res);
                if (ec != JsErrorScriptTerminated)
                {
                    fprintf(stderr, "JSRT_H1 FAIL: Atomics.wait(Infinity) returned 0x%x instead of JsErrorScriptTerminated\n", (unsigned)ec);
                    workerFailure.store(6);
                }
            }
            if (workerFailure.load() == 0 && VerifyDisabledExceptionApis(rt) != 0)
            {
                workerFailure.store(7);
            }

            // 3) Blocking Atomics.wait(..., 60000)
            if (workerFailure.load() == 0)
            {
                ec = EvalUtf8AllowError("__sigWaitFin(); Atomics.wait(__ia, 0, 0, 60000);", "wait_fin.js", 3, &res);
                if (ec != JsErrorScriptTerminated)
                {
                    fprintf(stderr, "JSRT_H1 FAIL: Atomics.wait(60000) returned 0x%x instead of JsErrorScriptTerminated\n", (unsigned)ec);
                    workerFailure.store(8);
                }
            }
            if (workerFailure.load() == 0 && VerifyDisabledExceptionApis(rt) != 0)
            {
                workerFailure.store(9);
            }

            // 4) Verify WaiterList is clean after interrupted waits (notify returns 0, wait not-equal works)
            if (workerFailure.load() == 0)
            {
                if (EvalUtf8("Atomics.notify(__ia, 0, 10) === 0 && Atomics.wait(__ia, 0, 1, 10) === 'not-equal'", "post_wait.js", &res) != 0)
                {
                    workerFailure.store(10);
                }
                else
                {
                    bool ok = false;
                    if (JsBooleanToBool(res, &ok) != JsNoError || !ok)
                    {
                        workerFailure.store(11);
                    }
                }
            }

            JsSetCurrentContext(JS_INVALID_REFERENCE);
            JsDisposeRuntime(rt);
        });

        while (!rtReady.load(std::memory_order_acquire))
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        JsRuntimeHandle targetRt = workerRt.load(std::memory_order_acquire);
        if (targetRt != JS_INVALID_RUNTIME_HANDLE)
        {
            // Interrupt 1: JS infinite loop
            while (!loopSync.entered.load(std::memory_order_acquire) && workerFailure.load() == 0)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            if (workerFailure.load() == 0)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                JsDisableRuntimeExecution(targetRt);
            }

            // Interrupt 2: Atomics.wait(..., Infinity)
            while (!waitInfSync.entered.load(std::memory_order_acquire) && workerFailure.load() == 0)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            if (workerFailure.load() == 0)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
                JsDisableRuntimeExecution(targetRt);
            }

            // Interrupt 3: Atomics.wait(..., 60000)
            while (!waitFiniteSync.entered.load(std::memory_order_acquire) && workerFailure.load() == 0)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            if (workerFailure.load() == 0)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
                JsDisableRuntimeExecution(targetRt);
            }
        }

        worker.join();
        JSRT_H1_CHECK(workerFailure.load() == 0, "worker interrupt test failed");
        return 0;
    }

    // -------------------------------------------------------------------------
    // 6. ESM export * of already-evaluated module, host exception preservation,
    //    and null-module guard
    // -------------------------------------------------------------------------
    struct EsmTestState
    {
        JsModuleRecord baseMod;
        JsModuleRecord asyncFailMod;
        std::vector<std::pair<JsModuleRecord, std::string> > pendingParses;
        std::vector<JsModuleRecord> readyModules;
        std::vector<JsValueRef> microtasks;
        bool notifyReadyCalled;

        EsmTestState()
            : baseMod(JS_INVALID_REFERENCE),
              asyncFailMod(JS_INVALID_REFERENCE),
              notifyReadyCalled(false)
        {
        }
    };

    static EsmTestState* g_esmState = nullptr;

    static void CHAKRA_CALLBACK EsmPromiseContinuation(JsValueRef task, void*)
    {
        if (g_esmState != nullptr)
        {
            JsAddRef(task, nullptr);
            g_esmState->microtasks.push_back(task);
        }
    }

    static JsErrorCode CHAKRA_CALLBACK EsmNotifyReady(JsModuleRecord referencingModule, JsValueRef exceptionVar)
    {
        if (g_esmState != nullptr)
        {
            g_esmState->notifyReadyCalled = true;
            if (exceptionVar == JS_INVALID_REFERENCE)
            {
                JsAddRef(referencingModule, nullptr);
                g_esmState->readyModules.push_back(referencingModule);
            }
        }
        return JsNoError;
    }

    static JsErrorCode CreateCustomError(const char* message, const char* code, JsValueRef* outErr)
    {
        JsValueRef msgRef = JS_INVALID_REFERENCE;
        JsErrorCode ec = JsCreateString(message, strlen(message), &msgRef);
        if (ec != JsNoError) return ec;
        ec = JsCreateError(msgRef, outErr);
        if (ec != JsNoError) return ec;
        if (code != nullptr)
        {
            JsPropertyIdRef codeId = JS_INVALID_REFERENCE;
            JsValueRef codeVal = JS_INVALID_REFERENCE;
            ec = JsCreatePropertyId("code", 4, &codeId);
            if (ec != JsNoError) return ec;
            ec = JsCreateString(code, strlen(code), &codeVal);
            if (ec != JsNoError) return ec;
            ec = JsSetProperty(*outErr, codeId, codeVal, true);
            if (ec != JsNoError) return ec;
        }
        return JsNoError;
    }

    static JsErrorCode HandleEsmFetch(JsModuleRecord referencingModule, JsValueRef specifier, JsModuleRecord* outMod)
    {
        *outMod = JS_INVALID_REFERENCE;
        std::string spec;
        if (!ValueToStdString(specifier, &spec))
        {
            return JsErrorInvalidArgument;
        }
        if (spec == "./base.mjs")
        {
            *outMod = g_esmState->baseMod;
            return JsNoError;
        }
        if (spec == "./reexport.mjs")
        {
            JsModuleRecord mod = JS_INVALID_REFERENCE;
            JsErrorCode ec = JsInitializeModuleRecord(referencingModule, specifier, &mod);
            if (ec != JsNoError) return ec;
            JsAddRef(mod, nullptr);
            g_esmState->pendingParses.push_back(std::make_pair(mod, std::string("export * from './base.mjs'; export const z = 100;")));
            *outMod = mod;
            return JsNoError;
        }
        if (spec == "./missing_static.mjs")
        {
            JsValueRef err = JS_INVALID_REFERENCE;
            if (CreateCustomError("custom static not found", "ERR_MODULE_NOT_FOUND", &err) == JsNoError)
            {
                JsSetException(err);
            }
            return JsErrorScriptException;
        }
        if (spec == "./missing_dynamic.mjs")
        {
            JsValueRef err = JS_INVALID_REFERENCE;
            if (CreateCustomError("custom dynamic not found", "ERR_CUSTOM_DYN", &err) == JsNoError)
            {
                JsSetException(err);
            }
            return JsErrorScriptException;
        }
        if (spec == "./async_fail.mjs")
        {
            JsModuleRecord mod = JS_INVALID_REFERENCE;
            JsErrorCode ec = JsInitializeModuleRecord(referencingModule, specifier, &mod);
            if (ec != JsNoError) return ec;
            JsAddRef(mod, nullptr);
            g_esmState->asyncFailMod = mod;
            *outMod = mod;
            return JsNoError;
        }
        if (spec == "./null_mod.mjs")
        {
            // Deliberately return JsNoError with nullptr dependentModuleRecord!
            *outMod = nullptr;
            return JsNoError;
        }
        return JsErrorInvalidArgument;
    }

    static JsErrorCode CHAKRA_CALLBACK EsmFetchFromModule(
        JsModuleRecord referencingModule, JsValueRef specifier, JsModuleRecord* dependentModuleRecord)
    {
        return HandleEsmFetch(referencingModule, specifier, dependentModuleRecord);
    }

    static JsErrorCode CHAKRA_CALLBACK EsmFetchFromScript(
        JsSourceContext, JsValueRef specifier, JsModuleRecord* dependentModuleRecord)
    {
        return HandleEsmFetch(nullptr, specifier, dependentModuleRecord);
    }

    static int PumpEsm(EsmTestState& st, JsValueRef global, JsSourceContext& nextSrcCtx)
    {
        for (int iter = 0; iter < 64 && (!st.pendingParses.empty() || !st.readyModules.empty() || !st.microtasks.empty()); iter++)
        {
            if (!st.pendingParses.empty())
            {
                std::vector<std::pair<JsModuleRecord, std::string> > parses;
                parses.swap(st.pendingParses);
                for (size_t i = 0; i < parses.size(); i++)
                {
                    JsValueRef err = JS_INVALID_REFERENCE;
                    JsErrorCode ec = JsParseModuleSource(
                        parses[i].first,
                        nextSrcCtx++,
                        reinterpret_cast<BYTE*>(const_cast<char*>(parses[i].second.data())),
                        static_cast<unsigned int>(parses[i].second.size()),
                        JsParseModuleSourceFlags_DataIsUTF8,
                        &err);
                    JsRelease(parses[i].first, nullptr);
                    JSRT_H1_CHECK(ec == JsNoError, "JsParseModuleSource failed in PumpEsm");
                }
            }
            if (!st.readyModules.empty())
            {
                std::vector<JsModuleRecord> ready;
                ready.swap(st.readyModules);
                for (size_t i = 0; i < ready.size(); i++)
                {
                    JsValueRef evalRes = JS_INVALID_REFERENCE;
                    JsErrorCode ec = JsModuleEvaluation(ready[i], &evalRes);
                    JsRelease(ready[i], nullptr);
                    JSRT_H1_CHECK(ec == JsNoError, "JsModuleEvaluation failed in PumpEsm");
                }
            }
            if (!st.microtasks.empty())
            {
                std::vector<JsValueRef> tasks;
                tasks.swap(st.microtasks);
                for (size_t i = 0; i < tasks.size(); i++)
                {
                    JsValueRef unused = JS_INVALID_REFERENCE;
                    JsErrorCode ec = JsCallFunction(tasks[i], &global, 1, &unused);
                    JsRelease(tasks[i], nullptr);
                    JSRT_H1_CHECK(ec == JsNoError, "ESM microtask execution failed");
                }
            }
        }
        return 0;
    }

    static int TestEsmFixes()
    {
        JsRuntimeHandle rt = JS_INVALID_RUNTIME_HANDLE;
        JsContextRef ctx = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt));
        JSRT_H1_CHECK_EC(JsCreateContext(rt, &ctx));
        JSRT_H1_CHECK_EC(JsSetCurrentContext(ctx));

        EsmTestState st;
        g_esmState = &st;
        JsSourceContext nextSrcCtx = 1000;

        JSRT_H1_CHECK_EC(JsSetPromiseContinuationCallback(&EsmPromiseContinuation, nullptr));
        JSRT_H1_CHECK_EC(JsSetModuleHostInfo(nullptr, JsModuleHostInfo_FetchImportedModuleCallback, reinterpret_cast<void*>(&EsmFetchFromModule)));
        JSRT_H1_CHECK_EC(JsSetModuleHostInfo(nullptr, JsModuleHostInfo_FetchImportedModuleFromScriptCallback, reinterpret_cast<void*>(&EsmFetchFromScript)));
        JSRT_H1_CHECK_EC(JsSetModuleHostInfo(nullptr, JsModuleHostInfo_NotifyModuleReadyCallback, reinterpret_cast<void*>(&EsmNotifyReady)));

        JsValueRef global = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsGetGlobalObject(&global));

        // 6a: Parse and evaluate base.mjs FIRST, then dynamically import reexport.mjs (`export * from './base.mjs'`)
        JsValueRef baseSpec = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsCreateString("./base.mjs", 10, &baseSpec));
        JSRT_H1_CHECK_EC(JsInitializeModuleRecord(nullptr, baseSpec, &st.baseMod));
        const char* baseSrc = "export const x = 42; export const y = 7; export default 999;";
        JsValueRef parseErr = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsParseModuleSource(st.baseMod, nextSrcCtx++,
            reinterpret_cast<BYTE*>(const_cast<char*>(baseSrc)),
            static_cast<unsigned int>(strlen(baseSrc)),
            JsParseModuleSourceFlags_DataIsUTF8, &parseErr));
        JSRT_H1_CHECK(PumpEsm(st, global, nextSrcCtx) == 0, "base.mjs evaluation pump");

        JsValueRef ignored = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK(EvalUtf8AllowError(
            "var __reexpOk = false;\n"
            "import('./reexport.mjs').then(function(ns) {\n"
            "  __reexpOk = (ns.x === 42 && ns.y === 7 && ns.z === 100 && !('default' in ns));\n"
            "});\n",
            "reexp_driver.js", nextSrcCtx++, &ignored) == JsNoError, "dynamic import reexport.mjs");
        JSRT_H1_CHECK(PumpEsm(st, global, nextSrcCtx) == 0, "reexport.mjs pump");

        JsValueRef reexpRes = JS_INVALID_REFERENCE;
        bool reexpOk = false;
        JSRT_H1_CHECK(EvalUtf8("__reexpOk", "check_reexp.js", &reexpRes) == 0, "read __reexpOk");
        JSRT_H1_CHECK_EC(JsBooleanToBool(reexpRes, &reexpOk));
        JSRT_H1_CHECK(reexpOk == true, "export * from already-evaluated module in dynamic import() failed");

        // 6b-i: Static import host exception preservation via JsSetException
        JsValueRef parentSpec = JS_INVALID_REFERENCE;
        JsModuleRecord parentMod = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsCreateString("./parent_static.mjs", 19, &parentSpec));
        JSRT_H1_CHECK_EC(JsInitializeModuleRecord(nullptr, parentSpec, &parentMod));
        const char* parentSrc = "import { a } from './missing_static.mjs'; export const v = a;";
        JsValueRef staticErr = JS_INVALID_REFERENCE;
        JsErrorCode staticEc = JsParseModuleSource(parentMod, nextSrcCtx++,
            reinterpret_cast<BYTE*>(const_cast<char*>(parentSrc)),
            static_cast<unsigned int>(strlen(parentSrc)),
            JsParseModuleSourceFlags_DataIsUTF8, &staticErr);
        JSRT_H1_CHECK(staticEc == JsErrorScriptCompile && staticErr != JS_INVALID_REFERENCE,
            "static import fetch error must fail JsParseModuleSource with exception");
        bool hasDanglingExc = true;
        JSRT_H1_CHECK_EC(JsHasException(&hasDanglingExc));
        JSRT_H1_CHECK(hasDanglingExc == false, "static import host exception must be cleared from runtime state");
        JsPropertyIdRef codeId = JS_INVALID_REFERENCE;
        JsPropertyIdRef msgId = JS_INVALID_REFERENCE;
        JsValueRef codeVal = JS_INVALID_REFERENCE;
        JsValueRef msgVal = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsCreatePropertyId("code", 4, &codeId));
        JSRT_H1_CHECK_EC(JsCreatePropertyId("message", 7, &msgId));
        JSRT_H1_CHECK_EC(JsGetProperty(staticErr, codeId, &codeVal));
        JSRT_H1_CHECK_EC(JsGetProperty(staticErr, msgId, &msgVal));
        std::string codeStr, msgStr;
        JSRT_H1_CHECK(ValueToStdString(codeVal, &codeStr) && codeStr == "ERR_MODULE_NOT_FOUND",
            "static import must preserve host error .code");
        JSRT_H1_CHECK(ValueToStdString(msgVal, &msgStr) && msgStr == "custom static not found",
            "static import must preserve host error .message");

        // 6b-ii: Dynamic import() host exception preservation via JsSetException
        JSRT_H1_CHECK(EvalUtf8AllowError(
            "var __dynCode = '', __dynMsg = '';\n"
            "import('./missing_dynamic.mjs').catch(function(e) {\n"
            "  __dynCode = e.code; __dynMsg = e.message;\n"
            "});\n",
            "dyn_err.js", nextSrcCtx++, &ignored) == JsNoError, "dynamic import error driver");
        JSRT_H1_CHECK(PumpEsm(st, global, nextSrcCtx) == 0, "dyn_err pump");
        JsValueRef dynCheck = JS_INVALID_REFERENCE;
        bool dynOk = false;
        JSRT_H1_CHECK(EvalUtf8("__dynCode === 'ERR_CUSTOM_DYN' && __dynMsg === 'custom dynamic not found'", "check_dyn.js", &dynCheck) == 0, "check dyn err");
        JSRT_H1_CHECK_EC(JsBooleanToBool(dynCheck, &dynOk));
        JSRT_H1_CHECK(dynOk == true, "dynamic import() must preserve host JsSetException error");

        // 6b-iii: JsModuleHostInfo_Exception directly rejects pending dynamic import promise
        JSRT_H1_CHECK(EvalUtf8AllowError(
            "var __asyncErr = '';\n"
            "import('./async_fail.mjs').catch(function(e) { __asyncErr = e.message; });\n",
            "async_fail_driver.js", nextSrcCtx++, &ignored) == JsNoError, "async fail driver");
        JSRT_H1_CHECK(st.asyncFailMod != JS_INVALID_REFERENCE, "asyncFailMod must have been fetched");
        JsValueRef asyncCustomErr = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(CreateCustomError("async host failure", "ERR_ASYNC_LOAD", &asyncCustomErr));
        JSRT_H1_CHECK_EC(JsSetModuleHostInfo(st.asyncFailMod, JsModuleHostInfo_Exception, asyncCustomErr));
        JsRelease(st.asyncFailMod, nullptr);
        st.asyncFailMod = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK(PumpEsm(st, global, nextSrcCtx) == 0, "async_fail pump");
        JsValueRef asyncCheck = JS_INVALID_REFERENCE;
        bool asyncOk = false;
        JSRT_H1_CHECK(EvalUtf8("__asyncErr === 'async host failure'", "check_async.js", &asyncCheck) == 0, "check async err");
        JSRT_H1_CHECK_EC(JsBooleanToBool(asyncCheck, &asyncOk));
        JSRT_H1_CHECK(asyncOk == true, "JsModuleHostInfo_Exception must reject pending dynamic import promise");

        // 6c: Null-module guard (host returns JsNoError with nullptr dependentModuleRecord)
        JsValueRef nullParentSpec = JS_INVALID_REFERENCE;
        JsModuleRecord nullParentMod = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsCreateString("./parent_null.mjs", 17, &nullParentSpec));
        JSRT_H1_CHECK_EC(JsInitializeModuleRecord(nullptr, nullParentSpec, &nullParentMod));
        const char* nullParentSrc = "import './null_mod.mjs';";
        JsValueRef nullStaticErr = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK(JsParseModuleSource(nullParentMod, nextSrcCtx++,
            reinterpret_cast<BYTE*>(const_cast<char*>(nullParentSrc)),
            static_cast<unsigned int>(strlen(nullParentSrc)),
            JsParseModuleSourceFlags_DataIsUTF8, &nullStaticErr) == JsErrorScriptCompile && nullStaticErr != JS_INVALID_REFERENCE,
            "static null dependentModuleRecord must cleanly error without crashing");

        JSRT_H1_CHECK(EvalUtf8AllowError(
            "var __nullDynRejected = false;\n"
            "import('./null_mod.mjs').catch(function(e) { __nullDynRejected = (e instanceof Error); });\n",
            "null_dyn.js", nextSrcCtx++, &ignored) == JsNoError, "dynamic null mod driver");
        JSRT_H1_CHECK(PumpEsm(st, global, nextSrcCtx) == 0, "null_dyn pump");
        JsValueRef nullDynCheck = JS_INVALID_REFERENCE;
        bool nullDynOk = false;
        JSRT_H1_CHECK(EvalUtf8("__nullDynRejected === true", "check_null_dyn.js", &nullDynCheck) == 0, "check null dyn");
        JSRT_H1_CHECK_EC(JsBooleanToBool(nullDynCheck, &nullDynOk));
        JSRT_H1_CHECK(nullDynOk == true, "dynamic null dependentModuleRecord must cleanly reject with Error");

        g_esmState = nullptr;
        JSRT_H1_CHECK_EC(JsSetPromiseContinuationCallback(nullptr, nullptr));
        JSRT_H1_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
        JSRT_H1_CHECK_EC(JsDisposeRuntime(rt));
        return 0;
    }

    // -------------------------------------------------------------------------
    // 7. JsVarSerializer / JsVarDeserializer tests
    // -------------------------------------------------------------------------
    struct ScaHostState
    {
        bool failAlloc;
        byte* lastBuffer;
        std::vector<JsSharedArrayBufferContentHandle> sabHandles;
        std::vector<uint32_t> requestedSabIds;

        ScaHostState() : failAlloc(false), lastBuffer(nullptr) {}
    };

    static byte* CHAKRA_CALLBACK ScaRealloc(void* state, byte* oldBuffer, size_t newSize, size_t* allocatedSize)
    {
        ScaHostState* st = static_cast<ScaHostState*>(state);
        if (st->failAlloc)
        {
            if (allocatedSize != nullptr) *allocatedSize = 0;
            return nullptr;
        }
        byte* buf = static_cast<byte*>(realloc(oldBuffer, newSize));
        if (buf != nullptr)
        {
            st->lastBuffer = buf;
            if (allocatedSize != nullptr) *allocatedSize = newSize;
        }
        else if (allocatedSize != nullptr)
        {
            *allocatedSize = 0;
        }
        return buf;
    }

    static bool CHAKRA_CALLBACK ScaWriteHostObject(void*, void*)
    {
        return false;
    }

    static JsValueRef ScaReadHostObject(void*)
    {
        return JS_INVALID_REFERENCE;
    }

    static JsValueRef ScaGetSabFromId(void* state, uint32_t id)
    {
        ScaHostState* st = static_cast<ScaHostState*>(state);
        st->requestedSabIds.push_back(id);
        if (id >= st->sabHandles.size())
        {
            return JS_INVALID_REFERENCE;
        }
        JsValueRef sab = JS_INVALID_REFERENCE;
        if (JsCreateSharedArrayBufferWithSharedContent(st->sabHandles[id], &sab) != JsNoError)
        {
            return JS_INVALID_REFERENCE;
        }
        return sab;
    }

    static int ScaRoundTrip(
        JsValueRef input,
        ScaHostState* state,
        JsValueRef* outResult,
        JsValueRef* serTransfer = nullptr,
        size_t serTransferCount = 0,
        JsValueRef* deserTransfer = nullptr,
        size_t deserTransferCount = 0,
        bool detachAfterSerialize = false)
    {
        JsVarSerializerHandle ser = nullptr;
        JSRT_H1_CHECK_EC(JsVarSerializer(&ScaRealloc, &ScaWriteHostObject, state, &ser));
        if (serTransferCount > 0)
        {
            JSRT_H1_CHECK_EC(JsVarSerializerSetTransferableVars(ser, serTransfer, serTransferCount));
        }
        JSRT_H1_CHECK_EC(JsVarSerializerWriteValue(ser, input));
        if (detachAfterSerialize)
        {
            JSRT_H1_CHECK_EC(JsVarSerializerDetachArrayBuffer(ser));
        }
        byte* data = nullptr;
        size_t dataLen = 0;
        JSRT_H1_CHECK_EC(JsVarSerializerReleaseData(ser, &data, &dataLen));
        JSRT_H1_CHECK_EC(JsVarSerializerFree(ser));
        JSRT_H1_CHECK(data != nullptr && dataLen > 0, "serialized buffer must be non-empty");

        JsVarDeserializerHandle deser = nullptr;
        JSRT_H1_CHECK_EC(JsVarDeserializer(data, dataLen, &ScaReadHostObject, &ScaGetSabFromId, state, &deser));
        if (deserTransferCount > 0)
        {
            JSRT_H1_CHECK_EC(JsVarDeserializerSetTransferableVars(deser, deserTransfer, deserTransferCount));
        }
        JSRT_H1_CHECK_EC(JsVarDeserializerReadValue(deser, outResult));
        JSRT_H1_CHECK_EC(JsVarDeserializerFree(deser));
        free(data);
        state->lastBuffer = nullptr;
        return 0;
    }

    static int TestScaFixes()
    {
        // 7a: Cross-runtime SharedArrayBuffer round-trip via getSharedArrayBufferFromId
        {
            JsRuntimeHandle rtA = JS_INVALID_RUNTIME_HANDLE;
            JsContextRef ctxA = JS_INVALID_REFERENCE;
            JsRuntimeHandle rtB = JS_INVALID_RUNTIME_HANDLE;
            JsContextRef ctxB = JS_INVALID_REFERENCE;
            JSRT_H1_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rtA));
            JSRT_H1_CHECK_EC(JsCreateContext(rtA, &ctxA));
            JSRT_H1_CHECK_EC(JsSetCurrentContext(ctxA));

            JsValueRef sabA = JS_INVALID_REFERENCE;
            JsValueRef payloadA = JS_INVALID_REFERENCE;
            JSRT_H1_CHECK(EvalUtf8(
                "var __sab = new SharedArrayBuffer(32);\n"
                "var __u32 = new Uint32Array(__sab);\n"
                "__u32[0] = 0x12345678;\n"
                "__u32[1] = 0x9ABCDEF0;\n"
                "__sab;", "sca_sab_a.js", &sabA) == 0, "create SAB A");
            JSRT_H1_CHECK(EvalUtf8("({ sab: __sab, view: __u32, alias: __sab })", "sca_payload_a.js", &payloadA) == 0, "create payload A");

            JsSharedArrayBufferContentHandle sabHandle = nullptr;
            JSRT_H1_CHECK_EC(JsGetSharedArrayBufferContent(sabA, &sabHandle));

            ScaHostState st;
            st.sabHandles.push_back(sabHandle);

            JsVarSerializerHandle ser = nullptr;
            JSRT_H1_CHECK_EC(JsVarSerializer(&ScaRealloc, &ScaWriteHostObject, &st, &ser));
            JSRT_H1_CHECK_EC(JsVarSerializerWriteValue(ser, payloadA));
            byte* data = nullptr;
            size_t dataLen = 0;
            JSRT_H1_CHECK_EC(JsVarSerializerReleaseData(ser, &data, &dataLen));
            JSRT_H1_CHECK_EC(JsVarSerializerFree(ser));

            // Switch to Runtime B and deserialize via getSharedArrayBufferFromId
            JSRT_H1_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
            JSRT_H1_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rtB));
            JSRT_H1_CHECK_EC(JsCreateContext(rtB, &ctxB));
            JSRT_H1_CHECK_EC(JsSetCurrentContext(ctxB));

            JsVarDeserializerHandle deser = nullptr;
            JsValueRef payloadB = JS_INVALID_REFERENCE;
            JSRT_H1_CHECK_EC(JsVarDeserializer(data, dataLen, &ScaReadHostObject, &ScaGetSabFromId, &st, &deser));
            JSRT_H1_CHECK_EC(JsVarDeserializerReadValue(deser, &payloadB));
            JSRT_H1_CHECK_EC(JsVarDeserializerFree(deser));
            free(data);

            JSRT_H1_CHECK(st.requestedSabIds.size() == 1 && st.requestedSabIds[0] == 0,
                "getSharedArrayBufferFromId must be invoked once with id 0");

            JsValueRef globalB = JS_INVALID_REFERENCE;
            JsPropertyIdRef pbProp = JS_INVALID_REFERENCE;
            JSRT_H1_CHECK_EC(JsGetGlobalObject(&globalB));
            JSRT_H1_CHECK_EC(JsCreatePropertyId("__pb", 4, &pbProp));
            JSRT_H1_CHECK_EC(JsSetProperty(globalB, pbProp, payloadB, true));
            JsValueRef checkB = JS_INVALID_REFERENCE;
            bool okB = false;
            JSRT_H1_CHECK(EvalUtf8(
                "var ok = (__pb.sab instanceof SharedArrayBuffer) && (__pb.sab === __pb.alias) && "
                "(__pb.view instanceof Uint32Array) && (__pb.view.buffer === __pb.sab) && "
                "(__pb.view[0] === 0x12345678) && (__pb.view[1] === 0x9ABCDEF0);\n"
                "__pb.view[0] = 0xCAFEBABE;\n"
                "ok;", "sca_sab_b.js", &checkB) == 0, "verify SAB B");
            JSRT_H1_CHECK_EC(JsBooleanToBool(checkB, &okB));
            JSRT_H1_CHECK(okB == true, "deserialized SAB graph mismatch");

            // Switch back to Runtime A and confirm mutation is shared!
            JSRT_H1_CHECK_EC(JsSetCurrentContext(ctxA));
            JsValueRef checkA = JS_INVALID_REFERENCE;
            bool okA = false;
            JSRT_H1_CHECK(EvalUtf8("__u32[0] === 0xCAFEBABE", "sca_sab_a_check.js", &checkA) == 0, "verify shared mutation in A");
            JSRT_H1_CHECK_EC(JsBooleanToBool(checkA, &okA));
            JSRT_H1_CHECK(okA == true, "Runtime A must see mutation made through Runtime B deserialized SAB");

            JSRT_H1_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
            JSRT_H1_CHECK_EC(JsReleaseSharedArrayBufferContentHandle(sabHandle));
            JSRT_H1_CHECK_EC(JsDisposeRuntime(rtB));
            JSRT_H1_CHECK_EC(JsDisposeRuntime(rtA));
        }

        // Single-runtime tests for 7b..7f
        JsRuntimeHandle rt = JS_INVALID_RUNTIME_HANDLE;
        JsContextRef ctx = JS_INVALID_REFERENCE;
        JSRT_H1_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt));
        JSRT_H1_CHECK_EC(JsCreateContext(rt, &ctx));
        JSRT_H1_CHECK_EC(JsSetCurrentContext(ctx));

        // 7b: Transferable ArrayBuffer + JsVarSerializerDetachArrayBuffer + detached rejection
        {
            JsValueRef abSrc = JS_INVALID_REFERENCE;
            JsValueRef abDst = JS_INVALID_REFERENCE;
            JsValueRef obj = JS_INVALID_REFERENCE;
            JSRT_H1_CHECK(EvalUtf8(
                "var __abSrc = new ArrayBuffer(16);\n"
                "var __v = new Uint8Array(__abSrc);\n"
                "for (var i = 0; i < 16; i++) __v[i] = i + 10;\n"
                "__abSrc;", "xfer_src.js", &abSrc) == 0, "create xfer src");
            JSRT_H1_CHECK(EvalUtf8("({ buf: __abSrc, sub: new Uint8Array(__abSrc, 4, 4) })", "xfer_obj.js", &obj) == 0, "create xfer obj");

            // Simulate host transfer: externalize src, wrap backing in dst, detach src via JsVarSerializerDetachArrayBuffer
            BYTE* srcBytes = nullptr;
            unsigned int srcLen = 0;
            JSRT_H1_CHECK_EC(JsGetArrayBufferStorage(abSrc, &srcBytes, &srcLen));
            JSRT_H1_CHECK(srcBytes != nullptr && srcLen == 16, "src ArrayBuffer storage");
            JSRT_H1_CHECK_EC(JsCreateArrayBuffer(16, &abDst));
            BYTE* dstBytes = nullptr;
            unsigned int dstLen = 0;
            JSRT_H1_CHECK_EC(JsGetArrayBufferStorage(abDst, &dstBytes, &dstLen));
            memcpy(dstBytes, srcBytes, 16);

            ScaHostState st;
            JsValueRef outObj = JS_INVALID_REFERENCE;
            JsValueRef xferIn[1] = { abSrc };
            JsValueRef xferOut[1] = { abDst };
            JSRT_H1_CHECK(ScaRoundTrip(obj, &st, &outObj, xferIn, 1, xferOut, 1, true) == 0, "transferable round-trip");

            // Source ArrayBuffer must now be detached!
            BYTE* detachedPtr = reinterpret_cast<BYTE*>(0x1);
            unsigned int detachedLen = 99;
            JSRT_H1_CHECK_EC(JsGetArrayBufferStorage(abSrc, &detachedPtr, &detachedLen));
            JSRT_H1_CHECK(detachedPtr == nullptr && detachedLen == 0,
                "JsVarSerializerDetachArrayBuffer must detach transferable ArrayBuffer");

            JsValueRef global = JS_INVALID_REFERENCE;
            JsPropertyIdRef outProp = JS_INVALID_REFERENCE;
            JsPropertyIdRef dstProp = JS_INVALID_REFERENCE;
            JSRT_H1_CHECK_EC(JsGetGlobalObject(&global));
            JSRT_H1_CHECK_EC(JsCreatePropertyId("__xOut", 6, &outProp));
            JSRT_H1_CHECK_EC(JsCreatePropertyId("__xDst", 6, &dstProp));
            JSRT_H1_CHECK_EC(JsSetProperty(global, outProp, outObj, true));
            JSRT_H1_CHECK_EC(JsSetProperty(global, dstProp, abDst, true));
            JsValueRef checkRes = JS_INVALID_REFERENCE;
            bool ok = false;
            JSRT_H1_CHECK(EvalUtf8(
                "__xOut.buf === __xDst && __xOut.sub.buffer === __xDst && "
                "__xOut.sub.byteOffset === 4 && __xOut.sub.length === 4 && "
                "__xOut.sub[0] === 14 && __xOut.sub[3] === 17", "xfer_check.js", &checkRes) == 0, "check xfer");
            JSRT_H1_CHECK_EC(JsBooleanToBool(checkRes, &ok));
            JSRT_H1_CHECK(ok == true, "transferred ArrayBuffer view mismatch");

            // Passing already-detached ArrayBuffer to SetTransferableVars -> JsTransferableAlreadyDetached
            JsVarSerializerHandle ser2 = nullptr;
            JSRT_H1_CHECK_EC(JsVarSerializer(&ScaRealloc, &ScaWriteHostObject, &st, &ser2));
            JSRT_H1_CHECK(JsVarSerializerSetTransferableVars(ser2, xferIn, 1) == JsTransferableAlreadyDetached,
                "detached transferable must return JsTransferableAlreadyDetached");
            // Non-ArrayBuffer transferable -> JsTransferableNotSupported (no Debug Assert!)
            JsValueRef nonAb = JS_INVALID_REFERENCE;
            JSRT_H1_CHECK_EC(JsCreateObject(&nonAb));
            JsValueRef badXfer[1] = { nonAb };
            JSRT_H1_CHECK(JsVarSerializerSetTransferableVars(ser2, badXfer, 1) == JsTransferableNotSupported,
                "non-ArrayBuffer transferable must return JsTransferableNotSupported");
            // Serializing a detached ArrayBuffer -> JsErrorScriptException (no UB/abort!)
            JSRT_H1_CHECK(JsVarSerializerWriteValue(ser2, abSrc) == JsErrorScriptException,
                "serializing detached ArrayBuffer must return JsErrorScriptException");
            JsValueRef detExc = JS_INVALID_REFERENCE;
            JSRT_H1_CHECK_EC(JsGetAndClearException(&detExc));
            JSRT_H1_CHECK(detExc != JS_INVALID_REFERENCE, "detached ArrayBuffer must record JS exception");
            JSRT_H1_CHECK_EC(JsVarSerializerFree(ser2));
            if (st.lastBuffer != nullptr) { free(st.lastBuffer); st.lastBuffer = nullptr; }
        }

        // 7c: BigInt, boxed Object(BigInt), BigInt64Array, BigUint64Array
        {
            JsValueRef input = JS_INVALID_REFERENCE;
            JSRT_H1_CHECK(EvalUtf8(
                "var __biAb = new ArrayBuffer(32);\n"
                "var __bi64 = new BigInt64Array(__biAb);\n"
                "__bi64[0] = -9223372036854775808n;\n"
                "__bi64[1] = 0n;\n"
                "__bi64[2] = 9223372036854775807n;\n"
                "__bi64[3] = -42n;\n"
                "var __bu64 = new BigUint64Array([0n, 18446744073709551615n, 0x0123456789ABCDEFn]);\n"
                "({\n"
                "  z: 0n,\n"
                "  negOne: -1n,\n"
                "  posOne: 1n,\n"
                "  u64Plus: 18446744073709551617n,\n"
                "  hugeNeg: -((1n << 200n) + 123456789012345678901234567890n),\n"
                "  boxed: Object(-98765432109876543210n),\n"
                "  i64: __bi64,\n"
                "  i64Sub: new BigInt64Array(__biAb, 8, 2),\n"
                "  u64: __bu64\n"
                "});", "sca_bigint.js", &input) == 0, "create BigInt payload");

            ScaHostState st;
            JsValueRef output = JS_INVALID_REFERENCE;
            JSRT_H1_CHECK(ScaRoundTrip(input, &st, &output) == 0, "BigInt SCA round-trip");

            JsValueRef global = JS_INVALID_REFERENCE;
            JsPropertyIdRef outProp = JS_INVALID_REFERENCE;
            JSRT_H1_CHECK_EC(JsGetGlobalObject(&global));
            JSRT_H1_CHECK_EC(JsCreatePropertyId("__biOut", 7, &outProp));
            JSRT_H1_CHECK_EC(JsSetProperty(global, outProp, output, true));

            JsValueRef checkRes = JS_INVALID_REFERENCE;
            bool ok = false;
            JSRT_H1_CHECK(EvalUtf8(
                "__biOut.z === 0n && "
                "__biOut.negOne === -1n && "
                "__biOut.posOne === 1n && "
                "__biOut.u64Plus === 18446744073709551617n && "
                "__biOut.hugeNeg === -((1n << 200n) + 123456789012345678901234567890n) && "
                "(typeof __biOut.boxed === 'object') && (__biOut.boxed instanceof BigInt) && (__biOut.boxed.valueOf() === -98765432109876543210n) && "
                "(__biOut.i64 instanceof BigInt64Array) && __biOut.i64.length === 4 && "
                "__biOut.i64[0] === -9223372036854775808n && __biOut.i64[2] === 9223372036854775807n && __biOut.i64[3] === -42n && "
                "(__biOut.i64Sub instanceof BigInt64Array) && __biOut.i64Sub.buffer === __biOut.i64.buffer && "
                "__biOut.i64Sub.byteOffset === 8 && __biOut.i64Sub[0] === 0n && __biOut.i64Sub[1] === 9223372036854775807n && "
                "(__biOut.u64 instanceof BigUint64Array) && __biOut.u64.length === 3 && "
                "__biOut.u64[0] === 0n && __biOut.u64[1] === 18446744073709551615n && __biOut.u64[2] === 0x0123456789ABCDEFn",
                "sca_bigint_check.js", &checkRes) == 0, "verify BigInt payload");
            JSRT_H1_CHECK_EC(JsBooleanToBool(checkRes, &ok));
            JSRT_H1_CHECK(ok == true, "BigInt / BigInt64Array / BigUint64Array SCA round-trip mismatch");
        }

        // 7d: Unsupported types -> clean JS exception (no fallthrough off noreturn!)
        {
            const char* unsupportedExprs[] = {
                "(function(){})",
                "Symbol('nope')",
                "new Proxy({}, {})",
                "Promise.resolve(1)",
                "new WeakMap()"
            };
            for (size_t i = 0; i < sizeof(unsupportedExprs) / sizeof(unsupportedExprs[0]); i++)
            {
                JsValueRef val = JS_INVALID_REFERENCE;
                JSRT_H1_CHECK(EvalUtf8(unsupportedExprs[i], "unsup.js", &val) == 0, "eval unsupported value");
                ScaHostState st;
                JsVarSerializerHandle ser = nullptr;
                JSRT_H1_CHECK_EC(JsVarSerializer(&ScaRealloc, &ScaWriteHostObject, &st, &ser));
                JsErrorCode ec = JsVarSerializerWriteValue(ser, val);
                JSRT_H1_CHECK(ec == JsErrorScriptException, "unsupported type must return JsErrorScriptException");
                JsValueRef exc = JS_INVALID_REFERENCE;
                JSRT_H1_CHECK_EC(JsGetAndClearException(&exc));
                JSRT_H1_CHECK(exc != JS_INVALID_REFERENCE, "unsupported type must record JS Error");
                JSRT_H1_CHECK_EC(JsVarSerializerFree(ser));
                if (st.lastBuffer != nullptr) { free(st.lastBuffer); st.lastBuffer = nullptr; }
            }
        }

        // 7e: Corrupt & truncated byte streams -> clean JS exception (no overread/crash/OOM!)
        {
            const uint32_t validVer = 0x01000000u; // MAKELONG(0, MAKEWORD(0, 1))
            const uint32_t futureVer = 0x63000000u; // major=99
            const uint32_t zeroVer = 0x00000000u;
            const uint32_t corrupt1[] = { zeroVer, 3u }; // version 0
            const uint32_t corrupt2[] = { futureVer, 3u }; // version 99
            const uint32_t corrupt3[] = { validVer, 0xDEADBEEFu }; // unknown tag
            const uint32_t corrupt4[] = { validVer, 60u, 0x7FFFFFFFu }; // SCA_ArrayBuffer huge length
            const uint32_t corrupt5[] = { validVer, 8u, 5u, 0x00410042u }; // SCA_StringValue odd byteLen
            const uint32_t corrupt6[] = { validVer, 8u, 0x7FFFFFFEu }; // SCA_StringValue huge byteLen
            const uint32_t corrupt7[] = { validVer, 11u, 0u, 0x00FFFFFFu }; // SCA_BigIntValue truncated huge units
            const uint32_t corrupt8[] = { validVer, 11u, 2u, 0u }; // SCA_BigIntValue invalid signFlag=2
            const uint32_t corrupt9[] = { validVer, 80u, 0xFFFFFFFFu }; // SCA_Map negative size
            const uint32_t corrupt10[] = { validVer, 28u, 99u }; // SCA_Transferable out-of-range
            const uint32_t corrupt11[] = { validVer, 1u, 9999u }; // SCA_Reference invalid offset
            const uint32_t corrupt12[] = { validVer, 50u, 0x10000000u }; // SCA_DenseArray huge length
            const uint32_t corrupt13[] = { validVer, 82u, 42u }; // SCA_SharedArrayBuffer unknown id 42
            const byte trunc2[2] = { 0x00, 0x01 };

            struct CorruptCase { const void* ptr; size_t len; };
            CorruptCase cases[] = {
                { trunc2, 0 },
                { trunc2, sizeof(trunc2) },
                { corrupt1, sizeof(corrupt1) },
                { corrupt2, sizeof(corrupt2) },
                { corrupt3, sizeof(corrupt3) },
                { corrupt4, sizeof(corrupt4) },
                { corrupt5, sizeof(corrupt5) },
                { corrupt6, sizeof(corrupt6) },
                { corrupt7, sizeof(corrupt7) },
                { corrupt8, sizeof(corrupt8) },
                { corrupt9, sizeof(corrupt9) },
                { corrupt10, sizeof(corrupt10) },
                { corrupt11, sizeof(corrupt11) },
                { corrupt12, sizeof(corrupt12) },
                { corrupt13, sizeof(corrupt13) },
            };

            for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
            {
                ScaHostState st;
                JsVarDeserializerHandle deser = nullptr;
                JSRT_H1_CHECK_EC(JsVarDeserializer(const_cast<void*>(cases[i].ptr), cases[i].len,
                    &ScaReadHostObject, &ScaGetSabFromId, &st, &deser));
                JsValueRef val = JS_INVALID_REFERENCE;
                JsErrorCode ec = JsVarDeserializerReadValue(deser, &val);
                JSRT_H1_CHECK(ec == JsErrorScriptException, "corrupt SCA stream must return JsErrorScriptException");
                JsValueRef exc = JS_INVALID_REFERENCE;
                JSRT_H1_CHECK_EC(JsGetAndClearException(&exc));
                JSRT_H1_CHECK(exc != JS_INVALID_REFERENCE, "corrupt SCA stream must record JS Error");
                JSRT_H1_CHECK_EC(JsVarDeserializerFree(deser));
            }

            // Out-of-bounds ReadRawBytes / ReadBytes must return JsErrorInvalidArgument cleanly
            ScaHostState st;
            JsVarDeserializerHandle deser = nullptr;
            JSRT_H1_CHECK_EC(JsVarDeserializer(const_cast<byte*>(trunc2), sizeof(trunc2),
                &ScaReadHostObject, &ScaGetSabFromId, &st, &deser));
            void* rawPtr = nullptr;
            JSRT_H1_CHECK(JsVarDeserializerReadRawBytes(deser, 16, &rawPtr) == JsErrorInvalidArgument,
                "out-of-bounds JsVarDeserializerReadRawBytes must return JsErrorInvalidArgument");
            byte outBuf[16];
            void* outBufPtr = outBuf;
            JSRT_H1_CHECK(JsVarDeserializerReadBytes(deser, 16, &outBufPtr) == JsErrorInvalidArgument,
                "out-of-bounds JsVarDeserializerReadBytes must return JsErrorInvalidArgument");
            JSRT_H1_CHECK_EC(JsVarDeserializerFree(deser));
        }

        // 7f: ChakraCoreStreamWriter::ExtendBuffer OOM -> JsErrorOutOfMemory (no process abort!)
        {
            ScaHostState st;
            st.failAlloc = true;
            JsVarSerializerHandle ser = nullptr;
            JSRT_H1_CHECK_EC(JsVarSerializer(&ScaRealloc, &ScaWriteHostObject, &st, &ser));
            JsValueRef val = JS_INVALID_REFERENCE;
            JSRT_H1_CHECK_EC(JsIntToNumber(123, &val));
            JsErrorCode ec = JsVarSerializerWriteValue(ser, val);
            JSRT_H1_CHECK(ec == JsErrorOutOfMemory, "ExtendBuffer OOM must return JsErrorOutOfMemory instead of aborting");
            JSRT_H1_CHECK_EC(JsVarSerializerFree(ser));
        }

        JSRT_H1_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
        JSRT_H1_CHECK_EC(JsDisposeRuntime(rt));
        return 0;
    }

    static int RunAll()
    {
        if (TestProxyExternalData() != 0) return 1;
        if (TestPropertyIdSymbolIterator() != 0) return 1;
        if (TestJsrtNullGuardsAndContextRestore() != 0) return 1;
        if (TestSharedArrayBufferHandleRelease() != 0) return 1;
        if (TestDisableExecutionAndAtomicsWait() != 0) return 1;
        if (TestEsmFixes() != 0) return 1;
        if (TestScaFixes() != 0) return 1;
        return 0;
    }
}
