//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#include "RuntimeLibraryPch.h"

namespace Js
{
    namespace
    {
        static_assert(sizeof(char16) == 2, "char16 must be 2 bytes");

        inline uint32 MixSimpleVarHash(Var key)
        {
            if (TaggedInt::Is(key))
            {
                uint32 v = static_cast<uint32>(TaggedInt::ToInt32(key)) * 0x9e3779b1u;
                return v ^ (v >> 16);
            }
            return static_cast<uint32>(reinterpret_cast<uintptr_t>(key) >> 4);
        }

        inline uint32 HashDoubleSameValueZero(double d)
        {
            if (JavascriptNumber::IsNan(d))
            {
                return 0x517cc1b7u;
            }
            if (d == 0.0)
            {
                d = 0.0;
            }
            uint64 v = 0;
            memcpy(&v, &d, sizeof(v));
            v ^= v >> 33;
            v *= 0xff51afd7ed558ccdULL;
            return static_cast<uint32>(v ^ (v >> 32));
        }

        inline uint32 HashChar16(const char16* s, charcount_t len)
        {
            if (len == 0)
            {
                return 0x9e3779b9u;
            }
            if (len == 1)
            {
                uint32 h = static_cast<uint32>(s[0]) * 0x9e3779b1u;
                return h ^ (h >> 16);
            }
            if (len == 2)
            {
                uint32 v = 0;
                memcpy(&v, s, sizeof(uint32));
                uint32 h = v * 0x9e3779b1u;
                return h ^ (h >> 16);
            }
            if (len == 3)
            {
                uint32 v = 0;
                memcpy(&v, s, sizeof(uint32));
                uint64 k = static_cast<uint64>(v) | (static_cast<uint64>(s[2]) << 32);
                k *= 0x9e3779b185ebca87ULL;
                return static_cast<uint32>(k ^ (k >> 32));
            }
            if (len <= 8)
            {
                uint64 lo = 0, hi = 0;
                memcpy(&lo, s, sizeof(uint64));
                memcpy(&hi, s + len - 4, sizeof(uint64));
                uint64 h = (lo * 0x9e3779b185ebca87ULL) ^ (hi * 0xc2b2ae3d27d4eb4fULL) ^ (static_cast<uint64>(len) << 32);
                h ^= h >> 33;
                h *= 0xff51afd7ed558ccdULL;
                return static_cast<uint32>(h ^ (h >> 32));
            }

            uint64 h = static_cast<uint64>(len) * 0x9e3779b185ebca87ULL;
            const char16* p = s;
            const char16* end = s + len - 4;
            while (p < end)
            {
                uint64 w = 0;
                memcpy(&w, p, sizeof(uint64));
                h = (h ^ w) * 0xc2b2ae3d27d4eb4fULL;
                h ^= h >> 29;
                p += 4;
            }
            uint64 tail = 0;
            memcpy(&tail, end, sizeof(uint64));
            h = (h ^ tail) * 0x9e3779b185ebca87ULL;
            h ^= h >> 33;
            h *= 0xff51afd7ed558ccdULL;
            return static_cast<uint32>(h ^ (h >> 32));
        }

        inline uint32 ComputeComplexVarHash(Var key, TypeId* outTypeId)
        {
            if (TaggedInt::Is(key))
            {
                *outTypeId = TypeIds_Integer;
                return HashDoubleSameValueZero(static_cast<double>(TaggedInt::ToInt32(key)));
            }

            TypeId typeId = JavascriptOperators::GetTypeId(key);
            *outTypeId = typeId;
            switch (typeId)
            {
            case TypeIds_String:
            {
                JavascriptString* str = UnsafeVarTo<JavascriptString>(key);
                const char16* buf = str->GetString();
                charcount_t len = str->GetLength();
                return HashChar16(buf, len);
            }
            case TypeIds_Number:
                return HashDoubleSameValueZero(JavascriptNumber::GetValue(key));
            case TypeIds_Int64Number:
            {
                int64 v = UnsafeVarTo<JavascriptInt64Number>(key)->GetValue();
                double d = static_cast<double>(v);
                if (d < -9223372036854775808.0 || d >= 9223372036854775808.0 || v != static_cast<int64>(d))
                {
                    uint64 uv = static_cast<uint64>(v);
                    uv ^= uv >> 33;
                    uv *= 0xff51afd7ed558ccdULL;
                    return static_cast<uint32>(uv ^ (uv >> 32));
                }
                return HashDoubleSameValueZero(d);
            }
            case TypeIds_UInt64Number:
            {
                uint64 v = UnsafeVarTo<JavascriptUInt64Number>(key)->GetValue();
                double d = static_cast<double>(v);
                if (d >= 18446744073709551616.0 || v != static_cast<uint64>(d))
                {
                    uint64 uv = v;
                    uv ^= uv >> 33;
                    uv *= 0xff51afd7ed558ccdULL;
                    return static_cast<uint32>(uv ^ (uv >> 32));
                }
                return HashDoubleSameValueZero(d);
            }
            case TypeIds_BigInt:
                return UnsafeVarTo<JavascriptBigInt>(key)->GetHashCode();
            default:
                return MixSimpleVarHash(key);
            }
        }

        inline bool ComplexVarEquals(Var existingKey, Var lookupKey, TypeId lookupTypeId)
        {
            if (existingKey == lookupKey)
            {
                return true;
            }
            if (existingKey == nullptr)
            {
                return false;
            }
            if (lookupTypeId == TypeIds_String)
            {
                if (JavascriptOperators::GetTypeId(existingKey) != TypeIds_String)
                {
                    return false;
                }
                JavascriptString* a = UnsafeVarTo<JavascriptString>(existingKey);
                JavascriptString* b = UnsafeVarTo<JavascriptString>(lookupKey);
                const charcount_t len = b->GetLength();
                if (a->GetLength() != len)
                {
                    return false;
                }
                const char16* pa = a->GetString();
                const char16* pb = b->GetString();
                return pa == pb || wmemcmp(pa, pb, len) == 0;
            }
            return JavascriptConversion::SameValueZero(existingKey, lookupKey);
        }
    }

    /*
     * Ownership record (doc/memory-management.md section 3) for FlatMapTable<isComplex>:
     * - Resource / creation call: FlatMapTable (RecyclerNew) and backing MapSlot[]
     *   (RecyclerNewArrayZ) created by JavascriptMap::{SetOnEmptyMap, PromoteToComplexVarMap}.
     * - Domain / allocator: ScriptContext Recycler GC heap; MapSlot holds Field(Var) key,
     *   Field(Var) value, Field(MapDataNode*) node (write-barriered, GC-scanned) and
     *   uintptr_t state (0=empty, 1=tombstone, (hash<<2)|3=occupied; bit 0 set when non-zero
     *   so conservative GC never treats hash state as a heap pointer).
     * - Owner / transfer / aliases: Solely owned by parent JavascriptMap via u.simpleVarMap
     *   or u.complexVarMap; MapDataNode lifetime remains managed by MapDataList for
     *   JavascriptMapIterator.
     * - Borrow invalidation: Rehash() allocates newSlots before mutating slots/capacity;
     *   hash computation (including JavascriptString::GetString()) completes before probing
     *   so the probe loop never allocates or invokes user code.
     * - Failure / cleanup: Delete clears key/value/node to nullptr (no stale retention);
     *   OOM during Rehash or list.Append leaves existing table intact; Recycler sweeps
     *   unreachable tables and old slot arrays.
     */
    struct FlatMapSlot
    {
        Field(Var) key;
        Field(Var) value;
        Field(JavascriptMap::MapDataNode*) node;
        uintptr_t state;
    };

    template <bool isComplex>
    class FlatMapTable
    {
    private:
        static const uint32 kMinCapacity = 8;
        static const uint32 kMaxCapacity = 1u << 28;
        static const uint32 kInvalidIndex = static_cast<uint32>(-1);

        Field(FlatMapSlot*) slots;
        Field(uint32) capacity;
        Field(uint32) count;
        Field(uint32) tombstones;
        FieldNoBarrier(Recycler*) recycler;

        static uint32 ComputeCapacityFor(uint32 minEntries)
        {
            uint32 cap = kMinCapacity;
            while (cap < kMaxCapacity && static_cast<uint64>(minEntries) * 9 >= static_cast<uint64>(cap) * 7)
            {
                cap <<= 1;
            }
            if (static_cast<uint64>(minEntries) * 9 >= static_cast<uint64>(cap) * 7)
            {
                Throw::OutOfMemory();
            }
            return cap;
        }

        static inline uintptr_t MakeState(uint32 rawHash)
        {
            return (static_cast<uintptr_t>(rawHash) << 2) | static_cast<uintptr_t>(3);
        }

        static inline uint32 ComputeHash(Var key, TypeId* outTypeId)
        {
            if (isComplex)
            {
                return ComputeComplexVarHash(key, outTypeId);
            }
            *outTypeId = TypeIds_Limit;
            return MixSimpleVarHash(key);
        }

        void Rehash(uint32 newCapacity)
        {
            FlatMapSlot* newSlots = RecyclerNewArrayZ(this->recycler, FlatMapSlot, newCapacity);
            const uint32 newMask = newCapacity - 1;
            FlatMapSlot* oldSlots = this->slots;
            const uint32 oldCap = this->capacity;

            for (uint32 i = 0; i < oldCap; i++)
            {
                const FlatMapSlot& oldSlot = oldSlots[i];
                if (oldSlot.state >= 3)
                {
                    uint32 idx = static_cast<uint32>(oldSlot.state >> 2) & newMask;
                    while (newSlots[idx].state != 0)
                    {
                        idx = (idx + 1) & newMask;
                    }
                    newSlots[idx].key = oldSlot.key;
                    newSlots[idx].value = oldSlot.value;
                    newSlots[idx].node = oldSlot.node;
                    newSlots[idx].state = oldSlot.state;
                }
            }

            this->slots = newSlots;
            this->capacity = newCapacity;
            this->tombstones = 0;
        }

    public:
        FlatMapTable(Recycler* recycler, uint32 initialEntries = 0)
            : capacity(ComputeCapacityFor(initialEntries)),
              count(0),
              tombstones(0),
              recycler(recycler)
        {
            this->slots = RecyclerNewArrayZ(recycler, FlatMapSlot, this->capacity);
        }

        uint32 Count() const { return this->count; }

        void Clear()
        {
            if (this->capacity > kMinCapacity)
            {
                FlatMapSlot* newSlots = RecyclerNewArrayZ(this->recycler, FlatMapSlot, kMinCapacity);
                this->slots = newSlots;
                this->capacity = kMinCapacity;
                this->count = 0;
                this->tombstones = 0;
            }
            else
            {
                this->count = 0;
                this->tombstones = 0;
                FlatMapSlot* localSlots = this->slots;
                const uint32 cap = this->capacity;
                for (uint32 i = 0; i < cap; i++)
                {
                    localSlots[i].key = nullptr;
                    localSlots[i].value = nullptr;
                    localSlots[i].node = nullptr;
                    localSlots[i].state = 0;
                }
            }
        }

        bool TryGetValue(Var key, Var* valueOut) const
        {
            TypeId lookupType = TypeIds_Limit;
            const uint32 rawHash = ComputeHash(key, &lookupType);
            const uintptr_t tag = MakeState(rawHash);
            const uint32 mask = this->capacity - 1;
            const FlatMapSlot* localSlots = this->slots;
            uint32 idx = rawHash & mask;

            for (;;)
            {
                const FlatMapSlot& s = localSlots[idx];
                if (s.key == key)
                {
                    *valueOut = s.value;
                    return true;
                }
                if (isComplex && s.state == tag && ComplexVarEquals(s.key, key, lookupType))
                {
                    *valueOut = s.value;
                    return true;
                }
                if (s.state == 0)
                {
                    return false;
                }
                idx = (idx + 1) & mask;
            }
        }

        bool ContainsKey(Var key) const
        {
            TypeId lookupType = TypeIds_Limit;
            const uint32 rawHash = ComputeHash(key, &lookupType);
            const uintptr_t tag = MakeState(rawHash);
            const uint32 mask = this->capacity - 1;
            const FlatMapSlot* localSlots = this->slots;
            uint32 idx = rawHash & mask;

            for (;;)
            {
                const FlatMapSlot& s = localSlots[idx];
                if (s.key == key)
                {
                    return true;
                }
                if (isComplex && s.state == tag && ComplexVarEquals(s.key, key, lookupType))
                {
                    return true;
                }
                if (s.state == 0)
                {
                    return false;
                }
                idx = (idx + 1) & mask;
            }
        }

        bool TryRemove(Var key, JavascriptMap::MapDataNode** nodeOut)
        {
            TypeId lookupType = TypeIds_Limit;
            const uint32 rawHash = ComputeHash(key, &lookupType);
            const uintptr_t tag = MakeState(rawHash);
            const uint32 mask = this->capacity - 1;
            FlatMapSlot* localSlots = this->slots;
            uint32 idx = rawHash & mask;

            for (;;)
            {
                FlatMapSlot& s = localSlots[idx];
                if (s.key == key || (isComplex && s.state == tag && ComplexVarEquals(s.key, key, lookupType)))
                {
                    *nodeOut = s.node;
                    s.key = nullptr;
                    s.value = nullptr;
                    s.node = nullptr;
                    s.state = 1;
                    this->count--;
                    this->tombstones++;
                    return true;
                }
                if (s.state == 0)
                {
                    return false;
                }
                idx = (idx + 1) & mask;
            }
        }

        void Set(Var key, Var value, JavascriptMap::MapDataList& list)
        {
            TypeId lookupType = TypeIds_Limit;
            const uint32 rawHash = ComputeHash(key, &lookupType);
            const uintptr_t tag = MakeState(rawHash);
            uint32 mask = this->capacity - 1;
            FlatMapSlot* localSlots = this->slots;
            uint32 idx = rawHash & mask;
            uint32 firstTombstone = kInvalidIndex;

            for (;;)
            {
                FlatMapSlot& s = localSlots[idx];
                if (s.key == key || (isComplex && s.state == tag && ComplexVarEquals(s.key, key, lookupType)))
                {
                    s.value = value;
                    s.node->data = JavascriptMap::MapDataKeyValuePair(s.key, value);
                    return;
                }
                if (s.state == 0)
                {
                    break;
                }
                if (s.state == 1 && firstTombstone == kInvalidIndex)
                {
                    firstTombstone = idx;
                }
                idx = (idx + 1) & mask;
            }

            uint32 insertIdx = firstTombstone;
            bool reusingTombstone = (insertIdx != kInvalidIndex);
            if (!reusingTombstone)
            {
                if (static_cast<uint64>(this->count + this->tombstones + 1) * 9 >= static_cast<uint64>(this->capacity) * 7)
                {
                    uint32 newCap = this->capacity;
                    if (static_cast<uint64>(this->count + 1) * 9 >= static_cast<uint64>(this->capacity) * 5)
                    {
                        if (newCap >= kMaxCapacity)
                        {
                            Throw::OutOfMemory();
                        }
                        newCap <<= 1;
                    }
                    this->Rehash(newCap);
                    localSlots = this->slots;
                    mask = this->capacity - 1;
                }

                insertIdx = rawHash & mask;
                while (localSlots[insertIdx].state != 0)
                {
                    insertIdx = (insertIdx + 1) & mask;
                }
            }

            JavascriptMap::MapDataKeyValuePair pair(key, value);
            JavascriptMap::MapDataNode* newNode = list.Append(pair, this->recycler);
            localSlots[insertIdx].key = key;
            localSlots[insertIdx].value = value;
            localSlots[insertIdx].node = newNode;
            localSlots[insertIdx].state = tag;
            if (reusingTombstone)
            {
                this->tombstones--;
            }
            this->count++;
        }

        void AddExistingNode(Var key, Var value, JavascriptMap::MapDataNode* node)
        {
            TypeId lookupType = TypeIds_Limit;
            const uint32 rawHash = ComputeHash(key, &lookupType);
            const uintptr_t tag = MakeState(rawHash);
            if (static_cast<uint64>(this->count + this->tombstones + 1) * 9 >= static_cast<uint64>(this->capacity) * 7)
            {
                if (this->capacity >= kMaxCapacity)
                {
                    Throw::OutOfMemory();
                }
                this->Rehash(this->capacity << 1);
            }

            const uint32 mask = this->capacity - 1;
            FlatMapSlot* localSlots = this->slots;
            uint32 idx = rawHash & mask;
            while (localSlots[idx].state != 0)
            {
                idx = (idx + 1) & mask;
            }
            localSlots[idx].key = key;
            localSlots[idx].value = value;
            localSlots[idx].node = node;
            localSlots[idx].state = tag;
            this->count++;
        }
    };
JavascriptMap::JavascriptMap(DynamicType* type)
    : DynamicObject(type)
{
}

JavascriptMap* JavascriptMap::New(ScriptContext* scriptContext)
{
    JavascriptMap* map = scriptContext->GetLibrary()->CreateMap();

    return map;
}

JavascriptMap::MapDataList::Iterator JavascriptMap::GetIterator()
{
    return list.GetIterator();
}

Var JavascriptMap::NewInstance(RecyclableObject* function, CallInfo callInfo, ...)
{
    PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

    ARGUMENTS(args, callInfo);
    ScriptContext* scriptContext = function->GetScriptContext();
    JavascriptLibrary* library = scriptContext->GetLibrary();
    AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Map"));

    Var newTarget = args.GetNewTarget();
    bool isCtorSuperCall = JavascriptOperators::GetAndAssertIsConstructorSuperCall(args);
    CHAKRATEL_LANGSTATS_INC_LANGFEATURECOUNT(ES6, Map, scriptContext);

    JavascriptMap* mapObject = nullptr;

    if (callInfo.Flags & CallFlags_New)
    {
        mapObject = library->CreateMap();
    }
    else
    {
        JavascriptError::ThrowTypeErrorVar(scriptContext, JSERR_NeedObjectOfType, _u("Map"), _u("Map"));
    }
    Assert(mapObject != nullptr);

    if (isCtorSuperCall)
    {
        mapObject = VarTo<JavascriptMap>(JavascriptOperators::OrdinaryCreateFromConstructor(
            VarTo<RecyclableObject>(newTarget), mapObject, nullptr, scriptContext));
    }

    Var iterable = (args.Info.Count > 1) ? args[1] : library->GetUndefined();

    // REVIEW: This condition seems impossible?
    if (mapObject->kind != MapKind::EmptyMap)
    {
        Assert(UNREACHED);
        JavascriptError::ThrowTypeErrorVar(scriptContext, JSERR_ObjectIsAlreadyInitialized, _u("Map"), _u("Map"));
    }

    RecyclableObject* iter = nullptr;
    RecyclableObject* adder = nullptr;

    if (JavascriptConversion::CheckObjectCoercible(iterable, scriptContext))
    {
        Var adderVar = JavascriptOperators::GetPropertyNoCache(mapObject, PropertyIds::set, scriptContext);
        if (!JavascriptConversion::IsCallable(adderVar))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_NeedFunction);
        }
        adder = VarTo<RecyclableObject>(adderVar);
        iter = JavascriptOperators::GetIterator(iterable, scriptContext);
    }

    if (iter != nullptr)
    {
        Var undefined = library->GetUndefined();
        const bool isBuiltinSet = VirtualTableInfo<RuntimeFunction>::HasVirtualTable(adder) &&
            UnsafeVarTo<JavascriptFunction>(adder)->GetFunctionInfo() == &JavascriptMap::EntryInfo::Set &&
            adder->GetScriptContext() == scriptContext;

        JavascriptOperators::DoIteratorStepAndValue(iter, scriptContext, [&](Var nextItem) {
            if (!JavascriptOperators::IsObject(nextItem))
            {
                JavascriptError::ThrowTypeError(scriptContext, JSERR_NeedObject);
            }

            Var key = nullptr, value = nullptr;
            if (VirtualTableInfo<JavascriptArray>::HasVirtualTable(nextItem))
            {
                JavascriptArray* pairArr = UnsafeVarTo<JavascriptArray>(nextItem);
                if (pairArr->GetScriptContext() == scriptContext && pairArr->GetLength() >= 2)
                {
                    Var k0 = pairArr->DirectGetItem(0);
                    Var k1 = pairArr->DirectGetItem(1);
                    if (k0 != JavascriptArray::MissingItem && k1 != JavascriptArray::MissingItem)
                    {
                        key = k0;
                        value = k1;
                    }
                }
            }

            if (key == nullptr)
            {
                RecyclableObject* obj = VarTo<RecyclableObject>(nextItem);
                if (!JavascriptOperators::GetItem(obj, 0u, &key, scriptContext))
                {
                    key = undefined;
                }

                if (!JavascriptOperators::GetItem(obj, 1u, &value, scriptContext))
                {
                    value = undefined;
                }
            }

            if (isBuiltinSet)
            {
                if (!TaggedInt::Is(key) && JavascriptNumber::Is(key) && JavascriptNumber::IsNegZero(JavascriptNumber::GetValue(key)))
                {
                    key = JavascriptNumber::New(0.0, scriptContext);
                }
                mapObject->Set(key, value);
            }
            else
            {
                BEGIN_SAFE_REENTRANT_CALL(scriptContext->GetThreadContext())
                {
                    CALL_FUNCTION(scriptContext->GetThreadContext(), adder, CallInfo(CallFlags_Value, 3), mapObject, key, value);
                }
                END_SAFE_REENTRANT_CALL
            }
        });
    }

    return mapObject;
}

Var JavascriptMap::EntryClear(RecyclableObject* function, CallInfo callInfo, ...)
{
    PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

    ARGUMENTS(args, callInfo);
    ScriptContext* scriptContext = function->GetScriptContext();

    JavascriptMap* map = JavascriptOperators::TryFromVar<JavascriptMap>(args[0]);
    if (map == nullptr)
    {
        JavascriptError::ThrowTypeErrorVar(scriptContext, JSERR_NeedObjectOfType, _u("Map.prototype.clear"), _u("Map"));
    }

    map->Clear();

    return scriptContext->GetLibrary()->GetUndefined();
}

Var JavascriptMap::EntryDelete(RecyclableObject* function, CallInfo callInfo, ...)
{
    PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

    ARGUMENTS(args, callInfo);
    ScriptContext* scriptContext = function->GetScriptContext();

    JavascriptMap* map = JavascriptOperators::TryFromVar<JavascriptMap>(args[0]);
    if (map == nullptr)
    {
        JavascriptError::ThrowTypeErrorVar(scriptContext, JSERR_NeedObjectOfType, _u("Map.prototype.delete"), _u("Map"));
    }

    Var key = (args.Info.Count > 1) ? args[1] : scriptContext->GetLibrary()->GetUndefined();

    bool didDelete = map->Delete(key);

    return scriptContext->GetLibrary()->CreateBoolean(didDelete);
}

Var JavascriptMap::EntryForEach(RecyclableObject* function, CallInfo callInfo, ...)
{
    PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

    ARGUMENTS(args, callInfo);
    ScriptContext* scriptContext = function->GetScriptContext();
    AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Map.prototype.forEach"));

    JavascriptMap* map = JavascriptOperators::TryFromVar<JavascriptMap>(args[0]);
    if (map == nullptr)
    {
        JavascriptError::ThrowTypeErrorVar(scriptContext, JSERR_NeedObjectOfType, _u("Map.prototype.forEach"), _u("Map"));
    }

    if (args.Info.Count < 2 || !JavascriptConversion::IsCallable(args[1]))
    {
        JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_NeedFunction, _u("Map.prototype.forEach"));
    }
    RecyclableObject* callBackFn = VarTo<RecyclableObject>(args[1]);

    Var thisArg = (args.Info.Count > 2) ? args[2] : scriptContext->GetLibrary()->GetUndefined();

    auto iterator = map->GetIterator();

    while (iterator.Next())
    {
        Var key = iterator.Current().Key();
        Var value = iterator.Current().Value();

        BEGIN_SAFE_REENTRANT_CALL(scriptContext->GetThreadContext())
        {
            CALL_FUNCTION(scriptContext->GetThreadContext(), callBackFn, CallInfo(CallFlags_Value, 4), thisArg, value, key, map);
        }
        END_SAFE_REENTRANT_CALL
    }

    return scriptContext->GetLibrary()->GetUndefined();
}

Var JavascriptMap::EntryGet(RecyclableObject* function, CallInfo callInfo, ...)
{
    PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

    ARGUMENTS(args, callInfo);
    ScriptContext* scriptContext = function->GetScriptContext();

    JavascriptMap* map = JavascriptOperators::TryFromVar<JavascriptMap>(args[0]);
    if (map == nullptr)
    {
        JavascriptError::ThrowTypeErrorVar(scriptContext, JSERR_NeedObjectOfType, _u("Map.prototype.get"), _u("Map"));
    }

    Var key = (args.Info.Count > 1) ? args[1] : scriptContext->GetLibrary()->GetUndefined();
    Var value = nullptr;

    if (map->Get(key, &value))
    {
        if (TaggedNumber::Is(value) || UnsafeVarTo<RecyclableObject>(value)->GetScriptContext() == scriptContext)
        {
            return value;
        }
        return CrossSite::MarshalVar(scriptContext, value);
    }

    return scriptContext->GetLibrary()->GetUndefined();
}

Var JavascriptMap::EntryHas(RecyclableObject* function, CallInfo callInfo, ...)
{
    PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

    ARGUMENTS(args, callInfo);
    ScriptContext* scriptContext = function->GetScriptContext();

    JavascriptMap* map = JavascriptOperators::TryFromVar<JavascriptMap>(args[0]);
    if (map == nullptr)
    {
        JavascriptError::ThrowTypeErrorVar(scriptContext, JSERR_NeedObjectOfType, _u("Map.prototype.has"), _u("Map"));
    }

    Var key = (args.Info.Count > 1) ? args[1] : scriptContext->GetLibrary()->GetUndefined();

    bool hasValue = map->Has(key);

    return scriptContext->GetLibrary()->CreateBoolean(hasValue);
}

Var JavascriptMap::EntrySet(RecyclableObject* function, CallInfo callInfo, ...)
{
    PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

    ARGUMENTS(args, callInfo);
    ScriptContext* scriptContext = function->GetScriptContext();

    JavascriptMap* map = JavascriptOperators::TryFromVar<JavascriptMap>(args[0]);
    if (map == nullptr)
    {
        JavascriptError::ThrowTypeErrorVar(scriptContext, JSERR_NeedObjectOfType, _u("Map.prototype.set"), _u("Map"));
    }

    Var key = (args.Info.Count > 1) ? args[1] : scriptContext->GetLibrary()->GetUndefined();
    Var value = (args.Info.Count > 2) ? args[2] : scriptContext->GetLibrary()->GetUndefined();

    if (!TaggedInt::Is(key) && JavascriptNumber::Is(key) && JavascriptNumber::IsNegZero(JavascriptNumber::GetValue(key)))
    {
        // Normalize -0 to +0
        key = JavascriptNumber::New(0.0, scriptContext);
    }

    map->Set(key, value);

    return map;
}

static JavascriptMap* RequireMapReceiver(const Arguments& args, PCWSTR methodName, ScriptContext* scriptContext)
{
    JavascriptMap* map = (args.Info.Count > 0) ? JavascriptOperators::TryFromVar<JavascriptMap>(args[0]) : nullptr;
    if (map == nullptr)
    {
        JavascriptError::ThrowTypeErrorVar(scriptContext, JSERR_NeedObjectOfType, methodName, _u("Map"));
    }
    return map;
}

static Var CanonicalizeMapKey(Var key, ScriptContext* scriptContext)
{
    if (!TaggedInt::Is(key) && JavascriptNumber::Is(key) && JavascriptNumber::IsNegZero(JavascriptNumber::GetValue(key)))
    {
        // Normalize -0 to +0
        return JavascriptNumber::New(0.0, scriptContext);
    }
    return key;
}

Var JavascriptMap::EntryGetOrInsert(RecyclableObject* function, CallInfo callInfo, ...)
{
    PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

    ARGUMENTS(args, callInfo);
    ScriptContext* scriptContext = function->GetScriptContext();
    Assert(!(callInfo.Flags & CallFlags_New));

    JavascriptMap* map = RequireMapReceiver(args, _u("Map.prototype.getOrInsert"), scriptContext);

    Var key = (args.Info.Count > 1) ? args[1] : scriptContext->GetLibrary()->GetUndefined();
    Var value = (args.Info.Count > 2) ? args[2] : scriptContext->GetLibrary()->GetUndefined();

    key = CanonicalizeMapKey(key, scriptContext);

    Var existing = nullptr;
    if (map->Get(key, &existing))
    {
        return CrossSite::MarshalVar(scriptContext, existing);
    }

    map->Set(key, value);
    return CrossSite::MarshalVar(scriptContext, value);
}

Var JavascriptMap::EntryGetOrInsertComputed(RecyclableObject* function, CallInfo callInfo, ...)
{
    PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

    ARGUMENTS(args, callInfo);
    ScriptContext* scriptContext = function->GetScriptContext();
    AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Map.prototype.getOrInsertComputed"));
    Assert(!(callInfo.Flags & CallFlags_New));

    JavascriptMap* map = RequireMapReceiver(args, _u("Map.prototype.getOrInsertComputed"), scriptContext);

    // Check IsCallable(callbackfn) before looking up key in map (ES2026 step 3).
    if (args.Info.Count < 3 || !JavascriptConversion::IsCallable(args[2]))
    {
        JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_NeedFunction, _u("Map.prototype.getOrInsertComputed"));
    }
    RecyclableObject* callbackfn = VarTo<RecyclableObject>(args[2]);

    Var key = (args.Info.Count > 1) ? args[1] : scriptContext->GetLibrary()->GetUndefined();
    // Canonicalize -0 to +0 before both map lookup and callbackfn invocation.
    key = CanonicalizeMapKey(key, scriptContext);

    Var existing = nullptr;
    if (map->Get(key, &existing))
    {
        return CrossSite::MarshalVar(scriptContext, existing);
    }

    Var undefined = scriptContext->GetLibrary()->GetUndefined();
    Var value = nullptr;
    BEGIN_SAFE_REENTRANT_CALL(scriptContext->GetThreadContext())
    {
        value = CALL_FUNCTION(scriptContext->GetThreadContext(), callbackfn, CallInfo(CallFlags_Value, 2), undefined, key);
    }
    END_SAFE_REENTRANT_CALL

    // Commit via Set after callbackfn: overwrites in place if callbackfn inserted key,
    // or appends if absent/deleted/cleared during callbackfn.
    map->Set(key, value);
    return CrossSite::MarshalVar(scriptContext, value);
}

Var JavascriptMap::EntrySizeGetter(RecyclableObject* function, CallInfo callInfo, ...)
{
    PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

    ARGUMENTS(args, callInfo);
    ScriptContext* scriptContext = function->GetScriptContext();

    JavascriptMap* map = JavascriptOperators::TryFromVar<JavascriptMap>(args[0]);
    if (map == nullptr)
    {
        JavascriptError::ThrowTypeErrorVar(scriptContext, JSERR_NeedObjectOfType, _u("Map.prototype.size"), _u("Map"));
    }

    int size = map->Size();

    return JavascriptNumber::ToVar(size, scriptContext);
}

Var JavascriptMap::EntryEntries(RecyclableObject* function, CallInfo callInfo, ...)
{
    PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

    ARGUMENTS(args, callInfo);
    ScriptContext* scriptContext = function->GetScriptContext();

    JavascriptMap* map = JavascriptOperators::TryFromVar<JavascriptMap>(args[0]);
    if (map == nullptr)
    {
        JavascriptError::ThrowTypeErrorVar(scriptContext, JSERR_NeedObjectOfType, _u("Map.prototype.entries"), _u("Map"));
    }

    return scriptContext->GetLibrary()->CreateMapIterator(map, JavascriptMapIteratorKind::KeyAndValue);
}

Var JavascriptMap::EntryKeys(RecyclableObject* function, CallInfo callInfo, ...)
{
    PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

    ARGUMENTS(args, callInfo);
    ScriptContext* scriptContext = function->GetScriptContext();

    JavascriptMap* map = JavascriptOperators::TryFromVar<JavascriptMap>(args[0]);
    if (map == nullptr)
    {
        JavascriptError::ThrowTypeErrorVar(scriptContext, JSERR_NeedObjectOfType, _u("Map.prototype.keys"), _u("Map"));
    }

    return scriptContext->GetLibrary()->CreateMapIterator(map, JavascriptMapIteratorKind::Key);
}

Var JavascriptMap::EntryValues(RecyclableObject* function, CallInfo callInfo, ...)
{
    PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

    ARGUMENTS(args, callInfo);
    ScriptContext* scriptContext = function->GetScriptContext();

    JavascriptMap* map = JavascriptOperators::TryFromVar<JavascriptMap>(args[0]);
    if (map == nullptr)
    {
        JavascriptError::ThrowTypeErrorVar(scriptContext, JSERR_NeedObjectOfType, _u("Map.prototype.values"), _u("Map"));
    }
    return scriptContext->GetLibrary()->CreateMapIterator(map, JavascriptMapIteratorKind::Value);
}

// ---- Map.groupBy (ES2025 sec-map.groupby) ----
// GroupBy(items, callbackfn, coercion=zero): the same walk as Object.groupBy
// (JavascriptObject.cpp) except keys are not coerced to property keys. The
// result is a fresh Map; -0 keys are normalized to +0 (CanonicalizeKeyedCollectionKey)
// and group lookup uses the Map's own SameValueZero internals, so no user-visible
// Map method is called on the result.

static RecyclableObject* MapGroupByGetIterator(Var items, ScriptContext* scriptContext)
{
    JS_REENTRANCY_LOCK(jsReentLock, scriptContext->GetThreadContext());
    RecyclableObject* iterator = nullptr;
    JS_REENTRANT(jsReentLock, iterator = JavascriptOperators::GetIterator(items, scriptContext));
    return iterator;
}

static RecyclableObject* MapGroupByCacheIteratorNext(RecyclableObject* iterator, ScriptContext* scriptContext)
{
    JS_REENTRANCY_LOCK(jsReentLock, scriptContext->GetThreadContext());
    RecyclableObject* next = nullptr;
    JS_REENTRANT(jsReentLock, next = JavascriptOperators::CacheIteratorNext(iterator, scriptContext));
    return next;
}

static bool MapGroupByIteratorStepAndValue(RecyclableObject* iterator, RecyclableObject* next, Var* valueOut, ScriptContext* scriptContext)
{
    JS_REENTRANCY_LOCK(jsReentLock, scriptContext->GetThreadContext());
    bool hasValue = false;
    // IteratorStepAndValue's user transitions (next, done, value) each arm
    // themselves through ExecuteImplicitCall today; this wrapper arm is
    // defense-in-depth so a future direct-call fast path inside the iterator
    // helpers (see the CONSIDER there) stays armed for groupBy callers.
    // Mirrors Object.groupBy's GroupByIteratorStepAndValue (JavascriptObject.cpp)
    // and SetLikeKeysStep (JavascriptSet.cpp).
    JS_REENTRANT(jsReentLock,
        BEGIN_SAFE_REENTRANT_CALL(scriptContext->GetThreadContext())
        {
            hasValue = JavascriptOperators::IteratorStepAndValue(iterator, scriptContext, next, valueOut);
        }
        END_SAFE_REENTRANT_CALL);
    return hasValue;
}

static Var MapGroupByCallCallback(RecyclableObject* callback, Var value, uint32 index, ScriptContext* scriptContext)
{
    JS_REENTRANCY_LOCK(jsReentLock, scriptContext->GetThreadContext());
    Var key = nullptr;
    // Arm the C++->JS callback call for JIT-compiled callers (EntryForEach
    // idiom): the interpreter's OP_Call region does not extend into a
    // builtin re-entry.
    JS_REENTRANT(jsReentLock,
        BEGIN_SAFE_REENTRANT_CALL(scriptContext->GetThreadContext())
        {
            key = CALL_FUNCTION(scriptContext->GetThreadContext(), callback, CallInfo(CallFlags_Value, 3),
                scriptContext->GetLibrary()->GetUndefined(), value, JavascriptNumber::ToVar(index, scriptContext));
        }
        END_SAFE_REENTRANT_CALL);
    return key;
}

Var JavascriptMap::EntryGroupBy(RecyclableObject* function, CallInfo callInfo, ...)
{
    PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

    ARGUMENTS(args, callInfo);
    ScriptContext* scriptContext = function->GetScriptContext();

    AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Map.groupBy"));

    Assert(!(callInfo.Flags & CallFlags_New));

    // 1-2. If IsCallable(callbackfn) is false, throw a TypeError exception,
    // before items is touched.
    Var callbackVar = args.Info.Count > 2 ? args[2] : scriptContext->GetLibrary()->GetUndefined();
    if (!JavascriptConversion::IsCallable(callbackVar))
    {
        JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_NeedFunction, _u("Map.groupBy"));
    }
    RecyclableObject* callback = VarTo<RecyclableObject>(callbackVar);

    Var items = args.Info.Count > 1 ? args[1] : scriptContext->GetLibrary()->GetUndefined();

    // 3. Let map be a new empty Map. Groups live on it directly: each key maps
    // to the group's Array.
    JavascriptLibrary* library = scriptContext->GetLibrary();
    JavascriptMap* map = library->CreateMap();

    // 4. Let iteratorRecord be ? GetIterator(items).
    RecyclableObject* iterator = MapGroupByGetIterator(items, scriptContext);
    RecyclableObject* next = MapGroupByCacheIteratorNext(iterator, scriptContext);

    // 5-6. Repeat: IteratorStepValue, Call callbackfn, append. IteratorStepValue
    // sits OUTSIDE the close-wrapping try: an abrupt next() (a throwing call,
    // done/value getter, or non-object result) propagates without closing
    // (IteratorStepValue has no IfAbruptCloseIterator; Node 26.5.0 matches).
    // Map.groupBy has no key coercion, so the single spec close site is the
    // Call callbackfn below.
    uint32 k = 0;
    Var value = nullptr;
    while (MapGroupByIteratorStepAndValue(iterator, next, &value, scriptContext))
    {
        Var key = nullptr;
        try
        {
            key = MapGroupByCallCallback(callback, value, k, scriptContext);
        }
        catch (const JavascriptException& err)
        {
            // IfAbruptCloseIterator at the Call callbackfn site: the original
            // error wins; the close is best effort
            // (JavascriptOperators::IteratorClose swallows a throwing
            // return(), a pre-existing engine-wide behavior).
            JavascriptExceptionObject* exception = err.GetAndClear();
            JavascriptOperators::IteratorClose(iterator, scriptContext);
            throw JavascriptException(scriptContext->GetThreadContext(), exception);
        }

        if (JavascriptNumber::Is(key) && JavascriptNumber::IsNegZero(JavascriptNumber::GetValue(key)))
        {
            // Normalize -0 to +0
            key = JavascriptNumber::New(0.0, scriptContext);
        }

        JavascriptArray* group = nullptr;
        Var existing = nullptr;
        if (map->Get(key, &existing) && VarIs<JavascriptArray>(existing))
        {
            group = VarTo<JavascriptArray>(existing);
            group->DirectSetItemAt(group->GetLength(), value);
        }
        else
        {
            group = library->CreateArray(0);
            group->DirectSetItemAt(0, value);
            map->Set(key, group);
        }

        k++;
    }

    // 7. Return map.
    return map;
}

void
JavascriptMap::Clear()
{
    JS_REENTRANCY_LOCK(jsReentLock, this->GetScriptContext()->GetThreadContext());

    switch (this->kind)
    {
    case MapKind::EmptyMap:
        list.Clear();
        return;
    case MapKind::SimpleVarMap:
        this->u.simpleVarMap->Clear();
        list.Clear();
        return;
    case MapKind::ComplexVarMap:
        this->u.complexVarMap->Clear();
        list.Clear();
        return;
    default:
        Assume(UNREACHED);
    }
}

template <bool isComplex>
bool
JavascriptMap::DeleteFromVarMap(Var value)
{
    Assert(this->kind == (isComplex ? MapKind::ComplexVarMap : MapKind::SimpleVarMap));

    MapDataNode * node = nullptr;
    if (isComplex
        ? !this->u.complexVarMap->TryRemove(value, &node)
        : !this->u.simpleVarMap->TryRemove(value, &node))
    {
        return false;
    }

    this->list.Remove(node);
    return true;
}

bool
JavascriptMap::DeleteFromSimpleVarMap(Var value)
{
    Assert(this->kind == MapKind::SimpleVarMap);

    Var simpleVar = JavascriptConversion::TryCanonicalizeAsSimpleVar<true /* allowLossyConversion */>(value);
    if (!simpleVar)
    {
#if FLOATVAR
        if (!TaggedInt::Is(value) && JavascriptNumber::Is(value) && JavascriptNumber::IsNan(JavascriptNumber::GetValue(value)))
        {
            simpleVar = JavascriptNumber::ToVar(JavascriptNumber::NaN);
        }
        else
#endif
        {
            return false;
        }
    }

    return this->DeleteFromVarMap<false /* isComplex */>(simpleVar);
}

bool
JavascriptMap::Delete(Var key)
{
    JS_REENTRANCY_LOCK(jsReentLock, this->GetScriptContext()->GetThreadContext());

    switch (this->kind)
    {
    case MapKind::EmptyMap:
        return false;

    case MapKind::SimpleVarMap:
        return this->DeleteFromSimpleVarMap(key);
    case MapKind::ComplexVarMap:
        return this->DeleteFromVarMap<true>(key);
    default:
        Assume(UNREACHED);
        return false;
    }
}

bool
JavascriptMap::Get(Var key, Var* value)
{
    JS_REENTRANCY_LOCK(jsReentLock, this->GetScriptContext()->GetThreadContext());

    switch (this->kind)
    {
    case MapKind::EmptyMap:
        return false;

    case MapKind::SimpleVarMap:
    {
        if (this->u.simpleVarMap->TryGetValue(key, value))
        {
            return true;
        }
        Var simpleVar = JavascriptConversion::TryCanonicalizeAsSimpleVar<true /* allowLossyConversion */>(key);
        if (!simpleVar)
        {
#if FLOATVAR
            if (!TaggedInt::Is(key) && JavascriptNumber::Is(key) && JavascriptNumber::IsNan(JavascriptNumber::GetValue(key)))
            {
                simpleVar = JavascriptNumber::ToVar(JavascriptNumber::NaN);
            }
            else
#endif
            {
                return false;
            }
        }
        if (simpleVar == key)
        {
            return false;
        }
        return this->u.simpleVarMap->TryGetValue(simpleVar, value);
    }
    case MapKind::ComplexVarMap:
        return this->u.complexVarMap->TryGetValue(key, value);
    default:
        Assume(UNREACHED);
        return false;
    }
}


bool
JavascriptMap::Has(Var key)
{
    JS_REENTRANCY_LOCK(jsReentLock, this->GetScriptContext()->GetThreadContext());

    switch (this->kind)
    {
    case MapKind::EmptyMap:
        return false;

    case MapKind::SimpleVarMap:
    {
        if (this->u.simpleVarMap->ContainsKey(key))
        {
            return true;
        }
        Var simpleVar = JavascriptConversion::TryCanonicalizeAsSimpleVar<true /* allowLossyConversion */>(key);
        if (!simpleVar)
        {
#if FLOATVAR
            if (!TaggedInt::Is(key) && JavascriptNumber::Is(key) && JavascriptNumber::IsNan(JavascriptNumber::GetValue(key)))
            {
                simpleVar = JavascriptNumber::ToVar(JavascriptNumber::NaN);
            }
            else
#endif
            {
                return false;
            }
        }
        if (simpleVar == key)
        {
            return false;
        }
        return this->u.simpleVarMap->ContainsKey(simpleVar);
    }
    case MapKind::ComplexVarMap:
        return this->u.complexVarMap->ContainsKey(key);

    default:
        Assume(UNREACHED);
        return false;
    }
}

void
JavascriptMap::PromoteToComplexVarMap()
{
    AssertOrFailFast(this->kind == MapKind::SimpleVarMap);

    uint32 newMapSize = this->u.simpleVarMap->Count() + 1;
    ComplexVarDataMap* newMap = RecyclerNew(this->GetRecycler(), ComplexVarDataMap, this->GetRecycler(), newMapSize);

    JavascriptMap::MapDataList::Iterator iter = this->list.GetIterator();
    while (iter.Next())
    {
        newMap->AddExistingNode(iter.Current().Key(), iter.Current().Value(), iter.CurrentNode());
    }

    this->kind = MapKind::ComplexVarMap;
    this->u.complexVarMap = newMap;
}

void
JavascriptMap::SetOnEmptyMap(Var key, Var value)
{
    Assert(this->kind == MapKind::EmptyMap);
    Var simpleVar = JavascriptConversion::TryCanonicalizeAsSimpleVar<false /* allowLossyConversion */>(key);
    if (simpleVar)
    {
        SimpleVarDataMap* newSimpleMap = RecyclerNew(this->GetRecycler(), SimpleVarDataMap, this->GetRecycler());
        newSimpleMap->Set(simpleVar, value, this->list);

        this->u.simpleVarMap = newSimpleMap;
        this->kind = MapKind::SimpleVarMap;
        return;
    }

    ComplexVarDataMap* newComplexSet = RecyclerNew(this->GetRecycler(), ComplexVarDataMap, this->GetRecycler());
    newComplexSet->Set(key, value, this->list);

    this->u.complexVarMap = newComplexSet;
    this->kind = MapKind::ComplexVarMap;
}

bool
JavascriptMap::TrySetOnSimpleVarMap(Var key, Var value)
{
    Assert(this->kind == MapKind::SimpleVarMap);

    Var simpleVar = JavascriptConversion::TryCanonicalizeAsSimpleVar<false /* allowLossyConversion */>(key);
    if (!simpleVar)
    {
        return false;
    }

    this->u.simpleVarMap->Set(simpleVar, value, this->list);
    return true;
}

void
JavascriptMap::SetOnComplexVarMap(Var key, Var value)
{
    Assert(this->kind == MapKind::ComplexVarMap);
    this->u.complexVarMap->Set(key, value, this->list);
}

void
JavascriptMap::Set(Var key, Var value)
{
    JS_REENTRANCY_LOCK(jsReentLock, this->GetScriptContext()->GetThreadContext());

    switch (this->kind)
    {
    case MapKind::EmptyMap:
        this->SetOnEmptyMap(key, value);
        return;

    case MapKind::SimpleVarMap:
        if (this->TrySetOnSimpleVarMap(key, value))
        {
            return;
        }
        this->PromoteToComplexVarMap();
        this->SetOnComplexVarMap(key, value);
        return;

    case MapKind::ComplexVarMap:
        this->SetOnComplexVarMap(key, value);
        return;

    default:
        Assume(UNREACHED);
    }
}

int JavascriptMap::Size()
{
    JS_REENTRANCY_LOCK(jsReentLock, this->GetScriptContext()->GetThreadContext());

    switch (this->kind)
    {
    case MapKind::EmptyMap:
        return 0;

    case MapKind::SimpleVarMap:
        return static_cast<int>(this->u.simpleVarMap->Count());

    case MapKind::ComplexVarMap:
        return static_cast<int>(this->u.complexVarMap->Count());

    default:
        Assume(UNREACHED);
        return 0;
    }
}

BOOL JavascriptMap::GetDiagTypeString(StringBuilder<ArenaAllocator>* stringBuilder, ScriptContext* requestContext)
{
    stringBuilder->AppendCppLiteral(_u("Map"));
    return TRUE;
}

Var JavascriptMap::EntryGetterSymbolSpecies(RecyclableObject* function, CallInfo callInfo, ...)
{
    ARGUMENTS(args, callInfo);

    Assert(args.Info.Count > 0);

    return args[0];
}

#if ENABLE_TTD
void JavascriptMap::MarkVisitKindSpecificPtrs(TTD::SnapshotExtractor* extractor)
{
    auto iterator = GetIterator();
    while(iterator.Next())
    {
        extractor->MarkVisitVar(iterator.Current().Key());
        extractor->MarkVisitVar(iterator.Current().Value());
    }
}

TTD::NSSnapObjects::SnapObjectType JavascriptMap::GetSnapTag_TTD() const
{
    return TTD::NSSnapObjects::SnapObjectType::SnapMapObject;
}

void JavascriptMap::ExtractSnapObjectDataInto(TTD::NSSnapObjects::SnapObject* objData, TTD::SlabAllocator& alloc)
{
    TTD::NSSnapObjects::SnapMapInfo* smi = alloc.SlabAllocateStruct<TTD::NSSnapObjects::SnapMapInfo>();
    smi->MapSize = 0;

    if(this->Size() == 0)
    {
        smi->MapKeyValueArray = nullptr;
    }
    else
    {
        smi->MapKeyValueArray = alloc.SlabAllocateArray<TTD::TTDVar>(this->Size() * 2);

        auto iter = this->GetIterator();
        while(iter.Next())
        {
            smi->MapKeyValueArray[smi->MapSize] = iter.Current().Key();
            smi->MapKeyValueArray[smi->MapSize + 1] = iter.Current().Value();
            smi->MapSize += 2;
        }
    }

    TTD::NSSnapObjects::StdExtractSetKindSpecificInfo<TTD::NSSnapObjects::SnapMapInfo*, TTD::NSSnapObjects::SnapObjectType::SnapMapObject>(objData, smi);
}

JavascriptMap* JavascriptMap::CreateForSnapshotRestore(ScriptContext* ctx)
{
    JavascriptMap* res = ctx->GetLibrary()->CreateMap();

    return res;
}
#endif
}
