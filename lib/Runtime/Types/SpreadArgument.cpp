//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#include "RuntimeTypePch.h"
#include "Types/SpreadArgument.h"
namespace Js
{
    SpreadArgument::SpreadArgument(Var iterator, bool useDirectCall, DynamicType * type)
        : DynamicObject(type), iteratorIndices(nullptr), snapshotArray(nullptr)
    {
        Assert(iterator != nullptr);
        ScriptContext * scriptContext = this->GetScriptContext();
        Assert(iteratorIndices == nullptr);
        Assert(snapshotArray == nullptr);

        if (useDirectCall)
        {
            if (JavascriptArray::IsNonES5Array(iterator))
            {
                JavascriptArray *array = VarTo<JavascriptArray>(iterator);
                if (!array->HasNoMissingValues())
                {
                    AssertAndFailFast();
                }

                uint32 length = array->GetLength();
                if (length > 0)
                {
                    JavascriptLibrary* library = scriptContext->GetLibrary();
                    const TypeId arrType = array->GetTypeId();
                    if (!CONFIG_FLAG(ForceES5Array) &&
                        array->GetHead()->next == nullptr &&
                        array->GetHead()->left == 0 &&
                        array->GetHead()->length == length &&
                        !array->IsCrossSiteObject() &&
                        array->GetScriptContext() == scriptContext)
                    {
                        // Snapshot dense unmodified arrays eagerly at spread-evaluation time
                        // so subsequent expressions cannot observe or mutate live storage.
                        ENTER_PINNED_SCOPE(JavascriptArray, pinnedSrc);
                        pinnedSrc = array;
                        if (arrType == TypeIds_NativeIntArray && !PHASE_OFF1(NativeArrayPhase))
                        {
                            JavascriptNativeIntArray* snap = library->CreateNativeIntArrayLiteral(length);
                            CopyArray(
                                SparseArraySegment<int32>::From(snap->GetHead())->elements,
                                length,
                                SparseArraySegment<int32>::From(pinnedSrc->GetHead())->elements,
                                length);
                            snapshotArray = snap;
                        }
                        else if (arrType == TypeIds_NativeFloatArray && !PHASE_OFF1(NativeArrayPhase))
                        {
                            JavascriptNativeFloatArray* snap = library->CreateNativeFloatArrayLiteral(length);
                            CopyArray(
                                SparseArraySegment<double>::From(snap->GetHead())->elements,
                                length,
                                SparseArraySegment<double>::From(pinnedSrc->GetHead())->elements,
                                length);
                            snapshotArray = snap;
                        }
                        else if (arrType == TypeIds_Array)
                        {
                            JavascriptArray* snap = library->CreateArrayLiteral(length);
                            CopyArray(
                                SparseArraySegment<Var>::From(snap->GetHead())->elements,
                                length,
                                SparseArraySegment<Var>::From(pinnedSrc->GetHead())->elements,
                                length);
                            snapshotArray = snap;
                        }
                        else
                        {
                            ENTER_PINNED_SCOPE(JavascriptArray, pinnedSnap);
                            pinnedSnap = library->CreateArrayLiteral(length);
                            Field(Var)* dst = SparseArraySegment<Var>::From(pinnedSnap->GetHead())->elements;
                            if (arrType == TypeIds_NativeIntArray)
                            {
                                const Field(int32)* src = SparseArraySegment<int32>::From(pinnedSrc->GetHead())->elements;
                                for (uint32 j = 0; j < length; j++)
                                {
                                    dst[j] = JavascriptNumber::ToVar(src[j], scriptContext);
                                }
                            }
                            else
                            {
                                Assert(arrType == TypeIds_NativeFloatArray);
                                const Field(double)* src = SparseArraySegment<double>::From(pinnedSrc->GetHead())->elements;
                                for (uint32 j = 0; j < length; j++)
                                {
                                    dst[j] = JavascriptNumber::ToVarWithCheck(src[j], scriptContext);
                                }
                            }
                            snapshotArray = pinnedSnap;
                            LEAVE_PINNED_SCOPE();
                        }
                        LEAVE_PINNED_SCOPE();
                    }
                    else
                    {
                        iteratorIndices = RecyclerNew(scriptContext->GetRecycler(), VarList, scriptContext->GetRecycler());
                        for (uint32 j = 0; j < length; j++)
                        {
                            Var element = nullptr;
                            if (array->DirectGetItemAtFull(j, &element))
                            {
                                iteratorIndices->Add(element);
                            }
                        }
                        // Array length shouldn't have changed as we determined that there is no missing values.
                        Assert(length == array->GetLength());
                    }
                }
            }
            else if (VarIs<TypedArrayBase>(iterator))
            {
                TypedArrayBase *typedArray = UnsafeVarTo<TypedArrayBase>(iterator);

                // This path skips %TypedArray%.prototype.values, including
                // its validation. A shrunken view is not an empty iterator.
                if (typedArray->IsDetachedBuffer() || typedArray->IsOutOfBounds())
                {
                    JavascriptError::ThrowTypeError(scriptContext, JSERR_DetachedTypedArray);
                }

                uint32 length = typedArray->GetLength();
                if (length > 0)
                {
                    iteratorIndices = RecyclerNew(scriptContext->GetRecycler(), VarList, scriptContext->GetRecycler());
                    for (uint32 j = 0; j < length; j++)
                    {
                        Var element = typedArray->DirectGetItemNoDetachCheck(j);
                        iteratorIndices->Add(element);
                    }
                }

                // The ArrayBuffer shouldn't have detached in above loop.
                Assert(!typedArray->IsDetachedBuffer());
            }
            else
            {
                Assert(false);
            }
        }
        else if (VarIs<RecyclableObject>(iterator))
        {
            Var nextItem;
            RecyclableObject* obj = UnsafeVarTo<RecyclableObject>(iterator);

            RecyclableObject* nextFunc = JavascriptOperators::CacheIteratorNext(obj, scriptContext);

            while (JavascriptOperators::IteratorStepAndValue(obj, scriptContext, nextFunc, &nextItem))
            {
                if (iteratorIndices == nullptr)
                {
                    iteratorIndices = RecyclerNew(scriptContext->GetRecycler(), VarList, scriptContext->GetRecycler());
                }

                iteratorIndices->Add(nextItem);
            }
        }
        else
        {
            Assert(false);
        }
    }

    uint SpreadArgument::GetArgumentSpreadCount() const
    {
        if (snapshotArray != nullptr)
        {
            return snapshotArray->GetLength();
        }
        return iteratorIndices ? iteratorIndices->Count() : 0;
    }
} // namespace Js
