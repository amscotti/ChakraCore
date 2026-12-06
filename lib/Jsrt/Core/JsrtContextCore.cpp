//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#include "Runtime.h"
#include "JsrtContext.h"
#include "SCACorePch.h"
#include "JsrtContextCore.h"

JsrtContext *JsrtContext::New(JsrtRuntime * runtime)
{
    return JsrtContextCore::New(runtime);
}

/* static */
bool JsrtContext::Is(void * ref)
{
    return VirtualTableInfo<JsrtContextCore>::HasVirtualTable(ref);
}

void JsrtContext::OnScriptLoad(Js::JavascriptFunction * scriptFunction, Js::Utf8SourceInfo* utf8SourceInfo, CompileScriptException* compileException)
{
    ((JsrtContextCore *)this)->OnScriptLoad(scriptFunction, utf8SourceInfo, compileException);
}

#if ENABLE_TTD
void JsrtContext::OnScriptLoad_TTDCallback(Js::FunctionBody* body, Js::Utf8SourceInfo* utf8SourceInfo, CompileScriptException* compileException, bool notify)
{
    JsrtContextCore* rcvr = ((JsrtContextCore*)this);

    JsrtDebugManager* jsrtDebugManager = rcvr->GetRuntime()->GetJsrtDebugManager();
    if(jsrtDebugManager != nullptr)
    {
        jsrtDebugManager->ReportScriptCompile_TTD(body, utf8SourceInfo, compileException, notify);
    }
}

void JsrtContext::OnReplayDisposeContext_TTDCallback(FinalizableObject* jsrtCtx)
{
    ((JsrtContextCore *)jsrtCtx)->Dispose(false);
}
#endif

JsrtContextCore::JsrtContextCore(JsrtRuntime * runtime) :
    JsrtContext(runtime)
{
    EnsureScriptContext();
    Link();
}

/* static */
JsrtContextCore *JsrtContextCore::New(JsrtRuntime * runtime)
{
    return RecyclerNewFinalized(runtime->GetThreadContext()->EnsureRecycler(), JsrtContextCore, runtime);
}

void JsrtContextCore::Dispose(bool isShutdown)
{
    if (this->GetJavascriptLibrary())
    {
        Unlink();
        this->SetJavascriptLibrary(nullptr);
    }
}

void JsrtContextCore::Finalize(bool isShutdown)
{
}

Js::ScriptContext* JsrtContextCore::EnsureScriptContext()
{
    Assert(this->GetJavascriptLibrary() == nullptr);

    ThreadContext* localThreadContext = this->GetRuntime()->GetThreadContext();

    AutoPtr<Js::ScriptContext> newScriptContext(Js::ScriptContext::New(localThreadContext));

    newScriptContext->Initialize();

    hostContext = HeapNew(ChakraCoreHostScriptContext, newScriptContext);
    newScriptContext->SetHostScriptContext(hostContext);

    this->SetJavascriptLibrary(newScriptContext.Detach()->GetLibrary());

    Js::JavascriptLibrary *library = this->GetScriptContext()->GetLibrary();
    Assert(library != nullptr);
    localThreadContext->GetRecycler()->RootRelease(library->GetGlobalObject());

    library->GetEvalFunctionObject()->SetEntryPoint(&Js::GlobalObject::EntryEval);
    library->GetFunctionConstructor()->SetEntryPoint(&Js::JavascriptFunction::NewInstance);

    return this->GetScriptContext();
}

void JsrtContextCore::OnScriptLoad(Js::JavascriptFunction * scriptFunction, Js::Utf8SourceInfo* utf8SourceInfo, CompileScriptException* compileException)
{
#ifdef ENABLE_SCRIPT_DEBUGGING
    JsrtDebugManager* jsrtDebugManager = this->GetRuntime()->GetJsrtDebugManager();
    if (jsrtDebugManager != nullptr)
    {
        jsrtDebugManager->ReportScriptCompile(scriptFunction, utf8SourceInfo, compileException);
    }
#endif
}

HRESULT ChakraCoreHostScriptContext::FetchImportedModule(Js::ModuleRecordBase* referencingModule, LPCOLESTR specifier, Js::Var attributes, Js::ModuleRecordBase** dependentModuleRecord)
{
    // Ownership record (doc/memory-management.md section 3):
    // Resource/creation: `specifierVar`, a Recycler string created here by
    // JavascriptString::NewCopySz; `attributes`, an engine Var built by the
    // caller (or the library undefined when the caller passes nullptr);
    // *dependentModuleRecord, published only on NOERROR below.
    // Domain/allocator: Recycler/JS value (this context's Recycler). No
    // native heap, arena or Zig allocation; no pool, no retained capacity.
    // Owner/transfer: the engine caller owns both values; this frame passes
    // them to the host synchronously. The host must JsAddRef any value it
    // retains past return (Jsrt.cpp:601-720); no engine root is held on the
    // host's behalf, and this frame takes no AddRef to release later.
    // Borrow invalidation: a host callback may run script and trigger GC,
    // detach or runtime disposal after return; the caller's C++ locals stay
    // on the scanned native stack (same as the pre-existing specifier-only
    // path), and nothing here is used after the callback returns except the
    // dependentRecord out-param.
    // Thread/context: the script thread bound to this runtime with this
    // ScriptContext current (GetScriptContext()); callers are module
    // instantiation (SourceTextModuleRecord) and dynamic import
    // (JavascriptOperators, under BEGIN_LEAVE_SCRIPT). The host callback
    // runs synchronously on that thread inside AUTO_NO_EXCEPTION_REGION and
    // must not reenter a different runtime/context. Any host JsRelease of a
    // retained value must run on a thread bound to this runtime.
    // Failure exits (nothing is published, no root is held, on every one):
    // NewCopySz OOM/stack-overflow throws before any host call (callers
    // translate or let the engine exception propagate, as before); a host
    // JsErrorCode != JsNoError maps to E_INVALIDARG with
    // *dependentModuleRecord untouched; attributes with no
    // attributes-capable callback returns E_NOTIMPL before allocating or
    // calling the host (callers turn it into a TypeError load failure); no
    // callback at all returns E_INVALIDARG. Accounting: one Recycler
    // string per fetch, reclaimed by the collector; exhaustion is the
    // NewCopySz throw above.
    if (fetchImportedModuleWithAttributesCallback != nullptr)
    {
        Js::JavascriptString* specifierVar = Js::JavascriptString::NewCopySz(specifier, GetScriptContext());
        Js::Var attributesVar = attributes != nullptr ? attributes : GetScriptContext()->GetLibrary()->GetUndefined();
        JsModuleRecord dependentRecord = JS_INVALID_REFERENCE;
        {
            AUTO_NO_EXCEPTION_REGION;
            JsErrorCode errorCode = fetchImportedModuleWithAttributesCallback(referencingModule, specifierVar, attributesVar, &dependentRecord);
            if (errorCode == JsNoError)
            {
                *dependentModuleRecord = static_cast<Js::ModuleRecordBase*>(dependentRecord);
                return NOERROR;
            }
            if (dependentRecord != JS_INVALID_REFERENCE &&
                Js::SourceTextModuleRecord::Is(dependentRecord) &&
                Js::SourceTextModuleRecord::FromHost(dependentRecord)->GetErrorObject() != nullptr)
            {
                *dependentModuleRecord = static_cast<Js::ModuleRecordBase*>(dependentRecord);
            }
        }
        return E_INVALIDARG;
    }
    if (attributes != nullptr)
    {
        // The request carries import attributes but the host registered no
        // attributes-capable callback. Callers translate this into a
        // TypeError load failure.
        return E_NOTIMPL;
    }
    if (fetchImportedModuleCallback == nullptr)
    {
        return E_INVALIDARG;
    }
    Js::JavascriptString* specifierVar = Js::JavascriptString::NewCopySz(specifier, GetScriptContext());
    JsModuleRecord dependentRecord = JS_INVALID_REFERENCE;
    {
        AUTO_NO_EXCEPTION_REGION;
        JsErrorCode errorCode = fetchImportedModuleCallback(referencingModule, specifierVar, &dependentRecord);
        if (errorCode == JsNoError)
        {
            *dependentModuleRecord = static_cast<Js::ModuleRecordBase*>(dependentRecord);
            return NOERROR;
        }
        if (dependentRecord != JS_INVALID_REFERENCE &&
            Js::SourceTextModuleRecord::Is(dependentRecord) &&
            Js::SourceTextModuleRecord::FromHost(dependentRecord)->GetErrorObject() != nullptr)
        {
            *dependentModuleRecord = static_cast<Js::ModuleRecordBase*>(dependentRecord);
        }
    }
    return E_INVALIDARG;
}

HRESULT ChakraCoreHostScriptContext::FetchImportedModuleFromScript(JsSourceContext dwReferencingSourceContext, LPCOLESTR specifier, Js::Var attributes, Js::ModuleRecordBase** dependentModuleRecord)
{
    // Ownership record: identical contract to FetchImportedModule above
    // (Recycler specifierVar created here, synchronous host pass-through,
    // host JsAddRef to retain, script thread/current context only, same
    // E_NOTIMPL/E_INVALIDARG failure exits with nothing published). The
    // only difference is the referencing identity: a host source-context
    // cookie instead of a referencing module record.
    if (fetchImportedModuleFromScriptWithAttributesCallback != nullptr)
    {
        Js::JavascriptString* specifierVar = Js::JavascriptString::NewCopySz(specifier, GetScriptContext());
        Js::Var attributesVar = attributes != nullptr ? attributes : GetScriptContext()->GetLibrary()->GetUndefined();
        JsModuleRecord dependentRecord = JS_INVALID_REFERENCE;
        {
            AUTO_NO_EXCEPTION_REGION;
            JsErrorCode errorCode = fetchImportedModuleFromScriptWithAttributesCallback(dwReferencingSourceContext, specifierVar, attributesVar, &dependentRecord);
            if (errorCode == JsNoError)
            {
                *dependentModuleRecord = static_cast<Js::ModuleRecordBase*>(dependentRecord);
                return NOERROR;
            }
            if (dependentRecord != JS_INVALID_REFERENCE &&
                Js::SourceTextModuleRecord::Is(dependentRecord) &&
                Js::SourceTextModuleRecord::FromHost(dependentRecord)->GetErrorObject() != nullptr)
            {
                *dependentModuleRecord = static_cast<Js::ModuleRecordBase*>(dependentRecord);
            }
        }
        return E_INVALIDARG;
    }
    if (attributes != nullptr)
    {
        return E_NOTIMPL;
    }
    if (fetchImportedModuleFromScriptCallback == nullptr)
    {
        return E_INVALIDARG;
    }
    Js::JavascriptString* specifierVar = Js::JavascriptString::NewCopySz(specifier, GetScriptContext());
    JsModuleRecord dependentRecord = JS_INVALID_REFERENCE;
    {
        AUTO_NO_EXCEPTION_REGION;
        JsErrorCode errorCode = fetchImportedModuleFromScriptCallback(dwReferencingSourceContext, specifierVar, &dependentRecord);
        if (errorCode == JsNoError)
        {
            *dependentModuleRecord = static_cast<Js::ModuleRecordBase*>(dependentRecord);
            return NOERROR;
        }
        if (dependentRecord != JS_INVALID_REFERENCE &&
            Js::SourceTextModuleRecord::Is(dependentRecord) &&
            Js::SourceTextModuleRecord::FromHost(dependentRecord)->GetErrorObject() != nullptr)
        {
            *dependentModuleRecord = static_cast<Js::ModuleRecordBase*>(dependentRecord);
        }
    }
    return E_INVALIDARG;
}

HRESULT ChakraCoreHostScriptContext::NotifyHostAboutModuleReady(Js::ModuleRecordBase* referencingModule, Js::Var exceptionVar)
{
    if (notifyModuleReadyCallback == nullptr)
    {
        return E_INVALIDARG;
    }
    {
        AUTO_NO_EXCEPTION_REGION;
        JsErrorCode errorCode = notifyModuleReadyCallback(referencingModule, exceptionVar);
        if (errorCode == JsNoError)
        {
            return NOERROR;
        }
    }
    return E_INVALIDARG;
}

HRESULT ChakraCoreHostScriptContext::InitializeImportMeta(Js::ModuleRecordBase* referencingModule, Js::Var importMetaObject)
{
    if (initializeImportMetaCallback == nullptr)
    {
        return E_INVALIDARG;
    }
    {
        AUTO_NO_EXCEPTION_REGION;
        JsErrorCode errorCode = initializeImportMetaCallback(referencingModule, importMetaObject);
        if (errorCode == JsNoError)
        {
            return NOERROR;
        }
    }
    return E_INVALIDARG;
}

bool ChakraCoreHostScriptContext::ReportModuleCompletion(Js::ModuleRecordBase* module, Js::Var exception)
{
    if (reportModuleCompletionCallback == nullptr)
    {
        return false;
    }
    {
        AUTO_NO_EXCEPTION_REGION;
        JsErrorCode errorCode = reportModuleCompletionCallback(module, exception);
        if (errorCode == JsNoError)
        {
            return true;
        }
    }
    return false;
}

HRESULT ChakraCoreHostScriptContext::ThrowIfFailed(HRESULT hr)
{
    if (FAILED(hr))
    {
        Js::ScriptContext* scriptContext = GetScriptContext();
        if (hr == E_OUTOFMEMORY)
        {
            Js::JavascriptError::ThrowOutOfMemoryError(scriptContext);
        }
        const char16* message = _u("Structured clone failed");
        switch (hr)
        {
        case E_SCA_UNSUPPORTED:
            message = _u("Object could not be cloned");
            break;
        case E_SCA_NEWVERSION:
            message = _u("Unsupported structured clone version");
            break;
        case E_SCA_DATACORRUPT:
            message = _u("Serialized data is corrupt");
            break;
        case E_SCA_TRANSFERABLE_NEUTERED:
            message = _u("Cannot clone a detached ArrayBuffer");
            break;
        case E_SCA_TRANSFERABLE_UNSUPPORTED:
            message = _u("Object in transfer list is not transferable");
            break;
        default:
            break;
        }
        Js::JavascriptError* error = scriptContext->GetLibrary()->CreateError();
        Js::JavascriptError::SetErrorMessageProperties(error, hr, message, scriptContext);
        Js::JavascriptExceptionOperators::Throw(error, scriptContext);
    }
    return S_OK;
}

// Ownership record (doc/memory-management.md section 3):
// Resource: ChakraCoreStreamWriter (native C++ heap via HeapNew in JsVarSerializer,
//   deleted by JsVarSerializerFree -> FreeSelf) + host-allocated output buffer `m_data`.
// Domain & allocation: `m_data` is allocated/grown strictly by the host callback
//   `reallocateBufferMemory(callbackState, oldBuffer, newSize, &actualAllocatedSize)`.
//   ChakraCore never frees `m_data`; on JsVarSerializerReleaseData the buffer pointer
//   and logical length are handed back to the host, which owns release via its paired
//   allocator. On OOM (`reallocateBufferMemory` returning nullptr or smaller buffer),
//   ExtendBuffer preserves `m_data` (oldBuffer) and returns nullptr so StreamWriter::Write
//   throws a recoverable Js::OutOfMemoryException instead of aborting the process.
// Thread/context: bound runtime script thread with active JsContextRef.
ChakraCoreStreamWriter::~ChakraCoreStreamWriter()
{
    if (m_serializerCore != nullptr)
    {
        HeapDelete(m_serializerCore);
        m_serializerCore = nullptr;
    }
}

byte * ChakraCoreStreamWriter::ExtendBuffer(byte *oldBuffer, size_t newSize, size_t *allocatedSize)
{
    size_t actualAllocatedSize = 0;
    byte* newBuffer = this->reallocateBufferMemory(this->callbackState, oldBuffer, newSize, &actualAllocatedSize);
    if (newBuffer == nullptr || actualAllocatedSize < newSize)
    {
        // Preserve oldBuffer in m_data so host can reclaim it; StreamWriter::Write
        // throws recoverable Js::OutOfMemoryException outside BEGIN_LEAVE_SCRIPT.
        return nullptr;
    }
    m_data = newBuffer;
    m_length = newSize;
    if (allocatedSize != nullptr)
    {
        *allocatedSize = actualAllocatedSize;
    }
    return m_data;
}

bool ChakraCoreStreamWriter::WriteHostObject(void* data)
{
    return this->writeHostObject(this->callbackState, data);
}

void ChakraCoreStreamWriter::SetSerializer(Js::SCACore::Serializer *s)
{
    m_serializerCore = s;
}

void ChakraCoreStreamWriter::WriteRawBytes(const void* source, size_t length)
{
    Assert(m_serializerCore);
    m_serializerCore->WriteRawBytes(source, length);
}

bool ChakraCoreStreamWriter::WriteValue(JsValueRef root)
{
    Assert(m_serializerCore);
    return m_serializerCore->WriteValue((Js::Var)root);
}

bool ChakraCoreStreamWriter::ReleaseData(byte** data, size_t *dataLength)
{
    if (m_data)
    {
        Assert(m_serializerCore);
        return m_serializerCore->Release(data, dataLength);
    }
    return false;
}

bool ChakraCoreStreamWriter::DetachArrayBuffer()
{
    Assert(m_serializerCore);
    return m_serializerCore->DetachArrayBuffer();
}

JsErrorCode ChakraCoreStreamWriter::SetTransferableVars(JsValueRef *transferableVars, size_t transferableVarsCount)
{
    Assert(m_serializerCore);
    HRESULT hr = m_serializerCore->SetTransferableVars((Js::Var *)transferableVars, transferableVarsCount);
    if (hr == S_OK)
    {
        return JsNoError;
    }
    else if (hr == E_SCA_TRANSFERABLE_UNSUPPORTED)
    {
        return JsTransferableNotSupported;
    }
    else if (hr == E_SCA_TRANSFERABLE_NEUTERED)
    {
        return JsTransferableAlreadyDetached;
    }
    return JsSerializerNotSupported;
}

void ChakraCoreStreamWriter::FreeSelf()
{
    HeapDelete(this);
}

ChakraHostDeserializerHandle::~ChakraHostDeserializerHandle()
{
    if (m_deserializer != nullptr)
    {
        HeapDelete(m_deserializer);
        m_deserializer = nullptr;
    }
}

void ChakraHostDeserializerHandle::SetDeserializer(Js::SCACore::Deserializer *deserializer)
{
    m_deserializer = deserializer;
}

bool ChakraHostDeserializerHandle::ReadRawBytes(size_t length, void **data)
{
    Assert(m_deserializer);
    return m_deserializer->ReadRawBytes(length, data);
}

bool ChakraHostDeserializerHandle::ReadBytes(size_t length, void **data)
{
    Assert(m_deserializer);
    return m_deserializer->ReadBytes(length, data);
}

JsValueRef ChakraHostDeserializerHandle::ReadValue()
{
    Assert(m_deserializer);
    return m_deserializer->ReadValue();
}

JsErrorCode ChakraHostDeserializerHandle::SetTransferableVars(JsValueRef *transferableVars, size_t transferableVarsCount)
{
    Assert(m_deserializer);
    HRESULT hr = m_deserializer->SetTransferableVars((Js::Var *)transferableVars, transferableVarsCount);
    if (hr == S_OK)
    {
        return JsNoError;
    }
    else if (hr == E_SCA_TRANSFERABLE_UNSUPPORTED)
    {
        return JsTransferableNotSupported;
    }
    else if (hr == E_SCA_TRANSFERABLE_NEUTERED)
    {
        return JsTransferableAlreadyDetached;
    }
    return JsSerializerNotSupported;
}


void ChakraHostDeserializerHandle::FreeSelf()
{
    HeapDelete(this);
}

Js::Var ChakraHostDeserializerHandle::ReadHostObject()
{
    return (Js::Var)this->readHostObject(this->callbackState);
}

Js::Var ChakraHostDeserializerHandle::GetSharedArrayBufferFromId(uint32 id)
{
    return (Js::Var)this->getSharedArrayBufferFromId(this->callbackState, id);
}

