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

#if defined(ENABLE_ASMJS) && defined(_M_AMD64)
Var AsmJsExternalEntryPointMulti(RecyclableObject* entryObject, CallInfo callInfo, ...);
#endif

Var GetImportVariable(Wasm::WasmImport* wi, ScriptContext* ctx, Var ffi)
{
    PropertyRecord const * modPropertyRecord = nullptr;
    const char16* modName = wi->modName;
    uint32 modNameLen = wi->modNameLen;
    ctx->GetOrAddPropertyRecord(modName, modNameLen, &modPropertyRecord);
    Var modProp = JavascriptOperators::OP_GetProperty(ffi, modPropertyRecord->GetPropertyId(), ctx);
    if (!JavascriptOperators::IsObject(modProp))
    {
        JavascriptError::ThrowTypeErrorVar(ctx, WASMERR_InvalidImportModule, modName);
    }

    const char16* name = wi->importName;
    uint32 nameLen = wi->importNameLen;
    PropertyRecord const * propertyRecord = nullptr;
    ctx->GetOrAddPropertyRecord(name, nameLen, &propertyRecord);

    if (!JavascriptOperators::IsObject(modProp))
    {
        JavascriptError::ThrowTypeErrorVar(ctx, WASMERR_InvalidImport, modName, name, _u("Object"));
    }
    return JavascriptOperators::OP_GetProperty(modProp, propertyRecord->GetPropertyId(), ctx);
}

WebAssemblyInstance::WebAssemblyInstance(WebAssemblyModule * wasmModule, DynamicType * type) :
    DynamicObject(type),
    m_module(wasmModule),
    m_exports(nullptr)
{
}

// Implements "new WebAssembly.Instance(moduleObject [, importObject])" as described here:
// https://github.com/WebAssembly/design/blob/master/JS.md#webassemblyinstance-constructor
Var
WebAssemblyInstance::NewInstance(RecyclableObject* function, CallInfo callInfo, ...)
{
    PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

    ARGUMENTS(args, callInfo);
    ScriptContext* scriptContext = function->GetScriptContext();

    AssertMsg(args.Info.Count > 0, "Should always have implicit 'this'");

    Var newTarget = args.GetNewTarget();
    JavascriptOperators::GetAndAssertIsConstructorSuperCall(args);

    if (!args.IsNewCall() || (newTarget && JavascriptOperators::IsUndefinedObject(newTarget)))
    {
        JavascriptError::ThrowTypeError(scriptContext, JSERR_ClassConstructorCannotBeCalledWithoutNew, _u("WebAssembly.Instance"));
    }

    if (args.Info.Count < 2 || !VarIs<WebAssemblyModule>(args[1]))
    {
        JavascriptError::ThrowTypeError(scriptContext, WASMERR_NeedModule);
    }
    WebAssemblyModule * module = VarTo<WebAssemblyModule>(args[1]);

    Var importObject = scriptContext->GetLibrary()->GetUndefined();
    if (args.Info.Count >= 3)
    {
        importObject = args[2];
    }

    return CreateInstance(module, importObject);
}

Var
WebAssemblyInstance::GetterExports(RecyclableObject* function, CallInfo callInfo, ...)
{
    PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

    ARGUMENTS(args, callInfo);
    ScriptContext* scriptContext = function->GetScriptContext();

    Assert(!(callInfo.Flags & CallFlags_New));

    if (args.Info.Count == 0 || !VarIs<WebAssemblyInstance>(args[0]))
    {
        JavascriptError::ThrowTypeError(scriptContext, WASMERR_NeedInstanceObject);
    }

    WebAssemblyInstance* instance = VarTo<WebAssemblyInstance>(args[0]);
    Js::Var exports = instance->m_exports;
    if (!exports || !DynamicObject::IsBaseDynamicObject(exports))
    {
        Assert(UNREACHED);
        exports = scriptContext->GetLibrary()->GetUndefined();
    }
    return CrossSite::MarshalVar(scriptContext, exports);
}

WebAssemblyInstance *
WebAssemblyInstance::CreateInstance(WebAssemblyModule * module, Var importObject)
{
    if (!JavascriptOperators::IsUndefined(importObject) && !JavascriptOperators::IsObject(importObject))
    {
        JavascriptError::ThrowTypeError(module->GetScriptContext(), JSERR_NeedObject);
    }

    ScriptContext * scriptContext = module->GetScriptContext();
    WebAssemblyEnvironment environment(module);
    WebAssemblyInstance * newInstance = RecyclerNewZ(scriptContext->GetRecycler(), WebAssemblyInstance, module, scriptContext->GetLibrary()->GetWebAssemblyInstanceType());
    try
    {
        LoadImports(module, scriptContext, importObject, &environment);
        ValidateTableAndMemory(module, scriptContext, &environment);
        CreateWasmFunctions(module, scriptContext, &environment);
        InitialGlobals(module, scriptContext, &environment);
        if (Wasm::BulkMemory::IsEnabled())
        {
            // Per WebAssembly 2.0 section 4.5.3 (bulk-memory), active element
            // segments initialize sequentially before active data segments,
            // trapping with RuntimeError on OOB while retaining prior writes.
            InitializeFunctionTable(module, scriptContext, &environment);
            InitializeDataSegs(module, scriptContext, &environment);
        }
        else
        {
            InitializeDataSegs(module, scriptContext, &environment);
            InitializeFunctionTable(module, scriptContext, &environment);
        }
        newInstance->m_exports = CreateExportObject(module, scriptContext, &environment);
    }
    catch (Wasm::WasmCompilationException& e)
    {
        JavascriptError::ThrowWebAssemblyLinkErrorVar(scriptContext, WASMERR_WasmLinkError, e.GetTempErrorMessageRef());
    }

    uint32 startFuncIdx = module->GetStartFunction();
    if (startFuncIdx != Js::Constants::UninitializedValue)
    {
        WasmScriptFunction* start = environment.GetWasmFunction(startFuncIdx);
        Js::CallInfo info(Js::CallFlags_New, 1);
        Js::Arguments startArg(info, (Var*)&start);
        BEGIN_SAFE_REENTRANT_CALL(scriptContext->GetThreadContext())
        {
            Js::JavascriptFunction::CallFunction<true>(start, start->GetEntryPoint(), startArg);
        }
        END_SAFE_REENTRANT_CALL
    }

    return newInstance;
}

void WebAssemblyInstance::CreateWasmFunctions(WebAssemblyModule * wasmModule, ScriptContext* ctx, WebAssemblyEnvironment* env)
{
    FrameDisplay * frameDisplay = RecyclerNewPlus(ctx->GetRecycler(), sizeof(void*), FrameDisplay, 0);

    for (uint i = 0; i < wasmModule->GetWasmFunctionCount(); ++i)
    {
        if (i < wasmModule->GetImportedFunctionCount() && env->GetWasmFunction(i) != nullptr)
        {
            continue;
        }
        Wasm::WasmFunctionInfo* wasmFuncInfo = wasmModule->GetWasmFunctionInfo(i);
        FunctionBody* body = wasmFuncInfo->GetBody();
        WasmScriptFunction* funcObj = ctx->GetLibrary()->CreateWasmScriptFunction(body);
        funcObj->SetModuleEnvironment(env->GetStartPtr());
        funcObj->SetSignature(body->GetAsmJsFunctionInfo()->GetWasmSignature());
        funcObj->SetEnvironment(frameDisplay);

        Wasm::WasmSignature* sig = wasmFuncInfo->GetSignature();
        funcObj->SetPropertyWithAttributes(PropertyIds::length, JavascriptNumber::ToVar(sig->GetParamCount(), ctx), PropertyNone, nullptr);
        funcObj->SetPropertyWithAttributes(PropertyIds::name, JavascriptConversion::ToString(JavascriptNumber::ToVar(i, ctx), ctx), PropertyNone, nullptr);

        env->SetWasmFunction(i, funcObj);

        FunctionEntryPointInfo* entrypointInfo = (FunctionEntryPointInfo*)funcObj->GetEntryPointInfo();
        AssertOrFailFast(entrypointInfo->GetIsAsmJSFunction());
        AssertOrFailFast(!funcObj->IsCrossSiteObject());
        // W7 multi-value: x64 JS dispatch must not use the single-return
        // assembly external entry; route it through the C++ helper that
        // interprets and boxes all result slots. ARM64 already uses the C++
        // external entry and handles multi-value there.
#if defined(_M_AMD64)
        if (sig->GetResultCount() > 1)
        {
            funcObj->SetEntryPoint(Js::AsmJsExternalEntryPointMulti);
        }
        else
#endif
        {
            funcObj->SetEntryPoint(Js::AsmJsExternalEntryPoint);
        }
        entrypointInfo->jsMethod = funcObj->GetFunctionInfo()->GetOriginalEntryPoint();
        if (!PHASE_ENABLED(WasmDeferredPhase, body))
        {
            WAsmJs::JitFunctionIfReady(funcObj);
        }
    }
}

void WebAssemblyInstance::InitializeDataSegs(WebAssemblyModule * wasmModule, ScriptContext* ctx, WebAssemblyEnvironment* env)
{
    WebAssemblyMemory* mem = env->GetMemory(0);
    Assert(mem);
    ArrayBufferBase* buffer = mem->GetBuffer();
    WebAssemblyInstanceState* state = env->GetInstanceState();
    Assert(state != nullptr);

    const bool bulkMemory = Wasm::BulkMemory::IsEnabled();
    for (uint32 iSeg = 0; iSeg < wasmModule->GetDataSegCount(); ++iSeg)
    {
        Wasm::WasmDataSegment* segment = wasmModule->GetDataSeg(iSeg);
        Assert(segment != nullptr);
        if (segment->IsPassive())
        {
            continue;
        }
        const uint32 offset = env->GetDataSegmentOffset(iSeg);
        const uint32 size = segment->GetSourceSize();

        if (bulkMemory && ((uint64)offset + (uint64)size > (uint64)buffer->GetByteLength()))
        {
            JavascriptError::ThrowWebAssemblyRuntimeError(ctx, WASMERR_ArrayIndexOutOfRange);
        }
        if (size > 0)
        {
            js_memcpy_s(buffer->GetBuffer() + offset, (uint32)buffer->GetByteLength() - offset, segment->GetData(), size);
        }
        // Per WebAssembly bulk-memory spec, active data segments are implicitly dropped after initialization.
        state->DropData(iSeg);
    }
}

Var WebAssemblyInstance::CreateExportObject(WebAssemblyModule * wasmModule, ScriptContext* scriptContext, WebAssemblyEnvironment* env)
{
    Js::Var exportsNamespace = scriptContext->GetLibrary()->CreateObject(scriptContext->GetLibrary()->GetNull());
    for (uint32 iExport = 0; iExport < wasmModule->GetExportCount(); ++iExport)
    {
        Wasm::WasmExport* wasmExport = wasmModule->GetExport(iExport);
        Assert(wasmExport);
        if (wasmExport)
        {
            PropertyRecord const * propertyRecord = nullptr;
            scriptContext->GetOrAddPropertyRecord(wasmExport->name, wasmExport->nameLength, &propertyRecord);

            Var obj = scriptContext->GetLibrary()->GetUndefined();
            switch (wasmExport->kind)
            {
            case Wasm::ExternalKinds::Table:
                obj = env->GetTable(wasmExport->index);
                break;
            case Wasm::ExternalKinds::Memory:
                obj = env->GetMemory(wasmExport->index);
                break;
            case Wasm::ExternalKinds::Function:
                obj = env->GetWasmFunction(wasmExport->index);
                break;
            case Wasm::ExternalKinds::Global:
            {
                Wasm::WasmGlobal* global = wasmModule->GetGlobal(wasmExport->index);
                AssertOrFailFast(global->IsExternal());
                obj = env->GetExternalGlobal(global);
                AssertOrFailFast(obj != nullptr);
                break;
            }
            }
            JavascriptOperators::OP_SetProperty(exportsNamespace, propertyRecord->GetPropertyId(), obj, scriptContext);
        }
    }
    VarTo<DynamicObject>(exportsNamespace)->PreventExtensions();
    return exportsNamespace;
}

void WebAssemblyInstance::LoadImports(
    WebAssemblyModule * wasmModule,
    ScriptContext* ctx,
    Var ffi,
    WebAssemblyEnvironment* env)
{
    const uint32 importCount = wasmModule->GetImportCount();
    if (importCount > 0 && (!ffi || !JavascriptOperators::IsObject(ffi)))
    {
        JavascriptError::ThrowTypeError(ctx, WASMERR_InvalidImport);
    }

    uint32 counters[(uint32)Wasm::ExternalKinds::Limit];
    memset(counters, 0, sizeof(counters));
    for (uint32 i = 0; i < importCount; ++i)
    {
        Wasm::WasmImport* import = wasmModule->GetImport(i);
        Var prop = GetImportVariable(import, ctx, ffi);
        uint32& counter = counters[(uint32)import->kind];
        switch (import->kind)
        {
        case Wasm::ExternalKinds::Function:
        {
            if (!VarIs<JavascriptFunction>(prop))
            {
                JavascriptError::ThrowWebAssemblyLinkErrorVar(ctx, WASMERR_InvalidImport, import->modName, import->importName, _u("Function"));
            }
            Assert(counter < wasmModule->GetImportedFunctionCount());
            Assert(wasmModule->GetFunctionIndexType(counter) == Wasm::FunctionIndexTypes::ImportThunk);

            env->SetImportedFunction(counter, prop);
            if (VarIs<WasmScriptFunction>(prop))
            {
                Assert(env->GetWasmFunction(counter) == nullptr);
                WasmScriptFunction* func = VarTo<WasmScriptFunction>(prop);
                if (!wasmModule->GetWasmFunctionInfo(counter)->GetSignature()->IsEquivalent(func->GetSignature()))
                {
                    char16 temp[2048] = { 0 };
                    char16 importargs[512] = { 0 };
                    wasmModule->GetWasmFunctionInfo(counter)->GetSignature()->WriteSignatureToString(importargs, 512);
                    char16 exportargs[512] = { 0 };
                    func->GetSignature()->WriteSignatureToString(exportargs, 512);
                    _snwprintf_s(temp, 2048, _TRUNCATE, _u("%ls%ls to %ls%ls"), func->GetDisplayName()->GetString(), exportargs, import->importName, importargs);
                    // this makes a copy of the error message buffer, so it's fine to not worry about clean-up
                    JavascriptError::ThrowWebAssemblyLinkError(ctx, WASMERR_LinkSignatureMismatch, temp);
                }
                // Imported Wasm functions can be called directly
                env->SetWasmFunction(counter, func);
            }
            break;
        }
        case Wasm::ExternalKinds::Memory:
        {
            Assert(wasmModule->HasMemoryImport());
            if (wasmModule->HasMemoryImport())
            {
                if (!VarIs<WebAssemblyMemory>(prop))
                {
                    JavascriptError::ThrowWebAssemblyLinkErrorVar(ctx, WASMERR_InvalidImport, import->modName, import->importName, _u("WebAssembly.Memory"));
                }
                WebAssemblyMemory * mem = VarTo<WebAssemblyMemory>(prop);

                const uint32 currentPages = mem->GetCurrentMemoryPages();
                if (currentPages < wasmModule->GetMemoryInitSize())
                {
                    JavascriptError::ThrowWebAssemblyLinkErrorVar(ctx, WASMERR_InvalidInitialSize, _u("WebAssembly.Memory"), currentPages, wasmModule->GetMemoryInitSize());
                }
                if (mem->GetMaximumLength() > wasmModule->GetMemoryMaxSize())
                {
                    JavascriptError::ThrowWebAssemblyLinkErrorVar(ctx, WASMERR_InvalidMaximumSize, _u("WebAssembly.Memory"), mem->GetMaximumLength(), wasmModule->GetMemoryMaxSize());
                }
#ifdef ENABLE_WASM_THREADS
                if (mem->IsSharedMemory() != wasmModule->IsSharedMemory())
                {
                    const char16* memType = mem->IsSharedMemory() ? _u("shared") : _u("unshared");
                    const char16* modType = wasmModule->IsSharedMemory() ? _u("shared") : _u("unshared");
                    JavascriptError::ThrowWebAssemblyLinkErrorVar(ctx, WASMERR_InvalidMemoryType, _u("WebAssembly.Memory"), memType, modType);
                }
#endif
                env->SetMemory(counter, mem);
            }
            break;
        }
        case Wasm::ExternalKinds::Table:
        {
            Assert(counter < wasmModule->GetImportedTableCount());
            const WebAssemblyModule::WasmTableDesc& desc = wasmModule->GetTableDesc(counter);
            Assert(desc.isImported);
            if (!VarIs<WebAssemblyTable>(prop))
            {
                JavascriptError::ThrowWebAssemblyLinkErrorVar(ctx, WASMERR_InvalidImport, import->modName, import->importName, _u("WebAssembly.Table"));
            }
            WebAssemblyTable * table = VarTo<WebAssemblyTable>(prop);
            if (table->GetElementType() != desc.elementType)
            {
                JavascriptError::ThrowWebAssemblyLinkErrorVar(ctx, WASMERR_InvalidImport, import->modName, import->importName, _u("WebAssembly.Table"));
            }
            if (table->GetCurrentLength() < desc.initial)
            {
                JavascriptError::ThrowWebAssemblyLinkErrorVar(ctx, WASMERR_InvalidInitialSize, _u("WebAssembly.Table"), table->GetCurrentLength(), desc.initial);
            }
            if (desc.hasMaximum)
            {
                if (!table->HasMaximum() || table->GetMaximumLength() > desc.maximum)
                {
                    JavascriptError::ThrowWebAssemblyLinkErrorVar(ctx, WASMERR_InvalidMaximumSize, _u("WebAssembly.Table"), table->GetMaximumLength(), desc.maximum);
                }
            }
            env->SetTable(counter, table);
            break;
        }
        case Wasm::ExternalKinds::Global:
        {
            Wasm::WasmGlobal* global = wasmModule->GetGlobal(counter);
            Assert(global->GetReferenceType() == Wasm::GlobalReferenceTypes::ImportedReference);
            Assert(global->IsExternal());

            if (VarIs<WebAssemblyGlobal>(prop))
            {
                WebAssemblyGlobal* globalObj = VarTo<WebAssemblyGlobal>(prop);
                if (globalObj->GetWasmType() != global->GetType() || globalObj->IsMutable() != global->IsMutable())
                {
                    JavascriptError::ThrowWebAssemblyLinkErrorVar(ctx, WASMERR_InvalidImport, import->modName, import->importName, _u("WebAssembly.Global"));
                }
                env->SetExternalGlobal(global, globalObj);
                break;
            }

            if (global->IsMutable())
            {
                JavascriptError::ThrowWebAssemblyLinkErrorVar(ctx, WASMERR_InvalidImport, import->modName, import->importName, _u("WebAssembly.Global"));
            }

            Wasm::WasmConstLitNode cnst = {0};
            switch (global->GetType())
            {
            case Wasm::WasmTypes::I32:
                if (!JavascriptNumber::Is(prop) && !TaggedInt::Is(prop))
                {
                    JavascriptError::ThrowWebAssemblyLinkErrorVar(ctx, WASMERR_InvalidImport, import->modName, import->importName, _u("Number"));
                }
                cnst.i32 = JavascriptConversion::ToInt32(prop, ctx);
                break;
            case Wasm::WasmTypes::F32:
                if (!JavascriptNumber::Is(prop) && !TaggedInt::Is(prop))
                {
                    JavascriptError::ThrowWebAssemblyLinkErrorVar(ctx, WASMERR_InvalidImport, import->modName, import->importName, _u("Number"));
                }
                cnst.f32 = (float)JavascriptConversion::ToNumber(prop, ctx);
                break;
            case Wasm::WasmTypes::F64:
                if (!JavascriptNumber::Is(prop) && !TaggedInt::Is(prop))
                {
                    JavascriptError::ThrowWebAssemblyLinkErrorVar(ctx, WASMERR_InvalidImport, import->modName, import->importName, _u("Number"));
                }
                cnst.f64 = JavascriptConversion::ToNumber(prop, ctx);
                break;
            case Wasm::WasmTypes::I64:
                if (!VarIs<JavascriptBigInt>(prop))
                {
                    JavascriptError::ThrowWebAssemblyLinkErrorVar(ctx, WASMERR_InvalidImport, import->modName, import->importName, _u("BigInt"));
                }
                cnst.i64 = (int64)VarTo<JavascriptBigInt>(prop)->ToUInt64Low();
                break;
#ifdef ENABLE_WASM_SIMD
            case Wasm::WasmTypes::V128:
                JavascriptError::ThrowWebAssemblyLinkErrorVar(ctx, WASMERR_InvalidImport, import->modName, import->importName, _u("WebAssembly.Global"));
#endif
            case Wasm::WasmTypes::FuncRef:
                if (JavascriptOperators::IsNull(prop))
                {
                    cnst.ref = nullptr;
                }
                else if (VarIs<WasmScriptFunction>(prop))
                {
                    Var marshaled = CrossSite::MarshalVar(ctx, prop);
                    if (!VarIs<WasmScriptFunction>(marshaled))
                    {
                        JavascriptError::ThrowTypeError(ctx, WASMERR_NeedWebAssemblyFunc);
                    }
                    cnst.ref = marshaled;
                }
                else
                {
                    JavascriptError::ThrowWebAssemblyLinkErrorVar(ctx, WASMERR_InvalidImport, import->modName, import->importName, _u("WasmFunction"));
                }
                break;
            case Wasm::WasmTypes::ExternRef:
                cnst.ref = WebAssembly::ToWebAssemblyRefValue(prop, Wasm::WasmTypes::ExternRef, ctx);
                break;
            default:
                Wasm::WasmTypes::CompileAssertCases<Wasm::WasmTypes::I32, Wasm::WasmTypes::I64, Wasm::WasmTypes::F32, Wasm::WasmTypes::F64, WASM_V128_CHECK_TYPE, Wasm::WasmTypes::FuncRef, Wasm::WasmTypes::ExternRef>();
            }
            WebAssemblyGlobal* globalObj = WebAssemblyGlobal::Create(global->GetType(), false, cnst, ctx);
            env->SetExternalGlobal(global, globalObj);
            break;
        }
        default:
            Js::Throw::InternalError();
        }
        ++counter;
    }
}

void WebAssemblyInstance::InitialGlobals(WebAssemblyModule * wasmModule, ScriptContext* ctx, WebAssemblyEnvironment* env)
{
    uint count = wasmModule->GetGlobalCount();
    for (uint i = 0; i < count; i++)
    {
        Wasm::WasmGlobal* global = wasmModule->GetGlobal(i);

        if (global->GetReferenceType() == Wasm::GlobalReferenceTypes::ImportedReference)
        {
            // the value should already be resolved
            continue;
        }

        Wasm::WasmConstLitNode cnst = wasmModule->EvaluateConstExpr(global->GetInitExpr(), env);
        if (global->IsExternal())
        {
            WebAssemblyGlobal* globalObj = WebAssemblyGlobal::Create(global->GetType(), global->IsMutable(), cnst, ctx);
            env->SetExternalGlobal(global, globalObj);
        }
        else
        {
            env->SetGlobalValue(global, cnst);
        }
    }
}

void WebAssemblyInstance::InitializeFunctionTable(WebAssemblyModule * wasmModule, ScriptContext* ctx, WebAssemblyEnvironment* env)
{
    WebAssemblyInstanceState* state = env->GetInstanceState();
    Assert(state != nullptr);

    const bool bulkMemory = Wasm::BulkMemory::IsEnabled();
    for (uint elementsIndex = 0; elementsIndex < wasmModule->GetElementSegCount(); ++elementsIndex)
    {
        Wasm::WasmElementSegment* eSeg = wasmModule->GetElementSeg(elementsIndex);
        if (eSeg->IsPassive())
        {
            continue;
        }
        if (eSeg->IsActive())
        {
            WebAssemblyTable* table = env->GetTable(eSeg->GetTableIndex());
            Assert(table != nullptr);
            const uint32 offset = env->GetElementSegmentOffset(elementsIndex);
            const uint32 numElems = eSeg->GetNumElements();
            if (bulkMemory && ((uint64)offset + (uint64)numElems > (uint64)table->GetCurrentLength()))
            {
                JavascriptError::ThrowWebAssemblyRuntimeError(ctx, WASMERR_TableIndexOutOfRange);
            }
            if (numElems > 0)
            {
                if (eSeg->IsExprs())
                {
                    for (uint segIndex = 0; segIndex < numElems; ++segIndex)
                    {
                        Var val = wasmModule->EvaluateRefConstExpr(eSeg->GetElementExpr(segIndex), env->GetStartPtr());
                        table->DirectSetValue(segIndex + offset, val);
                    }
                }
                else
                {
                    for (uint segIndex = 0; segIndex < numElems; ++segIndex)
                    {
                        uint funcIndex = eSeg->GetElement(segIndex);
                        Var funcObj = env->GetWasmFunction(funcIndex);
                        table->DirectSetValue(segIndex + offset, funcObj);
                    }
                }
            }
        }
        // Per WebAssembly bulk-memory spec, active and declarative element segments
        // are implicitly dropped during instantiation.
        state->DropElem(elementsIndex);
    }
}


void WebAssemblyInstance::ValidateTableAndMemory(WebAssemblyModule * wasmModule, ScriptContext* ctx, WebAssemblyEnvironment* env)
{
    const uint32 tableCount = wasmModule->GetTableCount();
    for (uint32 i = 0; i < tableCount; ++i)
    {
        const WebAssemblyModule::WasmTableDesc& desc = wasmModule->GetTableDesc(i);
        if (desc.isImported)
        {
            if (env->GetTable(i) == nullptr)
            {
                JavascriptError::ThrowWebAssemblyLinkError(ctx, WASMERR_NeedTableObject);
            }
        }
        else
        {
            WebAssemblyTable* table = wasmModule->CreateTable(i);
            env->SetTable(i, table);
        }
    }

    WebAssemblyMemory* mem = env->GetMemory(0);
    if (wasmModule->HasMemoryImport())
    {
        if (mem == nullptr)
        {
            JavascriptError::ThrowWebAssemblyLinkError(ctx, WASMERR_NeedMemoryObject);
        }
    }
    else
    {
        mem = wasmModule->CreateMemory();
        if (mem == nullptr)
        {
            JavascriptError::ThrowWebAssemblyLinkError(ctx, WASMERR_MemoryCreateFailed);
        }
        env->SetMemory(0, mem);
    }
    ArrayBufferBase * buffer = mem->GetBuffer();
    if (buffer->IsDetached())
    {
        JavascriptError::ThrowTypeError(wasmModule->GetScriptContext(), JSERR_DetachedTypedArray);
    }

    env->CalculateOffsets(mem);
}

} // namespace Js
#endif // ENABLE_WASM
