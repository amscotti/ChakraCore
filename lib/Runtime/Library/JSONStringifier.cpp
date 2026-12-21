//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

#include "RuntimeLibraryPch.h"
#include "Library/JSON.h"
#if defined(__aarch64__)
#include <arm_neon.h>
#endif

namespace Js
{

const charcount_t JSONStringifier::MaxGapLength = 10;

JSONStringifier::JSONStringifier(_In_ ScriptContext* scriptContext) :
    scriptContext(scriptContext),
    replacerFunction(nullptr),
    totalStringLength(0),
    indentLength(0),
    gapLength(0),
    gap(nullptr),
    propertyList(nullptr),
    hasRawJSON(false)
{
    memset(this->stringLengthCache, 0, sizeof(this->stringLengthCache));
}

void
JSONStringifier::SetStringGap(_In_ JavascriptString* spaceString)
{
    this->gapLength = min(MaxGapLength, spaceString->GetLength());
    if (this->gapLength != 0)
    {
        this->gap = RecyclerNewArrayLeaf(this->scriptContext->GetRecycler(), char16, this->gapLength);
        wmemcpy_s(gap, this->gapLength, spaceString->GetString(), this->gapLength);
    }
}

void
JSONStringifier::SetNumericGap(charcount_t spaceCount)
{
    this->gapLength = spaceCount;
    if (this->gapLength != 0)
    {
        this->gap = RecyclerNewArrayLeaf(this->scriptContext->GetRecycler(), char16, this->gapLength);
        wmemset(gap, _u(' '), this->gapLength);
    }
}

void
JSONStringifier::ReadSpace(_In_opt_ Var space)
{
    if (space != nullptr)
    {
        switch (JavascriptOperators::GetTypeId(space))
        {
        case TypeIds_Integer:
            this->SetNumericGap(static_cast<charcount_t>(max(0, min(static_cast<int>(MaxGapLength), TaggedInt::ToInt32(space)))));

            break;
        case TypeIds_Number:
        case TypeIds_NumberObject:
        case TypeIds_Int64Number:
        case TypeIds_UInt64Number:
        {
            double numericSpace = JavascriptConversion::ToInteger(space, this->scriptContext);
            if (numericSpace > 0)
            {
                SetNumericGap(numericSpace < static_cast<double>(MaxGapLength) ? static_cast<charcount_t>(numericSpace) : MaxGapLength);
            }
            break;
        }
        case TypeIds_String:
            this->SetStringGap(UnsafeVarTo<JavascriptString>(space));
            break;
        case TypeIds_StringObject:
            this->SetStringGap(JavascriptConversion::ToString(space, this->scriptContext));
            break;
        default:
            break;
        }
    }
}

void
JSONStringifier::AddToPropertyList(_In_ Var item, _Inout_ BVSparse<Recycler>* propertyBV)
{
    JavascriptString* propertyName = nullptr;
    switch (JavascriptOperators::GetTypeId(item))
    {
    case TypeIds_Integer:
        propertyName = this->scriptContext->GetIntegerString(item);
        break;
    case TypeIds_String:
        propertyName = UnsafeVarTo<JavascriptString>(item);
        break;
    case TypeIds_Number:
    case TypeIds_NumberObject:
    case TypeIds_Int64Number:
    case TypeIds_UInt64Number:
    case TypeIds_StringObject:
        propertyName = JavascriptConversion::ToString(item, this->scriptContext);
        break;
    default:
        break;
    }

    if (propertyName != nullptr)
    {
        PropertyRecord const* propertyRecord;
        scriptContext->GetOrAddPropertyRecord(propertyName, &propertyRecord);
        if(!propertyBV->TestAndSet(propertyRecord->GetPropertyId()))
        {
            PropertyListElement elem;
            elem.propertyName = propertyName;
            elem.propertyRecord = propertyRecord;
            this->propertyList->Push(elem);
        }
    }
}


void
JSONStringifier::ReadReplacer(_In_opt_ Var replacer)
{
    if (replacer != nullptr)
    {
        RecyclableObject* replacerObj = JavascriptOperators::TryFromVar<RecyclableObject>(replacer);
        if (replacerObj && JavascriptOperators::IsObject(replacerObj))
        {
            if (JavascriptConversion::IsCallable(replacerObj))
            {
                this->replacerFunction = replacerObj;
            }
            else if (VarIs<JavascriptProxy>(replacerObj) && VarTo<JavascriptProxy>(replacerObj)->IsRevoked())
            {
                // ES2025 7.2.2 IsArray step 3a on a revoked Proxy: throw the
                // TypeError in this (caller's) realm - the generic
                // JavascriptOperators::IsArray walk would throw it from the
                // proxy's realm via GetTarget().
                JavascriptError::ThrowTypeError(this->scriptContext, JSERR_ErrorOnRevokedProxy, _u(""));
            }
            else if (JavascriptOperators::IsArray(replacerObj))
            {
                Recycler* recycler = this->scriptContext->GetRecycler();

                BVSparse<Recycler> propertyListBV(recycler);
                this->propertyList = RecyclerNew(recycler, PropertyList, recycler);
                JavascriptArray* propertyArray = JavascriptArray::TryVarToNonES5Array(replacer);
                if (propertyArray != nullptr)
                {
                    uint32 length = propertyArray->GetLength();
                    for (uint32 i = 0; i < length; i++)
                    {
                        Var item = nullptr;
                        if (JavascriptArray::IsNonES5Array(propertyArray))
                        {
                            item = propertyArray->DirectGetItem(i);
                        }
                        else if (!JavascriptOperators::GetItem(replacerObj, i, &item, this->scriptContext))
                        {
                            continue;
                        }
                        this->AddToPropertyList(item, &propertyListBV);
                    }
                }
                else
                {
                    int64 length = JavascriptConversion::ToLength(JavascriptOperators::OP_GetLength(replacerObj, this->scriptContext), this->scriptContext);
                    // ToLength always returns positive length
                    Assert(length >= 0);
                    for (uint64 i = 0; i < static_cast<uint64>(length); i++)
                    {
                        Var item = nullptr;
                        if (JavascriptOperators::GetItem(replacerObj, i, &item, scriptContext))
                        {
                            this->AddToPropertyList(item, &propertyListBV);
                        }
                    }
                }
                // PropertyList is an SList, which only has push/pop, so need to reverse list for it to be in order
                this->propertyList->Reverse();
            }
        }
    }
}

LazyJSONString*
JSONStringifier::Stringify(_In_ ScriptContext* scriptContext, _In_ Var value, _In_opt_ Var replacer, _In_opt_ Var space)
{
    Recycler* recycler = scriptContext->GetRecycler();
    JavascriptLibrary* library = scriptContext->GetLibrary();

    if (scriptContext->Cache()->toJSONCache == nullptr)
    {
        scriptContext->Cache()->toJSONCache = ScriptContextPolymorphicInlineCache::New(32, library);
    }

    JSONProperty* prop = RecyclerNewStruct(recycler, JSONProperty);
    JSONObjectStack objStack = { 0 };

    JSONStringifier stringifier(scriptContext);

    stringifier.ReadReplacer(replacer);
    stringifier.ReadSpace(space);

    DynamicObject* wrapper = nullptr;
    if (stringifier.HasReplacerFunction())
    {
        // ReplacerFunction takes wrapper object as a parameter, so we need to materialize it (otherwise it isn't needed)
        wrapper = library->CreateObject();
        PropertyId propertyId = scriptContext->GetEmptyStringPropertyId();
        JavascriptOperators::InitProperty(wrapper, propertyId, value);
    }

    stringifier.ReadProperty(
        library->GetEmptyString(),
        wrapper,
        prop,
        value,
        &objStack);

    if (prop->type == JSONContentType::Undefined)
    {
        return nullptr;
    }
    else
    {
        return RecyclerNew(
            recycler,
            LazyJSONString,
            prop,
            stringifier.totalStringLength,
            stringifier.GetGap(),
            stringifier.GetGapLength(),
            library->GetStringTypeStatic(),
            stringifier.HasRawJSON());
    }
}

_Ret_notnull_ Var
JSONStringifier::ReadValue(_In_ JavascriptString* key, _In_opt_ const PropertyRecord* propertyRecord, _In_ RecyclableObject* holder)
{
    Var value = nullptr;
    PropertyValueInfo info;

    if (propertyRecord == nullptr)
    {
        key->GetPropertyRecord(&propertyRecord);
    }

    if (propertyRecord->IsNumeric())
    {
        JavascriptOperators::GetItem(holder, propertyRecord->GetNumericValue(), &value, this->scriptContext);
    }
    else
    {
        PropertyString* propertyString = JavascriptOperators::TryFromVar<PropertyString>(key);
        if (propertyString != nullptr)
        {
            PropertyValueInfo::SetCacheInfo(&info, propertyString, propertyString->GetLdElemInlineCache(), false);
            if (propertyString->TryGetPropertyFromCache<false /* ownPropertyOnly */, false /* OutputExistence */>(holder, holder, &value, this->scriptContext, &info))
            {
                return value;
            }
        }
        JavascriptOperators::GetProperty(holder, propertyRecord->GetPropertyId(), &value, this->scriptContext, &info);
    }

    return value;
}

// Convert NumberObject, StringObject, or BooleanObject to their primitive types,
// since stringification converts these to their primitive values.
// These types are used in cases where user does something like new Object("hello")
Var
JSONStringifier::TryConvertPrimitiveObject(_In_ RecyclableObject* value)
{
    TypeId id = JavascriptOperators::GetTypeId(value);
    if (TypeIds_NumberObject == id)
    {
        return JavascriptNumber::ToVarNoCheck(JavascriptConversion::ToNumber(value, this->scriptContext), this->scriptContext);
    }
    else if (TypeIds_StringObject == id)
    {
        return JavascriptConversion::ToString(value, this->scriptContext);
    }
    else if (TypeIds_BooleanObject == id)
    {
        return (UnsafeVarTo<JavascriptBooleanObject>(value)->GetValue() != FALSE)
            ? this->scriptContext->GetLibrary()->GetTrue()
            : this->scriptContext->GetLibrary()->GetFalse();
    }
    else if (TypeIds_BigIntObject == id)
    {
        // SerializeJSONProperty unwraps [[BigIntData]] before the final
        // BigInt check, which then throws TypeError for the primitive.
        return UnsafeVarTo<JavascriptBigIntObject>(value)->GetValue();
    }
    return nullptr;
}

Var
JSONStringifier::ToJSON(_In_opt_ JavascriptString* key, uint32 keyIndex, _In_ RecyclableObject* valueObject)
{
    Var toJSON = nullptr;
    PolymorphicInlineCache* cache = this->scriptContext->Cache()->toJSONCache;
    PropertyValueInfo info;
    PropertyValueInfo::SetCacheInfo(&info, cache, false);

    // The vast majority of objects don't have custom toJSON, so check the missing cache first.
    // We can check all of the others afterward.
    if (CacheOperators::TryGetProperty<
        false,  // CheckLocal
        false,  // CheckProto
        false,  // CheckAccessor
        true,   // CheckMissing
        true,   // CheckPolymorphicInlineCache
        false,  // CheckTypePropertyCache
        false,  // IsInlineCacheAvailable
        true,   // IsPolymorphicInlineCacheAvailable
        false,  // ReturnOperationInfo
        false>  // OutputExistence
        (valueObject,
            false,
            valueObject,
            PropertyIds::toJSON,
            &toJSON,
            this->scriptContext,
            nullptr,
            &info))
    {
        // Any cache hit means the property is missing, so don't bother to do anything else
        return nullptr;
    }

    if (!CacheOperators::TryGetProperty<
        true,   // CheckLocal
        true,   // CheckProto
        true,   // CheckAccessor
        false,  // CheckMissing
        true,   // CheckPolymorphicInlineCache
        true,   // CheckTypePropertyCache
        false,  // IsInlineCacheAvailable
        true,   // IsPolymorphicInlineCacheAvailable
        false,  // ReturnOperationInfo
        false>  // OutputExistence
        (valueObject,
            false,
            valueObject,
            PropertyIds::toJSON,
            &toJSON,
            this->scriptContext,
            nullptr,
            &info))
    {
        if (!JavascriptOperators::GetProperty(valueObject, PropertyIds::toJSON, &toJSON, this->scriptContext, &info))
        {
            return nullptr;
        }
    }
    if (JavascriptConversion::IsCallable(toJSON))
    {
        if (key == nullptr)
        {
            key = this->scriptContext->GetIntegerString(keyIndex);
        }
        RecyclableObject* func = UnsafeVarTo<RecyclableObject>(toJSON);
        Var values[2];
        Arguments args(2, values);
        args.Values[0] = valueObject;
        args.Values[1] = key;
        BEGIN_SAFE_REENTRANT_CALL(this->scriptContext->GetThreadContext())
        {
            return JavascriptFunction::CallFunction<true>(func, func->GetEntryPoint(), args);
        }
        END_SAFE_REENTRANT_CALL;
    }
    return nullptr;
}

uint32
JSONStringifier::ReadArrayLength(_In_ RecyclableObject* value)
{
    JavascriptArray* arr = JavascriptArray::TryVarToNonES5Array(value);
    if (arr != nullptr)
    {
        return arr->GetLength();
    }

    int64 len = JavascriptConversion::ToLength(JavascriptOperators::OP_GetLength(value, this->scriptContext), this->scriptContext);
    if (len >= MaxCharCount)
    {
        // If the length goes more than MaxCharCount we will eventually fail (as OOM) in ConcatStringBuilder - so failing early.
        JavascriptError::ThrowRangeError(this->scriptContext, JSERR_OutOfBoundString);
    }
    return static_cast<uint32>(len);
}

JSONArray*
JSONStringifier::ReadArray(_In_ RecyclableObject* arr, _In_ JSONObjectStack* objectStack)
{
    PROBE_STACK(this->scriptContext, Constants::MinStackDefault);
    if (objectStack->Has(arr))
    {
        JavascriptError::ThrowTypeError(this->scriptContext, JSERR_JSONSerializeCircular);
    }
    JSONObjectStack stack = { 0 };
    stack.next = objectStack;
    stack.object = arr;

    // Increase indentation
    const charcount_t stepbackLength = this->indentLength;
    if (this->gapLength != 0)
    {
        this->indentLength = UInt32Math::Add(this->indentLength, this->gapLength);
    }

    const uint32 arrayLength = this->ReadArrayLength(arr);

    Recycler* recycler = this->scriptContext->GetRecycler();
#if ENABLE_DEBUG_CONFIG_OPTIONS
    const size_t maxSingleAllocBytes = static_cast<size_t>(recycler->GetRecyclerFlagsTable().MaxSingleAllocSizeInMB) * 1024 * 1024;
#else
    const size_t maxSingleAllocBytes = static_cast<size_t>(CONFIG_FLAG(MaxSingleAllocSizeInMB)) * 1024 * 1024;
#endif
    const size_t arraySize = AllocSizeMath::Mul(arrayLength, sizeof(JSONProperty));
    const size_t totalAllocSize = AllocSizeMath::Add(sizeof(JSONArray), arraySize);
    if (totalAllocSize == static_cast<size_t>(-1) || totalAllocSize >= maxSingleAllocBytes)
    {
        JavascriptError::ThrowRangeError(this->scriptContext, JSERR_OutOfBoundString);
    }
    JSONArray * jsonArray = RecyclerNewPlusZ(recycler, arraySize, JSONArray);

    jsonArray->length = arrayLength;
    auto computeArrayAccessState = [arrayLength](RecyclableObject* target, JavascriptArray*& outJsArray, bool& outCanDirectGet, bool& outIsDense)
    {
        outJsArray = JavascriptArray::TryVarToNonES5Array(target);
        outCanDirectGet = (outJsArray != nullptr && !outJsArray->IsCrossSiteObject());
        outIsDense = outCanDirectGet
            && outJsArray->HasNoMissingValues()
            && outJsArray->GetHead() != nullptr
            && outJsArray->GetHead()->left == 0
            && outJsArray->GetHead()->length >= arrayLength
#if ENABLE_COPYONACCESS_ARRAY
            && !VirtualTableInfo<JavascriptCopyOnAccessNativeIntArray>::HasVirtualTable(outJsArray)
#endif
            ;
    };

    JavascriptArray* jsArray = nullptr;
    bool canDirectGet = false;
    bool isDense = false;
    computeArrayAccessState(arr, jsArray, canDirectGet, isDense);
    const bool hasReplacer = this->HasReplacerFunction();

    for (uint32 i = 0; i < arrayLength; ++i)
    {
        Var value = nullptr;
        if (canDirectGet)
        {
            value = jsArray->DirectGetItem(i);
        }
        else
        {
            JavascriptOperators::GetItem(arr, i, &value, this->scriptContext);
        }

        // Defer GetIntegerString(i) until ToJSON or replacer actually needs the string key.
        // Non-dense arrays can invoke prototype getters on holes via DirectGetItem; refresh
        // array representation after any potentially reentrant access before advancing.
        bool mayReenter = hasReplacer || !isDense;
        bool elementHandled = false;
        if (!hasReplacer)
        {
            if (TaggedInt::Is(value))
            {
                JSONProperty* prop = &jsonArray->arr[i];
                prop->type = JSONContentType::Number;
                prop->numericValue.value = value;
                prop->numericValue.string = this->scriptContext->GetIntegerString(value);
                this->totalStringLength = UInt32Math::Add(this->totalStringLength, prop->numericValue.string->GetLength());
                elementHandled = true;
            }
#if FLOATVAR
            else if (JavascriptNumber::Is_NoTaggedIntCheck(value))
            {
                this->SetNumericProperty(JavascriptNumber::GetValue(value), value, &jsonArray->arr[i]);
                elementHandled = true;
            }
#endif
            else
            {
                RecyclableObject* valueObj = JavascriptOperators::TryFromVar<RecyclableObject>(value);
                if (valueObj != nullptr)
                {
                    TypeId typeId = JavascriptOperators::GetTypeId(valueObj);
                    if (typeId == TypeIds_String)
                    {
                        JSONProperty* prop = &jsonArray->arr[i];
                        prop->stringValue = UnsafeVarTo<JavascriptString>(valueObj);
                        prop->type = JSONContentType::String;
                        this->totalStringLength = UInt32Math::Add(this->totalStringLength, this->CalculateStringElementLengthCached(prop->stringValue));
                        elementHandled = true;
                    }
                    else if (typeId == TypeIds_Undefined || typeId == TypeIds_Symbol || typeId == TypeIds_Null)
                    {
                        this->SetNullProperty(&jsonArray->arr[i]);
                        elementHandled = true;
                    }
                    else if (typeId == TypeIds_Boolean)
                    {
                        JSONProperty* prop = &jsonArray->arr[i];
                        if (UnsafeVarTo<JavascriptBoolean>(valueObj)->GetValue() != FALSE)
                        {
                            prop->type = JSONContentType::True;
                            this->totalStringLength = UInt32Math::Add(this->totalStringLength, Constants::TrueStringLength);
                        }
                        else
                        {
                            prop->type = JSONContentType::False;
                            this->totalStringLength = UInt32Math::Add(this->totalStringLength, Constants::FalseStringLength);
                        }
                        elementHandled = true;
                    }
                    else
                    {
                        mayReenter = true;
                    }
                }
            }
        }

        if (!elementHandled)
        {
            this->ReadPropertyCore(nullptr, i, arr, &jsonArray->arr[i], value, &stack);
            if (jsonArray->arr[i].type == JSONContentType::Undefined)
            {
                // We append null string in case of Undefined
                this->SetNullProperty(&jsonArray->arr[i]);
            }
        }
        if (mayReenter)
        {
            computeArrayAccessState(arr, jsArray, canDirectGet, isDense);
        }
    }

    this->CalculateStringifiedLength(arrayLength, stepbackLength);

    // Restore indentataion
    this->indentLength = stepbackLength;

    return jsonArray;
}

void
JSONStringifier::AppendObjectElement(
    _In_ JavascriptString* propertyName,
    _In_ JSONObject* jsonObject,
    _In_ JSONObjectProperty* prop)
{
    // Undefined result is not concatenated
    if (prop->propertyValue.type != JSONContentType::Undefined)
    {
        // Increase length for the name of the property
        this->totalStringLength = UInt32Math::Add(this->totalStringLength, this->CalculateStringElementLengthCached(propertyName));
        // Increment length for concatenation of ":"
        UInt32Math::Inc(this->totalStringLength);
        if (this->gapLength != 0)
        {
            // If gap is specified, a space is appended
            UInt32Math::Inc(this->totalStringLength);
        }

        jsonObject->Push(*prop);
    }
}

void
JSONStringifier::ReadObjectElement(
    _In_ JavascriptString* propertyName,
    _In_ uint32 numericIndex,
    _In_ RecyclableObject* obj,
    _In_ JSONObject* jsonObject,
    _In_ JSONObjectStack* objectStack)
{
    JSONObjectProperty prop;
    prop.propertyName = propertyName;

    Var value = JavascriptOperators::GetItem(obj, numericIndex, this->scriptContext);

    this->ReadProperty(propertyName, obj, &prop.propertyValue, value, objectStack);

    this->AppendObjectElement(propertyName, jsonObject, &prop);
}

void
JSONStringifier::ReadObjectElement(
    _In_ JavascriptString* propertyName,
    _In_opt_ PropertyRecord const* propertyRecord,
    _In_ RecyclableObject* obj,
    _In_ JSONObject* jsonObject,
    _In_ JSONObjectStack* objectStack)
{
    JSONObjectProperty prop;
    prop.propertyName = propertyName;

    Var value = this->ReadValue(propertyName, propertyRecord, obj);

    this->ReadProperty(propertyName, obj, &prop.propertyValue, value, objectStack);

    this->AppendObjectElement(propertyName, jsonObject, &prop);
}

// Calculates how many additional characters are needed for printing the Object/Array structure
// This includes commas, brackets, and gap (if any)
void
JSONStringifier::CalculateStringifiedLength(uint32 propertyCount, charcount_t stepbackLength)
{
    if (propertyCount == 0)
    {
        // Empty object is always represented as "{}" (and arrays are "[]")
        this->totalStringLength = UInt32Math::Add(this->totalStringLength, 2);
    }
    else if (this->gapLength == 0)
    {
        // Concatenate the comma separators, one for all but the last property
        this->totalStringLength = UInt32Math::Add(this->totalStringLength, propertyCount - 1);
        // Wrap the object with curly braces
        this->totalStringLength = UInt32Math::Add(this->totalStringLength, 2);
    }
    else
    {
        // Separator is the concatenation of comma, line feed, and indent
        // Therefore length is 2 + indentLength
        charcount_t separatorLength = UInt32Math::Add(this->indentLength, 2);
        // Separators are inserted after all but the last property
        charcount_t totalSeparatorsLength = UInt32Math::Mul(separatorLength, propertyCount - 1);
        this->totalStringLength = UInt32Math::Add(this->totalStringLength, totalSeparatorsLength);

        // Properties are wrapped by open bracket, line feed, indent, line feed, stepback, and close bracket
        // That amounts to an additional length of 4 + indentLength + stepbackLength
        this->totalStringLength = UInt32Math::Add(this->totalStringLength, 4);
        this->totalStringLength = UInt32Math::Add(this->totalStringLength, stepbackLength);
        this->totalStringLength = UInt32Math::Add(this->totalStringLength, this->indentLength);
    }
}

void
JSONStringifier::ReadProxy(_In_ JavascriptProxy* proxyObject, _In_ JSONObject* jsonObject, _In_ JSONObjectStack* stack)
{
    JavascriptArray* ownPropertyNames = proxyObject->PropertyKeysTrap(JavascriptProxy::KeysTrapKind::GetOwnPropertyNamesKind, this->scriptContext);

    // filter enumerable keys
    uint32 resultLength = ownPropertyNames->GetLength();
    for (uint32 i = 0; i < resultLength; i++)
    {
        Var element = ownPropertyNames->DirectGetItem(i);

        // Array should only have string elements, but let's check to be safe
        JavascriptString* propertyName = JavascriptOperators::TryFromVar<JavascriptString>(element);
        Assert(propertyName);
        if (propertyName != nullptr)
        {
            PropertyDescriptor propertyDescriptor;
            PropertyRecord const* propertyRecord;
            JavascriptConversion::ToPropertyKey(propertyName, scriptContext, &propertyRecord, nullptr);
            if (JavascriptOperators::GetOwnPropertyDescriptor(proxyObject, propertyRecord->GetPropertyId(), scriptContext, &propertyDescriptor))
            {
                if (propertyDescriptor.IsEnumerable())
                {
                    this->ReadObjectElement(propertyName, propertyRecord, proxyObject, jsonObject, stack);
                }
            }
        }
    }
}

JSONObject*
JSONStringifier::ReadObject(_In_ RecyclableObject* obj, _In_ JSONObjectStack* objectStack)
{
    PROBE_STACK(this->scriptContext, Constants::MinStackDefault);
    if (objectStack->Has(obj))
    {
        JavascriptError::ThrowTypeError(this->scriptContext, JSERR_JSONSerializeCircular);
    }
    JSONObjectStack stack = { 0 };
    stack.next = objectStack;
    stack.object = obj;

    // Increase indentation
    const charcount_t stepbackLength = this->indentLength;
    if (this->gapLength != 0)
    {
        this->indentLength = UInt32Math::Add(this->indentLength, this->gapLength);
    }

    Recycler* recycler = this->scriptContext->GetRecycler();
    JSONObject* jsonObject = RecyclerNew(recycler, JSONObject, recycler);

    // If we are given a property list, we should only read the listed properties
    if (this->propertyList != nullptr)
    {
        FOREACH_SLIST_ENTRY(PropertyListElement, entry, this->propertyList)
        {
            this->ReadObjectElement(entry.propertyName, entry.propertyRecord, obj, jsonObject, &stack);
        }
        NEXT_SLIST_ENTRY;
    }
    else
    {
        // Enumerating proxies is different than normal objects, so enumerate them separately
        JavascriptProxy* proxyObject = JavascriptOperators::TryFromVar<JavascriptProxy>(obj);
        if (proxyObject != nullptr)
        {
            this->ReadProxy(proxyObject, jsonObject, &stack);
        }
        else
        {
            JavascriptStaticEnumerator enumerator;
            EnumeratorCache* cache = this->scriptContext->GetLibrary()->GetStringifyCache(obj->GetType());
            if (obj->GetEnumerator(&enumerator, EnumeratorFlags::SnapShotSemantics | EnumeratorFlags::EphemeralReference | EnumeratorFlags::UseCache, this->scriptContext, cache))
            {
                // ES2025 SerializeJSONObject: snapshot all enumerable own string keys
                // upfront before invoking getters/toJSON/replacer so properties deleted
                // during stringification are still visited with Get(value, P).
                ObjectKeyList* keyList = RecyclerNew(recycler, ObjectKeyList, recycler);
                JavascriptString* propertyName = nullptr;
                PropertyId nextKey = Constants::NoProperty;
                while ((propertyName = enumerator.MoveAndGetNext(nextKey)) != nullptr)
                {
                    const uint32 numericIndex = enumerator.GetCurrentItemIndex();
                    if (numericIndex != Constants::InvalidSourceIndex)
                    {
                        keyList->Push(ObjectKeyElement(propertyName, nullptr, numericIndex));
                    }
                    else
                    {
                        PropertyRecord const * propertyRecord = nullptr;
                        if (nextKey == Constants::NoProperty)
                        {
                            this->scriptContext->GetOrAddPropertyRecord(propertyName, &propertyRecord);
                        }
                        keyList->Push(ObjectKeyElement(propertyName, propertyRecord, Constants::InvalidSourceIndex));
                    }
                }
                keyList->Reverse();
                FOREACH_SLIST_ENTRY(ObjectKeyElement, entry, keyList)
                {
                    if (entry.numericIndex != Constants::InvalidSourceIndex)
                    {
                        this->ReadObjectElement(entry.propertyName, entry.numericIndex, obj, jsonObject, &stack);
                    }
                    else
                    {
                        this->ReadObjectElement(entry.propertyName, entry.propertyRecord, obj, jsonObject, &stack);
                    }
                }
                NEXT_SLIST_ENTRY;
            }
        }
    }
    // JSONObject is an SList, which only has push/pop, so need to reverse list for it to be in order
    jsonObject->Reverse();
    const uint propertyCount = jsonObject->Count();

    this->CalculateStringifiedLength(propertyCount, stepbackLength);

    // Restore indent level
    this->indentLength = stepbackLength;

    return jsonObject;
}

Var
JSONStringifier::CallReplacerFunction(_In_opt_ RecyclableObject* holder, _In_ JavascriptString* key, _In_ Var value)
{
    Var values[3];
    Arguments args(0, values);

    args.Info.Count = 3;
    args.Values[0] = holder;
    args.Values[1] = key;
    args.Values[2] = value;

    BEGIN_SAFE_REENTRANT_CALL(this->scriptContext->GetThreadContext())
    {
        return JavascriptFunction::CallFunction<true>(this->replacerFunction, this->replacerFunction->GetEntryPoint(), args);
    }
    END_SAFE_REENTRANT_CALL;
}

void
JSONStringifier::SetNullProperty(_Out_ JSONProperty* prop)
{
    prop->type = JSONContentType::Null;
    this->totalStringLength = UInt32Math::Add(this->totalStringLength, Constants::NullStringLength);
}

void
JSONStringifier::SetNumericProperty(double value, _In_ Var valueVar, _Out_ JSONProperty* prop)
{
    if (NumberUtilities::IsFinite(value))
    {
        prop->type = JSONContentType::Number;
        prop->numericValue.value = valueVar;
        prop->numericValue.string = JavascriptConversion::ToString(valueVar, this->scriptContext);
        this->totalStringLength = UInt32Math::Add(this->totalStringLength, prop->numericValue.string->GetLength());
    }
    else
    {
        this->SetNullProperty(prop);
    }
}

// Cache per-JSONStringifier escaped string lengths keyed by pointer identity.
// Safe across GC because every cached JavascriptString* stays live in the
// JSONProperty tree for the lifetime of this stack-allocated JSONStringifier
// and Recycler is non-moving.
charcount_t
JSONStringifier::CalculateStringElementLengthCached(_In_ JavascriptString* str)
{
    const uint32 idx = static_cast<uint32>(reinterpret_cast<uintptr_t>(str) >> 5) & (StringLengthCacheSize - 1);
    if (this->stringLengthCache[idx].str == str)
    {
        return this->stringLengthCache[idx].length;
    }
    const charcount_t len = CalculateStringElementLength(str);
    this->stringLengthCache[idx].str = str;
    this->stringLengthCache[idx].length = len;
    return len;
}

// Strings may need to be escaped, so the length requires some calculation
charcount_t
JSONStringifier::CalculateStringElementLength(_In_ JavascriptString* str)
{
    const charcount_t strLength = str->GetLength();

    // To avoid overflow checks, use uint64 for intermediate size calculation. We cannot overflow uint64,
    // as stringification will be at most a 5x expansion of the original string (which has max length INT_MAX - 1)
    //
    // All JSON strings are enclosed in double quotes, so add 2 to the length to account for them
    uint64 escapedStrLength = strLength + 2;
    const char16* bufferStart = str->GetString();
    const char16* bufferEnd = bufferStart + strLength;
    const char16* index = bufferStart;

#if defined(__aarch64__)
    const uint16x8_t vSpace = vdupq_n_u16(0x0020);
    const uint16x8_t vQuote = vdupq_n_u16(0x0022);
    const uint16x8_t vSlash = vdupq_n_u16(0x005C);
    const uint16x8_t vSurrogateMask = vdupq_n_u16(0xF800);
    const uint16x8_t vSurrogateTag = vdupq_n_u16(0xD800);
#else
    auto hasZero16 = [](uint64 x) -> uint64
    {
        return (x - 0x0001000100010001ULL) & ~x & 0x8000800080008000ULL;
    };
#endif

    while (index < bufferEnd)
    {
#if defined(__aarch64__)
        while (index + 16 <= bufferEnd)
        {
            const uint16_t* p = reinterpret_cast<const uint16_t*>(index);
            uint16x8_t v0 = vld1q_u16(p);
            uint16x8_t v1 = vld1q_u16(p + 8);
            uint16x8_t m0 = vorrq_u16(
                vorrq_u16(vcltq_u16(v0, vSpace), vceqq_u16(v0, vQuote)),
                vorrq_u16(vceqq_u16(v0, vSlash), vceqq_u16(vandq_u16(v0, vSurrogateMask), vSurrogateTag)));
            uint16x8_t m1 = vorrq_u16(
                vorrq_u16(vcltq_u16(v1, vSpace), vceqq_u16(v1, vQuote)),
                vorrq_u16(vceqq_u16(v1, vSlash), vceqq_u16(vandq_u16(v1, vSurrogateMask), vSurrogateTag)));
            if (vmaxvq_u16(vorrq_u16(m0, m1)) != 0)
            {
                break;
            }
            index += 16;
        }
        while (index + 8 <= bufferEnd)
        {
            uint16x8_t v = vld1q_u16(reinterpret_cast<const uint16_t*>(index));
            uint16x8_t m = vorrq_u16(
                vorrq_u16(vcltq_u16(v, vSpace), vceqq_u16(v, vQuote)),
                vorrq_u16(vceqq_u16(v, vSlash), vceqq_u16(vandq_u16(v, vSurrogateMask), vSurrogateTag)));
            if (vmaxvq_u16(m) != 0)
            {
                break;
            }
            index += 8;
        }
#else
        while (index + 4 <= bufferEnd)
        {
            uint64 w;
            memcpy(&w, index, sizeof(w));
            uint64 special =
                hasZero16(w & 0xFFE0FFE0FFE0FFE0ULL) |
                hasZero16(w ^ 0x0022002200220022ULL) |
                hasZero16(w ^ 0x005C005C005C005CULL) |
                hasZero16((w & 0xF800F800F800F800ULL) ^ 0xD800D800D800D800ULL);
            if (special != 0)
            {
                break;
            }
            index += 4;
        }
#endif
        if (index >= bufferEnd)
        {
            break;
        }

        // Advance past the clean scalar prefix inside the matched lane without
        // restarting SIMD on every safe code unit.
        while (index < bufferEnd)
        {
            char16 currentCharacter = *index;
            if (currentCharacter >= _u(' ') && currentCharacter != _u('"') && currentCharacter != _u('\\')
                && !utf8::IsHighSurrogateChar(currentCharacter) && !utf8::IsLowSurrogateChar(currentCharacter))
            {
                ++index;
                continue;
            }

            // Some characters may require an escape sequence. We can use the escapeMapCount table
            // to determine how many extra characters are needed
            if (currentCharacter < _countof(LazyJSONString::escapeMapCount))
            {
                escapedStrLength += LazyJSONString::escapeMapCount[currentCharacter];
            }
            else if (utf8::IsLowSurrogateChar(currentCharacter))
            {
                // Lone trailing-surrogate code units should be escaped.
                // They will always need 5 extra characters for the escape sequence, ie: \udbff
                escapedStrLength += 5;
            }
            else if (utf8::IsHighSurrogateChar(currentCharacter))
            {
                if (index + 1 < bufferEnd && utf8::IsLowSurrogateChar(*(index + 1)))
                {
                    // Regular surrogate pairs are handled normally - skip the trailing-surrogate code unit.
                    index++;
                }
                else
                {
                    // High-surrogate code unit not followed by a trailing-surrogate code unit should be escaped.
                    escapedStrLength += 5;
                }
            }
            ++index;
            break;
        }
    }
    if (escapedStrLength > UINT32_MAX)
    {
        Js::Throw::OutOfMemory();
    }
    return static_cast<charcount_t>(escapedStrLength);
}

void
JSONStringifier::ReadData(_In_ RecyclableObject* valueObj, _Out_ JSONProperty* prop)
{
    TypeId typeId = JavascriptOperators::GetTypeId(valueObj);

    switch (typeId)
    {
    case TypeIds_Null:
        this->SetNullProperty(prop);
        return;

    case TypeIds_Boolean:
        if (UnsafeVarTo<JavascriptBoolean>(valueObj)->GetValue() != FALSE)
        {
            prop->type = JSONContentType::True;
            this->totalStringLength = UInt32Math::Add(this->totalStringLength, Constants::TrueStringLength);
        }
        else
        {
            prop->type = JSONContentType::False;
            this->totalStringLength = UInt32Math::Add(this->totalStringLength, Constants::FalseStringLength);
        }
        return;

    case TypeIds_Int64Number:
        this->SetNumericProperty(static_cast<double>(UnsafeVarTo<JavascriptInt64Number>(valueObj)->GetValue()), valueObj, prop);
        return;

    case TypeIds_UInt64Number:
        this->SetNumericProperty(static_cast<double>(UnsafeVarTo<JavascriptUInt64Number>(valueObj)->GetValue()), valueObj, prop);
        return;

#if !FLOATVAR
    case TypeIds_Number:
        this->SetNumericProperty(JavascriptNumber::GetValue(valueObj), valueObj, prop);
        return;
#endif

    case TypeIds_String:
        prop->stringValue = UnsafeVarTo<JavascriptString>(valueObj);
        prop->type = JSONContentType::String;
        this->totalStringLength = UInt32Math::Add(this->totalStringLength, this->CalculateStringElementLengthCached(prop->stringValue));
        return;

    case TypeIds_BigInt:
        // SerializeJSONProperty has no wire representation for BigInt and
        // throws after toJSON/replacer handling.
        JavascriptError::ThrowTypeError(this->scriptContext, VBSERR_TypeMismatch, _u("JSON.stringify BigInt"));
        return;

    case TypeIds_Symbol:
        // Treat symbols as undefined
    case TypeIds_Undefined:
        // If undefined is in an object, it is not included in the string, and if it is an array element it will show up as "null"
        // Given that, we can't caluclate the string length here and instead we do it at the usage points
        prop->type = JSONContentType::Undefined;
        return;

    default:
        Assert(UNREACHED);
        prop->type = JSONContentType::Undefined;
        return;
    }
}

void
JSONStringifier::ReadData(_In_ Var value, _Out_ JSONProperty* prop)
{
    RecyclableObject* valueObj = JavascriptOperators::TryFromVar<RecyclableObject>(value);
    if (valueObj != nullptr)
    {
        ReadData(valueObj, prop);
        return;
    }

    // If value isn't a RecyclableObject, it must be a tagged number

    TypeId typeId = JavascriptOperators::GetTypeId(value);
    switch (typeId)
    {
    case TypeIds_Integer:
    {
        prop->type = JSONContentType::Number;
        prop->numericValue.value = value;
        prop->numericValue.string = this->scriptContext->GetIntegerString(value);
        this->totalStringLength = UInt32Math::Add(this->totalStringLength, prop->numericValue.string->GetLength());
        return;
    }
#if FLOATVAR
    case TypeIds_Number:
        this->SetNumericProperty(JavascriptNumber::GetValue(value), value, prop);
        return;
#endif
    default:
        Assume(UNREACHED);
        prop->type = JSONContentType::Undefined;
        return;
    }
}

void
RecheckValue(_In_ Var value, _Out_ RecyclableObject** valueObj, _Out_ bool* isObject)
{
    *valueObj = JavascriptOperators::TryFromVar<RecyclableObject>(value);
    if (*valueObj != nullptr)
    {
        *isObject = JavascriptOperators::IsObject(value) != FALSE;
    }
    else
    {
        *isObject = false;
    }
}

void
JSONStringifier::ReadProperty(
    _In_ JavascriptString* key,
    _In_opt_ RecyclableObject* holder,
    _Out_ JSONProperty* prop,
    _In_ Var value,
    _In_ JSONObjectStack* objectStack)
{
    this->ReadPropertyCore(key, 0, holder, prop, value, objectStack);
}

void
JSONStringifier::ReadPropertyCore(
    _In_opt_ JavascriptString* key,
    uint32 keyIndex,
    _In_opt_ RecyclableObject* holder,
    _Out_ JSONProperty* prop,
    _In_ Var value,
    _In_ JSONObjectStack* objectStack)
{
    if (this->replacerFunction == nullptr)
    {
        if (TaggedInt::Is(value))
        {
            prop->type = JSONContentType::Number;
            prop->numericValue.value = value;
            prop->numericValue.string = this->scriptContext->GetIntegerString(value);
            this->totalStringLength = UInt32Math::Add(this->totalStringLength, prop->numericValue.string->GetLength());
            return;
        }
#if FLOATVAR
        if (JavascriptNumber::Is_NoTaggedIntCheck(value))
        {
            this->SetNumericProperty(JavascriptNumber::GetValue(value), value, prop);
            return;
        }
#endif
    }

    // Save these to avoid having to recheck conditions unless value is modified by ToJSON or a replacer function
    RecyclableObject* valueObj = JavascriptOperators::TryFromVar<RecyclableObject>(value);
    bool isObject = false;
    if (valueObj)
    {
        TypeId typeId = JavascriptOperators::GetTypeId(valueObj);
        if (this->replacerFunction == nullptr)
        {
            if (typeId == TypeIds_String)
            {
                prop->stringValue = UnsafeVarTo<JavascriptString>(valueObj);
                prop->type = JSONContentType::String;
                this->totalStringLength = UInt32Math::Add(this->totalStringLength, this->CalculateStringElementLengthCached(prop->stringValue));
                return;
            }
            if (typeId == TypeIds_Null)
            {
                this->SetNullProperty(prop);
                return;
            }
            if (typeId == TypeIds_Undefined || typeId == TypeIds_Symbol)
            {
                prop->type = JSONContentType::Undefined;
                return;
            }
            if (typeId == TypeIds_Boolean)
            {
                if (UnsafeVarTo<JavascriptBoolean>(valueObj)->GetValue() != FALSE)
                {
                    prop->type = JSONContentType::True;
                    this->totalStringLength = UInt32Math::Add(this->totalStringLength, Constants::TrueStringLength);
                }
                else
                {
                    prop->type = JSONContentType::False;
                    this->totalStringLength = UInt32Math::Add(this->totalStringLength, Constants::FalseStringLength);
                }
                return;
            }
        }

        isObject = JavascriptOperators::IsObject(valueObj) != FALSE;
        // SerializeJSONProperty consults toJSON for BigInt primitives as
        // well as objects (ES2020, step 2).
        if (isObject || typeId == TypeIds_BigInt)
        {
            PROBE_STACK(this->scriptContext, Constants::MinStackDefault);
            Var toJSONValue = this->ToJSON(key, keyIndex, valueObj);
            if (toJSONValue != nullptr)
            {
                value = toJSONValue;
                RecheckValue(toJSONValue, &valueObj, &isObject);
            }
        }
    }

    // If user provided a replacer function, we need to call it
    if (this->replacerFunction != nullptr)
    {
        PROBE_STACK(this->scriptContext, Constants::MinStackDefault);
        if (key == nullptr)
        {
            key = this->scriptContext->GetIntegerString(keyIndex);
        }
        value = this->CallReplacerFunction(holder, key, value);
        RecheckValue(value, &valueObj, &isObject);
    }

    if (valueObj != nullptr)
    {
        // Callable JS objects are undefined, but we still stringify callable host objects
        // Host object case is for compat with old implementation, but isn't defined in the
        // spec, so we should consider removing it
        if (JavascriptConversion::IsCallable(valueObj) && JavascriptOperators::IsJsNativeObject(valueObj))
        {
            prop->type = JSONContentType::Undefined;
            return;
        }

        if (JavascriptOperators::IsArray(valueObj))
        {
            prop->type = JSONContentType::Array;
            prop->arr = this->ReadArray(valueObj, objectStack);
            return;
        }

        Var primitive = this->TryConvertPrimitiveObject(valueObj);
        if (primitive != nullptr)
        {
            value = primitive;
            RecheckValue(value, &valueObj, &isObject);
        }

        if (isObject)
        {
            JavascriptString* rawString = nullptr;
            if (JSON::IsRawJSONObject(valueObj, this->scriptContext, &rawString))
            {
                prop->type = JSONContentType::RawJSON;
                prop->stringValue = rawString;
                this->totalStringLength = UInt32Math::Add(this->totalStringLength, rawString->GetLength());
                this->hasRawJSON = true;
                return;
            }
            prop->type = JSONContentType::Object;
            prop->obj = this->ReadObject(valueObj, objectStack);
            return;
        }

        if (valueObj != nullptr)
        {
            this->ReadData(valueObj, prop);
            return;
        }
    }
    this->ReadData(value, prop);
    return;
}

} // namespace Js
