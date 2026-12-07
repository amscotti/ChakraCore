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

// Matches utf8::DecodeOptions bit values (lib/Common/Codex/Utf8Codex.h).
enum {
    ZIG_UTF8_OPT_DEFAULT                     = 0x00u,
    ZIG_UTF8_OPT_ALLOW_THREE_BYTE_SURROGATES = 0x01u, // CESU-8
    ZIG_UTF8_OPT_CHUNKED_ENCODING            = 0x02u,
    ZIG_UTF8_OPT_SECOND_SURROGATE_PAIR       = 0x04u,
    ZIG_UTF8_OPT_ALLOW_INVALID_WCHARS        = 0x08u,
    ZIG_UTF8_OPT_THROW_ON_INVALID_WCHARS     = 0x10u, // Returns ZIG_UTF8_ERR_INVALID
};

// Matches utf8::Utf8EncodingKind (lib/Common/Codex/Utf8Codex.h).
enum {
    ZIG_UTF8_KIND_CESU8     = 0u,
    ZIG_UTF8_KIND_TRUE_UTF8 = 1u,
};

typedef enum zig_utf8_status {
    ZIG_UTF8_OK                = 0,
    ZIG_UTF8_ERR_INVALID       = 1, // Only when ZIG_UTF8_OPT_THROW_ON_INVALID_WCHARS is set
    ZIG_UTF8_ERR_DST_TOO_SMALL = 2, // Destination buffer too small
} zig_utf8_status_t;

// 1-unit non-ASCII tail decoder backing utf8::DecodeTail.
// `ptr` points to the byte AFTER lead byte `c1`; `remaining` is bytes left after `c1`.
// `*out_advance` is signed delta to add to `ptr` (-1 on chunked truncation rewind,
// >= 0 otherwise). `*out_truncated` is set to 1 if chunked truncation occurred, else 0.
zig_utf8_status_t zig_utf8_decode_tail(
    const uint8_t* ptr,
    size_t         remaining,
    uint8_t        c1,
    uint32_t*      inout_options,
    ptrdiff_t*     out_advance,
    uint16_t*      out_ch,
    uint8_t*       out_truncated);

// Bounded bulk decode (UTF-8/CESU-8 -> UTF-16) with @Vector(16, u8) ASCII SIMD fast path.
// Backs utf8::DecodeUnitsInto / utf8::DecodeUnitsIntoAndNullTerminate*.
// Precondition: `dst[0..dst_cap]` and `src[0..src_len]` must not overlap.
// Never splits a 4-byte surrogate pair across `dst_cap`: if fewer than 2 units
// remain in `dst`, stops before the lead byte (returning ZIG_UTF8_ERR_DST_TOO_SMALL
// when 0 units were written).
zig_utf8_status_t zig_utf8_decode_units(
    uint16_t*      dst,
    size_t         dst_cap,
    const uint8_t* src,
    size_t         src_len,
    uint32_t       options,
    size_t*        out_src_consumed,
    size_t*        out_dst_written,
    uint8_t*       out_truncated);

// Computes exact UTF-16 code-unit length with @Vector(16, u8) ASCII SIMD fast path.
zig_utf8_status_t zig_utf8_calculate_length(
    const uint8_t* src,
    size_t         src_len,
    uint32_t       options,
    size_t*        out_cch);

// Character index -> byte index conversion with @Vector(16, u8) ASCII SIMD fast path.
// Returns ZIG_UTF8_ERR_INVALID only when ZIG_UTF8_OPT_THROW_ON_INVALID_WCHARS is set.
zig_utf8_status_t zig_utf8_char_index_to_byte_index(
    const uint8_t* src,
    size_t         src_len,
    size_t         char_index,
    uint32_t       options,
    size_t*        out_byte_index);

// Byte index -> character index conversion with @Vector(16, u8) ASCII SIMD fast path.
zig_utf8_status_t zig_utf8_byte_index_to_char_index(
    const uint8_t* src,
    size_t         byte_index,
    uint32_t       options,
    size_t*        out_char_index);

// Exact UTF-8 / CESU-8 byte count for UTF-16 input with @Vector(16, u16) SIMD fast path.
// Backs utf8::CountTrueUtf8 and CESU-8 sizing.
size_t zig_utf8_encode_measure(
    const uint16_t* src,
    size_t          src_len,
    uint8_t         encoding_kind);

// Bulk UTF-16 -> UTF-8/CESU-8 encoder with @Vector(16, u16) -> @Vector(16, u8) SIMD fast path.
// Precondition: `dst[0..dst_cap]` and `src[0..src_len]` must not overlap.
// Does NOT write trailing NUL (C++ wrapper appends '\0' for *AndNullTerminate).
// Returns ZIG_UTF8_ERR_DST_TOO_SMALL if `dst_cap` is insufficient.
zig_utf8_status_t zig_utf8_encode(
    uint8_t*        dst,
    size_t          dst_cap,
    const uint16_t* src,
    size_t          src_len,
    uint8_t         encoding_kind,
    size_t*         out_written);

// UTF-16 vs UTF-8 equality with @Vector(16, u8) vs @Vector(16, u16) SIMD fast path.
// Never reads past `utf16[0..utf16_len]` or `utf8[0..cb]`.
// Writes 1 (equal) or 0 (not equal) to `*out_equal`; returns ZIG_UTF8_ERR_INVALID
// only when ZIG_UTF8_OPT_THROW_ON_INVALID_WCHARS is set and invalid UTF-8 is encountered.
zig_utf8_status_t zig_utf8_chars_are_equal(
    const uint16_t* utf16,
    size_t          utf16_len,
    const uint8_t*  utf8,
    size_t          cb,
    uint32_t        options,
    uint8_t*        out_equal);

#ifdef __cplusplus
}
#endif
