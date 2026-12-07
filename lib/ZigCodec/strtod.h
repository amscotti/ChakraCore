//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Bitflags for zig_strtod_utf16 / zig_strtod_utf8.
enum {
    ZIG_STRTOD_NONE               = 0u,
    ZIG_STRTOD_NUMERIC_SEPARATORS = 1u << 0, // ES2021 '_' between digits
    ZIG_STRTOD_BIGINT             = 1u << 1, // ES2020 trailing 'n' on integer
};

// Matches Js::NumberUtilities::LikelyNumberType (NumberUtilities.h).
enum {
    ZIG_STRTOD_LIKELY_DOUBLE = 0u,
    ZIG_STRTOD_LIKELY_INT    = 1u,
    ZIG_STRTOD_LIKELY_BIGINT = 2u,
};

// Freestanding Pattern A leaf IEEE-754 binary64 decimal parser (0 heap allocs,
// 0 libc/libcpp, 0 syscalls, 0 exceptions). Uses 3-tier exact rounding:
//   Tier 1: IEEE-754 fast path (<= 2^53 - 1, exp10 in [-22, 37])
//   Tier 2: Eisel-Lemire 128-bit multiply-only fast path (<= 19 sig digits)
//   Tier 3: Nigel Tao 768-digit fixed-stack Decimal exact fallback (arbitrary length)
//
// Parses a JS decimal / Infinity / BigInt prefix from `ptr` stopping at NUL,
// `max_len`, or the first non-conforming code unit. Pass `SIZE_MAX` when input
// is NUL-terminated with unknown length; Zig iterates `i < max_len` without
// constructing a `ptr[0..max_len]` slice.
// Writes units consumed to `*out_consumed` and updates `*inout_likely_type`
// only on exact Js::NumberUtilities::StrToDbl transitions (never reads it, so
// callers may initialize a sentinel such as 0xFF).
// On parse failure, `*out_consumed = 0` and returns ChakraCore canonical NaN
// (`0xFFF8000000000000` negative NaN by default, `0x7FF8000000000000` positive NaN if leading '-' seen).
double zig_strtod_utf16(
    const uint16_t* ptr,
    size_t          max_len,
    uint32_t        flags,
    size_t*         out_consumed,
    uint8_t*        inout_likely_type);

double zig_strtod_utf8(
    const uint8_t*  ptr,
    size_t          max_len,
    uint32_t        flags,
    size_t*         out_consumed,
    uint8_t*        inout_likely_type);

#ifdef __cplusplus
}
#endif
