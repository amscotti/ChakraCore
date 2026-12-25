//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

#include "JsrtPch.h"
#ifdef ENABLE_SCRIPT_DEBUGGING
#include "JsrtInternal.h"
#include "RuntimeDebugPch.h"
#include "ThreadContextTlsEntry.h"
#include "JsrtDebugUtils.h"
#include "Codex/Utf8Helper.h"
#include "Types/ES5ArrayTypeHandler.h"
#include "Common/ByteSwap.h"
#include "Library/DataView.h"
#include "Library/ES5Array.h"
#include "Library/SameValueComparer.h"
#include "Library/MapOrSetDataList.h"
#include "Library/JavascriptMap.h"
#include "Library/JavascriptPromise.h"
#include "Library/JavascriptRegularExpression.h"
#include "Library/JavascriptSet.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>
#include <string>
#include <unordered_map>
#include <vector>

#define VALIDATE_IS_DEBUGGING(jsrtDebugManager) \
    if (jsrtDebugManager == nullptr || !jsrtDebugManager->IsDebugEventCallbackSet()) \
    { \
        return JsErrorDiagNotInDebugMode; \
    }

#define VALIDATE_RUNTIME_IS_AT_BREAK(runtime) \
    if (runtime->GetThreadContext()->GetDebugManager() == nullptr || !runtime->GetThreadContext()->GetDebugManager()->IsAtDispatchHalt()) \
    { \
        return JsErrorDiagNotAtBreak; \
    }

#define VALIDATE_RUNTIME_STATE_FOR_START_STOP_DEBUGGING(threadContext) \
    if (threadContext->GetRecycler() && threadContext->GetRecycler()->IsHeapEnumInProgress()) \
    { \
        return JsErrorHeapEnumInProgress; \
    } \
    else if (threadContext->IsInThreadServiceCallback()) \
    { \
        return JsErrorInThreadServiceCallback; \
    } \
    else if (threadContext->IsInScript()) \
    { \
        return JsErrorRuntimeInUse; \
    } \
    ThreadContextScope scope(threadContext); \
    if (!scope.IsValid()) \
    { \
        return JsErrorWrongThread; \
    }
#endif

CHAKRA_API JsDiagStartDebugging(
    _In_ JsRuntimeHandle runtimeHandle,
    _In_ JsDiagDebugEventCallback debugEventCallback,
    _In_opt_ void* callbackState)
{
#ifndef ENABLE_SCRIPT_DEBUGGING
    return JsErrorCategoryUsage;
#else
    return GlobalAPIWrapper_NoRecord([&]() -> JsErrorCode {

        VALIDATE_INCOMING_RUNTIME_HANDLE(runtimeHandle);

        PARAM_NOT_NULL(debugEventCallback);

        JsrtRuntime * runtime = JsrtRuntime::FromHandle(runtimeHandle);
        ThreadContext * threadContext = runtime->GetThreadContext();

        VALIDATE_RUNTIME_STATE_FOR_START_STOP_DEBUGGING(threadContext);

        if (runtime->GetJsrtDebugManager() != nullptr && runtime->GetJsrtDebugManager()->IsDebugEventCallbackSet())
        {
            return JsErrorDiagAlreadyInDebugMode;
        }

        // Create the debug object to save callback function and data
        runtime->EnsureJsrtDebugManager();

        JsrtDebugManager* jsrtDebugManager = runtime->GetJsrtDebugManager();

        jsrtDebugManager->SetDebugEventCallback(debugEventCallback, callbackState);

        if (threadContext->GetDebugManager() != nullptr)
        {
            threadContext->GetDebugManager()->SetLocalsDisplayFlags(Js::DebugManager::LocalsDisplayFlags::LocalsDisplayFlags_NoGroupMethods);
        }

        for (Js::ScriptContext *scriptContext = runtime->GetThreadContext()->GetScriptContextList();
        scriptContext != nullptr && !scriptContext->IsClosed();
            scriptContext = scriptContext->next)
        {
            Assert(!scriptContext->IsScriptContextInDebugMode());

            Js::DebugContext* debugContext = scriptContext->GetDebugContext();

            if (debugContext->GetHostDebugContext() == nullptr)
            {
                debugContext->SetHostDebugContext(jsrtDebugManager);
            }

            HRESULT hr;
            if (FAILED(hr = scriptContext->OnDebuggerAttached()))
            {
                Debugger_AttachDetach_unrecoverable_error(hr); // Inconsistent state, we can't continue from here
                return JsErrorFatal;
            }

            // ScriptContext might get closed in OnDebuggerAttached
            if (!scriptContext->IsClosed())
            {
                Js::ProbeContainer* probeContainer = debugContext->GetProbeContainer();
                probeContainer->InitializeInlineBreakEngine(jsrtDebugManager);
                probeContainer->InitializeDebuggerScriptOptionCallback(jsrtDebugManager);
            }
        }

        return JsNoError;
    });
#endif
}

CHAKRA_API JsDiagStopDebugging(
    _In_ JsRuntimeHandle runtimeHandle,
    _Out_opt_ void** callbackState)
{
#ifndef ENABLE_SCRIPT_DEBUGGING
    return JsErrorCategoryUsage;
#else
    return GlobalAPIWrapper_NoRecord([&]() -> JsErrorCode {

        VALIDATE_INCOMING_RUNTIME_HANDLE(runtimeHandle);

        if (callbackState != nullptr)
        {
            *callbackState = nullptr;
        }

        JsrtRuntime * runtime = JsrtRuntime::FromHandle(runtimeHandle);
        ThreadContext * threadContext = runtime->GetThreadContext();

        VALIDATE_RUNTIME_STATE_FOR_START_STOP_DEBUGGING(threadContext);

        JsrtDebugManager* jsrtDebugManager = runtime->GetJsrtDebugManager();

        VALIDATE_IS_DEBUGGING(jsrtDebugManager);

        for (Js::ScriptContext *scriptContext = runtime->GetThreadContext()->GetScriptContextList();
        scriptContext != nullptr && !scriptContext->IsClosed();
            scriptContext = scriptContext->next)
        {
            Assert(scriptContext->IsScriptContextInDebugMode());

            HRESULT hr;
            if (FAILED(hr = scriptContext->OnDebuggerDetached()))
            {
                Debugger_AttachDetach_unrecoverable_error(hr); // Inconsistent state, we can't continue from here
                return JsErrorFatal;
            }

            Js::DebugContext* debugContext = scriptContext->GetDebugContext();

            Js::ProbeContainer* probeContainer = debugContext->GetProbeContainer();
            probeContainer->UninstallInlineBreakpointProbe(nullptr);
            probeContainer->UninstallDebuggerScriptOptionCallback();

            jsrtDebugManager->ClearBreakpointDebugDocumentDictionary();
        }

        void* cbState = jsrtDebugManager->GetAndClearCallbackState();

        if (callbackState != nullptr)
        {
            *callbackState = cbState;
        }

        return JsNoError;
    });
#endif
}

CHAKRA_API JsDiagGetScripts(
    _Out_ JsValueRef *scriptsArray)
{
#ifndef ENABLE_SCRIPT_DEBUGGING
    return JsErrorCategoryUsage;
#else
    return ContextAPIWrapper_NoRecord<false>([&](Js::ScriptContext *scriptContext) -> JsErrorCode {

        PARAM_NOT_NULL(scriptsArray);

        *scriptsArray = JS_INVALID_REFERENCE;

        JsrtContext *currentContext = JsrtContext::GetCurrent();

        JsrtDebugManager* jsrtDebugManager = currentContext->GetRuntime()->GetJsrtDebugManager();

        VALIDATE_IS_DEBUGGING(jsrtDebugManager);

        Js::JavascriptArray* scripts = jsrtDebugManager->GetScripts(scriptContext);

        if (scripts != nullptr)
        {
            *scriptsArray = scripts;
            return JsNoError;
        }

        return JsErrorDiagUnableToPerformAction;
    });
#endif
}

CHAKRA_API JsDiagGetSource(
    _In_ unsigned int scriptId,
    _Out_ JsValueRef *source)
{
#ifndef ENABLE_SCRIPT_DEBUGGING
    return JsErrorCategoryUsage;
#else
    return ContextAPIWrapper_NoRecord<false>([&](Js::ScriptContext *scriptContext) -> JsErrorCode {

        PARAM_NOT_NULL(source);

        *source = JS_INVALID_REFERENCE;

        JsrtContext *currentContext = JsrtContext::GetCurrent();

        JsrtDebugManager* jsrtDebugManager = currentContext->GetRuntime()->GetJsrtDebugManager();

        VALIDATE_IS_DEBUGGING(jsrtDebugManager);

        Js::DynamicObject* sourceObject = jsrtDebugManager->GetSource(scriptContext, scriptId);

        if (sourceObject != nullptr)
        {
            *source = sourceObject;
            return JsNoError;
        }

        return JsErrorInvalidArgument;
    });
#endif
}

CHAKRA_API JsDiagRequestAsyncBreak(
    _In_ JsRuntimeHandle runtimeHandle)
{
#ifndef ENABLE_SCRIPT_DEBUGGING
    return JsErrorCategoryUsage;
#else
    return GlobalAPIWrapper_NoRecord([&]() -> JsErrorCode {

        VALIDATE_INCOMING_RUNTIME_HANDLE(runtimeHandle);

        JsrtRuntime * runtime = JsrtRuntime::FromHandle(runtimeHandle);

        JsrtDebugManager* jsrtDebugManager = runtime->GetJsrtDebugManager();

        VALIDATE_IS_DEBUGGING(jsrtDebugManager);

        for (Js::ScriptContext *scriptContext = runtime->GetThreadContext()->GetScriptContextList();
        scriptContext != nullptr && !scriptContext->IsClosed();
            scriptContext = scriptContext->next)
        {
            jsrtDebugManager->EnableAsyncBreak(scriptContext);
        }

        return JsNoError;
    });
#endif
}

CHAKRA_API JsDiagGetBreakpoints(
    _Out_ JsValueRef *breakpoints)
{
#ifndef ENABLE_SCRIPT_DEBUGGING
    return JsErrorCategoryUsage;
#else
    return ContextAPIWrapper_NoRecord<false>([&](Js::ScriptContext* scriptContext) -> JsErrorCode {
        PARAM_NOT_NULL(breakpoints);
        *breakpoints = JS_INVALID_REFERENCE;

        JsrtContext* currentContext = JsrtContext::GetCurrent();
        JsrtRuntime* runtime = currentContext->GetRuntime();

        ThreadContextScope scope(runtime->GetThreadContext());

        if (!scope.IsValid())
        {
            return JsErrorWrongThread;
        }

        JsrtDebugManager* jsrtDebugManager = runtime->GetJsrtDebugManager();
        VALIDATE_IS_DEBUGGING(jsrtDebugManager);

        Js::JavascriptArray* bpsArray = currentContext->GetScriptContext()->GetLibrary()->CreateArray();

        for (Js::ScriptContext* currentScriptContext = runtime->GetThreadContext()->GetScriptContextList();
            currentScriptContext != nullptr && !currentScriptContext->IsClosed();
            currentScriptContext = currentScriptContext->next)
        {
            jsrtDebugManager->GetBreakpoints(&bpsArray, currentScriptContext);
        }

        *breakpoints = bpsArray;
        return JsNoError;
    });
#endif
}

CHAKRA_API JsDiagSetBreakpoint(
    _In_ unsigned int scriptId,
    _In_ unsigned int lineNumber,
    _In_ unsigned int columnNumber,
    _Out_ JsValueRef *breakpoint)
{
#ifndef ENABLE_SCRIPT_DEBUGGING
    return JsErrorCategoryUsage;
#else
    return ContextAPIWrapper_NoRecord<false>([&](Js::ScriptContext* scriptContext) -> JsErrorCode {
        PARAM_NOT_NULL(breakpoint);
        *breakpoint = JS_INVALID_REFERENCE;

        JsrtContext* currentContext = JsrtContext::GetCurrent();
        JsrtRuntime* runtime = currentContext->GetRuntime();

        ThreadContextScope scope(runtime->GetThreadContext());

        if (!scope.IsValid())
        {
            return JsErrorWrongThread;
        }

        VALIDATE_IS_DEBUGGING(runtime->GetJsrtDebugManager());

        Js::Utf8SourceInfo* utf8SourceInfo = nullptr;

        for (Js::ScriptContext* currentScriptContext = runtime->GetThreadContext()->GetScriptContextList();
            currentScriptContext != nullptr && utf8SourceInfo == nullptr && !currentScriptContext->IsClosed();
            currentScriptContext = currentScriptContext->next)
        {
            currentScriptContext->MapScript([&](Js::Utf8SourceInfo* sourceInfo) -> bool
            {
                if (sourceInfo->GetSourceInfoId() == scriptId)
                {
                    utf8SourceInfo = sourceInfo;
                    return true;
                }
                return false;
            });
        }

        if (utf8SourceInfo != nullptr && utf8SourceInfo->HasDebugDocument())
        {
            JsrtDebugManager* jsrtDebugManager = runtime->GetJsrtDebugManager();
            Js::DynamicObject* bpObject = jsrtDebugManager->SetBreakPoint(currentContext->GetScriptContext(), utf8SourceInfo, lineNumber, columnNumber);

            if(bpObject != nullptr)
            {
                *breakpoint = bpObject;
                return JsNoError;
            }

            return JsErrorDiagUnableToPerformAction;
        }

        return JsErrorDiagObjectNotFound;
    });
#endif
}

CHAKRA_API JsDiagRemoveBreakpoint(
    _In_ unsigned int breakpointId)
{
#ifndef ENABLE_SCRIPT_DEBUGGING
    return JsErrorCategoryUsage;
#else
    return ContextAPIWrapper_NoRecord<false>([&](Js::ScriptContext* scriptContext) -> JsErrorCode {
        JsrtContext* currentContext = JsrtContext::GetCurrent();
        JsrtRuntime* runtime = currentContext->GetRuntime();

        ThreadContextScope scope(runtime->GetThreadContext());

        if (!scope.IsValid())
        {
            return JsErrorWrongThread;
        }

        JsrtDebugManager* jsrtDebugManager = runtime->GetJsrtDebugManager();
        VALIDATE_IS_DEBUGGING(jsrtDebugManager);

        if (!jsrtDebugManager->RemoveBreakpoint(breakpointId))
        {
            return JsErrorInvalidArgument;
        }

        return JsNoError;
    });
#endif
}

CHAKRA_API JsDiagSetBreakOnException(
    _In_ JsRuntimeHandle runtimeHandle,
    _In_ JsDiagBreakOnExceptionAttributes exceptionAttributes)
{
#ifndef ENABLE_SCRIPT_DEBUGGING
    return JsErrorCategoryUsage;
#else
    return GlobalAPIWrapper_NoRecord([&]() -> JsErrorCode {

        VALIDATE_INCOMING_RUNTIME_HANDLE(runtimeHandle);

        JsrtRuntime * runtime = JsrtRuntime::FromHandle(runtimeHandle);

        JsrtDebugManager* jsrtDebugManager = runtime->GetJsrtDebugManager();

        VALIDATE_IS_DEBUGGING(jsrtDebugManager);

        jsrtDebugManager->SetBreakOnException(exceptionAttributes);

        return JsNoError;
    });
#endif
}

CHAKRA_API JsDiagGetBreakOnException(
    _In_ JsRuntimeHandle runtimeHandle,
    _Out_ JsDiagBreakOnExceptionAttributes* exceptionAttributes)
{
#ifndef ENABLE_SCRIPT_DEBUGGING
    return JsErrorCategoryUsage;
#else
    return GlobalAPIWrapper_NoRecord([&]() -> JsErrorCode {

        VALIDATE_INCOMING_RUNTIME_HANDLE(runtimeHandle);

        PARAM_NOT_NULL(exceptionAttributes);

        *exceptionAttributes = JsDiagBreakOnExceptionAttributeNone;

        JsrtRuntime * runtime = JsrtRuntime::FromHandle(runtimeHandle);

        JsrtDebugManager* jsrtDebugManager = runtime->GetJsrtDebugManager();

        VALIDATE_IS_DEBUGGING(jsrtDebugManager);

        *exceptionAttributes = jsrtDebugManager->GetBreakOnException();

        return JsNoError;
    });
#endif
}

CHAKRA_API JsDiagSetStepType(
    _In_ JsDiagStepType stepType)
{
#ifndef ENABLE_SCRIPT_DEBUGGING
    return JsErrorCategoryUsage;
#else
    return ContextAPIWrapper_NoRecord<true>([&](Js::ScriptContext * scriptContext) -> JsErrorCode {

        JsrtContext *currentContext = JsrtContext::GetCurrent();
        JsrtRuntime* runtime = currentContext->GetRuntime();

        VALIDATE_RUNTIME_IS_AT_BREAK(runtime);

        JsrtDebugManager* jsrtDebugManager = runtime->GetJsrtDebugManager();

        VALIDATE_IS_DEBUGGING(jsrtDebugManager);

        if (stepType == JsDiagStepTypeStepIn)
        {
            jsrtDebugManager->SetResumeType(BREAKRESUMEACTION_STEP_INTO);
        }
        else if (stepType == JsDiagStepTypeStepOut)
        {
           jsrtDebugManager->SetResumeType(BREAKRESUMEACTION_STEP_OUT);
        }
        else if (stepType == JsDiagStepTypeStepOver)
        {
            jsrtDebugManager->SetResumeType(BREAKRESUMEACTION_STEP_OVER);
        }
        else if (stepType == JsDiagStepTypeStepBack)
        {
#if ENABLE_TTD
            ThreadContext* threadContext = runtime->GetThreadContext();
            if(!threadContext->IsRuntimeInTTDMode())
            {
                //Don't want to fail hard when user accidentally clicks this so pring message and step forward
                fprintf(stderr, "Must be in replay mode to use reverse-step - launch with \"--replay-debug\" flag in Node.");
                jsrtDebugManager->SetResumeType(BREAKRESUMEACTION_STEP_OVER);
            }
            else
            {
                threadContext->TTDExecutionInfo->SetPendingTTDStepBackMove();

                //don't worry about BP suppression because we are just going to throw after we return
                jsrtDebugManager->SetResumeType(BREAKRESUMEACTION_CONTINUE);
            }
#else
            return JsErrorInvalidArgument;
#endif
        }
        else if (stepType == JsDiagStepTypeReverseContinue)
        {
#if ENABLE_TTD
            ThreadContext* threadContext = runtime->GetThreadContext();
            if(!threadContext->IsRuntimeInTTDMode())
            {
                //Don't want to fail hard when user accidentally clicks this so pring message and step forward
                fprintf(stderr, "Must be in replay mode to use reverse-continue - launch with \"--replay-debug\" flag in Node.");
                jsrtDebugManager->SetResumeType(BREAKRESUMEACTION_CONTINUE);
            }
            else
            {
                threadContext->TTDExecutionInfo->SetPendingTTDReverseContinueMove(JsTTDMoveMode::JsTTDMoveScanIntervalForContinue);

                //don't worry about BP suppression because we are just going to throw after we return
                jsrtDebugManager->SetResumeType(BREAKRESUMEACTION_CONTINUE);
            }
#else
            return JsErrorInvalidArgument;
#endif
        }
        else if (stepType == JsDiagStepTypeContinue)
        {
            jsrtDebugManager->SetResumeType(BREAKRESUMEACTION_CONTINUE);
        }

        return JsNoError;
    });
#endif
}

CHAKRA_API JsTTDDiagWriteLog(_In_reads_(uriLength) const char* uri, _In_ size_t uriLength)
{
#if !ENABLE_TTD
    return JsErrorCategoryUsage;
#else
    return ContextAPIWrapper_NoRecord<true>([&](Js::ScriptContext * scriptContext) -> JsErrorCode {
        if (!scriptContext->GetThreadContext()->IsRuntimeInTTDMode() || !scriptContext->GetThreadContext()->TTDLog->CanWriteInnerLoopTrace())
        {
            return JsErrorDiagUnableToPerformAction;
        }

        JsrtContext *currentContext = JsrtContext::GetCurrent();
        JsrtRuntime* runtime = currentContext->GetRuntime();

        VALIDATE_RUNTIME_IS_AT_BREAK(runtime);

        JsrtDebugManager* jsrtDebugManager = runtime->GetJsrtDebugManager();

        TTD::TTDebuggerSourceLocation cloc;
        jsrtDebugManager->GetThreadContext()->TTDExecutionInfo->GetTimeAndPositionForDebugger(cloc);
        jsrtDebugManager->GetThreadContext()->TTDLog->InnerLoopEmitLog(cloc, uri, uriLength);

        return JsNoError;
    });
#endif
}

CHAKRA_API JsDiagGetFunctionPosition(
    _In_ JsValueRef function,
    _Out_ JsValueRef *functionPosition)
{
#ifndef ENABLE_SCRIPT_DEBUGGING
    return JsErrorCategoryUsage;
#else
    return ContextAPIWrapper_NoRecord<false>([&](Js::ScriptContext *scriptContext) -> JsErrorCode {

        VALIDATE_INCOMING_REFERENCE(function, scriptContext);
        PARAM_NOT_NULL(functionPosition);

        *functionPosition = JS_INVALID_REFERENCE;

        if (!Js::VarIs<Js::RecyclableObject>(function) || !Js::VarIs<Js::ScriptFunction>(function))
        {
            return JsErrorInvalidArgument;
        }

        Js::ScriptFunction* jsFunction = Js::VarTo<Js::ScriptFunction>(function);

        BOOL fParsed = jsFunction->GetParseableFunctionInfo()->IsFunctionParsed();
        if (!fParsed)
        {
            Js::JavascriptFunction::DeferredParseCore(&jsFunction, fParsed);
        }

        if (fParsed)
        {
            Js::FunctionBody* functionBody = jsFunction->GetFunctionBody();
            if (functionBody != nullptr)
            {
                Js::Utf8SourceInfo* utf8SourceInfo = functionBody->GetUtf8SourceInfo();
                if (utf8SourceInfo != nullptr && !utf8SourceInfo->GetIsLibraryCode())
                {
                    ULONG lineNumber = functionBody->GetLineNumber();
                    ULONG columnNumber = functionBody->GetColumnNumber();
                    uint startOffset = functionBody->GetStatementStartOffset(0);
                    ULONG firstStatementLine;
                    LONG firstStatementColumn;

                    if (functionBody->GetLineCharOffsetFromStartChar(startOffset, &firstStatementLine, &firstStatementColumn))
                    {
                        Js::DynamicObject* funcPositionObject = (Js::DynamicObject*)Js::CrossSite::MarshalVar(utf8SourceInfo->GetScriptContext(), scriptContext->GetLibrary()->CreateObject());

                        if (funcPositionObject != nullptr)
                        {
                            JsrtDebugUtils::AddScriptIdToObject(funcPositionObject, utf8SourceInfo);
                            JsrtDebugUtils::AddFileNameOrScriptTypeToObject(funcPositionObject, utf8SourceInfo);
                            JsrtDebugUtils::AddPropertyToObject(funcPositionObject, JsrtDebugPropertyId::line, (uint32)lineNumber, scriptContext);
                            JsrtDebugUtils::AddPropertyToObject(funcPositionObject, JsrtDebugPropertyId::column, (uint32)columnNumber, scriptContext);
                            JsrtDebugUtils::AddPropertyToObject(funcPositionObject, JsrtDebugPropertyId::firstStatementLine, (uint32)firstStatementLine, scriptContext);
                            JsrtDebugUtils::AddPropertyToObject(funcPositionObject, JsrtDebugPropertyId::firstStatementColumn, (int32)firstStatementColumn, scriptContext);

                            *functionPosition = funcPositionObject;

                            return JsNoError;
                        }
                    }
                }
            }
        }

        return JsErrorDiagObjectNotFound;
    });
#endif
}

CHAKRA_API JsDiagGetStackTrace(
    _Out_ JsValueRef *stackTrace)
{
#ifndef ENABLE_SCRIPT_DEBUGGING
    return JsErrorCategoryUsage;
#else
    return ContextAPIWrapper_NoRecord<false>([&](Js::ScriptContext *scriptContext) -> JsErrorCode {

        PARAM_NOT_NULL(stackTrace);

        *stackTrace = JS_INVALID_REFERENCE;

        JsrtContext* context = JsrtContext::GetCurrent();
        JsrtRuntime* runtime = context->GetRuntime();

        VALIDATE_RUNTIME_IS_AT_BREAK(runtime);

        JsrtDebugManager* jsrtDebugManager = runtime->GetJsrtDebugManager();

        VALIDATE_IS_DEBUGGING(jsrtDebugManager);

        *stackTrace = jsrtDebugManager->GetStackFrames(scriptContext);

        return JsNoError;
    });
#endif
}

CHAKRA_API JsDiagGetStackProperties(
    _In_ unsigned int stackFrameIndex,
    _Out_ JsValueRef *properties)
{
#ifndef ENABLE_SCRIPT_DEBUGGING
    return JsErrorCategoryUsage;
#else
    return ContextAPIWrapper_NoRecord<false>([&](Js::ScriptContext *scriptContext) -> JsErrorCode {

        PARAM_NOT_NULL(properties);

        *properties = JS_INVALID_REFERENCE;

        JsrtContext* context = JsrtContext::GetCurrent();
        JsrtRuntime* runtime = context->GetRuntime();

        VALIDATE_RUNTIME_IS_AT_BREAK(runtime);

        JsrtDebugManager* jsrtDebugManager = runtime->GetJsrtDebugManager();

        VALIDATE_IS_DEBUGGING(jsrtDebugManager);

        JsrtDebuggerStackFrame* debuggerStackFrame = nullptr;
        if (!jsrtDebugManager->TryGetFrameObjectFromFrameIndex(scriptContext, stackFrameIndex, &debuggerStackFrame))
        {
            return JsErrorDiagObjectNotFound;
        }

        Js::DynamicObject* localsObject = debuggerStackFrame->GetLocalsObject(scriptContext);

        if (localsObject != nullptr)
        {
            *properties = localsObject;
            return JsNoError;
        }

        return JsErrorDiagUnableToPerformAction;
    });
#endif
}

CHAKRA_API JsDiagGetProperties(
    _In_ unsigned int objectHandle,
    _In_ unsigned int fromCount,
    _In_ unsigned int totalCount,
    _Out_ JsValueRef *propertiesObject)
{
#ifndef ENABLE_SCRIPT_DEBUGGING
    return JsErrorCategoryUsage;
#else
    return ContextAPIWrapper_NoRecord<false>([&](Js::ScriptContext *scriptContext) -> JsErrorCode {

        PARAM_NOT_NULL(propertiesObject);

        *propertiesObject = JS_INVALID_REFERENCE;

        JsrtContext* context = JsrtContext::GetCurrent();
        JsrtRuntime* runtime = context->GetRuntime();

        VALIDATE_RUNTIME_IS_AT_BREAK(runtime);

        JsrtDebugManager* jsrtDebugManager = runtime->GetJsrtDebugManager();

        VALIDATE_IS_DEBUGGING(jsrtDebugManager);

        JsrtDebuggerObjectBase* debuggerObject = nullptr;
        if (!jsrtDebugManager->GetDebuggerObjectsManager()->TryGetDebuggerObjectFromHandle(objectHandle, &debuggerObject) || debuggerObject == nullptr)
        {
            return JsErrorDiagInvalidHandle;
        }

        Js::DynamicObject* properties = debuggerObject->GetChildren(scriptContext, fromCount, totalCount);

        if (properties != nullptr)
        {
            *propertiesObject = properties;
            return JsNoError;
        }

        return JsErrorDiagUnableToPerformAction;
    });
#endif
}

CHAKRA_API JsDiagGetObjectFromHandle(
    _In_ unsigned int objectHandle,
    _Out_ JsValueRef *handleObject)
{
#ifndef ENABLE_SCRIPT_DEBUGGING
    return JsErrorCategoryUsage;
#else
    return ContextAPIWrapper_NoRecord<false>([&](Js::ScriptContext *scriptContext) -> JsErrorCode {

        PARAM_NOT_NULL(handleObject);

        *handleObject = JS_INVALID_REFERENCE;

        JsrtContext* context = JsrtContext::GetCurrent();
        JsrtRuntime* runtime = context->GetRuntime();

        VALIDATE_RUNTIME_IS_AT_BREAK(runtime);

        JsrtDebugManager* jsrtDebugManager = runtime->GetJsrtDebugManager();

        VALIDATE_IS_DEBUGGING(jsrtDebugManager);

        JsrtDebuggerObjectBase* debuggerObject = nullptr;
        if (!jsrtDebugManager->GetDebuggerObjectsManager()->TryGetDebuggerObjectFromHandle(objectHandle, &debuggerObject) || debuggerObject == nullptr)
        {
            return JsErrorDiagInvalidHandle;
        }

        Js::DynamicObject* object = debuggerObject->GetJSONObject(scriptContext, /* forceSetValueProp */ false);

        if (object != nullptr)
        {
            *handleObject = object;
            return JsNoError;
        }

        return JsErrorDiagUnableToPerformAction;
    });
#endif
}

CHAKRA_API JsDiagEvaluate(
    _In_ JsValueRef expressionVal,
    _In_ unsigned int stackFrameIndex,
    _In_ JsParseScriptAttributes parseAttributes,
    _In_ bool forceSetValueProp,
    _Out_ JsValueRef *evalResult)
{
#ifndef ENABLE_SCRIPT_DEBUGGING
    return JsErrorCategoryUsage;
#else
    return ContextAPINoScriptWrapper_NoRecord([&](Js::ScriptContext *scriptContext) -> JsErrorCode {

        PARAM_NOT_NULL(expressionVal);
        PARAM_NOT_NULL(evalResult);

        bool isArrayBuffer = Js::VarIs<Js::ArrayBuffer>(expressionVal),
             isString = false;
        bool isUtf8   = !(parseAttributes & JsParseScriptAttributeArrayBufferIsUtf16Encoded);

        if (!isArrayBuffer)
        {
            isString = Js::VarIs<Js::JavascriptString>(expressionVal);
            if (!isString)
            {
                return JsErrorInvalidArgument;
            }
        }

        const size_t len = isArrayBuffer ?
            Js::VarTo<Js::ArrayBuffer>(expressionVal)->GetByteLength() :
            Js::VarTo<Js::JavascriptString>(expressionVal)->GetLength();

        if (len > INT_MAX)
        {
            return JsErrorInvalidArgument;
        }

        const WCHAR* expression;
        utf8::NarrowToWide wide_expression;
        if (isArrayBuffer && isUtf8)
        {
            wide_expression.Initialize(
                (const char*)Js::VarTo<Js::ArrayBuffer>(expressionVal)->GetBuffer(), len);
            if (!wide_expression)
            {
                return JsErrorOutOfMemory;
            }
            expression = wide_expression;
        }
        else
        {
            expression = !isArrayBuffer ?
                Js::VarTo<Js::JavascriptString>(expressionVal)->GetSz() // String
                :
                (const WCHAR*)Js::VarTo<Js::ArrayBuffer>(expressionVal)->GetBuffer(); // ArrayBuffer;
        }

        *evalResult = JS_INVALID_REFERENCE;

        JsrtContext* context = JsrtContext::GetCurrent();
        JsrtRuntime* runtime = context->GetRuntime();

        VALIDATE_RUNTIME_IS_AT_BREAK(runtime);

        JsrtDebugManager* jsrtDebugManager = runtime->GetJsrtDebugManager();

        VALIDATE_IS_DEBUGGING(jsrtDebugManager);

        JsrtDebuggerStackFrame* debuggerStackFrame = nullptr;
        if (!jsrtDebugManager->TryGetFrameObjectFromFrameIndex(scriptContext, stackFrameIndex, &debuggerStackFrame))
        {
            return JsErrorDiagObjectNotFound;
        }

        Js::DynamicObject* result = nullptr;
        bool success = debuggerStackFrame->Evaluate(scriptContext, expression, static_cast<int>(len), false, forceSetValueProp, &result);

        if (result != nullptr)
        {
            *evalResult = result;
        }

        return success ? JsNoError : JsErrorScriptException;

    }, false /*allowInObjectBeforeCollectCallback*/, true /*scriptExceptionAllowed*/);
#endif
}

#ifdef ENABLE_SCRIPT_DEBUGGING
namespace
{
    /*
     * Ownership & non-reentrancy record (doc/memory-management.md section 3) for
     * JsDiagTakeHeapSnapshot (HeapSnapshotBuilder + ChunkedJsonWriter):
     * - Resource / creation call: HeapSnapshotBuilder native containers (std::vector of
     *   SnapNode / SnapEdge / worklist items, std::unordered_map visited-set and string
     *   table) and ChunkedJsonWriter's bounded 16 KiB heap buffer (std::unique_ptr<char[]>),
     *   allocated synchronously inside JsDiagTakeHeapSnapshot.
     * - Domain & allocator: Native C++ heap (operator new / std::allocator), strictly
     *   call-local RAII lifetime. ZERO Recycler allocations during object graph walk
     *   (except DBG-only AutoAllowAllocationDuringHeapEnum around GetPropertyId for
     *   string-keyed dictionaries, matching ChakraCore's Recycler.h heap-enum contract).
     * - Physical descriptor & logical views: ChunkedJsonWriter owns a fixed 16384-byte
     *   char[] buffer; logical fill length (used) is tracked separately from capacity
     *   (kChunkBufferBytes) and flushed as borrowed (const char*, size_t) slices to
     *   chunkCallback. No pointer to this buffer escapes after chunkCallback returns.
     * - Owner / transfer / publication: Owned exclusively by the stack frame of
     *   JsDiagTakeHeapSnapshot. No handle or pointer is retained beyond API return.
     * - Borrow invalidation & non-reentrancy: Recycler::AutoSetupRecyclerForNonCollectingMark
     *   drains concurrent GC and sets isHeapEnumInProgress = true + isCollectionDisabled = true
     *   for the entire walk and streaming pass. Every JsRT entry point (JsRun, JsCollectGarbage,
     *   JsDisposeRuntime, reentrant JsDiagTakeHeapSnapshot) checks IsHeapEnumInProgress() and
     *   rejects reentrant calls with JsErrorHeapEnumInProgress. Property inspection reads
     *   DynamicTypeHandler slots and GetAccessors directly; JavascriptProxy reads GetTarget/
     *   GetHandler directly; JavascriptString reads UnsafeGetBuffer only when IsFinalized().
     *   Zero user JS getters, proxy traps, or coercions can run.
     * - Thread/context allowed: Runtime owner thread validated via ThreadContextScope.
     * - Release on success, callback abort, exception, OOM: RAII destructors free all
     *   vectors, maps, and the 16 KiB buffer and release AutoSetupRecyclerForNonCollectingMark
     *   on every exit path. When chunkCallback returns false, writer sets aborted = true,
     *   never invokes chunkCallback again, unwinds cleanly, and returns
     *   JsErrorDiagUnableToPerformAction. std::bad_alloc returns JsErrorOutOfMemory.
     * - Bounds: kMaxSnapshotNodes = 2000000, kMaxEdgesPerObject = 65536,
     *   kMaxStringPreviewChars = 256, kChunkBufferBytes = 16384.
     */

    static const size_t kChunkBufferBytes = 16384;
    static const size_t kMaxSnapshotNodes = 2000000;
    static const size_t kMaxEdgesPerObject = 65536;
    static const size_t kMaxStringPreviewChars = 256;
    static const uint32_t kNodeFieldCount = 7;

    // Chrome DevTools .heapsnapshot node_types enum indices
    enum SnapNodeType : uint32_t
    {
        SnapNodeType_Hidden = 0,
        SnapNodeType_Array = 1,
        SnapNodeType_String = 2,
        SnapNodeType_Object = 3,
        SnapNodeType_Code = 4,
        SnapNodeType_Closure = 5,
        SnapNodeType_RegExp = 6,
        SnapNodeType_Number = 7,
        SnapNodeType_Native = 8,
        SnapNodeType_Synthetic = 9,
        SnapNodeType_ConcatString = 10,
        SnapNodeType_SlicedString = 11,
        SnapNodeType_Symbol = 12,
        SnapNodeType_BigInt = 13
    };

    // Chrome DevTools .heapsnapshot edge_types enum indices
    enum SnapEdgeType : uint32_t
    {
        SnapEdgeType_Context = 0,
        SnapEdgeType_Element = 1,
        SnapEdgeType_Property = 2,
        SnapEdgeType_Internal = 3,
        SnapEdgeType_Hidden = 4,
        SnapEdgeType_Shortcut = 5,
        SnapEdgeType_Weak = 6
    };

    struct SnapEdge
    {
        uint32_t type;
        uint32_t nameOrIndex;
        uint32_t toNodeIndex;
    };

    struct SnapNode
    {
        uint32_t type;
        uint32_t nameIndex;
        uint32_t id;
        size_t selfSize;
        uint32_t edgeStart;
        uint32_t edgeCount;
    };

    enum class WorkItemKind : uint8_t
    {
        RecyclableObject,
        ScopeSlots
    };

    struct WorkItem
    {
        WorkItemKind kind;
        uint32_t nodeIndex;
        const void* ptr;
        Js::ScriptContext* scriptContext;
    };

    static std::string EscapeUtf16ForJsonContent(const char16* str, size_t len, size_t maxChars)
    {
        std::string out;
        if (str == nullptr || len == 0)
        {
            return out;
        }
        size_t n = len < maxChars ? len : maxChars;
        if (n > 0 && n < len)
        {
            uint16_t lastCh = static_cast<uint16_t>(str[n - 1]);
            uint16_t nextCh = static_cast<uint16_t>(str[n]);
            if (lastCh >= 0xD800 && lastCh <= 0xDBFF && nextCh >= 0xDC00 && nextCh <= 0xDFFF)
            {
                --n;
            }
        }
        out.reserve(n);
        static const char kHex[] = "0123456789abcdef";
        for (size_t i = 0; i < n; ++i)
        {
            uint16_t ch = static_cast<uint16_t>(str[i]);
            switch (ch)
            {
            case '"':  out.append("\\\""); break;
            case '\\': out.append("\\\\"); break;
            case '\b': out.append("\\b"); break;
            case '\f': out.append("\\f"); break;
            case '\n': out.append("\\n"); break;
            case '\r': out.append("\\r"); break;
            case '\t': out.append("\\t"); break;
            default:
                if (ch >= 0x20 && ch <= 0x7e)
                {
                    out.push_back(static_cast<char>(ch));
                }
                else
                {
                    char esc[6];
                    esc[0] = '\\';
                    esc[1] = 'u';
                    esc[2] = kHex[(ch >> 12) & 0xf];
                    esc[3] = kHex[(ch >> 8) & 0xf];
                    esc[4] = kHex[(ch >> 4) & 0xf];
                    esc[5] = kHex[ch & 0xf];
                    out.append(esc, 6);
                }
                break;
            }
        }
        return out;
    }

    static std::string EscapeAsciiForJsonContent(const char* str, size_t len)
    {
        std::string out;
        if (str == nullptr || len == 0)
        {
            return out;
        }
        out.reserve(len);
        static const char kHex[] = "0123456789abcdef";
        for (size_t i = 0; i < len; ++i)
        {
            unsigned char ch = static_cast<unsigned char>(str[i]);
            switch (ch)
            {
            case '"':  out.append("\\\""); break;
            case '\\': out.append("\\\\"); break;
            case '\b': out.append("\\b"); break;
            case '\f': out.append("\\f"); break;
            case '\n': out.append("\\n"); break;
            case '\r': out.append("\\r"); break;
            case '\t': out.append("\\t"); break;
            default:
                if (ch >= 0x20 && ch <= 0x7e)
                {
                    out.push_back(static_cast<char>(ch));
                }
                else
                {
                    char esc[6];
                    esc[0] = '\\';
                    esc[1] = 'u';
                    esc[2] = '0';
                    esc[3] = '0';
                    esc[4] = kHex[(ch >> 4) & 0xf];
                    esc[5] = kHex[ch & 0xf];
                    out.append(esc, 6);
                }
                break;
            }
        }
        return out;
    }

    static inline bool IsSnapshotHeapVar(Js::Var var, Js::ScriptContext* ctx)
    {
        if (var == nullptr || Js::TaggedNumber::Is(var))
        {
            return false;
        }
        if (ctx != nullptr && ctx->IsUndeclBlockVar(var))
        {
            return false;
        }
        if (reinterpret_cast<uintptr_t>(var) < 0x10000u)
        {
            return false;
        }
        return true;
    }

    class ChunkedJsonWriter
    {
    public:
        ChunkedJsonWriter(JsDiagHeapSnapshotChunkCallback cb, void* state)
            : callback(cb),
              callbackState(state),
              buffer(new char[kChunkBufferBytes]),
              used(0),
              aborted(false)
        {
        }

        bool IsAborted() const { return aborted; }

        bool WriteRaw(const char* data, size_t len)
        {
            if (aborted)
            {
                return false;
            }
            size_t offset = 0;
            while (offset < len)
            {
                size_t space = kChunkBufferBytes - used;
                if (space == 0)
                {
                    if (!Flush())
                    {
                        return false;
                    }
                    space = kChunkBufferBytes;
                }
                size_t chunk = (len - offset) < space ? (len - offset) : space;
                memcpy(buffer.get() + used, data + offset, chunk);
                used += chunk;
                offset += chunk;
            }
            return true;
        }

        bool WriteLiteral(const char* lit)
        {
            return WriteRaw(lit, strlen(lit));
        }

        bool WriteChar(char c)
        {
            return WriteRaw(&c, 1);
        }

        bool WriteUint64(uint64_t val)
        {
            char tmp[32];
            int n = snprintf(tmp, sizeof(tmp), "%llu", static_cast<unsigned long long>(val));
            if (n <= 0)
            {
                return false;
            }
            return WriteRaw(tmp, static_cast<size_t>(n));
        }

        bool Flush()
        {
            if (aborted)
            {
                return false;
            }
            if (used > 0)
            {
                size_t len = used;
                used = 0;
                if (!callback(buffer.get(), len, callbackState))
                {
                    aborted = true;
                    return false;
                }
            }
            return true;
        }

    private:
        JsDiagHeapSnapshotChunkCallback callback;
        void* callbackState;
        std::unique_ptr<char[]> buffer;
        size_t used;
        bool aborted;
    };

    class HeapSnapshotBuilder
    {
    public:
        explicit HeapSnapshotBuilder(Recycler* recycler)
            : recycler(recycler), nextNodeId(1)
        {
            // strings[0] must be "" per Chrome DevTools .heapsnapshot specification.
            InternEscapedString("");
        }

        void Build(ThreadContext* threadContext)
        {
            uint32_t rootIndex = AddSyntheticNode("(GC roots)");
            std::vector<SnapEdge> rootEdges;

            uint32_t ctxOrdinal = 0;
            for (Js::ScriptContext* sc = threadContext->GetScriptContextList();
                 sc != nullptr;
                 sc = sc->next)
            {
                if (sc->IsClosed())
                {
                    continue;
                }
                Js::GlobalObject* globalObj = sc->GetGlobalObject();
                if (globalObj != nullptr)
                {
                    uint32_t childIdx = GetOrCreateObjectNode(globalObj, sc);
                    if (childIdx != UINT32_MAX)
                    {
                        char label[48];
                        int n = snprintf(label, sizeof(label), "global_%u", ctxOrdinal);
                        uint32_t nameIdx = InternAscii(label, n > 0 ? static_cast<size_t>(n) : 6);
                        rootEdges.push_back({ SnapEdgeType_Property, nameIdx, childIdx });
                    }
                }
                ctxOrdinal++;
            }

            // Commit root edges before walking queued nodes so edges stay contiguous per node.
            CommitNodeEdges(rootIndex, rootEdges);

            // BFS worklist: each visited node's edges are collected and appended in exact node order.
            // Because nodes are assigned sequential indices as discovered, we collect edges into
            // per-node temporary edge buckets and flatten them into allEdges in exact node index order.
            size_t workPos = 0;
            while (workPos < worklist.size())
            {
                WorkItem item = worklist[workPos++];
                std::vector<SnapEdge> localEdges;
                if (item.kind == WorkItemKind::RecyclableObject)
                {
                    InspectRecyclableObject(
                        static_cast<Js::RecyclableObject*>(const_cast<void*>(item.ptr)),
                        item.scriptContext,
                        localEdges);
                }
                else
                {
                    InspectScopeSlots(
                        const_cast<void*>(item.ptr),
                        item.scriptContext,
                        localEdges);
                }
                CommitNodeEdges(item.nodeIndex, localEdges);
            }

            // Flatten perNodeEdges into contiguous edges in exact node index 0..N-1 order.
            allEdges.clear();
            size_t totalEdges = 0;
            for (size_t i = 0; i < perNodeEdges.size(); ++i)
            {
                totalEdges += perNodeEdges[i].size();
            }
            allEdges.reserve(totalEdges);
            for (size_t i = 0; i < nodes.size(); ++i)
            {
                nodes[i].edgeStart = static_cast<uint32_t>(allEdges.size());
                if (i < perNodeEdges.size())
                {
                    nodes[i].edgeCount = static_cast<uint32_t>(perNodeEdges[i].size());
                    for (size_t e = 0; e < perNodeEdges[i].size(); ++e)
                    {
                        allEdges.push_back(perNodeEdges[i][e]);
                    }
                }
                else
                {
                    nodes[i].edgeCount = 0;
                }
            }
            perNodeEdges.clear();
            perNodeEdges.shrink_to_fit();
        }

        bool StreamJson(ChunkedJsonWriter& writer) const
        {
            static const char kHeaderPrefix[] =
                "{\"snapshot\":{\"meta\":{"
                "\"node_fields\":[\"type\",\"name\",\"id\",\"self_size\",\"edge_count\",\"trace_node_id\",\"detachedness\"],"
                "\"node_types\":[[\"hidden\",\"array\",\"string\",\"object\",\"code\",\"closure\",\"regexp\",\"number\",\"native\",\"synthetic\",\"concatenated string\",\"sliced string\",\"symbol\",\"bigint\"],\"string\",\"number\",\"number\",\"number\",\"number\",\"number\"],"
                "\"edge_fields\":[\"type\",\"name_or_index\",\"to_node\"],"
                "\"edge_types\":[[\"context\",\"element\",\"property\",\"internal\",\"hidden\",\"shortcut\",\"weak\"],\"string_or_number\",\"node\"],"
                "\"trace_function_info_fields\":[\"function_id\",\"name\",\"script_name\",\"script_id\",\"line\",\"column\"],"
                "\"trace_node_fields\":[\"id\",\"function_info_index\",\"count\",\"size\",\"children\"],"
                "\"sample_fields\":[\"timestamp_us\",\"last_assigned_id\"],"
                "\"location_fields\":[\"object_index\",\"script_id\",\"line\",\"column\"]"
                "},\"node_count\":";

            if (!writer.WriteLiteral(kHeaderPrefix)) return false;
            if (!writer.WriteUint64(nodes.size())) return false;
            if (!writer.WriteLiteral(",\"edge_count\":")) return false;
            if (!writer.WriteUint64(allEdges.size())) return false;
            if (!writer.WriteLiteral(",\"trace_function_count\":0},\"nodes\":[")) return false;

            for (size_t i = 0; i < nodes.size(); ++i)
            {
                const SnapNode& n = nodes[i];
                if (i > 0 && !writer.WriteChar(',')) return false;
                if (!writer.WriteUint64(n.type)) return false;
                if (!writer.WriteChar(',')) return false;
                if (!writer.WriteUint64(n.nameIndex)) return false;
                if (!writer.WriteChar(',')) return false;
                if (!writer.WriteUint64(n.id)) return false;
                if (!writer.WriteChar(',')) return false;
                if (!writer.WriteUint64(n.selfSize)) return false;
                if (!writer.WriteChar(',')) return false;
                if (!writer.WriteUint64(n.edgeCount)) return false;
                if (!writer.WriteLiteral(",0,0")) return false;
            }

            if (!writer.WriteLiteral("],\"edges\":[")) return false;
            for (size_t i = 0; i < allEdges.size(); ++i)
            {
                const SnapEdge& e = allEdges[i];
                if (i > 0 && !writer.WriteChar(',')) return false;
                if (!writer.WriteUint64(e.type)) return false;
                if (!writer.WriteChar(',')) return false;
                if (!writer.WriteUint64(e.nameOrIndex)) return false;
                if (!writer.WriteChar(',')) return false;
                if (!writer.WriteUint64(static_cast<uint64_t>(e.toNodeIndex) * kNodeFieldCount)) return false;
            }

            if (!writer.WriteLiteral("],\"trace_function_infos\":[],\"trace_tree\":[],\"samples\":[],\"locations\":[],\"strings\":[")) return false;
            for (size_t i = 0; i < strings.size(); ++i)
            {
                if (i > 0 && !writer.WriteChar(',')) return false;
                if (!writer.WriteChar('"')) return false;
                if (!writer.WriteRaw(strings[i].data(), strings[i].size())) return false;
                if (!writer.WriteChar('"')) return false;
            }
            if (!writer.WriteLiteral("]}")) return false;
            return writer.Flush();
        }

    private:
        uint32_t InternEscapedString(const std::string& escaped)
        {
            auto it = stringMap.find(escaped);
            if (it != stringMap.end())
            {
                return it->second;
            }
            uint32_t idx = static_cast<uint32_t>(strings.size());
            strings.push_back(escaped);
            stringMap.emplace(strings.back(), idx);
            return idx;
        }

        uint32_t InternAscii(const char* str, size_t len)
        {
            return InternEscapedString(EscapeAsciiForJsonContent(str, len));
        }

        uint32_t InternLiteral(const char* lit)
        {
            return InternAscii(lit, strlen(lit));
        }

        uint32_t InternUtf16(const char16* str, size_t len)
        {
            return InternEscapedString(EscapeUtf16ForJsonContent(str, len, kMaxStringPreviewChars));
        }

        uint32_t AddSyntheticNode(const char* name)
        {
            uint32_t idx = static_cast<uint32_t>(nodes.size());
            SnapNode node;
            node.type = SnapNodeType_Synthetic;
            node.nameIndex = InternLiteral(name);
            node.id = nextNodeId;
            nextNodeId += 2;
            node.selfSize = 0;
            node.edgeStart = 0;
            node.edgeCount = 0;
            nodes.push_back(node);
            perNodeEdges.emplace_back();
            return idx;
        }

        void CommitNodeEdges(uint32_t nodeIndex, std::vector<SnapEdge>& localEdges)
        {
            if (nodeIndex < perNodeEdges.size())
            {
                perNodeEdges[nodeIndex] = std::move(localEdges);
            }
        }

        uint32_t GetOrCreateScopeSlotsNode(void* scopePtr, Js::ScriptContext* sc)
        {
            if (scopePtr == nullptr)
            {
                return UINT32_MAX;
            }
            auto it = visited.find(scopePtr);
            if (it != visited.end())
            {
                return it->second;
            }
            if (nodes.size() >= kMaxSnapshotNodes)
            {
                return UINT32_MAX;
            }

            Js::ScopeSlots slots(static_cast<Field(Js::Var)*>(scopePtr));
            size_t slotCount = slots.GetCount();
            uint32_t idx = static_cast<uint32_t>(nodes.size());
            SnapNode node;
            node.type = SnapNodeType_Closure;
            node.nameIndex = InternLiteral("(closure)");
            node.id = nextNodeId;
            nextNodeId += 2;
            node.selfSize = (slotCount + Js::ScopeSlots::FirstSlotIndex) * sizeof(Js::Var);
            node.edgeStart = 0;
            node.edgeCount = 0;
            nodes.push_back(node);
            perNodeEdges.emplace_back();
            visited.emplace(scopePtr, idx);
            worklist.push_back({ WorkItemKind::ScopeSlots, idx, scopePtr, sc });
            return idx;
        }

        uint32_t GetOrCreateVarNode(Js::Var var, Js::ScriptContext* fallbackCtx)
        {
            if (!IsSnapshotHeapVar(var, fallbackCtx))
            {
                return UINT32_MAX;
            }
            Js::RecyclableObject* obj = Js::UnsafeVarTo<Js::RecyclableObject>(var);
            Js::TypeId typeId = obj->GetTypeId();
            if (typeId == Js::TypeIds_Undefined ||
                typeId == Js::TypeIds_Null ||
                typeId == Js::TypeIds_Boolean)
            {
                return UINT32_MAX;
            }
            return GetOrCreateObjectNode(obj, fallbackCtx);
        }

        uint32_t GetOrCreateObjectNode(Js::RecyclableObject* obj, Js::ScriptContext* fallbackCtx)
        {
            if (obj == nullptr)
            {
                return UINT32_MAX;
            }
            auto it = visited.find(obj);
            if (it != visited.end())
            {
                return it->second;
            }
            if (nodes.size() >= kMaxSnapshotNodes)
            {
                return UINT32_MAX;
            }

            Js::ScriptContext* objCtx = obj->GetScriptContext();
            if (objCtx == nullptr)
            {
                objCtx = fallbackCtx;
            }

            Js::TypeId typeId = obj->GetTypeId();
            uint32_t snapType = SnapNodeType_Object;
            uint32_t nameIdx = 0;
            size_t selfSize = sizeof(Js::RecyclableObject);

            switch (typeId)
            {
            case Js::TypeIds_String:
            {
                Js::JavascriptString* str = Js::UnsafeVarTo<Js::JavascriptString>(obj);
                selfSize = sizeof(Js::JavascriptString) + static_cast<size_t>(str->GetSizeInBytes());
                if (str->IsFinalized())
                {
                    snapType = SnapNodeType_String;
                    nameIdx = InternUtf16(str->UnsafeGetBuffer(), str->GetLength());
                }
                else
                {
                    snapType = SnapNodeType_ConcatString;
                    nameIdx = InternLiteral("(concatenated string)");
                }
                break;
            }
            case Js::TypeIds_Symbol:
            {
                snapType = SnapNodeType_Symbol;
                selfSize = sizeof(Js::JavascriptSymbol);
                Js::JavascriptSymbol* sym = Js::UnsafeVarTo<Js::JavascriptSymbol>(obj);
                const Js::PropertyRecord* rec = sym->GetValue();
                if (rec != nullptr)
                {
                    nameIdx = InternUtf16(rec->GetBuffer(), rec->GetLength());
                }
                else
                {
                    nameIdx = InternLiteral("Symbol()");
                }
                break;
            }
            case Js::TypeIds_BigInt:
            {
                snapType = SnapNodeType_BigInt;
                selfSize = sizeof(Js::JavascriptBigInt);
                nameIdx = InternLiteral("BigInt");
                break;
            }
            case Js::TypeIds_Number:
            {
                snapType = SnapNodeType_Number;
                selfSize = sizeof(Js::JavascriptNumber);
                nameIdx = InternLiteral("Number");
                break;
            }
            case Js::TypeIds_RegEx:
            {
                snapType = SnapNodeType_RegExp;
                selfSize = sizeof(Js::JavascriptRegExp);
                nameIdx = InternLiteral("RegExp");
                break;
            }
            case Js::TypeIds_Function:
            {
                snapType = SnapNodeType_Closure;
                selfSize = sizeof(Js::JavascriptFunction);
                Js::JavascriptFunction* fn = Js::UnsafeVarTo<Js::JavascriptFunction>(obj);
                if (Js::VarIs<Js::ScriptFunction>(fn))
                {
                    Js::FunctionProxy* proxy = Js::UnsafeVarTo<Js::ScriptFunction>(fn)->GetFunctionProxy();
                    if (proxy != nullptr && proxy->GetDisplayName() != nullptr && proxy->GetDisplayNameLength() > 0)
                    {
                        nameIdx = InternUtf16(proxy->GetDisplayName(), proxy->GetDisplayNameLength());
                    }
                    else
                    {
                        nameIdx = InternLiteral("(anonymous)");
                    }
                }
                else
                {
                    Js::FunctionInfo* info = fn->GetFunctionInfo();
                    Js::FunctionProxy* proxy = info != nullptr ? info->GetFunctionProxy() : nullptr;
                    if (proxy != nullptr && proxy->GetDisplayName() != nullptr && proxy->GetDisplayNameLength() > 0)
                    {
                        nameIdx = InternUtf16(proxy->GetDisplayName(), proxy->GetDisplayNameLength());
                    }
                    else
                    {
                        nameIdx = InternLiteral("Function");
                    }
                }
                break;
            }
            case Js::TypeIds_Array:
            case Js::TypeIds_NativeIntArray:
            case Js::TypeIds_NativeFloatArray:
            case Js::TypeIds_ES5Array:
            {
                snapType = SnapNodeType_Array;
                Js::JavascriptArray* arr = Js::UnsafeVarTo<Js::JavascriptArray>(obj);
                selfSize = sizeof(Js::JavascriptArray);
                Js::SparseArraySegmentBase* seg = arr->GetHead();
                while (seg != nullptr)
                {
                    size_t elemSize = (typeId == Js::TypeIds_NativeIntArray) ? sizeof(int32)
                        : (typeId == Js::TypeIds_NativeFloatArray) ? sizeof(double)
                        : sizeof(Js::Var);
                    selfSize += sizeof(Js::SparseArraySegmentBase) + static_cast<size_t>(seg->size) * elemSize;
                    seg = seg->next;
                }
                nameIdx = InternLiteral("Array");
                break;
            }
            case Js::TypeIds_ArrayBuffer:
            {
                snapType = SnapNodeType_Native;
                Js::ArrayBuffer* ab = Js::UnsafeVarTo<Js::ArrayBuffer>(obj);
                selfSize = sizeof(Js::ArrayBuffer) + static_cast<size_t>(ab->GetByteLength());
                nameIdx = InternLiteral("ArrayBuffer");
                break;
            }
            case Js::TypeIds_SharedArrayBuffer:
            {
                snapType = SnapNodeType_Native;
                Js::SharedArrayBuffer* sab = Js::UnsafeVarTo<Js::SharedArrayBuffer>(obj);
                selfSize = sizeof(Js::SharedArrayBuffer) + static_cast<size_t>(sab->GetByteLength());
                nameIdx = InternLiteral("SharedArrayBuffer");
                break;
            }
            case Js::TypeIds_Int8Array:
            case Js::TypeIds_Uint8Array:
            case Js::TypeIds_Uint8ClampedArray:
            case Js::TypeIds_Int16Array:
            case Js::TypeIds_Uint16Array:
            case Js::TypeIds_Int32Array:
            case Js::TypeIds_Uint32Array:
            case Js::TypeIds_Float32Array:
            case Js::TypeIds_Float64Array:
            case Js::TypeIds_Float16Array:
            case Js::TypeIds_Int64Array:
            case Js::TypeIds_Uint64Array:
            {
                snapType = SnapNodeType_Array;
                selfSize = sizeof(Js::TypedArrayBase);
                nameIdx = InternLiteral("TypedArray");
                break;
            }
            case Js::TypeIds_GlobalObject:
                snapType = SnapNodeType_Object;
                selfSize = sizeof(Js::GlobalObject);
                nameIdx = InternLiteral("global");
                break;
            case Js::TypeIds_Promise:
                snapType = SnapNodeType_Object;
                selfSize = sizeof(Js::JavascriptPromise);
                nameIdx = InternLiteral("Promise");
                break;
            case Js::TypeIds_Map:
                snapType = SnapNodeType_Object;
                selfSize = sizeof(Js::JavascriptMap);
                nameIdx = InternLiteral("Map");
                break;
            case Js::TypeIds_Set:
                snapType = SnapNodeType_Object;
                selfSize = sizeof(Js::JavascriptSet);
                nameIdx = InternLiteral("Set");
                break;
            case Js::TypeIds_Proxy:
                snapType = SnapNodeType_Object;
                selfSize = sizeof(Js::JavascriptProxy);
                nameIdx = InternLiteral("Proxy");
                break;
            case Js::TypeIds_Error:
                snapType = SnapNodeType_Object;
                selfSize = sizeof(Js::DynamicObject);
                nameIdx = InternLiteral("Error");
                break;
            case Js::TypeIds_Date:
                snapType = SnapNodeType_Object;
                selfSize = sizeof(Js::DynamicObject);
                nameIdx = InternLiteral("Date");
                break;
            default:
                snapType = SnapNodeType_Object;
                selfSize = sizeof(Js::DynamicObject);
                nameIdx = InternLiteral("Object");
                break;
            }

            if (Js::DynamicType::Is(typeId))
            {
                Js::DynamicObject* dynObj = Js::UnsafeVarTo<Js::DynamicObject>(obj);
                Js::DynamicTypeHandler* th = dynObj->GetTypeHandler();
                if (th != nullptr && !th->IsDeferredTypeHandler())
                {
                    selfSize += static_cast<size_t>(th->GetSlotCapacity()) * sizeof(Js::Var);
                }
            }

            uint32_t idx = static_cast<uint32_t>(nodes.size());
            SnapNode node;
            node.type = snapType;
            node.nameIndex = nameIdx;
            node.id = nextNodeId;
            nextNodeId += 2;
            node.selfSize = selfSize;
            node.edgeStart = 0;
            node.edgeCount = 0;
            nodes.push_back(node);
            perNodeEdges.emplace_back();
            visited.emplace(obj, idx);

            // Leaf primitive-object types (strings, symbols, bigints, boxed numbers) have no outgoing edges.
            if (typeId != Js::TypeIds_String &&
                typeId != Js::TypeIds_Symbol &&
                typeId != Js::TypeIds_BigInt &&
                typeId != Js::TypeIds_Number)
            {
                worklist.push_back({ WorkItemKind::RecyclableObject, idx, obj, objCtx });
            }
            return idx;
        }

        void InspectScopeSlots(void* scopePtr, Js::ScriptContext* sc, std::vector<SnapEdge>& edges)
        {
            if (scopePtr == nullptr)
            {
                return;
            }
            Js::ScopeSlots slots(static_cast<Field(Js::Var)*>(scopePtr));
            size_t count = slots.GetCount();
            if (count > kMaxEdgesPerObject)
            {
                count = kMaxEdgesPerObject;
            }
            for (size_t i = 0; i < count; ++i)
            {
                Js::Var val = slots.Get(static_cast<uint>(i));
                uint32_t target = GetOrCreateVarNode(val, sc);
                if (target != UINT32_MAX)
                {
                    char slotLabel[32];
                    int n = snprintf(slotLabel, sizeof(slotLabel), "slot_%zu", i);
                    uint32_t nameIdx = InternAscii(slotLabel, n > 0 ? static_cast<size_t>(n) : 5);
                    edges.push_back({ SnapEdgeType_Context, nameIdx, target });
                }
            }
        }

        void InspectRecyclableObject(Js::RecyclableObject* obj, Js::ScriptContext* sc, std::vector<SnapEdge>& edges)
        {
            if (obj == nullptr)
            {
                return;
            }
            Js::ScriptContext* objCtx = obj->GetScriptContext();
            if (objCtx == nullptr)
            {
                objCtx = sc;
            }
            Js::TypeId typeId = obj->GetTypeId();

            // Proxy: inspect target and handler slots directly without invoking any traps.
            if (typeId == Js::TypeIds_Proxy)
            {
                Js::JavascriptProxy* proxy = Js::UnsafeVarTo<Js::JavascriptProxy>(obj);
                if (!proxy->IsRevoked())
                {
                    Js::RecyclableObject* target = proxy->GetTarget();
                    if (target != nullptr)
                    {
                        uint32_t targetIdx = GetOrCreateObjectNode(target, objCtx);
                        if (targetIdx != UINT32_MAX)
                        {
                            edges.push_back({ SnapEdgeType_Internal, InternLiteral("[[Target]]"), targetIdx });
                        }
                    }
                    Js::RecyclableObject* handler = proxy->GetHandler();
                    if (handler != nullptr)
                    {
                        uint32_t handlerIdx = GetOrCreateObjectNode(handler, objCtx);
                        if (handlerIdx != UINT32_MAX)
                        {
                            edges.push_back({ SnapEdgeType_Internal, InternLiteral("[[Handler]]"), handlerIdx });
                        }
                    }
                }
                return;
            }

            // Prototype link via direct Type::GetPrototype() (never invokes traps or user JS).
            Js::Type* objType = obj->GetType();
            if (objType != nullptr)
            {
                Js::RecyclableObject* proto = objType->GetPrototype();
                if (proto != nullptr && proto->GetTypeId() != Js::TypeIds_Null)
                {
                    uint32_t protoIdx = GetOrCreateObjectNode(proto, objCtx);
                    if (protoIdx != UINT32_MAX)
                    {
                        edges.push_back({ SnapEdgeType_Property, InternLiteral("__proto__"), protoIdx });
                    }
                }
            }

            // Closure scopes for ScriptFunction and bound targets for BoundFunction.
            if (typeId == Js::TypeIds_Function)
            {
                Js::JavascriptFunction* fn = Js::UnsafeVarTo<Js::JavascriptFunction>(obj);
                if (Js::VarIs<Js::ScriptFunction>(fn))
                {
                    Js::ScriptFunction* scriptFn = Js::UnsafeVarTo<Js::ScriptFunction>(fn);
                    Js::FrameDisplay* env = scriptFn->GetEnvironment();
                    if (env != nullptr && env != &Js::NullFrameDisplay)
                    {
                        uint16 scopeCount = env->GetLength();
                        for (uint16 s = 0; s < scopeCount && edges.size() < kMaxEdgesPerObject; ++s)
                        {
                            void* scope = env->GetItem(s);
                            if (scope == nullptr)
                            {
                                continue;
                            }
                            uint32_t scopeIdx = UINT32_MAX;
                            if (Js::ScopeSlots::Is(scope))
                            {
                                scopeIdx = GetOrCreateScopeSlotsNode(scope, objCtx);
                            }
                            else
                            {
                                scopeIdx = GetOrCreateObjectNode(static_cast<Js::RecyclableObject*>(scope), objCtx);
                            }
                            if (scopeIdx != UINT32_MAX)
                            {
                                edges.push_back({ SnapEdgeType_Context, InternLiteral("context"), scopeIdx });
                            }
                        }
                    }
                }
                else if (Js::VarIs<Js::BoundFunction>(fn))
                {
                    Js::BoundFunction* boundFn = Js::UnsafeVarTo<Js::BoundFunction>(fn);
                    Js::RecyclableObject* directTarget = boundFn->GetDirectTargetFunction();
                    if (directTarget != nullptr)
                    {
                        uint32_t tIdx = GetOrCreateObjectNode(directTarget, objCtx);
                        if (tIdx != UINT32_MAX)
                        {
                            edges.push_back({ SnapEdgeType_Internal, InternLiteral("[[BoundTargetFunction]]"), tIdx });
                        }
                    }
                    Js::RecyclableObject* boundThis = boundFn->GetBoundThis();
                    if (boundThis != nullptr)
                    {
                        uint32_t thisIdx = GetOrCreateVarNode(boundThis, objCtx);
                        if (thisIdx != UINT32_MAX)
                        {
                            edges.push_back({ SnapEdgeType_Internal, InternLiteral("[[BoundThis]]"), thisIdx });
                        }
                    }
                }
            }

            // Built-in container internal edges (read-only).
            if (typeId == Js::TypeIds_Map)
            {
                Js::JavascriptMap* map = Js::UnsafeVarTo<Js::JavascriptMap>(obj);
                auto it = map->GetIterator();
                uint32_t entryIdx = 0;
                while (it.Next() && edges.size() + 2 <= kMaxEdgesPerObject)
                {
                    const auto& kv = it.Current();
                    uint32_t kNode = GetOrCreateVarNode(kv.Key(), objCtx);
                    if (kNode != UINT32_MAX)
                    {
                        char kLabel[32];
                        int n = snprintf(kLabel, sizeof(kLabel), "map_key_%u", entryIdx);
                        edges.push_back({ SnapEdgeType_Internal, InternAscii(kLabel, n > 0 ? static_cast<size_t>(n) : 7), kNode });
                    }
                    uint32_t vNode = GetOrCreateVarNode(kv.Value(), objCtx);
                    if (vNode != UINT32_MAX)
                    {
                        char vLabel[32];
                        int n = snprintf(vLabel, sizeof(vLabel), "map_val_%u", entryIdx);
                        edges.push_back({ SnapEdgeType_Internal, InternAscii(vLabel, n > 0 ? static_cast<size_t>(n) : 7), vNode });
                    }
                    entryIdx++;
                }
            }
            else if (typeId == Js::TypeIds_Set)
            {
                Js::JavascriptSet* set = Js::UnsafeVarTo<Js::JavascriptSet>(obj);
                auto it = set->GetIterator();
                uint32_t entryIdx = 0;
                while (it.Next() && edges.size() < kMaxEdgesPerObject)
                {
                    uint32_t vNode = GetOrCreateVarNode(it.Current(), objCtx);
                    if (vNode != UINT32_MAX)
                    {
                        edges.push_back({ SnapEdgeType_Element, entryIdx, vNode });
                    }
                    entryIdx++;
                }
            }
            else if (typeId == Js::TypeIds_Promise)
            {
                Js::JavascriptPromise* promise = Js::UnsafeVarTo<Js::JavascriptPromise>(obj);
                uint32_t resIdx = GetOrCreateVarNode(promise->GetResult(), objCtx);
                if (resIdx != UINT32_MAX)
                {
                    edges.push_back({ SnapEdgeType_Internal, InternLiteral("[[PromiseResult]]"), resIdx });
                }
            }
            else if (Js::TypedArrayBase::Is(typeId))
            {
                Js::TypedArrayBase* ta = Js::UnsafeVarTo<Js::TypedArrayBase>(obj);
                if (ta->GetArrayBuffer() != nullptr)
                {
                    uint32_t bufIdx = GetOrCreateObjectNode(ta->GetArrayBuffer(), objCtx);
                    if (bufIdx != UINT32_MAX)
                    {
                        edges.push_back({ SnapEdgeType_Internal, InternLiteral("buffer"), bufIdx });
                    }
                }
            }
            else if (typeId == Js::TypeIds_DataView)
            {
                Js::DataView* dv = Js::UnsafeVarTo<Js::DataView>(obj);
                if (dv->GetArrayBuffer() != nullptr)
                {
                    uint32_t bufIdx = GetOrCreateObjectNode(dv->GetArrayBuffer(), objCtx);
                    if (bufIdx != UINT32_MAX)
                    {
                        edges.push_back({ SnapEdgeType_Internal, InternLiteral("buffer"), bufIdx });
                    }
                }
            }

            // Var array elements (direct sparse segment traversal, zero getter invocation).
            if (typeId == Js::TypeIds_Array || typeId == Js::TypeIds_ES5Array)
            {
                Js::JavascriptArray* arr = Js::UnsafeVarTo<Js::JavascriptArray>(obj);
                Js::ES5Array* es5Arr = (typeId == Js::TypeIds_ES5Array) ? Js::UnsafeVarTo<Js::ES5Array>(obj) : nullptr;
                Js::SparseArraySegmentBase* segBase = arr->GetHead();
                while (segBase != nullptr && edges.size() < kMaxEdgesPerObject)
                {
                    Js::SparseArraySegment<Js::Var>* seg = static_cast<Js::SparseArraySegment<Js::Var>*>(segBase);
                    uint32_t len = seg->length;
                    for (uint32_t j = 0; j < len && edges.size() < kMaxEdgesPerObject; ++j)
                    {
                        uint32_t elemIndex = seg->left + j;
                        if (es5Arr != nullptr)
                        {
                            Js::IndexPropertyDescriptor* desc = nullptr;
                            if (es5Arr->GetDescriptor(elemIndex, &desc) && desc != nullptr &&
                                (desc->Getter != nullptr || desc->Setter != nullptr))
                            {
                                if (desc->Getter != nullptr)
                                {
                                    uint32_t gIdx = GetOrCreateVarNode(desc->Getter, objCtx);
                                    if (gIdx != UINT32_MAX)
                                    {
                                        char label[32];
                                        int n = snprintf(label, sizeof(label), "get %u", elemIndex);
                                        edges.push_back({ SnapEdgeType_Property, InternAscii(label, n > 0 ? static_cast<size_t>(n) : 3), gIdx });
                                    }
                                }
                                if (desc->Setter != nullptr && edges.size() < kMaxEdgesPerObject)
                                {
                                    uint32_t sIdx = GetOrCreateVarNode(desc->Setter, objCtx);
                                    if (sIdx != UINT32_MAX)
                                    {
                                        char label[32];
                                        int n = snprintf(label, sizeof(label), "set %u", elemIndex);
                                        edges.push_back({ SnapEdgeType_Property, InternAscii(label, n > 0 ? static_cast<size_t>(n) : 3), sIdx });
                                    }
                                }
                                continue;
                            }
                        }
                        Js::Var elem = seg->elements[j];
                        if (elem != Js::JavascriptArray::MissingItem)
                        {
                            uint32_t eNode = GetOrCreateVarNode(elem, objCtx);
                            if (eNode != UINT32_MAX)
                            {
                                edges.push_back({ SnapEdgeType_Element, elemIndex, eNode });
                            }
                        }
                    }
                    segBase = segBase->next;
                }
            }

            // DynamicObject own properties via direct TypeHandler slot & accessor inspection.
            if (!Js::DynamicType::Is(typeId) || objCtx == nullptr)
            {
                return;
            }
            Js::DynamicObject* dynObj = Js::UnsafeVarTo<Js::DynamicObject>(obj);
            Js::DynamicTypeHandler* typeHandler = dynObj->GetTypeHandler();
            if (typeHandler == nullptr || typeHandler->IsDeferredTypeHandler())
            {
                return;
            }

            // Auxiliary object array (numeric properties on ordinary objects).
            if (dynObj->HasObjectArray() && edges.size() < kMaxEdgesPerObject)
            {
                Js::ArrayObject* objArr = dynObj->GetObjectArray();
                if (objArr != nullptr)
                {
                    uint32_t arrIdx = GetOrCreateObjectNode(objArr, objCtx);
                    if (arrIdx != UINT32_MAX)
                    {
                        edges.push_back({ SnapEdgeType_Internal, InternLiteral("elements"), arrIdx });
                    }
                }
            }

            int propCount = dynObj->GetPropertyCount();
            if (propCount <= 0)
            {
                return;
            }
            bool isRootObj = Js::VarIs<Js::RootObjectBase>(dynObj);
            for (int i = 0; i < propCount && edges.size() < kMaxEdgesPerObject; ++i)
            {
                Js::PropertyId propId = Js::Constants::NoProperty;
                {
#if DBG
                    Recycler::AutoAllowAllocationDuringHeapEnum allowPropIdAlloc(this->recycler);
#endif
                    propId = dynObj->GetPropertyId(static_cast<Js::BigPropertyIndex>(i));
                }
                if (propId == Js::Constants::NoProperty || Js::IsInternalPropertyId(propId))
                {
                    continue;
                }
                const Js::PropertyRecord* propRecord = objCtx->GetPropertyName(propId);
                if (propRecord == nullptr)
                {
                    continue;
                }

                // Check for accessor properties FIRST: emit getter/setter links and NEVER call getters!
                Js::Var getter = nullptr;
                Js::Var setter = nullptr;
                if (typeHandler->GetAccessors(dynObj, propId, &getter, &setter))
                {
                    std::string propNameEsc = EscapeUtf16ForJsonContent(
                        propRecord->GetBuffer(),
                        propRecord->GetLength(),
                        kMaxStringPreviewChars);
                    if (getter != nullptr)
                    {
                        uint32_t gIdx = GetOrCreateVarNode(getter, objCtx);
                        if (gIdx != UINT32_MAX)
                        {
                            edges.push_back({ SnapEdgeType_Property, InternEscapedString("get " + propNameEsc), gIdx });
                        }
                    }
                    if (setter != nullptr && edges.size() < kMaxEdgesPerObject)
                    {
                        uint32_t sIdx = GetOrCreateVarNode(setter, objCtx);
                        if (sIdx != UINT32_MAX)
                        {
                            edges.push_back({ SnapEdgeType_Property, InternEscapedString("set " + propNameEsc), sIdx });
                        }
                    }
                    continue;
                }

                // Data property: read slot directly from DynamicObject without invoking JS.
                Js::PropertyIndex slotIndex = typeHandler->GetPropertyIndex(propRecord);
                if (slotIndex == Js::Constants::NoSlot && isRootObj)
                {
                    slotIndex = typeHandler->GetRootPropertyIndex(propRecord);
                }
                if (slotIndex == Js::Constants::NoSlot)
                {
                    continue;
                }

                Js::Var val = dynObj->GetSlot(slotIndex);
                uint32_t valNodeIdx = GetOrCreateVarNode(val, objCtx);
                if (valNodeIdx != UINT32_MAX)
                {
                    uint32_t nameIdx = InternUtf16(propRecord->GetBuffer(), propRecord->GetLength());
                    edges.push_back({ SnapEdgeType_Property, nameIdx, valNodeIdx });
                }
            }
        }

        Recycler* recycler;
        uint32_t nextNodeId;
        std::vector<SnapNode> nodes;
        std::vector<std::vector<SnapEdge>> perNodeEdges;
        std::vector<SnapEdge> allEdges;
        std::vector<std::string> strings;
        std::unordered_map<std::string, uint32_t> stringMap;
        std::unordered_map<const void*, uint32_t> visited;
        std::vector<WorkItem> worklist;
    };
}
#endif

CHAKRA_API JsDiagGetHeapStatistics(
    _In_ JsRuntimeHandle runtimeHandle,
    _Out_ JsDiagHeapStatistics* stats)
{
#ifndef ENABLE_SCRIPT_DEBUGGING
    return JsErrorNotImplemented;
#else
    return GlobalAPIWrapper_NoRecord([&]() -> JsErrorCode {
        VALIDATE_INCOMING_RUNTIME_HANDLE(runtimeHandle);
        PARAM_NOT_NULL(stats);

        if (stats->structSize < sizeof(JsDiagHeapStatistics))
        {
            return JsErrorInvalidArgument;
        }

        JsrtRuntime* runtime = JsrtRuntime::FromHandle(runtimeHandle);
        ThreadContext* threadContext = runtime->GetThreadContext();
        Recycler* recycler = threadContext->GetRecycler();

        if (recycler != nullptr && recycler->IsHeapEnumInProgress())
        {
            return JsErrorHeapEnumInProgress;
        }
        if (threadContext->IsInThreadServiceCallback())
        {
            return JsErrorInThreadServiceCallback;
        }

        ThreadContextScope scope(threadContext);
        if (!scope.IsValid())
        {
            return JsErrorWrongThread;
        }

        AllocationPolicyManager* allocPolicy = threadContext->GetAllocationPolicyManager();

        size_t usedHeapSize = 0;
        size_t committedHeapSize = 0;
        size_t reservedHeapSize = 0;
        size_t externalMemoryBytes = 0;

        if (recycler != nullptr)
        {
            usedHeapSize = recycler->GetUsedBytes();
            HeapInfo* defaultHeap = recycler->GetDefaultHeapInfo();
            if (defaultHeap != nullptr)
            {
                committedHeapSize = defaultHeap->GetCommittedBytes();
                reservedHeapSize = defaultHeap->GetReservedBytes();
            }
            if (committedHeapSize < usedHeapSize)
            {
                committedHeapSize = usedHeapSize;
            }
            if (reservedHeapSize < committedHeapSize)
            {
                reservedHeapSize = committedHeapSize;
            }
            externalMemoryBytes = recycler->GetExternalMemoryBytes();
        }
        size_t runtimeExternalBytes = runtime->GetReportedExternalMemoryBytes();
        if (runtimeExternalBytes > SIZE_MAX - externalMemoryBytes)
        {
            externalMemoryBytes = SIZE_MAX;
        }
        else
        {
            externalMemoryBytes += runtimeExternalBytes;
        }

        stats->structSize = sizeof(JsDiagHeapStatistics);
        stats->totalHeapSize = committedHeapSize;
        stats->usedHeapSize = usedHeapSize;
        stats->heapSizeLimit = allocPolicy != nullptr ? allocPolicy->GetLimit() : static_cast<size_t>(-1);
        stats->externalMemoryBytes = externalMemoryBytes;
        stats->reservedHeapSize = reservedHeapSize;
        stats->totalRuntimeMemoryUsage = allocPolicy != nullptr ? allocPolicy->GetUsage() : 0;

        return JsNoError;
    });
#endif
}

CHAKRA_API JsDiagTakeHeapSnapshot(
    _In_ JsRuntimeHandle runtimeHandle,
    _In_ JsDiagHeapSnapshotChunkCallback chunkCallback,
    _In_opt_ void* callbackState)
{
#ifndef ENABLE_SCRIPT_DEBUGGING
    return JsErrorNotImplemented;
#else
    bool isOom = false;
    JsErrorCode errCode = GlobalAPIWrapper_NoRecord([&]() -> JsErrorCode {
        VALIDATE_INCOMING_RUNTIME_HANDLE(runtimeHandle);
        PARAM_NOT_NULL(chunkCallback);

        JsrtRuntime* runtime = JsrtRuntime::FromHandle(runtimeHandle);
        ThreadContext* threadContext = runtime->GetThreadContext();

        if (threadContext->GetRecycler() != nullptr)
        {
            if (threadContext->GetRecycler()->IsInObjectBeforeCollectCallback())
            {
                return JsErrorInObjectBeforeCollectCallback;
            }
            // Concurrent collection leaves CollectionInProgress() true while the
            // mutator is running. That is not heap enumeration. Rejecting it here
            // returns JsErrorHeapEnumInProgress and skips the callback, so an
            // aborting chunkCallback never produces
            // JsErrorDiagUnableToPerformAction. SetupForHeapEnumeration finishes
            // the concurrent collection before the snapshot walk.
            if (threadContext->GetRecycler()->IsHeapEnumInProgress())
            {
                return JsErrorHeapEnumInProgress;
            }
        }
        if (threadContext->IsInThreadServiceCallback())
        {
            return JsErrorInThreadServiceCallback;
        }

        ThreadContextScope scope(threadContext);
        if (!scope.IsValid())
        {
            return JsErrorWrongThread;
        }

        Recycler* recycler = threadContext->EnsureRecycler();
        if (recycler == nullptr)
        {
            isOom = true;
            return JsNoError;
        }

        try
        {
            Recycler::AutoSetupRecyclerForNonCollectingMark nonCollectingMark(*recycler, true);
            nonCollectingMark.SetupForHeapEnumeration();

            HeapSnapshotBuilder builder(recycler);
            builder.Build(threadContext);

            ChunkedJsonWriter writer(chunkCallback, callbackState);
            if (!builder.StreamJson(writer))
            {
                if (writer.IsAborted())
                {
                    return JsErrorDiagUnableToPerformAction;
                }
                isOom = true;
                return JsNoError;
            }
            return JsNoError;
        }
        catch (const std::bad_alloc&)
        {
            isOom = true;
            return JsNoError;
        }
    });
    return (errCode == JsNoError && isOom) ? JsErrorOutOfMemory : errCode;
#endif
}

CHAKRA_API JsDiagStartCpuProfiler(
    _In_ JsRuntimeHandle runtimeHandle,
    _In_ unsigned int samplingIntervalMicros)
{
#ifndef ENABLE_SCRIPT_DEBUGGING
    return JsErrorNotImplemented;
#else
    bool isOom = false;
    JsErrorCode errCode = GlobalAPIWrapper_NoRecord([&]() -> JsErrorCode {
        VALIDATE_INCOMING_RUNTIME_HANDLE(runtimeHandle);

        JsrtRuntime* runtime = JsrtRuntime::FromHandle(runtimeHandle);
        ThreadContext* threadContext = runtime->GetThreadContext();

        if (threadContext->GetRecycler() != nullptr)
        {
            if (threadContext->GetRecycler()->IsInObjectBeforeCollectCallback())
            {
                return JsErrorInObjectBeforeCollectCallback;
            }
            if (threadContext->GetRecycler()->IsHeapEnumInProgress())
            {
                return JsErrorHeapEnumInProgress;
            }
        }
        if (threadContext->IsInThreadServiceCallback())
        {
            return JsErrorInThreadServiceCallback;
        }

        ThreadContextScope scope(threadContext);
        if (!scope.IsValid())
        {
            return JsErrorWrongThread;
        }

        if (threadContext->IsCpuProfilerActive())
        {
            return JsErrorAlreadyProfilingContext;
        }

        if (!Js::DiagStartCpuProfiler(threadContext, samplingIntervalMicros))
        {
            isOom = true;
            return JsNoError;
        }

        return JsNoError;
    });
    return (errCode == JsNoError && isOom) ? JsErrorOutOfMemory : errCode;
#endif
}

CHAKRA_API JsDiagStopCpuProfiler(
    _In_ JsRuntimeHandle runtimeHandle,
    _Out_ JsValueRef* profileJson)
{
#ifndef ENABLE_SCRIPT_DEBUGGING
    return JsErrorNotImplemented;
#else
    VALIDATE_INCOMING_RUNTIME_HANDLE(runtimeHandle);
    PARAM_NOT_NULL(profileJson);
    *profileJson = JS_INVALID_REFERENCE;

    JsrtContext* currentContext = JsrtContext::GetCurrent();
    if (currentContext == nullptr)
    {
        return JsErrorNoCurrentContext;
    }

    bool isOom = false;
    JsErrorCode errCode = GlobalAPIWrapper_NoRecord([&]() -> JsErrorCode {
        JsrtRuntime* runtime = JsrtRuntime::FromHandle(runtimeHandle);
        ThreadContext* threadContext = runtime->GetThreadContext();

        if (threadContext->GetRecycler() != nullptr)
        {
            if (threadContext->GetRecycler()->IsInObjectBeforeCollectCallback())
            {
                return JsErrorInObjectBeforeCollectCallback;
            }
            // Concurrent collection leaves CollectionInProgress() true while the
            // mutator is running. Only reject real heap enumeration here;
            // JsDiagStopCpuProfiler allocates JSON through Recycler, which
            // permits allocations during IsConcurrentState().
            if (threadContext->GetRecycler()->IsHeapEnumInProgress())
            {
                return JsErrorHeapEnumInProgress;
            }
        }
        if (threadContext->IsInThreadServiceCallback())
        {
            return JsErrorInThreadServiceCallback;
        }

        if (currentContext->GetRuntime() != runtime)
        {
            return JsErrorWrongRuntime;
        }

        ThreadContextScope scope(threadContext);
        if (!scope.IsValid())
        {
            return JsErrorWrongThread;
        }

        if (!threadContext->IsCpuProfilerActive())
        {
            return JsErrorDiagUnableToPerformAction;
        }

        Js::JavascriptString* jsonStr = Js::DiagStopCpuProfilerAndFormatJson(
            threadContext,
            currentContext->GetScriptContext());
        if (jsonStr == nullptr)
        {
            isOom = true;
            return JsNoError;
        }

        *profileJson = jsonStr;
        return JsNoError;
    });
    return (errCode == JsNoError && isOom) ? JsErrorOutOfMemory : errCode;
#endif
}

CHAKRA_API JsDiagSetAsyncStackTraceDepth(
    _In_ JsRuntimeHandle runtimeHandle,
    _In_ unsigned int maxDepth)
{
#ifndef ENABLE_SCRIPT_DEBUGGING
    return JsErrorNotImplemented;
#else
    return GlobalAPIWrapper_NoRecord([&]() -> JsErrorCode {
        VALIDATE_INCOMING_RUNTIME_HANDLE(runtimeHandle);

        JsrtRuntime* runtime = JsrtRuntime::FromHandle(runtimeHandle);
        ThreadContext* threadContext = runtime->GetThreadContext();

        if (threadContext->GetRecycler() != nullptr)
        {
            if (threadContext->GetRecycler()->IsInObjectBeforeCollectCallback())
            {
                return JsErrorInObjectBeforeCollectCallback;
            }
            if (threadContext->GetRecycler()->IsHeapEnumInProgress())
            {
                return JsErrorHeapEnumInProgress;
            }
        }
        if (threadContext->IsInThreadServiceCallback())
        {
            return JsErrorInThreadServiceCallback;
        }

        ThreadContextScope scope(threadContext);
        if (!scope.IsValid())
        {
            return JsErrorWrongThread;
        }

        threadContext->SetAsyncStackTraceDepth(maxDepth);
        return JsNoError;
    });
#endif
}

CHAKRA_API JsDiagGetAsyncStackTrace(
    _Out_ JsValueRef* asyncStackTrace)
{
#ifndef ENABLE_SCRIPT_DEBUGGING
    return JsErrorNotImplemented;
#else
    bool isOom = false;
    JsErrorCode errCode = ContextAPIWrapper_NoRecord<false>([&](Js::ScriptContext* scriptContext) -> JsErrorCode {
        PARAM_NOT_NULL(asyncStackTrace);
        *asyncStackTrace = JS_INVALID_REFERENCE;

        ThreadContext* threadContext = scriptContext->GetThreadContext();
        Js::JavascriptString* jsonStr = Js::DiagFormatAsyncStackTraceJson(threadContext, scriptContext);
        if (jsonStr == nullptr)
        {
            isOom = true;
            return JsNoError;
        }

        *asyncStackTrace = jsonStr;
        return JsNoError;
    });
    return (errCode == JsNoError && isOom) ? JsErrorOutOfMemory : errCode;
#endif
}
