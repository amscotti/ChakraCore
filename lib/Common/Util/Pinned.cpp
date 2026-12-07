//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#include "Pinned.h"

#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
#endif

#define UNREFERENCED_PARAMETER(x) (x)

#if defined(__clang__) || defined(__GNUC__)
__attribute__((noinline))
void EnterPinnedScope(volatile void** var)
{
    asm volatile("" : : "r"(var) : "memory");
}

__attribute__((noinline))
void LeavePinnedScope()
{
    asm volatile("" : : : "memory");
}
#elif defined(_MSC_VER)
#pragma optimize("", off)
__declspec(noinline)
void EnterPinnedScope(volatile void** var)
{
    UNREFERENCED_PARAMETER(var);
    _ReadWriteBarrier();
}

__declspec(noinline)
void LeavePinnedScope()
{
    _ReadWriteBarrier();
}
#pragma optimize("", on)
#else
void EnterPinnedScope(volatile void** var)
{
    UNREFERENCED_PARAMETER(var);
    return;
}

void LeavePinnedScope()
{
    return;
}
#endif
