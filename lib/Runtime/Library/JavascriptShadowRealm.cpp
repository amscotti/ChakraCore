//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#include "RuntimeLibraryPch.h"
#include "Language/SourceTextModuleRecord.h"

namespace Js
{
    namespace
    {
        class AutoShadowRealmHostScriptContext
        {
        private:
            HostScriptContext* pushedHostContext;

        public:
            explicit AutoShadowRealmHostScriptContext(ScriptContext* targetContext)
                : pushedHostContext(nullptr)
            {
                if (targetContext != nullptr && targetContext->GetHostScriptContext() != nullptr)
                {
                    HostScriptContext* hostCtx = targetContext->GetHostScriptContext();
                    if (SUCCEEDED(hostCtx->PushHostScriptContext()))
                    {
                        this->pushedHostContext = hostCtx;
                    }
                }
            }

            ~AutoShadowRealmHostScriptContext()
            {
                if (this->pushedHostContext != nullptr)
                {
                    this->pushedHostContext->PopHostScriptContext();
                }
            }
        };

        Var CreateFreshTypeError(ScriptContext* scriptContext, const char16* message)
        {
            JavascriptError* err = scriptContext->GetLibrary()->CreateTypeError();
            JavascriptError::SetErrorMessageProperties(err, E_FAIL, message, scriptContext);
            return err;
        }

        void __declspec(noreturn) ThrowFreshTypeError(ScriptContext* scriptContext, const char16* message)
        {
            Var err = CreateFreshTypeError(scriptContext, message);
            JavascriptExceptionOperators::Throw(err, scriptContext);
        }

        void __declspec(noreturn) ThrowFreshSyntaxError(ScriptContext* scriptContext, const char16* message)
        {
            JavascriptError* err = scriptContext->GetLibrary()->CreateSyntaxError();
            JavascriptError::SetErrorMessageProperties(err, E_FAIL, message, scriptContext);
            JavascriptExceptionOperators::Throw(err, scriptContext);
        }

        void RethrowIfFatalException(ScriptContext* scriptContext, JavascriptExceptionObject* excObj)
        {
            if (scriptContext == nullptr)
            {
                return;
            }
            ThreadContext* tc = scriptContext->GetThreadContext();
            if (tc == nullptr)
            {
                return;
            }
            if (excObj != nullptr &&
                (excObj == tc->GetPendingOOMErrorObject() ||
                 excObj == tc->GetPendingSOErrorObject()))
            {
                excObj = excObj->CloneIfStaticExceptionObject(scriptContext);
                JavascriptExceptionOperators::DoThrow(excObj, scriptContext);
            }
            if (tc->IsExecutionDisabled())
            {
                if (excObj != nullptr)
                {
                    JavascriptExceptionOperators::DoThrow(excObj, scriptContext);
                }
                tc->CheckScriptInterrupt();
            }
        }

        void CopyNameAndLength(
            JavascriptWrappedFunction* wrappedFn,
            RecyclableObject* targetObj,
            ScriptContext* destContext,
            ScriptContext* targetExecContext)
        {
            double lengthNum = 0.0;
            BOOL targetHasLength = JavascriptOperators::HasOwnProperty(targetObj, PropertyIds::length, targetExecContext, nullptr);
            if (targetHasLength)
            {
                Var targetLen = nullptr;
                if (JavascriptOperators::GetProperty(targetObj, targetObj, PropertyIds::length, &targetLen, targetExecContext))
                {
                    if (TaggedInt::Is(targetLen))
                    {
                        int32 lenInt = TaggedInt::ToInt32(targetLen);
                        if (lenInt > 0)
                        {
                            lengthNum = static_cast<double>(lenInt);
                        }
                    }
                    else if (JavascriptNumber::Is(targetLen))
                    {
                        double lenDouble = JavascriptNumber::GetValue(targetLen);
                        if (!JavascriptNumber::IsNan(lenDouble) && lenDouble > 0.0)
                        {
                            lengthNum = NumberUtilities::IsFinite(lenDouble) ? floor(lenDouble) : lenDouble;
                        }
                    }
                }
            }

            Var lengthVar = JavascriptNumber::NewInlined(lengthNum, destContext);

            Var targetName = nullptr;
            if (!JavascriptOperators::GetProperty(targetObj, targetObj, PropertyIds::name, &targetName, targetExecContext) ||
                !VarIs<JavascriptString>(targetName))
            {
                targetName = destContext->GetLibrary()->GetEmptyString();
            }
            else
            {
                targetName = CrossSite::MarshalVar(destContext, targetName);
            }

            wrappedFn->SetPropertyWithAttributes(PropertyIds::length, lengthVar, PropertyConfigurable, nullptr);
            wrappedFn->SetPropertyWithAttributes(PropertyIds::name, targetName, PropertyConfigurable, nullptr);
        }

        void ResolveCallerReferrer(
            ScriptContext* callerContext,
            ModuleRecordBase** outReferencingModule,
            DWORD_PTR* outSourceContext)
        {
            *outReferencingModule = nullptr;
            *outSourceContext = Constants::NoHostSourceContext;

            JavascriptStackWalker walker(callerContext);
            JavascriptFunction* caller = nullptr;
            while (walker.GetCaller(&caller) && caller != nullptr)
            {
                if (!caller->IsScriptFunction())
                {
                    continue;
                }

                FunctionBody* body = caller->GetFunctionBody();
                if (body == nullptr)
                {
                    continue;
                }

                if (body->IsES6ModuleCode())
                {
                    ScriptContext* moduleScriptContext = body->GetScriptContext();
                    *outReferencingModule = moduleScriptContext->GetLibrary()->GetModuleRecord(body->GetModuleID());
                    if (*outReferencingModule != nullptr)
                    {
                        return;
                    }
                }

                DWORD_PTR hostSourceContext = body->GetHostSourceContext();
                if (hostSourceContext != Constants::NoHostSourceContext)
                {
                    *outSourceContext = hostSourceContext;
                    return;
                }

                Utf8SourceInfo* sourceInfo = body->GetUtf8SourceInfo();
                if (sourceInfo != nullptr && sourceInfo->GetCallerUtf8SourceInfo() != nullptr)
                {
                    DWORD_PTR callerHostSourceContext = sourceInfo->GetCallerUtf8SourceInfo()->GetSourceContextInfo()->dwHostSourceContext;
                    if (callerHostSourceContext != Constants::NoHostSourceContext)
                    {
                        *outSourceContext = callerHostSourceContext;
                        return;
                    }
                }
            }
        }
    }

    ShadowRealmHostScriptContext::ShadowRealmHostScriptContext(ScriptContext* scriptContext)
        : HostScriptContext(scriptContext)
    {
    }

    void ShadowRealmHostScriptContext::Delete()
    {
        HeapDelete(this);
    }

    JavascriptLibrary* ShadowRealmHostScriptContext::ResolveDelegateHostLibrary()
    {
        ScriptContext* selfContext = this->GetScriptContext();
        if (selfContext == nullptr)
        {
            return nullptr;
        }

        JavascriptLibrary* selfLibrary = selfContext->GetLibrary();
        if (selfLibrary != nullptr)
        {
            RecyclerWeakReference<JavascriptLibrary>* weakDelegate = selfLibrary->GetShadowRealmHostDelegateWeakRef();
            if (weakDelegate != nullptr)
            {
                JavascriptLibrary* lib = weakDelegate->Get();
                if (lib != nullptr &&
                    lib->GetScriptContext() != nullptr &&
                    !lib->GetScriptContext()->IsClosed() &&
                    !lib->GetScriptContext()->IsShadowRealm() &&
                    lib->GetScriptContext()->GetHostScriptContext() != nullptr)
                {
                    return lib;
                }
            }
        }

        return nullptr;
    }

    HostScriptContext* ShadowRealmHostScriptContext::ResolveDelegateHostScriptContext()
    {
        JavascriptLibrary* delegateLib = this->ResolveDelegateHostLibrary();
        return (delegateLib != nullptr && delegateLib->GetScriptContext() != nullptr)
            ? delegateLib->GetScriptContext()->GetHostScriptContext()
            : nullptr;
    }

    HRESULT ShadowRealmHostScriptContext::GetPreviousHostScriptContext(__deref_out HostScriptContext** ppUnkCaller)
    {
        *ppUnkCaller = GetScriptContext()->GetThreadContext()->GetPreviousHostScriptContext();
        return NOERROR;
    }

    HRESULT ShadowRealmHostScriptContext::PushHostScriptContext()
    {
        GetScriptContext()->GetThreadContext()->PushHostScriptContext(this);
        return NOERROR;
    }

    void ShadowRealmHostScriptContext::PopHostScriptContext()
    {
        GetScriptContext()->GetThreadContext()->PopHostScriptContext();
    }

    HRESULT ShadowRealmHostScriptContext::SetCaller(IUnknown* punkNew, IUnknown** ppunkPrev)
    {
        return NOERROR;
    }

    HRESULT ShadowRealmHostScriptContext::GetDispatchExCaller(__deref_out void** dispatchExCaller)
    {
        *dispatchExCaller = nullptr;
        return NOERROR;
    }

    void ShadowRealmHostScriptContext::ReleaseDispatchExCaller(_In_ void* dispatchExCaller)
    {
    }

    Js::ModuleRoot* ShadowRealmHostScriptContext::GetModuleRoot(int moduleID)
    {
        return nullptr;
    }

    HRESULT ShadowRealmHostScriptContext::CheckCrossDomainScriptContext(_In_ Js::ScriptContext* scriptContext)
    {
        return S_OK;
    }

    HRESULT ShadowRealmHostScriptContext::GetHostContextUrl(_In_ DWORD_PTR hostSourceContext, _Out_ BSTR& pUrl)
    {
        return E_NOTIMPL;
    }

    BOOL ShadowRealmHostScriptContext::HasCaller()
    {
        return FALSE;
    }

    void ShadowRealmHostScriptContext::CleanDynamicCodeCache()
    {
    }

    HRESULT ShadowRealmHostScriptContext::VerifyDOMSecurity(Js::ScriptContext* targetContext, Js::Var obj)
    {
        return E_NOTIMPL;
    }

    HRESULT ShadowRealmHostScriptContext::CheckEvalRestriction()
    {
        return S_OK;
    }

    HRESULT ShadowRealmHostScriptContext::HostExceptionFromHRESULT(HRESULT hr, Js::Var* outError)
    {
        return E_NOTIMPL;
    }

    HRESULT ShadowRealmHostScriptContext::GetExternalJitData(ExternalJitData id, void* data)
    {
        return E_NOTIMPL;
    }

    HRESULT ShadowRealmHostScriptContext::SetDispatchInvoke(Js::JavascriptMethod dispatchInvoke)
    {
        return E_NOTIMPL;
    }

    HRESULT ShadowRealmHostScriptContext::EnqueuePromiseTask(Js::Var varTask)
    {
        JavascriptLibrary* hostLib = this->ResolveDelegateHostLibrary();
        if (hostLib == nullptr || !VarIs<RecyclableObject>(varTask))
        {
            return E_FAIL;
        }

        ShadowRealmPromiseTaskFunction* wrapper = hostLib->CreateShadowRealmPromiseTaskFunction(UnsafeVarTo<RecyclableObject>(varTask));
        hostLib->EnqueueTask(wrapper);
        return S_OK;
    }

    HRESULT ShadowRealmHostScriptContext::FetchImportedModule(
        Js::ModuleRecordBase* referencingModule,
        LPCOLESTR specifier,
        Js::Var attributes,
        Js::ModuleRecordBase** dependentModuleRecord)
    {
        HostScriptContext* delegate = this->ResolveDelegateHostScriptContext();
        if (delegate == nullptr)
        {
            return E_FAIL;
        }
        return delegate->FetchImportedModule(referencingModule, specifier, attributes, dependentModuleRecord);
    }

    HRESULT ShadowRealmHostScriptContext::FetchImportedModuleFromScript(
        DWORD_PTR dwReferencingSourceContext,
        LPCOLESTR specifier,
        Js::Var attributes,
        Js::ModuleRecordBase** dependentModuleRecord)
    {
        HostScriptContext* delegate = this->ResolveDelegateHostScriptContext();
        if (delegate == nullptr)
        {
            return E_FAIL;
        }
        return delegate->FetchImportedModuleFromScript(dwReferencingSourceContext, specifier, attributes, dependentModuleRecord);
    }

    HRESULT ShadowRealmHostScriptContext::NotifyHostAboutModuleReady(Js::ModuleRecordBase* referencingModule, Js::Var exceptionVar)
    {
        HostScriptContext* delegate = this->ResolveDelegateHostScriptContext();
        if (delegate == nullptr)
        {
            return E_FAIL;
        }
        return delegate->NotifyHostAboutModuleReady(referencingModule, exceptionVar);
    }

    HRESULT ShadowRealmHostScriptContext::InitializeImportMeta(Js::ModuleRecordBase* referencingModule, Js::Var importMetaObject)
    {
        HostScriptContext* delegate = this->ResolveDelegateHostScriptContext();
        if (delegate == nullptr)
        {
            return E_FAIL;
        }
        return delegate->InitializeImportMeta(referencingModule, importMetaObject);
    }

    bool ShadowRealmHostScriptContext::ReportModuleCompletion(Js::ModuleRecordBase* module, Js::Var exception)
    {
        HostScriptContext* delegate = this->ResolveDelegateHostScriptContext();
        if (delegate == nullptr)
        {
            return false;
        }
        return delegate->ReportModuleCompletion(module, exception);
    }

    HRESULT ShadowRealmHostScriptContext::ThrowIfFailed(HRESULT hr)
    {
        HostScriptContext* delegate = this->ResolveDelegateHostScriptContext();
        if (delegate == nullptr)
        {
            return hr;
        }
        return delegate->ThrowIfFailed(hr);
    }

    bool ShadowRealmHostScriptContext::SetCrossSiteForFunctionType(Js::JavascriptFunction* function)
    {
        return false;
    }

#if DBG_DUMP || defined(PROFILE_EXEC) || defined(PROFILE_MEM)
    void ShadowRealmHostScriptContext::EnsureParentInfo(Js::ScriptContext* scriptContext)
    {
    }
#endif

#if DBG
    bool ShadowRealmHostScriptContext::IsHostCrossSiteThunk(Js::JavascriptMethod address)
    {
        return false;
    }
#endif

    FunctionInfo JavascriptWrappedFunction::EntryInfo::Call(
        FORCE_NO_WRITE_BARRIER_TAG(JavascriptWrappedFunction::EntryCall),
        static_cast<FunctionInfo::Attributes>(FunctionInfo::DoNotProfile | FunctionInfo::ErrorOnNew));

    template <> bool VarIsImpl<JavascriptShadowRealm>(RecyclableObject* obj)
    {
        return JavascriptOperators::GetTypeId(obj) == TypeIds_ShadowRealm;
    }

    template <> bool VarIsImpl<JavascriptWrappedFunction>(RecyclableObject* obj)
    {
        return VarIs<JavascriptFunction>(obj) &&
            (VirtualTableInfo<JavascriptWrappedFunction>::HasVirtualTable(obj) ||
             VirtualTableInfo<CrossSiteObject<JavascriptWrappedFunction>>::HasVirtualTable(obj));
    }

    template <> bool VarIsImpl<ShadowRealmImportValueStepFunction>(RecyclableObject* obj)
    {
        return VarIs<JavascriptFunction>(obj) &&
            (VirtualTableInfo<ShadowRealmImportValueStepFunction>::HasVirtualTable(obj) ||
             VirtualTableInfo<CrossSiteObject<ShadowRealmImportValueStepFunction>>::HasVirtualTable(obj));
    }

    template <> bool VarIsImpl<ShadowRealmPromiseTaskFunction>(RecyclableObject* obj)
    {
        return VarIs<JavascriptFunction>(obj) &&
            (VirtualTableInfo<ShadowRealmPromiseTaskFunction>::HasVirtualTable(obj) ||
             VirtualTableInfo<CrossSiteObject<ShadowRealmPromiseTaskFunction>>::HasVirtualTable(obj));
    }

    JavascriptShadowRealm::JavascriptShadowRealm(DynamicType* type, JavascriptLibrary* realmLibrary)
        : DynamicObject(type)
        , realmLibrary(realmLibrary)
    {
    }

    BOOL JavascriptShadowRealm::GetDiagValueString(StringBuilder<ArenaAllocator>* stringBuilder, ScriptContext* requestContext)
    {
        stringBuilder->AppendCppLiteral(_u("[object ShadowRealm]"));
        return TRUE;
    }

    BOOL JavascriptShadowRealm::GetDiagTypeString(StringBuilder<ArenaAllocator>* stringBuilder, ScriptContext* requestContext)
    {
        stringBuilder->AppendCppLiteral(_u("ShadowRealm"));
        return TRUE;
    }

    Var JavascriptShadowRealm::NewInstance(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        JavascriptLibrary* library = scriptContext->GetLibrary();

        if (!(callInfo.Flags & CallFlags_New))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_ClassConstructorCannotBeCalledWithoutNew, _u("ShadowRealm"));
        }

        Var newTarget = args.HasNewTarget() ? args.GetNewTarget() : function;
        if (newTarget == nullptr || JavascriptOperators::IsUndefined(newTarget))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_ClassConstructorCannotBeCalledWithoutNew, _u("ShadowRealm"));
        }

        RecyclableObject* newTargetObject = VarTo<RecyclableObject>(newTarget);
        JavascriptShadowRealm* shadowRealm = library->CreateShadowRealm(nullptr);
        JavascriptOperators::OrdinaryCreateFromConstructor(newTargetObject, shadowRealm, library->GetShadowRealmPrototype(), scriptContext);

        ThreadContext* threadContext = scriptContext->GetThreadContext();
        AutoPtr<ScriptContext> evalContext(ScriptContext::New(threadContext));

        struct AutoShadowRealmContextCleanup
        {
            AutoPtr<ScriptContext>& contextPtr;
            Recycler* recycler;

            ~AutoShadowRealmContextCleanup()
            {
                if (this->contextPtr != nullptr)
                {
                    GlobalObject* globalObj = this->contextPtr->GetGlobalObject();
                    if (globalObj != nullptr)
                    {
                        this->recycler->RootRelease(globalObj);
                    }
                    if (!this->contextPtr->IsClosed())
                    {
                        this->contextPtr->MarkForClose();
                    }
                }
            }
        } cleanupGuard{ evalContext, scriptContext->GetRecycler() };

        evalContext->SetIsShadowRealm(true);
        evalContext->Initialize();

        ShadowRealmHostScriptContext* hostCtx = HeapNew(ShadowRealmHostScriptContext, evalContext);
        evalContext->SetHostScriptContext(hostCtx);

        JavascriptLibrary* evalLib = evalContext->GetLibrary();
        if (scriptContext->IsShadowRealm())
        {
            evalLib->SetShadowRealmHostDelegateWeakRef(library->GetShadowRealmHostDelegateWeakRef());
        }
        else
        {
            evalLib->SetShadowRealmHostDelegateWeakRef(
                evalContext->GetRecycler()->CreateWeakReferenceHandle<JavascriptLibrary>(library));
        }

        evalLib->GetEvalFunctionObject()->SetEntryPoint(&Js::GlobalObject::EntryEval);
        evalLib->GetFunctionConstructor()->SetEntryPoint(&Js::JavascriptFunction::NewInstance);

        evalContext.Detach();
        shadowRealm->SetRealmLibrary(evalLib);
        scriptContext->GetRecycler()->RootRelease(evalLib->GetGlobalObject());

        return shadowRealm;
    }

    RecyclableObject* JavascriptShadowRealm::CreateWrappedFunction(ScriptContext* destContext, ScriptContext* errorContext, RecyclableObject* target)
    {
        JavascriptWrappedFunction* wrappedFn = destContext->GetLibrary()->CreateWrappedFunction(target);

        try
        {
            ScriptContext* targetExecContext = target->GetScriptContext();
            if (targetExecContext == nullptr)
            {
                targetExecContext = destContext;
            }
            CopyNameAndLength(wrappedFn, target, destContext, targetExecContext);
        }
        catch (const JavascriptException& err)
        {
            RethrowIfFatalException(destContext, err.GetAndClear());
            ThrowFreshTypeError(errorContext, _u("Failed to wrap callable across ShadowRealm boundary"));
        }

        return wrappedFn;
    }

    Var JavascriptShadowRealm::GetWrappedValue(ScriptContext* destContext, ScriptContext* errorContext, Var value)
    {
        if (value == nullptr)
        {
            return destContext->GetLibrary()->GetUndefined();
        }

        if (!JavascriptOperators::IsObject(value))
        {
            return CrossSite::MarshalVar(destContext, value);
        }

        if (!JavascriptConversion::IsCallable(value))
        {
            ThrowFreshTypeError(errorContext, _u("ShadowRealm boundary only permits primitive values and callables"));
        }

        return CreateWrappedFunction(destContext, errorContext, VarTo<RecyclableObject>(value));
    }

    Var JavascriptShadowRealm::EntryEvaluate(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* callerContext = function->GetScriptContext();
        Assert(!(callInfo.Flags & CallFlags_New));

        Var thisArg = (args.Info.Count > 0) ? args[0] : callerContext->GetLibrary()->GetUndefined();
        if (!VarIs<JavascriptShadowRealm>(thisArg))
        {
            ThrowFreshTypeError(callerContext, _u("ShadowRealm.prototype.evaluate: 'this' is not a ShadowRealm object"));
        }

        JavascriptShadowRealm* shadowRealm = UnsafeVarTo<JavascriptShadowRealm>(thisArg);
        Var sourceArg = (args.Info.Count > 1) ? args[1] : callerContext->GetLibrary()->GetUndefined();
        if (!VarIs<JavascriptString>(sourceArg))
        {
            ThrowFreshTypeError(callerContext, _u("ShadowRealm.prototype.evaluate requires a string argument"));
        }

        JavascriptString* sourceString = UnsafeVarTo<JavascriptString>(sourceArg);
        JavascriptLibrary* evalLibrary = shadowRealm->GetRealmLibrary();
        ScriptContext* evalContext = (evalLibrary != nullptr) ? evalLibrary->GetScriptContext() : nullptr;
        if (evalContext == nullptr || evalContext->IsClosed())
        {
            ThrowFreshTypeError(callerContext, _u("ShadowRealm context is closed"));
        }

        ScriptFunction* evalFunc = nullptr;
        {
            AutoShadowRealmHostScriptContext hostGuard(evalContext);
            try
            {
                uint32 grfscr = fscrReturnExpression | fscrEval | fscrEvalCode | fscrGlobalCode;
                evalFunc = GlobalObject::DefaultEvalHelper(
                    evalContext,
                    sourceString->GetSz(),
                    sourceString->GetLength(),
                    kmodGlobal,
                    grfscr,
                    Constants::EvalCode,
                    FALSE,
                    TRUE,
                    FALSE);
            }
            catch (const JavascriptException& err)
            {
                RethrowIfFatalException(evalContext, err.GetAndClear());
                ThrowFreshSyntaxError(callerContext, _u("SyntaxError in ShadowRealm.prototype.evaluate"));
            }
        }

        if (evalFunc == nullptr)
        {
            return callerContext->GetLibrary()->GetUndefined();
        }

        Var evalResult = evalLibrary->GetUndefined();
        {
            AutoShadowRealmHostScriptContext hostGuard(evalContext);
            try
            {
                GlobalObject* globalThis = evalLibrary->GetGlobalObject();
                Var globalThisVar = globalThis;
                evalResult = globalThis->ExecuteEvalParsedFunction(
                    evalFunc,
                    (FrameDisplay*)&NullFrameDisplay,
                    globalThisVar,
                    evalContext,
                    false,
                    false,
                    false);
            }
            catch (const JavascriptException& err)
            {
                RethrowIfFatalException(evalContext, err.GetAndClear());
                ThrowFreshTypeError(callerContext, _u("Abrupt completion in ShadowRealm.prototype.evaluate"));
            }
        }

        return GetWrappedValue(callerContext, callerContext, evalResult);
    }

    Var JavascriptShadowRealm::EntryImportValue(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* callerContext = function->GetScriptContext();
        Assert(!(callInfo.Flags & CallFlags_New));

        Var thisArg = (args.Info.Count > 0) ? args[0] : callerContext->GetLibrary()->GetUndefined();
        if (!VarIs<JavascriptShadowRealm>(thisArg))
        {
            ThrowFreshTypeError(callerContext, _u("ShadowRealm.prototype.importValue: 'this' is not a ShadowRealm object"));
        }

        JavascriptShadowRealm* shadowRealm = UnsafeVarTo<JavascriptShadowRealm>(thisArg);
        Var specifierArg = (args.Info.Count > 1) ? args[1] : callerContext->GetLibrary()->GetUndefined();
        JavascriptString* specifierString = JavascriptConversion::ToString(specifierArg, callerContext);

        Var exportNameArg = (args.Info.Count > 2) ? args[2] : callerContext->GetLibrary()->GetUndefined();
        if (!VarIs<JavascriptString>(exportNameArg))
        {
            ThrowFreshTypeError(callerContext, _u("ShadowRealm.prototype.importValue requires a string exportName"));
        }
        JavascriptString* exportName = UnsafeVarTo<JavascriptString>(exportNameArg);

        JavascriptPromise* callerPromise = JavascriptPromise::CreateEnginePromise(callerContext);
        JavascriptLibrary* evalLibrary = shadowRealm->GetRealmLibrary();
        ScriptContext* evalContext = (evalLibrary != nullptr) ? evalLibrary->GetScriptContext() : nullptr;
        if (evalContext == nullptr || evalContext->IsClosed())
        {
            callerPromise->Reject(CreateFreshTypeError(callerContext, _u("ShadowRealm context is closed")), callerContext);
            return callerPromise;
        }

        ModuleRecordBase* referencingModule = nullptr;
        DWORD_PTR dwReferencingSourceContext = Constants::NoHostSourceContext;
        ResolveCallerReferrer(callerContext, &referencingModule, &dwReferencingSourceContext);

        JavascriptString* evalSpecifier = VarTo<JavascriptString>(CrossSite::MarshalVar(evalContext, specifierString));
        LPCOLESTR moduleName = evalSpecifier->GetSz();

        ModuleRecordBase* moduleRecordBase = nullptr;
        HRESULT hr = S_OK;
        {
            AutoShadowRealmHostScriptContext hostGuard(evalContext);
            BEGIN_LEAVE_SCRIPT(evalContext);
            BEGIN_TRANSLATE_TO_HRESULT(static_cast<ExceptionType>(ExceptionType_OutOfMemory | ExceptionType_StackOverflow));
            if (referencingModule != nullptr)
            {
                hr = evalContext->GetHostScriptContext()->FetchImportedModule(referencingModule, moduleName, nullptr, &moduleRecordBase);
            }
            else
            {
                DWORD_PTR sourceCtx = (dwReferencingSourceContext != Constants::NoHostSourceContext) ? dwReferencingSourceContext : 0;
                hr = evalContext->GetHostScriptContext()->FetchImportedModuleFromScript(sourceCtx, moduleName, nullptr, &moduleRecordBase);
            }
            END_TRANSLATE_EXCEPTION_TO_HRESULT(hr);
            END_LEAVE_SCRIPT(evalContext);
        }

        if (FAILED(hr) || moduleRecordBase == nullptr || !SourceTextModuleRecord::Is(moduleRecordBase))
        {
            if (evalContext->HasRecordedException())
            {
                evalContext->GetAndClearRecordedException();
            }
            callerPromise->Reject(CreateFreshTypeError(callerContext, _u("Failed to import module into ShadowRealm")), callerContext);
            return callerPromise;
        }

        SourceTextModuleRecord* moduleRecord = SourceTextModuleRecord::FromHost(moduleRecordBase);
        if (moduleRecord->GetErrorObject() != nullptr)
        {
            callerPromise->Reject(CreateFreshTypeError(callerContext, _u("Module failed in ShadowRealm")), callerContext);
            return callerPromise;
        }

        Var innerPromiseVar = nullptr;
        {
            AutoShadowRealmHostScriptContext hostGuard(evalContext);
            if (moduleRecord->WasEvaluated())
            {
                innerPromiseVar = SourceTextModuleRecord::ResolveOrRejectDynamicImportPromise(
                    true,
                    moduleRecord->GetNamespace(),
                    evalContext,
                    moduleRecord);
            }
            else
            {
                innerPromiseVar = moduleRecord->PostProcessDynamicModuleImport();
            }
        }

        if (!VarIs<JavascriptPromise>(innerPromiseVar))
        {
            callerPromise->Reject(CreateFreshTypeError(callerContext, _u("Failed to resolve imported module in ShadowRealm")), callerContext);
            return callerPromise;
        }

        JavascriptPromise* innerPromise = UnsafeVarTo<JavascriptPromise>(innerPromiseVar);
        ShadowRealmImportValueStepFunction* onFulfilled =
            callerContext->GetLibrary()->CreateShadowRealmImportValueStepFunction(callerPromise, exportName, false);
        ShadowRealmImportValueStepFunction* onRejected =
            callerContext->GetLibrary()->CreateShadowRealmImportValueStepFunction(callerPromise, exportName, true);

        JavascriptPromise::PerformPromiseThen(
            innerPromise,
            JavascriptPromise::UnusedPromiseCapability(evalContext),
            onFulfilled,
            onRejected,
            evalContext);

        return callerPromise;
    }

    JavascriptWrappedFunction::JavascriptWrappedFunction(
        DynamicType* type,
        FunctionInfo* functionInfo,
        RecyclableObject* targetFunction)
        : JavascriptFunction(type, functionInfo)
        , wrappedTargetFunction(targetFunction)
    {
    }

    Var JavascriptWrappedFunction::EntryCall(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        JavascriptWrappedFunction* wrappedFn = VarTo<JavascriptWrappedFunction>(function);
        ScriptContext* callerContext = wrappedFn->GetScriptContext();

        if (callInfo.Flags & CallFlags_New)
        {
            ThrowFreshTypeError(callerContext, _u("WrappedFunction is not a constructor"));
        }

        RecyclableObject* target = wrappedFn->GetWrappedTargetFunction();
        ScriptContext* targetContext = nullptr;
        try
        {
            targetContext = JavascriptOperators::GetFunctionRealm(target, callerContext);
        }
        catch (const JavascriptException& err)
        {
            RethrowIfFatalException(callerContext, err.GetAndClear());
            ThrowFreshTypeError(callerContext, _u("Target function of WrappedFunction is inaccessible"));
        }

        if (targetContext == nullptr || targetContext->IsClosed())
        {
            ThrowFreshTypeError(callerContext, _u("Target realm of WrappedFunction is unavailable"));
        }

        const uint32 argCount = args.Info.Count;
        Var stackValues[32];
        Var* wrappedValues = stackValues;
        if (argCount > _countof(stackValues))
        {
            Field(Var)* heapWrappedValues = RecyclerNewArrayZ(callerContext->GetRecycler(), Field(Var), argCount);
            if (argCount == 0)
            {
                heapWrappedValues[0] = targetContext->GetLibrary()->GetUndefined();
            }
            else
            {
                heapWrappedValues[0] = JavascriptShadowRealm::GetWrappedValue(targetContext, callerContext, args.Values[0]);
                for (uint32 i = 1; i < argCount; ++i)
                {
                    heapWrappedValues[i] = JavascriptShadowRealm::GetWrappedValue(targetContext, callerContext, args.Values[i]);
                }
            }
            wrappedValues = unsafe_write_barrier_cast<Var*>(heapWrappedValues);
        }
        else if (argCount == 0)
        {
            stackValues[0] = targetContext->GetLibrary()->GetUndefined();
        }
        else
        {
            wrappedValues[0] = JavascriptShadowRealm::GetWrappedValue(targetContext, callerContext, args.Values[0]);
            for (uint32 i = 1; i < argCount; ++i)
            {
                wrappedValues[i] = JavascriptShadowRealm::GetWrappedValue(targetContext, callerContext, args.Values[i]);
            }
        }

        const uint32 callCount = (argCount > 0) ? argCount : 1;
        Var targetResult = targetContext->GetLibrary()->GetUndefined();
        {
            AutoShadowRealmHostScriptContext hostGuard(targetContext);
            try
            {
                BEGIN_SAFE_REENTRANT_CALL(callerContext->GetThreadContext())
                {
                    targetResult = JavascriptFunction::CallFunction<true>(
                        target,
                        target->GetEntryPoint(),
                        Arguments(CallInfo(CallFlags_Value, callCount), wrappedValues));
                }
                END_SAFE_REENTRANT_CALL
            }
            catch (const JavascriptException& err)
            {
                RethrowIfFatalException(targetContext, err.GetAndClear());
                ThrowFreshTypeError(callerContext, _u("Abrupt completion in WrappedFunction call"));
            }
        }

        return JavascriptShadowRealm::GetWrappedValue(callerContext, callerContext, targetResult);
    }

    ShadowRealmImportValueStepFunction::ShadowRealmImportValueStepFunction(
        DynamicType* type,
        FunctionInfo* functionInfo,
        JavascriptPromise* targetPromise,
        JavascriptString* exportName,
        bool isReject)
        : RuntimeFunction(type, functionInfo)
        , targetPromise(targetPromise)
        , exportName(exportName)
        , isReject(isReject)
    {
    }

    Var ShadowRealmImportValueStepFunction::EntryStep(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ShadowRealmImportValueStepFunction* stepFn = VarTo<ShadowRealmImportValueStepFunction>(function);
        JavascriptPromise* targetPromise = stepFn->targetPromise;
        ScriptContext* callerContext = targetPromise->GetScriptContext();
        if (callerContext == nullptr || callerContext->IsClosed())
        {
            return function->GetLibrary()->GetUndefined();
        }

        if (stepFn->isReject)
        {
            AutoShadowRealmHostScriptContext hostGuard(callerContext);
            targetPromise->Reject(CreateFreshTypeError(callerContext, _u("Module import failed in ShadowRealm")), callerContext);
            return callerContext->GetLibrary()->GetUndefined();
        }

        Var nsVar = (args.Info.Count > 1) ? args[1] : callerContext->GetLibrary()->GetUndefined();
        if (!VarIs<RecyclableObject>(nsVar))
        {
            AutoShadowRealmHostScriptContext hostGuard(callerContext);
            targetPromise->Reject(CreateFreshTypeError(callerContext, _u("Invalid module namespace in ShadowRealm")), callerContext);
            return callerContext->GetLibrary()->GetUndefined();
        }

        RecyclableObject* nsObj = UnsafeVarTo<RecyclableObject>(nsVar);
        PropertyRecord const* exportPropRecord = nullptr;
        callerContext->GetOrAddPropertyRecord(stepFn->exportName->GetSz(), stepFn->exportName->GetLength(), &exportPropRecord);
        PropertyId exportPropId = (exportPropRecord != nullptr) ? exportPropRecord->GetPropertyId() : Constants::NoProperty;

        Var wrappedResult = nullptr;
        try
        {
            if (exportPropId == Constants::NoProperty || !nsObj->HasOwnProperty(exportPropId))
            {
                AutoShadowRealmHostScriptContext hostGuard(callerContext);
                targetPromise->Reject(CreateFreshTypeError(callerContext, _u("Exported binding not found in ShadowRealm module")), callerContext);
                return callerContext->GetLibrary()->GetUndefined();
            }

            ScriptContext* nsContext = nsObj->GetScriptContext();
            Var exportVal = nullptr;
            if (!JavascriptOperators::GetProperty(nsObj, nsObj, exportPropId, &exportVal, nsContext))
            {
                exportVal = nsContext->GetLibrary()->GetUndefined();
            }

            wrappedResult = JavascriptShadowRealm::GetWrappedValue(callerContext, callerContext, exportVal);
        }
        catch (const JavascriptException& err)
        {
            RethrowIfFatalException(callerContext, err.GetAndClear());
            AutoShadowRealmHostScriptContext hostGuard(callerContext);
            targetPromise->Reject(CreateFreshTypeError(callerContext, _u("Failed to access or wrap export in ShadowRealm.prototype.importValue")), callerContext);
            return callerContext->GetLibrary()->GetUndefined();
        }

        AutoShadowRealmHostScriptContext hostGuard(callerContext);
        targetPromise->Resolve(wrappedResult, callerContext);
        return callerContext->GetLibrary()->GetUndefined();
    }

    ShadowRealmPromiseTaskFunction::ShadowRealmPromiseTaskFunction(
        DynamicType* type,
        FunctionInfo* functionInfo,
        RecyclableObject* innerTask)
        : RuntimeFunction(type, functionInfo)
        , innerTask(innerTask)
    {
    }

    Var ShadowRealmPromiseTaskFunction::EntryTask(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ShadowRealmPromiseTaskFunction* taskFn = VarTo<ShadowRealmPromiseTaskFunction>(function);
        RecyclableObject* task = taskFn->innerTask;
        if (task == nullptr)
        {
            return function->GetLibrary()->GetUndefined();
        }

        ScriptContext* taskContext = task->GetScriptContext();
        if (taskContext == nullptr || taskContext->IsClosed())
        {
            return function->GetLibrary()->GetUndefined();
        }

        AutoShadowRealmHostScriptContext hostGuard(taskContext);
        Var undef = taskContext->GetLibrary()->GetUndefined();
        BEGIN_SAFE_REENTRANT_CALL(taskContext->GetThreadContext())
        {
            JavascriptFunction::CallFunction<true>(
                task,
                task->GetEntryPoint(),
                Arguments(CallInfo(CallFlags_Value, 1), &undef));
        }
        END_SAFE_REENTRANT_CALL
        return function->GetLibrary()->GetUndefined();
    }

#if ENABLE_TTD
    namespace
    {
        void TTDRejectLiveShadowRealm(const char* /* objectKind */)
        {
            TTDAssert(false, "TTD snapshot/replay does not support live ShadowRealm objects/realms: the ShadowRealm inner ScriptContext is not part of the TTD context list. Avoid taking a TTD snapshot with a live ShadowRealm realm or disable ShadowRealm for that recording.");
        }
    }

    void JavascriptShadowRealm::MarkVisitKindSpecificPtrs(TTD::SnapshotExtractor* extractor)
    {
        TTDRejectLiveShadowRealm("JavascriptShadowRealm");
    }

    TTD::NSSnapObjects::SnapObjectType JavascriptShadowRealm::GetSnapTag_TTD() const
    {
        TTDRejectLiveShadowRealm("JavascriptShadowRealm");
        return TTD::NSSnapObjects::SnapObjectType::SnapDynamicObject;
    }

    void JavascriptShadowRealm::ExtractSnapObjectDataInto(TTD::NSSnapObjects::SnapObject* objData, TTD::SlabAllocator& alloc)
    {
        TTDRejectLiveShadowRealm("JavascriptShadowRealm");
    }

    void JavascriptWrappedFunction::MarkVisitKindSpecificPtrs(TTD::SnapshotExtractor* extractor)
    {
        TTDRejectLiveShadowRealm("JavascriptWrappedFunction");
    }

    TTD::NSSnapObjects::SnapObjectType JavascriptWrappedFunction::GetSnapTag_TTD() const
    {
        TTDRejectLiveShadowRealm("JavascriptWrappedFunction");
        return TTD::NSSnapObjects::SnapObjectType::SnapRuntimeFunctionObject;
    }

    void JavascriptWrappedFunction::ExtractSnapObjectDataInto(TTD::NSSnapObjects::SnapObject* objData, TTD::SlabAllocator& alloc)
    {
        TTDRejectLiveShadowRealm("JavascriptWrappedFunction");
    }

    void ShadowRealmImportValueStepFunction::MarkVisitKindSpecificPtrs(TTD::SnapshotExtractor* extractor)
    {
        TTDRejectLiveShadowRealm("ShadowRealmImportValueStepFunction");
    }

    TTD::NSSnapObjects::SnapObjectType ShadowRealmImportValueStepFunction::GetSnapTag_TTD() const
    {
        TTDRejectLiveShadowRealm("ShadowRealmImportValueStepFunction");
        return TTD::NSSnapObjects::SnapObjectType::SnapRuntimeFunctionObject;
    }

    void ShadowRealmImportValueStepFunction::ExtractSnapObjectDataInto(TTD::NSSnapObjects::SnapObject* objData, TTD::SlabAllocator& alloc)
    {
        TTDRejectLiveShadowRealm("ShadowRealmImportValueStepFunction");
    }

    void ShadowRealmPromiseTaskFunction::MarkVisitKindSpecificPtrs(TTD::SnapshotExtractor* extractor)
    {
        TTDRejectLiveShadowRealm("ShadowRealmPromiseTaskFunction");
    }

    TTD::NSSnapObjects::SnapObjectType ShadowRealmPromiseTaskFunction::GetSnapTag_TTD() const
    {
        TTDRejectLiveShadowRealm("ShadowRealmPromiseTaskFunction");
        return TTD::NSSnapObjects::SnapObjectType::SnapRuntimeFunctionObject;
    }

    void ShadowRealmPromiseTaskFunction::ExtractSnapObjectDataInto(TTD::NSSnapObjects::SnapObject* objData, TTD::SlabAllocator& alloc)
    {
        TTDRejectLiveShadowRealm("ShadowRealmPromiseTaskFunction");
    }
#endif
}
