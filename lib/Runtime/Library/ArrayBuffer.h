//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
//  Implements ArrayBuffer according to Khronos spec.
//----------------------------------------------------------------------------

#pragma once
namespace Js
{
    class ArrayBufferParent;
    class ArrayBuffer;
    class SharedArrayBuffer;
    class ArrayBufferContentForDelayedFreeBase;

    class ArrayBufferBase : public DynamicObject
    {
    protected:
#if ENABLE_FAST_ARRAYBUFFER
#define MAX_ASMJS_ARRAYBUFFER_LENGTH 0x100000000 // 4GB
#define MAX_WASM__ARRAYBUFFER_LENGTH 0x200000000 // 8GB
        typedef void*(*AllocWrapperType)(size_t);
#define AsmJsVirtualAllocator ((AllocWrapperType)Js::ArrayBuffer::AllocWrapper<MAX_ASMJS_ARRAYBUFFER_LENGTH>)
#define WasmVirtualAllocator ((AllocWrapperType)Js::ArrayBuffer::AllocWrapper<MAX_WASM__ARRAYBUFFER_LENGTH>)
#else
#define AsmJsVirtualAllocator Js::ArrayBuffer::BadAllocCall
#define WasmVirtualAllocator Js::ArrayBuffer::BadAllocCall
        static void* __cdecl BadAllocCall(DECLSPEC_GUARD_OVERFLOW size_t length)
        {
            // This allocator should never be used
            Js::Throw::FatalInternalError();
        }
#endif
#ifdef _WIN32
        static void* __cdecl AllocWrapper(DECLSPEC_GUARD_OVERFLOW size_t length, size_t MaxVirtualSize)
        {
            LPVOID address = VirtualAlloc(nullptr, MaxVirtualSize, MEM_RESERVE, PAGE_NOACCESS);
            //throw out of memory
            if (!address)
            {
                return nullptr;
            }

            if (length == 0)
            {
                return address;
            }

            LPVOID arrayAddress = VirtualAlloc(address, length, MEM_COMMIT, PAGE_READWRITE);
            if (!arrayAddress)
            {
                VirtualFree(address, 0, MEM_RELEASE);
                return nullptr;
            }
            return arrayAddress;
        }
        template<size_t MaxVirtualSize>
        static void* __cdecl AllocWrapper(DECLSPEC_GUARD_OVERFLOW size_t length)
        {
            return AllocWrapper(length, MaxVirtualSize);
        }

        static void __cdecl FreeMemAlloc(Var ptr)
        {
            BOOL fSuccess = VirtualFree((LPVOID)ptr, 0, MEM_RELEASE);
            Assert(fSuccess);
        }
#else
        static void __cdecl FreeMemAlloc(Var ptr)
        {
            // This free function should never be used
            Js::Throw::FatalInternalError();
        }
#endif
    public:
        friend class SharedContents;
        DEFINE_VTABLE_CTOR_ABSTRACT(ArrayBufferBase, DynamicObject);

        virtual void MarshalToScriptContext(Js::ScriptContext * scriptContext) = 0;

        ArrayBufferBase(DynamicType *type) :
            DynamicObject(type),
            isDetached(false),
            infoBits(0),
            externalized(false),
            isImmutable(false),
            primaryParent(nullptr),
            otherParents(nullptr) { }

        bool IsDetached() { return isDetached; }

#if ENABLE_TTD
        virtual void MarshalCrossSite_TTDInflate() = 0;
#endif

        virtual bool IsArrayBuffer() = 0;
        virtual bool IsSharedArrayBuffer() = 0;
        virtual bool IsWebAssemblyArrayBuffer() { return false; }
        bool IsGrowableSharedArrayBuffer();
        virtual ArrayBuffer * GetAsArrayBuffer() = 0;
        virtual SharedArrayBuffer * GetAsSharedArrayBuffer() { return nullptr; }
        virtual void AddParent(ArrayBufferParent* parent);
        virtual uint32 GetByteLength() const = 0;
        virtual BYTE* GetBuffer() const = 0;
        virtual bool IsValidVirtualBufferLength(uint length) const { return false; };

        static const uint32 ParentsCleanupThreshold = 1000;

        // Refresh the cached effective length (the ArrayObject length field)
        // of every live TypedArray view over this buffer. The JIT's inline
        // caches and bounds checks read that field directly without calling
        // GetLength, so every growth path must call this after bumping the
        // logical length. Collected views leave null weak references and are
        // skipped. Must run on the owning runtime's script thread: the parent
        // list holds only same-runtime views (see AddParent), so a growth in
        // another runtime over shared contents cannot refresh views here.
        void RefreshParentsEffectiveLength();

        char GetExtraInfoBits() { return infoBits; }
        void SetExtraInfoBits(char info) { infoBits = info; }

        static int GetIsDetachedOffset() { return offsetof(ArrayBufferBase, isDetached); }
        static int GetIsImmutableOffset() { return offsetof(ArrayBufferBase, isImmutable); }

        void Externalize() { this->externalized = true; }
    protected:
        Field(bool) isDetached;
        Field(bool) externalized;
        Field(char) infoBits;
        // [[ArrayBufferIsImmutable]] presence bit, set only by
        // ArrayBuffer::SetImmutable (transferToImmutable/sliceToImmutable
        // destinations, before any view exists). It lives in the shared
        // ArrayBufferBase header rather than under ArrayBuffer so the JIT's
        // typed-array store fast path can load and branch on it at a common
        // offset with no type check: SharedArrayBuffer and every mutable
        // buffer keep it false forever, so "byte is set" is exactly
        // IsImmutableBuffer().
        Field(bool) isImmutable;

        // View-parent tracking shared by ArrayBuffers (for detach and resize)
        // and growable/Wasm SharedArrayBuffers (for grow length refresh).
        // Fixed-size non-Wasm SharedArrayBuffers skip AddParent and leave
        // primaryParent and otherParents null, because they can neither detach
        // nor grow. Views (TypedArrayBase, DataView) call AddParent from
        // ArrayBufferParent's constructor.
        //
        // Ownership record (doc/memory-management.md section 3):
        // Domain: Recycler/JS value, same runtime as this wrapper. Owner: this
        //   wrapper; no transfer point; aliases are weak only.
        // Allocation: CreateWeakReferenceHandle / RecyclerNew(OtherParents) on
        //   this wrapper's Recycler, lazily in AddParent; released with the
        //   wrapper by the collector. Weak handles never keep views alive.
        // Borrow invalidation: a collected view's handle reads null and is
        //   skipped (AddParent reuses a nulled primary slot; the refresh walk
        //   and Detach null-check every handle). Shared buffers never detach;
        //   growable capacity is preallocated so the base pointer is stable.
        // Reentrancy: the refresh walk calls only
        //   TypedArrayBase::RefreshEffectiveLength (a field store fed by
        //   GetLength); it runs no user code and allocates nothing.
        // Thread/context: AddParent and the refresh walk run on the owning
        //   runtime's script thread and touch only same-runtime objects. A
        //   second wrapper over the same SharedContents in another runtime
        //   keeps its own list; cross-runtime growth does not refresh views
        //   here (touching another runtime's GC objects from the growing
        //   thread is not permitted).
        //In most cases, the buffer will only have one parent
        Field(RecyclerWeakReference<ArrayBufferParent>*) primaryParent;

        struct OtherParents :public SList<RecyclerWeakReference<ArrayBufferParent>*, Recycler>
        {
            OtherParents(Recycler* recycler)
                :SList<RecyclerWeakReference<ArrayBufferParent>*, Recycler>(recycler), increasedCount(0)
            {
            }
            Field(uint) increasedCount;
        };

        Field(OtherParents*) otherParents;
    };

    template <> bool VarIsImpl<ArrayBufferBase>(RecyclableObject* obj);

    // This encapsulate buffer blob and the refCount.
    class RefCountedBuffer
    {
    private:
        FieldNoBarrier(BYTE*) buffer; // Points to a heap allocated RGBA buffer, can be null

        // Addref/release counter for current buffer, this is needed hold the current buffer alive
        Field(long) refCount;
    public:
        long AddRef();
        long Release();
        BYTE* GetBuffer() { return buffer; };
        long GetRefCount() { return refCount; }

        static int GetBufferOffset() { return offsetof(RefCountedBuffer, buffer); }

        RefCountedBuffer(BYTE* b)
            : buffer(b), refCount(1)
        { }
    };



    class ArrayBuffer : public ArrayBufferBase
    {
    public:
        // we need to install cross-site thunk on the nested array buffer when marshaling
        // typed array.
        DEFINE_VTABLE_CTOR_ABSTRACT(ArrayBuffer, ArrayBufferBase);
    private:
        void DetachBufferFromParent(ArrayBufferParent* parent);
    public:
        template <typename FreeFN>
        class ArrayBufferDetachedState : public ArrayBufferDetachedStateBase
        {
        public:
            FreeFN freeFunction;
            Recycler* recycler;
            ArrayBufferDetachedState(RefCountedBuffer* buffer, uint32 bufferLength, FreeFN freeFunction, Recycler* r, ArrayBufferAllocationType allocationType)
                : ArrayBufferDetachedStateBase(TypeIds_ArrayBuffer, buffer, bufferLength, allocationType),
                recycler(r),
                freeFunction(freeFunction)
            {}

            virtual void ClearSelfOnly() override
            {
                HeapDelete(this);
            }

            virtual void DiscardState() override
            {
                DiscardStateBase(freeFunction);
            }

            virtual void Discard() override
            {
                ClearSelfOnly();
            }
        };

        template <typename Allocator>
        ArrayBuffer(DECLSPEC_GUARD_OVERFLOW uint32 length, DynamicType * type, Allocator allocator);

        // Resizable buffers allocate their full maxByteLength capacity once;
        // resize only changes bufferLength and never remaps the storage.
        template <typename Allocator>
        ArrayBuffer(DECLSPEC_GUARD_OVERFLOW uint32 length, DECLSPEC_GUARD_OVERFLOW uint32 maxByteLength, DynamicType * type, Allocator allocator);

        ArrayBuffer(byte* buffer, DECLSPEC_GUARD_OVERFLOW uint32 length, DynamicType * type, bool isExternal = false);

        ArrayBuffer(RefCountedBuffer* buffContent, DECLSPEC_GUARD_OVERFLOW uint32 length, DynamicType * type);

        class EntryInfo
        {
        public:
            static FunctionInfo NewInstance;
            static FunctionInfo Slice;
            static FunctionInfo IsView;
            static FunctionInfo GetterByteLength;
            static FunctionInfo GetterDetached;
            static FunctionInfo GetterMaxByteLength;
            static FunctionInfo GetterResizable;
            static FunctionInfo Resize;
            static FunctionInfo Transfer;
            static FunctionInfo TransferToFixedLength;
            static FunctionInfo SliceToImmutable;
            static FunctionInfo TransferToImmutable;
            static FunctionInfo GetterImmutable;
            static FunctionInfo GetterSymbolSpecies;
#if ENABLE_DEBUG_CONFIG_OPTIONS
            static FunctionInfo Detach;
#endif
        };

        static Var NewInstance(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntrySlice(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryIsView(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryGetterByteLength(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryGetterDetached(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryGetterMaxByteLength(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryGetterResizable(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryResize(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryTransfer(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryTransferToFixedLength(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntrySliceToImmutable(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryTransferToImmutable(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryGetterImmutable(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryGetterSymbolSpecies(RecyclableObject* function, CallInfo callInfo, ...);
#if ENABLE_DEBUG_CONFIG_OPTIONS
        static Var EntryDetach(RecyclableObject* function, CallInfo callInfo, ...);
#endif

        static ArrayBuffer* NewFromDetachedState(DetachedStateBase* state, JavascriptLibrary *library);

        virtual BOOL GetDiagTypeString(StringBuilder<ArenaAllocator>* stringBuilder, ScriptContext* requestContext) override;
        virtual BOOL GetDiagValueString(StringBuilder<ArenaAllocator>* stringBuilder, ScriptContext* requestContext) override;

        ArrayBufferDetachedStateBase* DetachAndGetState(bool queueForDelayFree = true);
        virtual uint32 GetByteLength() const override;
        virtual BYTE* GetBuffer() const override;
        uint32 GetMaxByteLength() const { return isResizable ? maxByteLength : bufferLength; }
        uint32 GetAllocatedByteLength() const { return allocatedByteLength; }
        bool IsResizable() const { return isResizable; }
        bool IsImmutable() const { return isImmutable; }
        void SetImmutable() { Assert(!isDetached); isImmutable = true; }
        void Resize(uint32 newByteLength);
        RefCountedBuffer *GetBufferContent() { return bufferContent;  }
        static int GetBufferContentsOffset() { return offsetof(ArrayBuffer, bufferContent); }

        typedef void(__cdecl *FreeFn)(void*);
        virtual FreeFn GetArrayBufferFreeFn() { return nullptr; }
        static int GetByteLengthOffset() { return offsetof(ArrayBuffer, bufferLength); }

        void Detach();
        virtual void DetachAndRelease();
#if defined(TARGET_64)
        //maximum 2G -1  for amd64
        static const uint32 MaxArrayBufferLength = 0x7FFFFFFF;
#else
        // maximum 1G to avoid arithmetic overflow.
        static const uint32 MaxArrayBufferLength = 1 << 30;
#endif
        virtual bool IsValidAsmJsBufferLength(uint length, bool forceCheck = false) { return false; }
        virtual bool IsArrayBuffer() override { return true; }
        virtual bool IsSharedArrayBuffer() override { return false; }
        virtual ArrayBuffer * GetAsArrayBuffer() override;

        virtual ArrayBufferContentForDelayedFreeBase* CopyBufferContentForDelayedFree(RefCountedBuffer * content, DECLSPEC_GUARD_OVERFLOW uint32 bufferLength);

        static uint32 ToIndex(Var value, int32 errorCode, ScriptContext *scriptContext, uint32 MaxAllowedLength, bool checkSameValueZero = true);

    protected:
        virtual void ReportExternalMemoryFree();

        virtual ArrayBufferDetachedStateBase* CreateDetachedState(RefCountedBuffer * content, DECLSPEC_GUARD_OVERFLOW uint32 bufferLength) = 0;

        // This function will be called from External buffer and projection buffer as they pass the buffer
        virtual void ReleaseBufferContent();

        template <typename FreeFN>
        void DetachAndReleaseWith(FreeFN freeFunction, bool shouldFreeBuffer);

        FieldNoBarrier(RefCountedBuffer *) bufferContent;
        Field(uint32) bufferLength;       // Current [[ArrayBufferByteLength]]
        Field(uint32) maxByteLength;      // Immutable resizable limit; logical length for fixed buffers
        Field(uint32) allocatedByteLength; // Physical allocation extent (maxByteLength for resizable)
        Field(bool) isResizable;          // Whether [[ArrayBufferMaxByteLength]] exists
        // isImmutable is inherited from ArrayBufferBase (see there).
    };

    // [[ArrayBufferIsImmutable]] is present only on non-shared ArrayBuffers.
    inline bool IsImmutableBuffer(ArrayBufferBase* arrayBuffer)
    {
        return arrayBuffer != nullptr && arrayBuffer->IsArrayBuffer() &&
            static_cast<ArrayBuffer*>(arrayBuffer)->IsImmutable();
    }

    template <> inline bool VarIsImpl<ArrayBuffer>(RecyclableObject* obj)
    {
        return JavascriptOperators::GetTypeId(obj) == TypeIds_ArrayBuffer;
    }

    class ArrayBufferParent : public ArrayObject
    {
        friend ArrayBuffer;
        friend ArrayBufferBase;

    private:
        Field(ArrayBufferBase*) arrayBuffer;

    protected:
        DEFINE_VTABLE_CTOR_ABSTRACT(ArrayBufferParent, ArrayObject);

        ArrayBufferParent(DynamicType * type, uint32 length, ArrayBufferBase* arrayBuffer)
            : ArrayObject(type, /*initSlots*/true, length),
            arrayBuffer(arrayBuffer)
        {
            arrayBuffer->AddParent(this);
        }

    public:
        ArrayBufferBase* GetArrayBuffer() const
        {
            return this->arrayBuffer;
        }

        // Offset of the buffer object pointer (NOT the raw data pointer,
        // which is TypedArrayBase::GetOffsetOfBuffer); used by the JIT's
        // typed-array store fast path to reach the ArrayBufferBase header.
        static int GetOffsetOfArrayBuffer() { return offsetof(ArrayBufferParent, arrayBuffer); }

#if ENABLE_TTD
    public:
        virtual void MarkVisitKindSpecificPtrs(TTD::SnapshotExtractor* extractor) override;

        virtual void ProcessCorePaths() override;
#endif
    };

    // Normally we use malloc/free; for ArrayBuffer created from projection we need to use different allocator.
    class JavascriptArrayBuffer : public ArrayBuffer
    {
    protected:
        DEFINE_VTABLE_CTOR(JavascriptArrayBuffer, ArrayBuffer);
        DEFINE_MARSHAL_OBJECT_TO_SCRIPT_CONTEXT(JavascriptArrayBuffer);

    public:
        static JavascriptArrayBuffer* Create(DECLSPEC_GUARD_OVERFLOW uint32 length, DynamicType * type);
        static JavascriptArrayBuffer* Create(DECLSPEC_GUARD_OVERFLOW uint32 length, DECLSPEC_GUARD_OVERFLOW uint32 maxByteLength, DynamicType * type);
        static JavascriptArrayBuffer* Create(byte* buffer, DECLSPEC_GUARD_OVERFLOW uint32 length, DynamicType * type);
        static JavascriptArrayBuffer* Create(RefCountedBuffer* buffer, DECLSPEC_GUARD_OVERFLOW uint32 length, DynamicType * type);
        virtual void Dispose(bool isShutdown) override;
        virtual void Finalize(bool isShutdown) override;
        virtual void DetachAndRelease() override;

        static bool IsValidAsmJsBufferLengthAlgo(uint length, bool forceCheck);
        virtual bool IsValidAsmJsBufferLength(uint length, bool forceCheck = false) override;
        virtual bool IsValidVirtualBufferLength(uint length) const override;

        virtual FreeFn GetArrayBufferFreeFn() override;

       protected:
        JavascriptArrayBuffer(DynamicType * type);
        virtual ArrayBufferDetachedStateBase* CreateDetachedState(RefCountedBuffer * content, DECLSPEC_GUARD_OVERFLOW uint32 bufferLength) override;

        template<typename Allocator>
        JavascriptArrayBuffer(uint32 length, DynamicType * type, Allocator allocator): ArrayBuffer(length, type, allocator){}
        template<typename Allocator>
        JavascriptArrayBuffer(uint32 length, uint32 maxByteLength, DynamicType * type, Allocator allocator): ArrayBuffer(length, maxByteLength, type, allocator){}
        bool UsesVirtualAllocation() const;
        JavascriptArrayBuffer(uint32 length, DynamicType * type);
        JavascriptArrayBuffer(uint32 length, uint32 maxByteLength, DynamicType * type);
        JavascriptArrayBuffer(byte* buffer, uint32 length, DynamicType * type);
        JavascriptArrayBuffer(RefCountedBuffer* buffer, uint32 length, DynamicType * type);

#if ENABLE_TTD
    public:
        virtual TTD::NSSnapObjects::SnapObjectType GetSnapTag_TTD() const override;
        virtual void ExtractSnapObjectDataInto(TTD::NSSnapObjects::SnapObject* objData, TTD::SlabAllocator& alloc) override;
#endif
    };

#ifdef ENABLE_WASM
    class WebAssemblyArrayBuffer : public JavascriptArrayBuffer
    {
        template<typename Allocator>
        WebAssemblyArrayBuffer(uint32 length, DynamicType * type, Allocator allocator);
        WebAssemblyArrayBuffer(uint32 length, DynamicType * type);
        WebAssemblyArrayBuffer(byte* buffer, uint32 length, DynamicType * type);
    protected:
        DEFINE_VTABLE_CTOR(WebAssemblyArrayBuffer, JavascriptArrayBuffer);
        DEFINE_MARSHAL_OBJECT_TO_SCRIPT_CONTEXT(WebAssemblyArrayBuffer);
    public:
        static WebAssemblyArrayBuffer* Create(byte* buffer, DECLSPEC_GUARD_OVERFLOW uint32 length, DynamicType * type);
        WebAssemblyArrayBuffer* GrowMemory(uint32 newBufferLength);

        virtual bool IsValidVirtualBufferLength(uint length) const override;
        virtual bool IsWebAssemblyArrayBuffer() override { return true; }

    protected:
        virtual ArrayBufferDetachedStateBase* CreateDetachedState(RefCountedBuffer * content, DECLSPEC_GUARD_OVERFLOW uint32 bufferLength) override;
    };
#endif

    // the memory must be allocated via CoTaskMemAlloc.
    class ProjectionArrayBuffer : public ArrayBuffer
    {
    protected:
        DEFINE_VTABLE_CTOR(ProjectionArrayBuffer, ArrayBuffer);
        DEFINE_MARSHAL_OBJECT_TO_SCRIPT_CONTEXT(ProjectionArrayBuffer);

        typedef void (__stdcall *FreeFn)(LPVOID ptr);
        virtual ArrayBufferDetachedStateBase* CreateDetachedState(RefCountedBuffer * content, DECLSPEC_GUARD_OVERFLOW uint32 bufferLength) override
        {
            return HeapNew(ArrayBufferDetachedState<FreeFn>, content, bufferLength, CoTaskMemFree, GetScriptContext()->GetRecycler(), ArrayBufferAllocationType::CoTask);
        }

    public:
        // Create constructor. script engine creates a buffer allocated via CoTaskMemAlloc.
        static ProjectionArrayBuffer* Create(DECLSPEC_GUARD_OVERFLOW uint32 length, DynamicType * type);
        // take over ownership. a CoTaskMemAlloc'ed buffer passed in via projection.
        static ProjectionArrayBuffer* Create(byte* buffer, DECLSPEC_GUARD_OVERFLOW uint32 length, DynamicType * type);
        static ProjectionArrayBuffer* Create(RefCountedBuffer* buffer, DECLSPEC_GUARD_OVERFLOW uint32 length, DynamicType * type);

        virtual ArrayBufferContentForDelayedFreeBase* CopyBufferContentForDelayedFree(RefCountedBuffer * content, DECLSPEC_GUARD_OVERFLOW uint32 bufferLength) override;

        virtual void Dispose(bool isShutdown) override;
        virtual void Finalize(bool isShutdown) override;
        virtual void DetachAndRelease() override;
    private:
        ProjectionArrayBuffer(uint32 length, DynamicType * type);
        ProjectionArrayBuffer(byte* buffer, uint32 length, DynamicType * type);
        ProjectionArrayBuffer(RefCountedBuffer* buffer, uint32 length, DynamicType * type);
    };

    // non-owning ArrayBuffer used for wrapping external data
    class ExternalArrayBuffer : public ArrayBuffer
    {
    protected:
        DEFINE_VTABLE_CTOR(ExternalArrayBuffer, ArrayBuffer);
        DEFINE_MARSHAL_OBJECT_TO_SCRIPT_CONTEXT(ExternalArrayBuffer);

    public:
        ExternalArrayBuffer(byte *buffer, DECLSPEC_GUARD_OVERFLOW uint32 length, DynamicType *type);
        ExternalArrayBuffer(RefCountedBuffer *buffer, DECLSPEC_GUARD_OVERFLOW uint32 length, DynamicType *type);
        static ExternalArrayBuffer* Create(RefCountedBuffer* buffer, DECLSPEC_GUARD_OVERFLOW uint32 length, DynamicType * type);
    protected:
        virtual ArrayBufferDetachedStateBase* CreateDetachedState(RefCountedBuffer* buffer, DECLSPEC_GUARD_OVERFLOW uint32 bufferLength) override;
        virtual void ReportExternalMemoryFree() override;

#if ENABLE_TTD
    public:
        virtual TTD::NSSnapObjects::SnapObjectType GetSnapTag_TTD() const override;
        virtual void ExtractSnapObjectDataInto(TTD::NSSnapObjects::SnapObject* objData, TTD::SlabAllocator& alloc) override;
#endif
    };

    class ExternalArrayBufferDetachedState : public ArrayBufferDetachedStateBase
    {
    public:
        ExternalArrayBufferDetachedState(RefCountedBuffer* buffer, uint32 bufferLength);
        virtual void ClearSelfOnly() override;
        virtual void DiscardState() override;
        virtual void Discard() override;
        virtual ArrayBuffer* Create(JavascriptLibrary* library);
    };
}
