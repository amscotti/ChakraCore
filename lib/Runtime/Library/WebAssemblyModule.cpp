//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

#include "RuntimeLibraryPch.h"

#ifdef ENABLE_WASM

#include "../WasmReader/WasmReaderPch.h"
#include "../WasmReader/WasmLimits.h"
#include "Language/WebAssemblySource.h"

namespace Js
{
WebAssemblyModule::WebAssemblyModule(Js::ScriptContext* scriptContext, const byte* binaryBuffer, uint binaryBufferLength, DynamicType * type) :
    DynamicObject(type),
    m_hasMemory(false),
    m_memoryIsShared(false),
    m_hasDataCount(false),
    m_memImport(nullptr),
    m_tables(nullptr),
    m_importedTableCount(0),
    m_declaredFuncs(nullptr),
    m_importedFunctionCount(0),
    m_memoryInitSize(0),
    m_memoryMaxSize(0),
    m_indirectfuncs(nullptr),
    m_exports(nullptr),
    m_exportCount(0),
    m_datasegCount(0),
    m_dataCount(0),
    m_elementsegCount(0),
    m_elementsegs(nullptr),
    m_signatures(nullptr),
    m_signaturesCount(0),
    m_startFuncIndex(Js::Constants::UninitializedValue),
    m_binaryBuffer(binaryBuffer),
    m_binaryBufferLength(binaryBufferLength),
    m_customSections(nullptr),
    m_externalGlobalCount(0),
    m_globalsFinalized(false)
{
    m_alloc = HeapNew(ArenaAllocator, _u("WebAssemblyModule"), scriptContext->GetThreadContext()->GetPageAllocator(), Js::Throw::OutOfMemory);
    // the first elem is the number of Vars in front of I32; makes for a nicer offset computation
    memset(m_globalCounts, 0, sizeof(uint) * Wasm::WasmTypes::Limit);
    m_functionsInfo = RecyclerNew(scriptContext->GetRecycler(), WasmFunctionInfosList, scriptContext->GetRecycler());
    m_imports = Anew(m_alloc, WasmImportsList, m_alloc);
    m_tables = Anew(m_alloc, WasmTablesList, m_alloc);
    m_declaredFuncs = Anew(m_alloc, DeclaredFuncsSet, m_alloc);
    m_globals = Anew(m_alloc, WasmGlobalsList, m_alloc);
    m_reader = Anew(m_alloc, Wasm::WasmBinaryReader, m_alloc, this, binaryBuffer, binaryBufferLength);
}

/* static */
Var
WebAssemblyModule::NewInstance(RecyclableObject* function, CallInfo callInfo, ...)
{
    PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

    ARGUMENTS(args, callInfo);
    ScriptContext* scriptContext = function->GetScriptContext();

    AssertMsg(args.HasArg(), "Should always have implicit 'this'");

    Var newTarget = args.GetNewTarget();
    JavascriptOperators::GetAndAssertIsConstructorSuperCall(args);

    if (!(callInfo.Flags & CallFlags_New) || (newTarget && JavascriptOperators::IsUndefinedObject(newTarget)))
    {
        JavascriptError::ThrowTypeError(scriptContext, JSERR_ClassConstructorCannotBeCalledWithoutNew, _u("WebAssembly.Module"));
    }

    if (args.Info.Count < 2)
    {
        JavascriptError::ThrowTypeError(scriptContext, WASMERR_NeedBufferSource);
    }

    WebAssemblySource src(args[1], true, scriptContext);
    return CreateModule(scriptContext, &src);
}

Var
WebAssemblyModule::EntryExports(RecyclableObject* function, CallInfo callInfo, ...)
{
    PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

    ARGUMENTS(args, callInfo);
    AssertMsg(args.Info.Count > 0, "Should always have implicit 'this'");
    ScriptContext* scriptContext = function->GetScriptContext();

    Assert(!(callInfo.Flags & CallFlags_New));

    if (args.Info.Count < 2 || !VarIs<WebAssemblyModule>(args[1]))
    {
        JavascriptError::ThrowTypeError(scriptContext, WASMERR_NeedModule);
    }
    WebAssemblyModule * module = VarTo<WebAssemblyModule>(args[1]);

    Var exportArray = JavascriptOperators::NewJavascriptArrayNoArg(scriptContext);

    for (uint i = 0; i < module->GetExportCount(); ++i)
    {
        Wasm::WasmExport wasmExport = module->m_exports[i];
        Js::JavascriptString * kind = GetExternalKindString(scriptContext, wasmExport.kind);
        Js::JavascriptString * name = JavascriptString::NewCopySz(wasmExport.name, scriptContext);
        Var pair = JavascriptOperators::NewJavascriptObjectNoArg(scriptContext);
        JavascriptOperators::OP_SetProperty(pair, PropertyIds::kind, kind, scriptContext);
        JavascriptOperators::OP_SetProperty(pair, PropertyIds::name, name, scriptContext);
        JavascriptArray::Push(scriptContext, exportArray, pair);
    }
    return exportArray;
}

Var
WebAssemblyModule::EntryImports(RecyclableObject* function, CallInfo callInfo, ...)
{
    PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

    ARGUMENTS(args, callInfo);
    AssertMsg(args.Info.Count > 0, "Should always have implicit 'this'");
    ScriptContext* scriptContext = function->GetScriptContext();

    Assert(!(callInfo.Flags & CallFlags_New));

    if (args.Info.Count < 2 || !VarIs<WebAssemblyModule>(args[1]))
    {
        JavascriptError::ThrowTypeError(scriptContext, WASMERR_NeedModule);
    }

    WebAssemblyModule * module = VarTo<WebAssemblyModule>(args[1]);

    Var importArray = JavascriptOperators::NewJavascriptArrayNoArg(scriptContext);
    for (uint32 i = 0; i < module->GetImportCount(); ++i)
    {
        Wasm::WasmImport * import = module->GetImport(i);
        Js::JavascriptString * kind = GetExternalKindString(scriptContext, import->kind);
        Js::JavascriptString * moduleName = JavascriptString::NewCopySz(import->modName, scriptContext);
        Js::JavascriptString * name = JavascriptString::NewCopySz(import->importName, scriptContext);

        Var pair = JavascriptOperators::NewJavascriptObjectNoArg(scriptContext);
        JavascriptOperators::OP_SetProperty(pair, PropertyIds::kind, kind, scriptContext);
        JavascriptOperators::OP_SetProperty(pair, PropertyIds::module, moduleName, scriptContext);
        JavascriptOperators::OP_SetProperty(pair, PropertyIds::name, name, scriptContext);
        JavascriptArray::Push(scriptContext, importArray, pair);
    }

    return importArray;
}

Var WebAssemblyModule::EntryCustomSections(RecyclableObject* function, CallInfo callInfo, ...)
{
    PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

    ARGUMENTS(args, callInfo);
    AssertMsg(args.Info.Count > 0, "Should always have implicit 'this'");
    ScriptContext* scriptContext = function->GetScriptContext();

    Assert(!(callInfo.Flags & CallFlags_New));

    if (args.Info.Count < 2 || !VarIs<WebAssemblyModule>(args[1]))
    {
        JavascriptError::ThrowTypeError(scriptContext, WASMERR_NeedModule);
    }
    Var sectionNameVar = args.Info.Count > 2 ? args[2] : scriptContext->GetLibrary()->GetUndefined();

    WebAssemblyModule * module = VarTo<WebAssemblyModule>(args[1]);
    Var customSections = nullptr;
    // C++ compiler optimizations can optimize away the sectionName variable while still keeping a reference to the underlying
    // character buffer sectionNameBuf. The character buffer itself is managed by the recycler; however; we may move past the
    // start of the character buffer while doing the comparison in memcmp. If a GC happens during CreateArrayBuffer, the character
    // buffer can get collected as we don't have a reference to the start of the buffer on the stack anymore. To avoid this we need
    // to pin sectionName.
    ENTER_PINNED_SCOPE(JavascriptString, sectionName);
    sectionName = JavascriptConversion::ToString(sectionNameVar, scriptContext);

    const char16* sectionNameBuf = sectionName->GetString();
    charcount_t sectionNameLength = sectionName->GetLength();

    customSections = JavascriptOperators::NewJavascriptArrayNoArg(scriptContext);
    for (uint32 i = 0; i < module->GetCustomSectionCount(); ++i)
    {
        Wasm::CustomSection customSection = module->GetCustomSection(i);
        if (sectionNameLength == customSection.nameLength &&
            // can't use string compare because null-terminator is a valid character for custom section names
            memcmp(sectionNameBuf, customSection.name, sectionNameLength * sizeof(char16)) == 0)
        {
            const uint32 byteLength = customSection.payloadSize;
            ArrayBuffer* arrayBuffer = scriptContext->GetLibrary()->CreateArrayBuffer(byteLength);
            if (byteLength > 0)
            {
                js_memcpy_s(arrayBuffer->GetBuffer(), byteLength, customSection.payload, byteLength);
            }
            JavascriptArray::Push(scriptContext, customSections, arrayBuffer);
        }
    }
    LEAVE_PINNED_SCOPE();   // sectionName

    return customSections;
}

/* static */
WebAssemblyModule *
WebAssemblyModule::CreateModule(
    ScriptContext* scriptContext,
    WebAssemblySource* src)
{
    Assert(src);

    WebAssemblyModule * webAssemblyModule = nullptr;
    Wasm::WasmReaderInfo * readerInfo = nullptr;
    Js::FunctionBody * currentBody = nullptr;
    char16* exceptionMessage = nullptr;
    AutoFreeExceptionMessage autoCleanExceptionMessage;
    try
    {
        Wasm::WasmModuleGenerator bytecodeGen(scriptContext, src);

        webAssemblyModule = bytecodeGen.GenerateModule();

        for (uint i = 0; i < webAssemblyModule->GetWasmFunctionCount(); ++i)
        {
            currentBody = webAssemblyModule->GetWasmFunctionInfo(i)->GetBody();
            if (PHASE_ENABLED(WasmDeferredPhase, currentBody))
            {
                // Deferred compilation: the body is compiled at first call, but
                // its bytes must still be validated at construction so an
                // invalid body cannot construct a Module that only throws when
                // invoked. ValidateFunction uses an empty writer and does not
                // publish frame/register layout, so the later deferred compile
                // still owns that state (the earlier eager attempt failed
                // precisely because it committed the layout).
                readerInfo = currentBody->GetAsmJsFunctionInfo()->GetWasmReaderInfo();
                Wasm::WasmBytecodeGenerator::ValidateFunction(scriptContext, readerInfo);
                continue;
            }
            readerInfo = currentBody->GetAsmJsFunctionInfo()->GetWasmReaderInfo();

            Wasm::WasmBytecodeGenerator::GenerateFunctionBytecode(scriptContext, readerInfo);
        }
    }
    catch (Wasm::WasmCompilationException& ex)
    {
        // The stackwalker doesn't need to see the current stack
        // do not throw in the catch block to allow the stack to unwind before throwing.
        exceptionMessage = FormatExceptionMessage(&ex, &autoCleanExceptionMessage, webAssemblyModule, currentBody);
    }

    if (exceptionMessage)
    {
        JavascriptError::ThrowWebAssemblyCompileErrorVar(scriptContext, WASMERR_WasmCompileError, exceptionMessage);
    }

    return webAssemblyModule;
}

/* static */
bool
WebAssemblyModule::ValidateModule(
    ScriptContext* scriptContext,
    WebAssemblySource* src)
{
    Assert(src);
    AutoProfilingPhase wasmPhase(scriptContext, Js::WasmBytecodePhase);
    Unused(wasmPhase);

    try
    {
        Wasm::WasmModuleGenerator bytecodeGen(scriptContext, src);

        WebAssemblyModule * webAssemblyModule = bytecodeGen.GenerateModule();

        for (uint i = 0; i < webAssemblyModule->GetWasmFunctionCount(); ++i)
        {
            Js::FunctionBody * body = webAssemblyModule->GetWasmFunctionInfo(i)->GetBody();
            Wasm::WasmReaderInfo * readerInfo = body->GetAsmJsFunctionInfo()->GetWasmReaderInfo();

            Wasm::WasmBytecodeGenerator::ValidateFunction(scriptContext, readerInfo);
#if ENABLE_DEBUG_CONFIG_OPTIONS
            if (PHASE_ENABLED(WasmValidatePrejitPhase, body))
            {
                CONFIG_FLAG(MaxAsmJsInterpreterRunCount) = 0;
                WasmScriptFunction * funcObj = scriptContext->GetLibrary()->CreateWasmScriptFunction(body);
                FunctionEntryPointInfo * entrypointInfo = (FunctionEntryPointInfo*)funcObj->GetEntryPointInfo();
                entrypointInfo->SetIsAsmJSFunction(true);
                GenerateFunction(scriptContext->GetNativeCodeGenerator(), body, funcObj);
            }
#endif
        }
    }
    catch (Wasm::WasmCompilationException& ex)
    {
        char16* originalMessage = ex.ReleaseErrorMessage();
        if (PHASE_TRACE1(Js::WasmBytecodePhase) || PHASE_TRACE1(Js::WasmReaderPhase))
        {
            Output::Print(_u("WebAssembly.validate Error: %s\n"), originalMessage);
        }
        SysFreeString(originalMessage);

        return false;
    }

    return true;
}

uint32
WebAssemblyModule::GetMaxFunctionIndex() const
{
    return GetWasmFunctionCount();
}

Wasm::FunctionIndexTypes::Type
WebAssemblyModule::GetFunctionIndexType(uint32 funcIndex) const
{
    if (funcIndex >= GetMaxFunctionIndex())
    {
        return Wasm::FunctionIndexTypes::Invalid;
    }
    if (funcIndex < GetImportedFunctionCount())
    {
        return Wasm::FunctionIndexTypes::ImportThunk;
    }
    return Wasm::FunctionIndexTypes::Function;
}

void
WebAssemblyModule::InitializeMemory(_In_ Wasm::MemorySectionLimits* memoryLimits)
{
    if (!memoryLimits)
    {
        Assert(UNREACHED);
        throw Wasm::WasmCompilationException(_u("Internal Error"));
    }
    if (m_hasMemory)
    {
        throw Wasm::WasmCompilationException(_u("Memory already allocated"));
    }

    uint32 minPage = memoryLimits->initial;
    uint32 maxPage = memoryLimits->maximum;

    if (maxPage < minPage)
    {
        throw Wasm::WasmCompilationException(_u("Memory: MaxPage (%u) must be greater than MinPage (%u)"), maxPage, minPage);
    }
    auto minPageTooBig = [minPage] {
        throw Wasm::WasmCompilationException(_u("Memory: Unable to allocate minimum pages (%u)"), minPage);
    };
    uint32 minBytes = UInt32Math::Mul<WebAssembly::PageSize>(minPage, minPageTooBig);
    if (minBytes > ArrayBuffer::MaxArrayBufferLength)
    {
        minPageTooBig();
    }

    m_memoryIsShared = Wasm::Threads::IsEnabled() && memoryLimits->IsShared();
    m_hasMemory = true;
    m_memoryInitSize = minPage;
    m_memoryMaxSize = maxPage;
}

WebAssemblyMemory *
WebAssemblyModule::CreateMemory() const
{
    return WebAssemblyMemory::CreateMemoryObject(
        m_memoryInitSize,
        m_memoryMaxSize,
        m_memoryIsShared,
        GetScriptContext()
    );
}

Wasm::WasmSignature *
WebAssemblyModule::GetSignatures() const
{
    return m_signatures;
}

bool
WebAssemblyModule::IsSignatureIndexValid(uint32 index) const
{
    return index < GetSignatureCount();
}

Wasm::WasmSignature *
WebAssemblyModule::GetSignature(uint32 index) const
{
    if (!IsSignatureIndexValid(index))
    {
        throw Wasm::WasmCompilationException(_u("Invalid signature index %u"), index);
    }

    return &m_signatures[index];
}

uint32
WebAssemblyModule::GetSignatureCount() const
{
    return m_signaturesCount;
}

uint32
WebAssemblyModule::GetEquivalentSignatureId(uint32 sigId) const
{
    if (m_equivalentSignatureMap && sigId < GetSignatureCount())
    {
        return m_equivalentSignatureMap[sigId];
    }
    Assert(UNREACHED);
    return sigId;
}

void
WebAssemblyModule::AddTable(Wasm::WasmTypes::WasmType elementType, _In_ Wasm::TableSectionLimits* tableLimits, bool isImported)
{
    if (!tableLimits)
    {
        Assert(UNREACHED);
        throw Wasm::WasmCompilationException(_u("Internal Error"));
    }
    if (!Wasm::ReferenceTypes::IsEnabled() && GetTableCount() >= 1)
    {
        throw Wasm::WasmCompilationException(_u("Table already allocated"));
    }
    if (GetTableCount() >= Wasm::Limits::GetMaxTables())
    {
        throw Wasm::WasmCompilationException(_u("Too many tables"));
    }

    const bool hasMax = tableLimits->HasMaximum();
    uint32 minEntries = tableLimits->initial;
    uint32 maxEntries = hasMax ? tableLimits->maximum : UINT32_MAX;
    if (hasMax && maxEntries < minEntries)
    {
        throw Wasm::WasmCompilationException(_u("Table: max entries (%u) is less than min entries (%u)"), maxEntries, minEntries);
    }
    WasmTableDesc desc = { elementType, minEntries, maxEntries, hasMax, isImported };
    m_tables->Add(desc);
    if (isImported)
    {
        ++m_importedTableCount;
    }
}

uint32
WebAssemblyModule::GetTableCount() const
{
    return m_tables ? (uint32)m_tables->Count() : 0;
}

const WebAssemblyModule::WasmTableDesc&
WebAssemblyModule::GetTableDesc(uint32 index) const
{
    if (index >= GetTableCount())
    {
        throw Wasm::WasmCompilationException(_u("Invalid table index %u"), index);
    }
    return m_tables->Item(index);
}

WebAssemblyTable *
WebAssemblyModule::CreateTable(uint32 index) const
{
    const WasmTableDesc& desc = GetTableDesc(index);
    return WebAssemblyTable::Create(desc.initial, desc.maximum, desc.hasMaximum, GetScriptContext(), desc.elementType, nullptr);
}

void
WebAssemblyModule::MarkFuncDeclared(uint32 funcIndex)
{
    m_declaredFuncs->AddNew(funcIndex);
}

bool
WebAssemblyModule::IsFuncDeclared(uint32 funcIndex) const
{
    return m_declaredFuncs->Contains(funcIndex);
}

uint32
WebAssemblyModule::GetWasmFunctionCount() const
{
    return (uint32)m_functionsInfo->Count();
}

Wasm::WasmFunctionInfo*
WebAssemblyModule::AddWasmFunctionInfo(Wasm::WasmSignature* sig)
{
    uint32 functionId = GetWasmFunctionCount();
    // must be recycler memory, since it holds reference to the function body
    Wasm::WasmFunctionInfo* funcInfo = RecyclerNew(GetRecycler(), Wasm::WasmFunctionInfo, m_alloc, sig, functionId);
    m_functionsInfo->Add(funcInfo);
    return funcInfo;
}

Wasm::WasmFunctionInfo*
WebAssemblyModule::GetWasmFunctionInfo(uint index) const
{
    if (index >= GetWasmFunctionCount())
    {
        throw Wasm::WasmCompilationException(_u("Invalid function index %u"), index);
    }

    return m_functionsInfo->Item(index);
}

void
WebAssemblyModule::SwapWasmFunctionInfo(uint i1, uint i2)
{
    Wasm::WasmFunctionInfo* f1 = GetWasmFunctionInfo(i1);
    Wasm::WasmFunctionInfo* f2 = GetWasmFunctionInfo(i2);
    m_functionsInfo->SetItem(i1, f2);
    m_functionsInfo->SetItem(i2, f1);
}

#if ENABLE_DEBUG_CONFIG_OPTIONS
void
WebAssemblyModule::AttachCustomInOutTracingReader(Wasm::WasmFunctionInfo* func, uint callIndex)
{
    Wasm::WasmFunctionInfo* calledFunc = GetWasmFunctionInfo(callIndex);
    Wasm::WasmSignature* signature = calledFunc->GetSignature();
    if (!calledFunc->GetSignature()->IsEquivalent(signature))
    {
        throw Wasm::WasmCompilationException(_u("InOut tracing reader signature mismatch"));
    }
    // Create the custom reader to generate the import thunk
    Wasm::WasmCustomReader* customReader = Anew(m_alloc, Wasm::WasmCustomReader, m_alloc);
    // Print the function name we are calling
    {
        Wasm::WasmNode nameNode;
        nameNode.op = Wasm::wbI32Const;
        nameNode.cnst.i32 = callIndex;
        customReader->AddNode(nameNode);
        nameNode.op = Wasm::wbPrintFuncName;
        customReader->AddNode(nameNode);
    }

    for (Js::ArgSlot iParam = 0; iParam < signature->GetParamCount(); iParam++)
    {
        Wasm::WasmNode node;
        node.op = Wasm::wbGetLocal;
        node.var.num = iParam;
        customReader->AddNode(node);

        Wasm::Local param = signature->GetParam(iParam);
        switch (param)
        {
        case Wasm::Local::I32: node.op = Wasm::wbPrintI32; break;
        case Wasm::Local::I64: node.op = Wasm::wbPrintI64; break;
        case Wasm::Local::F32: node.op = Wasm::wbPrintF32; break;
        case Wasm::Local::F64: node.op = Wasm::wbPrintF64; break;
#ifdef ENABLE_WASM_SIMD
        // todo:: Add support to print v128 argument values
        case Wasm::WasmTypes::V128: continue;
#endif
        case Wasm::WasmTypes::FuncRef:
        case Wasm::WasmTypes::ExternRef:
            continue;
        default:
            Wasm::WasmTypes::CompileAssertCasesNoFailFast<Wasm::WasmTypes::I32, Wasm::WasmTypes::I64, Wasm::WasmTypes::F32, Wasm::WasmTypes::F64, WASM_V128_CHECK_TYPE, Wasm::WasmTypes::FuncRef, Wasm::WasmTypes::ExternRef>();
            throw Wasm::WasmCompilationException(_u("Unknown param type"));
        }
        customReader->AddNode(node);

        if (iParam < signature->GetParamCount() - 1)
        {
            node.op = Wasm::wbPrintArgSeparator;
            customReader->AddNode(node);
        }
    }

    Wasm::WasmNode beginNode;
    beginNode.op = Wasm::wbPrintBeginCall;
    customReader->AddNode(beginNode);

    Wasm::WasmNode callNode;
    callNode.op = Wasm::wbCall;
    callNode.call.num = callIndex;
    callNode.call.funcType = Wasm::FunctionIndexTypes::Function;
    customReader->AddNode(callNode);

    // todo:: support multi return
    Wasm::WasmTypes::WasmType returnType = signature->GetResultCount() > 0 ? signature->GetResult(0) : Wasm::WasmTypes::Void;
    Wasm::WasmNode endNode;
    endNode.op = Wasm::wbI32Const;
    endNode.cnst.i32 = returnType;
    customReader->AddNode(endNode);
    endNode.op = Wasm::wbPrintEndCall;
    customReader->AddNode(endNode);

    if (returnType != Wasm::WasmTypes::Void)
    {
        Wasm::WasmNode node;
        switch (returnType)
        {
        case Wasm::WasmTypes::I32: node.op = Wasm::wbPrintI32; break;
        case Wasm::WasmTypes::I64: node.op = Wasm::wbPrintI64; break;
        case Wasm::WasmTypes::F32: node.op = Wasm::wbPrintF32; break;
        case Wasm::WasmTypes::F64: node.op = Wasm::wbPrintF64; break;
#ifdef ENABLE_WASM_SIMD
        // todo:: Add support to print v128 return values
        case Wasm::WasmTypes::V128: goto SkipReturnPrint;
#endif
        case Wasm::WasmTypes::FuncRef:
        case Wasm::WasmTypes::ExternRef:
            goto SkipReturnPrint;
        default:
            Wasm::WasmTypes::CompileAssertCasesNoFailFast<Wasm::WasmTypes::I32, Wasm::WasmTypes::I64, Wasm::WasmTypes::F32, Wasm::WasmTypes::F64, WASM_V128_CHECK_TYPE, Wasm::WasmTypes::FuncRef, Wasm::WasmTypes::ExternRef>();
            throw Wasm::WasmCompilationException(_u("Unknown return type"));
        }
        customReader->AddNode(node);
    }
SkipReturnPrint:
    endNode.op = Wasm::wbPrintNewLine;
    customReader->AddNode(endNode);

    func->SetCustomReader(customReader);
}
#endif

void
WebAssemblyModule::AllocateFunctionExports(uint32 entries)
{
    m_exports = AnewArrayZ(m_alloc, Wasm::WasmExport, entries);
    m_exportCount = entries;
}

void
WebAssemblyModule::SetExport(uint32 iExport, uint32 funcIndex, const char16* exportName, uint32 nameLength, Wasm::ExternalKinds kind)
{
    m_exports[iExport].index = funcIndex;
    m_exports[iExport].nameLength = nameLength;
    m_exports[iExport].name = exportName;
    m_exports[iExport].kind = kind;
}

Wasm::WasmExport*
WebAssemblyModule::GetExport(uint32 iExport) const
{
    if (iExport >= m_exportCount)
    {
        return nullptr;
    }
    return &m_exports[iExport];
}

uint32
WebAssemblyModule::GetImportCount() const
{
    return (uint32)m_imports->Count();
}

void
WebAssemblyModule::AddFunctionImport(uint32 sigId, const char16* modName, uint32 modNameLen, const char16* fnName, uint32 fnNameLen)
{
    if (sigId >= GetSignatureCount())
    {
        throw Wasm::WasmCompilationException(_u("Function signature %u is out of bound"), sigId);
    }
    Wasm::WasmSignature* signature = GetSignature(sigId);
    // Multi-value function imports unpack returned JS iterables at runtime via
    // ImportThunk + UnpackMultiRet (W2.3a).

    // Store the information about the import
    Wasm::WasmImport* importInfo = Anew(m_alloc, Wasm::WasmImport);
    importInfo->kind = Wasm::ExternalKinds::Function;
    importInfo->modNameLen = modNameLen;
    importInfo->modName = modName;
    importInfo->importNameLen = fnNameLen;
    importInfo->importName = fnName;
    m_imports->Add(importInfo);

    Wasm::WasmFunctionInfo* funcInfo = AddWasmFunctionInfo(signature);
    // Create the custom reader to generate the import thunk
    Wasm::WasmCustomReader* customReader = Anew(m_alloc, Wasm::WasmCustomReader, m_alloc);
    for (uint32 iParam = 0; iParam < (uint32)signature->GetParamCount(); iParam++)
    {
        Wasm::WasmNode node;
        node.op = Wasm::wbGetLocal;
        node.var.num = iParam;
        customReader->AddNode(node);
    }
    Wasm::WasmNode callNode;
    callNode.op = Wasm::wbCall;
    callNode.call.num = m_importedFunctionCount++;
    callNode.call.funcType = Wasm::FunctionIndexTypes::Import;
    customReader->AddNode(callNode);
    funcInfo->SetCustomReader(customReader);
#if DBG_DUMP
    funcInfo->importedFunctionReference = importInfo;
#endif

    // 32 to account for hardcoded part of the name + max uint in decimal representation
    uint32 bufferLength = 32;
    if (!UInt32Math::Add(modNameLen, bufferLength, &bufferLength) &&
        !UInt32Math::Add(fnNameLen, bufferLength, &bufferLength))
    {
        char16 * autoName = RecyclerNewArrayLeafZ(GetScriptContext()->GetRecycler(), char16, bufferLength);
        uint32 nameLength = swprintf_s(autoName, bufferLength, _u("%s.%s.Thunk[%u]"), modName, fnName, funcInfo->GetNumber());
        if (nameLength != (uint32)-1)
        {
            funcInfo->SetName(autoName, nameLength);
        }
        else
        {
            AssertMsg(UNREACHED, "Failed to generate import' thunk name");
        }
    }
}

Wasm::WasmImport*
WebAssemblyModule::GetImport(uint32 i) const
{
    if (i >= GetImportCount())
    {
        throw Wasm::WasmCompilationException(_u("Import index out of range"));
    }
    return m_imports->Item(i);
}

void
WebAssemblyModule::AddGlobalImport(const char16* modName, uint32 modNameLen, const char16* importName, uint32 importNameLen)
{
    Wasm::WasmImport* wi = Anew(m_alloc, Wasm::WasmImport);
    wi->kind = Wasm::ExternalKinds::Global;
    wi->importName = importName;
    wi->importNameLen = importNameLen;
    wi->modName = modName;
    wi->modNameLen = modNameLen;
    m_imports->Add(wi);
}

void
WebAssemblyModule::AddMemoryImport(const char16* modName, uint32 modNameLen, const char16* importName, uint32 importNameLen)
{
    Wasm::WasmImport* wi = Anew(m_alloc, Wasm::WasmImport);
    wi->kind = Wasm::ExternalKinds::Memory;
    wi->importName = importName;
    wi->importNameLen = importNameLen;
    wi->modName = modName;
    wi->modNameLen = modNameLen;
    m_imports->Add(wi);
    m_memImport = wi;
}

void
WebAssemblyModule::AddTableImport(const char16* modName, uint32 modNameLen, const char16* importName, uint32 importNameLen)
{
    Wasm::WasmImport* wi = Anew(m_alloc, Wasm::WasmImport);
    wi->kind = Wasm::ExternalKinds::Table;
    wi->importName = importName;
    wi->importNameLen = importNameLen;
    wi->modName = modName;
    wi->modNameLen = modNameLen;
    m_imports->Add(wi);
}

Wasm::WasmConstLitNode
WebAssemblyModule::EvaluateConstExpr(const Wasm::WasmConstExpr& expr, const WebAssemblyEnvironment* env) const
{
    AssertOrFailFast(expr.IsValid());

    struct ScopedEvalStack
    {
        enum : uint32 { InlineCap = 32 };
        Wasm::WasmConstLitNode inlineBuf[InlineCap];
        Wasm::WasmConstLitNode* data;
        uint32 count;
        uint32 cap;
        ScopedEvalStack() : data(inlineBuf), count(0), cap(InlineCap) {}
        ~ScopedEvalStack()
        {
            if (data != inlineBuf)
            {
                HeapDeleteArray(cap, data);
            }
        }
        void Push(const Wasm::WasmConstLitNode& val)
        {
            if (count == cap)
            {
                uint32 newCap = UInt32Math::Mul(cap, 2u);
                Wasm::WasmConstLitNode* next = HeapNewArray(Wasm::WasmConstLitNode, newCap);
                memcpy(next, data, count * sizeof(Wasm::WasmConstLitNode));
                if (data != inlineBuf)
                {
                    HeapDeleteArray(cap, data);
                }
                data = next;
                cap = newCap;
            }
            data[count++] = val;
        }
        Wasm::WasmConstLitNode Pop()
        {
            AssertOrFailFast(count > 0);
            return data[--count];
        }
    };

    ScopedEvalStack stack;
    for (uint32 i = 0; i < expr.count; ++i)
    {
        const Wasm::WasmConstExprInstr& inst = expr.instrs[i];
        Wasm::WasmConstLitNode res = {};
        switch (inst.op)
        {
        case Wasm::wbI32Const:
        case Wasm::wbI64Const:
        case Wasm::wbF32Const:
        case Wasm::wbF64Const:
#ifdef ENABLE_WASM_SIMD
        case Wasm::wbV128Const:
#endif
            res = inst.cnst;
            break;
        case Wasm::wbGetGlobal:
        {
            Wasm::WasmGlobal* global = GetGlobal(inst.globalIndex);
            AssertOrFailFast(global->GetReferenceType() == Wasm::GlobalReferenceTypes::ImportedReference);
            res = env->GetGlobalValue(global);
            break;
        }
        case Wasm::wbRefNull:
        {
            res.ref = nullptr;
            break;
        }
        case Wasm::wbRefFunc:
        {
            res.ref = env->GetWasmFunction(inst.funcIndex);
            break;
        }
        case Wasm::wbI32Add:
        {
            Wasm::WasmConstLitNode rhs = stack.Pop();
            Wasm::WasmConstLitNode lhs = stack.Pop();
            res.i32 = (int32)((uint32)lhs.i32 + (uint32)rhs.i32);
            break;
        }
        case Wasm::wbI32Sub:
        {
            Wasm::WasmConstLitNode rhs = stack.Pop();
            Wasm::WasmConstLitNode lhs = stack.Pop();
            res.i32 = (int32)((uint32)lhs.i32 - (uint32)rhs.i32);
            break;
        }
        case Wasm::wbI32Mul:
        {
            Wasm::WasmConstLitNode rhs = stack.Pop();
            Wasm::WasmConstLitNode lhs = stack.Pop();
            res.i32 = (int32)((uint32)lhs.i32 * (uint32)rhs.i32);
            break;
        }
        case Wasm::wbI64Add:
        {
            Wasm::WasmConstLitNode rhs = stack.Pop();
            Wasm::WasmConstLitNode lhs = stack.Pop();
            res.i64 = (int64)((uint64)lhs.i64 + (uint64)rhs.i64);
            break;
        }
        case Wasm::wbI64Sub:
        {
            Wasm::WasmConstLitNode rhs = stack.Pop();
            Wasm::WasmConstLitNode lhs = stack.Pop();
            res.i64 = (int64)((uint64)lhs.i64 - (uint64)rhs.i64);
            break;
        }
        case Wasm::wbI64Mul:
        {
            Wasm::WasmConstLitNode rhs = stack.Pop();
            Wasm::WasmConstLitNode lhs = stack.Pop();
            res.i64 = (int64)((uint64)lhs.i64 * (uint64)rhs.i64);
            break;
        }
        default:
            AssertOrFailFastMsg(UNREACHED, "Unexpected opcode in validated WasmConstExpr");
        }
        stack.Push(res);
    }

    AssertOrFailFast(stack.count == 1);
    return stack.data[0];
}

Js::Var
WebAssemblyModule::EvaluateRefConstExpr(const Wasm::WasmConstExpr& expr, const Field(Js::Var)* envStart) const
{
    AssertOrFailFast(expr.IsValid() && expr.count == 1 && Wasm::WasmTypes::IsRefType(expr.resultType));
    const Wasm::WasmConstExprInstr& inst = expr.instrs[0];
    switch (inst.op)
    {
    case Wasm::wbRefNull:
        return nullptr;
    case Wasm::wbRefFunc:
        return envStart[GetFuncOffset() + inst.funcIndex];
    case Wasm::wbGetGlobal:
    {
        Wasm::WasmGlobal* global = GetGlobal(inst.globalIndex);
        AssertOrFailFast(global->GetReferenceType() == Wasm::GlobalReferenceTypes::ImportedReference && global->IsExternal());
        WebAssemblyGlobal* globalObj = VarTo<WebAssemblyGlobal>(envStart[GetExternalGlobalEnvSlot(global)]);
        return globalObj->GetRefValue();
    }
    default:
        AssertOrFailFastMsg(UNREACHED, "Unexpected opcode in ref WasmConstExpr");
    }
}

uint
WebAssemblyModule::GetOffsetFromInit(const Wasm::WasmConstExpr& initExpr, const WebAssemblyEnvironment* env) const
{
    try
    {
        ValidateInitExportForOffset(initExpr);
    }
    catch (Wasm::WasmCompilationException&)
    {
        // Should have been checked at compile time
        Assert(UNREACHED);
        throw;
    }

    return (uint32)EvaluateConstExpr(initExpr, env).i32;
}

void
WebAssemblyModule::ValidateInitExportForOffset(const Wasm::WasmConstExpr& initExpr) const
{
    if (!initExpr.IsValid() || initExpr.resultType != Wasm::WasmTypes::I32)
    {
        throw Wasm::WasmCompilationException(_u("Invalid init_expr for offset"));
    }
}

void
WebAssemblyModule::AddGlobal(Wasm::GlobalReferenceTypes::Type refType, Wasm::WasmTypes::WasmType type, bool isMutable, const Wasm::WasmConstExpr& init)
{
    Assert(!m_globalsFinalized);
    Wasm::WasmGlobal* global = Anew(m_alloc, Wasm::WasmGlobal, refType, 0, type, isMutable, init);
    if (refType == Wasm::GlobalReferenceTypes::ImportedReference)
    {
        global->SetExternal(true);
    }
    m_globals->Add(global);
}

void
WebAssemblyModule::FinalizeGlobalsLayout()
{
    Assert(!m_globalsFinalized);
    m_externalGlobalCount = 0;
    memset(m_globalCounts, 0, sizeof(uint) * Wasm::WasmTypes::Limit);
    uint32 count = GetGlobalCount();
    for (uint32 i = 0; i < count; ++i)
    {
        Wasm::WasmGlobal* global = m_globals->Item(i);
        if (global->IsExternal())
        {
            global->SetOffset(m_externalGlobalCount++);
        }
        else
        {
            global->SetOffset(m_globalCounts[global->GetType()]++);
        }
    }
    m_globalsFinalized = true;
}

uint
WebAssemblyModule::GetExternalGlobalEnvSlot(Wasm::WasmGlobal* global) const
{
    Assert(m_globalsFinalized);
    AssertOrFailFast(global && global->IsExternal());
    return UInt32Math::Add(GetExternalGlobalOffset(), global->GetOffset());
}

uint32
WebAssemblyModule::GetGlobalCount() const
{
    return (uint32)m_globals->Count();
}

Wasm::WasmGlobal*
WebAssemblyModule::GetGlobal(uint32 index) const
{
    if (index >= GetGlobalCount())
    {
        throw Wasm::WasmCompilationException(_u("Global index out of bounds %u"), index);
    }
    return m_globals->Item(index);
}

void
WebAssemblyModule::AllocateDataSegs(uint32 count)
{
    Assert(count != 0);
    m_datasegCount = count;
    m_datasegs = AnewArray(m_alloc, Wasm::WasmDataSegment*, count);
}

void
WebAssemblyModule::SetDataSeg(Wasm::WasmDataSegment* seg, uint32 index)
{
    Assert(index < m_datasegCount);
    m_datasegs[index] = seg;
}

Wasm::WasmDataSegment*
WebAssemblyModule::GetDataSeg(uint32 index) const
{
    if (index >= m_datasegCount)
    {
        return nullptr;
    }
    return m_datasegs[index];
}

void
WebAssemblyModule::AllocateElementSegs(uint32 count)
{
    Assert(count != 0);
    m_elementsegCount = count;
    m_elementsegs = AnewArrayZ(m_alloc, Wasm::WasmElementSegment*, count);
}

void
WebAssemblyModule::SetElementSeg(Wasm::WasmElementSegment* seg, uint32 index)
{
    Assert(index < m_elementsegCount);
    m_elementsegs[index] = seg;
}

Wasm::WasmElementSegment*
WebAssemblyModule::GetElementSeg(uint32 index) const
{
    if (index >= m_elementsegCount)
    {
        throw Wasm::WasmCompilationException(_u("Invalid index for Element segment"));
    }
    return m_elementsegs[index];
}

void
WebAssemblyModule::SetStartFunction(uint32 i)
{
    if (i >= GetWasmFunctionCount())
    {
        throw Wasm::WasmCompilationException(_u("Invalid start function index %u"), i);
    }
    m_startFuncIndex = i;
}

uint32
WebAssemblyModule::GetStartFunction() const
{
    return m_startFuncIndex;
}

void
WebAssemblyModule::SetSignatureCount(uint32 count)
{
    Assert(m_signaturesCount == 0 && m_signatures == nullptr);
    m_signaturesCount = count;
    m_signatures = RecyclerNewArrayZ(GetRecycler(), Wasm::WasmSignature, count);
}

uint32
WebAssemblyModule::GetModuleEnvironmentSize() const
{
    return UInt32Math::Add(GetGlobalOffset(), WAsmJs::ConvertOffset<byte, Js::Var>(GetGlobalsByteSize()));
}

char16* WebAssemblyModule::FormatExceptionMessage(Wasm::WasmCompilationException* ex, AutoFreeExceptionMessage* autoFree, WebAssemblyModule* wasmModule, FunctionBody* body)
{
    char16* originalExceptionMessage = ex->GetTempErrorMessageRef();
    if (!wasmModule || !body)
    {
        size_t len = wcslen(originalExceptionMessage) + 1;
        char16* buf = HeapNewArray(char16, len);
        autoFree->Set(buf, len);
        js_memcpy_s(buf, len * sizeof(char16), originalExceptionMessage, len * sizeof(char16));
        return buf;
    }

    Wasm::BinaryLocation location = wasmModule->GetReader()->GetCurrentLocation();

    const char16* format = _u("function %s at offset %u/%u (0x%x/0x%x): %s");
    const char16* funcName = body->GetDisplayName();
    char16* buf = HeapNewArray(char16, 2048);
    autoFree->Set(buf, 2048);

    _snwprintf_s(buf, 2048, _TRUNCATE, format,
        funcName,
        location.offset, location.size,
        location.offset, location.size,
        originalExceptionMessage);
    return buf;
}

void
WebAssemblyModule::Finalize(bool isShutdown)
{
    if (m_alloc)
    {
        HeapDelete(m_alloc);
        m_alloc = nullptr;
    }
}

void
WebAssemblyModule::Dispose(bool isShutdown)
{
    Assert(!m_alloc);
}

void
WebAssemblyModule::Mark(Recycler * recycler)
{
}

uint
WebAssemblyModule::GetOffsetForGlobal(Wasm::WasmGlobal* global) const
{
    Assert(m_globalsFinalized);
    AssertOrFailFast(global && !global->IsExternal());
    Wasm::WasmTypes::WasmType type = global->GetType();
    if (!Wasm::WasmTypes::IsLocalType(type))
    {
        throw Wasm::WasmCompilationException(_u("Invalid Global type"));
    }

    uint32 offset = WAsmJs::ConvertOffset<Js::Var, byte>(GetGlobalOffset());

    for (uint i = 1; i < (uint)type; i++)
    {
        offset = AddGlobalByteSizeToOffset((Wasm::WasmTypes::WasmType)i, offset);
    }

    uint32 typeSize = Wasm::WasmTypes::GetTypeByteSize(type);
    offset = ::Math::AlignOverflowCheck(offset, typeSize);
    uint32 sizeUsed = WAsmJs::ConvertOffset<byte>(global->GetOffset(), typeSize);
    offset = UInt32Math::Add(offset, sizeUsed);
    return WAsmJs::ConvertOffset(offset, sizeof(byte), typeSize);
}

uint
WebAssemblyModule::AddGlobalByteSizeToOffset(Wasm::WasmTypes::WasmType type, uint32 offset) const
{
    if (!Wasm::WasmTypes::IsLocalType(type) || m_globalCounts[type] == 0)
    {
        return offset;
    }
    uint32 typeSize = Wasm::WasmTypes::GetTypeByteSize(type);
    offset = ::Math::AlignOverflowCheck(offset, typeSize);
    uint32 sizeUsed = WAsmJs::ConvertOffset<byte>(m_globalCounts[type], typeSize);
    return UInt32Math::Add(offset, sizeUsed);
}


JavascriptString *
WebAssemblyModule::GetExternalKindString(ScriptContext * scriptContext, Wasm::ExternalKinds kind)
{
    switch (kind)
    {
    case Wasm::ExternalKinds::Function:
        return scriptContext->GetLibrary()->CreateStringFromCppLiteral(_u("function"));
    case Wasm::ExternalKinds::Table:
        return scriptContext->GetLibrary()->CreateStringFromCppLiteral(_u("table"));
    case Wasm::ExternalKinds::Memory:
        return scriptContext->GetLibrary()->CreateStringFromCppLiteral(_u("memory"));
    case Wasm::ExternalKinds::Global:
        return scriptContext->GetLibrary()->CreateStringFromCppLiteral(_u("global"));
    default:
        Assume(UNREACHED);
    }
    return nullptr;
}

uint
WebAssemblyModule::GetGlobalsByteSize() const
{
    uint32 baseOffset = WAsmJs::ConvertOffset<Js::Var, byte>(GetGlobalOffset());
    uint32 offset = baseOffset;
    for (Wasm::WasmTypes::WasmType type = (Wasm::WasmTypes::WasmType)(Wasm::WasmTypes::Void + 1); type < Wasm::WasmTypes::Limit; type = (Wasm::WasmTypes::WasmType)(type + 1))
    {
        offset = AddGlobalByteSizeToOffset(type, offset);
    }
    return offset - baseOffset;
}

void
WebAssemblyModule::AddCustomSection(Wasm::CustomSection customSection)
{
    if (!m_customSections)
    {
        m_customSections = Anew(m_alloc, CustomSectionsList, m_alloc);
    }
    m_customSections->Add(customSection);
}

uint32
WebAssemblyModule::GetCustomSectionCount() const
{
    return m_customSections ? (uint32)m_customSections->Count() : 0;
}

Wasm::CustomSection
WebAssemblyModule::GetCustomSection(uint32 index) const
{
    if (index >= GetCustomSectionCount())
    {
        throw Wasm::WasmCompilationException(_u("Custom section index out of bounds %u"), index);
    }
    return m_customSections->Item(index);
}

} // namespace Js

#endif
