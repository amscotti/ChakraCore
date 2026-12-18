//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) 2021 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#pragma once

namespace Js
{
    struct JavascriptPromiseResolveOrRejectFunctionAlreadyResolvedWrapper
    {
        Field(bool) alreadyResolved;
    };

    class JavascriptPromiseResolveOrRejectFunction : public RuntimeFunction
    {
    protected:
        DEFINE_VTABLE_CTOR(JavascriptPromiseResolveOrRejectFunction, RuntimeFunction);
        DEFINE_MARSHAL_OBJECT_TO_SCRIPT_CONTEXT(JavascriptPromiseResolveOrRejectFunction);

    public:
        JavascriptPromiseResolveOrRejectFunction(DynamicType* type);
        JavascriptPromiseResolveOrRejectFunction(DynamicType* type, FunctionInfo* functionInfo, JavascriptPromise* promise, bool isReject, JavascriptPromiseResolveOrRejectFunctionAlreadyResolvedWrapper* alreadyResolvedRecord);

        JavascriptPromise* GetPromise();
        bool IsRejectFunction();
        bool IsAlreadyResolved();
        void SetAlreadyResolved(bool is);

    private:
        Field(JavascriptPromise*) promise;
        Field(bool) isReject;
        Field(JavascriptPromiseResolveOrRejectFunctionAlreadyResolvedWrapper*) alreadyResolvedWrapper;

#if ENABLE_TTD
    public:
        virtual void MarkVisitKindSpecificPtrs(TTD::SnapshotExtractor* extractor) override;

        virtual TTD::NSSnapObjects::SnapObjectType GetSnapTag_TTD() const override;
        virtual void ExtractSnapObjectDataInto(TTD::NSSnapObjects::SnapObject* objData, TTD::SlabAllocator& alloc) override;
#endif
    };

    template <> bool VarIsImpl<JavascriptPromiseResolveOrRejectFunction>(RecyclableObject* obj);

    class JavascriptPromiseCapabilitiesExecutorFunction : public RuntimeFunction
    {
    protected:
        DEFINE_VTABLE_CTOR(JavascriptPromiseCapabilitiesExecutorFunction, RuntimeFunction);
        DEFINE_MARSHAL_OBJECT_TO_SCRIPT_CONTEXT(JavascriptPromiseCapabilitiesExecutorFunction);

    public:
        JavascriptPromiseCapabilitiesExecutorFunction(DynamicType* type, FunctionInfo* functionInfo, JavascriptPromiseCapability* capability);

        JavascriptPromiseCapability* GetCapability();

    private:
        Field(JavascriptPromiseCapability*) capability;

#if ENABLE_TTD
    public:
        virtual void MarkVisitKindSpecificPtrs(TTD::SnapshotExtractor* extractor) override;

        virtual TTD::NSSnapObjects::SnapObjectType GetSnapTag_TTD() const override;
        virtual void ExtractSnapObjectDataInto(TTD::NSSnapObjects::SnapObject* objData, TTD::SlabAllocator& alloc) override;
#endif
    };

    template <> bool VarIsImpl<JavascriptPromiseCapabilitiesExecutorFunction>(RecyclableObject* obj);

    /*
     * Ownership record (doc/memory-management.md section 3) for
     * JavascriptPromiseResolveThenableTaskFunction::continuationPreservedData:
     * - Resource / creation: Field(Var) on Recycler-allocated RuntimeFunction
     *   created in JavascriptLibrary::CreatePromiseResolveThenableTaskFunction
     *   from JavascriptPromise::ResolveHelper when resolving a thenable.
     * - Domain / allocator: ScriptContext Recycler GC heap (non-leaf scanned,
     *   write-barriered via Field(Var)).
     * - Owner / transfer / aliases: Captured by value from
     *   ScriptContext::GetContinuationPreservedEmbedderData() at EnqueueTask time;
     *   kept alive by the queued task function until EntryResolveThenableTaskFunction
     *   completes and the host releases the task handle.
     * - Invalidation / cleanup: Restored via RAII guard around thenable invocation
     *   (including rejection on throw); swept by Recycler once task completes.
     */
    class JavascriptPromiseResolveThenableTaskFunction : public RuntimeFunction
    {
    protected:
        DEFINE_VTABLE_CTOR(JavascriptPromiseResolveThenableTaskFunction, RuntimeFunction);
        DEFINE_MARSHAL_OBJECT_TO_SCRIPT_CONTEXT(JavascriptPromiseResolveThenableTaskFunction);

    public:
        JavascriptPromiseResolveThenableTaskFunction(DynamicType* type, FunctionInfo* functionInfo, JavascriptPromise* promise, RecyclableObject* thenable, RecyclableObject* thenFunction, Var continuationPreservedData = nullptr)
            : RuntimeFunction(type, functionInfo), promise(promise), thenable(thenable), thenFunction(thenFunction), continuationPreservedData(continuationPreservedData)
        { }

        JavascriptPromise* GetPromise();
        RecyclableObject* GetThenable();
        RecyclableObject* GetThenFunction();
        Var GetContinuationPreservedData() const { return this->continuationPreservedData; }


    private:
        Field(JavascriptPromise*) promise;
        Field(RecyclableObject*) thenable;
        Field(RecyclableObject*) thenFunction;
        Field(Var) continuationPreservedData;

#if ENABLE_TTD
    public:
        virtual void MarkVisitKindSpecificPtrs(TTD::SnapshotExtractor* extractor) override;

        virtual TTD::NSSnapObjects::SnapObjectType GetSnapTag_TTD() const override;
        virtual void ExtractSnapObjectDataInto(TTD::NSSnapObjects::SnapObject* objData, TTD::SlabAllocator& alloc) override;
#endif
    };

    template <> bool VarIsImpl<JavascriptPromiseResolveThenableTaskFunction>(RecyclableObject* obj);

    class JavascriptPromiseReactionTaskFunction : public RuntimeFunction
    {
    protected:
        DEFINE_VTABLE_CTOR(JavascriptPromiseReactionTaskFunction, RuntimeFunction);
        DEFINE_MARSHAL_OBJECT_TO_SCRIPT_CONTEXT(JavascriptPromiseReactionTaskFunction);

    public:
        JavascriptPromiseReactionTaskFunction(DynamicType* type, FunctionInfo* functionInfo, JavascriptPromiseReaction* reaction, Var argument)
            : RuntimeFunction(type, functionInfo), reaction(reaction), argument(argument)
        { }

        JavascriptPromiseReaction* GetReaction();
        Var GetArgument();

    private:
        Field(JavascriptPromiseReaction*) reaction;
        Field(Var) argument;

#if ENABLE_TTD
    public:
        virtual void MarkVisitKindSpecificPtrs(TTD::SnapshotExtractor* extractor) override;

        virtual TTD::NSSnapObjects::SnapObjectType GetSnapTag_TTD() const override;
        virtual void ExtractSnapObjectDataInto(TTD::NSSnapObjects::SnapObject* objData, TTD::SlabAllocator& alloc) override;
#endif
    };

    template <> bool VarIsImpl<JavascriptPromiseReactionTaskFunction>(RecyclableObject* obj);

    class JavascriptPromiseThenFinallyFunction : public RuntimeFunction
    {
    protected:
        DEFINE_VTABLE_CTOR(JavascriptPromiseThenFinallyFunction, RuntimeFunction);
        DEFINE_MARSHAL_OBJECT_TO_SCRIPT_CONTEXT(JavascriptPromiseThenFinallyFunction);

    public:
        JavascriptPromiseThenFinallyFunction(DynamicType* type, FunctionInfo* functionInfo, RecyclableObject* OnFinally, RecyclableObject* Constructor, bool shouldThrow)
            : RuntimeFunction(type, functionInfo), OnFinally(OnFinally), Constructor(Constructor), shouldThrow(shouldThrow)
        { }

        inline bool GetShouldThrow() { return this->shouldThrow; }
        inline RecyclableObject* GetOnFinally() { return this->OnFinally; }
        inline RecyclableObject* GetConstructor() { return this->Constructor; }

    private:
        Field(RecyclableObject*) OnFinally;
        Field(RecyclableObject*) Constructor;
        Field(bool) shouldThrow;
    };

    template <> bool VarIsImpl<JavascriptPromiseThenFinallyFunction>(RecyclableObject* obj);

    class JavascriptPromiseThunkFinallyFunction : public RuntimeFunction
    {
    protected:
        DEFINE_VTABLE_CTOR(JavascriptPromiseThunkFinallyFunction, RuntimeFunction);
        DEFINE_MARSHAL_OBJECT_TO_SCRIPT_CONTEXT(JavascriptPromiseThunkFinallyFunction);

    public:
        JavascriptPromiseThunkFinallyFunction(DynamicType* type, FunctionInfo* functionInfo, Var value, bool shouldThrow)
            : RuntimeFunction(type, functionInfo), value(value), shouldThrow(shouldThrow)
        { }

        inline bool GetShouldThrow() { return this->shouldThrow; }
        inline Var GetValue() { return this->value; }

    private:
        Field(Var) value;
        Field(bool) shouldThrow;
    };

    template <> bool VarIsImpl<JavascriptPromiseThunkFinallyFunction>(RecyclableObject* obj);

    struct JavascriptPromiseAllResolveElementFunctionRemainingElementsWrapper
    {
        Field(uint32) remainingElements;
    };

    class JavascriptPromiseAllResolveElementFunction : public RuntimeFunction
    {
    protected:
        DEFINE_VTABLE_CTOR(JavascriptPromiseAllResolveElementFunction, RuntimeFunction);
        DEFINE_MARSHAL_OBJECT_TO_SCRIPT_CONTEXT(JavascriptPromiseAllResolveElementFunction);

    public:
        JavascriptPromiseAllResolveElementFunction(DynamicType* type);
        JavascriptPromiseAllResolveElementFunction(DynamicType* type, FunctionInfo* functionInfo, uint32 index, JavascriptArray* values, JavascriptPromiseCapability* capabilities, JavascriptPromiseAllResolveElementFunctionRemainingElementsWrapper* remainingElementsWrapper);

        JavascriptPromiseCapability* GetCapabilities();
        uint32 GetIndex();
        uint32 GetRemainingElements();
        JavascriptArray* GetValues();
        bool IsAlreadyCalled() const;
        void SetAlreadyCalled(const bool is);

        uint32 DecrementRemainingElements();

    protected:
        Field(JavascriptPromiseCapability*) capabilities;
        Field(uint32) index;
        Field(JavascriptPromiseAllResolveElementFunctionRemainingElementsWrapper*) remainingElementsWrapper;
        Field(JavascriptArray*) values;
        Field(bool) alreadyCalled;

#if ENABLE_TTD
    public:
        virtual void MarkVisitKindSpecificPtrs(TTD::SnapshotExtractor* extractor) override;

        virtual TTD::NSSnapObjects::SnapObjectType GetSnapTag_TTD() const override;
        virtual void ExtractSnapObjectDataInto(TTD::NSSnapObjects::SnapObject* objData, TTD::SlabAllocator& alloc) override;
#endif
    };

    template <> bool VarIsImpl<JavascriptPromiseAllResolveElementFunction>(RecyclableObject* obj);

    class JavascriptPromiseAllSettledResolveOrRejectElementFunction : public JavascriptPromiseAllResolveElementFunction
    {
    protected:
        DEFINE_VTABLE_CTOR(JavascriptPromiseAllSettledResolveOrRejectElementFunction, JavascriptPromiseAllResolveElementFunction);
        DEFINE_MARSHAL_OBJECT_TO_SCRIPT_CONTEXT(JavascriptPromiseAllSettledResolveOrRejectElementFunction);

    public:
        JavascriptPromiseAllSettledResolveOrRejectElementFunction(DynamicType* type);
        JavascriptPromiseAllSettledResolveOrRejectElementFunction(DynamicType* type, FunctionInfo* functionInfo, uint32 index, JavascriptArray* values, JavascriptPromiseCapability* capabilities, JavascriptPromiseAllResolveElementFunctionRemainingElementsWrapper* remainingElementsWrapper, JavascriptPromiseResolveOrRejectFunctionAlreadyResolvedWrapper* alreadyCalledWrapper, bool isRejecting);

        bool IsAlreadyCalled() const;
        void SetAlreadyCalled(const bool is);

        bool IsRejectFunction();

    private:
        Field(JavascriptPromiseResolveOrRejectFunctionAlreadyResolvedWrapper*) alreadyCalledWrapper;
        Field(bool) isRejecting;

#if ENABLE_TTD
    public:
        virtual void MarkVisitKindSpecificPtrs(TTD::SnapshotExtractor* extractor) override;

        virtual TTD::NSSnapObjects::SnapObjectType GetSnapTag_TTD() const override;
        virtual void ExtractSnapObjectDataInto(TTD::NSSnapObjects::SnapObject* objData, TTD::SlabAllocator& alloc) override;
#endif
    };

    template <> bool VarIsImpl<JavascriptPromiseAllSettledResolveOrRejectElementFunction>(RecyclableObject* obj);

    class JavascriptPromiseCapability
    {
    private:
        JavascriptPromiseCapability(Var promise, Var resolve, Var reject)
            : promise(promise), resolve(resolve), reject(reject)
        { }

    public:
        static JavascriptPromiseCapability* New(Var promise, Var resolve, Var reject, ScriptContext* scriptContext);

        Var GetResolve();
        Var GetReject();
        Var GetPromise();
        void SetPromise(Var);

        void SetResolve(Var resolve);
        void SetReject(Var reject);

    private:
        Field(Var) promise;
        Field(Var) resolve;
        Field(Var) reject;

#if ENABLE_TTD
    public:
        //Do any additional marking that is needed for a TT snapshotable object
        void MarkVisitPtrs(TTD::SnapshotExtractor* extractor);

        //Do the extraction
        void ExtractSnapPromiseCapabilityInto(TTD::NSSnapValues::SnapPromiseCapabilityInfo* snapPromiseCapability, JsUtil::List<TTD_PTR_ID, HeapAllocator>& depOnList, TTD::SlabAllocator& alloc);
#endif
    };

    /*
     * Ownership record (doc/memory-management.md section 3) for
     * JavascriptPromiseReaction::continuationPreservedData:
     * - Resource / creation: Field(Var) on Recycler-allocated JavascriptPromiseReaction
     *   created in JavascriptPromise::PerformPromiseThen (covering Promise.then,
     *   async/await, async generators/for-await, Array.fromAsync, AsyncDisposableStack,
     *   and top-level await).
     * - Domain / allocator: ScriptContext Recycler GC heap (non-leaf scanned,
     *   write-barriered via Field(Var)).
     * - Owner / transfer / aliases: Captured from
     *   ScriptContext::GetContinuationPreservedEmbedderData() at reaction registration;
     *   kept alive by pending JavascriptPromise::reactions and then by the enqueued
     *   JavascriptPromiseReactionTaskFunction until reaction completion.
     * - Invalidation / cleanup: JavascriptPromise::ResolveHelper clears promise->reactions
     *   to nullptr on settlement; once the reaction task finishes and the host releases
     *   the task handle, no engine root retains continuationPreservedData.
     */
    /*
     * Ownership record (doc/memory-management.md section 3) for
     * JavascriptPromiseReaction::{targetPromise, capabilities, rejectHandler, next, continuationPreservedData}:
     * - Resource / creation: Recycler-allocated JavascriptPromiseReaction
     *   created in JavascriptPromise::PerformPromiseThen (covering Promise.then,
     *   async/await, async generators/for-await, Array.fromAsync, AsyncDisposableStack,
     *   and top-level await).
     * - Domain / allocator: ScriptContext Recycler GC heap (non-leaf scanned,
     *   write-barriered via Field(...)).
     * - Owner / transfer / aliases: Pending reactions form an intrusive singly-linked
     *   list rooted at JavascriptPromise::reactions via Field(JavascriptPromiseReaction*) next;
     *   settled reactions are transferred one-by-one into JavascriptPromiseReactionTaskFunction
     *   after clearing next to nullptr so completed tasks do not retain sibling reactions.
     *   Stock %Promise% chains store targetPromise directly and leave capabilities == nullptr;
     *   custom/subclass/unused-capability paths store capabilities and leave targetPromise == nullptr.
     * - Invalidation / cleanup: ResolveHelper takes and clears promise->reactions to nullptr
     *   on settlement, reverses the intrusive list, and enqueues reaction tasks (selecting
     *   handler vs rejectHandler and clearing rejectHandler); once each reaction task completes
     *   and the host releases the task handle, no engine root retains the reaction, targetPromise,
     *   handlers, or continuationPreservedData.
     */
    class JavascriptPromiseReaction
    {
    private:
        JavascriptPromiseReaction(
            JavascriptPromiseCapability* capabilities,
            JavascriptPromise* targetPromise,
            RecyclableObject* handler,
            RecyclableObject* rejectHandler,
            Var continuationPreservedData)
            : capabilities(capabilities)
            , targetPromise(targetPromise)
            , handler(handler)
            , rejectHandler(rejectHandler)
            , next(nullptr)
            , continuationPreservedData(continuationPreservedData)
#ifdef ENABLE_SCRIPT_DEBUGGING
            , asyncStackTrace(nullptr)
#endif
        { }

    public:
        static JavascriptPromiseReaction* New(JavascriptPromiseCapability* capabilities, RecyclableObject* handler, ScriptContext* scriptContext, Var continuationPreservedData = nullptr);
        static JavascriptPromiseReaction* New(JavascriptPromiseCapability* capabilities, JavascriptPromise* targetPromise, RecyclableObject* handler, RecyclableObject* rejectHandler, ScriptContext* scriptContext, Var continuationPreservedData = nullptr);

        JavascriptPromiseCapability* GetCapabilities();
        JavascriptPromise* GetTargetPromise() const { return this->targetPromise; }
        RecyclableObject* GetHandler();
        RecyclableObject* GetRejectHandler() const { return this->rejectHandler != nullptr ? this->rejectHandler : this->handler; }
        JavascriptPromiseReaction* GetNext() const { return this->next; }
        void SetNext(JavascriptPromiseReaction* nextReaction) { this->next = nextReaction; }
        void SwitchToRejectHandler() { this->handler = this->rejectHandler; this->rejectHandler = nullptr; }
        void ClearRejectHandler() { this->rejectHandler = nullptr; }
        Var GetContinuationPreservedData() const;
#ifdef ENABLE_SCRIPT_DEBUGGING
        DiagAsyncStackTraceNode* GetAsyncStackTrace() const { return this->asyncStackTrace; }
        void SetAsyncStackTrace(DiagAsyncStackTraceNode* trace) { this->asyncStackTrace = trace; }
#endif

    private:
        Field(JavascriptPromiseCapability*) capabilities;
        Field(JavascriptPromise*) targetPromise;
        Field(RecyclableObject*) handler;
        Field(RecyclableObject*) rejectHandler;
        Field(JavascriptPromiseReaction*) next;
        Field(Var) continuationPreservedData;
#ifdef ENABLE_SCRIPT_DEBUGGING
        Field(DiagAsyncStackTraceNode*) asyncStackTrace;
#endif

#if ENABLE_TTD
    public:
        //Do any additional marking that is needed for a TT snapshotable object
        void MarkVisitPtrs(TTD::SnapshotExtractor* extractor);

        //Do the extraction
        void ExtractSnapPromiseReactionInto(TTD::NSSnapValues::SnapPromiseReactionInfo* snapPromiseReaction, JsUtil::List<TTD_PTR_ID, HeapAllocator>& depOnList, TTD::SlabAllocator& alloc);
#endif
    };

    struct JavascriptPromiseAllKeyedState;
    class JavascriptPromiseAllKeyedElementFunction;

    class JavascriptPromise : public DynamicObject
    {
    private:
        DEFINE_VTABLE_CTOR(JavascriptPromise, DynamicObject);
        DEFINE_MARSHAL_OBJECT_TO_SCRIPT_CONTEXT(JavascriptPromise);

    public:
        class EntryInfo
        {
        public:
            static FunctionInfo NewInstance;

            static FunctionInfo All;
            static FunctionInfo Catch;
            static FunctionInfo Race;
            static FunctionInfo Reject;
            static FunctionInfo Resolve;
            static FunctionInfo Then;
            static FunctionInfo Finally;
            static FunctionInfo AllSettled;
            static FunctionInfo Any;
            static FunctionInfo Try;
            static FunctionInfo WithResolvers;
            static FunctionInfo AllKeyed;
            static FunctionInfo AllSettledKeyed;

            static FunctionInfo Identity;
            static FunctionInfo Thrower;

            static FunctionInfo FinallyValueFunction;
            static FunctionInfo ThenFinallyFunction;
            static FunctionInfo ResolveOrRejectFunction;
            static FunctionInfo CapabilitiesExecutorFunction;
            static FunctionInfo AllResolveElementFunction;
            static FunctionInfo AllSettledResolveOrRejectElementFunction;
            static FunctionInfo AnyRejectElementFunction;

            static FunctionInfo GetterSymbolSpecies;
        };

        JavascriptPromise(DynamicType * type);

        static Var NewInstance(RecyclableObject* function, CallInfo callInfo, ...);

        static Var EntryAll(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryCatch(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryRace(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryReject(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryResolve(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryThen(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryFinally(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryAllSettled(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryAny(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryTry(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryWithResolvers(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryAllKeyed(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryAllSettledKeyed(RecyclableObject* function, CallInfo callInfo, ...);

        static Var EntryThunkFinallyFunction(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryThenFinallyFunction(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryCapabilitiesExecutorFunction(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryResolveOrRejectFunction(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryReactionTaskFunction(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryResolveThenableTaskFunction(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryIdentityFunction(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryThrowerFunction(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryAllResolveElementFunction(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryAllSettledResolveOrRejectElementFunction(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryAnyRejectElementFunction(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryAllKeyedElementFunction(RecyclableObject* function, CallInfo callInfo, ...);

        static Var EntryGetterSymbolSpecies(RecyclableObject* function, CallInfo callInfo, ...);

        static Var CreateRejectedPromise(Var resolution, ScriptContext* scriptContext, Var promiseConstructor = nullptr);
        static Var CreateResolvedPromise(Var resolution, ScriptContext* scriptContext, Var promiseConstructor = nullptr);
        static Var CreatePassThroughPromise(JavascriptPromise* sourcePromise, ScriptContext* scriptContext);
        static Var CreateThenPromise(JavascriptPromise* sourcePromise, RecyclableObject* fulfillmentHandler, RecyclableObject* rejectionHandler, ScriptContext* scriptContext);
        
        static JavascriptPromise* InternalPromiseResolve(Var value, ScriptContext* scriptContext);
        static Var PromiseResolve(Var constructor, Var value, ScriptContext* scriptContext);
        
        static void PerformPromiseThen(
            JavascriptPromise* sourcePromise,
            JavascriptPromiseCapability* capability,
            RecyclableObject* fulfillmentHandler,
            RecyclableObject* rejectionHandler,
            ScriptContext* scriptContext);

        static void PerformPromiseThenCore(
            JavascriptPromise* sourcePromise,
            JavascriptPromiseCapability* capability,
            JavascriptPromise* targetPromise,
            RecyclableObject* fulfillmentHandler,
            RecyclableObject* rejectionHandler,
            ScriptContext* scriptContext);

        virtual BOOL GetDiagValueString(StringBuilder<ArenaAllocator>* stringBuilder, ScriptContext* requestContext) override;
        virtual BOOL GetDiagTypeString(StringBuilder<ArenaAllocator>* stringBuilder, ScriptContext* requestContext) override;

        JavascriptPromiseReaction* GetReactions();


        static JavascriptPromiseCapability* NewPromiseCapability(Var constructor, ScriptContext* scriptContext);
        static JavascriptPromiseCapability* UnusedPromiseCapability(ScriptContext* scriptContext, JavascriptPromise* parentPromise = nullptr);
        static JavascriptPromiseCapability* CreatePromiseCapabilityRecord(RecyclableObject* constructor, ScriptContext* scriptContext);
        static Var TriggerPromiseReactions(JavascriptPromiseReaction* reactions, bool isReject, Var resolution, ScriptContext* scriptContext);
        static void EnqueuePromiseReactionTask(JavascriptPromiseReaction* reaction, Var resolution, ScriptContext* scriptContext);

        static void InitializePromise(JavascriptPromise* promise, JavascriptPromiseResolveOrRejectFunction** resolve, JavascriptPromiseResolveOrRejectFunction** reject, ScriptContext* scriptContext, Var parentPromise = nullptr);
        static Var TryCallResolveOrRejectHandler(Var handler, Var value, ScriptContext* scriptContext);
        static Var TryRejectWithExceptionObject(JavascriptExceptionObject* exceptionObject, Var handler, ScriptContext* scriptContext);

        static JavascriptPromise* CreateEnginePromise(ScriptContext *scriptContext);

        Var Resolve(Var resolution, ScriptContext* scriptContext);
        Var Reject(Var resolution, ScriptContext* scriptContext);

        enum PromiseStatus : unsigned char
        {
            PromiseStatusCode_Undefined     = 0x00,
            PromiseStatusCode_Unresolved    = 0x01,
            PromiseStatusCode_HasResolution = 0x02,
            PromiseStatusCode_HasRejection  = 0x03
        };


        bool GetIsHandled() const { return this->isHandled; }
        void SetIsHandled() { this->isHandled = true; }

        PromiseStatus GetStatus() const { return this->status; }
        void SetStatus(const PromiseStatus newStatus) { this->status = newStatus; }

        Var GetResult() const { return result; }

    protected:
        Var ResolveHelper(Var resolution, bool isRejecting, ScriptContext* scriptContext);

    protected:
        Field(Var) result;
        Field(JavascriptPromiseReaction*) reactions;

        // we could pack status & isHandled into a single byte, but the compiler is aligning this on address-size
        // boundaries, so we don't save anything.  Leaving these separate fields for clarity
        Field(PromiseStatus) status;
        Field(bool) isHandled;

    private :
        bool WillRejectionBeUnhandled();
        static RecyclableObject* GetPromiseResolve(RecyclableObject* constructor, ScriptContext* scriptContext);
        static Var AllKeyedHelper(Var constructor, Var promises, bool isAllSettled, ScriptContext* scriptContext);
        static DynamicObject* CreateKeyedPromiseCombinatorResultObject(JavascriptPromiseAllKeyedState* state, ScriptContext* scriptContext);
        static JavascriptPromiseAllKeyedElementFunction* CreateAllKeyedElementFunction(
            JavascriptPromiseAllKeyedState* state,
            JavascriptPromiseResolveOrRejectFunctionAlreadyResolvedWrapper* alreadyCalledWrapper,
            uint32 index,
            bool isRejecting,
            ScriptContext* scriptContext);

#if ENABLE_TTD
    public:
        virtual void MarkVisitKindSpecificPtrs(TTD::SnapshotExtractor* extractor) override;

        virtual TTD::NSSnapObjects::SnapObjectType GetSnapTag_TTD() const override;
        virtual void ExtractSnapObjectDataInto(TTD::NSSnapObjects::SnapObject* objData, TTD::SlabAllocator& alloc) override;

        static JavascriptPromise* InitializePromise_TTD(ScriptContext* scriptContext, uint32 status, bool isHandled, Var result, SList<Js::JavascriptPromiseReaction*, HeapAllocator>& resolveReactions, SList<Js::JavascriptPromiseReaction*, HeapAllocator>& rejectReactions);
#endif
    };

    template <> inline bool VarIsImpl<JavascriptPromise>(RecyclableObject* obj)
    {
        return Js::JavascriptOperators::GetTypeId(obj) == TypeIds_Promise;
    }

    class JavascriptPromiseAnyRejectElementFunction : public JavascriptPromiseAllResolveElementFunction {
    protected:
        DEFINE_VTABLE_CTOR(JavascriptPromiseAnyRejectElementFunction, JavascriptPromiseAllResolveElementFunction);
        DEFINE_MARSHAL_OBJECT_TO_SCRIPT_CONTEXT(JavascriptPromiseAnyRejectElementFunction);

    public:
        JavascriptPromiseAnyRejectElementFunction(DynamicType* type);
        JavascriptPromiseAnyRejectElementFunction(DynamicType* type, FunctionInfo* functionInfo, uint32 index, JavascriptArray* values, JavascriptPromiseCapability* capabilities, JavascriptPromiseAllResolveElementFunctionRemainingElementsWrapper* remainingElementsWrapper, JavascriptPromiseResolveOrRejectFunctionAlreadyResolvedWrapper* alreadyCalledWrapper);

    private:
        Field(JavascriptPromiseResolveOrRejectFunctionAlreadyResolvedWrapper*) alreadyCalledWrapper;

#if ENABLE_TTD
    public:
        virtual void MarkVisitKindSpecificPtrs(TTD::SnapshotExtractor* extractor) override;

        virtual TTD::NSSnapObjects::SnapObjectType GetSnapTag_TTD() const override;
        virtual void ExtractSnapObjectDataInto(TTD::NSSnapObjects::SnapObject* objData, TTD::SlabAllocator& alloc) override;
#endif
    };

    template <> bool VarIsImpl<JavascriptPromiseAnyRejectElementFunction>(RecyclableObject* obj);

    struct JavascriptPromiseAllKeyedState
    {
        JavascriptPromiseAllKeyedState(
            JavascriptPromiseCapability* capability,
            JsUtil::List<const PropertyRecord*, Recycler>* keys,
            JsUtil::List<Var, Recycler>* values,
            bool isAllSettled)
            : capability(capability),
              keys(keys),
              values(values),
              remainingElements(1),
              isAllSettled(isAllSettled)
        {
        }

        Field(JavascriptPromiseCapability*) capability;
        typedef JsUtil::List<const PropertyRecord*, Recycler> PropertyRecordList;
        typedef JsUtil::List<Var, Recycler> VarList;
        Field(PropertyRecordList*) keys;
        Field(VarList*) values;
        Field(uint32) remainingElements;
        Field(bool) isAllSettled;
    };

    /*
     * Ownership record (doc/memory-management.md section 3) for
     * JavascriptPromiseAllKeyedElementFunction and JavascriptPromiseAllKeyedState:
     * - Resource / creation call: JavascriptPromiseAllKeyedState (RecyclerNew),
     *   JsUtil::List<const PropertyRecord*, Recycler> / JsUtil::List<Var, Recycler>
     *   (List::New), JavascriptPromiseResolveOrRejectFunctionAlreadyResolvedWrapper
     *   (RecyclerNewStructZ), and JavascriptPromiseAllKeyedElementFunction
     *   (RecyclerNewEnumClass(..., EnumFunctionClass, ...)) created in
     *   JavascriptPromise::AllKeyedHelper.
     * - Domain / allocator: ScriptContext Recycler GC heap (lifetime bound to ScriptContext).
     * - Physical descriptor: Recycler-managed objects/lists; DynamicType from
     *   JavascriptLibrary::CreateFunctionWithLengthAndNameType with static FunctionInfo
     *   (ErrorOnNew). No native heap allocations, custom finalizers, or external roots.
     * - Logical fields: Field(JavascriptPromiseAllKeyedState*) state,
     *   Field(JavascriptPromiseResolveOrRejectFunctionAlreadyResolvedWrapper*)
     *   alreadyCalledWrapper, Field(uint32) index, Field(bool) isRejecting. State retains
     *   Field-traced capability, keys (pinning PropertyRecord* across GC), and values.
     * - Owner / publication / aliases: Stack-pinned during AllKeyedHelper, then published as
     *   onFulfilled/onRejected callbacks passed to nextPromise.then(...). For
     *   allSettledKeyed, onFulfilled and onRejected for the same key share alreadyCalledWrapper.
     * - Borrow invalidation: Recycler tracing keeps capability, PropertyRecord* keys, and
     *   resolved values alive across GC/microtasks until settlement; ScriptContext disposal
     *   destroys all.
     * - Reentrancy / user code: OwnPropertyKeys, GetOwnPropertyDescriptor, GetProperty,
     *   C.resolve, and nextPromise.then may reenter JS or trigger GC before AllKeyedHelper
     *   returns; remainingElements starts at 1 and decrements after loop exit so sync
     *   callbacks cannot resolve early, and alreadyCalledWrapper guards duplicate calls.
     * - Thread/context: Single bound ScriptContext execution thread; cross-realm arguments
     *   marshaled via DEFINE_MARSHAL_OBJECT_TO_SCRIPT_CONTEXT and CrossSite::MarshalVar.
     * - Failure / cleanup: Abrupt completions inside AllKeyedHelper reject capability while
     *   leaving remainingElements > 0; unreachable graphs are swept by Recycler.
     * - Accounting / bound: Bounded by enumerable own property count under Recycler policy.
     */
    class JavascriptPromiseAllKeyedElementFunction : public RuntimeFunction
    {
    protected:
        DEFINE_VTABLE_CTOR(JavascriptPromiseAllKeyedElementFunction, RuntimeFunction);
        DEFINE_MARSHAL_OBJECT_TO_SCRIPT_CONTEXT(JavascriptPromiseAllKeyedElementFunction);

    public:
        JavascriptPromiseAllKeyedElementFunction(
            DynamicType* type,
            FunctionInfo* functionInfo,
            JavascriptPromiseAllKeyedState* state,
            JavascriptPromiseResolveOrRejectFunctionAlreadyResolvedWrapper* alreadyCalledWrapper,
            uint32 index,
            bool isRejecting)
            : RuntimeFunction(type, functionInfo),
              state(state),
              alreadyCalledWrapper(alreadyCalledWrapper),
              index(index),
              isRejecting(isRejecting)
        {
        }

        JavascriptPromiseAllKeyedState* GetState() const { return this->state; }
        bool IsAlreadyCalled() const;
        void SetAlreadyCalled(const bool is);
        uint32 GetIndex() const { return this->index; }
        bool IsRejectFunction() const { return this->isRejecting; }

    private:
        Field(JavascriptPromiseAllKeyedState*) state;
        Field(JavascriptPromiseResolveOrRejectFunctionAlreadyResolvedWrapper*) alreadyCalledWrapper;
        Field(uint32) index;
        Field(bool) isRejecting;

#if ENABLE_TTD
    public:
        virtual void MarkVisitKindSpecificPtrs(TTD::SnapshotExtractor* extractor) override;
#endif
    };

    template <> bool VarIsImpl<JavascriptPromiseAllKeyedElementFunction>(RecyclableObject* obj);

#ifdef ENABLE_SCRIPT_DEBUGGING
#if ENABLE_TTD
    JavascriptString* TTDGetAsyncStackTraceForTest(ScriptContext* scriptContext);
#endif
    void DiagOnPromiseReactionRegistered(
        JavascriptPromiseReaction* resolveReaction,
        JavascriptPromiseReaction* rejectReaction,
        RecyclableObject* fulfillmentHandler,
        ScriptContext* scriptContext);

    class AutoAsyncStackTrace
    {
    public:
        AutoAsyncStackTrace(ThreadContext* threadContext, DiagAsyncStackTraceNode* trace)
            : threadContext(threadContext), previous(nullptr), active(false)
        {
            if (threadContext != nullptr && threadContext->GetAsyncStackTraceDepth() > 0 && trace != nullptr)
            {
                this->previous = threadContext->GetCurrentAsyncStackTrace();
                threadContext->SetCurrentAsyncStackTrace(trace);
                this->active = true;
            }
        }

        ~AutoAsyncStackTrace()
        {
            if (this->active && this->threadContext != nullptr)
            {
                this->threadContext->SetCurrentAsyncStackTrace(this->previous);
            }
        }

    private:
        ThreadContext* threadContext;
        DiagAsyncStackTraceNode* previous;
        bool active;
    };
#endif
}
