//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#include "JsrtPch.h"
#include "JsrtInternal.h"
#include "JsrtExternalObject.h"
#include "JsrtExternalArrayBuffer.h"
#include "jsrtHelper.h"
#include "SCACorePch.h"
#include "JsrtContextCore.h"
#include "ChakraCore.h"

#include "Common/ByteSwap.h"
#include "Library/DataView.h"
#include "Library/JavascriptExceptionMetadata.h"
#include "Base/ThreadContextTlsEntry.h"
#include "Library/JavascriptPromise.h"
#include "Codex/Utf8Helper.h"
#include "ChakraCoreVersion.h"
#include "PlatformAgnostic/ChakraICU.h"
#include <new>
#include <stdlib.h>
#include <time.h>

template <class Fn>
static JsErrorCode SetScriptContextAPIWrapper(Js::ScriptContext* targetScriptContext, Fn fn)
{
    if (targetScriptContext == nullptr || targetScriptContext->IsClosed())
    {
        return JsErrorInvalidArgument;
    }

    JsrtContext* jsrtContext = (JsrtContext*)targetScriptContext->GetLibrary()->GetJsrtContext();
    if (jsrtContext != nullptr)
    {
        return SetContextAPIWrapper(jsrtContext, fn);
    }

    ThreadContext* threadContext = targetScriptContext->GetThreadContext();
    JsrtContext* currentContext = JsrtContext::GetCurrent();
    if (threadContext == nullptr || currentContext == nullptr || currentContext->GetScriptContext()->GetThreadContext() != threadContext)
    {
        return JsErrorWrongThread;
    }

    JsErrorCode errorCode = JsNoError;
    try
    {
        AUTO_NESTED_HANDLED_EXCEPTION_TYPE((ExceptionType)(ExceptionType_OutOfMemory | ExceptionType_StackOverflow | ExceptionType_JavascriptException));
        if (!threadContext->IsScriptActive())
        {
            BEGIN_ENTER_SCRIPT(targetScriptContext, true, true, true)
            {
                errorCode = fn(targetScriptContext);
            }
            END_ENTER_SCRIPT
        }
        else
        {
            HostScriptContext* pushedHost = targetScriptContext->GetHostScriptContext();
            bool pushed = (pushedHost != nullptr && SUCCEEDED(pushedHost->PushHostScriptContext()));
            struct PopGuard
            {
                HostScriptContext* host;
                bool active;
                ~PopGuard()
                {
                    if (active && host != nullptr)
                    {
                        host->PopHostScriptContext();
                    }
                }
            } popGuard{ pushedHost, pushed };
            errorCode = fn(targetScriptContext);
        }
    }
    catch (Js::OutOfMemoryException)
    {
        errorCode = JsErrorOutOfMemory;
    }
    catch (const Js::JavascriptException& err)
    {
        threadContext->SetRecordedException(err.GetAndClear());
        errorCode = JsErrorScriptException;
    }
    catch (Js::ScriptAbortException)
    {
        Assert(threadContext->GetRecordedException() == nullptr);
        threadContext->SetRecordedException(threadContext->GetPendingTerminatedErrorObject());
        errorCode = JsErrorScriptTerminated;
    }
    catch (Js::EvalDisabledException)
    {
        errorCode = JsErrorScriptEvalDisabled;
    }
    catch (Js::StackOverflowException)
    {
        errorCode = JsErrorOutOfMemory;
    }
    CATCH_OTHER_EXCEPTIONS(errorCode)
    return errorCode;
}

CHAKRA_API
JsInitializeModuleRecord(
    _In_opt_ JsModuleRecord referencingModule,
    _In_opt_ JsValueRef normalizedSpecifier,
    _Outptr_result_maybenull_ JsModuleRecord* moduleRecord)
{
    PARAM_NOT_NULL(moduleRecord);

    Js::SourceTextModuleRecord* newModuleRecord = nullptr;
    Js::ScriptContext* activeShadowRealmContext = nullptr;
    {
        JsrtContext* currentJsrt = JsrtContext::GetCurrent();
        if (currentJsrt != nullptr && currentJsrt->GetScriptContext() != nullptr)
        {
            ThreadContext* threadContext = currentJsrt->GetScriptContext()->GetThreadContext();
            if (threadContext != nullptr && threadContext->HasPreviousHostScriptContext())
            {
                HostScriptContext* prevHost = threadContext->GetPreviousHostScriptContext();
                if (prevHost != nullptr && prevHost->GetScriptContext() != nullptr && prevHost->GetScriptContext()->IsShadowRealm())
                {
                    activeShadowRealmContext = prevHost->GetScriptContext();
                }
            }
        }
    }

    JsErrorCode errorCode = ContextAPIWrapper_NoRecord<true>([&](Js::ScriptContext *scriptContext) -> JsErrorCode {
        Js::ScriptContext* targetScriptContext = scriptContext;
        if (activeShadowRealmContext != nullptr && activeShadowRealmContext->GetThreadContext() == scriptContext->GetThreadContext())
        {
            targetScriptContext = activeShadowRealmContext;
        }
        else if (referencingModule != nullptr && Js::SourceTextModuleRecord::Is(referencingModule))
        {
            Js::ScriptContext* refCtx = Js::SourceTextModuleRecord::FromHost(referencingModule)->GetScriptContext();
            if (refCtx != nullptr && refCtx->IsShadowRealm())
            {
                targetScriptContext = refCtx;
            }
        }

        Js::Var specifierVar = nullptr;
        if (normalizedSpecifier != JS_INVALID_REFERENCE)
        {
            VALIDATE_INCOMING_REFERENCE(normalizedSpecifier, scriptContext);
            if (!Js::VarIs<Js::JavascriptString>(normalizedSpecifier))
            {
                return JsErrorInvalidArgument;
            }
            specifierVar = Js::CrossSite::MarshalVar(targetScriptContext, normalizedSpecifier);
        }
        newModuleRecord = Js::SourceTextModuleRecord::Create(targetScriptContext);
        newModuleRecord->SetSpecifier(specifierVar);
        return JsNoError;
    });
    if (errorCode == JsNoError)
    {
        *moduleRecord = newModuleRecord;
    }
    else
    {
        *moduleRecord = JS_INVALID_REFERENCE;
    }
    return errorCode;
}

CHAKRA_API
JsParseModuleSource(
    _In_ JsModuleRecord requestModule,
    _In_ JsSourceContext sourceContext,
    _In_ byte* sourceText,
    _In_ unsigned int sourceLength,
    _In_ JsParseModuleSourceFlags sourceFlag,
    _Outptr_result_maybenull_ JsValueRef* exceptionValueRef)
{
    return JsParseModuleSourceWithOffsets(
        requestModule,
        sourceContext,
        sourceText,
        sourceLength,
        sourceFlag,
        0,
        0,
        exceptionValueRef);
}

CHAKRA_API
JsParseModuleSourceWithOffsets(
    _In_ JsModuleRecord requestModule,
    _In_ JsSourceContext sourceContext,
    _In_ byte* sourceText,
    _In_ unsigned int sourceLength,
    _In_ JsParseModuleSourceFlags sourceFlag,
    _In_ unsigned int lineOffset,
    _In_ unsigned int columnOffset,
    _Outptr_result_maybenull_ JsValueRef* exceptionValueRef)
{
    PARAM_NOT_NULL(requestModule);
    PARAM_NOT_NULL(exceptionValueRef);
    if (sourceFlag > JsParseModuleSourceFlags_DataIsUTF8)
    {
        return JsErrorInvalidArgument;
    }

    *exceptionValueRef = JS_INVALID_REFERENCE;
    HRESULT hr;
    if (!Js::SourceTextModuleRecord::Is(requestModule))
    {
        return JsErrorInvalidArgument;
    }
    Js::SourceTextModuleRecord* moduleRecord = Js::SourceTextModuleRecord::FromHost(requestModule);
    if (moduleRecord->WasParsed())
    {
        return JsErrorModuleParsed;
    }
    Js::ScriptContext* scriptContext = moduleRecord->GetScriptContext();
    JsErrorCode errorCode = GlobalAPIWrapper_NoRecord([&]() -> JsErrorCode {
        SourceContextInfo* sourceContextInfo = scriptContext->GetSourceContextInfo(sourceContext, nullptr);
        if (sourceContextInfo == nullptr)
        {
            const char16 *moduleUrlSz = nullptr;
            size_t moduleUrlLen = 0;
            if (moduleRecord->GetSpecifier())
            {
                Js::JavascriptString *moduleUrl = Js::VarTo<Js::JavascriptString>(moduleRecord->GetSpecifier());
                moduleUrlSz = moduleUrl->GetSz();
                moduleUrlLen = moduleUrl->GetLength();
            }
            sourceContextInfo = scriptContext->CreateSourceContextInfo(sourceContext, moduleUrlSz, moduleUrlLen, nullptr, nullptr, 0);
        }
        SRCINFO si = {
            /* sourceContextInfo   */ sourceContextInfo,
            /* dlnHost             */ lineOffset,
            /* ulColumnHost        */ columnOffset,
            /* lnMinHost           */ 0,
            /* ichMinHost          */ 0,
            /* ichLimHost          */ static_cast<ULONG>(sourceLength),
            /* ulCharOffset        */ 0,
            /* mod                 */ 0,
            /* grfsi               */ 0
        };
        HostScriptContext* pushedHost = nullptr;
        if (scriptContext->IsShadowRealm() && scriptContext->GetHostScriptContext() != nullptr)
        {
            HostScriptContext* hostCtx = scriptContext->GetHostScriptContext();
            if (SUCCEEDED(hostCtx->PushHostScriptContext()))
            {
                pushedHost = hostCtx;
            }
        }
        struct ParseHostPopGuard
        {
            HostScriptContext* host;
            ~ParseHostPopGuard()
            {
                if (host != nullptr)
                {
                    host->PopHostScriptContext();
                }
            }
        } parseHostPopGuard{ pushedHost };

        hr = moduleRecord->ParseSource(sourceText, sourceLength, &si, exceptionValueRef, sourceFlag == JsParseModuleSourceFlags_DataIsUTF8 ? true : false);
        if (FAILED(hr))
        {
            if ((lineOffset != 0 || columnOffset != 0) &&
                *exceptionValueRef != JS_INVALID_REFERENCE &&
                Js::VarIs<Js::JavascriptError>(*exceptionValueRef))
            {
                Js::RecyclableObject* errObj = Js::VarTo<Js::RecyclableObject>(*exceptionValueRef);
                Js::Var lineVar = nullptr;
                Js::Var colVar = nullptr;
                if (Js::JavascriptOperators::GetOwnProperty(errObj, Js::PropertyIds::line, &lineVar, scriptContext, nullptr) &&
                    Js::JavascriptOperators::GetOwnProperty(errObj, Js::PropertyIds::column, &colVar, scriptContext, nullptr) &&
                    Js::TaggedNumber::Is(lineVar) &&
                    Js::TaggedNumber::Is(colVar))
                {
                    double baseLine = Js::JavascriptConversion::ToNumber(lineVar, scriptContext);
                    double baseCol = Js::JavascriptConversion::ToNumber(colVar, scriptContext);
                    if (baseLine == 0.0 && columnOffset > 0)
                    {
                        Js::JavascriptOperators::OP_SetProperty(
                            errObj,
                            Js::PropertyIds::column,
                            Js::JavascriptNumber::New(baseCol + static_cast<double>(columnOffset), scriptContext),
                            scriptContext);
                    }
                    if (lineOffset > 0)
                    {
                        Js::JavascriptOperators::OP_SetProperty(
                            errObj,
                            Js::PropertyIds::line,
                            Js::JavascriptNumber::New(baseLine + static_cast<double>(lineOffset), scriptContext),
                            scriptContext);
                    }
                }
            }
            return JsErrorScriptCompile;
        }
        return JsNoError;
    });
    return errorCode;
}

CHAKRA_API
JsModuleEvaluation(
    _In_ JsModuleRecord requestModule,
    _Outptr_result_maybenull_ JsValueRef* result)
{
    if (!Js::SourceTextModuleRecord::Is(requestModule))
    {
        return JsErrorInvalidArgument;
    }
    Js::SourceTextModuleRecord* moduleRecord = Js::SourceTextModuleRecord::FromHost(requestModule);
    if (result != nullptr)
    {
        *result = JS_INVALID_REFERENCE;
    }
    Js::ScriptContext* moduleScriptContext = moduleRecord->GetScriptContext();
    JsErrorCode errorCode = SetScriptContextAPIWrapper(moduleScriptContext, [&](Js::ScriptContext *scriptContext) -> JsErrorCode {
        SmartFPUControl smartFpuControl;
        if (smartFpuControl.HasErr())
        {
            return JsErrorBadFPUState;
        }
        JsValueRef returnRef = moduleRecord->ModuleEvaluation();
        if (result != nullptr)
        {
            *result = returnRef;
        }
        return JsNoError;
    });
    return errorCode;
}

CHAKRA_API
JsSetModuleHostInfo(
    _In_opt_ JsModuleRecord requestModule,
    _In_ JsModuleHostInfoKind moduleHostInfo,
    _In_ void* hostInfo)
{
    Js::ScriptContext* scriptContext = nullptr;
    Js::SourceTextModuleRecord* moduleRecord = nullptr;
    if (requestModule == nullptr)
    {
        if (moduleHostInfo == JsModuleHostInfo_Exception ||
            moduleHostInfo == JsModuleHostInfo_HostDefined ||
            moduleHostInfo == JsModuleHostInfo_Url)
        {
            return JsErrorInvalidArgument;
        }
        JsrtContext* currentContext = JsrtContext::GetCurrent();
        if (currentContext == nullptr)
        {
            return JsErrorNoCurrentContext;
        }
        scriptContext = currentContext->GetScriptContext();
    }
    else if (Js::SourceTextModuleRecord::Is(requestModule))
    {
        moduleRecord = Js::SourceTextModuleRecord::FromHost(requestModule);
        scriptContext = moduleRecord->GetScriptContext();
    }
    else
    {
        return JsErrorInvalidArgument;
    }
    if (scriptContext == nullptr)
    {
        return JsErrorInvalidArgument;
    }
    JsErrorCode errorCode = SetScriptContextAPIWrapper(scriptContext, [&](Js::ScriptContext *scriptContext) -> JsErrorCode {
        JsrtContextCore* currentContext = static_cast<JsrtContextCore*>(JsrtContextCore::GetCurrent());
        switch (moduleHostInfo)
        {
        case JsModuleHostInfo_Exception:
            {
            HRESULT hr = moduleRecord->OnHostException(hostInfo);
            return (hr == NOERROR) ? JsNoError : JsErrorInvalidArgument;
            }
        case JsModuleHostInfo_HostDefined:
            moduleRecord->SetHostDefined(hostInfo);
            break;
        case JsModuleHostInfo_FetchImportedModuleCallback:
            if (currentContext == nullptr) return JsErrorInvalidArgument;
            currentContext->GetHostScriptContext()->SetFetchImportedModuleCallback(reinterpret_cast<FetchImportedModuleCallBack>(hostInfo));
            break;
        case JsModuleHostInfo_FetchImportedModuleFromScriptCallback:
            if (currentContext == nullptr) return JsErrorInvalidArgument;
            currentContext->GetHostScriptContext()->SetFetchImportedModuleFromScriptCallback(reinterpret_cast<FetchImportedModuleFromScriptCallBack>(hostInfo));
            break;
        case JsModuleHostInfo_FetchImportedModuleWithAttributesCallback:
            if (currentContext == nullptr) return JsErrorInvalidArgument;
            currentContext->GetHostScriptContext()->SetFetchImportedModuleWithAttributesCallback(reinterpret_cast<FetchImportedModuleWithAttributesCallBack>(hostInfo));
            break;
        case JsModuleHostInfo_FetchImportedModuleFromScriptWithAttributesCallback:
            if (currentContext == nullptr) return JsErrorInvalidArgument;
            currentContext->GetHostScriptContext()->SetFetchImportedModuleFromScriptWithAttributesCallback(reinterpret_cast<FetchImportedModuleFromScriptWithAttributesCallBack>(hostInfo));
            break;
        case JsModuleHostInfo_NotifyModuleReadyCallback:
            if (currentContext == nullptr) return JsErrorInvalidArgument;
            currentContext->GetHostScriptContext()->SetNotifyModuleReadyCallback(reinterpret_cast<NotifyModuleReadyCallback>(hostInfo));
            break;
        case JsModuleHostInfo_InitializeImportMetaCallback:
            if (currentContext == nullptr) return JsErrorInvalidArgument;
            currentContext->GetHostScriptContext()->SetInitializeImportMetaCallback(reinterpret_cast<InitializeImportMetaCallback>(hostInfo));
            break;
        case JsModuleHostInfo_ReportModuleCompletionCallback:
            if (currentContext == nullptr) return JsErrorInvalidArgument;
            currentContext->GetHostScriptContext()->SetReportModuleCompletionCallback(reinterpret_cast<ReportModuleCompletionCallback>(hostInfo));
            break;
        case JsModuleHostInfo_Url:
        {
            JsValueRef urlRef = static_cast<JsValueRef>(hostInfo);
            VALIDATE_INCOMING_REFERENCE(urlRef, scriptContext);
            if (!Js::VarIs<Js::JavascriptString>(urlRef))
            {
                return JsErrorInvalidArgument;
            }
            moduleRecord->SetSpecifier(urlRef);
            break;
        }
        default:
            return JsInvalidModuleHostInfoKind;
        };
        return JsNoError;
    });
    return errorCode;
}

CHAKRA_API
JsGetModuleHostInfo(
    _In_  JsModuleRecord requestModule,
    _In_ JsModuleHostInfoKind moduleHostInfo,
    _Outptr_result_maybenull_ void** hostInfo)
{
    if (hostInfo == nullptr)
    {
        return JsErrorInvalidArgument;
    }
    *hostInfo = nullptr;
    if (requestModule == nullptr && moduleHostInfo == JsModuleHostInfo_HostDefined)
    {
        JsrtContext* currentJsrt = JsrtContext::GetCurrent();
        if (currentJsrt != nullptr && currentJsrt->GetScriptContext() != nullptr)
        {
            ThreadContext* threadContext = currentJsrt->GetScriptContext()->GetThreadContext();
            if (threadContext != nullptr && threadContext->HasPreviousHostScriptContext())
            {
                HostScriptContext* prevHost = threadContext->GetPreviousHostScriptContext();
                if (prevHost != nullptr && prevHost->GetScriptContext() != nullptr && prevHost->GetScriptContext()->IsShadowRealm())
                {
                    *hostInfo = reinterpret_cast<void*>(static_cast<uintptr_t>(prevHost->GetScriptContext()->GetRealmId()));
                }
            }
        }
        return JsNoError;
    }
    if (!Js::SourceTextModuleRecord::Is(requestModule))
    {
        return JsErrorInvalidArgument;
    }
    Js::SourceTextModuleRecord* moduleRecord = Js::SourceTextModuleRecord::FromHost(requestModule);
    Js::ScriptContext* moduleScriptContext = moduleRecord->GetScriptContext();
    JsErrorCode errorCode = SetScriptContextAPIWrapper(moduleScriptContext, [&](Js::ScriptContext *scriptContext) -> JsErrorCode {
        JsrtContextCore* currentContext = static_cast<JsrtContextCore*>(JsrtContextCore::GetCurrent());
        switch (moduleHostInfo)
        {
        case JsModuleHostInfo_Exception:
            if (moduleRecord->GetErrorObject() != nullptr)
            {
                *hostInfo = moduleRecord->GetErrorObject();
            }
            break;
        case JsModuleHostInfo_HostDefined:
            *hostInfo = moduleRecord->GetHostDefined();
            break;
        case JsModuleHostInfo_FetchImportedModuleCallback:
            if (currentContext == nullptr) return JsErrorInvalidArgument;
            *hostInfo = reinterpret_cast<void*>(currentContext->GetHostScriptContext()->GetFetchImportedModuleCallback());
            break;
        case JsModuleHostInfo_FetchImportedModuleFromScriptCallback:
            if (currentContext == nullptr) return JsErrorInvalidArgument;
            *hostInfo = reinterpret_cast<void*>(currentContext->GetHostScriptContext()->GetFetchImportedModuleFromScriptCallback());
            break;
        case JsModuleHostInfo_FetchImportedModuleWithAttributesCallback:
            if (currentContext == nullptr) return JsErrorInvalidArgument;
            *hostInfo = reinterpret_cast<void*>(currentContext->GetHostScriptContext()->GetFetchImportedModuleWithAttributesCallback());
            break;
        case JsModuleHostInfo_FetchImportedModuleFromScriptWithAttributesCallback:
            if (currentContext == nullptr) return JsErrorInvalidArgument;
            *hostInfo = reinterpret_cast<void*>(currentContext->GetHostScriptContext()->GetFetchImportedModuleFromScriptWithAttributesCallback());
            break;
        case JsModuleHostInfo_NotifyModuleReadyCallback:
            if (currentContext == nullptr) return JsErrorInvalidArgument;
            *hostInfo = reinterpret_cast<void*>(currentContext->GetHostScriptContext()->GetNotifyModuleReadyCallback());
            break;
        case JsModuleHostInfo_InitializeImportMetaCallback:
            if (currentContext == nullptr) return JsErrorInvalidArgument;
            *hostInfo = reinterpret_cast<void*>(currentContext->GetHostScriptContext()->GetInitializeImportMetaCallback());
            break;
        case JsModuleHostInfo_ReportModuleCompletionCallback:
            if (currentContext == nullptr) return JsErrorInvalidArgument;
            *hostInfo = reinterpret_cast<void*>(currentContext->GetHostScriptContext()->GetReportModuleCompletionCallback());
            break;
        case JsModuleHostInfo_Url:
            *hostInfo = reinterpret_cast<void*>(moduleRecord->GetSpecifier());
            break;
        default:
            return JsInvalidModuleHostInfoKind;
        };
        return JsNoError;
    });
    return errorCode;
}

CHAKRA_API JsGetModuleNamespace(_In_ JsModuleRecord requestModule, _Outptr_result_maybenull_ JsValueRef *moduleNamespace)
{
    PARAM_NOT_NULL(moduleNamespace);
    *moduleNamespace = nullptr;
    return ContextAPINoScriptWrapper_NoRecord([&](Js::ScriptContext *scriptContext) -> JsErrorCode {
        if (!Js::SourceTextModuleRecord::Is(requestModule))
        {
            return JsErrorInvalidArgument;
        }
        Js::SourceTextModuleRecord* moduleRecord = Js::SourceTextModuleRecord::FromHost(requestModule);
        if (moduleRecord->GetScriptContext() == nullptr)
        {
            return JsErrorInvalidArgument;
        }
        if (moduleRecord->GetScriptContext()->GetThreadContext() != scriptContext->GetThreadContext())
        {
            return JsErrorWrongRuntime;
        }
        if (!moduleRecord->WasEvaluated())
        {
            return JsErrorModuleNotEvaluated;
        }
        if (moduleRecord->GetErrorObject() != nullptr)
        {
            return JsErrorInvalidArgument;
        }
        Js::Var ns = static_cast<Js::Var>(moduleRecord->GetNamespace());
        if (ns != nullptr && moduleRecord->GetScriptContext() != scriptContext)
        {
            ns = Js::CrossSite::MarshalVar(scriptContext, Js::VarTo<Js::RecyclableObject>(ns));
        }
        *moduleNamespace = static_cast<JsValueRef>(ns);
        return JsNoError;
    });
}

CHAKRA_API
JsVarSerializer(
    _In_ ReallocateBufferMemoryFunc reallocateBufferMemory,
    _In_ WriteHostObjectFunc writeHostObject,
    _In_opt_ void * callbackState,
    _Out_ JsVarSerializerHandle *serializerHandle)
{
    PARAM_NOT_NULL(reallocateBufferMemory);
    PARAM_NOT_NULL(writeHostObject);
    PARAM_NOT_NULL(serializerHandle);
    JsErrorCode errorCode = ContextAPINoScriptWrapper_NoRecord([&](Js::ScriptContext *scriptContext) -> JsErrorCode {

        AutoPtr<ChakraCoreStreamWriter> writer(HeapNew(ChakraCoreStreamWriter, reallocateBufferMemory, writeHostObject, callbackState));
        writer->SetSerializer(HeapNew(Js::SCACore::Serializer, scriptContext, writer));
        *serializerHandle = writer.Detach();
        return JsNoError;
    });

    return errorCode;

}

CHAKRA_API
JsVarSerializerWriteRawBytes(
    _In_ JsVarSerializerHandle serializerHandle,
    _In_ const void* source,
    _In_ size_t length)
{
    PARAM_NOT_NULL(serializerHandle);
    PARAM_NOT_NULL(source);
    return ContextAPINoScriptWrapper_NoRecord([&](Js::ScriptContext *scriptContext) -> JsErrorCode {
        ChakraCoreStreamWriter* streamWriter = reinterpret_cast<ChakraCoreStreamWriter*>(serializerHandle);
        streamWriter->WriteRawBytes(source, length);
        return JsNoError;
    });
}

CHAKRA_API
JsVarSerializerWriteValue(
    _In_ JsVarSerializerHandle serializerHandle,
    _In_ JsValueRef rootObject)
{
    PARAM_NOT_NULL(serializerHandle);
    PARAM_NOT_NULL(rootObject);
    return ContextAPINoScriptWrapper_NoRecord([&](Js::ScriptContext *scriptContext) -> JsErrorCode {
        VALIDATE_INCOMING_REFERENCE(rootObject, scriptContext);
        ChakraCoreStreamWriter* streamWriter = reinterpret_cast<ChakraCoreStreamWriter*>(serializerHandle);
        try
        {
            streamWriter->WriteValue(rootObject);
            return JsNoError;
        }
        catch (const Js::JavascriptException& err)
        {
            scriptContext->GetThreadContext()->SetRecordedException(err.GetAndClear());
            return JsErrorScriptException;
        }
    }, /*allowInObjectBeforeCollectCallback*/ false, /*scriptExceptionAllowed*/ true);
}

CHAKRA_API
JsVarSerializerReleaseData(
    _In_ JsVarSerializerHandle serializerHandle,
    _Out_ byte** data,
    _Out_ size_t *dataLength)
{
    PARAM_NOT_NULL(serializerHandle);
    PARAM_NOT_NULL(data);
    PARAM_NOT_NULL(dataLength);
    return ContextAPINoScriptWrapper_NoRecord([&](Js::ScriptContext *scriptContext) -> JsErrorCode {
        ChakraCoreStreamWriter* streamWriter = reinterpret_cast<ChakraCoreStreamWriter*>(serializerHandle);
        if (!streamWriter->ReleaseData(data, dataLength))
        {
            return JsErrorInvalidArgument;
        }
        return JsNoError;
    });
}

CHAKRA_API
JsVarSerializerDetachArrayBuffer(_In_ JsVarSerializerHandle serializerHandle)
{
    PARAM_NOT_NULL(serializerHandle);
    return ContextAPINoScriptWrapper_NoRecord([&](Js::ScriptContext *scriptContext) -> JsErrorCode {
        ChakraCoreStreamWriter* streamWriter = reinterpret_cast<ChakraCoreStreamWriter*>(serializerHandle);
        if (!streamWriter->DetachArrayBuffer())
        {
            return JsErrorInvalidArgument;
        }
        return JsNoError;
    });
}

CHAKRA_API
JsVarSerializerSetTransferableVars(
    _In_ JsVarSerializerHandle serializerHandle,
    _In_opt_ JsValueRef *transferableVars,
    _In_ size_t transferableVarsCount)
{
    PARAM_NOT_NULL(serializerHandle);
    return ContextAPINoScriptWrapper_NoRecord([&](Js::ScriptContext *scriptContext) -> JsErrorCode {
        ChakraCoreStreamWriter* streamWriter = reinterpret_cast<ChakraCoreStreamWriter*>(serializerHandle);
        if (transferableVarsCount > 0)
        {
            PARAM_NOT_NULL(transferableVars);
            bool needsCopy = false;
            for (size_t i = 0; i < transferableVarsCount; ++i)
            {
                JsValueRef var = transferableVars[i];
                VALIDATE_INCOMING_REFERENCE(var, scriptContext);
                if (var != transferableVars[i])
                {
                    needsCopy = true;
                }
            }
            if (needsCopy)
            {
                JsValueRef stackVars[16];
                AutoArrayPtr<JsValueRef> heapVars(nullptr, 0);
                JsValueRef* validatedVars = stackVars;
                if (transferableVarsCount > _countof(stackVars))
                {
                    heapVars.Set(HeapNewArray(JsValueRef, transferableVarsCount), transferableVarsCount);
                    validatedVars = heapVars;
                }
                for (size_t i = 0; i < transferableVarsCount; ++i)
                {
                    JsValueRef var = transferableVars[i];
                    VALIDATE_INCOMING_REFERENCE(var, scriptContext);
                    validatedVars[i] = var;
                }
                return streamWriter->SetTransferableVars(validatedVars, transferableVarsCount);
            }
        }
        return streamWriter->SetTransferableVars(transferableVars, transferableVarsCount);
    });

}

CHAKRA_API
JsVarSerializerFree(_In_ JsVarSerializerHandle serializerHandle)
{
    PARAM_NOT_NULL(serializerHandle);
    return ContextAPINoScriptWrapper_NoRecord([&](Js::ScriptContext *scriptContext) -> JsErrorCode {
        ChakraCoreStreamWriter* streamWriter = reinterpret_cast<ChakraCoreStreamWriter*>(serializerHandle);
        streamWriter->FreeSelf();
        return JsNoError;
    });
}

CHAKRA_API
JsVarDeserializer(
    _In_ void *data,
    _In_ size_t size,
    _In_ ReadHostObjectFunc readHostObject,
    _In_ GetSharedArrayBufferFromIdFunc getSharedArrayBufferFromId,
    _In_opt_ void* callbackState,
    _Out_ JsVarDeserializerHandle *deserializerHandle)
{
    PARAM_NOT_NULL(data);
    PARAM_NOT_NULL(readHostObject);
    PARAM_NOT_NULL(getSharedArrayBufferFromId);
    PARAM_NOT_NULL(deserializerHandle);
    return ContextAPINoScriptWrapper_NoRecord([&](Js::ScriptContext *scriptContext) -> JsErrorCode {
        AutoPtr<ChakraHostDeserializerHandle> reader(HeapNew(ChakraHostDeserializerHandle, readHostObject, getSharedArrayBufferFromId, callbackState));
        reader->SetDeserializer(HeapNew(Js::SCACore::Deserializer, data, size, scriptContext, reader));
        *deserializerHandle = reader.Detach();
        return JsNoError;
    });
}

CHAKRA_API
JsVarDeserializerReadRawBytes(_In_ JsVarDeserializerHandle deserializerHandle, _In_ size_t length, _Out_ void **data)
{
    PARAM_NOT_NULL(deserializerHandle);
    PARAM_NOT_NULL(data);
    return ContextAPINoScriptWrapper_NoRecord([&](Js::ScriptContext *scriptContext) -> JsErrorCode {
        ChakraHostDeserializerHandle* deserializer = reinterpret_cast<ChakraHostDeserializerHandle*>(deserializerHandle);
        if (!deserializer->ReadRawBytes(length, data))
        {
            return JsErrorInvalidArgument;
        }
        return JsNoError;
    });
}

CHAKRA_API
JsVarDeserializerReadBytes(_In_ JsVarDeserializerHandle deserializerHandle, _In_ size_t length, _Out_ void **data)
{
    PARAM_NOT_NULL(deserializerHandle);
    PARAM_NOT_NULL(data);
    return ContextAPINoScriptWrapper_NoRecord([&](Js::ScriptContext *scriptContext) -> JsErrorCode {
        ChakraHostDeserializerHandle* deserializer = reinterpret_cast<ChakraHostDeserializerHandle*>(deserializerHandle);
        if (!deserializer->ReadBytes(length, data))
        {
            return JsErrorInvalidArgument;
        }
        return JsNoError;
    });
}

CHAKRA_API
JsVarDeserializerReadValue(_In_ JsVarDeserializerHandle deserializerHandle, _Out_ JsValueRef* value)
{
    PARAM_NOT_NULL(deserializerHandle);
    PARAM_NOT_NULL(value);
    return ContextAPINoScriptWrapper_NoRecord([&](Js::ScriptContext *scriptContext) -> JsErrorCode {
        ChakraHostDeserializerHandle* deserializer = reinterpret_cast<ChakraHostDeserializerHandle*>(deserializerHandle);
        try
        {
            *value = deserializer->ReadValue();
            return JsNoError;
        }
        catch (const Js::JavascriptException& err)
        {
            scriptContext->GetThreadContext()->SetRecordedException(err.GetAndClear());
            return JsErrorScriptException;
        }
    }, /*allowInObjectBeforeCollectCallback*/ false, /*scriptExceptionAllowed*/ true);
}

CHAKRA_API
JsVarDeserializerSetTransferableVars(_In_ JsVarDeserializerHandle deserializerHandle, _In_opt_ JsValueRef *transferableVars, _In_ size_t transferableVarsCount)
{
    PARAM_NOT_NULL(deserializerHandle);
    return ContextAPINoScriptWrapper_NoRecord([&](Js::ScriptContext *scriptContext) -> JsErrorCode {
        ChakraHostDeserializerHandle* deserializer = reinterpret_cast<ChakraHostDeserializerHandle*>(deserializerHandle);
        if (transferableVarsCount > 0)
        {
            PARAM_NOT_NULL(transferableVars);
            bool needsCopy = false;
            for (size_t i = 0; i < transferableVarsCount; ++i)
            {
                JsValueRef var = transferableVars[i];
                VALIDATE_INCOMING_REFERENCE(var, scriptContext);
                if (var != transferableVars[i])
                {
                    needsCopy = true;
                }
            }
            if (needsCopy)
            {
                JsValueRef stackVars[16];
                AutoArrayPtr<JsValueRef> heapVars(nullptr, 0);
                JsValueRef* validatedVars = stackVars;
                if (transferableVarsCount > _countof(stackVars))
                {
                    heapVars.Set(HeapNewArray(JsValueRef, transferableVarsCount), transferableVarsCount);
                    validatedVars = heapVars;
                }
                for (size_t i = 0; i < transferableVarsCount; ++i)
                {
                    JsValueRef var = transferableVars[i];
                    VALIDATE_INCOMING_REFERENCE(var, scriptContext);
                    validatedVars[i] = var;
                }
                return deserializer->SetTransferableVars(validatedVars, transferableVarsCount);
            }
        }
        return deserializer->SetTransferableVars(transferableVars, transferableVarsCount);
    });
}

CHAKRA_API
JsVarDeserializerFree(_In_ JsVarDeserializerHandle deserializerHandle)
{
    PARAM_NOT_NULL(deserializerHandle);
    return ContextAPINoScriptWrapper_NoRecord([&](Js::ScriptContext *scriptContext) -> JsErrorCode {
        ChakraHostDeserializerHandle* deserializer = reinterpret_cast<ChakraHostDeserializerHandle*>(deserializerHandle);
        deserializer->FreeSelf();
        return JsNoError;
    });
}

CHAKRA_API
JsGetArrayBufferExtraInfo(
    _In_ JsValueRef arrayBuffer,
    _Out_ char *extraInfo)
{
    VALIDATE_JSREF(arrayBuffer);
    PARAM_NOT_NULL(extraInfo);
    BEGIN_JSRT_NO_EXCEPTION
    {
        if (!Js::VarIs<Js::ArrayBuffer>(arrayBuffer))
        {
            RETURN_NO_EXCEPTION(JsErrorInvalidArgument);
        }

        *extraInfo = Js::VarTo<Js::ArrayBuffer>(arrayBuffer)->GetExtraInfoBits();
    }
    END_JSRT_NO_EXCEPTION

}

CHAKRA_API
JsSetArrayBufferExtraInfo(
    _In_ JsValueRef arrayBuffer,
    _In_ char extraInfo)
{
    VALIDATE_JSREF(arrayBuffer);
    BEGIN_JSRT_NO_EXCEPTION
    {
        if (!Js::VarIs<Js::ArrayBuffer>(arrayBuffer))
        {
            RETURN_NO_EXCEPTION(JsErrorInvalidArgument);
        }

        Js::VarTo<Js::ArrayBuffer>(arrayBuffer)->SetExtraInfoBits(extraInfo);
    }
    END_JSRT_NO_EXCEPTION
}


CHAKRA_API
JsGetEmbedderData(
    _In_ JsValueRef instance,
    _Out_ JsValueRef* embedderData)
{
   VALIDATE_JSREF(instance);
   PARAM_NOT_NULL(embedderData);
   return ContextAPINoScriptWrapper_NoRecord([&](Js::ScriptContext* scriptContext) -> JsErrorCode {
        Js::RecyclableObject* object = Js::JavascriptOperators::TryFromVar<Js::RecyclableObject>(instance);
        if (!object)
        {
            return JsErrorInvalidArgument;
        }

        // Right now we know that we support these many. Lets find out if
        // there are more.
        Assert(Js::TypedArrayBase::Is(object->GetTypeId()) ||
               object->GetTypeId() == Js::TypeIds_ArrayBuffer ||
               object->GetTypeId() == Js::TypeIds_DataView ||
               object->GetTypeId() == Js::TypeIds_SharedArrayBuffer);

        if (!object->GetInternalProperty(object, Js::InternalPropertyIds::EmbedderData, embedderData, nullptr, scriptContext))
        {
            *embedderData = nullptr;
        }
        return JsNoError;
    });
}

CHAKRA_API
JsSetEmbedderData(_In_ JsValueRef instance, _In_ JsValueRef embedderData)
{
   VALIDATE_JSREF(instance);
   return ContextAPINoScriptWrapper_NoRecord([&](Js::ScriptContext* scriptContext) -> JsErrorCode {
        Js::RecyclableObject* object = Js::JavascriptOperators::TryFromVar<Js::RecyclableObject>(instance);
        if (!object)
        {
            return JsErrorInvalidArgument;
        }

        // Right now we know that we support these many. Lets find out if
        // there are more.
        Assert(Js::TypedArrayBase::Is(object->GetTypeId()) ||
               object->GetTypeId() == Js::TypeIds_ArrayBuffer ||
               object->GetTypeId() == Js::TypeIds_DataView ||
               object->GetTypeId() == Js::TypeIds_SharedArrayBuffer);

        if (!object->SetInternalProperty(Js::InternalPropertyIds::EmbedderData, embedderData, Js::PropertyOperationFlags::PropertyOperation_None, nullptr))
        {
           return JsErrorInvalidArgument;
        }

        return JsNoError;
    });
}

CHAKRA_API
JsExternalizeArrayBuffer(
    _In_ JsValueRef arrayBufferVar)
{
    VALIDATE_JSREF(arrayBufferVar);
    return ContextAPINoScriptWrapper_NoRecord([&](Js::ScriptContext *scriptContext) -> JsErrorCode {

        Js::ArrayBuffer* arrayBuffer = Js::JavascriptOperators::TryFromVar<Js::ArrayBuffer>(arrayBufferVar);
        if (!arrayBuffer || arrayBuffer->IsImmutable())
        {
            return JsErrorInvalidArgument;
        }

        arrayBuffer->Externalize();

        return JsNoError;
    });
}

CHAKRA_API
JsHasOwnItem(_In_ JsValueRef object,
    _In_ uint32_t index,
    _Out_ bool* hasOwnItem)
{
  return ContextAPIWrapper<true>(
      [&](Js::ScriptContext* scriptContext,
          TTDRecorder& _actionEntryPopper) -> JsErrorCode {

        VALIDATE_INCOMING_OBJECT(object, scriptContext);
        PARAM_NOT_NULL(hasOwnItem);

        *hasOwnItem = !!Js::JavascriptOperators::HasOwnItem(
            Js::VarTo<Js::RecyclableObject>(object), index);

        return JsNoError;
      });
}

CHAKRA_API
JsIsDetachedArrayBuffer(
    _In_ JsValueRef arrayBuffer,
    _Out_ bool *isDetached)
{
    VALIDATE_JSREF(arrayBuffer);
    PARAM_NOT_NULL(isDetached);
    *isDetached = false;
    return ContextAPINoScriptWrapper_NoRecord([&](Js::ScriptContext *scriptContext) -> JsErrorCode {
        if (!Js::VarIs<Js::ArrayBuffer>(arrayBuffer))
        {
            return JsErrorInvalidArgument;
        }
        *isDetached = Js::VarTo<Js::ArrayBuffer>(arrayBuffer)->IsDetached();
        return JsNoError;
    });
}

CHAKRA_API
JsCreateImmutableArrayBuffer(
    _In_ unsigned int byteLength,
    _Out_ JsValueRef *result)
{
    PARAM_NOT_NULL(result);
    *result = JS_INVALID_REFERENCE;
    Js::ScriptContext* activeShadowRealmContext = GetActiveShadowRealmHostContext();
    return ContextAPIWrapper_NoRecord<JSRT_MAYBE_TRUE>([&](Js::ScriptContext *scriptContext) -> JsErrorCode {
        Js::ScriptContext* targetScriptContext = scriptContext;
        if (activeShadowRealmContext != nullptr &&
            activeShadowRealmContext->GetThreadContext() == scriptContext->GetThreadContext())
        {
            targetScriptContext = activeShadowRealmContext;
        }
        Js::ArrayBuffer* buffer = targetScriptContext->GetLibrary()->CreateArrayBuffer(byteLength);
        buffer->SetImmutable();
        *result = buffer;
        return JsNoError;
    });
}

CHAKRA_API
JsDetachArrayBuffer(
    _In_ JsValueRef arrayBuffer)
{
    VALIDATE_JSREF(arrayBuffer);
    return ContextAPINoScriptWrapper_NoRecord([&](Js::ScriptContext *scriptContext) -> JsErrorCode {

        if (!Js::VarIs<Js::ArrayBuffer>(arrayBuffer))
        {
            return JsErrorInvalidArgument;
        }

        Js::ArrayBuffer* arrayBufferObject = Js::VarTo<Js::ArrayBuffer>(arrayBuffer);
        if (arrayBufferObject->IsImmutable() ||
            arrayBufferObject->IsDetached() ||
            arrayBufferObject->IsWebAssemblyArrayBuffer())
        {
            return JsErrorInvalidArgument;
        }

        arrayBufferObject->DetachAndRelease();
        return JsNoError;
    });
}

namespace
{
    struct ExternalSharedArrayBufferFinalizeState
    {
        JsFinalizeCallback callback;
        void* callbackState;
    };

    void CHAKRA_CALLBACK InvokeExternalSharedArrayBufferFinalize(void* state)
    {
        ExternalSharedArrayBufferFinalizeState* wrapper =
            static_cast<ExternalSharedArrayBufferFinalizeState*>(state);
        JsFinalizeCallback callback = wrapper->callback;
        void* callbackState = wrapper->callbackState;
        delete wrapper;
        JsrtInvokeFinalizeCallback(callback, callbackState);
    }
}

CHAKRA_API JsCreateExternalSharedArrayBuffer(
    _Pre_maybenull_ _Pre_writable_byte_size_(byteLength) void *data,
    _In_ unsigned int byteLength,
    _In_opt_ JsFinalizeCallback finalizeCallback,
    _In_opt_ void *callbackState,
    _Out_ JsValueRef *result)
{
    return ContextAPIWrapper<JSRT_MAYBE_TRUE>([&](Js::ScriptContext *scriptContext, TTDRecorder& _actionEntryPopper) -> JsErrorCode {
        PARAM_NOT_NULL(result);

        if (data == nullptr && byteLength > 0)
        {
            return JsErrorInvalidArgument;
        }
        if (byteLength > Js::SharedArrayBuffer::MaxSharedArrayBufferLength)
        {
            return JsErrorInvalidArgument;
        }

        Js::JavascriptLibrary* library = scriptContext->GetLibrary();
        if (!scriptContext->GetConfig()->IsESSharedArrayBufferEnabled() ||
            library->GetSharedArrayBufferConstructor() == nullptr)
        {
            return JsErrorInvalidArgument;
        }

        Js::SharedContents* contents = HeapNewNoThrow(
            Js::SharedContents,
            reinterpret_cast<BYTE*>(data),
            byteLength,
            byteLength);
        if (contents == nullptr)
        {
            Js::Throw::OutOfMemory();
        }
        contents->isExternal = true;
        ExternalSharedArrayBufferFinalizeState* finalizeState = nullptr;
        if (finalizeCallback != nullptr)
        {
            finalizeState = new (std::nothrow) ExternalSharedArrayBufferFinalizeState{ finalizeCallback, callbackState };
            if (finalizeState == nullptr)
            {
                contents->ReleaseAndDeleteIfZero();
                Js::Throw::OutOfMemory();
            }
            contents->externalFinalizeCallback = &InvokeExternalSharedArrayBufferFinalize;
            contents->externalFinalizeState = finalizeState;
        }
        else
        {
            contents->externalFinalizeCallback = nullptr;
            contents->externalFinalizeState = callbackState;
        }

        struct RollbackSharedContents
        {
            Js::SharedContents* contents;
            bool committed = false;
            ~RollbackSharedContents()
            {
                if (!committed && contents != nullptr)
                {
                    if (contents->externalFinalizeCallback == &InvokeExternalSharedArrayBufferFinalize)
                    {
                        delete static_cast<ExternalSharedArrayBufferFinalizeState*>(contents->externalFinalizeState);
                    }
                    contents->externalFinalizeCallback = nullptr;
                    contents->externalFinalizeState = nullptr;
                    contents->ReleaseAndDeleteIfZero();
                }
            }
        } rollback{ contents };

        // CreateSharedArrayBuffer(contents) calls contents->AddRef() (refCount 1 -> 2),
        // so release the initial constructor ref once published.
        *result = library->CreateSharedArrayBuffer(contents);
        rollback.committed = true;
        contents->Release();

        PERFORM_JSRT_TTD_RECORD_ACTION_RESULT(scriptContext, result);

        JS_ETW(EventWriteJSCRIPT_RECYCLER_ALLOCATE_OBJECT(*result));
        return JsNoError;
    });
}

CHAKRA_API JsCreateSharedArrayBufferWithSharedContent(_In_ JsSharedArrayBufferContentHandle sharedContents, _Out_ JsValueRef *result)
{
    if (sharedContents == nullptr)
    {
        return JsErrorInvalidArgument;
    }

    return ContextAPIWrapper<JSRT_MAYBE_TRUE>([&](Js::ScriptContext *scriptContext, TTDRecorder& _actionEntryPopper) -> JsErrorCode {

        PARAM_NOT_NULL(result);

        Js::JavascriptLibrary* library = scriptContext->GetLibrary();
        *result = library->CreateSharedArrayBuffer((Js::SharedContents*)sharedContents);

        // A wrapper created from a foreign content handle means the buffer
        // (and its waiter lists) are now shared across runtimes; waiters
        // registered through this wrapper may be notified from another
        // ThreadContext (Atomics.waitAsync monitor scheduling, S6e).
        ((Js::SharedContents*)sharedContents)->MarkCrossRuntime();

        PERFORM_JSRT_TTD_RECORD_ACTION_RESULT(scriptContext, result);

        JS_ETW(EventWriteJSCRIPT_RECYCLER_ALLOCATE_OBJECT(*result));
        return JsNoError;
    });
}

CHAKRA_API JsGetSharedArrayBufferContent(_In_ JsValueRef sharedArrayBuffer, _Out_ JsSharedArrayBufferContentHandle *sharedContents)
{
    return ContextAPIWrapper<JSRT_MAYBE_TRUE>([&](Js::ScriptContext *scriptContext, TTDRecorder& _actionEntryPopper) -> JsErrorCode {

        PARAM_NOT_NULL(sharedContents);

        if (!Js::VarIs<Js::SharedArrayBuffer>(sharedArrayBuffer))
        {
            return JsErrorInvalidArgument;
        }

        Js::SharedContents**& content = (Js::SharedContents**&)sharedContents;
        *content = Js::VarTo<Js::SharedArrayBuffer>(sharedArrayBuffer)->GetSharedContents();

        if (*content == nullptr)
        {
            return JsErrorFatal;
        }

        (*content)->AddRef();

        // Extracting a content handle is the act of sharing this buffer with
        // another runtime: mark it so waiters registered on any wrapper see
        // cross-runtime notification semantics (S6e). On the FIRST
        // extraction, retroactively monitor this wrapper's pre-share async
        // waiters -- they registered while the buffer was single-runtime and
        // would otherwise stay deaf to foreign notifies (the extraction runs
        // before any child wrapper exists, so this thread is their
        // registrant).
        if (!(*content)->MarkCrossRuntime())
        {
            Js::VarTo<Js::SharedArrayBuffer>(sharedArrayBuffer)->MonitorPendingAsyncWaiters();
        }

        return JsNoError;
    });
}

// Ownership record (doc/memory-management.md section 3):
// Resource: JsSharedArrayBufferContentHandle -> Js::SharedContents* (native C++ heap,
//   HeapNew in SharedArrayBuffer::Init, untraced by Recycler).
// Physical allocation: SharedContents struct (HeapAllocator) + backing buffer
//   (VirtualAlloc when isVirtualAllocated, else HeapNewNoThrowArray(allocatedByteLength)).
// Logical length: atomic bufferLength (separate from physical allocatedByteLength).
// Owner / transfer: intrusive atomic refCount shared by all runtime SharedArrayBuffer
//   wrappers and host/SCA content handles (JsGetSharedArrayBufferContent / SCA AddRef).
// Thread/context contract: safe to call on ANY thread with NO active JsContextRef
//   (no ContextAPIWrapper or ThreadContext TLS access). Uses atomic refCount decrement
//   and context-free backing release when refCount reaches 0 so worker queues can drop
//   undelivered SAB handles on non-JS threads or after runtime teardown without leaking.
CHAKRA_API JsReleaseSharedArrayBufferContentHandle(_In_ JsSharedArrayBufferContentHandle sharedContents)
{
    if (sharedContents == nullptr)
    {
        return JsErrorInvalidArgument;
    }

    static_cast<Js::SharedContents*>(sharedContents)->ReleaseAndDeleteIfZero();
    return JsNoError;
}

CHAKRA_API JsCreateCustomExternalObject(
    _In_opt_ void *data,
    _In_opt_ size_t inlineSlotSize,
    _In_opt_ JsTraceCallback traceCallback,
    _In_opt_ JsFinalizeCallback finalizeCallback,
    _Inout_opt_ JsGetterSetterInterceptor ** getterSetterInterceptor,
    _In_opt_ JsValueRef prototype,
    _Out_ JsValueRef * object)
{
    return ContextAPINoScriptWrapper([&](Js::ScriptContext *scriptContext, TTDRecorder& _actionEntryPopper) -> JsErrorCode {
        PERFORM_JSRT_TTD_RECORD_ACTION(scriptContext, RecordJsRTAllocateExternalObject, prototype);

        PARAM_NOT_NULL(object);

        Js::RecyclableObject * prototypeObject = nullptr;
        if (prototype != JS_INVALID_REFERENCE)
        {
            VALIDATE_INCOMING_OBJECT_OR_NULL(prototype, scriptContext);
            prototypeObject = Js::VarTo<Js::RecyclableObject>(prototype);
        }
        if (inlineSlotSize > UINT32_MAX)
        {
            return JsErrorInvalidArgument;
        }

        Js::JsGetterSetterInterceptor * interceptor = nullptr;
        *object = Js::CustomExternalWrapperObject::Create(data, (uint)inlineSlotSize, traceCallback, finalizeCallback, &interceptor, prototypeObject, scriptContext);
        Assert(interceptor);
        if (getterSetterInterceptor != nullptr)
        {
            *getterSetterInterceptor = reinterpret_cast<JsGetterSetterInterceptor*>(interceptor);
        }

        PERFORM_JSRT_TTD_RECORD_ACTION_RESULT(scriptContext, object);

        return JsNoError;
    });
}

CHAKRA_API JsCreateTracedExternalObject(
    _In_opt_ void *data,
    _In_opt_ size_t inlineSlotSize,
    _In_opt_ JsTraceCallback traceCallback,
    _In_opt_ JsFinalizeCallback finalizeCallback,
    _In_opt_ JsValueRef prototype,
    _Out_ JsValueRef *object)
{
    return ContextAPINoScriptWrapper([&](Js::ScriptContext *scriptContext, TTDRecorder& _actionEntryPopper) -> JsErrorCode {
        PERFORM_JSRT_TTD_RECORD_ACTION(scriptContext, RecordJsRTAllocateExternalObject, prototype);

        PARAM_NOT_NULL(object);

        Js::RecyclableObject * prototypeObject = nullptr;
        if (prototype != JS_INVALID_REFERENCE)
        {
            VALIDATE_INCOMING_OBJECT_OR_NULL(prototype, scriptContext);
            prototypeObject = Js::VarTo<Js::RecyclableObject>(prototype);
        }
        if (inlineSlotSize > UINT32_MAX)
        {
            return JsErrorInvalidArgument;
        }
        *object = JsrtExternalObject::Create(data, (uint)inlineSlotSize, traceCallback, finalizeCallback, prototypeObject, scriptContext, nullptr);

        PERFORM_JSRT_TTD_RECORD_ACTION_RESULT(scriptContext, object);

        return JsNoError;
    });
}

CHAKRA_API JsPrivateHasProperty(
    _In_ JsValueRef object,
    _In_ JsValueRef key,
    _Out_ bool *hasProperty)
{
    return ContextAPIWrapper<JSRT_MAYBE_TRUE>([&](Js::ScriptContext *scriptContext, TTDRecorder& _actionEntryPopper) -> JsErrorCode {
        PERFORM_JSRT_TTD_RECORD_ACTION_NOT_IMPLEMENTED(scriptContext);

        VALIDATE_INCOMING_OBJECT(object, scriptContext);
        VALIDATE_INCOMING_REFERENCE(key, scriptContext);
        PARAM_NOT_NULL(hasProperty);
        *hasProperty = false;

        Js::DynamicObject* dynObj = Js::VarTo<Js::DynamicObject>(object);
        if (!dynObj->HasObjectArray())
        {
            return JsNoError;
        }
        *hasProperty = Js::JavascriptOperators::OP_HasItem(dynObj->GetObjectArray(), key, scriptContext) != 0;

        return JsNoError;
    });
}

CHAKRA_API JsPrivateGetProperty(
    _In_ JsValueRef object,
    _In_ JsValueRef key,
    _Out_ JsValueRef *value)
{
    return ContextAPIWrapper<JSRT_MAYBE_TRUE>([&](Js::ScriptContext *scriptContext, TTDRecorder& _actionEntryPopper) -> JsErrorCode {
        PERFORM_JSRT_TTD_RECORD_ACTION(scriptContext, RecordJsRTGetIndex, key, object);

        VALIDATE_INCOMING_OBJECT(object, scriptContext);
        VALIDATE_INCOMING_REFERENCE(key, scriptContext);
        PARAM_NOT_NULL(value);
        *value = nullptr;
        Js::DynamicObject* dynObj = Js::VarTo<Js::DynamicObject>(object);

        if (!dynObj->HasObjectArray())
        {
            *value = scriptContext->GetLibrary()->GetUndefined();
            PERFORM_JSRT_TTD_RECORD_ACTION_RESULT(scriptContext, value);
            return JsNoError;
        }
        *value = (JsValueRef)Js::JavascriptOperators::OP_GetElementI(dynObj->GetObjectArray(), key, scriptContext);

        PERFORM_JSRT_TTD_RECORD_ACTION_RESULT(scriptContext, value);

        return JsNoError;
    });
}

CHAKRA_API JsPrivateSetProperty(
    _In_ JsValueRef object,
    _In_ JsValueRef key,
    _In_ JsValueRef value)
{
    return ContextAPIWrapper<JSRT_MAYBE_TRUE>([&](Js::ScriptContext *scriptContext, TTDRecorder& _actionEntryPopper) -> JsErrorCode {
        PERFORM_JSRT_TTD_RECORD_ACTION(scriptContext, RecordJsRTSetIndex, object, key, value);

        VALIDATE_INCOMING_OBJECT(object, scriptContext);
        VALIDATE_INCOMING_REFERENCE(key, scriptContext);
        VALIDATE_INCOMING_REFERENCE(value, scriptContext);

        Js::DynamicObject* dynObj = Js::VarTo<Js::DynamicObject>(object);

        if (!dynObj->HasObjectArray())
        {
            Js::ArrayObject* objArray = scriptContext->GetLibrary()->CreateArray();
            dynObj->SetObjectArray(objArray);
        }
        Js::JavascriptOperators::OP_SetElementI(dynObj->GetObjectArray(), key, value, scriptContext);

        return JsNoError;
    });
}

CHAKRA_API JsPrivateDeleteProperty(
    _In_ JsValueRef object,
    _In_ JsValueRef key,
    _Out_ JsValueRef *result)
{
    return ContextAPIWrapper<JSRT_MAYBE_TRUE>([&](Js::ScriptContext *scriptContext, TTDRecorder& _actionEntryPopper) -> JsErrorCode {
        PERFORM_JSRT_TTD_RECORD_ACTION_NOT_IMPLEMENTED(scriptContext);

        VALIDATE_INCOMING_OBJECT(object, scriptContext);
        VALIDATE_INCOMING_REFERENCE(key, scriptContext);

        Js::DynamicObject* dynObj = Js::VarTo<Js::DynamicObject>(object);
        if (!dynObj->HasObjectArray())
        {
            *result = scriptContext->GetLibrary()->GetFalse();
            return JsNoError;
        }
        *result = Js::JavascriptOperators::OP_DeleteElementI(dynObj->GetObjectArray(), key, scriptContext);

        return JsNoError;
    });
}

CHAKRA_API JsCloneObject(_In_ JsValueRef source, _Out_ JsValueRef* newObject)
{
    VALIDATE_JSREF(source);

    return ContextAPINoScriptWrapper([&](Js::ScriptContext* scriptContext, TTDRecorder& _actionEntryPopper) -> JsErrorCode {

        while (Js::VarIs<Js::JavascriptProxy>(source))
        {
            source = Js::UnsafeVarTo<Js::JavascriptProxy>(source)->GetTarget();
        }

        // We can currently only clone certain types of dynamic objects
        // TODO: support other object types
        if (Js::DynamicObject::IsBaseDynamicObject(source) ||
            Js::VarIs<JsrtExternalObject>(source) ||
            Js::VarIs<Js::CustomExternalWrapperObject>(source))
        {
            Js::DynamicObject* objSource = Js::UnsafeVarTo<Js::DynamicObject>(source);
            *newObject = objSource->Copy(true);
            return JsNoError;
        }

        return JsErrorInvalidArgument;
    });
}

template <class SrcChar, class DstChar>
static void CastCopy(const SrcChar* src, DstChar* dst, size_t count)
{
    const SrcChar* end = src + count;
    while (src < end)
    {
        *dst++ = static_cast<DstChar>(*src++);
    }
}

CHAKRA_API JsCreateString(
    _In_ const char *content,
    _In_ size_t length,
    _Out_ JsValueRef *value)
{
    PARAM_NOT_NULL(content);
    PARAM_NOT_NULL(value);
    *value = JS_INVALID_REFERENCE;

    if (length == static_cast<size_t>(-1))
    {
        length = strlen(content);
    }

    if (length > MaxCharCount)
    {
        return JsErrorOutOfMemory;
    }

    return ContextAPINoScriptWrapper([&](Js::ScriptContext *scriptContext, TTDRecorder& _actionEntryPopper) -> JsErrorCode {

        Js::JavascriptString *stringValue = Js::LiteralStringWithPropertyStringPtr::
            NewFromCString(content, (CharCount)length, scriptContext->GetLibrary());

        PERFORM_JSRT_TTD_RECORD_ACTION(scriptContext, RecordJsRTCreateString, stringValue->GetSz(), stringValue->GetLength());

        *value = stringValue;

        PERFORM_JSRT_TTD_RECORD_ACTION_RESULT(scriptContext, value);

        return JsNoError;
    });
}

CHAKRA_API JsCreateStringUtf16(
    _In_ const uint16_t *content,
    _In_ size_t length,
    _Out_ JsValueRef *value)
{
    PARAM_NOT_NULL(content);
    PARAM_NOT_NULL(value);
    *value = JS_INVALID_REFERENCE;

    if (length == static_cast<size_t>(-1))
    {
        length = wcslen((const char16 *)content);
    }

    if (length > static_cast<CharCount>(-1))
    {
        return JsErrorOutOfMemory;
    }

    return ContextAPINoScriptWrapper([&](Js::ScriptContext *scriptContext, TTDRecorder& _actionEntryPopper) -> JsErrorCode {

        Js::JavascriptString *stringValue = Js::LiteralStringWithPropertyStringPtr::
            NewFromWideString((const char16 *)content, (CharCount)length, scriptContext->GetLibrary());

        PERFORM_JSRT_TTD_RECORD_ACTION(scriptContext, RecordJsRTCreateString, stringValue->GetSz(), stringValue->GetLength());

        *value = stringValue;

        PERFORM_JSRT_TTD_RECORD_ACTION_RESULT(scriptContext, value);

        return JsNoError;
    });
}


CHAKRA_API JsCreatePropertyString(
    _In_z_ const char *name,
    _In_ size_t length,
    _Out_ JsValueRef *propertyString)
{
    return ContextAPINoScriptWrapper([&](Js::ScriptContext *scriptContext, TTDRecorder& _actionEntryPopper) -> JsErrorCode {
        PERFORM_JSRT_TTD_RECORD_ACTION_NOT_IMPLEMENTED(scriptContext);
        Js::PropertyRecord* propertyRecord;
        JsErrorCode errorCode = JsCreatePropertyId(name, length, (JsPropertyIdRef *)&propertyRecord);

        if (errorCode != JsNoError)
        {
            return errorCode;
        }

        *propertyString = scriptContext->GetPropertyString(propertyRecord);
        return JsNoError;
    });
}

CHAKRA_API JsCreatePromise(_Out_ JsValueRef *promise, _Out_ JsValueRef *resolve, _Out_ JsValueRef *reject)
{
    return ContextAPIWrapper<JSRT_MAYBE_TRUE>([&](Js::ScriptContext *scriptContext, TTDRecorder& _actionEntryPopper) -> JsErrorCode {
        PERFORM_JSRT_TTD_RECORD_ACTION_NOT_IMPLEMENTED(scriptContext);

        PARAM_NOT_NULL(promise);
        PARAM_NOT_NULL(resolve);
        PARAM_NOT_NULL(reject);

        *promise = nullptr;
        *resolve = nullptr;
        *reject = nullptr;

        Js::JavascriptPromiseResolveOrRejectFunction *jsResolve = nullptr;
        Js::JavascriptPromiseResolveOrRejectFunction *jsReject = nullptr;
        Js::JavascriptPromise *jsPromise = scriptContext->GetLibrary()->CreatePromise();
        Js::JavascriptPromise::InitializePromise(jsPromise, &jsResolve, &jsReject, scriptContext);

        *promise = (JsValueRef)jsPromise;
        *resolve = (JsValueRef)jsResolve;
        *reject = (JsValueRef)jsReject;

        return JsNoError;
    });
}

CHAKRA_API JsGetPromiseState(_In_ JsValueRef promise, _Out_ JsPromiseState *state)
{
    return ContextAPIWrapper<JSRT_MAYBE_TRUE>([&](Js::ScriptContext *scriptContext, TTDRecorder& _actionEntryPopper) -> JsErrorCode {
        PERFORM_JSRT_TTD_RECORD_ACTION_NOT_IMPLEMENTED(scriptContext);

        VALIDATE_INCOMING_REFERENCE(promise, scriptContext);
        PARAM_NOT_NULL(state);

        *state = JsPromiseStatePending;

        if (!Js::VarIs<Js::JavascriptPromise>(promise))
        {
            return JsErrorInvalidArgument;
        }

        Js::JavascriptPromise *jsPromise = Js::VarTo<Js::JavascriptPromise>(promise);
        Js::JavascriptPromise::PromiseStatus status = jsPromise->GetStatus();

        switch (status)
        {
        case Js::JavascriptPromise::PromiseStatus::PromiseStatusCode_HasRejection:
            *state = JsPromiseStateRejected;
            break;

        case Js::JavascriptPromise::PromiseStatus::PromiseStatusCode_HasResolution:
            *state = JsPromiseStateFulfilled;
            break;
        }

        return JsNoError;
    });
}

CHAKRA_API JsGetPromiseResult(_In_ JsValueRef promise, _Out_ JsValueRef *result)
{
    return ContextAPIWrapper<JSRT_MAYBE_TRUE>([&](Js::ScriptContext *scriptContext, TTDRecorder& _actionEntryPopper) -> JsErrorCode {
        PERFORM_JSRT_TTD_RECORD_ACTION_NOT_IMPLEMENTED(scriptContext);

        VALIDATE_INCOMING_REFERENCE(promise, scriptContext);
        PARAM_NOT_NULL(result);

        *result = JS_INVALID_REFERENCE;

        if (!Js::VarIs<Js::JavascriptPromise>(promise))
        {
            return JsErrorInvalidArgument;
        }

        Js::JavascriptPromise *jsPromise = Js::VarTo<Js::JavascriptPromise>(promise);
        Js::Var jsResult = jsPromise->GetResult();

        if (jsResult == nullptr)
        {
            return JsErrorPromisePending;
        }

        *result = (JsValueRef)jsResult;
        return JsNoError;
    });
}

CHAKRA_API JsCreateWeakReference(
    _In_ JsValueRef value,
    _Out_ JsWeakRef* weakRef)
{
    VALIDATE_JSREF(value);
    PARAM_NOT_NULL(weakRef);
    *weakRef = nullptr;

    if (Js::TaggedNumber::Is(value))
    {
        return JsNoWeakRefRequired;
    }

    return GlobalAPIWrapper_NoRecord([&]() -> JsErrorCode {
        ThreadContext* threadContext = ThreadContext::GetContextForCurrentThread();
        if (threadContext == nullptr)
        {
            return JsErrorNoCurrentContext;
        }

        Recycler* recycler = threadContext->GetRecycler();
        if (recycler->IsInObjectBeforeCollectCallback())
        {
            return JsErrorInObjectBeforeCollectCallback;
        }

        RecyclerHeapObjectInfo dummyObjectInfo;
        if (!recycler->FindHeapObject(value, Memory::FindHeapObjectFlags::FindHeapObjectFlags_NoFlags, dummyObjectInfo))
        {
            // value is not recyler-allocated
            return JsErrorInvalidArgument;
        }

        recycler->FindOrCreateWeakReferenceHandle<char>(
            reinterpret_cast<char*>(value),
            reinterpret_cast<Memory::RecyclerWeakReference<char>**>(weakRef));
        return JsNoError;
    });
}

CHAKRA_API JsGetWeakReferenceValue(
    _In_ JsWeakRef weakRef,
    _Out_ JsValueRef* value)
{
    VALIDATE_JSREF(weakRef);
    PARAM_NOT_NULL(value);
    *value = JS_INVALID_REFERENCE;

    return GlobalAPIWrapper_NoRecord([&]() -> JsErrorCode {
        Memory::RecyclerWeakReference<char>* recyclerWeakReference =
            reinterpret_cast<Memory::RecyclerWeakReference<char>*>(weakRef);
        *value = reinterpret_cast<JsValueRef>(recyclerWeakReference->Get());
        return JsNoError;
    });
}

CHAKRA_API JsGetAndClearExceptionWithMetadata(_Out_ JsValueRef *metadata)
{
    PARAM_NOT_NULL(metadata);
    *metadata = nullptr;

    JsrtContext *currentContext = JsrtContext::GetCurrent();

    if (currentContext == nullptr)
    {
        return JsErrorNoCurrentContext;
    }

    Js::ScriptContext *scriptContext = currentContext->GetScriptContext();
    Assert(scriptContext != nullptr);

    if (scriptContext->GetRecycler() && scriptContext->GetRecycler()->IsHeapEnumInProgress())
    {
        return JsErrorHeapEnumInProgress;
    }
    else if (scriptContext->GetThreadContext()->IsInThreadServiceCallback())
    {
        return JsErrorInThreadServiceCallback;
    }

    ThreadContext* threadContext = scriptContext->GetThreadContext();
    bool isDisabled = threadContext->IsExecutionDisabled();
    Js::JavascriptExceptionObject *pendingException = threadContext->GetRecordedException();

    auto populateDefaultMetadataNoScript = [&](Js::Var exceptionVar) -> JsErrorCode {
        HRESULT metaHr = S_OK;
        BEGIN_TRANSLATE_OOM_TO_HRESULT
            Js::JavascriptLibrary* library = scriptContext->GetLibrary();
            Js::DynamicObject* exceptionMetadata = Js::VarTo<Js::DynamicObject>(
                Js::JavascriptExceptionMetadata::CreateMetadataVar(scriptContext));
            Js::Var nanVar = library->GetNaN();
            Js::Var undefStr = library->CreateStringFromCppLiteral(_u("undefined"));
            exceptionMetadata->SetProperty(Js::PropertyIds::exception, exceptionVar, Js::PropertyOperation_None, nullptr);
            exceptionMetadata->SetProperty(Js::PropertyIds::line, nanVar, Js::PropertyOperation_None, nullptr);
            exceptionMetadata->SetProperty(Js::PropertyIds::column, nanVar, Js::PropertyOperation_None, nullptr);
            exceptionMetadata->SetProperty(Js::PropertyIds::length, nanVar, Js::PropertyOperation_None, nullptr);
            exceptionMetadata->SetProperty(Js::PropertyIds::source, undefStr, Js::PropertyOperation_None, nullptr);
            exceptionMetadata->SetProperty(Js::PropertyIds::url, undefStr, Js::PropertyOperation_None, nullptr);
            *metadata = exceptionMetadata;
        END_TRANSLATE_OOM_TO_HRESULT(metaHr)
        if (metaHr == E_OUTOFMEMORY || *metadata == nullptr)
        {
            return JsErrorOutOfMemory;
        }
        return JsNoError;
    };

    if (isDisabled && (pendingException == nullptr || pendingException == threadContext->GetPendingTerminatedErrorObject()))
    {
        // Per ChakraCore.h: while runtime execution is disabled, return metadata
        // with a termination exception without clearing the disabled termination
        // state (which is cleared by JsEnableRuntimeExecution). Avoid
        // ContextAPIWrapper / PROBE_STACK so disabled stackLimit cannot abort.
        HRESULT termHr = S_OK;
        Js::Var terminatedErrorVar = nullptr;
        BEGIN_TRANSLATE_OOM_TO_HRESULT
            Js::JavascriptError* terminatedError = scriptContext->GetLibrary()->CreateError();
            Js::JavascriptError::SetErrorMessageProperties(terminatedError, E_FAIL, _u("Script execution was terminated"), scriptContext);
            terminatedErrorVar = terminatedError;
        END_TRANSLATE_OOM_TO_HRESULT(termHr)
        if (termHr == E_OUTOFMEMORY || terminatedErrorVar == nullptr)
        {
            return JsErrorOutOfMemory;
        }
        return populateDefaultMetadataNoScript(terminatedErrorVar);
    }

    HRESULT hr = S_OK;
    Js::JavascriptExceptionObject *recordedException = nullptr;

    BEGIN_TRANSLATE_OOM_TO_HRESULT
        if (scriptContext->HasRecordedException())
        {
            recordedException = scriptContext->GetAndClearRecordedException();
        }
    END_TRANSLATE_OOM_TO_HRESULT(hr)

        if (hr == E_OUTOFMEMORY)
        {
            recordedException = threadContext->GetRecordedException();
        }
    if (recordedException == nullptr)
    {
        return JsErrorInvalidArgument;
    }

    Js::Var exception = recordedException->GetThrownObject(nullptr);

    if (exception == nullptr && recordedException == threadContext->GetPendingTerminatedErrorObject())
    {
        HRESULT termHr = S_OK;
        BEGIN_TRANSLATE_OOM_TO_HRESULT
            Js::JavascriptError* terminatedError = scriptContext->GetLibrary()->CreateError();
            Js::JavascriptError::SetErrorMessageProperties(terminatedError, E_FAIL, _u("Script execution was terminated"), scriptContext);
            exception = terminatedError;
        END_TRANSLATE_OOM_TO_HRESULT(termHr)
        if (termHr == E_OUTOFMEMORY || exception == nullptr)
        {
            return JsErrorOutOfMemory;
        }
    }

    if (exception == nullptr)
    {
        // TODO: How does this early bailout impact TTD?
        return JsErrorInvalidArgument;
    }

    if (isDisabled)
    {
        // Execution is disabled after a regular exception was recorded; build
        // metadata without entering script / PROBE_STACK.
        Js::FunctionBody *functionBody = recordedException->GetFunctionBody();
        if (functionBody == nullptr)
        {
            return populateDefaultMetadataNoScript(exception);
        }
        HRESULT metaHr = S_OK;
        bool populated = false;
        Js::Var exceptionMetadata = nullptr;
        BEGIN_TRANSLATE_OOM_TO_HRESULT
            exceptionMetadata = Js::JavascriptExceptionMetadata::CreateMetadataVar(scriptContext);
            Js::VarTo<Js::DynamicObject>(exceptionMetadata)->SetProperty(
                Js::PropertyIds::exception, exception, Js::PropertyOperation_None, nullptr);
            populated = Js::JavascriptExceptionMetadata::PopulateMetadataFromException(
                exceptionMetadata, recordedException, scriptContext);
        END_TRANSLATE_OOM_TO_HRESULT(metaHr)
        if (metaHr == E_OUTOFMEMORY)
        {
            return JsErrorOutOfMemory;
        }
        if (!populated)
        {
            return JsErrorInvalidArgument;
        }
        *metadata = exceptionMetadata;
        return JsNoError;
    }

    return ContextAPIWrapper<false>([&](Js::ScriptContext* scriptContext, TTDRecorder& _actionEntryPopper) -> JsErrorCode {
        Js::Var exceptionMetadata = Js::JavascriptExceptionMetadata::CreateMetadataVar(scriptContext);
        Js::JavascriptOperators::OP_SetProperty(exceptionMetadata, Js::PropertyIds::exception, exception, scriptContext);

        Js::FunctionBody *functionBody = recordedException->GetFunctionBody();
        if (functionBody == nullptr)
        {
            // This is probably a parse error. We can get the error location metadata from the thrown object.
            Js::JavascriptExceptionMetadata::PopulateMetadataFromCompileException(exceptionMetadata, exception, scriptContext);
        }
        else
        {
            if (!Js::JavascriptExceptionMetadata::PopulateMetadataFromException(exceptionMetadata, recordedException, scriptContext))
            {
                return JsErrorInvalidArgument;
            }
        }

        *metadata = exceptionMetadata;

#if ENABLE_TTD
        if (hr != E_OUTOFMEMORY)
        {
            PERFORM_JSRT_TTD_RECORD_ACTION(scriptContext, RecordJsRTGetAndClearExceptionWithMetadata);
            PERFORM_JSRT_TTD_RECORD_ACTION_RESULT(scriptContext, metadata);
        }
#endif


        return JsNoError;
    });
}

CHAKRA_API JsGetDataViewInfo(
    _In_ JsValueRef dataView,
    _Out_opt_ JsValueRef *arrayBuffer,
    _Out_opt_ unsigned int *byteOffset,
    _Out_opt_ unsigned int *byteLength)
{
    VALIDATE_JSREF(dataView);

    BEGIN_JSRT_NO_EXCEPTION
    {
        if (!Js::VarIs<Js::DataView>(dataView))
        {
            RETURN_NO_EXCEPTION(JsErrorInvalidArgument);
        }

    Js::DataView* dv = Js::VarTo<Js::DataView>(dataView);
    if (arrayBuffer != nullptr) {
        *arrayBuffer = dv->GetArrayBuffer();
    }

    if (byteOffset != nullptr) {
        *byteOffset = dv->GetByteOffset();
    }

    if (byteLength != nullptr) {
        *byteLength = dv->GetLength();
    }
    }

#if ENABLE_TTD
    Js::ScriptContext* scriptContext = Js::VarTo<Js::RecyclableObject>(dataView)->GetScriptContext();
    if (PERFORM_JSRT_TTD_RECORD_ACTION_CHECK(scriptContext) && arrayBuffer != nullptr)
    {
        scriptContext->GetThreadContext()->TTDLog->RecordJsRTGetDataViewInfo(dataView, *arrayBuffer);
    }
#endif

    END_JSRT_NO_EXCEPTION
}

CHAKRA_API JsSetHostPromiseRejectionTracker(_In_ JsHostPromiseRejectionTrackerCallback promiseRejectionTrackerCallback, _In_opt_ void *callbackState)
{
    return ContextAPINoScriptWrapper_NoRecord([&](Js::ScriptContext *scriptContext) -> JsErrorCode {
        scriptContext->GetLibrary()->SetNativeHostPromiseRejectionTrackerCallback((Js::JavascriptLibrary::HostPromiseRejectionTrackerCallback) promiseRejectionTrackerCallback, callbackState);
        return JsNoError;
    },
        /*allowInObjectBeforeCollectCallback*/true);
}

static_assert((int)JsPromiseHookInit == (int)Js::JavascriptLibrary::PromiseHookInit, "JsPromiseHookInit mismatch");
static_assert((int)JsPromiseHookBefore == (int)Js::JavascriptLibrary::PromiseHookBefore, "JsPromiseHookBefore mismatch");
static_assert((int)JsPromiseHookAfter == (int)Js::JavascriptLibrary::PromiseHookAfter, "JsPromiseHookAfter mismatch");
static_assert((int)JsPromiseHookResolve == (int)Js::JavascriptLibrary::PromiseHookResolve, "JsPromiseHookResolve mismatch");

CHAKRA_API JsSetPromiseHook(_In_opt_ JsPromiseHookCallback promiseHook, _In_opt_ void *callbackState)
{
    return ContextAPINoScriptWrapper_NoRecord([&](Js::ScriptContext *scriptContext) -> JsErrorCode {
        scriptContext->GetLibrary()->SetNativeHostPromiseHook((Js::JavascriptLibrary::PromiseHookCallback)promiseHook, callbackState);
        return JsNoError;
    },
        /*allowInObjectBeforeCollectCallback*/true);
}

CHAKRA_API JsGetContinuationPreservedEmbedderData(_Out_ JsValueRef *data)
{
    return ContextAPINoScriptWrapper_NoRecord([&](Js::ScriptContext *scriptContext) -> JsErrorCode {
        PARAM_NOT_NULL(data);
        Js::Var current = scriptContext->GetContinuationPreservedEmbedderData();
        if (current != nullptr && Js::VarIs<Js::RecyclableObject>(current) &&
            Js::CrossSite::NeedMarshalVar(current, scriptContext))
        {
            if (scriptContext->GetRecycler()->IsInObjectBeforeCollectCallback())
            {
                return JsErrorInObjectBeforeCollectCallback;
            }
            current = Js::CrossSite::MarshalVar(scriptContext, current);
        }
        *data = (current != nullptr)
            ? (JsValueRef)current
            : (JsValueRef)scriptContext->GetLibrary()->GetUndefined();
        return JsNoError;
    },
        /*allowInObjectBeforeCollectCallback*/true);
}

CHAKRA_API JsSetContinuationPreservedEmbedderData(_In_opt_ JsValueRef data)
{
    return ContextAPINoScriptWrapper_NoRecord([&](Js::ScriptContext *scriptContext) -> JsErrorCode {
        Js::Var value = nullptr;
        if (data != JS_INVALID_REFERENCE)
        {
            VALIDATE_INCOMING_REFERENCE(data, scriptContext);
            if (!Js::JavascriptOperators::IsUndefined(data))
            {
                value = data;
            }
        }
        scriptContext->SetContinuationPreservedEmbedderData(value);
        return JsNoError;
    });
}

CHAKRA_API JsGetProxyProperties(_In_ JsValueRef object, _Out_ bool* isProxy, _Out_opt_ JsValueRef* target, _Out_opt_ JsValueRef* handler)
{
    return ContextAPINoScriptWrapper_NoRecord([&](Js::ScriptContext * scriptContext) -> JsErrorCode {
        VALIDATE_INCOMING_REFERENCE(object, scriptContext);
        PARAM_NOT_NULL(isProxy);

        if (target != nullptr)
        {
            *target = JS_INVALID_REFERENCE;
        }

        if (handler != nullptr)
        {
            *handler = JS_INVALID_REFERENCE;
        }

        *isProxy = Js::VarIs<Js::JavascriptProxy>(object);

        if (!*isProxy)
        {
            return JsNoError;
        }

        Js::JavascriptProxy* proxy = Js::UnsafeVarTo<Js::JavascriptProxy>(object);
        bool revoked = proxy->IsRevoked();

        if (target != nullptr && !revoked)
        {
            *target = static_cast<JsValueRef>(proxy->GetTarget());
        }

        if (handler != nullptr && !revoked)
        {
            *handler = static_cast<JsValueRef>(proxy->GetHandler());
        }

        return JsNoError;
    },
        /*allowInObjectBeforeCollectCallback*/true);
}

CHAKRA_API JsSetRuntimeBeforeSweepCallback(_In_ JsRuntimeHandle runtimeHandle, _In_opt_ void *callbackState, _In_ JsBeforeSweepCallback beforeSweepCallback)
{
    return GlobalAPIWrapper_NoRecord([&]() -> JsErrorCode {
        VALIDATE_INCOMING_RUNTIME_HANDLE(runtimeHandle);

        JsrtRuntime::FromHandle(runtimeHandle)->SetBeforeSweepCallback(beforeSweepCallback, callbackState);
        return JsNoError;
    });
}

CHAKRA_API
JsSetRuntimeDomWrapperTracingCallbacks(
    _In_ JsRuntimeHandle runtimeHandle,
    _In_ JsRef wrapperTracingState,
    _In_ JsDOMWrapperTracingCallback wrapperTracingCallback,
    _In_ JsDOMWrapperTracingDoneCallback wrapperTracingDoneCallback,
    _In_ JsDOMWrapperTracingEnterFinalPauseCallback enterFinalPauseCallback)
{
    return GlobalAPIWrapper_NoRecord([&]() -> JsErrorCode {
        VALIDATE_INCOMING_RUNTIME_HANDLE(runtimeHandle);

        ThreadContext * threadContext = JsrtRuntime::FromHandle(runtimeHandle)->GetThreadContext();
        ThreadContextScope scope(threadContext);

        if (!scope.IsValid())
        {
            return JsErrorWrongThread;
        }

        Recycler * recycler = threadContext->GetRecycler();
        recycler->SetDOMWrapperTracingCallback(wrapperTracingState, reinterpret_cast<DOMWrapperTracingCallback>(wrapperTracingCallback), reinterpret_cast<DOMWrapperTracingDoneCallback>(wrapperTracingDoneCallback), reinterpret_cast<DOMWrapperTracingEnterFinalPauseCallback>(enterFinalPauseCallback));
        return JsNoError;
    });
}

CHAKRA_API
JsGetArrayForEachFunction(_Out_ JsValueRef * result)
{
    return ContextAPINoScriptWrapper_NoRecord([&](Js::ScriptContext *scriptContext) -> JsErrorCode {
        PARAM_NOT_NULL(result);

        *result = scriptContext->GetLibrary()->EnsureArrayPrototypeForEachFunction();

        return JsNoError;
    },
        /*allowInObjectBeforeCollectCallback*/true);
}

CHAKRA_API
JsGetArrayKeysFunction(_Out_ JsValueRef * result)
{
    return ContextAPINoScriptWrapper_NoRecord([&](Js::ScriptContext *scriptContext) -> JsErrorCode {
        PARAM_NOT_NULL(result);

        *result = scriptContext->GetLibrary()->EnsureArrayPrototypeKeysFunction();

        return JsNoError;
    },
        /*allowInObjectBeforeCollectCallback*/true);
}

CHAKRA_API
JsGetArrayValuesFunction(_Out_ JsValueRef * result)
{
    return ContextAPINoScriptWrapper_NoRecord([&](Js::ScriptContext *scriptContext) -> JsErrorCode {
        PARAM_NOT_NULL(result);

        *result = scriptContext->GetLibrary()->EnsureArrayPrototypeValuesFunction();

        return JsNoError;
    },
        /*allowInObjectBeforeCollectCallback*/true);
}

CHAKRA_API
JsGetArrayEntriesFunction(_Out_ JsValueRef * result)
{
    return ContextAPINoScriptWrapper_NoRecord([&](Js::ScriptContext *scriptContext) -> JsErrorCode {
        PARAM_NOT_NULL(result);

        *result = scriptContext->GetLibrary()->EnsureArrayPrototypeEntriesFunction();

        return JsNoError;
    },
        /*allowInObjectBeforeCollectCallback*/true);
}

CHAKRA_API
JsGetPropertyIdSymbolIterator(_Out_ JsPropertyIdRef * propertyId)
{
    return ContextAPINoScriptWrapper_NoRecord([&](Js::ScriptContext *scriptContext) -> JsErrorCode {
        PARAM_NOT_NULL(propertyId);
        *propertyId = nullptr;

        Js::PropertyId symbolIteratorPropertyId = scriptContext->GetLibrary()->GetPropertyIdSymbolIterator();
        const Js::PropertyRecord* propertyRecord = scriptContext->GetPropertyName(symbolIteratorPropertyId);
        Assert(propertyRecord != nullptr && propertyRecord->IsSymbol());
        *propertyId = reinterpret_cast<JsPropertyIdRef>(const_cast<Js::PropertyRecord*>(propertyRecord));

        return JsNoError;
    },
        /*allowInObjectBeforeCollectCallback*/true);
}

CHAKRA_API
JsGetPropertyIdSymbolToPrimitive(_Out_ JsPropertyIdRef * propertyId)
{
    return ContextAPINoScriptWrapper_NoRecord([&](Js::ScriptContext *scriptContext) -> JsErrorCode {
        PARAM_NOT_NULL(propertyId);
        *propertyId = nullptr;

        Js::PropertyId symbolToPrimitivePropertyId = Js::PropertyIds::_symbolToPrimitive;
        const Js::PropertyRecord* propertyRecord = scriptContext->GetPropertyName(symbolToPrimitivePropertyId);
        Assert(propertyRecord != nullptr && propertyRecord->IsSymbol());
        *propertyId = reinterpret_cast<JsPropertyIdRef>(const_cast<Js::PropertyRecord*>(propertyRecord));

        return JsNoError;
    },
        /*allowInObjectBeforeCollectCallback*/true);
}

CHAKRA_API
JsGetErrorPrototype(_Out_ JsValueRef * result)
{
    return ContextAPINoScriptWrapper_NoRecord([&](Js::ScriptContext *scriptContext) -> JsErrorCode {
        PARAM_NOT_NULL(result);

        *result = scriptContext->GetLibrary()->GetErrorPrototype();
        if (*result == JS_INVALID_REFERENCE)
        {
            return JsErrorFatal;
        }

        return JsNoError;
    },
        /*allowInObjectBeforeCollectCallback*/true);
}

CHAKRA_API
JsGetIteratorPrototype(_Out_ JsValueRef * result)
{
    return ContextAPINoScriptWrapper_NoRecord([&](Js::ScriptContext *scriptContext) -> JsErrorCode {
        PARAM_NOT_NULL(result);

        *result = scriptContext->GetLibrary()->GetIteratorPrototype();
        if (*result == JS_INVALID_REFERENCE)
        {
            return JsErrorFatal;
        }

        return JsNoError;
    },
        /*allowInObjectBeforeCollectCallback*/true);
}

CHAKRA_API JsTraceExternalReference(_In_ JsRuntimeHandle runtimeHandle, _In_ JsValueRef value)
{
    return GlobalAPIWrapper_NoRecord([&]() -> JsErrorCode {
        VALIDATE_INCOMING_RUNTIME_HANDLE(runtimeHandle);

        ThreadContext * threadContext = JsrtRuntime::FromHandle(runtimeHandle)->GetThreadContext();
        ThreadContextScope scope(threadContext);

        if (!scope.IsValid())
        {
            return JsErrorWrongThread;
        }

        Recycler * recycler = threadContext->GetRecycler();
        recycler->TryExternalMarkNonInterior(value);
        return JsNoError;
    });
}

CHAKRA_API JsAllocRawData(_In_ JsRuntimeHandle runtimeHandle, _In_ size_t sizeInBytes, _In_ bool zeroed, _Out_ JsRef * buffer)
{
    PARAM_NOT_NULL(buffer);

    return GlobalAPIWrapper_NoRecord([&]() -> JsErrorCode {
        VALIDATE_INCOMING_RUNTIME_HANDLE(runtimeHandle);

        ThreadContext * threadContext = JsrtRuntime::FromHandle(runtimeHandle)->GetThreadContext();
        ThreadContextScope scope(threadContext);

        if (!scope.IsValid())
        {
            return JsErrorWrongThread;
        }

        Recycler * recycler = threadContext->GetRecycler();
        *buffer = zeroed
            ? RecyclerNewArrayZ(recycler, char, sizeInBytes)
            : RecyclerNewArray(recycler, char, sizeInBytes);
        return JsNoError;
    });
}

CHAKRA_API JsIsCallable(_In_ JsValueRef object, _Out_ bool *isCallable)
{
    return ContextAPINoScriptWrapper_NoRecord([&](Js::ScriptContext *scriptContext) -> JsErrorCode {
        VALIDATE_INCOMING_OBJECT(object, scriptContext);
        PARAM_NOT_NULL(isCallable);

        *isCallable = Js::JavascriptConversion::IsCallable(object) && !Js::JavascriptOperators::IsClassConstructor(object);

        return JsNoError;
    });
}

CHAKRA_API JsIsConstructor(_In_ JsValueRef object, _Out_ bool *isConstructor)
{
    return ContextAPINoScriptWrapper_NoRecord([&](Js::ScriptContext *scriptContext) -> JsErrorCode {
        VALIDATE_INCOMING_OBJECT(object, scriptContext);
        PARAM_NOT_NULL(isConstructor);

        *isConstructor = Js::JavascriptOperators::IsConstructor(object);

        return JsNoError;
    });
}

CHAKRA_API
JsQueueBackgroundParse_Experimental(
    _In_ JsScriptContents* contents,
    _Out_ DWORD* dwBgParseCookie)
{
    HRESULT hr;
    if (Js::Configuration::Global.flags.BgParse && !CONFIG_FLAG(ForceDiagnosticsMode)
        // For now, only UTF8 buffers are supported for BGParse
        && contents->encodingType == JsScriptEncodingType::Utf8
        && contents->containerType == JsScriptContainerType::HeapAllocatedBuffer
        // SourceContext not needed for BGParse
        && contents->sourceContext == 0)
    {
        hr = BGParseManager::GetBGParseManager()->QueueBackgroundParse((LPUTF8)contents->container, contents->contentLengthInBytes, (char16*)contents->fullPath, dwBgParseCookie);
    }
    else
    {
        hr = E_NOTIMPL;
    }

    JsErrorCode res = (hr == S_OK) ? JsNoError : JsErrorFatal;

    return res;
}

CHAKRA_API
JsDiscardBackgroundParse_Experimental(
    _In_ DWORD dwBgParseCookie,
    _In_ void* buffer,
    _Out_ bool* callerOwnsBuffer)
{
    (*callerOwnsBuffer) = BGParseManager::GetBGParseManager()->DiscardParseResults(dwBgParseCookie, buffer);
    return JsNoError;
}

#ifdef _WIN32
CHAKRA_API
JsEnableOOPJIT()
{
#if ENABLE_OOP_NATIVE_CODEGEN
    JITManager::GetJITManager()->EnableOOPJIT();
    return JsNoError;
#else
    return JsErrorNotImplemented;
#endif
}

CHAKRA_API
JsConnectJITProcess(_In_ HANDLE processHandle, _In_opt_ void* serverSecurityDescriptor, _In_ UUID connectionId)
{
#if ENABLE_OOP_NATIVE_CODEGEN
    JITManager::GetJITManager()->EnableOOPJIT();
    ThreadContext::SetJITConnectionInfo(processHandle, serverSecurityDescriptor, connectionId);
    return JsNoError;
#else
    return JsErrorNotImplemented;
#endif
}
#endif

CHAKRA_API
JsGetArrayBufferFreeFunction(
    _In_ JsValueRef arrayBuffer,
    _Out_ ArrayBufferFreeFn* freeFn)
{
  VALIDATE_JSREF(arrayBuffer);
  PARAM_NOT_NULL(freeFn);
  return ContextAPINoScriptWrapper_NoRecord(
      [&](Js::ScriptContext* scriptContext) -> JsErrorCode {
        if (!Js::VarIs<Js::ArrayBuffer>(arrayBuffer))
        {
          return JsErrorInvalidArgument;
        }

        *freeFn = Js::VarTo<Js::ArrayBuffer>(arrayBuffer)->GetArrayBufferFreeFn();
        return JsNoError;
      });
}

// Ownership record (doc/memory-management.md section 3) for JsBigInt APIs:
// - Resource: Recycler-allocated Js::JavascriptBigInt primitives returned via
//   *result (published only on JsNoError), plus temporary uint32 unit buffers
//   used solely within JsCreateBigIntFromWords / JsBigIntToWords.
// - Domain/allocator: returned BigInts live in the current ScriptContext's
//   Recycler; scratch unit arrays <= 128 uint32s use stack storage and larger
//   bounded arrays use HeapNewArray wrapped in AutoArrayPtr<uint32> (released
//   synchronously on normal exit and on OOM/exception unwind).
// - Bounds: JsCreateBigIntFromWords caps trimmed wordCount at kMaxJsBigIntWords
//   (4M 64-bit words = 256M bits) so uint32 unitCount = wordCount * 2 never
//   overflows and oversized requests fail with JsErrorInvalidArgument.
// - Thread/context: creation requires a bound active ScriptContext (via
//   ContextAPINoScriptWrapper_NoRecord, allowing calls with pending exceptions);
//   read-only extraction (ToInt64/ToUint64/GetWordCount/ToWords) executes no JS
//   and performs no GC allocations.
namespace
{
    constexpr size_t kMaxJsBigIntWords = static_cast<size_t>(1u) << 22;
    constexpr size_t kStackBigIntUnitCap = 128;
}

CHAKRA_API
JsCreateBigIntFromInt64(
    _In_ int64_t value,
    _Out_ JsValueRef* result)
{
    PARAM_NOT_NULL(result);
    *result = JS_INVALID_REFERENCE;

    return ContextAPINoScriptWrapper_NoRecord(
        [&](Js::ScriptContext* scriptContext) -> JsErrorCode {
            *result = Js::JavascriptBigInt::CreateFromInt64(value, scriptContext);
            return JsNoError;
        });
}

CHAKRA_API
JsCreateBigIntFromUint64(
    _In_ uint64_t value,
    _Out_ JsValueRef* result)
{
    PARAM_NOT_NULL(result);
    *result = JS_INVALID_REFERENCE;

    return ContextAPINoScriptWrapper_NoRecord(
        [&](Js::ScriptContext* scriptContext) -> JsErrorCode {
            *result = Js::JavascriptBigInt::CreateFromUInt64(value, scriptContext);
            return JsNoError;
        });
}

CHAKRA_API
JsCreateBigIntFromWords(
    _In_ int signBit,
    _In_ size_t wordCount,
    _In_opt_ const uint64_t* words,
    _Out_ JsValueRef* result)
{
    PARAM_NOT_NULL(result);
    *result = JS_INVALID_REFERENCE;
    if (wordCount > 0 && words == nullptr)
    {
        return JsErrorNullArgument;
    }

    return ContextAPINoScriptWrapper_NoRecord(
        [&](Js::ScriptContext* scriptContext) -> JsErrorCode {
            size_t trimmedWords = wordCount;
            while (trimmedWords > 0 && words[trimmedWords - 1] == 0)
            {
                --trimmedWords;
            }
            if (trimmedWords == 0)
            {
                *result = Js::JavascriptBigInt::CreateZero(scriptContext);
                return JsNoError;
            }
            if (trimmedWords > kMaxJsBigIntWords)
            {
                return JsErrorInvalidArgument;
            }

            const uint32 unitCount = static_cast<uint32>(trimmedWords * 2);
            uint32 stackUnits[kStackBigIntUnitCap];
            AutoArrayPtr<uint32> heapUnits(nullptr, 0);
            uint32* units = stackUnits;
            if (unitCount > kStackBigIntUnitCap)
            {
                heapUnits.Set(HeapNewArray(uint32, unitCount), unitCount);
                units = heapUnits;
            }

            for (size_t i = 0; i < trimmedWords; ++i)
            {
                const uint64_t w = words[i];
                units[i * 2] = static_cast<uint32>(w & 0xFFFFFFFFull);
                units[i * 2 + 1] = static_cast<uint32>(w >> 32);
            }

            *result = Js::JavascriptBigInt::CreateFromUnits(units, unitCount, signBit != 0, scriptContext);
            return JsNoError;
        });
}

CHAKRA_API
JsBigIntToInt64(
    _In_ JsValueRef value,
    _Out_ int64_t* result,
    _Out_opt_ bool* lossless)
{
    VALIDATE_JSREF(value);
    PARAM_NOT_NULL(result);

    BEGIN_JSRT_NO_EXCEPTION
    {
        if (!Js::VarIs<Js::JavascriptBigInt>(value))
        {
            RETURN_NO_EXCEPTION(JsErrorInvalidArgument);
        }
        Js::JavascriptBigInt* bi = Js::UnsafeVarTo<Js::JavascriptBigInt>(value);
        const uint64_t lowBits = bi->ToUInt64Low();
        *result = static_cast<int64_t>(lowBits);
        if (lossless != nullptr)
        {
            const uint32 unitCount = bi->GetMagnitudeUint32UnitCount();
            if (unitCount == 0)
            {
                *lossless = true;
            }
            else if (unitCount > 2)
            {
                *lossless = false;
            }
            else
            {
                uint32 units[2] = { 0, 0 };
                bi->CopyMagnitudeToUint32Units(units, unitCount);
                const uint64_t mag = static_cast<uint64_t>(units[0]) |
                    (static_cast<uint64_t>(units[1]) << 32);
                if (!bi->isNegative())
                {
                    *lossless = (mag <= static_cast<uint64_t>(INT64_MAX));
                }
                else
                {
                    *lossless = (mag <= (static_cast<uint64_t>(INT64_MAX) + 1ull));
                }
            }
        }
    }
    END_JSRT_NO_EXCEPTION
}

CHAKRA_API
JsBigIntToUint64(
    _In_ JsValueRef value,
    _Out_ uint64_t* result,
    _Out_opt_ bool* lossless)
{
    VALIDATE_JSREF(value);
    PARAM_NOT_NULL(result);

    BEGIN_JSRT_NO_EXCEPTION
    {
        if (!Js::VarIs<Js::JavascriptBigInt>(value))
        {
            RETURN_NO_EXCEPTION(JsErrorInvalidArgument);
        }
        Js::JavascriptBigInt* bi = Js::UnsafeVarTo<Js::JavascriptBigInt>(value);
        *result = bi->ToUInt64Low();
        if (lossless != nullptr)
        {
            const uint32 unitCount = bi->GetMagnitudeUint32UnitCount();
            *lossless = (!bi->isNegative() && unitCount <= 2);
        }
    }
    END_JSRT_NO_EXCEPTION
}

CHAKRA_API
JsBigIntGetWordCount(
    _In_ JsValueRef value,
    _Out_ size_t* wordCount)
{
    VALIDATE_JSREF(value);
    PARAM_NOT_NULL(wordCount);

    BEGIN_JSRT_NO_EXCEPTION
    {
        if (!Js::VarIs<Js::JavascriptBigInt>(value))
        {
            RETURN_NO_EXCEPTION(JsErrorInvalidArgument);
        }
        Js::JavascriptBigInt* bi = Js::UnsafeVarTo<Js::JavascriptBigInt>(value);
        const uint32 unitCount = bi->GetMagnitudeUint32UnitCount();
        *wordCount = (static_cast<size_t>(unitCount) + 1) / 2;
    }
    END_JSRT_NO_EXCEPTION
}

CHAKRA_API
JsBigIntToWords(
    _In_ JsValueRef value,
    _Out_opt_ int* signBit,
    _Inout_ size_t* wordCount,
    _Out_opt_ uint64_t* words)
{
    VALIDATE_JSREF(value);
    PARAM_NOT_NULL(wordCount);

    return GlobalAPIWrapper_NoRecord([&]() -> JsErrorCode {
        if (!Js::VarIs<Js::JavascriptBigInt>(value))
        {
            return JsErrorInvalidArgument;
        }
        Js::JavascriptBigInt* bi = Js::UnsafeVarTo<Js::JavascriptBigInt>(value);
        const uint32 unitCount = bi->GetMagnitudeUint32UnitCount();
        const size_t requiredWords = (static_cast<size_t>(unitCount) + 1) / 2;
        const size_t providedWords = *wordCount;

        if (signBit != nullptr)
        {
            *signBit = (bi->isNegative() && unitCount > 0) ? 1 : 0;
        }
        *wordCount = requiredWords;

        if (words != nullptr && requiredWords > 0 && providedWords > 0)
        {
            const size_t wordsToCopy = (requiredWords < providedWords) ? requiredWords : providedWords;
            uint32 unitsToCopy = static_cast<uint32>(wordsToCopy * 2);
            if (unitsToCopy > unitCount)
            {
                unitsToCopy = unitCount;
            }

            uint32 stackUnits[kStackBigIntUnitCap];
            AutoArrayPtr<uint32> heapUnits(nullptr, 0);
            uint32* units = stackUnits;
            if (unitsToCopy > kStackBigIntUnitCap)
            {
                heapUnits.Set(HeapNewArray(uint32, unitsToCopy), unitsToCopy);
                units = heapUnits;
            }

            bi->CopyMagnitudeToUint32Units(units, unitsToCopy);
            for (size_t i = 0; i < wordsToCopy; ++i)
            {
                const uint64_t lo = static_cast<uint64_t>(units[i * 2]);
                const uint64_t hi = (i * 2 + 1 < unitsToCopy)
                    ? static_cast<uint64_t>(units[i * 2 + 1])
                    : 0ull;
                words[i] = lo | (hi << 32);
            }
        }
        return JsNoError;
    });
}

namespace
{
    constexpr size_t kStackSyntheticExportCap = 32;

    void SyntheticModuleEvalTrampolineImpl(
        Js::SourceTextModuleRecord* moduleRecord,
        void* callbackFn,
        void* callbackState)
    {
        Js::ScriptContext* scriptContext = moduleRecord->GetScriptContext();
        JsSyntheticModuleEvaluationCallback cb =
            reinterpret_cast<JsSyntheticModuleEvaluationCallback>(callbackFn);
        JsErrorCode ec = JsNoError;
        LEAVE_SCRIPT_IF_ACTIVE(scriptContext,
        {
            AUTO_NO_EXCEPTION_REGION;
            ec = cb(static_cast<JsModuleRecord>(moduleRecord), callbackState);
        });
        if (scriptContext->HasRecordedException())
        {
            Js::JavascriptExceptionObject* recorded = scriptContext->GetAndClearRecordedException();
            Js::JavascriptExceptionOperators::DoThrowCheckClone(recorded, scriptContext);
        }
        if (ec != JsNoError)
        {
            Js::JavascriptError::ThrowError(scriptContext, E_FAIL, _u("Synthetic module evaluation failed"));
        }
    }
}

CHAKRA_API
JsCreateSyntheticModuleRecord(
    _In_opt_ JsValueRef specifier,
    _In_reads_(exportNameCount) const JsValueRef* exportNames,
    _In_ size_t exportNameCount,
    _In_ JsSyntheticModuleEvaluationCallback evaluateCallback,
    _In_opt_ void* callbackState,
    _Outptr_result_maybenull_ JsModuleRecord* moduleRecord)
{
    PARAM_NOT_NULL(moduleRecord);
    *moduleRecord = JS_INVALID_REFERENCE;
    PARAM_NOT_NULL(evaluateCallback);
    if (exportNameCount > 0 && exportNames == nullptr)
    {
        return JsErrorNullArgument;
    }
    if (exportNameCount > static_cast<size_t>(INT_MAX))
    {
        return JsErrorInvalidArgument;
    }

    // Mirror JsInitializeModuleRecord's ShadowRealm target detection: when a
    // host callback runs on behalf of a ShadowRealm import, the module record
    // must be created in the ShadowRealm's ScriptContext (and its specifier /
    // export names marshaled into that realm) so moduleIds and local export
    // slots resolve in the right library.
    Js::ScriptContext* activeShadowRealmContext = nullptr;
    {
        JsrtContext* currentJsrt = JsrtContext::GetCurrent();
        if (currentJsrt != nullptr && currentJsrt->GetScriptContext() != nullptr)
        {
            ThreadContext* threadContext = currentJsrt->GetScriptContext()->GetThreadContext();
            if (threadContext != nullptr && threadContext->HasPreviousHostScriptContext())
            {
                HostScriptContext* prevHost = threadContext->GetPreviousHostScriptContext();
                if (prevHost != nullptr && prevHost->GetScriptContext() != nullptr && prevHost->GetScriptContext()->IsShadowRealm())
                {
                    activeShadowRealmContext = prevHost->GetScriptContext();
                }
            }
        }
    }

    Js::SourceTextModuleRecord* newModuleRecord = nullptr;
    JsErrorCode errorCode = ContextAPIWrapper_NoRecord<true>([&](Js::ScriptContext* scriptContext) -> JsErrorCode {
        Js::ScriptContext* targetScriptContext = scriptContext;
        if (activeShadowRealmContext != nullptr && activeShadowRealmContext->GetThreadContext() == scriptContext->GetThreadContext())
        {
            targetScriptContext = activeShadowRealmContext;
        }

        Js::Var specifierVar = nullptr;
        if (specifier != JS_INVALID_REFERENCE)
        {
            VALIDATE_INCOMING_REFERENCE(specifier, scriptContext);
            if (!Js::VarIs<Js::JavascriptString>(specifier))
            {
                return JsErrorInvalidArgument;
            }
            specifierVar = targetScriptContext == scriptContext
                ? static_cast<Js::Var>(specifier)
                : Js::CrossSite::MarshalVar(targetScriptContext, specifier);
        }

        const uint count = static_cast<uint>(exportNameCount);
        Js::PropertyId stackPids[kStackSyntheticExportCap];
        AutoArrayPtr<Js::PropertyId> heapPids(nullptr, 0);
        Js::PropertyId* pids = stackPids;
        if (count > kStackSyntheticExportCap)
        {
            heapPids.Set(HeapNewArray(Js::PropertyId, count), count);
            pids = heapPids;
        }

        for (uint i = 0; i < count; ++i)
        {
            JsValueRef nameRef = exportNames[i];
            VALIDATE_INCOMING_REFERENCE(nameRef, scriptContext);
            if (!Js::VarIs<Js::JavascriptString>(nameRef))
            {
                return JsErrorInvalidArgument;
            }
            if (targetScriptContext != scriptContext)
            {
                nameRef = Js::CrossSite::MarshalVar(targetScriptContext, nameRef);
            }
            Js::JavascriptString* nameStr = Js::UnsafeVarTo<Js::JavascriptString>(nameRef);
            Js::PropertyId pid = targetScriptContext->GetOrAddPropertyIdTracked(nameStr->GetSz(), nameStr->GetLength());
            for (uint j = 0; j < i; ++j)
            {
                if (pids[j] == pid)
                {
                    return JsErrorInvalidArgument;
                }
            }
            pids[i] = pid;
        }

        newModuleRecord = Js::SourceTextModuleRecord::CreateSynthetic(
            targetScriptContext,
            specifierVar,
            pids,
            count,
            SyntheticModuleEvalTrampolineImpl,
            reinterpret_cast<void*>(evaluateCallback),
            callbackState);
        return JsNoError;
    });

    if (errorCode == JsNoError)
    {
        *moduleRecord = newModuleRecord;
    }
    return errorCode;
}

CHAKRA_API
JsSetSyntheticModuleExport(
    _In_ JsModuleRecord moduleRecord,
    _In_ JsValueRef exportName,
    _In_ JsValueRef exportValue)
{
    PARAM_NOT_NULL(moduleRecord);
    VALIDATE_JSREF(exportName);
    VALIDATE_JSREF(exportValue);

    if (!Js::SourceTextModuleRecord::Is(moduleRecord))
    {
        return JsErrorInvalidArgument;
    }
    Js::SourceTextModuleRecord* mod = Js::SourceTextModuleRecord::FromHost(moduleRecord);
    if (!mod->IsSyntheticModule())
    {
        return JsErrorInvalidArgument;
    }
    Js::ScriptContext* modScriptContext = mod->GetScriptContext();
    if (modScriptContext == nullptr)
    {
        return JsErrorInvalidArgument;
    }
    // SetScriptContextAPIWrapper handles both ordinary Jsrt contexts and
    // ShadowRealm contexts (whose library has no JsrtContext) by entering the
    // module's own ScriptContext on the current thread.
    return SetScriptContextAPIWrapper(modScriptContext, [&](Js::ScriptContext* scriptContext) -> JsErrorCode {
        VALIDATE_INCOMING_REFERENCE(exportName, scriptContext);
        if (!Js::VarIs<Js::JavascriptString>(exportName))
        {
            return JsErrorInvalidArgument;
        }
        VALIDATE_INCOMING_REFERENCE(exportValue, scriptContext);

        Js::JavascriptString* nameStr = Js::UnsafeVarTo<Js::JavascriptString>(exportName);
        const Js::PropertyRecord* propRecord = nullptr;
        scriptContext->FindPropertyRecord(nameStr->GetSz(), nameStr->GetLength(), &propRecord);
        if (propRecord == nullptr)
        {
            return JsErrorInvalidArgument;
        }
        if (!mod->SetSyntheticExport(propRecord->GetPropertyId(), exportValue))
        {
            return JsErrorInvalidArgument;
        }
        return JsNoError;
    });
}

#ifndef CHAKRA_CORE_GIT_COMMIT
#define CHAKRA_CORE_GIT_COMMIT "unknown"
#endif

CHAKRA_API
JsGetVersion(
    _Out_ unsigned int* major,
    _Out_ unsigned int* minor,
    _Out_ unsigned int* patch,
    _Out_opt_ const char** gitCommit)
{
    PARAM_NOT_NULL(major);
    PARAM_NOT_NULL(minor);
    PARAM_NOT_NULL(patch);

    *major = CHAKRA_CORE_MAJOR_VERSION;
    *minor = CHAKRA_CORE_MINOR_VERSION;
    *patch = CHAKRA_CORE_PATCH_VERSION;
    if (gitCommit != nullptr)
    {
        *gitCommit = CHAKRA_CORE_GIT_COMMIT;
    }
    return JsNoError;
}

CHAKRA_API
JsGetRuntimeCapabilities(
    _Out_ uint64_t* capabilities)
{
    PARAM_NOT_NULL(capabilities);

    uint64_t caps = JsRuntimeCapabilityNone;
#if ENABLE_NATIVE_CODEGEN
    caps |= static_cast<uint64_t>(JsRuntimeCapabilityJit);
#endif
#ifdef ENABLE_WASM
    caps |= static_cast<uint64_t>(JsRuntimeCapabilityWasm);
#endif
#if defined(ENABLE_WASM) && defined(ENABLE_WASM_SIMD)
    caps |= static_cast<uint64_t>(JsRuntimeCapabilityWasm2);
#endif
#if defined(INTL_ICU) || defined(HAS_ICU)
    caps |= static_cast<uint64_t>(JsRuntimeCapabilityIcu);
#endif
#ifdef ENABLE_SCRIPT_DEBUGGING
    caps |= static_cast<uint64_t>(JsRuntimeCapabilityDebugger);
#endif
#if defined(_CHAKRACOREBUILD) && !defined(CHAKRACORE_LITE)
    caps |= static_cast<uint64_t>(JsRuntimeCapabilityNodeApi);
#endif
#if DBG
    caps |= static_cast<uint64_t>(JsRuntimeCapabilityDebugBuild);
#elif defined(ENABLE_DEBUG_CONFIG_OPTIONS)
    caps |= static_cast<uint64_t>(JsRuntimeCapabilityTestBuild);
#endif
#if !defined(CHAKRACORE_LITE)
    if (Js::Configuration::Global.flags.ESSharedArrayBuffer)
    {
        caps |= static_cast<uint64_t>(JsRuntimeCapabilitySharedArrayBuffer);
    }
#endif
    *capabilities = caps;
    return JsNoError;
}

CHAKRA_API
JsAdjustExternalMemory(
    _In_ JsRuntimeHandle runtimeHandle,
    _In_ int64_t changeInBytes,
    _Out_opt_ int64_t* adjustedValue)
{
    return GlobalAPIWrapper_NoRecord([&]() -> JsErrorCode {
        VALIDATE_INCOMING_RUNTIME_HANDLE(runtimeHandle);

        JsrtRuntime* runtime = JsrtRuntime::FromHandle(runtimeHandle);
        ThreadContext* threadContext = runtime->GetThreadContext();
        ThreadContextScope scope(threadContext);
        if (!scope.IsValid())
        {
            return JsErrorWrongThread;
        }

        size_t increaseBytes = 0;
        const int64_t updated = runtime->AdjustExternalMemory(changeInBytes, &increaseBytes);
        if (adjustedValue != nullptr)
        {
            *adjustedValue = updated;
        }

        if (increaseBytes > 0)
        {
            Recycler* recycler = threadContext->GetRecycler();
            if (recycler != nullptr &&
                !recycler->IsHeapEnumInProgress() &&
                !recycler->IsInObjectBeforeCollectCallback() &&
                !recycler->CollectionInProgress() &&
                !threadContext->IsInThreadServiceCallback() &&
                !recycler->IsSweeping() &&
                !recycler->IsExiting())
            {
                const size_t kMaxSinglePressure = static_cast<size_t>(256u) * 1024u * 1024u;
                const size_t pressure = (increaseBytes <= kMaxSinglePressure)
                    ? increaseBytes
                    : kMaxSinglePressure;
                recycler->AddExternalMemoryUsage(pressure);
            }
        }
        return JsNoError;
    });
}

CHAKRA_API
JsObjectFreeze(
    _In_ JsValueRef object)
{
    return ContextAPIWrapper_NoRecord<JSRT_MAYBE_TRUE>([&](Js::ScriptContext* scriptContext) -> JsErrorCode {
        VALIDATE_INCOMING_OBJECT(object, scriptContext);
        Js::JavascriptObject::FreezeObject(Js::VarTo<Js::RecyclableObject>(object), scriptContext);
        return JsNoError;
    });
}

CHAKRA_API
JsObjectSeal(
    _In_ JsValueRef object)
{
    return ContextAPIWrapper_NoRecord<JSRT_MAYBE_TRUE>([&](Js::ScriptContext* scriptContext) -> JsErrorCode {
        VALIDATE_INCOMING_OBJECT(object, scriptContext);
        Js::JavascriptObject::SealObject(Js::VarTo<Js::RecyclableObject>(object), scriptContext);
        return JsNoError;
    });
}

CHAKRA_API
JsResetTimeZoneCache(void)
{
#ifdef _WIN32
    _tzset();
#else
    tzset();
#endif

    JsrtContext* currentContext = JsrtContext::GetCurrent();
    if (currentContext != nullptr)
    {
        Js::ScriptContext* scriptContext = currentContext->GetScriptContext();
        if (scriptContext != nullptr)
        {
            scriptContext->GetDaylightTimeHelper()->Reset();
            scriptContext->GetDateUtility()->Reset();
        }
    }

#ifdef INTL_ICU
    {
        UChar tzU16[128];
        bool updatedIcuTz = false;
#ifdef _WIN32
        const char* tzEnv = getenv("TZ");
        if (tzEnv != nullptr)
        {
            if (tzEnv[0] == ':')
            {
                ++tzEnv;
            }
            size_t len = strlen(tzEnv);
            if (len > 0 && len < _countof(tzU16))
            {
                bool allAscii = true;
                for (size_t i = 0; i < len; ++i)
                {
                    unsigned char ch = static_cast<unsigned char>(tzEnv[i]);
                    if (ch == 0 || ch > 0x7F)
                    {
                        allAscii = false;
                        break;
                    }
                    tzU16[i] = static_cast<UChar>(ch);
                }
                if (allAscii)
                {
                    tzU16[len] = 0;
                    UErrorCode setStatus = U_ZERO_ERROR;
                    ucal_setDefaultTimeZone(tzU16, &setStatus);
                    updatedIcuTz = U_SUCCESS(setStatus) != 0;
                }
            }
        }
#endif
#if !defined(WINDOWS10_ICU) && defined(U_ICU_VERSION_MAJOR_NUM) && (U_ICU_VERSION_MAJOR_NUM >= 65)
        if (!updatedIcuTz)
        {
            UErrorCode hostStatus = U_ZERO_ERROR;
            int32_t tzLen = ucal_getHostTimeZone(tzU16, static_cast<int32_t>(_countof(tzU16) - 1), &hostStatus);
            if (U_SUCCESS(hostStatus) && tzLen > 0 && static_cast<size_t>(tzLen) < _countof(tzU16))
            {
                tzU16[tzLen] = 0;
                UErrorCode setStatus = U_ZERO_ERROR;
                ucal_setDefaultTimeZone(tzU16, &setStatus);
            }
        }
#else
        (void)updatedIcuTz;
#endif
    }
#endif

    // Bump the process-wide TZ cache generation unconditionally (even with no
    // current context) so all contexts and existing Date instances lazily
    // invalidate cached local time / DST / zone info on next access.
    Js::DateUtilities::BumpTimeZoneCacheGeneration();

    return JsNoError;
}
