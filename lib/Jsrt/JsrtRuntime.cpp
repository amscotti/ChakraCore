//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#include <JsrtPch.h>
#include "JsrtRuntime.h"
#include "jsrtHelper.h"
#include "Base/ThreadContextTlsEntry.h"
#include "Base/ThreadBoundThreadContextManager.h"
JsrtRuntime::JsrtRuntime(ThreadContext * threadContext, bool useIdle, bool dispatchExceptions)
{
    Assert(threadContext != NULL);
    this->threadContext = threadContext;
    this->contextList = NULL;
    this->collectCallback = NULL;
    this->beforeCollectCallback = NULL;
    this->beforeCollectCallbackContext = NULL;
#ifdef _CHAKRACOREBUILD
    this->beforeSweepCallback = NULL;
    this->beforeSweepCallbackContext = NULL;
#endif
    this->allocationPolicyManager = threadContext->GetAllocationPolicyManager();
    this->externalMemoryBytes = 0;
    this->reportedExternalMemoryBytes = 0;
    this->useIdle = useIdle;
    this->dispatchExceptions = dispatchExceptions;
    if (useIdle)
    {
        this->threadService.Initialize(threadContext);
    }
    threadContext->SetJSRTRuntime(this);

#ifdef ENABLE_DEBUG_CONFIG_OPTIONS
    serializeByteCodeForLibrary = false;
#endif
#ifdef ENABLE_SCRIPT_DEBUGGING
    this->jsrtDebugManager = nullptr;
#endif
}

JsrtRuntime::~JsrtRuntime()
{
    if (this->allocationPolicyManager != nullptr && this->reportedExternalMemoryBytes > 0)
    {
        this->allocationPolicyManager->ReportFree(this->reportedExternalMemoryBytes);
        this->reportedExternalMemoryBytes = 0;
    }
    HeapDelete(allocationPolicyManager);
#ifdef ENABLE_SCRIPT_DEBUGGING
    if (this->jsrtDebugManager != nullptr)
    {
        HeapDelete(this->jsrtDebugManager);
        this->jsrtDebugManager = nullptr;
    }
#endif
}

// This is called at process detach.
// threadcontext created from runtime should not be destroyed in ThreadBoundThreadContext
// we should clean them up at process detach only as runtime can be used in other threads
// even after the current physical thread was destroyed.
// This is called after ThreadBoundThreadContext are cleaned up, so the remaining items
// in the globalthreadContext linklist should be for jsrt only.
void JsrtRuntime::Uninitialize()
{
    ThreadContext* currentThreadContext = ThreadContext::GetThreadContextList();
    ThreadContext* tmpThreadContext;
    while (currentThreadContext)
    {
        Assert(!currentThreadContext->IsScriptActive());
        JsrtRuntime* currentRuntime = static_cast<JsrtRuntime*>(currentThreadContext->GetJSRTRuntime());
        tmpThreadContext = currentThreadContext;
        currentThreadContext = currentThreadContext->Next();

#ifdef CHAKRA_STATIC_LIBRARY
        // xplat-todo: Cleanup staticlib shutdown. This only shuts down threads.
        // Other closing contexts / finalizers having trouble with current
        // runtime/context.
        RentalThreadContextManager::DestroyThreadContext(tmpThreadContext);
#else
        currentRuntime->CloseContexts();
        RentalThreadContextManager::DestroyThreadContext(tmpThreadContext);
        HeapDelete(currentRuntime);
#endif
    }
}

void JsrtRuntime::CloseContexts()
{
    while (this->contextList != NULL)
    {
        this->contextList->Dispose(false);
        // This will remove it from the list
    }
}

// Ownership & accounting record (doc/memory-management.md section 3):
// - externalMemoryBytes tracks the signed logical host balance with checked
//   saturating int64 arithmetic (zero signed-overflow UB on INT64_MAX/MIN).
// - reportedExternalMemoryBytes tracks the exact unsigned bytes currently
//   accounted in AllocationPolicyManager (capped to prevent size_t wrap).
// - Positive increases call RequestAlloc(delta, /*externalAlloc=*/true) and
//   report *outIncreaseBytes so JsAdjustExternalMemory can notify Recycler
//   GC pressure; decreases call ReportFree(delta); ~JsrtRuntime() releases
//   any residual reportedExternalMemoryBytes so ~AllocationPolicyManager()
//   always observes currentMemory == 0.
int64_t JsrtRuntime::AdjustExternalMemory(int64_t changeInBytes, size_t* outIncreaseBytes)
{
    if (outIncreaseBytes != nullptr)
    {
        *outIncreaseBytes = 0;
    }

    if (changeInBytes > 0)
    {
        if (this->externalMemoryBytes > INT64_MAX - changeInBytes)
        {
            this->externalMemoryBytes = INT64_MAX;
        }
        else
        {
            this->externalMemoryBytes += changeInBytes;
        }
    }
    else if (changeInBytes < 0)
    {
        if (this->externalMemoryBytes < INT64_MIN - changeInBytes)
        {
            this->externalMemoryBytes = INT64_MIN;
        }
        else
        {
            this->externalMemoryBytes += changeInBytes;
        }
    }

    const size_t kMaxReportable = SIZE_MAX / 4;
    size_t targetReported = 0;
    if (this->externalMemoryBytes > 0)
    {
        uint64_t pos = static_cast<uint64_t>(this->externalMemoryBytes);
        targetReported = (pos > static_cast<uint64_t>(kMaxReportable))
            ? kMaxReportable
            : static_cast<size_t>(pos);
    }

    if (this->allocationPolicyManager != nullptr)
    {
        if (targetReported > this->reportedExternalMemoryBytes)
        {
            size_t increase = targetReported - this->reportedExternalMemoryBytes;
            const size_t curUsage = this->allocationPolicyManager->GetUsage();
            const size_t safeCap = SIZE_MAX / 2;
            size_t policyIncrease = 0;
            if (curUsage < safeCap)
            {
                const size_t headroom = safeCap - curUsage;
                policyIncrease = (increase <= headroom) ? increase : headroom;
            }
            if (policyIncrease > 0)
            {
                if (this->allocationPolicyManager->RequestAlloc(policyIncrease, /*externalAlloc=*/true))
                {
                    this->reportedExternalMemoryBytes += policyIncrease;
                }
            }
            if (outIncreaseBytes != nullptr)
            {
                *outIncreaseBytes = increase;
            }
        }
        else if (targetReported < this->reportedExternalMemoryBytes)
        {
            size_t decrease = this->reportedExternalMemoryBytes - targetReported;
            this->reportedExternalMemoryBytes -= decrease;
            this->allocationPolicyManager->ReportFree(decrease);
        }
    }

    return this->externalMemoryBytes;
}

void JsrtRuntime::SetBeforeCollectCallback(JsBeforeCollectCallback beforeCollectCallback, void * callbackContext)
{
    if (beforeCollectCallback != nullptr)
    {
        if (this->collectCallback == nullptr)
        {
            this->collectCallback = this->threadContext->AddRecyclerCollectCallBack(RecyclerCollectCallbackStatic, this);
        }

        this->beforeCollectCallback = beforeCollectCallback;
        this->beforeCollectCallbackContext = callbackContext;
    }
    else
    {
        if (this->collectCallback != nullptr
#ifdef _CHAKRACOREBUILD
            && this->beforeSweepCallback == nullptr
#endif
            )
        {
            this->threadContext->RemoveRecyclerCollectCallBack(this->collectCallback);
            this->collectCallback = nullptr;
        }

        this->beforeCollectCallback = nullptr;
        this->beforeCollectCallbackContext = nullptr;
    }
}

#ifdef _CHAKRACOREBUILD
void JsrtRuntime::SetBeforeSweepCallback(JsBeforeSweepCallback afterCollectCallback, void * callbackContext)
{
    if (afterCollectCallback != nullptr)
    {
        if (this->collectCallback == nullptr)
        {
            this->collectCallback = this->threadContext->AddRecyclerCollectCallBack(RecyclerCollectCallbackStatic, this);
        }

        this->beforeSweepCallback = afterCollectCallback;
        this->beforeSweepCallbackContext = callbackContext;
    }
    else
    {
        if (this->collectCallback != nullptr && this->beforeCollectCallback == nullptr)
        {
            this->threadContext->RemoveRecyclerCollectCallBack(this->collectCallback);
            this->collectCallback = nullptr;
        }

        this->beforeSweepCallback = nullptr;
        this->beforeSweepCallbackContext = nullptr;
    }
}
#endif

void JsrtRuntime::RecyclerCollectCallbackStatic(void * context, RecyclerCollectCallBackFlags flags)
{
    if (flags & Collect_Begin)
    {
        JsrtRuntime * _this = reinterpret_cast<JsrtRuntime *>(context);
        if (_this->beforeCollectCallback == nullptr) 
        {
            return;
        }
        try
        {
            JsrtCallbackState scope(reinterpret_cast<ThreadContext*>(_this->GetThreadContext()));
            _this->beforeCollectCallback(_this->beforeCollectCallbackContext);
        }
        catch (...)
        {
            AssertMsg(false, "Unexpected non-engine exception.");
        }
    }
#ifdef _CHAKRACOREBUILD
    else if (flags & Collect_Begin_Sweep)
    {
        JsrtRuntime * _this = reinterpret_cast<JsrtRuntime *>(context);
        if (_this->beforeSweepCallback == nullptr)
        {
            return;
        }
        try
        {
            JsrtCallbackState scope(reinterpret_cast<ThreadContext*>(_this->GetThreadContext()));
            _this->beforeSweepCallback(_this->beforeSweepCallbackContext);
        }
        catch (...)
        {
            AssertMsg(false, "Unexpected non-engine exception.");
        }
    }
#endif
}

unsigned int JsrtRuntime::Idle()
{
    return this->threadService.Idle();
}

#ifdef ENABLE_SCRIPT_DEBUGGING
void JsrtRuntime::EnsureJsrtDebugManager()
{
    if (this->jsrtDebugManager == nullptr)
    {
        this->jsrtDebugManager = HeapNew(JsrtDebugManager, this->threadContext);
    }
    Assert(this->jsrtDebugManager != nullptr);
}

void JsrtRuntime::DeleteJsrtDebugManager()
{
    if (this->jsrtDebugManager != nullptr)
    {
        HeapDelete(this->jsrtDebugManager);
        this->jsrtDebugManager = nullptr;
    }
}

JsrtDebugManager * JsrtRuntime::GetJsrtDebugManager()
{
    return this->jsrtDebugManager;
}

#if ENABLE_TTD
uint32 JsrtRuntime::BPRegister_TTD(int64 bpID, Js::ScriptContext* scriptContext, Js::Utf8SourceInfo* utf8SourceInfo, uint32 line, uint32 column, BOOL* isNewBP)
{
    TTDAssert(this->jsrtDebugManager != nullptr, "This needs to be setup before registering any breakpoints.");

    Js::BreakpointProbe* probe = this->jsrtDebugManager->SetBreakpointHelper_TTD(bpID, scriptContext, utf8SourceInfo, line, column, isNewBP);
    return probe->GetId();
}

void JsrtRuntime::BPDelete_TTD(uint32 bpID)
{
    TTDAssert(this->jsrtDebugManager != nullptr, "This needs to be setup before deleting any breakpoints.");

    this->jsrtDebugManager->GetDebugDocumentManager()->RemoveBreakpoint(bpID);
}

void JsrtRuntime::BPClearDocument_TTD()
{
    TTDAssert(this->jsrtDebugManager != nullptr, "This needs to be setup before deleting any breakpoints.");

    this->jsrtDebugManager->ClearBreakpointDebugDocumentDictionary();
}
#endif
#endif
