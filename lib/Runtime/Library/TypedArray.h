//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
//  Implements typed array.
//----------------------------------------------------------------------------
#pragma once

#include "Float16.h"

namespace Js
{
    typedef Var (*PFNCreateTypedArray)(Js::ArrayBufferBase* arrayBuffer, uint32 offSet, uint32 mappedLength, Js::JavascriptLibrary* javascriptLibrary, bool lengthTracking);

    template<typename T> bool TypedArrayCompareElementsHelper(JavascriptArray::CompareVarsInfo* cvInfo, const void* elem1, const void* elem2);

    // BigInt arrays sort in numeric order and pass BigInt values (not
    // Numbers) to a user comparefn.
    template <> bool TypedArrayCompareElementsHelper<int64>(JavascriptArray::CompareVarsInfo* cvInfo, const void* elem1, const void* elem2);
    template <> bool TypedArrayCompareElementsHelper<uint64>(JavascriptArray::CompareVarsInfo* cvInfo, const void* elem1, const void* elem2);
    // Float16Array stores raw binary16 patterns; the helper widens each
    // side with Float16::ToDouble before comparing, so the default sort is
    // numeric on the represented values (including NaN-to-end handling).
    template <> bool TypedArrayCompareElementsHelper<Float16Bits>(JavascriptArray::CompareVarsInfo* cvInfo, const void* elem1, const void* elem2);

    class TypedArrayBase : public ArrayBufferParent
    {
        friend ArrayBuffer;
        friend ArrayBufferBase;

    protected:
        DEFINE_VTABLE_CTOR_ABSTRACT(TypedArrayBase, ArrayBufferParent);

    public:
        static JavascriptFunction* GetDefaultConstructor(Var object, ScriptContext* scriptContext);

        class EntryInfo
        {
        public:
            static FunctionInfo NewInstance;
            static FunctionInfo Set;
            static FunctionInfo Subarray;

            static FunctionInfo From;
            static FunctionInfo Of;
            static FunctionInfo At;
            static FunctionInfo CopyWithin;
            static FunctionInfo Entries;
            static FunctionInfo Every;
            static FunctionInfo Fill;
            static FunctionInfo Filter;
            static FunctionInfo Find;
            static FunctionInfo FindIndex;
            static FunctionInfo FindLast;
            static FunctionInfo FindLastIndex;
            static FunctionInfo ToReversed;
            static FunctionInfo ToSorted;
            static FunctionInfo With;
            static FunctionInfo ForEach;
            static FunctionInfo IndexOf;
            static FunctionInfo Includes;
            static FunctionInfo Join;
            static FunctionInfo Keys;
            static FunctionInfo LastIndexOf;
            static FunctionInfo Map;
            static FunctionInfo Reduce;
            static FunctionInfo ReduceRight;
            static FunctionInfo Reverse;
            static FunctionInfo Slice;
            static FunctionInfo Some;
            static FunctionInfo Sort;
            static FunctionInfo Values;
            static FunctionInfo ToLocaleString;
            static FunctionInfo FromBase64;
            static FunctionInfo FromHex;
            static FunctionInfo ToBase64;
            static FunctionInfo SetFromBase64;
            static FunctionInfo ToHex;
            static FunctionInfo SetFromHex;

            static FunctionInfo GetterBuffer;
            static FunctionInfo GetterByteLength;
            static FunctionInfo GetterByteOffset;
            static FunctionInfo GetterLength;
            static FunctionInfo GetterSymbolToStringTag;
            static FunctionInfo GetterSymbolSpecies;
        };

        TypedArrayBase(ArrayBufferBase* arrayBuffer, uint byteOffset, uint mappedLength, uint elementSize, DynamicType* type, bool lengthTracking = false);

        static Var NewInstance(RecyclableObject* function, CallInfo callInfo, ...);

        static Var EntrySet(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntrySubarray(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryToLocaleString(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryFrom(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryOf(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryAt(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryCopyWithin(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryEntries(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryEvery(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryFill(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryFilter(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryFind(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryFindIndex(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryFindLast(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryFindLastIndex(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryToReversed(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryToSorted(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryWith(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryForEach(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryIndexOf(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryIncludes(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryJoin(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryKeys(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryLastIndexOf(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryMap(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryReduce(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryReduceRight(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryReverse(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntrySlice(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntrySome(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntrySort(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryValues(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryFromBase64(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryFromHex(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryToBase64(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntrySetFromBase64(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryToHex(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntrySetFromHex(RecyclableObject* function, CallInfo callInfo, ...);

        static Var EntryGetterBuffer(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryGetterByteLength(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryGetterByteOffset(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryGetterLength(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryGetterSymbolToStringTag(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryGetterSymbolSpecies(RecyclableObject* function, CallInfo callInfo, ...);

        virtual DescriptorFlags GetSetter(PropertyId propertyId, Var *setterValue, PropertyValueInfo* info, ScriptContext* requestContext) override;
        virtual DescriptorFlags GetSetter(JavascriptString* propertyNameString, Var *setterValue, PropertyValueInfo* info, ScriptContext* requestContext) override;
        virtual DescriptorFlags GetItemSetter(uint32 index, Var* setterValue, ScriptContext* requestContext) override;
        virtual PropertyQueryFlags HasPropertyQuery(Js::PropertyId propertyId, _Inout_opt_ PropertyValueInfo* info) override;
        virtual BOOL HasOwnProperty(Js::PropertyId propertyId) override;
        virtual PropertyQueryFlags GetPropertyQuery(Js::Var originalInstance, Js::PropertyId propertyId, Js::Var* value, Js::PropertyValueInfo* info, Js::ScriptContext* requestContext) override;
        virtual PropertyQueryFlags GetPropertyQuery(Js::Var originalInstance, Js::JavascriptString* propertyNameString, Js::Var* value, Js::PropertyValueInfo* info, Js::ScriptContext* requestContext) override;
        virtual PropertyQueryFlags GetPropertyReferenceQuery(Js::Var originalInstance, Js::PropertyId propertyId, Js::Var* value, Js::PropertyValueInfo* info, Js::ScriptContext* requestContext) override;
        virtual PropertyQueryFlags HasItemQuery(uint32 index) override;
        virtual BOOL DeleteItem(uint32 index, Js::PropertyOperationFlags flags) override;
        virtual PropertyQueryFlags GetItemQuery(Js::Var originalInstance, uint32 index, Js::Var* value, Js::ScriptContext * requestContext) override;
        virtual BOOL SetItem(uint32 index, Js::Var value, Js::PropertyOperationFlags flags = PropertyOperation_None) override;
        virtual BOOL SetProperty(Js::PropertyId propertyId, Js::Var value, Js::PropertyOperationFlags flags, Js::PropertyValueInfo* info) override;
        virtual BOOL SetProperty(Js::JavascriptString* propertyNameString, Js::Var value, Js::PropertyOperationFlags flags, Js::PropertyValueInfo* info) override;
        virtual BOOL DeleteProperty(Js::PropertyId propertyId, Js::PropertyOperationFlags flags) override;
        virtual BOOL DeleteProperty(JavascriptString *propertyNameString, Js::PropertyOperationFlags flags) override;
        virtual PropertyQueryFlags GetItemReferenceQuery(Js::Var originalInstance, uint32 index, Js::Var* value, Js::ScriptContext * requestContext) override;
        virtual BOOL GetEnumerator(JavascriptStaticEnumerator * enumerator, EnumeratorFlags flags, ScriptContext* requestContext, EnumeratorCache * enumeratorCache = nullptr) override;
        virtual JavascriptEnumerator * GetIndexEnumerator(EnumeratorFlags flags, ScriptContext * requestContext) override;

        virtual BOOL IsEnumerable(PropertyId propertyId)  override;
        virtual BOOL IsConfigurable(PropertyId propertyId)  override;
        virtual BOOL IsWritable(PropertyId propertyId)  override;
        virtual BOOL SetEnumerable(PropertyId propertyId, BOOL value) override;
        virtual BOOL SetWritable(PropertyId propertyId, BOOL value) override;
        virtual BOOL SetConfigurable(PropertyId propertyId, BOOL value) override;
        virtual BOOL SetAttributes(PropertyId propertyId, PropertyAttributes attributes) override;
        virtual BOOL SetAccessors(PropertyId propertyId, Var getter, Var setter, PropertyOperationFlags flags) override;

        virtual BOOL InitProperty(Js::PropertyId propertyId, Js::Var value, PropertyOperationFlags flags = PropertyOperation_None, Js::PropertyValueInfo* info = NULL) override;
        virtual BOOL SetPropertyWithAttributes(PropertyId propertyId, Var value, PropertyAttributes attributes, PropertyValueInfo* info, PropertyOperationFlags flags = PropertyOperation_None, SideEffects possibleSideEffects = SideEffects_Any) override;
        static BOOL Is(TypeId typeId);
        // Returns false if this is not a TypedArray or it's not detached
        static BOOL IsDetachedTypedArray(Var aValue);
        static HRESULT GetBuffer(Var aValue, ArrayBuffer** outBuffer, uint32* outOffset, uint32* outLength);
        static TypedArrayBase * ValidateTypedArray(Var aValue, ScriptContext *scriptContext, LPCWSTR apiName, bool writeAccess = false);
        static TypedArrayBase * ValidateTypedArray(Arguments &args, ScriptContext *scriptContext, LPCWSTR apiName, bool writeAccess = false);
        static Var TypedArrayCreate(Var constructor, Arguments *args, uint64 length, ScriptContext *scriptContext, bool writeAccess = false);
        // Same element type and length. Does not read constructor or @@species.
        static TypedArrayBase* CreateSameType(TypedArrayBase* exemplar, uint32 length);

        virtual BOOL DirectSetItem(_In_ uint32 index, _In_ Js::Var value) = 0;
        virtual BOOL DirectSetItemNoSet(_In_ uint32 index, _In_ Js::Var value) = 0;
        virtual Var  DirectGetItem(_In_ uint32 index) = 0;
        virtual BOOL DirectSetItemNoDetachCheck(_In_ uint32 index, _In_ Js::Var value) = 0;
        virtual Var  DirectGetItemNoDetachCheck(_In_ uint32 index) = 0;
        virtual BOOL DirectFillRange(_In_ uint32 start, _In_ uint32 count, _In_ Js::Var value) { return FALSE; }

        virtual Var TypedAdd(_In_ uint32 index, _In_ Var second) = 0;
        virtual Var TypedAnd(_In_ uint32 index, _In_ Var second) = 0;
        virtual Var TypedLoad(_In_ uint32 index) = 0;
        virtual Var TypedOr(_In_ uint32 index, _In_ Var second) = 0;
        virtual Var TypedStore(_In_ uint32 index, _In_ Var second) = 0;
        virtual Var TypedSub(_In_ uint32 index, _In_ Var second) = 0;
        virtual Var TypedXor(_In_ uint32 index, _In_ Var second) = 0;
        virtual Var TypedExchange(_In_ uint32 index, _In_ Var second) = 0;
        virtual Var TypedCompareExchange(_In_ uint32 index, _In_ Var comparand, _In_ Var replacementValue) = 0;

        // Length-tracking views created without an explicit length follow the
        // buffer's current [[ArrayBufferByteLength]]. Fixed views keep the
        // captured length and report zero while their range is out of bounds;
        // both recover when the buffer grows again.
        uint32 ComputeEffectiveLength() const
        {
            uint32 bufferByteLength = GetArrayBuffer()->GetByteLength();
            if (byteOffset > bufferByteLength)
            {
                return 0;
            }
            uint32 availableLength = (bufferByteLength - byteOffset) / BYTES_PER_ELEMENT;
            if (lengthTracking)
            {
                return availableLength;
            }
            return capturedLength <= availableLength ? capturedLength : 0;
        }

        // For all non-GSAB views (!tracksSharedLength), the inherited
        // ArrayObject::length field caches the effective length (initialized at
        // construction, updated by RefreshEffectiveLength on resize, and cleared
        // to 0 by ClearLengthAndBufferOnDetach). Only cross-runtime/length-tracking
        // SharedArrayBuffer views read the backing buffer byte length live.
        uint32 GetLength() const
        {
            if (!tracksSharedLength)
            {
                Assert(GetArrayBuffer() == nullptr || IsDetachedBuffer() || this->length == ComputeEffectiveLength());
                return this->length;
            }
            return ComputeEffectiveLength();
        }

        // Keep the ArrayObject length field equal to ComputeEffectiveLength()
        // after a buffer resize (see capturedLength above).
        void RefreshEffectiveLength()
        {
            this->length = ComputeEffectiveLength();
        }

        bool IsOutOfBounds() const
        {
            uint32 bufferByteLength = GetArrayBuffer()->GetByteLength();
            if (byteOffset > bufferByteLength)
            {
                return true;
            }
            return !lengthTracking && capturedLength > (bufferByteLength - byteOffset) / BYTES_PER_ELEMENT;
        }

        // IsValidIntegerIndex (ES2025 10.4.5.3) for the two forms a store key takes. GetLength() is 0 for
        // a detached buffer and for a view that is out of bounds; a canonical numeric string that is not
        // an integer index ("-1", "1.5", "NaN") is never a valid index.
        bool IsValidIntegerIndex(uint32 index) const { return index < GetLength(); }
        bool IsValidIntegerIndex(PropertyId propertyId, ScriptContext* scriptContext) const
        {
            const PropertyRecord* propertyRecord = scriptContext->GetPropertyName(propertyId);
            return !propertyRecord->IsSymbol() && propertyRecord->IsNumeric() && propertyRecord->GetNumericValue() < GetLength();
        }

        // First typed array at `object` or on its prototype chain, or null.
        // Called after an integer-indexed [[Set]] has stopped the lookup.
        static TypedArrayBase* FromPrototypeChainOf(RecyclableObject* object);

        uint32 GetByteLength() const { return GetLength() * BYTES_PER_ELEMENT; }
        uint32 GetByteOffset() const { return byteOffset; }
        // The byteOffset getter reports zero while the view is out of bounds.
        uint32 GetEffectiveByteOffset() const { return IsOutOfBounds() ? 0 : byteOffset; }
        uint32 GetBytesPerElement() const { return BYTES_PER_ELEMENT; }
        bool IsBigIntElementType() const
        {
            const TypeId typeId = GetTypeId();
            return typeId == TypeIds_Int64Array || typeId == TypeIds_Uint64Array;
        }
        bool IsLengthTracking() const { return lengthTracking; }
        byte*  GetByteBuffer() const { return buffer; };
        bool IsDetachedBuffer() const { return this->GetArrayBuffer()->IsDetached(); }
        void ClearLengthAndBufferOnDetach();
        static Var CommonSet(Arguments& args);
        static Var CommonSubarray(Arguments& args);

        void SetObject(RecyclableObject* arraySource, uint32 targetLength, uint32 offset = 0);
        void SetObjectNoDetachCheck(RecyclableObject* arraySource, uint32 targetLength, uint32 offset = 0);
        void SetObjectNoDetachCheck(RecyclableObject* arraySource, uint32 targetLength, uint32 offset, uint32 sourceLength);
        void Set(TypedArrayBase* typedArraySource, uint32 offset = 0);

        virtual BOOL GetDiagValueString(StringBuilder<ArenaAllocator>* stringBuilder, ScriptContext* requestContext) override;
        virtual BOOL GetDiagTypeString(StringBuilder<ArenaAllocator>* stringBuilder, ScriptContext* requestContext) override;

        static bool TryGetLengthForOptimizedTypedArray(const Var var, uint32 *const lengthRef, TypeId *const typeIdRef);
        BOOL ValidateIndexAndDirectSetItem(_In_ Js::Var index, _In_ Js::Var value, _Out_ bool * isNumericIndex);
        uint32 ValidateAndReturnIndex(_In_ Js::Var index, _Out_ bool * skipOperation, _Out_ bool * isNumericIndex, _Out_ bool * indexOutOfBounds);

        // objectArray support
        virtual BOOL SetItemWithAttributes(uint32 index, Var value, PropertyAttributes attributes) override;
        virtual BOOL IsObjectArrayFrozen() override;
        virtual BOOL IsSealed() override;
        virtual BOOL IsFrozen() override;

        Var FindMinOrMax(Js::ScriptContext * scriptContext, TypeId typeId, bool findMax);
        template<typename T, bool checkNaNAndNegZero> Var FindMinOrMax(Js::ScriptContext * scriptContext, bool findMax);

        static Var GetKeysEntriesValuesHelper(Arguments& args, ScriptContext *scriptContext, LPCWSTR apiName, JavascriptArrayIteratorKind kind);

        static uint32 GetFromIndex(Var arg, uint32 length, ScriptContext *scriptContext);

    private:
        uint32 GetSourceLength(RecyclableObject* arraySource, uint32 targetLength, uint32 offset);

    protected:
        static Var CreateNewInstanceFromIterator(RecyclableObject *iterator, ScriptContext *scriptContext, uint32 elementSize, PFNCreateTypedArray pfnCreateTypedArray);
        static Var CreateNewInstance(Arguments& args, ScriptContext* scriptContext, uint32 elementSize, PFNCreateTypedArray pfnCreateTypedArray );
        static bool ArrayIteratorPrototypeHasUserDefinedNext(ScriptContext *scriptContext);
        static BOOL CanonicalNumericIndexString(PropertyId propertyId, ScriptContext *scriptContext);
        static BOOL CanonicalNumericIndexString(JavascriptString *propertyString, ScriptContext *scriptContext);

        virtual void SortHelper(byte* listBuffer, uint32 length, RecyclableObject* compareFn, ScriptContext* scriptContext, ArenaAllocator* allocator) = 0;

        virtual Var Subarray(uint32 begin, uint32 end, bool lengthTracking) = 0;
        Field(int32) BYTES_PER_ELEMENT;
        Field(uint32) byteOffset;
        FieldNoBarrier(BYTE*) buffer;   // beginning of mapped array.
        Field(bool) lengthTracking;     // No explicit length: follow the buffer
        Field(bool) tracksSharedLength; // lengthTracking view backed by SharedArrayBuffer (must read SharedContents::bufferLength live)
        // Explicit length captured at construction (fixed views only).
        // The inherited ArrayObject length field always holds the
        // *effective* length instead: ArrayBuffer::Resize refreshes it
        // (RefreshEffectiveLength) so direct field readers - notably
        // JIT inline-cache length loads and bounds checks, which read
        // the field without calling GetLength - observe current values;
        // cross-runtime shared length-tracking views bypass this cache via
        // tracksSharedLength.
        Field(uint32) capturedLength;

    public:
        static uint32 GetOffsetOfBuffer()  { return offsetof(TypedArrayBase, buffer); }
        static uint32 GetOffsetOfLength()  { return offsetof(TypedArrayBase, length); }
        static uint32 GetOffsetOfByteOffset() { return offsetof(TypedArrayBase, byteOffset); }
        static uint32 GetOffsetOfTracksSharedLength() { return offsetof(TypedArrayBase, tracksSharedLength); }

#if ENABLE_TTD
    public:
        virtual TTD::NSSnapObjects::SnapObjectType GetSnapTag_TTD() const override;
        virtual void ExtractSnapObjectDataInto(TTD::NSSnapObjects::SnapObject* objData, TTD::SlabAllocator& alloc) override;
#endif
    };

    template <> inline bool VarIsImpl<TypedArrayBase>(RecyclableObject* obj)
    {
        return TypedArrayBase::Is(JavascriptOperators::GetTypeId(obj));
    }

    template <typename TypeName, bool clamped = false, bool virtualAllocated = false>
    class TypedArray;

    // These are referenced in the TypedArray implementation, so we need to forward-typedef these.

    typedef TypedArray<int8>                Int8Array;
    typedef TypedArray<uint8,false>         Uint8Array;
    typedef TypedArray<uint8,true>          Uint8ClampedArray;
    typedef TypedArray<int16>               Int16Array;
    typedef TypedArray<uint16>              Uint16Array;
    typedef TypedArray<int32>               Int32Array;
    typedef TypedArray<uint32>              Uint32Array;
    typedef TypedArray<float>               Float32Array;
    typedef TypedArray<double>              Float64Array;
    typedef TypedArray<int64>               Int64Array;
    typedef TypedArray<uint64>              Uint64Array;
    typedef TypedArray<Float16Bits>         Float16Array;
    typedef TypedArray<bool>                BoolArray;
    typedef TypedArray<int8, false, true>   Int8VirtualArray;
    typedef TypedArray<uint8, false, true>  Uint8VirtualArray;
    typedef TypedArray<uint8, true, true>   Uint8ClampedVirtualArray;
    typedef TypedArray<int16, false, true>  Int16VirtualArray;
    typedef TypedArray<uint16, false, true> Uint16VirtualArray;
    typedef TypedArray<int32, false, true>  Int32VirtualArray;
    typedef TypedArray<uint32, false, true> Uint32VirtualArray;
    typedef TypedArray<float, false, true>  Float32VirtualArray;
    typedef TypedArray<double, false, true> Float64VirtualArray;


    template <typename TypeName, bool clamped /*= false*/, bool virtualAllocated /*= false*/>
    class TypedArray : public TypedArrayBase
    {
    protected:
        DEFINE_VTABLE_CTOR(TypedArray, TypedArrayBase);
        DEFINE_MARSHAL_OBJECT_TO_SCRIPT_CONTEXT(TypedArray);

        TypedArray(DynamicType *type): TypedArrayBase(nullptr, 0, 0, sizeof(TypeName), type) { buffer = nullptr; }

    public:
        typedef TypeName TypedArrayType;
        class EntryInfo
        {
        public:
            static FunctionInfo NewInstance;
            static FunctionInfo Set;
        };

        TypedArray(ArrayBufferBase* arrayBuffer, uint32 byteOffset, uint32 mappedLength, DynamicType* type, bool lengthTracking = false);

        static Var Create(ArrayBufferBase* arrayBuffer, uint32 byteOffSet, uint32 mappedLength, JavascriptLibrary* javascriptLibrary, bool lengthTracking = false);
        static Var NewInstance(RecyclableObject* function, CallInfo callInfo, ...);

        static Var EntrySet(RecyclableObject* function, CallInfo callInfo, ...);

        Var Subarray(uint32 begin, uint32 end, bool lengthTracking);

        static BOOL HasVirtualTableInfo(Var aValue)
        {
            return VirtualTableInfo<TypedArray<TypeName, clamped, virtualAllocated>>::HasVirtualTable(aValue) || VirtualTableInfo<CrossSiteObject<TypedArray<TypeName, clamped, virtualAllocated>>>::HasVirtualTable(aValue);
        }

        inline Var BaseTypedDirectGetItem(_In_ uint32 index)
        {
            // IntegerIndexedElementGet: a detached view reads as undefined.
            // Detach clears length to 0 (ClearLengthAndBufferOnDetach), so the
            // bounds check below returns undefined without touching buffer.
            if (index < GetLength())
            {
                Assert((index + 1)* sizeof(TypeName)+GetByteOffset() <= GetArrayBuffer()->GetByteLength());
                TypeName* typedBuffer = (TypeName*)buffer;
                return JavascriptNumber::ToVar(typedBuffer[index], GetScriptContext());
            }
            return GetLibrary()->GetUndefined();
        }

        inline Var TypedDirectGetItemWithCheck(_In_ uint32 index)
        {
            // IntegerIndexedElementGet: a detached view reads as undefined.
            if (index < GetLength())
            {
                Assert((index + 1)* sizeof(TypeName)+GetByteOffset() <= GetArrayBuffer()->GetByteLength());
                TypeName* typedBuffer = (TypeName*)buffer;
                return JavascriptNumber::ToVarWithCheck(typedBuffer[index], GetScriptContext());
            }
            return GetLibrary()->GetUndefined();
        }

        inline Var BaseTypedDirectGetItemNoDetachCheck(_In_ uint32 index)
        {
            Assert(!IsDetachedBuffer());
            Assert(index < GetLength());
            Assert((index + 1)* sizeof(TypeName) + GetByteOffset() <= GetArrayBuffer()->GetByteLength());
            TypeName* typedBuffer = (TypeName*)buffer;
            return JavascriptNumber::ToVar(typedBuffer[index], GetScriptContext());
        }

        inline Var DirectGetItemVarCheckNoDetachCheck(_In_ uint32 index)
        {
            Assert(!IsDetachedBuffer());
            Assert(index < GetLength());
            Assert((index + 1)* sizeof(TypeName) + GetByteOffset() <= GetArrayBuffer()->GetByteLength());
            TypeName* typedBuffer = (TypeName*)buffer;
            return JavascriptNumber::ToVarWithCheck(typedBuffer[index], GetScriptContext());
        }

        inline BOOL DirectSetItemAtRange(TypedArray *fromArray, _In_ int32 iSrcStart, _In_ int32 iDstStart, _In_ uint32 length, TypeName(*convFunc)(Var value, ScriptContext* scriptContext))
        {
            TypeName* dstBuffer = (TypeName*)buffer;
            TypeName* srcBuffer = (TypeName*)fromArray->buffer;
            Assert(srcBuffer && dstBuffer);
            Assert(length <= ArrayBuffer::MaxArrayBufferLength / sizeof(TypeName));
            // caller checks that src and dst index are the same
            Assert(iSrcStart == iDstStart);

            if (IsImmutableBuffer(GetArrayBuffer()))
            {
                // Reading the immutable SOURCE stays legal; only this
                // destination write is rejected. Same contract as
                // BaseTypedDirectSetItem: report failure so the Memcopy
                // caller bails out and replays the per-element stores.
                return FALSE;
            }

            if (this->IsDetachedBuffer() || fromArray->IsDetachedBuffer())
            {
                // A detached source or destination replays the per-element
                // stores through the helper path (silent no-op stores), same
                // contract as the immutable rejection above.
                return FALSE;
            }

            // Fixup destination start in case it's negative
            uint32 start = iDstStart;
            if (iDstStart < 0)
            {
                if ((int64)(length) + iDstStart < 0)
                {
                    // nothing to do, all index are no-op
                    return true;
                }

                length += iDstStart;
                start = 0;
            }

            uint32 dstLength = UInt32Math::Add(start, length) < GetLength() ? length : GetLength() > start ? GetLength() - start : 0;
            uint32 srcLength = start + length < fromArray->GetLength() ? length : (fromArray->GetLength() > start ? fromArray->GetLength() - start : 0);

            // length is the minimum of length, srcLength and dstLength
            length = length < srcLength ? (length < dstLength ? length : dstLength) : (srcLength < dstLength ? srcLength : dstLength);

            const size_t byteSize = sizeof(TypeName) * length;
            Assert(byteSize >= length); // check for overflow
            js_memcpy_s(dstBuffer + start, dstLength * sizeof(TypeName), srcBuffer + start, byteSize);

            if (dstLength > length)
            {
                TypeName undefinedValue = convFunc(GetLibrary()->GetUndefined(), GetScriptContext());
                for (uint32 i = length; i < dstLength; i++)
                {
                    dstBuffer[i] = undefinedValue;
                }
            }

            return true;
        }

        inline BOOL DirectSetItemAtRange(_In_ int32 start, _In_ uint32 length, _In_ TypeName typedValue)
        {
            if (CrossSite::IsCrossSiteObjectTyped(this))
            {
                return false;
            }

            if (IsImmutableBuffer(GetArrayBuffer()))
            {
                // Same contract as BaseTypedDirectSetItem: an immutable
                // destination rejects the write. Report failure so the
                // Memset caller bails out and the per-element stores no-op
                // (sloppy) or throw TypeError (strict).
                return FALSE;
            }

            if (this->IsDetachedBuffer()) // 9.4.5.9 IntegerIndexedElementSet
            {
                // Detached destination: bail out so the caller replays the
                // per-element stores, which no-op silently (helper path).
                return FALSE;
            }
            uint32 newStart = start, newLength = length;

            if (start < 0)
            {
                if ((int64)(length) + start < 0)
                {
                    // nothing to do, all index are no-op
                    return true;
                }
                newStart = 0;
                // fixup the length with the change
                newLength += start;
            }
            if (newStart >= GetLength())
            {
                // If we want to start copying past the length of the array, all index are no-op
                return true;
            }
            if (UInt32Math::Add(newStart, newLength) > GetLength())
            {
                newLength = GetLength() - newStart;
            }

            TypeName* typedBuffer = (TypeName*)buffer;

            uint64 bits = 0;
            static_assert(sizeof(TypeName) <= sizeof(bits), "Unexpected TypedArray element size");
            memcpy(&bits, &typedValue, sizeof(TypeName));

            if (sizeof(TypeName) == 1)
            {
                const size_t byteSize = sizeof(TypeName) * newLength;
                Assert(byteSize >= newLength); // check for overflow
                memset(typedBuffer + newStart, static_cast<int>(bits & 0xFF), byteSize);
            }
            else if (bits == 0)
            {
                const size_t byteSize = sizeof(TypeName) * newLength;
                Assert(byteSize >= newLength); // check for overflow
                memset(typedBuffer + newStart, 0, byteSize);
            }
            else
            {
                for (uint32 i = 0; i < newLength; i++)
                {
                    typedBuffer[newStart + i] = typedValue;
                }
            }

            return TRUE;
        }

        inline BOOL BaseTypedDirectFillRange(_In_ uint32 start, _In_ uint32 count, _In_ Js::Var value, TypeName (*convFunc)(Var value, ScriptContext* scriptContext))
        {
            if (CrossSite::IsCrossSiteObjectTyped(this) ||
                IsImmutableBuffer(GetArrayBuffer()) ||
                this->IsDetachedBuffer() ||
                this->IsOutOfBounds())
            {
                return FALSE;
            }

            uint32 currentLength = GetLength();
            if (start >= currentLength || count == 0)
            {
                return TRUE;
            }
            if (count > currentLength - start)
            {
                count = currentLength - start;
            }

            TypeName typedValue = convFunc(value, GetScriptContext());

            if (this->IsDetachedBuffer() || this->IsOutOfBounds())
            {
                return FALSE;
            }
            currentLength = GetLength();
            if (start >= currentLength)
            {
                return TRUE;
            }
            if (count > currentLength - start)
            {
                count = currentLength - start;
            }

            return DirectSetItemAtRange(static_cast<int32>(start), count, typedValue);
        }

        inline BOOL BaseTypedDirectSetItem(_In_ uint32 index, _In_ Js::Var value, TypeName (*convFunc)(Var value, ScriptContext* scriptContext))
        {
            if (IsImmutableBuffer(GetArrayBuffer()))
            {
                return FALSE;
            }

            // This call can potentially invoke user code, and may end up detaching the underlying array (this).
            // Therefore it was brought out and above the IsDetached check
            TypeName typedValue = convFunc(value, GetScriptContext());

            if (this->IsDetachedBuffer()) // 9.4.5.9 IntegerIndexedElementSet
            {
                // The value conversion above ran first (observable). A
                // detached store is a silent no-op that reports success:
                // IntegerIndexedElementSet returns a normal completion, so
                // neither sloppy nor strict assignment throws.
                return TRUE;
            }

            if (index >= GetLength())
            {
                // IntegerIndexedElementSet returns a normal completion after
                // running the observable value conversion above.
                return TRUE;
            }

            AssertMsg(index < GetLength(), "Trying to set out of bound index for typed array.");
            Assert((index + 1)* sizeof(TypeName) + GetByteOffset() <= GetArrayBuffer()->GetByteLength());
            TypeName* typedBuffer = (TypeName*)buffer;

            typedBuffer[index] = typedValue;

            return TRUE;
        }

        // BigInt element stores convert first (observable ToBigInt and its
        // throws) and then silently ignore an OOB or detached store. They do
        // not throw for a detached buffer once conversion succeeded.
        inline BOOL BaseTypedBigIntDirectSetItem(_In_ uint32 index, _In_ Js::Var value, TypeName (*convFunc)(Var value, ScriptContext* scriptContext))
        {
            if (IsImmutableBuffer(GetArrayBuffer()))
            {
                return FALSE;
            }

            TypeName typedValue = convFunc(value, GetScriptContext());

            if (this->IsDetachedBuffer())
            {
                // Same contract as the numeric path: the conversion above is
                // observable, the store itself is a silent success.
                return TRUE;
            }

            if (index >= GetLength())
            {
                // IntegerIndexedElementSet returns a normal completion after
                // running the observable value conversion above.
                return TRUE;
            }

            Assert((index + 1)* sizeof(TypeName) + GetByteOffset() <= GetArrayBuffer()->GetByteLength());
            TypeName* typedBuffer = (TypeName*)buffer;
            typedBuffer[index] = typedValue;
            return TRUE;
        }

        // Invalid canonical numeric indexes still run the observable
        // ToBigInt / ToNumber conversion, then perform no store and return TRUE
        // (unless backed by an immutable buffer).
        inline BOOL BaseTypedBigIntDirectSetItemNoSet(_In_ uint32 index, _In_ Js::Var value, TypeName (*convFunc)(Var value, ScriptContext* scriptContext))
        {
            if (IsImmutableBuffer(GetArrayBuffer()))
            {
                return FALSE;
            }
            convFunc(value, GetScriptContext());
            return TRUE;
        }

        inline BOOL BaseTypedDirectSetItemNoSet(_In_ uint32 index, _In_ Js::Var value, TypeName (*convFunc)(Var value, ScriptContext* scriptContext))
        {
            if (IsImmutableBuffer(GetArrayBuffer()))
            {
                return FALSE;
            }

            // This call can potentially invoke user code, and may end up detaching the underlying array (this).
            // Therefore it was brought out and above the IsDetached check
            convFunc(value, GetScriptContext());

            // The conversion above is observable; the store itself is skipped
            // (invalid canonical numeric index) with normal completion.
            return TRUE;
        }

        inline BOOL BaseTypedDirectSetItemNoDetachCheck(_In_ uint32 index, _In_ Js::Var value, TypeName(*convFunc)(Var value, ScriptContext* scriptContext))
        {
            TypeName typedValue = convFunc(value, GetScriptContext());

            // The caller of the function made sure that no IsDetached check required.
            // The caller of the function also made sure that no length check required.

            Assert(!IsDetachedBuffer());
            AssertMsg(index < GetLength(), "Trying to set out of bound index for typed array.");
            Assert((index + 1)* sizeof(TypeName) + GetByteOffset() <= GetArrayBuffer()->GetByteLength());
            TypeName* typedBuffer = (TypeName*)buffer;

            typedBuffer[index] = typedValue;

            return TRUE;
        }

        virtual BOOL DirectSetItem(_In_ uint32 index, _In_ Js::Var value) override sealed;
        virtual BOOL DirectSetItemNoSet(_In_ uint32 index, _In_ Js::Var value) override sealed;
        virtual Var  DirectGetItem(_In_ uint32 index) override sealed;
        virtual BOOL DirectSetItemNoDetachCheck(_In_ uint32 index, _In_ Js::Var value) override sealed;
        virtual Var  DirectGetItemNoDetachCheck(_In_ uint32 index) override sealed;
        virtual BOOL DirectFillRange(_In_ uint32 start, _In_ uint32 count, _In_ Js::Var value) override sealed;
        virtual Var TypedAdd(_In_ uint32 index, _In_ Var second) override;
        virtual Var TypedAnd(_In_ uint32 index, _In_ Var second) override;
        virtual Var TypedLoad(_In_ uint32 index) override;
        virtual Var TypedOr(_In_ uint32 index, _In_ Var second) override;
        virtual Var TypedStore(_In_ uint32 index, _In_ Var second) override;
        virtual Var TypedSub(_In_ uint32 index, _In_ Var second) override;
        virtual Var TypedXor(_In_ uint32 index, _In_ Var second) override;
        virtual Var TypedExchange(_In_ uint32 index, _In_ Var second) override;
        virtual Var TypedCompareExchange(_In_ uint32 index, _In_ Var comparand, _In_ Var replacementValue) override;

        static BOOL DirectSetItem(_In_ TypedArray* arr, _In_ uint32 index, _In_ Js::Var value)
        {
            AssertMsg(arr != nullptr, "Array shouldn't be nullptr.");

            return arr->DirectSetItem(index, value);
        }

    protected:
        void SortHelper(byte* listBuffer, uint32 length, RecyclableObject* compareFn, ScriptContext* scriptContext, ArenaAllocator* allocator)
        {
            TypeName* list = reinterpret_cast<TypeName*>(listBuffer);
            JavascriptArray::CompareVarsInfo cvInfo;
            cvInfo.scriptContext = scriptContext;
            cvInfo.compFn = compareFn;
            cvInfo.compareType = &TypedArrayCompareElementsHelper<TypeName>;
            JavascriptArray::TypedArraySort<TypeName>(list, length, &cvInfo, allocator);
        }

    public:
        virtual VTableValue DummyVirtualFunctionToHinderLinkerICF();
    };

    // in windows build environment, char16 is not an intrinsic type, and we cannot do the type
    // specialization
    class CharArray : public TypedArrayBase
    {
    protected:
        DEFINE_VTABLE_CTOR(CharArray, TypedArrayBase);
        DEFINE_MARSHAL_OBJECT_TO_SCRIPT_CONTEXT(CharArray);

    public:
        class EntryInfo
        {
        public:
            static FunctionInfo NewInstance;
            static FunctionInfo Set;
            static FunctionInfo Subarray;
        };

        static Var EntrySet(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntrySubarray(RecyclableObject* function, CallInfo callInfo, ...);

        CharArray(ArrayBufferBase* arrayBuffer, uint32 byteOffset, uint32 mappedLength, DynamicType* type, bool lengthTracking = false) :
        TypedArrayBase(arrayBuffer, byteOffset, mappedLength, sizeof(char16), type, lengthTracking)
        {
            AssertMsg(arrayBuffer->GetByteLength() >= byteOffset, "invalid offset");
            AssertMsg(mappedLength*sizeof(char16)+byteOffset <= GetArrayBuffer()->GetByteLength(), "invalid length");
            buffer = arrayBuffer->GetBuffer() + byteOffset;
        }

        static Var Create(ArrayBufferBase* arrayBuffer, uint32 byteOffSet, uint32 mappedLength, JavascriptLibrary* javascriptLibrary, bool lengthTracking = false);
        static Var NewInstance(RecyclableObject* function, CallInfo callInfo, ...);

        Var Subarray(uint32 begin, uint32 end, bool lengthTracking);

        virtual BOOL DirectSetItem(_In_ uint32 index, _In_ Js::Var value) override;
        virtual BOOL DirectSetItemNoSet(_In_ uint32 index, _In_ Js::Var value) override;
        virtual Var  DirectGetItem(_In_ uint32 index) override;
        virtual BOOL DirectSetItemNoDetachCheck(_In_ uint32 index, _In_ Js::Var value) override;
        virtual Var  DirectGetItemNoDetachCheck(_In_ uint32 index) override;

        virtual Var TypedAdd(_In_ uint32 index, _In_ Var second) override;
        virtual Var TypedAnd(_In_ uint32 index, _In_ Var second) override;
        virtual Var TypedLoad(_In_ uint32 index) override;
        virtual Var TypedOr(_In_ uint32 index, _In_ Var second) override;
        virtual Var TypedStore(_In_ uint32 index, _In_ Var second) override;
        virtual Var TypedSub(_In_ uint32 index, _In_ Var second) override;
        virtual Var TypedXor(_In_ uint32 index, _In_ Var second) override;
        virtual Var TypedExchange(_In_ uint32 index, _In_ Var second) override;
        virtual Var TypedCompareExchange(_In_ uint32 index, _In_ Var comparand, _In_ Var replacementValue) override;

    protected:
        void SortHelper(byte* listBuffer, uint32 length, RecyclableObject* compareFn, ScriptContext* scriptContext, ArenaAllocator* allocator)
        {
            char16* list = reinterpret_cast<char16*>(listBuffer);
            JavascriptArray::CompareVarsInfo cvInfo;
            cvInfo.scriptContext = scriptContext;
            cvInfo.compFn = compareFn;
            cvInfo.compareType = &TypedArrayCompareElementsHelper<char16>;
            JavascriptArray::TypedArraySort<char16>(list, length, &cvInfo, allocator);
        }

    public:
        virtual VTableValue DummyVirtualFunctionToHinderLinkerICF()
        {
            return VTableValue::VtableCharArray;
        }
    };

    template <> bool VarIsImpl<CharArray>(RecyclableObject* obj);

    template <typename TypeName, bool clamped, bool virtualAllocated>
    TypedArray<TypeName, clamped, virtualAllocated>::TypedArray(ArrayBufferBase* arrayBuffer, uint32 byteOffset, uint32 mappedLength, DynamicType* type, bool lengthTracking) :
        TypedArrayBase(arrayBuffer, byteOffset, mappedLength, sizeof(TypeName), type, lengthTracking)
    {
        AssertMsg(arrayBuffer->GetByteLength() >= byteOffset, "invalid offset");
        AssertMsg(mappedLength*sizeof(TypeName)+byteOffset <= arrayBuffer->GetByteLength(), "invalid length");
        buffer = arrayBuffer->GetBuffer() + byteOffset;
        const bool isResizableBuffer =
            arrayBuffer->IsArrayBuffer() && static_cast<ArrayBuffer*>(arrayBuffer)->IsResizable();
        if (!lengthTracking && !isResizableBuffer && arrayBuffer->IsValidVirtualBufferLength(arrayBuffer->GetByteLength()) &&
             (byteOffset == 0) &&
             (mappedLength == (arrayBuffer->GetByteLength() / sizeof(TypeName)))
           )
        {
            // update the vtable
            switch (type->GetTypeId())
            {
            case TypeIds_Int8Array:
                VirtualTableInfo<Int8VirtualArray>::SetVirtualTable(this);
                break;
            case TypeIds_Uint8Array:
                VirtualTableInfo<Uint8VirtualArray>::SetVirtualTable(this);
                break;
            case TypeIds_Uint8ClampedArray:
                VirtualTableInfo<Uint8ClampedVirtualArray>::SetVirtualTable(this);
                break;
            case TypeIds_Int16Array:
                VirtualTableInfo<Int16VirtualArray>::SetVirtualTable(this);
                break;
            case TypeIds_Uint16Array:
                VirtualTableInfo<Uint16VirtualArray>::SetVirtualTable(this);
                break;
            case TypeIds_Int32Array:
                VirtualTableInfo<Int32VirtualArray>::SetVirtualTable(this);
                break;
            case TypeIds_Uint32Array:
                VirtualTableInfo<Uint32VirtualArray>::SetVirtualTable(this);
                break;
            case TypeIds_Float32Array:
                VirtualTableInfo<Float32VirtualArray>::SetVirtualTable(this);
                break;
            case TypeIds_Float64Array:
                VirtualTableInfo<Float64VirtualArray>::SetVirtualTable(this);
                break;
            default:
                break;
            }
        }
    }

    template <typename TypeName, bool clamped, bool virtualAllocated>
    Var TypedArray<TypeName, clamped, virtualAllocated>::Create(ArrayBufferBase* arrayBuffer, uint32 byteOffSet, uint32 mappedLength, JavascriptLibrary* javascriptLibrary, bool lengthTracking)
    {
        uint32 totalLength, mappedByteLength;

        if (UInt32Math::Mul(mappedLength, sizeof(TypeName), &mappedByteLength) ||
            UInt32Math::Add(byteOffSet, mappedByteLength, &totalLength) ||
            (totalLength > arrayBuffer->GetByteLength()))
        {
            JavascriptError::ThrowRangeError(arrayBuffer->GetScriptContext(), JSERR_InvalidTypedArrayLength);
        }

        DynamicType *type = javascriptLibrary->GetTypedArrayType<TypeName, clamped>(0);
        return RecyclerNew(javascriptLibrary->GetRecycler(), TypedArray, arrayBuffer, byteOffSet, mappedLength, type, lengthTracking);
    }

#if defined(__clang__)
// hack for clang message: "...add an explicit instantiation declaration to .."
#define __EXPLICIT_INSTANTINATE_TA(x) \
            template<> FunctionInfo Js::x::EntryInfo::NewInstance;\
            template<> FunctionInfo Js::x::EntryInfo::Set
#else // MSVC
#define __EXPLICIT_INSTANTINATE_TA(x)
#endif

    __EXPLICIT_INSTANTINATE_TA(Int8Array);
    __EXPLICIT_INSTANTINATE_TA(Uint8Array);
    __EXPLICIT_INSTANTINATE_TA(Uint8ClampedArray);
    __EXPLICIT_INSTANTINATE_TA(Int16Array);
    __EXPLICIT_INSTANTINATE_TA(Uint16Array);
    __EXPLICIT_INSTANTINATE_TA(Int32Array);
    __EXPLICIT_INSTANTINATE_TA(Uint32Array);
    __EXPLICIT_INSTANTINATE_TA(Float32Array);
    __EXPLICIT_INSTANTINATE_TA(Float64Array);
    __EXPLICIT_INSTANTINATE_TA(Int64Array);
    __EXPLICIT_INSTANTINATE_TA(Uint64Array);
    __EXPLICIT_INSTANTINATE_TA(Float16Array);
    __EXPLICIT_INSTANTINATE_TA(BoolArray);
    __EXPLICIT_INSTANTINATE_TA(Int8VirtualArray);
    __EXPLICIT_INSTANTINATE_TA(Uint8VirtualArray);
    __EXPLICIT_INSTANTINATE_TA(Uint8ClampedVirtualArray);
    __EXPLICIT_INSTANTINATE_TA(Int16VirtualArray);
    __EXPLICIT_INSTANTINATE_TA(Uint16VirtualArray);
    __EXPLICIT_INSTANTINATE_TA(Int32VirtualArray);
    __EXPLICIT_INSTANTINATE_TA(Uint32VirtualArray);
    __EXPLICIT_INSTANTINATE_TA(Float32VirtualArray);
    __EXPLICIT_INSTANTINATE_TA(Float64VirtualArray);

#undef __EXPLICIT_INSTANTINATE_TA
}
