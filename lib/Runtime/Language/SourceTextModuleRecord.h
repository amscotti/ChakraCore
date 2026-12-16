//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#pragma once

namespace Js
{
    class SourceTextModuleRecord;
    typedef JsUtil::BaseDictionary<LPCOLESTR, SourceTextModuleRecord*, ArenaAllocator, PowerOf2SizePolicy> ChildModuleRecordSet;
    typedef JsUtil::BaseDictionary<SourceTextModuleRecord*, SourceTextModuleRecord*, ArenaAllocator, PowerOf2SizePolicy> ParentModuleRecordSet;
    typedef JsUtil::BaseDictionary<PropertyId, uint, ArenaAllocator, PowerOf2SizePolicy> LocalExportMap;
    typedef JsUtil::BaseDictionary<PropertyId, ModuleNameRecord, ArenaAllocator, PowerOf2SizePolicy> ResolvedExportMap;
    typedef JsUtil::List<PropertyId, ArenaAllocator> LocalExportIndexList;
    typedef JsUtil::List<JavascriptPromise*> ModulePromiseList;

    class SourceTextModuleRecord : public ModuleRecordBase
    {
    public:
        friend class ModuleNamespace;
        friend class JavascriptLibrary;

        SourceTextModuleRecord(ScriptContext* scriptContext);
        ModuleRequestList* GetRequestedModuleList() const { return requestedModuleList; }
        ModuleImportOrExportEntryList* GetImportEntryList() const { return importRecordList; }
        ModuleImportOrExportEntryList* GetLocalExportEntryList() const { return localExportRecordList; }
        ModuleImportOrExportEntryList* GetIndirectExportEntryList() const { return indirectExportRecordList; }
        ModuleImportOrExportEntryList* GetStarExportRecordList() const { return starExportRecordList; }
        virtual ExportedNames* GetExportedNames(ExportModuleRecordList* exportStarSet) override;
        virtual bool IsSourceTextModuleRecord() override { return true; } // we don't really have other kind of modulerecord at this time.

        // return false when "ambiguous".
        // otherwise nullptr means "null" where we have circular reference/cannot resolve.
        bool ResolveExport(PropertyId exportName, ResolveSet* resolveSet, ModuleNameRecord** exportRecord) override;
        bool ResolveImport(PropertyId localName, ModuleNameRecord** importRecord);
        bool ModuleDeclarationInstantiation() override;
        void GenerateRootFunction();
        Var ModuleEvaluation() override;
        bool ModuleEvaluationPrepass();
        void PropogateRejection(Var reason);
        virtual ModuleNamespace* GetNamespace() override;
        virtual void SetNamespace(ModuleNamespace* moduleNamespace) override;
        virtual ModuleNamespace* GetDeferredNamespace() override;
        virtual void SetDeferredNamespace(ModuleNamespace* moduleNamespace) override;
        ModuleNamespace* EnsureDeferredNamespace();
        virtual Var GetModuleSource() override;
        virtual void SetModuleSource(Var moduleSource) override;
        Var EnsureModuleSource();

        bool HasTLA() const { return hasTLA; }
        bool IsModuleSCCEvaluated() const;
        bool ReadyForSyncExecution() const;
        bool ReadyForSyncExecution(ModuleRecordList* seen) const;
        void EvaluateModuleSync();
        JavascriptPromise* EvaluateAndGetPromise();
        JavascriptPromise* EnsureAsyncEvaluationPromise();
        static void GatherAsynchronousTransitiveDependencies(
            SourceTextModuleRecord* module,
            ModuleRecordList* seen,
            ModuleRecordList* result);

        void Finalize(bool isShutdown) override;
        void Dispose(bool isShutdown) override { return; }
        void Mark(Recycler * recycler) override { return; }

        HRESULT ResolveExternalModuleDependencies();
        void EnsureChildModuleSet(ScriptContext *scriptContext);
        bool ConfirmChildrenParsed();

        void* GetHostDefined() const { return hostDefined; }
        void SetHostDefined(void* hostObj) { hostDefined = hostObj; }

        void SetSpecifier(Var specifier) { this->normalizedSpecifier = specifier; }
        Var GetSpecifier() const { return normalizedSpecifier; }
        const char16 *GetSpecifierSz() const
        {
            return this->normalizedSpecifier != nullptr ? 
                VarTo<JavascriptString>(this->normalizedSpecifier)->GetSz() : _u("module"); 
        }

        Var GetErrorObject() const
        {
            if (errorObject != nullptr)
            {
                return errorObject;
            }
            if (cycleRoot != nullptr && cycleRoot != this)
            {
                return cycleRoot->errorObject;
            }
            return nullptr;
        }

        bool WasParsed() const { return wasParsed; }
        void SetWasParsed() { wasParsed = true; }
        bool WasEvaluationPrepassed() const { return wasPrepassed; }
        void SetEvaluationPrepassed() { wasPrepassed = true; }
        bool IsEvaluating() const { return evaluating; }
        void SetEvaluating(bool status) { evaluating = status; }
        bool IsEvaluatingAsync() const { return evaluatingAsync; }
        void SetEvaluatingAsync(bool status) { evaluatingAsync = status; }
        void IncrementAwaited() { ++awaitedModules; }
        bool DecrementAwaited() { return (--awaitedModules) == 0; }
        SourceTextModuleRecord* GetCycleRoot() const { return cycleRoot; }
        bool WasDeclarationInitialized() const { return wasDeclarationInitialized; }
        void SetWasDeclarationInitialized() { wasDeclarationInitialized = true; }
        void SetIsRootModule(bool value = true) { isRootModule = value; }
        bool GetIsRootModule() { return isRootModule; }
        JavascriptPromise *GetPromise() { return this->promise; }
        void SetPromise(JavascriptPromise *value) { this->promise = value; }

        Var GetImportMetaObject();

        void SetImportRecordList(ModuleImportOrExportEntryList* importList) { importRecordList = importList; }
        void SetLocalExportRecordList(ModuleImportOrExportEntryList* localExports) { localExportRecordList = localExports; }
        void SetIndirectExportRecordList(ModuleImportOrExportEntryList* indirectExports) { indirectExportRecordList = indirectExports; }
        void SetStarExportRecordList(ModuleImportOrExportEntryList* starExports) { starExportRecordList = starExports; }
        void SetRequestedModuleList(ModuleRequestList* requestModules) { requestedModuleList = requestModules; }

        ScriptContext* GetScriptContext() const { return scriptContext; }
        HRESULT ParseSource(__in_bcount(sourceLength) byte* sourceText, uint32 sourceLength, SRCINFO * srcInfo, Var* exceptionVar, bool isUtf8);
        HRESULT OnHostException(void* errorVar);

        static SourceTextModuleRecord* FromHost(void* hostModuleRecord)
        {
            SourceTextModuleRecord* moduleRecord = static_cast<SourceTextModuleRecord*>(hostModuleRecord);
            Assert((moduleRecord == nullptr) || (moduleRecord->magicNumber == moduleRecord->ModuleMagicNumber));
            return moduleRecord;
        }

        static bool Is(void* hostModuleRecord)
        {
            SourceTextModuleRecord* moduleRecord = static_cast<SourceTextModuleRecord*>(hostModuleRecord);
            if (moduleRecord != nullptr && (moduleRecord->magicNumber == moduleRecord->ModuleMagicNumber))
            {
                return true;
            }
            return false;
        }

        static SourceTextModuleRecord* Create(ScriptContext* scriptContext);

        typedef void (*SyntheticModuleEvalTrampoline)(
            SourceTextModuleRecord* moduleRecord,
            void* callbackFn,
            void* callbackState);

        static SourceTextModuleRecord* CreateSynthetic(
            ScriptContext* scriptContext,
            Var specifier,
            const PropertyId* exportNameIds,
            uint exportNameCount,
            SyntheticModuleEvalTrampoline evalTrampoline,
            void* evalCallbackFn,
            void* evalCallbackState);

        bool IsSyntheticModule() const { return isSynthetic; }
        bool SetSyntheticExport(PropertyId exportNameId, Var exportValue);
        LocalExportIndexList* GetSyntheticExportIndexList() const { return localExportIndexList; }

        static Var EntryAsyncModuleFulfilled(
            RecyclableObject* function,
            CallInfo callInfo, ...);

        static Var EntryAsyncModuleRejected(
            RecyclableObject* function,
            CallInfo callInfo, ...);

        static Var EntryDeferredImportFulfilled(
            RecyclableObject* function,
            CallInfo callInfo, ...);

        static Var EntryDeferredImportRejected(
            RecyclableObject* function,
            CallInfo callInfo, ...);

        uint GetLocalExportSlotIndexByExportName(PropertyId exportNameId);
        uint GetLocalExportSlotIndexByLocalName(PropertyId localNameId);
        Field(Var)* GetLocalExportSlots() const { return localExportSlots; }
        uint GetLocalExportSlotCount() const { return localSlotCount; }
        uint GetModuleId() const { return moduleId; }
        uint GetLocalExportCount() const { return localExportCount; }

        ModuleNameRecord* GetNamespaceNameRecord() { return &namespaceRecord; }
        ModuleNameRecord* GetDeferredNamespaceNameRecord() { return &deferredNamespaceRecord; }
        ModuleNameRecord* GetSourceNameRecord() { return &sourceRecord; }

        SourceTextModuleRecord* GetChildModuleRecord(LPCOLESTR specifier) const;
        SourceTextModuleRecord* GetChildModuleRecord(IdentPtr specifier, ModuleAttributeList* attributes) const;

        void SetParent(SourceTextModuleRecord* parentRecord, LPCOLESTR moduleRequestKey);

        // Builds the canonical identity key for a module request: the
        // specifier plus the sorted attribute list. Requests that differ in
        // attributes map to different keys (and therefore different child
        // records); a missing WithClause is equivalent to an empty one.
        static LPCOLESTR GetModuleRequestKey(ArenaAllocator* allocator, IdentPtr specifier, ModuleAttributeList* attributes);

        // Builds the engine-created attributes object (string -> string,
        // keys in sorted order) handed to the host fetch callback. Returns
        // nullptr when there are no attributes, which the caller maps to
        // `undefined` (or the legacy host path).
        Var BuildModuleAttributesObject(ModuleAttributeList* attributes);
        Utf8SourceInfo* GetSourceInfo() { return this->pSourceInfo; }
        static Var ResolveOrRejectDynamicImportPromise(bool isResolve, Var value, ScriptContext *scriptContext, SourceTextModuleRecord *mr = nullptr, bool useReturn = true);
        Var PostProcessDynamicModuleImport(bool isDeferred = false, bool isSource = false);

    private:
        const static uint InvalidModuleIndex = 0xffffffff;
        const static uint InvalidSlotCount = 0xffffffff;
        const static uint InvalidSlotIndex = 0xffffffff;
        // TODO: move non-GC fields out to avoid false reference?
        Field(bool) confirmedReady = false;
        Field(bool) notifying = false;
        Field(bool) wasPrepassed = false;
        Field(bool) wasParsed = false;
        Field(bool) wasDeclarationInitialized = false;
        Field(bool) parentsNotified = false;
        Field(bool) isRootModule = false;
        Field(bool) hadNotifyHostReady = false;
        Field(bool) evaluating = false;
        Field(bool) evaluatingAsync = false;
        Field(bool) requestedModulesReversed = false;
        Field(bool) isSynthetic = false;
        Field(bool) hasTLA = false;
        FieldNoBarrier(SyntheticModuleEvalTrampoline) syntheticEvalTrampoline;
        FieldNoBarrier(void*) syntheticEvalCallbackFn;
        FieldNoBarrier(void*) syntheticCallbackState;
        Field(JavascriptGenerator*) generator;
        Field(ParseNodeProg *) parseTree; // This is the parsed tree resulted from compilation.
        Field(Utf8SourceInfo*) pSourceInfo;
        Field(uint) sourceIndex;
        FieldNoBarrier(Parser*) parser;  // we'll need to keep the parser around till we are done with bytecode gen.
        Field(ScriptContext*) scriptContext;
        Field(ModuleRequestList*) requestedModuleList;
        Field(ModuleImportOrExportEntryList*) importRecordList;
        Field(ModuleImportOrExportEntryList*) localExportRecordList;
        Field(ModuleImportOrExportEntryList*) indirectExportRecordList;
        Field(ModuleImportOrExportEntryList*) starExportRecordList;
        Field(ChildModuleRecordSet*) childrenModuleSet;
        Field(ModuleRecordList*) parentModuleList;
        Field(ModuleRecordList*) asyncParentModules;
        Field(ModuleRecordList*) cycleMembers;
        Field(SourceTextModuleRecord*) cycleRoot;
        Field(LocalExportMap*) localExportMapByExportName;  // from propertyId to index map: for bytecode gen.
        Field(LocalExportMap*) localExportMapByLocalName;  // from propertyId to index map: for bytecode gen.
        Field(LocalExportIndexList*) localExportIndexList; // from index to propertyId: for typehandler.
        Field(ExportedNames*) exportedNames;
        Field(ResolvedExportMap*) resolvedExportMap;

        Field(Js::JavascriptFunction*) rootFunction;
        Field(void*) hostDefined;
        Field(Var) normalizedSpecifier;
        Field(Var) errorObject;
        Field(Field(Var)*) localExportSlots;
        Field(uint) localSlotCount;

        // module export allows aliasing, like export {foo as foo1, foo2, foo3}.
        Field(uint) localExportCount;
        Field(uint) moduleId;

        // for Top level Await (ES2025 cyclic module evaluation)
        Field(uint) awaitedModules;
        Field(uint) dfsIndex;
        Field(uint) dfsAncestorIndex;
        Field(uint64) asyncEvaluationOrder;

        Field(ModuleNameRecord) namespaceRecord;
        Field(ModuleNameRecord) deferredNamespaceRecord;
        Field(ModuleNameRecord) sourceRecord;
        Field(JavascriptPromise*) promise;
        Field(JavascriptPromise*) asyncEvaluationPromise;
        Field(ModulePromiseList*) pendingDeferredPromises;
        Field(ModulePromiseList*) pendingSourcePromises;

        Field(Var) importMetaObject;

        Var ModuleEvaluationInternal(bool throwOnError, bool allowReportCompletion);
        Var CompleteDeferredDynamicImport(JavascriptPromise* importPromise, bool wrapPassThrough);
        void CompletePendingDeferredDynamicImports();
        void RejectPendingDeferredDynamicImports(Var reason);
        bool HasPendingDeferredDynamicImports() const;
        Var CompleteSourceDynamicImport(JavascriptPromise* importPromise, bool wrapPassThrough);
        void CompletePendingSourceDynamicImports();
        void RejectPendingSourceDynamicImports(Var reason);
        bool HasPendingSourceDynamicImports() const;
        void EnsureRequestedModulesOrder();
        uint InnerModuleEvaluation(ModuleRecordList* stack, uint index);
        void ExecuteSyncModule();
        void ExecuteAsyncModule();
        void AddAsyncParent(SourceTextModuleRecord* parentModule);
        void AddCycleMember(SourceTextModuleRecord* member);
        void SettleCycleIfComplete();
        static void GatherAvailableAncestors(SourceTextModuleRecord* module, ModuleRecordList* execList);
        static uint64 NextAsyncEvaluationOrder();

        HRESULT PostParseProcess();
        HRESULT PrepareForModuleDeclarationInitialization();
        void ReleaseParserResources();
        void ReleaseParserResourcesForHierarchy();
        void ImportModuleListsFromParser();
        HRESULT OnChildModuleReady(SourceTextModuleRecord* childModule, Var errorObj);
        void NotifyParentsAsNeeded();
        void CleanupBeforeExecution();
        void InitializeLocalImports();
        void InitializeLocalExports();
        void InitializeIndirectExports();
        bool ParentsNotified() const { return parentsNotified; }
        void SetParentsNotified() { parentsNotified = true; }
        PropertyId EnsurePropertyIdForIdentifier(IdentPtr pid);
        LocalExportMap* GetLocalExportMap() const { return localExportMapByExportName; }
        LocalExportIndexList* GetLocalExportIndexList() const { return localExportIndexList; }
        ResolvedExportMap* GetExportedNamesMap() const { return resolvedExportMap; }
    };

    struct ServerSourceTextModuleRecord
    {
        uint moduleId;
        Field(Var)* localExportSlotsAddr;
    };

    class AsyncModuleCallbackFunction : public RuntimeFunction
    {
    protected:
        DEFINE_VTABLE_CTOR(AsyncModuleCallbackFunction, RuntimeFunction);
        DEFINE_MARSHAL_OBJECT_TO_SCRIPT_CONTEXT(AsyncModuleCallbackFunction);

    public:
        AsyncModuleCallbackFunction(
            DynamicType* type,
            FunctionInfo* functionInfo,
            SourceTextModuleRecord* module) :
                RuntimeFunction(type, functionInfo),
                module(module) {}

        Field(SourceTextModuleRecord*) module;
    };

    template<>
    bool VarIsImpl<AsyncModuleCallbackFunction>(RecyclableObject* obj);

    struct DeferredImportJoinState
    {
        Field(SourceTextModuleRecord*) targetModule;
        Field(JavascriptPromise*) resultPromise;
        Field(uint32) remaining;
        Field(bool) settled;
    };

    class DeferredImportCallbackFunction : public RuntimeFunction
    {
    protected:
        DEFINE_VTABLE_CTOR(DeferredImportCallbackFunction, RuntimeFunction);
        DEFINE_MARSHAL_OBJECT_TO_SCRIPT_CONTEXT(DeferredImportCallbackFunction);

    public:
        DeferredImportCallbackFunction(
            DynamicType* type,
            FunctionInfo* functionInfo,
            DeferredImportJoinState* state,
            bool isRejection) :
                RuntimeFunction(type, functionInfo),
                state(state),
                isRejection(isRejection) {}

        Field(DeferredImportJoinState*) state;
        Field(bool) isRejection;
    };

    template<>
    bool VarIsImpl<DeferredImportCallbackFunction>(RecyclableObject* obj);

}
