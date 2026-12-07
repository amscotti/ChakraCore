//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft Corporation and contributors. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

#include "RuntimeLanguagePch.h"
#include <cmath>

namespace Js
{
    SIMDValue SIMDInt64x2Operation::OpSplat(int64 val)
    {
        SIMDValue result;
        result.i64[0] = val;
        result.i64[1] = val;
        return result;
    }

    SIMDValue SIMDInt64x2Operation::OpAdd(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        result.i64[0] = static_cast<int64>(static_cast<uint64>(a.i64[0]) + static_cast<uint64>(b.i64[0]));
        result.i64[1] = static_cast<int64>(static_cast<uint64>(a.i64[1]) + static_cast<uint64>(b.i64[1]));
        return result;
    }

    SIMDValue SIMDInt64x2Operation::OpSub(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        result.i64[0] = static_cast<int64>(static_cast<uint64>(a.i64[0]) - static_cast<uint64>(b.i64[0]));
        result.i64[1] = static_cast<int64>(static_cast<uint64>(a.i64[1]) - static_cast<uint64>(b.i64[1]));
        return result;
    }

    SIMDValue SIMDInt64x2Operation::OpNeg(const SIMDValue& a)
    {
        SIMDValue result;
        result.i64[0] = static_cast<int64>(0ULL - static_cast<uint64>(a.i64[0]));
        result.i64[1] = static_cast<int64>(0ULL - static_cast<uint64>(a.i64[1]));
        return result;
    }

    static bool IsInRange(double val, uint64& out)
    {
        if (val != val || val <= (double)0)
        {
            out = 0;
            return false;
        }

        if (val >= (double)ULLONG_MAX)
        {
            out = ULLONG_MAX;
            return false;
        }

        return true;
    }

    static bool IsInRange(double val, int64& out)
    {
        if (val != val)
        {
            out = 0;
            return false;
        }

        if (val <= (double)LLONG_MIN)
        {
            out = LLONG_MIN;
            return false;
        }

        if (val >= (double)LLONG_MAX)
        {
            out = LLONG_MAX;
            return false;
        }

        return true;
    }

    template<typename T>
    void SIMDInt64x2Operation::OpTrunc(SIMDValue* dst, SIMDValue* src)
    {
        T convertedVal;
        dst->i64[0] = IsInRange(src->f64[0], convertedVal) ? (T)src->f64[0] : convertedVal;
        dst->i64[1] = IsInRange(src->f64[1], convertedVal) ? (T)src->f64[1] : convertedVal;
    }

    template void SIMDInt64x2Operation::OpTrunc<int64>(SIMDValue* dst, SIMDValue* src);
    template void SIMDInt64x2Operation::OpTrunc<uint64>(SIMDValue* dst, SIMDValue* src);

    void SIMDInt64x2Operation::OpShiftLeftByScalar(SIMDValue* dst, SIMDValue* src, int count)
    {
        count = count & SIMDUtils::SIMDGetShiftAmountMask(8);
        dst->i64[0] = static_cast<int64>(static_cast<uint64>(src->i64[0]) << count);
        dst->i64[1] = static_cast<int64>(static_cast<uint64>(src->i64[1]) << count);
    }

    void SIMDInt64x2Operation::OpShiftRightByScalar(SIMDValue* dst, SIMDValue* src, int count)
    {
        count = count & SIMDUtils::SIMDGetShiftAmountMask(8);
        dst->i64[0] = src->i64[0] >> count;
        dst->i64[1] = src->i64[1] >> count;
    }

    void SIMDInt64x2Operation::OpShiftRightByScalarU(SIMDValue* dst, SIMDValue* src, int count)
    {
        count = count & SIMDUtils::SIMDGetShiftAmountMask(8);
        dst->i64[0] = static_cast<int64>(static_cast<uint64>(src->i64[0]) >> count);
        dst->i64[1] = static_cast<int64>(static_cast<uint64>(src->i64[1]) >> count);
    }

    void SIMDInt64x2Operation::OpReplaceLane(SIMDValue* dst, SIMDValue* src, int64 val, uint index)
    {
        dst->SetValue(*src);
        dst->i64[index] = val;
    }

    namespace
    {
        template <typename T>
        inline T WasmFloatCeil(T x)
        {
            if (x != x)
            {
                return x + x;
            }
            T r = std::ceil(x);
            return (r == static_cast<T>(0)) ? std::copysign(r, x) : r;
        }

        template <typename T>
        inline T WasmFloatFloor(T x)
        {
            if (x != x)
            {
                return x + x;
            }
            T r = std::floor(x);
            return (r == static_cast<T>(0)) ? std::copysign(r, x) : r;
        }

        template <typename T>
        inline T WasmFloatTrunc(T x)
        {
            if (x != x)
            {
                return x + x;
            }
            T r = std::trunc(x);
            return (r == static_cast<T>(0)) ? std::copysign(r, x) : r;
        }

        inline float WasmFloatNearest(float x)
        {
            if (x != x)
            {
                return x + x;
            }
            if (x == 0.0f || !std::isfinite(x) || std::fabs(x) >= 8388608.0f)
            {
                return x;
            }
            float u = std::ceil(x);
            float d = std::floor(x);
            float um = std::fabs(x - u);
            float dm = std::fabs(x - d);
            float r = (um < dm || (um == dm && std::fmod(u, 2.0f) == 0.0f)) ? u : d;
            return (r == 0.0f) ? std::copysign(r, x) : r;
        }

        inline double WasmFloatNearest(double x)
        {
            if (x != x)
            {
                return x + x;
            }
            if (x == 0.0 || !std::isfinite(x) || std::fabs(x) >= 4503599627370496.0)
            {
                return x;
            }
            double u = std::ceil(x);
            double d = std::floor(x);
            double um = std::fabs(x - u);
            double dm = std::fabs(x - d);
            double r = (um < dm || (um == dm && std::fmod(u, 2.0) == 0.0)) ? u : d;
            return (r == 0.0) ? std::copysign(r, x) : r;
        }

        template <typename SignedT, typename UnsignedT>
        inline SignedT WasmWrappingAbs(SignedT x)
        {
            return (x < 0) ? static_cast<SignedT>(static_cast<UnsignedT>(0) - static_cast<UnsignedT>(x)) : x;
        }

        inline int8 ClampToI8(int32 v)
        {
            if (v > 127) return 127;
            if (v < -128) return -128;
            return static_cast<int8>(v);
        }

        inline uint8 ClampToU8(int32 v)
        {
            if (v > 255) return 255;
            if (v < 0) return 0;
            return static_cast<uint8>(v);
        }

        inline int16 ClampToI16(int32 v)
        {
            if (v > 32767) return 32767;
            if (v < -32768) return -32768;
            return static_cast<int16>(v);
        }

        inline uint16 ClampToU16(int32 v)
        {
            if (v > 65535) return 65535;
            if (v < 0) return 0;
            return static_cast<uint16>(v);
        }
    }

    int32 WasmSimdOperation::OpBitMaskI16(const SIMDValue& v)
    {
        uint32 res = 0;
        for (uint i = 0; i < 16; ++i)
        {
            res |= static_cast<uint32>(v.u8[i] >> 7) << i;
        }
        return static_cast<int32>(res);
    }

    int32 WasmSimdOperation::OpBitMaskI8(const SIMDValue& v)
    {
        uint32 res = 0;
        for (uint i = 0; i < 8; ++i)
        {
            res |= static_cast<uint32>(v.u16[i] >> 15) << i;
        }
        return static_cast<int32>(res);
    }

    int32 WasmSimdOperation::OpBitMaskI4(const SIMDValue& v)
    {
        uint32 res = 0;
        for (uint i = 0; i < 4; ++i)
        {
            res |= (v.u32[i] >> 31) << i;
        }
        return static_cast<int32>(res);
    }

    int32 WasmSimdOperation::OpBitMaskI2(const SIMDValue& v)
    {
        uint32 res = 0;
        for (uint i = 0; i < 2; ++i)
        {
            res |= static_cast<uint32>(static_cast<uint64>(v.i64[i]) >> 63) << i;
        }
        return static_cast<int32>(res);
    }

    SIMDValue WasmSimdOperation::OpAbsI16(const SIMDValue& v)
    {
        SIMDValue result;
        for (uint i = 0; i < 16; ++i)
        {
            result.i8[i] = WasmWrappingAbs<int8, uint8>(v.i8[i]);
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpAbsI8(const SIMDValue& v)
    {
        SIMDValue result;
        for (uint i = 0; i < 8; ++i)
        {
            result.i16[i] = WasmWrappingAbs<int16, uint16>(v.i16[i]);
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpAbsI4(const SIMDValue& v)
    {
        SIMDValue result;
        for (uint i = 0; i < 4; ++i)
        {
            result.i32[i] = WasmWrappingAbs<int32, uint32>(v.i32[i]);
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpAbsI2(const SIMDValue& v)
    {
        SIMDValue result;
        for (uint i = 0; i < 2; ++i)
        {
            result.i64[i] = WasmWrappingAbs<int64, uint64>(v.i64[i]);
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpPopcntI16(const SIMDValue& v)
    {
        SIMDValue result;
        for (uint i = 0; i < 16; ++i)
        {
            uint8 b = v.u8[i];
            b = static_cast<uint8>(b - ((b >> 1) & 0x55u));
            b = static_cast<uint8>((b & 0x33u) + ((b >> 2) & 0x33u));
            result.u8[i] = static_cast<uint8>((b + (b >> 4)) & 0x0Fu);
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpExtendLowI16I8(const SIMDValue& v)
    {
        SIMDValue result;
        for (uint i = 0; i < 8; ++i)
        {
            result.i16[i] = static_cast<int16>(v.i8[i]);
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpExtendHighI16I8(const SIMDValue& v)
    {
        SIMDValue result;
        for (uint i = 0; i < 8; ++i)
        {
            result.i16[i] = static_cast<int16>(v.i8[i + 8]);
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpExtendLowU16I8(const SIMDValue& v)
    {
        SIMDValue result;
        for (uint i = 0; i < 8; ++i)
        {
            result.u16[i] = static_cast<uint16>(v.u8[i]);
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpExtendHighU16I8(const SIMDValue& v)
    {
        SIMDValue result;
        for (uint i = 0; i < 8; ++i)
        {
            result.u16[i] = static_cast<uint16>(v.u8[i + 8]);
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpExtendLowI8I4(const SIMDValue& v)
    {
        SIMDValue result;
        for (uint i = 0; i < 4; ++i)
        {
            result.i32[i] = static_cast<int32>(v.i16[i]);
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpExtendHighI8I4(const SIMDValue& v)
    {
        SIMDValue result;
        for (uint i = 0; i < 4; ++i)
        {
            result.i32[i] = static_cast<int32>(v.i16[i + 4]);
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpExtendLowU8I4(const SIMDValue& v)
    {
        SIMDValue result;
        for (uint i = 0; i < 4; ++i)
        {
            result.u32[i] = static_cast<uint32>(v.u16[i]);
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpExtendHighU8I4(const SIMDValue& v)
    {
        SIMDValue result;
        for (uint i = 0; i < 4; ++i)
        {
            result.u32[i] = static_cast<uint32>(v.u16[i + 4]);
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpExtendLowI4I2(const SIMDValue& v)
    {
        SIMDValue result;
        result.i64[0] = static_cast<int64>(v.i32[0]);
        result.i64[1] = static_cast<int64>(v.i32[1]);
        return result;
    }

    SIMDValue WasmSimdOperation::OpExtendHighI4I2(const SIMDValue& v)
    {
        SIMDValue result;
        result.i64[0] = static_cast<int64>(v.i32[2]);
        result.i64[1] = static_cast<int64>(v.i32[3]);
        return result;
    }

    SIMDValue WasmSimdOperation::OpExtendLowU4I2(const SIMDValue& v)
    {
        SIMDValue result;
        result.i64[0] = static_cast<int64>(static_cast<uint64>(v.u32[0]));
        result.i64[1] = static_cast<int64>(static_cast<uint64>(v.u32[1]));
        return result;
    }

    SIMDValue WasmSimdOperation::OpExtendHighU4I2(const SIMDValue& v)
    {
        SIMDValue result;
        result.i64[0] = static_cast<int64>(static_cast<uint64>(v.u32[2]));
        result.i64[1] = static_cast<int64>(static_cast<uint64>(v.u32[3]));
        return result;
    }

    SIMDValue WasmSimdOperation::OpExtAddPairwiseI16I8(const SIMDValue& v)
    {
        SIMDValue result;
        for (uint i = 0; i < 8; ++i)
        {
            result.i16[i] = static_cast<int16>(static_cast<int32>(v.i8[2 * i]) + static_cast<int32>(v.i8[2 * i + 1]));
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpExtAddPairwiseU16I8(const SIMDValue& v)
    {
        SIMDValue result;
        for (uint i = 0; i < 8; ++i)
        {
            result.u16[i] = static_cast<uint16>(static_cast<uint32>(v.u8[2 * i]) + static_cast<uint32>(v.u8[2 * i + 1]));
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpExtAddPairwiseI8I4(const SIMDValue& v)
    {
        SIMDValue result;
        for (uint i = 0; i < 4; ++i)
        {
            result.i32[i] = static_cast<int32>(v.i16[2 * i]) + static_cast<int32>(v.i16[2 * i + 1]);
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpExtAddPairwiseU8I4(const SIMDValue& v)
    {
        SIMDValue result;
        for (uint i = 0; i < 4; ++i)
        {
            result.u32[i] = static_cast<uint32>(v.u16[2 * i]) + static_cast<uint32>(v.u16[2 * i + 1]);
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpCeilF4(const SIMDValue& v)
    {
        SIMDValue result;
        for (uint i = 0; i < 4; ++i) result.f32[i] = WasmFloatCeil(v.f32[i]);
        return result;
    }

    SIMDValue WasmSimdOperation::OpFloorF4(const SIMDValue& v)
    {
        SIMDValue result;
        for (uint i = 0; i < 4; ++i) result.f32[i] = WasmFloatFloor(v.f32[i]);
        return result;
    }

    SIMDValue WasmSimdOperation::OpTruncF4(const SIMDValue& v)
    {
        SIMDValue result;
        for (uint i = 0; i < 4; ++i) result.f32[i] = WasmFloatTrunc(v.f32[i]);
        return result;
    }

    SIMDValue WasmSimdOperation::OpNearestF4(const SIMDValue& v)
    {
        SIMDValue result;
        for (uint i = 0; i < 4; ++i) result.f32[i] = WasmFloatNearest(v.f32[i]);
        return result;
    }

    SIMDValue WasmSimdOperation::OpCeilD2(const SIMDValue& v)
    {
        SIMDValue result;
        for (uint i = 0; i < 2; ++i) result.f64[i] = WasmFloatCeil(v.f64[i]);
        return result;
    }

    SIMDValue WasmSimdOperation::OpFloorD2(const SIMDValue& v)
    {
        SIMDValue result;
        for (uint i = 0; i < 2; ++i) result.f64[i] = WasmFloatFloor(v.f64[i]);
        return result;
    }

    SIMDValue WasmSimdOperation::OpTruncD2(const SIMDValue& v)
    {
        SIMDValue result;
        for (uint i = 0; i < 2; ++i) result.f64[i] = WasmFloatTrunc(v.f64[i]);
        return result;
    }

    SIMDValue WasmSimdOperation::OpNearestD2(const SIMDValue& v)
    {
        SIMDValue result;
        for (uint i = 0; i < 2; ++i) result.f64[i] = WasmFloatNearest(v.f64[i]);
        return result;
    }

    SIMDValue WasmSimdOperation::OpDemoteZeroD2F4(const SIMDValue& v)
    {
        SIMDValue result;
        result.f32[0] = static_cast<float>(v.f64[0]);
        result.f32[1] = static_cast<float>(v.f64[1]);
        result.u32[2] = 0;
        result.u32[3] = 0;
        return result;
    }

    SIMDValue WasmSimdOperation::OpPromoteLowF4D2(const SIMDValue& v)
    {
        SIMDValue result;
        result.f64[0] = static_cast<double>(v.f32[0]);
        result.f64[1] = static_cast<double>(v.f32[1]);
        return result;
    }

    SIMDValue WasmSimdOperation::OpTruncSatF4I4(const SIMDValue& v)
    {
        SIMDValue result;
        for (uint i = 0; i < 4; ++i)
        {
            float x = v.f32[i];
            if (x != x)
            {
                result.i32[i] = 0;
            }
            else if (x <= -2147483648.0f)
            {
                result.i32[i] = INT32_MIN;
            }
            else if (x >= 2147483648.0f)
            {
                result.i32[i] = INT32_MAX;
            }
            else
            {
                result.i32[i] = static_cast<int32>(x);
            }
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpTruncSatF4U4(const SIMDValue& v)
    {
        SIMDValue result;
        for (uint i = 0; i < 4; ++i)
        {
            float x = v.f32[i];
            if (x != x || x <= 0.0f)
            {
                result.u32[i] = 0;
            }
            else if (x >= 4294967296.0f)
            {
                result.u32[i] = UINT32_MAX;
            }
            else
            {
                result.u32[i] = static_cast<uint32>(x);
            }
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpTruncSatZeroD2I4(const SIMDValue& v)
    {
        SIMDValue result;
        for (uint i = 0; i < 2; ++i)
        {
            double x = v.f64[i];
            if (x != x)
            {
                result.i32[i] = 0;
            }
            else
            {
                double t = std::trunc(x);
                if (t <= -2147483648.0)
                {
                    result.i32[i] = INT32_MIN;
                }
                else if (t >= 2147483647.0)
                {
                    result.i32[i] = INT32_MAX;
                }
                else
                {
                    result.i32[i] = static_cast<int32>(t);
                }
            }
        }
        result.i32[2] = 0;
        result.i32[3] = 0;
        return result;
    }

    SIMDValue WasmSimdOperation::OpTruncSatZeroD2U4(const SIMDValue& v)
    {
        SIMDValue result;
        for (uint i = 0; i < 2; ++i)
        {
            double x = v.f64[i];
            if (x != x)
            {
                result.u32[i] = 0;
            }
            else
            {
                double t = std::trunc(x);
                if (t <= 0.0)
                {
                    result.u32[i] = 0;
                }
                else if (t >= 4294967295.0)
                {
                    result.u32[i] = UINT32_MAX;
                }
                else
                {
                    result.u32[i] = static_cast<uint32>(t);
                }
            }
        }
        result.u32[2] = 0;
        result.u32[3] = 0;
        return result;
    }

    SIMDValue WasmSimdOperation::OpConvertLowI4D2(const SIMDValue& v)
    {
        SIMDValue result;
        result.f64[0] = static_cast<double>(v.i32[0]);
        result.f64[1] = static_cast<double>(v.i32[1]);
        return result;
    }

    SIMDValue WasmSimdOperation::OpConvertLowU4D2(const SIMDValue& v)
    {
        SIMDValue result;
        result.f64[0] = static_cast<double>(v.u32[0]);
        result.f64[1] = static_cast<double>(v.u32[1]);
        return result;
    }

    SIMDValue WasmSimdOperation::OpSwizzleV8X16(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        for (uint i = 0; i < 16; ++i)
        {
            uint8 idx = b.u8[i];
            result.u8[i] = (idx < 16) ? a.u8[idx] : 0;
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpAndNot(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        for (uint i = 0; i < 4; ++i)
        {
            result.u32[i] = a.u32[i] & ~b.u32[i];
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpQ15MulrSatI8(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        for (uint i = 0; i < 8; ++i)
        {
            int32 prod = (static_cast<int32>(a.i16[i]) * static_cast<int32>(b.i16[i]) + 0x4000) >> 15;
            result.i16[i] = ClampToI16(prod);
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpMinI16(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        for (uint i = 0; i < 16; ++i) result.i8[i] = (a.i8[i] < b.i8[i]) ? a.i8[i] : b.i8[i];
        return result;
    }

    SIMDValue WasmSimdOperation::OpMinU16(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        for (uint i = 0; i < 16; ++i) result.u8[i] = (a.u8[i] < b.u8[i]) ? a.u8[i] : b.u8[i];
        return result;
    }

    SIMDValue WasmSimdOperation::OpMaxI16(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        for (uint i = 0; i < 16; ++i) result.i8[i] = (a.i8[i] > b.i8[i]) ? a.i8[i] : b.i8[i];
        return result;
    }

    SIMDValue WasmSimdOperation::OpMaxU16(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        for (uint i = 0; i < 16; ++i) result.u8[i] = (a.u8[i] > b.u8[i]) ? a.u8[i] : b.u8[i];
        return result;
    }

    SIMDValue WasmSimdOperation::OpMinI8(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        for (uint i = 0; i < 8; ++i) result.i16[i] = (a.i16[i] < b.i16[i]) ? a.i16[i] : b.i16[i];
        return result;
    }

    SIMDValue WasmSimdOperation::OpMinU8(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        for (uint i = 0; i < 8; ++i) result.u16[i] = (a.u16[i] < b.u16[i]) ? a.u16[i] : b.u16[i];
        return result;
    }

    SIMDValue WasmSimdOperation::OpMaxI8(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        for (uint i = 0; i < 8; ++i) result.i16[i] = (a.i16[i] > b.i16[i]) ? a.i16[i] : b.i16[i];
        return result;
    }

    SIMDValue WasmSimdOperation::OpMaxU8(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        for (uint i = 0; i < 8; ++i) result.u16[i] = (a.u16[i] > b.u16[i]) ? a.u16[i] : b.u16[i];
        return result;
    }

    SIMDValue WasmSimdOperation::OpMinI4(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        for (uint i = 0; i < 4; ++i) result.i32[i] = (a.i32[i] < b.i32[i]) ? a.i32[i] : b.i32[i];
        return result;
    }

    SIMDValue WasmSimdOperation::OpMinU4(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        for (uint i = 0; i < 4; ++i) result.u32[i] = (a.u32[i] < b.u32[i]) ? a.u32[i] : b.u32[i];
        return result;
    }

    SIMDValue WasmSimdOperation::OpMaxI4(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        for (uint i = 0; i < 4; ++i) result.i32[i] = (a.i32[i] > b.i32[i]) ? a.i32[i] : b.i32[i];
        return result;
    }

    SIMDValue WasmSimdOperation::OpMaxU4(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        for (uint i = 0; i < 4; ++i) result.u32[i] = (a.u32[i] > b.u32[i]) ? a.u32[i] : b.u32[i];
        return result;
    }

    SIMDValue WasmSimdOperation::OpAvgrU16(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        for (uint i = 0; i < 16; ++i)
        {
            result.u8[i] = static_cast<uint8>((static_cast<uint32>(a.u8[i]) + static_cast<uint32>(b.u8[i]) + 1u) >> 1);
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpAvgrU8(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        for (uint i = 0; i < 8; ++i)
        {
            result.u16[i] = static_cast<uint16>((static_cast<uint32>(a.u16[i]) + static_cast<uint32>(b.u16[i]) + 1u) >> 1);
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpNarrowI8I16(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        for (uint i = 0; i < 8; ++i)
        {
            result.i8[i] = ClampToI8(a.i16[i]);
            result.i8[i + 8] = ClampToI8(b.i16[i]);
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpNarrowI8U16(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        for (uint i = 0; i < 8; ++i)
        {
            result.u8[i] = ClampToU8(a.i16[i]);
            result.u8[i + 8] = ClampToU8(b.i16[i]);
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpNarrowI4I8(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        for (uint i = 0; i < 4; ++i)
        {
            result.i16[i] = ClampToI16(a.i32[i]);
            result.i16[i + 4] = ClampToI16(b.i32[i]);
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpNarrowI4U8(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        for (uint i = 0; i < 4; ++i)
        {
            result.u16[i] = ClampToU16(a.i32[i]);
            result.u16[i + 4] = ClampToU16(b.i32[i]);
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpDotI8I4(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        for (uint i = 0; i < 4; ++i)
        {
            uint32 p0 = static_cast<uint32>(static_cast<int32>(a.i16[2 * i]) * static_cast<int32>(b.i16[2 * i]));
            uint32 p1 = static_cast<uint32>(static_cast<int32>(a.i16[2 * i + 1]) * static_cast<int32>(b.i16[2 * i + 1]));
            result.u32[i] = p0 + p1;
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpExtMulLowI16I8(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        for (uint i = 0; i < 8; ++i)
        {
            result.i16[i] = static_cast<int16>(static_cast<int32>(a.i8[i]) * static_cast<int32>(b.i8[i]));
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpExtMulHighI16I8(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        for (uint i = 0; i < 8; ++i)
        {
            result.i16[i] = static_cast<int16>(static_cast<int32>(a.i8[i + 8]) * static_cast<int32>(b.i8[i + 8]));
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpExtMulLowU16I8(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        for (uint i = 0; i < 8; ++i)
        {
            result.u16[i] = static_cast<uint16>(static_cast<uint32>(a.u8[i]) * static_cast<uint32>(b.u8[i]));
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpExtMulHighU16I8(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        for (uint i = 0; i < 8; ++i)
        {
            result.u16[i] = static_cast<uint16>(static_cast<uint32>(a.u8[i + 8]) * static_cast<uint32>(b.u8[i + 8]));
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpExtMulLowI8I4(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        for (uint i = 0; i < 4; ++i)
        {
            result.i32[i] = static_cast<int32>(a.i16[i]) * static_cast<int32>(b.i16[i]);
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpExtMulHighI8I4(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        for (uint i = 0; i < 4; ++i)
        {
            result.i32[i] = static_cast<int32>(a.i16[i + 4]) * static_cast<int32>(b.i16[i + 4]);
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpExtMulLowU8I4(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        for (uint i = 0; i < 4; ++i)
        {
            result.u32[i] = static_cast<uint32>(a.u16[i]) * static_cast<uint32>(b.u16[i]);
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpExtMulHighU8I4(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        for (uint i = 0; i < 4; ++i)
        {
            result.u32[i] = static_cast<uint32>(a.u16[i + 4]) * static_cast<uint32>(b.u16[i + 4]);
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpExtMulLowI4I2(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        result.i64[0] = static_cast<int64>(static_cast<uint64>(static_cast<int64>(a.i32[0])) * static_cast<uint64>(static_cast<int64>(b.i32[0])));
        result.i64[1] = static_cast<int64>(static_cast<uint64>(static_cast<int64>(a.i32[1])) * static_cast<uint64>(static_cast<int64>(b.i32[1])));
        return result;
    }

    SIMDValue WasmSimdOperation::OpExtMulHighI4I2(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        result.i64[0] = static_cast<int64>(static_cast<uint64>(static_cast<int64>(a.i32[2])) * static_cast<uint64>(static_cast<int64>(b.i32[2])));
        result.i64[1] = static_cast<int64>(static_cast<uint64>(static_cast<int64>(a.i32[3])) * static_cast<uint64>(static_cast<int64>(b.i32[3])));
        return result;
    }

    SIMDValue WasmSimdOperation::OpExtMulLowU4I2(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        result.i64[0] = static_cast<int64>(static_cast<uint64>(a.u32[0]) * static_cast<uint64>(b.u32[0]));
        result.i64[1] = static_cast<int64>(static_cast<uint64>(a.u32[1]) * static_cast<uint64>(b.u32[1]));
        return result;
    }

    SIMDValue WasmSimdOperation::OpExtMulHighU4I2(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        result.i64[0] = static_cast<int64>(static_cast<uint64>(a.u32[2]) * static_cast<uint64>(b.u32[2]));
        result.i64[1] = static_cast<int64>(static_cast<uint64>(a.u32[3]) * static_cast<uint64>(b.u32[3]));
        return result;
    }

    SIMDValue WasmSimdOperation::OpMulI2(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        result.i64[0] = static_cast<int64>(static_cast<uint64>(a.i64[0]) * static_cast<uint64>(b.i64[0]));
        result.i64[1] = static_cast<int64>(static_cast<uint64>(a.i64[1]) * static_cast<uint64>(b.i64[1]));
        return result;
    }

    SIMDValue WasmSimdOperation::OpEqI2(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        result.i64[0] = (a.i64[0] == b.i64[0]) ? -1LL : 0LL;
        result.i64[1] = (a.i64[1] == b.i64[1]) ? -1LL : 0LL;
        return result;
    }

    SIMDValue WasmSimdOperation::OpNeqI2(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        result.i64[0] = (a.i64[0] != b.i64[0]) ? -1LL : 0LL;
        result.i64[1] = (a.i64[1] != b.i64[1]) ? -1LL : 0LL;
        return result;
    }

    SIMDValue WasmSimdOperation::OpLtI2(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        result.i64[0] = (a.i64[0] < b.i64[0]) ? -1LL : 0LL;
        result.i64[1] = (a.i64[1] < b.i64[1]) ? -1LL : 0LL;
        return result;
    }

    SIMDValue WasmSimdOperation::OpGtI2(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        result.i64[0] = (a.i64[0] > b.i64[0]) ? -1LL : 0LL;
        result.i64[1] = (a.i64[1] > b.i64[1]) ? -1LL : 0LL;
        return result;
    }

    SIMDValue WasmSimdOperation::OpLtEqI2(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        result.i64[0] = (a.i64[0] <= b.i64[0]) ? -1LL : 0LL;
        result.i64[1] = (a.i64[1] <= b.i64[1]) ? -1LL : 0LL;
        return result;
    }

    SIMDValue WasmSimdOperation::OpGtEqI2(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        result.i64[0] = (a.i64[0] >= b.i64[0]) ? -1LL : 0LL;
        result.i64[1] = (a.i64[1] >= b.i64[1]) ? -1LL : 0LL;
        return result;
    }

    SIMDValue WasmSimdOperation::OpPMinF4(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        for (uint i = 0; i < 4; ++i)
        {
            result.f32[i] = (b.f32[i] < a.f32[i]) ? b.f32[i] : a.f32[i];
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpPMaxF4(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        for (uint i = 0; i < 4; ++i)
        {
            result.f32[i] = (a.f32[i] < b.f32[i]) ? b.f32[i] : a.f32[i];
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpPMinD2(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        for (uint i = 0; i < 2; ++i)
        {
            result.f64[i] = (b.f64[i] < a.f64[i]) ? b.f64[i] : a.f64[i];
        }
        return result;
    }

    SIMDValue WasmSimdOperation::OpPMaxD2(const SIMDValue& a, const SIMDValue& b)
    {
        SIMDValue result;
        for (uint i = 0; i < 2; ++i)
        {
            result.f64[i] = (a.f64[i] < b.f64[i]) ? b.f64[i] : a.f64[i];
        }
        return result;
    }

    void WasmSimdOperation::JitUnary(SIMDValue* dst, const SIMDValue* src, uint32 opcode)
    {
#ifdef ENABLE_WASM_SIMD
        const SIMDValue& v = *src;
        switch (static_cast<Js::OpCode>(opcode))
        {
        case Js::OpCode::Simd128_Abs_I16: *dst = OpAbsI16(v); return;
        case Js::OpCode::Simd128_Abs_I8: *dst = OpAbsI8(v); return;
        case Js::OpCode::Simd128_Abs_I4: *dst = OpAbsI4(v); return;
        case Js::OpCode::Simd128_Abs_I2: *dst = OpAbsI2(v); return;
        case Js::OpCode::Simd128_Popcnt_I16: *dst = OpPopcntI16(v); return;
        case Js::OpCode::Simd128_ExtendLow_I16_I8: *dst = OpExtendLowI16I8(v); return;
        case Js::OpCode::Simd128_ExtendHigh_I16_I8: *dst = OpExtendHighI16I8(v); return;
        case Js::OpCode::Simd128_ExtendLow_U16_I8: *dst = OpExtendLowU16I8(v); return;
        case Js::OpCode::Simd128_ExtendHigh_U16_I8: *dst = OpExtendHighU16I8(v); return;
        case Js::OpCode::Simd128_ExtendLow_I8_I4: *dst = OpExtendLowI8I4(v); return;
        case Js::OpCode::Simd128_ExtendHigh_I8_I4: *dst = OpExtendHighI8I4(v); return;
        case Js::OpCode::Simd128_ExtendLow_U8_I4: *dst = OpExtendLowU8I4(v); return;
        case Js::OpCode::Simd128_ExtendHigh_U8_I4: *dst = OpExtendHighU8I4(v); return;
        case Js::OpCode::Simd128_ExtendLow_I4_I2: *dst = OpExtendLowI4I2(v); return;
        case Js::OpCode::Simd128_ExtendHigh_I4_I2: *dst = OpExtendHighI4I2(v); return;
        case Js::OpCode::Simd128_ExtendLow_U4_I2: *dst = OpExtendLowU4I2(v); return;
        case Js::OpCode::Simd128_ExtendHigh_U4_I2: *dst = OpExtendHighU4I2(v); return;
        case Js::OpCode::Simd128_ExtAddPairwise_I16_I8: *dst = OpExtAddPairwiseI16I8(v); return;
        case Js::OpCode::Simd128_ExtAddPairwise_U16_I8: *dst = OpExtAddPairwiseU16I8(v); return;
        case Js::OpCode::Simd128_ExtAddPairwise_I8_I4: *dst = OpExtAddPairwiseI8I4(v); return;
        case Js::OpCode::Simd128_ExtAddPairwise_U8_I4: *dst = OpExtAddPairwiseU8I4(v); return;
        case Js::OpCode::Simd128_Ceil_F4: *dst = OpCeilF4(v); return;
        case Js::OpCode::Simd128_Floor_F4: *dst = OpFloorF4(v); return;
        case Js::OpCode::Simd128_Trunc_F4: *dst = OpTruncF4(v); return;
        case Js::OpCode::Simd128_Nearest_F4: *dst = OpNearestF4(v); return;
        case Js::OpCode::Simd128_Ceil_D2: *dst = OpCeilD2(v); return;
        case Js::OpCode::Simd128_Floor_D2: *dst = OpFloorD2(v); return;
        case Js::OpCode::Simd128_Trunc_D2: *dst = OpTruncD2(v); return;
        case Js::OpCode::Simd128_Nearest_D2: *dst = OpNearestD2(v); return;
        case Js::OpCode::Simd128_DemoteZero_D2_F4: *dst = OpDemoteZeroD2F4(v); return;
        case Js::OpCode::Simd128_PromoteLow_F4_D2: *dst = OpPromoteLowF4D2(v); return;
        case Js::OpCode::Simd128_TruncSat_F4_I4: *dst = OpTruncSatF4I4(v); return;
        case Js::OpCode::Simd128_TruncSat_F4_U4: *dst = OpTruncSatF4U4(v); return;
        case Js::OpCode::Simd128_TruncSatZero_D2_I4: *dst = OpTruncSatZeroD2I4(v); return;
        case Js::OpCode::Simd128_TruncSatZero_D2_U4: *dst = OpTruncSatZeroD2U4(v); return;
        case Js::OpCode::Simd128_ConvertLow_I4_D2: *dst = OpConvertLowI4D2(v); return;
        case Js::OpCode::Simd128_ConvertLow_U4_D2: *dst = OpConvertLowU4D2(v); return;
        default:
            AssertMsg(UNREACHED, "Unexpected WasmSimdOperation::JitUnary opcode");
            dst->Zero();
            return;
        }
#else
        UNREFERENCED_PARAMETER(dst);
        UNREFERENCED_PARAMETER(src);
        UNREFERENCED_PARAMETER(opcode);
        AssertMsg(UNREACHED, "WasmSimdOperation::JitUnary called without ENABLE_WASM_SIMD");
#endif
    }

    void WasmSimdOperation::JitBinary(SIMDValue* dst, const SIMDValue* src1, const SIMDValue* src2, uint32 opcode)
    {
#ifdef ENABLE_WASM_SIMD
        const SIMDValue& a = *src1;
        const SIMDValue& b = *src2;
        switch (static_cast<Js::OpCode>(opcode))
        {
        case Js::OpCode::Simd128_Swizzle_V8X16: *dst = OpSwizzleV8X16(a, b); return;
        case Js::OpCode::Simd128_AndNot_I4: *dst = OpAndNot(a, b); return;
        case Js::OpCode::Simd128_Q15MulrSat_I8: *dst = OpQ15MulrSatI8(a, b); return;
        case Js::OpCode::Simd128_Min_I16: *dst = OpMinI16(a, b); return;
        case Js::OpCode::Simd128_Min_U16: *dst = OpMinU16(a, b); return;
        case Js::OpCode::Simd128_Max_I16: *dst = OpMaxI16(a, b); return;
        case Js::OpCode::Simd128_Max_U16: *dst = OpMaxU16(a, b); return;
        case Js::OpCode::Simd128_Min_I8: *dst = OpMinI8(a, b); return;
        case Js::OpCode::Simd128_Min_U8: *dst = OpMinU8(a, b); return;
        case Js::OpCode::Simd128_Max_I8: *dst = OpMaxI8(a, b); return;
        case Js::OpCode::Simd128_Max_U8: *dst = OpMaxU8(a, b); return;
        case Js::OpCode::Simd128_Min_I4: *dst = OpMinI4(a, b); return;
        case Js::OpCode::Simd128_Min_U4: *dst = OpMinU4(a, b); return;
        case Js::OpCode::Simd128_Max_I4: *dst = OpMaxI4(a, b); return;
        case Js::OpCode::Simd128_Max_U4: *dst = OpMaxU4(a, b); return;
        case Js::OpCode::Simd128_Avgr_U16: *dst = OpAvgrU16(a, b); return;
        case Js::OpCode::Simd128_Avgr_U8: *dst = OpAvgrU8(a, b); return;
        case Js::OpCode::Simd128_Narrow_I8_I16: *dst = OpNarrowI8I16(a, b); return;
        case Js::OpCode::Simd128_Narrow_I8_U16: *dst = OpNarrowI8U16(a, b); return;
        case Js::OpCode::Simd128_Narrow_I4_I8: *dst = OpNarrowI4I8(a, b); return;
        case Js::OpCode::Simd128_Narrow_I4_U8: *dst = OpNarrowI4U8(a, b); return;
        case Js::OpCode::Simd128_Dot_I8_I4: *dst = OpDotI8I4(a, b); return;
        case Js::OpCode::Simd128_ExtMulLow_I16_I8: *dst = OpExtMulLowI16I8(a, b); return;
        case Js::OpCode::Simd128_ExtMulHigh_I16_I8: *dst = OpExtMulHighI16I8(a, b); return;
        case Js::OpCode::Simd128_ExtMulLow_U16_I8: *dst = OpExtMulLowU16I8(a, b); return;
        case Js::OpCode::Simd128_ExtMulHigh_U16_I8: *dst = OpExtMulHighU16I8(a, b); return;
        case Js::OpCode::Simd128_ExtMulLow_I8_I4: *dst = OpExtMulLowI8I4(a, b); return;
        case Js::OpCode::Simd128_ExtMulHigh_I8_I4: *dst = OpExtMulHighI8I4(a, b); return;
        case Js::OpCode::Simd128_ExtMulLow_U8_I4: *dst = OpExtMulLowU8I4(a, b); return;
        case Js::OpCode::Simd128_ExtMulHigh_U8_I4: *dst = OpExtMulHighU8I4(a, b); return;
        case Js::OpCode::Simd128_ExtMulLow_I4_I2: *dst = OpExtMulLowI4I2(a, b); return;
        case Js::OpCode::Simd128_ExtMulHigh_I4_I2: *dst = OpExtMulHighI4I2(a, b); return;
        case Js::OpCode::Simd128_ExtMulLow_U4_I2: *dst = OpExtMulLowU4I2(a, b); return;
        case Js::OpCode::Simd128_ExtMulHigh_U4_I2: *dst = OpExtMulHighU4I2(a, b); return;
        case Js::OpCode::Simd128_Mul_I2: *dst = OpMulI2(a, b); return;
        case Js::OpCode::Simd128_Eq_I2: *dst = OpEqI2(a, b); return;
        case Js::OpCode::Simd128_Neq_I2: *dst = OpNeqI2(a, b); return;
        case Js::OpCode::Simd128_Lt_I2: *dst = OpLtI2(a, b); return;
        case Js::OpCode::Simd128_Gt_I2: *dst = OpGtI2(a, b); return;
        case Js::OpCode::Simd128_LtEq_I2: *dst = OpLtEqI2(a, b); return;
        case Js::OpCode::Simd128_GtEq_I2: *dst = OpGtEqI2(a, b); return;
        case Js::OpCode::Simd128_PMin_F4: *dst = OpPMinF4(a, b); return;
        case Js::OpCode::Simd128_PMax_F4: *dst = OpPMaxF4(a, b); return;
        case Js::OpCode::Simd128_PMin_D2: *dst = OpPMinD2(a, b); return;
        case Js::OpCode::Simd128_PMax_D2: *dst = OpPMaxD2(a, b); return;
        case Js::OpCode::Simd128_Min_F4: *dst = SIMDFloat32x4Operation::OpMin(a, b); return;
        case Js::OpCode::Simd128_Max_F4: *dst = SIMDFloat32x4Operation::OpMax(a, b); return;
        case Js::OpCode::Simd128_Min_D2: *dst = SIMDFloat64x2Operation::OpMin(a, b); return;
        case Js::OpCode::Simd128_Max_D2: *dst = SIMDFloat64x2Operation::OpMax(a, b); return;
        default:
            AssertMsg(UNREACHED, "Unexpected WasmSimdOperation::JitBinary opcode");
            dst->Zero();
            return;
        }
#else
        UNREFERENCED_PARAMETER(dst);
        UNREFERENCED_PARAMETER(src1);
        UNREFERENCED_PARAMETER(src2);
        UNREFERENCED_PARAMETER(opcode);
        AssertMsg(UNREACHED, "WasmSimdOperation::JitBinary called without ENABLE_WASM_SIMD");
#endif
    }

    int32 WasmSimdOperation::JitIntResult(const SIMDValue* src, uint32 opcode)
    {
#ifdef ENABLE_WASM_SIMD
        const SIMDValue& v = *src;
        switch (static_cast<Js::OpCode>(opcode))
        {
        case Js::OpCode::Simd128_BitMask_I16: return OpBitMaskI16(v);
        case Js::OpCode::Simd128_BitMask_I8: return OpBitMaskI8(v);
        case Js::OpCode::Simd128_BitMask_I4: return OpBitMaskI4(v);
        case Js::OpCode::Simd128_BitMask_I2: return OpBitMaskI2(v);
        default:
            AssertMsg(UNREACHED, "Unexpected WasmSimdOperation::JitIntResult opcode");
            return 0;
        }
#else
        UNREFERENCED_PARAMETER(src);
        UNREFERENCED_PARAMETER(opcode);
        AssertMsg(UNREACHED, "WasmSimdOperation::JitIntResult called without ENABLE_WASM_SIMD");
        return 0;
#endif
    }
}
