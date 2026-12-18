//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#include "RuntimeLanguagePch.h"
#include "Types/PropertyIndexRanges.h"
#include "Types/SimpleDictionaryPropertyDescriptor.h"
#include "Types/SimpleDictionaryTypeHandler.h"
#include "ModuleNamespace.h"
#include "Library/JavascriptPromise.h"
#include <atomic>

namespace Js
{
    const uint32 ModuleRecordBase::ModuleMagicNumber = *(const uint32*)"Mode";

    SourceTextModuleRecord::SourceTextModuleRecord(ScriptContext* scriptContext) :
        ModuleRecordBase(scriptContext->GetLibrary()),
        scriptContext(scriptContext),
        parseTree(nullptr),
        parser(nullptr),
        pSourceInfo(nullptr),
        rootFunction(nullptr),
        requestedModuleList(nullptr),
        importRecordList(nullptr),
        localExportRecordList(nullptr),
        indirectExportRecordList(nullptr),
        starExportRecordList(nullptr),
        childrenModuleSet(nullptr),
        parentModuleList(nullptr),
        asyncParentModules(nullptr),
        cycleMembers(nullptr),
        cycleRoot(nullptr),
        localExportMapByExportName(nullptr),
        localExportMapByLocalName(nullptr),
        localExportIndexList(nullptr),
        normalizedSpecifier(nullptr),
        errorObject(nullptr),
        hostDefined(nullptr),
        exportedNames(nullptr),
        resolvedExportMap(nullptr),
        localExportSlots(nullptr),
        moduleId(InvalidModuleIndex),
        localSlotCount(InvalidSlotCount),
        promise(nullptr),
        asyncEvaluationPromise(nullptr),
        pendingDeferredPromises(nullptr),
        pendingSourcePromises(nullptr),
        importMetaObject(nullptr),
        localExportCount(0),
        awaitedModules(0),
        dfsIndex(0),
        dfsAncestorIndex(0),
        asyncEvaluationOrder(0),
        syntheticEvalTrampoline(nullptr),
        syntheticEvalCallbackFn(nullptr),
        syntheticCallbackState(nullptr)
    {
        namespaceRecord.module = this;
        namespaceRecord.bindingName = ModuleRecordBase::NamespaceBindingPropertyId;
        deferredNamespaceRecord.module = this;
        deferredNamespaceRecord.bindingName = ModuleRecordBase::DeferredNamespaceBindingPropertyId;
        sourceRecord.module = this;
        sourceRecord.bindingName = ModuleRecordBase::SourceBindingPropertyId;
    }

    SourceTextModuleRecord* SourceTextModuleRecord::Create(ScriptContext* scriptContext)
    {
        Recycler* recycler = scriptContext->GetRecycler();
        SourceTextModuleRecord* childModuleRecord;
        childModuleRecord = RecyclerNewFinalized(recycler, Js::SourceTextModuleRecord, scriptContext);
        // There is no real reference to lifetime management in ecmascript
        // The life time of a module record should be controlled by the module registry as defined in WHATWG module loader spec
        // in practice the modulerecord lifetime should be the same as the scriptcontext so it could be retrieved for the same
        // site. Host might hold a reference to the module as well after initializing the module.
        // In our implementation, we'll use the moduleId in bytecode to identify the module.
        childModuleRecord->moduleId = scriptContext->GetLibrary()->EnsureModuleRecordList()->Add(childModuleRecord);

        return childModuleRecord;
    }

    // Ownership record (doc/memory-management.md section 3) for synthetic modules:
    // - Resource: Recycler-allocated SourceTextModuleRecord rooted in
    //   ScriptContext::GetLibrary()->EnsureModuleRecordList() (same lifetime as
    //   parsed SourceTextModuleRecords) plus RecyclerNewArray Field(Var)
    //   localExportSlots (write-barriered, traced by Recycler).
    // - Arena metadata: localExportMapByExportName, localExportMapByLocalName,
    //   localExportIndexList, resolvedExportMap live in scriptContext->GeneralAllocator()
    //   (same ScriptContext lifetime).
    // - Host pointers: syntheticEvalCallbackFn and syntheticCallbackState are
    //   non-GC opaque host pointers (FieldNoBarrier); the host must keep them
    //   valid while the module may evaluate.
    SourceTextModuleRecord* SourceTextModuleRecord::CreateSynthetic(
        ScriptContext* scriptContext,
        Var specifier,
        const PropertyId* exportNameIds,
        uint exportNameCount,
        SyntheticModuleEvalTrampoline evalTrampoline,
        void* evalCallbackFn,
        void* evalCallbackState)
    {
        SourceTextModuleRecord* mod = SourceTextModuleRecord::Create(scriptContext);
        Recycler* recycler = scriptContext->GetRecycler();
        ArenaAllocator* allocator = scriptContext->GeneralAllocator();

        mod->SetSpecifier(specifier);
        mod->isSynthetic = true;
        mod->syntheticEvalTrampoline = evalTrampoline;
        mod->syntheticEvalCallbackFn = evalCallbackFn;
        mod->syntheticCallbackState = evalCallbackState;

        mod->localExportMapByExportName = Anew(allocator, LocalExportMap, allocator);
        mod->localExportMapByLocalName = Anew(allocator, LocalExportMap, allocator);
        mod->localExportIndexList = Anew(allocator, LocalExportIndexList, allocator);
        mod->resolvedExportMap = Anew(allocator, ResolvedExportMap, allocator);

        for (uint i = 0; i < exportNameCount; ++i)
        {
            PropertyId pid = exportNameIds[i];
            mod->localExportMapByExportName->Add(pid, i);
            mod->localExportMapByLocalName->Add(pid, i);
            mod->localExportIndexList->Add(pid);
            mod->resolvedExportMap->AddNew(pid, { mod, pid });
        }

        Var undefValue = scriptContext->GetLibrary()->GetUndefined();
        mod->localExportSlots = RecyclerNewArray(recycler, Field(Var), exportNameCount + 3);
        for (uint i = 0; i < exportNameCount; ++i)
        {
            mod->localExportSlots[i] = undefValue;
        }
        mod->localExportSlots[exportNameCount] = nullptr;
        mod->localExportSlots[exportNameCount + 1] = nullptr;
        mod->localExportSlots[exportNameCount + 2] = nullptr;
        mod->localExportCount = exportNameCount;
        mod->localSlotCount = exportNameCount + 1;

#if ENABLE_NATIVE_CODEGEN
        if (JITManager::GetJITManager()->IsOOPJITEnabled() && JITManager::GetJITManager()->IsConnected())
        {
            PSCRIPTCONTEXT_HANDLE remoteScriptContext = scriptContext->GetRemoteScriptAddr(false);
            if (remoteScriptContext)
            {
                HRESULT hr = JITManager::GetJITManager()->AddModuleRecordInfo(
                    remoteScriptContext,
                    mod->GetModuleId(),
                    (intptr_t)mod->GetLocalExportSlots());
                JITManager::HandleServerCallResult(hr, RemoteCallType::StateUpdate);
            }
        }
#endif

        mod->SetWasParsed();
        mod->SetParentsNotified();
        return mod;
    }

    bool SourceTextModuleRecord::SetSyntheticExport(PropertyId exportNameId, Var exportValue)
    {
        if (!isSynthetic || localExportSlots == nullptr || localExportMapByExportName == nullptr)
        {
            return false;
        }
        uint slotIndex = InvalidSlotIndex;
        if (!localExportMapByExportName->TryGetValue(exportNameId, &slotIndex))
        {
            return false;
        }
        Assert(slotIndex < localSlotCount);
        localExportSlots[slotIndex] = exportValue;
        return true;
    }

    void SourceTextModuleRecord::Finalize(bool isShutdown)
    {
        parseTree = nullptr;
        requestedModuleList = nullptr;
        importRecordList = nullptr;
        localExportRecordList = nullptr;
        indirectExportRecordList = nullptr;
        starExportRecordList = nullptr;
        parentModuleList = nullptr;
        asyncParentModules = nullptr;
        cycleMembers = nullptr;
        cycleRoot = nullptr;
        asyncEvaluationPromise = nullptr;
        pendingDeferredPromises = nullptr;
        pendingSourcePromises = nullptr;
        if (!isShutdown)
        {
            AdeleteUnlessNull(scriptContext->GeneralAllocator(), parser);
            AdeleteUnlessNull(scriptContext->GeneralAllocator(), childrenModuleSet);
        }
    }

    HRESULT SourceTextModuleRecord::ParseSource(__in_bcount(sourceLength) byte* sourceText, uint32 sourceLength, SRCINFO * srcInfo, Var* exceptionVar, bool isUtf8)
    {
        Assert(!wasParsed || sourceText == nullptr);
        Assert(parser == nullptr);
        Assert(exceptionVar != nullptr);
        HRESULT hr = NOERROR;

        // Return if loading failure has been reported
        if (sourceText == nullptr && wasParsed)
        {
            return hr;
        }

        ScriptContext* scriptContext = GetScriptContext();
        CompileScriptException se;
        ArenaAllocator* allocator = scriptContext->GeneralAllocator();
        *exceptionVar = nullptr;
        if (!scriptContext->GetConfig()->IsES6ModuleEnabled())
        {
            JavascriptError *pError = scriptContext->GetLibrary()->CreateError();
            JavascriptError::SetErrorMessageProperties(pError, hr, _u("ES6Module not supported"), scriptContext);
            *exceptionVar = pError;
            return E_NOTIMPL;
        }

        // Mark module as root module if it currently has no parents
        // Note, if there are circular imports it may gain parents later
        if (parentModuleList == nullptr && promise == nullptr && !HasPendingDeferredDynamicImports() && !HasPendingSourceDynamicImports())
        {
            SetIsRootModule();
        }

        // Host indicates that the current module failed to load.
        if (sourceText == nullptr)
        {
            Assert(sourceLength == 0);
            OUTPUT_TRACE_DEBUGONLY(Js::ModulePhase, _u("Failed to load: %s\n"), this->GetSpecifierSz());
            hr = E_FAIL;

            if (this->errorObject != nullptr)
            {
                *exceptionVar = this->errorObject;
            }
            else
            {
                // We cannot just use the buffer in the specifier string - need to make a copy here.
                const char16* moduleName = this->GetSpecifierSz();
                size_t length = wcslen(moduleName);
                char16* allocatedString = RecyclerNewArrayLeaf(scriptContext->GetRecycler(), char16, length + 1);
                wmemcpy_s(allocatedString, length + 1, moduleName, length);
                allocatedString[length] = _u('\0');

                JavascriptError *pError = scriptContext->GetLibrary()->CreateURIError();
                JavascriptError::SetErrorMessageProperties(pError, hr, allocatedString, scriptContext);
                *exceptionVar = pError;
            }
        }
        else
        {
            OUTPUT_TRACE_DEBUGONLY(Js::ModulePhase, _u("ParseSource(%s)\n"), this->GetSpecifierSz());
            try
            {
                AUTO_NESTED_HANDLED_EXCEPTION_TYPE((ExceptionType)(ExceptionType_OutOfMemory | ExceptionType_StackOverflow));
                this->parser = Anew(allocator, Parser, scriptContext);
                srcInfo->moduleID = moduleId;

                LoadScriptFlag loadScriptFlag = (LoadScriptFlag)(LoadScriptFlag_Expression | LoadScriptFlag_Module |
                    LoadScriptFlag_disableAsmJs | (isUtf8 ? LoadScriptFlag_Utf8Source : LoadScriptFlag_None));

                Utf8SourceInfo* pResultSourceInfo = nullptr;
                this->parseTree = scriptContext->ParseScript(parser, sourceText,
                    sourceLength, srcInfo, &se, &pResultSourceInfo, Constants::ModuleCode,
                    loadScriptFlag, &sourceIndex, nullptr);
                this->pSourceInfo = pResultSourceInfo;
            }
            catch (Js::OutOfMemoryException)
            {
                hr = E_OUTOFMEMORY;
            }
            catch (Js::StackOverflowException)
            {
                hr = VBSERR_OutOfStack;
            }

            if (FAILED(hr))
            {
                se.ProcessError(nullptr, hr, nullptr);
            }
            else if (parseTree == nullptr)
            {
                hr = E_FAIL;
            }
            else
            {
                hr = PostParseProcess();
                if (hr == S_OK && this->errorObject != nullptr && this->hadNotifyHostReady)
                {
                    // This would be the case where the child module got error and current module has notified error already.
                    if (*exceptionVar == nullptr)
                    {
                        *exceptionVar = this->errorObject;
                    }

                    // Fall through to unified error cleanup (parser deletion, dynamic promise rejection, parent notification).
                    hr = E_FAIL;
                }
            }
        }

        if (FAILED(hr))
        {
            if (*exceptionVar == nullptr)
            {
                if (this->errorObject != nullptr)
                {
                    // A failed dependency fetch (e.g. import attributes the host cannot serve) records the load error on
                    // the module; surface it instead of synthesizing one from an empty compile error.
                    *exceptionVar = this->errorObject;
                }
                else
                {
                    const WCHAR * sourceUrl = this->GetSpecifierSz();

                    *exceptionVar = JavascriptError::CreateFromCompileScriptException(scriptContext, &se, sourceUrl);
                }
            }
            // Cleanup in case of error.
            this->ReleaseParserResourcesForHierarchy();
            if (this->parser)
            {
                this->parseTree = nullptr;
                Adelete(allocator, this->parser);
                this->parser = nullptr;
            }
            if (this->errorObject == nullptr)
            {
                this->errorObject = *exceptionVar;
            }

            if (this->promise != nullptr)
            {
                SourceTextModuleRecord::ResolveOrRejectDynamicImportPromise(false, this->errorObject, this->scriptContext, this, false);
            }
            RejectPendingDeferredDynamicImports(this->errorObject);
            RejectPendingSourceDynamicImports(this->errorObject);

            // Notify host if current module is root module and the host hasn't been notified
            if (isRootModule && !hadNotifyHostReady)
            {
                OUTPUT_TRACE_DEBUGONLY(Js::ModulePhase, _u("\t>NotifyHostAboutModuleReady %s (ParseSource error)\n"), this->GetSpecifierSz());
                LEAVE_SCRIPT_IF_ACTIVE(scriptContext,
                {
                    scriptContext->GetHostScriptContext()->NotifyHostAboutModuleReady(this, this->errorObject);
                });

                hadNotifyHostReady = true;
            }

            // Notify parent if applicable (guard against duplicate notification if OnHostException already notified)
            if (!ParentsNotified())
            {
                OUTPUT_TRACE_DEBUGONLY(Js::ModulePhase, _u("\t>NotifyParentAsNeeded\n"));
                NotifyParentsAsNeeded();
            }
        }
        return hr;
    }

    void SourceTextModuleRecord::NotifyParentsAsNeeded()
    {
        if (notifying)
        {
            return;
        }
        notifying = true;
        // Notify the parent modules that this child module is either in fault state or finished.
        if (this->parentModuleList != nullptr)
        {
            parentModuleList->Map([=](uint i, SourceTextModuleRecord* parentModule)
            {
                parentModule->OnChildModuleReady(this, this->errorObject);
            });
        }
        notifying = false;
        SetParentsNotified();
    }

    void SourceTextModuleRecord::ImportModuleListsFromParser()
    {
        Assert(scriptContext->GetConfig()->IsES6ModuleEnabled());
        ParseNodeModule* moduleParseNode = this->parseTree->AsParseNodeModule();
        this->hasTLA = moduleParseNode->hasTopLevelAwait;
        SetRequestedModuleList(moduleParseNode->requestedModules);
        SetImportRecordList(moduleParseNode->importEntries);
        SetStarExportRecordList(moduleParseNode->starExportEntries);
        SetIndirectExportRecordList(moduleParseNode->indirectExportEntries);
        SetLocalExportRecordList(moduleParseNode->localExportEntries);
    }

    void SourceTextModuleRecord::ReleaseParserResources()
    {
        if (this->parser != nullptr)
        {
            this->parser->ReleaseTemporaryGuestArena();
        }
    }

    void SourceTextModuleRecord::ReleaseParserResourcesForHierarchy()
    {
        this->ReleaseParserResources();

        if (this->childrenModuleSet != nullptr)
        {
            this->childrenModuleSet->EachValue([=](SourceTextModuleRecord* childModuleRecord)
            {
                childModuleRecord->ReleaseParserResources();
            });
        }
    }

    HRESULT SourceTextModuleRecord::PostParseProcess()
    {
        HRESULT hr = NOERROR;
        SetWasParsed();
        ImportModuleListsFromParser();
        const bool hadPendingSource = HasPendingSourceDynamicImports();
        if (hadPendingSource)
        {
            CompletePendingSourceDynamicImports();
        }
        if (hadPendingSource &&
            !isRootModule &&
            parentModuleList == nullptr &&
            promise == nullptr &&
            !HasPendingDeferredDynamicImports())
        {
            return NOERROR;
        }
        hr = ResolveExternalModuleDependencies();

        if (SUCCEEDED(hr))
        {
            hr = PrepareForModuleDeclarationInitialization();
        }
        else
        {
            // Cleanup in case of error.
            this->ReleaseParserResourcesForHierarchy();
        }

        return hr;
    }

    Var SourceTextModuleRecord::PostProcessDynamicModuleImport(bool isDeferred, bool isSource)
    {
        ScriptContext* scriptContext = GetScriptContext();
        AnalysisAssert(scriptContext != nullptr);

        if (isSource)
        {
            JavascriptPromise* importPromise = JavascriptPromise::CreateEnginePromise(scriptContext);
            if (this->WasParsed())
            {
                return CompleteSourceDynamicImport(importPromise, true);
            }
            if (this->errorObject != nullptr)
            {
                ENTER_SCRIPT_IF(scriptContext, true, false, false, !scriptContext->GetThreadContext()->IsScriptActive(),
                {
                    importPromise->Reject(this->errorObject, scriptContext);
                });
                return JavascriptPromise::CreatePassThroughPromise(importPromise, scriptContext);
            }
            if (!WasEvaluated() && !IsEvaluating() && !IsEvaluatingAsync() && !this->ParentsNotified())
            {
                SetIsRootModule(false);
            }
            if (this->pendingSourcePromises == nullptr)
            {
                Recycler* recycler = scriptContext->GetRecycler();
                this->pendingSourcePromises = RecyclerNew(recycler, ModulePromiseList, recycler);
            }
            this->pendingSourcePromises->Add(importPromise);
            return JavascriptPromise::CreatePassThroughPromise(importPromise, scriptContext);
        }

        if (isDeferred)
        {
            JavascriptPromise* importPromise = JavascriptPromise::CreateEnginePromise(scriptContext);
            if (this->ParentsNotified())
            {
                if (!WasDeclarationInitialized())
                {
                    if (ModuleDeclarationInstantiation())
                    {
                        GenerateRootFunction();
                    }

                    if (this->errorObject != nullptr)
                    {
                        this->ReleaseParserResourcesForHierarchy();
                        ENTER_SCRIPT_IF(scriptContext, true, false, false, !scriptContext->GetThreadContext()->IsScriptActive(),
                        {
                            importPromise->Reject(this->errorObject, scriptContext);
                        });
                        return JavascriptPromise::CreatePassThroughPromise(importPromise, scriptContext);
                    }
                }
                return CompleteDeferredDynamicImport(importPromise, true);
            }

            if (!WasEvaluated() && !IsEvaluating() && !IsEvaluatingAsync() && !this->ParentsNotified())
            {
                // ParseSource marks parentless modules with promise == nullptr as
                // root modules before PostProcessDynamicModuleImport attaches the
                // deferred dynamic import promise; clear it so ModuleEvaluation
                // completes the deferred import without eager sync evaluation.
                SetIsRootModule(false);
            }
            if (this->pendingDeferredPromises == nullptr)
            {
                Recycler* recycler = scriptContext->GetRecycler();
                this->pendingDeferredPromises = RecyclerNew(recycler, ModulePromiseList, recycler);
            }
            this->pendingDeferredPromises->Add(importPromise);
            if (this->WasParsed() && !this->ParentsNotified() && this->childrenModuleSet == nullptr && this->errorObject == nullptr)
            {
                HRESULT depHr = ResolveExternalModuleDependencies();
                if (SUCCEEDED(depHr))
                {
                    PrepareForModuleDeclarationInitialization();
                }
                else
                {
                    this->ReleaseParserResourcesForHierarchy();
                    Var errObj = this->errorObject;
                    if (errObj == nullptr)
                    {
                        errObj = scriptContext->GetLibrary()->CreateURIError();
                    }
                    RejectPendingDeferredDynamicImports(errObj);
                }
            }
            return JavascriptPromise::CreatePassThroughPromise(importPromise, scriptContext);
        }

        JavascriptPromise *promise = this->GetPromise();
        if (promise == nullptr)
        {
            promise = JavascriptPromise::CreateEnginePromise(scriptContext);
            this->SetPromise(promise);
        }

        if (this->WasParsed() && !this->ParentsNotified() && this->childrenModuleSet == nullptr && this->errorObject == nullptr)
        {
            HRESULT depHr = ResolveExternalModuleDependencies();
            if (SUCCEEDED(depHr))
            {
                PrepareForModuleDeclarationInitialization();
            }
            else
            {
                this->ReleaseParserResourcesForHierarchy();
                Var errObj = this->errorObject;
                if (errObj == nullptr)
                {
                    errObj = scriptContext->GetLibrary()->CreateURIError();
                }
                RejectPendingDeferredDynamicImports(errObj);
                SourceTextModuleRecord::ResolveOrRejectDynamicImportPromise(false, errObj, scriptContext, this, false);
            }
            return JavascriptPromise::CreatePassThroughPromise(promise, scriptContext);
        }

        if (this->ParentsNotified())
        {
            HRESULT hr = NOERROR;
            if (!WasDeclarationInitialized())
            {
                if (ModuleDeclarationInstantiation())
                {
                    GenerateRootFunction();
                }

                if (this->errorObject != nullptr)
                {
                    // Cleanup in case of error.
                    this->ReleaseParserResourcesForHierarchy();
                    RejectPendingDeferredDynamicImports(this->errorObject);
                    SourceTextModuleRecord::ResolveOrRejectDynamicImportPromise(false, this->errorObject, scriptContext, this, false);
                }
            }

            if (this->errorObject == nullptr && !WasEvaluated() && !IsEvaluating() && !IsEvaluatingAsync() && cycleRoot == nullptr)
            {
                OUTPUT_TRACE_DEBUGONLY(Js::ModulePhase, _u("\t>NotifyHostAboutModuleReady %s (PostProcessDynamicModuleImport)\n"), this->GetSpecifierSz());
                LEAVE_SCRIPT_IF_ACTIVE(scriptContext,
                {
                    hr = scriptContext->GetHostScriptContext()->NotifyHostAboutModuleReady(this, this->errorObject);
                });

                hadNotifyHostReady = true;
            }

            if (FAILED(hr))
            {
                // Cleanup in case of error.
                this->ReleaseParserResourcesForHierarchy();

                // We cannot just use the buffer in the specifier string - need to make a copy here.
                const char16* moduleName = this->GetSpecifierSz();
                size_t length = wcslen(moduleName);
                char16* allocatedString = RecyclerNewArrayLeaf(scriptContext->GetRecycler(), char16, length + 1);
                wmemcpy_s(allocatedString, length + 1, moduleName, length);
                allocatedString[length] = _u('\0');

                Js::JavascriptError * error = scriptContext->GetLibrary()->CreateURIError();
                JavascriptError::SetErrorMessageProperties(error, hr, allocatedString, scriptContext);
                return SourceTextModuleRecord::ResolveOrRejectDynamicImportPromise(false, error, scriptContext, this);
            }
        }

        return JavascriptPromise::CreatePassThroughPromise(promise, scriptContext);
    }

    HRESULT SourceTextModuleRecord::PrepareForModuleDeclarationInitialization()
    {
        OUTPUT_TRACE_DEBUGONLY(Js::ModulePhase, _u("PrepareForModuleDeclarationInitialization(%s)\n"), this->GetSpecifierSz());
        HRESULT hr = NO_ERROR;

        if (ConfirmChildrenParsed())
        {
            OUTPUT_TRACE_DEBUGONLY(Js::ModulePhase, _u("\t>NotifyParentsAsNeeded\n"));
            NotifyParentsAsNeeded();

            if (!WasDeclarationInitialized() && (isRootModule || promise != nullptr || HasPendingDeferredDynamicImports()))
            {
                // TODO: move this as a promise call? if parser is called from a different thread
                // We'll need to call the bytecode gen in the main thread as we are accessing GC.
                ScriptContext* scriptContext = GetScriptContext();
                Assert(!scriptContext->GetThreadContext()->IsScriptActive() || this->promise != nullptr || this->HasPendingDeferredDynamicImports());

                if (ModuleDeclarationInstantiation())
                {
                    GenerateRootFunction();
                }

                if (this->errorObject != nullptr)
                {
                    // Cleanup in case of error.
                    this->ReleaseParserResourcesForHierarchy();
                    RejectPendingDeferredDynamicImports(this->errorObject);
                    RejectPendingSourceDynamicImports(this->errorObject);
                }

                if (!hadNotifyHostReady && !WasEvaluated())
                {
                    OUTPUT_TRACE_DEBUGONLY(Js::ModulePhase, _u("\t>NotifyHostAboutModuleReady %s (PrepareForModuleDeclarationInitialization)\n"), this->GetSpecifierSz());
                    LEAVE_SCRIPT_IF_ACTIVE(scriptContext,
                    {
                        hr = scriptContext->GetHostScriptContext()->NotifyHostAboutModuleReady(this, this->errorObject);
                    });

                    hadNotifyHostReady = true;
                }
            }
        }
        return hr;
    }

    HRESULT SourceTextModuleRecord::OnChildModuleReady(SourceTextModuleRecord* childModule, Var childException)
    {
        OUTPUT_TRACE_DEBUGONLY(Js::ModulePhase, _u("OnChildModuleReady(%s)\n"), this->GetSpecifierSz(), childModule->GetSpecifierSz());
        HRESULT hr = NOERROR;
        if (childException != nullptr)
        {
            // propagate the error up as needed.
            if (this->errorObject == nullptr)
            {
                this->errorObject = childException;
            }

            // Cleanup in case of error.
            this->ReleaseParserResourcesForHierarchy();

            OUTPUT_TRACE_DEBUGONLY(Js::ModulePhase, _u("\t>NotifyParentAsNeeded (childException)\n"), this->GetSpecifierSz());
            NotifyParentsAsNeeded();

            if (this->promise != nullptr)
            {
                SourceTextModuleRecord::ResolveOrRejectDynamicImportPromise(false, this->errorObject, this->scriptContext, this, false);
            }
            RejectPendingDeferredDynamicImports(this->errorObject);
            RejectPendingSourceDynamicImports(this->errorObject);

            if (isRootModule && !hadNotifyHostReady)
            {
                OUTPUT_TRACE_DEBUGONLY(Js::ModulePhase, _u("\t>NotifyHostAboutModuleReady %s (OnChildModuleReady)\n"), this->GetSpecifierSz());
                LEAVE_SCRIPT_IF_ACTIVE(scriptContext,
                {
                    hr = scriptContext->GetHostScriptContext()->NotifyHostAboutModuleReady(this, this->errorObject);
                });

                hadNotifyHostReady = true;
            }
        }
        else
        {
            hr = PrepareForModuleDeclarationInitialization();
        }
        return hr;
    }

    ModuleNamespace* SourceTextModuleRecord::GetNamespace()
    {
        Assert(localExportSlots != nullptr);
        Assert(PointerValue(localExportSlots[GetLocalExportSlotCount()]) == __super::GetNamespace());
        return (ModuleNamespace*)(void*)(localExportSlots[GetLocalExportSlotCount()]);
    }

    void SourceTextModuleRecord::SetNamespace(ModuleNamespace* moduleNamespace)
    {
        Assert(localExportSlots != nullptr);
        __super::SetNamespace(moduleNamespace);
        localExportSlots[GetLocalExportSlotCount()] = moduleNamespace;
    }

    ModuleNamespace* SourceTextModuleRecord::GetDeferredNamespace()
    {
        Assert(localExportSlots != nullptr);
        Assert(PointerValue(localExportSlots[GetLocalExportSlotCount() + 1]) == __super::GetDeferredNamespace());
        return (ModuleNamespace*)(void*)(localExportSlots[GetLocalExportSlotCount() + 1]);
    }

    void SourceTextModuleRecord::SetDeferredNamespace(ModuleNamespace* moduleNamespace)
    {
        Assert(localExportSlots != nullptr);
        __super::SetDeferredNamespace(moduleNamespace);
        localExportSlots[GetLocalExportSlotCount() + 1] = moduleNamespace;
    }

    ModuleNamespace* SourceTextModuleRecord::EnsureDeferredNamespace()
    {
        ModuleNamespace* ns = GetDeferredNamespace();
        if (ns != nullptr)
        {
            return ns;
        }
        ENTER_SCRIPT_IF(scriptContext, true, false, false, !scriptContext->GetThreadContext()->IsScriptActive(),
        {
            ns = ModuleNamespace::GetModuleNamespace(this, true);
        });
        return ns;
    }

    Var SourceTextModuleRecord::GetModuleSource()
    {
        if (localExportSlots != nullptr)
        {
            Assert(localExportSlots[GetLocalExportSlotCount() - 1] == __super::GetModuleSource());
            return localExportSlots[GetLocalExportSlotCount() - 1];
        }
        return __super::GetModuleSource();
    }

    void SourceTextModuleRecord::SetModuleSource(Var moduleSource)
    {
        __super::SetModuleSource(moduleSource);
        if (localExportSlots != nullptr)
        {
            localExportSlots[GetLocalExportSlotCount() - 1] = moduleSource;
        }
    }

    Var SourceTextModuleRecord::EnsureModuleSource()
    {
        Var ms = GetModuleSource();
        if (ms != nullptr)
        {
            return ms;
        }
        if (this->isSynthetic && this->normalizedSpecifier != nullptr && VarIs<JavascriptString>(this->normalizedSpecifier))
        {
            JavascriptString* specStr = UnsafeVarTo<JavascriptString>(this->normalizedSpecifier);
            if (wcscmp(specStr->GetSz(), _u("<module source>")) == 0)
            {
                ENTER_SCRIPT_IF(scriptContext, true, false, false, !scriptContext->GetThreadContext()->IsScriptActive(),
                {
                    ms = scriptContext->GetLibrary()->CreateHostModuleSourceObject(_u("ModuleSource"));
                });
                SetModuleSource(ms);
                return ms;
            }
        }
        return nullptr;
    }


    ExportedNames* SourceTextModuleRecord::GetExportedNames(ExportModuleRecordList* exportStarSet)
    {
        const bool isRootGetExportedNames = (exportStarSet == nullptr);

        // this->exportedNames only caches root "GetExportedNames(nullptr)"
        if (isRootGetExportedNames && exportedNames != nullptr)
        {
            return exportedNames;
        }

        ArenaAllocator* allocator = scriptContext->GeneralAllocator();

        if (exportStarSet == nullptr)
        {
            exportStarSet = Anew(allocator, ExportModuleRecordList, allocator);
        }
        if (exportStarSet->Has(this))
        {
            return nullptr;
        }
        exportStarSet->Prepend(this);

        ExportedNames* tempExportedNames = nullptr;
        if (this->isSynthetic)
        {
            if (this->localExportIndexList != nullptr && this->localExportIndexList->Count() > 0)
            {
                tempExportedNames = Anew(allocator, ExportedNames, allocator);
                for (int i = 0; i < this->localExportIndexList->Count(); ++i)
                {
                    tempExportedNames->Prepend(this->localExportIndexList->Item(i));
                }
            }
            if (isRootGetExportedNames)
            {
                exportedNames = tempExportedNames;
            }
            return tempExportedNames;
        }
        if (this->localExportRecordList != nullptr)
        {
            tempExportedNames = Anew(allocator, ExportedNames, allocator);
            this->localExportRecordList->Map([=](ModuleImportOrExportEntry exportEntry) {
                PropertyId exportNameId = EnsurePropertyIdForIdentifier(exportEntry.exportName);
                tempExportedNames->Prepend(exportNameId);
            });
        }
        if (this->indirectExportRecordList != nullptr)
        {
            if (tempExportedNames == nullptr)
            {
                tempExportedNames = Anew(allocator, ExportedNames, allocator);
            }
            this->indirectExportRecordList->Map([=](ModuleImportOrExportEntry exportEntry) {
                PropertyId exportedNameId = EnsurePropertyIdForIdentifier(exportEntry.exportName);
                tempExportedNames->Prepend(exportedNameId);
            });
        }
        if (this->starExportRecordList != nullptr)
        {
            if (tempExportedNames == nullptr)
            {
                tempExportedNames = Anew(allocator, ExportedNames, allocator);
            }
            this->starExportRecordList->Map([=](ModuleImportOrExportEntry exportEntry) {
                Assert(exportEntry.moduleRequest != nullptr);
                SourceTextModuleRecord* moduleRecord = nullptr;
                LPCOLESTR moduleRequestKey = SourceTextModuleRecord::GetModuleRequestKey(allocator, exportEntry.moduleRequest, exportEntry.attributes);
                if (this->childrenModuleSet->TryGetValue(moduleRequestKey, &moduleRecord))
                {
                    Assert(moduleRecord->WasParsed());
                    Assert(moduleRecord->WasDeclarationInitialized()); // we should be half way during initialization
                    // Note: moduleRecord may already be evaluated when a dynamically imported module
                    // executes `export * from './alreadyEvaluated.mjs'`.
                    ExportedNames* starExportedNames = moduleRecord->GetExportedNames(exportStarSet);
                    // We are not rejecting ambiguous resolution at this time.
                    if (starExportedNames != nullptr)
                    {
                        starExportedNames->Map([&](PropertyId propertyId) {
                            if (propertyId != PropertyIds::default_ && !tempExportedNames->Has(propertyId))
                            {
                                tempExportedNames->Prepend(propertyId);
                            }
                        });
                    }
                }
#if DBG
                else
                {
                    AssertMsg(false, "dependent modules should have been initialized");
                }
#endif
            });
        }

        // this->exportedNames only caches root "GetExportedNames(nullptr)"
        if (isRootGetExportedNames)
        {
            exportedNames = tempExportedNames;
        }

        return tempExportedNames;
    }

    bool SourceTextModuleRecord::ResolveImport(PropertyId localName, ModuleNameRecord** importRecord)
    {
        *importRecord = nullptr;

        importRecordList->MapUntil([&](ModuleImportOrExportEntry& importEntry) {
            Js::PropertyId localNamePid = EnsurePropertyIdForIdentifier(importEntry.localName);
            if (localNamePid == localName)
            {
                SourceTextModuleRecord* childModule = this->GetChildModuleRecord(importEntry.moduleRequest, importEntry.attributes);
                if (importEntry.importPhase == ModuleImportPhase::Source)
                {
                    *importRecord = childModule->GetSourceNameRecord();
                }
                else if (importEntry.isNamespaceStar)
                {
                    *importRecord = (importEntry.importPhase == ModuleImportPhase::Defer)
                        ? childModule->GetDeferredNamespaceNameRecord()
                        : childModule->GetNamespaceNameRecord();
                }
                else
                {
                    Js::PropertyId importName = EnsurePropertyIdForIdentifier(importEntry.importName);
                    childModule->ResolveExport(importName, nullptr, importRecord);
                }
                return true;
            }
            return false;
        });

        return *importRecord != nullptr;
    }

    // return false when "ambiguous".
    // otherwise nullptr means "null" where we have circular reference/cannot resolve.
    bool SourceTextModuleRecord::ResolveExport(PropertyId exportName, ResolveSet* resolveSet, ModuleNameRecord** exportRecord)
    {
        ArenaAllocator* allocator = scriptContext->GeneralAllocator();
        if (resolvedExportMap == nullptr)
        {
            resolvedExportMap = Anew(allocator, ResolvedExportMap, allocator);
        }
        if (resolvedExportMap->TryGetReference(exportName, exportRecord))
        {
            return true;
        }
        // TODO: use per-call/loop allocator?
        if (resolveSet == nullptr)
        {
            resolveSet = Anew(allocator, ResolveSet, allocator);
        }

        *exportRecord = nullptr;
        bool hasCircularRef = false;
        resolveSet->MapUntil([&](ModuleNameRecord moduleNameRecord) {
            if (moduleNameRecord.module == this && moduleNameRecord.bindingName == exportName)
            {
                *exportRecord = nullptr;
                hasCircularRef = true;
                return true;
            }
            return false;
        });
        if (hasCircularRef)
        {
            Assert(*exportRecord == nullptr);
            return true;
        }
        resolveSet->Prepend(ModuleNameRecord(this, exportName));

        if (localExportRecordList != nullptr)
        {
            PropertyId localNameId = Js::Constants::NoProperty;
            localExportRecordList->MapUntil([&](ModuleImportOrExportEntry exportEntry) {
                PropertyId exportNameId = EnsurePropertyIdForIdentifier(exportEntry.exportName);
                if (exportNameId == exportName)
                {
                    localNameId = EnsurePropertyIdForIdentifier(exportEntry.localName);
                    return true;
                }
                return false;
            });
            if (localNameId != Js::Constants::NoProperty)
            {
                // Check to see if we are exporting something we imported from another module without using a re-export.
                // ex: import { foo } from 'module'; export { foo };
                ModuleRecordBase* sourceModule = this;
                ModuleNameRecord* importRecord = nullptr;
                if (this->importRecordList != nullptr
                    && this->ResolveImport(localNameId, &importRecord)
                    && importRecord != nullptr)
                {
                    sourceModule = importRecord->module;
                    localNameId = importRecord->bindingName;
                }
                resolvedExportMap->AddNew(exportName, { sourceModule, localNameId });
                // return the address from Map buffer.
                resolvedExportMap->TryGetReference(exportName, exportRecord);
                return true;
            }
        }

        if (indirectExportRecordList != nullptr)
        {
            bool isAmbiguous = false;
            indirectExportRecordList->MapUntil([&](ModuleImportOrExportEntry exportEntry) {
                PropertyId reexportNameId = EnsurePropertyIdForIdentifier(exportEntry.exportName);
                if (exportName != reexportNameId)
                {
                    return false;
                }

                SourceTextModuleRecord* childModuleRecord = GetChildModuleRecord(exportEntry.moduleRequest, exportEntry.attributes);
                if (childModuleRecord == nullptr)
                {
                    this->ReleaseParserResourcesForHierarchy();
                    JavascriptError::ThrowReferenceError(scriptContext, JSERR_CannotResolveModule, exportEntry.moduleRequest->Psz());
                }

                if (exportEntry.isNamespaceStar)
                {
                    // export * as someName from "foo"
                    *exportRecord = childModuleRecord->GetNamespaceNameRecord();
                    return true;
                }

                PropertyId importNameId = EnsurePropertyIdForIdentifier(exportEntry.importName);
                isAmbiguous = !childModuleRecord->ResolveExport(importNameId, resolveSet, exportRecord);
                if (isAmbiguous)
                {
                    // ambiguous; don't need to search further
                    return true;
                }

                // found a resolution. done;
                if (*exportRecord != nullptr)
                {
                    return true;
                }
                return false;
            });
            if (isAmbiguous)
            {
                return false;
            }
            if (*exportRecord != nullptr)
            {
                return true;
            }
        }

        if (exportName == PropertyIds::default_)
        {
            return false;
        }

        bool ambiguousResolution = false;
        if (this->starExportRecordList != nullptr)
        {
            ModuleNameRecord* starResolution = nullptr;
            starExportRecordList->MapUntil([&](ModuleImportOrExportEntry starExportEntry) {
                ModuleNameRecord* currentResolution = nullptr;
                SourceTextModuleRecord* childModule = GetChildModuleRecord(starExportEntry.moduleRequest, starExportEntry.attributes);
                if (childModule == nullptr)
                {
                    this->ReleaseParserResourcesForHierarchy();
                    JavascriptError::ThrowReferenceError(GetScriptContext(), JSERR_CannotResolveModule, starExportEntry.moduleRequest->Psz());
                }
                if (childModule->errorObject != nullptr)
                {
                    this->ReleaseParserResourcesForHierarchy();
                    JavascriptExceptionOperators::Throw(childModule->errorObject, GetScriptContext());
                }

                // if ambiguous, return "ambiguous"
                if (!childModule->ResolveExport(exportName, resolveSet, &currentResolution))
                {
                    ambiguousResolution = true;
                    return true;
                }
                if (currentResolution != nullptr)
                {
                    if (starResolution == nullptr)
                    {
                        starResolution = currentResolution;
                    }
                    else
                    {
                        if (currentResolution->bindingName != starResolution->bindingName ||
                            currentResolution->module != starResolution->module)
                        {
                            ambiguousResolution = true;
                        }
                        return true;
                    }
                }
                return false;
            });
            if (!ambiguousResolution)
            {
                *exportRecord = starResolution;
            }
        }
        return !ambiguousResolution;
    }

    void SourceTextModuleRecord::SetParent(SourceTextModuleRecord* parentRecord, LPCOLESTR moduleRequestKey)
    {
        Assert(parentRecord != nullptr);
        parentRecord->EnsureChildModuleSet(GetScriptContext());
        if (!parentRecord->childrenModuleSet->ContainsKey(moduleRequestKey))
        {
            parentRecord->childrenModuleSet->AddNew(moduleRequestKey, this);

            if (this->parentModuleList == nullptr)
            {
                Recycler* recycler = GetScriptContext()->GetRecycler();
                this->parentModuleList = RecyclerNew(recycler, ModuleRecordList, recycler);
            }

            if (!this->parentModuleList->Contains(parentRecord))
            {
                this->parentModuleList->Add(parentRecord);
            }
        }
    }

    bool SourceTextModuleRecord::ConfirmChildrenParsed()
    {
        if (!this->WasParsed())
        {
            return false;
        }
        if (confirmedReady || this->ParentsNotified())
        {
            return true;
        }
        if (this->requestedModuleList != nullptr && this->requestedModuleList->Count() > 0 && this->childrenModuleSet == nullptr)
        {
            return false;
        }
        bool result = true;
        confirmedReady = true;
        if (childrenModuleSet != nullptr)
        {
            childrenModuleSet->EachValue([&](SourceTextModuleRecord* childModuleRecord) {
                if (childModuleRecord->ParentsNotified())
                {
                    return false;
                }
                else
                {
                    if (childModuleRecord->ConfirmChildrenParsed())
                    {
                        return false;
                    }
                    else
                    {
                        result = false;
                        return true;
                    }
                }
            });
        }
        confirmedReady = false;
        return result;
    }

    void SourceTextModuleRecord::EnsureChildModuleSet(ScriptContext *scriptContext)
    {
        if (nullptr == this->childrenModuleSet)
        {
            ArenaAllocator* allocator = scriptContext->GeneralAllocator();
            this->childrenModuleSet = Anew(allocator, ChildModuleRecordSet, allocator);
        }
    }

    HRESULT SourceTextModuleRecord::ResolveExternalModuleDependencies()
    {
        OUTPUT_TRACE_DEBUGONLY(Js::ModulePhase, _u("ResolveExternalModuleDependencies(%s)\n"), this->GetSpecifierSz());

        ScriptContext* scriptContext = GetScriptContext();

        HRESULT hr = NOERROR;
        Var hostErrorFromDependent = nullptr;
        ModuleRecordList* deferredSourceChildren = nullptr;
        if (requestedModuleList != nullptr)
        {
            EnsureChildModuleSet(scriptContext);

            requestedModuleList->MapUntil([&](ModuleRequestEntry requestEntry) {
                IdentPtr specifier = requestEntry.specifier;
                LPCOLESTR moduleName = specifier->Psz();
                // Requests that differ in attributes are distinct requests and
                // resolve to distinct child records.
                LPCOLESTR moduleRequestKey = SourceTextModuleRecord::GetModuleRequestKey(scriptContext->GeneralAllocator(), specifier, requestEntry.attributes);
                ModuleRecordBase* moduleRecordBase = nullptr;
                SourceTextModuleRecord* moduleRecord = nullptr;
                bool itemFound = childrenModuleSet->TryGetValue(moduleRequestKey, &moduleRecord);
                if (!itemFound)
                {
                    Var attributes = BuildModuleAttributesObject(requestEntry.attributes);
                    LEAVE_SCRIPT_IF_ACTIVE(scriptContext,
                    {
                        BEGIN_TRANSLATE_TO_HRESULT(static_cast<ExceptionType>(ExceptionType_OutOfMemory | ExceptionType_StackOverflow));
                        hr = scriptContext->GetHostScriptContext()->FetchImportedModule(this, moduleName, attributes, &moduleRecordBase);
                        END_TRANSLATE_EXCEPTION_TO_HRESULT(hr);
                    });
                    if (hr == E_NOTIMPL)
                    {
                        // The request carries import attributes but the host
                        // registered no attributes-capable callback.
                        JavascriptError *error = scriptContext->GetLibrary()->CreateTypeError();
                        JavascriptError::SetErrorMessageProperties(error, hr, _u("import attributes are not supported by the host"), scriptContext);
                        this->errorObject = error;
                        hr = E_FAIL;
                        return true;
                    }
                    if (FAILED(hr))
                    {
                        if (moduleRecordBase != nullptr && SourceTextModuleRecord::Is(moduleRecordBase))
                        {
                            hostErrorFromDependent = SourceTextModuleRecord::FromHost(moduleRecordBase)->GetErrorObject();
                        }
                        return true;
                    }
                    if (moduleRecordBase == nullptr || !SourceTextModuleRecord::Is(moduleRecordBase))
                    {
                        hr = E_INVALIDARG;
                        return true;
                    }
                    moduleRecord = SourceTextModuleRecord::FromHost(moduleRecordBase);
                    Var errorObject = moduleRecord->GetErrorObject();
                    // Allow linking to a module that already finished evaluation (even if it threw during
                    // evaluation) so deferred imports see its cached [[EvaluationError]] on first access;
                    // modules that failed during parse/link (!WasParsed || !WasDeclarationInitialized) must
                    // fail resolution immediately.
                    if (errorObject == nullptr ||
                        (moduleRecord->WasParsed() && moduleRecord->WasDeclarationInitialized() && moduleRecord->WasEvaluated()))
                    {
                        OUTPUT_TRACE_DEBUGONLY(Js::ModulePhase, _u("\t>SetParent in (%s)\n"), moduleRecord->GetSpecifierSz());
                        moduleRecord->SetParent(this, moduleRequestKey);
                        if (moduleRecord->WasParsed() &&
                            !moduleRecord->ParentsNotified() &&
                            moduleRecord->childrenModuleSet == nullptr &&
                            moduleRecord->errorObject == nullptr)
                        {
                            if (deferredSourceChildren == nullptr)
                            {
                                Recycler* recycler = scriptContext->GetRecycler();
                                deferredSourceChildren = RecyclerNew(recycler, ModuleRecordList, recycler);
                            }
                            deferredSourceChildren->Add(moduleRecord);
                        }
                    }
                    else
                    {
                        this->errorObject = errorObject;
                        hr = E_FAIL;
                        return true;
                    }
                }
                return false;
            });

            if (SUCCEEDED(hr) && deferredSourceChildren != nullptr)
            {
                // Resolve/notify source-only parsed children only AFTER MapUntil finishes adding
                // all sibling children to this->childrenModuleSet, so synchronous child notification
                // cannot trigger this->ConfirmChildrenParsed() before later imports are registered.
                for (int i = 0; i < deferredSourceChildren->Count(); ++i)
                {
                    SourceTextModuleRecord* childRecord = deferredSourceChildren->Item(i);
                    if (childRecord->WasParsed() &&
                        !childRecord->ParentsNotified() &&
                        childRecord->childrenModuleSet == nullptr &&
                        childRecord->errorObject == nullptr)
                    {
                        hr = childRecord->ResolveExternalModuleDependencies();
                        if (SUCCEEDED(hr))
                        {
                            hr = childRecord->PrepareForModuleDeclarationInitialization();
                        }
                        else
                        {
                            childRecord->ReleaseParserResourcesForHierarchy();
                        }
                        if (FAILED(hr))
                        {
                            hostErrorFromDependent = childRecord->GetErrorObject();
                            break;
                        }
                    }
                }
            }

            if (FAILED(hr))
            {
                Var hostRecordedException = nullptr;
                if (scriptContext->HasRecordedException())
                {
                    JavascriptExceptionObject* recordedException = scriptContext->GetAndClearRecordedException();
                    if (recordedException != nullptr)
                    {
                        hostRecordedException = recordedException->GetThrownObject(scriptContext);
                    }
                }
                if (this->errorObject == nullptr)
                {
                    if (hostRecordedException != nullptr)
                    {
                        this->errorObject = hostRecordedException;
                    }
                    else if (hostErrorFromDependent != nullptr)
                    {
                        this->errorObject = hostErrorFromDependent;
                    }
                    else
                    {
                        JavascriptError *error = scriptContext->GetLibrary()->CreateError();
                        JavascriptError::SetErrorMessageProperties(error, hr, _u("fetch import module failed"), scriptContext);
                        this->errorObject = error;
                    }
                }

                OUTPUT_TRACE_DEBUGONLY(Js::ModulePhase, _u("\tfetch import module failed\n"));
                NotifyParentsAsNeeded();
            }
        }
        return hr;
    }

    void SourceTextModuleRecord::CleanupBeforeExecution()
    {
        // zero out fields is more a defense in depth as those fields are not needed anymore
        Assert(wasParsed);
        Assert(evaluating || evaluatingAsync);
        Assert(wasDeclarationInitialized);
        // Debugger can reparse the source and generate the byte code again. Don't cleanup the
        // helper information for now.
    }

    bool SourceTextModuleRecord::ModuleDeclarationInstantiation()
    {
        OUTPUT_TRACE_DEBUGONLY(Js::ModulePhase, _u("ModuleDeclarationInstantiation(%s)\n"), this->GetSpecifierSz());
        ScriptContext* scriptContext = GetScriptContext();

        if (this->WasDeclarationInitialized() || this->errorObject != nullptr)
        {
            return false;
        }

        try
        {
            AUTO_NESTED_HANDLED_EXCEPTION_TYPE((ExceptionType)(ExceptionType_OutOfMemory|ExceptionType_JavascriptException));
            InitializeLocalExports();

            InitializeLocalImports();

            InitializeIndirectExports();

            SetWasDeclarationInitialized();
            if (childrenModuleSet != nullptr)
            {
                childrenModuleSet->EachValue([=](SourceTextModuleRecord* childModuleRecord)
                {
                    Assert(childModuleRecord->WasParsed());
                    childModuleRecord->ModuleDeclarationInstantiation();
                    // ES2025 16.2.1.6.1.2 Link (via 16.2.1.6.1.2.1
                    // InnerModuleLinking; the C++ method keeps the legacy
                    // ModuleDeclarationInstantiation name): a dependency's
                    // failed link is this module's failed link, and the
                    // root's instantiation
                    // must surface it (NotifyHostAboutModuleReady carries
                    // errorObject) before any module-body evaluation.
                    // InitializeLocalImports/InitializeIndirectExports
                    // record a child's unresolvable binding on the child's
                    // own record without throwing, so propagate the first
                    // child error here (first-wins, matching
                    // OnChildModuleReady's error propagation).
                    if (childModuleRecord->errorObject != nullptr &&
                        !(childModuleRecord->WasParsed() && childModuleRecord->WasDeclarationInitialized() && childModuleRecord->WasEvaluated()) &&
                        this->errorObject == nullptr)
                    {
                        this->errorObject = childModuleRecord->errorObject;
                    }
                });
            }

            ENTER_SCRIPT_IF(scriptContext, true, false, false, !scriptContext->GetThreadContext()->IsScriptActive(),
            {
                ModuleNamespace::GetModuleNamespace(this);
            });
        }
        catch (const JavascriptException& err)
        {
            this->errorObject = err.GetAndClear()->GetThrownObject(scriptContext);
        }

        if (this->errorObject != nullptr)
        {
            return false;
        }

        return true;
    }

    void SourceTextModuleRecord::GenerateRootFunction()
    {
        // Synthetic modules have no parsed source or root function.
        // On cyclic dependency, we may end up generating the root function twice
        // so make sure we don't.
        if (this->isSynthetic || this->rootFunction != nullptr)
        {
            return;
        }

        ScriptContext* scriptContext = GetScriptContext();
        Js::AutoDynamicCodeReference dynamicFunctionReference(scriptContext);
        CompileScriptException se;

        Assert(this->WasDeclarationInitialized());
        Assert(this == scriptContext->GetLibrary()->GetModuleRecord(this->pSourceInfo->GetSrcInfo()->moduleID));

        this->rootFunction = scriptContext->GenerateRootFunction(parseTree, sourceIndex, this->parser, this->pSourceInfo->GetParseFlags(), &se, Constants::ModuleCode);

        // Parser uses a temporary guest arena to keep regex patterns alive. We need to release this arena only after we have no further use
        // for the regex pattern objects.
        this->ReleaseParserResources();

        if (rootFunction == nullptr)
        {
            const WCHAR * sourceUrl = this->GetSpecifierSz();

            this->errorObject = JavascriptError::CreateFromCompileScriptException(scriptContext, &se, sourceUrl);
            OUTPUT_TRACE_DEBUGONLY(Js::ModulePhase, _u("\t>NotifyParentAsNeeded rootFunction == nullptr\n"));
            NotifyParentsAsNeeded();
        }
#ifdef ENABLE_SCRIPT_DEBUGGING
        else
        {
            scriptContext->GetDebugContext()->RegisterFunction(this->rootFunction->GetFunctionBody(), nullptr);
        }
#endif
        if (childrenModuleSet != nullptr)
        {
            childrenModuleSet->EachValue([=](SourceTextModuleRecord* childModuleRecord)
            {
                childModuleRecord->GenerateRootFunction();
            });
        }
    }

    static bool ReportModuleCompletion(SourceTextModuleRecord* module, Var exception)
    {
        bool hasCallback = false;
        ScriptContext* scriptContext = module->GetScriptContext();
        OUTPUT_TRACE_DEBUGONLY(Js::ModulePhase, _u("ReportModuleCompletion %s\n"), module->GetSpecifierSz());
        LEAVE_SCRIPT_IF_ACTIVE(scriptContext,
        {
            hasCallback = scriptContext->GetHostScriptContext()->ReportModuleCompletion(module, exception);
        });
        return hasCallback;
    }

    bool SourceTextModuleRecord::ModuleEvaluationPrepass()
    {
        if (this->errorObject != nullptr)
        {
            // Cleanup in case of error.
            this->ReleaseParserResourcesForHierarchy();

            if (this->promise != nullptr)
            {
                SourceTextModuleRecord::ResolveOrRejectDynamicImportPromise(false, this->errorObject, this->scriptContext, this, false);
            }
            RejectPendingDeferredDynamicImports(this->errorObject);
            RejectPendingSourceDynamicImports(this->errorObject);
            if (this->promise != nullptr)
            {
                return false;
            }
            if (isRootModule && ReportModuleCompletion(this, errorObject))
            {
                return false;
            }
            else
            {
                JavascriptExceptionOperators::Throw(errorObject, this->scriptContext);
            }
        }
        SetEvaluationPrepassed();
        if (this->isSynthetic)
        {
            return true;
        }

#if DBG
        if (childrenModuleSet != nullptr)
        {
            childrenModuleSet->EachValue([=](SourceTextModuleRecord* childModuleRecord)
            {
                AssertMsg(childModuleRecord->WasParsed(), "child module needs to have been parsed");
                AssertMsg(childModuleRecord->WasDeclarationInitialized(), "child module needs to have been initialized.");
            });
        }
#endif

        if (childrenModuleSet != nullptr)
        {
            childrenModuleSet->EachValue([=](SourceTextModuleRecord* childModuleRecord)
            {
                if (!childModuleRecord->WasEvaluationPrepassed() && childModuleRecord->GetErrorObject() == nullptr)
                {
                    childModuleRecord->ModuleEvaluationPrepass();
                }
            });
        }

        AUTO_NESTED_HANDLED_EXCEPTION_TYPE((ExceptionType)(ExceptionType_OutOfMemory | ExceptionType_JavascriptException));
        BEGIN_SAFE_REENTRANT_CALL(scriptContext->GetThreadContext())
        {
            Arguments outArgs(CallInfo(CallFlags_Value, 0), nullptr);
            this->generator = VarTo<JavascriptGenerator>(rootFunction->CallRootFunction(outArgs, scriptContext, true));
        }
        END_SAFE_REENTRANT_CALL

        return true;
    }


    uint64 SourceTextModuleRecord::NextAsyncEvaluationOrder()
    {
        static std::atomic<uint64> s_nextOrder{ 1 };
        return s_nextOrder.fetch_add(1, std::memory_order_relaxed);
    }

    void SourceTextModuleRecord::AddAsyncParent(SourceTextModuleRecord* parentModule)
    {
        Recycler* recycler = GetScriptContext()->GetRecycler();
        if (this->asyncParentModules == nullptr)
        {
            this->asyncParentModules = RecyclerNew(recycler, ModuleRecordList, recycler);
        }
        if (!this->asyncParentModules->Contains(parentModule))
        {
            this->asyncParentModules->Add(parentModule);
            parentModule->IncrementAwaited();
        }
    }

    void SourceTextModuleRecord::AddCycleMember(SourceTextModuleRecord* member)
    {
        Recycler* recycler = GetScriptContext()->GetRecycler();
        if (this->cycleMembers == nullptr)
        {
            this->cycleMembers = RecyclerNew(recycler, ModuleRecordList, recycler);
        }
        if (!this->cycleMembers->Contains(member))
        {
            this->cycleMembers->Add(member);
        }
    }

    void SourceTextModuleRecord::SettleCycleIfComplete()
    {
        // Non-root members of an active async cycle stay !WasEvaluated() until
        // their [[CycleRoot]] settles so dynamic import() waits for the whole cycle.
        if (this->cycleRoot != nullptr && this->cycleRoot != this && !this->cycleRoot->WasEvaluated())
        {
            return;
        }

        if (this->cycleMembers != nullptr)
        {
            for (int i = 0; i < this->cycleMembers->Count(); ++i)
            {
                SourceTextModuleRecord* member = this->cycleMembers->Item(i);
                if (!member->WasEvaluated())
                {
                    member->SetWasEvaluated();
                }
                if (member->GetPromise() != nullptr)
                {
                    ResolveOrRejectDynamicImportPromise(true, member->GetNamespace(), member->scriptContext, member, false);
                }
                if (member->asyncEvaluationPromise != nullptr)
                {
                    JavascriptPromise* evalProm = member->asyncEvaluationPromise;
                    member->asyncEvaluationPromise = nullptr;
                    ENTER_SCRIPT_IF(member->scriptContext, true, false, false, !member->scriptContext->GetThreadContext()->IsScriptActive(),
                    {
                        evalProm->Resolve(member->scriptContext->GetLibrary()->GetUndefined(), member->scriptContext);
                    });
                }
                if (member->GetIsRootModule())
                {
                    ReportModuleCompletion(member, nullptr);
                }
            }
            return;
        }

        if (!this->WasEvaluated())
        {
            this->SetWasEvaluated();
        }
        if (this->promise != nullptr)
        {
            ResolveOrRejectDynamicImportPromise(true, GetNamespace(), scriptContext, this, false);
        }
        if (this->asyncEvaluationPromise != nullptr)
        {
            JavascriptPromise* evalProm = this->asyncEvaluationPromise;
            this->asyncEvaluationPromise = nullptr;
            ENTER_SCRIPT_IF(scriptContext, true, false, false, !scriptContext->GetThreadContext()->IsScriptActive(),
            {
                evalProm->Resolve(scriptContext->GetLibrary()->GetUndefined(), scriptContext);
            });
        }
        if (isRootModule)
        {
            ReportModuleCompletion(this, nullptr);
        }
    }

    void SourceTextModuleRecord::ExecuteSyncModule()
    {
        CleanupBeforeExecution();
        if (this->isSynthetic)
        {
            SetEvaluatingAsync(false);
            this->asyncEvaluationOrder = 0;
            if (this->syntheticEvalTrampoline != nullptr)
            {
                this->syntheticEvalTrampoline(this, this->syntheticEvalCallbackFn, this->syntheticCallbackState);
            }
            return;
        }
        JavascriptGenerator* gen = static_cast<JavascriptGenerator*>(this->generator);
        SetEvaluatingAsync(false);
        this->asyncEvaluationOrder = 0;
        AUTO_NESTED_HANDLED_EXCEPTION_TYPE((ExceptionType)(ExceptionType_OutOfMemory | ExceptionType_JavascriptException));
        BEGIN_SAFE_REENTRANT_CALL(scriptContext->GetThreadContext())
        {
            gen->CallGenerator(scriptContext->GetLibrary()->GetUndefined(), ResumeYieldKind::Normal);
        }
        END_SAFE_REENTRANT_CALL
    }

    void SourceTextModuleRecord::ExecuteAsyncModule()
    {
        CleanupBeforeExecution();
        JavascriptGenerator* gen = static_cast<JavascriptGenerator*>(this->generator);
        AUTO_NESTED_HANDLED_EXCEPTION_TYPE((ExceptionType)(ExceptionType_OutOfMemory | ExceptionType_JavascriptException));
        BEGIN_SAFE_REENTRANT_CALL(scriptContext->GetThreadContext())
        {
            JavascriptPromise* prom = JavascriptAsyncFunction::BeginAsyncFunctionExecution(this->generator);
            auto* fulfilled = scriptContext->GetLibrary()->CreateAsyncModuleCallbackFunction(EntryAsyncModuleFulfilled, this);
            auto* rejected = scriptContext->GetLibrary()->CreateAsyncModuleCallbackFunction(EntryAsyncModuleRejected, this);
            auto* unused = JavascriptPromise::UnusedPromiseCapability(scriptContext, prom);
            JavascriptPromise::PerformPromiseThen(prom, unused, fulfilled, rejected, scriptContext);
        }
        END_SAFE_REENTRANT_CALL
    }

    void SourceTextModuleRecord::EnsureRequestedModulesOrder()
    {
        if (requestedModuleList != nullptr && !requestedModulesReversed)
        {
            requestedModuleList->Reverse();
            requestedModulesReversed = true;
        }
    }

    bool SourceTextModuleRecord::IsModuleSCCEvaluated() const
    {
        if (this->cycleRoot != nullptr)
        {
            return this->cycleRoot->WasEvaluated();
        }
        return this->wasEvaluated;
    }

    bool SourceTextModuleRecord::ReadyForSyncExecution() const
    {
        Recycler* recycler = scriptContext->GetRecycler();
        ModuleRecordList* seen = RecyclerNew(recycler, ModuleRecordList, recycler);
        return ReadyForSyncExecution(seen);
    }

    bool SourceTextModuleRecord::ReadyForSyncExecution(ModuleRecordList* seen) const
    {
        SourceTextModuleRecord* self = const_cast<SourceTextModuleRecord*>(this);
        if (this->isSynthetic)
        {
            return true;
        }
        if (seen->Contains(self))
        {
            return true;
        }
        seen->Add(self);
        if (this->IsModuleSCCEvaluated())
        {
            return true;
        }
        if (this->evaluating || this->evaluatingAsync || this->cycleRoot != nullptr)
        {
            return false;
        }
        Assert(this->wasDeclarationInitialized);
        if (this->hasTLA)
        {
            return false;
        }
        if (this->requestedModuleList != nullptr)
        {
            self->EnsureRequestedModulesOrder();
            bool ready = true;
            this->requestedModuleList->MapUntil([&](ModuleRequestEntry requestEntry) {
                if (requestEntry.importPhase == ModuleImportPhase::Source)
                {
                    return false;
                }
                SourceTextModuleRecord* requiredModule = this->GetChildModuleRecord(requestEntry.specifier, requestEntry.attributes);
                if (requiredModule != nullptr && !requiredModule->ReadyForSyncExecution(seen))
                {
                    ready = false;
                    return true;
                }
                return false;
            });
            if (!ready)
            {
                return false;
            }
        }
        return true;
    }

    void SourceTextModuleRecord::GatherAsynchronousTransitiveDependencies(
        SourceTextModuleRecord* module,
        ModuleRecordList* seen,
        ModuleRecordList* result)
    {
        if (seen->Contains(module))
        {
            return;
        }
        seen->Add(module);
        if (module->isSynthetic)
        {
            return;
        }
        if (module->IsEvaluating() || module->IsModuleSCCEvaluated())
        {
            return;
        }
        if (module->HasTLA())
        {
            if (!result->Contains(module))
            {
                result->Add(module);
            }
            return;
        }
        if (module->requestedModuleList != nullptr)
        {
            module->EnsureRequestedModulesOrder();
            module->requestedModuleList->Map([&](ModuleRequestEntry requestEntry) {
                if (requestEntry.importPhase == ModuleImportPhase::Source)
                {
                    return;
                }
                SourceTextModuleRecord* requiredModule = module->GetChildModuleRecord(requestEntry.specifier, requestEntry.attributes);
                if (requiredModule != nullptr)
                {
                    GatherAsynchronousTransitiveDependencies(requiredModule, seen, result);
                }
            });
        }
    }

    JavascriptPromise* SourceTextModuleRecord::EnsureAsyncEvaluationPromise()
    {
        if (this->asyncEvaluationPromise == nullptr)
        {
            this->asyncEvaluationPromise = JavascriptPromise::CreateEnginePromise(this->scriptContext);
        }
        return this->asyncEvaluationPromise;
    }

    JavascriptPromise* SourceTextModuleRecord::EvaluateAndGetPromise()
    {
        if (this->errorObject != nullptr)
        {
            JavascriptPromise* p = JavascriptPromise::CreateEnginePromise(this->scriptContext);
            ENTER_SCRIPT_IF(scriptContext, true, false, false, !scriptContext->GetThreadContext()->IsScriptActive(),
            {
                p->Reject(this->errorObject, this->scriptContext);
            });
            return p;
        }
        if (!IsEvaluating() && !IsEvaluatingAsync() && !WasEvaluated() && cycleRoot == nullptr)
        {
            ModuleEvaluationInternal(/*throwOnError=*/false, /*allowReportCompletion=*/false);
        }
        if (IsModuleSCCEvaluated())
        {
            JavascriptPromise* p = JavascriptPromise::CreateEnginePromise(this->scriptContext);
            Var err = GetErrorObject();
            ENTER_SCRIPT_IF(scriptContext, true, false, false, !scriptContext->GetThreadContext()->IsScriptActive(),
            {
                if (err != nullptr)
                {
                    p->Reject(err, this->scriptContext);
                }
                else
                {
                    p->Resolve(this->scriptContext->GetLibrary()->GetUndefined(), this->scriptContext);
                }
            });
            return p;
        }
        SourceTextModuleRecord* root = (this->cycleRoot != nullptr) ? static_cast<SourceTextModuleRecord*>(this->cycleRoot) : this;
        return root->EnsureAsyncEvaluationPromise();
    }

    static DeferredImportCallbackFunction* CreateDeferredImportCallbackFunction(
        JavascriptMethod entryPoint,
        DeferredImportJoinState* state,
        bool isRejection,
        ScriptContext* scriptContext)
    {
        static FunctionInfo s_deferredFulfilledInfo(
            FORCE_NO_WRITE_BARRIER_TAG(&SourceTextModuleRecord::EntryDeferredImportFulfilled),
            FunctionInfo::ErrorOnNew);
        static FunctionInfo s_deferredRejectedInfo(
            FORCE_NO_WRITE_BARRIER_TAG(&SourceTextModuleRecord::EntryDeferredImportRejected),
            FunctionInfo::ErrorOnNew);
        FunctionInfo* functionInfo = isRejection ? &s_deferredRejectedInfo : &s_deferredFulfilledInfo;
        JavascriptLibrary* library = scriptContext->GetLibrary();
        DynamicType* type = library->CreateFunctionWithLengthAndNameType(functionInfo);
        DeferredImportCallbackFunction* fn = RecyclerNewEnumClass(
            scriptContext->GetRecycler(),
            JavascriptLibrary::EnumFunctionClass,
            DeferredImportCallbackFunction,
            type,
            functionInfo,
            state,
            isRejection);
        fn->SetPropertyWithAttributes(PropertyIds::length, TaggedInt::ToVarUnchecked(1), PropertyConfigurable, nullptr);
        fn->SetPropertyWithAttributes(PropertyIds::name, library->GetEmptyString(), PropertyConfigurable, nullptr);
        return fn;
    }

    Var SourceTextModuleRecord::EntryDeferredImportFulfilled(RecyclableObject* function, CallInfo callInfo, ...)
    {
        ScriptContext* scriptContext = function->GetScriptContext();
        PROBE_STACK(scriptContext, Js::Constants::MinStackDefault);
        DeferredImportCallbackFunction* cb = VarTo<DeferredImportCallbackFunction>(function);
        DeferredImportJoinState* state = cb->state;
        if (!state->settled && --state->remaining == 0)
        {
            state->settled = true;
            ModuleNamespace* ns = state->targetModule->EnsureDeferredNamespace();
            ENTER_SCRIPT_IF(scriptContext, true, false, false, !scriptContext->GetThreadContext()->IsScriptActive(),
            {
                state->resultPromise->Resolve(ns, scriptContext);
            });
        }
        return function->GetLibrary()->GetUndefined();
    }

    Var SourceTextModuleRecord::EntryDeferredImportRejected(RecyclableObject* function, CallInfo callInfo, ...)
    {
        ScriptContext* scriptContext = function->GetScriptContext();
        PROBE_STACK(scriptContext, Js::Constants::MinStackDefault);
        ARGUMENTS(args, callInfo);
        DeferredImportCallbackFunction* cb = VarTo<DeferredImportCallbackFunction>(function);
        DeferredImportJoinState* state = cb->state;
        if (!state->settled)
        {
            state->settled = true;
            Var reason = args.Info.Count > 1 ? args[1] : function->GetLibrary()->GetUndefined();
            ENTER_SCRIPT_IF(scriptContext, true, false, false, !scriptContext->GetThreadContext()->IsScriptActive(),
            {
                state->resultPromise->Reject(reason, scriptContext);
            });
        }
        return function->GetLibrary()->GetUndefined();
    }

    Var SourceTextModuleRecord::CompleteDeferredDynamicImport(JavascriptPromise* importPromise, bool wrapPassThrough)
    {
        ScriptContext* scriptContext = this->scriptContext;
        Recycler* recycler = scriptContext->GetRecycler();

        if (this->isSynthetic)
        {
            if (!WasDeclarationInitialized())
            {
                ModuleDeclarationInstantiation();
            }
            ModuleNamespace* ns = EnsureDeferredNamespace();
            ENTER_SCRIPT_IF(scriptContext, true, false, false, !scriptContext->GetThreadContext()->IsScriptActive(),
            {
                importPromise->Resolve(ns, scriptContext);
            });
            return wrapPassThrough ? JavascriptPromise::CreatePassThroughPromise(importPromise, scriptContext) : importPromise;
        }

        ModuleRecordList* seen = RecyclerNew(recycler, ModuleRecordList, recycler);
        ModuleRecordList* asyncDeps = RecyclerNew(recycler, ModuleRecordList, recycler);
        GatherAsynchronousTransitiveDependencies(this, seen, asyncDeps);

        if (asyncDeps->Count() == 0)
        {
            ModuleNamespace* ns = EnsureDeferredNamespace();
            ENTER_SCRIPT_IF(scriptContext, true, false, false, !scriptContext->GetThreadContext()->IsScriptActive(),
            {
                importPromise->Resolve(ns, scriptContext);
            });
        }
        else
        {
            DeferredImportJoinState* state = RecyclerNew(recycler, DeferredImportJoinState);
            state->targetModule = this;
            state->resultPromise = importPromise;
            state->remaining = (uint32)asyncDeps->Count();
            state->settled = false;

            DeferredImportCallbackFunction* onFulfilled = CreateDeferredImportCallbackFunction(EntryDeferredImportFulfilled, state, false, scriptContext);
            DeferredImportCallbackFunction* onRejected = CreateDeferredImportCallbackFunction(EntryDeferredImportRejected, state, true, scriptContext);

            for (int i = 0; i < asyncDeps->Count(); ++i)
            {
                SourceTextModuleRecord* dep = asyncDeps->Item(i);
                JavascriptPromise* depPromise = dep->EvaluateAndGetPromise();
                JavascriptPromiseCapability* unused = JavascriptPromise::UnusedPromiseCapability(scriptContext, depPromise);
                JavascriptPromise::PerformPromiseThen(depPromise, unused, onFulfilled, onRejected, scriptContext);
            }
        }

        return wrapPassThrough ? JavascriptPromise::CreatePassThroughPromise(importPromise, scriptContext) : importPromise;
    }

    bool SourceTextModuleRecord::HasPendingDeferredDynamicImports() const
    {
        return this->pendingDeferredPromises != nullptr && this->pendingDeferredPromises->Count() > 0;
    }

    void SourceTextModuleRecord::CompletePendingDeferredDynamicImports()
    {
        if (this->pendingDeferredPromises == nullptr)
        {
            return;
        }
        ModulePromiseList* list = this->pendingDeferredPromises;
        this->pendingDeferredPromises = nullptr;
        for (int i = 0; i < list->Count(); ++i)
        {
            CompleteDeferredDynamicImport(list->Item(i), false);
        }
    }

    void SourceTextModuleRecord::RejectPendingDeferredDynamicImports(Var reason)
    {
        if (this->pendingDeferredPromises == nullptr)
        {
            return;
        }
        ModulePromiseList* list = this->pendingDeferredPromises;
        this->pendingDeferredPromises = nullptr;
        ENTER_SCRIPT_IF(scriptContext, true, false, false, !scriptContext->GetThreadContext()->IsScriptActive(),
        {
            for (int i = 0; i < list->Count(); ++i)
            {
                list->Item(i)->Reject(reason, scriptContext);
            }
        });
    }

    bool SourceTextModuleRecord::HasPendingSourceDynamicImports() const
    {
        return this->pendingSourcePromises != nullptr && this->pendingSourcePromises->Count() > 0;
    }

    Var SourceTextModuleRecord::CompleteSourceDynamicImport(JavascriptPromise* importPromise, bool wrapPassThrough)
    {
        ScriptContext* scriptContext = this->scriptContext;
        Var ms = EnsureModuleSource();
        ENTER_SCRIPT_IF(scriptContext, true, false, false, !scriptContext->GetThreadContext()->IsScriptActive(),
        {
            if (ms != nullptr)
            {
                importPromise->Resolve(ms, scriptContext);
            }
            else
            {
                JavascriptError* syntaxErr = scriptContext->GetLibrary()->CreateSyntaxError();
                JavascriptError::SetErrorMessage(syntaxErr, JSERR_ModuleResolveImport, GetSpecifierSz(), scriptContext);
                importPromise->Reject(syntaxErr, scriptContext);
            }
        });
        return wrapPassThrough ? JavascriptPromise::CreatePassThroughPromise(importPromise, scriptContext) : importPromise;
    }

    void SourceTextModuleRecord::CompletePendingSourceDynamicImports()
    {
        if (this->pendingSourcePromises == nullptr)
        {
            return;
        }
        ModulePromiseList* list = this->pendingSourcePromises;
        this->pendingSourcePromises = nullptr;
        for (int i = 0; i < list->Count(); ++i)
        {
            CompleteSourceDynamicImport(list->Item(i), false);
        }
    }

    void SourceTextModuleRecord::RejectPendingSourceDynamicImports(Var reason)
    {
        if (this->pendingSourcePromises == nullptr)
        {
            return;
        }
        ModulePromiseList* list = this->pendingSourcePromises;
        this->pendingSourcePromises = nullptr;
        ENTER_SCRIPT_IF(scriptContext, true, false, false, !scriptContext->GetThreadContext()->IsScriptActive(),
        {
            for (int i = 0; i < list->Count(); ++i)
            {
                list->Item(i)->Reject(reason, scriptContext);
            }
        });
    }

    void SourceTextModuleRecord::EvaluateModuleSync()
    {
        if (this->errorObject != nullptr)
        {
            JavascriptExceptionOperators::Throw(this->errorObject, this->scriptContext);
        }
        if (WasEvaluated() || IsEvaluating() || IsEvaluatingAsync() || cycleRoot != nullptr || !scriptContext->GetConfig()->IsES6ModuleEnabled())
        {
            return;
        }
        ModuleEvaluationInternal(/*throwOnError=*/true, /*allowReportCompletion=*/false);
    }

    Var SourceTextModuleRecord::ModuleEvaluation()
    {
        OUTPUT_TRACE_DEBUGONLY(Js::ModulePhase, _u("ModuleEvaluation(%s)\n"), this->GetSpecifierSz());

        if (!scriptContext->GetConfig()->IsES6ModuleEnabled())
        {
            return nullptr;
        }

        if (this->errorObject != nullptr)
        {
            if (this->promise != nullptr)
            {
                ResolveOrRejectDynamicImportPromise(false, this->errorObject, scriptContext, this, false);
            }
            RejectPendingDeferredDynamicImports(this->errorObject);
            RejectPendingSourceDynamicImports(this->errorObject);
            if (isRootModule && !ReportModuleCompletion(this, this->errorObject))
            {
                JavascriptExceptionOperators::Throw(this->errorObject, scriptContext);
            }
            return scriptContext->GetLibrary()->GetUndefined();
        }

        if (!isRootModule && this->promise == nullptr && HasPendingDeferredDynamicImports())
        {
            CompletePendingDeferredDynamicImports();
            return scriptContext->GetLibrary()->GetUndefined();
        }

        Var result = ModuleEvaluationInternal(/*throwOnError=*/false, /*allowReportCompletion=*/true);
        if (HasPendingDeferredDynamicImports())
        {
            CompletePendingDeferredDynamicImports();
        }
        return result;
    }

    Var SourceTextModuleRecord::ModuleEvaluationInternal(bool throwOnError, bool allowReportCompletion)
    {
        if (WasEvaluated() || IsEvaluating() || IsEvaluatingAsync() || cycleRoot != nullptr || !scriptContext->GetConfig()->IsES6ModuleEnabled())
        {
            return nullptr;
        }

        if (this->isSynthetic)
        {
            if (this->parentModuleList == nullptr && this->promise == nullptr && !HasPendingDeferredDynamicImports() && allowReportCompletion)
            {
                SetIsRootModule();
            }
            if (!WasDeclarationInitialized())
            {
                ModuleDeclarationInstantiation();
            }
        }

        Recycler* recycler = scriptContext->GetRecycler();
        ModuleRecordList* stack = RecyclerNew(recycler, ModuleRecordList, recycler);

        try
        {
            if (!WasEvaluationPrepassed())
            {
                if (!ModuleEvaluationPrepass())
                {
                    if (throwOnError && this->errorObject != nullptr)
                    {
                        JavascriptExceptionOperators::Throw(this->errorObject, scriptContext);
                    }
                    return scriptContext->GetLibrary()->GetUndefined();
                }
            }

            Assert(this->errorObject == nullptr);
            InnerModuleEvaluation(stack, 0);
        }
        catch (const Js::JavascriptException &err)
        {
            JavascriptExceptionObject *exception = err.GetAndClear();
            Var errorObject = exception->GetThrownObject(scriptContext);
            AssertOrFailFastMsg(errorObject != nullptr, "ModuleEvaluation: null error object thrown from root function");

            for (int i = 0; i < stack->Count(); ++i)
            {
                SourceTextModuleRecord* member = stack->Item(i);
                member->SetEvaluating(false);
                member->SetEvaluatingAsync(false);
                member->asyncEvaluationOrder = 0;
                if (!member->WasEvaluated())
                {
                    member->SetWasEvaluated();
                }
                if (member->errorObject == nullptr)
                {
                    member->errorObject = errorObject;
                }
                if (member->GetPromise() != nullptr)
                {
                    ResolveOrRejectDynamicImportPromise(false, errorObject, member->scriptContext, member, false);
                }
                if (member->asyncEvaluationPromise != nullptr)
                {
                    JavascriptPromise* evalProm = member->asyncEvaluationPromise;
                    member->asyncEvaluationPromise = nullptr;
                    ENTER_SCRIPT_IF(member->scriptContext, true, false, false, !member->scriptContext->GetThreadContext()->IsScriptActive(),
                    {
                        evalProm->Reject(errorObject, member->scriptContext);
                    });
                }
            }

            SetEvaluating(false);
            SetEvaluatingAsync(false);
            this->asyncEvaluationOrder = 0;
            if (!WasEvaluated())
            {
                SetWasEvaluated();
            }
            if (this->errorObject == nullptr)
            {
                this->errorObject = errorObject;
            }
            if (this->promise != nullptr)
            {
                ResolveOrRejectDynamicImportPromise(false, errorObject, scriptContext, this, false);
            }
            if (this->asyncEvaluationPromise != nullptr)
            {
                JavascriptPromise* evalProm = this->asyncEvaluationPromise;
                this->asyncEvaluationPromise = nullptr;
                ENTER_SCRIPT_IF(scriptContext, true, false, false, !scriptContext->GetThreadContext()->IsScriptActive(),
                {
                    evalProm->Reject(errorObject, scriptContext);
                });
            }
            if (throwOnError)
            {
                JavascriptExceptionOperators::DoThrowCheckClone(exception, scriptContext);
            }
            else if (allowReportCompletion && isRootModule && !ReportModuleCompletion(this, errorObject))
            {
                JavascriptExceptionOperators::DoThrowCheckClone(exception, scriptContext);
            }
        }

        return scriptContext->GetLibrary()->GetUndefined();
    }

    uint SourceTextModuleRecord::InnerModuleEvaluation(ModuleRecordList* stack, uint index)
    {
        if (IsEvaluating() || IsEvaluatingAsync() || WasEvaluated() || cycleRoot != nullptr)
        {
            Var existingError = this->GetErrorObject();
            if (existingError != nullptr)
            {
                this->ReleaseParserResourcesForHierarchy();
                JavascriptExceptionOperators::Throw(existingError, this->scriptContext);
            }
            return index;
        }

        Assert(this->errorObject == nullptr);
        SetEvaluating(true);
        this->dfsIndex = index;
        this->dfsAncestorIndex = index;
        this->awaitedModules = 0;
        ++index;
        stack->Add(this);

        if (requestedModuleList != nullptr)
        {
            EnsureRequestedModulesOrder();
            Recycler* recycler = scriptContext->GetRecycler();
            ModuleRecordList* evaluationList = RecyclerNew(recycler, ModuleRecordList, recycler);
            ModuleRecordList* seen = nullptr;
            requestedModuleList->Map([&](ModuleRequestEntry requestEntry) {
                if (requestEntry.importPhase == ModuleImportPhase::Source)
                {
                    return;
                }
                SourceTextModuleRecord* requiredModule = nullptr;
                LPCOLESTR moduleRequestKey = SourceTextModuleRecord::GetModuleRequestKey(scriptContext->GeneralAllocator(), requestEntry.specifier, requestEntry.attributes);
                AssertOrFailFast(childrenModuleSet->TryGetValue(moduleRequestKey, &requiredModule));

                if (requestEntry.importPhase == ModuleImportPhase::Defer)
                {
                    if (seen == nullptr)
                    {
                        seen = RecyclerNew(recycler, ModuleRecordList, recycler);
                    }
                    else
                    {
                        seen->Clear();
                    }
                    GatherAsynchronousTransitiveDependencies(requiredModule, seen, evaluationList);
                }
                else if (!evaluationList->Contains(requiredModule))
                {
                    evaluationList->Add(requiredModule);
                }
            });

            for (int i = 0; i < evaluationList->Count(); ++i)
            {
                SourceTextModuleRecord* requiredModule = evaluationList->Item(i);
                index = requiredModule->InnerModuleEvaluation(stack, index);

                if (requiredModule->IsEvaluating())
                {
                    if (requiredModule->dfsAncestorIndex < this->dfsAncestorIndex)
                    {
                        this->dfsAncestorIndex = requiredModule->dfsAncestorIndex;
                    }
                }
                else
                {
                    if (requiredModule->cycleRoot != nullptr)
                    {
                        requiredModule = requiredModule->cycleRoot;
                    }
                    Var childError = requiredModule->GetErrorObject();
                    if (childError != nullptr)
                    {
                        this->ReleaseParserResourcesForHierarchy();
                        JavascriptExceptionOperators::Throw(childError, this->scriptContext);
                    }
                }

                if (requiredModule->asyncEvaluationOrder > 0)
                {
                    requiredModule->AddAsyncParent(this);
                }
            }
        }

        bool isAsyncMod = this->HasTLA();

        if (this->awaitedModules > 0 || isAsyncMod)
        {
            this->asyncEvaluationOrder = NextAsyncEvaluationOrder();
            if (this->awaitedModules == 0)
            {
                this->ExecuteAsyncModule();
            }
        }
        else
        {
            this->ExecuteSyncModule();
        }

        if (this->dfsAncestorIndex == this->dfsIndex)
        {
            while (true)
            {
                Assert(stack->Count() > 0);
                SourceTextModuleRecord* member = stack->RemoveAtEnd();
                member->SetEvaluating(false);
                member->cycleRoot = this;
                if (member->asyncEvaluationOrder > 0)
                {
                    member->SetEvaluatingAsync(true);
                }
                if (this->asyncEvaluationOrder > 0)
                {
                    this->AddCycleMember(member);
                }
                else
                {
                    if (!member->WasEvaluated())
                    {
                        member->SetWasEvaluated();
                    }
                    if (member->GetPromise() != nullptr)
                    {
                        ResolveOrRejectDynamicImportPromise(true, member->GetNamespace(), member->scriptContext, member, false);
                    }
                    if (member->GetIsRootModule())
                    {
                        ReportModuleCompletion(member, nullptr);
                    }
                }
                if (member == this)
                {
                    break;
                }
            }
        }

        return index;
    }

    void SourceTextModuleRecord::GatherAvailableAncestors(SourceTextModuleRecord* module, ModuleRecordList* execList)
    {
        if (module->asyncParentModules == nullptr)
        {
            return;
        }
        for (int i = 0; i < module->asyncParentModules->Count(); ++i)
        {
            SourceTextModuleRecord* parent = module->asyncParentModules->Item(i);
            if (!execList->Contains(parent) && (parent->cycleRoot == nullptr || parent->cycleRoot->GetErrorObject() == nullptr))
            {
                if (parent->DecrementAwaited() && parent->IsEvaluatingAsync())
                {
                    Assert(parent->asyncEvaluationOrder > 0);
                    execList->Add(parent);
                    if (!parent->HasTLA())
                    {
                        GatherAvailableAncestors(parent, execList);
                    }
                }
            }
        }
    }

    Var SourceTextModuleRecord::EntryAsyncModuleFulfilled(
        RecyclableObject* function,
        CallInfo callInfo, ...)
    {
        SourceTextModuleRecord* module = VarTo<AsyncModuleCallbackFunction>(function)->module;
        if (module->WasEvaluated() || module->asyncEvaluationOrder == 0)
        {
            return function->GetLibrary()->GetUndefined();
        }
        if (module->GetErrorObject() != nullptr)
        {
            return function->GetLibrary()->GetUndefined();
        }

        module->SetEvaluatingAsync(false);
        module->asyncEvaluationOrder = 0;
        module->SettleCycleIfComplete();

        ModuleRecordList* execList = RecyclerNew(module->scriptContext->GetRecycler(), ModuleRecordList, module->scriptContext->GetRecycler());
        GatherAvailableAncestors(module, execList);

        for (int i = 1; i < execList->Count(); ++i)
        {
            SourceTextModuleRecord* key = execList->Item(i);
            int j = i - 1;
            while (j >= 0 && execList->Item(j)->asyncEvaluationOrder > key->asyncEvaluationOrder)
            {
                execList->SetItem(j + 1, execList->Item(j));
                --j;
            }
            execList->SetItem(j + 1, key);
        }

        for (int i = 0; i < execList->Count(); ++i)
        {
            SourceTextModuleRecord* m = execList->Item(i);
            if (m->WasEvaluated() || m->GetErrorObject() != nullptr)
            {
                continue;
            }
            if (m->HasTLA())
            {
                m->ExecuteAsyncModule();
            }
            else
            {
                Var thrownError = nullptr;
                try
                {
                    m->ExecuteSyncModule();
                }
                catch (const Js::JavascriptException& err)
                {
                    thrownError = err.GetAndClear()->GetThrownObject(m->scriptContext);
                }
                if (thrownError != nullptr)
                {
                    m->PropogateRejection(thrownError);
                }
                else
                {
                    m->SettleCycleIfComplete();
                }
            }
        }

        return function->GetLibrary()->GetUndefined();
    }

    Var SourceTextModuleRecord::EntryAsyncModuleRejected(
        RecyclableObject* function,
        CallInfo callInfo, ...)
    {
        SourceTextModuleRecord* module = VarTo<AsyncModuleCallbackFunction>(function)->module;

        PROBE_STACK(module->scriptContext, Js::Constants::MinStackDefault);
        ARGUMENTS(args, callInfo);

        Assert (args.Info.Count > 1);
        module->PropogateRejection(args[1]);

        return function->GetLibrary()->GetUndefined();
    }

    void SourceTextModuleRecord::PropogateRejection(Var reason)
    {
        SetEvaluating(false);
        SetEvaluatingAsync(false);
        asyncEvaluationOrder = 0;
        if (wasEvaluated)
        {
            return;
        }

        SetWasEvaluated();

        this->errorObject = reason;
        if (this->promise != nullptr)
        {
            ResolveOrRejectDynamicImportPromise(false, reason, scriptContext, this, false);
        }
        if (this->asyncEvaluationPromise != nullptr)
        {
            JavascriptPromise* evalProm = this->asyncEvaluationPromise;
            this->asyncEvaluationPromise = nullptr;
            ENTER_SCRIPT_IF(scriptContext, true, false, false, !scriptContext->GetThreadContext()->IsScriptActive(),
            {
                evalProm->Reject(reason, scriptContext);
            });
        }
        if (isRootModule)
        {
            ReportModuleCompletion(this, errorObject);
        }

        if (this->cycleMembers != nullptr)
        {
            for (int i = 0; i < this->cycleMembers->Count(); ++i)
            {
                SourceTextModuleRecord* member = this->cycleMembers->Item(i);
                if (member != this)
                {
                    member->SetEvaluating(false);
                    member->SetEvaluatingAsync(false);
                    member->asyncEvaluationOrder = 0;
                    if (!member->WasEvaluated())
                    {
                        member->SetWasEvaluated();
                    }
                    if (member->GetPromise() != nullptr)
                    {
                        ResolveOrRejectDynamicImportPromise(false, reason, member->scriptContext, member, false);
                    }
                    if (member->asyncEvaluationPromise != nullptr)
                    {
                        JavascriptPromise* evalProm = member->asyncEvaluationPromise;
                        member->asyncEvaluationPromise = nullptr;
                        ENTER_SCRIPT_IF(member->scriptContext, true, false, false, !member->scriptContext->GetThreadContext()->IsScriptActive(),
                        {
                            evalProm->Reject(reason, member->scriptContext);
                        });
                    }
                    if (member->GetIsRootModule())
                    {
                        ReportModuleCompletion(member, reason);
                    }
                }
            }
        }

        if (this->asyncParentModules != nullptr)
        {
            for (int i = 0; i < this->asyncParentModules->Count(); ++i)
            {
                SourceTextModuleRecord* parentModule = this->asyncParentModules->Item(i);
                if (parentModule->errorObject == nullptr)
                {
                    parentModule->PropogateRejection(reason);
                }
            }
        }
    }

    HRESULT SourceTextModuleRecord::OnHostException(void* errorVar)
    {
        if (errorVar == nullptr)
        {
            return E_INVALIDARG;
        }
        if (WasParsed())
        {
            return E_INVALIDARG;
        }
        this->errorObject = errorVar;

        if (this->promise != nullptr)
        {
            SourceTextModuleRecord::ResolveOrRejectDynamicImportPromise(false, this->errorObject, this->scriptContext, this, false);
        }
        RejectPendingDeferredDynamicImports(this->errorObject);
        RejectPendingSourceDynamicImports(this->errorObject);
        if (isRootModule && !hadNotifyHostReady)
        {
            LEAVE_SCRIPT_IF_ACTIVE(scriptContext,
            {
                scriptContext->GetHostScriptContext()->NotifyHostAboutModuleReady(this, this->errorObject);
            });
            hadNotifyHostReady = true;
        }
        if (!ParentsNotified())
        {
            NotifyParentsAsNeeded();
        }
        return NOERROR;
    }

    SourceTextModuleRecord* SourceTextModuleRecord::GetChildModuleRecord(LPCOLESTR specifier) const
    {
        SourceTextModuleRecord* childModuleRecord = nullptr;
        if (childrenModuleSet == nullptr)
        {
            AssertMsg(false, "We should have some child modulerecords first before trying to get child modulerecord.");
            return nullptr;
        }
        if (!childrenModuleSet->TryGetValue(specifier, &childModuleRecord))
        {
            return nullptr;
        }
        return childModuleRecord;
    }

    SourceTextModuleRecord* SourceTextModuleRecord::GetChildModuleRecord(IdentPtr specifier, ModuleAttributeList* attributes) const
    {
        LPCOLESTR moduleRequestKey = SourceTextModuleRecord::GetModuleRequestKey(scriptContext->GeneralAllocator(), specifier, attributes);
        return GetChildModuleRecord(moduleRequestKey);
    }

    LPCOLESTR SourceTextModuleRecord::GetModuleRequestKey(ArenaAllocator* allocator, IdentPtr specifier, ModuleAttributeList* attributes)
    {
        // Canonical request identity: the specifier followed by the sorted
        // attribute key/value pairs. Components are joined with U+001F, with
        // literal U+001F bytes doubled so the encoding is unambiguous for
        // arbitrary string content. A missing WithClause is equivalent to an
        // empty attribute list, so both produce the bare specifier key.
        // The key is allocated from the given arena; callers pass the general
        // allocator, whose lifetime covers the child-module map that retains
        // insertion keys.
        const char16 separator = 0x1F;
        uint32 totalLength = specifier->Cch();
        for (ModuleAttributeEntry* entry = (attributes != nullptr) ? attributes->head : nullptr;
            entry != nullptr; entry = entry->next)
        {
            // Two components plus two separators per attribute; extra room
            // for doubled separators is added below per component.
            totalLength += 2 + entry->key->Cch() + entry->value->Cch();
        }
        // Account for separators already in `totalLength` above; now add
        // room for doubled separators inside component text.
        auto countSeparators = [](const char16* text, uint32 length) {
            uint32 count = 0;
            for (uint32 i = 0; i < length; i++)
            {
                if (text[i] == separator)
                {
                    count++;
                }
            }
            return count;
        };
        totalLength += countSeparators(specifier->Psz(), specifier->Cch());
        for (ModuleAttributeEntry* entry = (attributes != nullptr) ? attributes->head : nullptr;
            entry != nullptr; entry = entry->next)
        {
            totalLength += countSeparators(entry->key->Psz(), entry->key->Cch());
            totalLength += countSeparators(entry->value->Psz(), entry->value->Cch());
        }

        char16* key = AnewArray(allocator, char16, totalLength + 1);
        char16* cursor = key;
        auto appendComponent = [&](const char16* text, uint32 length) {
            if (cursor != key)
            {
                *cursor++ = separator;
            }
            for (uint32 i = 0; i < length; i++)
            {
                *cursor++ = text[i];
                if (text[i] == separator)
                {
                    *cursor++ = separator;
                }
            }
        };
        appendComponent(specifier->Psz(), specifier->Cch());
        for (ModuleAttributeEntry* entry = (attributes != nullptr) ? attributes->head : nullptr;
            entry != nullptr; entry = entry->next)
        {
            appendComponent(entry->key->Psz(), entry->key->Cch());
            appendComponent(entry->value->Psz(), entry->value->Cch());
        }
        *cursor = 0;
        Assert((uint32)(cursor - key) == totalLength);
        return key;
    }

    Var SourceTextModuleRecord::BuildModuleAttributesObject(ModuleAttributeList* attributes)
    {
        if (attributes == nullptr || attributes->head == nullptr)
        {
            // No attributes: the caller takes the legacy host path (or the
            // new callback with `undefined`, when the host registered it).
            return nullptr;
        }
        ScriptContext* scriptContext = GetScriptContext();
        JavascriptLibrary* library = scriptContext->GetLibrary();
        // Ownership record: Recycler-owned plain object created for one
        // synchronous host fetch. It is referenced from this frame's native
        // stack (scanned) until the host returns; the host must JsAddRef any
        // value it retains past return. Properties are plain data properties
        // on a fresh ordinary object, so no user code runs during construction.
        // OOM (JavascriptException) propagates like the other allocations on
        // this path and is converted at the API boundary.
        DynamicObject* attributesObject = library->CreateObject();
        for (ModuleAttributeEntry* entry = attributes->head; entry != nullptr; entry = entry->next)
        {
            PropertyId propertyId = EnsurePropertyIdForIdentifier(entry->key);
            JavascriptString* value = JavascriptString::NewCopyBuffer(entry->value->Psz(), entry->value->Cch(), scriptContext);
            JavascriptOperators::SetProperty(attributesObject, attributesObject, propertyId, value, scriptContext, PropertyOperation_None);
        }
        return attributesObject;
    }

    void SourceTextModuleRecord::InitializeLocalImports()
    {
        if (importRecordList != nullptr)
        {
            importRecordList->Map([&](ModuleImportOrExportEntry& importEntry) {
                SourceTextModuleRecord* childModule = this->GetChildModuleRecord(importEntry.moduleRequest, importEntry.attributes);
                ModuleNameRecord* importRecord = nullptr;
                if (importEntry.importPhase == ModuleImportPhase::Source)
                {
                    if (childModule == nullptr || childModule->EnsureModuleSource() == nullptr)
                    {
                        if (this->errorObject == nullptr)
                        {
                            JavascriptError* errorObj = scriptContext->GetLibrary()->CreateSyntaxError();
                            JavascriptError::SetErrorMessage(errorObj, JSERR_ModuleResolveImport, importEntry.localName->Psz(), scriptContext);
                            this->errorObject = errorObj;
                        }
                        return;
                    }
                }
                else if (!importEntry.isNamespaceStar)
                {
                    Js::PropertyId importName = EnsurePropertyIdForIdentifier(importEntry.importName);
                    if (!childModule->ResolveExport(importName, nullptr, &importRecord)
                        || importRecord == nullptr)
                    {
                        if (this->errorObject == nullptr)
                        {
                            JavascriptError* errorObj = scriptContext->GetLibrary()->CreateSyntaxError();
                            JavascriptError::SetErrorMessage(errorObj, JSERR_ModuleResolveImport, importEntry.importName->Psz(), scriptContext);
                            this->errorObject = errorObj;
                        }
                        return;
                    }
                    if (importRecord->bindingName == ModuleRecordBase::SourceBindingPropertyId)
                    {
                        Assert(importRecord->module != nullptr && importRecord->module->IsSourceTextModuleRecord());
                        SourceTextModuleRecord* targetModule = SourceTextModuleRecord::FromHost(importRecord->module);
                        if (targetModule->EnsureModuleSource() == nullptr)
                        {
                            if (this->errorObject == nullptr)
                            {
                                JavascriptError* errorObj = scriptContext->GetLibrary()->CreateSyntaxError();
                                JavascriptError::SetErrorMessage(errorObj, JSERR_ModuleResolveImport, importEntry.importName->Psz(), scriptContext);
                                this->errorObject = errorObj;
                            }
                            return;
                        }
                    }
                }
            });
        }
    }

    // Local exports are stored in the slotarray in the SourceTextModuleRecord.
    void SourceTextModuleRecord::InitializeLocalExports()
    {
        Recycler* recycler = scriptContext->GetRecycler();
        // Pre-fill with the undeclared-block-var sentinel (the same TDZ marker
        // used for local let/const) instead of undefined: a cross-module read
        // of a binding whose declaration has not been evaluated yet must throw
        // ReferenceError. The load paths (LdModuleSlot via ChkUndecl in the
        // emitter/interpreter helper, ModuleNamespace::GetNSSlot) check for
        // this sentinel; declaration evaluation overwrites it via StModuleSlot.
        Var undeclValue = scriptContext->GetLibrary()->GetUndeclBlockVar();
        if (localSlotCount == InvalidSlotCount)
        {
            uint currentSlotCount = 0;
            if (localExportRecordList != nullptr)
            {
                ArenaAllocator* allocator = scriptContext->GeneralAllocator();
                localExportMapByExportName = Anew(allocator, LocalExportMap, allocator);
                localExportMapByLocalName = Anew(allocator, LocalExportMap, allocator);
                localExportIndexList = Anew(allocator, LocalExportIndexList, allocator);
                localExportRecordList->Map([&](ModuleImportOrExportEntry exportEntry)
                {
                    Assert(exportEntry.moduleRequest == nullptr);
                    Assert(exportEntry.importName == nullptr);
                    PropertyId exportNameId = EnsurePropertyIdForIdentifier(exportEntry.exportName);
                    PropertyId localNameId = EnsurePropertyIdForIdentifier(exportEntry.localName);

                    // We could have exports that look local but actually exported from other module
                    // import {foo} from "module1.js"; export {foo};
                    ModuleNameRecord* importRecord = nullptr;
                    if (this->GetImportEntryList() != nullptr
                        && this->ResolveImport(localNameId, &importRecord)
                        && importRecord != nullptr)
                    {
                        return;
                    }

                    // 2G is too big already.
                    if (localExportCount >= INT_MAX)
                    {
                        this->ReleaseParserResourcesForHierarchy();
                        JavascriptError::ThrowRangeError(scriptContext, JSERR_TooManyImportExports);
                    }
                    localExportCount++;
                    uint exportSlot = UINT_MAX;

                    for (uint i = 0; i < (uint)localExportIndexList->Count(); i++)
                    {
                        if (localExportIndexList->Item(i) == localNameId)
                        {
                            exportSlot = i;
                            break;
                        }
                    }

                    if (exportSlot == UINT_MAX)
                    {
                        exportSlot = currentSlotCount;
                        localExportMapByLocalName->Add(localNameId, exportSlot);
                        localExportIndexList->Add(localNameId);
                        Assert(localExportIndexList->Item(currentSlotCount) == localNameId);
                        currentSlotCount++;
                        if (currentSlotCount >= INT_MAX - 1)
                        {
                            this->ReleaseParserResourcesForHierarchy();
                            JavascriptError::ThrowRangeError(scriptContext, JSERR_TooManyImportExports);
                        }
                    }

                    localExportMapByExportName->Add(exportNameId, exportSlot);

                });
            }
            // Slot layout: [0..currentSlotCount-1] local exports,
            // [currentSlotCount] moduleSource, [currentSlotCount+1] eager ns,
            // [currentSlotCount+2] deferred ns (localSlotCount = currentSlotCount + 1
            // so all slots satisfy slotIndex < localSlotCount + 2).
            localExportSlots = RecyclerNewArray(recycler, Field(Var), currentSlotCount + 3);
            for (uint i = 0; i < currentSlotCount; i++)
            {
                localExportSlots[i] = undeclValue;
            }
            localExportSlots[currentSlotCount] = this->moduleSourceObject;
            localExportSlots[currentSlotCount + 1] = nullptr;
            localExportSlots[currentSlotCount + 2] = nullptr;

            localSlotCount = currentSlotCount + 1;

#if ENABLE_NATIVE_CODEGEN
            if (JITManager::GetJITManager()->IsOOPJITEnabled() && JITManager::GetJITManager()->IsConnected())
            {
                PSCRIPTCONTEXT_HANDLE remoteScriptContext = this->scriptContext->GetRemoteScriptAddr(false);
                if (remoteScriptContext)
                {
                    HRESULT hr = JITManager::GetJITManager()->AddModuleRecordInfo(
                        remoteScriptContext,
                        this->GetModuleId(),
                        (intptr_t)this->GetLocalExportSlots());
                    JITManager::HandleServerCallResult(hr, RemoteCallType::StateUpdate);
                }
            }
#endif
        }
    }

    PropertyId SourceTextModuleRecord::EnsurePropertyIdForIdentifier(IdentPtr pid)
    {
        PropertyId propertyId = pid->GetPropertyId();
        if (propertyId == Js::Constants::NoProperty)
        {
            propertyId = scriptContext->GetOrAddPropertyIdTracked(pid->Psz(), pid->Cch());
            pid->SetPropertyId(propertyId);
        }
        return propertyId;
    }

    void SourceTextModuleRecord::InitializeIndirectExports()
    {
        ModuleNameRecord* exportRecord = nullptr;
        if (indirectExportRecordList != nullptr)
        {
            indirectExportRecordList->Map([&](ModuleImportOrExportEntry exportEntry)
            {
                SourceTextModuleRecord* childModuleRecord = GetChildModuleRecord(exportEntry.moduleRequest, exportEntry.attributes);
                if (childModuleRecord == nullptr)
                {
                    JavascriptError* errorObj = scriptContext->GetLibrary()->CreateReferenceError();
                    JavascriptError::SetErrorMessage(errorObj, JSERR_CannotResolveModule, exportEntry.moduleRequest->Psz(), scriptContext);
                    this->errorObject = errorObj;
                    return;
                }
                if (!exportEntry.isNamespaceStar)
                {
                    PropertyId propertyId = EnsurePropertyIdForIdentifier(exportEntry.importName);
                    if (!childModuleRecord->ResolveExport(propertyId, nullptr, &exportRecord) ||
                        (exportRecord == nullptr))
                    {
                        JavascriptError* errorObj = scriptContext->GetLibrary()->CreateSyntaxError();
                        JavascriptError::SetErrorMessage(errorObj, JSERR_ModuleResolveExport, exportEntry.exportName->Psz(), scriptContext);
                        this->errorObject = errorObj;
                        return;
                    }
                }
            });
        }
    }

    uint SourceTextModuleRecord::GetLocalExportSlotIndexByExportName(PropertyId exportNameId)
    {
        Assert(localSlotCount != 0);
        Assert(localExportSlots != nullptr);
        uint slotIndex = InvalidSlotIndex;
        if (!localExportMapByExportName->TryGetValue(exportNameId, &slotIndex))
        {
            AssertMsg(false, "exportNameId is not in local export list");
            return InvalidSlotIndex;
        }
        else
        {
            return slotIndex;
        }
    }

    uint SourceTextModuleRecord::GetLocalExportSlotIndexByLocalName(PropertyId localNameId)
    {
        Assert(localSlotCount != 0 ||
            localNameId == ModuleRecordBase::NamespaceBindingPropertyId ||
            localNameId == ModuleRecordBase::DeferredNamespaceBindingPropertyId ||
            localNameId == ModuleRecordBase::SourceBindingPropertyId);
        Assert(localExportSlots != nullptr);
        uint slotIndex = InvalidSlotIndex;
        if (localNameId == ModuleRecordBase::NamespaceBindingPropertyId)
        {
            return localSlotCount;  // namespace is put on the second-to-last slot.
        }
        else if (localNameId == ModuleRecordBase::DeferredNamespaceBindingPropertyId)
        {
            return localSlotCount + 1;  // deferred namespace is put on the last slot.
        }
        else if (localNameId == ModuleRecordBase::SourceBindingPropertyId)
        {
            Assert(localSlotCount > 0);
            return localSlotCount - 1;  // module source sits immediately before namespace.
        }
        else if (!localExportMapByLocalName->TryGetValue(localNameId, &slotIndex))
        {
            AssertMsg(false, "exportNameId is not in local export list");
            return InvalidSlotIndex;
        }
        return slotIndex;
    }

    // static
    Var SourceTextModuleRecord::ResolveOrRejectDynamicImportPromise(bool isResolve, Var value, ScriptContext *scriptContext, SourceTextModuleRecord *moduleRecord, bool useReturn)
    {
        bool isScriptActive = scriptContext->GetThreadContext()->IsScriptActive();
        JavascriptPromise *promise = nullptr;
        if (moduleRecord != nullptr)
        {
            promise = moduleRecord->GetPromise();
        }

        if (promise == nullptr)
        {
            promise = JavascriptPromise::CreateEnginePromise(scriptContext);
        }

        ENTER_SCRIPT_IF(scriptContext, true, false, false, !isScriptActive,
        {
            if (isResolve)
            {
                promise->Resolve(value, scriptContext);
            }
            else
            {
                promise->Reject(value, scriptContext);
            }
        });

        if (moduleRecord != nullptr)
        {
            moduleRecord->SetPromise(nullptr);
            if (!moduleRecord->WasEvaluated())
            {
                moduleRecord->SetWasEvaluated();
            }
            if (useReturn)
            {
                return JavascriptPromise::CreatePassThroughPromise(promise, scriptContext);
            }
        }
        return promise;
    }

    Var SourceTextModuleRecord::GetImportMetaObject()
    {
        if (this->importMetaObject)
        {
            return this->importMetaObject;
        }

        ScriptContext* scriptContext = this->GetScriptContext();
        JavascriptLibrary* library = scriptContext->GetLibrary();

        this->importMetaObject = library->CreateObject(library->GetNull());

        OUTPUT_TRACE_DEBUGONLY(Js::ModulePhase, _u("InitializeImportMeta %s\n"), this->GetSpecifierSz());
        LEAVE_SCRIPT_IF_ACTIVE(scriptContext,
        {
            scriptContext->GetHostScriptContext()->InitializeImportMeta(this, this->importMetaObject);
        });

        return this->importMetaObject;
    }

    template<>
    bool VarIsImpl<AsyncModuleCallbackFunction>(RecyclableObject* obj)
    {
        return VarIs<JavascriptFunction>(obj) && (
            VirtualTableInfo<AsyncModuleCallbackFunction>::HasVirtualTable(obj) ||
            VirtualTableInfo<CrossSiteObject<AsyncModuleCallbackFunction>>::HasVirtualTable(obj)
        );
    }

    template<>
    bool VarIsImpl<DeferredImportCallbackFunction>(RecyclableObject* obj)
    {
        return VarIs<JavascriptFunction>(obj) && (
            VirtualTableInfo<DeferredImportCallbackFunction>::HasVirtualTable(obj) ||
            VirtualTableInfo<CrossSiteObject<DeferredImportCallbackFunction>>::HasVirtualTable(obj)
        );
    }

}
