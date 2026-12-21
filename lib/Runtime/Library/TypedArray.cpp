//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Implementation for typed arrays based on ArrayBuffer.
// There is one nested ArrayBuffer for each typed array. Multiple typed array
// can share the same array buffer.
//----------------------------------------------------------------------------
#include "RuntimeLibraryPch.h"
#include "AtomicsOperations.h"
#include "../../ZigCodec/u8a_codec.h"
// Inline JavascriptMath::ToInt32Core for the raw element conversions in set().
#include "Math/JavascriptMath.h"
#include "Math/JavascriptMath.inl"
#include <type_traits>
#if defined(__aarch64__) || defined(_M_ARM64)
#include <arm_neon.h>
#endif

#define INSTANTIATE_BUILT_IN_ENTRYPOINTS(typeName) \
    template Var typeName::NewInstance(RecyclableObject* function, CallInfo callInfo, ...); \
    template Var typeName::EntrySet(RecyclableObject* function, CallInfo callInfo, ...);

namespace Js
{
    namespace
    {
        // Reinterpret the low 64 bits as a signed integer without relying on
        // an implementation-defined uint64-to-int64 conversion.
        inline int64 BigInt64Bits(uint64 bits)
        {
            const uint64 int64Max = 0x7fffffffffffffffULL;
            if (bits <= int64Max)
            {
                return static_cast<int64>(bits);
            }
            const int64 int64Min = -0x7fffffffffffffffLL - 1;
            return static_cast<int64>(bits - (int64Max + 1)) + int64Min;
        }

        // ToBigInt64 / ToBigUint64 for typed-array element stores. ToBigInt
        // performs the observable conversion (including user code); the low
        // 64 bits of the two's-complement value are stored.
        int64 ToBigInt64Element(Var value, ScriptContext* scriptContext)
        {
            return BigInt64Bits(JavascriptConversion::ToBigInt(value, scriptContext)->ToUInt64Low());
        }

        uint64 ToBigUint64Element(Var value, ScriptContext* scriptContext)
        {
            return JavascriptConversion::ToBigInt(value, scriptContext)->ToUInt64Low();
        }

        inline Var BigInt64ElementAt(int64* buffer, uint32 index, ScriptContext* scriptContext)
        {
            return JavascriptBigInt::CreateFromInt64(buffer[index], scriptContext);
        }

        inline Var BigUint64ElementAt(uint64* buffer, uint32 index, ScriptContext* scriptContext)
        {
            return JavascriptBigInt::CreateFromUInt64(buffer[index], scriptContext);
        }

        // Float16Array element conversions. Store runs the observable
        // ToNumber (including user code), then rounds to binary16 with the
        // shared Float16 codec so stores agree with DataView.setFloat16;
        // load widens exactly with Float16::ToDouble.
        Float16Bits ToFloat16Element(Var value, ScriptContext* scriptContext)
        {
            return Float16Bits(Float16::ToBits(JavascriptConversion::ToNumber(value, scriptContext)));
        }

        inline Var Float16ElementAt(uint16* buffer, uint32 index, ScriptContext* scriptContext)
        {
            return JavascriptNumber::ToVarWithCheck(Float16::ToDouble(buffer[index]), scriptContext);
        }

        // RAII guard for SortHelper's copy buffer and mergesort scratch arena.
        // Releases the temporary allocator back to ScriptContext on normal
        // return as well as comparator or detach exceptions.
        struct SortScratch
        {
            ScriptContext* scriptContext;
            TempArenaAllocatorObject* temp;
            ArenaAllocator* alloc;
            SortScratch(ScriptContext* sc, const char16* tag)
                : scriptContext(sc)
                , temp(sc->GetTemporaryAllocator(tag))
                , alloc(temp->GetAllocator())
            {
            }
            ~SortScratch()
            {
                if (temp != nullptr)
                {
                    scriptContext->ReleaseTemporaryAllocator(temp);
                }
            }
            SortScratch(const SortScratch&) = delete;
            SortScratch& operator=(const SortScratch&) = delete;
        };
    }

    // explicitly instantiate these function for the built in entry point FunctionInfo
    INSTANTIATE_BUILT_IN_ENTRYPOINTS(Int8Array)
    INSTANTIATE_BUILT_IN_ENTRYPOINTS(Uint8Array)
    INSTANTIATE_BUILT_IN_ENTRYPOINTS(Uint8ClampedArray)
    INSTANTIATE_BUILT_IN_ENTRYPOINTS(Int16Array)
    INSTANTIATE_BUILT_IN_ENTRYPOINTS(Uint16Array)
    INSTANTIATE_BUILT_IN_ENTRYPOINTS(Int32Array)
    INSTANTIATE_BUILT_IN_ENTRYPOINTS(Uint32Array)
    INSTANTIATE_BUILT_IN_ENTRYPOINTS(Float32Array)
    INSTANTIATE_BUILT_IN_ENTRYPOINTS(Float64Array)
    INSTANTIATE_BUILT_IN_ENTRYPOINTS(Int64Array)
    INSTANTIATE_BUILT_IN_ENTRYPOINTS(Uint64Array)
    INSTANTIATE_BUILT_IN_ENTRYPOINTS(Float16Array)
    INSTANTIATE_BUILT_IN_ENTRYPOINTS(BoolArray)

    template <> bool VarIsImpl<Uint8ClampedArray>(RecyclableObject* obj)
    {
        return JavascriptOperators::GetTypeId(obj) == TypeIds_Uint8ClampedArray &&
               ( VirtualTableInfo<Uint8ClampedArray>::HasVirtualTable(obj) ||
                 VirtualTableInfo<CrossSiteObject<Uint8ClampedArray>>::HasVirtualTable(obj)
               );
    }

    template <> bool VarIsImpl<Uint8Array>(RecyclableObject* obj)
    {
        return JavascriptOperators::GetTypeId(obj) == TypeIds_Uint8Array &&
              ( VirtualTableInfo<Uint8Array>::HasVirtualTable(obj) ||
                VirtualTableInfo<CrossSiteObject<Uint8Array>>::HasVirtualTable(obj)
              );
    }

    template <> bool VarIsImpl<Int8Array>(RecyclableObject* obj)
    {
        return JavascriptOperators::GetTypeId(obj) == TypeIds_Int8Array &&
               ( VirtualTableInfo<Int8Array>::HasVirtualTable(obj) ||
                 VirtualTableInfo<CrossSiteObject<Int8Array>>::HasVirtualTable(obj)
               );
    }


    template <> bool VarIsImpl<Int16Array>(RecyclableObject* obj)
    {
        return JavascriptOperators::GetTypeId(obj) == TypeIds_Int16Array &&
               ( VirtualTableInfo<Int16Array>::HasVirtualTable(obj) ||
                 VirtualTableInfo<CrossSiteObject<Int16Array>>::HasVirtualTable(obj)
               );
    }

    template <> bool VarIsImpl<Uint16Array>(RecyclableObject* obj)
    {
        return JavascriptOperators::GetTypeId(obj) == TypeIds_Uint16Array &&
              ( VirtualTableInfo<Uint16Array>::HasVirtualTable(obj) ||
                VirtualTableInfo<CrossSiteObject<Uint16Array>>::HasVirtualTable(obj)
              );
    }

    template <> bool VarIsImpl<Int32Array>(RecyclableObject* obj)
    {
        return JavascriptOperators::GetTypeId(obj) == TypeIds_Int32Array &&
               ( VirtualTableInfo<Int32Array>::HasVirtualTable(obj) ||
                 VirtualTableInfo<CrossSiteObject<Int32Array>>::HasVirtualTable(obj)
               );
    }

    template <> bool VarIsImpl<Uint32Array>(RecyclableObject* obj)
    {
        return JavascriptOperators::GetTypeId(obj) == TypeIds_Uint32Array &&
               ( VirtualTableInfo<Uint32Array>::HasVirtualTable(obj) ||
                 VirtualTableInfo<CrossSiteObject<Uint32Array>>::HasVirtualTable(obj)
               );
    }

    template <> bool VarIsImpl<Float32Array>(RecyclableObject* obj)
    {
        return JavascriptOperators::GetTypeId(obj) == TypeIds_Float32Array &&
               ( VirtualTableInfo<Float32Array>::HasVirtualTable(obj) ||
                 VirtualTableInfo<CrossSiteObject<Float32Array>>::HasVirtualTable(obj)
               );
    }

    template <> bool VarIsImpl<Float64Array>(RecyclableObject* obj)
    {
        return JavascriptOperators::GetTypeId(obj) == TypeIds_Float64Array &&
               ( VirtualTableInfo<Float64Array>::HasVirtualTable(obj) ||
                 VirtualTableInfo<CrossSiteObject<Float64Array>>::HasVirtualTable(obj)
               );
    }

    template <> bool VarIsImpl<Int64Array>(RecyclableObject* obj)
    {
        return JavascriptOperators::GetTypeId(obj) == TypeIds_Int64Array &&
               ( VirtualTableInfo<Int64Array>::HasVirtualTable(obj) ||
                 VirtualTableInfo<CrossSiteObject<Int64Array>>::HasVirtualTable(obj)
               );
    }

    template <> bool VarIsImpl<Uint64Array>(RecyclableObject* obj)
    {
        return JavascriptOperators::GetTypeId(obj) == TypeIds_Uint64Array &&
               ( VirtualTableInfo<Uint64Array>::HasVirtualTable(obj) ||
                 VirtualTableInfo<CrossSiteObject<Uint64Array>>::HasVirtualTable(obj)
               );
    }

    template <> bool VarIsImpl<Float16Array>(RecyclableObject* obj)
    {
        return JavascriptOperators::GetTypeId(obj) == TypeIds_Float16Array &&
               ( VirtualTableInfo<Float16Array>::HasVirtualTable(obj) ||
                 VirtualTableInfo<CrossSiteObject<Float16Array>>::HasVirtualTable(obj)
               );
    }

    template <> bool VarIsImpl<BoolArray>(RecyclableObject* obj)
    {
        return JavascriptOperators::GetTypeId(obj) == TypeIds_BoolArray &&
               ( VirtualTableInfo<BoolArray>::HasVirtualTable(obj) ||
                 VirtualTableInfo<CrossSiteObject<BoolArray>>::HasVirtualTable(obj)
               );
    }

    template <> bool VarIsImpl<Uint8ClampedVirtualArray>(RecyclableObject* obj)
    {
        return JavascriptOperators::GetTypeId(obj) == TypeIds_Uint8ClampedArray &&
               ( VirtualTableInfo<Uint8ClampedVirtualArray>::HasVirtualTable(obj) ||
                 VirtualTableInfo<CrossSiteObject<Uint8ClampedVirtualArray>>::HasVirtualTable(obj)
               );
    }

    template <> bool VarIsImpl<Uint8VirtualArray>(RecyclableObject* obj)
    {
        return JavascriptOperators::GetTypeId(obj) == TypeIds_Uint8Array &&
               ( VirtualTableInfo<Uint8VirtualArray>::HasVirtualTable(obj) ||
                 VirtualTableInfo<CrossSiteObject<Uint8VirtualArray>>::HasVirtualTable(obj)
               );
    }


    template <> bool VarIsImpl<Int8VirtualArray>(RecyclableObject* obj)
    {
        return JavascriptOperators::GetTypeId(obj) == TypeIds_Int8Array &&
               ( VirtualTableInfo<Int8VirtualArray>::HasVirtualTable(obj) ||
                 VirtualTableInfo<CrossSiteObject<Int8VirtualArray>>::HasVirtualTable(obj)
               );
    }

    template <> bool VarIsImpl<Int16VirtualArray>(RecyclableObject* obj)
    {
        return JavascriptOperators::GetTypeId(obj) == TypeIds_Int16Array &&
               ( VirtualTableInfo<Int16VirtualArray>::HasVirtualTable(obj) ||
                 VirtualTableInfo<CrossSiteObject<Int16VirtualArray>>::HasVirtualTable(obj)
               );
    }

    template <> bool VarIsImpl<Uint16VirtualArray>(RecyclableObject* obj)
    {
        return JavascriptOperators::GetTypeId(obj) == TypeIds_Uint16Array &&
               ( VirtualTableInfo<Uint16VirtualArray>::HasVirtualTable(obj) ||
                 VirtualTableInfo<CrossSiteObject<Uint16VirtualArray>>::HasVirtualTable(obj)
               );
    }

    template <> bool VarIsImpl<Int32VirtualArray>(RecyclableObject* obj)
    {
        return JavascriptOperators::GetTypeId(obj) == TypeIds_Int32Array &&
               ( VirtualTableInfo<Int32VirtualArray>::HasVirtualTable(obj) ||
                 VirtualTableInfo<CrossSiteObject<Int32VirtualArray>>::HasVirtualTable(obj)
               );
    }

    template <> bool VarIsImpl<Uint32VirtualArray>(RecyclableObject* obj)
    {
        return JavascriptOperators::GetTypeId(obj) == TypeIds_Uint32Array &&
               ( VirtualTableInfo<Uint32VirtualArray>::HasVirtualTable(obj) ||
                 VirtualTableInfo<CrossSiteObject<Uint32VirtualArray>>::HasVirtualTable(obj)
               );
    }

    template <> bool VarIsImpl<Float32VirtualArray>(RecyclableObject* obj)
    {
        return JavascriptOperators::GetTypeId(obj) == TypeIds_Float32Array &&
               ( VirtualTableInfo<Float32VirtualArray>::HasVirtualTable(obj) ||
                 VirtualTableInfo<CrossSiteObject<Float32VirtualArray>>::HasVirtualTable(obj)
               );
    }

    template <> bool VarIsImpl<Float64VirtualArray>(RecyclableObject* obj)
    {
        return JavascriptOperators::GetTypeId(obj) == TypeIds_Float64Array &&
               ( VirtualTableInfo<Float64VirtualArray>::HasVirtualTable(obj) ||
                 VirtualTableInfo<CrossSiteObject<Float64VirtualArray>>::HasVirtualTable(obj)
               );
    }

    TypedArrayBase::TypedArrayBase(ArrayBufferBase* arrayBuffer, uint32 offSet, uint mappedLength, uint elementSize, DynamicType* type, bool lengthTracking) :
        ArrayBufferParent(type, mappedLength, arrayBuffer),
        byteOffset(offSet),
        BYTES_PER_ELEMENT(elementSize),
        lengthTracking(lengthTracking),
        tracksSharedLength(lengthTracking && arrayBuffer != nullptr && arrayBuffer->IsSharedArrayBuffer()),
        capturedLength(mappedLength)
    {
    }

    inline JsUtil::List<Var, ArenaAllocator>* IteratorToList(RecyclableObject *iterator, ScriptContext *scriptContext, ArenaAllocator *alloc)
    {
        Assert(iterator != nullptr);

        Var nextValue;
        JsUtil::List<Var, ArenaAllocator>* retList = JsUtil::List<Var, ArenaAllocator>::New(alloc);

        RecyclableObject* nextFunc = JavascriptOperators::CacheIteratorNext(iterator, scriptContext);
        while (JavascriptOperators::IteratorStepAndValue(iterator, scriptContext, nextFunc, &nextValue))
        {
            retList->Add(nextValue);
        }

        return retList;
    }

    Var TypedArrayBase::CreateNewInstanceFromIterator(RecyclableObject *iterator, ScriptContext *scriptContext, uint32 elementSize, PFNCreateTypedArray pfnCreateTypedArray)
    {
        TypedArrayBase *newArr = nullptr;

        // RAII guard ensures the registered external guest arena is always
        // released/unregistered even if IteratorToList, allocation, or SetItem throws.
        struct GuestArenaScratch
        {
            ScriptContext* scriptContext;
            TempGuestArenaAllocatorObject* tempGuest;
            ArenaAllocator* alloc;
            GuestArenaScratch(ScriptContext* sc)
                : scriptContext(sc)
                , tempGuest(sc->GetTemporaryGuestAllocator(_u("Runtime")))
                , alloc(tempGuest->GetAllocator())
            {
            }
            ~GuestArenaScratch()
            {
                if (tempGuest != nullptr)
                {
                    scriptContext->ReleaseTemporaryGuestAllocator(tempGuest);
                }
            }
            GuestArenaScratch(const GuestArenaScratch&) = delete;
            GuestArenaScratch& operator=(const GuestArenaScratch&) = delete;
        };

        GuestArenaScratch scratch(scriptContext);
        JsUtil::List<Var, ArenaAllocator>* tempList = IteratorToList(iterator, scriptContext, scratch.alloc);

        uint32 len = tempList->Count();
        uint32 byteLen;

        if (UInt32Math::Mul(len, elementSize, &byteLen))
        {
            JavascriptError::ThrowRangeError(scriptContext, JSERR_InvalidTypedArrayLength);
        }

        ArrayBufferBase *arrayBuffer = scriptContext->GetLibrary()->CreateArrayBuffer(byteLen);
        newArr = static_cast<TypedArrayBase*>(pfnCreateTypedArray(arrayBuffer, 0, len, scriptContext->GetLibrary(), false));

        for (uint32 k = 0; k < len; k++)
        {
            Var kValue = tempList->Item(k);
            newArr->SetItem(k, kValue);
        }

        return newArr;
    }

    Var TypedArrayBase::CreateNewInstance(Arguments& args, ScriptContext* scriptContext, uint32 elementSize, PFNCreateTypedArray pfnCreateTypedArray)
    {
        uint32 byteLength = 0;
        int32 offset = 0;
        int32 mappedLength = -1;
        uint32 elementCount = 0;
        ArrayBufferBase* arrayBuffer = nullptr;
        TypedArrayBase* typedArraySource = nullptr;
        RecyclableObject* jsArraySource = nullptr;
        bool fromExternalObject = false;
        bool lengthTracking = false;

        // Handle first argument - see if that is ArrayBuffer/SharedArrayBuffer
        if (args.Info.Count > 1)
        {
            Var firstArgument = args[1];
            if (!Js::JavascriptOperators::IsObject(firstArgument))
            {
                elementCount = ArrayBuffer::ToIndex(firstArgument, JSERR_InvalidTypedArrayLength, scriptContext, ArrayBuffer::MaxArrayBufferLength / elementSize);
            }
            else
            {
                if (VarIs<TypedArrayBase>(firstArgument))
                {
                    // Constructor(TypedArray array)
                    typedArraySource = static_cast<TypedArrayBase*>(firstArgument);
                    if (typedArraySource->IsDetachedBuffer())
                    {
                        JavascriptError::ThrowTypeError(scriptContext, JSERR_DetachedTypedArray, _u("[TypedArray]"));
                    }

                    // TypedArrayFromTypedArray step 2: a source whose fixed
                    // view is out of bounds (the resizable buffer shrank past
                    // its range) is rejected before any element is copied.
                    if (typedArraySource->IsOutOfBounds())
                    {
                        JavascriptError::ThrowTypeError(scriptContext, JSERR_DetachedTypedArray, _u("[TypedArray]"));
                    }

                    elementCount = typedArraySource->GetLength();
                    if (elementCount >= ArrayBuffer::MaxArrayBufferLength / elementSize)
                    {
                        JavascriptError::ThrowRangeError(scriptContext, JSERR_InvalidTypedArrayLength);
                    }
                }
                else if (VarIs<ArrayBufferBase>(firstArgument))
                {
                    // Constructor(ArrayBuffer buffer,
                    //  optional uint32 byteOffset, optional uint32 length)
                    arrayBuffer = VarTo<ArrayBufferBase>(firstArgument);
                    if (arrayBuffer->IsDetached())
                    {
                        JavascriptError::ThrowTypeError(scriptContext, JSERR_DetachedTypedArray, _u("[TypedArray]"));
                    }
                }
                else
                {
                    // Use GetIteratorFunction instead of GetIterator to check if it is the built-in array iterator.
                    // Only skip IteratorToList for contiguous, hole-free primitive arrays where reading
                    // elements and converting values cannot mutate the source array.
                    RecyclableObject* iteratorFn = JavascriptOperators::GetIteratorFunction(firstArgument, scriptContext, true /* optional */);
                    bool isDensePrimitiveArray = JavascriptArray::IsNonES5Array(firstArgument) &&
                        !UnsafeVarTo<JavascriptArray>(firstArgument)->IsCrossSiteObject() &&
                        (VarIs<JavascriptNativeIntArray>(firstArgument) || VarIs<JavascriptNativeFloatArray>(firstArgument)) &&
                        !UnsafeVarTo<JavascriptArray>(firstArgument)->IsFillFromPrototypes();
                    if (iteratorFn != nullptr &&
                        (iteratorFn != scriptContext->GetLibrary()->EnsureArrayPrototypeValuesFunction() ||
                            !isDensePrimitiveArray || JavascriptLibrary::ArrayIteratorPrototypeHasUserDefinedNext(scriptContext)))
                    {
                        Var iterator = scriptContext->GetThreadContext()->ExecuteImplicitCall(iteratorFn, Js::ImplicitCall_Accessor, [=]()->Js::Var
                        {
                            return CALL_FUNCTION(scriptContext->GetThreadContext(), iteratorFn, CallInfo(Js::CallFlags_Value, 1), VarTo<RecyclableObject>(firstArgument));
                        });

                        if (!JavascriptOperators::IsObject(iterator))
                        {
                            JavascriptError::ThrowTypeError(scriptContext, JSERR_NeedObject);
                        }
                        return CreateNewInstanceFromIterator(VarTo<RecyclableObject>(iterator), scriptContext, elementSize, pfnCreateTypedArray);
                    }

                    if (!JavascriptConversion::ToObject(firstArgument, scriptContext, &jsArraySource))
                    {
                        // REVIEW: unclear why this JavascriptConversion::ToObject() call is being made.
                        // It ends up calling RecyclableObject::ToObject which at least Proxy objects can
                        // hit with non-trivial behavior.
                        Js::Throw::FatalInternalError();
                    }

                    Var lengthVar = JavascriptOperators::OP_GetLength(jsArraySource, scriptContext);
                    // Array-like construction uses LengthOfArrayLike (ToLength),
                    // then checks the typed-array element cap.
                    int64 length64 = JavascriptConversion::ToLength(lengthVar, scriptContext);
                    if (length64 < 0 ||
                        static_cast<uint64>(length64) > static_cast<uint64>(ArrayBuffer::MaxArrayBufferLength / elementSize))
                    {
                        JavascriptError::ThrowRangeError(scriptContext, JSERR_InvalidTypedArrayLength);
                    }
                    elementCount = static_cast<uint32>(length64);
                }
            }
        }

        // If we got an ArrayBuffer, we can continue to process arguments.
        if (arrayBuffer != nullptr)
        {
            // A view over a resizable ArrayBuffer or a growable SharedArrayBuffer
            // without an explicit length is length-tracking; only a non-undefined
            // fourth argument captures a fixed length (explicit undefined still
            // tracks). SharedArrayBuffer is never detachable, so tracking only
            // grows.
            bool resizableBuffer = VarIs<ArrayBuffer>(arrayBuffer) && VarTo<ArrayBuffer>(arrayBuffer)->IsResizable();
            bool growableSharedBuffer = VarIs<SharedArrayBuffer>(arrayBuffer) && VarTo<SharedArrayBuffer>(arrayBuffer)->IsGrowable();
            lengthTracking = (resizableBuffer || growableSharedBuffer) &&
                !(args.Info.Count > 3 && !JavascriptOperators::IsUndefinedObject(args[3]));

            // ES2025 23.2.5.1.3 InitializeTypedArrayFromArrayBuffer:
            // Coerce byteOffset, validate offset % elementSize == 0, then
            // coerce length (if not undefined) BEFORE checking detached state or
            // offset > byteLength / alignment against bufferByteLength. Both
            // ToIndex calls can run user code that resizes or detaches buffer.
            if (args.Info.Count > 2)
            {
                offset = ArrayBuffer::ToIndex(args[2], JSERR_InvalidTypedArrayLength, scriptContext, ArrayBuffer::MaxArrayBufferLength, false);
            }

            if ((offset % elementSize) != 0)
            {
                JavascriptError::ThrowRangeError(
                    scriptContext, JSERR_InvalidTypedArrayLength);
            }

            if (args.Info.Count > 3 && !JavascriptOperators::IsUndefinedObject(args[3]))
            {
                mappedLength = ArrayBuffer::ToIndex(args[3], JSERR_InvalidTypedArrayLength, scriptContext, ArrayBuffer::MaxArrayBufferLength / elementSize, false);
            }

            if (arrayBuffer->IsDetached())
            {
                JavascriptError::ThrowTypeError(scriptContext, JSERR_DetachedTypedArray, _u("[TypedArray]"));
            }

            byteLength = arrayBuffer->GetByteLength();
            if ((uint32)offset > byteLength)
            {
                JavascriptError::ThrowRangeError(scriptContext, JSERR_InvalidTypedArrayLength);
            }

            if (mappedLength == -1)
            {
                // A length-tracking view floors a partial trailing element;
                // a fixed view must fit exactly within the initial buffer.
                if (!lengthTracking && (byteLength - (uint32)offset) % elementSize != 0)
                {
                    JavascriptError::ThrowRangeError(
                        scriptContext, JSERR_InvalidTypedArrayLength);
                }
                mappedLength = (byteLength - (uint32)offset) / elementSize;
            }
            else if (!lengthTracking && (uint32)mappedLength > (byteLength - (uint32)offset) / elementSize)
            {
                JavascriptError::ThrowRangeError(scriptContext, JSERR_InvalidTypedArrayLength);
            }

            if (lengthTracking)
            {
                // The stored length is only a construction snapshot; lookups
                // use the current buffer byte length.
                mappedLength = (byteLength - (uint32)offset) / elementSize;
            }
        }
        else
        {
            // Null arrayBuffer - could be new constructor or copy constructor.
            byteLength = elementCount * elementSize;
            arrayBuffer = scriptContext->GetLibrary()->CreateArrayBuffer(byteLength);
        }

        if (arrayBuffer->IsDetached())
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_DetachedTypedArray, _u("[TypedArray]"));
        }

        if (mappedLength == -1)
        {
            mappedLength = (byteLength - offset)/elementSize;
        }

        // Create and set the array based on the source.
        TypedArrayBase* newArray  = static_cast<TypedArrayBase*>(pfnCreateTypedArray(arrayBuffer, offset, mappedLength, scriptContext->GetLibrary(), lengthTracking));
        if (fromExternalObject)
        {
            // No need to copy externally provided buffer
            OUTPUT_TRACE(TypedArrayPhase, _u("Created a TypedArray from an external buffer source\n"));
        }
        else if (typedArraySource)
        {
            newArray->Set(typedArraySource, offset);
            OUTPUT_TRACE(TypedArrayPhase, _u("Created a TypedArray from a typed array source\n"));
        }
        else if (jsArraySource)
        {
            // Use the already-captured LengthOfArrayLike result; reading the
            // source length again would re-run getters and could change the
            // copied element count.
            newArray->SetObjectNoDetachCheck(jsArraySource, newArray->GetLength(), offset, elementCount);
            OUTPUT_TRACE(TypedArrayPhase, _u("Created a TypedArray from a JavaScript array source\n"));
        }

        return newArray;
    }

    Var TypedArrayBase::NewInstance(RecyclableObject* function, CallInfo callInfo, ...)
    {
        function->GetScriptContext()->GetThreadContext()->ProbeStack(Js::Constants::MinStackDefault, function->GetScriptContext());

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        AssertMsg(args.Info.Count > 0, "Should always have implicit 'this'");

        JavascriptOperators::GetAndAssertIsConstructorSuperCall(args);

        JavascriptError::ThrowTypeError(scriptContext, JSERR_InvalidTypedArray_Constructor);
    }

    template <typename TypeName, bool clamped, bool virtualAllocated>
    Var TypedArray<TypeName, clamped, virtualAllocated>::NewInstance(RecyclableObject* function, CallInfo callInfo, ...)
    {
        function->GetScriptContext()->GetThreadContext()->ProbeStack(Js::Constants::MinStackDefault, function->GetScriptContext());

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        AssertMsg(args.Info.Count > 0, "Should always have implicit 'this'");

        Var newTarget = args.GetNewTarget();
        bool isCtorSuperCall = JavascriptOperators::IsConstructorSuperCall(args);
        Assert(isCtorSuperCall || !(callInfo.Flags & CallFlags_New) || args[0] == nullptr);

        if (!(callInfo.Flags & CallFlags_New) || (newTarget && JavascriptOperators::IsUndefinedObject(newTarget)))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_ClassConstructorCannotBeCalledWithoutNew, _u("[TypedArray]"));
        }

        Var object = nullptr;
        BEGIN_SAFE_REENTRANT_CALL(scriptContext->GetThreadContext())
        {
            object = TypedArray::CreateNewInstance(args, scriptContext, sizeof(TypeName), TypedArray<TypeName, clamped, virtualAllocated>::Create);
        }
        END_SAFE_REENTRANT_CALL

#if ENABLE_DEBUG_CONFIG_OPTIONS
        if (Js::Configuration::Global.flags.IsEnabled(Js::autoProxyFlag))
        {
            object = Js::JavascriptProxy::AutoProxyWrapper(object);
        }
#endif
        return isCtorSuperCall ?
            JavascriptOperators::OrdinaryCreateFromConstructor(VarTo<RecyclableObject>(newTarget), VarTo<RecyclableObject>(object), nullptr, scriptContext) :
            object;
    };

    BOOL TypedArrayBase::HasOwnProperty(PropertyId propertyId)
    {
        return JavascriptConversion::PropertyQueryFlagsToBoolean(HasPropertyQuery(propertyId, nullptr /*info*/));
    }

    inline BOOL TypedArrayBase::CanonicalNumericIndexString(PropertyId propertyId, ScriptContext *scriptContext)
    {
        PropertyString *propertyString = scriptContext->GetPropertyString(propertyId);
        return CanonicalNumericIndexString(propertyString, scriptContext);
    }

    inline BOOL TypedArrayBase::CanonicalNumericIndexString(JavascriptString *propertyString, ScriptContext *scriptContext)
    {
        double result;
        return JavascriptConversion::CanonicalNumericIndexString(propertyString, &result, scriptContext);
    }

    PropertyQueryFlags TypedArrayBase::HasPropertyQuery(PropertyId propertyId, _Inout_opt_ PropertyValueInfo* info)
    {
        uint32 index = 0;
        ScriptContext *scriptContext = GetScriptContext();
        if (scriptContext->IsNumericPropertyId(propertyId, &index))
        {
            // All the slots within the length of the array are valid.
            return index < this->GetLength() ? PropertyQueryFlags::Property_Found : PropertyQueryFlags::Property_NotFound_NoProto;
        }

        if (!scriptContext->GetPropertyName(propertyId)->IsSymbol() && CanonicalNumericIndexString(propertyId, scriptContext))
        {
            return PropertyQueryFlags::Property_NotFound_NoProto;
        }

        return DynamicObject::HasPropertyQuery(propertyId, info);
    }

    BOOL TypedArrayBase::DeleteProperty(PropertyId propertyId, PropertyOperationFlags flags)
    {
        uint32 index = 0;
        if (GetScriptContext()->IsNumericPropertyId(propertyId, &index) && (index < this->GetLength()))
        {
            // All the slots within the length of the array are valid.
            return false;
        }
        return DynamicObject::DeleteProperty(propertyId, flags);
    }

    BOOL TypedArrayBase::DeleteProperty(JavascriptString *propertyNameString, PropertyOperationFlags flags)
    {
        PropertyRecord const *propertyRecord = nullptr;
        if (JavascriptOperators::ShouldTryDeleteProperty(this, propertyNameString, &propertyRecord))
        {
            Assert(propertyRecord);
            return DeleteProperty(propertyRecord->GetPropertyId(), flags);
        }

        return TRUE;
    }

    PropertyQueryFlags TypedArrayBase::GetPropertyReferenceQuery(Var originalInstance, PropertyId propertyId, Var* value, PropertyValueInfo* info, ScriptContext* requestContext)
    {
        return TypedArrayBase::GetPropertyQuery(originalInstance, propertyId, value, info, requestContext);
    }

    PropertyQueryFlags TypedArrayBase::GetPropertyQuery(Var originalInstance, PropertyId propertyId, Var* value, PropertyValueInfo* info, ScriptContext* requestContext)
    {
        const Js::PropertyRecord* propertyRecord = requestContext->GetPropertyName(propertyId);
        if (propertyRecord->IsNumeric())
        {
            *value = this->DirectGetItem(propertyRecord->GetNumericValue());
            if (JavascriptOperators::GetTypeId(*value) == Js::TypeIds_Undefined)
            {
                return PropertyQueryFlags::Property_NotFound;
            }
            return PropertyQueryFlags::Property_Found;
        }
        if (!propertyRecord->IsSymbol() && CanonicalNumericIndexString(propertyId, requestContext))
        {
            *value = requestContext->GetLibrary()->GetUndefined();
            return PropertyQueryFlags::Property_NotFound_NoProto;
        }

        return DynamicObject::GetPropertyQuery(originalInstance, propertyId, value, info, requestContext);
    }

    PropertyQueryFlags TypedArrayBase::GetPropertyQuery(Var originalInstance, JavascriptString* propertyNameString, Var* value, PropertyValueInfo* info, ScriptContext* requestContext)
    {
        AssertMsg(!PropertyRecord::IsPropertyNameNumeric(propertyNameString->GetString(), propertyNameString->GetLength()),
            "Numeric property names should have been converted to uint or PropertyRecord*");

        if (CanonicalNumericIndexString(propertyNameString, requestContext))
        {
            *value = requestContext->GetLibrary()->GetUndefined();
            return PropertyQueryFlags::Property_NotFound_NoProto;
        }

        return DynamicObject::GetPropertyQuery(originalInstance, propertyNameString, value, info, requestContext);
    }

    PropertyQueryFlags TypedArrayBase::HasItemQuery(uint32 index)
    {
        // [[HasProperty]] on a detached view is false for every canonical
        // index (IsValidIntegerIndex is false once detached).
        if (index < GetLength())
        {
            return PropertyQueryFlags::Property_Found;
        }

        return PropertyQueryFlags::Property_NotFound_NoProto;
    }

    BOOL TypedArrayBase::DeleteItem(uint32 index, Js::PropertyOperationFlags flags)
    {
        if (this->IsDetachedBuffer())
        {
            // [[Delete]] on a detached view succeeds for every canonical
            // index, including strict mode (the index no longer exists to
            // be non-configurable). Attached indexes keep the cant-delete
            // behavior below.
            return TRUE;
        }
        // ES2025 %TypedArray% [[Delete]]: IsValidIntegerIndex is false for an
        // out-of-bounds index (including a length-tracking or fixed view over
        // a shrunk resizable buffer), and [[Delete]] returns true without
        // consulting configurability or the prototype. In-range indexes keep
        // the cant-delete behavior below.
        if (index >= this->GetLength())
        {
            return TRUE;
        }
        JavascriptError::ThrowCantDeleteIfStrictModeOrNonconfigurable(
            flags, GetScriptContext(), GetScriptContext()->GetIntegerString(index)->GetString());
        return FALSE;
    }

    PropertyQueryFlags TypedArrayBase::GetItemQuery(Var originalInstance, uint32 index, Var* value, ScriptContext* requestContext)
    {
        *value = DirectGetItem(index);
        return index < GetLength() ? PropertyQueryFlags::Property_Found : PropertyQueryFlags::Property_NotFound_NoProto;
    }

    PropertyQueryFlags TypedArrayBase::GetItemReferenceQuery(Var originalInstance, uint32 index, Var* value, ScriptContext* requestContext)
    {
        *value = DirectGetItem(index);
        return index < GetLength() ? PropertyQueryFlags::Property_Found : PropertyQueryFlags::Property_NotFound_NoProto;
    }

    TypedArrayBase* TypedArrayBase::FromPrototypeChainOf(RecyclableObject* object)
    {
        // A proxy without a set trap forwards [[Set]] with its target as
        // the starting object and the original receiver still in effect.
        for (RecyclableObject* prototype = object;
            prototype != nullptr && !JavascriptOperators::IsNull(prototype) && !VarIs<JavascriptProxy>(prototype);
            prototype = prototype->GetPrototype())
        {
            if (VarIs<TypedArrayBase>(prototype))
            {
                return UnsafeVarTo<TypedArrayBase>(prototype);
            }
        }
        return nullptr;
    }

    BOOL TypedArrayBase::SetProperty(PropertyId propertyId, Var value, PropertyOperationFlags flags, PropertyValueInfo* info)
    {
        ScriptContext *scriptContext = GetScriptContext();

        const PropertyRecord* propertyRecord = scriptContext->GetPropertyName(propertyId);
        if (propertyRecord->IsNumeric())
        {
            return this->DirectSetItem(propertyRecord->GetNumericValue(), value);
        }

        if (!propertyRecord->IsSymbol() && CanonicalNumericIndexString(propertyId, scriptContext))
        {
            return this->DirectSetItemNoSet(0, value);
        }
        else
        {
            return DynamicObject::SetProperty(propertyId, value, flags, info);
        }
    }

    BOOL TypedArrayBase::SetProperty(JavascriptString* propertyNameString, Var value, PropertyOperationFlags flags, PropertyValueInfo* info)
    {
        AssertMsg(!PropertyRecord::IsPropertyNameNumeric(propertyNameString->GetString(), propertyNameString->GetLength()),
            "Numeric property names should have been converted to uint or PropertyRecord*");

        ScriptContext *requestContext = GetScriptContext();
        if (CanonicalNumericIndexString(propertyNameString, requestContext))
        {
            return this->DirectSetItemNoSet(0, value);
        }

        return DynamicObject::SetProperty(propertyNameString, value, flags, info);
    }

    DescriptorFlags TypedArrayBase::GetSetter(PropertyId propertyId, Var *setterValue, PropertyValueInfo* info, ScriptContext* requestContext)
    {
        if (!requestContext->GetPropertyName(propertyId)->IsSymbol() && CanonicalNumericIndexString(propertyId, requestContext))
        {
            return None_NoProto;
        }

        return __super::GetSetter(propertyId, setterValue, info, requestContext);
    }

    DescriptorFlags TypedArrayBase::GetSetter(JavascriptString* propertyNameString, Var *setterValue, PropertyValueInfo* info, ScriptContext* requestContext)
    {
        if (CanonicalNumericIndexString(propertyNameString, requestContext))
        {
            return None_NoProto;
        }

        return __super::GetSetter(propertyNameString, setterValue, info, requestContext);
    }

    DescriptorFlags TypedArrayBase::GetItemSetter(uint32 index, Var* setterValue, ScriptContext* requestContext)
    {
        // Integer-indexed exotic objects own all canonical numeric keys and
        // never consult prototype setters (ES2025 10.4.5.5 [[Set]]).
        return None_NoProto;
    }

    BOOL TypedArrayBase::GetEnumerator(JavascriptStaticEnumerator * enumerator, EnumeratorFlags flags, ScriptContext* requestContext, EnumeratorCache * enumeratorCache)
    {
        return enumerator->Initialize(nullptr, this, this, flags, requestContext, enumeratorCache);
    }

    JavascriptEnumerator * TypedArrayBase::GetIndexEnumerator(EnumeratorFlags flags, ScriptContext * requestContext)
    {
        return RecyclerNew(requestContext->GetRecycler(), TypedArrayIndexEnumerator, this, flags, requestContext);
    }

    BOOL TypedArrayBase::SetItem(uint32 index, Var value, PropertyOperationFlags flags)
    {
        // [[Set]] step 1.b.ii: any canonical numeric assignment to an
        // immutable view reports failure before value conversion.
        if (IsImmutableBuffer(GetArrayBuffer()))
        {
            return false;
        }

        return DirectSetItem(index, value);
    }

    BOOL TypedArrayBase::IsEnumerable(PropertyId propertyId)
    {
        uint32 index = 0;
        if (GetScriptContext()->IsNumericPropertyId(propertyId, &index))
        {
            return true;
        }
        return DynamicObject::IsEnumerable(propertyId);
    }

    BOOL TypedArrayBase::IsConfigurable(PropertyId propertyId)
    {
        uint32 index = 0;
        if (GetScriptContext()->IsNumericPropertyId(propertyId, &index))
        {
            // ES2020+/ES2025 10.4.5.1 TypedArrayGetOwnProperty: integer indices
            // are configurable: true except on immutable-buffer views.
            return !IsImmutableBuffer(GetArrayBuffer());
        }
        return DynamicObject::IsConfigurable(propertyId);
    }


    BOOL TypedArrayBase::InitProperty(Js::PropertyId propertyId, Js::Var value, PropertyOperationFlags flags, Js::PropertyValueInfo* info)
    {
        return SetProperty(propertyId, value, flags, info);
    }

    BOOL TypedArrayBase::IsWritable(PropertyId propertyId)
    {
        uint32 index = 0;
        if (GetScriptContext()->IsNumericPropertyId(propertyId, &index))
        {
            // Integer-indexed properties of an immutable buffer are
            // non-writable (proposal 10.4.5.1).
            return !IsImmutableBuffer(GetArrayBuffer());
        }
        return DynamicObject::IsWritable(propertyId);
    }


    BOOL TypedArrayBase::SetEnumerable(PropertyId propertyId, BOOL value)
    {
        ScriptContext* scriptContext = GetScriptContext();
        uint32 index;

        // all numeric properties are enumerable
        if (scriptContext->IsNumericPropertyId(propertyId, &index) )
        {
            if (!value)
            {
                JavascriptError::ThrowTypeError(scriptContext, JSERR_DefineProperty_NotConfigurable,
                    scriptContext->GetThreadContext()->GetPropertyName(propertyId)->GetBuffer());
            }
            return true;
        }

        return __super::SetEnumerable(propertyId, value);
    }

    static void VerifyTypedArrayItemAttributes(TypedArrayBase* typedArray, PropertyId propId, PropertyAttributes attributes)
    {
        // ES2025 10.4.5.1: integer-indexed properties are configurable: true
        // (and writable: true, enumerable: true), except on immutable buffers
        // where they are non-writable and non-configurable (enumerable only).
        PropertyAttributes expected = IsImmutableBuffer(typedArray->GetArrayBuffer())
            ? PropertyEnumerable
            : (PropertyEnumerable | PropertyWritable | PropertyConfigurable);
        if (attributes != expected)
        {
            ScriptContext* scriptContext = typedArray->GetScriptContext();
            JavascriptError::ThrowTypeError(scriptContext, JSERR_DefineProperty_NotConfigurable,
                propId != Constants::NoProperty ?
                    scriptContext->GetThreadContext()->GetPropertyName(propId)->GetBuffer() : nullptr);
        }
    }

    BOOL TypedArrayBase::SetWritable(PropertyId propertyId, BOOL value)
    {
        ScriptContext* scriptContext = GetScriptContext();
        uint32 index;

        // default is writable (immutable buffers are non-writable)
        if (scriptContext->IsNumericPropertyId(propertyId, &index))
        {
            if (IsImmutableBuffer(GetArrayBuffer()) ? value : !value)
            {
                JavascriptError::ThrowTypeError(scriptContext, JSERR_DefineProperty_NotConfigurable,
                    scriptContext->GetThreadContext()->GetPropertyName(propertyId)->GetBuffer());
            }
            return true;
        }

        return __super::SetWritable(propertyId, value);
    }

    BOOL TypedArrayBase::SetConfigurable(PropertyId propertyId, BOOL value)
    {
        ScriptContext* scriptContext = GetScriptContext();
        uint32 index;

        if (scriptContext->IsNumericPropertyId(propertyId, &index))
        {
            if (IsImmutableBuffer(GetArrayBuffer()) ? value : !value)
            {
                JavascriptError::ThrowTypeError(scriptContext, JSERR_DefineProperty_NotConfigurable,
                    scriptContext->GetThreadContext()->GetPropertyName(propertyId)->GetBuffer());
            }
            return true;
        }

        return __super::SetConfigurable(propertyId, value);
    }

    BOOL TypedArrayBase::SetAttributes(PropertyId propertyId, PropertyAttributes attributes)
    {
        ScriptContext* scriptContext = this->GetScriptContext();
        uint32 index;

        if (scriptContext->IsNumericPropertyId(propertyId, &index))
        {
            VerifyTypedArrayItemAttributes(this, propertyId, attributes);
            return true;
        }

        return __super::SetAttributes(propertyId, attributes);
    }

    BOOL TypedArrayBase::SetAccessors(PropertyId propertyId, Var getter, Var setter, PropertyOperationFlags flags)
    {
        ScriptContext* scriptContext = this->GetScriptContext();
        uint32 index;

        if (scriptContext->IsNumericPropertyId(propertyId, &index))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_DefineProperty_NotConfigurable,
                GetScriptContext()->GetThreadContext()->GetPropertyName(propertyId)->GetBuffer());
        }

        return __super::SetAccessors(propertyId, getter, setter, flags);
    }

    BOOL TypedArrayBase::SetPropertyWithAttributes(PropertyId propertyId, Var value, PropertyAttributes attributes, PropertyValueInfo* info, PropertyOperationFlags flags, SideEffects possibleSideEffects)
    {
        ScriptContext* scriptContext = GetScriptContext();

        const PropertyRecord* propertyRecord = scriptContext->GetPropertyName(propertyId);
        if (propertyRecord->IsNumeric())
        {
            uint32 index = propertyRecord->GetNumericValue();
            if (index >= GetLength())
            {
                return FALSE;
            }
            VerifyTypedArrayItemAttributes(this, propertyId, attributes);
            if (IsImmutableBuffer(GetArrayBuffer()))
            {
                return JavascriptConversion::SameValue(DirectGetItem(index), value);
            }
            return SetItem(index, value);
        }

        if (!propertyRecord->IsSymbol() && CanonicalNumericIndexString(propertyId, scriptContext))
        {
            return FALSE;
        }

        return __super::SetPropertyWithAttributes(propertyId, value, attributes, info, flags, possibleSideEffects);
    }

    BOOL TypedArrayBase::SetItemWithAttributes(uint32 index, Var value, PropertyAttributes attributes)
    {
        if (index >= GetLength())
        {
            return FALSE;
        }
        VerifyTypedArrayItemAttributes(this, Constants::NoProperty, attributes);
        if (IsImmutableBuffer(GetArrayBuffer()))
        {
            return JavascriptConversion::SameValue(DirectGetItem(index), value);
        }
        return SetItem(index, value);
    }

    BOOL TypedArrayBase::IsObjectArrayFrozen()
    {
        if (GetLength() > 0 && !IsImmutableBuffer(GetArrayBuffer()))
        {
            return false; // the backing buffer is modifiable
        }
        return __super::IsSealed();
    }

    BOOL TypedArrayBase::IsSealed()
    {
        if (GetLength() > 0 && !IsImmutableBuffer(GetArrayBuffer()))
        {
            return false;
        }
        return __super::IsSealed();
    }

    BOOL TypedArrayBase::IsFrozen()
    {
        if (GetLength() > 0 && !IsImmutableBuffer(GetArrayBuffer()))
        {
            return false;
        }
        return __super::IsFrozen();
    }

    BOOL TypedArrayBase::Is(TypeId typeId)
    {
        return typeId >= TypeIds_TypedArrayMin && typeId <= TypeIds_TypedArrayMax;
    }

    BOOL TypedArrayBase::IsDetachedTypedArray(Var aValue)
    {
        TypedArrayBase* arr = JavascriptOperators::TryFromVar<TypedArrayBase>(aValue);
        return arr && arr->IsDetachedBuffer();
    }

    namespace
    {
        // %TypedArray%.prototype.set from a typed-array source of another
        // element kind. The per-element path reads each source element as a
        // Number (DirectGetItemNoDetachCheck boxes it) and stores it through
        // the destination kind's element conversion. These helpers produce the
        // same bytes without boxing. Nothing here allocates or runs user code.
        //
        // Integer sources hold exact integers, so the destination conversion is
        // integer arithmetic (a narrowing cast, the clamp for Uint8Clamped, an
        // exact widening for the float kinds). Floating sources go through the
        // Number conversions the per-element path uses.

        // Reading an element boxes it with JavascriptNumber::ToVarWithCheck,
        // which replaces a NaN by the canonical quiet NaN of the same sign.
        // Keep the stored bits identical to the per-element path.
        inline double CanonicalizeNan(double value)
        {
            return NumberUtilities::IsNan(value)
                ? (NumberUtilities::IsNegative(value) ? JavascriptNumber::NegativeNaN : JavascriptNumber::NaN)
                : value;
        }

        // Raw floating source element -> the Number it reads as.
        template <typename SrcT>
        inline double LoadRawElement(const SrcT* elements, uint32 index)
        {
            return static_cast<double>(elements[index]);
        }

        inline double LoadRawElement(const Float16Bits* elements, uint32 index)
        {
            return Float16::ToDouble(elements[index].bits);
        }

        // Number -> destination element: the conversion DirectSetItem applies
        // to the boxed value. JavascriptConversion::ToInt8 / ToUInt8 / ToInt16 /
        // ToUInt16 / ToInt32 / ToUInt32 on a Number are casts of
        // JavascriptMath::ToInt32Core, so call the core (inline) directly.
        inline int8 ConvertToInt8(double value) { return static_cast<int8>(JavascriptMath::ToInt32Core(value)); }
        inline uint8 ConvertToUInt8(double value) { return static_cast<uint8>(static_cast<uint32>(JavascriptMath::ToInt32Core(value))); }
        inline uint8 ConvertToUInt8Clamped(double value) { return JavascriptConversion::ToUInt8Clamped(value); }
        inline int16 ConvertToInt16(double value) { return static_cast<int16>(JavascriptMath::ToInt32Core(value)); }
        inline uint16 ConvertToUInt16(double value) { return static_cast<uint16>(static_cast<uint32>(JavascriptMath::ToInt32Core(value))); }
        inline int32 ConvertToInt32(double value) { return JavascriptMath::ToInt32Core(value); }
        inline uint32 ConvertToUInt32(double value) { return static_cast<uint32>(JavascriptMath::ToInt32Core(value)); }
        inline float ConvertToFloat32(double value) { return static_cast<float>(CanonicalizeNan(value)); }
        inline double ConvertToFloat64(double value) { return CanonicalizeNan(value); }
        inline Float16Bits ConvertToFloat16(double value) { return Float16Bits(Float16::ToBits(CanonicalizeNan(value))); }

        // Integer source element (sign or zero extended) -> destination element.
        template <typename DestT> inline DestT FromInteger(int64 value);
        template <> inline int8 FromInteger<int8>(int64 value) { return static_cast<int8>(value); }
        template <> inline uint8 FromInteger<uint8>(int64 value) { return static_cast<uint8>(value); }
        template <> inline int16 FromInteger<int16>(int64 value) { return static_cast<int16>(value); }
        template <> inline uint16 FromInteger<uint16>(int64 value) { return static_cast<uint16>(value); }
        template <> inline int32 FromInteger<int32>(int64 value) { return static_cast<int32>(value); }
        template <> inline uint32 FromInteger<uint32>(int64 value) { return static_cast<uint32>(value); }
        // 32-bit integers widen to double exactly, so the float roundings agree with the Number path.
        template <> inline float FromInteger<float>(int64 value) { return static_cast<float>(value); }
        template <> inline double FromInteger<double>(int64 value) { return static_cast<double>(value); }
        template <> inline Float16Bits FromInteger<Float16Bits>(int64 value) { return Float16Bits(Float16::ToBits(static_cast<double>(value))); }

        inline uint8 ClampInteger(int64 value)
        {
            return value < 0 ? 0 : (value > 255 ? 255 : static_cast<uint8>(value));
        }

        template <typename DestT>
        inline DestT ConvertRawNumber(double value)
        {
            if constexpr (std::is_same_v<DestT, int8>)
            {
                return ConvertToInt8(value);
            }
            else if constexpr (std::is_same_v<DestT, uint8>)
            {
                return ConvertToUInt8(value);
            }
            else if constexpr (std::is_same_v<DestT, int16>)
            {
                return ConvertToInt16(value);
            }
            else if constexpr (std::is_same_v<DestT, uint16>)
            {
                return ConvertToUInt16(value);
            }
            else if constexpr (std::is_same_v<DestT, int32>)
            {
                return ConvertToInt32(value);
            }
            else if constexpr (std::is_same_v<DestT, uint32>)
            {
                return ConvertToUInt32(value);
            }
            else if constexpr (std::is_same_v<DestT, float>)
            {
                return ConvertToFloat32(value);
            }
            else if constexpr (std::is_same_v<DestT, double>)
            {
                return ConvertToFloat64(value);
            }
            else
            {
                static_assert(std::is_same_v<DestT, Float16Bits>, "Unsupported raw destination type");
                return ConvertToFloat16(value);
            }
        }

#if defined(__GNUC__) || defined(__clang__)
#define TA_LIKELY(x) __builtin_expect(!!(x), 1)
#else
#define TA_LIKELY(x) (x)
#endif

        template <typename DestT, typename SrcT, bool integerSource>
        void StoreRawElements(DestT* destination, const SrcT* source, uint32 count)
        {
            if constexpr (integerSource)
            {
                for (uint32 i = 0; i < count; i++)
                {
                    destination[i] = FromInteger<DestT>(source[i]);
                }
            }
            else if constexpr ((std::is_same_v<SrcT, float> || std::is_same_v<SrcT, double>) &&
                               (std::is_same_v<DestT, float> || std::is_same_v<DestT, double>))
            {
                uint32 i = 0;
#if defined(__aarch64__) || defined(_M_ARM64)
                if constexpr (std::is_same_v<SrcT, float> && std::is_same_v<DestT, double>)
                {
                    const uint32x4_t absMask = vdupq_n_u32(0x7FFFFFFFu);
                    const uint32x4_t expMask = vdupq_n_u32(0x7F800000u);
                    for (; i + 4 <= count; i += 4)
                    {
                        const float32x4_t vf = vld1q_f32(source + i);
                        const uint32x4_t isNan = vcgtq_u32(vandq_u32(vreinterpretq_u32_f32(vf), absMask), expMask);
                        if (TA_LIKELY(vmaxvq_u32(isNan) == 0))
                        {
                            vst1q_f64(destination + i, vcvt_f64_f32(vget_low_f32(vf)));
                            vst1q_f64(destination + i + 2, vcvt_high_f64_f32(vf));
                        }
                        else
                        {
                            float lanes[4];
                            vst1q_f32(lanes, vf);
                            for (uint32 k = 0; k < 4; ++k)
                            {
                                destination[i + k] = ConvertRawNumber<double>(static_cast<double>(lanes[k]));
                            }
                        }
                    }
                }
                else if constexpr (std::is_same_v<SrcT, double> && std::is_same_v<DestT, float>)
                {
                    const uint64x2_t absMask = vdupq_n_u64(0x7FFFFFFFFFFFFFFFULL);
                    const uint64x2_t expMask = vdupq_n_u64(0x7FF0000000000000ULL);
                    for (; i + 4 <= count; i += 4)
                    {
                        const float64x2_t vd0 = vld1q_f64(source + i);
                        const float64x2_t vd1 = vld1q_f64(source + i + 2);
                        const uint64x2_t nan0 = vcgtq_u64(vandq_u64(vreinterpretq_u64_f64(vd0), absMask), expMask);
                        const uint64x2_t nan1 = vcgtq_u64(vandq_u64(vreinterpretq_u64_f64(vd1), absMask), expMask);
                        if (TA_LIKELY(vmaxvq_u32(vreinterpretq_u32_u64(vorrq_u64(nan0, nan1))) == 0))
                        {
                            vst1q_f32(destination + i, vcvt_high_f32_f64(vcvt_f32_f64(vd0), vd1));
                        }
                        else
                        {
                            double lanes[4];
                            vst1q_f64(lanes, vd0);
                            vst1q_f64(lanes + 2, vd1);
                            for (uint32 k = 0; k < 4; ++k)
                            {
                                destination[i + k] = ConvertRawNumber<float>(lanes[k]);
                            }
                        }
                    }
                }
#endif
                for (; i < count; ++i)
                {
                    const SrcT v = source[i];
                    if (TA_LIKELY(v == v))
                    {
                        destination[i] = static_cast<DestT>(v);
                    }
                    else
                    {
                        destination[i] = ConvertRawNumber<DestT>(static_cast<double>(v));
                    }
                }
            }
            else if constexpr ((std::is_same_v<SrcT, float> || std::is_same_v<SrcT, double>) &&
                               (std::is_same_v<DestT, int8> || std::is_same_v<DestT, uint8> ||
                                std::is_same_v<DestT, int16> || std::is_same_v<DestT, uint16> ||
                                std::is_same_v<DestT, int32> || std::is_same_v<DestT, uint32>))
            {
                uint32 i = 0;
#if defined(__aarch64__) || defined(_M_ARM64)
                if constexpr (std::is_same_v<SrcT, double> &&
                              (std::is_same_v<DestT, int32> || std::is_same_v<DestT, uint32>))
                {
                    const float64x2_t minV = vdupq_n_f64(-2147483648.0);
                    const float64x2_t maxV = vdupq_n_f64(2147483647.0);
                    for (; i + 4 <= count; i += 4)
                    {
                        const float64x2_t d0 = vld1q_f64(source + i);
                        const float64x2_t d1 = vld1q_f64(source + i + 2);
                        const uint64x2_t ok0 = vandq_u64(vcgeq_f64(d0, minV), vcleq_f64(d0, maxV));
                        const uint64x2_t ok1 = vandq_u64(vcgeq_f64(d1, minV), vcleq_f64(d1, maxV));
                        if (TA_LIKELY(vminvq_u32(vreinterpretq_u32_u64(vandq_u64(ok0, ok1))) == 0xFFFFFFFFu))
                        {
                            const int32x4_t res = vuzp1q_s32(
                                vreinterpretq_s32_s64(vcvtq_s64_f64(d0)),
                                vreinterpretq_s32_s64(vcvtq_s64_f64(d1)));
                            if constexpr (std::is_same_v<DestT, int32>)
                            {
                                vst1q_s32(destination + i, res);
                            }
                            else
                            {
                                vst1q_u32(destination + i, vreinterpretq_u32_s32(res));
                            }
                        }
                        else
                        {
                            double lanes[4];
                            vst1q_f64(lanes, d0);
                            vst1q_f64(lanes + 2, d1);
                            for (uint32 k = 0; k < 4; ++k)
                            {
                                destination[i + k] = ConvertRawNumber<DestT>(lanes[k]);
                            }
                        }
                    }
                }
#endif
                for (; i < count; ++i)
                {
                    const SrcT v = source[i];
                    const double d = static_cast<double>(v);
                    if (TA_LIKELY(d >= -2147483648.0 && d <= 2147483647.0))
                    {
                        const int32 i32 = static_cast<int32>(d);
                        if constexpr (std::is_unsigned_v<DestT>)
                        {
                            destination[i] = static_cast<DestT>(static_cast<uint32>(i32));
                        }
                        else
                        {
                            destination[i] = static_cast<DestT>(i32);
                        }
                    }
                    else
                    {
                        destination[i] = ConvertRawNumber<DestT>(d);
                    }
                }
            }
            else
            {
                for (uint32 i = 0; i < count; i++)
                {
                    destination[i] = ConvertRawNumber<DestT>(LoadRawElement(source, i));
                }
            }
        }
#undef TA_LIKELY

        template <typename SrcT, bool integerSource>
        void StoreRawElementsClamped(uint8* destination, const SrcT* source, uint32 count)
        {
            if constexpr (integerSource)
            {
                for (uint32 i = 0; i < count; i++)
                {
                    destination[i] = ClampInteger(source[i]);
                }
            }
            else
            {
                for (uint32 i = 0; i < count; i++)
                {
                    destination[i] = ConvertToUInt8Clamped(LoadRawElement(source, i));
                }
            }
        }

        template <typename SrcT, bool integerSource>
        bool SetFromRawSource(TypedArrayBase* destination, uint32 offset, uint32 count, const SrcT* source)
        {
            byte* dest = destination->GetByteBuffer() + static_cast<size_t>(offset) * destination->GetBytesPerElement();
            switch (destination->GetTypeId())
            {
            case TypeIds_Int8Array:
                StoreRawElements<int8, SrcT, integerSource>(reinterpret_cast<int8*>(dest), source, count);
                break;
            case TypeIds_Uint8Array:
                StoreRawElements<uint8, SrcT, integerSource>(reinterpret_cast<uint8*>(dest), source, count);
                break;
            case TypeIds_Uint8ClampedArray:
                StoreRawElementsClamped<SrcT, integerSource>(reinterpret_cast<uint8*>(dest), source, count);
                break;
            case TypeIds_Int16Array:
                StoreRawElements<int16, SrcT, integerSource>(reinterpret_cast<int16*>(dest), source, count);
                break;
            case TypeIds_Uint16Array:
                StoreRawElements<uint16, SrcT, integerSource>(reinterpret_cast<uint16*>(dest), source, count);
                break;
            case TypeIds_Int32Array:
                StoreRawElements<int32, SrcT, integerSource>(reinterpret_cast<int32*>(dest), source, count);
                break;
            case TypeIds_Uint32Array:
                StoreRawElements<uint32, SrcT, integerSource>(reinterpret_cast<uint32*>(dest), source, count);
                break;
            case TypeIds_Float32Array:
                StoreRawElements<float, SrcT, integerSource>(reinterpret_cast<float*>(dest), source, count);
                break;
            case TypeIds_Float64Array:
                StoreRawElements<double, SrcT, integerSource>(reinterpret_cast<double*>(dest), source, count);
                break;
            case TypeIds_Float16Array:
                StoreRawElements<Float16Bits, SrcT, integerSource>(reinterpret_cast<Float16Bits*>(dest), source, count);
                break;
            default:
                // BigInt64Array / BigUint64Array: ToBigInt on a Number throws,
                // and the per-element path owns that throw.
                return false;
            }
            return true;
        }

        // TypedArrayBase::Set, typed-array source in another buffer: converts
        // the raw elements when both kinds are number kinds. Returns false for
        // any other pair (a BigInt source or destination), which stays on the
        // per-element path. The caller range-checked 'count' and offset.
        bool RawSetFromTypedArray(TypedArrayBase* destination, TypedArrayBase* source, uint32 offset, uint32 count)
        {
            const byte* src = source->GetByteBuffer();
            switch (source->GetTypeId())
            {
            case TypeIds_Int8Array:
                return SetFromRawSource<int8, true>(destination, offset, count, reinterpret_cast<const int8*>(src));
            case TypeIds_Uint8Array:
            case TypeIds_Uint8ClampedArray:
                return SetFromRawSource<uint8, true>(destination, offset, count, reinterpret_cast<const uint8*>(src));
            case TypeIds_Int16Array:
                return SetFromRawSource<int16, true>(destination, offset, count, reinterpret_cast<const int16*>(src));
            case TypeIds_Uint16Array:
                return SetFromRawSource<uint16, true>(destination, offset, count, reinterpret_cast<const uint16*>(src));
            case TypeIds_Int32Array:
                return SetFromRawSource<int32, true>(destination, offset, count, reinterpret_cast<const int32*>(src));
            case TypeIds_Uint32Array:
                return SetFromRawSource<uint32, true>(destination, offset, count, reinterpret_cast<const uint32*>(src));
            case TypeIds_Float32Array:
                return SetFromRawSource<float, false>(destination, offset, count, reinterpret_cast<const float*>(src));
            case TypeIds_Float64Array:
                return SetFromRawSource<double, false>(destination, offset, count, reinterpret_cast<const double*>(src));
            case TypeIds_Float16Array:
                return SetFromRawSource<Float16Bits, false>(destination, offset, count, reinterpret_cast<const Float16Bits*>(src));
            default:
                return false;
            }
        }

        // ---- %TypedArray%.prototype.set and the typed array constructor with a JavascriptArray
        // source. The specification reads each element with Get(src, k) and stores it with
        // Set(target, offset + k, kValue).
        //
        // The copy walks the array's segments. An own element is in hand, so a number is
        // stored directly without boxing and a primitive (undefined, null, a string, a boolean)
        // goes to DirectSetItem, whose conversion runs no user code. A hole, an accessor or an
        // object needs the generic element path, the unchanged Get + DirectSetItem. That path
        // may run user code (a prototype getter, ToNumber on an object), which can change the
        // source's shape, the target's length or detach the target; but only when it finds
        // something. When the generic read finds nothing (a hole with an empty prototype chain)
        // no user code ran, the segment walk simply goes on. When it finds something, kind,
        // limits, buffer and segment are all read again before the next own element is used.
        //
        // A store into a detached or out-of-range typed array is silently dropped
        // (IntegerIndexedElementSet), as the generic path already does.

        template <typename DestT> inline DestT ConvertNumberToElement(double value);
        template <> inline int8 ConvertNumberToElement<int8>(double value) { return ConvertToInt8(value); }
        template <> inline uint8 ConvertNumberToElement<uint8>(double value) { return ConvertToUInt8(value); }
        template <> inline int16 ConvertNumberToElement<int16>(double value) { return ConvertToInt16(value); }
        template <> inline uint16 ConvertNumberToElement<uint16>(double value) { return ConvertToUInt16(value); }
        template <> inline int32 ConvertNumberToElement<int32>(double value) { return ConvertToInt32(value); }
        template <> inline uint32 ConvertNumberToElement<uint32>(double value) { return ConvertToUInt32(value); }
        template <> inline float ConvertNumberToElement<float>(double value) { return ConvertToFloat32(value); }
        template <> inline double ConvertNumberToElement<double>(double value) { return ConvertToFloat64(value); }
        template <> inline Float16Bits ConvertNumberToElement<Float16Bits>(double value) { return ConvertToFloat16(value); }

        // The element conversions DirectSetItem applies to a Number, written to the typed
        // array's raw buffer: an exact integer with fromInteger true, a double otherwise. The
        // caller made sure the index is within the live length and that the buffer is attached,
        // and reads the buffer pointer again after anything that may run user code. BigInt
        // destinations never take these paths (a number is not a BigInt).
        template <bool fromInteger, typename NumberT>
        void StoreNumberElement(TypedArrayBase* typedArray, byte* buffer, uint32 index, NumberT value)
        {
            switch (typedArray->GetTypeId())
            {
            case TypeIds_Int8Array:
                reinterpret_cast<int8*>(buffer)[index] = fromInteger ? FromInteger<int8>(value) : ConvertNumberToElement<int8>(value);
                break;
            case TypeIds_Uint8Array:
                reinterpret_cast<uint8*>(buffer)[index] = fromInteger ? FromInteger<uint8>(value) : ConvertNumberToElement<uint8>(value);
                break;
            case TypeIds_Uint8ClampedArray:
                reinterpret_cast<uint8*>(buffer)[index] = fromInteger ? ClampInteger(value) : ConvertToUInt8Clamped(value);
                break;
            case TypeIds_Int16Array:
                reinterpret_cast<int16*>(buffer)[index] = fromInteger ? FromInteger<int16>(value) : ConvertNumberToElement<int16>(value);
                break;
            case TypeIds_Uint16Array:
                reinterpret_cast<uint16*>(buffer)[index] = fromInteger ? FromInteger<uint16>(value) : ConvertNumberToElement<uint16>(value);
                break;
            case TypeIds_Int32Array:
                reinterpret_cast<int32*>(buffer)[index] = fromInteger ? FromInteger<int32>(value) : ConvertNumberToElement<int32>(value);
                break;
            case TypeIds_Uint32Array:
                reinterpret_cast<uint32*>(buffer)[index] = fromInteger ? FromInteger<uint32>(value) : ConvertNumberToElement<uint32>(value);
                break;
            case TypeIds_Float32Array:
                reinterpret_cast<float*>(buffer)[index] = fromInteger ? FromInteger<float>(value) : ConvertNumberToElement<float>(value);
                break;
            case TypeIds_Float64Array:
                reinterpret_cast<double*>(buffer)[index] = fromInteger ? FromInteger<double>(value) : ConvertNumberToElement<double>(value);
                break;
            case TypeIds_Float16Array:
                reinterpret_cast<Float16Bits*>(buffer)[index] = fromInteger ? FromInteger<Float16Bits>(value) : ConvertNumberToElement<Float16Bits>(value);
                break;
            default:
                Assert(false);
                break;
            }
        }

        // Element kind of a JavascriptArray's segments.
        enum class SourceKind { Var, Int32, Float64 };

        SourceKind GetSourceKind(JavascriptArray* array)
        {
            if (VarIs<JavascriptNativeFloatArray>(array))
            {
                return SourceKind::Float64;
            }
            if (VarIs<JavascriptNativeIntArray>(array))
            {
                return SourceKind::Int32;
            }
            return SourceKind::Var;
        }

        // DirectSetItem converts these without running user code.
        inline bool IsPrimitiveNonNumber(Var value, Var undefinedValue, Var nullValue, Var trueValue, Var falseValue)
        {
            return value == undefinedValue || value == nullValue || value == trueValue || value == falseValue || VarIs<JavascriptString>(value);
        }

        template <bool noDetachCheck>
        void CopyFromJavascriptArray(TypedArrayBase* target, JavascriptArray* source, uint32 sourceLength, uint32 offset, ScriptContext* scriptContext)
        {
            JavascriptLibrary* library = scriptContext->GetLibrary();
            Var const undefinedValue = library->GetUndefined();

            // The generic element path, unchanged: Get, then the store (undefined for a hole).
            // Returns true when the read found something, which is the only case in which user
            // code may have run.
            auto genericElement = [&](uint32 index) -> bool
            {
                Var itemValue;
                const bool found = JavascriptOperators::GetItem(source, index, &itemValue, scriptContext);
                if (!found)
                {
                    itemValue = undefinedValue;
                }
                if constexpr (noDetachCheck)
                {
                    target->DirectSetItemNoDetachCheck(offset + index, itemValue);
                }
                else
                {
                    target->DirectSetItem(offset + index, itemValue);
                }
                return found;
            };

            uint32 i = 0;
            bool refresh = true;
            SourceKind kind = SourceKind::Var;
            uint32 sourceLimit = 0;     // elements of the source below its live length
            uint32 inRange = 0;         // target elements [0, inRange) are within its live length
            byte* buffer = nullptr;
            SparseArraySegmentBase* segment = nullptr;
            while (i < sourceLength)
            {
                if (refresh)
                {
                    // User code may have run: nothing cached about the source or the target holds.
                    kind = GetSourceKind(source);
                    sourceLimit = min(sourceLength, source->GetLength());
                    inRange = 0;
                    buffer = nullptr;
                    if (!target->IsDetachedBuffer())
                    {
                        const uint32 liveLength = target->GetLength();
                        if (liveLength > offset)
                        {
                            inRange = min(sourceLength, liveLength - offset);
                            buffer = target->GetByteBuffer();
                        }
                    }
                    segment = source->FindSegmentOfIndex(i);
                    refresh = false;
                }

                // Move past segments that end before i (the walk itself runs no user code).
                while (segment != nullptr && segment->left + segment->length <= i)
                {
                    segment = segment->next;
                }

                if (segment == nullptr || segment->left > i || i >= sourceLimit)
                {
                    // A hole: in a gap before the next segment, past the last one, or past the
                    // source's live length. The rest of this run of holes is all holes too, and
                    // while the generic read keeps finding nothing no user code runs, so the run
                    // is finished with the same loop the copy had before.
                    const uint32 holeEnd = (segment != nullptr && segment->left > i) ? min(segment->left, sourceLength) : sourceLength;
                    const uint32 holeStart = i;
                    for (; i < holeEnd; i++)
                    {
                        if (genericElement(i))
                        {
                            i++;
                            break;
                        }
                    }
                    if (i > holeStart)
                    {
                        // A Proxy prototype trap getter can execute user JS and still return false
                        // from GetItem, so refresh cached source/target state before resuming fast copies.
                        refresh = true;
                    }
                    continue;
                }

                const uint32 segmentEnd = min(segment->left + segment->length, sourceLimit);
                // A fast store relies on the target state read at the last refresh. User code can
                // only run in the generic path, which re-reads everything when it finds something.
                // A missed refresh would store into a detached or out-of-range target, which no
                // view can observe, so the invariant is checked in debug builds for every element
                // of a stretch: a store needs an index within the live length (zero once detached).
                // inRange is 0 exactly when no buffer was read, so it alone decides every store.
                for (uint32 k = i - segment->left; i < segmentEnd; k++, i++)
                {
                    Assert(i >= inRange || offset + i < target->GetLength());
                    switch (kind)
                    {
                    case SourceKind::Float64:
                    {
                        typedef SparseArraySegment<double> Segment;
                        const double element = Segment::From(segment)->elements[k];
                        if (!Segment::IsMissingItem(&Segment::From(segment)->elements[k]))
                        {
                            if (i < inRange)
                            {
                                StoreNumberElement<false, double>(target, buffer, offset + i, element);
                            }
                            continue;
                        }
                        break;
                    }
                    case SourceKind::Int32:
                    {
                        typedef SparseArraySegment<int32> Segment;
                        const int32 element = Segment::From(segment)->elements[k];
                        if (!Segment::IsMissingItem(&Segment::From(segment)->elements[k]))
                        {
                            if (i < inRange)
                            {
                                StoreNumberElement<true, int64>(target, buffer, offset + i, element);
                            }
                            continue;
                        }
                        break;
                    }
                    default:
                    {
                        // The missing-item sentinel must be recognised before any value test:
                        // it is not a valid Var and does not pass for what it resembles.
                        if (SparseArraySegment<Var>::IsMissingItem(&SparseArraySegment<Var>::From(segment)->elements[k]))
                        {
                            break; // a hole inside the segment: the generic read below
                        }
                        const Var element = SparseArraySegment<Var>::From(segment)->elements[k];
                        if (TaggedInt::Is(element))
                        {
                            if (i < inRange)
                            {
                                StoreNumberElement<true, int64>(target, buffer, offset + i, TaggedInt::ToInt32(element));
                            }
                            continue;
                        }
                        if (JavascriptNumber::Is_NoTaggedIntCheck(element))
                        {
                            if (i < inRange)
                            {
                                StoreNumberElement<false, double>(target, buffer, offset + i, JavascriptNumber::GetValue(element));
                            }
                            continue;
                        }
                        if (IsPrimitiveNonNumber(element, undefinedValue, library->GetNull(), library->GetTrue(), library->GetFalse()))
                        {
                            if (i < inRange)
                            {
                                // No user code: the store's conversion is ToNumber of a primitive.
                                if constexpr (noDetachCheck)
                                {
                                    target->DirectSetItemNoDetachCheck(offset + i, element);
                                }
                                else
                                {
                                    target->DirectSetItem(offset + i, element);
                                }
                            }
                            continue;
                        }
                        break;
                    }
                    }

                    // Not stored from the segment: a hole inside the segment, an accessor, an
                    // object or a symbol. Unconditionally refresh because a Proxy handler
                    // property trap can mutate source/target even when GetItem returns false.
                    genericElement(i);
                    refresh = true;
                    i++;
                    break;
                }
            }
        }

        // Snapshot source[start..len) into a temporary guest-arena list, resolving holes
        // to undefined. Called only when an object element is about to run ToNumber/ToBigInt
        // user code so later source mutations cannot affect remaining elements.
        JsUtil::List<Var, ArenaAllocator>* SnapshotArrayTail(JavascriptArray* source, uint32 start, uint32 len, ArenaAllocator* alloc, ScriptContext* scriptContext)
        {
            JsUtil::List<Var, ArenaAllocator>* list = JsUtil::List<Var, ArenaAllocator>::New(alloc);
            Var const undefinedValue = scriptContext->GetLibrary()->GetUndefined();
            const SourceKind kind = GetSourceKind(source);
            const uint32 liveLen = min(len, source->GetLength());
            SparseArraySegmentBase* seg = source->FindSegmentOfIndex(start);
            uint32 i = start;
            while (i < liveLen)
            {
                while (seg != nullptr && static_cast<uint64>(seg->left) + seg->length <= i)
                {
                    seg = seg->next;
                }
                if (seg == nullptr || seg->left > i)
                {
                    const uint32 gapEnd = (seg != nullptr && seg->left > i) ? min(seg->left, liveLen) : liveLen;
                    for (; i < gapEnd; i++)
                    {
                        list->Add(undefinedValue);
                    }
                    continue;
                }
                const uint32 segEnd = static_cast<uint32>(min<uint64>(static_cast<uint64>(seg->left) + seg->length, liveLen));
                for (uint32 k = i - seg->left; i < segEnd; k++, i++)
                {
                    if (kind == SourceKind::Int32)
                    {
                        const int32 el = SparseArraySegment<int32>::From(seg)->elements[k];
                        list->Add(SparseArraySegment<int32>::IsMissingItem(&el) ? undefinedValue : JavascriptNumber::ToVar(el, scriptContext));
                    }
                    else if (kind == SourceKind::Float64)
                    {
                        const Field(double)* elements = SparseArraySegment<double>::From(seg)->elements;
                        list->Add(SparseArraySegment<double>::IsMissingItem(&elements[k]) ? undefinedValue : JavascriptNumber::ToVarWithCheck(elements[k], scriptContext));
                    }
                    else
                    {
                        const Field(Var)* elements = SparseArraySegment<Var>::From(seg)->elements;
                        const Var el = elements[k];
                        list->Add(SparseArraySegment<Var>::IsMissingItem(&elements[k]) ? undefinedValue : el);
                    }
                }
            }
            for (; i < len; i++)
            {
                list->Add(undefinedValue);
            }
            return list;
        }

        // Direct copy from a non-ES5 JavascriptArray for TypedArray.from when
        // target was created by a built-in TypedArray constructor, no mapping
        // function is present, and prototype chain has no indexed properties
        // when holes exist.
        void FromJavascriptArrayDirect(TypedArrayBase* target, JavascriptArray* source, uint32 len, ScriptContext* scriptContext)
        {
            if (len == 0)
            {
                return;
            }

            const bool isDense = (source->GetHead()->next == nullptr &&
                source->GetHead()->left == 0 &&
                source->GetHead()->length == len &&
                source->HasNoMissingValues());
            const SourceKind kind = GetSourceKind(source);

            if (isDense && !target->IsBigIntElementType())
            {
                if (kind == SourceKind::Int32)
                {
                    if (SetFromRawSource<int32, true>(target, 0, len, reinterpret_cast<const int32*>(SparseArraySegment<int32>::From(source->GetHead())->elements)))
                    {
                        return;
                    }
                }
                else if (kind == SourceKind::Float64)
                {
                    if (SetFromRawSource<double, false>(target, 0, len, reinterpret_cast<const double*>(SparseArraySegment<double>::From(source->GetHead())->elements)))
                    {
                        return;
                    }
                }
            }

            JavascriptLibrary* library = scriptContext->GetLibrary();
            Var const undefinedValue = library->GetUndefined();
            Var const nullValue = library->GetNull();
            Var const trueValue = library->GetTrue();
            Var const falseValue = library->GetFalse();
            const TypeId targetType = target->GetTypeId();
            const bool isFloatTarget = (targetType == TypeIds_Float32Array || targetType == TypeIds_Float64Array || targetType == TypeIds_Float16Array);
            const bool isBigIntTarget = target->IsBigIntElementType();
            byte* const buffer = target->GetByteBuffer();

            auto fillHoleRange = [&](uint32 fromIdx, uint32 toIdx)
            {
                if (isBigIntTarget && fromIdx < toIdx)
                {
                    // ToBigInt(undefined) throws TypeError.
                    target->DirectSetItemNoDetachCheck(fromIdx, undefinedValue);
                }
                if (isFloatTarget)
                {
                    for (uint32 j = fromIdx; j < toIdx; j++)
                    {
                        StoreNumberElement<false, double>(target, buffer, j, JavascriptNumber::NaN);
                    }
                }
            };

            uint32 expectedNext = 0;
            for (SparseArraySegmentBase* seg = source->GetHead(); seg != nullptr && seg->left < len; seg = seg->next)
            {
                if (seg->left > expectedNext)
                {
                    fillHoleRange(expectedNext, seg->left);
                }

                const uint32 startIdx = max(expectedNext, seg->left);
                const uint32 endIdx = static_cast<uint32>(min<uint64>(len, static_cast<uint64>(seg->left) + seg->length));
                for (uint32 idx = startIdx, k = startIdx - seg->left; idx < endIdx; idx++, k++)
                {
                    if (kind == SourceKind::Int32)
                    {
                        const int32 el = SparseArraySegment<int32>::From(seg)->elements[k];
                        if (SparseArraySegment<int32>::IsMissingItem(&el))
                        {
                            fillHoleRange(idx, idx + 1);
                        }
                        else if (isBigIntTarget)
                        {
                            target->DirectSetItemNoDetachCheck(idx, JavascriptNumber::ToVar(el, scriptContext));
                        }
                        else
                        {
                            StoreNumberElement<true, int64>(target, buffer, idx, el);
                        }
                    }
                    else if (kind == SourceKind::Float64)
                    {
                        const Field(double)* elements = SparseArraySegment<double>::From(seg)->elements;
                        if (SparseArraySegment<double>::IsMissingItem(&elements[k]))
                        {
                            fillHoleRange(idx, idx + 1);
                        }
                        else if (isBigIntTarget)
                        {
                            target->DirectSetItemNoDetachCheck(idx, JavascriptNumber::ToVarWithCheck(elements[k], scriptContext));
                        }
                        else
                        {
                            StoreNumberElement<false, double>(target, buffer, idx, elements[k]);
                        }
                    }
                    else
                    {
                        const Field(Var)* elements = SparseArraySegment<Var>::From(seg)->elements;
                        if (SparseArraySegment<Var>::IsMissingItem(&elements[k]))
                        {
                            fillHoleRange(idx, idx + 1);
                            continue;
                        }

                        const Var el = elements[k];
                        if (!isBigIntTarget)
                        {
                            if (TaggedInt::Is(el))
                            {
                                StoreNumberElement<true, int64>(target, buffer, idx, TaggedInt::ToInt32(el));
                                continue;
                            }
                            if (JavascriptNumber::Is_NoTaggedIntCheck(el))
                            {
                                StoreNumberElement<false, double>(target, buffer, idx, JavascriptNumber::GetValue(el));
                                continue;
                            }
                            if (IsPrimitiveNonNumber(el, undefinedValue, nullValue, trueValue, falseValue))
                            {
                                target->DirectSetItemNoDetachCheck(idx, el);
                                continue;
                            }
                        }

                        if (!JavascriptOperators::IsObject(el))
                        {
                            // Symbol, BigInt, String, null, undefined, boolean: no user code runs.
                            target->DirectSetItemNoDetachCheck(idx, el);
                            continue;
                        }

                        // Object coercion (valueOf/toString/Symbol.toPrimitive) may mutate source.
                        // Snapshot remaining elements first to match IteratorToList semantics.
                        DECLARE_TEMP_GUEST_ALLOCATOR(tempAlloc);
                        ACQUIRE_TEMP_GUEST_ALLOCATOR(tempAlloc, scriptContext, _u("Runtime"));
                        TryFinally([&]()
                        {
                            JsUtil::List<Var, ArenaAllocator>* tail =
                                (idx + 1 < len) ? SnapshotArrayTail(source, idx + 1, len, tempAlloc, scriptContext) : nullptr;
                            target->DirectSetItemNoDetachCheck(idx, el);
                            if (tail != nullptr)
                            {
                                const uint32 tailCount = static_cast<uint32>(tail->Count());
                                for (uint32 t = 0; t < tailCount; t++)
                                {
                                    target->DirectSetItemNoDetachCheck(idx + 1 + t, tail->Item(t));
                                }
                            }
                        },
                        [&](bool /*hasException*/)
                        {
                            RELEASE_TEMP_GUEST_ALLOCATOR(tempAlloc, scriptContext);
                        });
                        return;
                    }
                }
                expectedNext = endIdx;
            }

            if (expectedNext < len)
            {
                fillHoleRange(expectedNext, len);
            }
        }

    }

    void TypedArrayBase::Set(TypedArrayBase* source, uint32 offset)
    {
        uint32 sourceLength = source->GetLength();
        uint32 totalLength;

        if (UInt32Math::Add(offset, sourceLength, &totalLength) ||
            (totalLength > GetLength()))
        {
            JavascriptError::ThrowRangeError(
                GetScriptContext(), JSERR_InvalidTypedArrayLength);
        }

        if (source->IsDetachedBuffer())
        {
            JavascriptError::ThrowTypeError(GetScriptContext(), JSERR_DetachedTypedArray);
        }

        // memmove buffer if views have same bit representation.
        // types of the same size are compatible, with the following exceptions:
        // - we cannot memmove between float and int arrays, due to different bit pattern
        // - we cannot memmove to a uint8 clamped array from an int8 array, due to negatives rounding to 0
        if (GetTypeId() == source->GetTypeId() ||
            (GetBytesPerElement() == source->GetBytesPerElement()
             && !((VarIs<Uint8ClampedArray>(this) || VarIs<Uint8ClampedVirtualArray>(this)) && (VarIs<Int8Array>(source) || VarIs<Int8VirtualArray>(source)))
             && !VarIs<Float32Array>(this) && !VarIs<Float32Array>(source)
             && !VarIs<Float32VirtualArray>(this) && !VarIs<Float32VirtualArray>(source)
             && !VarIs<Float64Array>(this) && !VarIs<Float64Array>(source)
             && !VarIs<Float64VirtualArray>(this) && !VarIs<Float64VirtualArray>(source)
             && !VarIs<Float16Array>(this) && !VarIs<Float16Array>(source)))
        {
            const size_t offsetInBytes = offset * BYTES_PER_ELEMENT;
            memmove_s(buffer + offsetInBytes,
                      GetByteLength() - offsetInBytes,
                      source->GetByteBuffer(),
                      source->GetByteLength());
        }
        else
        {
            const byte* srcBuf = source->GetArrayBuffer()->GetBuffer();
            const byte* dstBuf = GetArrayBuffer()->GetBuffer();
            if (source->GetArrayBuffer() != GetArrayBuffer() && (srcBuf == nullptr || srcBuf != dstBuf))
            {
                if (!RawSetFromTypedArray(this, source, offset, sourceLength))
                {
                    for (uint32 i = 0; i < sourceLength; i++)
                    {
                        DirectSetItemNoDetachCheck(offset + i, source->DirectGetItemNoDetachCheck(i));
                    }
                }
            }
            else
            {
                // We can have the source and destination coming from the same buffer. element size, start offset, and
                // length for source and dest typed array can be different. Use a separate tmp buffer to copy the elements.
                Js::JavascriptArray* tmpArray = GetScriptContext()->GetLibrary()->CreateArray(sourceLength);
                for (uint32 i = 0; i < sourceLength; i++)
                {
                    tmpArray->SetItem(i, source->DirectGetItem(i), PropertyOperation_None);
                }
                for (uint32 i = 0; i < sourceLength; i++)
                {
                    DirectSetItem(offset + i, tmpArray->DirectGetItem(i));
                }
            }
            if (source->IsDetachedBuffer() || this->IsDetachedBuffer())
            {
                Throw::FatalInternalError();
            }
        }
    }

    uint32 TypedArrayBase::GetSourceLength(RecyclableObject* arraySource, uint32 targetLength, uint32 offset)
    {
        ScriptContext* scriptContext = GetScriptContext();
        int64 sourceLength64 = JavascriptConversion::ToLength(
            JavascriptOperators::OP_GetProperty(arraySource, PropertyIds::length, scriptContext),
            scriptContext);
        if (sourceLength64 < 0 ||
            static_cast<uint64>(sourceLength64) > static_cast<uint64>(targetLength) ||
            static_cast<uint64>(offset) > static_cast<uint64>(targetLength) - static_cast<uint64>(sourceLength64))
        {
            JavascriptError::ThrowRangeError(
                scriptContext, JSERR_InvalidTypedArrayLength);
        }
        return static_cast<uint32>(sourceLength64);
    }

    void TypedArrayBase::SetObjectNoDetachCheck(RecyclableObject* source, uint32 targetLength, uint32 offset)
    {
        SetObjectNoDetachCheck(source, targetLength, offset, GetSourceLength(source, targetLength, offset));
    }

    void TypedArrayBase::SetObjectNoDetachCheck(RecyclableObject* source, uint32 targetLength, uint32 offset, uint32 sourceLength)
    {
        ScriptContext* scriptContext = GetScriptContext();
        Assert(!this->IsDetachedBuffer());
        Assert(offset <= targetLength && sourceLength <= targetLength - offset);

        JavascriptArray* arraySource = JavascriptOperators::TryFromVar<JavascriptArray>(source);
        if (arraySource != nullptr && GetTypeId() >= TypeIds_Int8Array && GetTypeId() <= TypeIds_Float16Array)
        {
            CopyFromJavascriptArray<true>(this, arraySource, sourceLength, offset, scriptContext);
        }
        else
        {
            Var itemValue;
            Var undefinedValue = scriptContext->GetLibrary()->GetUndefined();
            for (uint32 i = 0; i < sourceLength; i++)
            {
                if (!JavascriptOperators::GetItem(source, i, &itemValue, scriptContext))
                {
                    itemValue = undefinedValue;
                }
                DirectSetItemNoDetachCheck(offset + i, itemValue);
            }
        }

        if (this->IsDetachedBuffer())
        {
            // We cannot be detached when we are creating the typed array itself. Terminate if that happens.
            Throw::FatalInternalError();
        }
    }

    // Getting length from the source object can detach the typedarray, and thus set it's length as 0,
    // this is observable because RangeError will be thrown instead of a TypeError further down the line
    void TypedArrayBase::SetObject(RecyclableObject* source, uint32 targetLength, uint32 offset)
    {
        ScriptContext* scriptContext = GetScriptContext();
        uint32 sourceLength = GetSourceLength(source, targetLength, offset);

        JavascriptArray* arraySource = JavascriptOperators::TryFromVar<JavascriptArray>(source);
        if (arraySource != nullptr && GetTypeId() >= TypeIds_Int8Array && GetTypeId() <= TypeIds_Float16Array)
        {
            CopyFromJavascriptArray<false>(this, arraySource, sourceLength, offset, scriptContext);
        }
        else
        {
            Var itemValue;
            Var undefinedValue = scriptContext->GetLibrary()->GetUndefined();
            for (uint32 i = 0; i < sourceLength; i ++)
            {
                if (!JavascriptOperators::GetItem(source, i, &itemValue, scriptContext))
                {
                    itemValue = undefinedValue;
                }
                DirectSetItem(offset + i, itemValue);
            }
        }
    }

    HRESULT TypedArrayBase::GetBuffer(Var instance, ArrayBuffer** outBuffer, uint32* outOffset, uint32* outLength)
    {
        HRESULT hr = NOERROR;
        if (Js::VarIs<Js::TypedArrayBase>(instance))
        {
            Js::TypedArrayBase* typedArrayBase = Js::VarTo<Js::TypedArrayBase>(instance);
            *outBuffer = typedArrayBase->GetArrayBuffer()->GetAsArrayBuffer();
            *outOffset = typedArrayBase->GetByteOffset();
            *outLength = typedArrayBase->GetByteLength();
        }
        else if (Js::VarIs<Js::ArrayBuffer>(instance))
        {
            Js::ArrayBuffer* buffer = Js::VarTo<Js::ArrayBuffer>(instance);
            *outBuffer = buffer;
            *outOffset = 0;
            *outLength = buffer->GetByteLength();
        }
        else if (Js::VarIs<Js::DataView>(instance))
        {
            Js::DataView* dView = Js::VarTo<Js::DataView>(instance);
            *outBuffer = dView->GetArrayBuffer()->GetAsArrayBuffer();
            *outOffset = dView->GetByteOffset();
            *outLength = dView->GetLength();
        }
        else
        {
            hr = E_INVALIDARG;
        }
        return hr;

    }

    void TypedArrayBase::ClearLengthAndBufferOnDetach()
    {
        AssertMsg(IsDetachedBuffer(), "Array buffer should be detached if we're calling this method");

        this->length = 0;
#if INT32VAR
        this->buffer = (BYTE*)TaggedInt::ToVarUnchecked(0);
#else
        this->buffer = nullptr;
#endif
    }

    Var TypedArrayBase::EntryGetterBuffer(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));

        if (args.Info.Count == 0 || !VarIs<TypedArrayBase>(args[0]))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_This_NeedTypedArray);
        }

        TypedArrayBase* typedArray = UnsafeVarTo<TypedArrayBase>(args[0]);
        ArrayBufferBase* arrayBuffer = typedArray->GetArrayBuffer();

        if (arrayBuffer == nullptr)
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_NeedArrayBufferObject);
        }

        return arrayBuffer;
    }

    Var TypedArrayBase::EntryGetterByteLength(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));

        if (args.Info.Count == 0 || !VarIs<TypedArrayBase>(args[0]))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_This_NeedTypedArray);
        }

        TypedArrayBase* typedArray = UnsafeVarTo<TypedArrayBase>(args[0]);
        ArrayBufferBase* arrayBuffer = typedArray->GetArrayBuffer();

        if (arrayBuffer == nullptr)
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_NeedArrayBufferObject);
        }
        else if (arrayBuffer->IsDetached())
        {
            return TaggedInt::ToVarUnchecked(0);
        }

        return JavascriptNumber::ToVar(typedArray->GetByteLength(), scriptContext);
    }

    Var TypedArrayBase::EntryGetterByteOffset(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));

        if (args.Info.Count == 0 || !VarIs<TypedArrayBase>(args[0]))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_This_NeedTypedArray);
        }

        TypedArrayBase* typedArray = UnsafeVarTo<TypedArrayBase>(args[0]);
        ArrayBufferBase* arrayBuffer = typedArray->GetArrayBuffer();

        if (arrayBuffer == nullptr)
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_NeedArrayBufferObject);
        }
        else if (arrayBuffer->IsDetached())
        {
            return TaggedInt::ToVarUnchecked(0);
        }

        return JavascriptNumber::ToVar(typedArray->GetEffectiveByteOffset(), scriptContext);
    }

    Var TypedArrayBase::EntryGetterLength(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));

        if (args.Info.Count == 0 || !VarIs<TypedArrayBase>(args[0]))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_This_NeedTypedArray);
        }

        TypedArrayBase* typedArray = UnsafeVarTo<TypedArrayBase>(args[0]);
        ArrayBufferBase* arrayBuffer = typedArray->GetArrayBuffer();

        if (arrayBuffer == nullptr)
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_NeedArrayBufferObject);
        }
        else if (arrayBuffer->IsDetached())
        {
            return TaggedInt::ToVarUnchecked(0);
        }

        return JavascriptNumber::ToVar(typedArray->GetLength(), scriptContext);
    }

    Var TypedArrayBase::EntryGetterSymbolSpecies(RecyclableObject* function, CallInfo callInfo, ...)
    {
        ARGUMENTS(args, callInfo);

        Assert(args.Info.Count > 0);

        return args[0];
    }

    // ES2017 22.2.3.32 get %TypedArray%.prototype[@@toStringTag]
    Var TypedArrayBase::EntryGetterSymbolToStringTag(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));

        // 1. Let O be the this value.
        // 2. If Type(O) is not Object, return undefined.
        // 3. If O does not have a[[TypedArrayName]] internal slot, return undefined.
        if (args.Info.Count == 0 || !VarIs<TypedArrayBase>(args[0]))
        {
            if (scriptContext->GetConfig()->IsES6ToStringTagEnabled())
            {
                return scriptContext->GetLibrary()->GetUndefined();
            }
            else
            {
                JavascriptError::ThrowTypeError(scriptContext, JSERR_This_NeedTypedArray);
            }
        }

        // 4. Let name be O.[[TypedArrayName]].
        // 5. Assert: name is a String value.
        // 6. Return name.
        Var name;
        switch (JavascriptOperators::GetTypeId(args[0]))
        {
        case TypeIds_Int8Array:
            name = scriptContext->GetPropertyString(PropertyIds::Int8Array);
            break;

        case TypeIds_Uint8Array:
            name = scriptContext->GetPropertyString(PropertyIds::Uint8Array);
            break;

        case TypeIds_Uint8ClampedArray:
            name = scriptContext->GetPropertyString(PropertyIds::Uint8ClampedArray);
            break;

        case TypeIds_Int16Array:
            name = scriptContext->GetPropertyString(PropertyIds::Int16Array);
            break;

        case TypeIds_Uint16Array:
            name = scriptContext->GetPropertyString(PropertyIds::Uint16Array);
            break;

        case TypeIds_Int32Array:
            name = scriptContext->GetPropertyString(PropertyIds::Int32Array);
            break;

        case TypeIds_Uint32Array:
            name = scriptContext->GetPropertyString(PropertyIds::Uint32Array);
            break;

        case TypeIds_Float32Array:
            name = scriptContext->GetPropertyString(PropertyIds::Float32Array);
            break;

        case TypeIds_Float64Array:
            name = scriptContext->GetPropertyString(PropertyIds::Float64Array);
            break;

        case TypeIds_Float16Array:
            name = scriptContext->GetLibrary()->CreateStringFromCppLiteral(_u("Float16Array"));
            break;

        case TypeIds_Int64Array:
            name = scriptContext->GetLibrary()->CreateStringFromCppLiteral(_u("BigInt64Array"));
            break;

        case TypeIds_Uint64Array:
            name = scriptContext->GetLibrary()->CreateStringFromCppLiteral(_u("BigUint64Array"));
            break;

        default:
            name = scriptContext->GetLibrary()->GetUndefinedDisplayString();
            break;
        }

        return name;
    }

    Var TypedArrayBase::EntrySet(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));

        if (args.Info.Count == 0 || !VarIs<TypedArrayBase>(args[0]))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_This_NeedTypedArray);
        }

        return CommonSet(args);
    }

    template <typename TypeName, bool clamped, bool virtualAllocated>
    Var TypedArray<TypeName, clamped, virtualAllocated>::EntrySet(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));

        // This method is only called in pre-ES6 compat modes. In those modes, we need to throw an error
        // if the this argument is not the same type as our TypedArray template instance.
        if (args.Info.Count == 0 || !VarIs<TypedArray>(args[0]))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_This_NeedTypedArray);
        }

        return CommonSet(args);
    }

    Var TypedArrayBase::CommonSet(Arguments& args)
    {
        TypedArrayBase* typedArrayBase = VarTo<TypedArrayBase>(args[0]);
        ScriptContext* scriptContext = typedArrayBase->GetScriptContext();
        uint32 offset = 0;
        if (args.Info.Count < 2)
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_TypedArray_NeedSource);
        }

        // set step 5: verify the target is mutable before reading offset or
        // any source element.
        if (IsImmutableBuffer(typedArrayBase->GetArrayBuffer()))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_NeedArrayBufferObject);
        }

        if (args.Info.Count > 2)
        {
            offset = ArrayBuffer::ToIndex(args[2], JSERR_InvalidTypedArrayLength, scriptContext, ArrayBuffer::MaxArrayBufferLength, false);
        }

        // Out-of-bounds views behave like detached views for set: reject them
        // before reading the source (a proxy source must not observe a get).
        if (typedArrayBase->IsDetachedBuffer() || typedArrayBase->IsOutOfBounds())
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_DetachedTypedArray, _u("[TypedArray].prototype.set"));
        }

        TypedArrayBase* typedArraySource = JavascriptOperators::TryFromVar<Js::TypedArrayBase>(args[1]);
        if (typedArraySource)
        {
            if (typedArraySource->IsDetachedBuffer() || typedArraySource->IsOutOfBounds())
            {
                JavascriptError::ThrowTypeError(scriptContext, JSERR_DetachedTypedArray, _u("[TypedArray].prototype.set"));
            }
            typedArrayBase->Set(typedArraySource, (uint32)offset);
        }
        else
        {
            RecyclableObject* sourceArray;
#if ENABLE_COPYONACCESS_ARRAY
            JavascriptLibrary::CheckAndConvertCopyOnAccessNativeIntArray<Var>(args[1]);
#endif
            if (!JavascriptConversion::ToObject(args[1], scriptContext, &sourceArray))
            {
                JavascriptError::ThrowTypeError(scriptContext, JSERR_TypedArray_NeedSource);
            }
            typedArrayBase->SetObject(sourceArray, typedArrayBase->GetLength(), (uint32)offset);
        }
        return scriptContext->GetLibrary()->GetUndefined();
    }

    Var TypedArrayBase::EntrySubarray(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));
        CHAKRATEL_LANGSTATS_INC_BUILTINCOUNT(TypedArray_Prototype_subarray);

        if (args.Info.Count == 0 || !VarIs<TypedArrayBase>(args[0]))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_This_NeedTypedArray);
        }

        return CommonSubarray(args);
    }

    uint32 TypedArrayBase::GetFromIndex(Var arg, uint32 length, ScriptContext *scriptContext)
    {
        uint32 index = JavascriptArray::GetFromIndex(arg, length, scriptContext);
        Assert(index <= length);
        return index;
    }

    Var TypedArrayBase::CommonSubarray(Arguments& args)
    {
        TypedArrayBase* typedArrayBase = VarTo<TypedArrayBase>(args[0]);
        uint32 length = typedArrayBase->GetLength();
        ScriptContext* scriptContext = typedArrayBase->GetScriptContext();
        int32 begin = 0;
        int end = length;
        if (args.Info.Count > 1)
        {
            begin = TypedArrayBase::GetFromIndex(args[1], length, scriptContext);

            if (args.Info.Count > 2 && !JavascriptOperators::IsUndefined(args[2]))
            {
                end = TypedArrayBase::GetFromIndex(args[2], length, scriptContext);
            }
        }

        if (end < begin)
        {
            end = begin;
        }

        // A subarray of an auto-length view stays auto-length when end is
        // omitted; with an explicit end it captures a fixed length.
        bool lengthTracking = typedArrayBase->IsLengthTracking() &&
            (args.Info.Count <= 2 || JavascriptOperators::IsUndefined(args[2]));

        return typedArrayBase->Subarray(begin, end, lengthTracking);
    }

    template <typename TypeName, bool clamped, bool virtualAllocated>
    Var TypedArray<TypeName, clamped, virtualAllocated>::Subarray(uint32 begin, uint32 end, bool lengthTracking)
    {
        Assert(end >= begin);

        Var newTypedArray;
        ScriptContext* scriptContext = this->GetScriptContext();
        ArrayBufferBase* buffer = this->GetArrayBuffer();
        uint32 srcByteOffset = this->GetByteOffset();
        uint32 beginByteOffset = srcByteOffset + begin * BYTES_PER_ELEMENT;
        uint32 newLength = end - begin;

        JavascriptFunction* defaultConstructor = TypedArrayBase::GetDefaultConstructor(this, scriptContext);
        RecyclableObject* constructor = JavascriptOperators::SpeciesConstructor(this, defaultConstructor, scriptContext);
        AssertOrFailFast(JavascriptOperators::IsConstructor(constructor));

        bool isDefaultConstructor = constructor == defaultConstructor;
        newTypedArray = VarTo<RecyclableObject>(JavascriptOperators::NewObjectCreationHelper_ReentrancySafe(constructor, isDefaultConstructor, scriptContext->GetThreadContext(), [=]()->Js::Var
        {
            Js::Var constructorArgs[] = { constructor, buffer, JavascriptNumber::ToVar(beginByteOffset, scriptContext), JavascriptNumber::ToVar(newLength, scriptContext) };
            Js::CallInfo constructorCallInfo(Js::CallFlags_New, lengthTracking ? 3 : 4);
            return TypedArrayBase::TypedArrayCreate(constructor, &Js::Arguments(constructorCallInfo, constructorArgs), newLength, scriptContext);
        }));

        return newTypedArray;
    }

    Var TypedArrayBase::EntryToLocaleString(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));

        TypedArrayBase* typedArrayBase = ValidateTypedArray(args, scriptContext, _u("[TypedArray].prototype.toLocaleString"));
        Var locales = nullptr;
        Var options = nullptr;
        JavascriptArray::GetToLocaleStringArgs(args, scriptContext, &locales, &options);
        return JavascriptArray::ToLocaleString(static_cast<RecyclableObject*>(typedArrayBase), scriptContext, locales, options);
    }

    // %TypedArray%.from as described in ES6.0 (draft 22) Section 22.2.2.1
    Var TypedArrayBase::EntryFrom(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        JavascriptLibrary* library = scriptContext->GetLibrary();

        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("[TypedArray].from"));

        Assert(!(callInfo.Flags & CallFlags_New));
        CHAKRATEL_LANGSTATS_INC_BUILTINCOUNT(TypedArray_Prototype_from);

        if (args.Info.Count < 1 || !JavascriptOperators::IsConstructor(args[0]))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_This_NeedFunction, _u("[TypedArray].from"));
        }

        RecyclableObject* constructor = VarTo<RecyclableObject>(args[0]);
        bool isDefaultConstructor = JavascriptLibrary::IsTypedArrayConstructor(constructor, scriptContext);
        RecyclableObject* items = nullptr;

        if (args.Info.Count < 2 || !JavascriptConversion::ToObject(args[1], scriptContext, &items))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_NeedObject, _u("[TypedArray].from"));
        }

        bool mapping = false;
        RecyclableObject* mapFn = nullptr;
        Var mapFnThisArg = nullptr;

        if (args.Info.Count >= 3 && !JavascriptOperators::IsUndefinedObject(args[2]))
        {
            if (!JavascriptConversion::IsCallable(args[2]))
            {
                JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_NeedFunction, _u("[TypedArray].from"));
            }

            mapFn = VarTo<RecyclableObject>(args[2]);

            if (args.Info.Count >= 4)
            {
                mapFnThisArg = args[3];
            }
            else
            {
                mapFnThisArg = library->GetUndefined();
            }

            mapping = true;
        }

        Var newObj;
        RecyclableObject* iteratorFn = JavascriptOperators::GetIteratorFunction(items, scriptContext, true /* optional */);

        if (iteratorFn != nullptr)
        {
            if (!mapping &&
                isDefaultConstructor &&
                !JavascriptLibrary::ArrayIteratorPrototypeHasUserDefinedNext(scriptContext))
            {
                // Re-check items after GetIteratorFunction in case [Symbol.iterator] getter mutated it.
                JavascriptArray* itemsArr = JavascriptArray::TryVarToNonES5Array(items);
                if (itemsArr != nullptr)
                {
#if ENABLE_COPYONACCESS_ARRAY
                    JavascriptLibrary::CheckAndConvertCopyOnAccessNativeIntArray<Var>(itemsArr);
#endif
                    const uint32 len = itemsArr->GetLength();
                    const bool isDense = (itemsArr->GetHead()->next == nullptr &&
                        itemsArr->GetHead()->left == 0 &&
                        itemsArr->GetHead()->length == len &&
                        itemsArr->HasNoMissingValues());
                    if (!itemsArr->IsCrossSiteObject() &&
                        itemsArr->GetScriptContext() == scriptContext &&
                        JavascriptLibrary::IsDefaultArrayValuesFunction(iteratorFn, scriptContext) &&
                        (isDense || !JavascriptArray::HasIndexedPropertiesOnPrototypeChain(itemsArr, scriptContext)))
                    {
                        ENTER_PINNED_SCOPE(JavascriptArray, pinnedItems);
                        pinnedItems = itemsArr;
                        newObj = JavascriptOperators::NewObjectCreationHelper_ReentrancySafe(constructor, true, scriptContext->GetThreadContext(), [=]()->Js::Var
                        {
                            Js::Var constructorArgs[] = { constructor, JavascriptNumber::ToVar(len, scriptContext) };
                            Js::CallInfo constructorCallInfo(Js::CallFlags_New, _countof(constructorArgs));
                            return TypedArrayCreate(constructor, &Js::Arguments(constructorCallInfo, constructorArgs), len, scriptContext, true);
                        });
                        FromJavascriptArrayDirect(VarTo<TypedArrayBase>(newObj), pinnedItems, len, scriptContext);
                        LEAVE_PINNED_SCOPE();
                        return newObj;
                    }
                }
                else
                {
                    TypedArrayBase* itemsTa = JavascriptOperators::TryFromVar<TypedArrayBase>(items);
                    if (itemsTa != nullptr &&
                        !itemsTa->IsCrossSiteObject() &&
                        itemsTa->GetScriptContext() == scriptContext &&
                        itemsTa->GetTypeId() >= TypeIds_Int8Array &&
                        itemsTa->GetTypeId() <= TypeIds_Uint64Array &&
                        iteratorFn->GetEntryPoint() == TypedArrayBase::EntryInfo::Values.GetOriginalEntryPoint() &&
                        !itemsTa->IsDetachedBuffer() &&
                        !itemsTa->IsOutOfBounds())
                    {
                        const uint32 len = itemsTa->GetLength();
                        ENTER_PINNED_SCOPE(TypedArrayBase, pinnedTa);
                        pinnedTa = itemsTa;
                        newObj = JavascriptOperators::NewObjectCreationHelper_ReentrancySafe(constructor, true, scriptContext->GetThreadContext(), [=]()->Js::Var
                        {
                            Js::Var constructorArgs[] = { constructor, JavascriptNumber::ToVar(len, scriptContext) };
                            Js::CallInfo constructorCallInfo(Js::CallFlags_New, _countof(constructorArgs));
                            return TypedArrayCreate(constructor, &Js::Arguments(constructorCallInfo, constructorArgs), len, scriptContext, true);
                        });
                        if (len > 0)
                        {
                            VarTo<TypedArrayBase>(newObj)->Set(pinnedTa, 0);
                        }
                        LEAVE_PINNED_SCOPE();
                        return newObj;
                    }
                }
            }

            Var iteratorVar = scriptContext->GetThreadContext()->ExecuteImplicitCall(iteratorFn, Js::ImplicitCall_Accessor, [=]()->Js::Var
            {
                return CALL_FUNCTION(scriptContext->GetThreadContext(), iteratorFn, CallInfo(Js::CallFlags_Value, 1), items);
            });

            if (!JavascriptOperators::IsObject(iteratorVar))
            {
                JavascriptError::ThrowTypeError(scriptContext, JSERR_NeedObject);
            }
            RecyclableObject* iterator = VarTo<RecyclableObject>(iteratorVar);

            struct GuestArenaScratch
            {
                ScriptContext* scriptContext;
                TempGuestArenaAllocatorObject* tempGuest;
                ArenaAllocator* alloc;
                GuestArenaScratch(ScriptContext* sc)
                    : scriptContext(sc)
                    , tempGuest(sc->GetTemporaryGuestAllocator(_u("Runtime")))
                    , alloc(tempGuest->GetAllocator())
                {
                }
                ~GuestArenaScratch()
                {
                    if (tempGuest != nullptr)
                    {
                        scriptContext->ReleaseTemporaryGuestAllocator(tempGuest);
                    }
                }
                GuestArenaScratch(const GuestArenaScratch&) = delete;
                GuestArenaScratch& operator=(const GuestArenaScratch&) = delete;
            };

            GuestArenaScratch scratch(scriptContext);
            {
                // Create a temporary list to hold the items returned from the iterator.
                // We will then iterate over this list and append those items into the object we will return.
                // We have to collect the items into this temporary list because we need to call the
                // new object constructor with a length of items and we don't know what length will be
                // until we iterate across all the items.
                // Consider: Could be possible to fast-path this in order to avoid creating the temporary list
                //       for types we know such as TypedArray. We know the length of a TypedArray but we still
                //       have to be careful in case there is a proxy which could return anything from [[Get]]
                //       or the built-in @@iterator has been replaced.
                JsUtil::List<Var, ArenaAllocator>* tempList = IteratorToList(iterator, scriptContext, scratch.alloc);

                uint32 len = tempList->Count();
                newObj = JavascriptOperators::NewObjectCreationHelper_ReentrancySafe(constructor, isDefaultConstructor, scriptContext->GetThreadContext(), [=]()->Js::Var
                {
                    Js::Var constructorArgs[] = { constructor, JavascriptNumber::ToVar(len, scriptContext) };
                    Js::CallInfo constructorCallInfo(Js::CallFlags_New, _countof(constructorArgs));
                    return TypedArrayCreate(constructor, &Js::Arguments(constructorCallInfo, constructorArgs), len, scriptContext, true);
                });

                TypedArrayBase* newTypedArrayBase = JavascriptOperators::TryFromVar<Js::TypedArrayBase>(newObj);
                JavascriptArray* newArr = nullptr;

                if (!newTypedArrayBase)
                {
                    newArr = JavascriptArray::TryVarToNonES5Array(newObj);
                }

                for (uint32 k = 0; k < len; k++)
                {
                    Var kValue = tempList->Item(k);

                    if (mapping)
                    {
                        Assert(mapFn != nullptr);
                        Assert(mapFnThisArg != nullptr);

                        Var kVar = JavascriptNumber::ToVar(k, scriptContext);
                        kValue = scriptContext->GetThreadContext()->ExecuteImplicitCall(mapFn, Js::ImplicitCall_Accessor, [=]()->Js::Var
                        {
                            return CALL_FUNCTION(scriptContext->GetThreadContext(), mapFn, CallInfo(CallFlags_Value, 3), mapFnThisArg, kValue, kVar);
                        });
                    }

                    // We're likely to have constructed a new TypedArray, but the constructor could return any object
                    if (newTypedArrayBase)
                    {
                        newTypedArrayBase->DirectSetItem(k, kValue);
                    }
                    else if (newArr)
                    {
                        newArr->SetItem(k, kValue, Js::PropertyOperation_ThrowIfNotExtensible);
                    }
                    else
                    {
                        JavascriptOperators::OP_SetElementI_UInt32(newObj, k, kValue, scriptContext, Js::PropertyOperation_ThrowIfNotExtensible);
                    }
                }
            }
        }
        else
        {
            Var lenValue = JavascriptOperators::OP_GetLength(items, scriptContext);
            int64 length64 = JavascriptConversion::ToLength(lenValue, scriptContext);
            Js::Var lengthArg = JavascriptNumber::New(static_cast<double>(length64), scriptContext);

            TypedArrayBase* itemsTypedArrayBase = JavascriptOperators::TryFromVar<Js::TypedArrayBase>(items);
            JavascriptArray* itemsArray = nullptr;

            if (!itemsTypedArrayBase)
            {
                itemsArray = JavascriptArray::TryVarToNonES5Array(items);
            }

            newObj = JavascriptOperators::NewObjectCreationHelper_ReentrancySafe(constructor, isDefaultConstructor, scriptContext->GetThreadContext(), [=]()->Js::Var
            {
                Js::Var constructorArgs[] = { constructor, lengthArg };
                Js::CallInfo constructorCallInfo(Js::CallFlags_New, _countof(constructorArgs));
                return TypedArrayBase::TypedArrayCreate(constructor, &Js::Arguments(constructorCallInfo, constructorArgs), static_cast<uint64>(length64), scriptContext, true);
            });

            TypedArrayBase* newTypedArrayBase = JavascriptOperators::TryFromVar<Js::TypedArrayBase>(newObj);
            JavascriptArray* newArr = nullptr;

            if (!newTypedArrayBase)
            {
                newArr = JavascriptArray::TryVarToNonES5Array(newObj);
            }

            // TypedArrayCreate guarantees the returned typed array is at
            // least length64 elements, which bounds it to the uint32 view
            // length for the loop below.
            uint32 len = static_cast<uint32>(length64);
            for (uint32 k = 0; k < len; k++)
            {
                Var kValue;

                // Re-check IsNonES5Array: constructor or mapFn may convert items
                // into an ES5Array (e.g., via Object.defineProperty accessor),
                // and JavascriptES5Array does not override DirectGetItem.
                if (itemsTypedArrayBase)
                {
                    kValue = itemsTypedArrayBase->DirectGetItem(k);
                }
                else if (itemsArray && JavascriptArray::IsNonES5Array(itemsArray))
                {
                    kValue = itemsArray->DirectGetItem(k);
                }
                else
                {
                    kValue = JavascriptOperators::OP_GetElementI_UInt32(items, k, scriptContext);
                }

                if (mapping)
                {
                    Assert(mapFn != nullptr);
                    Assert(mapFnThisArg != nullptr);

                    Var kVar = JavascriptNumber::ToVar(k, scriptContext);
                    kValue = scriptContext->GetThreadContext()->ExecuteImplicitCall(mapFn, Js::ImplicitCall_Accessor, [=]()->Js::Var
                    {
                        return CALL_FUNCTION(scriptContext->GetThreadContext(), mapFn, CallInfo(CallFlags_Value, 3), mapFnThisArg, kValue, kVar);
                    });
                }

                // If constructor built a TypedArray (likely) or Array (maybe likely) we can do a more direct set operation
                if (newTypedArrayBase)
                {
                    newTypedArrayBase->DirectSetItem(k, kValue);
                }
                else if (newArr)
                {
                    newArr->SetItem(k, kValue, Js::PropertyOperation_ThrowIfNotExtensible);
                }
                else
                {
                    JavascriptOperators::OP_SetElementI_UInt32(newObj, k, kValue, scriptContext, Js::PropertyOperation_ThrowIfNotExtensible);
                }
            }
        }

        return newObj;
    }

    Var TypedArrayBase::EntryOf(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));
        CHAKRATEL_LANGSTATS_INC_BUILTINCOUNT(TypedArray_Prototype_of);

        if (args.Info.Count < 1)
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_This_NeedFunction, _u("[TypedArray].of"));
        }

        return JavascriptArray::OfHelper(true, args, scriptContext);
    }

    Var TypedArrayBase::EntryAt(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));
        CHAKRATEL_LANGSTATS_INC_BUILTINCOUNT(TypedArray_Prototype_at);

        TypedArrayBase* typedArrayBase = ValidateTypedArray(args, scriptContext, _u("[TypedArray].prototype.at"));

        return JavascriptArray::AtHelper<uint32>(nullptr, typedArrayBase, typedArrayBase, typedArrayBase->GetLength(), args, scriptContext);
    }

    Var TypedArrayBase::EntryCopyWithin(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));
        CHAKRATEL_LANGSTATS_INC_BUILTINCOUNT(TypedArray_Prototype_copyWithin);

        TypedArrayBase* typedArrayBase = ValidateTypedArray(args, scriptContext, _u("[TypedArray].prototype.copyWithin"), true);
        uint32 length = typedArrayBase->GetLength();

        return JavascriptArray::CopyWithinHelper(nullptr, typedArrayBase, typedArrayBase, length, args, scriptContext);
    }

    Var TypedArrayBase::GetKeysEntriesValuesHelper(Arguments& args, ScriptContext *scriptContext, LPCWSTR apiName, JavascriptArrayIteratorKind kind)
    {
        TypedArrayBase* typedArrayBase = ValidateTypedArray(args, scriptContext, apiName);
#ifdef ENABLE_JS_BUILTINS
        JavascriptLibrary * library = scriptContext->GetLibrary();
        if (scriptContext->IsJsBuiltInEnabled())
        {
            if (library->HasBundleArrayIteratorType())
            {
                return library->CreateBundleArrayIterator(typedArrayBase, kind);
            }

            JavascriptString* methodName = JavascriptString::NewWithSz(_u("CreateArrayIterator"), scriptContext);
            PropertyIds functionIdentifier = JavascriptOperators::GetPropertyId(methodName, scriptContext);
            Var scriptFunction = JavascriptOperators::OP_GetProperty(library->GetChakraLib(), functionIdentifier, scriptContext);

            Assert(!JavascriptOperators::IsUndefinedOrNull(scriptFunction));
            Assert(JavascriptConversion::IsCallable(scriptFunction));

            RecyclableObject* function = VarTo<RecyclableObject>(scriptFunction);

            Var chakraLibObj = JavascriptOperators::OP_GetProperty(library->GetGlobalObject(), PropertyIds::__chakraLibrary, scriptContext);
            Var argsIt[] = { chakraLibObj, args[0], TaggedInt::ToVarUnchecked((int)kind) };
            CallInfo callInfo(CallFlags_Value, 3);
            BEGIN_SAFE_REENTRANT_CALL(scriptContext->GetThreadContext())
            {
                return JavascriptFunction::CallFunction<true>(function, function->GetEntryPoint(), Js::Arguments(callInfo, argsIt));
            }
            END_SAFE_REENTRANT_CALL
        }
#endif
        return scriptContext->GetLibrary()->CreateArrayIterator(typedArrayBase, kind);
    }

    Var TypedArrayBase::EntryEntries(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));
        CHAKRATEL_LANGSTATS_INC_BUILTINCOUNT(TypedArray_Prototype_entries);

        return GetKeysEntriesValuesHelper(args, scriptContext, _u("[TypedArray].prototype.entries"), JavascriptArrayIteratorKind::KeyAndValue);
    }

    Var TypedArrayBase::EntryEvery(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("[TypedArray].prototype.every"));

        Assert(!(callInfo.Flags & CallFlags_New));
        CHAKRATEL_LANGSTATS_INC_BUILTINCOUNT(TypedArray_Prototype_every);

        TypedArrayBase* typedArrayBase = ValidateTypedArray(args, scriptContext, _u("[TypedArray].prototype.every"));
        return JavascriptArray::EveryHelper(nullptr, typedArrayBase, typedArrayBase, typedArrayBase->GetLength(), args, scriptContext);
    }

    Var TypedArrayBase::EntryFill(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));
        CHAKRATEL_LANGSTATS_INC_BUILTINCOUNT(TypedArray_Prototype_fill);

        TypedArrayBase* typedArrayBase = ValidateTypedArray(args, scriptContext, _u("[TypedArray].prototype.fill"), true);
        return JavascriptArray::FillHelper(nullptr, typedArrayBase, typedArrayBase, typedArrayBase->GetLength(), args, scriptContext);
    }

    // %TypedArray%.prototype.filter as described in ES6.0 (draft 22) Section 22.2.3.9
    Var TypedArrayBase::EntryFilter(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("[TypedArray].prototype.filter"));

        Assert(!(callInfo.Flags & CallFlags_New));
        CHAKRATEL_LANGSTATS_INC_BUILTINCOUNT(TypedArray_Prototype_filter);

        TypedArrayBase* typedArrayBase = ValidateTypedArray(args, scriptContext, _u("[TypedArray].prototype.filter"));
        uint32 length = typedArrayBase->GetLength();

        if (args.Info.Count < 2 || !JavascriptConversion::IsCallable(args[1]))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_NeedFunction, _u("[TypedArray].prototype.filter"));
        }

        RecyclableObject* callBackFn = VarTo<RecyclableObject>(args[1]);
        Var thisArg = nullptr;

        if (args.Info.Count > 2)
        {
            thisArg = args[2];
        }
        else
        {
            thisArg = scriptContext->GetLibrary()->GetUndefined();
        }

        Var element = nullptr;
        Var selected = nullptr;
        RecyclableObject* newObj = nullptr;

        struct GuestArenaScratch
        {
            ScriptContext* scriptContext;
            TempGuestArenaAllocatorObject* tempGuest;
            ArenaAllocator* alloc;
            GuestArenaScratch(ScriptContext* sc)
                : scriptContext(sc)
                , tempGuest(sc->GetTemporaryGuestAllocator(_u("Runtime")))
                , alloc(tempGuest->GetAllocator())
            {
            }
            ~GuestArenaScratch()
            {
                if (tempGuest != nullptr)
                {
                    scriptContext->ReleaseTemporaryGuestAllocator(tempGuest);
                }
            }
            GuestArenaScratch(const GuestArenaScratch&) = delete;
            GuestArenaScratch& operator=(const GuestArenaScratch&) = delete;
        };

        GuestArenaScratch scratch(scriptContext);
        {
            // Create a temporary list to hold the items selected by the callback function.
            // We will then iterate over this list and append those items into the object we will return.
            // We have to collect the items into this temporary list because we need to call the
            // new object constructor with a length of items and we don't know what length will be
            // until we know how many items we will collect.
            JsUtil::List<Var, ArenaAllocator>* tempList = JsUtil::List<Var, ArenaAllocator>::New(scratch.alloc);

            for (uint32 k = 0; k < length; k++)
            {
                // We know that the TypedArray.HasItem will be true because k < length and we can skip the check in the TypedArray version of filter.
                element = typedArrayBase->DirectGetItem(k);

                BEGIN_SAFE_REENTRANT_CALL(scriptContext->GetThreadContext())
                {
                    selected = CALL_FUNCTION(scriptContext->GetThreadContext(),
                                    callBackFn, CallInfo(CallFlags_Value, 4), thisArg,
                                    element,
                                    JavascriptNumber::ToVar(k, scriptContext),
                                    typedArrayBase);
                }
                END_SAFE_REENTRANT_CALL

                if (JavascriptConversion::ToBoolean(selected, scriptContext))
                {
                    tempList->Add(element);
                }
            }

            uint32 captured = tempList->Count();

            JavascriptFunction* defaultConstructor = TypedArrayBase::GetDefaultConstructor(args[0], scriptContext);
            RecyclableObject* constructor = JavascriptOperators::SpeciesConstructor(typedArrayBase, defaultConstructor, scriptContext);
            AssertOrFailFast(JavascriptOperators::IsConstructor(constructor));

            bool isDefaultConstructor = constructor == defaultConstructor;
            newObj = VarTo<RecyclableObject>(JavascriptOperators::NewObjectCreationHelper_ReentrancySafe(constructor, isDefaultConstructor, scriptContext->GetThreadContext(), [=]()->Js::Var
            {
                Js::Var constructorArgs[] = { constructor, JavascriptNumber::ToVar(captured, scriptContext) };
                Js::CallInfo constructorCallInfo(Js::CallFlags_New, _countof(constructorArgs));
                return TypedArrayBase::TypedArrayCreate(constructor, &Js::Arguments(constructorCallInfo, constructorArgs), captured, scriptContext, true);
            }));

            TypedArrayBase* newArr = JavascriptOperators::TryFromVar<Js::TypedArrayBase>(newObj);
            if (newArr)
            {
                // We are much more likely to have a TypedArray here than anything else

                for (uint32 i = 0; i < captured; i++)
                {
                    newArr->DirectSetItem(i, tempList->Item(i));
                }
            }
            else
            {
                for (uint32 i = 0; i < captured; i++)
                {
                    JavascriptOperators::OP_SetElementI_UInt32(newObj, i, tempList->Item(i), scriptContext, PropertyOperation_ThrowIfNotExtensible);
                }
            }
        }

        return newObj;
    }

    Var TypedArrayBase::EntryFind(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("[TypedArray].prototype.find"));

        Assert(!(callInfo.Flags & CallFlags_New));
        CHAKRATEL_LANGSTATS_INC_BUILTINCOUNT(TypedArray_Prototype_find);

        TypedArrayBase* typedArrayBase = ValidateTypedArray(args, scriptContext, _u("[TypedArray].prototype.find"));

        return JavascriptArray::FindHelper<false, false>(nullptr, typedArrayBase, typedArrayBase, typedArrayBase->GetLength(), args, scriptContext);
    }

    Var TypedArrayBase::EntryFindIndex(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("[TypedArray].prototype.findIndex"));

        Assert(!(callInfo.Flags & CallFlags_New));
        CHAKRATEL_LANGSTATS_INC_BUILTINCOUNT(TypedArray_Prototype_findIndex);

        TypedArrayBase* typedArrayBase = ValidateTypedArray(args, scriptContext, _u("[TypedArray].prototype.findIndex"));

        return JavascriptArray::FindHelper<true, false>(nullptr, typedArrayBase, typedArrayBase, typedArrayBase->GetLength(), args, scriptContext);
    }

    Var TypedArrayBase::EntryFindLast(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("[TypedArray].prototype.findLast"));

        Assert(!(callInfo.Flags & CallFlags_New));
        CHAKRATEL_LANGSTATS_INC_BUILTINCOUNT(TypedArray_Prototype_find);

        TypedArrayBase* typedArrayBase = ValidateTypedArray(args, scriptContext, _u("[TypedArray].prototype.findLast"));

        return JavascriptArray::FindHelper<false, true>(nullptr, typedArrayBase, typedArrayBase, typedArrayBase->GetLength(), args, scriptContext);
    }

    Var TypedArrayBase::EntryFindLastIndex(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("[TypedArray].prototype.findLastIndex"));

        Assert(!(callInfo.Flags & CallFlags_New));
        CHAKRATEL_LANGSTATS_INC_BUILTINCOUNT(TypedArray_Prototype_findIndex);

        TypedArrayBase* typedArrayBase = ValidateTypedArray(args, scriptContext, _u("[TypedArray].prototype.findLastIndex"));

        return JavascriptArray::FindHelper<true, true>(nullptr, typedArrayBase, typedArrayBase, typedArrayBase->GetLength(), args, scriptContext);
    }

    // %TypedArray%.prototype.forEach as described in ES6.0 (draft 22) Section 22.2.3.12
    Var TypedArrayBase::EntryForEach(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("[TypedArray].prototype.forEach"));

        Assert(!(callInfo.Flags & CallFlags_New));
        CHAKRATEL_LANGSTATS_INC_BUILTINCOUNT(TypedArray_Prototype_forEach);

        TypedArrayBase* typedArrayBase = ValidateTypedArray(args, scriptContext, _u("[TypedArray].prototype.forEach"));
        uint32 length = typedArrayBase->GetLength();

        if (args.Info.Count < 2 || !JavascriptConversion::IsCallable(args[1]))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_NeedFunction, _u("[TypedArray].prototype.forEach"));
        }

        RecyclableObject* callBackFn = VarTo<RecyclableObject>(args[1]);
        Var thisArg;

        if (args.Info.Count > 2)
        {
            thisArg = args[2];
        }
        else
        {
            thisArg = scriptContext->GetLibrary()->GetUndefined();
        }

        for (uint32 k = 0; k < length; k++)
        {
            // No need for HasItem, as we have already established that this API can be called only on the TypedArray object. So Proxy scenario cannot happen.

            Var element = typedArrayBase->DirectGetItem(k);

            BEGIN_SAFE_REENTRANT_CALL(scriptContext->GetThreadContext())
            {
                CALL_FUNCTION(scriptContext->GetThreadContext(),
                    callBackFn, CallInfo(CallFlags_Value, 4),
                    thisArg,
                    element,
                    JavascriptNumber::ToVar(k, scriptContext),
                    typedArrayBase);
            }
            END_SAFE_REENTRANT_CALL
        }

        return scriptContext->GetLibrary()->GetUndefined();
    }

    // Returns false when `search` cannot strictly equal any valid element of
    // `typedArrayBase` (e.g., string/object/symbol/boxed-Number or BigInt vs
    // Number mismatch). Internal CharArray/BoolArray views return true to keep
    // the generic path.
    static bool CanTypedArrayContainSearchValue(const TypedArrayBase* typedArrayBase, Var search)
    {
        const TypeId typeId = typedArrayBase->GetTypeId();
        if (typeId >= TypeIds_Int8Array && typeId <= TypeIds_Float16Array)
        {
            const TypeId searchTypeId = JavascriptOperators::GetTypeId(search);
            return TypeIds_FirstNumberType <= searchTypeId && searchTypeId <= TypeIds_LastNumberType;
        }
        if (typedArrayBase->IsBigIntElementType())
        {
            return VarIs<JavascriptBigInt>(search);
        }
        return true;
    }

    Var TypedArrayBase::EntryIndexOf(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));
        CHAKRATEL_LANGSTATS_INC_BUILTINCOUNT(TypedArray_Prototype_indexOf);

        TypedArrayBase* typedArrayBase = ValidateTypedArray(args, scriptContext, _u("[TypedArray].prototype.indexOf"));
        uint32 length = typedArrayBase->GetLength();

        Var search = nullptr;
        uint32 fromIndex;
        if (!JavascriptArray::GetParamForIndexOf(length, args, search, fromIndex, scriptContext))
        {
            return TaggedInt::ToVarUnchecked(-1);
        }

        if (!CanTypedArrayContainSearchValue(typedArrayBase, search))
        {
            return TaggedInt::ToVarUnchecked(-1);
        }

        return JavascriptArray::TemplatedIndexOfHelper<false>(typedArrayBase, search, fromIndex, length, scriptContext);
    }

    Var TypedArrayBase::EntryIncludes(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));
        CHAKRATEL_LANGSTATS_INC_BUILTINCOUNT(TypedArray_Prototype_includes);

        TypedArrayBase* typedArrayBase = ValidateTypedArray(args, scriptContext, _u("[TypedArray].prototype.includes"));
        uint32 length = typedArrayBase->GetLength();

        Var search = nullptr;
        uint32 fromIndex;
        if (!JavascriptArray::GetParamForIndexOf(length, args, search, fromIndex, scriptContext))
        {
            return scriptContext->GetLibrary()->GetFalse();
        }

        if (!CanTypedArrayContainSearchValue(typedArrayBase, search))
        {
            // ES2025 23.2.3.14: unlike indexOf/lastIndexOf, includes skips HasProperty
            // and calls Get(O, k) for k in [fromIndex, length), returning undefined when
            // fromIndex coercion detached or shrunk the buffer below the captured length.
            if (JavascriptOperators::IsUndefinedObject(search) &&
                (typedArrayBase->IsDetachedBuffer() || length > typedArrayBase->GetLength()))
            {
                return scriptContext->GetLibrary()->GetTrue();
            }
            return scriptContext->GetLibrary()->GetFalse();
        }

        return JavascriptArray::TemplatedIndexOfHelper<true>(typedArrayBase, search, fromIndex, length, scriptContext);
    }


    inline uint32 CountDecimalDigitsU32(uint32 u)
    {
        if (u < 10u) return 1;
        if (u < 100u) return 2;
        if (u < 1000u) return 3;
        if (u < 10000u) return 4;
        if (u < 100000u) return 5;
        if (u < 1000000u) return 6;
        if (u < 10000000u) return 7;
        if (u < 100000000u) return 8;
        if (u < 1000000000u) return 9;
        return 10;
    }

    template <typename T>
    inline uint32 IntElementCharLength(T elem)
    {
        if constexpr (sizeof(T) == 1 && !std::is_signed_v<T>)
        {
            const uint32 u = static_cast<uint32>(elem);
            return 1u + (u >= 10u ? 1u : 0u) + (u >= 100u ? 1u : 0u);
        }
        else if constexpr (std::is_signed_v<T>)
        {
            const int32 v = static_cast<int32>(elem);
            const bool neg = (v < 0);
            // Unsigned negation avoids signed UB on INT32_MIN (-2147483648).
            const uint32 u = neg ? (0u - static_cast<uint32>(v)) : static_cast<uint32>(v);
            return (neg ? 1u : 0u) + CountDecimalDigitsU32(u);
        }
        else
        {
            return CountDecimalDigitsU32(static_cast<uint32>(elem));
        }
    }

    template <typename T>
    inline char16* WriteIntElement(char16* dst, T elem)
    {
        uint32 u;
        if constexpr (std::is_signed_v<T>)
        {
            const int32 v = static_cast<int32>(elem);
            if (v < 0)
            {
                *dst++ = _u('-');
                u = 0u - static_cast<uint32>(v);
            }
            else
            {
                u = static_cast<uint32>(v);
            }
        }
        else
        {
            u = static_cast<uint32>(elem);
        }

        if (u < 10u)
        {
            *dst++ = static_cast<char16>(_u('0') + u);
            return dst;
        }
        if (u < 100u)
        {
            const char16* src = &NumberUtilities::kTwoDigits[u * 2];
            dst[0] = src[0];
            dst[1] = src[1];
            return dst + 2;
        }
        if constexpr (sizeof(T) == 1)
        {
            // uint8 in [100, 255] or int8 (-128..-100 -> u in [100, 128]).
            const uint32 q = u / 100u;
            const uint32 r = u - q * 100u;
            *dst++ = static_cast<char16>(_u('0') + q);
            const char16* src = &NumberUtilities::kTwoDigits[r * 2];
            dst[0] = src[0];
            dst[1] = src[1];
            return dst + 2;
        }

        const uint32 digits = CountDecimalDigitsU32(u);
        char16* const end = dst + digits;
        char16* p = end;
        while (u >= 100u)
        {
            const uint32 r = u % 100u;
            u /= 100u;
            p -= 2;
            const char16* src = &NumberUtilities::kTwoDigits[r * 2];
            p[0] = src[0];
            p[1] = src[1];
        }
        if (u >= 10u)
        {
            p -= 2;
            const char16* src = &NumberUtilities::kTwoDigits[u * 2];
            p[0] = src[0];
            p[1] = src[1];
        }
        else
        {
            *--p = static_cast<char16>(_u('0') + u);
        }
        Assert(p == dst);
        return end;
    }

    // Ownership & GC lifetime record (doc/memory-management.md section 3):
    //   Resource: One Recycler leaf buffer (`char16[totalChars + 1]`) allocated via
    //     `RecyclerNewArrayLeaf` and transferred on return to `JavascriptString::NewWithBuffer`.
    //   Domain / allocator: `scriptContext->GetRecycler()`, leaf heap; no native heap/Zig alloc.
    //   Reentrancy & invalidation: `ValidateTypedArray` and `ToString(separator)` run BEFORE
    //     entering this helper. `ToString(separator)` can detach or resize a ResizableArrayBuffer
    //     and run GC, so this helper re-checks `!IsDetachedBuffer() && !IsOutOfBounds()` and
    //     clamps `validCount = min(length, GetLength())` before reading `GetByteBuffer()`.
    //     No JS callbacks run inside this helper. `SharedArrayBuffer` is excluded by the caller
    //     so concurrent worker writes cannot cause a length/format TOCTOU mismatch.
    //   Pinning & bounds: `pinnedTa` and `pinnedSep` are pinned via `ENTER_PINNED_SCOPE` across
    //     `RecyclerNewArrayLeaf` and `pinnedSep->GetString()`; raw pointers are acquired only
    //     after allocation. `totalChars` is checked in `uint64` against `MaxCharLength` and
    //     `(1u << 30)` (`MaxSingleAllocSizeInMB`) before allocation, throwing `RangeError` on
    //     overflow. Shrunk/OOB tail slots `[validCount, length)` stringify as `""` with all
    //     `length - 1` separators preserved.
    template <typename T>
    static JavascriptString* JoinIntegerTypedArrayFast(
        TypedArrayBase* typedArrayBase,
        uint32 length,
        JavascriptString* separator,
        ScriptContext* scriptContext)
    {
        Assert(length >= 2);
        Assert(!typedArrayBase->GetArrayBuffer()->IsSharedArrayBuffer());

        uint32 validCount = 0;
        if (!typedArrayBase->IsDetachedBuffer() && !typedArrayBase->IsOutOfBounds())
        {
            const uint32 currentLength = typedArrayBase->GetLength();
            validCount = min(length, currentLength);
        }

        const charcount_t sepLen = separator->GetLength();
        uint64 totalChars = static_cast<uint64>(length - 1) * static_cast<uint64>(sepLen);

        if (validCount > 0)
        {
            const T* const data = reinterpret_cast<const T*>(typedArrayBase->GetByteBuffer());
            Assert(data != nullptr);
            for (uint32 i = 0; i < validCount; ++i)
            {
                totalChars += IntElementCharLength<T>(data[i]);
            }
        }

        if (totalChars == 0)
        {
            return scriptContext->GetLibrary()->GetEmptyString();
        }

        if (totalChars > static_cast<uint64>(SIZE_MAX) ||
            !IsValidCharCount(static_cast<size_t>(totalChars)) ||
            (totalChars + 1) >= (1u << 30))
        {
            JavascriptError::ThrowRangeError(scriptContext, JSERR_OutOfBoundString);
        }

        const charcount_t finalLen = static_cast<charcount_t>(totalChars);
        JavascriptString* result = nullptr;
        ENTER_PINNED_SCOPE(TypedArrayBase, pinnedTa);
        ENTER_PINNED_SCOPE(JavascriptString, pinnedSep);
        pinnedTa = typedArrayBase;
        pinnedSep = separator;

        char16* const buffer = RecyclerNewArrayLeaf(scriptContext->GetRecycler(), char16, finalLen + 1);
        const char16* const sepRaw = (sepLen > 0) ? pinnedSep->GetString() : nullptr;
        const char16 sepChar0 = (sepLen == 1) ? sepRaw[0] : _u('\0');
        const size_t sepBytes = static_cast<size_t>(sepLen) * sizeof(char16);
        const T* const data = (validCount > 0) ? reinterpret_cast<const T*>(pinnedTa->GetByteBuffer()) : nullptr;

        char16* dst = buffer;
        for (uint32 i = 0; i < validCount; ++i)
        {
            if (i > 0)
            {
                if (sepLen == 1)
                {
                    *dst++ = sepChar0;
                }
                else if (sepLen > 1)
                {
                    memcpy(dst, sepRaw, sepBytes);
                    dst += sepLen;
                }
            }
            dst = WriteIntElement<T>(dst, data[i]);
        }

        for (uint32 i = (validCount == 0 ? 1u : validCount); i < length; ++i)
        {
            if (sepLen == 1)
            {
                *dst++ = sepChar0;
            }
            else if (sepLen > 1)
            {
                memcpy(dst, sepRaw, sepBytes);
                dst += sepLen;
            }
        }

        Assert(static_cast<size_t>(dst - buffer) == static_cast<size_t>(finalLen));
        *dst = _u('\0');
        result = JavascriptString::NewWithBuffer(buffer, finalLen, scriptContext);

        LEAVE_PINNED_SCOPE();
        LEAVE_PINNED_SCOPE();
        return result;
    }

    // Join walks the captured length but reads only indices that are still
    // valid; OOB and detached positions stringify as the empty string.
    static JavascriptString* GetTypedArrayJoinElement(TypedArrayBase* typedArrayBase, uint32 index, ScriptContext* scriptContext)
    {
        if (typedArrayBase->IsDetachedBuffer() || index >= typedArrayBase->GetLength())
        {
            return scriptContext->GetLibrary()->GetEmptyString();
        }
        return JavascriptConversion::ToString(typedArrayBase->DirectGetItem(index), scriptContext);
    }

    Var TypedArrayBase::EntryJoin(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));
        CHAKRATEL_LANGSTATS_INC_BUILTINCOUNT(TypedArray_Prototype_join);

        TypedArrayBase* typedArrayBase = ValidateTypedArray(args, scriptContext, _u("[TypedArray].prototype.join"));
        uint32 length = typedArrayBase->GetLength();

        JavascriptLibrary* library = scriptContext->GetLibrary();
        JavascriptString* separator = nullptr;

        if (args.Info.Count > 1 && !JavascriptOperators::IsUndefined(args[1]))
        {
            separator = JavascriptConversion::ToString(args[1], scriptContext);
        }
        else
        {
            separator = library->GetCommaDisplayString();
        }

        if (length == 0)
        {
            return library->GetEmptyString();
        }
        else if (length == 1)
        {
            return GetTypedArrayJoinElement(typedArrayBase, 0, scriptContext);
        }

        if (!typedArrayBase->GetArrayBuffer()->IsSharedArrayBuffer())
        {
            switch (typedArrayBase->GetTypeId())
            {
            case TypeIds_Uint8Array:
            case TypeIds_Uint8ClampedArray:
                return JoinIntegerTypedArrayFast<uint8>(typedArrayBase, length, separator, scriptContext);
            case TypeIds_Int8Array:
                return JoinIntegerTypedArrayFast<int8>(typedArrayBase, length, separator, scriptContext);
            case TypeIds_Uint16Array:
                return JoinIntegerTypedArrayFast<uint16>(typedArrayBase, length, separator, scriptContext);
            case TypeIds_Int16Array:
                return JoinIntegerTypedArrayFast<int16>(typedArrayBase, length, separator, scriptContext);
            case TypeIds_Uint32Array:
                return JoinIntegerTypedArrayFast<uint32>(typedArrayBase, length, separator, scriptContext);
            case TypeIds_Int32Array:
                return JoinIntegerTypedArrayFast<int32>(typedArrayBase, length, separator, scriptContext);
            default:
                break;
            }
        }

        bool hasSeparator = (separator->GetLength() != 0);

        charcount_t estimatedAppendSize = min(
            static_cast<charcount_t>((64 << 20) / sizeof(void *)), // 64 MB worth of pointers
            static_cast<charcount_t>(length + (hasSeparator ? length - 1 : 0)));

        CompoundString* const cs = CompoundString::NewWithPointerCapacity(estimatedAppendSize, library);

        Assert(length >= 2);

        cs->Append(GetTypedArrayJoinElement(typedArrayBase, 0, scriptContext));

        for (uint32 i = 1; i < length; i++)
        {
            if (hasSeparator)
            {
                cs->Append(separator);
            }

            cs->Append(GetTypedArrayJoinElement(typedArrayBase, i, scriptContext));
        }

        return cs;
    }

    Var TypedArrayBase::EntryKeys(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));
        CHAKRATEL_LANGSTATS_INC_BUILTINCOUNT(TypedArray_Prototype_keys);

        return GetKeysEntriesValuesHelper(args, scriptContext, _u("[TypedArray].prototype.keys"), JavascriptArrayIteratorKind::Key);
    }

    Var TypedArrayBase::EntryLastIndexOf(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));
        CHAKRATEL_LANGSTATS_INC_BUILTINCOUNT(TypedArray_Prototype_lastIndexOf);

        TypedArrayBase* typedArrayBase = ValidateTypedArray(args, scriptContext, _u("[TypedArray].prototype.lastIndexOf"));
        uint32 length = typedArrayBase->GetLength();

        Var search = nullptr;
        int64 fromIndex;
        if (!JavascriptArray::GetParamForLastIndexOf(length, args, search, fromIndex, scriptContext))
        {
            return TaggedInt::ToVarUnchecked(-1);
        }

        if (!CanTypedArrayContainSearchValue(typedArrayBase, search))
        {
            return TaggedInt::ToVarUnchecked(-1);
        }

        return JavascriptArray::LastIndexOfHelper(typedArrayBase, search, fromIndex, scriptContext);
    }

    Var TypedArrayBase::EntryMap(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("[TypedArray].prototype.map"));

        Assert(!(callInfo.Flags & CallFlags_New));
        CHAKRATEL_LANGSTATS_INC_BUILTINCOUNT(TypedArray_Prototype_map);

        TypedArrayBase* typedArrayBase = ValidateTypedArray(args, scriptContext, _u("[TypedArray].prototype.map"));

        return JavascriptArray::MapHelper(nullptr, typedArrayBase, typedArrayBase, typedArrayBase->GetLength(), args, scriptContext);
    }

    Var TypedArrayBase::EntryReduce(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("[TypedArray].prototype.reduce"));

        Assert(!(callInfo.Flags & CallFlags_New));
        CHAKRATEL_LANGSTATS_INC_BUILTINCOUNT(TypedArray_Prototype_reduce);

        TypedArrayBase* typedArrayBase = ValidateTypedArray(args, scriptContext, _u("[TypedArray].prototype.reduce"));
        return JavascriptArray::ReduceHelper(nullptr, typedArrayBase, typedArrayBase, typedArrayBase->GetLength(), args, scriptContext);
    }

    Var TypedArrayBase::EntryReduceRight(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("[TypedArray].prototype.reduceRight"));

        Assert(!(callInfo.Flags & CallFlags_New));
        CHAKRATEL_LANGSTATS_INC_BUILTINCOUNT(TypedArray_Prototype_reduceRight);

        TypedArrayBase* typedArrayBase = ValidateTypedArray(args, scriptContext, _u("[TypedArray].prototype.reduceRight"));
        return JavascriptArray::ReduceRightHelper(nullptr, typedArrayBase, typedArrayBase, typedArrayBase->GetLength(), args, scriptContext);
    }

    Var TypedArrayBase::EntryReverse(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));
        CHAKRATEL_LANGSTATS_INC_BUILTINCOUNT(TypedArray_Prototype_reverse);

        TypedArrayBase* typedArrayBase = ValidateTypedArray(args, scriptContext, _u("[TypedArray].prototype.reverse"), true);
        return JavascriptArray::ReverseHelper(nullptr, typedArrayBase, typedArrayBase, typedArrayBase->GetLength(), scriptContext);
    }

    Var TypedArrayBase::EntrySlice(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));

        TypedArrayBase* typedArrayBase = ValidateTypedArray(args, scriptContext, _u("[TypedArray].prototype.slice"));
        return JavascriptArray::SliceHelper(nullptr, typedArrayBase, typedArrayBase, typedArrayBase->GetLength(), args, scriptContext);
    }

    Var TypedArrayBase::EntrySome(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("[TypedArray].prototype.some"));

        Assert(!(callInfo.Flags & CallFlags_New));
        CHAKRATEL_LANGSTATS_INC_BUILTINCOUNT(TypedArray_Prototype_some);

        TypedArrayBase* typedArrayBase = ValidateTypedArray(args, scriptContext, _u("[TypedArray].prototype.some"));

        return JavascriptArray::SomeHelper(nullptr, typedArrayBase, typedArrayBase, typedArrayBase->GetLength(), args, scriptContext);
    }

    // Comparison method used in TypedArray.prototype.sort
    template<typename T> bool TypedArrayCompareElementsHelper(JavascriptArray::CompareVarsInfo* cvInfo, const void* elem1, const void* elem2)
    {
        const T* element1 = static_cast<const T*>(elem1);
        const T* element2 = static_cast<const T*>(elem2);

        Assert(element1 != nullptr);
        Assert(element2 != nullptr);
        Assert(cvInfo != nullptr);

        const T x = *element1;
        const T y = *element2;

        if (cvInfo->compFn != nullptr)
        {
            RecyclableObject* compFn = cvInfo->compFn;
            ScriptContext* scriptContext = compFn->GetScriptContext();
            Var undefined = scriptContext->GetLibrary()->GetUndefined();
            Var retVal = nullptr;
            BEGIN_SAFE_REENTRANT_CALL(scriptContext->GetThreadContext())
            {
                retVal = CALL_FUNCTION(scriptContext->GetThreadContext(),
                            compFn, CallInfo(CallFlags_Value, 3),
                            undefined,
                            JavascriptNumber::ToVarWithCheck((double)x, scriptContext),
                            JavascriptNumber::ToVarWithCheck((double)y, scriptContext));
            }
            END_SAFE_REENTRANT_CALL

            if (TaggedInt::Is(retVal))
            {
                return TaggedInt::ToInt32(retVal) < 0;
            }

            if (JavascriptNumber::Is_NoTaggedIntCheck(retVal))
            {
                return JavascriptNumber::GetValue(retVal) < 0;
            }

            return JavascriptConversion::ToNumber_Full(retVal, scriptContext) < 0;
        }
        else // simple comparison when no user method provided
        {
            // ECMA2023 spec requires that NaN values are sorted to the end
            // when no user comparator is supplied. With a comparator, the
            // comparator must observe every pair (including NaN operands).
            if (NumberUtilities::IsNan((double)x))
            {
                return false;
            }
            if (NumberUtilities::IsNan((double)y))
            {
                return true;
            }
            if (x < y)
            {
                return true;
            }
            if (x == 0 && y == 0)
            {
                return JavascriptNumber::IsNegZero(static_cast<double>(x)) &&
                    !JavascriptNumber::IsNegZero(static_cast<double>(y));
            }
            return false;
        }
    }

    template<>
    bool TypedArrayCompareElementsHelper<int64>(JavascriptArray::CompareVarsInfo* cvInfo, const void* elem1, const void* elem2)
    {
        const int64 x = *static_cast<const int64*>(elem1);
        const int64 y = *static_cast<const int64*>(elem2);
        if (cvInfo->compFn == nullptr)
        {
            return x < y;
        }

        ScriptContext* scriptContext = cvInfo->compFn->GetScriptContext();
        RecyclableObject* compFn = cvInfo->compFn;
        Var retVal = nullptr;
        BEGIN_SAFE_REENTRANT_CALL(scriptContext->GetThreadContext())
        {
            retVal = CALL_FUNCTION(scriptContext->GetThreadContext(),
                compFn, CallInfo(CallFlags_Value, 3),
                scriptContext->GetLibrary()->GetUndefined(),
                JavascriptBigInt::CreateFromInt64(x, scriptContext),
                JavascriptBigInt::CreateFromInt64(y, scriptContext));
        }
        END_SAFE_REENTRANT_CALL

        if (TaggedInt::Is(retVal))
        {
            return TaggedInt::ToInt32(retVal) < 0;
        }
        if (JavascriptNumber::Is_NoTaggedIntCheck(retVal))
        {
            return JavascriptNumber::GetValue(retVal) < 0;
        }
        return JavascriptConversion::ToNumber_Full(retVal, scriptContext) < 0;
    }

    template<>
    bool TypedArrayCompareElementsHelper<uint64>(JavascriptArray::CompareVarsInfo* cvInfo, const void* elem1, const void* elem2)
    {
        const uint64 x = *static_cast<const uint64*>(elem1);
        const uint64 y = *static_cast<const uint64*>(elem2);
        if (cvInfo->compFn == nullptr)
        {
            return x < y;
        }

        ScriptContext* scriptContext = cvInfo->compFn->GetScriptContext();
        RecyclableObject* compFn = cvInfo->compFn;
        Var retVal = nullptr;
        BEGIN_SAFE_REENTRANT_CALL(scriptContext->GetThreadContext())
        {
            retVal = CALL_FUNCTION(scriptContext->GetThreadContext(),
                compFn, CallInfo(CallFlags_Value, 3),
                scriptContext->GetLibrary()->GetUndefined(),
                JavascriptBigInt::CreateFromUInt64(x, scriptContext),
                JavascriptBigInt::CreateFromUInt64(y, scriptContext));
        }
        END_SAFE_REENTRANT_CALL

        if (TaggedInt::Is(retVal))
        {
            return TaggedInt::ToInt32(retVal) < 0;
        }
        if (JavascriptNumber::Is_NoTaggedIntCheck(retVal))
        {
            return JavascriptNumber::GetValue(retVal) < 0;
        }
        return JavascriptConversion::ToNumber_Full(retVal, scriptContext) < 0;
    }

    // Float16Array stores raw binary16 patterns, so the generic helper
    // (which casts elements to double) does not apply. Widen both sides
    // exactly, then reuse the Number comparison semantics: NaN sorts to
    // the end and a user comparefn receives the widened Numbers.
    template<>
    bool TypedArrayCompareElementsHelper<Float16Bits>(JavascriptArray::CompareVarsInfo* cvInfo, const void* elem1, const void* elem2)
    {
        const double x = Float16::ToDouble(static_cast<const Float16Bits*>(elem1)->bits);
        const double y = Float16::ToDouble(static_cast<const Float16Bits*>(elem2)->bits);

        if (cvInfo->compFn != nullptr)
        {
            RecyclableObject* compFn = cvInfo->compFn;
            ScriptContext* scriptContext = compFn->GetScriptContext();
            Var undefined = scriptContext->GetLibrary()->GetUndefined();
            Var retVal = nullptr;
            BEGIN_SAFE_REENTRANT_CALL(scriptContext->GetThreadContext())
            {
                retVal = CALL_FUNCTION(scriptContext->GetThreadContext(),
                            compFn, CallInfo(CallFlags_Value, 3),
                            undefined,
                            JavascriptNumber::ToVarWithCheck(x, scriptContext),
                            JavascriptNumber::ToVarWithCheck(y, scriptContext));
            }
            END_SAFE_REENTRANT_CALL

            if (TaggedInt::Is(retVal))
            {
                return TaggedInt::ToInt32(retVal) < 0;
            }

            if (JavascriptNumber::Is_NoTaggedIntCheck(retVal))
            {
                return JavascriptNumber::GetValue(retVal) < 0;
            }

            return JavascriptConversion::ToNumber_Full(retVal, scriptContext) < 0;
        }
        else // simple comparison when no user method is provided
        {
            if (NumberUtilities::IsNan(x))
            {
                return false;
            }
            if (NumberUtilities::IsNan(y))
            {
                return true;
            }
            if (x < y)
            {
                return true;
            }
            if (x == 0 && y == 0)
            {
                return JavascriptNumber::IsNegZero(x) && !JavascriptNumber::IsNegZero(y);
            }
            return false;
        }
    }

    // TypedArray.prototype.sort entry point
    // Implements #sec-%typedarray%.prototype.sort from ECMA 2023 spec
    // 
    Var TypedArrayBase::EntrySort(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("[TypedArray].prototype.sort"));

        Assert(!(callInfo.Flags & CallFlags_New));
        CHAKRATEL_LANGSTATS_INC_BUILTINCOUNT(TypedArray_Prototype_sort);

        RecyclableObject* compareFn = nullptr;
        // Spec requires us to throw if comparison function is neither undefined nor callable
        if (args.Info.Count > 1 && !JavascriptOperators::IsUndefined(args[1]))
        {
            if (!JavascriptConversion::IsCallable(args[1]))
            {
                JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_NeedFunction, _u("[TypedArray].prototype.sort"));
            }

            compareFn = UnsafeVarTo<RecyclableObject>(args[1]);
        }

        // Throw if not a valid typed array
        // This step is per spec and allows us to optimise significantly below
        TypedArrayBase* typedArrayBase = ValidateTypedArray(args, scriptContext, _u("[TypedArray].prototype.sort"), true);
        uint32 length = typedArrayBase->GetLength();

        // Early return if length is 0 or 1
        if (length < 2)
        {
            return typedArrayBase;
        }

        SortScratch scratch(scriptContext, _u("Runtime"));
        byte* buffer = typedArrayBase->GetByteBuffer();

        // Spec mandates copy before sort when a compareFn is supplied. Also
        // snapshot SharedArrayBuffer storage so multi-pass radix/counting sorts
        // never observe concurrent mutations between histogram and scatter passes.
        if (compareFn != nullptr || typedArrayBase->GetArrayBuffer()->IsSharedArrayBuffer())
        {
            uint32 elementSize = typedArrayBase->GetBytesPerElement();
            uint32 byteLength = 0;
            if (UInt32Math::Mul(length, elementSize, &byteLength))
            {
                Js::Throw::FatalInternalError();
            }
            byte* list = AnewArray(scratch.alloc, byte, byteLength);
            memcpy(list, buffer, byteLength);
            // Sort the copied data
            typedArrayBase->SortHelper(list, length, compareFn, scriptContext, scratch.alloc);

            // Per ES2025 section 23.2.3.29 (SortIndexedProperties), detaching or
            // shrinking/OOB inside compareFn must not throw TypeError.
            // Re-check attachment and bounds, and reacquire the live buffer
            // pointer in case a resizable ArrayBuffer reallocated.
            if (!typedArrayBase->IsDetachedBuffer() && !typedArrayBase->IsOutOfBounds())
            {
                uint32 currentLength = typedArrayBase->GetLength();
                uint32 copyLength = min(length, currentLength);
                if (copyLength > 0)
                {
                    byte* liveBuffer = typedArrayBase->GetByteBuffer();
                    Assert(liveBuffer != nullptr);
                    memcpy(liveBuffer, list, static_cast<size_t>(copyLength) * elementSize);
                }
            }
        }
        else
        {
            // perform an in-place sort when no comparison method is provided
            typedArrayBase->SortHelper(buffer, length, nullptr, scriptContext, scratch.alloc);
        }

        return typedArrayBase;
    }

    // Same-type copy. Does not call the constructor and does not read @@species.
    // Virtual typed arrays share the element TypeId; Create builds the intrinsic instance.
    TypedArrayBase* TypedArrayBase::CreateSameType(TypedArrayBase* exemplar, uint32 length)
    {
        ScriptContext* scriptContext = exemplar->GetScriptContext();
        JavascriptLibrary* library = scriptContext->GetLibrary();
        uint32 byteLength = 0;
        if (UInt32Math::Mul(length, exemplar->GetBytesPerElement(), &byteLength) ||
            byteLength > ArrayBuffer::MaxArrayBufferLength)
        {
            JavascriptError::ThrowRangeError(scriptContext, JSERR_InvalidTypedArrayLength);
        }

        ArrayBuffer* arrayBuffer = library->CreateArrayBuffer(byteLength);
        Var created = nullptr;
        switch (exemplar->GetTypeId())
        {
        case TypeIds_Int8Array:
            created = Int8Array::Create(arrayBuffer, 0, length, library);
            break;
        case TypeIds_Uint8Array:
            created = Uint8Array::Create(arrayBuffer, 0, length, library);
            break;
        case TypeIds_Uint8ClampedArray:
            created = Uint8ClampedArray::Create(arrayBuffer, 0, length, library);
            break;
        case TypeIds_Int16Array:
            created = Int16Array::Create(arrayBuffer, 0, length, library);
            break;
        case TypeIds_Uint16Array:
            created = Uint16Array::Create(arrayBuffer, 0, length, library);
            break;
        case TypeIds_Int32Array:
            created = Int32Array::Create(arrayBuffer, 0, length, library);
            break;
        case TypeIds_Uint32Array:
            created = Uint32Array::Create(arrayBuffer, 0, length, library);
            break;
        case TypeIds_Float32Array:
            created = Float32Array::Create(arrayBuffer, 0, length, library);
            break;
        case TypeIds_Float64Array:
            created = Float64Array::Create(arrayBuffer, 0, length, library);
            break;
        case TypeIds_Float16Array:
            created = Float16Array::Create(arrayBuffer, 0, length, library);
            break;
        case TypeIds_Int64Array:
            created = Int64Array::Create(arrayBuffer, 0, length, library);
            break;
        case TypeIds_Uint64Array:
            created = Uint64Array::Create(arrayBuffer, 0, length, library);
            break;
        case TypeIds_CharArray:
            created = CharArray::Create(arrayBuffer, 0, length, library);
            break;
        case TypeIds_BoolArray:
            created = BoolArray::Create(arrayBuffer, 0, length, library);
            break;
        default:
            AssertMsg(false, "CreateSameType: unknown typed array TypeId");
            Js::Throw::FatalInternalError();
        }
        return static_cast<TypedArrayBase*>(created);
    }

    static double TypedToIntegerOrInfinity(Var value, ScriptContext* scriptContext)
    {
        JS_REENTRANCY_LOCK(jsReentLock, scriptContext->GetThreadContext());
        double integer = 0;
        JS_REENTRANT(jsReentLock, integer = JavascriptConversion::ToInteger(value, scriptContext));
        return integer;
    }

    static double TypedToNumber(Var value, ScriptContext* scriptContext)
    {
        JS_REENTRANCY_LOCK(jsReentLock, scriptContext->GetThreadContext());
        double number = 0;
        JS_REENTRANT(jsReentLock, number = JavascriptConversion::ToNumber(value, scriptContext));
        return number;
    }

    static Var TypedToBigInt(Var value, ScriptContext* scriptContext)
    {
        JS_REENTRANCY_LOCK(jsReentLock, scriptContext->GetThreadContext());
        Var bigint = nullptr;
        JS_REENTRANT(jsReentLock, bigint = JavascriptConversion::ToBigInt(value, scriptContext));
        return bigint;
    }

    // %TypedArray%.prototype.toReversed. Length 0 is a new empty array of the same type.
    Var TypedArrayBase::EntryToReversed(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("[TypedArray].prototype.toReversed"));

        Assert(!(callInfo.Flags & CallFlags_New));

        TypedArrayBase* source = ValidateTypedArray(args, scriptContext, _u("[TypedArray].prototype.toReversed"));
        uint32 length = source->GetLength();
        TypedArrayBase* result = CreateSameType(source, length);
        for (uint32 k = 0; k < length; ++k)
        {
            // DirectGetItem throws if the source detaches. Do not cache the byte buffer.
            Var value = source->DirectGetItem(length - k - 1);
            result->DirectSetItem(k, value);
        }
        return result;
    }

    // %TypedArray%.prototype.toSorted. comparefn is checked before ValidateTypedArray.
    // The new buffer is sorted in place. The source is not written back, so a detach
    // during comparefn after the copy does not throw.
    Var TypedArrayBase::EntryToSorted(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("[TypedArray].prototype.toSorted"));

        Assert(!(callInfo.Flags & CallFlags_New));

        RecyclableObject* compareFn = nullptr;
        if (args.Info.Count > 1 && !JavascriptOperators::IsUndefined(args[1]))
        {
            if (!JavascriptConversion::IsCallable(args[1]))
            {
                JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_NeedFunction, _u("[TypedArray].prototype.toSorted"));
            }
            compareFn = UnsafeVarTo<RecyclableObject>(args[1]);
        }

        TypedArrayBase* source = ValidateTypedArray(args, scriptContext, _u("[TypedArray].prototype.toSorted"));
        uint32 length = source->GetLength();
        TypedArrayBase* result = CreateSameType(source, length);

        if (length > 0)
        {
            // CreateArrayBuffer can run finalizers. Re-check before touching bytes.
            if (source->IsDetachedBuffer())
            {
                JavascriptError::ThrowTypeError(scriptContext, JSERR_DetachedTypedArray, _u("[TypedArray].prototype.toSorted"));
            }
            uint32 byteLength = 0;
            if (UInt32Math::Mul(length, source->GetBytesPerElement(), &byteLength))
            {
                Js::Throw::FatalInternalError();
            }
            memcpy(result->GetByteBuffer(), source->GetByteBuffer(), byteLength);
        }

        if (length >= 2)
        {
            // SortHelper's mergesort allocates on this arena; SortScratch releases
            // it back to ScriptContext on both normal return and throw.
            SortScratch scratch(scriptContext, _u("toSorted"));
            result->SortHelper(result->GetByteBuffer(), length, compareFn, scriptContext, scratch.alloc);
        }
        return result;
    }

    // %TypedArray%.prototype.with. Order: ToInteger, negative index relative
    // to the captured length, ToNumber, then IsValidIntegerIndex against the
    // live length. ToNumber always runs; its throw wins. The copy is later.
    Var TypedArrayBase::EntryWith(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("[TypedArray].prototype.with"));

        Assert(!(callInfo.Flags & CallFlags_New));

        TypedArrayBase* source = ValidateTypedArray(args, scriptContext, _u("[TypedArray].prototype.with"));
        uint32 length = source->GetLength();
        Var indexValue = args.Info.Count > 1 ? args[1] : scriptContext->GetLibrary()->GetUndefined();
        double relative = TypedToIntegerOrInfinity(indexValue, scriptContext);
        double actualIndex = relative >= 0
            ? relative
            : static_cast<double>(length) + relative;

        Var value = args.Info.Count > 2 ? args[2] : scriptContext->GetLibrary()->GetUndefined();
        Var convertedValue = nullptr;
        if (source->IsBigIntElementType())
        {
            // ES2023 %TypedArray%.prototype.with step 7: BigInt content uses
            // ToBigInt, not ToNumber. The conversion runs before the live
            // index check and before the copy.
            convertedValue = TypedToBigInt(value, scriptContext);
        }
        else
        {
            double numeric = TypedToNumber(value, scriptContext);
            convertedValue = JavascriptNumber::ToVarNoCheck(numeric, scriptContext);
        }

        // The value conversion can grow or shrink the buffer. The positive
        // index is not clamped to the captured length; validity is checked
        // against the current element length.
        uint32 currentLength = source->GetLength();
        if (source->IsDetachedBuffer() || actualIndex < 0 || actualIndex >= static_cast<double>(currentLength))
        {
            JavascriptError::ThrowRangeError(scriptContext, JSERR_InvalidTypedArrayIndex);
        }
        uint32 actual = static_cast<uint32>(actualIndex);
        TypedArrayBase* result = CreateSameType(source, length);
        for (uint32 k = 0; k < length; ++k)
        {
            if (k == actual)
            {
                result->DirectSetItem(k, convertedValue);
            }
            else
            {
                result->DirectSetItem(k, source->DirectGetItem(k));
            }
        }
        return result;
    }

    Var TypedArrayBase::EntryValues(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));
        CHAKRATEL_LANGSTATS_INC_BUILTINCOUNT(TypedArray_Prototype_values);

        return GetKeysEntriesValuesHelper(args, scriptContext, _u("[TypedArray].prototype.values"), JavascriptArrayIteratorKind::Value);
    }

    namespace
    {
        bool EqualsAsciiLiteral(JavascriptString* str, const char16* literal, charcount_t literalLen)
        {
            if (str->GetLength() != literalLen)
            {
                return false;
            }
            const char16* chars = str->GetString();
            for (charcount_t i = 0; i < literalLen; ++i)
            {
                if (chars[i] != literal[i])
                {
                    return false;
                }
            }
            return true;
        }

        // ES2026 ValidateUint8Array + mutability gate for setFrom* methods.
        // Does NOT check detached/OOB yet so options property getters run first per spec.
        TypedArrayBase* ValidateUint8ArrayReceiver(
            Var thisArg,
            ScriptContext* scriptContext,
            const char16* apiName,
            bool requireMutable)
        {
            TypedArrayBase* ta = JavascriptOperators::TryFromVar<TypedArrayBase>(thisArg);
            if (ta == nullptr || ta->GetTypeId() != TypeIds_Uint8Array)
            {
                JavascriptError::ThrowTypeError(scriptContext, JSERR_This_NeedTypedArray);
            }
            if (requireMutable && IsImmutableBuffer(ta->GetArrayBuffer()))
            {
                JavascriptError::ThrowTypeError(scriptContext, JSERR_NeedArrayBufferObject, apiName);
            }
            return ta;
        }

        RecyclableObject* GetCodecOptionsObject(
            Var optionsArg,
            ScriptContext* scriptContext,
            const char16* apiName)
        {
            if (JavascriptOperators::IsUndefined(optionsArg))
            {
                return nullptr;
            }
            if (!JavascriptOperators::IsObject(optionsArg))
            {
                JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_NeedObject, apiName);
            }
            return VarTo<RecyclableObject>(optionsArg);
        }

        uint8_t ReadAlphabetOption(
            RecyclableObject* opts,
            ScriptContext* scriptContext,
            const char16* apiName)
        {
            if (opts == nullptr)
            {
                return 0;
            }
            PropertyId propId = scriptContext->GetOrAddPropertyIdTracked(_u("alphabet"));
            Var val = JavascriptOperators::GetProperty(opts, propId, scriptContext);
            if (JavascriptOperators::IsUndefined(val))
            {
                return 0;
            }
            if (!VarIs<JavascriptString>(val))
            {
                JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_Invalid, apiName);
            }
            JavascriptString* str = UnsafeVarTo<JavascriptString>(val);
            if (EqualsAsciiLiteral(str, _u("base64"), 6))
            {
                return 0;
            }
            if (EqualsAsciiLiteral(str, _u("base64url"), 9))
            {
                return 1;
            }
            JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_Invalid, apiName);
        }

        uint8_t ReadOmitPaddingOption(RecyclableObject* opts, ScriptContext* scriptContext)
        {
            if (opts == nullptr)
            {
                return 0;
            }
            PropertyId propId = scriptContext->GetOrAddPropertyIdTracked(_u("omitPadding"));
            Var val = JavascriptOperators::GetProperty(opts, propId, scriptContext);
            return JavascriptConversion::ToBoolean(val, scriptContext) ? 1 : 0;
        }

        uint8_t ReadLastChunkHandlingOption(
            RecyclableObject* opts,
            ScriptContext* scriptContext,
            const char16* apiName)
        {
            if (opts == nullptr)
            {
                return ZIG_U8A_LAST_LOOSE;
            }
            PropertyId propId = scriptContext->GetOrAddPropertyIdTracked(_u("lastChunkHandling"));
            Var val = JavascriptOperators::GetProperty(opts, propId, scriptContext);
            if (JavascriptOperators::IsUndefined(val))
            {
                return ZIG_U8A_LAST_LOOSE;
            }
            if (!VarIs<JavascriptString>(val))
            {
                JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_Invalid, apiName);
            }
            JavascriptString* str = UnsafeVarTo<JavascriptString>(val);
            if (EqualsAsciiLiteral(str, _u("loose"), 5))
            {
                return ZIG_U8A_LAST_LOOSE;
            }
            if (EqualsAsciiLiteral(str, _u("strict"), 6))
            {
                return ZIG_U8A_LAST_STRICT;
            }
            if (EqualsAsciiLiteral(str, _u("stop-before-partial"), 19))
            {
                return ZIG_U8A_LAST_STOP_BEFORE_PARTIAL;
            }
            JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_Invalid, apiName);
        }

        Var SizeToNumberVar(size_t value, ScriptContext* scriptContext)
        {
            if (value <= MAXUINT32)
            {
                return JavascriptNumber::ToVar(static_cast<uint32>(value), scriptContext);
            }
            return JavascriptNumber::ToVar(static_cast<uint64>(value), scriptContext);
        }

        Var CreateDecodeResultObject(
            ScriptContext* scriptContext,
            size_t readCount,
            size_t writtenCount)
        {
            DynamicObject* result = scriptContext->GetLibrary()->CreateObject();
            PropertyId readId = scriptContext->GetOrAddPropertyIdTracked(_u("read"));
            PropertyId writtenId = scriptContext->GetOrAddPropertyIdTracked(_u("written"));
            PropertyDescriptor descriptor;
            descriptor.SetWritable(true);
            descriptor.SetEnumerable(true);
            descriptor.SetConfigurable(true);

            descriptor.SetValue(SizeToNumberVar(readCount, scriptContext));
            if (!JavascriptObject::DefineOwnPropertyHelper(result, readId, descriptor, scriptContext))
            {
                JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_Invalid, _u("CreateDataProperty"));
            }
            descriptor.SetValue(SizeToNumberVar(writtenCount, scriptContext));
            if (!JavascriptObject::DefineOwnPropertyHelper(result, writtenId, descriptor, scriptContext))
            {
                JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_Invalid, _u("CreateDataProperty"));
            }
            return result;
        }

        uint8_t InvokeDecode(
            bool isHex,
            const char16* srcPtr,
            size_t srcLen,
            uint8_t* dstPtr,
            size_t dstCap,
            uint8_t urlAlphabet,
            uint8_t lastChunkMode,
            size_t* outRead,
            size_t* outWritten)
        {
            const uint16_t* u16Ptr = reinterpret_cast<const uint16_t*>(srcPtr);
            if (isHex)
            {
                return zig_u8a_decode_hex(u16Ptr, srcLen, dstPtr, dstCap, outRead, outWritten);
            }
            return zig_u8a_decode_base64(
                u16Ptr,
                srcLen,
                dstPtr,
                dstCap,
                urlAlphabet,
                lastChunkMode,
                outRead,
                outWritten);
        }

        Var DecodeToNewUint8Array(
            ScriptContext* scriptContext,
            JavascriptString* inputStr,
            bool isHex,
            uint8_t urlAlphabet,
            uint8_t lastChunkMode,
            const char16* syntaxErrMsg)
        {
            Var created = nullptr;
            ENTER_PINNED_SCOPE(JavascriptString, str);
            str = inputStr;

            const char16* srcPtr = str->GetString();
            size_t srcLen = str->GetLength();
            size_t maxDecoded = isHex ? (srcLen / 2) : zig_u8a_decode_base64_max_len(srcLen);

            uint8_t stackBuf[1024];
            if (maxDecoded <= sizeof(stackBuf))
            {
                size_t readCount = 0;
                size_t writtenCount = 0;
                uint8_t status = InvokeDecode(
                    isHex,
                    srcPtr,
                    srcLen,
                    stackBuf,
                    sizeof(stackBuf),
                    urlAlphabet,
                    lastChunkMode,
                    &readCount,
                    &writtenCount);
                if (status != ZIG_U8A_OK)
                {
                    JavascriptError::ThrowSyntaxError(scriptContext, JSERR_UnicodeRegExpRangeContainsCharClass, syntaxErrMsg);
                }
                if (writtenCount > ArrayBuffer::MaxArrayBufferLength)
                {
                    JavascriptError::ThrowRangeError(scriptContext, JSERR_InvalidTypedArrayLength);
                }
                ENTER_PINNED_SCOPE(ArrayBuffer, ab);
                ab = scriptContext->GetLibrary()->CreateArrayBuffer(static_cast<uint32>(writtenCount));
                if (writtenCount > 0)
                {
                    memcpy(ab->GetBuffer(), stackBuf, writtenCount);
                }
                created = Uint8Array::Create(ab, 0, static_cast<uint32>(writtenCount), scriptContext->GetLibrary());
                LEAVE_PINNED_SCOPE();
            }
            else
            {
                // Pass 1 validates the input and computes the exact output size
                // before allocating, preserving ES2026 FromHex/FromBase64 error
                // ordering (SyntaxError before AllocateTypedArray).
                size_t readCount = 0;
                size_t writtenCount = 0;
                uint8_t status = InvokeDecode(
                    isHex,
                    srcPtr,
                    srcLen,
                    nullptr,
                    SIZE_MAX,
                    urlAlphabet,
                    lastChunkMode,
                    &readCount,
                    &writtenCount);
                if (status != ZIG_U8A_OK)
                {
                    JavascriptError::ThrowSyntaxError(scriptContext, JSERR_UnicodeRegExpRangeContainsCharClass, syntaxErrMsg);
                }
                if (writtenCount > ArrayBuffer::MaxArrayBufferLength)
                {
                    JavascriptError::ThrowRangeError(scriptContext, JSERR_InvalidTypedArrayLength);
                }
                ENTER_PINNED_SCOPE(ArrayBuffer, ab);
                ab = scriptContext->GetLibrary()->CreateArrayBuffer(static_cast<uint32>(writtenCount));
                // Re-read srcPtr after CreateArrayBuffer (which may run GC; str is pinned).
                srcPtr = str->GetString();
                uint8_t* dstPtr = (writtenCount > 0) ? ab->GetBuffer() : nullptr;
                if (isHex)
                {
                    // Hex output length is srcLen / 2 and pass 1 already validated
                    // the immutable string; decode without revalidating every pair.
                    AssertOrFailFast(srcLen == writtenCount * 2);
                    zig_u8a_decode_hex_validated(
                        reinterpret_cast<const uint16_t*>(srcPtr),
                        srcLen,
                        dstPtr);
                }
                else
                {
                    size_t readCount2 = 0;
                    size_t writtenCount2 = 0;
                    uint8_t status2 = InvokeDecode(
                        isHex,
                        srcPtr,
                        srcLen,
                        dstPtr,
                        writtenCount,
                        urlAlphabet,
                        lastChunkMode,
                        &readCount2,
                        &writtenCount2);
                    AssertOrFailFast(status2 == ZIG_U8A_OK && writtenCount2 == writtenCount);
                }
                created = Uint8Array::Create(ab, 0, static_cast<uint32>(writtenCount), scriptContext->GetLibrary());
                LEAVE_PINNED_SCOPE();
            }

            LEAVE_PINNED_SCOPE();
            return created;
        }

        // Ownership & GC lifetime record (doc/memory-management.md section 3):
        //   Resource: `char16[charLen + 1]` leaf buffer allocated via `RecyclerNewArrayLeaf`
        //     from `scriptContext->GetRecycler()`, transferred to `JavascriptString::NewWithBuffer`.
        //   Bounds & pinning: `typedArray` is validated non-detached/in-bounds and `outLen` is
        //     range-checked against `MaxCharLength` and `(1u << 30)` before allocation; `pinnedTa`
        //     is pinned via `ENTER_PINNED_SCOPE` across `RecyclerNewArrayLeaf` and `GetByteBuffer()`
        //     is read after allocation. No JS callbacks occur after entry validation.
        Var EncodeFromUint8Array(
            TypedArrayBase* typedArray,
            ScriptContext* scriptContext,
            bool isHex,
            uint8_t urlAlphabet,
            uint8_t omitPadding,
            const char16* apiName)
        {
            if (typedArray->IsDetachedBuffer() || typedArray->IsOutOfBounds())
            {
                JavascriptError::ThrowTypeError(scriptContext, JSERR_DetachedTypedArray, apiName);
            }

            uint32 byteLen = typedArray->GetByteLength();
            if (byteLen == 0)
            {
                return scriptContext->GetLibrary()->GetEmptyString();
            }

            size_t outLen = isHex
                ? (static_cast<size_t>(byteLen) * 2)
                : zig_u8a_encode_base64_len(byteLen, omitPadding);
            if (!IsValidCharCount(outLen) || (outLen + 1) >= (1u << 30))
            {
                JavascriptError::ThrowRangeError(scriptContext, JSERR_OutOfBoundString);
            }

            const charcount_t charLen = static_cast<charcount_t>(outLen);
            Var result = nullptr;
            ENTER_PINNED_SCOPE(TypedArrayBase, pinnedTa);
            pinnedTa = typedArray;
            char16* dst = RecyclerNewArrayLeaf(scriptContext->GetRecycler(), char16, charLen + 1);
            uint16_t* dstPtr = reinterpret_cast<uint16_t*>(dst);
            const uint8_t* srcPtr = pinnedTa->GetByteBuffer();
            if (isHex)
            {
                zig_u8a_encode_hex(srcPtr, byteLen, dstPtr);
            }
            else
            {
                size_t writtenChars = zig_u8a_encode_base64(srcPtr, byteLen, dstPtr, urlAlphabet, omitPadding);
                AssertOrFailFast(writtenChars == outLen);
            }
            dst[charLen] = _u('\0');
            result = JavascriptString::NewWithBuffer(dst, charLen, scriptContext);
            LEAVE_PINNED_SCOPE();
            return result;
        }

        Var SetFromStringToUint8Array(
            ScriptContext* scriptContext,
            const Arguments& args,
            bool hasOptions,
            bool isHex,
            const char16* apiName,
            const char16* syntaxErrMsg)
        {
            Var result = nullptr;
            ENTER_PINNED_SCOPE(TypedArrayBase, ta);
            ta = ValidateUint8ArrayReceiver(args[0], scriptContext, apiName, /*requireMutable*/ true);

            if (args.Info.Count < 2 || !VarIs<JavascriptString>(args[1]))
            {
                JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_Invalid, apiName);
            }

            ENTER_PINNED_SCOPE(JavascriptString, str);
            str = UnsafeVarTo<JavascriptString>(args[1]);

            uint8_t urlAlphabet = 0;
            uint8_t lastChunkMode = ZIG_U8A_LAST_LOOSE;
            if (hasOptions)
            {
                Var optionsArg = (args.Info.Count > 2) ? args[2] : scriptContext->GetLibrary()->GetUndefined();
                RecyclableObject* opts = GetCodecOptionsObject(optionsArg, scriptContext, apiName);
                urlAlphabet = ReadAlphabetOption(opts, scriptContext, apiName);
                lastChunkMode = ReadLastChunkHandlingOption(opts, scriptContext, apiName);
            }

            if (ta->IsDetachedBuffer() || ta->IsOutOfBounds())
            {
                JavascriptError::ThrowTypeError(scriptContext, JSERR_DetachedTypedArray, apiName);
            }

            const char16* srcPtr = str->GetString();
            size_t srcLen = str->GetLength();
            uint32 dstCap = ta->GetByteLength();
            uint8_t* dstPtr = (dstCap > 0) ? ta->GetByteBuffer() : nullptr;

            size_t readCount = 0;
            size_t writtenCount = 0;
            uint8_t status = InvokeDecode(
                isHex,
                srcPtr,
                srcLen,
                dstPtr,
                dstCap,
                urlAlphabet,
                lastChunkMode,
                &readCount,
                &writtenCount);
            if (status != ZIG_U8A_OK)
            {
                JavascriptError::ThrowSyntaxError(scriptContext, JSERR_UnicodeRegExpRangeContainsCharClass, syntaxErrMsg);
            }

            result = CreateDecodeResultObject(scriptContext, readCount, writtenCount);
            LEAVE_PINNED_SCOPE();
            LEAVE_PINNED_SCOPE();
            return result;
        }
    }

    Var TypedArrayBase::EntryFromBase64(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        RUNTIME_ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AssertOrFailFast(!(callInfo.Flags & CallFlags_New));
        AssertOrFailFast(args.Info.Count > 0);

        const char16* apiName = _u("Uint8Array.fromBase64");
        if (args.Info.Count < 2 || !VarIs<JavascriptString>(args[1]))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_Invalid, apiName);
        }

        Var result = nullptr;
        ENTER_PINNED_SCOPE(JavascriptString, str);
        str = UnsafeVarTo<JavascriptString>(args[1]);
        Var optionsArg = (args.Info.Count > 2) ? args[2] : scriptContext->GetLibrary()->GetUndefined();
        RecyclableObject* opts = GetCodecOptionsObject(optionsArg, scriptContext, apiName);
        uint8_t urlAlphabet = ReadAlphabetOption(opts, scriptContext, apiName);
        uint8_t lastChunkMode = ReadLastChunkHandlingOption(opts, scriptContext, apiName);
        result = DecodeToNewUint8Array(
            scriptContext,
            str,
            /*isHex*/ false,
            urlAlphabet,
            lastChunkMode,
            _u("Uint8Array.fromBase64: invalid base64 input"));
        LEAVE_PINNED_SCOPE();
        return result;
    }

    Var TypedArrayBase::EntryFromHex(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        RUNTIME_ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AssertOrFailFast(!(callInfo.Flags & CallFlags_New));
        AssertOrFailFast(args.Info.Count > 0);

        const char16* apiName = _u("Uint8Array.fromHex");
        if (args.Info.Count < 2 || !VarIs<JavascriptString>(args[1]))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_Invalid, apiName);
        }

        return DecodeToNewUint8Array(
            scriptContext,
            UnsafeVarTo<JavascriptString>(args[1]),
            /*isHex*/ true,
            /*urlAlphabet*/ 0,
            /*lastChunkMode*/ 0,
            _u("Uint8Array.fromHex: invalid hex input"));
    }

    Var TypedArrayBase::EntryToBase64(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        RUNTIME_ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AssertOrFailFast(!(callInfo.Flags & CallFlags_New));
        AssertOrFailFast(args.Info.Count > 0);

        const char16* apiName = _u("Uint8Array.prototype.toBase64");
        Var result = nullptr;
        ENTER_PINNED_SCOPE(TypedArrayBase, ta);
        ta = ValidateUint8ArrayReceiver(args[0], scriptContext, apiName, /*requireMutable*/ false);
        Var optionsArg = (args.Info.Count > 1) ? args[1] : scriptContext->GetLibrary()->GetUndefined();
        RecyclableObject* opts = GetCodecOptionsObject(optionsArg, scriptContext, apiName);
        uint8_t urlAlphabet = ReadAlphabetOption(opts, scriptContext, apiName);
        uint8_t omitPadding = ReadOmitPaddingOption(opts, scriptContext);
        result = EncodeFromUint8Array(ta, scriptContext, /*isHex*/ false, urlAlphabet, omitPadding, apiName);
        LEAVE_PINNED_SCOPE();
        return result;
    }

    Var TypedArrayBase::EntrySetFromBase64(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        RUNTIME_ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AssertOrFailFast(!(callInfo.Flags & CallFlags_New));
        AssertOrFailFast(args.Info.Count > 0);

        return SetFromStringToUint8Array(
            scriptContext,
            args,
            /*hasOptions*/ true,
            /*isHex*/ false,
            _u("Uint8Array.prototype.setFromBase64"),
            _u("Uint8Array.prototype.setFromBase64: invalid base64 input"));
    }

    Var TypedArrayBase::EntryToHex(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        RUNTIME_ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AssertOrFailFast(!(callInfo.Flags & CallFlags_New));
        AssertOrFailFast(args.Info.Count > 0);

        const char16* apiName = _u("Uint8Array.prototype.toHex");
        TypedArrayBase* ta = ValidateUint8ArrayReceiver(args[0], scriptContext, apiName, /*requireMutable*/ false);
        return EncodeFromUint8Array(ta, scriptContext, /*isHex*/ true, 0, 0, apiName);
    }

    Var TypedArrayBase::EntrySetFromHex(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        RUNTIME_ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AssertOrFailFast(!(callInfo.Flags & CallFlags_New));
        AssertOrFailFast(args.Info.Count > 0);

        return SetFromStringToUint8Array(
            scriptContext,
            args,
            /*hasOptions*/ false,
            /*isHex*/ true,
            _u("Uint8Array.prototype.setFromHex"),
            _u("Uint8Array.prototype.setFromHex: invalid hex input"));
    }

    BOOL TypedArrayBase::GetDiagValueString(StringBuilder<ArenaAllocator>* stringBuilder, ScriptContext* requestContext)
    {
        ENTER_PINNED_SCOPE(JavascriptString, toStringResult);
        toStringResult = JavascriptObject::ToStringInternal(this, requestContext);
        stringBuilder->Append(toStringResult->GetString(), toStringResult->GetLength());
        LEAVE_PINNED_SCOPE();
        return TRUE;
    }

    BOOL TypedArrayBase::GetDiagTypeString(StringBuilder<ArenaAllocator>* stringBuilder, ScriptContext* requestContext)
    {
        switch(GetTypeId())
        {
        case TypeIds_Int8Array:
            stringBuilder->AppendCppLiteral(_u("Object, (Int8Array)"));
            break;

        case TypeIds_Uint8Array:
            stringBuilder->AppendCppLiteral(_u("Object, (Uint8Array)"));
            break;

        case TypeIds_Uint8ClampedArray:
            stringBuilder->AppendCppLiteral(_u("Object, (Uint8ClampedArray)"));
            break;

        case TypeIds_Int16Array:
            stringBuilder->AppendCppLiteral(_u("Object, (Int16Array)"));
            break;

        case TypeIds_Uint16Array:
            stringBuilder->AppendCppLiteral(_u("Object, (Uint16Array)"));
            break;

        case TypeIds_Int32Array:
            stringBuilder->AppendCppLiteral(_u("Object, (Int32Array)"));
            break;

        case TypeIds_Uint32Array:
            stringBuilder->AppendCppLiteral(_u("Object, (Uint32Array)"));
            break;

        case TypeIds_Float32Array:
            stringBuilder->AppendCppLiteral(_u("Object, (Float32Array)"));
            break;

        case TypeIds_Float64Array:
            stringBuilder->AppendCppLiteral(_u("Object, (Float64Array)"));
            break;

        case TypeIds_Float16Array:
            stringBuilder->AppendCppLiteral(_u("Object, (Float16Array)"));
            break;

        case TypeIds_Int64Array:
            stringBuilder->AppendCppLiteral(_u("Object, (BigInt64Array)"));
            break;

        case TypeIds_Uint64Array:
            stringBuilder->AppendCppLiteral(_u("Object, (BigUint64Array)"));
            break;

        default:
            Assert(false);
            stringBuilder->AppendCppLiteral(_u("Object"));
            break;
        }

        return TRUE;
    }

    bool TypedArrayBase::TryGetLengthForOptimizedTypedArray(const Var var, uint32 *const lengthRef, TypeId *const typeIdRef)
    {
        Assert(var);
        Assert(lengthRef);
        Assert(typeIdRef);

        if(!VarIs<RecyclableObject>(var))
        {
            return false;
        }

        const TypeId typeId = VarTo<RecyclableObject>(var)->GetTypeId();
        switch(typeId)
        {
            case TypeIds_Int8Array:
            case TypeIds_Uint8Array:
            case TypeIds_Uint8ClampedArray:
            case TypeIds_Int16Array:
            case TypeIds_Uint16Array:
            case TypeIds_Int32Array:
            case TypeIds_Uint32Array:
            case TypeIds_Float32Array:
            case TypeIds_Float64Array:
                Assert(ValueType::FromTypeId(typeId,false).IsOptimizedTypedArray());
                *lengthRef = VarTo<TypedArrayBase>(var)->GetLength();
                *typeIdRef = typeId;
                return true;
        }

        Assert(!ValueType::FromTypeId(typeId,false).IsOptimizedTypedArray());
        return false;
    }

    _Use_decl_annotations_ BOOL TypedArrayBase::ValidateIndexAndDirectSetItem(Js::Var index, Js::Var value, bool * isNumericIndex)
    {
        bool skipSetItem = false;
        bool indexOutOfBounds = false;
        uint32 indexToSet = ValidateAndReturnIndex(index, &skipSetItem, isNumericIndex, &indexOutOfBounds);

        // If index is not numeric, goto [[Set]] property path
        if (*isNumericIndex)
        {
            // [[Set]] step 1.b.ii: canonical numeric assignment to an
            // immutable view reports failure before value conversion.
            if (IsImmutableBuffer(GetArrayBuffer()))
            {
                return FALSE;
            }
            if (!skipSetItem)
            {
                return DirectSetItem(indexToSet, value);
            }
            // TypedArraySetElement converts the value first (observable user
            // code) and only then rechecks the index: an index that is out of
            // bounds now may become valid while the conversion grows the
            // buffer, in which case the store happens. Non-canonical indices
            // (negative, -0, fractional) can never become valid and only run
            // the conversion.
            return indexOutOfBounds ?
                DirectSetItem(indexToSet, value) :
                DirectSetItemNoSet(indexToSet, value);
        }
        else
        {
            return TRUE;
        }
    }

    // Validate the index used for typed arrays with below rules:
    // 1. if numeric string, let sIndex = ToNumber(index) :
    //    a. if sIndex is not integer, skip set operation
    //    b. if sIndex == -0, skip set operation
    //    c. if sIndex < 0 or sIndex >= length, skip set operation
    //    d. else return sIndex and perform set operation
    // 2. if tagged int, let nIndex = untag(index) :
    //    a. if nIndex < 0 or nIndex >= length, skip set operation
    // 3. else:
    //    a. if index is not integer, skip set operation
    //    b. if index < 0 or index >= length, skip set operation
    //    NOTE: if index == -0, it is treated as 0 and perform set operation
    //          as per 7.1.12.1 of ES6 spec 7.1.12.1 ToString Applied to the Number Type
    // A canonical non-negative integer that is only out of *bounds* (case
    // 1.c / 2.a / 3.b with a non-negative integral index) also sets
    // indexOutOfBounds: its value conversion runs first and the store is
    // retried against the post-conversion length.
    _Use_decl_annotations_ uint32 TypedArrayBase::ValidateAndReturnIndex(Js::Var index, bool * skipOperation, bool * isNumericIndex, bool * indexOutOfBounds)
    {
        *skipOperation = false;
        *isNumericIndex = true;
        *indexOutOfBounds = false;
        uint32 length = GetLength();

        if (TaggedInt::Is(index))
        {
            int32 indexInt = TaggedInt::ToInt32(index);
            *skipOperation = (indexInt < 0 || (uint32)indexInt >= length);
            *indexOutOfBounds = *skipOperation && indexInt >= 0;
            return (uint32)indexInt;
        }
        else
        {
            double dIndexValue = 0;
            if (VarIs<JavascriptString>(index))
            {
                if (JavascriptConversion::CanonicalNumericIndexString(VarTo<JavascriptString>(index), &dIndexValue, GetScriptContext()))
                {
                    if (JavascriptNumber::IsNegZero(dIndexValue))
                    {
                        *skipOperation = true;
                        return 0;
                    }
                    // If this is numeric index embedded in string, perform regular numeric index checks below
                }
                else
                {
                    // not numeric index, go the [[Set]] path to add as string property
                    *isNumericIndex = false;
                    return 0;
                }
            }
            else
            {
                // JavascriptNumber::Is_NoTaggedIntCheck(index)
                dIndexValue = JavascriptNumber::GetValue(index);
            }

            // OK to lose data because we want to verify ToInteger().
            // Range-check in double space first: the uint32 cast is UB
            // outside [0, 2^32-1] and clang 22 folds the round-trip check
            // below to true, so a[2^32] wrapped to element 0 and wrote it.
            if (!(dIndexValue >= 0.0 && dIndexValue <= 4294967295.0))
            {
                *skipOperation = true;
                return 0;
            }
            uint32 uint32Index = (uint32)dIndexValue;

            // IsInteger()
            if ((double)uint32Index != dIndexValue)
            {
                *skipOperation = true;
            }
            // index >= length
            else if (uint32Index >= GetLength())
            {
                *skipOperation = true;
                *indexOutOfBounds = true;
            }
            return uint32Index;
        }
    }

    // static
    JavascriptFunction* TypedArrayBase::GetDefaultConstructor(Var object, ScriptContext* scriptContext)
    {
        switch (JavascriptOperators::GetTypeId(object))
        {
        case TypeId::TypeIds_Int8Array:
            return scriptContext->GetLibrary()->GetInt8ArrayConstructor();
        case TypeId::TypeIds_Uint8Array:
            return scriptContext->GetLibrary()->GetUint8ArrayConstructor();
        case TypeId::TypeIds_Uint8ClampedArray:
            return scriptContext->GetLibrary()->GetUint8ClampedArrayConstructor();
        case TypeId::TypeIds_Int16Array:
            return scriptContext->GetLibrary()->GetInt16ArrayConstructor();
        case TypeId::TypeIds_Uint16Array:
            return scriptContext->GetLibrary()->GetUint16ArrayConstructor();
        case TypeId::TypeIds_Int32Array:
            return scriptContext->GetLibrary()->GetInt32ArrayConstructor();
        case TypeId::TypeIds_Uint32Array:
            return scriptContext->GetLibrary()->GetUint32ArrayConstructor();
        case TypeId::TypeIds_Float32Array:
            return scriptContext->GetLibrary()->GetFloat32ArrayConstructor();
        case TypeId::TypeIds_Float64Array:
            return scriptContext->GetLibrary()->GetFloat64ArrayConstructor();
        case TypeId::TypeIds_Float16Array:
            return scriptContext->GetLibrary()->GetFloat16ArrayConstructor();
        case TypeId::TypeIds_Int64Array:
            return scriptContext->GetLibrary()->GetBigInt64ArrayConstructor();
        case TypeId::TypeIds_Uint64Array:
            return scriptContext->GetLibrary()->GetBigUint64ArrayConstructor();
        default:
            Assert(UNREACHED);
            return nullptr;
        }
    }

    Var TypedArrayBase::FindMinOrMax(Js::ScriptContext * scriptContext, TypeId typeId, bool findMax)
    {
        if (this->IsDetachedBuffer()) // 9.4.5.8 IntegerIndexedElementGet
        {
            JavascriptError::ThrowTypeError(GetScriptContext(), JSERR_DetachedTypedArray);
        }

        switch (typeId)
        {
        case TypeIds_Int8Array:
            return this->FindMinOrMax<int8, false>(scriptContext, findMax);

        case TypeIds_Uint8Array:
        case TypeIds_Uint8ClampedArray:
            return this->FindMinOrMax<uint8, false>(scriptContext, findMax);

        case TypeIds_Int16Array:
            return this->FindMinOrMax<int16, false>(scriptContext, findMax);

        case TypeIds_Uint16Array:
            return this->FindMinOrMax<uint16, false>(scriptContext, findMax);

        case TypeIds_Int32Array:
            return this->FindMinOrMax<int32, false>(scriptContext, findMax);

        case TypeIds_Uint32Array:
            return this->FindMinOrMax<uint32, false>(scriptContext, findMax);

        case TypeIds_Float32Array:
            return this->FindMinOrMax<float, true>(scriptContext, findMax);

        case TypeIds_Float64Array:
            return this->FindMinOrMax<double, true>(scriptContext, findMax);

        case TypeIds_Float16Array:
        {
            // Widen each element exactly, then reuse the double NaN/-0
            // semantics. Kept inline because Float16Bits is a storage
            // struct, not an arithmetic type.
            Float16Bits* typedBuffer = (Float16Bits*)this->buffer;
            uint len = this->GetLength();
            Assert(sizeof(Float16Bits) + GetByteOffset() <= GetArrayBuffer()->GetByteLength());
            double currentRes = Float16::ToDouble(typedBuffer[0].bits);
            for (uint i = 0; i < len; i++)
            {
                Assert((i + 1) * sizeof(Float16Bits) + GetByteOffset() <= GetArrayBuffer()->GetByteLength());
                double compare = Float16::ToDouble(typedBuffer[i].bits);
                if (JavascriptNumber::IsNan(compare))
                {
                    return scriptContext->GetLibrary()->GetNaN();
                }
                if (findMax ? currentRes < compare : currentRes > compare ||
                    (compare == 0 && Js::JavascriptNumber::IsNegZero(currentRes)))
                {
                    currentRes = compare;
                }
            }
            return Js::JavascriptNumber::ToVarNoCheck(currentRes, scriptContext);
        }

        default:
            AssertMsg(false, "Unsupported array for fast path");
            return nullptr;
        }
    }

    template<typename T, bool checkNaNAndNegZero>
    Var TypedArrayBase::FindMinOrMax(Js::ScriptContext * scriptContext, bool findMax)
    {
        T* typedBuffer = (T*)this->buffer;
        uint len = this->GetLength();

        Assert(sizeof(T)+GetByteOffset() <= GetArrayBuffer()->GetByteLength());
        T currentRes = typedBuffer[0];
        for (uint i = 0; i < len; i++)
        {
            Assert((i + 1) * sizeof(T)+GetByteOffset() <= GetArrayBuffer()->GetByteLength());
            T compare = typedBuffer[i];
            if (checkNaNAndNegZero && JavascriptNumber::IsNan(double(compare)))
            {
                return scriptContext->GetLibrary()->GetNaN();
            }
            if (findMax ? currentRes < compare : currentRes > compare ||
                (checkNaNAndNegZero && compare == 0 && Js::JavascriptNumber::IsNegZero(double(currentRes))))
            {
                currentRes = compare;
            }
        }
        return Js::JavascriptNumber::ToVarNoCheck(currentRes, scriptContext);
    }

    // static
    TypedArrayBase * TypedArrayBase::ValidateTypedArray(Arguments &args, ScriptContext *scriptContext, LPCWSTR apiName, bool writeAccess)
    {
        if (args.Info.Count == 0)
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_This_NeedTypedArray);
        }

        return ValidateTypedArray(args[0], scriptContext, apiName, writeAccess);
    }

    // static
    TypedArrayBase* TypedArrayBase::ValidateTypedArray(Var aValue, ScriptContext *scriptContext, LPCWSTR apiName, bool writeAccess)
    {
        TypedArrayBase *typedArrayBase = JavascriptOperators::TryFromVar<Js::TypedArrayBase>(aValue);
        if (!typedArrayBase)
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_This_NeedTypedArray);
        }

        // ValidateTypedArray step 4: write-mode validation rejects an
        // immutable backing buffer before any length or argument work.
        if (writeAccess && IsImmutableBuffer(typedArrayBase->GetArrayBuffer()))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_NeedArrayBufferObject);
        }

        if (typedArrayBase->IsDetachedBuffer() || typedArrayBase->IsOutOfBounds())
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_DetachedTypedArray, apiName);
        }

        return typedArrayBase;
    }

    // static
    Var TypedArrayBase::TypedArrayCreate(Var constructor, Arguments *args, uint64 length, ScriptContext *scriptContext, bool writeAccess)
    {
        Var newObj = JavascriptOperators::NewScObject(constructor, *args, scriptContext);

        TypedArrayBase * typedArray = TypedArrayBase::ValidateTypedArray(newObj, scriptContext, nullptr, writeAccess);

        // ECMA262 22.2.4.6 TypedArrayCreate line 3. "If argumentList is a List of a single Number" (args[0] == constructor)
        if (args->Info.Count == 2 && static_cast<uint64>(typedArray->GetLength()) < length)
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_InvalidTypedArrayLength);
        }

        return newObj;
    }

#if ENABLE_TTD
    TTD::NSSnapObjects::SnapObjectType TypedArrayBase::GetSnapTag_TTD() const
    {
        return TTD::NSSnapObjects::SnapObjectType::SnapTypedArrayObject;
    }

    void TypedArrayBase::ExtractSnapObjectDataInto(TTD::NSSnapObjects::SnapObject* objData, TTD::SlabAllocator& alloc)
    {
        TTD::NSSnapObjects::SnapTypedArrayInfo* stai = alloc.SlabAllocateStruct<TTD::NSSnapObjects::SnapTypedArrayInfo>();
        stai->ArrayBufferAddr = TTD_CONVERT_VAR_TO_PTR_ID(this->GetArrayBuffer());
        stai->ByteOffset = this->GetByteOffset();
        stai->Length = this->GetLength();

        TTD_PTR_ID* depArray = alloc.SlabAllocateArray<TTD_PTR_ID>(1);
        depArray[0] = TTD_CONVERT_VAR_TO_PTR_ID(this->GetArrayBuffer());

        TTD::NSSnapObjects::StdExtractSetKindSpecificInfo<TTD::NSSnapObjects::SnapTypedArrayInfo*, TTD::NSSnapObjects::SnapObjectType::SnapTypedArrayObject>(objData, stai, alloc, 1, depArray);
    }
#endif

    template<>
    inline BOOL Int8Array::DirectSetItem(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItem(index, value, JavascriptConversion::ToInt8);
    }

    template<>
    inline BOOL Int8VirtualArray::DirectSetItem(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItem(index, value, JavascriptConversion::ToInt8);
    }

    template<>
    inline BOOL Int8Array::DirectSetItemNoSet(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItemNoSet(index, value, JavascriptConversion::ToInt8);
    }

    template<>
    inline BOOL Int8VirtualArray::DirectSetItemNoSet(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItemNoSet(index, value, JavascriptConversion::ToInt8);
    }

    template<>
    inline Var Int8Array::DirectGetItem(_In_ uint32 index)
    {
        return BaseTypedDirectGetItem(index);
    }

#define DIRECT_SET_NO_DETACH_CHECK(TypedArrayName, convertFn) \
    template<> \
    inline BOOL TypedArrayName##::DirectSetItemNoDetachCheck(_In_ uint32 index, _In_ Var value) \
    { \
        return BaseTypedDirectSetItemNoDetachCheck(index, value, convertFn); \
    }

    DIRECT_SET_NO_DETACH_CHECK(Int8Array, JavascriptConversion::ToInt8);
    DIRECT_SET_NO_DETACH_CHECK(Int8VirtualArray, JavascriptConversion::ToInt8);
    DIRECT_SET_NO_DETACH_CHECK(Uint8Array, JavascriptConversion::ToUInt8);
    DIRECT_SET_NO_DETACH_CHECK(Uint8VirtualArray, JavascriptConversion::ToUInt8);
    DIRECT_SET_NO_DETACH_CHECK(Int16Array, JavascriptConversion::ToInt16);
    DIRECT_SET_NO_DETACH_CHECK(Int16VirtualArray, JavascriptConversion::ToInt16);
    DIRECT_SET_NO_DETACH_CHECK(Uint16Array, JavascriptConversion::ToUInt16);
    DIRECT_SET_NO_DETACH_CHECK(Uint16VirtualArray, JavascriptConversion::ToUInt16);
    DIRECT_SET_NO_DETACH_CHECK(Int32Array, JavascriptConversion::ToInt32);
    DIRECT_SET_NO_DETACH_CHECK(Int32VirtualArray, JavascriptConversion::ToInt32);
    DIRECT_SET_NO_DETACH_CHECK(Uint32Array, JavascriptConversion::ToUInt32);
    DIRECT_SET_NO_DETACH_CHECK(Uint32VirtualArray, JavascriptConversion::ToUInt32);
    DIRECT_SET_NO_DETACH_CHECK(Float32Array, JavascriptConversion::ToFloat);
    DIRECT_SET_NO_DETACH_CHECK(Float32VirtualArray, JavascriptConversion::ToFloat);
    DIRECT_SET_NO_DETACH_CHECK(Float64Array, JavascriptConversion::ToNumber);
    DIRECT_SET_NO_DETACH_CHECK(Float64VirtualArray, JavascriptConversion::ToNumber);
    DIRECT_SET_NO_DETACH_CHECK(Float16Array, ToFloat16Element);
    DIRECT_SET_NO_DETACH_CHECK(Int64Array, ToBigInt64Element);
    DIRECT_SET_NO_DETACH_CHECK(Uint64Array, ToBigUint64Element);

#define DIRECT_FILL_RANGE(TypedArrayName, convertFn) \
    template<> \
    inline BOOL TypedArrayName##::DirectFillRange(_In_ uint32 start, _In_ uint32 count, _In_ Js::Var value) \
    { \
        return BaseTypedDirectFillRange(start, count, value, convertFn); \
    }

    DIRECT_FILL_RANGE(Int8Array, JavascriptConversion::ToInt8);
    DIRECT_FILL_RANGE(Int8VirtualArray, JavascriptConversion::ToInt8);
    DIRECT_FILL_RANGE(Uint8Array, JavascriptConversion::ToUInt8);
    DIRECT_FILL_RANGE(Uint8VirtualArray, JavascriptConversion::ToUInt8);
    DIRECT_FILL_RANGE(Uint8ClampedArray, JavascriptConversion::ToUInt8Clamped);
    DIRECT_FILL_RANGE(Uint8ClampedVirtualArray, JavascriptConversion::ToUInt8Clamped);
    DIRECT_FILL_RANGE(Int16Array, JavascriptConversion::ToInt16);
    DIRECT_FILL_RANGE(Int16VirtualArray, JavascriptConversion::ToInt16);
    DIRECT_FILL_RANGE(Uint16Array, JavascriptConversion::ToUInt16);
    DIRECT_FILL_RANGE(Uint16VirtualArray, JavascriptConversion::ToUInt16);
    DIRECT_FILL_RANGE(Int32Array, JavascriptConversion::ToInt32);
    DIRECT_FILL_RANGE(Int32VirtualArray, JavascriptConversion::ToInt32);
    DIRECT_FILL_RANGE(Uint32Array, JavascriptConversion::ToUInt32);
    DIRECT_FILL_RANGE(Uint32VirtualArray, JavascriptConversion::ToUInt32);
    DIRECT_FILL_RANGE(Float32Array, JavascriptConversion::ToFloat);
    DIRECT_FILL_RANGE(Float32VirtualArray, JavascriptConversion::ToFloat);
    DIRECT_FILL_RANGE(Float64Array, JavascriptConversion::ToNumber);
    DIRECT_FILL_RANGE(Float64VirtualArray, JavascriptConversion::ToNumber);
    DIRECT_FILL_RANGE(Float16Array, ToFloat16Element);
    DIRECT_FILL_RANGE(Int64Array, ToBigInt64Element);
    DIRECT_FILL_RANGE(Uint64Array, ToBigUint64Element);
    DIRECT_FILL_RANGE(BoolArray, JavascriptConversion::ToBool);
#undef DIRECT_FILL_RANGE
    DIRECT_SET_NO_DETACH_CHECK(Uint8ClampedArray, JavascriptConversion::ToUInt8Clamped);
    DIRECT_SET_NO_DETACH_CHECK(Uint8ClampedVirtualArray, JavascriptConversion::ToUInt8Clamped);
    DIRECT_SET_NO_DETACH_CHECK(BoolArray, JavascriptConversion::ToBool);

#define DIRECT_GET_NO_DETACH_CHECK(TypedArrayName) \
    template<> \
    inline Var TypedArrayName##::DirectGetItemNoDetachCheck(_In_ uint32 index) \
    { \
        return BaseTypedDirectGetItemNoDetachCheck(index); \
    }

#define DIRECT_GET_VAR_CHECK_NO_DETACH_CHECK(TypedArrayName) \
    template<> \
    inline Var TypedArrayName##::DirectGetItemNoDetachCheck(_In_ uint32 index) \
    { \
        return DirectGetItemVarCheckNoDetachCheck(index); \
    }

    DIRECT_GET_NO_DETACH_CHECK(Int8Array);
    DIRECT_GET_NO_DETACH_CHECK(Int8VirtualArray);
    DIRECT_GET_NO_DETACH_CHECK(Uint8Array);
    DIRECT_GET_NO_DETACH_CHECK(Uint8VirtualArray);
    DIRECT_GET_NO_DETACH_CHECK(Int16Array);
    DIRECT_GET_NO_DETACH_CHECK(Int16VirtualArray);
    DIRECT_GET_NO_DETACH_CHECK(Uint16Array);
    DIRECT_GET_NO_DETACH_CHECK(Uint16VirtualArray);
    DIRECT_GET_NO_DETACH_CHECK(Int32Array);
    DIRECT_GET_NO_DETACH_CHECK(Int32VirtualArray);
    DIRECT_GET_NO_DETACH_CHECK(Uint32Array);
    DIRECT_GET_NO_DETACH_CHECK(Uint32VirtualArray);
    DIRECT_GET_NO_DETACH_CHECK(Uint8ClampedArray);
    DIRECT_GET_NO_DETACH_CHECK(Uint8ClampedVirtualArray);
    DIRECT_GET_VAR_CHECK_NO_DETACH_CHECK(Float32Array);
    DIRECT_GET_VAR_CHECK_NO_DETACH_CHECK(Float32VirtualArray);
    DIRECT_GET_VAR_CHECK_NO_DETACH_CHECK(Float64Array);
    DIRECT_GET_VAR_CHECK_NO_DETACH_CHECK(Float64VirtualArray);

    // Float16Array loads widen exactly; the generic helpers take an
    // arithmetic element type, so both getters are specialized below.
    template<>
    inline Var Float16Array::DirectGetItemNoDetachCheck(_In_ uint32 index)
    {
        Assert(!IsDetachedBuffer());
        Assert(index < GetLength());
        Assert((index + 1)* sizeof(Float16Bits) + GetByteOffset() <= GetArrayBuffer()->GetByteLength());
        return Float16ElementAt((uint16*)buffer, index, GetScriptContext());
    }

#define TypedArrayBeginStub(TypedArrayName) \
        /* The index was validated before value coercion; user code may detach, \
           shrink or grow the buffer, so the post-conversion check owns the \
           live buffer/index invariant for value-taking ops. */ \
        ScriptContext *scriptContext = GetScriptContext(); \
        typedef TypedArrayName::TypedArrayType type; \
        type *buffer = (type*)this->buffer + accessIndex;

// The value conversion below can run user code that detaches the buffer or
// shrinks a resizable one. `buffer` is a raw pointer captured above, so
// revalidate after conversion and before the atomic instruction.
#define TypedArrayCheckStillValidForAtomics() \
        if (IsDetachedBuffer() || IsOutOfBounds() || accessIndex >= GetLength()) \
        { \
            JavascriptError::ThrowTypeError(scriptContext, JSERR_DetachedTypedArray, _u("Atomics")); \
        }

#define TypedArrayStore(TypedArrayName, fnName, convertFn) \
    template<>\
    Var TypedArrayName##::Typed##fnName(_In_ uint32 accessIndex, _In_ Var value) \
    { \
        TypedArrayBeginStub(TypedArrayName); \
        double retVal = JavascriptConversion::ToInteger(value, scriptContext); \
        TypedArrayCheckStillValidForAtomics(); \
        AtomicsOperations::fnName(buffer, convertFn(retVal)); \
        return JavascriptNumber::ToVarWithCheck(retVal, scriptContext); \
    }

#define TypedArrayOp1(TypedArrayName, fnName, convertFn) \
    template<>\
    Var TypedArrayName##::Typed##fnName(_In_ uint32 accessIndex) \
    { \
        TypedArrayBeginStub(TypedArrayName); \
        type result = AtomicsOperations::fnName(buffer); \
        return JavascriptNumber::ToVar(result, scriptContext); \
    }

#define TypedArrayOp2(TypedArrayName, fnName, convertFn) \
    template<>\
    Var TypedArrayName##::Typed##fnName(_In_ uint32 accessIndex, _In_ Var value) \
    { \
        TypedArrayBeginStub(TypedArrayName); \
        type convertedValue = convertFn(value, scriptContext); \
        TypedArrayCheckStillValidForAtomics(); \
        type result = AtomicsOperations::fnName(buffer, convertedValue); \
        return JavascriptNumber::ToVar(result, scriptContext); \
    }

#define TypedArrayOp3(TypedArrayName, fnName, convertFn) \
    template<>\
    Var TypedArrayName##::Typed##fnName(_In_ uint32 accessIndex, _In_ Var first, _In_ Var value) \
    { \
        TypedArrayBeginStub(TypedArrayName); \
        type firstValue = convertFn(first, scriptContext); \
        type secondValue = convertFn(value, scriptContext); \
        TypedArrayCheckStillValidForAtomics(); \
        type result = AtomicsOperations::fnName(buffer, firstValue, secondValue); \
        return JavascriptNumber::ToVar(result, scriptContext); \
    }

#define GenerateNotSupportedStub1(TypedArrayName, fnName) \
    template<>\
    Var TypedArrayName##::Typed##fnName(_In_ uint32 accessIndex) \
    { \
        JavascriptError::ThrowTypeError(GetScriptContext(), JSERR_InvalidOperationOnTypedArray); \
    }

#define GenerateNotSupportedStub2(TypedArrayName, fnName) \
    template<>\
    Var TypedArrayName##::Typed##fnName(_In_ uint32 accessIndex, _In_ Var value) \
    { \
        JavascriptError::ThrowTypeError(GetScriptContext(), JSERR_InvalidOperationOnTypedArray); \
    }

#define GenerateNotSupportedStub3(TypedArrayName, fnName) \
    template<>\
    Var TypedArrayName##::Typed##fnName(_In_ uint32 accessIndex, _In_ Var first, _In_ Var value) \
    { \
        JavascriptError::ThrowTypeError(GetScriptContext(), JSERR_InvalidOperationOnTypedArray); \
    }


#define GENERATE_FOREACH_TYPEDARRAY(TYPEDARRAY_DEF, NOTSUPPORTEDSTUB, OP) \
        TYPEDARRAY_DEF(Int8Array, OP, JavascriptConversion::ToInt8); \
        TYPEDARRAY_DEF(Int8VirtualArray, OP, JavascriptConversion::ToInt8); \
        TYPEDARRAY_DEF(Uint8Array, OP, JavascriptConversion::ToUInt8); \
        TYPEDARRAY_DEF(Uint8VirtualArray, OP, JavascriptConversion::ToUInt8); \
        TYPEDARRAY_DEF(Int16Array, OP, JavascriptConversion::ToInt16); \
        TYPEDARRAY_DEF(Int16VirtualArray, OP, JavascriptConversion::ToInt16); \
        TYPEDARRAY_DEF(Uint16Array, OP, JavascriptConversion::ToUInt16); \
        TYPEDARRAY_DEF(Uint16VirtualArray, OP, JavascriptConversion::ToUInt16); \
        TYPEDARRAY_DEF(Int32Array, OP, JavascriptConversion::ToInt32); \
        TYPEDARRAY_DEF(Int32VirtualArray, OP, JavascriptConversion::ToInt32); \
        TYPEDARRAY_DEF(Uint32Array, OP, JavascriptConversion::ToUInt32); \
        TYPEDARRAY_DEF(Uint32VirtualArray, OP, JavascriptConversion::ToUInt32); \
        NOTSUPPORTEDSTUB(Float32Array, OP); \
        NOTSUPPORTEDSTUB(Float32VirtualArray, OP); \
        NOTSUPPORTEDSTUB(Float64Array, OP); \
        NOTSUPPORTEDSTUB(Float64VirtualArray, OP); \
        NOTSUPPORTEDSTUB(Float16Array, OP); \
        NOTSUPPORTEDSTUB(Uint8ClampedArray, OP); \
        NOTSUPPORTEDSTUB(Uint8ClampedVirtualArray, OP); \
        NOTSUPPORTEDSTUB(BoolArray, OP);

    GENERATE_FOREACH_TYPEDARRAY(TypedArrayOp2, GenerateNotSupportedStub2, Add)
    GENERATE_FOREACH_TYPEDARRAY(TypedArrayOp2, GenerateNotSupportedStub2, And)
    GENERATE_FOREACH_TYPEDARRAY(TypedArrayOp3, GenerateNotSupportedStub3, CompareExchange)
    GENERATE_FOREACH_TYPEDARRAY(TypedArrayOp2, GenerateNotSupportedStub2, Exchange)
    GENERATE_FOREACH_TYPEDARRAY(TypedArrayOp1, GenerateNotSupportedStub1, Load)
    GENERATE_FOREACH_TYPEDARRAY(TypedArrayOp2, GenerateNotSupportedStub2, Or)
    GENERATE_FOREACH_TYPEDARRAY(TypedArrayStore, GenerateNotSupportedStub2, Store)
    GENERATE_FOREACH_TYPEDARRAY(TypedArrayOp2, GenerateNotSupportedStub2, Sub)
    GENERATE_FOREACH_TYPEDARRAY(TypedArrayOp2, GenerateNotSupportedStub2, Xor)

    // BigInt64Array / BigUint64Array Atomics (ES2020). The value conversion
    // is ToBigInt (observable, may run user code and detach/shrink a
    // non-shared buffer, so the post-conversion revalidation still applies);
    // the low 64 bits of the two's-complement value participate in the
    // 64-bit atomic RMW, and results are BigInt values - signed for
    // BigInt64Array, unsigned for BigUint64Array. Arithmetic and bitwise
    // results wrap modulo 2**64. Store returns the full ToBigInt value while
    // storing only the wrapped low 64 bits (ES2020 Atomics.store step 11).
#define BigIntTypedArrayOp1(TypedArrayName, fnName, createFn) \
    template<>\
    Var TypedArrayName##::Typed##fnName(_In_ uint32 accessIndex) \
    { \
        TypedArrayBeginStub(TypedArrayName); \
        type result = AtomicsOperations::fnName(buffer); \
        return createFn(result, scriptContext); \
    }

#define BigIntTypedArrayOp2(TypedArrayName, fnName, convFn, createFn) \
    template<>\
    Var TypedArrayName##::Typed##fnName(_In_ uint32 accessIndex, _In_ Var value) \
    { \
        TypedArrayBeginStub(TypedArrayName); \
        type convertedValue = convFn(value, scriptContext); \
        TypedArrayCheckStillValidForAtomics(); \
        type result = AtomicsOperations::fnName(buffer, convertedValue); \
        return createFn(result, scriptContext); \
    }

#define BigIntTypedArrayStore(TypedArrayName, convFn) \
    template<>\
    Var TypedArrayName##::TypedStore(_In_ uint32 accessIndex, _In_ Var value) \
    { \
        TypedArrayBeginStub(TypedArrayName); \
        JavascriptBigInt* bigint = JavascriptConversion::ToBigInt(value, scriptContext); \
        TypedArrayCheckStillValidForAtomics(); \
        AtomicsOperations::Store(buffer, convFn(bigint, scriptContext)); \
        return bigint; \
    }

#define BigIntTypedArrayCompareExchange(TypedArrayName, convFn, createFn) \
    template<>\
    Var TypedArrayName##::TypedCompareExchange(_In_ uint32 accessIndex, _In_ Var comparand, _In_ Var replacementValue) \
    { \
        TypedArrayBeginStub(TypedArrayName); \
        type comparandValue = convFn(comparand, scriptContext); \
        type replacementValueConverted = convFn(replacementValue, scriptContext); \
        TypedArrayCheckStillValidForAtomics(); \
        type result = AtomicsOperations::CompareExchange(buffer, comparandValue, replacementValueConverted); \
        return createFn(result, scriptContext); \
    }

#define FOREACH_BIGINT_TYPEDARRAY_OP2(fnName) \
        BigIntTypedArrayOp2(Int64Array, fnName, ToBigInt64Element, JavascriptBigInt::CreateFromInt64); \
        BigIntTypedArrayOp2(Uint64Array, fnName, ToBigUint64Element, JavascriptBigInt::CreateFromUInt64);

    FOREACH_BIGINT_TYPEDARRAY_OP2(Add)
    FOREACH_BIGINT_TYPEDARRAY_OP2(And)
    FOREACH_BIGINT_TYPEDARRAY_OP2(Exchange)
    FOREACH_BIGINT_TYPEDARRAY_OP2(Or)
    FOREACH_BIGINT_TYPEDARRAY_OP2(Sub)
    FOREACH_BIGINT_TYPEDARRAY_OP2(Xor)
    BigIntTypedArrayOp1(Int64Array, Load, JavascriptBigInt::CreateFromInt64)
    BigIntTypedArrayOp1(Uint64Array, Load, JavascriptBigInt::CreateFromUInt64)
    BigIntTypedArrayStore(Int64Array, ToBigInt64Element)
    BigIntTypedArrayStore(Uint64Array, ToBigUint64Element)
    BigIntTypedArrayCompareExchange(Int64Array, ToBigInt64Element, JavascriptBigInt::CreateFromInt64)
    BigIntTypedArrayCompareExchange(Uint64Array, ToBigUint64Element, JavascriptBigInt::CreateFromUInt64)

    template<>
    VTableValue Int8Array::DummyVirtualFunctionToHinderLinkerICF()
    {
        return VTableValue::VtableInt8Array;
    }

    template<>
    inline Var Int8VirtualArray::DirectGetItem(_In_ uint32 index)
    {
        return BaseTypedDirectGetItem(index);
    }

    template<>
    VTableValue Int8VirtualArray::DummyVirtualFunctionToHinderLinkerICF()
    {
        return VTableValue::VtableInt8VirtualArray;
    }

    template<>
    inline BOOL Uint8Array::DirectSetItem(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItem(index, value, JavascriptConversion::ToUInt8);
    }

    template<>
    inline BOOL Uint8Array::DirectSetItemNoSet(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItemNoSet(index, value, JavascriptConversion::ToUInt8);
    }

    template<>
    inline Var Uint8Array::DirectGetItem(_In_ uint32 index)
    {
        return BaseTypedDirectGetItem(index);
    }

    template<>
    VTableValue Uint8Array::DummyVirtualFunctionToHinderLinkerICF()
    {
        return VTableValue::VtableUint8Array;
    }

    template<>
    inline BOOL Uint8VirtualArray::DirectSetItem(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItem(index, value, JavascriptConversion::ToUInt8);
    }

    template<>
    inline BOOL Uint8VirtualArray::DirectSetItemNoSet(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItemNoSet(index, value, JavascriptConversion::ToUInt8);
    }

    template<>
    inline Var Uint8VirtualArray::DirectGetItem(_In_ uint32 index)
    {
        return BaseTypedDirectGetItem(index);
    }

    template<>
    VTableValue Uint8VirtualArray::DummyVirtualFunctionToHinderLinkerICF()
    {
        return VTableValue::VtableUint8VirtualArray;
    }

    template<>
    inline BOOL Uint8ClampedArray::DirectSetItem(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItem(index, value, JavascriptConversion::ToUInt8Clamped);
    }

    template<>
    inline BOOL Uint8ClampedArray::DirectSetItemNoSet(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItemNoSet(index, value, JavascriptConversion::ToUInt8Clamped);
    }

    template<>
    inline Var Uint8ClampedArray::DirectGetItem(_In_ uint32 index)
    {
        return BaseTypedDirectGetItem(index);
    }

    template<>
    VTableValue Uint8ClampedArray::DummyVirtualFunctionToHinderLinkerICF()
    {
        return VTableValue::VtableUint8ClampedArray;
    }

    template<>
    inline BOOL Uint8ClampedVirtualArray::DirectSetItem(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItem(index, value, JavascriptConversion::ToUInt8Clamped);
    }

    template<>
    inline BOOL Uint8ClampedVirtualArray::DirectSetItemNoSet(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItemNoSet(index, value, JavascriptConversion::ToUInt8Clamped);
    }

    template<>
    inline Var Uint8ClampedVirtualArray::DirectGetItem(_In_ uint32 index)
    {
        return BaseTypedDirectGetItem(index);
    }

    template<>
    VTableValue Uint8ClampedVirtualArray::DummyVirtualFunctionToHinderLinkerICF()
    {
        return VTableValue::VtableUint8ClampedVirtualArray;
    }

    template<>
    inline BOOL Int16Array::DirectSetItem(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItem(index, value, JavascriptConversion::ToInt16);
    }

    template<>
    inline BOOL Int16Array::DirectSetItemNoSet(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItemNoSet(index, value, JavascriptConversion::ToInt16);
    }

    template<>
    inline Var Int16Array::DirectGetItem(_In_ uint32 index)
    {
        return BaseTypedDirectGetItem(index);
    }

    template<>
    VTableValue Int16Array::DummyVirtualFunctionToHinderLinkerICF()
    {
        return VTableValue::VtableInt16Array;
    }

    template<>
    inline BOOL Int16VirtualArray::DirectSetItem(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItem(index, value, JavascriptConversion::ToInt16);
    }

    template<>
    inline BOOL Int16VirtualArray::DirectSetItemNoSet(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItemNoSet(index, value, JavascriptConversion::ToInt16);
    }

    template<>
    inline Var Int16VirtualArray::DirectGetItem(_In_ uint32 index)
    {
        return BaseTypedDirectGetItem(index);
    }

    template<>
    VTableValue Int16VirtualArray::DummyVirtualFunctionToHinderLinkerICF()
    {
        return VTableValue::VtableInt16VirtualArray;
    }

    template<>
    inline BOOL Uint16Array::DirectSetItem(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItem(index, value, JavascriptConversion::ToUInt16);
    }

    template<>
    inline BOOL Uint16Array::DirectSetItemNoSet(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItemNoSet(index, value, JavascriptConversion::ToUInt16);
    }

    template<>
    inline Var Uint16Array::DirectGetItem(_In_ uint32 index)
    {
        return BaseTypedDirectGetItem(index);
    }

    template<>
    VTableValue Uint16Array::DummyVirtualFunctionToHinderLinkerICF()
    {
        return VTableValue::VtableUint16Array;
    }

    template<>
    inline BOOL Uint16VirtualArray::DirectSetItem(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItem(index, value, JavascriptConversion::ToUInt16);
    }

    template<>
    inline BOOL Uint16VirtualArray::DirectSetItemNoSet(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItemNoSet(index, value, JavascriptConversion::ToUInt16);
    }

    template<>
    inline Var Uint16VirtualArray::DirectGetItem(_In_ uint32 index)
    {
        return BaseTypedDirectGetItem(index);
    }

    template<>
    VTableValue Uint16VirtualArray::DummyVirtualFunctionToHinderLinkerICF()
    {
        return VTableValue::VtableUint16VirtualArray;
    }

    template<>
    inline BOOL Int32Array::DirectSetItem(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItem(index, value, JavascriptConversion::ToInt32);
    }

    template<>
    inline BOOL Int32Array::DirectSetItemNoSet(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItemNoSet(index, value, JavascriptConversion::ToInt32);
    }

    template<>
    inline Var Int32Array::DirectGetItem(_In_ uint32 index)
    {
        return BaseTypedDirectGetItem(index);
    }

    template<>
    VTableValue Int32Array::DummyVirtualFunctionToHinderLinkerICF()
    {
        return VTableValue::VtableInt32Array;
    }

    template<>
    inline BOOL Int32VirtualArray::DirectSetItem(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItem(index, value, JavascriptConversion::ToInt32);
    }

    template<>
    inline BOOL Int32VirtualArray::DirectSetItemNoSet(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItemNoSet(index, value, JavascriptConversion::ToInt32);
    }

    template<>
    inline Var Int32VirtualArray::DirectGetItem(_In_ uint32 index)
    {
        return BaseTypedDirectGetItem(index);
    }

    template<>
    VTableValue Int32VirtualArray::DummyVirtualFunctionToHinderLinkerICF()
    {
        return VTableValue::VtableInt32VirtualArray;
    }

    template<>
    inline BOOL Uint32Array::DirectSetItem(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItem(index, value, JavascriptConversion::ToUInt32);
    }

    template<>
    inline BOOL Uint32Array::DirectSetItemNoSet(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItemNoSet(index, value, JavascriptConversion::ToUInt32);
    }

    template<>
    inline Var Uint32Array::DirectGetItem(_In_ uint32 index)
    {
        return BaseTypedDirectGetItem(index);
    }

    template<>
    VTableValue Uint32Array::DummyVirtualFunctionToHinderLinkerICF()
    {
        return VTableValue::VtableUint32Array;
    }

    template<>
    inline BOOL Uint32VirtualArray::DirectSetItem(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItem(index, value, JavascriptConversion::ToUInt32);
    }

    template<>
    inline BOOL Uint32VirtualArray::DirectSetItemNoSet(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItemNoSet(index, value, JavascriptConversion::ToUInt32);
    }

    template<>
    inline Var Uint32VirtualArray::DirectGetItem(_In_ uint32 index)
    {
        return BaseTypedDirectGetItem(index);
    }

    template<>
    VTableValue Uint32VirtualArray::DummyVirtualFunctionToHinderLinkerICF()
    {
        return VTableValue::VtableUint32VirtualArray;
    }

    template<>
    inline BOOL Float32Array::DirectSetItem(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItem(index, value, JavascriptConversion::ToFloat);
    }

    template<>
    inline BOOL Float32Array::DirectSetItemNoSet(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItemNoSet(index, value, JavascriptConversion::ToFloat);
    }

    template<>
    Var Float32Array::DirectGetItem(_In_ uint32 index)
    {
        return TypedDirectGetItemWithCheck(index);
    }

    template<>
    VTableValue Float32Array::DummyVirtualFunctionToHinderLinkerICF()
    {
        return VTableValue::VtableFloat32Array;
    }

    template<>
    inline BOOL Float32VirtualArray::DirectSetItem(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItem(index, value, JavascriptConversion::ToFloat);
    }

    template<>
    inline BOOL Float32VirtualArray::DirectSetItemNoSet(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItemNoSet(index, value, JavascriptConversion::ToFloat);
    }

    template<>
    Var Float32VirtualArray::DirectGetItem(_In_ uint32 index)
    {
        return TypedDirectGetItemWithCheck(index);
    }

    template<>
    VTableValue Float32VirtualArray::DummyVirtualFunctionToHinderLinkerICF()
    {
        return VTableValue::VtableFloat32VirtualArray;
    }

    template<>
    inline BOOL Float64Array::DirectSetItem(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItem(index, value, JavascriptConversion::ToNumber);
    }

    template<>
    inline BOOL Float64Array::DirectSetItemNoSet(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItemNoSet(index, value, JavascriptConversion::ToNumber);
    }

    template<>
    inline Var Float64Array::DirectGetItem(_In_ uint32 index)
    {
        return TypedDirectGetItemWithCheck(index);
    }

    template<>
    VTableValue Float64Array::DummyVirtualFunctionToHinderLinkerICF()
    {
        return VTableValue::VtableFloat64Array;
    }

    template<>
    inline BOOL Float64VirtualArray::DirectSetItem(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItem(index, value, JavascriptConversion::ToNumber);
    }

    template<>
    inline BOOL Float64VirtualArray::DirectSetItemNoSet(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItemNoSet(index, value, JavascriptConversion::ToNumber);
    }

    template<>
    inline Var Float64VirtualArray::DirectGetItem(_In_ uint32 index)
    {
        return TypedDirectGetItemWithCheck(index);
    }

    template<>
    VTableValue Float64VirtualArray::DummyVirtualFunctionToHinderLinkerICF()
    {
        return VTableValue::VtableFloat64VirtualArray;
    }

    template<>
    inline BOOL Int64Array::DirectSetItem(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedBigIntDirectSetItem(index, value, ToBigInt64Element);
    }

    template<>
    inline BOOL Int64Array::DirectSetItemNoSet(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedBigIntDirectSetItemNoSet(index, value, ToBigInt64Element);
    }

    template<>
    inline Var Int64Array::DirectGetItem(_In_ uint32 index)
    {
        // IntegerIndexedElementGet: a detached view reads as undefined.
        if (index < GetLength())
        {
            Assert((index + 1) * sizeof(int64) + GetByteOffset() <= GetArrayBuffer()->GetByteLength());
            return BigInt64ElementAt((int64*)buffer, index, GetScriptContext());
        }
        return GetLibrary()->GetUndefined();
    }

    template<>
    inline Var Int64Array::DirectGetItemNoDetachCheck(_In_ uint32 index)
    {
        Assert(!IsDetachedBuffer());
        Assert(index < GetLength());
        Assert((index + 1) * sizeof(int64) + GetByteOffset() <= GetArrayBuffer()->GetByteLength());
        return BigInt64ElementAt((int64*)buffer, index, GetScriptContext());
    }

    template<>
    VTableValue Int64Array::DummyVirtualFunctionToHinderLinkerICF()
    {
        return VTableValue::VtableInt64Array;
    }

    template<>
    inline BOOL Uint64Array::DirectSetItem(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedBigIntDirectSetItem(index, value, ToBigUint64Element);
    }

    template<>
    inline BOOL Uint64Array::DirectSetItemNoSet(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedBigIntDirectSetItemNoSet(index, value, ToBigUint64Element);
    }

    template<>
    inline Var Uint64Array::DirectGetItem(_In_ uint32 index)
    {
        // IntegerIndexedElementGet: a detached view reads as undefined.
        if (index < GetLength())
        {
            Assert((index + 1) * sizeof(uint64) + GetByteOffset() <= GetArrayBuffer()->GetByteLength());
            return BigUint64ElementAt((uint64*)buffer, index, GetScriptContext());
        }
        return GetLibrary()->GetUndefined();
    }

    template<>
    inline Var Uint64Array::DirectGetItemNoDetachCheck(_In_ uint32 index)
    {
        Assert(!IsDetachedBuffer());
        Assert(index < GetLength());
        Assert((index + 1) * sizeof(uint64) + GetByteOffset() <= GetArrayBuffer()->GetByteLength());
        return BigUint64ElementAt((uint64*)buffer, index, GetScriptContext());
    }

    template<>
    VTableValue Uint64Array::DummyVirtualFunctionToHinderLinkerICF()
    {
        return VTableValue::VtableUint64Array;
    }

    template<>
    inline BOOL Float16Array::DirectSetItem(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItem(index, value, ToFloat16Element);
    }

    template<>
    inline BOOL Float16Array::DirectSetItemNoSet(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItemNoSet(index, value, ToFloat16Element);
    }

    template<>
    inline Var Float16Array::DirectGetItem(_In_ uint32 index)
    {
        // IntegerIndexedElementGet: a detached view reads as undefined.
        if (index < GetLength())
        {
            Assert((index + 1) * sizeof(Float16Bits) + GetByteOffset() <= GetArrayBuffer()->GetByteLength());
            return Float16ElementAt((uint16*)buffer, index, GetScriptContext());
        }
        return GetLibrary()->GetUndefined();
    }

    template<>
    VTableValue Float16Array::DummyVirtualFunctionToHinderLinkerICF()
    {
        return VTableValue::VtableFloat16Array;
    }

    template<>
    inline BOOL BoolArray::DirectSetItem(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItem(index, value, JavascriptConversion::ToBool);
    }

    template<>
    inline BOOL BoolArray::DirectSetItemNoSet(_In_ uint32 index, _In_ Js::Var value)
    {
        return BaseTypedDirectSetItemNoSet(index, value, JavascriptConversion::ToBool);
    }

    template<>
    inline Var BoolArray::DirectGetItem(_In_ uint32 index)
    {
        if (index < GetLength())
        {
            Assert((index+1)* sizeof(bool) +GetByteOffset() <= GetArrayBuffer()->GetByteLength());
            bool* typedBuffer = (bool*)buffer;
            return typedBuffer[index] ? GetLibrary()->GetTrue() : GetLibrary()->GetFalse();
        }
        return GetLibrary()->GetUndefined();
    }

    template<>
    inline Var BoolArray::DirectGetItemNoDetachCheck(_In_ uint32 index)
    {
        Assert((index + 1)* sizeof(bool) + GetByteOffset() <= GetArrayBuffer()->GetByteLength());
        bool* typedBuffer = (bool*)buffer;
        return typedBuffer[index] ? GetLibrary()->GetTrue() : GetLibrary()->GetFalse();
    }

    template<>
    VTableValue BoolArray::DummyVirtualFunctionToHinderLinkerICF()
    {
        return VTableValue::VtableBoolArray;
    }


    Var CharArray::Create(ArrayBufferBase* arrayBuffer, uint32 byteOffSet, uint32 mappedLength, JavascriptLibrary* javascriptLibrary, bool lengthTracking)
    {
        CharArray* arr;
        uint32 totalLength, mappedByteLength;
        if (UInt32Math::Mul(mappedLength, sizeof(char16), &mappedByteLength) ||
            UInt32Math::Add(byteOffSet, mappedByteLength, &totalLength) ||
            (totalLength > arrayBuffer->GetByteLength()))
        {
            JavascriptError::ThrowRangeError(arrayBuffer->GetScriptContext(), JSERR_InvalidTypedArrayLength);
        }
        arr = RecyclerNew(javascriptLibrary->GetRecycler(), CharArray, arrayBuffer, byteOffSet, mappedLength, javascriptLibrary->GetCharArrayType(), lengthTracking);
        return arr;
    }

    template <> bool VarIsImpl<CharArray>(RecyclableObject* obj)
    {
        return JavascriptOperators::GetTypeId(obj) == Js::TypeIds_CharArray;
    }

    Var CharArray::EntrySet(RecyclableObject* function, CallInfo callInfo, ...)
    {
        AssertMsg(FALSE, "not supported in char array");
        JavascriptError::ThrowTypeError(function->GetScriptContext(), JSERR_This_NeedTypedArray);
    }

    Var CharArray::EntrySubarray(RecyclableObject* function, CallInfo callInfo, ...)
    {
        AssertMsg(FALSE, "not supported in char array");
        JavascriptError::ThrowTypeError(function->GetScriptContext(), JSERR_This_NeedTypedArray);
    }

    inline Var CharArray::Subarray(uint32 begin, uint32 end, bool lengthTracking)
    {
        AssertMsg(FALSE, "not supported in char array");
        JavascriptError::ThrowTypeError(GetScriptContext(), JSERR_This_NeedTypedArray);
    }

    inline BOOL CharArray::DirectSetItem(_In_ uint32 index, _In_ Js::Var value)
    {
        ScriptContext* scriptContext = GetScriptContext();
        // A typed array is Integer Indexed Exotic object, so doing a get translates to 9.4.5.9 IntegerIndexedElementSet
        LPCWSTR asString = (Js::JavascriptConversion::ToString(value, scriptContext))->GetSz();

        if (this->IsDetachedBuffer())
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_DetachedTypedArray);
        }

        if (index >= GetLength())
        {
            return FALSE;
        }

        AssertMsg(index < GetLength(), "Trying to set out of bound index for typed array.");
        Assert((index + 1)* sizeof(char16) + GetByteOffset() <= GetArrayBuffer()->GetByteLength());
        char16* typedBuffer = (char16*)buffer;

        if (asString != NULL && ::wcslen(asString) == 1)
        {
            typedBuffer[index] = asString[0];
        }
        else
        {
            Js::JavascriptError::MapAndThrowError(scriptContext, E_INVALIDARG);
        }

        return TRUE;
    }

    inline BOOL CharArray::DirectSetItemNoSet(_In_ uint32 index, _In_ Js::Var value)
    {
        ScriptContext* scriptContext = GetScriptContext();
        // A typed array is Integer Indexed Exotic object, so doing a get translates to 9.4.5.9 IntegerIndexedElementSet
        Js::JavascriptConversion::ToString(value, scriptContext);

        if (this->IsDetachedBuffer())
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_DetachedTypedArray);
        }

        return FALSE;
    }

    inline BOOL CharArray::DirectSetItemNoDetachCheck(_In_ uint32 index, _In_ Js::Var value)
    {
        return DirectSetItem(index, value);
    }

    inline Var CharArray::DirectGetItemNoDetachCheck(_In_ uint32 index)
    {
        return DirectGetItem(index);
    }

    Var CharArray::TypedAdd(_In_ uint32 index, _In_ Var second)
    {
        JavascriptError::ThrowTypeError(GetScriptContext(), JSERR_InvalidOperationOnTypedArray);
    }

    Var CharArray::TypedAnd(_In_ uint32 index, _In_ Var second)
    {
        JavascriptError::ThrowTypeError(GetScriptContext(), JSERR_InvalidOperationOnTypedArray);
    }

    Var CharArray::TypedCompareExchange(_In_ uint32 index, _In_ Var comparand, _In_ Var replacementValue)
    {
        JavascriptError::ThrowTypeError(GetScriptContext(), JSERR_InvalidOperationOnTypedArray);
    }

    Var CharArray::TypedExchange(_In_ uint32 index, _In_ Var second)
    {
        JavascriptError::ThrowTypeError(GetScriptContext(), JSERR_InvalidOperationOnTypedArray);
    }

    Var CharArray::TypedLoad(_In_ uint32 index)
    {
        JavascriptError::ThrowTypeError(GetScriptContext(), JSERR_InvalidOperationOnTypedArray);
    }

    Var CharArray::TypedOr(_In_ uint32 index, _In_ Var second)
    {
        JavascriptError::ThrowTypeError(GetScriptContext(), JSERR_InvalidOperationOnTypedArray);
    }

    Var CharArray::TypedStore(_In_ uint32 index, _In_ Var second)
    {
        JavascriptError::ThrowTypeError(GetScriptContext(), JSERR_InvalidOperationOnTypedArray);
    }

    Var CharArray::TypedSub(_In_ uint32 index, _In_ Var second)
    {
        JavascriptError::ThrowTypeError(GetScriptContext(), JSERR_InvalidOperationOnTypedArray);
    }

    Var CharArray::TypedXor(_In_ uint32 index, _In_ Var second)
    {
        JavascriptError::ThrowTypeError(GetScriptContext(), JSERR_InvalidOperationOnTypedArray);
    }

    inline Var CharArray::DirectGetItem(_In_ uint32 index)
    {
        // A typed array is Integer Indexed Exotic object, so doing a get translates to 9.4.5.8 IntegerIndexedElementGet
        if (this->IsDetachedBuffer())
        {
            JavascriptError::ThrowTypeError(GetScriptContext(), JSERR_DetachedTypedArray);
        }
        if (index < GetLength())
        {
            Assert((index + 1)* sizeof(char16)+GetByteOffset() <= GetArrayBuffer()->GetByteLength());
            char16* typedBuffer = (char16*)buffer;
            return GetLibrary()->GetCharStringCache().GetStringForChar(typedBuffer[index]);
        }
        return GetLibrary()->GetUndefined();
    }

    Var CharArray::NewInstance(RecyclableObject* function, CallInfo callInfo, ...)
    {
        function->GetScriptContext()->GetThreadContext()->ProbeStack(Js::Constants::MinStackDefault, function->GetScriptContext());

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        AssertMsg(args.Info.Count > 0, "Should always have implicit 'this'");

        Assert(!(callInfo.Flags & CallFlags_New) || args[0] == nullptr);
        Var object = TypedArrayBase::CreateNewInstance(args, scriptContext, sizeof(char16), CharArray::Create);
#if ENABLE_DEBUG_CONFIG_OPTIONS
        if (Js::Configuration::Global.flags.IsEnabled(Js::autoProxyFlag))
        {
            object = Js::JavascriptProxy::AutoProxyWrapper(object);
        }
#endif
        return object;
    }
}
