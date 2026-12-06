//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#pragma once

namespace Js {

    struct SIMDInt64x2Operation
    {
        static SIMDValue OpSplat(int64 x);
        static SIMDValue OpAdd(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpSub(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpNeg(const SIMDValue& a);

        //These are directly called into from JIT as of now. Pointer-based arguments are used to ensure 
        //that calling conventions are consistent across x86/x64 and match call sequences JIT generates.
        //TODO: Change back to "const SIMDValue& a" after getting rid of the jit helpers.
        template<typename T> static void OpTrunc(SIMDValue* dst, SIMDValue* src);
        static void OpShiftLeftByScalar(SIMDValue* dst, SIMDValue* src, int count);
        static void OpShiftRightByScalar(SIMDValue* dst, SIMDValue* src, int count);
        static void OpShiftRightByScalarU(SIMDValue* dst, SIMDValue* src, int count);
        static void OpReplaceLane(SIMDValue* dst, SIMDValue* src, int64 val, uint index);
    };

    // Portable Wasm 2.0 Fixed-Width SIMD operations (interpreter + x64 JIT helper dispatch).
    struct WasmSimdOperation
    {
        // Bitmask (v128 -> i32)
        static int32 OpBitMaskI16(const SIMDValue& v);
        static int32 OpBitMaskI8(const SIMDValue& v);
        static int32 OpBitMaskI4(const SIMDValue& v);
        static int32 OpBitMaskI2(const SIMDValue& v);

        // Unary integer ops
        static SIMDValue OpAbsI16(const SIMDValue& v);
        static SIMDValue OpAbsI8(const SIMDValue& v);
        static SIMDValue OpAbsI4(const SIMDValue& v);
        static SIMDValue OpAbsI2(const SIMDValue& v);
        static SIMDValue OpPopcntI16(const SIMDValue& v);

        // Widening extends
        static SIMDValue OpExtendLowI16I8(const SIMDValue& v);
        static SIMDValue OpExtendHighI16I8(const SIMDValue& v);
        static SIMDValue OpExtendLowU16I8(const SIMDValue& v);
        static SIMDValue OpExtendHighU16I8(const SIMDValue& v);
        static SIMDValue OpExtendLowI8I4(const SIMDValue& v);
        static SIMDValue OpExtendHighI8I4(const SIMDValue& v);
        static SIMDValue OpExtendLowU8I4(const SIMDValue& v);
        static SIMDValue OpExtendHighU8I4(const SIMDValue& v);
        static SIMDValue OpExtendLowI4I2(const SIMDValue& v);
        static SIMDValue OpExtendHighI4I2(const SIMDValue& v);
        static SIMDValue OpExtendLowU4I2(const SIMDValue& v);
        static SIMDValue OpExtendHighU4I2(const SIMDValue& v);

        // Pairwise widening adds
        static SIMDValue OpExtAddPairwiseI16I8(const SIMDValue& v);
        static SIMDValue OpExtAddPairwiseU16I8(const SIMDValue& v);
        static SIMDValue OpExtAddPairwiseI8I4(const SIMDValue& v);
        static SIMDValue OpExtAddPairwiseU8I4(const SIMDValue& v);

        // Float rounding
        static SIMDValue OpCeilF4(const SIMDValue& v);
        static SIMDValue OpFloorF4(const SIMDValue& v);
        static SIMDValue OpTruncF4(const SIMDValue& v);
        static SIMDValue OpNearestF4(const SIMDValue& v);
        static SIMDValue OpCeilD2(const SIMDValue& v);
        static SIMDValue OpFloorD2(const SIMDValue& v);
        static SIMDValue OpTruncD2(const SIMDValue& v);
        static SIMDValue OpNearestD2(const SIMDValue& v);

        // Float/int conversions
        static SIMDValue OpDemoteZeroD2F4(const SIMDValue& v);
        static SIMDValue OpPromoteLowF4D2(const SIMDValue& v);
        static SIMDValue OpTruncSatF4I4(const SIMDValue& v);
        static SIMDValue OpTruncSatF4U4(const SIMDValue& v);
        static SIMDValue OpTruncSatZeroD2I4(const SIMDValue& v);
        static SIMDValue OpTruncSatZeroD2U4(const SIMDValue& v);
        static SIMDValue OpConvertLowI4D2(const SIMDValue& v);
        static SIMDValue OpConvertLowU4D2(const SIMDValue& v);

        // Binary ops
        static SIMDValue OpSwizzleV8X16(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpAndNot(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpQ15MulrSatI8(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpMinI16(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpMinU16(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpMaxI16(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpMaxU16(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpMinI8(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpMinU8(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpMaxI8(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpMaxU8(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpMinI4(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpMinU4(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpMaxI4(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpMaxU4(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpAvgrU16(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpAvgrU8(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpNarrowI8I16(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpNarrowI8U16(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpNarrowI4I8(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpNarrowI4U8(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpDotI8I4(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpExtMulLowI16I8(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpExtMulHighI16I8(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpExtMulLowU16I8(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpExtMulHighU16I8(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpExtMulLowI8I4(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpExtMulHighI8I4(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpExtMulLowU8I4(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpExtMulHighU8I4(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpExtMulLowI4I2(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpExtMulHighI4I2(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpExtMulLowU4I2(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpExtMulHighU4I2(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpMulI2(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpEqI2(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpNeqI2(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpLtI2(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpGtI2(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpLtEqI2(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpGtEqI2(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpPMinF4(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpPMaxF4(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpPMinD2(const SIMDValue& a, const SIMDValue& b);
        static SIMDValue OpPMaxD2(const SIMDValue& a, const SIMDValue& b);

        // Pointer-based JIT helpers (matches SimdTempArea ABI on x86/x64)
        static void JitUnary(SIMDValue* dst, const SIMDValue* src, uint32 opcode);
        static void JitBinary(SIMDValue* dst, const SIMDValue* src1, const SIMDValue* src2, uint32 opcode);
        static int32 JitIntResult(const SIMDValue* src, uint32 opcode);
    };

} // namespace Js
