//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft Corporation and contributors. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
// Portions of this file are copyright 2014 Mozilla Foundation, available under the Apache 2.0 license.
//-------------------------------------------------------------------------------------------------------

//-------------------------------------------------------------------------------------------------------
// Copyright 2014 Mozilla Foundation
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
// http ://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//-------------------------------------------------------------------------------------------------------

#include "RuntimeLanguagePch.h"
#if defined(_M_ARM64) || defined(_M_AMD64)
#include "Language/InterpreterStackFrame.h"
#endif

#ifdef ENABLE_ASMJS
namespace Js
{

    bool ParserWrapper::ParseVarOrConstStatement( AsmJSParser &parser, ParseNode **var )
    {
        Assert( parser );
        *var = nullptr;
        ParseNode *body = parser->AsParseNodeFnc()->pnodeBody;
        if( body )
        {
            ParseNode* lhs = GetBinaryLeft( body );
            ParseNode* rhs = GetBinaryRight( body );
            if( rhs && rhs->nop == knopList )
            {
                if (lhs->nop != knopStr)
                {
                    return false;
                }
                *var = rhs;
                return true;
            }
        }
        return false;
    }

    bool ParserWrapper::IsDefinition( ParseNode *arg )
    {
        //TODO, eliminate duplicates
        return true;
    }



    ParseNode* ParserWrapper::NextInList( ParseNode *node )
    {
        Assert( node->nop == knopList );
        return node->AsParseNodeBin()->pnode2;
    }

    ParseNode* ParserWrapper::NextVar( ParseNode *node )
    {
        return node->AsParseNodeVar()->pnodeNext;
    }

    ParseNode* ParserWrapper::FunctionArgsList( ParseNode *node, ArgSlot &numformals )
    {
        Assert( node->nop == knopFncDecl );
        ParseNodeFnc * func = node->AsParseNodeFnc();
        ParseNode* first = func->pnodeParams;
        // throws OOM on uint16 overflow
        for( ParseNode* pnode = first; pnode; pnode = pnode->AsParseNodeVar()->pnodeNext, ArgSlotMath::Inc(numformals));
        return first;
    }

    PropertyName ParserWrapper::VariableName( ParseNode *node )
    {
        return node->name();
    }

    PropertyName ParserWrapper::FunctionName( ParseNode *node )
    {
        if( node->nop == knopFncDecl )
        {
            ParseNodeFnc * function = node->AsParseNodeFnc();
            if(function->pnodeName)
            {
                Assert(function->pnodeName->nop == knopVarDecl);
                return function->pnodeName->pid;
            }
        }
        return nullptr;
    }

    ParseNode * ParserWrapper::GetVarDeclList( ParseNode * pnode )
    {
        ParseNode* varNode = pnode;
        while (varNode->nop == knopList)
        {
            ParseNode * var = GetBinaryLeft(varNode);
            if (var->nop == knopVarDecl)
            {
                return var;
            }
            else if (var->nop == knopList)
            {
                var = GetBinaryLeft(var);
                if (var->nop == knopVarDecl)
                {
                    return var;
                }
            }
            varNode = GetBinaryRight(varNode);
        }
        return nullptr;
    }

    void ParserWrapper::ReachEndVarDeclList( ParseNode** outNode )
    {
        ParseNode* pnode = *outNode;
        // moving down to the last var declaration
        while( pnode->nop == knopList )
        {
            ParseNode* var = GetBinaryLeft( pnode );
            if (var->nop == knopVarDecl)
            {
                pnode = GetBinaryRight( pnode );
                continue;
            }
            else if (var->nop == knopList)
            {
                var = GetBinaryLeft( var );
                if (var->nop == knopVarDecl)
                {
                    pnode = GetBinaryRight( pnode );
                    continue;
                }
            }
            break;
        }
        *outNode = pnode;
    }

    AsmJsCompilationException::AsmJsCompilationException( const char16* _msg, ... )
    {
        va_list arglist;
        va_start( arglist, _msg );
        vswprintf_s( msg_, _msg, arglist );
    }

#if ENABLE_DEBUG_CONFIG_OPTIONS
    int64 ConvertStringToInt64(Var string, ScriptContext* scriptContext)
    {
        JavascriptString* str = VarTo<JavascriptString>(string);
        charcount_t length = str->GetLength();
        const char16* buf = str->GetString();
        int radix = 10;
        if (length >= 2 && buf[0] == '0' && buf[1] == 'x')
        {
            radix = 16;
        }
        return (int64)_wcstoui64(buf, nullptr, radix);
    }

    Var CreateI64ReturnObject(int64 val, ScriptContext* scriptContext)
    {
        Js::Var i64Object = JavascriptOperators::NewJavascriptObjectNoArg(scriptContext);
        Var low = JavascriptNumber::ToVar((uint)val, scriptContext);
        Var high = JavascriptNumber::ToVar(val >> 32, scriptContext);

        JavascriptOperators::OP_SetProperty(i64Object, PropertyIds::low, low, scriptContext);
        JavascriptOperators::OP_SetProperty(i64Object, PropertyIds::high, high, scriptContext);
        return i64Object;
    }
#endif

    JavascriptMethod AsmJsGetEntryPoint(ScriptFunction* func)
    {
        return func->GetEntryPointInfo()->jsMethod;
    }

    void * UnboxAsmJsArguments(ScriptFunction* func, Var * origArgs, char * argDst, CallInfo callInfo)
    {
        void * address = reinterpret_cast<void*>(func->GetEntryPointInfo()->jsMethod);
        Assert(address);
        AsmJsFunctionInfo* info = func->GetFunctionBody()->GetAsmJsFunctionInfo();
        ScriptContext* scriptContext = func->GetScriptContext();

#if ENABLE_DEBUG_CONFIG_OPTIONS
        bool allowTestInputs = CONFIG_FLAG(WasmI64);
#endif
        ArgumentReader reader(&callInfo, origArgs);
        uint actualArgCount = reader.Info.Count - 1; // -1 for ScriptFunction
        argDst = argDst + MachPtr; // add one first so as to skip the ScriptFunction argument
        for (ArgSlot i = 0; i < info->GetArgCount(); i++)
        {

            if (info->GetArgType(i).isInt())
            {
                int32 intVal;
                if (i < actualArgCount)
                {
#if ENABLE_DEBUG_CONFIG_OPTIONS
                    if (allowTestInputs && VarIs<JavascriptString>(*origArgs))
                    {
                        intVal = (int32)ConvertStringToInt64(*origArgs, scriptContext);
                    }
                    else
#endif
                        intVal = JavascriptMath::ToInt32(*origArgs, scriptContext);
                }
                else
                {
                    intVal = 0;
                }

#if TARGET_64
                *(int64*)(argDst) = 0;
#endif
                *(int32*)argDst = intVal;
                argDst = argDst + MachPtr;
            }
            else if (info->GetArgType(i).isInt64())
            {
                int64 val = 0;
#if ENABLE_DEBUG_CONFIG_OPTIONS
                if (allowTestInputs)
                {
                    if (i < actualArgCount)
                    {
                        if (VarIs<JavascriptBigInt>(*origArgs))
                        {
                            val = static_cast<int64>(VarTo<JavascriptBigInt>(*origArgs)->ToUInt64Low());
                        }
                        else if (VarIs<JavascriptString>(*origArgs))
                        {
                            val = ConvertStringToInt64(*origArgs, scriptContext);
                        }
                        else if (DynamicObject::IsBaseDynamicObject(*origArgs))
                        {
                            RecyclableObject* object = VarTo<RecyclableObject>(*origArgs);
                            PropertyRecord const * lowPropRecord = nullptr;
                            PropertyRecord const * highPropRecord = nullptr;
                            scriptContext->GetOrAddPropertyRecord(_u("low"), (int)wcslen(_u("low")), &lowPropRecord);
                            scriptContext->GetOrAddPropertyRecord(_u("high"), (int)wcslen(_u("high")), &highPropRecord);
                            Var low = JavascriptOperators::OP_GetProperty(object, lowPropRecord->GetPropertyId(), scriptContext);
                            Var high = JavascriptOperators::OP_GetProperty(object, highPropRecord->GetPropertyId(), scriptContext);

                            uint64 lowVal = JavascriptMath::ToInt32(low, scriptContext);
                            uint64 highVal = JavascriptMath::ToInt32(high, scriptContext);
                            val = (highVal << 32) | (lowVal & 0xFFFFFFFF);
                        }
                        else
                        {
                            int32 intVal = JavascriptMath::ToInt32(*origArgs, scriptContext);
                            val = (int64)intVal;
                        }
                    }
                }
                else
#endif
                {
                    Var argVal = (i < actualArgCount) ? *origArgs : scriptContext->GetLibrary()->GetUndefined();
                    JavascriptBigInt* bigInt = JavascriptConversion::ToBigInt(argVal, scriptContext);
                    val = static_cast<int64>(bigInt->ToUInt64Low());
                }

                *(int64*)(argDst) = val;
                argDst += sizeof(int64);
            }
            else if (info->GetArgType(i).isFloat())
            {
                float floatVal;
                if (i < actualArgCount)
                {
#if ENABLE_DEBUG_CONFIG_OPTIONS
                    if (allowTestInputs && VarIs<JavascriptString>(*origArgs))
                    {
                        int32 val = (int32)ConvertStringToInt64(*origArgs, scriptContext);
                        floatVal = *(float*)&val;
                    }
                    else
#endif
                        floatVal = (float)(JavascriptConversion::ToNumber(*origArgs, scriptContext));
                }
                else
                {
                    floatVal = (float)(JavascriptNumber::NaN);
                }
#if TARGET_64
                *(int64*)(argDst) = 0;
#endif
                *(float*)argDst = floatVal;
                argDst = argDst + MachPtr;
            }
            else if (info->GetArgType(i).isDouble())
            {
                double doubleVal;
                if (i < actualArgCount)
                {
#if ENABLE_DEBUG_CONFIG_OPTIONS
                    if (allowTestInputs && VarIs<JavascriptString>(*origArgs))
                    {
                        int64 val = ConvertStringToInt64(*origArgs, scriptContext);
                        doubleVal = *(double*)&val;
                    }
                    else
#endif
                        doubleVal = JavascriptConversion::ToNumber(*origArgs, scriptContext);
                }
                else
                {
                    doubleVal = JavascriptNumber::NaN;
                }

                *(double*)argDst = doubleVal;
                argDst = argDst + sizeof(double);
            }
            else if (info->GetArgType(i).isSIMD())
            {
                // Todo:: support test input for wasm.simd
                JavascriptError::ThrowTypeError(scriptContext, WASMERR_InvalidTypeConversion);
            }
#ifdef ENABLE_WASM
            else if (info->GetArgType(i).isRef())
            {
                const Wasm::WasmSignature* sig = info->GetWasmSignature();
                AssertOrFailFast(sig != nullptr);
                Wasm::WasmTypes::WasmType paramType = sig->GetParam(i);
                Var argVal = (i < actualArgCount) ? *origArgs : scriptContext->GetLibrary()->GetUndefined();
                Var refVal = WebAssembly::ToWebAssemblyRefValue(argVal, paramType, scriptContext);
                *(Var*)argDst = refVal;
                argDst += sizeof(Var);
            }
#endif
            else
            {
                Assert(UNREACHED);
                JavascriptError::ThrowTypeError(scriptContext, WASMERR_InvalidTypeConversion);
            }
            ++origArgs;
        }

        AsmJsModuleInfo::EnsureHeapAttached(func);

        // for convenience, lets take the opportunity to return the asm.js entrypoint address
        return address;
    }

#if _M_X64 || _M_ARM64

    // returns an array containing the size of each argument
    uint *GetArgsSizesArray(ScriptFunction* func)
    {
        AsmJsFunctionInfo* info = func->GetFunctionBody()->GetAsmJsFunctionInfo();
        return info->GetArgsSizesArray();
    }

#ifdef ENABLE_WASM
    size_t GetWasmMultiRetBufSize(const Wasm::WasmSignature* sig)
    {
        if (sig == nullptr || !sig->IsMultiValue())
        {
            return 0;
        }
        // Each result occupies 16 bytes (2 * sizeof(uint64)) so both scalar/ref
        // results and 128-bit v128 vectors share one aligned uniform slot layout.
        const size_t slotBytes = 2 * sizeof(uint64);
        CompileAssert(sizeof(AsmJsSIMDValue) == 2 * sizeof(uint64));
        const uint32 resultCount = sig->GetResultCount();
        if (resultCount > SIZE_MAX / slotBytes)
        {
            Js::Throw::OutOfMemory();
        }
        return static_cast<size_t>(resultCount) * slotBytes;
    }
#endif

    int GetStackSizeForAsmJsUnboxing(ScriptFunction* func)
    {
        AsmJsFunctionInfo* info = func->GetFunctionBody()->GetAsmJsFunctionInfo();
        int argSize = info->GetArgByteSize() + MachPtr;
        argSize = ::Math::Align<int32>(argSize, 16);

        if (argSize < 32)
        {
            argSize = 32; // convention is to always allocate spill space for rcx,rdx,r8,r9
        }

        size_t probeSize = static_cast<size_t>(argSize) + Js::Constants::MinStackDefault;
#ifdef ENABLE_WASM
        // Multi-value callers allocate retBuf via _alloca right after argSize;
        // include it in the stack probe before either _alloca runs.
        const size_t retBufSize = GetWasmMultiRetBufSize(info->GetWasmSignature());
        if (retBufSize > SIZE_MAX - probeSize)
        {
            probeSize = SIZE_MAX;
        }
        else
        {
            probeSize += retBufSize;
        }
#endif
        PROBE_STACK_CALL(func->GetScriptContext(), func, probeSize);
        return argSize;
    }

#if _M_ARM64
    Var BoxAsmJsReturnValue(ScriptFunction* func, int64 intRetVal, double doubleRetVal, float floatRetVal, const AsmJsSIMDValue& simdRetVal)
#else
    Var BoxAsmJsReturnValue(ScriptFunction* func, int64 intRetVal, double doubleRetVal, float floatRetVal, __m128 simdRetVal)
#endif
    {
        // ExternalEntryPoint doesn't know the return value, so it will send garbage for everything except actual return type
        Var returnValue = nullptr;
        // make call and convert primitive type back to Var
        AsmJsFunctionInfo* info = func->GetFunctionBody()->GetAsmJsFunctionInfo();
        ScriptContext* scriptContext = func->GetScriptContext();
        switch (info->GetReturnType().which())
        {
        case AsmJsRetType::Void:
            returnValue = JavascriptOperators::OP_LdUndef(scriptContext);
            break;
        case AsmJsRetType::Signed:
        {
            returnValue = JavascriptNumber::ToVar((int)intRetVal, scriptContext);
            break;
        }
        case AsmJsRetType::Int64:
        {
#if ENABLE_DEBUG_CONFIG_OPTIONS
            if (CONFIG_FLAG(WasmI64))
            {
                returnValue = CreateI64ReturnObject(intRetVal, scriptContext);
                break;
            }
#endif
            returnValue = JavascriptBigInt::CreateFromInt64(intRetVal, scriptContext);
            break;
        }
        case AsmJsRetType::Double:
        {
            returnValue = JavascriptNumber::NewWithCheck(doubleRetVal, scriptContext);
            break;
        }
        case AsmJsRetType::Float:
        {
            returnValue = JavascriptNumber::NewWithCheck(floatRetVal, scriptContext);
            break;
        }
#ifdef ENABLE_WASM
        case AsmJsRetType::WasmRef:
        {
            returnValue = WebAssembly::FromWebAssemblyRefValue((Var)(intptr_t)intRetVal, scriptContext);
            break;
        }
#endif
#ifdef ENABLE_WASM_SIMD
        case AsmJsRetType::Bool32x4:
        case AsmJsRetType::Bool16x8:
        case AsmJsRetType::Bool8x16:
        case AsmJsRetType::Float64x2:
        case AsmJsRetType::Float32x4:
        case AsmJsRetType::Int64x2:
        case AsmJsRetType::Int32x4:
        case AsmJsRetType::Int16x8:
        case AsmJsRetType::Int8x16:
        case AsmJsRetType::Uint32x4:
        case AsmJsRetType::Uint16x8:
        case AsmJsRetType::Uint8x16:
            // Todo:: support test return object (like int64) for wasm.simd
            JavascriptError::ThrowTypeError(scriptContext, WASMERR_InvalidTypeConversion);
#endif
        default:
            Assume(UNREACHED);
            JavascriptError::ThrowTypeError(scriptContext, WASMERR_InvalidTypeConversion);
        }

        return returnValue;
    }

#ifdef ENABLE_WASM
    // W7 multi-value: box N raw 16B-strided result slots per WasmSignature types
    // into a JS Array (element k from values[k * 2]).
    Var BoxWasmMultiResult(ScriptFunction* func, const Wasm::WasmSignature* sig, const uint64* values)
    {
        Assert(sig != nullptr && sig->GetResultCount() > 1);
        ScriptContext* scriptContext = func->GetScriptContext();
        const uint32 resultCount = sig->GetResultCount();
        JavascriptArray* arrayObj = scriptContext->GetLibrary()->CreateArray(resultCount);
        for (uint32 k = 0; k < resultCount; ++k)
        {
            const uint64 raw = values[static_cast<size_t>(k) * 2];
            Var element = nullptr;
            switch (sig->GetResult(k))
            {
            case Wasm::WasmTypes::I32:
                element = JavascriptNumber::ToVar((int)(int32)raw, scriptContext);
                break;
            case Wasm::WasmTypes::I64:
            {
#if ENABLE_DEBUG_CONFIG_OPTIONS
                if (CONFIG_FLAG(WasmI64))
                {
                    element = CreateI64ReturnObject((int64)raw, scriptContext);
                    break;
                }
#endif
                element = JavascriptBigInt::CreateFromInt64((int64)raw, scriptContext);
                break;
            }
            case Wasm::WasmTypes::F64:
            {
                double d = 0.0;
                memcpy(&d, &raw, sizeof(double));
                element = JavascriptNumber::NewWithCheck(d, scriptContext);
                break;
            }
            case Wasm::WasmTypes::F32:
            {
                float f = 0.0f;
                const uint32 bits32 = (uint32)raw;
                memcpy(&f, &bits32, sizeof(float));
                element = JavascriptNumber::NewWithCheck(f, scriptContext);
                break;
            }
            case Wasm::WasmTypes::FuncRef:
            case Wasm::WasmTypes::ExternRef:
            {
                element = WebAssembly::FromWebAssemblyRefValue((Var)(uintptr_t)raw, scriptContext);
                break;
            }
            default:
                JavascriptError::ThrowTypeError(scriptContext, WASMERR_InvalidTypeConversion);
                break;
            }
            arrayObj->DirectSetItemAt(k, element);
        }
        return arrayObj;
    }
#endif

#endif

#if defined(ENABLE_WASM) && defined(_M_AMD64)
    // x64 JS-dispatch entry for a wasm function whose signature has more than
    // one result. The regular AsmJsExternalEntryPoint is an assembly thunk
    // that boxes one return register; route multi-value functions through the
    // shared interpreter + BoxWasmMultiResult path instead. Selected at
    // WebAssemblyInstance::CreateWasmFunctions when resultCount > 1.
    Var AsmJsExternalEntryPointMulti(RecyclableObject* entryObject, CallInfo callInfo, ...)
    {
        ARGUMENTS(args, callInfo);
        ScriptFunction* func = (ScriptFunction*)entryObject;
        ScriptContext* scriptContext = func->GetScriptContext();
        FunctionBody* body = func->GetFunctionBody();

        if (body->IsWasmFunction())
        {
            JavascriptMethod next = WasmLibrary::EnsureWasmEntrypoint(func);
            if (next == WasmLibrary::WasmLazyTrapCallback)
            {
                WasmLibrary::WasmLazyTrapCallback(entryObject, callInfo);
                return JavascriptOperators::OP_LdUndef(scriptContext);
            }
        }

        AsmJsFunctionInfo* info = body->GetAsmJsFunctionInfo();
        const Wasm::WasmSignature* sig = info->GetWasmSignature();
        Assert(sig != nullptr && sig->GetResultCount() > 1);

#ifdef ENABLE_WASM_SIMD
        for (uint32 k = 0; k < sig->GetResultCount(); ++k)
        {
            if (sig->GetResult(k) == Wasm::WasmTypes::V128)
            {
                JavascriptError::ThrowTypeError(scriptContext, WASMERR_InvalidTypeConversion);
            }
        }
#endif

        int argSize = GetStackSizeForAsmJsUnboxing(func);
        void* buf = _alloca(argSize);
        AsmJsCallStackLayout* layout = (AsmJsCallStackLayout*)buf;
        UnboxAsmJsArguments(func, args.Values + 1, (char*)buf, callInfo);
        layout->functionObject = func;

        const size_t retBufSize = GetWasmMultiRetBufSize(sig);
        uint64* retBuf = (uint64*)_alloca(retBufSize);
        memset(retBuf, 0, retBufSize);
        InterpreterStackFrame::AsmJsInterpreterMulti(layout, retBuf);
        return BoxWasmMultiResult(func, sig, retBuf);
    }
#endif

// External entry points (x86 inline-asm + ARM64 C++). x64 uses the
// amd64_Thunks.S native thunk and has no C++ definition here.
#if _M_IX86
    Var AsmJsExternalEntryPoint(RecyclableObject* entryObject, CallInfo callInfo, ...)
    {
        ARGUMENTS(args, callInfo);
        ScriptFunction* func = (ScriptFunction*)entryObject;
        FunctionBody* body = func->GetFunctionBody();
        AsmJsFunctionInfo* info = body->GetAsmJsFunctionInfo();
        int argSize = info->GetArgByteSize();
        void* dst;
        Var returnValue = 0;

        argSize = ::Math::Align<int32>(argSize, 8);
        // Allocate stack space for args
        PROBE_STACK_CALL(func->GetScriptContext(), func, argSize + Js::Constants::MinStackDefault);

        dst = _alloca(argSize);
        const void * asmJSEntryPoint = UnboxAsmJsArguments(func, args.Values + 1, ((char*)dst) - MachPtr, callInfo);

        // make call and convert primitive type back to Var
        switch (info->GetReturnType().which())
        {
        case AsmJsRetType::Void:
            __asm
            {
                mov  ecx, asmJSEntryPoint
#ifdef _CONTROL_FLOW_GUARD
                call[__guard_check_icall_fptr]
#endif
                push func
                call ecx
            }
            returnValue = JavascriptOperators::OP_LdUndef(func->GetScriptContext());
            break;
        case AsmJsRetType::Signed:{
            int32 ival = 0;
            __asm
            {
                mov  ecx, asmJSEntryPoint
#ifdef _CONTROL_FLOW_GUARD
                call[__guard_check_icall_fptr]
#endif
                push func
                call ecx
                mov ival, eax
            }
            returnValue = JavascriptNumber::ToVar(ival, func->GetScriptContext());
            break;
        }
        case AsmJsRetType::Int64:
        {
            int32 iLow = 0, iHigh = 0;
            __asm
            {
                mov  ecx, asmJSEntryPoint
#ifdef _CONTROL_FLOW_GUARD
                call[__guard_check_icall_fptr]
#endif
                push func
                call ecx
                mov iLow, eax;
                mov iHigh, edx;
            }
            uint64 lHigh = ((uint64)iHigh) << 32;
            uint64 lLow = (uint64)(uint32)iLow;
            int64 fullVal = (int64)(lHigh | lLow);
#if ENABLE_DEBUG_CONFIG_OPTIONS
            if (CONFIG_FLAG(WasmI64))
            {
                returnValue = CreateI64ReturnObject(fullVal, func->GetScriptContext());
                break;
            }
#endif
            returnValue = JavascriptBigInt::CreateFromInt64(fullVal, func->GetScriptContext());
            break;
        }
        case AsmJsRetType::Double:{
            double dval = 0;
            __asm
            {
                mov  ecx, asmJSEntryPoint
#ifdef _CONTROL_FLOW_GUARD
                call[__guard_check_icall_fptr]
#endif
                push func
                call ecx
                movsd dval, xmm0
            }
            returnValue = JavascriptNumber::NewWithCheck(dval, func->GetScriptContext());
            break;
        }
        case AsmJsRetType::Float:{
            float fval = 0;
            __asm
            {
                mov  ecx, asmJSEntryPoint
#ifdef _CONTROL_FLOW_GUARD
                call[__guard_check_icall_fptr]
#endif
                push func
                call ecx
                movss fval, xmm0
            }
            returnValue = JavascriptNumber::NewWithCheck((double)fval, func->GetScriptContext());
            break;
        }
#ifdef ENABLE_WASM_SIMD
        case AsmJsRetType::Bool32x4:
        case AsmJsRetType::Bool16x8:
        case AsmJsRetType::Bool8x16:
        case AsmJsRetType::Float32x4:
        case AsmJsRetType::Float64x2:
        case AsmJsRetType::Int64x2:
        case AsmJsRetType::Int32x4:
        case AsmJsRetType::Int16x8:
        case AsmJsRetType::Int8x16:
        case AsmJsRetType::Uint32x4:
        case AsmJsRetType::Uint16x8:
        case AsmJsRetType::Uint8x16:
            AsmJsSIMDValue simdVal;
            simdVal.Zero();
            __asm
            {
                mov  ecx, asmJSEntryPoint
#ifdef _CONTROL_FLOW_GUARD
                call[__guard_check_icall_fptr]
#endif
                push func
                call ecx
                movups simdVal, xmm0
            }
            // Todo:: support test return object (like int64) for wasm.simd
            JavascriptError::ThrowTypeError(func->GetScriptContext(), WASMERR_InvalidTypeConversion);
            break;
#endif
        default:
            Assume(UNREACHED);
            JavascriptError::ThrowTypeError(func->GetScriptContext(), WASMERR_InvalidTypeConversion);
        }
        return returnValue;
    }
#elif defined(_M_ARM64)
#if !defined(_WIN32)
    // Bridge to JIT-compiled wasm/asm.js code (Thunks.S AsmJsJitCall).
    // Copies the 16-aligned slot image below its CFI-tracked bridge frame, loads
    // x0-x7 (+ [sp] overflow), calls the entrypoint, and writes x0/d0 to outRet.
    extern "C" void AsmJsJitCall(void* entry, const void* layout, size_t layoutBytes, void* outRet);
#ifdef ENABLE_WASM
    extern "C" void WasmMultiCallInterpreterStub();

    // Ownership & reentrancy record (doc/memory-management.md):
    // - Allocation domain: `layout` is stack-local _alloca memory in this C++
    //   frame (after PROBE_STACK_CALL covers argSize + retBufBytes + MinStackDefault);
    //   `retBuf` belongs to the caller JIT frame (conservatively scanned stack).
    // - ABI & borrow validity: on Apple (`__APPLE__`), `slotImage` points to the
    //   caller's homed stack slot image ([func][retBuf][gap][wasm args...]). On
    //   Linux ARM64 AAPCS64 (`!__APPLE__`, where HomeJsCallArgs is a no-op),
    //   WasmMultiCallInterpreterStub spills `x3..x7` into its own frame (`regArgs[0..4]`)
    //   and passes the pre-frame caller `sp` (`stackOverflow`) for overflow args 5+;
    //   both borrows are valid across the synchronous call into AsmJsInterpreterMulti.
    // - Reentrancy: AsmJsInterpreterMulti may invoke reentrant JS imports / GC;
    //   only stack arg slots and retBuf are read/written.
#if defined(__APPLE__)
    extern "C" void WasmMultiCallInterpreterBridge(ScriptFunction* func, uint64* retBuf, const uint64* slotImage)
#else
    extern "C" void WasmMultiCallInterpreterBridge(ScriptFunction* func, uint64* retBuf, const uint64* regArgs, const uint64* stackOverflow)
#endif
    {
        ScriptContext* scriptContext = func->GetScriptContext();
        FunctionBody* body = func->GetFunctionBody();
        if (body->IsWasmFunction())
        {
            if (func->GetEntryPointInfo()->jsMethod == (JavascriptMethod)&WasmLibrary::WasmLazyTrapCallback ||
                body->GetByteCodeCount() == 0)
            {
                JavascriptMethod next = WasmLibrary::EnsureWasmEntrypoint(func);
                if (next == (JavascriptMethod)&WasmLibrary::WasmLazyTrapCallback ||
                    func->GetEntryPointInfo()->jsMethod == (JavascriptMethod)&WasmLibrary::WasmLazyTrapCallback)
                {
                    WasmLibrary::WasmLazyTrapCallback(func, CallInfo());
                    return;
                }
            }
        }

        AsmJsFunctionInfo* info = body->GetAsmJsFunctionInfo();
        const Wasm::WasmSignature* sig = info->GetWasmSignature();
        AssertOrFailFast(sig != nullptr && sig->IsMultiValue());

        const int argSize = GetStackSizeForAsmJsUnboxing(func);
        const size_t retBufBytes = GetWasmMultiRetBufSize(sig);
        size_t probeSize = static_cast<size_t>(argSize) + Js::Constants::MinStackDefault;
        if (retBufBytes > SIZE_MAX - probeSize)
        {
            probeSize = SIZE_MAX;
        }
        else
        {
            probeSize += retBufBytes;
        }
        PROBE_STACK_CALL(scriptContext, func, probeSize);

        void* buf = _alloca(argSize);
        AsmJsCallStackLayout* layout = (AsmJsCallStackLayout*)buf;
        layout->functionObject = func;
        Assert(info->GetArgByteSize() == (int)info->GetArgCount() * MachPtr);
        for (uint32 k = 0; k < info->GetArgCount(); ++k)
        {
#if defined(__APPLE__)
            const uint64 argVal = slotImage[3 + k];
#else
            const uint64 argVal = k < 5 ? regArgs[k] : stackOverflow[k - 5];
#endif
            *(uint64*)((byte*)layout + sizeof(Js::JavascriptFunction*) + k * MachPtr) = argVal;
        }
        memset(retBuf, 0, retBufBytes);
        InterpreterStackFrame::AsmJsInterpreterMulti(layout, retBuf);
    }
#endif
#endif // !defined(_WIN32)

#ifdef ENABLE_WASM

    // Ownership & reentrancy record (doc/memory-management.md):
    // - Allocation domain: `collected` is a Recycler-managed Field(Var) array
    //   (conservatively rooted on this C++ frame across iterator steps and
    //   coercions); `unboxed` is stack-local _alloca after PROBE_STACK; `retBuf`
    //   lives in the caller JIT frame's stack allocation.
    // - Reentrancy: GetIterator, DoIteratorStepAndValue, and ToInt32/ToNumber/ToBigInt
    //   run inside BEGIN_SAFE_REENTRANT_REGION; caller reloads heap buffer afterwards.
    void WasmUnpackMultiRetHelper(uint64* retBuf, FunctionBody* callerBody, uint32 callSiteIdx)
    {
        Var retVal = (Var)(uintptr_t)retBuf[0];
        ScriptContext* scriptContext = callerBody->GetScriptContext();
        AsmJsFunctionInfo* callerAsmInfo = callerBody->GetAsmJsFunctionInfo();
        const AsmJsFunctionInfo::WasmMultiRetCallSite& callSite = callerAsmInfo->GetMultiRetCallSite(callSiteIdx);
        const Wasm::WasmSignature* sig = &callerAsmInfo->GetWebAssemblyModule()->GetSignatures()[callSite.signatureId];
        AssertOrFailFast(sig != nullptr && sig->IsMultiValue());
        AssertOrFailFast(sig->GetResultCount() == callSite.resultCount);

        const uint32 resultCount = callSite.resultCount;
        const size_t retBufSize = GetWasmMultiRetBufSize(sig);
        size_t probeSize = Js::Constants::MinStackDefault;
        if (retBufSize > SIZE_MAX - probeSize)
        {
            probeSize = SIZE_MAX;
        }
        else
        {
            probeSize += retBufSize;
        }
        PROBE_STACK(scriptContext, probeSize);
        uint64* unboxed = (uint64*)_alloca(retBufSize);
        memset(unboxed, 0, retBufSize);

        Field(Var)* collected = RecyclerNewArrayZ(scriptContext->GetRecycler(), Field(Var), resultCount);
        uint32 count = 0;

        BEGIN_SAFE_REENTRANT_REGION(scriptContext->GetThreadContext())
        {
            RecyclableObject* iterator = JavascriptOperators::GetIterator(retVal, scriptContext);
            JavascriptOperators::DoIteratorStepAndValue(iterator, scriptContext, [&](Var nextItem)
            {
                if (count >= resultCount)
                {
                    JavascriptError::ThrowTypeError(scriptContext, WASMERR_InvalidTypeConversion);
                }
                collected[count] = nextItem;
                ++count;
            });

            if (count != resultCount)
            {
                JavascriptError::ThrowTypeError(scriptContext, WASMERR_InvalidTypeConversion);
            }

            for (uint32 k = 0; k < resultCount; ++k)
            {
                Var elem = collected[k];
                uint64* slot = unboxed + (static_cast<size_t>(k) * 2);
                const Wasm::WasmTypes::WasmType resType = sig->GetResult(k);
                switch (resType)
                {
                case Wasm::WasmTypes::I32:
                {
                    int32 v = JavascriptMath::ToInt32(elem, scriptContext);
                    slot[0] = (uint64)(int64)v;
                    break;
                }
                case Wasm::WasmTypes::F32:
                {
                    float v = (float)JavascriptConversion::ToNumber(elem, scriptContext);
                    uint32 bits32 = 0;
                    memcpy(&bits32, &v, sizeof(float));
                    slot[0] = (uint64)bits32;
                    break;
                }
                case Wasm::WasmTypes::F64:
                {
                    double v = JavascriptConversion::ToNumber(elem, scriptContext);
                    uint64 bits64 = 0;
                    memcpy(&bits64, &v, sizeof(double));
                    slot[0] = bits64;
                    break;
                }
                case Wasm::WasmTypes::I64:
                {
                    JavascriptBigInt* bigInt = JavascriptConversion::ToBigInt(elem, scriptContext);
                    slot[0] = bigInt->ToUInt64Low();
                    break;
                }
                case Wasm::WasmTypes::FuncRef:
                case Wasm::WasmTypes::ExternRef:
                {
                    Var refVal = WebAssembly::ToWebAssemblyRefValue(elem, resType, scriptContext);
                    slot[0] = (uint64)(uintptr_t)refVal;
                    break;
                }
                default:
                    JavascriptError::ThrowTypeErrorVar(scriptContext, WASMERR_InvalidTypeConversion, _u("Javascript Variable"), Wasm::WasmTypes::GetTypeName(resType));
                    break;
                }
            }
        }
        END_SAFE_REENTRANT_REGION

        memcpy(retBuf, unboxed, retBufSize);
    }
#endif

    // doc/memory-management.md section 3 Stack-reserve & JIT entrypoint invariant:
    // - Domain / owner: per-call _alloca source slot image in InvokeAsmJsJitSlotImage
    //   and downward-growing outgoing slot image allocated by AsmJsJitCall below its
    //   CFI-tracked bridge frame [fp..fp+32) (restoring fp/lr/x19/x20 on all unwind
    //   paths). No heap/Recycler retention; valid strictly for the dynamic extent of
    //   AsmJsJitCall. `func` stays rooted in the caller C++ frame; unboxed args are
    //   untraced (skipped by the stack walker).
    // - JIT entrypoint contract: ResolveAsmJsJitEntryPoint polls CheckAsmJsCodeGen(func)
    //   only when jsMethod == GetCheckAsmJsCodeGenThunk() (never on DelayThunks), and
    //   verifies IsCodeGenDone() && jsMethod == entryPointInfo->GetNativeEntrypoint()
    //   plus exclusion of all Var-convention/trap/intermediate thunks, multi-value
    //   returns, and v128 SIMD signatures before bridging into AsmJsJitCall.
    // - Downward stack & unwind invariant: AsmJsJitCall copies `slotImageBytes` below
    //   its bridge frame instead of setting `sp` into a caller `_alloca` hole above the
    //   bridge frame, keeping `sp` strictly monotonic across nested JIT <-> Interpreter
    //   <-> JS calls and C++ unwinds while standard stack probes bound recursion.
    JavascriptMethod ResolveAsmJsJitEntryPoint(ScriptFunction* func)
    {
#if defined(_WIN32)
        (void)func;
        return nullptr;
#else
        if (func == nullptr)
        {
            return nullptr;
        }
        FunctionBody* body = func->GetFunctionBody();
        AsmJsFunctionInfo* info = body != nullptr ? body->GetAsmJsFunctionInfo() : nullptr;
        if (info == nullptr)
        {
            return nullptr;
        }
#ifdef ENABLE_WASM
        if (info->HasTailCall())
        {
            return nullptr;
        }
#endif
#if defined(ENABLE_WASM_SIMD)
        // ARM64 NEON SIMD body opcodes tier up to JIT; FunctionUsesSimd is
        // scoped on ARM64 to functions with v128 signature params/results.
        if (WAsmJs::FunctionUsesSimd(body))
        {
            return nullptr;
        }
#endif
        Js::FunctionEntryPointInfo* entryPointInfo = (Js::FunctionEntryPointInfo*)func->GetEntryPointInfo();
        JavascriptMethod jsMethod = entryPointInfo != nullptr ? entryPointInfo->jsMethod : nullptr;
        if (jsMethod == GetCheckAsmJsCodeGenThunk())
        {
            jsMethod = CheckAsmJsCodeGen(func);
            entryPointInfo = (Js::FunctionEntryPointInfo*)func->GetEntryPointInfo();
        }
        // Defense in depth: only compiled slot-image JIT code
        // (IsCodeGenDone() && jsMethod == entryPointInfo->GetNativeEntrypoint())
        // may enter AsmJsJitCall; Var-convention entries and all thunks stay
        // on the interpreter path.
        if (entryPointInfo == nullptr ||
            !entryPointInfo->IsCodeGenDone() ||
            jsMethod == nullptr ||
            jsMethod != entryPointInfo->GetNativeEntrypoint() ||
            jsMethod == InterpreterStackFrame::AsmJsDelayDynamicInterpreterThunk ||
            jsMethod == InterpreterStackFrame::DelayDynamicInterpreterThunk ||
            jsMethod == GetCheckAsmJsCodeGenThunk() ||
            jsMethod == GetCheckCodeGenThunk() ||
            jsMethod == (JavascriptMethod)&Js::AsmJsExternalEntryPoint ||
#ifdef ENABLE_WASM
            jsMethod == (JavascriptMethod)&WasmLibrary::WasmLazyTrapCallback ||
#endif
            IsIntermediateCodeGenThunk(jsMethod) ||
            IsAsmJsCodeGenThunk(jsMethod))
        {
            return nullptr;
        }
        return jsMethod;
#endif
    }

#ifdef ENABLE_WASM
    JavascriptMethod WasmMultiCallGetEntryPoint(ScriptFunction* func)
    {
#if defined(_WIN32)
        (void)func;
        AssertOrFailFast(UNREACHED);
        return nullptr;
#else
        JavascriptMethod jitEntry = ResolveAsmJsJitEntryPoint(func);
        if (jitEntry != nullptr)
        {
            return jitEntry;
        }
        FunctionBody* body = func != nullptr ? func->GetFunctionBody() : nullptr;
        if (body != nullptr && body->IsWasmFunction() &&
            (body->GetByteCodeCount() == 0 ||
             func->GetEntryPointInfo()->jsMethod == InterpreterStackFrame::AsmJsDelayDynamicInterpreterThunk))
        {
            WasmLibrary::EnsureWasmEntrypoint(func);
            jitEntry = ResolveAsmJsJitEntryPoint(func);
            if (jitEntry != nullptr)
            {
                return jitEntry;
            }
        }
        return (JavascriptMethod)&WasmMultiCallInterpreterStub;
#endif
    }
#endif

    static void InvokeAsmJsJitSlotImageCore(
        ScriptFunction* func,
        JavascriptMethod jsMethod,
        bool unboxExternalArgs,
        Var* origArgs,
        CallInfo callInfo,
        const Var* internalArgv,
        uint internalArgBytes,
        byte* outRet,
        uint64* multiRetBuf)
    {
        AsmJsFunctionInfo* info = func->GetFunctionBody()->GetAsmJsFunctionInfo();
        uint slotImageBytes = info->GetArgByteSize() + (uint)(3 * MachPtr);
        if (slotImageBytes < (uint)(8 * MachPtr))
        {
            // AsmJsJitCall loads x0-x7 (64 bytes) from the outgoing slot image.
            slotImageBytes = (uint)(8 * MachPtr);
        }
        slotImageBytes = ::Math::Align<uint>(slotImageBytes, 16);
        ScriptContext* scriptContext = func->GetScriptContext();
        PROBE_STACK_CALL(scriptContext, func, slotImageBytes * 2 + 64 + Js::Constants::MinStackDefault);
        byte* raw = (byte*)_alloca(slotImageBytes + 16);
        byte* base = (byte*)(((uintptr_t)raw + 15) & ~(uintptr_t)15);
        memset(base, 0, slotImageBytes);
        *(ScriptFunction**)base = func;
        if (multiRetBuf != nullptr)
        {
            *(uint64**)(base + MachPtr) = multiRetBuf;
        }
        if (unboxExternalArgs)
        {
            // UnboxAsmJsArguments skips one MachPtr slot (argDst + MachPtr);
            // pass base + 2*MachPtr so arg k lands at [base + 24 + 8*k] (slot 3+k).
            UnboxAsmJsArguments(func, origArgs, (char*)base + 2 * MachPtr, callInfo);
        }
        else if (internalArgBytes > 0)
        {
            Assert(internalArgv != nullptr);
            memcpy(base + 3 * MachPtr, (const byte*)internalArgv + MachPtr, internalArgBytes);
        }
#if !defined(_WIN32)
        AsmJsJitCall((void*)jsMethod, (void*)base, (size_t)slotImageBytes, outRet);
#else
        (void)jsMethod;
        (void)base;
        (void)slotImageBytes;
        (void)outRet;
        AssertOrFailFast(UNREACHED);
#endif
    }

    void InvokeAsmJsJitSlotImage(
        ScriptFunction* func,
        JavascriptMethod jsMethod,
        bool unboxExternalArgs,
        Var* origArgs,
        CallInfo callInfo,
        const Var* internalArgv,
        uint internalArgBytes,
        byte* outRet)
    {
        InvokeAsmJsJitSlotImageCore(
            func,
            jsMethod,
            unboxExternalArgs,
            origArgs,
            callInfo,
            internalArgv,
            internalArgBytes,
            outRet,
            nullptr);
    }

    // ARM64 external (JS -> wasm/asm.js) entry, W3 interpreter-only
    // (doc/wasm-arm64-abi.md sections 2-3,6). Pure C++: probe, unbox,
    // interpret via AsmJsInterpreter<T>, box. Matches the x64 shape
    // (UnboxAsmJsArguments -> target -> BoxAsmJsReturnValue) without
    // naked-asm thunks: reuse the shared AsmJsCallStackLayout as-is (Q1).
    Var AsmJsExternalEntryPoint(RecyclableObject* entryObject, CallInfo callInfo, ...)
    {
        ARGUMENTS(args, callInfo);
        ScriptFunction* func = (ScriptFunction*)entryObject;
        ScriptContext* scriptContext = func->GetScriptContext();
        AsmJsFunctionInfo* info = func->GetFunctionBody()->GetAsmJsFunctionInfo();
        // (W4 slices 1-2 debug print removed.)

        // Generate wasm bytecode / install lazy trap on first call (mirrors
        // the x64 delay thunk; asm.js bytecode already exists).
        // Only WasmLazyTrapCallback means trap; CheckAsmJsCodeGenThunk / JIT
        // code addresses are the JIT dispatch below (W4).
        if (func->GetFunctionBody()->IsWasmFunction())
        {
            JavascriptMethod next = WasmLibrary::EnsureWasmEntrypoint(func);
            if (next == WasmLibrary::WasmLazyTrapCallback)
            {
                // Lazy trap: throw the stored error (never returns normally).
                WasmLibrary::WasmLazyTrapCallback(entryObject, callInfo);
                return JavascriptOperators::OP_LdUndef(scriptContext);
            }
        }

        // SIMD-typed signatures fail controlled until W8 (ABI section 8).
        // ENABLE_WASM_SIMD is off so this is a parity guard; keep the throw.
#ifdef ENABLE_WASM_SIMD
        switch (info->GetReturnType().which())
        {
        case AsmJsRetType::Int32x4:
        case AsmJsRetType::Bool32x4:
        case AsmJsRetType::Bool16x8:
        case AsmJsRetType::Bool8x16:
        case AsmJsRetType::Float32x4:
        case AsmJsRetType::Float64x2:
        case AsmJsRetType::Int64x2:
        case AsmJsRetType::Int16x8:
        case AsmJsRetType::Int8x16:
        case AsmJsRetType::Uint32x4:
        case AsmJsRetType::Uint16x8:
        case AsmJsRetType::Uint8x16:
            JavascriptError::ThrowTypeError(scriptContext, WASMERR_InvalidTypeConversion);
            break;
        default:
            break;
        }
#endif

        // Dispatch: interpreter (DelayThunks) vs JIT (JIT code address). The
        // JIT body consumes the args slot image [func][gap][gap][args...]
        // (wasm param k at arg slot 3+k, matching the codegen param layout;
        // AsmJsJitCall loads x0-x7 from the image and sets sp = base, so
        // overflow slot s is at [sp + 8*s]) per ABI sections 2-3,6.
        {
            JavascriptMethod jsMethod = ResolveAsmJsJitEntryPoint(func);
            if (jsMethod != nullptr)
            {
#ifdef ENABLE_WASM
                const Wasm::WasmSignature* wasmSig = info->GetWasmSignature();
                if (wasmSig != nullptr && wasmSig->IsMultiValue())
                {
#ifdef ENABLE_WASM_SIMD
                    for (uint32 k = 0; k < wasmSig->GetResultCount(); ++k)
                    {
                        if (wasmSig->GetResult(k) == Wasm::WasmTypes::V128)
                        {
                            JavascriptError::ThrowTypeError(scriptContext, WASMERR_InvalidTypeConversion);
                        }
                    }
#endif
                    const size_t retBufSize = GetWasmMultiRetBufSize(wasmSig);
                    uint slotImageBytes = info->GetArgByteSize() + (uint)(3 * MachPtr);
                    if (slotImageBytes < (uint)(8 * MachPtr))
                    {
                        slotImageBytes = (uint)(8 * MachPtr);
                    }
                    slotImageBytes = ::Math::Align<uint>(slotImageBytes, 16);
                    size_t probeSize = (size_t)slotImageBytes * 2 + 64 + Js::Constants::MinStackDefault;
                    probeSize = (retBufSize > SIZE_MAX - probeSize) ? SIZE_MAX : probeSize + retBufSize;
                    PROBE_STACK_CALL(scriptContext, func, probeSize);
                    uint64* multiRetBuf = (uint64*)_alloca(retBufSize);
                    memset(multiRetBuf, 0, retBufSize);
                    byte outRet[16];
                    InvokeAsmJsJitSlotImageCore(
                        func,
                        jsMethod,
                        true,
                        args.Values + 1,
                        callInfo,
                        nullptr,
                        0,
                        outRet,
                        multiRetBuf);
                    return BoxWasmMultiResult(func, wasmSig, multiRetBuf);
                }
#endif
                byte outRet[16];
                InvokeAsmJsJitSlotImage(
                    func,
                    jsMethod,
                    true,
                    args.Values + 1,
                    callInfo,
                    nullptr,
                    0,
                    outRet);
                AsmJsSIMDValue zeroSimd2;
                zeroSimd2.Zero();
                switch (info->GetReturnType().which())
                {
                case AsmJsRetType::Void:
                case AsmJsRetType::Signed:
                {
                    int ret = (int)(*(int64*)outRet);
                    return BoxAsmJsReturnValue(func, ret, 0.0, 0.0f, zeroSimd2);
                }
                case AsmJsRetType::Int64:
                {
                    int64 ret = *(int64*)outRet;
                    return BoxAsmJsReturnValue(func, ret, 0.0, 0.0f, zeroSimd2);
                }
                case AsmJsRetType::WasmRef:
                {
                    int64 ret = *(int64*)outRet;
                    return BoxAsmJsReturnValue(func, ret, 0.0, 0.0f, zeroSimd2);
                }
                case AsmJsRetType::Double:
                {
                    double ret = *(double*)(outRet + 8);
                    return BoxAsmJsReturnValue(func, 0, ret, 0.0f, zeroSimd2);
                }
                case AsmJsRetType::Float:
                {
                    float ret = *(float*)(outRet + 8);
                    return BoxAsmJsReturnValue(func, 0, 0.0, ret, zeroSimd2);
                }
                default:
                    Assume(UNREACHED);
                    JavascriptError::ThrowTypeError(scriptContext, WASMERR_InvalidTypeConversion);
                    return nullptr;
                }
            }
        }

        int argSize = GetStackSizeForAsmJsUnboxing(func);
        // Layout buffer: [functionObject][unboxed args...]. Unbox skips the
        // first MachPtr slot (the function object); store func there after.
        void* buf = _alloca(argSize);
        UnboxAsmJsArguments(func, args.Values + 1, (char*)buf, callInfo);
        AsmJsCallStackLayout* layout = (AsmJsCallStackLayout*)buf;
        layout->functionObject = func;

#ifdef ENABLE_WASM
        // W7 multi-value: interpreted path already requested (multi-value
        // functions are never JIT-dispatched, see useJit below).
        {
            const Wasm::WasmSignature* wasmSig = info->GetWasmSignature();
            if (wasmSig != nullptr && wasmSig->IsMultiValue())
            {
#ifdef ENABLE_WASM_SIMD
                for (uint32 k = 0; k < wasmSig->GetResultCount(); ++k)
                {
                    if (wasmSig->GetResult(k) == Wasm::WasmTypes::V128)
                    {
                        JavascriptError::ThrowTypeError(scriptContext, WASMERR_InvalidTypeConversion);
                    }
                }
#endif
                const size_t retBufSize = GetWasmMultiRetBufSize(wasmSig);
                size_t probeSize = static_cast<size_t>(argSize) + Js::Constants::MinStackDefault;
                probeSize = (retBufSize > SIZE_MAX - probeSize) ? SIZE_MAX : probeSize + retBufSize;
                PROBE_STACK_CALL(scriptContext, func, probeSize);
                uint64* retBuf = (uint64*)_alloca(retBufSize);
                memset(retBuf, 0, retBufSize);
                InterpreterStackFrame::AsmJsInterpreterMulti(layout, retBuf);
                return BoxWasmMultiResult(func, wasmSig, retBuf);
            }
        }
#endif

        AsmJsSIMDValue zeroSimd;
        zeroSimd.Zero();
        switch (info->GetReturnType().which())
        {
        case AsmJsRetType::Void:
        case AsmJsRetType::Signed:
        {
            int ret = InterpreterStackFrame::AsmJsInterpreter<int>(layout);
            return BoxAsmJsReturnValue(func, ret, 0.0, 0.0f, zeroSimd);
        }
        case AsmJsRetType::Int64:
        {
            int64 ret = InterpreterStackFrame::AsmJsInterpreter<int64>(layout);
            return BoxAsmJsReturnValue(func, ret, 0.0, 0.0f, zeroSimd);
        }
        case AsmJsRetType::WasmRef:
        {
            Var ret = InterpreterStackFrame::AsmJsInterpreter<Var>(layout);
            return BoxAsmJsReturnValue(func, (int64)(intptr_t)ret, 0.0, 0.0f, zeroSimd);
        }
        case AsmJsRetType::Double:
        {
            double ret = InterpreterStackFrame::AsmJsInterpreter<double>(layout);
            return BoxAsmJsReturnValue(func, 0, ret, 0.0f, zeroSimd);
        }
        case AsmJsRetType::Float:
        {
            float ret = InterpreterStackFrame::AsmJsInterpreter<float>(layout);
            return BoxAsmJsReturnValue(func, 0, 0.0, ret, zeroSimd);
        }
        default:
            Assume(UNREACHED);
            JavascriptError::ThrowTypeError(scriptContext, WASMERR_InvalidTypeConversion);
            return nullptr;
        }
    }
#endif

}

#if defined(DBG) && ENABLE_NATIVE_CODEGEN
// JitHelperUtils' JIT_HELPER_END macro cannot be used inside namespace Js;
// define the debug helper-validation symbol explicitly at global scope.
namespace HelperMethodAttributes
{
    const bool JitHelperUtils::helperOp_GetAsmJsEntryPoint_implemented = true;
}
#endif

#endif
