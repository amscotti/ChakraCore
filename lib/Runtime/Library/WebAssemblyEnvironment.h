//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

#pragma once

namespace Wasm
{
    class WasmGlobal;
    struct WasmConstLitNode;
}
namespace Js
{
    class WebAssemblyModule;
    class WebAssemblyTable;
    class WebAssemblyMemory;
    class WebAssemblyGlobal;

#ifdef ENABLE_WASM
    // Ownership (doc/memory-management.md):
    // - Allocation domain: Recycler non-leaf object (RecyclerNew), rooted via
    //   Field(Var) slot environment.start[WebAssemblyModule::GetInstanceStateOffset()].
    //   Every WasmScriptFunction retains Field(Field(Var)*) m_moduleEnvironment pointing
    //   to environment.start, keeping WebAssemblyInstanceState alive even after JS drops
    //   both WebAssembly.Module and WebAssembly.Instance.
    // - Owned / retained references:
    //   - Field(WebAssemblyModule*) m_module: keeps WebAssemblyModule (and therefore its
    //     Recycler-leaf m_binaryBuffer and its ArenaAllocator m_alloc owning WasmDataSegment
    //     and WasmElementSegment descriptors) alive for the lifetime of any instance function.
    //   - Field(Field(Var)*) m_envStart: points to the Recycler-allocated environment.start
    //     slot array (memory, instanceState, imports, functions, table, externalGlobals, globals).
    //   - Field(byte*) m_dataDropped / m_elemDropped: Recycler-leaf bitset arrays
    //     (RecyclerNewArrayLeafZ), null when segment count is 0; contain no GC pointers.
    // - Release / finalization: no finalizer and no native heap ownership; reclaimed by
    //   Recycler when unreachable.
    // - Invalidation / concurrency: mutated only on the owning ScriptContext thread;
    //   JIT helpers are non-reentrant (AttrCanNotBeReentrant) and never call user JS.
    // - Write-barrier contract: all GC pointer fields use Field(...); table stores in
    //   TableInitInternal and TableCopyInternal go through WebAssemblyTable::DirectSetValue
    //   (Field(Var) assignment), never raw memcpy/memmove.
    class WebAssemblyInstanceState
    {
    public:
        WebAssemblyInstanceState(
            WebAssemblyModule* module,
            Field(Var)* envStart,
            byte* dataDropped,
            byte* elemDropped,
            uint32 dataCount,
            uint32 elemCount);

        static WebAssemblyInstanceState* New(Recycler* recycler, WebAssemblyModule* module, Field(Var)* envStart);

        bool IsDataDropped(uint32 index) const;
        void DropData(uint32 index);
        bool IsElemDropped(uint32 index) const;
        void DropElem(uint32 index);

        void MemoryInitInternal(uint32 dataIdx, uint32 dst, uint32 src, uint32 len);
        void DataDropInternal(uint32 dataIdx);
        void TableInitInternal(uint32 tableIdx, uint32 elemIdx, uint32 dst, uint32 src, uint32 len);
        void ElemDropInternal(uint32 elemIdx);
        void TableCopyInternal(uint32 dstTableIdx, uint32 srcTableIdx, uint32 dst, uint32 src, uint32 len);
        Var TableGetInternal(uint32 tableIdx, uint32 index);
        void TableSetInternal(uint32 tableIdx, uint32 index, Var value);
        uint32 TableSizeInternal(uint32 tableIdx);
        int32 TableGrowInternal(uint32 tableIdx, Var initVal, uint32 delta);
        void TableFillInternal(uint32 tableIdx, uint32 dst, Var val, uint32 len);

        static void MemoryInitHelper(WebAssemblyInstanceState* state, uint32 dataIdx, uint32 dst, uint32 src, uint32 len);
        static void DataDropHelper(WebAssemblyInstanceState* state, uint32 dataIdx);
        static void TableInitHelper(WebAssemblyInstanceState* state, uint32 tableIdx, uint32 elemIdx, uint32 dst, uint32 src, uint32 len);
        static void ElemDropHelper(WebAssemblyInstanceState* state, uint32 elemIdx);
        static void TableCopyHelper(WebAssemblyInstanceState* state, uint32 dstTableIdx, uint32 srcTableIdx, uint32 dst, uint32 src, uint32 len);
        static Var TableGetHelper(WebAssemblyInstanceState* state, uint32 tableIdx, uint32 index);
        static void TableSetHelper(WebAssemblyInstanceState* state, uint32 tableIdx, uint32 index, Var value);
        static uint32 TableSizeHelper(WebAssemblyInstanceState* state, uint32 tableIdx);
        static int32 TableGrowHelper(WebAssemblyInstanceState* state, uint32 tableIdx, Var initVal, uint32 delta);
        static void TableFillHelper(WebAssemblyInstanceState* state, uint32 tableIdx, uint32 dst, Var val, uint32 len);

    private:
        WebAssemblyTable* GetTable(uint32 tableIdx) const;
        Field(WebAssemblyModule*) m_module;
        Field(Field(Var)*) m_envStart;
        Field(byte*) m_dataDropped;
        Field(byte*) m_elemDropped;
        Field(uint32) m_dataCount;
        Field(uint32) m_elemCount;
    };
#endif

    class WebAssemblyEnvironment
    {
    public:
        WebAssemblyEnvironment(WebAssemblyModule* module);

        Field(Var)* GetStartPtr() const { return start; }
#ifdef ENABLE_WASM
        WebAssemblyInstanceState* GetInstanceState() const;
#endif

        WasmScriptFunction* GetWasmFunction(uint32 index) const;
        void SetWasmFunction(uint32 index, WasmScriptFunction* func);
        void SetImportedFunction(uint32 index, Var importedFunc);
        WebAssemblyTable* GetTable(uint32 index) const;
        void SetTable(uint32 index, class WebAssemblyTable* table);
        WebAssemblyMemory* GetMemory(uint32 index) const;
        void SetMemory(uint32 index, WebAssemblyMemory* mem);
        Wasm::WasmConstLitNode GetGlobalValue(Wasm::WasmGlobal* global) const;
        void SetGlobalValue(class Wasm::WasmGlobal* global, Wasm::WasmConstLitNode cnst);
        WebAssemblyGlobal* GetExternalGlobal(Wasm::WasmGlobal* global) const;
        void SetExternalGlobal(Wasm::WasmGlobal* global, WebAssemblyGlobal* globalObj);

        void CalculateOffsets(WebAssemblyMemory* memory);
        uint32 GetElementSegmentOffset(uint32 index) const;
        uint32 GetDataSegmentOffset(uint32 index) const;

    private:
        Field(WebAssemblyModule*) module;
        Field(Field(Var)*) start;
        Field(Field(Var)*) end;
        // Precalculated pointer from ptr using the offsets
        Field(Field(Var)*) memory;
        Field(Field(Var)*) instanceState;
        Field(Field(Var)*) imports;
        Field(Field(Var)*) functions;
        Field(Field(Var)*) table;
        Field(Field(Var)*) externalGlobals;
        Field(Field(Var)*) globals;

        uint32* elementSegmentOffsets;
        uint32* dataSegmentOffsets;
        DebugOnly(bool offsetInitialized = false);

        ArenaAllocator m_alloc;
    private:
        template<typename T> void CheckPtrIsValid(intptr_t ptr) const;
        template<typename T> T* GetVarElement(Field(Var)* ptr, uint32 index, uint32 maxCount) const;
        template<typename T> void SetVarElement(Field(Var)* ptr, T* val, uint32 index, uint32 maxCount);
        template<typename T> T GetGlobalInternal(uint32 offset) const;
        template<typename T> void SetGlobalInternal(uint32 offset, T val);
    };

} // namespace Js
