//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

#pragma once

#ifdef ENABLE_WASM
#include "../WasmReader/WasmParseTree.h"
#endif

namespace Js
{
    // Ownership record (doc/memory-management.md section 3):
    // - Resource / creation call: Js::WebAssemblyTable allocated via RecyclerNew
    //   and backing slot array m_values allocated via RecyclerNewArrayZ(Field(Var), len)
    //   in WebAssemblyTable::Create and WebAssemblyTable::GrowInternal.
    // - Domain and allocator instance: Recycler GC heap (DynamicObject subclass);
    //   m_values is a traced Field(Var)[] array (never leaf); no native heap allocations.
    // - Write-barrier contract: ALL writes into m_values (Create init fill, GrowInternal
    //   copy + init fill, DirectSetValue, TableCopyInternal, FillInternal) execute through
    //   Field(Var) element assignment (never memcpy/memmove/memset).
    // - Representation invariant: C++ nullptr represents Wasm ref.null for both FuncRef
    //   and ExternRef tables; JS null maps to/from nullptr at JS boundaries while JS
    //   undefined is stored as library->GetUndefined() (non-null ExternRef).
    // - Reentrancy: EntryGrow and EntrySet coerce all JS arguments (delta/index/value)
    //   before reading m_currentLength or mutating m_values.
    // - JIT invalidation: table.grow replaces m_values and m_currentLength; JIT helpers
    //   always reload from WebAssemblyTable and GlobOpt clears liveArrayValues across
    //   table-mutating ops.
    class WebAssemblyTable : public DynamicObject
    {
    protected:
        DEFINE_VTABLE_CTOR( WebAssemblyTable, DynamicObject );
        DEFINE_MARSHAL_OBJECT_TO_SCRIPT_CONTEXT( WebAssemblyTable );
#ifdef ENABLE_WASM
    public:
        class EntryInfo
        {
        public:
            static FunctionInfo NewInstance;
            static FunctionInfo GetterLength;
            static FunctionInfo Grow;
            static FunctionInfo Get;
            static FunctionInfo Set;
        };
        WebAssemblyTable(
            Field(Var) * values, uint32 currentLength, uint32 initialLength, uint32 maxLength, bool hasMaximum, Wasm::WasmTypes::WasmType elementType, DynamicType * type);
        static Var NewInstance(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryGetterLength(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryGrow(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryGet(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntrySet(RecyclableObject* function, CallInfo callInfo, ...);

        static WebAssemblyTable * Create(
            uint32 initial,
            uint32 maximum,
            bool hasMaximum,
            ScriptContext * scriptContext,
            Wasm::WasmTypes::WasmType elementType = Wasm::WasmTypes::FuncRef,
            Var initVal = nullptr);

        uint32 GetCurrentLength() const;
        uint32 GetInitialLength() const;
        uint32 GetMaximumLength() const;
        bool HasMaximum() const { return m_hasMaximum; }
        Wasm::WasmTypes::WasmType GetElementType() const { return m_elementType; }

        void DirectSetValue(uint index, Var val);
        Var DirectGetValue(uint index) const;

        int32 GrowInternal(Var initVal, uint32 delta);
        void FillInternal(uint32 dst, Var val, uint32 len);
        static void TableCopyInternal(WebAssemblyTable* dstTable, WebAssemblyTable* srcTable, uint32 dst, uint32 src, uint32 len);

        static uint32 GetOffsetOfValues() { return offsetof(WebAssemblyTable, m_values); }
        static uint32 GetOffsetOfCurrentLength() { return offsetof(WebAssemblyTable, m_currentLength); }
    private:
        Field(uint32) m_initialLength;
        Field(uint32) m_maxLength;
        Field(bool) m_hasMaximum;
        Field(Wasm::WasmTypes::WasmType) m_elementType;

        Field(uint32) m_currentLength;
        Field(Field(Var)*) m_values;
#endif
    };

    template <> inline bool VarIsImpl<WebAssemblyTable>(RecyclableObject* obj)
    {
        return JavascriptOperators::GetTypeId(obj) == TypeIds_WebAssemblyTable;
    }
}
