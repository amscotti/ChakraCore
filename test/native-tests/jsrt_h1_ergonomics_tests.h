//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Native JsRT tests for Wave 5 H1 host ergonomics (J-P1-3, J-P1-4, J-P1-5):
// 1. J-P1-3: JsParseWithOffsets / JsRunWithOffsets / JsParseModuleSourceWithOffsets
//    (runtime stack trace line+col and compile/syntax error line+col metadata).
// 2. J-P1-4: JsSetRuntimeOption / JsGetRuntimeOption
//    (ErrorStackTraceEnabled, ErrorStackTraceLimit, RegexBacktrackLimit,
//     MemoryLimit, MaxStackSize, plus invalid/null argument checks).
// 3. J-P1-5: JsSetCrossAgentWakeupCallback / JsProcessCrossAgentWakeups
//    (real two-thread Atomics.waitAsync/Atomics.notify without 2 ms polling,
//     FIFO pass order, finite one-shot timeout, safe clear/disposal under
//     concurrent notify).

#pragma once

#include "ChakraCore.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <limits.h>
#include <mutex>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <thread>
#include <vector>

#define H1E_CHECK(cond, msg) \
    do { \
        if (!(cond)) { \
            fprintf(stderr, "H1_ERGONOMICS FAIL (%s:%d): %s\n", __FILE__, __LINE__, (msg)); \
            return 1; \
        } \
    } while (0)

#define H1E_CHECK_EC(expr) \
    do { \
        JsErrorCode ec__ = (expr); \
        if (ec__ != JsNoError) { \
            fprintf(stderr, "H1_ERGONOMICS FAIL (%s:%d): %s returned 0x%x\n", \
                __FILE__, __LINE__, #expr, (unsigned)ec__); \
            return 1; \
        } \
    } while (0)

namespace JsrtH1ErgonomicsTests
{
    inline bool CopyJsString(JsValueRef val, std::string* out)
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
        if (len > 0)
        {
            size_t written = 0;
            if (JsCopyString(strVal, &(*out)[0], len, &written) != JsNoError)
            {
                return false;
            }
            out->resize(written);
        }
        return true;
    }

    inline bool GetIntProp(JsValueRef obj, const char* propName, int* outVal)
    {
        JsPropertyIdRef propId = JS_INVALID_REFERENCE;
        if (JsCreatePropertyId(propName, strlen(propName), &propId) != JsNoError) return false;
        JsValueRef val = JS_INVALID_REFERENCE;
        if (JsGetProperty(obj, propId, &val) != JsNoError) return false;
        return JsNumberToInt(val, outVal) == JsNoError;
    }

    inline bool GetStringProp(JsValueRef obj, const char* propName, std::string* outVal)
    {
        JsPropertyIdRef propId = JS_INVALID_REFERENCE;
        if (JsCreatePropertyId(propName, strlen(propName), &propId) != JsNoError) return false;
        JsValueRef val = JS_INVALID_REFERENCE;
        if (JsGetProperty(obj, propId, &val) != JsNoError) return false;
        return CopyJsString(val, outVal);
    }

    inline bool GetProperty(JsValueRef obj, const char* propName, JsValueRef* outVal)
    {
        JsPropertyIdRef propId = JS_INVALID_REFERENCE;
        if (JsCreatePropertyId(propName, strlen(propName), &propId) != JsNoError) return false;
        return JsGetProperty(obj, propId, outVal) == JsNoError;
    }

    inline int EvalUtf8(const char* src, const char* url, JsValueRef* outRes)
    {
        static std::atomic<JsSourceContext> nextSourceContext{1000};
        JsValueRef srcVal = JS_INVALID_REFERENCE;
        JsValueRef urlVal = JS_INVALID_REFERENCE;
        H1E_CHECK_EC(JsCreateString(src, strlen(src), &srcVal));
        H1E_CHECK_EC(JsCreateString(url, strlen(url), &urlVal));
        H1E_CHECK_EC(JsRun(srcVal, nextSourceContext.fetch_add(1, std::memory_order_relaxed), urlVal, JsParseScriptAttributeNone, outRes));
        return 0;
    }

    inline JsErrorCode CHAKRA_CALLBACK DummyNotifyModuleReady(
        _In_opt_ JsModuleRecord,
        _In_opt_ JsValueRef)
    {
        return JsNoError;
    }

    // -------------------------------------------------------------------------
    // J-P1-3: Script & Module Line/Column Offsets
    // -------------------------------------------------------------------------
    inline int TestScriptAndModuleOffsets()
    {
        JsRuntimeHandle runtime = JS_INVALID_REFERENCE;
        JsContextRef context = JS_INVALID_REFERENCE;
        H1E_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &runtime));
        H1E_CHECK_EC(JsCreateContext(runtime, &context));
        H1E_CHECK_EC(JsSetCurrentContext(context));

        JsValueRef urlVal = JS_INVALID_REFERENCE;
        H1E_CHECK_EC(JsCreateString("offset_script.js", strlen("offset_script.js"), &urlVal));

        // 1. JsRunWithOffsets runtime Error stack trace on line 0 and line 1.
        {
            const char* script =
                "function boom0() { try { throw new Error('line0'); } catch (e) { return e.stack; } }\n"
                "function boom1() { try { throw new Error('line1'); } catch (e) { return e.stack; } }\n"
                "boom0() + '|' + boom1();";
            JsValueRef srcVal = JS_INVALID_REFERENCE;
            JsValueRef resVal = JS_INVALID_REFERENCE;
            H1E_CHECK_EC(JsCreateString(script, strlen(script), &srcVal));
            H1E_CHECK_EC(JsRunWithOffsets(
                srcVal, 100, urlVal,
                JsParseScriptAttributeNone, 10, 20, &resVal));

            std::string stacks;
            H1E_CHECK(CopyJsString(resVal, &stacks), "copy runtime offset stacks");
            // Line 0 (dlnHost=10 => 1-based line 11), column shifted by +20:
            // "function boom0() { try { throw new Error('line0'); } catch (e) { return e.stack; } }"
            // 'throw' starts at 0-based col 25 -> +20 = 45 -> 1-based 46.
            if (stacks.find("offset_script.js:11:") == std::string::npos)
            {
                fprintf(stderr, "Actual stacks: %s\n", stacks.c_str());
                return 1;
            }
            // Extract 1-based column on line 11 and ensure it includes +20 shift.
            size_t pos11 = stacks.find("offset_script.js:11:");
            int col11 = atoi(stacks.c_str() + pos11 + strlen("offset_script.js:11:"));
            H1E_CHECK(col11 >= 45, "line 0 runtime stack column must include columnOffset=20");

            // Line 1 (dlnHost=10 + 1 => 1-based line 12), column NOT shifted by +20.
            H1E_CHECK(stacks.find("offset_script.js:12:") != std::string::npos,
                "line 1 runtime stack must report 1-based line 12");
            size_t pos12 = stacks.find("offset_script.js:12:");
            int col12 = atoi(stacks.c_str() + pos12 + strlen("offset_script.js:12:"));
            H1E_CHECK(col12 >= 20 && col12 < 45,
                "line 1 runtime stack column must NOT include columnOffset");
        }

        // 2. JsParseWithOffsets + executing parsed function.
        {
            const char* script = "(function(){ try { throw new Error('parsed'); } catch (e) { return e.stack; } })()";
            JsValueRef srcVal = JS_INVALID_REFERENCE;
            JsValueRef fnVal = JS_INVALID_REFERENCE;
            JsValueRef resVal = JS_INVALID_REFERENCE;
            JsValueRef globalObj = JS_INVALID_REFERENCE;
            H1E_CHECK_EC(JsCreateString(script, strlen(script), &srcVal));
            H1E_CHECK_EC(JsParseWithOffsets(
                srcVal, 101, urlVal,
                JsParseScriptAttributeNone, 25, 30, &fnVal));
            H1E_CHECK_EC(JsGetGlobalObject(&globalObj));
            H1E_CHECK_EC(JsCallFunction(fnVal, &globalObj, 1, &resVal));

            std::string stackStr;
            H1E_CHECK(CopyJsString(resVal, &stackStr), "copy JsParseWithOffsets stack");
            H1E_CHECK(stackStr.find("offset_script.js:26:") != std::string::npos,
                "JsParseWithOffsets must report 1-based line 26");
            size_t pos26 = stackStr.find("offset_script.js:26:");
            int col26 = atoi(stackStr.c_str() + pos26 + strlen("offset_script.js:26:"));
            H1E_CHECK(col26 >= 31, "JsParseWithOffsets line 0 column must include columnOffset=30");
        }

        // 3. JsRunWithOffsets compile/syntax error metadata on line 0 and line 1.
        {
            const char* badLine0 = "var = ;";
            JsValueRef srcVal = JS_INVALID_REFERENCE;
            JsValueRef resVal = JS_INVALID_REFERENCE;
            H1E_CHECK_EC(JsCreateString(badLine0, strlen(badLine0), &srcVal));
            JsErrorCode ec = JsRunWithOffsets(
                srcVal, 102, urlVal,
                JsParseScriptAttributeNone, 10, 20, &resVal);
            H1E_CHECK(ec == JsErrorScriptCompile, "syntax error on line 0 must fail compile");

            JsValueRef meta = JS_INVALID_REFERENCE;
            H1E_CHECK_EC(JsGetAndClearExceptionWithMetadata(&meta));
            int line = -1, col = -1, len = -1;
            std::string srcLine;
            H1E_CHECK(GetIntProp(meta, "line", &line), "meta.line");
            H1E_CHECK(GetIntProp(meta, "column", &col), "meta.column");
            H1E_CHECK(GetIntProp(meta, "length", &len), "meta.length");
            H1E_CHECK(GetStringProp(meta, "source", &srcLine), "meta.source");
            H1E_CHECK(line == 10, "compile error line 0 metadata.line == 10");
            H1E_CHECK(col == 24, "compile error line 0 metadata.column == 4 + 20");
            H1E_CHECK(len == 1, "compile error metadata.length preserved");
            H1E_CHECK(srcLine == "var = ;", "compile error metadata.source preserved");

            JsValueRef excObj = JS_INVALID_REFERENCE;
            H1E_CHECK(GetProperty(meta, "exception", &excObj), "meta.exception");
            int errLine = -1, errCol = -1;
            H1E_CHECK(GetIntProp(excObj, "line", &errLine), "error.line");
            H1E_CHECK(GetIntProp(excObj, "column", &errCol), "error.column");
            H1E_CHECK(errLine == 10 && errCol == 24, "SyntaxError object line/column match offsets");
        }

        {
            const char* badLine1 = "var ok = 1;\nvar = ;";
            JsValueRef srcVal = JS_INVALID_REFERENCE;
            JsValueRef resVal = JS_INVALID_REFERENCE;
            H1E_CHECK_EC(JsCreateString(badLine1, strlen(badLine1), &srcVal));
            JsErrorCode ec = JsParseWithOffsets(
                srcVal, 103, urlVal,
                JsParseScriptAttributeNone, 10, 20, &resVal);
            H1E_CHECK(ec == JsErrorScriptCompile, "syntax error on line 1 must fail compile");

            JsValueRef meta = JS_INVALID_REFERENCE;
            H1E_CHECK_EC(JsGetAndClearExceptionWithMetadata(&meta));
            int line = -1, col = -1;
            H1E_CHECK(GetIntProp(meta, "line", &line), "line1 meta.line");
            H1E_CHECK(GetIntProp(meta, "column", &col), "line1 meta.column");
            H1E_CHECK(line == 11, "compile error line 1 metadata.line == 11");
            H1E_CHECK(col == 4, "compile error line 1 metadata.column must NOT include columnOffset");
        }

        // 4. JsParseModuleSourceWithOffsets: compile error on line 0 & line 1, plus runtime stack.
        {
            H1E_CHECK_EC(JsSetModuleHostInfo(
                nullptr,
                JsModuleHostInfo_NotifyModuleReadyCallback,
                reinterpret_cast<void*>(&DummyNotifyModuleReady)));
            JsValueRef modUrl = JS_INVALID_REFERENCE;
            JsModuleRecord modRec = JS_INVALID_REFERENCE;
            JsValueRef excVal = JS_INVALID_REFERENCE;
            H1E_CHECK_EC(JsCreateString("mod_err0.mjs", strlen("mod_err0.mjs"), &modUrl));
            H1E_CHECK_EC(JsInitializeModuleRecord(nullptr, modUrl, &modRec));
            const char* badMod0 = "export const = 1;";
            JsErrorCode ec = JsParseModuleSourceWithOffsets(
                modRec, 1,
                reinterpret_cast<BYTE*>(const_cast<char*>(badMod0)),
                static_cast<unsigned int>(strlen(badMod0)),
                JsParseModuleSourceFlags_DataIsUTF8,
                5, 12, &excVal);
            H1E_CHECK(ec == JsErrorScriptCompile, "module syntax error line 0");
            H1E_CHECK(excVal != JS_INVALID_REFERENCE, "module syntax error produced exception");
            int line = -1, col = -1;
            H1E_CHECK(GetIntProp(excVal, "line", &line), "module line 0");
            H1E_CHECK(GetIntProp(excVal, "column", &col), "module column 0");
            H1E_CHECK(line == 5, "module syntax error line == 5");
            H1E_CHECK(col == 25, "module syntax error column == 13 + 12");
        }

        {
            H1E_CHECK_EC(JsSetModuleHostInfo(
                nullptr,
                JsModuleHostInfo_NotifyModuleReadyCallback,
                reinterpret_cast<void*>(&DummyNotifyModuleReady)));
            JsValueRef modUrl = JS_INVALID_REFERENCE;
            JsModuleRecord modRec = JS_INVALID_REFERENCE;
            JsValueRef excVal = JS_INVALID_REFERENCE;
            H1E_CHECK_EC(JsCreateString("mod_err1.mjs", strlen("mod_err1.mjs"), &modUrl));
            H1E_CHECK_EC(JsInitializeModuleRecord(nullptr, modUrl, &modRec));
            const char* badMod1 = "export const a = 1;\nexport const = 2;";
            JsErrorCode ec = JsParseModuleSourceWithOffsets(
                modRec, 2,
                reinterpret_cast<BYTE*>(const_cast<char*>(badMod1)),
                static_cast<unsigned int>(strlen(badMod1)),
                JsParseModuleSourceFlags_DataIsUTF8,
                5, 12, &excVal);
            H1E_CHECK(ec == JsErrorScriptCompile, "module syntax error line 1");
            int line = -1, col = -1;
            H1E_CHECK(GetIntProp(excVal, "line", &line), "module line 1");
            H1E_CHECK(GetIntProp(excVal, "column", &col), "module column 1");
            H1E_CHECK(line == 6, "module syntax error line == 6");
            H1E_CHECK(col == 13, "module syntax error line 1 column unshifted");
        }

        {
            H1E_CHECK_EC(JsSetModuleHostInfo(
                nullptr,
                JsModuleHostInfo_NotifyModuleReadyCallback,
                reinterpret_cast<void*>(&DummyNotifyModuleReady)));
            JsValueRef modUrl = JS_INVALID_REFERENCE;
            JsModuleRecord modRec = JS_INVALID_REFERENCE;
            JsValueRef excVal = JS_INVALID_REFERENCE;
            H1E_CHECK_EC(JsCreateString("mod_run.mjs", strlen("mod_run.mjs"), &modUrl));
            H1E_CHECK_EC(JsInitializeModuleRecord(nullptr, modUrl, &modRec));
            const char* runMod =
                "function m0() { try { throw new Error('m0'); } catch (e) { globalThis.__modStack0 = e.stack; } }\n"
                "function m1() { try { throw new Error('m1'); } catch (e) { globalThis.__modStack1 = e.stack; } }\n"
                "m0(); m1();";
            H1E_CHECK_EC(JsParseModuleSourceWithOffsets(
                modRec, 3,
                reinterpret_cast<BYTE*>(const_cast<char*>(runMod)),
                static_cast<unsigned int>(strlen(runMod)),
                JsParseModuleSourceFlags_DataIsUTF8,
                7, 15, &excVal));
            JsValueRef evalRes = JS_INVALID_REFERENCE;
            H1E_CHECK_EC(JsModuleEvaluation(modRec, &evalRes));

            JsValueRef globalObj = JS_INVALID_REFERENCE;
            H1E_CHECK_EC(JsGetGlobalObject(&globalObj));
            std::string st0, st1;
            H1E_CHECK(GetStringProp(globalObj, "__modStack0", &st0), "get __modStack0");
            H1E_CHECK(GetStringProp(globalObj, "__modStack1", &st1), "get __modStack1");
            H1E_CHECK(st0.find("mod_run.mjs:8:") != std::string::npos, "module line 0 stack == 8");
            size_t p0 = st0.find("mod_run.mjs:8:");
            int c0 = atoi(st0.c_str() + p0 + strlen("mod_run.mjs:8:"));
            H1E_CHECK(c0 >= 30, "module line 0 stack column shifted by +15");

            H1E_CHECK(st1.find("mod_run.mjs:9:") != std::string::npos, "module line 1 stack == 9");
            size_t p1 = st1.find("mod_run.mjs:9:");
            int c1 = atoi(st1.c_str() + p1 + strlen("mod_run.mjs:9:"));
            H1E_CHECK(c1 >= 15 && c1 < 35, "module line 1 stack column unshifted");
        }

        H1E_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
        H1E_CHECK_EC(JsDisposeRuntime(runtime));

        // 2A-6 / 2A-7 hardening checks:
        // (a) Thread-affinity rejection on ErrorStackTraceEnabled / RegexBacktrackLimit /
        //     MaxStackSize when bound to another thread, while single-threaded calls with
        //     no active context still succeed.
        // (b) Error.stackTraceLimit snapshot walk handles sibling contexts & ShadowRealm
        //     isolation safely without corrupting scriptContextList on reentrant setters.
        {
            JsRuntimeHandle rt2 = JS_INVALID_REFERENCE;
            JsContextRef ctxA = JS_INVALID_REFERENCE;
            JsContextRef ctxB = JS_INVALID_REFERENCE;
            H1E_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt2));

            // Single-threaded calls with no active context must succeed.
            H1E_CHECK_EC(JsSetRuntimeOption(rt2, JsRuntimeOptionErrorStackTraceEnabled, 0));
            H1E_CHECK_EC(JsSetRuntimeOption(rt2, JsRuntimeOptionErrorStackTraceEnabled, 1));
            H1E_CHECK_EC(JsSetRuntimeOption(rt2, JsRuntimeOptionRegexBacktrackLimit, 321));
            H1E_CHECK_EC(JsSetRuntimeOption(rt2, JsRuntimeOptionMaxStackSize, 128ULL * 1024ULL));
            H1E_CHECK_EC(JsSetRuntimeOption(rt2, JsRuntimeOptionMaxStackSize, 0));

            H1E_CHECK_EC(JsCreateContext(rt2, &ctxA));
            H1E_CHECK_EC(JsCreateContext(rt2, &ctxB));
            H1E_CHECK_EC(JsSetCurrentContext(ctxA));

            JsErrorCode wtEn = JsNoError;
            JsErrorCode wtRe = JsNoError;
            JsErrorCode wtSt = JsNoError;
            std::thread tWrong([rt2, &wtEn, &wtRe, &wtSt]() {
                wtEn = JsSetRuntimeOption(rt2, JsRuntimeOptionErrorStackTraceEnabled, 0);
                wtRe = JsSetRuntimeOption(rt2, JsRuntimeOptionRegexBacktrackLimit, 999);
                wtSt = JsSetRuntimeOption(rt2, JsRuntimeOptionMaxStackSize, 256ULL * 1024ULL);
            });
            tWrong.join();
            H1E_CHECK(wtEn == JsErrorWrongThread, "ErrorStackTraceEnabled wrong thread rejected");
            H1E_CHECK(wtRe == JsErrorWrongThread, "RegexBacktrackLimit wrong thread rejected");
            H1E_CHECK(wtSt == JsErrorWrongThread, "MaxStackSize wrong thread rejected");

            uint64_t optVal = 0;
            H1E_CHECK_EC(JsGetRuntimeOption(rt2, JsRuntimeOptionErrorStackTraceEnabled, &optVal));
            H1E_CHECK(optVal == 1, "ErrorStackTraceEnabled unmutated after wrong-thread rejection");
            H1E_CHECK_EC(JsGetRuntimeOption(rt2, JsRuntimeOptionRegexBacktrackLimit, &optVal));
            H1E_CHECK(optVal == 321, "RegexBacktrackLimit unmutated after wrong-thread rejection");
            H1E_CHECK_EC(JsGetRuntimeOption(rt2, JsRuntimeOptionMaxStackSize, &optVal));
            H1E_CHECK(optVal == 0, "MaxStackSize unmutated after wrong-thread rejection");

            // Reentrant setter in ctxA that creates a ShadowRealm (mutating scriptContextList)
            // while propagating ErrorStackTraceLimit across ctxA and ctxB.
            JsValueRef rVal = JS_INVALID_REFERENCE;
            H1E_CHECK(EvalUtf8(
                "var __sr = (typeof ShadowRealm === 'function') ? new ShadowRealm() : null;"
                "var __setterCalls = 0;"
                "Object.defineProperty(Error, 'stackTraceLimit', {"
                "  configurable: true,"
                "  set: function(v) {"
                "    __setterCalls++;"
                "    if (typeof ShadowRealm === 'function') { new ShadowRealm(); }"
                "    Error.__lastLimit = v;"
                "  },"
                "  get: function() { return Error.__lastLimit; }"
                "}); true;",
                "opt_snapshot_setter.js", &rVal) == 0, "install list-mutating setter");
            H1E_CHECK_EC(JsSetRuntimeOption(rt2, JsRuntimeOptionErrorStackTraceLimit, 7));

            H1E_CHECK(EvalUtf8("__setterCalls === 1 && Error.__lastLimit === 7", "opt_snap_a.js", &rVal) == 0,
                "verify ctxA setter ran once");
            bool snapAOk = false;
            H1E_CHECK_EC(JsBooleanToBool(rVal, &snapAOk));
            H1E_CHECK(snapAOk, "ctxA setter updated safely");

            // ShadowRealm inner Error.stackTraceLimit must remain isolated at default 10.
            H1E_CHECK(EvalUtf8("(__sr === null) ? true : (__sr.evaluate('Error.stackTraceLimit') === 10);",
                "opt_snap_sr.js", &rVal) == 0, "check ShadowRealm Error.stackTraceLimit");
            bool srOk = false;
            H1E_CHECK_EC(JsBooleanToBool(rVal, &srOk));
            H1E_CHECK(srOk, "ShadowRealm inner Error.stackTraceLimit skipped");

            // Sibling ctxB was also updated.
            H1E_CHECK_EC(JsSetCurrentContext(ctxB));
            H1E_CHECK(EvalUtf8("Error.stackTraceLimit === 7", "opt_snap_b.js", &rVal) == 0, "check ctxB limit");
            bool snapBOk = false;
            H1E_CHECK_EC(JsBooleanToBool(rVal, &snapBOk));
            H1E_CHECK(snapBOk, "sibling ctxB Error.stackTraceLimit updated to 7");

            H1E_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
            H1E_CHECK_EC(JsDisposeRuntime(rt2));
        }

        return 0;
    }

    // -------------------------------------------------------------------------
    // J-P1-4: Public Runtime Options
    // -------------------------------------------------------------------------
    inline int CountLines(const std::string& s)
    {
        if (s.empty()) return 0;
        int lines = 1;
        for (size_t i = 0; i < s.size(); i++)
        {
            if (s[i] == '\n') lines++;
        }
        return lines;
    }

    inline int TestRuntimeOptions()
    {
        JsRuntimeHandle runtime = JS_INVALID_REFERENCE;
        JsContextRef context = JS_INVALID_REFERENCE;
        H1E_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &runtime));

        // Invalid / null argument checks.
        uint64_t val = 999;
        H1E_CHECK(JsSetRuntimeOption(nullptr, JsRuntimeOptionErrorStackTraceEnabled, 1) == JsErrorInvalidArgument,
            "null runtime on set");
        H1E_CHECK(JsGetRuntimeOption(nullptr, JsRuntimeOptionErrorStackTraceEnabled, &val) == JsErrorInvalidArgument,
            "null runtime on get");
        H1E_CHECK(JsGetRuntimeOption(runtime, JsRuntimeOptionErrorStackTraceEnabled, nullptr) == JsErrorNullArgument,
            "null out value on get");
        H1E_CHECK(JsSetRuntimeOption(runtime, static_cast<JsRuntimeOption>(999), 0) == JsErrorInvalidArgument,
            "unknown option on set");
        H1E_CHECK(JsGetRuntimeOption(runtime, static_cast<JsRuntimeOption>(999), &val) == JsErrorInvalidArgument,
            "unknown option on get");
        H1E_CHECK(JsSetRuntimeOption(runtime, JsRuntimeOptionErrorStackTraceEnabled, 2) == JsErrorInvalidArgument,
            "ErrorStackTraceEnabled > 1 rejected");
        H1E_CHECK(JsSetRuntimeOption(runtime, JsRuntimeOptionErrorStackTraceLimit, static_cast<uint64_t>(UINT32_MAX) + 1ULL) == JsErrorInvalidArgument,
            "ErrorStackTraceLimit > UINT32_MAX rejected");
        H1E_CHECK(JsSetRuntimeOption(runtime, JsRuntimeOptionMaxStackSize, 1024) == JsErrorInvalidArgument,
            "MaxStackSize < 64 KiB rejected");
        H1E_CHECK(JsSetRuntimeOption(runtime, JsRuntimeOptionMaxStackSize, (1ULL << 30) + 1ULL) == JsErrorInvalidArgument,
            "MaxStackSize > 1 GiB rejected");

        // Verify defaults before any context exists.
        H1E_CHECK_EC(JsGetRuntimeOption(runtime, JsRuntimeOptionErrorStackTraceEnabled, &val));
        H1E_CHECK(val == 1, "default ErrorStackTraceEnabled == 1");
        H1E_CHECK_EC(JsGetRuntimeOption(runtime, JsRuntimeOptionErrorStackTraceLimit, &val));
        H1E_CHECK(val == 10, "default ErrorStackTraceLimit == 10");
        H1E_CHECK_EC(JsGetRuntimeOption(runtime, JsRuntimeOptionRegexBacktrackLimit, &val));
        H1E_CHECK(val == 0, "default RegexBacktrackLimit == 0");
        H1E_CHECK_EC(JsGetRuntimeOption(runtime, JsRuntimeOptionMaxStackSize, &val));
        H1E_CHECK(val == 0, "default MaxStackSize == 0");

        // Set ErrorStackTraceLimit BEFORE context creation and verify new context inherits it.
        H1E_CHECK_EC(JsSetRuntimeOption(runtime, JsRuntimeOptionErrorStackTraceLimit, 2));
        H1E_CHECK_EC(JsCreateContext(runtime, &context));
        H1E_CHECK_EC(JsSetCurrentContext(context));

        JsValueRef res = JS_INVALID_REFERENCE;
        H1E_CHECK(EvalUtf8("Error.stackTraceLimit", "opt_limit0.js", &res) == 0, "read Error.stackTraceLimit");
        int intRes = -1;
        H1E_CHECK_EC(JsNumberToInt(res, &intRes));
        H1E_CHECK(intRes == 2, "new context inherited ErrorStackTraceLimit == 2");

        H1E_CHECK(EvalUtf8("function d(n){ try { if (n>0) return d(n-1); throw new Error('lim'); } catch (e) { return e.stack; } } d(8);", "opt_limit1.js", &res) == 0,
            "run deep stack with limit 2");
        std::string limitedStack;
        H1E_CHECK(CopyJsString(res, &limitedStack), "copy limited stack");
        H1E_CHECK(CountLines(limitedStack) <= 3, "stack trace limited to header + 2 frames");

        // Update ErrorStackTraceLimit on existing context.
        H1E_CHECK_EC(JsSetRuntimeOption(runtime, JsRuntimeOptionErrorStackTraceLimit, 5));
        H1E_CHECK_EC(JsGetRuntimeOption(runtime, JsRuntimeOptionErrorStackTraceLimit, &val));
        H1E_CHECK(val == 5, "ErrorStackTraceLimit updated to 5");
        H1E_CHECK(EvalUtf8("Error.stackTraceLimit", "opt_limit2.js", &res) == 0, "read updated Error.stackTraceLimit");
        H1E_CHECK_EC(JsNumberToInt(res, &intRes));
        H1E_CHECK(intRes == 5, "existing context Error.stackTraceLimit updated to 5");

        // Wrong-thread check for ErrorStackTraceLimit must return JsErrorWrongThread
        // and leave runtime option value unmutated.
        JsErrorCode wrongThreadEc = JsNoError;
        std::thread wrongThread([runtime, &wrongThreadEc]() {
            wrongThreadEc = JsSetRuntimeOption(runtime, JsRuntimeOptionErrorStackTraceLimit, 77);
        });
        wrongThread.join();
        H1E_CHECK(wrongThreadEc == JsErrorWrongThread, "ErrorStackTraceLimit from wrong thread rejected");
        H1E_CHECK_EC(JsGetRuntimeOption(runtime, JsRuntimeOptionErrorStackTraceLimit, &val));
        H1E_CHECK(val == 5, "ErrorStackTraceLimit unmutated after wrong-thread rejection");

        // Throwing setter on Error.stackTraceLimit must be caught inside JsSetRuntimeOption
        // and surface cleanly as JsErrorScriptException (never escape extern "C").
        H1E_CHECK(EvalUtf8(
            "Object.defineProperty(Error, 'stackTraceLimit', {"
            "  configurable: true,"
            "  set: function() { throw new Error('setter-boom'); }"
            "}); true;",
            "opt_throwing_setter.js", &res) == 0, "install throwing Error.stackTraceLimit setter");
        JsErrorCode setterEc = JsSetRuntimeOption(runtime, JsRuntimeOptionErrorStackTraceLimit, 9);
        H1E_CHECK(setterEc == JsErrorScriptException, "throwing setter returns JsErrorScriptException");
        JsValueRef thrownEx = JS_INVALID_REFERENCE;
        H1E_CHECK_EC(JsGetAndClearException(&thrownEx));
        JsValueRef exStrRef = JS_INVALID_REFERENCE;
        H1E_CHECK_EC(JsConvertValueToString(thrownEx, &exStrRef));
        std::string exStr;
        H1E_CHECK(CopyJsString(exStrRef, &exStr), "copy setter exception string");
        H1E_CHECK(exStr.find("setter-boom") != std::string::npos, "recovered setter-boom exception");
        H1E_CHECK(EvalUtf8("delete Error.stackTraceLimit; Error.stackTraceLimit = 5;", "opt_restore_limit.js", &res) == 0,
            "restore Error.stackTraceLimit");

        // ErrorStackTraceEnabled toggle 0 -> 1.
        H1E_CHECK_EC(JsSetRuntimeOption(runtime, JsRuntimeOptionErrorStackTraceEnabled, 0));
        H1E_CHECK_EC(JsGetRuntimeOption(runtime, JsRuntimeOptionErrorStackTraceEnabled, &val));
        H1E_CHECK(val == 0, "ErrorStackTraceEnabled == 0");
        H1E_CHECK(EvalUtf8("function f(){ try { throw new Error('nostack'); } catch (e) { return e.stack; } } f();", "opt_nostack.js", &res) == 0,
            "error with stack trace disabled");
        JsValueType vt = JsUndefined;
        H1E_CHECK_EC(JsGetValueType(res, &vt));
        if (vt == JsString)
        {
            std::string noStackStr;
            H1E_CHECK(CopyJsString(res, &noStackStr), "copy disabled stack");
            H1E_CHECK(noStackStr.find("opt_nostack.js") == std::string::npos,
                "disabled stack trace must not capture frame locations");
        }

        H1E_CHECK_EC(JsSetRuntimeOption(runtime, JsRuntimeOptionErrorStackTraceEnabled, 1));
        H1E_CHECK(EvalUtf8("function f2(){ try { throw new Error('withstack'); } catch (e) { return e.stack; } } f2();", "opt_withstack.js", &res) == 0,
            "error with stack trace re-enabled");
        std::string withStackStr;
        H1E_CHECK(CopyJsString(res, &withStackStr), "copy re-enabled stack");
        H1E_CHECK(withStackStr.find("opt_withstack.js") != std::string::npos,
            "re-enabled stack trace captures frames");

        // RegexBacktrackLimit (ReDoS guard).
        H1E_CHECK_EC(JsSetRuntimeOption(runtime, JsRuntimeOptionRegexBacktrackLimit, 500));
        H1E_CHECK_EC(JsGetRuntimeOption(runtime, JsRuntimeOptionRegexBacktrackLimit, &val));
        H1E_CHECK(val == 500, "RegexBacktrackLimit == 500");
        H1E_CHECK(EvalUtf8(
            "(function(){ try { /^(a+)+$/.test('aaaaaaaaaaaaaaaaaaaaaaaa!'); return 'no-throw'; } "
            "catch (e) { return (e instanceof RangeError) ? 'range-error' : ('other:' + e); } })()",
            "opt_redos.js", &res) == 0, "run ReDoS under backtrack limit");
        std::string redosOut;
        H1E_CHECK(CopyJsString(res, &redosOut), "copy ReDoS result");
        H1E_CHECK(redosOut == "range-error", "ReDoS threw RangeError when exceeding backtrack limit");

        // Reset RegexBacktrackLimit to 0 (default).
        H1E_CHECK_EC(JsSetRuntimeOption(runtime, JsRuntimeOptionRegexBacktrackLimit, 0));
        H1E_CHECK(EvalUtf8("/^(a+)+$/.test('aaaa')", "opt_regex_ok.js", &res) == 0, "normal regex after reset");
        bool matched = false;
        H1E_CHECK_EC(JsBooleanToBool(res, &matched));
        H1E_CHECK(matched, "normal regex matches");

        // MemoryLimit forwarding.
        const uint64_t memCap = 32ULL * 1024ULL * 1024ULL;
        H1E_CHECK_EC(JsSetRuntimeOption(runtime, JsRuntimeOptionMemoryLimit, memCap));
        H1E_CHECK_EC(JsGetRuntimeOption(runtime, JsRuntimeOptionMemoryLimit, &val));
        H1E_CHECK(val == memCap, "MemoryLimit round-trip");
        size_t directMemLimit = 0;
        H1E_CHECK_EC(JsGetRuntimeMemoryLimit(runtime, &directMemLimit));
        H1E_CHECK(directMemLimit == memCap, "MemoryLimit matches JsGetRuntimeMemoryLimit");
        H1E_CHECK_EC(JsSetRuntimeOption(runtime, JsRuntimeOptionMemoryLimit, static_cast<uint64_t>(static_cast<size_t>(-1))));

        // MaxStackSize: cap to 128 KiB, verify shallow call succeeds, deep recursion
        // throws Error much earlier than default, and reset to 0 restores deeper recursion.
        const uint64_t stackCap = 128ULL * 1024ULL;
        H1E_CHECK_EC(JsSetRuntimeOption(runtime, JsRuntimeOptionMaxStackSize, stackCap));
        H1E_CHECK_EC(JsGetRuntimeOption(runtime, JsRuntimeOptionMaxStackSize, &val));
        H1E_CHECK(val == stackCap, "MaxStackSize == 128 KiB");
        H1E_CHECK(EvalUtf8(
            "(function(){ "
            "  function ok(a,b){ return a+b; } "
            "  var s = ok(20, 22); "
            "  var depth = 0; "
            "  function rec(){ depth++; return rec() + 1; } "
            "  try { rec(); return 'no-so'; } catch (e) { globalThis.__cappedDepth = depth; return s + ':' + (e instanceof Error); } "
            "})()",
            "opt_stack.js", &res) == 0, "run MaxStackSize test");
        std::string stackOut;
        H1E_CHECK(CopyJsString(res, &stackOut), "copy MaxStackSize result");
        H1E_CHECK(stackOut == "42:true", "MaxStackSize allows shallow calls and catches deep recursion");

        H1E_CHECK_EC(JsSetRuntimeOption(runtime, JsRuntimeOptionMaxStackSize, 0));
        H1E_CHECK_EC(JsGetRuntimeOption(runtime, JsRuntimeOptionMaxStackSize, &val));
        H1E_CHECK(val == 0, "MaxStackSize reset to 0");
        H1E_CHECK(EvalUtf8(
            "(function(){ "
            "  var target = (globalThis.__cappedDepth || 0) + 100; "
            "  function reach(n){ if (n <= 0) return 'ok'; return reach(n - 1); } "
            "  return (globalThis.__cappedDepth > 0) && (reach(target) === 'ok'); "
            "})()",
            "opt_stack_reset.js", &res) == 0, "run MaxStackSize reset depth test");
        bool deeperOk = false;
        H1E_CHECK_EC(JsBooleanToBool(res, &deeperOk));
        H1E_CHECK(deeperOk, "MaxStackSize reset to 0 permits deeper recursion");

        H1E_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
        H1E_CHECK_EC(JsDisposeRuntime(runtime));

        // 2A-6 / 2A-7 hardening checks:
        // (a) Thread-affinity rejection on ErrorStackTraceEnabled / RegexBacktrackLimit /
        //     MaxStackSize when bound to another thread, while single-threaded calls with
        //     no active context still succeed.
        // (b) Error.stackTraceLimit snapshot walk handles sibling contexts & ShadowRealm
        //     isolation safely without corrupting scriptContextList on reentrant setters.
        {
            JsRuntimeHandle rt2 = JS_INVALID_REFERENCE;
            JsContextRef ctxA = JS_INVALID_REFERENCE;
            JsContextRef ctxB = JS_INVALID_REFERENCE;
            H1E_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rt2));

            // Single-threaded calls with no active context must succeed.
            H1E_CHECK_EC(JsSetRuntimeOption(rt2, JsRuntimeOptionErrorStackTraceEnabled, 0));
            H1E_CHECK_EC(JsSetRuntimeOption(rt2, JsRuntimeOptionErrorStackTraceEnabled, 1));
            H1E_CHECK_EC(JsSetRuntimeOption(rt2, JsRuntimeOptionRegexBacktrackLimit, 321));
            H1E_CHECK_EC(JsSetRuntimeOption(rt2, JsRuntimeOptionMaxStackSize, 128ULL * 1024ULL));
            H1E_CHECK_EC(JsSetRuntimeOption(rt2, JsRuntimeOptionMaxStackSize, 0));

            H1E_CHECK_EC(JsCreateContext(rt2, &ctxA));
            H1E_CHECK_EC(JsCreateContext(rt2, &ctxB));
            H1E_CHECK_EC(JsSetCurrentContext(ctxA));

            JsErrorCode wtEn = JsNoError;
            JsErrorCode wtRe = JsNoError;
            JsErrorCode wtSt = JsNoError;
            std::thread tWrong([rt2, &wtEn, &wtRe, &wtSt]() {
                wtEn = JsSetRuntimeOption(rt2, JsRuntimeOptionErrorStackTraceEnabled, 0);
                wtRe = JsSetRuntimeOption(rt2, JsRuntimeOptionRegexBacktrackLimit, 999);
                wtSt = JsSetRuntimeOption(rt2, JsRuntimeOptionMaxStackSize, 256ULL * 1024ULL);
            });
            tWrong.join();
            H1E_CHECK(wtEn == JsErrorWrongThread, "ErrorStackTraceEnabled wrong thread rejected");
            H1E_CHECK(wtRe == JsErrorWrongThread, "RegexBacktrackLimit wrong thread rejected");
            H1E_CHECK(wtSt == JsErrorWrongThread, "MaxStackSize wrong thread rejected");

            uint64_t optVal = 0;
            H1E_CHECK_EC(JsGetRuntimeOption(rt2, JsRuntimeOptionErrorStackTraceEnabled, &optVal));
            H1E_CHECK(optVal == 1, "ErrorStackTraceEnabled unmutated after wrong-thread rejection");
            H1E_CHECK_EC(JsGetRuntimeOption(rt2, JsRuntimeOptionRegexBacktrackLimit, &optVal));
            H1E_CHECK(optVal == 321, "RegexBacktrackLimit unmutated after wrong-thread rejection");
            H1E_CHECK_EC(JsGetRuntimeOption(rt2, JsRuntimeOptionMaxStackSize, &optVal));
            H1E_CHECK(optVal == 0, "MaxStackSize unmutated after wrong-thread rejection");

            // Reentrant setter in ctxA that creates a ShadowRealm (mutating scriptContextList)
            // while propagating ErrorStackTraceLimit across ctxA and ctxB.
            JsValueRef rVal = JS_INVALID_REFERENCE;
            H1E_CHECK(EvalUtf8(
                "var __sr = (typeof ShadowRealm === 'function') ? new ShadowRealm() : null;"
                "var __setterCalls = 0;"
                "Object.defineProperty(Error, 'stackTraceLimit', {"
                "  configurable: true,"
                "  set: function(v) {"
                "    __setterCalls++;"
                "    if (typeof ShadowRealm === 'function') { new ShadowRealm(); }"
                "    Error.__lastLimit = v;"
                "  },"
                "  get: function() { return Error.__lastLimit; }"
                "}); true;",
                "opt_snapshot_setter.js", &rVal) == 0, "install list-mutating setter");
            H1E_CHECK_EC(JsSetRuntimeOption(rt2, JsRuntimeOptionErrorStackTraceLimit, 7));

            H1E_CHECK(EvalUtf8("__setterCalls === 1 && Error.__lastLimit === 7", "opt_snap_a.js", &rVal) == 0,
                "verify ctxA setter ran once");
            bool snapAOk = false;
            H1E_CHECK_EC(JsBooleanToBool(rVal, &snapAOk));
            H1E_CHECK(snapAOk, "ctxA setter updated safely");

            // ShadowRealm inner Error.stackTraceLimit must remain isolated at default 10.
            H1E_CHECK(EvalUtf8("(__sr === null) ? true : (__sr.evaluate('Error.stackTraceLimit') === 10);",
                "opt_snap_sr.js", &rVal) == 0, "check ShadowRealm Error.stackTraceLimit");
            bool srOk = false;
            H1E_CHECK_EC(JsBooleanToBool(rVal, &srOk));
            H1E_CHECK(srOk, "ShadowRealm inner Error.stackTraceLimit skipped");

            // Sibling ctxB was also updated.
            H1E_CHECK_EC(JsSetCurrentContext(ctxB));
            H1E_CHECK(EvalUtf8("Error.stackTraceLimit === 7", "opt_snap_b.js", &rVal) == 0, "check ctxB limit");
            bool snapBOk = false;
            H1E_CHECK_EC(JsBooleanToBool(rVal, &snapBOk));
            H1E_CHECK(snapBOk, "sibling ctxB Error.stackTraceLimit updated to 7");

            H1E_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
            H1E_CHECK_EC(JsDisposeRuntime(rt2));
        }

        return 0;
    }

    // -------------------------------------------------------------------------
    // J-P1-5: Cross-Agent Atomics.waitAsync Direct Wakeup Hook
    // -------------------------------------------------------------------------
    struct WakeupSyncState
    {
        std::mutex mu;
        std::condition_variable cv;
        std::atomic<int> callbackCount{0};
        std::atomic<bool> freed{false};
    };

    inline void CHAKRA_CALLBACK OnCrossAgentWakeup(void* callbackState)
    {
        WakeupSyncState* st = static_cast<WakeupSyncState*>(callbackState);
        if (st == nullptr) return;
        if (st->freed.load(std::memory_order_acquire))
        {
            fprintf(stderr, "H1_ERGONOMICS FAIL: wakeup callback invoked after callbackState freed!\n");
            abort();
        }
        {
            std::lock_guard<std::mutex> lk(st->mu);
            st->callbackCount.fetch_add(1, std::memory_order_release);
        }
        st->cv.notify_all();
    }

    struct TaskRecord
    {
        JsValueRef fn;
        unsigned int delayMs;
    };

    struct HostQueues
    {
        std::vector<JsValueRef> microtasks;
        std::vector<TaskRecord> timers;
        int totalTimerEnqueues = 0;
    };

    struct BatchAgentSlot
    {
        JsRuntimeHandle rt = JS_INVALID_REFERENCE;
        JsContextRef ctx = JS_INVALID_REFERENCE;
        HostQueues queues;
        std::atomic<int> wakeups{0};
    };

    inline void CHAKRA_CALLBACK OnBatchAgentWakeup(void* state)
    {
        static_cast<BatchAgentSlot*>(state)->wakeups.fetch_add(1, std::memory_order_release);
    }

    inline void CHAKRA_CALLBACK EnqueueMicrotask(JsValueRef task, void* state)
    {
        HostQueues* q = static_cast<HostQueues*>(state);
        JsAddRef(task, nullptr);
        q->microtasks.push_back(task);
    }

    inline void CHAKRA_CALLBACK EnqueueTimer(JsValueRef task, unsigned int delayMs, void* state)
    {
        HostQueues* q = static_cast<HostQueues*>(state);
        JsAddRef(task, nullptr);
        q->timers.push_back(TaskRecord{task, delayMs});
        q->totalTimerEnqueues++;
    }

    inline int DrainMicrotasks(HostQueues* q)
    {
        JsValueRef globalObj = JS_INVALID_REFERENCE;
        H1E_CHECK_EC(JsGetGlobalObject(&globalObj));
        while (!q->microtasks.empty())
        {
            JsValueRef fn = q->microtasks.front();
            q->microtasks.erase(q->microtasks.begin());
            JsValueRef res = JS_INVALID_REFERENCE;
            JsErrorCode ec = JsCallFunction(fn, &globalObj, 1, &res);
            JsRelease(fn, nullptr);
            H1E_CHECK_EC(ec);
        }
        return 0;
    }

    inline void ReleaseHostQueues(HostQueues* q)
    {
        for (size_t i = 0; i < q->microtasks.size(); i++)
        {
            JsRelease(q->microtasks[i], nullptr);
        }
        q->microtasks.clear();
        for (size_t i = 0; i < q->timers.size(); i++)
        {
            JsRelease(q->timers[i].fn, nullptr);
        }
        q->timers.clear();
    }

    inline int TestCrossAgentWakeupHook()
    {
        // Argument validation.
        H1E_CHECK(JsSetCrossAgentWakeupCallback(nullptr, OnCrossAgentWakeup, nullptr) == JsErrorInvalidArgument,
            "JsSetCrossAgentWakeupCallback null runtime");
        H1E_CHECK(JsProcessCrossAgentWakeups() == JsErrorNoCurrentContext,
            "JsProcessCrossAgentWakeups without context");

        // Part A: Immediate two-thread wakeup WITHOUT 2 ms timer polling + FIFO order + finite timeout.
        {
            JsRuntimeHandle rtA = JS_INVALID_REFERENCE;
            JsContextRef ctxA = JS_INVALID_REFERENCE;
            H1E_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rtA));
            H1E_CHECK_EC(JsCreateContext(rtA, &ctxA));
            H1E_CHECK_EC(JsSetCurrentContext(ctxA));

            HostQueues queuesA;
            WakeupSyncState syncState;
            H1E_CHECK_EC(JsSetPromiseContinuationCallback(EnqueueMicrotask, &queuesA));
            H1E_CHECK_EC(JsSetTimerContinuationCallback(EnqueueTimer, &queuesA));
            H1E_CHECK_EC(JsSetCrossAgentWakeupCallback(rtA, OnCrossAgentWakeup, &syncState));

            // 2A-6: Calling JsSetCrossAgentWakeupCallback from another thread while
            // rtA is active on this thread must fail with JsErrorWrongThread.
            {
                JsErrorCode wrongCbEc = JsNoError;
                std::thread wrongCbThread([rtA, &wrongCbEc]() {
                    wrongCbEc = JsSetCrossAgentWakeupCallback(rtA, nullptr, nullptr);
                });
                wrongCbThread.join();
                H1E_CHECK(wrongCbEc == JsErrorWrongThread,
                    "JsSetCrossAgentWakeupCallback from wrong thread rejected");
            }

            JsValueRef sabVal = JS_INVALID_REFERENCE;
            H1E_CHECK(EvalUtf8(
                "var sab = new SharedArrayBuffer(16);"
                "var ia = new Int32Array(sab);"
                "var log = [];"
                "var r1 = Atomics.waitAsync(ia, 0, 0);"
                "var r2 = Atomics.waitAsync(ia, 0, 0);"
                "r1.value.then(function(v){ log.push('w1:' + v); });"
                "r2.value.then(function(v){ log.push('w2:' + v); });"
                "var rTimeout = Atomics.waitAsync(ia, 1, 0, 25);"
                "rTimeout.value.then(function(v){ log.push('wt:' + v); });"
                "sab;",
                "waiter.js", &sabVal) == 0, "setup waitAsync on agent A");

            // Drain any initial microtasks; verify ONLY the 1 finite-timeout task was enqueued
            // (zero 2 ms monitor polling tasks!).
            H1E_CHECK(DrainMicrotasks(&queuesA) == 0, "drain initial microtasks");
            H1E_CHECK(queuesA.totalTimerEnqueues == 1,
                "expected exactly 1 timer enqueue (one-shot finite timeout), ZERO 2 ms polling tasks");
            H1E_CHECK(queuesA.timers[0].delayMs == 25, "finite timeout delay == 25 ms");

            // Share SAB to foreign thread B.
            JsSharedArrayBufferContentHandle sharedContent = nullptr;
            H1E_CHECK_EC(JsGetSharedArrayBufferContent(sabVal, &sharedContent));

            // Fire finite timeout on slot 1 first to verify one-shot timeout works with hook active.
            {
                JsValueRef globalObj = JS_INVALID_REFERENCE;
                H1E_CHECK_EC(JsGetGlobalObject(&globalObj));
                JsValueRef timeoutFn = queuesA.timers[0].fn;
                queuesA.timers.erase(queuesA.timers.begin());
                JsValueRef dummy = JS_INVALID_REFERENCE;
                JsErrorCode ec = JsCallFunction(timeoutFn, &globalObj, 1, &dummy);
                JsRelease(timeoutFn, nullptr);
                H1E_CHECK_EC(ec);
                H1E_CHECK(DrainMicrotasks(&queuesA) == 0, "drain timeout microtask");
            }

            std::atomic<int> notifiedCount{-1};
            std::thread worker([sharedContent, &notifiedCount]() {
                JsRuntimeHandle rtB = JS_INVALID_REFERENCE;
                JsContextRef ctxB = JS_INVALID_REFERENCE;
                if (JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rtB) != JsNoError) return;
                if (JsCreateContext(rtB, &ctxB) != JsNoError) { JsDisposeRuntime(rtB); return; }
                if (JsSetCurrentContext(ctxB) != JsNoError) { JsDisposeRuntime(rtB); return; }

                JsValueRef sabB = JS_INVALID_REFERENCE;
                if (JsCreateSharedArrayBufferWithSharedContent(sharedContent, &sabB) == JsNoError)
                {
                    JsValueRef globalB = JS_INVALID_REFERENCE;
                    JsPropertyIdRef propId = JS_INVALID_REFERENCE;
                    if (JsGetGlobalObject(&globalB) == JsNoError &&
                        JsCreatePropertyId("sabB", 4, &propId) == JsNoError &&
                        JsSetProperty(globalB, propId, sabB, true) == JsNoError)
                    {
                        JsValueRef nRes = JS_INVALID_REFERENCE;
                        if (EvalUtf8("Atomics.notify(new Int32Array(sabB), 0, 2);", "notifier.js", &nRes) == 0)
                        {
                            int cnt = -1;
                            if (JsNumberToInt(nRes, &cnt) == JsNoError)
                            {
                                notifiedCount.store(cnt, std::memory_order_release);
                            }
                        }
                    }
                }
                JsSetCurrentContext(JS_INVALID_REFERENCE);
                JsDisposeRuntime(rtB);
            });

            // Wait on condition_variable triggered directly by foreign Atomics.notify.
            {
                std::unique_lock<std::mutex> lk(syncState.mu);
                bool woke = syncState.cv.wait_for(lk, std::chrono::seconds(5), [&syncState]() {
                    return syncState.callbackCount.load(std::memory_order_acquire) >= 1;
                });
                H1E_CHECK(woke, "timed out waiting for cross-agent wakeup callback");
            }
            worker.join();
            H1E_CHECK(notifiedCount.load(std::memory_order_acquire) == 2, "Atomics.notify woke 2 waiters");
            H1E_CHECK(syncState.callbackCount.load(std::memory_order_acquire) == 1,
                "single notify batch coalesced into 1 wakeup callback");
            H1E_CHECK(queuesA.totalTimerEnqueues == 1, "still zero 2 ms polling tasks");

            // Process wakeups on registrant thread A and drain microtasks.
            H1E_CHECK_EC(JsProcessCrossAgentWakeups());
            H1E_CHECK(DrainMicrotasks(&queuesA) == 0, "drain woken microtasks");

            JsValueRef logRes = JS_INVALID_REFERENCE;
            H1E_CHECK(EvalUtf8("log.join(',')", "check_log.js", &logRes) == 0, "read log");
            std::string logStr;
            H1E_CHECK(CopyJsString(logRes, &logStr), "copy log");
            H1E_CHECK(logStr == "wt:timed-out,w1:ok,w2:ok",
                "expected timeout + FIFO wakeup resolution order");

            // Clear callback and verify syncState.freed is never observed by callback.
            H1E_CHECK_EC(JsSetCrossAgentWakeupCallback(rtA, nullptr, nullptr));
            syncState.freed.store(true, std::memory_order_release);

            H1E_CHECK_EC(JsReleaseSharedArrayBufferContentHandle(sharedContent));
            ReleaseHostQueues(&queuesA);
            H1E_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
            H1E_CHECK_EC(JsDisposeRuntime(rtA));
        }

        // Part B: Stress test concurrent notify against callback clear & runtime disposal (zero UAF).
        for (int iter = 0; iter < 5; iter++)
        {
            JsRuntimeHandle rtA = JS_INVALID_REFERENCE;
            JsContextRef ctxA = JS_INVALID_REFERENCE;
            H1E_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rtA));
            H1E_CHECK_EC(JsCreateContext(rtA, &ctxA));
            H1E_CHECK_EC(JsSetCurrentContext(ctxA));

            HostQueues queuesA;
            WakeupSyncState* heapState = new WakeupSyncState();
            H1E_CHECK_EC(JsSetPromiseContinuationCallback(EnqueueMicrotask, &queuesA));
            H1E_CHECK_EC(JsSetCrossAgentWakeupCallback(rtA, OnCrossAgentWakeup, heapState));

            JsValueRef sabVal = JS_INVALID_REFERENCE;
            H1E_CHECK(EvalUtf8(
                "var sab = new SharedArrayBuffer(16);"
                "var ia = new Int32Array(sab);"
                "for (var i = 0; i < 16; i++) Atomics.waitAsync(ia, 0, 0);"
                "sab;",
                "stress_waiter.js", &sabVal) == 0, "register stress waiters");

            JsSharedArrayBufferContentHandle sharedContent = nullptr;
            H1E_CHECK_EC(JsGetSharedArrayBufferContent(sabVal, &sharedContent));

            std::atomic<bool> startNotify{false};
            std::thread notifier([sharedContent, &startNotify]() {
                JsRuntimeHandle rtB = JS_INVALID_REFERENCE;
                JsContextRef ctxB = JS_INVALID_REFERENCE;
                if (JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rtB) != JsNoError) return;
                if (JsCreateContext(rtB, &ctxB) != JsNoError) { JsDisposeRuntime(rtB); return; }
                if (JsSetCurrentContext(ctxB) != JsNoError) { JsDisposeRuntime(rtB); return; }
                JsValueRef sabB = JS_INVALID_REFERENCE;
                if (JsCreateSharedArrayBufferWithSharedContent(sharedContent, &sabB) == JsNoError)
                {
                    JsValueRef globalB = JS_INVALID_REFERENCE;
                    JsPropertyIdRef propId = JS_INVALID_REFERENCE;
                    if (JsGetGlobalObject(&globalB) == JsNoError &&
                        JsCreatePropertyId("sabB", 4, &propId) == JsNoError &&
                        JsSetProperty(globalB, propId, sabB, true) == JsNoError)
                    {
                        while (!startNotify.load(std::memory_order_acquire)) {}
                        for (int n = 0; n < 16; n++)
                        {
                            JsValueRef tmp = JS_INVALID_REFERENCE;
                            EvalUtf8("Atomics.notify(new Int32Array(sabB), 0, 1);", "stress_n.js", &tmp);
                        }
                    }
                }
                JsSetCurrentContext(JS_INVALID_REFERENCE);
                JsDisposeRuntime(rtB);
            });

            startNotify.store(true, std::memory_order_release);
            // Clear callback while notifier is actively calling Atomics.notify;
            // OnCrossAgentWakeup must complete before JsSetCrossAgentWakeupCallback returns,
            // so freeing heapState immediately afterwards is guaranteed UAF-free.
            H1E_CHECK_EC(JsSetCrossAgentWakeupCallback(rtA, nullptr, nullptr));
            heapState->freed.store(true, std::memory_order_release);

            // Also dispose rtA while notifier may still be running.
            ReleaseHostQueues(&queuesA);
            H1E_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
            H1E_CHECK_EC(JsDisposeRuntime(rtA));

            notifier.join();
            delete heapState;
            H1E_CHECK_EC(JsReleaseSharedArrayBufferContentHandle(sharedContent));
        }

        // Part C: Batch overflow (> 16 distinct foreign ThreadContexts notified in one Atomics.notify).
        {
            const int kWaiterCount = 20;
            BatchAgentSlot agents[kWaiterCount];
            JsSharedArrayBufferContentHandle sharedContent = nullptr;
            for (int i = 0; i < kWaiterCount; i++)
            {
                H1E_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &agents[i].rt));
                H1E_CHECK_EC(JsCreateContext(agents[i].rt, &agents[i].ctx));
                H1E_CHECK_EC(JsSetCurrentContext(agents[i].ctx));
                H1E_CHECK_EC(JsSetPromiseContinuationCallback(EnqueueMicrotask, &agents[i].queues));
                H1E_CHECK_EC(JsSetTimerContinuationCallback(EnqueueTimer, &agents[i].queues));
                H1E_CHECK_EC(JsSetCrossAgentWakeupCallback(agents[i].rt, OnBatchAgentWakeup, &agents[i]));

                JsValueRef sabVal = JS_INVALID_REFERENCE;
                if (i == 0)
                {
                    H1E_CHECK(EvalUtf8("var sab = new SharedArrayBuffer(16); sab;", "batch_sab0.js", &sabVal) == 0,
                        "create shared SAB for batch overflow");
                    H1E_CHECK_EC(JsGetSharedArrayBufferContent(sabVal, &sharedContent));
                }
                else
                {
                    H1E_CHECK_EC(JsCreateSharedArrayBufferWithSharedContent(sharedContent, &sabVal));
                    JsValueRef globalObj = JS_INVALID_REFERENCE;
                    JsPropertyIdRef propId = JS_INVALID_REFERENCE;
                    H1E_CHECK_EC(JsGetGlobalObject(&globalObj));
                    H1E_CHECK_EC(JsCreatePropertyId("sab", 3, &propId));
                    H1E_CHECK_EC(JsSetProperty(globalObj, propId, sabVal, true));
                }

                JsValueRef dummy = JS_INVALID_REFERENCE;
                H1E_CHECK(EvalUtf8(
                    "var ia = new Int32Array(sab);"
                    "globalThis.__wDone = false;"
                    "Atomics.waitAsync(ia, 0, 0).value.then(function(v){ globalThis.__wDone = (v === 'ok'); });",
                    "batch_wait.js", &dummy) == 0, "register waiter in batch agent");
                H1E_CHECK(DrainMicrotasks(&agents[i].queues) == 0, "drain batch initial microtasks");
            }

            H1E_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));

            int notified = -1;
            std::thread batchNotifier([sharedContent, &notified]() {
                JsRuntimeHandle rtN = JS_INVALID_REFERENCE;
                JsContextRef ctxN = JS_INVALID_REFERENCE;
                if (JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rtN) != JsNoError) return;
                if (JsCreateContext(rtN, &ctxN) != JsNoError) { JsDisposeRuntime(rtN); return; }
                if (JsSetCurrentContext(ctxN) != JsNoError) { JsDisposeRuntime(rtN); return; }
                JsValueRef sabN = JS_INVALID_REFERENCE;
                if (JsCreateSharedArrayBufferWithSharedContent(sharedContent, &sabN) == JsNoError)
                {
                    JsValueRef globalN = JS_INVALID_REFERENCE;
                    JsPropertyIdRef propId = JS_INVALID_REFERENCE;
                    if (JsGetGlobalObject(&globalN) == JsNoError &&
                        JsCreatePropertyId("sab", 3, &propId) == JsNoError &&
                        JsSetProperty(globalN, propId, sabN, true) == JsNoError)
                    {
                        JsValueRef resN = JS_INVALID_REFERENCE;
                        if (EvalUtf8("Atomics.notify(new Int32Array(sab), 0, 32);", "batch_notify.js", &resN) == 0)
                        {
                            JsNumberToInt(resN, &notified);
                        }
                    }
                }
                JsSetCurrentContext(JS_INVALID_REFERENCE);
                JsDisposeRuntime(rtN);
            });
            batchNotifier.join();
            H1E_CHECK(notified == kWaiterCount, "batch notify woke all 20 foreign waitAsync agents");

            for (int i = 0; i < kWaiterCount; i++)
            {
                H1E_CHECK(agents[i].wakeups.load(std::memory_order_acquire) == 1, "each batch agent got 1 wakeup callback");
                H1E_CHECK_EC(JsSetCurrentContext(agents[i].ctx));
                H1E_CHECK_EC(JsProcessCrossAgentWakeups());
                H1E_CHECK(DrainMicrotasks(&agents[i].queues) == 0, "drain batch woken microtasks");
                JsValueRef doneVal = JS_INVALID_REFERENCE;
                H1E_CHECK(EvalUtf8("globalThis.__wDone;", "batch_check.js", &doneVal) == 0, "read __wDone");
                bool done = false;
                H1E_CHECK_EC(JsBooleanToBool(doneVal, &done));
                H1E_CHECK(done, "batch agent promise resolved ok");
                H1E_CHECK_EC(JsSetCrossAgentWakeupCallback(agents[i].rt, nullptr, nullptr));
                ReleaseHostQueues(&agents[i].queues);
                H1E_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
                H1E_CHECK_EC(JsDisposeRuntime(agents[i].rt));
            }
            H1E_CHECK_EC(JsReleaseSharedArrayBufferContentHandle(sharedContent));
        }

        // Part D: installing the wakeup hook after a pending waitAsync
        // promotes it into the GC-rooted crossAgentWaiters list, so the
        // waiter survives collection until a foreign notify resolves it.
        {
            JsRuntimeHandle rtA = JS_INVALID_REFERENCE;
            JsContextRef ctxA = JS_INVALID_REFERENCE;
            H1E_CHECK_EC(JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rtA));
            H1E_CHECK_EC(JsCreateContext(rtA, &ctxA));
            H1E_CHECK_EC(JsSetCurrentContext(ctxA));

            HostQueues queuesA;
            H1E_CHECK_EC(JsSetPromiseContinuationCallback(EnqueueMicrotask, &queuesA));
            // Deliberately no timer continuation callback: waitAsync registers
            // a pending handler for later hook promotion instead of polling.

            JsValueRef sabVal = JS_INVALID_REFERENCE;
            H1E_CHECK(EvalUtf8("new SharedArrayBuffer(16);", "late_sab.js", &sabVal) == 0,
                "late: create SharedArrayBuffer");
            JsSharedArrayBufferContentHandle sharedContent = nullptr;
            H1E_CHECK_EC(JsGetSharedArrayBufferContent(sabVal, &sharedContent));

            JsValueRef globalObj = JS_INVALID_REFERENCE;
            H1E_CHECK_EC(JsGetGlobalObject(&globalObj));
            JsPropertyIdRef sabProp = JS_INVALID_REFERENCE;
            H1E_CHECK_EC(JsCreatePropertyId("__lateSab", 9, &sabProp));
            H1E_CHECK_EC(JsSetProperty(globalObj, sabProp, sabVal, true));

            JsValueRef dummy = JS_INVALID_REFERENCE;
            H1E_CHECK(EvalUtf8(
                "var __lateIa = new Int32Array(__lateSab);"
                "var __lateR = Atomics.waitAsync(__lateIa, 0, 0);"
                "__lateR.value.then(function(v) { globalThis.__lateDone = (v === 'ok'); });"
                "__lateSab = null; __lateIa = null; __lateR = null;",
                "late_wait.js", &dummy) == 0, "late: register pending waitAsync");
            H1E_CHECK_EC(JsRelease(sabVal, nullptr));
            sabVal = JS_INVALID_REFERENCE;

            WakeupSyncState lateSync;
            H1E_CHECK_EC(JsSetCrossAgentWakeupCallback(rtA, OnCrossAgentWakeup, &lateSync));
            for (int i = 0; i < 4; i++)
            {
                H1E_CHECK_EC(JsCollectGarbage(rtA));
            }
            H1E_CHECK(DrainMicrotasks(&queuesA) == 0, "late: drain initial microtasks");

            std::atomic<int> notifiedCount{-1};
            std::thread worker([sharedContent, &notifiedCount]() {
                JsRuntimeHandle rtB = JS_INVALID_REFERENCE;
                JsContextRef ctxB = JS_INVALID_REFERENCE;
                if (JsCreateRuntime(JsRuntimeAttributeNone, nullptr, &rtB) != JsNoError) return;
                if (JsCreateContext(rtB, &ctxB) != JsNoError) { JsDisposeRuntime(rtB); return; }
                if (JsSetCurrentContext(ctxB) != JsNoError) { JsDisposeRuntime(rtB); return; }
                JsValueRef sabB = JS_INVALID_REFERENCE;
                if (JsCreateSharedArrayBufferWithSharedContent(sharedContent, &sabB) == JsNoError)
                {
                    JsValueRef globalB = JS_INVALID_REFERENCE;
                    JsPropertyIdRef propId = JS_INVALID_REFERENCE;
                    if (JsGetGlobalObject(&globalB) == JsNoError &&
                        JsCreatePropertyId("sabB", 4, &propId) == JsNoError &&
                        JsSetProperty(globalB, propId, sabB, true) == JsNoError)
                    {
                        JsValueRef nRes = JS_INVALID_REFERENCE;
                        if (EvalUtf8("Atomics.notify(new Int32Array(sabB), 0, 1);", "late_notify.js", &nRes) == 0)
                        {
                            int cnt = -1;
                            if (JsNumberToInt(nRes, &cnt) == JsNoError)
                            {
                                notifiedCount.store(cnt, std::memory_order_release);
                            }
                        }
                    }
                }
                JsSetCurrentContext(JS_INVALID_REFERENCE);
                JsDisposeRuntime(rtB);
            });

            {
                std::unique_lock<std::mutex> lk(lateSync.mu);
                bool woke = lateSync.cv.wait_for(lk, std::chrono::seconds(5), [&lateSync]() {
                    return lateSync.callbackCount.load(std::memory_order_acquire) >= 1;
                });
                H1E_CHECK(woke, "late: timed out waiting for promoted wakeup callback");
            }
            worker.join();
            H1E_CHECK(notifiedCount.load(std::memory_order_acquire) == 1,
                "late: Atomics.notify woke promoted waiter");
            H1E_CHECK_EC(JsProcessCrossAgentWakeups());
            H1E_CHECK(DrainMicrotasks(&queuesA) == 0, "late: drain wakeup microtasks");

            JsValueRef doneVal = JS_INVALID_REFERENCE;
            H1E_CHECK(EvalUtf8("globalThis.__lateDone === true;", "late_check.js", &doneVal) == 0,
                "late: read resolution state");
            bool done = false;
            H1E_CHECK_EC(JsBooleanToBool(doneVal, &done));
            H1E_CHECK(done, "late: promoted waiter promise resolved ok after GC");

            H1E_CHECK_EC(JsSetCrossAgentWakeupCallback(rtA, nullptr, nullptr));
            H1E_CHECK_EC(JsSetCurrentContext(JS_INVALID_REFERENCE));
            H1E_CHECK_EC(JsReleaseSharedArrayBufferContentHandle(sharedContent));
            H1E_CHECK_EC(JsDisposeRuntime(rtA));
            ReleaseHostQueues(&queuesA);
        }

        return 0;
    }

    inline int RunAll()
    {
        if (TestScriptAndModuleOffsets() != 0) return 1;
        if (TestRuntimeOptions() != 0) return 1;
        if (TestCrossAgentWakeupHook() != 0) return 1;
        return 0;
    }
}
