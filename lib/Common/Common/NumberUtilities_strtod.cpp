//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#include "CommonCommonPch.h"
#include "DataStructures/BigUInt.h"
#include "Dragonbox.h"
#include "../../ZigCodec/strtod.h"

namespace Js
{
static const int kcbMaxRgb = 50;

// Small powers of ten. These are all the powers of ten that have an exact
// representation in IEEE double precision format.
static const double g_rgdblTens[] =
{
    1e00, 1e01, 1e02, 1e03, 1e04, 1e05, 1e06, 1e07, 1e08, 1e09,
    1e10, 1e11, 1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19,
    1e20, 1e21, 1e22, 1e23, 1e24, 1e25, 1e26, 1e27, 1e28
};

static inline char16 ToDigit(int32 wVal)
{
    //return reinterpret_cast<char16>((wVal < 10) ? '0' + (ushort) wVal : 'a' - 10 + (ushort) wVal);
    return (ushort)((wVal < 10) ? '0' + (ushort) wVal : 'a' - 10 + (ushort) wVal);
}

/***************************************************************************
Big floating point number.
***************************************************************************/
struct BIGNUM
{
    // WARNING: some asm code below assumes the ordering of these fields.
    uint32 m_lu0;
    uint32 m_lu1;
    uint32 m_lu2;
    int m_wExp;

    // This is a bound on the absolute value of the error. It is based at
    // one bit before the least significant bit of m_lu0.
    uint32 m_luError;

    // Test to see if the num is zero. This works even if we're not normalized.
    BOOL FZero(void)
    { return m_lu2 == 0 && m_lu1 == 0 && m_lu0 == 0; }

    // Normalize the big number - make sure the high bit is 1 or
    // everything is zero (including the exponent).
    void Normalize(void);

    // Multiply by a BIGNUM
    void Mul(const BIGNUM *pnumOp);

    // Lop off the integer part and return it.
    uint32 LuMod1(void)
    {
        if (m_wExp <= 0)
            return 0;
        Assert(m_wExp <= 32);
        uint32 luT = m_lu2 >> (32 - m_wExp);
        m_lu2 &= 0x7FFFFFFF >> (m_wExp - 1);
        Normalize();
        return luT;
    }

    // If m_luError is not zero, add it and set m_luError to zero.
    void MakeUpperBound(void)
    {
        Assert(m_luError < 0xFFFFFFFF);
        uint32 luT = (m_luError + 1) >> 1;

        if (luT &&
            Js::NumberUtilities::AddLu(&m_lu0, luT) &&
            Js::NumberUtilities::AddLu(&m_lu1, 1) &&
            Js::NumberUtilities::AddLu(&m_lu2, 1))
        {
            Assert(m_lu2 == 0);
            Assert(m_lu1 == 0);
            m_lu2 = 0x80000000;
            m_lu0 = (m_lu0 >> 1) + (m_lu0 & 1);
            m_wExp++;
        }
        m_luError = 0;
    }

    // If m_luError is not zero, subtract it and set m_luError to zero.
    void MakeLowerBound(void)
    {
        Assert(m_luError < 0xFFFFFFFF);
        uint32 luT = (m_luError + 1) >> 1;

        if (luT &&
            !Js::NumberUtilities::AddLu(&m_lu0, (uint32)-(int32)luT) &&
            !Js::NumberUtilities::AddLu(&m_lu1, 0xFFFFFFFF))
        {
            Js::NumberUtilities::AddLu(&m_lu2, 0xFFFFFFFF);
            if (0 == (0x80000000 & m_lu2))
                Normalize();
        }
        m_luError = 0;
    }
};


// Positive powers of 10 to 96 bits precision.
static const BIGNUM g_rgnumPos[46] =
{
    { 0x00000000, 0x00000000, 0xA0000000,     4, 0 }, // 10^1
    { 0x00000000, 0x00000000, 0xC8000000,     7, 0 }, // 10^2
    { 0x00000000, 0x00000000, 0xFA000000,    10, 0 }, // 10^3
    { 0x00000000, 0x00000000, 0x9C400000,    14, 0 }, // 10^4
    { 0x00000000, 0x00000000, 0xC3500000,    17, 0 }, // 10^5
    { 0x00000000, 0x00000000, 0xF4240000,    20, 0 }, // 10^6
    { 0x00000000, 0x00000000, 0x98968000,    24, 0 }, // 10^7
    { 0x00000000, 0x00000000, 0xBEBC2000,    27, 0 }, // 10^8
    { 0x00000000, 0x00000000, 0xEE6B2800,    30, 0 }, // 10^9
    { 0x00000000, 0x00000000, 0x9502F900,    34, 0 }, // 10^10
    { 0x00000000, 0x00000000, 0xBA43B740,    37, 0 }, // 10^11
    { 0x00000000, 0x00000000, 0xE8D4A510,    40, 0 }, // 10^12
    { 0x00000000, 0x00000000, 0x9184E72A,    44, 0 }, // 10^13
    { 0x00000000, 0x80000000, 0xB5E620F4,    47, 0 }, // 10^14
    { 0x00000000, 0xA0000000, 0xE35FA931,    50, 0 }, // 10^15
    { 0x00000000, 0x04000000, 0x8E1BC9BF,    54, 0 }, // 10^16
    { 0x00000000, 0xC5000000, 0xB1A2BC2E,    57, 0 }, // 10^17
    { 0x00000000, 0x76400000, 0xDE0B6B3A,    60, 0 }, // 10^18
    { 0x00000000, 0x89E80000, 0x8AC72304,    64, 0 }, // 10^19
    { 0x00000000, 0xAC620000, 0xAD78EBC5,    67, 0 }, // 10^20
    { 0x00000000, 0x177A8000, 0xD8D726B7,    70, 0 }, // 10^21
    { 0x00000000, 0x6EAC9000, 0x87867832,    74, 0 }, // 10^22
    { 0x00000000, 0x0A57B400, 0xA968163F,    77, 0 }, // 10^23
    { 0x00000000, 0xCCEDA100, 0xD3C21BCE,    80, 0 }, // 10^24
    { 0x00000000, 0x401484A0, 0x84595161,    84, 0 }, // 10^25
    { 0x00000000, 0x9019A5C8, 0xA56FA5B9,    87, 0 }, // 10^26
    { 0x00000000, 0xF4200F3A, 0xCECB8F27,    90, 0 }, // 10^27
    { 0x40000000, 0xF8940984, 0x813F3978,    94, 0 }, // 10^28
    { 0x50000000, 0x36B90BE5, 0xA18F07D7,    97, 0 }, // 10^29
    { 0xA4000000, 0x04674EDE, 0xC9F2C9CD,   100, 0 }, // 10^30
    { 0x4D000000, 0x45812296, 0xFC6F7C40,   103, 0 }, // 10^31
    { 0xF0200000, 0x2B70B59D, 0x9DC5ADA8,   107, 0 }, // 10^32
    { 0x3CBF6B72, 0xFFCFA6D5, 0xC2781F49,   213, 1 }, // 10^64   (rounded up)
    { 0xC5CFE94F, 0xC59B14A2, 0xEFB3AB16,   319, 1 }, // 10^96   (rounded up)
    { 0xC66F336C, 0x80E98CDF, 0x93BA47C9,   426, 1 }, // 10^128
    { 0x577B986B, 0x7FE617AA, 0xB616A12B,   532, 1 }, // 10^160
    { 0x85BBE254, 0x3927556A, 0xE070F78D,   638, 1 }, // 10^192  (rounded up)
    { 0x82BD6B71, 0xE33CC92F, 0x8A5296FF,   745, 1 }, // 10^224  (rounded up)
    { 0xDDBB901C, 0x9DF9DE8D, 0xAA7EEBFB,   851, 1 }, // 10^256  (rounded up)
    { 0x73832EEC, 0x5C6A2F8C, 0xD226FC19,   957, 1 }, // 10^288
    { 0xE6A11583, 0xF2CCE375, 0x81842F29,  1064, 1 }, // 10^320
    { 0x5EBF18B7, 0xDB900AD2, 0x9FA42700,  1170, 1 }, // 10^352  (rounded up)
    { 0x1027FFF5, 0xAEF8AA17, 0xC4C5E310,  1276, 1 }, // 10^384
    { 0xB5E54F71, 0xE9B09C58, 0xF28A9C07,  1382, 1 }, // 10^416
    { 0xA7EA9C88, 0xEBF7F3D3, 0x957A4AE1,  1489, 1 }, // 10^448
    { 0x7DF40A74, 0x0795A262, 0xB83ED8DC,  1595, 1 }, // 10^480
};

// Negative powers of 10 to 96 bits precision.
static const BIGNUM g_rgnumNeg[46] =
{
    { 0xCCCCCCCD, 0xCCCCCCCC, 0xCCCCCCCC,    -3, 1 }, // 10^-1   (rounded up)
    { 0x3D70A3D7, 0x70A3D70A, 0xA3D70A3D,    -6, 1 }, // 10^-2
    { 0x645A1CAC, 0x8D4FDF3B, 0x83126E97,    -9, 1 }, // 10^-3
    { 0xD3C36113, 0xE219652B, 0xD1B71758,   -13, 1 }, // 10^-4
    { 0x0FCF80DC, 0x1B478423, 0xA7C5AC47,   -16, 1 }, // 10^-5
    { 0xA63F9A4A, 0xAF6C69B5, 0x8637BD05,   -19, 1 }, // 10^-6   (rounded up)
    { 0x3D329076, 0xE57A42BC, 0xD6BF94D5,   -23, 1 }, // 10^-7
    { 0xFDC20D2B, 0x8461CEFC, 0xABCC7711,   -26, 1 }, // 10^-8
    { 0x31680A89, 0x36B4A597, 0x89705F41,   -29, 1 }, // 10^-9   (rounded up)
    { 0xB573440E, 0xBDEDD5BE, 0xDBE6FECE,   -33, 1 }, // 10^-10
    { 0xF78F69A5, 0xCB24AAFE, 0xAFEBFF0B,   -36, 1 }, // 10^-11
    { 0xF93F87B7, 0x6F5088CB, 0x8CBCCC09,   -39, 1 }, // 10^-12
    { 0x2865A5F2, 0x4BB40E13, 0xE12E1342,   -43, 1 }, // 10^-13
    { 0x538484C2, 0x095CD80F, 0xB424DC35,   -46, 1 }, // 10^-14  (rounded up)
    { 0x0F9D3701, 0x3AB0ACD9, 0x901D7CF7,   -49, 1 }, // 10^-15
    { 0x4C2EBE68, 0xC44DE15B, 0xE69594BE,   -53, 1 }, // 10^-16
    { 0x09BEFEBA, 0x36A4B449, 0xB877AA32,   -56, 1 }, // 10^-17  (rounded up)
    { 0x3AFF322E, 0x921D5D07, 0x9392EE8E,   -59, 1 }, // 10^-18
    { 0x2B31E9E4, 0xB69561A5, 0xEC1E4A7D,   -63, 1 }, // 10^-19  (rounded up)
    { 0x88F4BB1D, 0x92111AEA, 0xBCE50864,   -66, 1 }, // 10^-20  (rounded up)
    { 0xD3F6FC17, 0x74DA7BEE, 0x971DA050,   -69, 1 }, // 10^-21  (rounded up)
    { 0x5324C68B, 0xBAF72CB1, 0xF1C90080,   -73, 1 }, // 10^-22
    { 0x75B7053C, 0x95928A27, 0xC16D9A00,   -76, 1 }, // 10^-23
    { 0xC4926A96, 0x44753B52, 0x9ABE14CD,   -79, 1 }, // 10^-24
    { 0x3A83DDBE, 0xD3EEC551, 0xF79687AE,   -83, 1 }, // 10^-25  (rounded up)
    { 0x95364AFE, 0x76589DDA, 0xC6120625,   -86, 1 }, // 10^-26
    { 0x775EA265, 0x91E07E48, 0x9E74D1B7,   -89, 1 }, // 10^-27  (rounded up)
    { 0x8BCA9D6E, 0x8300CA0D, 0xFD87B5F2,   -93, 1 }, // 10^-28
    { 0x096EE458, 0x359A3B3E, 0xCAD2F7F5,   -96, 1 }, // 10^-29
    { 0xA125837A, 0x5E14FC31, 0xA2425FF7,   -99, 1 }, // 10^-30  (rounded up)
    { 0x80EACF95, 0x4B43FCF4, 0x81CEB32C,  -102, 1 }, // 10^-31  (rounded up)
    { 0x67DE18EE, 0x453994BA, 0xCFB11EAD,  -106, 1 }, // 10^-32  (rounded up)
    { 0x3F2398D7, 0xA539E9A5, 0xA87FEA27,  -212, 1 }, // 10^-64
    { 0x11DBCB02, 0xFD75539B, 0x88B402F7,  -318, 1 }, // 10^-96
    { 0xAC7CB3F7, 0x64BCE4A0, 0xDDD0467C,  -425, 1 }, // 10^-128 (rounded up)
    { 0x59ED2167, 0xDB73A093, 0xB3F4E093,  -531, 1 }, // 10^-160
    { 0x7B6306A3, 0x5423CC06, 0x91FF8377,  -637, 1 }, // 10^-192
    { 0xA4F8BF56, 0x4A314EBD, 0xECE53CEC,  -744, 1 }, // 10^-224
    { 0xFA911156, 0x637A1939, 0xC0314325,  -850, 1 }, // 10^-256 (rounded up)
    { 0x4EE367F9, 0x836AC577, 0x9BECCE62,  -956, 1 }, // 10^-288
    { 0x8920B099, 0x478238D0, 0xFD00B897, -1063, 1 }, // 10^-320 (rounded up)
    { 0x0092757C, 0x46F34F7D, 0xCD42A113, -1169, 1 }, // 10^-352 (rounded up)
    { 0x88DBA000, 0xB11B0857, 0xA686E3E8, -1275, 1 }, // 10^-384 (rounded up)
    { 0x1A4EB007, 0x3FFC68A6, 0x871A4981, -1381, 1 }, // 10^-416 (rounded up)
    { 0x84C663CF, 0xB6074244, 0xDB377599, -1488, 1 }, // 10^-448 (rounded up)
    { 0x61EB52E2, 0x79007736, 0xB1D983B4, -1594, 1 }, // 10^-480
};


void BIGNUM::Normalize(void)
{
    int w1, w2;

    // Normalize mantissa
    if (m_lu2 == 0)
    {
        if (m_lu1 == 0)
        {
            if (m_lu0 == 0)
            {
                m_wExp = 0;
                return;
            }
            m_lu2 = m_lu0;
            m_lu0 = 0;
            m_wExp -= 64;
        }
        else
        {
            m_lu2 = m_lu1;
            m_lu1 = m_lu0;
            m_lu0 = 0;
            m_wExp -= 32;
        }
    }

    if (0 != (w1 = Js::NumberUtilities::CbitZeroLeft(m_lu2)))
    {
        w2 = 32 - w1;
        m_lu2 = (m_lu2 << w1) | (m_lu1 >> w2);
        m_lu1 = (m_lu1 << w1) | (m_lu0 >> w2);
        m_lu0 = (m_lu0 << w1);
        m_wExp -= w1;
    }
}


void BIGNUM::Mul(const BIGNUM *pnumOp)
{
    uint32 rglu[6];

    Assert(m_lu2 & 0x80000000);
    Assert(pnumOp->m_lu2 & 0x80000000);

    memset(rglu, 0, sizeof(rglu));

#if I386_ASM
    __asm
    {
        mov edi,this
        mov esi,pnumOp
        lea ebx,rglu

        // first "digit" of pnumOp
        mov ecx,DWORD PTR [esi]
        cmp ecx,0
        jz  LDigit2

        mov eax,DWORD PTR [edi]
        mul ecx
        mov DWORD PTR [ebx],eax
        mov DWORD PTR [ebx+4],edx

        mov eax,DWORD PTR [edi+4]
        mul ecx
        add DWORD PTR [ebx+4],eax
        adc DWORD PTR [ebx+8],edx

        mov eax,DWORD PTR [edi+8]
        mul ecx
        add DWORD PTR [ebx+8],eax
        adc DWORD PTR [ebx+12],edx

        // second "digit" of pnumOp
LDigit2:
        mov ecx,DWORD PTR [esi+4]
        cmp ecx,0
        jz  LDigit3

        mov eax,DWORD PTR [edi]
        mul ecx
        add DWORD PTR [ebx+4],eax
        adc DWORD PTR [ebx+8],edx
        adc DWORD PTR [ebx+12],0
        adc DWORD PTR [ebx+16],0

        mov eax,DWORD PTR [edi+4]
        mul ecx
        add DWORD PTR [ebx+8],eax
        adc DWORD PTR [ebx+12],edx
        adc DWORD PTR [ebx+16],0

        mov eax,DWORD PTR [edi+8]
        mul ecx
        add DWORD PTR [ebx+12],eax
        adc DWORD PTR [ebx+16],edx

        // third "digit" of pnumOp
LDigit3:
        mov ecx,DWORD PTR [esi+8]

        mov eax,DWORD PTR [edi]
        mul ecx
        add DWORD PTR [ebx+8],eax
        adc DWORD PTR [ebx+12],edx
        adc DWORD PTR [ebx+16],0
        adc DWORD PTR [ebx+20],0

        mov eax,DWORD PTR [edi+4]
        mul ecx
        add DWORD PTR [ebx+12],eax
        adc DWORD PTR [ebx+16],edx
        adc DWORD PTR [ebx+20],0

        mov eax,DWORD PTR [edi+8]
        mul ecx
        add DWORD PTR [ebx+16],eax
        adc DWORD PTR [ebx+20],edx
    }
#else //!I386_ASM
    uint32 luLo, luHi, luT;
    int wCarry;

    if (0 != (luT = m_lu0))
    {
        luLo = Js::NumberUtilities::MulLu(luT, pnumOp->m_lu0, &luHi);
        rglu[0] = luLo;
        rglu[1] = luHi;

        luLo = Js::NumberUtilities::MulLu(luT, pnumOp->m_lu1, &luHi);
        Assert(luHi < 0xFFFFFFFF);
        wCarry = Js::NumberUtilities::AddLu(&rglu[1], luLo);
        Js::NumberUtilities::AddLu(&rglu[2], luHi + wCarry);

        luLo = Js::NumberUtilities::MulLu(luT, pnumOp->m_lu2, &luHi);
        Assert(luHi < 0xFFFFFFFF);
        wCarry = Js::NumberUtilities::AddLu(&rglu[2], luLo);
        Js::NumberUtilities::AddLu(&rglu[3], luHi + wCarry);
    }

    if (0 != (luT = m_lu1))
    {
        luLo = Js::NumberUtilities::MulLu(luT, pnumOp->m_lu0, &luHi);
        Assert(luHi < 0xFFFFFFFF);
        wCarry = Js::NumberUtilities::AddLu(&rglu[1], luLo);
        wCarry = Js::NumberUtilities::AddLu(&rglu[2], luHi + wCarry);
        if (wCarry && Js::NumberUtilities::AddLu(&rglu[3], 1))
            Js::NumberUtilities::AddLu(&rglu[4], 1);

        luLo = Js::NumberUtilities::MulLu(luT, pnumOp->m_lu1, &luHi);
        Assert(luHi < 0xFFFFFFFF);
        wCarry = Js::NumberUtilities::AddLu(&rglu[2], luLo);
        wCarry = Js::NumberUtilities::AddLu(&rglu[3], luHi + wCarry);
        if (wCarry)
            Js::NumberUtilities::AddLu(&rglu[4], 1);

        luLo = Js::NumberUtilities::MulLu(luT, pnumOp->m_lu2, &luHi);
        Assert(luHi < 0xFFFFFFFF);
        wCarry = Js::NumberUtilities::AddLu(&rglu[3], luLo);
        Js::NumberUtilities::AddLu(&rglu[4], luHi + wCarry);
    }

    luT = m_lu2;
    Assert(0 != luT);
    luLo = Js::NumberUtilities::MulLu(luT, pnumOp->m_lu0, &luHi);
    Assert(luHi < 0xFFFFFFFF);
    wCarry = Js::NumberUtilities::AddLu(&rglu[2], luLo);
    wCarry = Js::NumberUtilities::AddLu(&rglu[3], luHi + wCarry);
    if (wCarry && Js::NumberUtilities::AddLu(&rglu[4], 1))
        Js::NumberUtilities::AddLu(&rglu[5], 1);

    luLo = Js::NumberUtilities::MulLu(luT, pnumOp->m_lu1, &luHi);
    Assert(luHi < 0xFFFFFFFF);
    wCarry = Js::NumberUtilities::AddLu(&rglu[3], luLo);
    wCarry = Js::NumberUtilities::AddLu(&rglu[4], luHi + wCarry);
    if (wCarry)
        Js::NumberUtilities::AddLu(&rglu[5], 1);

    luLo = Js::NumberUtilities::MulLu(luT, pnumOp->m_lu2, &luHi);
    Assert(luHi < 0xFFFFFFFF);
    wCarry = Js::NumberUtilities::AddLu(&rglu[4], luLo);
    Js::NumberUtilities::AddLu(&rglu[5], luHi + wCarry);
#endif //!I386_ASM

    // Compute the new exponent
    m_wExp += pnumOp->m_wExp;

    // Accumulate the error. Adding doesn't necessarily give an accurate
    // bound if both of the errors are bigger than 2.
    Assert(m_luError <= 2 || pnumOp->m_luError <= 2);
    m_luError += pnumOp->m_luError;

    // Handle rounding and normalize.
    if (0 == (rglu[5] & 0x80000000))
    {
        if (0 != (rglu[2] & 0x40000000) &&
            (0 != (rglu[2] & 0xBFFFFFFF) || 0 != rglu[1] || 0 != rglu[0]))
        {
            // Round up by 1
            if (Js::NumberUtilities::AddLu(&rglu[2], 0x40000000) &&
                Js::NumberUtilities::AddLu(&rglu[3], 1) &&
                Js::NumberUtilities::AddLu(&rglu[4], 1))
            {
                Js::NumberUtilities::AddLu(&rglu[5], 1);
                if (rglu[5] & 0x80000000)
                    goto LNormalized;
            }
        }

        // have to shift by one
        Assert(0 != (rglu[5] & 0x40000000));
        m_lu2 = (rglu[5] << 1) | (rglu[4] >> 31);
        m_lu1 = (rglu[4] << 1) | (rglu[3] >> 31);
        m_lu0 = (rglu[3] << 1) | (rglu[2] >> 31);
        m_wExp--;
        m_luError <<= 1;

        // Add one for the error.
        if ((rglu[2] & 0x7FFFFFFF) || rglu[1] || rglu[0])
            m_luError++;
    }
    else
    {
        if (0 != (rglu[2] & 0x80000000) &&
            (0 != (rglu[3] & 1) || 0 != (rglu[2] & 0x7FFFFFFF) ||
            0 != rglu[1] || 0 != rglu[0]))
        {
            // Round up by 1
            if (Js::NumberUtilities::AddLu(&rglu[3], 1) &&
                Js::NumberUtilities::AddLu(&rglu[4], 1) &&
                Js::NumberUtilities::AddLu(&rglu[5], 1))
            {
                Assert(0 == rglu[3]);
                Assert(0 == rglu[4]);
                Assert(0 == rglu[5]);
                rglu[5] = 0x80000000;
                m_wExp++;
            }
        }
LNormalized:
        m_lu2 = rglu[5];
        m_lu1 = rglu[4];
        m_lu0 = rglu[3];

        // Add one for the error.
        if (rglu[2] || rglu[1] || rglu[0])
            m_luError++;
    }
}



/***************************************************************************
String to Double (Option D2.1 Pattern A freestanding Zig leaf wedge).

Ownership & lifetime record (doc/memory-management.md section 3):
  - Allocation domain: None in Zig (0 heap/arena/recycler allocations, ~1 KB
    bounded stack on Tier 3 fallback).
  - Owner / transfer point: Caller owns `psz` (`JavascriptString`, `Scanner`,
    or stack/heap buffer); `zig_strtod_*` borrows `psz` read-only for the call
    duration and returns `double` + scalar out-parameters by value.
  - Invalidation / GC / reentrancy: No allocation, GC, callback, or exception
    can occur inside `zig_strtod_*`.
  - Thread / context rules: Pure, stateless, lock-free, TLS-free; safe from
    any thread or context.
***************************************************************************/
template <typename EncodedChar>
double Js::NumberUtilities::StrToDbl(
    const EncodedChar *psz,
    const EncodedChar **ppchLim,
    LikelyNumberType& likelyNumberType,
    bool isBigIntEnabled,
    bool isNumericSeparatorEnabled)
{
    static_assert(static_cast<uint8_t>(LikelyNumberType::Int) == ZIG_STRTOD_LIKELY_INT, "LikelyNumberType::Int mismatch");
    static_assert(static_cast<uint8_t>(LikelyNumberType::Double) == ZIG_STRTOD_LIKELY_DOUBLE, "LikelyNumberType::Double mismatch");
    static_assert(static_cast<uint8_t>(LikelyNumberType::BigInt) == ZIG_STRTOD_LIKELY_BIGINT, "LikelyNumberType::BigInt mismatch");

    uint32_t flags = (isNumericSeparatorEnabled ? ZIG_STRTOD_NUMERIC_SEPARATORS : ZIG_STRTOD_NONE)
                   | (isBigIntEnabled ? ZIG_STRTOD_BIGINT : ZIG_STRTOD_NONE);
    uint8_t likely = 0xFF;
    size_t consumed = 0;
    double dbl;
    if constexpr (sizeof(EncodedChar) == sizeof(uint16_t))
    {
        dbl = zig_strtod_utf16(reinterpret_cast<const uint16_t *>(psz), SIZE_MAX, flags, &consumed, &likely);
    }
    else
    {
        dbl = zig_strtod_utf8(reinterpret_cast<const uint8_t *>(psz), SIZE_MAX, flags, &consumed, &likely);
    }
    if (likely != 0xFF)
    {
        likelyNumberType = static_cast<LikelyNumberType>(likely);
    }
    *ppchLim = psz + consumed;
    return dbl;
}

template double Js::NumberUtilities::StrToDbl<char16>( const char16 * psz, const char16 **ppchLim, LikelyNumberType& likelyInt, bool isBigIntEnabled, bool isNumericSeparatorEnabled );
template double Js::NumberUtilities::StrToDbl<utf8char_t>(const utf8char_t * psz, const utf8char_t **ppchLim, LikelyNumberType& likelyInt, bool isBigIntEnabled, bool isNumericSeparatorEnabled );

/***************************************************************************
Uses big integer arithmetic to get the sequence of digits.
***************************************************************************/
_Success_(return)
static BOOL FDblToRgbPrecise(double dbl, __out_ecount(kcbMaxRgb) byte *prgb, int *pwExp10, byte **ppbLim, int nDigits = -1)
{
    byte bT;
    BOOL fPow2;
    int ib;
    int clu;
    int wExp10, wExp2, w1, w2;
    int c2Num, c2Den, c5Num, c5Den;
    double dblT;
    Js::BigUInt biNum, biDen, biHi, biLo;
    Js::BigUInt *pbiLo;
    Js::BigUInt biT;
    uint32 rglu[2];

    // Caller should take care of 0, negative and non-finite values.
    Assert(Js::NumberUtilities::IsFinite(dbl));
    Assert(0 < dbl);

    // Init the Denominator, Hi error and Lo error bigints.
    rglu[0] = 1;
    AssertVerify(biDen.FInitFromRglu(rglu, 1));
    AssertVerify(biHi.FInitFromRglu(rglu, 1));

    wExp2 = (int)(((Js::NumberUtilities::LuHiDbl(dbl) & 0x7FF00000) >> 20) - 1075);
    rglu[1] = Js::NumberUtilities::LuHiDbl(dbl) & 0x000FFFFF;
    rglu[0] = Js::NumberUtilities::LuLoDbl(dbl);
    clu = 2;
    fPow2 = FALSE;
    if (wExp2 == -1075)
    {
        // dbl is denormalized.
        Assert(0 == (Js::NumberUtilities::LuHiDbl(dbl) & 0x7FF00000));
        if (0 == rglu[1])
            clu = 1;

        // Get dblT such that dbl / dblT is a power of 2 and 1 <= dblT < 2.
        // First multiply by a power of 2 to get a normalized value.
        Js::NumberUtilities::LuHiDbl(dblT) = 0x4FF00000;
        Js::NumberUtilities::LuLoDbl(dblT) = 0;
        dblT *= dbl;
        Assert(0 != (Js::NumberUtilities::LuHiDbl(dblT) & 0x7FF00000));

        // This is the power of 2.
        w1 = (int)((Js::NumberUtilities::LuHiDbl(dblT) & 0x7FF00000) >> 20) - (256 + 1023);

        Js::NumberUtilities::LuHiDbl(dblT) &= 0x000FFFFF;
        Js::NumberUtilities::LuHiDbl(dblT) |= 0x3FF00000;

        // Adjust wExp2 because we don't have the implicit bit.
        wExp2++;
    }
    else
    {
        // Get dblT such that dbl / dblT is a power of 2 and 1 <= dblT < 2.
        // First multiply by a power of 2 to get a normalized value.
        dblT = dbl;
        Js::NumberUtilities::LuHiDbl(dblT) &= 0x000FFFFF;
        Js::NumberUtilities::LuHiDbl(dblT) |= 0x3FF00000;

        // This is the power of 2.
        w1 = wExp2 + 52;

        if (0 == rglu[0] && 0 == rglu[1] && wExp2 > -1074)
        {
            // Power of 2 bigger than smallest normal. The next smaller
            // representable value is closer than the next larger value.
            rglu[1] = 0x00200000;
            wExp2--;
            fPow2 = TRUE;
        }
        else
        {
            // Normalized and not a power of 2 or the smallest normal. The
            // representable values on either side are the same distance away.
            rglu[1] |= 0x00100000;
        }
    }

    // Compute an approximation to the base 10 log. This is borrowed from
    // David Gay's paper.
    Assert(1 <= dblT && dblT < 2);
    dblT = (dblT - 1.5) * 0.289529654602168 + 0.1760912590558 +
        w1 * 0.301029995663981;
    wExp10 = (int)dblT;
    if (dblT < 0 && dblT != wExp10)
        wExp10--;

    if (wExp2 >= 0)
    {
        c2Num = wExp2;
        c2Den = 0;
    }
    else
    {
        c2Num = 0;
        c2Den = -wExp2;
    }

    if (wExp10 >= 0)
    {
        c5Num = 0;
        c5Den = wExp10;
        c2Den += wExp10;
    }
    else
    {
        c2Num -= wExp10;
        c5Num = -wExp10;
        c5Den = 0;
    }

    if (c2Num > 0 && c2Den > 0)
    {
        w1 = c2Num < c2Den ? c2Num : c2Den;
        c2Num -= w1;
        c2Den -= w1;
    }
    // We need a bit for the Hi and Lo values.
    c2Num++;
    c2Den++;

    // Initialize biNum and multiply by powers of 5.
    if (c5Num > 0)
    {
        Assert(0 == c5Den);
        if (!biHi.FMulPow5(c5Num))
            goto LFail;
        if (!biNum.FInitFromBigint(&biHi))
            goto LFail;
        if (clu == 1)
        {
            if (!biNum.FMulAdd(rglu[0], 0))
                goto LFail;
        }
        else
        {
            if (!biNum.FMulAdd(rglu[1], 0))
                goto LFail;
            if (!biNum.FShiftLeft(32))
                goto LFail;
            if (rglu[0] != 0)
            {
                if (!biT.FInitFromBigint(&biHi))
                    goto LFail;
                if (!biT.FMulAdd(rglu[0], 0))
                    goto LFail;
                if (!biNum.FAdd(&biT))
                    goto LFail;
            }
        }
    }
    else
    {
        Assert(clu <= 2);
        AssertVerify(biNum.FInitFromRglu(rglu, clu));
        if (c5Den > 0 && !biDen.FMulPow5(c5Den))
            goto LFail;
    }

    // BIGINT::DivRem only works if the 4 high bits of the divisor are 0.
    // It works most efficiently if there are exactly 4 zero high bits.
    // Adjust c2Den and c2Num to guarantee this.
    w1 = Js::NumberUtilities::CbitZeroLeft(biDen.Lu(biDen.Clu() - 1));
    w1 = (w1 + 28 - c2Den) & 0x1F;
    c2Num += w1;
    c2Den += w1;

    // Multiply by powers of 2.
    Assert(c2Num > 0 && c2Den > 0);
    if (!biNum.FShiftLeft(c2Num))
        goto LFail;
    if (c2Num > 1 && !biHi.FShiftLeft(c2Num - 1))
        goto LFail;
    if (!biDen.FShiftLeft(c2Den))
        goto LFail;
    Assert(0 == (biDen.Lu(biDen.Clu() - 1) & 0xF0000000));
    Assert(0 != (biDen.Lu(biDen.Clu() - 1) & 0x08000000));

    // Get pbiLo and handle the power of 2 case where biHi needs to be doubled.
    if (fPow2)
    {
        pbiLo = &biLo;
        if (!pbiLo->FInitFromBigint(&biHi))
            goto LFail;
        if (!biHi.FShiftLeft(1))
            goto LFail;
    }
    else
        pbiLo = &biHi;

    for (ib = 0; ib < kcbMaxRgb; )
    {
        bT = (byte)biNum.DivRem(&biDen);
        if (ib == 0 && bT == 0)
        {
            // Our estimate of wExp10 was too big. Oh well.
            wExp10--;
            goto LSkip;
        }

        // w1 = sign(biNum - *pbiLo).
        w1 = biNum.Compare(pbiLo);

        // w2 = sign(biNum + biHi - biDen).
        if (biDen.Compare(&biHi) < 0)
            w2 = 1;
        else
        {
            // REVIEW : is there a faster way to do this?
            biT.FInitFromBigint(&biDen);
            biT.Subtract(&biHi);
            w2 = biNum.Compare(&biT);
        }

        // if (biNum + biHi == biDen && even)
        if (0 == w2 && 0 == (Js::NumberUtilities::LuLoDbl(dbl) & 1))
        {
            // Rounding up this digit produces exactly (biNum + biHi) which
            // StrToDbl will round down to dbl.
            if (bT == 9)
                goto LRoundUp9;
            if (w1 > 0)
                bT++;
            Assert(ib < kcbMaxRgb);
            prgb[ib++] = bT;
            break;
        }

        // if (biNum < *pbiLo || biNum == *pbiLo && even)
        if (w1 < 0 || (0 == w1 && 0 == (Js::NumberUtilities::LuLoDbl(dbl) & 1)))
        {
            // if (biNum + biHi > biDen)
            if (w2 > 0)
            {
                // Decide whether to round up.
                if (!biNum.FShiftLeft(1))
                    goto LFail;
                w2 = biNum.Compare(&biDen);
                if ((w2 > 0 || (w2 == 0 && (bT & 1))) && bT++ == 9)
                    goto LRoundUp9;
            }
            Assert(ib < kcbMaxRgb);
            prgb[ib++] = bT;
            break;
        }

        // if (biNum + biHi > biDen)
        if (w2 > 0)
        {
            // Round up and be done with it.
            if (bT != 9)
            {
                Assert(ib < kcbMaxRgb);
                // Do not always push to higherBound
                // See Js::NumberUtilities::FDblToStr for the exception
                // i.e. we shouldn't push digits beyond interest to higherBound
                prgb[ib] = bT + (byte)(nDigits == -1 || ib < nDigits ? 1 : 0);
                ++ib;
                break;
            }
LRoundUp9:
            while (ib > 0)
            {
                if (prgb[--ib] != 9)
                {
                    prgb[ib++]++;
                    goto LReturn;
                }
            }
            wExp10++;
            Assert(ib < kcbMaxRgb);
            prgb[ib++] = 1;
            break;
        }

        // Save the digit.
        Assert(ib < kcbMaxRgb);
        prgb[ib++] = bT;

LSkip:
        if (!biNum.FMulAdd(10, 0))
            goto LFail;
        if (!biHi.FMulAdd(10, 0))
            goto LFail;
        if (pbiLo != &biHi && !pbiLo->FMulAdd(10, 0))
            goto LFail;
    }

LReturn:
    *pwExp10 = wExp10 + 1;
    AnalysisAssert(ib <= kcbMaxRgb);
    *ppbLim = &prgb[ib];
    return TRUE;

LFail:
    return FALSE;
}


/***************************************************************************
Get mantissa bytes (BCD).
***************************************************************************/
_Success_(return)
static BOOL FDblToRgbFast(double dbl, _Out_writes_to_(kcbMaxRgb, (*ppbLim - prgb)) byte *prgb,
                          int *pwExp10, byte **ppbLim, const int nDigits = -1)
{
    int ib;
    int iT;
    uint32 luT;
    uint32 luScale;
    const BIGNUM *pnum;
    byte bHH = 0, bHL = 0, bLH = 0, bLL = 0;
    uint32 luHH, luHL, luLH, luLL;
    BIGNUM numHH, numHL, numLH, numLL, numBase;
    int wExp2;
    int wExp10 = 0;

    // Caller should take care of 0, negative and non-finite values.
    Assert(Js::NumberUtilities::IsFinite(dbl));
    Assert(0 < dbl);

    // Get numHH and numLL such that numLL < dbl < numHH and the
    // difference between adjacent values is half the distance to the next
    // representable value (in a double).
    wExp2 = (int)((Js::NumberUtilities::LuHiDbl(dbl) >> 20) & 0x07FF);
    if (wExp2 > 0)
    {
        // See if dbl is a small integer.
        if (wExp2 >= 1023 && wExp2 <= 1075 && dbl == floor(dbl))
            goto LSmallInt;

        // Normalized
        numBase.m_lu2 = 0x80000000 | ((Js::NumberUtilities::LuHiDbl(dbl) & 0x000FFFFFF) << 11) |
            (Js::NumberUtilities::LuLoDbl(dbl) >> 21);
        numBase.m_lu1 = Js::NumberUtilities::LuLoDbl(dbl) << 11;
        numBase.m_lu0 = 0;
        numBase.m_wExp = wExp2 - 1022;
        numBase.m_luError = 0;

        // Get the upper bound
        numHH = numBase;
        numHH.m_lu1 |= (1 << 10);

        // Get the lower bound. A power of 2 must be special cased.
        numLL = numBase;
        if (0x80000000 == numLL.m_lu2 && 0 == numLL.m_lu1)
        {
            // Subtract (0x00000000, 0x00000200, 0x00000000). Same as adding
            // (0xFFFFFFFF, 0xFFFFFE00, 0x00000000)
            luT = 0xFFFFFE00;
        }
        else
        {
            // Subtract (0x00000000, 0x00000400, 0x00000000). Same as adding
            // (0xFFFFFFFF, 0xFFFFFC00, 0x00000000)
            luT = 0xFFFFFC00;
        }
        if (!Js::NumberUtilities::AddLu(&numLL.m_lu1, luT))
        {
            Js::NumberUtilities::AddLu(&numLL.m_lu2, 0xFFFFFFFF);
            if (0 == (0x80000000 & numLL.m_lu2))
                numLL.Normalize();
        }
    }
    else
    {
        // Denormal
        numBase.m_lu2 = Js::NumberUtilities::LuHiDbl(dbl) & 0x000FFFFF;
        numBase.m_lu1 = Js::NumberUtilities::LuLoDbl(dbl);
        numBase.m_lu0 = 0;
        numBase.m_wExp = -1010;
        numBase.m_luError = 0;

        // Get the upper bound
        numHH = numBase;
        numHH.m_lu0 = 0x80000000;

        // Get the lower bound
        numLL = numHH;
        if (!Js::NumberUtilities::AddLu(&numLL.m_lu1, 0xFFFFFFFF))
            Js::NumberUtilities::AddLu(&numLL.m_lu2, 0xFFFFFFFF);

        numBase.Normalize();
        numHH.Normalize();
        numLL.Normalize();
    }

    // Multiply by powers of ten until 0 < numHH.m_wExp < 32.
    if (numHH.m_wExp >= 32)
    {
        iT = (numHH.m_wExp - 25) * 15 / -g_rgnumNeg[45].m_wExp;
        Assert(iT >= 0 && iT < 16);
        __analysis_assume(iT >= 0 && iT < 16);
        if (iT > 0)
        {
            pnum = &g_rgnumNeg[30 + iT];
            Assert(numHH.m_wExp + pnum->m_wExp > 1);
            numHH.Mul(pnum);
            numLL.Mul(pnum);
            wExp10 += iT * 32;
        }

        if (numHH.m_wExp >= 32)
        {
            iT = (numHH.m_wExp - 25) * 32 / -g_rgnumNeg[31].m_wExp;
            Assert(iT > 0 && iT <= 32);
            pnum = &g_rgnumNeg[iT - 1];
            Assert(numHH.m_wExp + pnum->m_wExp > 1);
            numHH.Mul(pnum);
            numLL.Mul(pnum);
            wExp10 += iT;
        }
    }
    else if (numHH.m_wExp < 1)
    {
        iT = (25 - numHH.m_wExp) * 15 / g_rgnumPos[45].m_wExp;
        Assert(iT >= 0 && iT < 16);
        __analysis_assume(iT >= 0 && iT < 16);
        if (iT > 0)
        {
            pnum = &g_rgnumPos[30 + iT];
            Assert(numHH.m_wExp + pnum->m_wExp <= 32);
            numHH.Mul(pnum);
            numLL.Mul(pnum);
            wExp10 -= iT * 32;
        }

        if (numHH.m_wExp < 1)
        {
            iT = (25 - numHH.m_wExp) * 32 / g_rgnumPos[31].m_wExp;
            Assert(iT > 0 && iT <= 32);
            pnum = &g_rgnumPos[iT - 1];
            Assert(numHH.m_wExp + pnum->m_wExp <= 32);
            numHH.Mul(pnum);
            numLL.Mul(pnum);
            wExp10 -= iT;
        }
    }

    Assert(numHH.m_wExp > 0 && numHH.m_wExp < 32);

    // Get the upper and lower bounds for these.
    numHL = numHH;
    numHH.MakeUpperBound();
    numHL.MakeLowerBound();
    luHH = numHH.LuMod1();
    luHL = numHL.LuMod1();
    numLH = numLL;
    numLH.MakeUpperBound();
    numLL.MakeLowerBound();
    luLH = numLH.LuMod1();
    luLL = numLL.LuMod1();
    Assert(luLL <= luLH && luLH <= luHL && luHL <= luHH);

    // Find the starting scale
    luScale = 1;
    if (luHH >= 100000000)
    {
        luScale = 100000000;
        wExp10 += 8;
    }
    else
    {
        if (luHH >= 10000)
        {
            luScale = 10000;
            wExp10 += 4;
        }
        if (luHH >= 100 * luScale)
        {
            luScale *= 100;
            wExp10 += 2;
        }
    }
    if (luHH >= 10 * luScale)
    {
        luScale *= 10;
        wExp10++;
    }
    wExp10++;
    Assert(luHH >= luScale && luHH / luScale < 10);

    for (ib = 0; ib < kcbMaxRgb; )
    {
        Assert(luLL <= luHH);
        bHH = (byte)(luHH / luScale);
        luHH %= luScale;
        bLL = (byte)(luLL / luScale);
        luLL %= luScale;

        if (bHH != bLL)
            break;

        Assert(luHH != 0 || !numHH.FZero());
        Assert(ib < kcbMaxRgb);
        prgb[ib++] = bHH;

        if (1 == luScale)
        {
            // Multiply by 10^8.
            luScale = 10000000;

            numHH.Mul(&g_rgnumPos[7]);
            numHH.MakeUpperBound();
            luHH = numHH.LuMod1();
            if (luHH >= 100000000)
                goto LFail;
            numHL.Mul(&g_rgnumPos[7]);
            numHL.MakeLowerBound();
            luHL = numHL.LuMod1();

            numLH.Mul(&g_rgnumPos[7]);
            numLH.MakeUpperBound();
            luLH = numLH.LuMod1();
            numLL.Mul(&g_rgnumPos[7]);
            numLL.MakeLowerBound();
            luLL = numLL.LuMod1();
        }
        else
            luScale /= 10;
    }

    // LL and HH diverged. Get the digit values for LH and HL.
    Assert(0 <= bLL && bLL < bHH && bHH <= 9);
    bLH = (byte)((luLH / luScale) % 10);
    luLH %= luScale;
    bHL = (byte)((luHL / luScale) % 10);
    luHL %= luScale;

    if (bLH >= bHL)
        goto LFail;

    // LH and HL also diverged.

    // We can get by with one fewer digit if: LL == LH and bLH is zero
    // and the current value of LH is zero and the least significant bit of
    // the double is zero. In this case, we have exactly the digit sequence
    // for the original numLL and IEEE and will rounds numLL up to the double.
    if (0 == bLH && 0 == luLH && numLH.FZero() && 0 == (Js::NumberUtilities::LuLoDbl(dbl) & 1))
        ;
    else if (bHL - bLH > 1)
    {
        Assert(ib < kcbMaxRgb);
        if(!(ib < kcbMaxRgb))
            goto LFail;

        // HL and LH differ by at least two in this digit, so split
        // the difference.
        prgb[ib++] = (bHL + bLH + 1) / 2;
    }

    else if (0 != luHL || !numHL.FZero() || 0 == (Js::NumberUtilities::LuLoDbl(dbl) & 1))
    {
        Assert(ib < kcbMaxRgb);
        if(!(ib < kcbMaxRgb))
            goto LFail;

        // We don't know whether BHL or BLH is the correct number
        // When nDigits is set(>=0), that means the consumer is not
        // interested with the entire value.
        // That means, we may not just roundup to the higher bound.
        // Doing so would break IEEE754
        // Imagine LowerBound is 4999... while the UpperBoud is 50001..
        // We need to know where actually the number is instead of picking
        // either Lower or UpperBoud
        // In this case, we should skip and fail
        // and let FDblToRgbPrecise do the math.
        // Perf Check:
        // Exception for a number that has smaller amount of fractional part
        // than the number of digits are being asked.
        if (nDigits > 0 && (ib - wExp10 >= nDigits))
            goto LFail;

        // We can just use bHL because this guarantees that we're bigger than
        // LH and less than HL, so must convert to the double.
        prgb[ib++] = bHL;
    }
    else
        goto LFail;

    Assert(ib <= kcbMaxRgb);

    *pwExp10 = wExp10;
    *ppbLim = &prgb[ib];
    return TRUE;

LSmallInt:
    // dbl should be an integer from 1 to (2^53 - 1).
    Assert(dbl == floor(dbl) && 1 <= dbl && dbl <= 9007199254740991.0L);

    iT = 0;
    if (dbl >= g_rgdblTens[iT + 8])
        iT += 8;
    if (dbl >= g_rgdblTens[iT + 4])
        iT += 4;
    if (dbl >= g_rgdblTens[iT + 2])
        iT += 2;
    if (dbl >= g_rgdblTens[iT + 1])
        iT += 1;
    Assert(iT >= 0 && iT <= 15);
    Assert(dbl >= g_rgdblTens[iT] && dbl < g_rgdblTens[iT + 1]);
    *pwExp10 = iT + 1;

    for (ib = 0; 0 != dbl && ib < kcbMaxRgb && 0 <= iT; iT--)
    {
        Assert(iT >= 0);
        bHH = (byte)(dbl / g_rgdblTens[iT]);
        dbl -= bHH * g_rgdblTens[iT];
        Assert(dbl == floor(dbl) && 0 <= dbl && dbl < g_rgdblTens[iT]);
        prgb[ib++] = bHH;
    }
    *ppbLim = &prgb[ib];
    return TRUE;

LFail:
    return FALSE;
}


static BOOL FormatDigits(_In_reads_(pbLim - pbSrc) byte *pbSrc, byte *pbLim, int wExp10, _Out_writes_(cchDst) OLECHAR *pchDst, int cchDst, int *pcchOut = nullptr)
{
    AnalysisAssert(pbLim > pbSrc);

    if (pbLim <= pbSrc)
    {
        Assert(0);
        return FALSE;
    }

    Assert(pbSrc);

    // check the expected size of the resulting string...
    size_t nCount;
    if ((wExp10 <= -6) ||(wExp10 > 21))
    {
        nCount = (pbLim - pbSrc) + 6;
        if (wExp10 >= 100)
            nCount += 2;
        else if (wExp10 >= 10)
            nCount += 1;
    }
    else if (wExp10 <= 0)
        nCount = (pbLim - pbSrc) + 3 + abs(wExp10);
    else
        nCount = (pbLim - pbSrc) + 1 + wExp10;
    if ((int)nCount >= cchDst)
    {
        Assert(0);
        return FALSE;
    }

    char16 *pchStart = pchDst;


    if (wExp10 <= -6 || wExp10 > 21)
    {
        // Exponential notation - first digit
        *pchDst++ = *pbSrc++ + '0';

        if (pbSrc < pbLim)
        {
            // Decimal point and remaining digits
            *pchDst++ = '.';
            while (pbSrc < pbLim)
                *pchDst++ = *pbSrc++ + '0';
        }

        // 'e' and exponent sign
        *pchDst++ = 'e';
        if (--wExp10 < 0)
        {
            *pchDst++ = '-';
            wExp10 = -wExp10;
        }
        else
            *pchDst++ = '+';

        // Exponent Digits
        Assert(wExp10 < 1000);
        if (wExp10 >= 100)
        {
            *pchDst++ = (char16)('0' + wExp10 / 100);
            wExp10 %= 100;
            *pchDst++ = (char16)('0' + wExp10 / 10);
            wExp10 %= 10;
        }
        else if (wExp10 >= 10)
        {
            *pchDst++ = (char16)('0' + wExp10 / 10);
            wExp10 %= 10;
        }
#pragma prefast(suppress:26014, "We have calculate the check the buffer size above already")
        *pchDst++ = (char16)('0' + wExp10);
        *pchDst = 0;
    }
    else if (wExp10 <= 0)
    {
        // Just fractional stuff
        *pchDst++ = '0';
#pragma prefast(suppress:26014, "We have calculate the check the buffer size above already")
        *pchDst++ = '.';
        for( ; wExp10 < 0; wExp10++)
            *pchDst++ = '0';
        while (pbSrc < pbLim)
            *pchDst++ = *pbSrc++ + '0';
        *pchDst = 0;
    }
    else
    {
        // Stuff to the left of the decimal point
        while (pbSrc < pbLim)
        {
            *pchDst++ = *pbSrc++ + '0';
            if (--wExp10 == 0 && pbSrc < pbLim)
                *pchDst++ = '.';
        }
        for( ; wExp10 > 0; wExp10--)
            *pchDst++ = '0';
        *pchDst = 0;
    }
    if (pcchOut != nullptr)
    {
        *pcchOut = static_cast<int>(pchDst - pchStart);
    }
    return TRUE;
}

__success(return <= nDstBufSize)
#pragma prefast(suppress:6101, "when return value is > nDstBufSize, the pchDst is not initialized.  Prefast doesn't seems to pick that up in the annotation")
static int FormatDigitsFixed(byte *pbSrc, byte *pbLim, int wExp10, int nFractionDigits, __out_ecount_part(nDstBufSize, return) char16 *pchDst, int nDstBufSize)
{
    AnalysisAssert(pbLim > pbSrc);
    Assert(pbSrc);
    AnalysisAssert(nFractionDigits >= -1);
    // nFractionDigits == -1 => print exactly as many fractional digits as necessary : no trailing 0's.

    int n = 1; // the no. of chars. in the result.

    if (wExp10 <= 0)
    {
        // Just fractional stuff
        if( nFractionDigits < 0 )
        {
            // Set nFractionDigits such that we get all the significant digits and no trailing zeros
            AnalysisAssert(pbLim - pbSrc < INT_MAX);
            nFractionDigits = -wExp10 + (int)(pbLim - pbSrc);
        }

        n++; // for '0'
        if( nFractionDigits > 0 )
        {
            n += nFractionDigits + 1;
        }

        if( nDstBufSize >= n )
        {
            *pchDst++ = '0';

            if( nFractionDigits > 0 )
            {
                *pchDst++ = '.';
                for( ; wExp10 < 0 && nFractionDigits > 0; wExp10++, nFractionDigits--)
                    *pchDst++ = '0';
                for( ;pbSrc < pbLim && nFractionDigits > 0; nFractionDigits--)
                    *pchDst++ = *pbSrc++ + '0';
                while(nFractionDigits-- > 0)
                    *pchDst++ = '0';
            }
            *pchDst = 0;
        }
    }
    else
    {
        n += wExp10; // chars to the left of the decimal point.
        if( nFractionDigits < 0 )
        {
            // Set nFractionDigits such that we get all the significant digits and no trailing zeros
            nFractionDigits = (pbLim - pbSrc <= wExp10) ? 0 : (int)(pbLim - pbSrc) - wExp10;
        }
        if( nFractionDigits > 0)
            n += nFractionDigits + 1;

        if( nDstBufSize >= n )
        {
            // Stuff to the left of the decimal point
            for (;pbSrc < pbLim && wExp10 > 0; wExp10-- )
            {
                *pchDst++ = *pbSrc++ + '0';
            }

            if(wExp10 > 0)
            {
                for( ; wExp10 > 0; wExp10--)
                    *pchDst++ = '0';
            }

            //Stuff to the right of the decimal point
            if (nFractionDigits > 0)
            {
                *pchDst++ = '.';
                for (;pbSrc < pbLim && nFractionDigits > 0; nFractionDigits-- )
                {
                    *pchDst++ = *pbSrc++ + '0';
                }
                // Pad with 0's at the end to get the required number of fractional digits
                while( nFractionDigits-- > 0)
                    *pchDst++ = '0';
            }
            *pchDst = 0;
        }
    }
    return n;
}

_Success_(return <= cchDst)
// The return value is not the number of elements set in pchDst in the 'failure' case.
// We need to suppress 6101 as it expects us to return 0 in that case.
#pragma prefast(suppress:6101)
static int FormatDigitsExponential(
    _In_reads_bytes_(pbLim - pbSrc) byte *   pbSrc,
    _In_                            byte *   pbLim,
    _In_range_(0, 1000)             int      wExp10,
                                    int      nFractionDigits,
    _Out_writes_to_(cchDst, return) char16 * pchDst,
                                    int      cchDst)
{
    AnalysisAssert(pbLim > pbSrc);
    Assert(pbLim - pbSrc <= kcbMaxRgb);
    Assert(pbSrc);
    Assert(cchDst == 0 || pchDst != nullptr);
    Assert(wExp10 < 1000);

    int n = 1; // first digit

    if (nFractionDigits < 0) // output as many fractional digits as we can
    {
        int cch = (int)(pbLim - (1 + pbSrc)); // 1 == first digit
        if (cch > 0)
        {
            n += (1 + cch); // 1 == '.'
        }
    }
    else if (nFractionDigits > 0)
    {
        n += (1 + nFractionDigits); // 1 == '.'
    }

    // 'e' and exponent sign
    n += 2;

    // Exponent Digits
    int wExp10Abs = ((wExp10-1) >= 0) ? (wExp10-1) : -(wExp10-1);
    if (wExp10Abs >= 100)
    {
        n += 3;
    }
    else if (wExp10Abs >= 10)
    {
        n += 2;
    }
    else
    {
        n += 1;
    }
    n++; // null terminator

    if (cchDst < n) return n;

#if DBG // save pchDst to validate n
    char16 * pchDstStart = pchDst;
#endif

    // First digit
    *pchDst++ = '0' + *pbSrc++;

    if (nFractionDigits < 0) // output as many fractional digits as we can
    {
        if (pbSrc < pbLim)
        {
            // Decimal point and remaining digits
            *pchDst++ = '.';
            do
            {
                *pchDst++ = '0' + *pbSrc++;
            } while (pbSrc < pbLim);
        }
    }
    else if (nFractionDigits > 0)
    {
        // Decimal point and remaining digits
        *pchDst++ = '.';
        for ( ; pbSrc < pbLim && nFractionDigits > 0; nFractionDigits--)
            *pchDst++ = '0' + *pbSrc++;

        while (nFractionDigits-- > 0)
            *pchDst++ = '0';
    }

    // 'e' and exponent sign
    *pchDst++ = 'e';
    if (--wExp10 < 0)
    {
        *pchDst++ = '-';
        wExp10 = -wExp10;
    }
    else
        *pchDst++ = '+';

    // Exponent Digits
    if (wExp10 >= 100)
    {
        *pchDst++ = (char16)('0' + wExp10 / 100);
        wExp10 %= 100;
        *pchDst++ = (char16)('0' + wExp10 / 10);
        wExp10 %= 10;
    }
    else if (wExp10 >= 10)
    {
        *pchDst++ = (char16)('0' + wExp10 / 10);
        wExp10 %= 10;
    }
    *pchDst++ = (char16)('0' + wExp10);

    *pchDst = 0;
    Assert(1 + pchDst - pchDstStart == n);
    Assert(1 + pchDst <= pchDstStart + cchDst);
    return n;
}

/*
*RoundTo:Rounds off the BCD representation of a number to a specified number of digits
* The input number is contained in  [pbSrc .. pbSrc + pbLim -1] and the output number
* will be contained in [pbDst .. *ppbLimRes - 1]. 'nDigits' is the number of digits
* to which the number should be rounded up.
*
* Return value: 1 if an extra leading 1 needed to be added, 0 otherwise.
*/
#pragma prefast(suppress:6101)
static int RoundTo(byte *pbSrc, byte *pbLim, int nDigits, __out_bcount(nDigits+1) byte *pbDst, byte **ppbLimRes )
{
    AnalysisAssert(pbLim > pbSrc);
    Assert(pbSrc);
    AnalysisAssert(nDigits >= 0);

    int retVal = 0;

    if ((pbLim - pbSrc) < 0)
    {
        AnalysisAssert(FALSE);
        return 0;
    }

    if( pbLim - pbSrc <= nDigits )
    {
        // no change required
        js_memcpy_s( pbDst, nDigits + 1, pbSrc, pbLim - pbSrc );
        *ppbLimRes = pbDst + (pbLim - pbSrc);
    }
    else
    {
        int i = nDigits;

        if( pbSrc[i] >= 5 )
        {
            // Add 1 to the BCD representation.
            for( i = nDigits - 1; i >= 0; i-- )
            {

                if( pbSrc[i] + 1 > 9 )
                    pbDst[i] = 0;
                else
                {
                    pbDst[i] = pbSrc[i] + 1;
                    break;
                }
            }
            if( i < 0 && pbDst[0] == 0 )
            {
                // An extra leading '1' is required. Move the number in pbDst to the right
                // and tack it on.
                memmove(pbDst + 1, pbDst, nDigits);
                pbDst[0] = 1;
                retVal = 1;
            }
        }
        if( i > 0 )
            js_memcpy_s( pbDst, nDigits + 1, pbSrc, i );

        *ppbLimRes = pbDst + nDigits;
    }

    return retVal;
}

#if NUMBERUTILS_EXACT_FORMATTING
// The exact decimal expansion of a double has at most 767 significant digits
// (the largest is a subnormal: mantissa * 5^1074). Asking to_chars for 767
// fractional digits in scientific form therefore exposes every digit without
// rounding, and 768 significant digits leaves one spare. The tie rule is
// applied below on the magnitude (round half up), matching the spec's "pick
// the larger n" for positive magnitudes and the existing formatter's behavior
// for negative values.
static const int kcchExactSigDigits = 767;

static bool GetExactSignificantDigits(double dbl, char* digits, int* pn, int* pExp10)
{
    Assert(dbl > 0);
    char buf[kcchExactSigDigits + 32];
    auto res = std::to_chars(buf, buf + sizeof(buf), dbl, std::chars_format::scientific, kcchExactSigDigits);
    if (res.ec != std::errc())
    {
        return false;
    }
    *res.ptr = '\0';

    char* p = buf;
    int n = 0;
    digits[n++] = *p++;
    int exp = 0;
    if (*p == '.')
    {
        ++p;
        while (*p != '\0' && *p != 'e' && *p != 'E')
        {
            digits[n++] = *p++;
        }
    }
    if (*p == 'e' || *p == 'E')
    {
        ++p;
        bool negative = false;
        if (*p == '+' || *p == '-')
        {
            negative = (*p == '-');
            ++p;
        }
        while (*p >= '0' && *p <= '9')
        {
            exp = exp * 10 + (*p - '0');
            ++p;
        }
        if (negative)
        {
            exp = -exp;
        }
    }
    while (n > 1 && digits[n - 1] == '0')
    {
        --n;
    }
    *pn = n;
    *pExp10 = exp + 1;
    return true;
}

// Round the exact digit string to 'keep' significant digits, half up on the
// magnitude. Returns the resulting digit count (the caller pads with zeros).
static int RoundExactDigits(char* digits, int n, int keep, int* pExp10)
{
    if (keep >= n)
    {
        return n;
    }
    if (keep <= 0)
    {
        return 0;
    }
    if (digits[keep] >= '5')
    {
        int i = keep - 1;
        while (i >= 0)
        {
            if (digits[i] == '9')
            {
                digits[i] = '0';
                --i;
            }
            else
            {
                ++digits[i];
                break;
            }
        }
        if (i < 0)
        {
            memmove(digits + 1, digits, keep);
            digits[0] = '1';
            ++(*pExp10);
        }
    }
    return keep;
}

// Render rounded digits in fixed notation with exactly 'fractionDigits' digits
// after the point.
static int RenderExactFixed(char* out, const char* digits, int n, int exp10, int fractionDigits, bool negative)
{
    int len = 0;
    if (negative)
    {
        out[len++] = '-';
    }
    if (exp10 <= 0)
    {
        out[len++] = '0';
        if (fractionDigits > 0)
        {
            out[len++] = '.';
            const int leadingZeros = -exp10;
            for (int i = 0; i < fractionDigits; ++i)
            {
                if (i < leadingZeros)
                {
                    out[len++] = '0';
                }
                else
                {
                    const int digit = i - leadingZeros;
                    out[len++] = (digit < n) ? digits[digit] : '0';
                }
            }
        }
    }
    else
    {
        for (int i = 0; i < exp10; ++i)
        {
            out[len++] = (i < n) ? digits[i] : '0';
        }
        if (fractionDigits > 0)
        {
            out[len++] = '.';
            for (int i = 0; i < fractionDigits; ++i)
            {
                const int digit = exp10 + i;
                out[len++] = (digit < n) ? digits[digit] : '0';
            }
        }
    }
    out[len] = '\0';
    return len;
}

// Render rounded digits in exponential notation with exactly 'fractionDigits'
// digits after the point.
static int RenderExactExponential(char* out, const char* digits, int n, int exp10, int fractionDigits, bool negative)
{
    int len = 0;
    if (negative)
    {
        out[len++] = '-';
    }
    out[len++] = digits[0];
    if (fractionDigits > 0)
    {
        out[len++] = '.';
        for (int i = 1; i <= fractionDigits; ++i)
        {
            out[len++] = (i < n) ? digits[i] : '0';
        }
    }
    out[len++] = 'e';
    int exp = exp10 - 1;
    if (exp < 0)
    {
        out[len++] = '-';
        exp = -exp;
    }
    else
    {
        out[len++] = '+';
    }
    char expDigits[8];
    int expCount = 0;
    do
    {
        expDigits[expCount++] = (char)('0' + (exp % 10));
        exp /= 10;
    } while (exp != 0);
    while (expCount > 0)
    {
        out[len++] = expDigits[--expCount];
    }
    out[len] = '\0';
    return len;
}

static int RenderExactZero(char* out, bool negative, bool exponential, int fractionDigits)
{
    int len = 0;
    if (negative)
    {
        out[len++] = '-';
    }
    out[len++] = '0';
    if (exponential)
    {
        if (fractionDigits > 0)
        {
            out[len++] = '.';
            for (int i = 0; i < fractionDigits; ++i)
            {
                out[len++] = '0';
            }
        }
        out[len++] = 'e';
        out[len++] = '+';
        out[len++] = '0';
    }
    else
    {
        if (fractionDigits > 0)
        {
            out[len++] = '.';
            for (int i = 0; i < fractionDigits; ++i)
            {
                out[len++] = '0';
            }
        }
    }
    out[len] = '\0';
    return len;
}

// Format a finite double with the exact decimal path. Returns the number of
// characters written including the terminating NUL, or 0 if the conversion
// failed (the caller then falls back to the legacy path).
static int FormatExactDouble(double dbl, NumberUtilities::FormatType ft, int nDigits, char16* pchDst, int cchDst)
{
    bool negative = dbl < 0;
    if (negative)
    {
        dbl = -dbl;
    }

    // A fixed-format result can reach 309 integer digits (largest double) plus
    // 100 fractional digits, a sign, and the point; exponential/precision
    // results are shorter.
    char out[512];
    int len;

    if (dbl == 0)
    {
        // toPrecision(p) of zero is "0." followed by p-1 zeros (p significant
        // digits including the leading zero); the other formats use p
        // fractional digits.
        const bool exponential = (ft == NumberUtilities::FormatExponential);
        const int fractionDigits = (ft == NumberUtilities::FormatPrecision) ? nDigits - 1 : nDigits;
        len = RenderExactZero(out, negative, exponential, fractionDigits);
    }
    else
    {
        char digits[kcchExactSigDigits + 1];
        int n = 0;
        int exp10 = 0;
        if (!GetExactSignificantDigits(dbl, digits, &n, &exp10))
        {
            return 0;
        }

        if (ft == NumberUtilities::FormatFixed)
        {
            const int keep = exp10 + nDigits;
            if (keep < 0)
            {
                len = RenderExactZero(out, negative, false, nDigits);
            }
            else if (keep == 0)
            {
                if (digits[0] < '5')
                {
                    len = RenderExactZero(out, negative, false, nDigits);
                }
                else if (nDigits == 0)
                {
                    len = 0;
                    if (negative)
                    {
                        out[len++] = '-';
                    }
                    out[len++] = '1';
                    out[len] = '\0';
                }
                else
                {
                    len = 0;
                    if (negative)
                    {
                        out[len++] = '-';
                    }
                    out[len++] = '0';
                    out[len++] = '.';
                    for (int i = 0; i < nDigits - 1; ++i)
                    {
                        out[len++] = '0';
                    }
                    out[len++] = '1';
                    out[len] = '\0';
                }
            }
            else
            {
                n = RoundExactDigits(digits, n, keep, &exp10);
                len = RenderExactFixed(out, digits, n, exp10, nDigits, negative);
            }
        }
        else if (ft == NumberUtilities::FormatExponential)
        {
            n = RoundExactDigits(digits, n, nDigits + 1, &exp10);
            len = RenderExactExponential(out, digits, n, exp10, nDigits, negative);
        }
        else
        {
            Assert(ft == NumberUtilities::FormatPrecision);
            n = RoundExactDigits(digits, n, nDigits, &exp10);
            const int exp = exp10 - 1;
            if (exp < -6 || exp >= nDigits)
            {
                len = RenderExactExponential(out, digits, n, exp10, nDigits - 1, negative);
            }
            else
            {
                len = RenderExactFixed(out, digits, n, exp10, nDigits - exp10, negative);
            }
        }
    }

    Assert(len > 0 && len + 1 <= (int)sizeof(out));
    if (cchDst >= len + 1)
    {
        for (int i = 0; i <= len; ++i)
        {
            pchDst[i] = (char16)out[i];
        }
    }
    return len + 1;
}

// ---------------------------------------------------------------------------
// Fast formatting on top of std::to_chars (Ryu in libc++ >= 14, libstdc++ >= 11
// and the MSVC STL). The requested-digit formats (toFixed, toExponential,
// toPrecision with an argument) are bit-identical to the legacy formatter.
// The shortest form (String(x)) is the ES2021 output: the candidate closest
// to the value, the even one on an exact tie. The legacy generator produces a
// shortest round-trip string too, but picks the farther candidate in about
// 14% of cases and the odd one on every exact tie, so it is not a reference
// for the shortest form.
// -LegacyNumberToString restores the legacy generators and
// -VerifyNumberToString checks every call in process (see VerifyShortestDigits
// and the FDblToStr dispatcher).
//
// Two facts make the requested-digit paths exact rather than approximate:
//
//  1. The legacy formatter truncates the exact decimal expansion at the
//     rounding position and then rounds away from zero when the next digit is
//     5 or more ("pick the larger n"). That equals nearest-even rounding, as
//     performed by a correctly rounded std::to_chars, for every value that is
//     not exactly halfway between the two neighbours.
//  2. A tie at scale 10^p means dbl * 2 * 10^(-p) is an odd integer, which is
//     decidable from the binary representation. On a tie one more digit gives
//     the exact expansion (nothing follows the 5), and the legacy rounding is
//     applied to it.
// ---------------------------------------------------------------------------

// Any fixed result of the largest double is 309 integer digits, a point, 100
// fractional digits and a NUL; the tie path requests one more digit.
static const int kcchToCharsBuf = 512;
// Largest significant-digit count produced on the fast paths: toFixed of a
// tie is at most 2^74, toExponential/toPrecision keep at most 101 digits.
static const int kcchToCharsDigits = 128;

// True iff 'dbl' (finite, positive, non-zero) lies exactly halfway between the
// two decimals that bracket it at scale 10^p, i.e. iff dbl * 2 * 10^(-p) is an
// odd integer. Only there do the two formatters disagree: std::to_chars rounds
// a tie to even while ECMAScript picks the larger value.
static bool FExactDecimalTie(double dbl, int p)
{
    Assert(Js::NumberUtilities::IsFinite(dbl));
    Assert(dbl > 0);

    const uint32 luHi = Js::NumberUtilities::LuHiDbl(dbl);
    const uint32 luLo = Js::NumberUtilities::LuLoDbl(dbl);
    const int wExp2 = (int)((luHi >> 20) & 0x07FF);
    uint64 mq = (0 != wExp2)
        ? ((((uint64)(luHi & 0x000FFFFF)) << 32) | luLo) | (1ULL << 52)
        : (((uint64)luHi << 32) | luLo);
    const int wExp2Adj = (0 != wExp2) ? wExp2 - 1075 : -1074;

    // dbl == mq * 2^(wExp2Adj); strip the trailing zero bits so that mq is odd.
    int cTz = 0;
    while (0 == (mq & 1))
    {
        mq >>= 1;
        ++cTz;
    }
    Assert(0 != mq);

    // dbl * 2 * 10^(-p) == mq * 5^(-p) * 2^(wExp2Adj + cTz + 1 - p): an odd
    // integer only when the power of two is exactly 1.
    if (wExp2Adj + cTz + 1 - p != 0)
    {
        return false;
    }
    if (p > 0)
    {
        // 5^23 exceeds 2^53, so no mantissa is divisible by it.
        if (p > 22)
        {
            return false;
        }
        uint64 mq5 = 1;
        for (int i = 0; i < p; ++i)
        {
            mq5 *= 5;
        }
        return 0 == (mq % mq5);
    }
    return true;
}

// Parse a std::to_chars scientific result "d.ddde+/-XX" (the point and the
// fraction are absent at precision 0) into its significant digits and the
// decimal exponent of the first digit: value == 0.d1d2...dn * 10^*pExp10.
static bool FParseToCharsScientific(_In_reads_(pchEnd - pch) const char* pch, const char* pchEnd,
                                    _Out_writes_(cdigits) char* digits, int cdigits, int* pn, int* pExp10)
{
    if (pchEnd - pch < 3 || *pch < '1' || *pch > '9')
    {
        return false;
    }
    int n = 0;
    digits[n++] = *pch++;
    if (pch < pchEnd && '.' == *pch)
    {
        ++pch;
        while (pch < pchEnd && *pch >= '0' && *pch <= '9')
        {
            if (n >= cdigits)
            {
                return false;
            }
            digits[n++] = *pch++;
        }
    }
    if (pch == pchEnd || 'e' != *pch)
    {
        return false;
    }
    ++pch;
    bool fNeg = false;
    if (pch < pchEnd && ('+' == *pch || '-' == *pch))
    {
        fNeg = ('-' == *pch);
        ++pch;
    }
    if (pch == pchEnd)
    {
        return false;
    }
    int exp = 0;
    while (pch < pchEnd && *pch >= '0' && *pch <= '9')
    {
        exp = exp * 10 + (*pch - '0');
        ++pch;
    }
    if (pch != pchEnd)
    {
        return false;
    }
    *pn = n;
    *pExp10 = (fNeg ? -exp : exp) + 1;
    return true;
}

// Parse an exact std::to_chars fixed result "ddd.dd" / "0.00dd" into its
// significant digits (leading and trailing zeros dropped) and the decimal
// exponent of the first digit.
static bool FParseToCharsFixed(_In_reads_(pchEnd - pch) const char* pch, const char* pchEnd,
                               _Out_writes_(cdigits) char* digits, int cdigits, int* pn, int* pExp10)
{
    const char* pchStart = pch;
    while (pch < pchEnd && *pch >= '0' && *pch <= '9')
    {
        ++pch;
    }
    const int cInt = (int)(pch - pchStart);
    const char* pchFrac = pch;
    int cFrac = 0;
    if (pch < pchEnd)
    {
        if ('.' != *pch)
        {
            return false;
        }
        ++pch;
        pchFrac = pch;
        while (pch < pchEnd && *pch >= '0' && *pch <= '9')
        {
            ++pch;
        }
        cFrac = (int)(pch - pchFrac);
    }
    if (pch != pchEnd || 0 == cInt)
    {
        return false;
    }

    int n = 0;
    int exp10 = 0;
    bool fStarted = false;
    for (int k = 0; k < cInt + cFrac; ++k)
    {
        const char ch = (k < cInt) ? pchStart[k] : pchFrac[k - cInt];
        if (!fStarted)
        {
            if ('0' == ch)
            {
                continue;
            }
            // The digit at concatenated index k has scale 10^(cInt - k - 1).
            fStarted = true;
            exp10 = cInt - k;
        }
        if (n >= cdigits)
        {
            return false;
        }
        digits[n++] = ch;
    }
    if (!fStarted)
    {
        return false;
    }
    while (n > 1 && '0' == digits[n - 1])
    {
        --n;
    }
    *pn = n;
    *pExp10 = exp10;
    return true;
}

// FormatExactDouble's result via std::to_chars at the requested precision.
// Returns the character count including the NUL, or 0 when std::to_chars
// failed (the caller then falls back to FormatExactDouble).
static int FormatExactDoubleFast(double dbl, NumberUtilities::FormatType ft, int nDigits, __out_ecount(cchDst) char16 *pchDst, int cchDst)
{
    const bool negative = dbl < 0;
    if (negative)
    {
        dbl = -dbl;
    }

    char buf[kcchToCharsBuf];
    char out[kcchToCharsBuf];
    char digits[kcchToCharsDigits];
    int len;

    if (dbl == 0)
    {
        const bool exponential = (ft == NumberUtilities::FormatExponential);
        const int fractionDigits = (ft == NumberUtilities::FormatPrecision) ? nDigits - 1 : nDigits;
        len = RenderExactZero(out, negative, exponential, fractionDigits);
    }
    else if (ft == NumberUtilities::FormatFixed)
    {
        if (!FExactDecimalTie(dbl, -nDigits))
        {
            // Correctly rounded, which for a non-tie is the ECMAScript result.
            std::to_chars_result res = std::to_chars(buf, buf + sizeof(buf), dbl, std::chars_format::fixed, nDigits);
            if (res.ec != std::errc() || res.ptr == buf)
            {
                return 0;
            }
            len = (int)(res.ptr - buf);
            if (len + 1 + (negative ? 1 : 0) > (int)sizeof(out))
            {
                return 0;
            }
            if (negative)
            {
                out[0] = '-';
                js_memcpy_s(out + 1, sizeof(out) - 1, buf, len);
                ++len;
            }
            else
            {
                js_memcpy_s(out, sizeof(out), buf, len);
            }
            out[len] = '\0';
        }
        else
        {
            // Tie: one more fractional digit exposes the exact expansion.
            std::to_chars_result res = std::to_chars(buf, buf + sizeof(buf), dbl, std::chars_format::fixed, nDigits + 1);
            if (res.ec != std::errc())
            {
                return 0;
            }
            int n = 0;
            int exp10 = 0;
            if (!FParseToCharsFixed(buf, res.ptr, digits, _countof(digits), &n, &exp10))
            {
                return 0;
            }
            const int keep = exp10 + nDigits;
            if (keep < 0)
            {
                len = RenderExactZero(out, negative, false, nDigits);
            }
            else if (keep == 0)
            {
                // A tie has digits[0] == '5', but mirror the legacy branches.
                if (digits[0] < '5')
                {
                    len = RenderExactZero(out, negative, false, nDigits);
                }
                else if (nDigits == 0)
                {
                    len = 0;
                    if (negative)
                    {
                        out[len++] = '-';
                    }
                    out[len++] = '1';
                    out[len] = '\0';
                }
                else
                {
                    len = 0;
                    if (negative)
                    {
                        out[len++] = '-';
                    }
                    out[len++] = '0';
                    out[len++] = '.';
                    for (int i = 0; i < nDigits - 1; ++i)
                    {
                        out[len++] = '0';
                    }
                    out[len++] = '1';
                    out[len] = '\0';
                }
            }
            else
            {
                n = RoundExactDigits(digits, n, keep, &exp10);
                len = RenderExactFixed(out, digits, n, exp10, nDigits, negative);
            }
        }
    }
    else
    {
        const int keep = (ft == NumberUtilities::FormatExponential) ? nDigits + 1 : nDigits;
        if (keep <= 0)
        {
            return 0;
        }
        std::to_chars_result res = std::to_chars(buf, buf + sizeof(buf), dbl, std::chars_format::scientific, keep - 1);
        if (res.ec != std::errc())
        {
            return 0;
        }
        int n = 0;
        int exp10 = 0;
        if (!FParseToCharsScientific(buf, res.ptr, digits, _countof(digits), &n, &exp10) || n != keep)
        {
            return 0;
        }
        // exp10 is the exponent after rounding. A rounding carry can only flag
        // a tie at a value that is exact at this precision (x * 2 * 10^(-p) is
        // 5 * odd), so the exact redigitisation below is always carry-free.
        if (FExactDecimalTie(dbl, exp10 - keep))
        {
            res = std::to_chars(buf, buf + sizeof(buf), dbl, std::chars_format::scientific, keep);
            if (res.ec != std::errc())
            {
                return 0;
            }
            if (!FParseToCharsScientific(buf, res.ptr, digits, _countof(digits), &n, &exp10) || n != keep + 1)
            {
                return 0;
            }
            n = RoundExactDigits(digits, n, keep, &exp10);
        }

        if (ft == NumberUtilities::FormatExponential)
        {
            len = RenderExactExponential(out, digits, n, exp10, nDigits, negative);
        }
        else
        {
            Assert(ft == NumberUtilities::FormatPrecision);
            const int exp = exp10 - 1;
            if (exp < -6 || exp >= nDigits)
            {
                len = RenderExactExponential(out, digits, n, exp10, nDigits - 1, negative);
            }
            else
            {
                len = RenderExactFixed(out, digits, n, exp10, nDigits - exp10, negative);
            }
        }
    }

    Assert(len > 0 && len + 1 <= (int)sizeof(out));
    if (cchDst >= len + 1)
    {
        for (int i = 0; i <= len; ++i)
        {
            pchDst[i] = (char16)out[i];
        }
    }
    return len + 1;
}

#ifdef ENABLE_DEBUG_CONFIG_OPTIONS
// -VerifyNumberToString check for the shortest digits, run after
// FShortestDigitsToChars produced (rgbFast, pbLimFast, wExp10Fast).
//
// The two generators legitimately differ: both strings are shortest and round
// trip, but the legacy one is not always the candidate closest to the value
// that ES2021 Number::toString requires (it picks the farther one in about 14%
// of cases, up or down, and the odd one on every exact tie; V8, JavaScriptCore
// and Python print the closer, and on a tie the even, candidate).
// Fails fast unless the std::to_chars digits round trip, are no longer than
// the legacy digits, and, when the two differ, are the closer candidate (or
// the even one on an exact tie).
static void VerifyShortestDigits(double dbl, const byte *rgbFast, const byte *pbLimFast, int wExp10Fast,
                                 const byte *rgbLegacy, const byte *pbLimLegacy, int wExp10Legacy)
{
    char16 rgch[kcbMaxRgb + 32];
    int n = FormatDigits(const_cast<byte *>(rgbFast), const_cast<byte *>(pbLimFast), wExp10Fast, rgch, _countof(rgch));
    const char16 *pchEnd = nullptr;
    LikelyNumberType likelyInt = LikelyNumberType::Int;
    double dblT = Js::NumberUtilities::StrToDbl<char16>(rgch, &pchEnd, likelyInt);
    AssertOrFailFast(n > 0 && 0 == *pchEnd && dblT == dbl);

    const int cFast = (int)(pbLimFast - rgbFast);
    const int cLegacy = (int)(pbLimLegacy - rgbLegacy);
    AssertOrFailFast(cFast <= cLegacy);
    if (cFast != cLegacy || 0 == memcmp(rgbFast, rgbLegacy, cFast))
    {
        return;
    }
    AssertOrFailFast(wExp10Fast == wExp10Legacy);
    AssertOrFailFast(cFast <= 17);
    if (cFast > 17)
    {
        return;
    }

    // Exact digits of dbl: dbl == 0.xd * 10^wExp10.
    char digits[kcchExactSigDigits + 1];
    int nExact = 0;
    int exp10 = 0;
    AssertOrFailFast(GetExactSignificantDigits(dbl, digits, &nExact, &exp10) && exp10 == wExp10Fast);

    // The midpoint of the two candidates 0.rgbLo and 0.rgbHi (same length and
    // exponent) is 0.rgbMid with Md == (DL + DH) * 5, exactly one digit longer.
    const bool fFastIsLo = memcmp(rgbFast, rgbLegacy, cFast) < 0;
    const byte *rgbLo = fFastIsLo ? rgbFast : rgbLegacy;
    const byte *rgbHi = fFastIsLo ? rgbLegacy : rgbFast;
    uint64 dl = 0;
    uint64 dh = 0;
    for (int i = 0; i < cFast; ++i)
    {
        dl = dl * 10 + rgbLo[i];
        dh = dh * 10 + rgbHi[i];
    }
    uint64 mq = (dl + dh) * 5;
    byte rgbMid[kcbMaxRgb + 2];
    for (int i = cFast; i >= 0; --i)
    {
        rgbMid[i] = (byte)(mq % 10);
        mq /= 10;
    }
    Assert(0 == mq);

    // dbl is closer to rgbLo iff 0.xd < 0.rgbMid.
    int cmp = 0;
    for (int i = 0; i <= cFast; ++i)
    {
        const int xd = (i < nExact) ? (digits[i] - '0') : 0;
        if (xd != rgbMid[i])
        {
            cmp = (xd < rgbMid[i]) ? -1 : 1;
            break;
        }
    }
    if (0 == cmp)
    {
        for (int i = cFast + 1; i < nExact; ++i)
        {
            if ('0' != digits[i])
            {
                cmp = 1;
                break;
            }
        }
    }
    if (cmp < 0)
    {
        AssertOrFailFast(fFastIsLo);
    }
    else if (cmp > 0)
    {
        AssertOrFailFast(!fFastIsLo);
    }
    else
    {
        // ES2021: of two equally close candidates pick the even one.
        AssertOrFailFast(0 == (rgbFast[cFast - 1] & 1));
    }
}
#endif // ENABLE_DEBUG_CONFIG_OPTIONS
#endif // NUMBERUTILS_EXACT_FORMATTING

/*
* Format a number according to the given 'FormatType'. Used by
* the toFixed, toExponential and toPrecision methods.
* If 'ft' is FormatFixed or FormatExponential then nDigits is the
* number of fractional digits. If ft is FormatPrecision then nDigits
* is the precision.
*
* Returns the number of chars. in the result. If 'nDstBufSize'
* is less than this number, no data is written to the buffer 'pchDst'.
*/

// FDblToStr's body, shared by the legacy front end and the std::to_chars front
// end (fUseToChars). Any std::to_chars failure falls through to the legacy
// generator inside the same instantiation.
template <bool fUseToChars>
static int FDblToStrImpl(double dbl, Js::NumberUtilities::FormatType ft, int nDigits, __out_ecount(cchDst) char16 *pchDst, int cchDst);

// NonZeroFiniteDblToStr's body, shared by the legacy front end and the
// Dragonbox front end (fUseDragonbox selects direct Dragonbox formatting).
template <bool fUseDragonbox>
static charcount_t NonZeroFiniteDblToStrImpl(double dbl, __out_ecount(cchDst) OLECHAR *pchDst, int cchDst);

int Js::NumberUtilities::FDblToStr(double dbl, Js::NumberUtilities::FormatType ft, int nDigits, __out_ecount(cchDst) char16 *pchDst, int cchDst)
{
#if NUMBERUTILS_EXACT_FORMATTING
#ifdef ENABLE_DEBUG_CONFIG_OPTIONS
    if (CONFIG_FLAG(VerifyNumberToString) && nDigits >= 0)
    {
        // Requested-digit formats: the two formatters must agree exactly.
        char16 rgchFast[kcchToCharsBuf];
        char16 rgchLegacy[kcchToCharsBuf];
        int nFast = FDblToStrImpl<true>(dbl, ft, nDigits, rgchFast, _countof(rgchFast));
        int nLegacy = FDblToStrImpl<false>(dbl, ft, nDigits, rgchLegacy, _countof(rgchLegacy));
        AssertOrFailFast(nFast == nLegacy && nFast <= (int)_countof(rgchFast) && (nFast <= 0 || 0 == wcscmp(rgchFast, rgchLegacy)));
        if (nLegacy > 0 && cchDst >= nLegacy)
        {
            js_memcpy_s(pchDst, cchDst * sizeof(char16), rgchLegacy, nLegacy * sizeof(char16));
        }
        return nLegacy;
    }
    if (CONFIG_FLAG(LegacyNumberToString))
    {
        return FDblToStrImpl<false>(dbl, ft, nDigits, pchDst, cchDst);
    }
#endif
    return FDblToStrImpl<true>(dbl, ft, nDigits, pchDst, cchDst);
#else
    return FDblToStrImpl<false>(dbl, ft, nDigits, pchDst, cchDst);
#endif
}

// FDblToStr's body, shared by the legacy front end and the std::to_chars front
// end (fUseToChars). Any std::to_chars failure falls through to the legacy
// generator inside the same instantiation.
template <bool fUseToChars>
static int FDblToStrImpl(double dbl, Js::NumberUtilities::FormatType ft, int nDigits, __out_ecount(cchDst) char16 *pchDst, int cchDst)
{
    int n = 0; // the no. of chars in the result.
    int wExp10 = 0;
    byte rgb[kcbMaxRgb];
    byte *pbLim = nullptr;

    if (!Js::NumberUtilities::IsFinite(dbl))
    {
        if (Js::NumberUtilities::IsNan(dbl))
        {
            n = 4; //(int)wcslen(OLESTR("NaN")) + 1;
            if( cchDst >= n )
                wcscpy_s(pchDst, cchDst, _u("NaN"));
        }
        else
        {
            n = 9; //(int)wcslen(OLESTR("Infinity")) + 1;
            int neg = 0;
            if (dbl < 0 )
            {
                neg = 1;
                n++;
            }
            if( cchDst >= n )
            {
                if (neg)
                    *pchDst++ = '-';
                wcscpy_s(pchDst, cchDst - neg, _u("Infinity"));
            }
        }
        return n;
    }
    // Freestanding Dragonbox / 128-bit half-up fast paths for common
    // requested-digit calls (toFixed 0..16, toExponential 0..15, toPrecision 1..16).
    if (nDigits >= 0 && fUseToChars)
    {
        static_assert(Js::NumberUtilities::FormatFixed == 0, "FormatFixed enum value");
        static_assert(Js::NumberUtilities::FormatExponential == 1, "FormatExponential enum value");
        static_assert(Js::NumberUtilities::FormatPrecision == 2, "FormatPrecision enum value");
        const int nFast = (ft == Js::NumberUtilities::FormatFixed)
            ? Js::Dragonbox::FormatFixedFast(dbl, nDigits, pchDst, cchDst)
            : Js::Dragonbox::FormatExpOrPrecFast(dbl, static_cast<int>(ft), nDigits, pchDst, cchDst);
        if (nFast > 0)
        {
            return nFast;
        }
    }
#if NUMBERUTILS_EXACT_FORMATTING
    // Every requested-digit format goes through the exact decimal expansion.
    // The legacy BCD paths compute at most 20 significant digits (and their
    // fast path can return fewer), so they misround at any digit count when
    // the value sits near a boundary: 1.2345e27.toPrecision(4) rounded up,
    // 0.1.toExponential(16) lost a digit, and 5e-324.toExponential(1) read
    // "5.0e-324". The shortest -1 forms use the shortest-digit path below.
    if (nDigits >= 0)
    {
        int nExact = fUseToChars ? FormatExactDoubleFast(dbl, ft, nDigits, pchDst, cchDst) : 0;
        if (0 == nExact)
        {
            nExact = FormatExactDouble(dbl, ft, nDigits, pchDst, cchDst);
        }
        if (nExact > 0)
        {
            return nExact;
        }
    }
#endif
    if (0 == dbl)
    {
        rgb[0] = 0;
        pbLim = &rgb[1];
        wExp10 = 1;
    }
    else
    {
        // Handle the sign.
        if (Js::NumberUtilities::LuHiDbl(dbl) & 0x80000000)
        {
            n++;
            if(cchDst >= n)
            {
                *pchDst++ = '-';
                cchDst--;
            }
            Js::NumberUtilities::LuHiDbl(dbl) &= 0x7FFFFFFF;
        }

        BOOL fHaveDigits = FALSE;
        // The shortest forms (nDigits < 0) take the Dragonbox digits.
        if (fUseToChars && nDigits < 0)
        {
            Js::Dragonbox::DecimalToDigits(Js::NumberUtilities::ToSpecial(dbl), rgb, &wExp10, &pbLim);
            fHaveDigits = TRUE;
#if NUMBERUTILS_EXACT_FORMATTING && defined(ENABLE_DEBUG_CONFIG_OPTIONS)
            if (CONFIG_FLAG(VerifyNumberToString))
            {
                byte rgbLegacy[kcbMaxRgb];
                int wExp10Legacy = 0;
                byte *pbLimLegacy = nullptr;
                if (FDblToRgbFast(dbl, rgbLegacy, &wExp10Legacy, &pbLimLegacy) ||
                    FDblToRgbPrecise(dbl, rgbLegacy, &wExp10Legacy, &pbLimLegacy))
                {
                    VerifyShortestDigits(dbl, rgb, pbLim, wExp10, rgbLegacy, pbLimLegacy, wExp10Legacy);
                }
            }
#endif
        }
        // in case we restrict the number of digits, do not push for a higher bound
        if (!fHaveDigits && !FDblToRgbFast(dbl, rgb, &wExp10, &pbLim, nDigits) &&
            !FDblToRgbPrecise(dbl, rgb, &wExp10, &pbLim, nDigits))
        {
            AssertMsg(FALSE, "Failure in FDblToRgbPrecise");
            return FALSE;
        }
    }

    // We have to round up and truncate the BCD representation of the mantissa
    // to the length required by the format.
    byte rgbAdj[kcbMaxRgb];
    byte *pbLimAdj = NULL;

    switch(ft)
    {
    case Js::NumberUtilities::FormatFixed:
        if( nDigits >= 0 )
        {
            //Either session pointer is null or session is in compat mode switch to compat handling
            if ((wExp10 + nDigits) > 0)
            {
                AnalysisAssert(wExp10 + nDigits + 1 <= kcbMaxRgb);
                wExp10 += RoundTo(rgb, pbLim, wExp10 + nDigits, rgbAdj, &pbLimAdj);
            }
            else
            {
                //Special case: When negative power of 10 is more than most significant digit.
                if( rgb[0] >= 5 )
                {
                    rgbAdj[0] = 1;
                    wExp10 += 1;
                }
                else
                    rgbAdj[0] = 0;
                pbLimAdj = rgbAdj + 1;
            }
        }
        else
            RoundTo( rgb, pbLim, kcbMaxRgb-1, rgbAdj, &pbLimAdj );
        n += FormatDigitsFixed(rgbAdj, pbLimAdj, wExp10, nDigits, pchDst, cchDst);
        break;

    case Js::NumberUtilities::FormatExponential:
        if (nDigits >= 0)
        {
            AnalysisAssert(nDigits + 2 <= kcbMaxRgb);
            wExp10 += RoundTo(rgb, pbLim, nDigits + 1, rgbAdj, &pbLimAdj);
        }
        else
            RoundTo( rgb, pbLim, kcbMaxRgb-1, rgbAdj, &pbLimAdj );
        n += FormatDigitsExponential(rgbAdj, pbLimAdj, wExp10 , nDigits, pchDst, cchDst);
        break;

    case Js::NumberUtilities::FormatPrecision:
        AnalysisAssert(nDigits + 1 <= kcbMaxRgb);
        wExp10 += RoundTo( rgb, pbLim, nDigits, rgbAdj, &pbLimAdj );

        // NOTE: the 'e' in the toPrecision algorithm in the ECMA standard is equal to wExp - 1.
        if( wExp10 - 1 < -6 || wExp10 - 1 >= nDigits )
            n += FormatDigitsExponential(rgbAdj, pbLimAdj, wExp10, nDigits - 1, pchDst, cchDst);
        else
            n += FormatDigitsFixed(rgbAdj, pbLimAdj, wExp10, nDigits - wExp10, pchDst, cchDst);
        break;
    }
    return n;
}

BOOL Js::NumberUtilities::FDblToStr(double dbl, __out_ecount(cchDst) char16 *pchDst, int cchDst)
{
    if (!Js::NumberUtilities::IsFinite(dbl))
    {
        if (Js::NumberUtilities::IsNan(dbl))
            return 0 == wcscpy_s(pchDst, cchDst, _u("NaN"));
        else
        {
            if (dbl < 0)
            {
                if (cchDst < 10) return FALSE;
                *pchDst++ = '-';
                cchDst--;
            }

            return 0 == wcscpy_s(pchDst, cchDst, _u("Infinity"));
        }
    }

    if (0 == dbl)
    {
        if (cchDst < 2) return FALSE;
        *pchDst++ = '0';
        *pchDst = 0;
        return TRUE;
    }

    return FNonZeroFiniteDblToStr(dbl, pchDst, cchDst);
}

BOOL Js::NumberUtilities::FNonZeroFiniteDblToStr(double dbl, __out_ecount(cchDst) OLECHAR *pchDst, int cchDst)
{
    return NonZeroFiniteDblToStr(dbl, pchDst, cchDst) > 0;
}

charcount_t Js::NumberUtilities::NonZeroFiniteDblToStr(double dbl, _Out_writes_(cchDst) char16* pchDst, int cchDst)
{
#ifdef ENABLE_DEBUG_CONFIG_OPTIONS
    if (CONFIG_FLAG(LegacyNumberToString))
    {
        return NonZeroFiniteDblToStrImpl<false>(dbl, pchDst, cchDst);
    }
#endif
    return NonZeroFiniteDblToStrImpl<true>(dbl, pchDst, cchDst);
}

// NonZeroFiniteDblToStr's body, shared by the legacy front end and the
// Dragonbox front end (fUseDragonbox selects direct Dragonbox formatting).
template <bool fUseDragonbox>
static charcount_t NonZeroFiniteDblToStrImpl(double dbl, __out_ecount(cchDst) OLECHAR *pchDst, int cchDst)
{
    Assert(Js::NumberUtilities::IsFinite(dbl));
    Assert(dbl != 0);

#if DBG
    const double origDbl = dbl;
    {
        double absDbl = dbl;
        Js::NumberUtilities::LuHiDbl(absDbl) &= 0x7FFFFFFF;
        int wExp10Dbg;
        byte rgbDbg[kcbMaxRgb];
        byte *pbLimDbg;
        char16 dbgBuf[64];
        const char16 *pchDbg;
        LikelyNumberType likelyIntDbg = LikelyNumberType::Int;

        // In Debug, always call FDblToRgbPrecise and verify that it converts back.
        if (FDblToRgbPrecise(absDbl, rgbDbg, &wExp10Dbg, &pbLimDbg))
        {
            if (FormatDigits(rgbDbg, pbLimDbg, wExp10Dbg, dbgBuf, _countof(dbgBuf)))
            {
                double dblT = Js::NumberUtilities::StrToDbl<char16>(dbgBuf, &pchDbg, likelyIntDbg);
                Assert(0 == *pchDbg);
                Assert(dblT == absDbl);
            }
            else
                AssertMsg(FALSE, "Failure in FormatDigits");
        }
        else
            AssertMsg(FALSE, "Failure in FDblToRgbPrecise");
    }
#endif //DBG

    if (fUseDragonbox)
    {
        const int cchWritten = Js::Dragonbox::FormatToChar16(dbl, pchDst, cchDst);
        if (cchWritten <= 0)
        {
            AssertMsg(FALSE, "Failure in Dragonbox::FormatToChar16");
            return 0;
        }
#if NUMBERUTILS_EXACT_FORMATTING && defined(ENABLE_DEBUG_CONFIG_OPTIONS)
        if (CONFIG_FLAG(VerifyNumberToString))
        {
            double absDbl = dbl;
            Js::NumberUtilities::LuHiDbl(absDbl) &= 0x7FFFFFFF;
            byte rgb[kcbMaxRgb];
            int wExp10 = 0;
            byte *pbLim = nullptr;
            Js::Dragonbox::DecimalToDigits(Js::NumberUtilities::ToSpecial(absDbl), rgb, &wExp10, &pbLim);

            byte rgbLegacy[kcbMaxRgb];
            int wExp10Legacy = 0;
            byte *pbLimLegacy = nullptr;
            if (FDblToRgbFast(absDbl, rgbLegacy, &wExp10Legacy, &pbLimLegacy) ||
                FDblToRgbPrecise(absDbl, rgbLegacy, &wExp10Legacy, &pbLimLegacy))
            {
                VerifyShortestDigits(absDbl, rgb, pbLim, wExp10, rgbLegacy, pbLimLegacy, wExp10Legacy);
            }
        }
#endif
#if DBG
        const char16 *pch;
        LikelyNumberType likelyInt = LikelyNumberType::Int;
        double dblT = Js::NumberUtilities::StrToDbl<char16>(pchDst, &pch, likelyInt);
        Assert(0 == *pch);
        Assert(pch - pchDst == cchWritten);
        Assert(dblT == origDbl);
#endif //DBG
        return static_cast<charcount_t>(cchWritten);
    }

    int wExp10;
    byte rgb[kcbMaxRgb];
    byte *pbLim;
    int prefixLen = 0;

    // Handle the sign.
    if (Js::NumberUtilities::LuHiDbl(dbl) & 0x80000000)
    {
        if (cchDst < 2) return 0;
        *pchDst++ = '-';
        cchDst--;
        prefixLen = 1;
        Js::NumberUtilities::LuHiDbl(dbl) &= 0x7FFFFFFF;
    }

    if (!FDblToRgbFast(dbl, rgb, &wExp10, &pbLim) &&
        !FDblToRgbPrecise(dbl, rgb, &wExp10, &pbLim))
    {
        AssertMsg(FALSE, "Failure in FDblToRgbPrecise");
        return 0;
    }

    int cchBody = 0;
    if (!FormatDigits(rgb, pbLim, wExp10, pchDst, cchDst, &cchBody))
    {
        AssertMsg(FALSE, "Failure in FormatDigits");
        return 0;
    }

#if DBG
    const char16 *pch;
    LikelyNumberType likelyInt = LikelyNumberType::Int;
    double dblT = Js::NumberUtilities::StrToDbl<char16>(pchDst, &pch, likelyInt);
    Assert(0 == *pch);
    Assert(pch - pchDst == cchBody);
    Assert(dblT == dbl);
#endif //DBG

    return static_cast<charcount_t>(prefixLen + cchBody);
}

//
// Convert a non-Nan, non-Zero, non-Infinite double value to string representation 
// with given radix. (Moved from JavascriptNumber.cpp, back compat port of FDblToStrRadix()).
//
_Success_(return)
BOOL Js::NumberUtilities::FNonZeroFiniteDblToStr(double dbl, _In_range_(2, 36) int radix, _Out_writes_(nDstBufSize) WCHAR* psz, int nDstBufSize)
{
    return NonZeroFiniteDblToStr(dbl, radix, psz, nDstBufSize) > 0;
}

static bool RadixInitUInt64(BigUInt* value, uint64 v)
{
    Assert(v != 0);
    uint32 limbs[2] = { static_cast<uint32>(v), static_cast<uint32>(v >> 32) };
    return value->FInitFromRglu(limbs, limbs[1] != 0 ? 2 : 1);
}

static bool RadixCopyBigUInt(BigUInt* dst, BigUInt* src)
{
    return dst->FInitFromBigint(src);
}

static bool RadixMulPow(BigUInt* value, int radix, int exponent)
{
    Assert(exponent >= 0);
    if (exponent == 0)
    {
        return true;
    }
    if ((radix & (radix - 1)) == 0)
    {
        int shift;
        switch (radix)
        {
        case 2: shift = 1; break;
        case 4: shift = 2; break;
        case 8: shift = 3; break;
        case 16: shift = 4; break;
        default: shift = 5; break; // 32
        }
        return value->FShiftLeft(exponent * shift);
    }
    for (int i = 0; i < exponent; i++)
    {
        if (!value->FMulAdd(static_cast<uint32>(radix), 0))
        {
            return false;
        }
    }
    return true;
}

// Compares num/den with radix^exponent exactly.
static bool RadixCompareRationalToPow(BigUInt* num, BigUInt* den, int radix, int exponent, int* cmp)
{
    if (exponent >= 0)
    {
        BigUInt rhs;
        if (!RadixCopyBigUInt(&rhs, den) || !RadixMulPow(&rhs, radix, exponent))
        {
            return false;
        }
        *cmp = num->Compare(&rhs);
    }
    else
    {
        BigUInt lhs;
        if (!RadixCopyBigUInt(&lhs, num) || !RadixMulPow(&lhs, radix, -exponent))
        {
            return false;
        }
        *cmp = lhs.Compare(den);
    }
    return true;
}

// Exact shortest round-tripping radix conversion (base 2..36). Uses the
// rounding interval of the double (open when the mantissa is odd because of
// round-to-nearest-even) and extracts the minimal digit sequence that lands
// inside it, with exact big-integer arithmetic.
charcount_t Js::NumberUtilities::NonZeroFiniteDblToStr(double dbl, _In_range_(2, 36) int radix, _Out_writes_(nDstBufSize) char16* psz, int nDstBufSize)
{
    Assert(!Js::NumberUtilities::IsNan(dbl));
    Assert(dbl != 0);
    Assert(Js::NumberUtilities::IsFinite(dbl));

    Assert(radix != 10);
    Assert(radix >= 2 && radix <= 36);

    int len = nDstBufSize;
    char16* ppsz = psz;

    // handle negative number
    if (0x80000000 & Js::NumberUtilities::LuHiDbl(dbl))
    {
        if (len < 2)
        {
            return 0;
        }
        *ppsz++ = '-';
        len--;
        Js::NumberUtilities::LuHiDbl(dbl) &= 0x7FFFFFFF;
    }

    // Fast path for exact integers whose exact positional digit sequence is
    // also the minimal round-tripping conversion: [1, 2^53] for all radices,
    // and [1, 2^64 - 1] for power-of-two radices.
    {
        const uint64 bits = Js::NumberUtilities::ToSpecial(dbl);
        const int intExp = static_cast<int>((bits >> 52) & 0x7FFULL) - 1023;
        if (intExp >= 0 && intExp <= 63)
        {
            const uint64 mant = (1ULL << 52) | (bits & 0x000FFFFFFFFFFFFFULL);
            bool exactInt = false;
            uint64 intVal = 0;
            if (intExp <= 52)
            {
                const int fracBits = 52 - intExp;
                const uint64 fracMask = (1ULL << fracBits) - 1ULL;
                if ((mant & fracMask) == 0)
                {
                    intVal = mant >> fracBits;
                    exactInt = true;
                }
            }
            else
            {
                intVal = mant << (intExp - 52);
                exactInt = true;
            }

            const bool powerOfTwoRadix = (radix & (radix - 1)) == 0;
            if (exactInt && intVal != 0 &&
                (intVal <= (1ULL << 53) || powerOfTwoRadix))
            {
                char16 reversed[65];
                int digitCount = 0;
                if (powerOfTwoRadix)
                {
                    int shift;
                    switch (radix)
                    {
                    case 2: shift = 1; break;
                    case 4: shift = 2; break;
                    case 8: shift = 3; break;
                    case 16: shift = 4; break;
                    default: shift = 5; break; // 32
                    }
                    const uint64 mask = static_cast<uint64>(radix - 1);
                    do
                    {
                        reversed[digitCount++] = ToDigit(static_cast<int32>(intVal & mask));
                        intVal >>= shift;
                    } while (intVal != 0);
                }
                else if (intVal <= UINT32_MAX)
                {
                    uint32 u32 = static_cast<uint32>(intVal);
                    const uint32 r = static_cast<uint32>(radix);
                    do
                    {
                        reversed[digitCount++] = ToDigit(static_cast<int32>(u32 % r));
                        u32 /= r;
                    } while (u32 != 0);
                }
                else
                {
                    const uint64 r = static_cast<uint64>(radix);
                    do
                    {
                        reversed[digitCount++] = ToDigit(static_cast<int32>(intVal % r));
                        intVal /= r;
                    } while (intVal != 0);
                }

                if (len < digitCount + 1)
                {
                    return 0;
                }
                for (int cch = digitCount - 1; cch >= 0; --cch)
                {
                    *ppsz++ = reversed[cch];
                }
                *ppsz = 0;
                return static_cast<charcount_t>(ppsz - psz);
            }
        }
    }

    const uint32 hi = Js::NumberUtilities::LuHiDbl(dbl);
    const uint32 lo = Js::NumberUtilities::LuLoDbl(dbl);
    const int rawExp = static_cast<int>((hi & 0x7FF00000) >> 20);
    const uint64 frac = (static_cast<uint64>(hi & 0x000FFFFF) << 32) | lo;
    uint64 mantissa;
    int exp2;
    if (rawExp == 0)
    {
        mantissa = frac;
        exp2 = -1074;
    }
    else
    {
        mantissa = frac | (1ULL << 52);
        exp2 = rawExp - 1075;
    }
    Assert(mantissa != 0);

    // x = mantissa * 2^exp2. All rounding-interval endpoints share the
    // common unit 2^(exp2 - 2): x = 4m, lower/upper midpoint = 4m -/+ 2,
    // with the lower midpoint half an ulp closer for a power-of-two binade.
    const bool inclusiveBounds = (mantissa & 1) == 0;
    const bool lowerHalfUlp = rawExp > 1 && (frac == 0);
    const uint64 xNumerator = mantissa * 4;
    const uint64 lowerNumerator = xNumerator - (lowerHalfUlp ? 1 : 2);
    const uint64 upperNumerator = xNumerator + 2;
    const int commonShift = exp2 - 2;

    BigUInt X, L, U, D;
    if (!RadixInitUInt64(&X, xNumerator) ||
        !RadixInitUInt64(&L, lowerNumerator) ||
        !RadixInitUInt64(&U, upperNumerator))
    {
        return 0;
    }
    if (commonShift >= 0)
    {
        if (!X.FShiftLeft(commonShift) || !L.FShiftLeft(commonShift) || !U.FShiftLeft(commonShift))
        {
            return 0;
        }
        uint32 one = 1;
        if (!D.FInitFromRglu(&one, 1))
        {
            return 0;
        }
    }
    else
    {
        uint32 one = 1;
        if (!D.FInitFromRglu(&one, 1) || !D.FShiftLeft(-commonShift))
        {
            return 0;
        }
    }

    // Find n such that radix^(n-1) <= x < radix^n. The floating estimate is
    // corrected with exact rational comparisons.
    double estimate = floor(log(dbl) / log(static_cast<double>(radix))) + 1.0;
    Assert(estimate > -2000.0 && estimate < 2000.0);
    int n = static_cast<int>(estimate);
    for (;;)
    {
        int cmp = 0;
        if (!RadixCompareRationalToPow(&X, &D, radix, n - 1, &cmp))
        {
            return 0;
        }
        if (cmp < 0)
        {
            n--;
            continue;
        }
        if (!RadixCompareRationalToPow(&X, &D, radix, n, &cmp))
        {
            return 0;
        }
        if (cmp >= 0)
        {
            n++;
            continue;
        }
        break;
    }

    // Scale the value and both boundary distances so that R/S is the
    // normalized fraction in [1/radix, 1).
    BigUInt R, S, minusDistance, plusDistance;
    if (!RadixCopyBigUInt(&R, &X) ||
        !RadixCopyBigUInt(&S, &D) ||
        !RadixCopyBigUInt(&minusDistance, &X) ||
        !RadixCopyBigUInt(&plusDistance, &U))
    {
        return 0;
    }
    minusDistance.Subtract(&L);
    plusDistance.Subtract(&X);

    if (n >= 0)
    {
        if (!RadixMulPow(&S, radix, n))
        {
            return 0;
        }
    }
    else
    {
        int scale = -n;
        if (!RadixMulPow(&R, radix, scale) ||
            !RadixMulPow(&minusDistance, radix, scale) ||
            !RadixMulPow(&plusDistance, radix, scale))
        {
            return 0;
        }
    }

    uint8 digits[128];
    int digitCount = 0;
    int significandParity = 0;
    BigUInt highSum, twiceR;
    for (;;)
    {
        if (!R.FMulAdd(static_cast<uint32>(radix), 0) ||
            !minusDistance.FMulAdd(static_cast<uint32>(radix), 0) ||
            !plusDistance.FMulAdd(static_cast<uint32>(radix), 0))
        {
            return 0;
        }

        int digit = 0;
        while (R.Compare(&S) >= 0)
        {
            R.Subtract(&S);
            digit++;
        }
        Assert(digit < radix);
        significandParity = ((significandParity * (radix & 1)) + (digit & 1)) & 1;

        int lowCmp = R.Compare(&minusDistance);
        bool lowOk = inclusiveBounds ? (lowCmp <= 0) : (lowCmp < 0);

        if (!RadixCopyBigUInt(&highSum, &R) || !highSum.FAdd(&plusDistance))
        {
            return 0;
        }
        int highCmp = highSum.Compare(&S);
        bool highOk = inclusiveBounds ? (highCmp >= 0) : (highCmp > 0);

        if (!lowOk && !highOk)
        {
            Assert(digitCount < static_cast<int>(_countof(digits)));
            digits[digitCount++] = static_cast<uint8>(digit);
            continue;
        }

        int chosen = digit;
        if (lowOk && highOk)
        {
            if (!RadixCopyBigUInt(&twiceR, &R) || !twiceR.FShiftLeft(1))
            {
                return 0;
            }
            int twiceCmp = twiceR.Compare(&S);
            if (twiceCmp > 0)
            {
                chosen = digit + 1;
            }
            else if (twiceCmp == 0)
            {
                // Round-to-even on the significand.
                chosen = (significandParity == 0) ? digit : digit + 1;
            }
        }
        else if (highOk)
        {
            chosen = digit + 1;
        }

        Assert(digitCount < static_cast<int>(_countof(digits)));
        digits[digitCount++] = static_cast<uint8>(chosen);

        // Propagate a carry if rounding up produced a radix digit.
        int idx = digitCount - 1;
        while (idx >= 0 && digits[idx] >= radix)
        {
            digits[idx] = static_cast<uint8>(digits[idx] - radix);
            if (idx == 0)
            {
                Assert(digitCount < static_cast<int>(_countof(digits)));
                for (int i = digitCount; i > 0; i--)
                {
                    digits[i] = digits[i - 1];
                }
                digits[0] = 1;
                digitCount++;
                n++;
                break;
            }
            digits[idx - 1]++;
            idx--;
        }
        break;
    }

    while (digitCount > 0 && digits[digitCount - 1] == 0)
    {
        digitCount--;
    }
    Assert(digitCount > 0 && digits[0] != 0);

    // Format the minimal digits in fixed notation (radix != 10 never uses
    // exponential notation in Number.prototype.toString).
    if (n >= digitCount)
    {
        int total = n;
        if (len < total + 1)
        {
            return 0;
        }
        for (int i = 0; i < digitCount; i++)
        {
            *ppsz++ = ToDigit(digits[i]);
        }
        for (int i = digitCount; i < n; i++)
        {
            *ppsz++ = _u('0');
        }
        len -= total;
    }
    else if (n > 0)
    {
        if (len < digitCount + 2)
        {
            return 0;
        }
        for (int i = 0; i < n; i++)
        {
            *ppsz++ = ToDigit(digits[i]);
        }
        *ppsz++ = _u('.');
        for (int i = n; i < digitCount; i++)
        {
            *ppsz++ = ToDigit(digits[i]);
        }
        len -= digitCount + 1;
    }
    else
    {
        int total = 2 + (-n) + digitCount;
        if (len < total + 1)
        {
            return 0;
        }
        *ppsz++ = _u('0');
        *ppsz++ = _u('.');
        for (int i = 0; i < -n; i++)
        {
            *ppsz++ = _u('0');
        }
        for (int i = 0; i < digitCount; i++)
        {
            *ppsz++ = ToDigit(digits[i]);
        }
        len -= total;
    }

    if (len < 1)
    {
        return 0;
    }
    *ppsz = 0;
    return static_cast<charcount_t>(ppsz - psz);
}


static const int64 ci64_2to64 = 0x43F0000000000000;
static const double cdbl_2to64 = *(double*)&ci64_2to64;
double Js::NumberUtilities::DblFromDecimal(DECIMAL * pdecIn)
{
    double dblRet;

    Assert(pdecIn->scale >= 0 && pdecIn->scale < 29);
    __analysis_assume(pdecIn->scale >= 0 && pdecIn->scale < 29);
    if ((LONG)pdecIn->Mid32 < 0)
    {

        dblRet = (cdbl_2to64 + (double)(LONGLONG)pdecIn->Lo64 +
            (double)pdecIn->Hi32 * cdbl_2to64) / g_rgdblTens[pdecIn->scale];
    }
    else
    {
        dblRet = ((double)(LONGLONG)pdecIn->Lo64 +
            (double)pdecIn->Hi32 * cdbl_2to64) / g_rgdblTens[pdecIn->scale];
    }

    if (pdecIn->sign != 0)
        dblRet = -dblRet;

    return dblRet;
}

void Js::NumberUtilities::CodePointAsSurrogatePair(codepoint_t codePointValue, _Out_ char16* first, _Out_ char16* second)
{
    AssertMsg(first != nullptr && second != nullptr, "Null ptr's passed in for out.");
    AssertMsg(IsInSupplementaryPlane(codePointValue), "Code point is not a surrogate pair.");
    codePointValue -= 0x10000;
    *first = (char16)(codePointValue >> 10) + 0xD800;
    *second = (char16)(codePointValue & 0x3FF /* This is same as cpv % 0x400 */) + 0xDC00;
}

codepoint_t Js::NumberUtilities::SurrogatePairAsCodePoint(codepoint_t first, codepoint_t second)
{
    AssertMsg(IsSurrogateLowerPart(first) && IsSurrogateUpperPart(second), "Characters don't form a surrogate pair.");
    return ((first - 0xD800) << 10) + (second - 0xDC00) + 0x10000;
}

bool Js::NumberUtilities::IsSurrogateUpperPart(codepoint_t codePointValue)
{
    return codePointValue >= 0xDC00 && codePointValue <= 0xDFFF;
}

bool Js::NumberUtilities::IsSurrogateLowerPart(codepoint_t codePointValue)
{
    return codePointValue >= 0xD800 && codePointValue <= 0xDBFF;
}

bool Js::NumberUtilities::IsInSupplementaryPlane(codepoint_t codePointValue)
{
    Assert(codePointValue <= 0x10FFFF);
    return codePointValue >= 0x10000;
}

} // namespace Js
