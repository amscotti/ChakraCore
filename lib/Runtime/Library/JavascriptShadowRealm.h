//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#pragma once

namespace Js
{
    // Ownership & GC lifetime record (see doc/memory-management.md section 3):
    // - Resource / creation:
    //   1. `JavascriptShadowRealm` (DynamicObject subclass in caller's Recycler heap) created in
    //      `JavascriptShadowRealm::NewInstance` after `OrdinaryCreateFromConstructor`.
    //   2. Inner `ScriptContext` created via `ScriptContext::New(threadContext)` (`HeapNew`) with
    //      `isShadowRealm = true`, initialized via `Initialize()`, and paired with a heap-allocated
    //      `ShadowRealmHostScriptContext` (`HeapNew`) installed via `SetHostScriptContext`.
    //   3. `JavascriptWrappedFunction` (`JavascriptFunction` subclass) and
    //      `ShadowRealmImportValueStepFunction` / `ShadowRealmPromiseTaskFunction` (`RuntimeFunction`
    //      subclasses) allocated in Recycler heap with `Field(...)` write barriers.
    // - Domain & allocator:
    //   - `JavascriptShadowRealm`, `JavascriptWrappedFunction`, step/task functions, `JavascriptLibrary`,
    //     and `GlobalObject`: Recycler heap (shared across the `ThreadContext`).
    //   - Inner `ScriptContext` and `ShadowRealmHostScriptContext`: engine C++ heap (`HeapNew` /
    //     `HeapDelete`), bound to the inner `JavascriptLibrary` lifetime.
    // - Owner & transfer:
    //   - `ScriptContext::InitializeGlobalObject()` initially pins `globalObject` with
    //     `recycler->RootAddRef(globalObject)`.
    //   - Once `JavascriptShadowRealm::NewInstance` stores `realmLibrary` in its `Field(JavascriptLibrary*)`
    //     member and detaches `AutoPtr<ScriptContext>`, it calls `recycler->RootRelease(globalObject)`.
    //   - Thereafter the inner realm is kept alive solely by traced Recycler edges from:
    //     (a) `JavascriptShadowRealm::realmLibrary`,
    //     (b) any reachable `JavascriptWrappedFunction::wrappedTargetFunction`, or
    //     (c) any reachable inner object/closure/module/promise/queued task (whose `Type` points to
    //         the inner `JavascriptLibrary`).
    //   - On failure before detach, a stack cleanup guard releases `globalObject` and marks the
    //     `ScriptContext` closed before `~AutoPtr<ScriptContext>` deletes it, preventing pinned leaks.
    //   - Inner `JavascriptLibrary::shadowRealmHostDelegateWeakRef` holds a `RecyclerWeakReference`
    //     to a non-ShadowRealm host `JavascriptLibrary*` (or falls back to live `scriptContextList`
    //     entries) so inner realms outliving an intermediate `$262.createRealm()` have no dangling
    //     raw `ScriptContext*` pointers.
    // - Invalidation & reentrancy:
    //   - `evaluate`, `importValue`, and `JavascriptWrappedFunction::EntryCall` can reenter arbitrary
    //     JS across realms and trigger GC.
    //   - Arguments/return values crossing boundaries are wrapped or converted before/after execution,
    //     keeping stack locals traced by Recycler.
    //   - `AutoShadowRealmHostScriptContext` pushes/pops `HostScriptContext` on `ThreadContext`
    //     (never calling nested `BEGIN_ENTER_SCRIPT`) so host callbacks resolve against the active realm.
    //   - Any abrupt completion in the inner realm or during `CopyNameAndLength` / `GetFunctionRealm`
    //     is caught (`err.GetAndClear()`), and a fresh `SyntaxError` (compile error in `evaluate`) or
    //     `TypeError` (runtime/boundary/import failure) is constructed in the caller realm.
    // - Thread / context:
    //   - Same `ThreadContext` (thread-affine); inner and outer realms share `Recycler`, `PageAllocator`,
    //     and `PropertyRecord` table on `ThreadContext`.
    // - Release / teardown:
    //   - When all Recycler references to the inner realm die, `JavascriptLibrary::Finalize`/`Dispose`
    //     closes and deletes `ScriptContext`, which calls `ClearHostScriptContext()` -> `Delete()`
    //     to `HeapDelete` `ShadowRealmHostScriptContext`.
    //   - At `ThreadContext::~ThreadContext()`, `ScriptContext::MarkForClose`/`Close` closes any live
    //     contexts on `scriptContextList`; `ScriptContext::Close` and `~ScriptContext` skip
    //     `RootRelease(globalObject)` for `IsShadowRealm()` (mirroring `IsJSRT()`).

    class ShadowRealmHostScriptContext final : public HostScriptContext
    {
    public:
        ShadowRealmHostScriptContext(ScriptContext* scriptContext);

        virtual void Delete() override;
        virtual HRESULT GetPreviousHostScriptContext(__deref_out HostScriptContext** ppUnkCaller) override;
        virtual HRESULT PushHostScriptContext() override;
        virtual void PopHostScriptContext() override;

        virtual HRESULT SetCaller(IUnknown* punkNew, IUnknown** ppunkPrev) override;
        virtual HRESULT GetDispatchExCaller(__deref_out void** dispatchExCaller) override;
        virtual void ReleaseDispatchExCaller(_In_ void* dispatchExCaller) override;
        virtual Js::ModuleRoot* GetModuleRoot(int moduleID) override;
        virtual HRESULT CheckCrossDomainScriptContext(_In_ Js::ScriptContext* scriptContext) override;

        virtual HRESULT GetHostContextUrl(_In_ DWORD_PTR hostSourceContext, _Out_ BSTR& pUrl) override;
        virtual BOOL HasCaller() override;
        virtual void CleanDynamicCodeCache() override;
        virtual HRESULT VerifyDOMSecurity(Js::ScriptContext* targetContext, Js::Var obj) override;

        virtual HRESULT CheckEvalRestriction() override;
        virtual HRESULT HostExceptionFromHRESULT(HRESULT hr, Js::Var* outError) override;

        virtual HRESULT GetExternalJitData(ExternalJitData id, void* data) override;
        virtual HRESULT SetDispatchInvoke(Js::JavascriptMethod dispatchInvoke) override;
        virtual HRESULT EnqueuePromiseTask(Js::Var varTask) override;

        virtual HRESULT FetchImportedModule(Js::ModuleRecordBase* referencingModule, LPCOLESTR specifier, Js::Var attributes, Js::ModuleRecordBase** dependentModuleRecord) override;
        virtual HRESULT FetchImportedModuleFromScript(DWORD_PTR dwReferencingSourceContext, LPCOLESTR specifier, Js::Var attributes, Js::ModuleRecordBase** dependentModuleRecord) override;
        virtual HRESULT NotifyHostAboutModuleReady(Js::ModuleRecordBase* referencingModule, Js::Var exceptionVar) override;
        virtual HRESULT InitializeImportMeta(Js::ModuleRecordBase* referencingModule, Js::Var importMetaObject) override;
        virtual bool ReportModuleCompletion(Js::ModuleRecordBase* module, Js::Var exception) override;

        virtual HRESULT ThrowIfFailed(HRESULT hr) override;
        virtual bool SetCrossSiteForFunctionType(Js::JavascriptFunction* function) override;

#if DBG_DUMP || defined(PROFILE_EXEC) || defined(PROFILE_MEM)
        virtual void EnsureParentInfo(Js::ScriptContext* scriptContext = NULL) override;
#endif
#if DBG
        virtual bool IsHostCrossSiteThunk(Js::JavascriptMethod address) override;
#endif

    private:
        HostScriptContext* ResolveDelegateHostScriptContext();
        JavascriptLibrary* ResolveDelegateHostLibrary();
    };

    class JavascriptShadowRealm : public DynamicObject
    {
    private:
        DEFINE_VTABLE_CTOR(JavascriptShadowRealm, DynamicObject);
        DEFINE_MARSHAL_OBJECT_TO_SCRIPT_CONTEXT(JavascriptShadowRealm);

        Field(JavascriptLibrary*) realmLibrary;

    public:
        JavascriptShadowRealm(DynamicType* type, JavascriptLibrary* realmLibrary);

        JavascriptLibrary* GetRealmLibrary() const { return this->realmLibrary; }
        void SetRealmLibrary(JavascriptLibrary* library) { this->realmLibrary = library; }

        class EntryInfo
        {
        public:
            static FunctionInfo NewInstance;
            static FunctionInfo Evaluate;
            static FunctionInfo ImportValue;
        };

        static Var NewInstance(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryEvaluate(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryImportValue(RecyclableObject* function, CallInfo callInfo, ...);

        static Var GetWrappedValue(ScriptContext* destContext, ScriptContext* errorContext, Var value);
        static RecyclableObject* CreateWrappedFunction(ScriptContext* destContext, ScriptContext* errorContext, RecyclableObject* target);

        virtual BOOL GetDiagValueString(StringBuilder<ArenaAllocator>* stringBuilder, ScriptContext* requestContext) override;
        virtual BOOL GetDiagTypeString(StringBuilder<ArenaAllocator>* stringBuilder, ScriptContext* requestContext) override;

#if ENABLE_TTD
        virtual void MarkVisitKindSpecificPtrs(TTD::SnapshotExtractor* extractor) override;
        virtual TTD::NSSnapObjects::SnapObjectType GetSnapTag_TTD() const override;
        virtual void ExtractSnapObjectDataInto(TTD::NSSnapObjects::SnapObject* objData, TTD::SlabAllocator& alloc) override;
#endif
    };

    template <> bool VarIsImpl<JavascriptShadowRealm>(RecyclableObject* obj);

    class JavascriptWrappedFunction : public JavascriptFunction
    {
    protected:
        DEFINE_VTABLE_CTOR(JavascriptWrappedFunction, JavascriptFunction);
        DEFINE_MARSHAL_OBJECT_TO_SCRIPT_CONTEXT(JavascriptWrappedFunction);

    private:
        Field(RecyclableObject*) wrappedTargetFunction;

    public:
        JavascriptWrappedFunction(DynamicType* type, FunctionInfo* functionInfo, RecyclableObject* targetFunction);

        RecyclableObject* GetWrappedTargetFunction() const { return this->wrappedTargetFunction; }
        virtual inline BOOL IsConstructor() const override { return FALSE; }

        static Var EntryCall(RecyclableObject* function, CallInfo callInfo, ...);

        class EntryInfo
        {
        public:
            static FunctionInfo Call;
        };

#if ENABLE_TTD
        virtual void MarkVisitKindSpecificPtrs(TTD::SnapshotExtractor* extractor) override;
        virtual TTD::NSSnapObjects::SnapObjectType GetSnapTag_TTD() const override;
        virtual void ExtractSnapObjectDataInto(TTD::NSSnapObjects::SnapObject* objData, TTD::SlabAllocator& alloc) override;
#endif
    };

    template <> bool VarIsImpl<JavascriptWrappedFunction>(RecyclableObject* obj);

    class ShadowRealmImportValueStepFunction : public RuntimeFunction
    {
    protected:
        DEFINE_VTABLE_CTOR(ShadowRealmImportValueStepFunction, RuntimeFunction);
        DEFINE_MARSHAL_OBJECT_TO_SCRIPT_CONTEXT(ShadowRealmImportValueStepFunction);

    private:
        Field(JavascriptPromise*) targetPromise;
        Field(JavascriptString*) exportName;
        Field(bool) isReject;

    public:
        ShadowRealmImportValueStepFunction(DynamicType* type, FunctionInfo* functionInfo, JavascriptPromise* targetPromise, JavascriptString* exportName, bool isReject);

        static Var EntryStep(RecyclableObject* function, CallInfo callInfo, ...);

#if ENABLE_TTD
        virtual void MarkVisitKindSpecificPtrs(TTD::SnapshotExtractor* extractor) override;
        virtual TTD::NSSnapObjects::SnapObjectType GetSnapTag_TTD() const override;
        virtual void ExtractSnapObjectDataInto(TTD::NSSnapObjects::SnapObject* objData, TTD::SlabAllocator& alloc) override;
#endif
    };

    template <> bool VarIsImpl<ShadowRealmImportValueStepFunction>(RecyclableObject* obj);

    class ShadowRealmPromiseTaskFunction : public RuntimeFunction
    {
    protected:
        DEFINE_VTABLE_CTOR(ShadowRealmPromiseTaskFunction, RuntimeFunction);
        DEFINE_MARSHAL_OBJECT_TO_SCRIPT_CONTEXT(ShadowRealmPromiseTaskFunction);

    private:
        Field(RecyclableObject*) innerTask;

    public:
        ShadowRealmPromiseTaskFunction(DynamicType* type, FunctionInfo* functionInfo, RecyclableObject* innerTask);

        static Var EntryTask(RecyclableObject* function, CallInfo callInfo, ...);

#if ENABLE_TTD
        virtual void MarkVisitKindSpecificPtrs(TTD::SnapshotExtractor* extractor) override;
        virtual TTD::NSSnapObjects::SnapObjectType GetSnapTag_TTD() const override;
        virtual void ExtractSnapObjectDataInto(TTD::NSSnapObjects::SnapObject* objData, TTD::SlabAllocator& alloc) override;
#endif
    };

    template <> bool VarIsImpl<ShadowRealmPromiseTaskFunction>(RecyclableObject* obj);
}
