//-------------------------------------------------------------------------------------------------------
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
    // - Resource / creation call: Js::WebAssemblyGlobal allocated via
    //   RecyclerNew(scriptContext->GetRecycler(), WebAssemblyGlobal, ...) in
    //   WebAssemblyGlobal::Create (called by WebAssemblyGlobal::NewInstance,
    //   WebAssemblyInstance::LoadImports, and WebAssemblyInstance::InitialGlobals).
    // - Domain and allocator instance: Recycler GC heap (DynamicObject subclass),
    //   non-finalized; owns no native C++ heap or arena allocations.
    // - Physical allocation base, extent, alignment, release: single Recycler
    //   object with DynamicObject header, Field(WasmTypes::WasmType) m_type,
    //   Field(bool) m_isMutable, FieldNoBarrier(Wasm::WasmConstLitNode) m_val
    //   (8-byte aligned numeric storage), and a separate Field(Var) m_refVal
    //   (write-barriered GC reference slot reserved for reference types so
    //   concurrent GC marking never observes a torn union). Released solely by
    //   Recycler sweep when unreachable.
    // - Logical views: WASM instances retain Field(Var) pointers in
    //   WebAssemblyEnvironment::start (external global slots) and JS holds
    //   references directly or via instance.exports.
    // - Owner; transfer/publication point; remaining aliases: published only
    //   after all constructor/import descriptor reads and value coercions
    //   succeed; shared across importing/exporting instances and JS callers.
    // - Borrow invalidation: object lives until unreachable from JS and all
    //   WebAssemblyEnvironment / WasmScriptFunction instances; m_val numeric
    //   contents may change on mutable global.set / global.value = ... writes.
    // - Potential user-code or reentrancy points: descriptor property reads
    //   ("mutable", "value"), ToString, ToNumber, ToInt32, and ToBigInt
    //   (valueOf / Symbol.toPrimitive) in NewInstance and EntrySetterValue.
    //   All coercions complete before object allocation (ctor) or before
    //   committing m_val (setter); immutable setter throws TypeError before
    //   coercing the RHS value.
    // - Thread/context allowed: owning ScriptContext thread only; cross-realm
    //   marshaling uses DEFINE_MARSHAL_OBJECT_TO_SCRIPT_CONTEXT.
    // - Release on success/failure/OOM/shutdown: Recycler-managed; thrown
    //   exceptions before allocation or during coercion leave no leaked state.
    // - Memory accounting / bounds: bounded by Recycler heap limits; no hidden
    //   native retention.
    class WebAssemblyGlobal : public DynamicObject
    {
    protected:
        DEFINE_VTABLE_CTOR(WebAssemblyGlobal, DynamicObject);
        DEFINE_MARSHAL_OBJECT_TO_SCRIPT_CONTEXT(WebAssemblyGlobal);
#ifdef ENABLE_WASM
    public:
        class EntryInfo
        {
        public:
            static FunctionInfo NewInstance;
            static FunctionInfo GetterValue;
            static FunctionInfo SetterValue;
            static FunctionInfo ValueOf;
        };

        WebAssemblyGlobal(
            Wasm::WasmTypes::WasmType type,
            bool isMutable,
            Wasm::WasmConstLitNode initVal,
            DynamicType* dynamicType);

        static Var NewInstance(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryGetterValue(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntrySetterValue(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryValueOf(RecyclableObject* function, CallInfo callInfo, ...);

        static WebAssemblyGlobal* Create(
            Wasm::WasmTypes::WasmType type,
            bool isMutable,
            Wasm::WasmConstLitNode initVal,
            ScriptContext* scriptContext);

        static Wasm::WasmConstLitNode ToWebAssemblyValue(
            Var val,
            Wasm::WasmTypes::WasmType type,
            ScriptContext* scriptContext);

        static Var FromWebAssemblyValue(
            Wasm::WasmConstLitNode val,
            Wasm::WasmTypes::WasmType type,
            ScriptContext* scriptContext);

        Wasm::WasmTypes::WasmType GetWasmType() const { return m_type; }
        bool IsMutable() const { return m_isMutable; }
        Wasm::WasmConstLitNode GetValue() const { return m_val; }
        void SetValue(Wasm::WasmConstLitNode val) { m_val = val; }
        Var GetRefValue() const { return m_refVal; }
        void SetRefValue(Var val) { m_refVal = val; }

        static uint32 GetOffsetOfValue() { return offsetof(WebAssemblyGlobal, m_val); }
        static uint32 GetOffsetOfRefValue() { return offsetof(WebAssemblyGlobal, m_refVal); }

    private:
        Field(Wasm::WasmTypes::WasmType) m_type;
        Field(bool) m_isMutable;
        FieldNoBarrier(Wasm::WasmConstLitNode) m_val;
        Field(Var) m_refVal;
#endif
    };

    template <> inline bool VarIsImpl<WebAssemblyGlobal>(RecyclableObject* obj)
    {
        return JavascriptOperators::GetTypeId(obj) == TypeIds_WebAssemblyGlobal;
    }
}
