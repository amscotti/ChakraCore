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

// Matches Js::UriHelper URI property flags (lib/Runtime/Library/UriHelper.h).
enum {
    ZIG_URI_PROP_NONE      = 0x00u,
    ZIG_URI_PROP_RESERVED  = 0x01u, // ; / ? : @ & = + $ , #
    ZIG_URI_PROP_UNESCAPED = 0x02u, // A-Z a-z 0-9 - _ . ! ~ * ' ( )
};

typedef enum zig_uri_status {
    ZIG_URI_OK                    = 0,
    ZIG_URI_ERR_INVALID_SURROGATE = 1, // Encode: lone high/low surrogate -> JSERR_URIEncodeError
    ZIG_URI_ERR_INVALID_HEX       = 2, // Decode: truncated % or non-hex -> JSERR_URIDecodeError
    ZIG_URI_ERR_INVALID_UTF8      = 3, // Decode: bad UTF-8, overlong, surrogate, >0x10FFFF -> JSERR_URIDecodeError
    ZIG_URI_ERR_OVERFLOW          = 4, // Output length exceeds max_out_len -> Js::Throw::OutOfMemory
    ZIG_URI_ERR_DST_TOO_SMALL     = 5, // Pass 2 dst_cap < measured length
} zig_uri_status_t;

// Pass 1 (Encode): Validates surrogates, checks whether any code unit needs escaping
// (`*out_needs_changes == 0` => caller returns original JavascriptString with 0 allocs),
// and computes exact UTF-16 output length <= `max_out_len`.
zig_uri_status_t zig_uri_encode_measure(
    const uint16_t* src,
    size_t          src_len,
    uint8_t         unescaped_mask,
    size_t          max_out_len,
    size_t*         out_len,
    uint8_t*        out_needs_changes);

// Pass 2 (Encode): Writes percent-encoded UTF-16 code units (UPPERCASE hex %XX) into `dst`.
// Precondition: `src[0..src_len]` and `dst[0..dst_cap]` must not overlap.
// Out-parameters are always initialized on entry; caller appends trailing NUL (`dst[*out_written] = 0`).
zig_uri_status_t zig_uri_encode(
    const uint16_t* src,
    size_t          src_len,
    uint8_t         unescaped_mask,
    uint16_t*       dst,
    size_t          dst_cap,
    size_t*         out_written);

// Pass 1 (Decode): Strictly validates %XX ASCII hex & UTF-8 (rejects overlong encodings,
// UTF-8-encoded surrogates U+D800..U+DFFF, and > U+10FFFF). Preserves `%XX` verbatim
// (keeping original hex casing) when decoded ASCII byte matches `reserved_mask`.
zig_uri_status_t zig_uri_decode_measure(
    const uint16_t* src,
    size_t          src_len,
    uint8_t         reserved_mask,
    size_t          max_out_len,
    size_t*         out_len,
    uint8_t*        out_needs_changes);

// Pass 2 (Decode): Writes decoded UTF-16 code units into `dst`.
// Precondition: `src[0..src_len]` and `dst[0..dst_cap]` must not overlap.
// Out-parameters are always initialized on entry; caller appends trailing NUL (`dst[*out_written] = 0`).
zig_uri_status_t zig_uri_decode(
    const uint16_t* src,
    size_t          src_len,
    uint8_t         reserved_mask,
    uint16_t*       dst,
    size_t          dst_cap,
    size_t*         out_written);

#ifdef __cplusplus
}
#endif
