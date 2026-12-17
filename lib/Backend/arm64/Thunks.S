;-------------------------------------------------------------------------------------------------------
; Copyright (C) Microsoft. All rights reserved.
; Copyright (c) ChakraCore Project Contributors. All rights reserved.
; Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
;-------------------------------------------------------------------------------------------------------

#include "unixasmmacros.inc"

;;============================================================================================================
; Fake __chkstk
;;============================================================================================================
LEAF_ENTRY __chkstk, _TEXT
        ret
LEAF_END __chkstk, _TEXT

;;============================================================================================================
; NativeCodeGenerator::CheckCodeGenThunk
;;============================================================================================================
    ;Js::Var NativeCodeGenerator::CheckCodeGenThunk(Js::RecyclableObject* function, Js::CallInfo callInfo, ...)
NESTED_ENTRY _ZN19NativeCodeGenerator17CheckCodeGenThunkEPN2Js16RecyclableObjectENS0_8CallInfoEz, _TEXT, NoHandler

    PROLOG_SAVE_REG_PAIR_INDEXED  fp, lr, -(16+16*8)   ; establish stack frame
    stp     d0, d1, [sp, #16+0*8]
    stp     d2, d3, [sp, #16+2*8]
    stp     d4, d5, [sp, #16+4*8]
    stp     d6, d7, [sp, #16+6*8]
    stp     x0, x1, [sp, #16+8*8]
    stp     x2, x3, [sp, #16+10*8]
    stp     x4, x5, [sp, #16+12*8]
    stp     x6, x7, [sp, #16+14*8]

    bl      C_FUNC(_ZN19NativeCodeGenerator12CheckCodeGenEPN2Js14ScriptFunctionE)  ; call  NativeCodeGenerator::CheckCodeGen
    mov     x15, x0               ; move entry point to x15

    ldp     d0, d1, [sp, #16+0*8]
    ldp     d2, d3, [sp, #16+2*8]
    ldp     d4, d5, [sp, #16+4*8]
    ldp     d6, d7, [sp, #16+6*8]
    ldp     x0, x1, [sp, #16+8*8]
    ldp     x2, x3, [sp, #16+10*8]
    ldp     x4, x5, [sp, #16+12*8]
    ldp     x6, x7, [sp, #16+14*8]
    EPILOG_RESTORE_REG_PAIR_INDEXED  fp, lr, (16+16*8)
    br      x15             ; jump (tail call) to new entryPoint

NESTED_END _ZN19NativeCodeGenerator17CheckCodeGenThunkEPN2Js16RecyclableObjectENS0_8CallInfoEz, _TEXT

;;============================================================================================================
; NativeCodeGenerator::CheckAsmJsCodeGenThunk (W4, mirrors x64 CheckAsmJsCodeGenThunk)
;; Saves/restores the JS arg registers across the CheckAsmJsCodeGen call so the
;; incoming slot image (x0-x7 homed by the callee) is intact at the JIT target.
;;============================================================================================================
    ;Js::Var NativeCodeGenerator::CheckAsmJsCodeGenThunk(Js::RecyclableObject* function, Js::CallInfo callInfo, ...)
NESTED_ENTRY _ZN19NativeCodeGenerator22CheckAsmJsCodeGenThunkEPN2Js16RecyclableObjectENS0_8CallInfoEz, _TEXT, NoHandler

    PROLOG_SAVE_REG_PAIR_INDEXED  fp, lr, -(16+16*8)   ; establish stack frame
    stp     d0, d1, [sp, #16+0*8]
    stp     d2, d3, [sp, #16+2*8]
    stp     d4, d5, [sp, #16+4*8]
    stp     d6, d7, [sp, #16+6*8]
    stp     x0, x1, [sp, #16+8*8]
    stp     x2, x3, [sp, #16+10*8]
    stp     x4, x5, [sp, #16+12*8]
    stp     x6, x7, [sp, #16+14*8]

    bl      C_FUNC(_ZN19NativeCodeGenerator17CheckAsmJsCodeGenEPN2Js14ScriptFunctionE)  ; call NativeCodeGenerator::CheckAsmJsCodeGen
    mov     x15, x0               ; move entry point to x15

    ldp     d0, d1, [sp, #16+0*8]
    ldp     d2, d3, [sp, #16+2*8]
    ldp     d4, d5, [sp, #16+4*8]
    ldp     d6, d7, [sp, #16+6*8]
    ldp     x0, x1, [sp, #16+8*8]
    ldp     x2, x3, [sp, #16+10*8]
    ldp     x4, x5, [sp, #16+12*8]
    ldp     x6, x7, [sp, #16+14*8]
    EPILOG_RESTORE_REG_PAIR_INDEXED  fp, lr, (16+16*8)
    br      x15             ; jump (tail call) to new entryPoint

NESTED_END _ZN19NativeCodeGenerator22CheckAsmJsCodeGenThunkEPN2Js16RecyclableObjectENS0_8CallInfoEz, _TEXT

;;============================================================================================================
; AsmJsJitCall: bridge from C++ (AsmJsExternalEntryPoint / CallAsmJsFunction) to
; JIT-compiled wasm/asm.js code. The JIT body is called as if by JIT code
; (doc/wasm-arm64-abi.md section 3, AAPCS64): the caller prepares a 16-aligned
; source slot image at layout: [func][gap][gap][args...] (wasm param k at slot 3+k).
; AsmJsJitCall allocates layoutBytes BELOW its CFI-tracked bridge frame (matching
; arm64_CallFunction), copies the slot image there, loads x0-x7 from [sp + 8*slot],
; and leaves callee sp at the outgoing slot image base so overflow args (slots >= 8)
; sit at [sp + 8*slot]. Callee stack growth and nested calls remain strictly downward
; with valid DWARF/compact unwind across x19/x20/fp/lr. Writes x0/d0 to outRet.
;   x0 = entrypoint (JIT code only; C-function entrypoints are excluded by
;        the callers), x1 = layout (source args slot image),
;        x2 = layoutBytes (16-aligned byte size >= 64),
;        x3 = outRet (16 bytes: x0 at +0, d0 at +8)
;;============================================================================================================
NESTED_ENTRY AsmJsJitCall, _TEXT, NoHandler
    PROLOG_SAVE_REG_PAIR_INDEXED  fp, lr, -32      ; establish stack frame (fp = sp)
    PROLOG_SAVE_REG_PAIR          x19, x20, 16     ; CFI-tracked callee-saved pair
    mov     x9, x0              ; entrypoint (saved before ldp clobbers x0)
    mov     x20, x3             ; outRet (16 bytes: x0 at +0, d0 at +8)
    sub     sp, sp, x2          ; allocate 16-aligned outgoing slot image BELOW bridge frame
    mov     x10, x1             ; src = layout
    mov     x11, sp             ; dst = outgoing slot image
    mov     x12, x2             ; remaining bytes (16-aligned, >= 64)
LOCAL_LABEL(AsmJsJitCallCopy):
    ldp     x13, x14, [x10], #16
    stp     x13, x14, [x11], #16
    subs    x12, x12, #16
    bgt     LOCAL_LABEL(AsmJsJitCallCopy)
    ldp     x0, x1, [sp, #0]
    ldp     x2, x3, [sp, #16]
    ldp     x4, x5, [sp, #32]
    ldp     x6, x7, [sp, #48]
    blr     x9                  ; call JIT entry (callee sp = outgoing slot image base)
    str     x0, [x20, #0]       ; int return (x0)
    str     d0, [x20, #8]       ; float return (d0)
    mov     sp, fp              ; reclaim outgoing slot image
    EPILOG_RESTORE_REG_PAIR       x19, x20, 16
    EPILOG_RESTORE_REG_PAIR_INDEXED  fp, lr, 32
    ret
NESTED_END AsmJsJitCall, _TEXT

#if defined(ENABLE_WASM) || defined(WASM_ARM64_PORT)
#if defined(__APPLE__)
;;============================================================================================================
; WasmMultiCallInterpreterStub: bridge from JIT internal multi-value WASM call
; (I_CallMulti -> AsmJsCallI) to C++ interpreter fallback when the callee is
; still uncompiled, interpreted, SIMD-typed, or lazy-trapping.
; Caller presents:
;   x0 = ScriptFunction* func
;   x1 = uint64* retBuf
;   [sp + 0..] = homed Darwin slot image [func][retBuf][gap][wasm args...]
; Calls WasmMultiCallInterpreterBridge(func, retBuf, slotImage).
;;============================================================================================================
NESTED_ENTRY WasmMultiCallInterpreterStub, _TEXT, NoHandler
    mov     x2, sp              ; x2 = caller slot image pointer (&slot[0]) before frame push
    PROLOG_SAVE_REG_PAIR_INDEXED  fp, lr, -16
    bl      C_FUNC(WasmMultiCallInterpreterBridge)
    EPILOG_RESTORE_REG_PAIR_INDEXED  fp, lr, 16
    ret
NESTED_END WasmMultiCallInterpreterStub, _TEXT
#else
;;============================================================================================================
; WasmMultiCallInterpreterStub (Linux ARM64 AAPCS64, HomeJsCallArgs is a no-op):
; Caller presents:
;   x0 = ScriptFunction* func
;   x1 = uint64* retBuf
;   x3..x7 = wasm args 0..4
;   [sp + 0..] = wasm overflow args 5+
; Calls WasmMultiCallInterpreterBridge(func, retBuf, regArgs, stackOverflow).
;;============================================================================================================
NESTED_ENTRY WasmMultiCallInterpreterStub, _TEXT, NoHandler
    mov     x9, sp              ; caller sp (overflow args 5+ start at [x9 + 0])
    PROLOG_SAVE_REG_PAIR_INDEXED  fp, lr, -(16+48)
    stp     x3, x4, [sp, #16]   ; regArgs[0..1]
    stp     x5, x6, [sp, #32]   ; regArgs[2..3]
    str     x7,     [sp, #48]   ; regArgs[4]
    add     x2, sp, #16         ; x2 = regArgs
    mov     x3, x9              ; x3 = stackOverflow
    bl      C_FUNC(WasmMultiCallInterpreterBridge)
    EPILOG_RESTORE_REG_PAIR_INDEXED  fp, lr, (16+48)
    ret
NESTED_END WasmMultiCallInterpreterStub, _TEXT
#endif
#endif
