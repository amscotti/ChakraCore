//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft Corporation and contributors. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#pragma once

#include <cmath>

JsValueRef WScriptJsrt::MonotonicNowCallback(JsValueRef callee, bool isConstructCall, JsValueRef *arguments, unsigned short argumentCount, void *callbackState)
{
    LPCWSTR errorMessage = _u("invalid call to WScript.monotonicNow");
    JsErrorCode errorCode = JsNoError;
    HRESULT hr = S_OK;
    JsValueRef result;

    const double nowMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    IfJsrtErrorSetGo(ChakraRTInterface::JsDoubleToNumber(nowMs, &result));
    return result;

Error:
    SetExceptionIf(errorCode, errorMessage);
    return JS_INVALID_REFERENCE;
}

JsValueRef __stdcall WScriptJsrt::BroadcastCallback(JsValueRef callee, bool isConstructCall, JsValueRef *arguments, unsigned short argumentCount, void *callbackState)
{
    HRESULT hr = E_FAIL;
    JsValueRef returnValue = JS_INVALID_REFERENCE;
    JsErrorCode errorCode = JsNoError;
    LPCWSTR errorMessage = _u("invalid call to WScript.Broadcast");

    IfJsrtErrorSetGo(ChakraRTInterface::JsGetUndefinedValue(&returnValue));

    if (argumentCount <= 1)
    {
        errorCode = JsErrorInvalidArgument;
        errorMessage = _u("WScript.Broadcast requires a SharedArrayBuffer");
        goto Error;
    }

    {
        // Validate the broadcast argument BEFORE queuing to any child.
        // Stage a validation handle first so MarkCrossRuntime and
        // MonitorPendingAsyncWaiters run even when there are no live children.
        JsSharedArrayBufferContentHandle validationContent = nullptr;
        if (ChakraRTInterface::JsGetSharedArrayBufferContent(arguments[1], &validationContent) != JsNoError)
        {
            errorCode = JsErrorInvalidArgument;
            errorMessage = _u("WScript.Broadcast requires a SharedArrayBuffer");
            goto Error;
        }

        auto& threadData = GetRuntimeThreadLocalData().threadData;
        if (threadData)
        {
            struct EnqueuedChild
            {
                RuntimeThreadData* child;
                uint64_t targetSeq;
            };
            std::vector<EnqueuedChild> enqueued;
            enqueued.reserve(threadData->children.size());

            // Ownership record (doc/memory-management.md section 3):
            // Each live non-departing child receives its own AddRef'd
            // JsSharedArrayBufferContentHandle in its per-child broadcastQ
            // with a monotonic sequence number. Broadcast N+1 pushes behind
            // broadcast N without overwriting or prematurely releasing N's
            // handle, even if a slow child overruns the 5 s ack wait.
            for (auto i = threadData->children.begin(); i != threadData->children.end(); i++)
            {
                auto child = *i;
                if (child->leaving.load() || WaitForSingleObject(child->hThread, 0) == WAIT_OBJECT_0)
                {
                    continue;
                }
                JsSharedArrayBufferContentHandle childContent = nullptr;
                if (ChakraRTInterface::JsGetSharedArrayBufferContent(arguments[1], &childContent) != JsNoError)
                {
                    continue;
                }
                EnterCriticalSection(&child->csBroadcastQ);
                uint64_t targetSeq = ++child->nextBroadcastSeq;
                child->broadcastQ.push_back({ childContent, targetSeq });
                SetEvent(child->hevntReceivedBroadcast);
                LeaveCriticalSection(&child->csBroadcastQ);
                enqueued.push_back({ child, targetSeq });
            }

            ChakraRTInterface::JsReleaseSharedArrayBufferContentHandle(validationContent);

            for (size_t idx = 0; idx < enqueued.size(); idx++)
            {
                RuntimeThreadData* child = enqueued[idx].child;
                uint64_t targetSeq = enqueued[idx].targetSeq;
                const auto startTime = std::chrono::steady_clock::now();
                bool departed = false;
                while (child->consumedBroadcastSeq.load() < targetSeq)
                {
                    if (WaitForSingleObject(child->hThread, 0) == WAIT_OBJECT_0)
                    {
                        departed = true;
                        break;
                    }
                    const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - startTime).count();
                    if (elapsedMs >= 5000)
                    {
                        break;
                    }
                    DWORD slice = static_cast<DWORD>((5000 - elapsedMs) < 50 ? (5000 - elapsedMs) : 50);
                    WaitForSingleObject(child->hevntBroadcastConsumed, slice);
                }
                if (child->consumedBroadcastSeq.load() < targetSeq && !departed)
                {
                    const auto waitedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - startTime).count();
                    {
                        StderrLock lock;
                        fwprintf(stderr, _u("live agent did not acknowledge broadcast (waited %llu ms)\n"),
                            static_cast<unsigned long long>(waitedMs));
                        fflush(stderr);
                    }
                }
            }
        }
        else
        {
            ChakraRTInterface::JsReleaseSharedArrayBufferContentHandle(validationContent);
        }
    }

Error:
    SetExceptionIf(errorCode, errorMessage);
    return returnValue;
}

JsValueRef __stdcall WScriptJsrt::ReceiveBroadcastCallback(JsValueRef callee, bool isConstructCall, JsValueRef *arguments, unsigned short argumentCount, void *callbackState)
{
    HRESULT hr = E_FAIL;
    JsValueRef returnValue = JS_INVALID_REFERENCE;
    JsErrorCode errorCode = JsNoError;

    IfJsrtErrorSetGo(ChakraRTInterface::JsGetUndefinedValue(&returnValue));

    if (argumentCount > 1)
    {
        auto& threadData = GetRuntimeThreadLocalData().threadData;
        if (threadData)
        {
            JsValueRef newCallback = arguments[1];
            if (ChakraRTInterface::JsAddRef(newCallback, nullptr) == JsNoError)
            {
                if (threadData->receiveBroadcastCallbackFunc)
                {
                    ChakraRTInterface::JsRelease(threadData->receiveBroadcastCallbackFunc, nullptr);
                }
                threadData->receiveBroadcastCallbackFunc = newCallback;
            }
        }
    }

Error:
    return returnValue;
}

JsValueRef __stdcall WScriptJsrt::ReportCallback(JsValueRef callee, bool isConstructCall, JsValueRef *arguments, unsigned short argumentCount, void *callbackState)
{
    HRESULT hr = E_FAIL;
    JsValueRef returnValue = JS_INVALID_REFERENCE;
    JsErrorCode errorCode = JsNoError;

    IfJsrtErrorSetGo(ChakraRTInterface::JsGetUndefinedValue(&returnValue));

    if (argumentCount > 1)
    {
        JsValueRef stringRef = JS_INVALID_REFERENCE;
        JsErrorCode convErr = ChakraRTInterface::JsConvertValueToString(arguments[1], &stringRef);
        if (convErr == JsNoError && stringRef != JS_INVALID_REFERENCE)
        {
            AutoString autoStr(stringRef);

            if (autoStr.GetError() == JsNoError)
            {
                std::string str(autoStr.GetString());
                auto& threadData = GetRuntimeThreadLocalData().threadData;

                if (threadData && threadData->parent)
                {
                    EnterCriticalSection(&threadData->parent->csReportQ);
                    threadData->parent->reportQ.push_back(str);
                    LeaveCriticalSection(&threadData->parent->csReportQ);
                }
            }
        }
    }

Error:
    return returnValue;
}

JsValueRef __stdcall WScriptJsrt::GetReportCallback(JsValueRef callee, bool isConstructCall, JsValueRef *arguments, unsigned short argumentCount, void *callbackState)
{
    HRESULT hr = E_FAIL;
    JsValueRef returnValue = JS_INVALID_REFERENCE;
    JsErrorCode errorCode = JsNoError;

    IfJsrtErrorSetGo(ChakraRTInterface::JsGetNullValue(&returnValue));

    if (argumentCount > 0)
    {
        auto& threadData = GetRuntimeThreadLocalData().threadData;
        if (threadData)
        {
            bool hasReport = false;
            std::string str;
            EnterCriticalSection(&threadData->csReportQ);
            if (threadData->reportQ.size() > 0)
            {
                str = std::move(threadData->reportQ.front());
                threadData->reportQ.pop_front();
                hasReport = true;
            }
            LeaveCriticalSection(&threadData->csReportQ);

            if (hasReport)
            {
                IfJsrtErrorSetGo(ChakraRTInterface::JsCreateString(str.c_str(), str.size(), &returnValue));
            }
        }
    }

Error:
    return returnValue;
}

JsValueRef __stdcall WScriptJsrt::LeavingCallback(JsValueRef callee, bool isConstructCall, JsValueRef *arguments, unsigned short argumentCount, void *callbackState)
{
    HRESULT hr = E_FAIL;
    JsValueRef returnValue = JS_INVALID_REFERENCE;
    JsErrorCode errorCode = JsNoError;

    IfJsrtErrorSetGo(ChakraRTInterface::JsGetUndefinedValue(&returnValue));

    if (argumentCount > 0)
    {
        auto& threadData = GetRuntimeThreadLocalData().threadData;
        if (threadData)
        {
            threadData->leaving.store(true);
        }
    }

Error:
    return returnValue;
}

JsValueRef __stdcall WScriptJsrt::SleepCallback(JsValueRef callee, bool isConstructCall, JsValueRef *arguments, unsigned short argumentCount, void *callbackState)
{
    HRESULT hr = E_FAIL;
    JsValueRef returnValue = JS_INVALID_REFERENCE;
    JsErrorCode errorCode = JsNoError;

    IfJsrtErrorSetGo(ChakraRTInterface::JsGetUndefinedValue(&returnValue));

    if (argumentCount > 1)
    {
        double timeout = 0.0;
        ChakraRTInterface::JsNumberToDouble(arguments[1], &timeout);
        if (timeout > 0.0 && std::isfinite(timeout))
        {
            static const double kMaxFiniteSleepMs = static_cast<double>(0xFFFFFFFEu);
            // Clamp before casting to long long to avoid UB on huge finite timeouts
            // (e.g. 1e20) and overflow in steady_clock::time_point addition.
            static const double kMaxDurationUs = 1.0e15;
            const double rawUs = std::ceil(timeout * 1000.0);
            const double clampedUs = (std::isfinite(rawUs) && rawUs <= kMaxDurationUs) ? rawUs : kMaxDurationUs;
            const auto deadline = std::chrono::steady_clock::now() +
                std::chrono::microseconds(static_cast<long long>(clampedUs));
            for (;;)
            {
                const auto now = std::chrono::steady_clock::now();
                if (now >= deadline)
                {
                    break;
                }
                const double remMs = std::chrono::duration<double, std::milli>(deadline - now).count();
                const double clampedMs = remMs > kMaxFiniteSleepMs ? kMaxFiniteSleepMs : remMs;
                const DWORD sleepMs = clampedMs <= 1.0 ? 1u : static_cast<DWORD>(std::ceil(clampedMs));
                Sleep(sleepMs);
            }
        }
        else if (timeout == 0.0)
        {
            Sleep(0);
        }
    }

Error:
    return returnValue;
}
