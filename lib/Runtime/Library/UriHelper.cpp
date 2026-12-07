//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Option D2.3 Pattern A freestanding Zig SIMD URI codec wrapper.
//
// Ownership & lifetime record (doc/memory-management.md section 3):
//   - Allocation domain: None in Zig (0 heap/arena/recycler allocations, 0 syscalls).
//     Output UTF-16 buffer is allocated exclusively by C++ in the Recycler leaf heap
//     (`RecyclerNewArrayLeaf`).
//   - Owner / transfer point: `strURI` is pinned via `ENTER_PINNED_SCOPE(JavascriptString, strURI)`
//     across `GetString()`, Pass 1 (`zig_uri_*_measure`), `RecyclerNewArrayLeaf`, and Pass 2
//     (`zig_uri_*`). Ownership of `outURI` transfers immediately to `JavascriptString::NewWithBuffer`.
//   - Invalidation / GC / reentrancy: GC can only trigger at `RecyclerNewArrayLeaf` between Pass 1
//     and Pass 2; pinning `strURI` keeps `input` live and non-moving across that allocation. Zero
//     GC, callbacks, or C++ exceptions occur inside Zig.
//   - Failure / OOM cleanup: Pass 1 errors throw `URIError` or `Js::Throw::OutOfMemory()` BEFORE
//     any output buffer is allocated; OOM in `RecyclerNewArrayLeaf` throws before Pass 2 with no
//     leaked resources.
//   - Thread / context rules: Zig functions are pure and thread-safe; `UriHelper::Encode` and
//     `UriHelper::Decode` execute on the owning `ScriptContext` thread only.
//-------------------------------------------------------------------------------------------------------
#include "RuntimeLibraryPch.h"
#include "../../ZigCodec/uri_codec.h"

namespace Js
{
    static_assert(UriHelper::URINone == ZIG_URI_PROP_NONE, "URINone mismatch");
    static_assert(UriHelper::URIReserved == ZIG_URI_PROP_RESERVED, "URIReserved mismatch");
    static_assert(UriHelper::URIUnescaped == ZIG_URI_PROP_UNESCAPED, "URIUnescaped mismatch");

    unsigned char UriHelper::s_uriProps[128] =
    {
        //0x00  0x01  0x02  0x03  0x04  0x05  0x06  0x07  0x08  0x09  0x0a  0x0b  0x0c  0x0d  0x0e  0x0f
        0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
        //0x10  0x11  0x12  0x13  0x14  0x15  0x16  0x17  0x18  0x19  0x1a  0x1b  0x1c  0x1d  0x1e  0x1f
        0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
        //         !     "     #     $     %     &     '     (     )     *     +     ,     -     .     /
        0, 0x02,    0, 0x01, 0x01,    0, 0x01, 0x02, 0x02, 0x02, 0x02, 0x01, 0x01, 0x02, 0x02, 0x01,
        //   0     1     2     3     4     5     6     7     8     9     :     ;     <     =     >     ?
        0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x01, 0x01,    0, 0x01,    0, 0x01,
        //   @     A     B     C     D     E     F     G     H     I     J     K     L     M     N     O
        0x01, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02,
        //   P     Q     R     S     T     U     V     W     X     Y     Z     [     \     ]     ^     _
        0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02,    0,    0,    0,    0, 0x02,
        //   `     a     b     c     d     e     f     g     h     i     j     k     l     m     n     o
        0, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02,
        //   p     q     r     s     t     u     v     w     x     y     z     {     |     }     ~  0x7f
        0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02,    0,    0,    0, 0x02,    0,
    };

    Var UriHelper::EncodeCoreURI(ScriptContext* scriptContext, Arguments& args, unsigned char flags)
    {
        AssertMsg(args.Info.Count > 0, "Should always have implicit 'this'");

        Var result = nullptr;
        ENTER_PINNED_SCOPE(JavascriptString, strURI);
        if (args.Info.Count < 2)
        {
            strURI = scriptContext->GetLibrary()->GetUndefinedDisplayString();
        }
        else if (VarIs<JavascriptString>(args[1]))
        {
            strURI = VarTo<JavascriptString>(args[1]);
        }
        else
        {
            strURI = JavascriptConversion::ToString(args[1], scriptContext);
        }

        result = Encode(strURI, flags, scriptContext);
        LEAVE_PINNED_SCOPE();
        return result;
    }

    Var UriHelper::Encode(JavascriptString* strURIArg, unsigned char unescapedFlags, ScriptContext* scriptContext)
    {
        Var result = nullptr;
        ENTER_PINNED_SCOPE(JavascriptString, strURI);
        strURI = strURIArg;

        const charcount_t len = strURI->GetLength();
        const char16* input = strURI->GetString();

        size_t outputLen = 0;
        uint8_t needsChanges = 0;
        zig_uri_status_t st = zig_uri_encode_measure(
            reinterpret_cast<const uint16_t *>(input),
            static_cast<size_t>(len),
            static_cast<uint8_t>(unescapedFlags),
            static_cast<size_t>(INT_MAX - 1),
            &outputLen,
            &needsChanges);

        if (st == ZIG_URI_ERR_INVALID_SURROGATE)
        {
            JavascriptError::ThrowURIError(scriptContext, JSERR_URIEncodeError);
        }
        else if (st == ZIG_URI_ERR_OVERFLOW)
        {
            Js::Throw::OutOfMemory();
        }
        AssertOrFailFast(st == ZIG_URI_OK);

        if (needsChanges == 0)
        {
            AssertMsg(scriptContext == strURI->GetScriptContext(), "Should have already marshaled the string in cross site thunk");
            result = strURI;
        }
        else
        {
            const charcount_t outCharCount = static_cast<charcount_t>(outputLen);
            const uint32 allocSize = UInt32Math::Add(outCharCount, 1);
            char16* outURI = RecyclerNewArrayLeaf(scriptContext->GetRecycler(), char16, allocSize);
            // Re-read input after Recycler allocation (strURI is pinned).
            input = strURI->GetString();

            size_t written = 0;
            st = zig_uri_encode(
                reinterpret_cast<const uint16_t *>(input),
                static_cast<size_t>(len),
                static_cast<uint8_t>(unescapedFlags),
                reinterpret_cast<uint16_t *>(outURI),
                outputLen,
                &written);
            AssertOrFailFast(st == ZIG_URI_OK && written == outputLen);
            outURI[outCharCount] = _u('\0');

            result = JavascriptString::NewWithBuffer(outURI, outCharCount, scriptContext);
        }
        LEAVE_PINNED_SCOPE();
        return result;
    }

    Var UriHelper::DecodeCoreURI(ScriptContext* scriptContext, Arguments& args, unsigned char reservedFlags)
    {
        AssertMsg(args.Info.Count > 0, "Should always have implicit 'this'");

        Var result = nullptr;
        ENTER_PINNED_SCOPE(JavascriptString, strURI);
        if (args.Info.Count < 2)
        {
            strURI = scriptContext->GetLibrary()->GetUndefinedDisplayString();
        }
        else if (VarIs<JavascriptString>(args[1]))
        {
            strURI = VarTo<JavascriptString>(args[1]);
        }
        else
        {
            strURI = JavascriptConversion::ToString(args[1], scriptContext);
        }

        result = Decode(strURI, reservedFlags, scriptContext);
        LEAVE_PINNED_SCOPE();
        return result;
    }

    Var UriHelper::Decode(JavascriptString* strURIArg, unsigned char reservedFlags, ScriptContext* scriptContext)
    {
        Var result = nullptr;
        ENTER_PINNED_SCOPE(JavascriptString, strURI);
        strURI = strURIArg;

        const charcount_t len = strURI->GetLength();
        const char16* input = strURI->GetString();

        size_t outputLen = 0;
        uint8_t needsChanges = 0;
        zig_uri_status_t st = zig_uri_decode_measure(
            reinterpret_cast<const uint16_t *>(input),
            static_cast<size_t>(len),
            static_cast<uint8_t>(reservedFlags),
            static_cast<size_t>(INT_MAX - 1),
            &outputLen,
            &needsChanges);

        if (st == ZIG_URI_ERR_INVALID_HEX || st == ZIG_URI_ERR_INVALID_UTF8)
        {
            JavascriptError::ThrowURIError(scriptContext, JSERR_URIDecodeError);
        }
        else if (st == ZIG_URI_ERR_OVERFLOW)
        {
            Js::Throw::OutOfMemory();
        }
        AssertOrFailFast(st == ZIG_URI_OK);

        if (needsChanges == 0)
        {
            AssertMsg(scriptContext == strURI->GetScriptContext(), "Should have already marshaled the string in cross site thunk");
            result = strURI;
        }
        else
        {
            const charcount_t outCharCount = static_cast<charcount_t>(outputLen);
            const uint32 allocSize = UInt32Math::Add(outCharCount, 1);
            char16* outURI = RecyclerNewArrayLeaf(scriptContext->GetRecycler(), char16, allocSize);
            // Re-read input after Recycler allocation (strURI is pinned).
            input = strURI->GetString();

            size_t written = 0;
            st = zig_uri_decode(
                reinterpret_cast<const uint16_t *>(input),
                static_cast<size_t>(len),
                static_cast<uint8_t>(reservedFlags),
                reinterpret_cast<uint16_t *>(outURI),
                outputLen,
                &written);
            AssertOrFailFast(st == ZIG_URI_OK && written == outputLen);
            outURI[outCharCount] = _u('\0');

            result = JavascriptString::NewWithBuffer(outURI, outCharCount, scriptContext);
        }
        LEAVE_PINNED_SCOPE();
        return result;
    }
}
