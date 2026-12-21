//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#pragma once

#include "ChakraCore.h"
#include <stdint.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <string.h>
#include <vector>

namespace JsrtH1bApisTests
{
    inline int Fail(const char* name, const char* msg)
    {
        fprintf(stderr, "FAIL [%s]: %s\n", name, msg);
        return 1;
    }

    inline int FailCode(const char* name, const char* expr, JsErrorCode got, JsErrorCode expected)
    {
        fprintf(stderr, "FAIL [%s]: %s returned 0x%x (expected 0x%x)\n",
            name, expr, static_cast<unsigned>(got), static_cast<unsigned>(expected));
        return 1;
    }

    inline bool RunEval(const char* src, const char* url, JsValueRef* outResult)
    {
        JsValueRef srcVal = JS_INVALID_REFERENCE;
        JsValueRef urlVal = JS_INVALID_REFERENCE;
        if (JsCreateString(src, strlen(src), &srcVal) != JsNoError) return false;
        if (JsCreateString(url, strlen(url), &urlVal) != JsNoError) return false;
        JsValueRef tmp = JS_INVALID_REFERENCE;
        JsErrorCode ec = JsRun(srcVal, JS_SOURCE_CONTEXT_NONE, urlVal, JsParseScriptAttributeNone, &tmp);
        if (outResult != nullptr) *outResult = tmp;
        return ec == JsNoError;
    }

    inline bool CopyJsString(JsValueRef val, std::string* out)
    {
        size_t len = 0;
        if (JsCopyString(val, nullptr, 0, &len) != JsNoError) return false;
        out->assign(len, '\0');
        if (len > 0)
        {
            size_t written = 0;
            if (JsCopyString(val, &(*out)[0], len, &written) != JsNoError) return false;
            out->resize(written);
        }
        return true;
    }

    inline int TestVersionAndCapabilities()
    {
        const char* T = "TestVersionAndCapabilities";

        // Works without any runtime or active context.
        unsigned int maj = 0, min = 0, pat = 0;
        const char* commit = nullptr;
        JsErrorCode ec = JsGetVersion(&maj, &min, &pat, &commit);
        if (ec != JsNoError) return FailCode(T, "JsGetVersion", ec, JsNoError);
        if (maj != 1 || min != 13 || pat != 0)
        {
            return Fail(T, "unexpected version numbers (expected 1.13.0)");
        }
        if (commit == nullptr || commit[0] == '\0')
        {
            return Fail(T, "expected non-empty gitCommit string");
        }

        // Optional gitCommit == nullptr must succeed.
        ec = JsGetVersion(&maj, &min, &pat, nullptr);
        if (ec != JsNoError) return FailCode(T, "JsGetVersion(null commit)", ec, JsNoError);

        // Null required outputs must fail with JsErrorNullArgument.
        ec = JsGetVersion(nullptr, &min, &pat, nullptr);
        if (ec != JsErrorNullArgument) return FailCode(T, "JsGetVersion(null major)", ec, JsErrorNullArgument);
        ec = JsGetVersion(&maj, nullptr, &pat, nullptr);
        if (ec != JsErrorNullArgument) return FailCode(T, "JsGetVersion(null minor)", ec, JsErrorNullArgument);
        ec = JsGetVersion(&maj, &min, nullptr, nullptr);
        if (ec != JsErrorNullArgument) return FailCode(T, "JsGetVersion(null patch)", ec, JsErrorNullArgument);

        // JsGetRuntimeCapabilities works without runtime/context.
        uint64_t caps = 0;
        ec = JsGetRuntimeCapabilities(&caps);
        if (ec != JsNoError) return FailCode(T, "JsGetRuntimeCapabilities", ec, JsNoError);
        if ((caps & JsRuntimeCapabilityNodeApi) == 0)
        {
            return Fail(T, "expected JsRuntimeCapabilityNodeApi");
        }
        if ((caps & JsRuntimeCapabilityDebugger) == 0)
        {
            return Fail(T, "expected JsRuntimeCapabilityDebugger");
        }
        if ((caps & JsRuntimeCapabilitySharedArrayBuffer) == 0)
        {
            return Fail(T, "expected JsRuntimeCapabilitySharedArrayBuffer");
        }
        if ((caps & JsRuntimeCapabilityDebugBuild) != 0 &&
            (caps & JsRuntimeCapabilityTestBuild) != 0)
        {
            return Fail(T, "DebugBuild and TestBuild flags must be mutually exclusive");
        }
        if ((caps & JsRuntimeCapabilityWasm2) != 0 &&
            (caps & JsRuntimeCapabilityWasm) == 0)
        {
            return Fail(T, "Wasm2 implies Wasm");
        }

        ec = JsGetRuntimeCapabilities(nullptr);
        if (ec != JsErrorNullArgument) return FailCode(T, "JsGetRuntimeCapabilities(null)", ec, JsErrorNullArgument);

        return 0;
    }

    inline int TestBigIntApis()
    {
        const char* T = "TestBigIntApis";
        JsRuntimeHandle rt = JS_INVALID_RUNTIME_HANDLE;
        JsContextRef ctx = JS_INVALID_REFERENCE;
        if (JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt) != JsNoError) return Fail(T, "create runtime");
        if (JsCreateContext(rt, &ctx) != JsNoError) return Fail(T, "create context");
        if (JsSetCurrentContext(ctx) != JsNoError) return Fail(T, "set context");

        // JsGetValueType classifies primitive BigInt as JsBigInt and boxed BigInt as JsObject.
        JsValueRef prim = JS_INVALID_REFERENCE;
        JsValueRef boxed = JS_INVALID_REFERENCE;
        if (!RunEval("42n", "bi.js", &prim)) return Fail(T, "eval 42n");
        if (!RunEval("Object(42n)", "bi.js", &boxed)) return Fail(T, "eval Object(42n)");

        JsValueType vt = JsUndefined;
        if (JsGetValueType(prim, &vt) != JsNoError || vt != JsBigInt) return Fail(T, "42n must be JsBigInt");
        if (JsGetValueType(boxed, &vt) != JsNoError || vt != JsObject) return Fail(T, "Object(42n) must be JsObject");

        // Non-BigInt and boxed BigInt rejected by extractors.
        int64_t i64 = 0;
        uint64_t u64 = 0;
        size_t wc = 0;
        bool lossless = false;
        if (JsBigIntToInt64(boxed, &i64, &lossless) != JsErrorInvalidArgument) return Fail(T, "boxed BigInt ToInt64 must fail");
        if (JsBigIntToUint64(boxed, &u64, &lossless) != JsErrorInvalidArgument) return Fail(T, "boxed BigInt ToUint64 must fail");
        if (JsBigIntGetWordCount(boxed, &wc) != JsErrorInvalidArgument) return Fail(T, "boxed BigInt GetWordCount must fail");
        if (JsBigIntToWords(boxed, nullptr, &wc, nullptr) != JsErrorInvalidArgument) return Fail(T, "boxed BigInt ToWords must fail");

        // Tamper with globalThis.BigInt and Object.prototype.toString to prove immunity.
        if (!RunEval("globalThis.BigInt = undefined; Object.prototype.toString = function() { throw new Error('tampered'); };", "tamper.js", nullptr))
        {
            return Fail(T, "tamper globals");
        }

        // int64 round-trips: 0, 1, -1, INT64_MAX, INT64_MIN.
        const int64_t i64Cases[] = { 0, 1, -1, 1234567890123456789LL, INT64_MAX, INT64_MIN };
        for (size_t i = 0; i < sizeof(i64Cases) / sizeof(i64Cases[0]); ++i)
        {
            JsValueRef bi = JS_INVALID_REFERENCE;
            if (JsCreateBigIntFromInt64(i64Cases[i], &bi) != JsNoError) return Fail(T, "CreateBigIntFromInt64");
            if (JsGetValueType(bi, &vt) != JsNoError || vt != JsBigInt) return Fail(T, "type JsBigInt");
            int64_t out = 0;
            lossless = false;
            if (JsBigIntToInt64(bi, &out, &lossless) != JsNoError) return Fail(T, "BigIntToInt64");
            if (out != i64Cases[i] || !lossless) return Fail(T, "int64 roundtrip mismatch");

            uint64_t uout = 0;
            bool uLossless = false;
            if (JsBigIntToUint64(bi, &uout, &uLossless) != JsNoError) return Fail(T, "BigIntToUint64 on i64");
            if (uout != static_cast<uint64_t>(i64Cases[i])) return Fail(T, "u64 low bits mismatch");
            if (uLossless != (i64Cases[i] >= 0)) return Fail(T, "u64 lossless flag mismatch");
        }

        // uint64 round-trips: 0, 1, INT64_MAX, UINT64_MAX.
        const uint64_t u64Cases[] = { 0ull, 1ull, static_cast<uint64_t>(INT64_MAX), UINT64_MAX };
        for (size_t i = 0; i < sizeof(u64Cases) / sizeof(u64Cases[0]); ++i)
        {
            JsValueRef bi = JS_INVALID_REFERENCE;
            if (JsCreateBigIntFromUint64(u64Cases[i], &bi) != JsNoError) return Fail(T, "CreateBigIntFromUint64");
            uint64_t out = 0;
            lossless = false;
            if (JsBigIntToUint64(bi, &out, &lossless) != JsNoError) return Fail(T, "BigIntToUint64");
            if (out != u64Cases[i] || !lossless) return Fail(T, "uint64 roundtrip mismatch");

            int64_t iout = 0;
            bool iLossless = false;
            if (JsBigIntToInt64(bi, &iout, &iLossless) != JsNoError) return Fail(T, "BigIntToInt64 on u64");
            if (iout != static_cast<int64_t>(u64Cases[i])) return Fail(T, "i64 low bits mismatch");
            if (iLossless != (u64Cases[i] <= static_cast<uint64_t>(INT64_MAX))) return Fail(T, "i64 lossless flag mismatch");
        }

        // Zero words with negative signBit canonicalizes to 0n (signBit=0, wordCount=0).
        {
            JsValueRef zeroBi = JS_INVALID_REFERENCE;
            if (JsCreateBigIntFromWords(1, 0, nullptr, &zeroBi) != JsNoError) return Fail(T, "CreateFromWords(0)");
            int sign = 99;
            size_t count = 4;
            uint64_t buf[4] = { 1, 2, 3, 4 };
            if (JsBigIntGetWordCount(zeroBi, &wc) != JsNoError || wc != 0) return Fail(T, "0n wordCount != 0");
            if (JsBigIntToWords(zeroBi, &sign, &count, buf) != JsNoError) return Fail(T, "0n ToWords");
            if (sign != 0 || count != 0) return Fail(T, "0n must normalize sign=0, count=0");
        }

        // Trimming high zero words + 3-word positive & negative round-trips.
        {
            const uint64_t wordsIn[5] = { 0x1122334455667788ull, 0x99AABBCCDDEEFF00ull, 0x0000000000000001ull, 0ull, 0ull };
            JsValueRef negBi = JS_INVALID_REFERENCE;
            if (JsCreateBigIntFromWords(1, 5, wordsIn, &negBi) != JsNoError) return Fail(T, "CreateFromWords(3 trimmed)");
            if (JsBigIntGetWordCount(negBi, &wc) != JsNoError || wc != 3) return Fail(T, "trimmed wordCount != 3");

            // Low-64 extraction reports lossless == false and two's-complement low 64 bits.
            int64_t loSigned = 0;
            lossless = true;
            if (JsBigIntToInt64(negBi, &loSigned, &lossless) != JsNoError) return Fail(T, "3-word ToInt64");
            if (lossless || static_cast<uint64_t>(loSigned) != (0ull - wordsIn[0])) return Fail(T, "3-word neg low64 mismatch");

            // Truncated buffer copy (capacity 1 on 3-word BigInt).
            int sign = 0;
            size_t cap = 1;
            uint64_t partial[1] = { 0 };
            if (JsBigIntToWords(negBi, &sign, &cap, partial) != JsNoError) return Fail(T, "partial ToWords");
            if (sign != 1 || cap != 3 || partial[0] != wordsIn[0]) return Fail(T, "partial ToWords mismatch");

            // Full extraction.
            uint64_t full[3] = { 0, 0, 0 };
            cap = 3;
            sign = 0;
            if (JsBigIntToWords(negBi, &sign, &cap, full) != JsNoError) return Fail(T, "full ToWords");
            if (sign != 1 || cap != 3 ||
                full[0] != wordsIn[0] || full[1] != wordsIn[1] || full[2] != wordsIn[2])
            {
                return Fail(T, "full 3-word ToWords mismatch");
            }
        }

        // Large 100-word BigInt (exercises heap AutoArrayPtr path > 64 words).
        {
            std::vector<uint64_t> bigIn(100);
            for (size_t i = 0; i < bigIn.size(); ++i)
            {
                bigIn[i] = 0xA5A5000000000001ull + (i * 0x100000001ull);
            }
            JsValueRef bigVal = JS_INVALID_REFERENCE;
            if (JsCreateBigIntFromWords(0, bigIn.size(), bigIn.data(), &bigVal) != JsNoError)
            {
                return Fail(T, "CreateFromWords(100)");
            }
            size_t gotWords = 0;
            if (JsBigIntGetWordCount(bigVal, &gotWords) != JsNoError || gotWords != 100)
            {
                return Fail(T, "100-word GetWordCount mismatch");
            }
            std::vector<uint64_t> bigOut(100, 0);
            int sign = -1;
            size_t cap = bigOut.size();
            if (JsBigIntToWords(bigVal, &sign, &cap, bigOut.data()) != JsNoError)
            {
                return Fail(T, "100-word ToWords");
            }
            if (sign != 0 || cap != 100 || bigOut != bigIn)
            {
                return Fail(T, "100-word roundtrip mismatch");
            }
        }

        // Null words with non-zero wordCount -> JsErrorNullArgument.
        {
            JsValueRef dummy = JS_INVALID_REFERENCE;
            if (JsCreateBigIntFromWords(0, 1, nullptr, &dummy) != JsErrorNullArgument)
            {
                return Fail(T, "CreateFromWords(1, nullptr) must fail");
            }
        }

        JsSetCurrentContext(JS_INVALID_REFERENCE);
        JsDisposeRuntime(rt);
        return 0;
    }

    struct SynthHostState
    {
        JsModuleRecord synthBasic = JS_INVALID_REFERENCE;
        JsModuleRecord synthDyn = JS_INVALID_REFERENCE;
        JsModuleRecord synthJson = JS_INVALID_REFERENCE;
        JsModuleRecord synthFailDyn = JS_INVALID_REFERENCE;
        JsModuleRecord synthFailStatic = JS_INVALID_REFERENCE;
        JsModuleRecord reexportMod = JS_INVALID_REFERENCE;
        int basicEvalCount = 0;
        int dynEvalCount = 0;
        int jsonEvalCount = 0;
        int failDynEvalCount = 0;
        int failStaticEvalCount = 0;
        std::vector<JsValueRef> microtasks;
    };

    inline JsErrorCode CHAKRA_CALLBACK EvalBasicSynth(JsModuleRecord mod, void* state)
    {
        SynthHostState* st = static_cast<SynthHostState*>(state);
        st->basicEvalCount++;
        JsValueRef kDef = JS_INVALID_REFERENCE, kX = JS_INVALID_REFERENCE, kY = JS_INVALID_REFERENCE;
        JsValueRef vDef = JS_INVALID_REFERENCE, vX = JS_INVALID_REFERENCE, vY = JS_INVALID_REFERENCE;
        if (JsCreateString("default", 7, &kDef) != JsNoError) return JsErrorFatal;
        if (JsCreateString("x", 1, &kX) != JsNoError) return JsErrorFatal;
        if (JsCreateString("y", 1, &kY) != JsNoError) return JsErrorFatal;
        if (JsCreateString("synth-default", 13, &vDef) != JsNoError) return JsErrorFatal;
        if (JsIntToNumber(10, &vX) != JsNoError) return JsErrorFatal;
        if (JsIntToNumber(20, &vY) != JsNoError) return JsErrorFatal;
        if (JsSetSyntheticModuleExport(mod, kDef, vDef) != JsNoError) return JsErrorFatal;
        if (JsSetSyntheticModuleExport(mod, kX, vX) != JsNoError) return JsErrorFatal;
        if (JsSetSyntheticModuleExport(mod, kY, vY) != JsNoError) return JsErrorFatal;
        return JsNoError;
    }

    inline JsErrorCode CHAKRA_CALLBACK EvalDynSynth(JsModuleRecord mod, void* state)
    {
        SynthHostState* st = static_cast<SynthHostState*>(state);
        st->dynEvalCount++;
        JsValueRef kAnswer = JS_INVALID_REFERENCE, vAnswer = JS_INVALID_REFERENCE;
        if (JsCreateString("answer", 6, &kAnswer) != JsNoError) return JsErrorFatal;
        if (JsIntToNumber(42, &vAnswer) != JsNoError) return JsErrorFatal;
        return JsSetSyntheticModuleExport(mod, kAnswer, vAnswer);
    }

    inline JsErrorCode CHAKRA_CALLBACK EvalJsonSynth(JsModuleRecord mod, void* state)
    {
        SynthHostState* st = static_cast<SynthHostState*>(state);
        st->jsonEvalCount++;
        // Construct JSON-parsed object natively without calling globalThis.JSON.parse.
        JsValueRef obj = JS_INVALID_REFERENCE;
        JsPropertyIdRef pid = JS_INVALID_REFERENCE;
        JsValueRef val = JS_INVALID_REFERENCE;
        JsValueRef kDef = JS_INVALID_REFERENCE;
        if (JsCreateObject(&obj) != JsNoError) return JsErrorFatal;
        if (JsCreatePropertyId("safe", 4, &pid) != JsNoError) return JsErrorFatal;
        if (JsIntToNumber(777, &val) != JsNoError) return JsErrorFatal;
        if (JsSetProperty(obj, pid, val, true) != JsNoError) return JsErrorFatal;
        if (JsCreateString("default", 7, &kDef) != JsNoError) return JsErrorFatal;
        return JsSetSyntheticModuleExport(mod, kDef, obj);
    }

    inline JsErrorCode CHAKRA_CALLBACK EvalThrowSynth(JsModuleRecord mod, void* state)
    {
        (void)mod;
        int* counter = static_cast<int*>(state);
        if (counter != nullptr) (*counter)++;
        JsValueRef msg = JS_INVALID_REFERENCE;
        JsValueRef err = JS_INVALID_REFERENCE;
        if (JsCreateString("synthetic-boom", 14, &msg) == JsNoError &&
            JsCreateTypeError(msg, &err) == JsNoError)
        {
            JsSetException(err);
        }
        return JsErrorScriptException;
    }

    inline JsErrorCode CHAKRA_CALLBACK SynthFetchModule(
        JsModuleRecord referencingModule,
        JsValueRef specifier,
        JsModuleRecord* dependentModuleRecord)
    {
        (void)referencingModule;
        JsContextRef ctx = JS_INVALID_REFERENCE;
        void* data = nullptr;
        if (JsGetCurrentContext(&ctx) != JsNoError || JsGetContextData(ctx, &data) != JsNoError || data == nullptr)
        {
            return JsErrorFatal;
        }
        SynthHostState* st = static_cast<SynthHostState*>(data);
        std::string spec;
        if (!CopyJsString(specifier, &spec)) return JsErrorInvalidArgument;

        if (spec == "node:synthetic")
        {
            *dependentModuleRecord = st->synthBasic;
            return JsNoError;
        }
        if (spec == "node:synthetic-dyn")
        {
            *dependentModuleRecord = st->synthDyn;
            return JsNoError;
        }
        if (spec == "data.json")
        {
            *dependentModuleRecord = st->synthJson;
            return JsNoError;
        }
        if (spec == "node:synthetic-fail-dyn")
        {
            *dependentModuleRecord = st->synthFailDyn;
            return JsNoError;
        }
        if (spec == "node:synthetic-fail-static")
        {
            *dependentModuleRecord = st->synthFailStatic;
            return JsNoError;
        }
        if (spec == "./reexport.mjs")
        {
            *dependentModuleRecord = st->reexportMod;
            return JsNoError;
        }
        return JsErrorInvalidArgument;
    }

    inline JsErrorCode CHAKRA_CALLBACK SynthFetchFromScript(
        JsSourceContext dwReferencingSourceContext,
        JsValueRef specifier,
        JsModuleRecord* dependentModuleRecord)
    {
        (void)dwReferencingSourceContext;
        return SynthFetchModule(JS_INVALID_REFERENCE, specifier, dependentModuleRecord);
    }

    inline JsErrorCode CHAKRA_CALLBACK SynthNotifyReady(
        JsModuleRecord referencingModule,
        JsValueRef exceptionVar)
    {
        if (exceptionVar != JS_INVALID_REFERENCE)
        {
            return JsNoError;
        }
        JsValueRef res = JS_INVALID_REFERENCE;
        (void)JsModuleEvaluation(referencingModule, &res);
        return JsNoError;
    }

    inline void CHAKRA_CALLBACK SynthPromiseContinuation(JsValueRef task, void* callbackState)
    {
        SynthHostState* st = static_cast<SynthHostState*>(callbackState);
        if (JsAddRef(task, nullptr) == JsNoError)
        {
            st->microtasks.push_back(task);
        }
    }

    inline void DrainSynthMicrotasks(SynthHostState* st)
    {
        JsValueRef undef = JS_INVALID_REFERENCE;
        JsGetUndefinedValue(&undef);
        for (int guard = 0; guard < 128 && !st->microtasks.empty(); ++guard)
        {
            std::vector<JsValueRef> batch;
            batch.swap(st->microtasks);
            for (size_t i = 0; i < batch.size(); ++i)
            {
                JsValueRef res = JS_INVALID_REFERENCE;
                JsValueRef args[1] = { undef };
                (void)JsCallFunction(batch[i], args, 1, &res);
                (void)JsRelease(batch[i], nullptr);
            }
        }
    }

    inline int TestSyntheticModuleRecords()
    {
        const char* T = "TestSyntheticModuleRecords";
        JsRuntimeHandle rt = JS_INVALID_RUNTIME_HANDLE;
        JsContextRef ctx = JS_INVALID_REFERENCE;
        if (JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt) != JsNoError) return Fail(T, "create runtime");
        if (JsCreateContext(rt, &ctx) != JsNoError) return Fail(T, "create context");
        if (JsSetCurrentContext(ctx) != JsNoError) return Fail(T, "set context");

        SynthHostState host;
        if (JsSetContextData(ctx, &host) != JsNoError) return Fail(T, "set context data");
        if (JsSetPromiseContinuationCallback(SynthPromiseContinuation, &host) != JsNoError)
        {
            return Fail(T, "set promise continuation");
        }
        if (JsSetModuleHostInfo(JS_INVALID_REFERENCE, JsModuleHostInfo_FetchImportedModuleCallback,
                reinterpret_cast<void*>(SynthFetchModule)) != JsNoError)
        {
            return Fail(T, "set fetch callback");
        }
        if (JsSetModuleHostInfo(JS_INVALID_REFERENCE, JsModuleHostInfo_FetchImportedModuleFromScriptCallback,
                reinterpret_cast<void*>(SynthFetchFromScript)) != JsNoError)
        {
            return Fail(T, "set fetch-from-script callback");
        }
        if (JsSetModuleHostInfo(JS_INVALID_REFERENCE, JsModuleHostInfo_NotifyModuleReadyCallback,
                reinterpret_cast<void*>(SynthNotifyReady)) != JsNoError)
        {
            return Fail(T, "set notify callback");
        }

        // Validation errors on JsCreateSyntheticModuleRecord.
        {
            JsModuleRecord bad = JS_INVALID_REFERENCE;
            JsValueRef sA = JS_INVALID_REFERENCE;
            JsCreateString("a", 1, &sA);
            JsValueRef dup[2] = { sA, sA };
            if (JsCreateSyntheticModuleRecord(JS_INVALID_REFERENCE, dup, 2, EvalBasicSynth, &host, &bad) != JsErrorInvalidArgument)
            {
                return Fail(T, "duplicate exportNames must fail");
            }
            if (JsCreateSyntheticModuleRecord(JS_INVALID_REFERENCE, nullptr, 0, nullptr, nullptr, &bad) != JsErrorNullArgument)
            {
                return Fail(T, "null evaluateCallback must fail");
            }
            JsValueRef numVal = JS_INVALID_REFERENCE;
            JsIntToNumber(1, &numVal);
            if (JsCreateSyntheticModuleRecord(numVal, nullptr, 0, EvalBasicSynth, &host, &bad) != JsErrorInvalidArgument)
            {
                return Fail(T, "non-string specifier must fail");
            }
            JsValueRef nonStrArr[1] = { numVal };
            if (JsCreateSyntheticModuleRecord(JS_INVALID_REFERENCE, nonStrArr, 1, EvalBasicSynth, &host, &bad) != JsErrorInvalidArgument)
            {
                return Fail(T, "non-string exportName must fail");
            }
        }

        // Create synthetic modules.
        JsValueRef kDef = JS_INVALID_REFERENCE, kX = JS_INVALID_REFERENCE, kY = JS_INVALID_REFERENCE;
        JsValueRef kAnswer = JS_INVALID_REFERENCE, kA = JS_INVALID_REFERENCE;
        JsValueRef specBasic = JS_INVALID_REFERENCE, specDyn = JS_INVALID_REFERENCE;
        JsValueRef specJson = JS_INVALID_REFERENCE, specFailDyn = JS_INVALID_REFERENCE, specFailStatic = JS_INVALID_REFERENCE;
        JsCreateString("default", 7, &kDef);
        JsCreateString("x", 1, &kX);
        JsCreateString("y", 1, &kY);
        JsCreateString("answer", 6, &kAnswer);
        JsCreateString("a", 1, &kA);
        JsCreateString("node:synthetic", 14, &specBasic);
        JsCreateString("node:synthetic-dyn", 18, &specDyn);
        JsCreateString("data.json", 9, &specJson);
        JsCreateString("node:synthetic-fail-dyn", 23, &specFailDyn);
        JsCreateString("node:synthetic-fail-static", 26, &specFailStatic);

        JsValueRef basicNames[3] = { kDef, kX, kY };
        if (JsCreateSyntheticModuleRecord(specBasic, basicNames, 3, EvalBasicSynth, &host, &host.synthBasic) != JsNoError)
        {
            return Fail(T, "create synthBasic");
        }
        // Calling JsParseModuleSource on synthetic module must return JsErrorModuleParsed.
        {
            JsValueRef parseExc = JS_INVALID_REFERENCE;
            const char* dummySrc = "export const z = 1;";
            if (JsParseModuleSource(host.synthBasic, 1, reinterpret_cast<byte*>(const_cast<char*>(dummySrc)),
                    static_cast<unsigned>(strlen(dummySrc)), JsParseModuleSourceFlags_DataIsUTF8, &parseExc) != JsErrorModuleParsed)
            {
                return Fail(T, "JsParseModuleSource on synthetic module must return JsErrorModuleParsed");
            }
        }
        // Setting an undeclared export name must return JsErrorInvalidArgument.
        {
            JsValueRef kMissing = JS_INVALID_REFERENCE, v1 = JS_INVALID_REFERENCE;
            JsCreateString("notDeclared", 11, &kMissing);
            JsIntToNumber(1, &v1);
            if (JsSetSyntheticModuleExport(host.synthBasic, kMissing, v1) != JsErrorInvalidArgument)
            {
                return Fail(T, "setting undeclared export must fail");
            }
        }

        JsValueRef dynNames[1] = { kAnswer };
        if (JsCreateSyntheticModuleRecord(specDyn, dynNames, 1, EvalDynSynth, &host, &host.synthDyn) != JsNoError)
        {
            return Fail(T, "create synthDyn");
        }
        JsValueRef jsonNames[1] = { kDef };
        if (JsCreateSyntheticModuleRecord(specJson, jsonNames, 1, EvalJsonSynth, &host, &host.synthJson) != JsNoError)
        {
            return Fail(T, "create synthJson");
        }
        JsValueRef failNames[1] = { kA };
        if (JsCreateSyntheticModuleRecord(specFailDyn, failNames, 1, EvalThrowSynth, &host.failDynEvalCount, &host.synthFailDyn) != JsNoError)
        {
            return Fail(T, "create synthFailDyn");
        }
        if (JsCreateSyntheticModuleRecord(specFailStatic, failNames, 1, EvalThrowSynth, &host.failStaticEvalCount, &host.synthFailStatic) != JsNoError)
        {
            return Fail(T, "create synthFailStatic");
        }

        // Pre-initialize intermediate `export * from 'node:synthetic'` module.
        JsValueRef specReexp = JS_INVALID_REFERENCE;
        JsCreateString("./reexport.mjs", 14, &specReexp);
        if (JsInitializeModuleRecord(JS_INVALID_REFERENCE, specReexp, &host.reexportMod) != JsNoError)
        {
            return Fail(T, "init reexportMod");
        }
        {
            const char* reexpSrc = "export * from 'node:synthetic';";
            JsValueRef exc = JS_INVALID_REFERENCE;
            if (JsParseModuleSource(host.reexportMod, 10, reinterpret_cast<byte*>(const_cast<char*>(reexpSrc)),
                    static_cast<unsigned>(strlen(reexpSrc)), JsParseModuleSourceFlags_DataIsUTF8, &exc) != JsNoError)
            {
                return Fail(T, "parse reexportMod");
            }
        }

        // Tamper globalThis.JSON.parse before importing data.json.
        if (!RunEval("globalThis.JSON.parse = function() { throw new Error('JSON.parse tampered'); };", "tamper-json.js", nullptr))
        {
            return Fail(T, "tamper JSON.parse");
        }

        // Root ESM importing static default/named, namespace, export *, JSON module, and TLA!
        JsModuleRecord rootMod = JS_INVALID_REFERENCE;
        JsValueRef specRoot = JS_INVALID_REFERENCE;
        JsCreateString("root.mjs", 8, &specRoot);
        if (JsInitializeModuleRecord(JS_INVALID_REFERENCE, specRoot, &rootMod) != JsNoError)
        {
            return Fail(T, "init rootMod");
        }
        const char* rootSrc =
            "import def, { x, y } from 'node:synthetic';\n"
            "import * as ns from 'node:synthetic';\n"
            "import { x as rx, y as ry } from './reexport.mjs';\n"
            "import * as rns from './reexport.mjs';\n"
            "import jsonData from 'data.json';\n"
            "globalThis.__before = { def, x, y, nsX: ns.x, rx, ry, hasDefInStar: ('default' in rns), jsonSafe: jsonData.safe };\n"
            "globalThis.__readLive = () => ({ x, nsX: ns.x, rx, rnsX: rns.x });\n"
            "await Promise.resolve();\n"
            "globalThis.__tlaAfter = x + y;\n";
        JsValueRef parseExc = JS_INVALID_REFERENCE;
        if (JsParseModuleSource(rootMod, 11, reinterpret_cast<byte*>(const_cast<char*>(rootSrc)),
                static_cast<unsigned>(strlen(rootSrc)), JsParseModuleSourceFlags_DataIsUTF8, &parseExc) != JsNoError)
        {
            return Fail(T, "parse rootMod");
        }
        DrainSynthMicrotasks(&host);
        if (host.basicEvalCount != 1 || host.jsonEvalCount != 1)
        {
            return Fail(T, "expected basicEvalCount==1 and jsonEvalCount==1");
        }

        // Verify initial bindings + export * default exclusion + JSON tamper immunity + TLA!
        JsValueRef checkRes = JS_INVALID_REFERENCE;
        bool ok = false;
        if (!RunEval(
                "globalThis.__before.def === 'synth-default' && "
                "globalThis.__before.x === 10 && globalThis.__before.y === 20 && "
                "globalThis.__before.nsX === 10 && globalThis.__before.rx === 10 && "
                "globalThis.__before.ry === 20 && globalThis.__before.hasDefInStar === false && "
                "globalThis.__before.jsonSafe === 777 && globalThis.__tlaAfter === 30",
                "check1.js", &checkRes) ||
            JsBooleanToBool(checkRes, &ok) != JsNoError || !ok)
        {
            return Fail(T, "static/export*/json/TLA binding checks failed");
        }

        // Live binding update after evaluation + GC stress.
        JsValueRef v999 = JS_INVALID_REFERENCE;
        JsIntToNumber(999, &v999);
        if (JsSetSyntheticModuleExport(host.synthBasic, kX, v999) != JsNoError)
        {
            return Fail(T, "live JsSetSyntheticModuleExport failed");
        }
        JsCollectGarbage(rt);
        if (!RunEval(
                "(() => { const r = globalThis.__readLive(); "
                "return r.x === 999 && r.nsX === 999 && r.rx === 999 && r.rnsX === 999; })()",
                "check-live.js", &checkRes) ||
            JsBooleanToBool(checkRes, &ok) != JsNoError || !ok)
        {
            return Fail(T, "live binding update did not propagate");
        }

        // Dynamic import('node:synthetic-dyn') twice -> resolves & evaluates only once!
        {
            JsValueRef srcVal = JS_INVALID_REFERENCE, urlVal = JS_INVALID_REFERENCE, resVal = JS_INVALID_REFERENCE;
            const char* dynScript =
                "globalThis.__dynOk = false;\n"
                "Promise.all([import('node:synthetic-dyn'), import('node:synthetic-dyn')]).then(([m1, m2]) => {\n"
                "  globalThis.__dynOk = (m1 === m2 && m1.answer === 42);\n"
                "});\n";
            JsCreateString(dynScript, strlen(dynScript), &srcVal);
            JsCreateString("dyn-driver.js", 13, &urlVal);
            if (JsRun(srcVal, 20, urlVal, JsParseScriptAttributeNone, &resVal) != JsNoError)
            {
                return Fail(T, "run dynamic import driver");
            }
            DrainSynthMicrotasks(&host);
            if (!RunEval("globalThis.__dynOk === true", "check-dyn.js", &checkRes) ||
                JsBooleanToBool(checkRes, &ok) != JsNoError || !ok || host.dynEvalCount != 1)
            {
                return Fail(T, "dynamic import of synthetic module failed");
            }
        }

        // Dynamic import of throwing synthetic module -> rejects promise with exact error!
        {
            JsValueRef srcVal = JS_INVALID_REFERENCE, urlVal = JS_INVALID_REFERENCE, resVal = JS_INVALID_REFERENCE;
            const char* dynFailScript =
                "globalThis.__dynErrMsg = '';\n"
                "import('node:synthetic-fail-dyn').catch(e => {\n"
                "  globalThis.__dynErrMsg = (e instanceof TypeError) ? e.message : 'wrong-type';\n"
                "});\n";
            JsCreateString(dynFailScript, strlen(dynFailScript), &srcVal);
            JsCreateString("dyn-fail-driver.js", 18, &urlVal);
            if (JsRun(srcVal, 21, urlVal, JsParseScriptAttributeNone, &resVal) != JsNoError)
            {
                return Fail(T, "run dynamic fail import driver");
            }
            DrainSynthMicrotasks(&host);
            if (!RunEval("globalThis.__dynErrMsg === 'synthetic-boom'", "check-dyn-fail.js", &checkRes) ||
                JsBooleanToBool(checkRes, &ok) != JsNoError || !ok)
            {
                return Fail(T, "dynamic import rejection did not propagate synthetic error");
            }
        }

        // Standalone direct JsModuleEvaluation on throwing synthetic module -> returns JsErrorScriptException!
        {
            int directCount = 0;
            JsModuleRecord directFail = JS_INVALID_REFERENCE;
            JsValueRef specDirect = JS_INVALID_REFERENCE;
            JsCreateString("node:direct-fail", 16, &specDirect);
            if (JsCreateSyntheticModuleRecord(specDirect, nullptr, 0, EvalThrowSynth, &directCount, &directFail) != JsNoError)
            {
                return Fail(T, "create directFail");
            }
            JsValueRef evalRes = JS_INVALID_REFERENCE;
            JsErrorCode ec = JsModuleEvaluation(directFail, &evalRes);
            if (ec != JsErrorScriptException)
            {
                return FailCode(T, "JsModuleEvaluation(directFail)", ec, JsErrorScriptException);
            }
            JsValueRef exc = JS_INVALID_REFERENCE;
            if (JsGetAndClearException(&exc) != JsNoError || exc == JS_INVALID_REFERENCE)
            {
                return Fail(T, "expected pending exception from directFail");
            }
            JsPropertyIdRef msgPid = JS_INVALID_REFERENCE;
            JsValueRef msgVal = JS_INVALID_REFERENCE;
            std::string msgStr;
            JsCreatePropertyId("message", 7, &msgPid);
            if (JsGetProperty(exc, msgPid, &msgVal) != JsNoError ||
                !CopyJsString(msgVal, &msgStr) || msgStr != "synthetic-boom")
            {
                return Fail(T, "directFail exception message mismatch");
            }
        }

        // Static ESM importer importing a throwing synthetic module surfaces the error cleanly.
        {
            // Temporarily install a no-op NotifyModuleReadyCallback so JsParseModuleSource
            // succeeds and we can call JsModuleEvaluation explicitly to observe the exact exception.
            JsSetModuleHostInfo(JS_INVALID_REFERENCE, JsModuleHostInfo_NotifyModuleReadyCallback,
                reinterpret_cast<void*>(+[](JsModuleRecord, JsValueRef) -> JsErrorCode { return JsNoError; }));
            JsModuleRecord staticFailParent = JS_INVALID_REFERENCE;
            JsValueRef specParent = JS_INVALID_REFERENCE;
            JsCreateString("static-fail-parent.mjs", 22, &specParent);
            if (JsInitializeModuleRecord(JS_INVALID_REFERENCE, specParent, &staticFailParent) != JsNoError)
            {
                return Fail(T, "init staticFailParent");
            }
            const char* parentSrc = "import { a } from 'node:synthetic-fail-static'; globalThis.__never = a;";
            JsValueRef exc = JS_INVALID_REFERENCE;
            if (JsParseModuleSource(staticFailParent, 22, reinterpret_cast<byte*>(const_cast<char*>(parentSrc)),
                    static_cast<unsigned>(strlen(parentSrc)), JsParseModuleSourceFlags_DataIsUTF8, &exc) != JsNoError)
            {
                return Fail(T, "parse staticFailParent");
            }
            JsValueRef evalRes = JS_INVALID_REFERENCE;
            JsErrorCode ec = JsModuleEvaluation(staticFailParent, &evalRes);
            if (ec != JsErrorScriptException)
            {
                return FailCode(T, "JsModuleEvaluation(staticFailParent)", ec, JsErrorScriptException);
            }
            JsValueRef thrown = JS_INVALID_REFERENCE;
            if (JsGetAndClearException(&thrown) != JsNoError || thrown == JS_INVALID_REFERENCE)
            {
                return Fail(T, "expected exception from staticFailParent");
            }
            JsPropertyIdRef msgPid = JS_INVALID_REFERENCE;
            JsValueRef msgVal = JS_INVALID_REFERENCE;
            std::string msgStr;
            JsCreatePropertyId("message", 7, &msgPid);
            if (JsGetProperty(thrown, msgPid, &msgVal) != JsNoError ||
                !CopyJsString(msgVal, &msgStr) || msgStr != "synthetic-boom" ||
                host.failStaticEvalCount != 1)
            {
                return Fail(T, "staticFailParent error propagation mismatch");
            }
            JsSetModuleHostInfo(JS_INVALID_REFERENCE, JsModuleHostInfo_NotifyModuleReadyCallback,
                reinterpret_cast<void*>(SynthNotifyReady));
        }

        // Direct JsModuleEvaluation + JsGetModuleNamespace on standalone healthy synthetic module.
        {
            int localEvalCount = 0;
            JsModuleRecord standalone = JS_INVALID_REFERENCE;
            JsValueRef specSolo = JS_INVALID_REFERENCE;
            JsCreateString("node:solo", 9, &specSolo);
            JsValueRef soloNames[1] = { kAnswer };
            if (JsCreateSyntheticModuleRecord(specSolo, soloNames, 1,
                    [](JsModuleRecord m, void* st) -> JsErrorCode {
                        (*static_cast<int*>(st))++;
                        JsValueRef k = JS_INVALID_REFERENCE, v = JS_INVALID_REFERENCE;
                        JsCreateString("answer", 6, &k);
                        JsIntToNumber(123, &v);
                        return JsSetSyntheticModuleExport(m, k, v);
                    }, &localEvalCount, &standalone) != JsNoError)
            {
                return Fail(T, "create standalone synth");
            }
            JsValueRef evalRes = JS_INVALID_REFERENCE;
            if (JsModuleEvaluation(standalone, &evalRes) != JsNoError)
            {
                return Fail(T, "evaluate standalone synth");
            }
            JsValueRef ns = JS_INVALID_REFERENCE;
            if (JsGetModuleNamespace(standalone, &ns) != JsNoError || ns == JS_INVALID_REFERENCE)
            {
                return Fail(T, "JsGetModuleNamespace standalone");
            }
            JsPropertyIdRef ansPid = JS_INVALID_REFERENCE;
            JsValueRef ansVal = JS_INVALID_REFERENCE;
            int ansInt = 0;
            JsCreatePropertyId("answer", 6, &ansPid);
            if (JsGetProperty(ns, ansPid, &ansVal) != JsNoError ||
                JsNumberToInt(ansVal, &ansInt) != JsNoError || ansInt != 123 || localEvalCount != 1)
            {
                return Fail(T, "standalone namespace export mismatch");
            }
        }

        // M1: Diamond export * followed by conflicting third export * must be ambiguous.
        {
            struct M1Mods
            {
                JsModuleRecord a = JS_INVALID_REFERENCE;
                JsModuleRecord b = JS_INVALID_REFERENCE;
                JsModuleRecord c = JS_INVALID_REFERENCE;
                JsModuleRecord d = JS_INVALID_REFERENCE;
                JsModuleRecord e = JS_INVALID_REFERENCE;
            } mods;
            JsSetContextData(ctx, &mods);
            JsSetModuleHostInfo(JS_INVALID_REFERENCE, JsModuleHostInfo_FetchImportedModuleCallback,
                reinterpret_cast<void*>(+[](JsModuleRecord, JsValueRef specRef, JsModuleRecord* out) -> JsErrorCode {
                    JsContextRef c = JS_INVALID_REFERENCE;
                    void* p = nullptr;
                    if (JsGetCurrentContext(&c) != JsNoError || JsGetContextData(c, &p) != JsNoError || !p) return JsErrorFatal;
                    M1Mods* m = static_cast<M1Mods*>(p);
                    std::string s;
                    if (!CopyJsString(specRef, &s)) return JsErrorInvalidArgument;
                    if (s == "./a.mjs") { *out = m->a; return JsNoError; }
                    if (s == "./b.mjs") { *out = m->b; return JsNoError; }
                    if (s == "./c.mjs") { *out = m->c; return JsNoError; }
                    if (s == "./d.mjs") { *out = m->d; return JsNoError; }
                    if (s == "./e.mjs") { *out = m->e; return JsNoError; }
                    return JsErrorInvalidArgument;
                }));
            auto makeMod = [&](const char* name, const char* src, JsSourceContext sc, JsModuleRecord* out) -> bool {
                JsValueRef sp = JS_INVALID_REFERENCE, exc = JS_INVALID_REFERENCE;
                JsCreateString(name, strlen(name), &sp);
                if (JsInitializeModuleRecord(JS_INVALID_REFERENCE, sp, out) != JsNoError) return false;
                return JsParseModuleSource(*out, sc, reinterpret_cast<byte*>(const_cast<char*>(src)),
                    static_cast<unsigned>(strlen(src)), JsParseModuleSourceFlags_DataIsUTF8, &exc) == JsNoError;
            };
            if (!makeMod("./a.mjs", "export const x = 1;", 40, &mods.a) ||
                !makeMod("./b.mjs", "export * from './a.mjs';", 41, &mods.b) ||
                !makeMod("./c.mjs", "export * from './a.mjs';", 42, &mods.c) ||
                !makeMod("./d.mjs", "export const x = 2;", 43, &mods.d) ||
                !makeMod("./e.mjs", "export * from './b.mjs'; export * from './c.mjs'; export * from './d.mjs';", 44, &mods.e))
            {
                return Fail(T, "M1 module init/parse failed");
            }
            JsModuleRecord consumer = JS_INVALID_REFERENCE;
            JsValueRef spCons = JS_INVALID_REFERENCE, excCons = JS_INVALID_REFERENCE;
            const char* consSrc = "import { x } from './e.mjs'; globalThis.__m1x = x;";
            JsCreateString("./cons.mjs", 10, &spCons);
            if (JsInitializeModuleRecord(JS_INVALID_REFERENCE, spCons, &consumer) != JsNoError)
            {
                return Fail(T, "M1 consumer init failed");
            }
            JsErrorCode parseEc = JsParseModuleSource(consumer, 45, reinterpret_cast<byte*>(const_cast<char*>(consSrc)),
                static_cast<unsigned>(strlen(consSrc)), JsParseModuleSourceFlags_DataIsUTF8, &excCons);
            if (parseEc == JsNoError)
            {
                JsValueRef evalRes = JS_INVALID_REFERENCE;
                JsErrorCode evalEc = JsModuleEvaluation(consumer, &evalRes);
                if (evalEc == JsNoError)
                {
                    return Fail(T, "M1 diamond export * + conflicting export * must fail as ambiguous");
                }
            }
            JsValueRef cleared = JS_INVALID_REFERENCE;
            JsGetAndClearException(&cleared);
            JsSetContextData(ctx, &host);
            JsSetModuleHostInfo(JS_INVALID_REFERENCE, JsModuleHostInfo_FetchImportedModuleCallback,
                reinterpret_cast<void*>(SynthFetchModule));
        }

        // M2: Deferred namespace evaluation on a throwing synthetic module must throw
        // on first access and re-throw the exact cached error on subsequent access.
        {
            int deferEvalCount = 0;
            JsModuleRecord deferFail = JS_INVALID_REFERENCE;
            JsValueRef specDeferFail = JS_INVALID_REFERENCE;
            JsCreateString("node:defer-fail", 15, &specDeferFail);
            JsValueRef deferNames[1] = { kA };
            if (JsCreateSyntheticModuleRecord(specDeferFail, deferNames, 1, EvalThrowSynth, &deferEvalCount, &deferFail) != JsNoError)
            {
                return Fail(T, "M2 create deferFail");
            }
            struct M2State
            {
                JsModuleRecord mod;
            } m2{ deferFail };
            JsSetContextData(ctx, &m2);
            JsSetModuleHostInfo(JS_INVALID_REFERENCE, JsModuleHostInfo_FetchImportedModuleCallback,
                reinterpret_cast<void*>(+[](JsModuleRecord, JsValueRef specRef, JsModuleRecord* out) -> JsErrorCode {
                    JsContextRef c = JS_INVALID_REFERENCE;
                    void* p = nullptr;
                    if (JsGetCurrentContext(&c) != JsNoError || JsGetContextData(c, &p) != JsNoError || !p) return JsErrorFatal;
                    std::string s;
                    if (!CopyJsString(specRef, &s)) return JsErrorInvalidArgument;
                    if (s == "node:defer-fail") { *out = static_cast<M2State*>(p)->mod; return JsNoError; }
                    return JsErrorInvalidArgument;
                }));
            JsSetModuleHostInfo(JS_INVALID_REFERENCE, JsModuleHostInfo_NotifyModuleReadyCallback,
                reinterpret_cast<void*>(+[](JsModuleRecord, JsValueRef) -> JsErrorCode { return JsNoError; }));
            JsModuleRecord deferParent = JS_INVALID_REFERENCE;
            JsValueRef spDP = JS_INVALID_REFERENCE, excDP = JS_INVALID_REFERENCE, evalRes = JS_INVALID_REFERENCE;
            JsCreateString("./defer-parent.mjs", 18, &spDP);
            const char* dpSrc =
                "import defer * as ns from 'node:defer-fail';\n"
                "let e1 = null, e2 = null;\n"
                "try { ns.a; } catch (e) { e1 = e; }\n"
                "try { ns.a; } catch (e) { e2 = e; }\n"
                "globalThis.__m2Ok = (e1 !== null && e1 === e2 && e1.message === 'synthetic-boom');\n";
            if (JsInitializeModuleRecord(JS_INVALID_REFERENCE, spDP, &deferParent) != JsNoError ||
                JsParseModuleSource(deferParent, 46, reinterpret_cast<byte*>(const_cast<char*>(dpSrc)),
                    static_cast<unsigned>(strlen(dpSrc)), JsParseModuleSourceFlags_DataIsUTF8, &excDP) != JsNoError ||
                JsModuleEvaluation(deferParent, &evalRes) != JsNoError)
            {
                return Fail(T, "M2 deferParent evaluation failed");
            }
            JsValueRef m2Res = JS_INVALID_REFERENCE;
            bool m2Ok = false;
            if (!RunEval("globalThis.__m2Ok === true", "check-m2.js", &m2Res) ||
                JsBooleanToBool(m2Res, &m2Ok) != JsNoError || !m2Ok || deferEvalCount != 1)
            {
                return Fail(T, "M2 deferred synthetic module must throw and re-throw same cached error once");
            }
            JsSetContextData(ctx, &host);
            JsSetModuleHostInfo(JS_INVALID_REFERENCE, JsModuleHostInfo_FetchImportedModuleCallback,
                reinterpret_cast<void*>(SynthFetchModule));
            JsSetModuleHostInfo(JS_INVALID_REFERENCE, JsModuleHostInfo_NotifyModuleReadyCallback,
                reinterpret_cast<void*>(SynthNotifyReady));
        }

        JsSetCurrentContext(JS_INVALID_REFERENCE);
        JsDisposeRuntime(rt);
        return 0;
    }

    inline int TestAdjustExternalMemory()
    {
        const char* T = "TestAdjustExternalMemory";
        JsRuntimeHandle rt = JS_INVALID_RUNTIME_HANDLE;
        JsContextRef ctx = JS_INVALID_REFERENCE;
        if (JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt) != JsNoError) return Fail(T, "create runtime");
        if (JsCreateContext(rt, &ctx) != JsNoError) return Fail(T, "create context");
        if (JsSetCurrentContext(ctx) != JsNoError) return Fail(T, "set context");

        // Invalid runtime handle rejected.
        int64_t adj = 0;
        if (JsAdjustExternalMemory(JS_INVALID_RUNTIME_HANDLE, 16, &adj) != JsErrorInvalidArgument)
        {
            return Fail(T, "invalid runtime handle must fail");
        }

        // Exact signed accumulation and AllocationPolicyManager reflection.
        size_t usage0 = 0;
        if (JsGetRuntimeMemoryUsage(rt, &usage0) != JsNoError) return Fail(T, "usage0");

        if (JsAdjustExternalMemory(rt, 4096, &adj) != JsNoError || adj != 4096) return Fail(T, "+4096");
        size_t usage1 = 0;
        if (JsGetRuntimeMemoryUsage(rt, &usage1) != JsNoError || usage1 < usage0 + 4096)
        {
            return Fail(T, "usage did not reflect +4096 external memory");
        }

        if (JsAdjustExternalMemory(rt, -1024, &adj) != JsNoError || adj != 3072) return Fail(T, "-1024");
        if (JsAdjustExternalMemory(rt, -3072, nullptr) != JsNoError) return Fail(T, "-3072 null out");
        if (JsAdjustExternalMemory(rt, 0, &adj) != JsNoError || adj != 0) return Fail(T, "back to 0");

        // Saturating arithmetic on INT64_MAX and INT64_MIN (zero UB).
        if (JsAdjustExternalMemory(rt, INT64_MAX, &adj) != JsNoError || adj != INT64_MAX) return Fail(T, "INT64_MAX");
        if (JsAdjustExternalMemory(rt, 100, &adj) != JsNoError || adj != INT64_MAX) return Fail(T, "saturate INT64_MAX");
        if (JsAdjustExternalMemory(rt, -INT64_MAX, &adj) != JsNoError || adj != 0) return Fail(T, "reset from INT64_MAX");
        if (JsAdjustExternalMemory(rt, INT64_MIN, &adj) != JsNoError || adj != INT64_MIN) return Fail(T, "INT64_MIN");
        if (JsAdjustExternalMemory(rt, -100, &adj) != JsNoError || adj != INT64_MIN) return Fail(T, "saturate INT64_MIN");
        if (JsAdjustExternalMemory(rt, INT64_MAX, &adj) != JsNoError || adj != -1) return Fail(T, "recover from INT64_MIN");
        if (JsAdjustExternalMemory(rt, 1, &adj) != JsNoError || adj != 0) return Fail(T, "back to 0 after MIN");

        // Allocate garbage first and drain any script-exit concurrent GC before
        // measuring, then verify large external memory pressure triggers a new Recycler GC!
        if (!RunEval("for (let i = 0; i < 200; ++i) ({ a: i, b: 'x'.repeat(32) });", "gc.js", nullptr))
        {
            return Fail(T, "alloc garbage");
        }
        if (JsCollectGarbage(rt) != JsNoError) return Fail(T, "flush prior GC");
        int beforeCollectHits = 0;
        if (JsSetRuntimeBeforeCollectCallback(rt, &beforeCollectHits,
                [](void* st) { (*static_cast<int*>(st))++; }) != JsNoError)
        {
            return Fail(T, "set beforeCollect callback");
        }
        const int hitsBefore = beforeCollectHits;
        const int64_t pressureBytes = 200LL * 1024LL * 1024LL;
        if (JsAdjustExternalMemory(rt, pressureBytes, &adj) != JsNoError || adj != pressureBytes)
        {
            return Fail(T, "+200MiB adjust");
        }
        if (beforeCollectHits <= hitsBefore)
        {
            return Fail(T, "200 MiB external memory adjustment did not trigger Recycler GC");
        }
        JsSetRuntimeBeforeCollectCallback(rt, nullptr, nullptr);

        // Intentionally leave positive external memory (+200 MiB) unbalanced across
        // JsDisposeRuntime to prove ~JsrtRuntime cleanly releases it before
        // ~AllocationPolicyManager() Assert(currentMemory == 0)!
        JsSetCurrentContext(JS_INVALID_REFERENCE);
        if (JsDisposeRuntime(rt) != JsNoError) return Fail(T, "dispose runtime with unbalanced external memory");
        return 0;
    }

    inline int TestObjectFreezeAndSeal()
    {
        const char* T = "TestObjectFreezeAndSeal";
        JsRuntimeHandle rt = JS_INVALID_RUNTIME_HANDLE;
        JsContextRef ctx = JS_INVALID_REFERENCE;
        if (JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt) != JsNoError) return Fail(T, "create runtime");
        if (JsCreateContext(rt, &ctx) != JsNoError) return Fail(T, "create context");
        if (JsSetCurrentContext(ctx) != JsNoError) return Fail(T, "set context");

        // Tamper Object.freeze and Object.seal to prove native API immunity.
        if (!RunEval("Object.freeze = undefined; Object.seal = undefined;", "tamper-obj.js", nullptr))
        {
            return Fail(T, "tamper Object.freeze/seal");
        }

        // Freeze test.
        JsValueRef objF = JS_INVALID_REFERENCE;
        if (!RunEval("globalThis.__f = { a: 1 }; globalThis.__f", "f.js", &objF)) return Fail(T, "create __f");
        if (JsObjectFreeze(objF) != JsNoError) return Fail(T, "JsObjectFreeze");
        JsValueRef okVal = JS_INVALID_REFERENCE;
        bool ok = false;
        if (!RunEval(
                "Object.isFrozen(globalThis.__f) === true && "
                "(() => { 'use strict'; try { globalThis.__f.a = 2; return false; } catch (e) { return e instanceof TypeError; } })() && "
                "globalThis.__f.a === 1",
                "check-f.js", &okVal) ||
            JsBooleanToBool(okVal, &ok) != JsNoError || !ok)
        {
            return Fail(T, "JsObjectFreeze verification failed");
        }

        // Seal test.
        JsValueRef objS = JS_INVALID_REFERENCE;
        if (!RunEval("globalThis.__s = { a: 1 }; globalThis.__s", "s.js", &objS)) return Fail(T, "create __s");
        if (JsObjectSeal(objS) != JsNoError) return Fail(T, "JsObjectSeal");
        if (!RunEval(
                "Object.isSealed(globalThis.__s) === true && "
                "Object.isFrozen(globalThis.__s) === false && "
                "(() => { 'use strict'; globalThis.__s.a = 99; "
                "try { globalThis.__s.b = 2; return false; } catch (e) { return e instanceof TypeError; } })() && "
                "globalThis.__s.a === 99",
                "check-s.js", &okVal) ||
            JsBooleanToBool(okVal, &ok) != JsNoError || !ok)
        {
            return Fail(T, "JsObjectSeal verification failed");
        }

        // Non-object rejected with JsErrorArgumentNotObject.
        JsValueRef num = JS_INVALID_REFERENCE;
        JsIntToNumber(7, &num);
        if (JsObjectFreeze(num) != JsErrorArgumentNotObject) return Fail(T, "JsObjectFreeze(number) must fail");
        if (JsObjectSeal(num) != JsErrorArgumentNotObject) return Fail(T, "JsObjectSeal(number) must fail");

        // Proxy preventExtensions trap throwing propagates JsErrorScriptException.
        JsValueRef badProxy = JS_INVALID_REFERENCE;
        if (!RunEval("new Proxy({}, { preventExtensions() { throw new RangeError('trap-boom'); } })",
                "proxy.js", &badProxy))
        {
            return Fail(T, "create proxy");
        }
        if (JsObjectFreeze(badProxy) != JsErrorScriptException) return Fail(T, "Proxy freeze throw");
        JsValueRef exc = JS_INVALID_REFERENCE;
        JsGetAndClearException(&exc);
        if (JsObjectSeal(badProxy) != JsErrorScriptException) return Fail(T, "Proxy seal throw");
        JsGetAndClearException(&exc);

        JsSetCurrentContext(JS_INVALID_REFERENCE);
        JsDisposeRuntime(rt);
        return 0;
    }

    inline void SetEnvTz(const char* value)
    {
#ifdef _WIN32
        if (value == nullptr)
        {
            _putenv_s("TZ", "");
        }
        else
        {
            _putenv_s("TZ", value);
        }
#else
        if (value == nullptr)
        {
            unsetenv("TZ");
        }
        else
        {
            setenv("TZ", value, 1);
        }
#endif
    }

    inline int TestResetTimeZoneCache()
    {
        const char* T = "TestResetTimeZoneCache";

        // Save original TZ.
        const char* origPtr = getenv("TZ");
        bool hadOrig = (origPtr != nullptr);
        std::string origVal = hadOrig ? std::string(origPtr) : std::string();

        // Works even with no active context.
        if (JsResetTimeZoneCache() != JsNoError)
        {
            return Fail(T, "JsResetTimeZoneCache without active context");
        }

        JsRuntimeHandle rt = JS_INVALID_RUNTIME_HANDLE;
        JsContextRef ctx = JS_INVALID_REFERENCE;
        if (JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt) != JsNoError) return Fail(T, "create runtime");
        if (JsCreateContext(rt, &ctx) != JsNoError) return Fail(T, "create context");
        if (JsSetCurrentContext(ctx) != JsNoError) return Fail(T, "set context");

        // Switch to Asia/Tokyo (+09:00 => getTimezoneOffset() == -540).
        SetEnvTz("Asia/Tokyo");
        if (JsResetTimeZoneCache() != JsNoError)
        {
            SetEnvTz(hadOrig ? origVal.c_str() : nullptr);
            JsResetTimeZoneCache();
            JsSetCurrentContext(JS_INVALID_REFERENCE);
            JsDisposeRuntime(rt);
            return Fail(T, "JsResetTimeZoneCache Asia/Tokyo");
        }
        JsValueRef tzVal = JS_INVALID_REFERENCE;
        std::string tzStr;
        if (!RunEval("new Intl.DateTimeFormat().resolvedOptions().timeZone", "tz1.js", &tzVal) ||
            !CopyJsString(tzVal, &tzStr) || tzStr != "Asia/Tokyo")
        {
            SetEnvTz(hadOrig ? origVal.c_str() : nullptr);
            JsResetTimeZoneCache();
            JsSetCurrentContext(JS_INVALID_REFERENCE);
            JsDisposeRuntime(rt);
            return Fail(T, "Intl.DateTimeFormat did not pick up TZ=Asia/Tokyo");
        }
        JsValueRef offVal = JS_INVALID_REFERENCE;
        int offInt = 0;
        if (!RunEval("new Date(0).getTimezoneOffset()", "tz1-date.js", &offVal) ||
            JsNumberToInt(offVal, &offInt) != JsNoError || offInt != -540)
        {
            SetEnvTz(hadOrig ? origVal.c_str() : nullptr);
            JsResetTimeZoneCache();
            JsSetCurrentContext(JS_INVALID_REFERENCE);
            JsDisposeRuntime(rt);
            return Fail(T, "Date.getTimezoneOffset did not pick up TZ=Asia/Tokyo");
        }

        // Create an existing Date instance while TZ=Asia/Tokyo so its cached
        // local time (m_tvLcl / m_ymdLcl) is populated before the TZ change.
        if (!RunEval("globalThis.__existingDate = new Date(0); __existingDate.getHours(); __existingDate.getTimezoneOffset()",
                "tz1-existing.js", &offVal) ||
            JsNumberToInt(offVal, &offInt) != JsNoError || offInt != -540)
        {
            SetEnvTz(hadOrig ? origVal.c_str() : nullptr);
            JsResetTimeZoneCache();
            JsSetCurrentContext(JS_INVALID_REFERENCE);
            JsDisposeRuntime(rt);
            return Fail(T, "existing Date did not cache TZ=Asia/Tokyo");
        }

        // Switch to UTC (+00:00 => getTimezoneOffset() == 0) and call
        // JsResetTimeZoneCache with NO current context to verify process-wide
        // generation invalidation updates existing Date objects and non-current contexts!
        SetEnvTz("UTC");
        if (JsSetCurrentContext(JS_INVALID_REFERENCE) != JsNoError)
        {
            SetEnvTz(hadOrig ? origVal.c_str() : nullptr);
            JsResetTimeZoneCache();
            JsDisposeRuntime(rt);
            return Fail(T, "clear current context before JsResetTimeZoneCache UTC");
        }
        if (JsResetTimeZoneCache() != JsNoError)
        {
            SetEnvTz(hadOrig ? origVal.c_str() : nullptr);
            JsResetTimeZoneCache();
            JsDisposeRuntime(rt);
            return Fail(T, "JsResetTimeZoneCache UTC (no current context)");
        }
        if (JsSetCurrentContext(ctx) != JsNoError)
        {
            SetEnvTz(hadOrig ? origVal.c_str() : nullptr);
            JsResetTimeZoneCache();
            JsDisposeRuntime(rt);
            return Fail(T, "restore current context after JsResetTimeZoneCache UTC");
        }
        if (!RunEval("new Intl.DateTimeFormat().resolvedOptions().timeZone", "tz2.js", &tzVal) ||
            !CopyJsString(tzVal, &tzStr) || tzStr != "UTC")
        {
            SetEnvTz(hadOrig ? origVal.c_str() : nullptr);
            JsResetTimeZoneCache();
            JsSetCurrentContext(JS_INVALID_REFERENCE);
            JsDisposeRuntime(rt);
            return Fail(T, "Intl.DateTimeFormat did not pick up TZ=UTC");
        }
        if (!RunEval("new Date(0).getTimezoneOffset()", "tz2-date.js", &offVal) ||
            JsNumberToInt(offVal, &offInt) != JsNoError || offInt != 0)
        {
            SetEnvTz(hadOrig ? origVal.c_str() : nullptr);
            JsResetTimeZoneCache();
            JsSetCurrentContext(JS_INVALID_REFERENCE);
            JsDisposeRuntime(rt);
            return Fail(T, "Date.getTimezoneOffset did not pick up TZ=UTC");
        }
        if (!RunEval("__existingDate.getTimezoneOffset()", "tz2-existing-off.js", &offVal) ||
            JsNumberToInt(offVal, &offInt) != JsNoError || offInt != 0)
        {
            SetEnvTz(hadOrig ? origVal.c_str() : nullptr);
            JsResetTimeZoneCache();
            JsSetCurrentContext(JS_INVALID_REFERENCE);
            JsDisposeRuntime(rt);
            return Fail(T, "existing Date.getTimezoneOffset did not invalidate after no-context JsResetTimeZoneCache");
        }
        if (!RunEval("__existingDate.getHours()", "tz2-existing-hr.js", &offVal) ||
            JsNumberToInt(offVal, &offInt) != JsNoError || offInt != 0)
        {
            SetEnvTz(hadOrig ? origVal.c_str() : nullptr);
            JsResetTimeZoneCache();
            JsSetCurrentContext(JS_INVALID_REFERENCE);
            JsDisposeRuntime(rt);
            return Fail(T, "existing Date.getHours did not invalidate after no-context JsResetTimeZoneCache");
        }

        // Restore original TZ.
        SetEnvTz(hadOrig ? origVal.c_str() : nullptr);
        JsResetTimeZoneCache();

        JsSetCurrentContext(JS_INVALID_REFERENCE);
        JsDisposeRuntime(rt);
        return 0;
    }

    inline int TestResizableDataViewStorageAndCrossRuntimeValidation()
    {
        const char* T = "TestResizableDataViewStorageAndCrossRuntimeValidation";
        JsRuntimeHandle rt1 = JS_INVALID_RUNTIME_HANDLE;
        JsContextRef ctx1 = JS_INVALID_REFERENCE;
        if (JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt1) != JsNoError) return Fail(T, "create rt1");
        if (JsCreateContext(rt1, &ctx1) != JsNoError) return Fail(T, "create ctx1");
        if (JsSetCurrentContext(ctx1) != JsNoError) return Fail(T, "set ctx1");

        // 1. Resizable ArrayBuffer + fixed-length and length-tracking DataViews.
        JsValueRef fixedDv = JS_INVALID_REFERENCE;
        JsValueRef trackDv = JS_INVALID_REFERENCE;
        if (!RunEval(
            "globalThis.__rab = new ArrayBuffer(16, { maxByteLength: 32 });\n"
            "globalThis.__fixedDv = new DataView(__rab, 8, 4);\n"
            "globalThis.__trackDv = new DataView(__rab, 4);\n"
            "__fixedDv;", "rab-dv-init.js", &fixedDv))
        {
            JsSetCurrentContext(JS_INVALID_REFERENCE);
            JsDisposeRuntime(rt1);
            return Fail(T, "create RAB DataViews");
        }
        if (!RunEval("__trackDv;", "rab-dv-track.js", &trackDv))
        {
            JsSetCurrentContext(JS_INVALID_REFERENCE);
            JsDisposeRuntime(rt1);
            return Fail(T, "fetch trackDv");
        }

        BYTE* ptr = nullptr;
        unsigned int len = 0;
        if (JsGetDataViewStorage(fixedDv, &ptr, &len) != JsNoError || ptr == nullptr || len != 4)
        {
            JsSetCurrentContext(JS_INVALID_REFERENCE);
            JsDisposeRuntime(rt1);
            return Fail(T, "initial fixedDv storage mismatch");
        }
        if (JsGetDataViewStorage(trackDv, &ptr, &len) != JsNoError || ptr == nullptr || len != 12)
        {
            JsSetCurrentContext(JS_INVALID_REFERENCE);
            JsDisposeRuntime(rt1);
            return Fail(T, "initial trackDv storage mismatch");
        }

        // Grow RAB to 24 bytes: length-tracking DataView must report 20 bytes!
        if (!RunEval("__rab.resize(24);", "rab-grow.js", nullptr))
        {
            JsSetCurrentContext(JS_INVALID_REFERENCE);
            JsDisposeRuntime(rt1);
            return Fail(T, "rab.resize(24)");
        }
        if (JsGetDataViewStorage(trackDv, &ptr, &len) != JsNoError || ptr == nullptr || len != 20)
        {
            JsSetCurrentContext(JS_INVALID_REFERENCE);
            JsDisposeRuntime(rt1);
            return Fail(T, "grown trackDv must report effective length 20");
        }

        // Shrink RAB to 4 bytes: fixedDv (offset 8, len 4) is OOB -> must return nullptr / 0!
        // trackDv (offset 4) is in-bounds with effective length 0!
        if (!RunEval("__rab.resize(4);", "rab-shrink4.js", nullptr))
        {
            JsSetCurrentContext(JS_INVALID_REFERENCE);
            JsDisposeRuntime(rt1);
            return Fail(T, "rab.resize(4)");
        }
        if (JsGetDataViewStorage(fixedDv, &ptr, &len) != JsNoError || ptr != nullptr || len != 0)
        {
            JsSetCurrentContext(JS_INVALID_REFERENCE);
            JsDisposeRuntime(rt1);
            return Fail(T, "OOB fixedDv must return nullptr / 0");
        }
        if (JsGetDataViewStorage(trackDv, &ptr, &len) != JsNoError || len != 0)
        {
            JsSetCurrentContext(JS_INVALID_REFERENCE);
            JsDisposeRuntime(rt1);
            return Fail(T, "exact-boundary trackDv must report length 0");
        }

        // Shrink RAB to 2 bytes: trackDv (offset 4) is also OOB -> nullptr / 0!
        if (!RunEval("__rab.resize(2);", "rab-shrink2.js", nullptr))
        {
            JsSetCurrentContext(JS_INVALID_REFERENCE);
            JsDisposeRuntime(rt1);
            return Fail(T, "rab.resize(2)");
        }
        if (JsGetDataViewStorage(trackDv, &ptr, &len) != JsNoError || ptr != nullptr || len != 0)
        {
            JsSetCurrentContext(JS_INVALID_REFERENCE);
            JsDisposeRuntime(rt1);
            return Fail(T, "OOB trackDv must return nullptr / 0");
        }

        // Grow back to 16 bytes: fixedDv comes back in-bounds (len 4)!
        if (!RunEval("__rab.resize(16);", "rab-regrow.js", nullptr))
        {
            JsSetCurrentContext(JS_INVALID_REFERENCE);
            JsDisposeRuntime(rt1);
            return Fail(T, "rab.resize(16)");
        }
        if (JsGetDataViewStorage(fixedDv, &ptr, &len) != JsNoError || ptr == nullptr || len != 4)
        {
            JsSetCurrentContext(JS_INVALID_REFERENCE);
            JsDisposeRuntime(rt1);
            return Fail(T, "regrown fixedDv must return non-null / 4");
        }

        // 2. Cross-runtime exportName rejection in JsCreateSyntheticModuleRecord & JsSetSyntheticModuleExport.
        JsRuntimeHandle rt2 = JS_INVALID_RUNTIME_HANDLE;
        JsContextRef ctx2 = JS_INVALID_REFERENCE;
        if (JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt2) != JsNoError)
        {
            JsSetCurrentContext(JS_INVALID_REFERENCE);
            JsDisposeRuntime(rt1);
            return Fail(T, "create rt2");
        }
        if (JsCreateContext(rt2, &ctx2) != JsNoError || JsSetCurrentContext(ctx2) != JsNoError)
        {
            JsSetCurrentContext(JS_INVALID_REFERENCE);
            JsDisposeRuntime(rt2);
            JsDisposeRuntime(rt1);
            return Fail(T, "create/set ctx2");
        }
        JsValueRef foreignName = JS_INVALID_REFERENCE;
        if (JsCreateString("foo", 3, &foreignName) != JsNoError || JsAddRef(foreignName, nullptr) != JsNoError)
        {
            JsSetCurrentContext(JS_INVALID_REFERENCE);
            JsDisposeRuntime(rt2);
            JsDisposeRuntime(rt1);
            return Fail(T, "create foreignName in rt2");
        }

        if (JsSetCurrentContext(ctx1) != JsNoError)
        {
            JsSetCurrentContext(ctx2);
            JsRelease(foreignName, nullptr);
            JsSetCurrentContext(JS_INVALID_REFERENCE);
            JsDisposeRuntime(rt2);
            JsDisposeRuntime(rt1);
            return Fail(T, "switch back to ctx1");
        }
        JsModuleRecord badMod = JS_INVALID_REFERENCE;
        JsValueRef foreignNames[1] = { foreignName };
        JsSyntheticModuleEvaluationCallback noopEval = [](JsModuleRecord, void*) -> JsErrorCode { return JsNoError; };
        JsErrorCode synCreateEc = JsCreateSyntheticModuleRecord(
            JS_INVALID_REFERENCE, foreignNames, 1, noopEval, nullptr, &badMod);
        if (synCreateEc != JsErrorWrongRuntime)
        {
            JsSetCurrentContext(ctx2);
            JsRelease(foreignName, nullptr);
            JsSetCurrentContext(JS_INVALID_REFERENCE);
            JsDisposeRuntime(rt2);
            JsDisposeRuntime(rt1);
            return Fail(T, "JsCreateSyntheticModuleRecord must reject cross-runtime exportName with JsErrorWrongRuntime");
        }

        // Cross-runtime specifier rejection in JsCreateSyntheticModuleRecord.
        JsErrorCode synSpecEc = JsCreateSyntheticModuleRecord(
            foreignName, nullptr, 0, noopEval, nullptr, &badMod);
        if (synSpecEc != JsErrorWrongRuntime)
        {
            JsSetCurrentContext(ctx2);
            JsRelease(foreignName, nullptr);
            JsSetCurrentContext(JS_INVALID_REFERENCE);
            JsDisposeRuntime(rt2);
            JsDisposeRuntime(rt1);
            return Fail(T, "JsCreateSyntheticModuleRecord must reject cross-runtime specifier with JsErrorWrongRuntime");
        }

        JsValueRef localName = JS_INVALID_REFERENCE;
        JsValueRef localVal = JS_INVALID_REFERENCE;
        JsModuleRecord goodMod = JS_INVALID_REFERENCE;
        if (JsCreateString("foo", 3, &localName) != JsNoError ||
            JsIntToNumber(123, &localVal) != JsNoError ||
            JsCreateSyntheticModuleRecord(JS_INVALID_REFERENCE, &localName, 1, noopEval, nullptr, &goodMod) != JsNoError)
        {
            JsSetCurrentContext(ctx2);
            JsRelease(foreignName, nullptr);
            JsSetCurrentContext(JS_INVALID_REFERENCE);
            JsDisposeRuntime(rt2);
            JsDisposeRuntime(rt1);
            return Fail(T, "create goodMod in rt1");
        }
        JsErrorCode synSetEc = JsSetSyntheticModuleExport(goodMod, foreignName, localVal);
        if (synSetEc != JsErrorWrongRuntime)
        {
            JsSetCurrentContext(ctx2);
            JsRelease(foreignName, nullptr);
            JsSetCurrentContext(JS_INVALID_REFERENCE);
            JsDisposeRuntime(rt2);
            JsDisposeRuntime(rt1);
            return Fail(T, "JsSetSyntheticModuleExport must reject cross-runtime exportName with JsErrorWrongRuntime");
        }

        JsSetCurrentContext(ctx2);
        JsRelease(foreignName, nullptr);
        JsSetCurrentContext(JS_INVALID_REFERENCE);
        JsDisposeRuntime(rt2);
        JsDisposeRuntime(rt1);
        return 0;
    }

    inline int RunAll()
    {
        if (TestVersionAndCapabilities() != 0) return 1;
        if (TestBigIntApis() != 0) return 1;
        if (TestSyntheticModuleRecords() != 0) return 1;
        if (TestAdjustExternalMemory() != 0) return 1;
        if (TestObjectFreezeAndSeal() != 0) return 1;
        if (TestResetTimeZoneCache() != 0) return 1;
        if (TestResizableDataViewStorageAndCrossRuntimeValidation() != 0) return 1;
        return 0;
    }
}
