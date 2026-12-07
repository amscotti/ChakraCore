//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

#include "RuntimeLibraryPch.h"

#ifdef ENABLE_WASM
#include "../WasmReader/WasmReaderPch.h"
namespace Js
{

WebAssemblyInstanceState::WebAssemblyInstanceState(
    WebAssemblyModule* module,
    Field(Var)* envStart,
    byte* dataDropped,
    byte* elemDropped,
    uint32 dataCount,
    uint32 elemCount) :
    m_module(module),
    m_envStart(envStart),
    m_dataDropped(dataDropped),
    m_elemDropped(elemDropped),
    m_dataCount(dataCount),
    m_elemCount(elemCount)
{
}

WebAssemblyInstanceState*
WebAssemblyInstanceState::New(Recycler* recycler, WebAssemblyModule* module, Field(Var)* envStart)
{
    const uint32 dataCount = module->GetDataSegCount();
    const uint32 elemCount = module->GetElementSegCount();
    byte* dataDropped = (dataCount > 0) ? RecyclerNewArrayLeafZ(recycler, byte, (dataCount + 7) / 8) : nullptr;
    byte* elemDropped = (elemCount > 0) ? RecyclerNewArrayLeafZ(recycler, byte, (elemCount + 7) / 8) : nullptr;
    return RecyclerNew(recycler, WebAssemblyInstanceState, module, envStart, dataDropped, elemDropped, dataCount, elemCount);
}

bool
WebAssemblyInstanceState::IsDataDropped(uint32 index) const
{
    Assert(index < m_dataCount);
    Assert(m_dataDropped != nullptr);
    return (m_dataDropped[index >> 3] & (byte)(1u << (index & 7))) != 0;
}

void
WebAssemblyInstanceState::DropData(uint32 index)
{
    Assert(index < m_dataCount);
    Assert(m_dataDropped != nullptr);
    m_dataDropped[index >> 3] |= (byte)(1u << (index & 7));
}

bool
WebAssemblyInstanceState::IsElemDropped(uint32 index) const
{
    Assert(index < m_elemCount);
    Assert(m_elemDropped != nullptr);
    return (m_elemDropped[index >> 3] & (byte)(1u << (index & 7))) != 0;
}

void
WebAssemblyInstanceState::DropElem(uint32 index)
{
    Assert(index < m_elemCount);
    Assert(m_elemDropped != nullptr);
    m_elemDropped[index >> 3] |= (byte)(1u << (index & 7));
}

void
WebAssemblyInstanceState::MemoryInitInternal(uint32 dataIdx, uint32 dst, uint32 src, uint32 len)
{
    Assert(m_module != nullptr && m_envStart != nullptr);
    Assert(dataIdx < m_dataCount);
    WebAssemblyMemory* mem = VarTo<WebAssemblyMemory>(m_envStart[WebAssemblyModule::GetMemoryOffset()]);
    Assert(mem != nullptr);
    ArrayBufferBase* buffer = mem->GetBuffer();
    Assert(buffer != nullptr && !buffer->IsDetached());

    const Wasm::WasmDataSegment* seg = m_module->GetDataSeg(dataIdx);
    Assert(seg != nullptr);
    const uint64 dstLen = (uint64)buffer->GetByteLength();
    const uint64 srcLen = IsDataDropped(dataIdx) ? 0ULL : (uint64)seg->GetSourceSize();
    if ((uint64)dst + (uint64)len > dstLen || (uint64)src + (uint64)len > srcLen)
    {
        JavascriptError::ThrowWebAssemblyRuntimeError(m_module->GetScriptContext(), WASMERR_ArrayIndexOutOfRange);
    }
    if (len > 0)
    {
        BYTE* dstBuf = buffer->GetBuffer();
        const byte* srcBuf = seg->GetData();
        Assert(dstBuf != nullptr && srcBuf != nullptr);
        memmove(dstBuf + dst, srcBuf + src, len);
    }
}

void
WebAssemblyInstanceState::DataDropInternal(uint32 dataIdx)
{
    Assert(dataIdx < m_dataCount);
    DropData(dataIdx);
}

WebAssemblyTable*
WebAssemblyInstanceState::GetTable(uint32 tableIdx) const
{
    Assert(m_module != nullptr && m_envStart != nullptr);
    Assert(tableIdx < m_module->GetTableCount());
    WebAssemblyTable* table = VarTo<WebAssemblyTable>(m_envStart[m_module->GetTableEnvironmentOffset(tableIdx)]);
    Assert(table != nullptr);
    return table;
}

void
WebAssemblyInstanceState::TableInitInternal(uint32 tableIdx, uint32 elemIdx, uint32 dst, uint32 src, uint32 len)
{
    Assert(m_module != nullptr && m_envStart != nullptr);
    Assert(elemIdx < m_elemCount);
    WebAssemblyTable* table = GetTable(tableIdx);

    const Wasm::WasmElementSegment* seg = m_module->GetElementSeg(elemIdx);
    Assert(seg != nullptr);
    const uint64 dstLen = (uint64)table->GetCurrentLength();
    const uint64 srcLen = IsElemDropped(elemIdx) ? 0ULL : (uint64)seg->GetNumElements();
    if ((uint64)dst + (uint64)len > dstLen || (uint64)src + (uint64)len > srcLen)
    {
        JavascriptError::ThrowWebAssemblyRuntimeError(m_module->GetScriptContext(), WASMERR_TableIndexOutOfRange);
    }
    if (len > 0)
    {
        if (seg->IsExprs())
        {
            for (uint32 i = 0; i < len; ++i)
            {
                Var val = m_module->EvaluateRefConstExpr(seg->GetElementExpr(src + i), m_envStart);
                table->DirectSetValue(dst + i, val);
            }
        }
        else
        {
            const uint32 funcBaseOffset = m_module->GetFuncOffset();
            for (uint32 i = 0; i < len; ++i)
            {
                const uint32 funcIndex = seg->GetElement(src + i);
                Var funcObj = m_envStart[funcBaseOffset + funcIndex];
                table->DirectSetValue(dst + i, funcObj);
            }
        }
    }
}

void
WebAssemblyInstanceState::ElemDropInternal(uint32 elemIdx)
{
    Assert(elemIdx < m_elemCount);
    DropElem(elemIdx);
}

void
WebAssemblyInstanceState::TableCopyInternal(uint32 dstTableIdx, uint32 srcTableIdx, uint32 dst, uint32 src, uint32 len)
{
    WebAssemblyTable* dstTable = GetTable(dstTableIdx);
    WebAssemblyTable* srcTable = GetTable(srcTableIdx);
    WebAssemblyTable::TableCopyInternal(dstTable, srcTable, dst, src, len);
}

Var
WebAssemblyInstanceState::TableGetInternal(uint32 tableIdx, uint32 index)
{
    WebAssemblyTable* table = GetTable(tableIdx);
    if (index >= table->GetCurrentLength())
    {
        JavascriptError::ThrowWebAssemblyRuntimeError(m_module->GetScriptContext(), WASMERR_TableIndexOutOfRange);
    }
    return table->DirectGetValue(index);
}

void
WebAssemblyInstanceState::TableSetInternal(uint32 tableIdx, uint32 index, Var value)
{
    WebAssemblyTable* table = GetTable(tableIdx);
    if (index >= table->GetCurrentLength())
    {
        JavascriptError::ThrowWebAssemblyRuntimeError(m_module->GetScriptContext(), WASMERR_TableIndexOutOfRange);
    }
    table->DirectSetValue(index, value);
}

uint32
WebAssemblyInstanceState::TableSizeInternal(uint32 tableIdx)
{
    WebAssemblyTable* table = GetTable(tableIdx);
    return table->GetCurrentLength();
}

int32
WebAssemblyInstanceState::TableGrowInternal(uint32 tableIdx, Var initVal, uint32 delta)
{
    WebAssemblyTable* table = GetTable(tableIdx);
    return table->GrowInternal(initVal, delta);
}

void
WebAssemblyInstanceState::TableFillInternal(uint32 tableIdx, uint32 dst, Var val, uint32 len)
{
    WebAssemblyTable* table = GetTable(tableIdx);
    table->FillInternal(dst, val, len);
}

} // namespace Js

void
Js::WebAssemblyInstanceState::MemoryInitHelper(Js::WebAssemblyInstanceState* state, uint32 dataIdx, uint32 dst, uint32 src, uint32 len)
{
    JIT_HELPER_NOT_REENTRANT_NOLOCK_HEADER(Op_WasmMemoryInit);
    state->MemoryInitInternal(dataIdx, dst, src, len);
    JIT_HELPER_END(Op_WasmMemoryInit);
}

void
Js::WebAssemblyInstanceState::DataDropHelper(Js::WebAssemblyInstanceState* state, uint32 dataIdx)
{
    JIT_HELPER_NOT_REENTRANT_NOLOCK_HEADER(Op_WasmDataDrop);
    state->DataDropInternal(dataIdx);
    JIT_HELPER_END(Op_WasmDataDrop);
}

void
Js::WebAssemblyInstanceState::TableInitHelper(Js::WebAssemblyInstanceState* state, uint32 tableIdx, uint32 elemIdx, uint32 dst, uint32 src, uint32 len)
{
    JIT_HELPER_NOT_REENTRANT_NOLOCK_HEADER(Op_WasmTableInit);
    state->TableInitInternal(tableIdx, elemIdx, dst, src, len);
    JIT_HELPER_END(Op_WasmTableInit);
}

void
Js::WebAssemblyInstanceState::ElemDropHelper(Js::WebAssemblyInstanceState* state, uint32 elemIdx)
{
    JIT_HELPER_NOT_REENTRANT_NOLOCK_HEADER(Op_WasmElemDrop);
    state->ElemDropInternal(elemIdx);
    JIT_HELPER_END(Op_WasmElemDrop);
}

void
Js::WebAssemblyInstanceState::TableCopyHelper(Js::WebAssemblyInstanceState* state, uint32 dstTableIdx, uint32 srcTableIdx, uint32 dst, uint32 src, uint32 len)
{
    JIT_HELPER_NOT_REENTRANT_NOLOCK_HEADER(Op_WasmTableCopy);
    state->TableCopyInternal(dstTableIdx, srcTableIdx, dst, src, len);
    JIT_HELPER_END(Op_WasmTableCopy);
}

Js::Var
Js::WebAssemblyInstanceState::TableGetHelper(Js::WebAssemblyInstanceState* state, uint32 tableIdx, uint32 index)
{
    JIT_HELPER_NOT_REENTRANT_NOLOCK_HEADER(Op_WasmTableGet);
    return state->TableGetInternal(tableIdx, index);
    JIT_HELPER_END(Op_WasmTableGet);
}

void
Js::WebAssemblyInstanceState::TableSetHelper(Js::WebAssemblyInstanceState* state, uint32 tableIdx, uint32 index, Js::Var value)
{
    JIT_HELPER_NOT_REENTRANT_NOLOCK_HEADER(Op_WasmTableSet);
    state->TableSetInternal(tableIdx, index, value);
    JIT_HELPER_END(Op_WasmTableSet);
}

uint32
Js::WebAssemblyInstanceState::TableSizeHelper(Js::WebAssemblyInstanceState* state, uint32 tableIdx)
{
    JIT_HELPER_NOT_REENTRANT_NOLOCK_HEADER(Op_WasmTableSize);
    return state->TableSizeInternal(tableIdx);
    JIT_HELPER_END(Op_WasmTableSize);
}

int32
Js::WebAssemblyInstanceState::TableGrowHelper(Js::WebAssemblyInstanceState* state, uint32 tableIdx, Js::Var initVal, uint32 delta)
{
    JIT_HELPER_NOT_REENTRANT_NOLOCK_HEADER(Op_WasmTableGrow);
    return state->TableGrowInternal(tableIdx, initVal, delta);
    JIT_HELPER_END(Op_WasmTableGrow);
}

void
Js::WebAssemblyInstanceState::TableFillHelper(Js::WebAssemblyInstanceState* state, uint32 tableIdx, uint32 dst, Js::Var val, uint32 len)
{
    JIT_HELPER_NOT_REENTRANT_NOLOCK_HEADER(Op_WasmTableFill);
    state->TableFillInternal(tableIdx, dst, val, len);
    JIT_HELPER_END(Op_WasmTableFill);
}

namespace Js
{

WebAssemblyEnvironment::WebAssemblyEnvironment(WebAssemblyModule* module):
    m_alloc(_u("WebAssemblyEnvironment"), module->GetScriptContext()->GetThreadContext()->GetPageAllocator(), Js::Throw::OutOfMemory)
{
    this->module = module;
    ScriptContext* scriptContext = module->GetScriptContext();
    uint32 size = module->GetModuleEnvironmentSize();
    this->start = RecyclerNewArrayZ(scriptContext->GetRecycler(), Field(Var), size);
    this->end = start + size;
    Assert(start < end);
    this->memory = this->start + module->GetMemoryOffset();
    this->instanceState = this->start + module->GetInstanceStateOffset();
    this->imports = this->start + module->GetImportFuncOffset();
    this->functions = this->start + module->GetFuncOffset();
    this->table = this->start + module->GetTableEnvironmentOffset();
    this->externalGlobals = this->start + module->GetExternalGlobalOffset();
    this->globals = this->start + module->GetGlobalOffset();

    uint32 globalsSize = WAsmJs::ConvertOffset<byte, Js::Var>(module->GetGlobalsByteSize());
    // Assumes globals are last (tableCount, funcCount, extGlobalCount may be 0)
    Assert(globals >= externalGlobals && externalGlobals >= table && table >= functions && functions >= imports && imports > instanceState && instanceState > memory);
    if (globals < start ||
        (globals + globalsSize) > end)
    {
        // Something went wrong in the allocation and/or offset calculation failfast
        JavascriptError::ThrowOutOfMemoryError(scriptContext);
    }
    AssertMsg(globals + globalsSize + 0x10 > end, "We don't expect to allocate much more memory than what's needed");

    *this->instanceState = (Var)WebAssemblyInstanceState::New(scriptContext->GetRecycler(), module, this->start);

    elementSegmentOffsets = AnewArrayZ(&m_alloc, uint, module->GetElementSegCount());
    dataSegmentOffsets = AnewArrayZ(&m_alloc, uint, module->GetDataSegCount());
}

WebAssemblyInstanceState*
WebAssemblyEnvironment::GetInstanceState() const
{
    return (WebAssemblyInstanceState*)(Var)(*this->instanceState);
}

template<typename T>
void WebAssemblyEnvironment::CheckPtrIsValid(intptr_t ptr) const
{
    if (ptr < (intptr_t)PointerValue(start) || (intptr_t)(ptr + sizeof(T)) > (intptr_t)PointerValue(end))
    {
        Js::Throw::InternalError();
    }
}

template<typename T>
T* WebAssemblyEnvironment::GetVarElement(Field(Var)* ptr, uint32 index, uint32 maxCount) const
{
    if (index >= maxCount)
    {
        Js::Throw::InternalError();
    }

    Field(Var)* functionPtr = ptr + index;
    CheckPtrIsValid<T*>((intptr_t)functionPtr);
    Var varFunc = *functionPtr;
    if (varFunc)
    {
        if (!VarIs<T>(varFunc))
        {
            Js::Throw::InternalError();
        }
        return VarTo<T>(varFunc);
    }
    return nullptr;
}

template<typename T>
void WebAssemblyEnvironment::SetVarElement(Field(Var)* ptr, T* val, uint32 index, uint32 maxCount)
{
    if (index >= maxCount ||
        !VarIsCorrectType(val))
    {
        Js::Throw::InternalError();
    }

    Field(Var)* dst = ptr + index;
    CheckPtrIsValid<Var>((intptr_t)dst);
    AssertMsg(*dst == nullptr, "We shouldn't overwrite anything on the environment once it is set");
    *dst = val;
}

WasmScriptFunction* WebAssemblyEnvironment::GetWasmFunction(uint32 index) const
{
    if (!(module->GetFunctionIndexType(index) == Wasm::FunctionIndexTypes::Function ||
          module->GetFunctionIndexType(index) == Wasm::FunctionIndexTypes::ImportThunk))
    {
        Js::Throw::InternalError();
    }
    return GetVarElement<WasmScriptFunction>(functions, index, module->GetWasmFunctionCount());
}

void WebAssemblyEnvironment::SetWasmFunction(uint32 index, WasmScriptFunction* func)
{
    if (!(module->GetFunctionIndexType(index) == Wasm::FunctionIndexTypes::Function ||
          module->GetFunctionIndexType(index) == Wasm::FunctionIndexTypes::ImportThunk))
    {
        Js::Throw::InternalError();
    }
    SetVarElement<WasmScriptFunction>(functions, func, index, module->GetWasmFunctionCount());
}

void WebAssemblyEnvironment::SetImportedFunction(uint32 index, Var importedFunc)
{
    SetVarElement<JavascriptFunction>(imports, (JavascriptFunction*)importedFunc, index, module->GetWasmFunctionCount());
}

Js::WebAssemblyTable* WebAssemblyEnvironment::GetTable(uint32 index) const
{
    return GetVarElement<WebAssemblyTable>(table, index, module->GetTableCount());
}

void WebAssemblyEnvironment::SetTable(uint32 index, WebAssemblyTable* table)
{
    SetVarElement<WebAssemblyTable>(this->table, table, index, module->GetTableCount());
}

WebAssemblyMemory* WebAssemblyEnvironment::GetMemory(uint32 index) const
{
    return GetVarElement<WebAssemblyMemory>(memory, index, 1);
}

void WebAssemblyEnvironment::SetMemory(uint32 index, WebAssemblyMemory* mem)
{
    SetVarElement<WebAssemblyMemory>(this->memory, mem, index, 1);
}

template<typename T>
static bool IsZeroGlobalValue(T val)
{
    return val == 0;
}

#ifdef ENABLE_WASM_SIMD
template<>
bool IsZeroGlobalValue<AsmJsSIMDValue>(AsmJsSIMDValue val)
{
    return val.IsZero();
}
#endif

// Ownership/alignment note (doc/memory-management.md): WebAssemblyEnvironment::start
// is a RecyclerNewArrayZ(Field(Var)) allocation owned by WebAssemblyInstance and
// retained by exported functions via moduleEnvironment. Primitive globals (including
// 16-byte v128 values via Field(AsmJsSIMDValue), which uses _no_write_barrier_policy)
// hold no GC pointers; alignof(AsmJsSIMDValue) == 8 <= sizeof(Var), and
// WebAssemblyModule::GetGlobalsByteSize() includes the alignment pad from
// GetGlobalOffset() so every global slot stays strictly within [start, end).
template<typename T>
T WebAssemblyEnvironment::GetGlobalInternal(uint32 offset) const
{
    Field(T)* ptr = (Field(T)*)PointerValue(start) + offset;
    CheckPtrIsValid<T>((intptr_t)ptr);
    return *ptr;
}

template<typename T>
void WebAssemblyEnvironment::SetGlobalInternal(uint32 offset, T val)
{
    Field(T)* ptr = (Field(T)*)PointerValue(start) + offset;
    CheckPtrIsValid<T>((intptr_t)PointerValue(ptr));
    AssertMsg(IsZeroGlobalValue<T>(*ptr), "We shouldn't overwrite anything on the environment once it is set");
    *ptr = val;
}

WebAssemblyGlobal* WebAssemblyEnvironment::GetExternalGlobal(Wasm::WasmGlobal* global) const
{
    AssertOrFailFast(global && global->IsExternal());
    return GetVarElement<WebAssemblyGlobal>(externalGlobals, global->GetOffset(), module->GetExternalGlobalCount());
}

void WebAssemblyEnvironment::SetExternalGlobal(Wasm::WasmGlobal* global, WebAssemblyGlobal* globalObj)
{
    AssertOrFailFast(global && global->IsExternal());
    SetVarElement<WebAssemblyGlobal>(this->externalGlobals, globalObj, global->GetOffset(), module->GetExternalGlobalCount());
}

Wasm::WasmConstLitNode WebAssemblyEnvironment::GetGlobalValue(Wasm::WasmGlobal* global) const
{
    AssertOrFailFast(global);
    if (global->IsExternal())
    {
        WebAssemblyGlobal* globalObj = GetExternalGlobal(global);
        AssertOrFailFast(globalObj != nullptr);
        if (Wasm::WasmTypes::IsRefType(global->GetType()))
        {
            Wasm::WasmConstLitNode refNode = {};
            refNode.ref = globalObj->GetRefValue();
            return refNode;
        }
        return globalObj->GetValue();
    }
    Wasm::WasmConstLitNode cnst = {};
    uint32 offset = module->GetOffsetForGlobal(global);

    switch (global->GetType())
    {
    case Wasm::WasmTypes::I32: cnst.i32 = GetGlobalInternal<int>(offset); break;
    case Wasm::WasmTypes::I64: cnst.i64 = GetGlobalInternal<int64>(offset); break;
    case Wasm::WasmTypes::F32: cnst.f32 = GetGlobalInternal<float>(offset); break;
    case Wasm::WasmTypes::F64: cnst.f64 = GetGlobalInternal<double>(offset); break;
#ifdef ENABLE_WASM_SIMD
    case Wasm::WasmTypes::V128:
    {
        AsmJsSIMDValue simdVal = GetGlobalInternal<AsmJsSIMDValue>(offset);
        CompileAssert(sizeof(cnst.v128) == sizeof(simdVal.u32));
        memcpy(cnst.v128, simdVal.u32, sizeof(cnst.v128));
        break;
    }
#endif
    case Wasm::WasmTypes::FuncRef:
    case Wasm::WasmTypes::ExternRef:
        cnst.ref = GetGlobalInternal<Var>(offset);
        break;
    default:
        Wasm::WasmTypes::CompileAssertCases<Wasm::WasmTypes::I32, Wasm::WasmTypes::I64, Wasm::WasmTypes::F32, Wasm::WasmTypes::F64, WASM_V128_CHECK_TYPE, Wasm::WasmTypes::FuncRef, Wasm::WasmTypes::ExternRef>();
    }
    return cnst;
}

void WebAssemblyEnvironment::SetGlobalValue(Wasm::WasmGlobal* global, Wasm::WasmConstLitNode cnst)
{
    AssertOrFailFast(global && !global->IsExternal());
    uint32 offset = module->GetOffsetForGlobal(global);

    switch (global->GetType())
    {
    case Wasm::WasmTypes::I32: SetGlobalInternal<int>(offset, cnst.i32); break;
    case Wasm::WasmTypes::I64: SetGlobalInternal<int64>(offset, cnst.i64); break;
    case Wasm::WasmTypes::F32: SetGlobalInternal<float>(offset, cnst.f32); break;
    case Wasm::WasmTypes::F64: SetGlobalInternal<double>(offset, cnst.f64); break;
#ifdef ENABLE_WASM_SIMD
    case Wasm::WasmTypes::V128:
    {
        AsmJsSIMDValue simdVal;
        CompileAssert(sizeof(simdVal.u32) == sizeof(cnst.v128));
        memcpy(simdVal.u32, cnst.v128, sizeof(simdVal.u32));
        SetGlobalInternal<AsmJsSIMDValue>(offset, simdVal);
        break;
    }
#endif
    case Wasm::WasmTypes::FuncRef:
    case Wasm::WasmTypes::ExternRef:
        // Writes through Field(Var) write barrier into Recycler-traced env->start.
        SetGlobalInternal<Var>(offset, cnst.ref);
        break;
    default:
        Wasm::WasmTypes::CompileAssertCases<Wasm::WasmTypes::I32, Wasm::WasmTypes::I64, Wasm::WasmTypes::F32, Wasm::WasmTypes::F64, WASM_V128_CHECK_TYPE, Wasm::WasmTypes::FuncRef, Wasm::WasmTypes::ExternRef>();
    }
}

void WebAssemblyEnvironment::CalculateOffsets(WebAssemblyMemory* memory)
{
    DebugOnly(offsetInitialized = true);
    ScriptContext* scriptContext = module->GetScriptContext();
    if (!memory)
    {
        JavascriptError::ThrowTypeError(scriptContext, JSERR_NeedObject);
    }

    const bool bulkMemory = Wasm::BulkMemory::IsEnabled();
    int32 hCode = WASMERR_ElementSegOutOfRange;
    auto outOfRangeError = [scriptContext, &hCode] { JavascriptError::ThrowWebAssemblyLinkError(scriptContext, hCode); };

    for (uint elementsIndex = 0; elementsIndex < module->GetElementSegCount(); ++elementsIndex)
    {
        Wasm::WasmElementSegment* eSeg = module->GetElementSeg(elementsIndex);
        if (!eSeg->IsActive())
        {
            continue;
        }
        WebAssemblyTable* segTable = GetTable(eSeg->GetTableIndex());
        if (!segTable)
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_NeedObject);
        }
        uint offset = module->GetOffsetFromInit(eSeg->GetOffsetExpr(), this);
        if (!bulkMemory && UInt32Math::Add(offset, eSeg->GetNumElements(), outOfRangeError) > segTable->GetCurrentLength())
        {
            outOfRangeError();
        }
        this->elementSegmentOffsets[elementsIndex] = offset;
    }

    ArrayBufferBase* buffer = memory->GetBuffer();
    Assert(!buffer->IsDetached());
    hCode = WASMERR_DataSegOutOfRange;
    for (uint32 iSeg = 0; iSeg < module->GetDataSegCount(); ++iSeg)
    {
        Wasm::WasmDataSegment* segment = module->GetDataSeg(iSeg);
        Assert(segment != nullptr);
        if (segment->IsPassive())
        {
            continue;
        }
        const uint32 offset = module->GetOffsetFromInit(segment->GetOffsetExpr(), this);
        const uint32 size = segment->GetSourceSize();

        if (!bulkMemory && UInt32Math::Add(offset, size, outOfRangeError) > buffer->GetByteLength())
        {
            outOfRangeError();
        }
        this->dataSegmentOffsets[iSeg] = offset;
    }
}

uint32 WebAssemblyEnvironment::GetElementSegmentOffset(uint32 index) const
{
    Assert(offsetInitialized);
    if (index >= module->GetElementSegCount())
    {
        AssertMsg(UNREACHED, "We should only be using valid indexes");
        JavascriptError::ThrowRangeError(module->GetScriptContext(), JSERR_ArgumentOutOfRange);
    }
    return elementSegmentOffsets[index];
}

uint32 WebAssemblyEnvironment::GetDataSegmentOffset(uint32 index) const
{
    Assert(offsetInitialized);
    if (index >= module->GetDataSegCount())
    {
        AssertMsg(UNREACHED, "We should only be using valid indexes");
        JavascriptError::ThrowRangeError(module->GetScriptContext(), JSERR_ArgumentOutOfRange);
    }
    return dataSegmentOffsets[index];
}

} // namespace Js
#endif // ENABLE_WASM
