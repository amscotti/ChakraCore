//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

#include "RuntimeLibraryPch.h"

#ifdef ENABLE_WASM
#include "WasmLimits.h"

namespace Js
{

WebAssemblyTable::WebAssemblyTable(
        Field(Var) * values, uint32 currentLength, uint32 initialLength, uint32 maxLength, bool hasMaximum, Wasm::WasmTypes::WasmType elementType, DynamicType * type) :
    DynamicObject(type),
    m_initialLength(initialLength),
    m_maxLength(maxLength),
    m_hasMaximum(hasMaximum),
    m_elementType(elementType),
    m_currentLength(currentLength),
    m_values(values)
{
}

Var
WebAssemblyTable::NewInstance(RecyclableObject* function, CallInfo callInfo, ...)
{
    PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

    ARGUMENTS(args, callInfo);
    ScriptContext* scriptContext = function->GetScriptContext();

    AssertMsg(args.HasArg(), "Should always have implicit 'this'");

    Var newTarget = args.GetNewTarget();
    JavascriptOperators::GetAndAssertIsConstructorSuperCall(args);

    if (!(callInfo.Flags & CallFlags_New) || (newTarget && JavascriptOperators::IsUndefinedObject(newTarget)))
    {
        JavascriptError::ThrowTypeError(scriptContext, JSERR_ClassConstructorCannotBeCalledWithoutNew, _u("WebAssembly.Table"));
    }

    if (args.Info.Count < 2 || !JavascriptOperators::IsObject(args[1]))
    {
        JavascriptError::ThrowTypeError(scriptContext, JSERR_NeedObject, _u("tableDescriptor"));
    }
    DynamicObject * tableDescriptor = VarTo<DynamicObject>(args[1]);
    JavascriptLibrary* library = scriptContext->GetLibrary();

    Var elementVar = JavascriptOperators::OP_GetProperty(tableDescriptor, PropertyIds::element, scriptContext);
    auto elementStr = JavascriptConversion::ToString(elementVar, scriptContext);
    Wasm::WasmTypes::WasmType elementType = Wasm::WasmTypes::FuncRef;
    if (JavascriptOperators::StrictEqualString(elementStr, library->CreateStringFromCppLiteral(_u("anyfunc"))))
    {
        elementType = Wasm::WasmTypes::FuncRef;
    }
    else if (Wasm::ReferenceTypes::IsEnabled() &&
        JavascriptOperators::StrictEqualString(elementStr, library->CreateStringFromCppLiteral(_u("funcref"))))
    {
        elementType = Wasm::WasmTypes::FuncRef;
    }
    else if (Wasm::ReferenceTypes::IsEnabled() &&
        JavascriptOperators::StrictEqualString(elementStr, library->CreateStringFromCppLiteral(_u("externref"))))
    {
        elementType = Wasm::WasmTypes::ExternRef;
    }
    else
    {
        JavascriptError::ThrowTypeError(scriptContext, WASMERR_ExpectedAnyFunc, _u("tableDescriptor.element"));
    }

    Var initVar = JavascriptOperators::OP_GetProperty(tableDescriptor, PropertyIds::initial, scriptContext);
    uint32 initial = WebAssembly::ToNonWrappingUint32(initVar, scriptContext);

    bool hasMaximum = false;
    uint32 maximum = UINT32_MAX;
    Var maxVar = JavascriptOperators::OP_GetProperty(tableDescriptor, PropertyIds::maximum, scriptContext);
    if (!JavascriptOperators::IsUndefined(maxVar))
    {
        hasMaximum = true;
        maximum = WebAssembly::ToNonWrappingUint32(maxVar, scriptContext);
    }

    Var initVal = nullptr;
    if (Wasm::ReferenceTypes::IsEnabled())
    {
        if (args.Info.Count >= 3 && !JavascriptOperators::IsUndefined(args[2]))
        {
            initVal = WebAssembly::ToWebAssemblyRefValue(args[2], elementType, scriptContext);
        }
        else
        {
            initVal = WebAssembly::DefaultWebAssemblyRefValue(elementType, scriptContext);
        }
    }

    return Create(initial, maximum, hasMaximum, scriptContext, elementType, initVal);
}

Var
WebAssemblyTable::EntryGetterLength(RecyclableObject* function, CallInfo callInfo, ...)
{
    PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

    ARGUMENTS(args, callInfo);
    ScriptContext* scriptContext = function->GetScriptContext();

    Assert(!(callInfo.Flags & CallFlags_New));

    if (args.Info.Count == 0 || !VarIs<WebAssemblyTable>(args[0]))
    {
        JavascriptError::ThrowTypeError(scriptContext, WASMERR_NeedTableObject);
    }
    WebAssemblyTable * table = VarTo<WebAssemblyTable>(args[0]);
    return JavascriptNumber::ToVar(table->m_currentLength, scriptContext);
}

Var
WebAssemblyTable::EntryGrow(RecyclableObject* function, CallInfo callInfo, ...)
{
    PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

    ARGUMENTS(args, callInfo);
    ScriptContext* scriptContext = function->GetScriptContext();

    Assert(!(callInfo.Flags & CallFlags_New));

    if (args.Info.Count == 0 || !VarIs<WebAssemblyTable>(args[0]))
    {
        JavascriptError::ThrowTypeError(scriptContext, WASMERR_NeedTableObject);
    }
    WebAssemblyTable * table = VarTo<WebAssemblyTable>(args[0]);

    Var deltaVar = args.Info.Count >= 2 ? args[1] : scriptContext->GetLibrary()->GetUndefined();
    uint32 delta = WebAssembly::ToNonWrappingUint32(deltaVar, scriptContext);

    Var initVal = nullptr;
    if (Wasm::ReferenceTypes::IsEnabled())
    {
        if (args.Info.Count >= 3)
        {
            initVal = WebAssembly::ToWebAssemblyRefValue(args[2], table->m_elementType, scriptContext);
        }
        else
        {
            initVal = WebAssembly::DefaultWebAssemblyRefValue(table->m_elementType, scriptContext);
        }
    }

    int32 oldLength = table->GrowInternal(initVal, delta);
    if (oldLength < 0)
    {
        JavascriptError::ThrowRangeError(scriptContext, JSERR_ArgumentOutOfRange);
    }

    return JavascriptNumber::ToVar((uint32)oldLength, scriptContext);
}

Var
WebAssemblyTable::EntryGet(RecyclableObject* function, CallInfo callInfo, ...)
{
    PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

    ARGUMENTS(args, callInfo);
    ScriptContext* scriptContext = function->GetScriptContext();

    Assert(!(callInfo.Flags & CallFlags_New));

    if (args.Info.Count == 0 || !VarIs<WebAssemblyTable>(args[0]))
    {
        JavascriptError::ThrowTypeError(scriptContext, WASMERR_NeedTableObject);
    }
    WebAssemblyTable * table = VarTo<WebAssemblyTable>(args[0]);

    Var indexVar = scriptContext->GetLibrary()->GetUndefined();
    if (args.Info.Count >= 2)
    {
        indexVar = args[1];
    }
    uint32 index = WebAssembly::ToNonWrappingUint32(indexVar, scriptContext);
    if (index >= table->m_currentLength)
    {
        JavascriptError::ThrowRangeError(scriptContext, JSERR_ArgumentOutOfRange);
    }
    return WebAssembly::FromWebAssemblyRefValue(table->DirectGetValue(index), scriptContext);
}

Var
WebAssemblyTable::EntrySet(RecyclableObject* function, CallInfo callInfo, ...)
{
    PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

    ARGUMENTS(args, callInfo);
    ScriptContext* scriptContext = function->GetScriptContext();

    Assert(!(callInfo.Flags & CallFlags_New));

    if (args.Info.Count == 0 || !VarIs<WebAssemblyTable>(args[0]))
    {
        JavascriptError::ThrowTypeError(scriptContext, WASMERR_NeedTableObject);
    }
    WebAssemblyTable * table = VarTo<WebAssemblyTable>(args[0]);

    if (Wasm::ReferenceTypes::IsEnabled())
    {
        if (args.Info.Count < 2)
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_Invalid, _u("WebAssembly.Table.prototype.set"));
        }
        uint32 index = WebAssembly::ToNonWrappingUint32(args[1], scriptContext);
        Var value = (args.Info.Count >= 3)
            ? WebAssembly::ToWebAssemblyRefValue(args[2], table->m_elementType, scriptContext)
            : WebAssembly::DefaultWebAssemblyRefValue(table->m_elementType, scriptContext);

        if (index >= table->m_currentLength)
        {
            JavascriptError::ThrowRangeError(scriptContext, JSERR_ArgumentOutOfRange);
        }

        table->DirectSetValue(index, value);
    }
    else
    {
        if (args.Info.Count < 3)
        {
            JavascriptError::ThrowTypeError(scriptContext, WASMERR_NeedWebAssemblyFunc);
        }
        Var indexVar = args[1];
        Var value = args[2];

        if (JavascriptOperators::IsNull(value))
        {
            value = nullptr;
        }
        else if (!VarIs<WasmScriptFunction>(args[2]))
        {
            JavascriptError::ThrowTypeError(scriptContext, WASMERR_NeedWebAssemblyFunc);
        }

        uint32 index = WebAssembly::ToNonWrappingUint32(indexVar, scriptContext);
        if (index >= table->m_currentLength)
        {
            JavascriptError::ThrowRangeError(scriptContext, JSERR_ArgumentOutOfRange);
        }

        table->DirectSetValue(index, value);
    }

    return scriptContext->GetLibrary()->GetUndefined();
}

WebAssemblyTable *
WebAssemblyTable::Create(
    uint32 initial,
    uint32 maximum,
    bool hasMaximum,
    ScriptContext * scriptContext,
    Wasm::WasmTypes::WasmType elementType,
    Var initVal)
{
    if ((hasMaximum && initial > maximum) || initial > Wasm::Limits::GetMaxTableSize())
    {
        JavascriptError::ThrowRangeError(scriptContext, JSERR_ArgumentOutOfRange);
    }
    Field(Var) * values = nullptr;
    if (initial > 0)
    {
        values = RecyclerNewArrayZ(scriptContext->GetRecycler(), Field(Var), initial);
        if (initVal != nullptr)
        {
            // Write-barriered initialization loop (never memset/memcpy).
            for (uint32 i = 0; i < initial; ++i)
            {
                values[i] = initVal;
            }
        }
    }
    return RecyclerNew(scriptContext->GetRecycler(), WebAssemblyTable, values, initial, initial, maximum, hasMaximum, elementType, scriptContext->GetLibrary()->GetWebAssemblyTableType());
}

void
WebAssemblyTable::DirectSetValue(uint index, Var val)
{
    Assert(index < m_currentLength);
    Assert(m_elementType != Wasm::WasmTypes::FuncRef || !val || VarIs<WasmScriptFunction>(val));
    m_values[index] = val;
}

Var
WebAssemblyTable::DirectGetValue(uint index) const
{
    Assert(index < m_currentLength);
    Var val = m_values[index];
    Assert(m_elementType != Wasm::WasmTypes::FuncRef || !val || VarIs<WasmScriptFunction>(val));
    return val;
}

int32
WebAssemblyTable::GrowInternal(Var initVal, uint32 delta)
{
    const uint32 oldLength = m_currentLength;
    if (delta == 0)
    {
        return (int32)oldLength;
    }
    uint32 newLength = 0;
    if (UInt32Math::Add(oldLength, delta, &newLength) ||
        (m_hasMaximum && newLength > m_maxLength) ||
        newLength > Wasm::Limits::GetMaxTableSize())
    {
        return -1;
    }

    Field(Var) * newValues = nullptr;
    try
    {
        newValues = RecyclerNewArrayZ(GetScriptContext()->GetRecycler(), Field(Var), newLength);
    }
    catch (const JavascriptException& err)
    {
        err.GetAndClear();
        return -1;
    }
    // Write-barriered copy of existing elements (never raw memcpy).
    for (uint32 i = 0; i < oldLength; ++i)
    {
        newValues[i] = m_values[i];
    }
    if (initVal != nullptr)
    {
        for (uint32 i = oldLength; i < newLength; ++i)
        {
            newValues[i] = initVal;
        }
    }
    m_values = newValues;
    m_currentLength = newLength;
    return (int32)oldLength;
}

void
WebAssemblyTable::FillInternal(uint32 dst, Var val, uint32 len)
{
    const uint64 curLen = (uint64)m_currentLength;
    if ((uint64)dst + (uint64)len > curLen)
    {
        JavascriptError::ThrowWebAssemblyRuntimeError(GetScriptContext(), WASMERR_TableIndexOutOfRange);
    }
    for (uint32 i = 0; i < len; ++i)
    {
        DirectSetValue(dst + i, val);
    }
}

void
WebAssemblyTable::TableCopyInternal(WebAssemblyTable* dstTable, WebAssemblyTable* srcTable, uint32 dst, uint32 src, uint32 len)
{
    Assert(dstTable != nullptr && srcTable != nullptr);
    const uint64 dstLen = (uint64)dstTable->m_currentLength;
    const uint64 srcLen = (uint64)srcTable->m_currentLength;
    if ((uint64)dst + (uint64)len > dstLen || (uint64)src + (uint64)len > srcLen)
    {
        JavascriptError::ThrowWebAssemblyRuntimeError(dstTable->GetScriptContext(), WASMERR_TableIndexOutOfRange);
    }
    if (len == 0)
    {
        return;
    }

    // Store through DirectSetValue (Field(Var) write barrier) rather than raw memcpy/memmove.
    if (dstTable == srcTable && dst > src)
    {
        for (uint32 i = len; i > 0; --i)
        {
            const uint32 offset = i - 1;
            dstTable->DirectSetValue(dst + offset, srcTable->DirectGetValue(src + offset));
        }
    }
    else
    {
        for (uint32 i = 0; i < len; ++i)
        {
            dstTable->DirectSetValue(dst + i, srcTable->DirectGetValue(src + i));
        }
    }
}

uint32
WebAssemblyTable::GetCurrentLength() const
{
    return m_currentLength;
}

uint32
WebAssemblyTable::GetInitialLength() const
{
    return m_initialLength;
}

uint32
WebAssemblyTable::GetMaximumLength() const
{
    return m_maxLength;
}

} // namespace Js

#endif // ENABLE_WASM
