//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

#include "RuntimeLibraryPch.h"

#ifdef ENABLE_WASM

namespace Js
{

WebAssemblyGlobal::WebAssemblyGlobal(
    Wasm::WasmTypes::WasmType type,
    bool isMutable,
    Wasm::WasmConstLitNode initVal,
    DynamicType* dynamicType) :
    DynamicObject(dynamicType),
    m_type(type),
    m_isMutable(isMutable),
    m_val(Wasm::WasmTypes::IsRefType(type) ? Wasm::WasmConstLitNode{} : initVal),
    m_refVal(Wasm::WasmTypes::IsRefType(type) ? initVal.ref : nullptr)
{
    CompileAssert(offsetof(WebAssemblyGlobal, m_val) % sizeof(int64) == 0);
    CompileAssert(offsetof(WebAssemblyGlobal, m_val) % sizeof(int32) == 0);
#ifdef ENABLE_WASM_SIMD
    CompileAssert(sizeof(Wasm::WasmConstLitNode) == sizeof(AsmJsSIMDValue));
    CompileAssert(offsetof(WebAssemblyGlobal, m_val) % alignof(AsmJsSIMDValue) == 0);
#endif
}

Wasm::WasmConstLitNode
WebAssemblyGlobal::ToWebAssemblyValue(
    Var val,
    Wasm::WasmTypes::WasmType type,
    ScriptContext* scriptContext)
{
    Wasm::WasmConstLitNode cnst = {};
    switch (type)
    {
    case Wasm::WasmTypes::I32:
        cnst.i32 = JavascriptConversion::ToInt32(val, scriptContext);
        break;
    case Wasm::WasmTypes::I64:
    {
        JavascriptBigInt* bigInt = JavascriptConversion::ToBigInt(val, scriptContext);
        cnst.i64 = static_cast<int64>(bigInt->ToUInt64Low());
        break;
    }
    case Wasm::WasmTypes::F32:
        cnst.f32 = static_cast<float>(JavascriptConversion::ToNumber(val, scriptContext));
        break;
    case Wasm::WasmTypes::F64:
        cnst.f64 = JavascriptConversion::ToNumber(val, scriptContext);
        break;
#ifdef ENABLE_WASM_SIMD
    case Wasm::WasmTypes::V128:
        JavascriptError::ThrowTypeErrorVar(scriptContext, WASMERR_InvalidTypeConversion, _u("Var"), _u("v128"));
#endif
    case Wasm::WasmTypes::FuncRef:
    case Wasm::WasmTypes::ExternRef:
        cnst.ref = WebAssembly::ToWebAssemblyRefValue(val, type, scriptContext);
        break;
    default:
        Wasm::WasmTypes::CompileAssertCases<Wasm::WasmTypes::I32, Wasm::WasmTypes::I64, Wasm::WasmTypes::F32, Wasm::WasmTypes::F64, WASM_V128_CHECK_TYPE, Wasm::WasmTypes::FuncRef, Wasm::WasmTypes::ExternRef>();
    }
    return cnst;
}

Var
WebAssemblyGlobal::FromWebAssemblyValue(
    Wasm::WasmConstLitNode val,
    Wasm::WasmTypes::WasmType type,
    ScriptContext* scriptContext)
{
    switch (type)
    {
    case Wasm::WasmTypes::I32:
        return JavascriptNumber::ToVar(val.i32, scriptContext);
    case Wasm::WasmTypes::I64:
        return JavascriptBigInt::CreateFromInt64(val.i64, scriptContext);
    case Wasm::WasmTypes::F32:
        return JavascriptNumber::NewWithCheck(static_cast<double>(val.f32), scriptContext);
    case Wasm::WasmTypes::F64:
        return JavascriptNumber::NewWithCheck(val.f64, scriptContext);
#ifdef ENABLE_WASM_SIMD
    case Wasm::WasmTypes::V128:
        JavascriptError::ThrowTypeErrorVar(scriptContext, WASMERR_InvalidTypeConversion, _u("v128"), _u("Var"));
#endif
    case Wasm::WasmTypes::FuncRef:
    case Wasm::WasmTypes::ExternRef:
        return WebAssembly::FromWebAssemblyRefValue(val.ref, scriptContext);
    default:
        Wasm::WasmTypes::CompileAssertCases<Wasm::WasmTypes::I32, Wasm::WasmTypes::I64, Wasm::WasmTypes::F32, Wasm::WasmTypes::F64, WASM_V128_CHECK_TYPE, Wasm::WasmTypes::FuncRef, Wasm::WasmTypes::ExternRef>();
    }
}

WebAssemblyGlobal*
WebAssemblyGlobal::Create(
    Wasm::WasmTypes::WasmType type,
    bool isMutable,
    Wasm::WasmConstLitNode initVal,
    ScriptContext* scriptContext)
{
    return RecyclerNew(
        scriptContext->GetRecycler(),
        WebAssemblyGlobal,
        type,
        isMutable,
        initVal,
        scriptContext->GetLibrary()->GetWebAssemblyGlobalType());
}

Var
WebAssemblyGlobal::NewInstance(RecyclableObject* function, CallInfo callInfo, ...)
{
    PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

    ARGUMENTS(args, callInfo);
    ScriptContext* scriptContext = function->GetScriptContext();

    AssertMsg(args.HasArg(), "Should always have implicit 'this'");

    Var newTarget = args.GetNewTarget();
    bool isCtorSuperCall = JavascriptOperators::GetAndAssertIsConstructorSuperCall(args);

    if (!(callInfo.Flags & CallFlags_New) || (newTarget && JavascriptOperators::IsUndefinedObject(newTarget)))
    {
        JavascriptError::ThrowTypeError(scriptContext, JSERR_ClassConstructorCannotBeCalledWithoutNew, _u("WebAssembly.Global"));
    }

    if (args.Info.Count < 2 || !JavascriptOperators::IsObject(args[1]))
    {
        JavascriptError::ThrowTypeError(scriptContext, JSERR_NeedObject, _u("descriptor"));
    }
    RecyclableObject* descriptor = VarTo<RecyclableObject>(args[1]);

    // WebIDL GlobalDescriptor reads keys in lexicographical order: "mutable" then "value".
    PropertyId mutableId = scriptContext->GetOrAddPropertyIdTracked(_u("mutable"));
    Var mutableVar = JavascriptOperators::OP_GetProperty(descriptor, mutableId, scriptContext);
    bool isMutable = JavascriptConversion::ToBoolean(mutableVar, scriptContext) != FALSE;

    Var valueTypeVar = JavascriptOperators::OP_GetProperty(descriptor, PropertyIds::value, scriptContext);
    JavascriptString* valueTypeStr = JavascriptConversion::ToString(valueTypeVar, scriptContext);

    JavascriptLibrary* library = scriptContext->GetLibrary();
    Wasm::WasmTypes::WasmType wasmType = Wasm::WasmTypes::Void;
    if (JavascriptOperators::StrictEqualString(valueTypeStr, library->CreateStringFromCppLiteral(_u("i32"))))
    {
        wasmType = Wasm::WasmTypes::I32;
    }
    else if (JavascriptOperators::StrictEqualString(valueTypeStr, library->CreateStringFromCppLiteral(_u("i64"))))
    {
        wasmType = Wasm::WasmTypes::I64;
    }
    else if (JavascriptOperators::StrictEqualString(valueTypeStr, library->CreateStringFromCppLiteral(_u("f32"))))
    {
        wasmType = Wasm::WasmTypes::F32;
    }
    else if (JavascriptOperators::StrictEqualString(valueTypeStr, library->CreateStringFromCppLiteral(_u("f64"))))
    {
        wasmType = Wasm::WasmTypes::F64;
    }
    else if (Wasm::ReferenceTypes::IsEnabled() &&
        (JavascriptOperators::StrictEqualString(valueTypeStr, library->CreateStringFromCppLiteral(_u("funcref"))) ||
         JavascriptOperators::StrictEqualString(valueTypeStr, library->CreateStringFromCppLiteral(_u("anyfunc")))))
    {
        wasmType = Wasm::WasmTypes::FuncRef;
    }
    else if (Wasm::ReferenceTypes::IsEnabled() &&
        JavascriptOperators::StrictEqualString(valueTypeStr, library->CreateStringFromCppLiteral(_u("externref"))))
    {
        wasmType = Wasm::WasmTypes::ExternRef;
    }
    else
    {
        JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_Invalid, _u("descriptor.value"));
    }

    Wasm::WasmConstLitNode initVal = {};
    if (Wasm::WasmTypes::IsRefType(wasmType))
    {
        if (args.Info.Count >= 3)
        {
            initVal.ref = WebAssembly::ToWebAssemblyRefValue(args[2], wasmType, scriptContext);
        }
        else
        {
            initVal.ref = WebAssembly::DefaultWebAssemblyRefValue(wasmType, scriptContext);
        }
    }
    else if (args.Info.Count >= 3 && !JavascriptOperators::IsUndefined(args[2]))
    {
        initVal = ToWebAssemblyValue(args[2], wasmType, scriptContext);
    }

    WebAssemblyGlobal* globalObj = Create(wasmType, isMutable, initVal, scriptContext);
    if (isCtorSuperCall)
    {
        return JavascriptOperators::OrdinaryCreateFromConstructor(
            VarTo<RecyclableObject>(newTarget),
            globalObj,
            library->GetWebAssemblyGlobalPrototype(),
            scriptContext);
    }
    return globalObj;
}

Var
WebAssemblyGlobal::EntryGetterValue(RecyclableObject* function, CallInfo callInfo, ...)
{
    PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

    ARGUMENTS(args, callInfo);
    ScriptContext* scriptContext = function->GetScriptContext();

    Assert(!(callInfo.Flags & CallFlags_New));

    if (args.Info.Count == 0 || !VarIs<WebAssemblyGlobal>(args[0]))
    {
        JavascriptError::ThrowTypeError(scriptContext, JSERR_This_NeedObject, _u("WebAssembly.Global"));
    }

    WebAssemblyGlobal* globalObj = VarTo<WebAssemblyGlobal>(args[0]);
    if (Wasm::WasmTypes::IsRefType(globalObj->m_type))
    {
        return WebAssembly::FromWebAssemblyRefValue(globalObj->m_refVal, scriptContext);
    }
    return FromWebAssemblyValue(globalObj->m_val, globalObj->m_type, scriptContext);
}

Var
WebAssemblyGlobal::EntrySetterValue(RecyclableObject* function, CallInfo callInfo, ...)
{
    PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

    ARGUMENTS(args, callInfo);
    ScriptContext* scriptContext = function->GetScriptContext();

    Assert(!(callInfo.Flags & CallFlags_New));

    if (args.Info.Count == 0 || !VarIs<WebAssemblyGlobal>(args[0]))
    {
        JavascriptError::ThrowTypeError(scriptContext, JSERR_This_NeedObject, _u("WebAssembly.Global"));
    }

    if (args.Info.Count < 2)
    {
        JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_Invalid, _u("WebAssembly.Global.prototype.value"));
    }

    WebAssemblyGlobal* globalObj = VarTo<WebAssemblyGlobal>(args[0]);
    if (!globalObj->m_isMutable)
    {
        // Per WebAssembly JS API spec, immutable globals must throw TypeError
        // before coercing the RHS value.
        JavascriptError::ThrowTypeError(scriptContext, WASMERR_MutableGlobal);
    }

    if (Wasm::WasmTypes::IsRefType(globalObj->m_type))
    {
        globalObj->m_refVal = WebAssembly::ToWebAssemblyRefValue(args[1], globalObj->m_type, scriptContext);
    }
    else
    {
        Wasm::WasmConstLitNode newVal = ToWebAssemblyValue(args[1], globalObj->m_type, scriptContext);
        globalObj->m_val = newVal;
    }
    return scriptContext->GetLibrary()->GetUndefined();
}

Var
WebAssemblyGlobal::EntryValueOf(RecyclableObject* function, CallInfo callInfo, ...)
{
    PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

    ARGUMENTS(args, callInfo);
    ScriptContext* scriptContext = function->GetScriptContext();

    Assert(!(callInfo.Flags & CallFlags_New));

    if (args.Info.Count == 0 || !VarIs<WebAssemblyGlobal>(args[0]))
    {
        JavascriptError::ThrowTypeError(scriptContext, JSERR_This_NeedObject, _u("WebAssembly.Global"));
    }

    WebAssemblyGlobal* globalObj = VarTo<WebAssemblyGlobal>(args[0]);
    if (Wasm::WasmTypes::IsRefType(globalObj->m_type))
    {
        return WebAssembly::FromWebAssemblyRefValue(globalObj->m_refVal, scriptContext);
    }
    return FromWebAssemblyValue(globalObj->m_val, globalObj->m_type, scriptContext);
}

} // namespace Js

#endif // ENABLE_WASM
