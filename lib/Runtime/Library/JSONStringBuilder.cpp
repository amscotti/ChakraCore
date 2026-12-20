//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

#include "RuntimeLibraryPch.h"
// Use the NEON fast path on clang/GCC ARM64 targets; Windows ARM64
// (MSVC _M_ARM64) uses the exact SWAR fallback below.
#if defined(__aarch64__)
#include <arm_neon.h>
#endif

namespace Js
{
    namespace
    {
        // True for the characters that EscapeAndAppendString appends unchanged: the
        // ones that reach the final branch of its switch.
        inline bool NeedsNoEscaping(char16 character)
        {
            return character >= _u(' ') && character != _u('"') && character != _u('\\')
                && !utf8::IsHighSurrogateChar(character) && !utf8::IsLowSurrogateChar(character);
        }

        // Finds the first code unit that EscapeAndAppendString cannot copy
        // unchanged: a control character, quote, backslash, or surrogate.
        inline const char16* FindNextEscapeOrSurrogate(const char16* index, const char16* bufferEnd)
        {
#if defined(__aarch64__)
            const uint16x8_t vSpace = vdupq_n_u16(0x0020);
            const uint16x8_t vQuote = vdupq_n_u16(0x0022);
            const uint16x8_t vSlash = vdupq_n_u16(0x005C);
            const uint16x8_t vSurrogateMask = vdupq_n_u16(0xF800);
            const uint16x8_t vSurrogateTag = vdupq_n_u16(0xD800);

            while (index < bufferEnd)
            {
                if (bufferEnd - index >= 16)
                {
                    const uint16_t* p = reinterpret_cast<const uint16_t*>(index);
                    uint16x8_t v0 = vld1q_u16(p);
                    uint16x8_t v1 = vld1q_u16(p + 8);
                    uint16x8_t m0 = vorrq_u16(
                        vorrq_u16(vcltq_u16(v0, vSpace), vceqq_u16(v0, vQuote)),
                        vorrq_u16(vceqq_u16(v0, vSlash), vceqq_u16(vandq_u16(v0, vSurrogateMask), vSurrogateTag)));
                    uint16x8_t m1 = vorrq_u16(
                        vorrq_u16(vcltq_u16(v1, vSpace), vceqq_u16(v1, vQuote)),
                        vorrq_u16(vceqq_u16(v1, vSlash), vceqq_u16(vandq_u16(v1, vSurrogateMask), vSurrogateTag)));
                    if (vmaxvq_u16(vorrq_u16(m0, m1)) == 0)
                    {
                        index += 16;
                        continue;
                    }
                }
                if (bufferEnd - index >= 8)
                {
                    uint16x8_t v = vld1q_u16(reinterpret_cast<const uint16_t*>(index));
                    uint16x8_t m = vorrq_u16(
                        vorrq_u16(vcltq_u16(v, vSpace), vceqq_u16(v, vQuote)),
                        vorrq_u16(vceqq_u16(v, vSlash), vceqq_u16(vandq_u16(v, vSurrogateMask), vSurrogateTag)));
                    if (vmaxvq_u16(m) == 0)
                    {
                        index += 8;
                        continue;
                    }
                }
                if (NeedsNoEscaping(*index))
                {
                    ++index;
                    continue;
                }
                break;
            }
#else
            auto hasZero16 = [](uint64 x) -> uint64
            {
                return (x - 0x0001000100010001ULL) & ~x & 0x8000800080008000ULL;
            };
            while (index < bufferEnd)
            {
                if (bufferEnd - index >= 4)
                {
                    uint64 w;
                    memcpy(&w, index, sizeof(w));
                    uint64 special =
                        hasZero16(w & 0xFFE0FFE0FFE0FFE0ULL) |
                        hasZero16(w ^ 0x0022002200220022ULL) |
                        hasZero16(w ^ 0x005C005C005C005CULL) |
                        hasZero16((w & 0xF800F800F800F800ULL) ^ 0xD800D800D800D800ULL);
                    if (special == 0)
                    {
                        index += 4;
                        continue;
                    }
                }
                if (NeedsNoEscaping(*index))
                {
                    ++index;
                    continue;
                }
                break;
            }
#endif
            return index;
        }
    }

void
JSONStringBuilder::AppendCharacter(char16 character)
{
    AssertOrFailFast(this->currentLocation < endLocation);
    *this->currentLocation = character;
    ++this->currentLocation;
}

void
JSONStringBuilder::AppendBuffer(_In_ const char16* buffer, charcount_t length)
{
    AssertOrFailFast(this->currentLocation + length <= endLocation);
    wmemcpy_s(this->currentLocation, length, buffer, length);
    this->currentLocation += length;
}

void
JSONStringBuilder::AppendString(_In_ JavascriptString* str)
{
    AppendBuffer(str->GetString(), str->GetLength());
}

void
JSONStringBuilder::AppendEscapeSequence(_In_ const char16 character)
{
    // Convert character into a 4 digit hex code (e.g. \u0010)
    static const char16 kHexDigits[] = _u("0123456789abcdef");
    AssertOrFailFast(this->currentLocation + 6 <= this->endLocation);
    char16* const dst = this->currentLocation;
    dst[0] = _u('\\');
    dst[1] = _u('u');
    dst[2] = kHexDigits[(character >> 12) & 0xF];
    dst[3] = kHexDigits[(character >> 8) & 0xF];
    dst[4] = kHexDigits[(character >> 4) & 0xF];
    dst[5] = kHexDigits[character & 0xF];
    this->currentLocation += 6;
}

void
JSONStringBuilder::EscapeAndAppendString(_In_ JavascriptString* str)
{
    const charcount_t strLength = str->GetLength();

    // Strings should be surrounded by double quotes
    this->AppendCharacter(_u('"'));
    const char16* bufferStart = str->GetString();
    const char16* bufferEnd = bufferStart + strLength;
    const char16* index = bufferStart;
    while (index < bufferEnd)
    {
        char16 currentCharacter = *index;

        // A run of characters that need no escaping is appended in one copy instead
        // of one call per character. Every other character takes the switch below.
        if (NeedsNoEscaping(currentCharacter))
        {
            const char16* runStart = index;
            ++index;
            // Most JSON strings are short or escape-heavy; scan short runs
            // scalar and only pay vector setup once a run is long enough.
            const char16* const vectorStart = (bufferEnd - runStart >= 16) ? runStart + 16 : bufferEnd;
            while (index < vectorStart && NeedsNoEscaping(*index))
            {
                ++index;
            }
            if (index == vectorStart && index < bufferEnd && NeedsNoEscaping(*index))
            {
                index = FindNextEscapeOrSurrogate(index, bufferEnd);
            }
            this->AppendBuffer(runStart, static_cast<charcount_t>(index - runStart));
            continue;
        }

        switch (currentCharacter)
        {
        case _u('"'):
        case _u('\\'):
            // Special characters are escaped with a backslash
            this->AppendCharacter(_u('\\'));
            this->AppendCharacter(currentCharacter);
            break;
        case _u('\b'):
            this->AppendCharacter(_u('\\'));
            this->AppendCharacter(_u('b'));
            break;
        case _u('\f'):
            this->AppendCharacter(_u('\\'));
            this->AppendCharacter(_u('f'));
            break;
        case _u('\n'):
            this->AppendCharacter(_u('\\'));
            this->AppendCharacter(_u('n'));
            break;
        case _u('\r'):
            this->AppendCharacter(_u('\\'));
            this->AppendCharacter(_u('r'));
            break;
        case _u('\t'):
            this->AppendCharacter(_u('\\'));
            this->AppendCharacter(_u('t'));
            break;
        default:
            if (currentCharacter < _u(' ') || utf8::IsLowSurrogateChar(currentCharacter))
            {
                this->AppendEscapeSequence(currentCharacter);
            }
            else if (utf8::IsHighSurrogateChar(currentCharacter))
            {
                if (index + 1 < bufferStart + strLength && utf8::IsLowSurrogateChar(*(index + 1)))
                {
                    // Append surrogate pair normally
                    this->AppendCharacter(currentCharacter);
                    this->AppendCharacter(*(index + 1));

                    // Skip the trailing-surrogate code unit
                    index++;
                }
                else
                {
                    // High-surrogate code unit not followed by a trailing-surrogate code unit should be escaped.
                    this->AppendEscapeSequence(currentCharacter);
                }
            }
            else
            {
                this->AppendCharacter(currentCharacter);
            }
            break;
        }
        ++index;
    }

    this->AppendCharacter(_u('"'));
}

void
JSONStringBuilder::AppendGap(uint32 count)
{
    for (uint i = 0; i < count; ++i)
    {
        this->AppendBuffer(this->gap, this->gapLength);
    }
}

void
JSONStringBuilder::AppendObjectString(_In_ JSONObject* valueList)
{
    const uint elementCount = valueList->Count();
    if (elementCount == 0)
    {
        this->AppendCharacter(_u('{'));
        this->AppendCharacter(_u('}'));
        return;
    }

    const uint32 stepbackLevel = this->indentLevel;
    ++this->indentLevel;

    this->AppendCharacter(_u('{'));
    if (this->gap != nullptr)
    {
        this->AppendCharacter(_u('\n'));
        this->AppendGap(indentLevel);
    }

    bool isFirstMember = true;
    FOREACH_SLISTCOUNTED_ENTRY(JSONObjectProperty, entry, valueList)
    {
        if (!isFirstMember)
        {
            if (this->gap == nullptr)
            {
                this->AppendCharacter(_u(','));
            }
            else
            {
                this->AppendCharacter(_u(','));
                this->AppendCharacter(_u('\n'));
                this->AppendGap(indentLevel);
            }
        }
        this->EscapeAndAppendString(entry.propertyName);
        this->AppendCharacter(_u(':'));
        if (this->gap != nullptr)
        {
            this->AppendCharacter(_u(' '));
        }

        this->AppendJSONPropertyString(&entry.propertyValue);

        isFirstMember = false;
    }
    NEXT_SLISTCOUNTED_ENTRY;

    if (this->gap != nullptr)
    {
        this->AppendCharacter(_u('\n'));
        this->AppendGap(stepbackLevel);
    }

    this->AppendCharacter(_u('}'));

    this->indentLevel = stepbackLevel;
}

void
JSONStringBuilder::AppendArrayString(_In_ JSONArray* valueArray)
{
    uint32 length = valueArray->length;
    if (length == 0)
    {
        this->AppendCharacter(_u('['));
        this->AppendCharacter(_u(']'));
        return;
    }

    const uint32 stepbackLevel = this->indentLevel;
    ++this->indentLevel;

    JSONProperty* arr = valueArray->arr;

    this->AppendCharacter(_u('['));

    if (this->gap != nullptr)
    {
        this->AppendCharacter(_u('\n'));
        this->AppendGap(indentLevel);
    }

    this->AppendJSONPropertyString(&arr[0]);

    for (uint32 i = 1; i < length; ++i)
    {
        if (this->gap == nullptr)
        {
            this->AppendCharacter(_u(','));
        }
        else
        {
            this->AppendCharacter(_u(','));
            this->AppendCharacter(_u('\n'));
            this->AppendGap(indentLevel);
        }
        AppendJSONPropertyString(&arr[i]);
    }

    if (this->gap != nullptr)
    {
        this->AppendCharacter(_u('\n'));
        this->AppendGap(stepbackLevel);
    }
    this->AppendCharacter(_u(']'));

    this->indentLevel = stepbackLevel;
}

void
JSONStringBuilder::AppendJSONPropertyString(_In_ JSONProperty* prop)
{
    switch (prop->type)
    {
    case JSONContentType::False:
        this->AppendString(this->scriptContext->GetLibrary()->GetFalseDisplayString());
        return;
    case JSONContentType::True:
        this->AppendString(this->scriptContext->GetLibrary()->GetTrueDisplayString());
        return;
    case JSONContentType::Null:
        this->AppendString(this->scriptContext->GetLibrary()->GetNullDisplayString());
        return;
    case JSONContentType::Number:
        this->AppendString(prop->numericValue.string);
        return;
    case JSONContentType::Object:
        this->AppendObjectString(prop->obj);
        return;
    case JSONContentType::Array:
        this->AppendArrayString(prop->arr);
        return;
    case JSONContentType::String:
        this->EscapeAndAppendString(prop->stringValue);
        return;
    case JSONContentType::RawJSON:
        this->AppendString(prop->stringValue);
        return;
    default:
        Assume(UNREACHED);
    }
}

void
JSONStringBuilder::Build()
{
    this->AppendJSONPropertyString(this->jsonContent);
    // Null terminate the string
    AssertOrFailFast(this->currentLocation == endLocation);
    *this->currentLocation = _u('\0');
}

JSONStringBuilder::JSONStringBuilder(
    _In_ ScriptContext* scriptContext,
    _In_ JSONProperty* jsonContent,
    _In_ char16* buffer,
    charcount_t bufferLength,
    _In_opt_ const char16* gap,
    charcount_t gapLength) :
        scriptContext(scriptContext),
        endLocation(buffer + bufferLength - 1),
        currentLocation(buffer),
        jsonContent(jsonContent),
        gap(gap),
        gapLength(gapLength),
        indentLevel(0)
{
}

} //namespace Js
