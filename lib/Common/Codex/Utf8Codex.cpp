//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Option D2.2 Pattern A freestanding Zig SIMD UTF-8/CESU-8/UTF-16 codec wrapper.
//
// Ownership & lifetime record (doc/memory-management.md section 3):
//   - Allocation domain: None in Zig (0 heap/arena/recycler allocations, 0 syscalls).
//     All input/output buffers are owned by C++ callers (Recycler, Arena, HeapAllocator,
//     malloc_allocator, or stack in bin/agni and Utf8Helper.h).
//   - Owner / transfer point: Explicit `(ptr, len)` borrow for the call duration; no
//     pointers are retained or freed across the C ABI boundary.
//   - Exception & failure boundary: Zig never throws C++ exceptions or aborts. On
//     `ZIG_UTF8_ERR_INVALID` (when `doThrowOnInvalidWCHARs` is set, e.g. WasmBinaryReader),
//     this C++ wrapper throws `utf8::InvalidWideCharException()`. On
//     `ZIG_UTF8_ERR_DST_TOO_SMALL`, this wrapper calls `CodexAssertOrFailFast(false)`.
//   - Invalidation / GC / reentrancy: No allocation, GC, or callback occurs inside Zig.
//   - Thread / context rules: Pure, stateless, lock-free, TLS-free; safe on concurrent
//     JIT/GC/background threads and standalone `ch`.
//-------------------------------------------------------------------------------------------------------
#include "Utf8Codex.h"
#include "../../ZigCodec/utf8_codec.h"

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4127)  // constant expression for template parameter
#pragma warning(disable: 26451) // size-conversion/arithmetic-operation ordering
#endif

namespace utf8
{
    static_assert(doDefault == ZIG_UTF8_OPT_DEFAULT, "doDefault mismatch");
    static_assert(doAllowThreeByteSurrogates == ZIG_UTF8_OPT_ALLOW_THREE_BYTE_SURROGATES, "doAllowThreeByteSurrogates mismatch");
    static_assert(doChunkedEncoding == ZIG_UTF8_OPT_CHUNKED_ENCODING, "doChunkedEncoding mismatch");
    static_assert(doSecondSurrogatePair == ZIG_UTF8_OPT_SECOND_SURROGATE_PAIR, "doSecondSurrogatePair mismatch");
    static_assert(doAllowInvalidWCHARs == ZIG_UTF8_OPT_ALLOW_INVALID_WCHARS, "doAllowInvalidWCHARs mismatch");
    static_assert(doThrowOnInvalidWCHARs == ZIG_UTF8_OPT_THROW_ON_INVALID_WCHARS, "doThrowOnInvalidWCHARs mismatch");

    inline size_t EncodedBytes(char16 prefix)
    {
        CodexAssert(0 == (prefix & 0xFF00));
        return ((0x5B >> (((prefix ^ 0xF0) >> 3) & 0x1E)) & 0x03) + 1;
    }

    BOOL IsValidWideChar(char16 ch)
    {
        return (ch < 0xfdd0) || ((ch > 0xfdef) && (ch <= 0xffef)) || ((ch >= 0xfff9) && (ch <= 0xfffd));
    }

    _At_(ptr, _In_reads_(end - ptr) _Post_satisfies_(ptr >= _Old_(ptr) - 1 && ptr <= end))
    char16 DecodeTail(char16 c1, LPCUTF8& ptr, LPCUTF8 end, DecodeOptions& options, bool *chunkEndsAtTruncatedSequence)
    {
        uint32_t opts = static_cast<uint32_t>(options);
        ptrdiff_t advance = 0;
        uint16_t ch = 0;
        uint8_t truncated = 0;
        size_t remaining = (ptr < end) ? static_cast<size_t>(end - ptr) : 0;

        zig_utf8_status_t st = zig_utf8_decode_tail(
            reinterpret_cast<const uint8_t *>(ptr),
            remaining,
            static_cast<uint8_t>(c1),
            &opts,
            &advance,
            &ch,
            &truncated);

        options = static_cast<DecodeOptions>(opts);
        ptr += advance;
        if (truncated != 0 && chunkEndsAtTruncatedSequence != nullptr)
        {
            *chunkEndsAtTruncatedSequence = true;
        }
        if (st == ZIG_UTF8_ERR_INVALID)
        {
            throw InvalidWideCharException();
        }
        return static_cast<char16>(ch);
    }

    LPCUTF8 NextCharFull(LPCUTF8 ptr)
    {
        return ptr + EncodedBytes(*ptr);
    }

    LPCUTF8 PrevCharFull(LPCUTF8 ptr, LPCUTF8 start)
    {
        if (ptr > start)
        {
            LPCUTF8 current = ptr - 1;
            while (current > start && (*current & 0xC0) == 0x80)
                current--;
            if (NextChar(current) == ptr)
                return current;

            // It is not a valid encoding, just go back one character.
            return ptr - 1;
        }
        else
            return ptr;
    }

    _Use_decl_annotations_
    size_t DecodeUnitsInto(char16 *buffer, size_t dstCapacity, LPCUTF8& pbUtf8, LPCUTF8 pbEnd, DecodeOptions options, bool *chunkEndsAtTruncatedSequence)
    {
        if (chunkEndsAtTruncatedSequence != nullptr)
        {
            *chunkEndsAtTruncatedSequence = false;
        }
        if (pbUtf8 >= pbEnd)
        {
            return 0;
        }

        size_t srcLen = static_cast<size_t>(pbEnd - pbUtf8);
        size_t consumed = 0;
        size_t written = 0;
        uint8_t truncated = 0;
        zig_utf8_status_t st = zig_utf8_decode_units(
            reinterpret_cast<uint16_t *>(buffer),
            dstCapacity,
            reinterpret_cast<const uint8_t *>(pbUtf8),
            srcLen,
            static_cast<uint32_t>(options),
            &consumed,
            &written,
            &truncated);

        if (st == ZIG_UTF8_ERR_INVALID)
        {
            throw InvalidWideCharException();
        }
        CodexAssertOrFailFast(st == ZIG_UTF8_OK);
        pbUtf8 += consumed;
        if (chunkEndsAtTruncatedSequence != nullptr)
        {
            *chunkEndsAtTruncatedSequence = (truncated != 0);
        }
        return written;
    }

    _Use_decl_annotations_
    size_t DecodeUnitsIntoAndNullTerminate(char16 *buffer, size_t dstCapacity, LPCUTF8& pbUtf8, LPCUTF8 pbEnd, DecodeOptions options, bool *chunkEndsAtTruncatedSequence)
    {
        // Reserve one unit for the terminator; dstCapacity is total capacity
        // of buffer in char16 units.
        CodexAssertOrFailFast(dstCapacity > 0);
        size_t result = DecodeUnitsInto(buffer, dstCapacity - 1, pbUtf8, pbEnd, options, chunkEndsAtTruncatedSequence);
        buffer[result] = 0;
        return result;
    }

    _Use_decl_annotations_
    size_t DecodeUnitsIntoAndNullTerminateNoAdvance(char16 *buffer, size_t dstCapacity, LPCUTF8 pbUtf8, LPCUTF8 pbEnd, DecodeOptions options, bool *chunkEndsAtTruncatedSequence)
    {
        return DecodeUnitsIntoAndNullTerminate(buffer, dstCapacity, pbUtf8, pbEnd, options, chunkEndsAtTruncatedSequence);
    }

    bool CharsAreEqual(LPCOLESTR pch, size_t cch, LPCUTF8 bch, LPCUTF8 end, DecodeOptions options)
    {
        if (bch >= end)
        {
            return cch == 0;
        }
        uint8_t equal = 0;
        zig_utf8_status_t st = zig_utf8_chars_are_equal(
            reinterpret_cast<const uint16_t *>(pch),
            cch,
            reinterpret_cast<const uint8_t *>(bch),
            static_cast<size_t>(end - bch),
            static_cast<uint32_t>(options),
            &equal);
        if (st == ZIG_UTF8_ERR_INVALID)
        {
            throw InvalidWideCharException();
        }
        return equal != 0;
    }

    template <Utf8EncodingKind encoding>
    __range(0, cbDest)
    size_t EncodeInto(
        _Out_writes_(cbDest) utf8char_t *dest,
        __range(0, cchSource * 3) size_t cbDest,
        _In_reads_(cchSource) const char16 *source,
        __range(0, INT_MAX) charcount_t cchSource)
    {
        constexpr uint8_t kind = (encoding == Utf8EncodingKind::TrueUtf8) ? ZIG_UTF8_KIND_TRUE_UTF8 : ZIG_UTF8_KIND_CESU8;
        size_t written = 0;
        zig_utf8_status_t st = zig_utf8_encode(
            reinterpret_cast<uint8_t *>(dest),
            cbDest,
            reinterpret_cast<const uint16_t *>(source),
            static_cast<size_t>(cchSource),
            kind,
            &written);
        CodexAssertOrFailFast(st == ZIG_UTF8_OK);
        return written;
    }

    template <Utf8EncodingKind encoding>
    __range(0, cbDest)
    size_t EncodeIntoAndNullTerminate(
        _Out_writes_z_(cbDest) utf8char_t *dest,
        __range(1, cchSource * 3 + 1) size_t cbDest, // must be at least large enough to write null terminator
        _In_reads_(cchSource) const char16 *source,
        __range(0, INT_MAX) charcount_t cchSource)
    {
        CodexAssertOrFailFast(cbDest >= 1);
        size_t destWriteMaxBytes = cbDest - 1; // leave room for null terminator
        size_t result = EncodeInto<encoding>(dest, destWriteMaxBytes, source, cchSource);
        dest[result] = 0;
        return result;
    }

    template
    __range(0, cbDest)
    size_t EncodeInto<Utf8EncodingKind::Cesu8>(
        _Out_writes_(cbDest) utf8char_t *dest,
        __range(0, cchSource * 3) size_t cbDest,
        _In_reads_(cchSource) const char16 *source,
        __range(0, INT_MAX) charcount_t cchSource);

    template
    __range(0, cbDest)
    size_t EncodeInto<Utf8EncodingKind::TrueUtf8>(
        _Out_writes_(cbDest) utf8char_t *dest,
        __range(0, cchSource * 3) size_t cbDest,
        _In_reads_(cchSource) const char16 *source,
        __range(0, INT_MAX) charcount_t cchSource);

    template
    __range(0, cbDest)
    size_t EncodeIntoAndNullTerminate<Utf8EncodingKind::Cesu8>(
        _Out_writes_z_(cbDest) utf8char_t *dest,
        __range(1, cchSource * 3 + 1) size_t cbDest,
        _In_reads_(cchSource) const char16 *source,
        __range(0, INT_MAX) charcount_t cchSource);

    template
    __range(0, cbDest)
    size_t EncodeIntoAndNullTerminate<Utf8EncodingKind::TrueUtf8>(
        _Out_writes_z_(cbDest) utf8char_t *dest,
        __range(1, cchSource * 3 + 1) size_t cbDest,
        _In_reads_(cchSource) const char16 *source,
        __range(0, INT_MAX) charcount_t cchSource);

    // Since we are not actually encoding, the return value is bounded on cch
    __range(0, cch * 3)
    size_t CountTrueUtf8(__in_ecount(cch) const char16 *source, charcount_t cch)
    {
        return zig_utf8_encode_measure(
            reinterpret_cast<const uint16_t *>(source),
            static_cast<size_t>(cch),
            ZIG_UTF8_KIND_TRUE_UTF8);
    }

    // Convert the character index into a byte index.
    size_t CharacterIndexToByteIndex(__in_ecount(cbLength) LPCUTF8 pch, size_t cbLength, charcount_t cchIndex, DecodeOptions options)
    {
        return CharacterIndexToByteIndex(pch, cbLength, cchIndex, 0, 0, options);
    }

    size_t CharacterIndexToByteIndex(__in_ecount(cbLength) LPCUTF8 pch, size_t cbLength, const charcount_t cchIndex, size_t cbStartIndex, charcount_t cchStartIndex, DecodeOptions options)
    {
        if (cbStartIndex >= cbLength)
        {
            return cbLength;
        }
        size_t relBytes = 0;
        zig_utf8_status_t st = zig_utf8_char_index_to_byte_index(
            reinterpret_cast<const uint8_t *>(pch + cbStartIndex),
            cbLength - cbStartIndex,
            static_cast<size_t>(cchIndex - cchStartIndex),
            static_cast<uint32_t>(options),
            &relBytes);
        if (st == ZIG_UTF8_ERR_INVALID)
        {
            throw InvalidWideCharException();
        }
        return cbStartIndex + relBytes;
    }

    // Convert byte index into character index
    charcount_t ByteIndexIntoCharacterIndex(__in_ecount(cbIndex) LPCUTF8 pch, size_t cbIndex, DecodeOptions options)
    {
        size_t chars = 0;
        zig_utf8_status_t st = zig_utf8_byte_index_to_char_index(
            reinterpret_cast<const uint8_t *>(pch),
            cbIndex,
            static_cast<uint32_t>(options),
            &chars);
        if (st == ZIG_UTF8_ERR_INVALID)
        {
            throw InvalidWideCharException();
        }
        return static_cast<charcount_t>(chars);
    }

} // namespace utf8

#ifdef _MSC_VER
#pragma warning(pop)
#endif
