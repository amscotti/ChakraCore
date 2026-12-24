//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#include "RuntimeLibraryPch.h"

#include "DataStructures/BigUInt.h"
#include "Library/EngineInterfaceObject.h"
#include "Library/IntlEngineInterfaceExtensionObject.h"
#ifdef INTL_ICU
#include "Library/IntlModernShared.h"
#include "Library/IntlCollator.h"
#endif

#if ENABLE_NATIVE_CODEGEN
#include "../Backend/JITRecyclableObject.h"
#endif

#if !(defined(__BYTE_ORDER__) && defined(__ORDER_BIG_ENDIAN__) && (__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__))
#if defined(__aarch64__) || defined(_M_ARM64)
#define CHAKRA_STRING_SEARCH_NEON 1
#include <arm_neon.h>
#elif defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#define CHAKRA_STRING_SEARCH_SSE2 1
#include <emmintrin.h>
#endif
#endif

#if defined(_MSC_VER)
#include <intrin.h>
#endif

namespace Js
{
    // White Space characters are defined in ES 2017 Section 11.2 #sec-white-space
    // There are 25 white space characters we need to correctly class.
    // - 6 of these are explicitly specified in ES 2017 Section 11.2 #sec-white-space
    // - 15 of these are Unicode category "Zs" ("Space_Separator") and not explicitly specified above.
    //   - Note: In total, 17 of these are Unicode category "Zs".
    // - 4 of these are actually LineTerminator characters.
    //   - Note: for various reasons it is convenient to group LineTerminator with Whitespace
    //     in the definition of IsWhiteSpaceCharacter.
    //     This does not cause problems because of the syntactic nature of LineTerminators
    //     and their meaning of ending a line in RegExp.
    //   - See: #sec-string.prototype.trim "The definition of white space is the union of WhiteSpace and LineTerminator."
    // Note: ES intentionally excludes characters which have Unicode property "White_Space" but which are not "Zs".
    // See http://www.unicode.org/Public/9.0.0/ucd/UnicodeData.txt for character classes.
    // The 25 white space characters are:
    //0x0009 // <TAB>
    //0x000a // <LF> LineTerminator (LINE FEED)
    //0x000b // <VT>
    //0x000c // <FF>
    //0x000d // <CR> LineTerminator (CARRIAGE RETURN)
    //0x0020 // <SP>
    //0x00a0 // <NBSP>
    //0x1680
    //0x2000
    //0x2001
    //0x2002
    //0x2003
    //0x2004
    //0x2005
    //0x2006
    //0x2007
    //0x2008
    //0x2009
    //0x200a
    //0x2028 // <LS> LineTerminator (LINE SEPARATOR)
    //0x2029 // <PS> LineTerminator (PARAGRAPH SEPARATOR)
    //0x202f
    //0x205f
    //0x3000
    //0xfeff // <ZWNBSP>
    static inline bool IsWhiteSpaceCharacterFast(char16 ch)
    {
        if (ch == 0x20)
        {
            return true;
        }
        if (static_cast<uint32>(ch - 0x21u) < (0xa0u - 0x21u))
        {
            return false;
        }
        if (static_cast<uint32>(ch - 0x09u) <= (0x0du - 0x09u))
        {
            return true;
        }
        if (ch < 0xa0u)
        {
            return false;
        }
        return (ch <= 0x200a && (ch >= 0x2000 || ch == 0xa0 || ch == 0x1680)) ||
            (ch >= 0x2028 && (ch <= 0x2029 || ch == 0x202f || ch == 0x205f || ch == 0x3000 || ch == 0xfeff));
    }

    bool IsWhiteSpaceCharacter(char16 ch)
    {
        return IsWhiteSpaceCharacterFast(ch);
    }

    template <typename T, bool copyBuffer>
    JavascriptString* JavascriptString::NewWithBufferT(const char16 * content, charcount_t cchUseLength, ScriptContext * scriptContext)
    {
        AssertMsg(content != nullptr, "NULL value passed to JavascriptString::New");
        AssertMsg(IsValidCharCount(cchUseLength), "String length will overflow an int");
        switch (cchUseLength)
        {
        case 0:
            return scriptContext->GetLibrary()->GetEmptyString();

        case 1:
            return scriptContext->GetLibrary()->GetCharStringCache().GetStringForChar(*content);

        default:
            break;
        }

        Recycler* recycler = scriptContext->GetRecycler();
        StaticType * stringTypeStatic = scriptContext->GetLibrary()->GetStringTypeStatic();
        char16 const * buffer = content;

        charcount_t cchUseBoundLength = static_cast<charcount_t>(cchUseLength);
        if (copyBuffer)
        {
             buffer = JavascriptString::AllocateLeafAndCopySz(recycler, content, cchUseBoundLength);
        }

        return T::New(stringTypeStatic, buffer, cchUseBoundLength, recycler);
    }

    JavascriptString* JavascriptString::NewWithSz(__in_z const char16 * content, ScriptContext * scriptContext)
    {
        AssertMsg(content != nullptr, "NULL value passed to JavascriptString::New");
        return NewWithBuffer(content, GetBufferLength(content), scriptContext);
    }

    JavascriptString* JavascriptString::NewWithBuffer(__in_ecount(cchUseLength) const char16 * content, charcount_t cchUseLength, ScriptContext * scriptContext)
    {
        return NewWithBufferT<LiteralString, false>(content, cchUseLength, scriptContext);
    }

    JavascriptString* JavascriptString::NewCopySz(__in_z const char16* content, ScriptContext* scriptContext)
    {
        return NewCopyBuffer(content, GetBufferLength(content), scriptContext);
    }

    JavascriptString* JavascriptString::NewCopyBuffer(__in_ecount(cchUseLength) const char16* content, charcount_t cchUseLength, ScriptContext* scriptContext)
    {
        return NewWithBufferT<LiteralString, true>(content, cchUseLength, scriptContext);
    }

    Var JavascriptString::NewInstance(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        AssertMsg(args.Info.Count > 0, "Negative argument count");

        // SkipDefaultNewObject function flag should have prevented the default object from
        // being created, except when call true a host dispatch.
        Var newTarget = args.GetNewTarget();
        bool isCtorSuperCall = JavascriptOperators::GetAndAssertIsConstructorSuperCall(args);

        JavascriptString* str;
        Var result;

        if (args.Info.Count > 1)
        {
            JavascriptSymbol * symbol = JavascriptOperators::TryFromVar<JavascriptSymbol>(args[1]);
            if (symbol && !(callInfo.Flags & CallFlags_New))
            {
                // By ES2015 21.1.1.1 step 2, calling the String constructor directly results in an explicit ToString, which does not throw.
                return JavascriptSymbol::ToString(symbol->GetValue(), scriptContext);
                // Calling with new is an implicit ToString on the Symbol, resulting in a throw. For this case we can let JavascriptConversion handle the call.
            }
            str = JavascriptConversion::ToString(args[1], scriptContext);
        }
        else
        {
            str = scriptContext->GetLibrary()->GetEmptyString();
        }

        if (callInfo.Flags & CallFlags_New)
        {
            result = scriptContext->GetLibrary()->CreateStringObject(str);
        }
        else
        {
            result = str;
        }

        return isCtorSuperCall ?
            JavascriptOperators::OrdinaryCreateFromConstructor(VarTo<RecyclableObject>(newTarget), UnsafeVarTo<RecyclableObject>(result), nullptr, scriptContext) :
            result;
    }

    // static
    bool IsValidCharCount(size_t charCount)
    {
        return charCount <= JavascriptString::MaxCharLength;
    }

    JavascriptString::JavascriptString(StaticType * type)
        : RecyclableObject(type), m_charLength(0), m_pszValue(nullptr)
    {
        Assert(type->GetTypeId() == TypeIds_String);
    }

    JavascriptString::JavascriptString(StaticType * type, charcount_t charLength, const char16* szValue)
        : RecyclableObject(type), m_pszValue(szValue)
    {
        Assert(type->GetTypeId() == TypeIds_String);
        SetLength(charLength);
    }

    int JavascriptString::GetLengthAsSignedInt() const
    {
        Assert(IsValidCharCount(m_charLength));
        return static_cast<int>(m_charLength);
    }

    void JavascriptString::SetLength(charcount_t newLength)
    {
        if (!IsValidCharCount(newLength))
        {
            JavascriptError::ThrowRangeError(this->GetScriptContext(), JSERR_OutOfBoundString);
        }
        m_charLength = newLength;
    }

    void JavascriptString::SetBuffer(const char16* buffer)
    {
        m_pszValue = buffer;
    }

    bool JavascriptString::IsValidIndexValue(charcount_t idx) const
    {
        return IsValidCharCount(idx) && idx < GetLength();
    }

    template <> bool VarIsImpl<JavascriptString>(RecyclableObject* obj)
    {
        return JavascriptOperators::GetTypeId(obj) == TypeIds_String;
    }

    void JavascriptString::GetPropertyRecord(_Out_ Js::PropertyRecord const ** propertyRecord, bool dontLookupFromDictionary)
    {
        *propertyRecord = nullptr;
        if (dontLookupFromDictionary)
        {
            return;
        }

        GetScriptContext()->GetOrAddPropertyRecord(GetString(), GetLength(), propertyRecord);
    }

    void JavascriptString::CachePropertyRecord(_In_ PropertyRecord const* propertyRecord)
    {
        // Base string doesn't have enough room to keep this value, so do nothing
    }

    charcount_t
    JavascriptString::GetBufferLength(const char16 * content)
    {
        size_t cchActual = wcslen(content);

#if defined(TARGET_64)
        if (!IsValidCharCount(cchActual))
        {
            // Limit javascript string to 31-bit length
            Js::Throw::OutOfMemory();
        }
#else
        // There shouldn't be enough memory to have UINT_MAX character.
        // INT_MAX is the upper bound for 32-bit;
        Assert(IsValidCharCount(cchActual));
#endif
        return static_cast<charcount_t>(cchActual);
    }

    charcount_t
    JavascriptString::GetBufferLength(
        const char16 * content,                     // Value to examine
        int charLengthOrMinusOne)                    // Optional length, in characters
    {
        //
        // Determine the actual length, in characters, not including a terminating '\0':
        // - If a length was not specified (charLength < 0), search for a terminating '\0'.
        //

        charcount_t cchActual;
        if (charLengthOrMinusOne < 0)
        {
            AssertMsg(charLengthOrMinusOne == -1, "The only negative value allowed is -1");
            cchActual = GetBufferLength(content);
        }
        else
        {
            cchActual = static_cast<charcount_t>(charLengthOrMinusOne);
        }
#ifdef CHECK_STRING
        // removed this to accommodate much larger string constant in regex-dna.js
        if (cchActual > 64 * 1024)
        {
            //
            // String was probably not '\0' terminated:
            // - We need to validate that the string's contents always fit within 1 GB to avoid
            //   overflow checking on 32-bit when using 'int' for 'byte *' pointer operations.
            //

            Throw::OutOfMemory();  // TODO: determine argument error
        }
#endif
        return cchActual;
    }

    template< size_t N >
    Var JavascriptString::StringBracketHelper(Arguments args, ScriptContext *scriptContext, const char16(&tag)[N])
    {
        CompileAssert(0 < N && N <= JavascriptString::MaxCharLength);
        return StringBracketHelper(args, scriptContext, tag, static_cast<charcount_t>(N - 1), nullptr, 0);
    }

    template< size_t N1, size_t N2 >
    Var JavascriptString::StringBracketHelper(Arguments args, ScriptContext *scriptContext, const char16(&tag)[N1], const char16(&prop)[N2])
    {
        CompileAssert(0 < N1 && N1 <= JavascriptString::MaxCharLength);
        CompileAssert(0 < N2 && N2 <= JavascriptString::MaxCharLength);
        return StringBracketHelper(args, scriptContext, tag, static_cast<charcount_t>(N1 - 1), prop, static_cast<charcount_t>(N2 - 1));
    }

    BOOL JavascriptString::BufferEquals(__in_ecount(otherLength) LPCWSTR otherBuffer, _In_ charcount_t otherLength)
    {
        return otherLength == this->GetLength() &&
            JsUtil::CharacterBuffer<WCHAR>::StaticEquals(this->GetString(), otherBuffer, otherLength);
    }

    BOOL JavascriptString::HasItemAt(charcount_t index)
    {
        return IsValidIndexValue(index);
    }

    BOOL JavascriptString::GetItemAt(charcount_t index, Var* value)
    {
        if (!IsValidIndexValue(index))
        {
            return false;
        }

        char16 character = GetItem(index);

        *value = this->GetLibrary()->GetCharStringCache().GetStringForChar(character);

        return true;
    }

    char16 JavascriptString::GetItem(charcount_t index)
    {
        AssertMsg( IsValidIndexValue(index), "Must specify valid character");

        const char16 *str = this->GetString();
        return str[index];
    }

    void JavascriptString::CopyHelper(__out_ecount(countNeeded) char16 *dst, __in_ecount(countNeeded) const char16 * str, charcount_t countNeeded)
    {
        switch(countNeeded)
        {
        case 0:
            return;
        case 1:
            dst[0] = str[0];
            break;
        case 3:
            dst[2] = str[2];
            goto case_2;
        case 5:
            dst[4] = str[4];
            goto case_4;
        case 7:
            dst[6] = str[6];
            goto case_6;
        case 9:
            dst[8] = str[8];
            goto case_8;

        case 10:
            *(uint32 *)(dst+8) = *(uint32*)(str+8);
            // FALLTHROUGH
        case 8:
case_8:
            *(uint32 *)(dst+6) = *(uint32*)(str+6);
            // FALLTHROUGH
        case 6:
case_6:
            *(uint32 *)(dst+4) = *(uint32*)(str+4);
            // FALLTHROUGH
        case 4:
case_4:
            *(uint32 *)(dst+2) = *(uint32*)(str+2);
            // FALLTHROUGH
        case 2:
case_2:
            *(uint32 *)(dst) = *(uint32*)str;
            break;

        default:
            js_wmemcpy_s(dst, countNeeded, str, countNeeded);
        }
    }

    JavascriptString* JavascriptString::ConcatDestructive(JavascriptString* pstRight)
    {
        Assert(pstRight);

        if(!IsFinalized())
        {
            if(VarIs<CompoundString>(this))
            {
                return ConcatDestructive_Compound(pstRight);
            }

            if(VirtualTableInfo<ConcatString>::HasVirtualTable(this))
            {
                JavascriptString *const s = ConcatDestructive_ConcatToCompound(pstRight);
                if(s)
                {
                    return s;
                }
            }
        }
        else
        {
            const CharCount leftLength = GetLength();
            const CharCount rightLength = pstRight->GetLength();
            if(leftLength == 0 || rightLength == 0)
            {
                return ConcatDestructive_OneEmpty(pstRight);
            }

            if(CompoundString::ShouldAppendChars(leftLength) && CompoundString::ShouldAppendChars(rightLength))
            {
                return ConcatDestructive_CompoundAppendChars(pstRight);
            }
        }

#ifdef PROFILE_STRINGS
        StringProfiler::RecordConcatenation(GetScriptContext(), GetLength(), pstRight->GetLength(), ConcatType_ConcatTree);
#endif
        if(PHASE_TRACE_StringConcat)
        {
            Output::Print(
                _u("JavascriptString::ConcatDestructive(\"%.8s%s\") - creating ConcatString\n"),
                pstRight->IsFinalized() ? pstRight->GetString() : _u(""),
                !pstRight->IsFinalized() || pstRight->GetLength() > 8 ? _u("...") : _u(""));
            Output::Flush();
        }

        return ConcatString::New(this, pstRight);
    }

    JavascriptString* JavascriptString::ConcatDestructive_Compound(JavascriptString* pstRight)
    {
        Assert(VarIs<CompoundString>(this));
        Assert(pstRight);

#ifdef PROFILE_STRINGS
        StringProfiler::RecordConcatenation(GetScriptContext(), GetLength(), pstRight->GetLength(), ConcatType_CompoundString);
#endif
        if(PHASE_TRACE_StringConcat)
        {
            Output::Print(
                _u("JavascriptString::ConcatDestructive(\"%.8s%s\") - appending to CompoundString\n"),
                pstRight->IsFinalized() ? pstRight->GetString() : _u(""),
                !pstRight->IsFinalized() || pstRight->GetLength() > 8 ? _u("...") : _u(""));
            Output::Flush();
        }

        CompoundString *const leftCs = VarTo<CompoundString>(this);
        leftCs->PrepareForAppend();
        leftCs->Append(pstRight);
        return this;
    }

    JavascriptString* JavascriptString::ConcatDestructive_ConcatToCompound(JavascriptString* pstRight)
    {
        Assert(VirtualTableInfo<ConcatString>::HasVirtualTable(this));
        Assert(pstRight);

        const ConcatString *const leftConcatString = static_cast<const ConcatString *>(this);
        JavascriptString *const leftLeftString = leftConcatString->LeftString();
        if(VirtualTableInfo<ConcatString>::HasVirtualTable(leftLeftString))
        {
#ifdef PROFILE_STRINGS
            StringProfiler::RecordConcatenation(GetScriptContext(), GetLength(), pstRight->GetLength(), ConcatType_CompoundString);
#endif
            if(PHASE_TRACE_StringConcat)
            {
                Output::Print(
                    _u("JavascriptString::ConcatDestructive(\"%.8s%s\") - converting ConcatString to CompoundString\n"),
                    pstRight->IsFinalized() ? pstRight->GetString() : _u(""),
                    !pstRight->IsFinalized() || pstRight->GetLength() > 8 ? _u("...") : _u(""));
                Output::Flush();
            }

            const ConcatString *const leftLeftConcatString = static_cast<const ConcatString *>(leftConcatString->LeftString());
            CompoundString *const cs = CompoundString::NewWithPointerCapacity(8, GetLibrary());
            cs->Append(leftLeftConcatString->LeftString());
            cs->Append(leftLeftConcatString->RightString());
            cs->Append(leftConcatString->RightString());
            cs->Append(pstRight);
            return cs;
        }
        return nullptr;
    }

    JavascriptString* JavascriptString::ConcatDestructive_OneEmpty(JavascriptString* pstRight)
    {
        Assert(pstRight);
        Assert(GetLength() == 0 || pstRight->GetLength() == 0);

#ifdef PROFILE_STRINGS
        StringProfiler::RecordConcatenation(GetScriptContext(), GetLength(), pstRight->GetLength());
#endif
        if(PHASE_TRACE_StringConcat)
        {
            Output::Print(
                _u("JavascriptString::ConcatDestructive(\"%.8s%s\") - one side empty, using other side\n"),
                pstRight->IsFinalized() ? pstRight->GetString() : _u(""),
                !pstRight->IsFinalized() || pstRight->GetLength() > 8 ? _u("...") : _u(""));
            Output::Flush();
        }

        if(GetLength() == 0)
        {
            return CompoundString::GetImmutableOrScriptUnreferencedString(pstRight);
        }
        Assert(CompoundString::GetImmutableOrScriptUnreferencedString(this) == this);
        return this;
    }

    JavascriptString* JavascriptString::ConcatDestructive_CompoundAppendChars(JavascriptString* pstRight)
    {
        Assert(pstRight);
        Assert(
            GetLength() != 0 &&
            pstRight->GetLength() != 0 &&
            (CompoundString::ShouldAppendChars(GetLength()) || CompoundString::ShouldAppendChars(pstRight->GetLength())));

#ifdef PROFILE_STRINGS
        StringProfiler::RecordConcatenation(GetScriptContext(), GetLength(), pstRight->GetLength(), ConcatType_CompoundString);
#endif
        if(PHASE_TRACE_StringConcat)
        {
            Output::Print(
                _u("JavascriptString::ConcatDestructive(\"%.8s%s\") - creating CompoundString, appending chars\n"),
                pstRight->IsFinalized() ? pstRight->GetString() : _u(""),
                !pstRight->IsFinalized() || pstRight->GetLength() > 8 ? _u("...") : _u(""));
            Output::Flush();
        }

        CompoundString *const cs = CompoundString::NewWithPointerCapacity(4, GetLibrary());
        cs->AppendChars(this);
        cs->AppendChars(pstRight);
        return cs;
    }

    JavascriptString* JavascriptString::Concat(JavascriptString* pstLeft, JavascriptString* pstRight)
    {
        AssertMsg(pstLeft != nullptr, "Must have a valid left string");
        AssertMsg(pstRight != nullptr, "Must have a valid right string");

        if(!pstLeft->IsFinalized())
        {
            if(VarIs<CompoundString>(pstLeft))
            {
                return Concat_Compound(pstLeft, pstRight);
            }

            if(VirtualTableInfo<ConcatString>::HasVirtualTable(pstLeft))
            {
                return Concat_ConcatToCompound(pstLeft, pstRight);
            }
        }
        else if(pstLeft->GetLength() == 0 || pstRight->GetLength() == 0)
        {
            return Concat_OneEmpty(pstLeft, pstRight);
        }

        if(pstLeft->GetLength() != 1 || pstRight->GetLength() != 1)
        {
#ifdef PROFILE_STRINGS
            StringProfiler::RecordConcatenation(pstLeft->GetScriptContext(), pstLeft->GetLength(), pstRight->GetLength(), ConcatType_ConcatTree);
#endif
            if(PHASE_TRACE_StringConcat)
            {
                Output::Print(
                    _u("JavascriptString::Concat(\"%.8s%s\") - creating ConcatString\n"),
                    pstRight->IsFinalized() ? pstRight->GetString() : _u(""),
                    !pstRight->IsFinalized() || pstRight->GetLength() > 8 ? _u("...") : _u(""));
                Output::Flush();
            }

            return ConcatString::New(pstLeft, pstRight);
        }

        return Concat_BothOneChar(pstLeft, pstRight);
    }

    JavascriptString* JavascriptString::Concat_Compound(JavascriptString * pstLeft, JavascriptString * pstRight)
    {
        Assert(pstLeft);
        Assert(VarIs<CompoundString>(pstLeft));
        Assert(pstRight);

#ifdef PROFILE_STRINGS
        StringProfiler::RecordConcatenation(pstLeft->GetScriptContext(), pstLeft->GetLength(), pstRight->GetLength(), ConcatType_CompoundString);
#endif
        if(PHASE_TRACE_StringConcat)
        {
            Output::Print(
                _u("JavascriptString::Concat(\"%.8s%s\") - cloning CompoundString, appending to clone\n"),
                pstRight->IsFinalized() ? pstRight->GetString() : _u(""),
                !pstRight->IsFinalized() || pstRight->GetLength() > 8 ? _u("...") : _u(""));
            Output::Flush();
        }

        // This is not a left-dead concat, but we can reuse available space in the left string
        // because it may be accessible by script code, append to a clone.
        const bool needAppend = pstRight->GetLength() != 0;
        CompoundString *const leftCs = VarTo<CompoundString>(pstLeft)->Clone(needAppend);
        if(needAppend)
        {
            leftCs->Append(pstRight);
        }
        return leftCs;
    }

    JavascriptString* JavascriptString::Concat_ConcatToCompound(JavascriptString * pstLeft, JavascriptString * pstRight)
    {
        Assert(pstLeft);
        Assert(VirtualTableInfo<ConcatString>::HasVirtualTable(pstLeft));
        Assert(pstRight);

#ifdef PROFILE_STRINGS
        StringProfiler::RecordConcatenation(pstLeft->GetScriptContext(), pstLeft->GetLength(), pstRight->GetLength(), ConcatType_CompoundString);
#endif
        if(PHASE_TRACE_StringConcat)
        {
            Output::Print(
                _u("JavascriptString::Concat(\"%.8s%s\") - converting ConcatString to CompoundString\n"),
                pstRight->IsFinalized() ? pstRight->GetString() : _u(""),
                !pstRight->IsFinalized() || pstRight->GetLength() > 8 ? _u("...") : _u(""));
            Output::Flush();
        }

        const ConcatString *const leftConcatString = static_cast<const ConcatString *>(pstLeft);
        CompoundString *const cs = CompoundString::NewWithPointerCapacity(8, pstLeft->GetLibrary());
        cs->Append(leftConcatString->LeftString());
        cs->Append(leftConcatString->RightString());
        cs->Append(pstRight);
        return cs;
    }

    JavascriptString* JavascriptString::Concat_OneEmpty(JavascriptString * pstLeft, JavascriptString * pstRight)
    {
        Assert(pstLeft);
        Assert(pstRight);
        Assert(pstLeft->GetLength() == 0 || pstRight->GetLength() == 0);

#ifdef PROFILE_STRINGS
        StringProfiler::RecordConcatenation(pstLeft->GetScriptContext(), pstLeft->GetLength(), pstRight->GetLength());
#endif
        if(PHASE_TRACE_StringConcat)
        {
            Output::Print(
                _u("JavascriptString::Concat(\"%.8s%s\") - one side empty, using other side\n"),
                pstRight->IsFinalized() ? pstRight->GetString() : _u(""),
                !pstRight->IsFinalized() || pstRight->GetLength() > 8 ? _u("...") : _u(""));
            Output::Flush();
        }

        if(pstLeft->GetLength() == 0)
        {
            return CompoundString::GetImmutableOrScriptUnreferencedString(pstRight);
        }
        Assert(CompoundString::GetImmutableOrScriptUnreferencedString(pstLeft) == pstLeft);
        return pstLeft;
    }

    JavascriptString* JavascriptString::Concat_BothOneChar(JavascriptString * pstLeft, JavascriptString * pstRight)
    {
        Assert(pstLeft);
        Assert(pstLeft->GetLength() == 1);
        Assert(pstRight);
        Assert(pstRight->GetLength() == 1);

#ifdef PROFILE_STRINGS
        StringProfiler::RecordConcatenation(pstLeft->GetScriptContext(), pstLeft->GetLength(), pstRight->GetLength(), ConcatType_BufferString);
#endif
        if(PHASE_TRACE_StringConcat)
        {
            Output::Print(
                _u("JavascriptString::Concat(\"%.8s%s\") - both sides length 1, creating BufferStringBuilder::WritableString\n"),
                pstRight->IsFinalized() ? pstRight->GetString() : _u(""),
                !pstRight->IsFinalized() || pstRight->GetLength() > 8 ? _u("...") : _u(""));
            Output::Flush();
        }

        ScriptContext* scriptContext = pstLeft->GetScriptContext();
        BufferStringBuilder builder(2, scriptContext);
        char16 * stringBuffer = builder.DangerousGetWritableBuffer();
        stringBuffer[0] = *pstLeft->GetString();
        stringBuffer[1] = *pstRight->GetString();
        return builder.ToString();
    }


    // Relative indexing proposal 
    // String.prototype.at(index): https://tc39.es/proposal-relative-indexing-method/#sec-string.prototype.at
    // Spec: https://tc39.es/proposal-relative-indexing-method
    // Github: https://github.com/tc39/proposal-relative-indexing-method
    Var JavascriptString::EntryAt(RecyclableObject* function, CallInfo callInfo, ...) {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        JS_REENTRANCY_LOCK(jsReentLock, scriptContext->GetThreadContext());

        Assert(!(callInfo.Flags & CallFlags_New));

        JavascriptString * pThis = nullptr;

        // 1. Let O be ? RequireObjectCoercible(this value).
        // 2. Let S be ? ToString(O).
        JS_REENTRANT(jsReentLock, GetThisStringArgument(args, scriptContext, _u("String.prototype.at"), &pThis));

        // 3. Let len be the length of S.
        charcount_t len = pThis->GetLength();

        // 4. Let relativeIndex be ? ToInteger(index).
        int64_t relativeIndex = 0;

        if (args.Info.Count > 1)
        {
            JS_REENTRANT(jsReentLock, relativeIndex = NumberUtilities::TryToInt64(JavascriptConversion::ToInteger(args[1], scriptContext)));
        }

        // 5. If relativeIndex >= 0, then
        //     a. Let k be relativeIndex.
        // 6. Else,
        //     a. Let k be len + relativeIndex.
        int64_t k = relativeIndex;
        
        if (relativeIndex < 0)
        {
            k += len;
        }
        
        // 7. If k < 0 or k >= len, then return undefined.
        if (k < 0 || k >= (int64_t)len)
        {
            return scriptContext->GetLibrary()->GetUndefined();
        }
        
        Var value;
        // 8. Return the String value consisting of only the code unit at position k in S.
        if (pThis->GetItemAt((charcount_t)k, &value))
        {
#ifdef ENABLE_SPECTRE_RUNTIME_MITIGATIONS
            value = BreakSpeculation(value);
#endif
            return value;
        }
        else
        {
            // Yes, i except this to be
            return scriptContext->GetLibrary()->GetUndefined();
        }
    }

    Var JavascriptString::EntryCharAt(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));

        //
        // General algorithm:
        //  1.  Call CheckObjectCoercible passing the this value as its argument.
        //  2.  Let S be the result of calling ToString, giving it the this value as its argument.
        //  3.  Let position be ToInteger(pos).
        //  4.  Let size be the number of characters in S.
        //  5.  If position < 0 or position = size, return the empty string.
        //  6.  Return a string of length 1, containing one character from S, where the first (leftmost) character in S is considered to be at position 0, the next one at position 1, and so on.
        //  NOTE
        //  The charAt function is intentionally generic; it does not require that its this value be a String object. Therefore, it can be transferred to other kinds of objects for use as a method.
        //

        JavascriptString * pThis = nullptr;
        GetThisStringArgument(args, scriptContext, _u("String.prototype.charAt"), &pThis);

        charcount_t idxPosition = 0;
        if (args.Info.Count > 1)
        {
            idxPosition = ConvertToIndex(args[1], scriptContext);
        }

        //
        // Get the character at the specified position.
        //

        Var value;
        if (pThis->GetItemAt(idxPosition, &value))
        {
#ifdef ENABLE_SPECTRE_RUNTIME_MITIGATIONS
            value = BreakSpeculation(value);
#endif
            return value;
        }
        else
        {
            return scriptContext->GetLibrary()->GetEmptyString();
        }
    }


    Var JavascriptString::EntryCharCodeAt(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));

        //
        // General algorithm:
        // 1.  Call CheckObjectCoercible passing the this value as its argument.
        // 2.  Let S be the result of calling ToString, giving it the this value as its argument.
        // 3.  Let position be ToInteger(pos).
        // 4.  Let size be the number of characters in S.
        // 5.  If position < 0 or position = size, return NaN.
        // 6.  Return a value of Number type, whose value is the code unit value of the character at that position in the string S, where the first (leftmost) character in S is considered to be at position 0, the next one at position 1, and so on.
        // NOTE
        // The charCodeAt function is intentionally generic; it does not require that its this value be a String object. Therefore it can be transferred to other kinds of objects for use as a method.
        //
        JavascriptString * pThis = nullptr;
        GetThisStringArgument(args, scriptContext, _u("String.prototype.charCodeAt"), &pThis);

        charcount_t idxPosition = 0;
        if (args.Info.Count > 1)
        {
            idxPosition = ConvertToIndex(args[1], scriptContext);
        }

        //
        // Get the character at the specified position.
        //

        charcount_t charLength = pThis->GetLength();
        if (idxPosition >= charLength)
        {
            return scriptContext->GetLibrary()->GetNaN();
        }

        Var charCode = TaggedInt::ToVarUnchecked(pThis->GetItem(idxPosition));
#ifdef ENABLE_SPECTRE_RUNTIME_MITIGATIONS
        charCode = BreakSpeculation(charCode);
#endif
        return charCode;
    }

    Var JavascriptString::EntryCodePointAt(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));

        JavascriptString * pThis = nullptr;
        GetThisStringArgument(args, scriptContext, _u("String.prototype.codePointAt"), &pThis);

        charcount_t idxPosition = 0;
        if (args.Info.Count > 1)
        {
            idxPosition = ConvertToIndex(args[1], scriptContext);
        }

        charcount_t charLength = pThis->GetLength();
        if (idxPosition >= charLength)
        {
            return scriptContext->GetLibrary()->GetUndefined();
        }

        // A surrogate pair consists of two characters, a lower part and a higher part.
        // Lower part is in range [0xD800 - 0xDBFF], while the higher is [0xDC00 - 0xDFFF].
        char16 first = pThis->GetItem(idxPosition);
        if (first >= 0xD800u && first < 0xDC00u && (uint)(idxPosition + 1) < pThis->GetLength())
        {
            char16 second = pThis->GetItem(idxPosition + 1);
            if (second >= 0xDC00 && second < 0xE000)
            {
                return TaggedInt::ToVarUnchecked(NumberUtilities::SurrogatePairAsCodePoint(first, second));
            }
        }
        return TaggedInt::ToVarUnchecked(first);
    }

    Var JavascriptString::EntryConcat(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));

        //
        // General algorithm:
        // 1.  Call CheckObjectCoercible passing the this value as its argument.
        // 2.  Let S be the result of calling ToString, giving it the this value as its argument.
        // 3.  Let args be an internal list that is a copy of the argument list passed to this function.
        // 4.  Let R be S.
        // 5.  Repeat, while args is not empty
        //     Remove the first element from args and let next be the value of that element.
        //     Let R be the string value consisting of the characters in the previous value of R followed by the characters of ToString(next).
        // 6.  Return R.
        //
        // NOTE
        // The concat function is intentionally generic; it does not require that its this value be a String object. Therefore it can be transferred to other kinds of objects for use as a method.
        //

        if(args.Info.Count == 0)
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_This_NeedString, _u("String.prototype.concat"));
        }
        AssertMsg(args.Info.Count > 0, "Negative argument count");
        if (!JavascriptConversion::CheckObjectCoercible(args[0], scriptContext))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_This_NullOrUndefined, _u("String.prototype.concat"));
        }

        JavascriptString* accum = nullptr;
        for (uint index = 0; index < args.Info.Count; index++)
        {
            JavascriptString * pstr = JavascriptOperators::TryFromVar<JavascriptString>(args[index]);
            if (!pstr)
            {
                pstr = JavascriptConversion::ToString(args[index], scriptContext);
            }

            if (index == 0)
            {
                accum = pstr;
            }
            else
            {
                accum = Concat(accum,pstr);
            }

        }

        return accum;
    }

    Var JavascriptString::EntryFromCharCode(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));

        //
        // Construct a new string instance to contain all of the explicit parameters:
        // - Don't include the 'this' parameter.
        //
        if(args.Info.Count == 0)
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_This_NeedString, _u("String.fromCharCode"));
        }
        AssertMsg(args.Info.Count > 0, "Negative argument count");

        int charLength = args.Info.Count - 1;

        // Special case for single char
        if( charLength == 1 )
        {
            char16 ch = JavascriptConversion::ToUInt16(args[1], scriptContext);
            return scriptContext->GetLibrary()->GetCharStringCache().GetStringForChar(ch);
        }

        BufferStringBuilder builder(charLength,scriptContext);
        char16 * stringBuffer = builder.DangerousGetWritableBuffer();

        //
        // Call ToUInt16 for each parameter, storing the character at the appropriate position.
        //

        for (uint idxArg = 1; idxArg < args.Info.Count; idxArg++)
        {
            *stringBuffer++ = JavascriptConversion::ToUInt16(args[idxArg], scriptContext);
        }

        //
        // Return the new string instance.
        //
        return builder.ToString();
    }

    Var JavascriptString::EntryFromCodePoint(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));

        AssertMsg(args.Info.Count > 0, "Negative argument count");

        if (args.Info.Count <= 1)
        {
            return scriptContext->GetLibrary()->GetEmptyString();
        }
        else if (args.Info.Count == 2)
        {
            // Special case for a single char string formed from only code point in range [0x0, 0xFFFF]
            double num = JavascriptConversion::ToNumber(args[1], scriptContext);

            if (!NumberUtilities::IsFinite(num))
            {
                JavascriptError::ThrowRangeError(scriptContext, JSERR_InvalidCodePoint);
            }

            if (num < 0 || num > 0x10FFFF || floor(num) != num)
            {
                JavascriptError::ThrowRangeErrorVar(scriptContext, JSERR_InvalidCodePoint, Js::JavascriptConversion::ToString(args[1], scriptContext)->GetSz());
            }

            if (num < 0x10000)
            {
                return scriptContext->GetLibrary()->GetCharStringCache().GetStringForChar((uint16)num);
            }
        }

        BEGIN_TEMP_ALLOCATOR(tempAllocator, scriptContext, _u("fromCodePoint"));
        // Create a temporary buffer that is double the arguments count (in case all are surrogate pairs)
        size_t bufferLength = (args.Info.Count - 1) * 2;
        char16 *tempBuffer = AnewArray(tempAllocator, char16, bufferLength);
        uint32 count = 0;

        for (uint i = 1; i < args.Info.Count; i++)
        {
            double num = JavascriptConversion::ToNumber(args[i], scriptContext);

            if (!NumberUtilities::IsFinite(num))
            {
                JavascriptError::ThrowRangeError(scriptContext, JSERR_InvalidCodePoint);
            }

            if (num < 0 || num > 0x10FFFF || floor(num) != num)
            {
                JavascriptError::ThrowRangeErrorVar(scriptContext, JSERR_InvalidCodePoint, Js::JavascriptConversion::ToString(args[i], scriptContext)->GetSz());
            }

            if (num < 0x10000)
            {
                __analysis_assume(count < bufferLength);
                Assert(count < bufferLength);
#pragma prefast(suppress: 22102, "I have an assert in place to guard against overflow. Even though this should never happen.")
                tempBuffer[count] = (char16)num;
                count++;
            }
            else
            {
                __analysis_assume(count + 1 < bufferLength);
                Assert(count  + 1 < bufferLength);
                NumberUtilities::CodePointAsSurrogatePair((codepoint_t)num, (tempBuffer + count), (tempBuffer + count + 1));
                count += 2;
            }
        }
        // Create a string of appropriate length
        __analysis_assume(count <= bufferLength);
        Assert(count <= bufferLength);
        JavascriptString *toReturn = JavascriptString::NewCopyBuffer(tempBuffer, count, scriptContext);


        END_TEMP_ALLOCATOR(tempAllocator, scriptContext);
        return toReturn;
    }

    Var JavascriptString::EntryIndexOf(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        AssertMsg(args.Info.Count > 0, "Should always have implicit 'this'");
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));

        return JavascriptNumber::ToVar(IndexOf(args, scriptContext, _u("String.prototype.indexOf"), true), scriptContext);
    }

    int JavascriptString::IndexOf(ArgumentReader& args, ScriptContext* scriptContext, const char16* apiNameForErrorMsg, bool isRegExpAnAllowedArg)
    {
        // The algorithm steps in the spec are the same between String.prototype.indexOf and
        // String.prototype.includes, except that includes returns true if an index is found,
        // false otherwise.  Share the implementation between these two APIs.
        //
        // 1.  Call CheckObjectCoercible passing the this value as its argument.
        // 2.  Let S be the result of calling ToString, giving it the this value as its argument.
        // 3.  Let searchStr be ToString(searchString).
        // 4.  Let pos be ToInteger(position). (If position is undefined, this step produces the value 0).
        // 5.  Let len be the number of characters in S.
        // 6.  Let start be min(max(pos, 0), len).
        // 7.  Let searchLen be the number of characters in searchStr.
        // 8.  Return the smallest possible integer k not smaller than start such that k+ searchLen is not greater than len, and for all nonnegative integers j less than searchLen, the character at position k+j of S is the same as the character at position j of searchStr); but if there is no such integer k, then return the value -1.
        // NOTE
        // The indexOf function is intentionally generic; it does not require that its this value be a String object. Therefore, it can be transferred to other kinds of objects for use as a method.
        //

        JavascriptString * pThis;
        JavascriptString * searchString;

        GetThisAndSearchStringArguments(args, scriptContext, apiNameForErrorMsg, &pThis, &searchString, isRegExpAnAllowedArg);

        int len = pThis->GetLength();
        int searchLen = searchString->GetLength();

        int position = 0;

        if (args.Info.Count > 2)
        {
            if (JavascriptOperators::IsUndefinedObject(args[2]))
            {
                position = 0;
            }
            else
            {
                position = ConvertToIndex(args[2], scriptContext); // this is to adjust corner cases like MAX_VALUE
                position = min(max(position, 0), len);  // adjust position within string limits
            }
        }

        // Zero length search strings are always found at the current search position
        if (searchLen == 0)
        {
            return position;
        }

        int result = -1;

        if (len - position >= searchLen)
        {
            ENTER_PINNED_SCOPE(JavascriptString, pinnedThis);
            ENTER_PINNED_SCOPE(JavascriptString, pinnedSearch);
            pinnedThis = pThis;
            pinnedSearch = searchString;

            const char16* inputStr = pinnedThis->GetString();
            const char16* searchStr = pinnedSearch->GetString();
            const charcount_t found = (searchLen == 1)
                ? FindChar16Forward(inputStr, static_cast<charcount_t>(len), searchStr[0], static_cast<charcount_t>(position))
                : FindSubstr16Forward(inputStr, static_cast<charcount_t>(len), searchStr, static_cast<charcount_t>(searchLen), static_cast<charcount_t>(position));
            if (found != k_InvalidCharCount)
            {
                result = static_cast<int>(found);
            }

            LEAVE_PINNED_SCOPE();
            LEAVE_PINNED_SCOPE();
        }
        return result;
    }

    Var JavascriptString::EntryLastIndexOf(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));

        // ES #sec-string.prototype.lastindexof
        // 21.1.3.9  String.prototype.lastIndexOf(searchString[, position])
        //
        // 1. Let O be ? RequireObjectCoercible(this value).
        // 2. Let S be ? ToString(O).
        // 3. Let searchStr be ? ToString(searchString).

        // default search string if the search argument is not provided

        JavascriptString * pThis = nullptr;

        GetThisStringArgument(args, scriptContext, _u("String.prototype.lastIndexOf"), &pThis);

        JavascriptString * searchArg = nullptr;
        if(args.Info.Count > 1)
        {
            searchArg = JavascriptOperators::TryFromVar<JavascriptString>(args[1]);
            if (!searchArg)
            {
                searchArg = JavascriptConversion::ToString(args[1], scriptContext);
            }
        }
        else
        {
            searchArg = scriptContext->GetLibrary()->GetUndefinedDisplayString();
        }

        // 4. Let numPos be ? ToNumber(position). (If position is undefined, this step produces the value NaN.)
        // 5. If numPos is NaN, let pos be +infinity; otherwise, let pos be ToInteger(numPos).
        // 6. Let len be the number of elements in S.
        // 7. Let start be min(max(pos, 0), len).

        const charcount_t inputLen = pThis->GetLength();
        const charcount_t searchLen = searchArg->GetLength();
        charcount_t position = inputLen;

        // Determine if the main string can't contain the search string by length
        if (searchLen > inputLen)
        {
            return JavascriptNumber::ToVar(-1, scriptContext);
        }

        if (args.Info.Count > 2)
        {
            double pos = JavascriptConversion::ToNumber(args[2], scriptContext);
            if (!JavascriptNumber::IsNan(pos))
            {
                pos = JavascriptConversion::ToInteger(pos);
                if (pos > inputLen - searchLen)
                {
                    // No point searching beyond the possible end point.
                    pos = inputLen - searchLen;
                }
                position = (charcount_t)min(max(pos, (double)0), (double)inputLen); // adjust position within string limits
            }
        }

        if (position > inputLen - searchLen)
        {
            // No point searching beyond the possible end point.
            position = inputLen - searchLen;
        }

        // 8. Let searchLen be the number of elements in searchStr.
        // 9. Return the largest possible nonnegative integer k not larger than start such that k + searchLen is
        //    not greater than len, and for all nonnegative integers j less than searchLen, the code unit at
        //    index k + j of S is the same as the code unit at index j of searchStr; but if there is no such
        //    integer k, return the value - 1.
        // Note: The lastIndexOf function is intentionally generic; it does not require that its this value be a
        //    String object. Therefore, it can be transferred to other kinds of objects for use as a method.

        // Zero length search strings are always found at the current search position
        if (searchLen == 0)
        {
            return JavascriptNumber::ToVar(position, scriptContext);
        }

        int result = -1;
        {
            ENTER_PINNED_SCOPE(JavascriptString, pinnedThis);
            ENTER_PINNED_SCOPE(JavascriptString, pinnedSearch);
            pinnedThis = pThis;
            pinnedSearch = searchArg;

            const char16* const inputStr = pinnedThis->GetString();
            const char16* const searchStr = pinnedSearch->GetString();
            const charcount_t maxStartPos = min(position, inputLen - searchLen);
            const charcount_t found = (searchLen == 1)
                ? FindChar16Backward(inputStr, maxStartPos + 1, searchStr[0])
                : FindSubstr16Reverse(inputStr, inputLen, searchStr, searchLen, maxStartPos);
            if (found != k_InvalidCharCount)
            {
                result = static_cast<int>(found);
            }

            LEAVE_PINNED_SCOPE();
            LEAVE_PINNED_SCOPE();
        }
        return JavascriptNumber::ToVar(result, scriptContext);
    }

    // Performs common ES spec steps for getting this argument in string form:
    // 1. Let O be CHeckObjectCoercible(this value).
    // 2. Let S be ToString(O).
    // 3. ReturnIfAbrupt(S).
    void JavascriptString::GetThisStringArgument(ArgumentReader& args, ScriptContext* scriptContext, const char16* apiNameForErrorMsg, JavascriptString** ppThis)
    {
        if (args.Info.Count == 0)
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_This_NeedString, apiNameForErrorMsg);
        }
        AssertMsg(args.Info.Count > 0, "Negative argument count");

        JavascriptString * pThis = JavascriptOperators::TryFromVar<JavascriptString>(args[0]);
        if (!pThis)
        {
            pThis = JavascriptConversion::CoerseString(args[0], scriptContext , apiNameForErrorMsg);
        }

        *ppThis = pThis;
    }

    // Performs common ES spec steps for getting this and first parameter arguments in string form:
    // 1. Let O be CHeckObjectCoercible(this value).
    // 2. Let S be ToString(O).
    // 3. ReturnIfAbrupt(S).
    // 4. Let otherStr be ToString(firstArg).
    // 5. ReturnIfAbrupt(otherStr).
    void JavascriptString::GetThisAndSearchStringArguments(ArgumentReader& args, ScriptContext* scriptContext, const char16* apiNameForErrorMsg, JavascriptString** ppThis, JavascriptString** ppSearch, bool isRegExpAnAllowedArg)
    {
        GetThisStringArgument(args, scriptContext, apiNameForErrorMsg, ppThis);

        JavascriptString * pSearch = scriptContext->GetLibrary()->GetUndefinedDisplayString();
        if (args.Info.Count > 1)
        {
            if (!isRegExpAnAllowedArg && JavascriptRegExp::IsRegExpLike(args[1], scriptContext))
            {
                JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_FirstCannotBeRegExp, apiNameForErrorMsg);
            }
            else
            {
                pSearch = JavascriptOperators::TryFromVar<JavascriptString>(args[1]);
                if (!pSearch)
                {
                    if (VarIs<JavascriptSymbolObject>(args[1]))
                    {
                        Var prim = JavascriptConversion::ToPrimitive<JavascriptHint::HintString>(args[1], scriptContext);
                        pSearch = JavascriptConversion::ToString(prim, scriptContext);
                    }
                    else
                    {
                        pSearch = JavascriptConversion::ToString(args[1], scriptContext);
                    }
                }
            }
        }

        *ppSearch = pSearch;
    }

    Var JavascriptString::EntryLocaleCompare(RecyclableObject* function, CallInfo callInfo, ...)
    {
        using namespace PlatformAgnostic;

        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));

        if(args.Info.Count == 0)
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_This_NeedString, _u("String.prototype.localeCompare"));
        }
        AssertMsg(args.Info.Count > 0, "Negative argument count");

        JavascriptString * pThis;
        JavascriptString * pThat;

        GetThisAndSearchStringArguments(args, scriptContext, _u("String.prototype.localeCompare"), &pThis, &pThat, true);

#ifdef ENABLE_INTL_OBJECT
        if (CONFIG_FLAG(IntlBuiltIns) && scriptContext->IsIntlEnabled())
        {
#ifdef INTL_ICU
            Var undefined = scriptContext->GetLibrary()->GetUndefined();
            Var locales = args.Info.Count > 2 ? args[2] : undefined;
            Var options = args.Info.Count > 3 ? args[3] : undefined;
            return IntlCollator::CompareStrings(pThis, pThat, locales, options, scriptContext);
#else
            EngineInterfaceObject* nativeEngineInterfaceObj = scriptContext->GetLibrary()->GetEngineInterfaceObject();
            if (nativeEngineInterfaceObj)
            {
                IntlEngineInterfaceExtensionObject* intlExtensionObject = static_cast<IntlEngineInterfaceExtensionObject*>(
                    nativeEngineInterfaceObj->GetEngineExtension(EngineInterfaceExtensionKind_Intl));

#ifdef INTL_WINGLOB
                if (args.Info.Count == 2)
                {
                    auto undefined = scriptContext->GetLibrary()->GetUndefined();
                    CallInfo toPass(callInfo.Flags, 3);
                    ThreadContext *threadContext = scriptContext->GetThreadContext();
                    return threadContext->ExecuteImplicitCall(function, ImplicitCall_Accessor,
                        [threadContext, intlExtensionObject, function, toPass, undefined, pThis, pThat]() -> Var
                        {
                            return CALL_ENTRYPOINT(threadContext, intlExtensionObject->EntryIntl_CompareString,
                                function, toPass, undefined, pThis, pThat);
                        }
                    );
                }
#endif

                // Check if String.prototype.localeCompare/Intl.Collator was already initialized
                JavascriptFunction* func = intlExtensionObject->GetStringLocaleCompare();
                if (func)
                {
                    BEGIN_SAFE_REENTRANT_CALL(scriptContext->GetThreadContext())
                    {
                        return func->CallFunction(args);
                    }
                    END_SAFE_REENTRANT_CALL
                }

                // String.prototype.localeCompare/Intl.Collator was not initialized yet, so we need to manually initialize it here
                scriptContext->GetLibrary()->InitializeIntlForStringPrototype();
                func = intlExtensionObject->GetStringLocaleCompare();
                if (func)
                {
                    BEGIN_SAFE_REENTRANT_CALL(scriptContext->GetThreadContext())
                    {
                        return func->CallFunction(args);
                    }
                    END_SAFE_REENTRANT_CALL
                }
            }
#endif
        }
#endif

        const char16* pThisStr = pThis->GetString();
        int thisStrCount = pThis->GetLength();

        const char16* pThatStr = pThat->GetString();
        int thatStrCount = pThat->GetLength();

        int result = UnicodeText::LogicalStringCompare(pThisStr, thisStrCount, pThatStr, thatStrCount);

        // LogicalStringCompare will return -2 if CompareStringEx fails.
        if (result == -2)
        {
            // TODO there is no spec on the error thrown here.
            // When the support for HR errors is implemented replace this with the same error reported by v5.8
            JavascriptError::ThrowRangeError(function->GetScriptContext(),
                VBSERR_InternalError /* TODO-ERROR: _u("Failed compare operation")*/ );
        }

        return JavascriptNumber::ToVar(result, scriptContext);
    }


    Var JavascriptString::EntryMatch(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));

        PCWSTR const varName = _u("String.prototype.match");

        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, varName);

        auto fallback = [&](JavascriptString* stringObj)
        {
            Var regExp = (args.Info.Count > 1) ? args[1] : scriptContext->GetLibrary()->GetUndefined();

            if (!scriptContext->GetConfig()->IsES6RegExSymbolsEnabled())
            {
                JavascriptRegExp * regExObj = JavascriptRegExp::CreateRegEx(regExp, nullptr, scriptContext);
                return RegexHelper::RegexMatch(
                    scriptContext,
                    regExObj,
                    stringObj,
                    RegexHelper::IsResultNotUsed(callInfo.Flags));
            }
            else
            {
                regExp = JavascriptRegExp::BoxIfStackInstance(regExp);
                JavascriptRegExp * regExObj = JavascriptRegExp::CreateRegExNoCoerce(regExp, nullptr, scriptContext);
                Var symbolFn = GetRegExSymbolFunction(regExObj, PropertyIds::_symbolMatch, scriptContext);
                // RegExpCreate path: the method is invoked with the string S, not with the raw receiver.
                return CallRegExSymbolFunctionCore(symbolFn, regExObj, stringObj, false, nullptr, varName, scriptContext);
            }
        };
        return DelegateToRegExSymbolFunction<1>(args, PropertyIds::_symbolMatch, fallback, varName, scriptContext);
    }

    // ES2020 (2025 revision) String.prototype.matchAll. @@matchAll is read
    // only when the argument is an Object; primitives fall through to the
    // string path (RegExpCreate(ToString(regexp), "g") + @@matchAll), the
    // same primitive guard the other String delegators got in this batch.
    Var JavascriptString::EntryMatchAll(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        PCWSTR const varName = _u("String.prototype.matchAll");

        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, varName);

        Assert(!(callInfo.Flags & CallFlags_New));

        if (args.Info.Count == 0 || !JavascriptConversion::CheckObjectCoercible(args[0], scriptContext))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_This_NullOrUndefined, varName);
        }

        Var regexp = (args.Info.Count > 1) ? args[1] : scriptContext->GetLibrary()->GetUndefined();

        if (!JavascriptOperators::IsUndefinedOrNull(regexp))
        {
            if (JavascriptRegExp::IsRegExpLike(regexp, scriptContext))
            {
                Var flags = JavascriptOperators::GetProperty(VarTo<RecyclableObject>(regexp), PropertyIds::flags, scriptContext);
                if (JavascriptOperators::IsUndefinedOrNull(flags))
                {
                    if (VarIs<JavascriptRegExp>(regexp)
                        && !JavascriptOperators::HasProperty(VarTo<JavascriptRegExp>(regexp), PropertyIds::flags))
                    {
                        // ES6RegExPrototypeProperties is off, so a real regexp
                        // has no "flags" to Get. Use the pattern's flags, the
                        // same deviation @@matchAll and replaceAll make.
                        flags = JavascriptRegExp::StringFromFlags(VarTo<JavascriptRegExp>(regexp)->GetFlags(), scriptContext);
                    }
                    else
                    {
                        JavascriptError::ThrowTypeError(scriptContext, JSERR_NeedObject, varName);
                    }
                }
                JavascriptString* flagsString = JavascriptConversion::ToString(flags, scriptContext);
                const char16* flagsBuf = flagsString->GetString();
                const CharCount flagsLength = flagsString->GetLength();
                bool hasGlobal = false;
                for (CharCount i = 0; i < flagsLength; i++)
                {
                    if (flagsBuf[i] == _u('g'))
                    {
                        hasGlobal = true;
                        break;
                    }
                }
                if (!hasGlobal)
                {
                    JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_Invalid, varName);
                }
            }

            if (JavascriptOperators::IsObject(regexp))
            {
                Var matcher = GetRegExSymbolFunction(regexp, PropertyIds::_symbolMatchAll, scriptContext);
                if (!JavascriptOperators::IsUndefinedOrNull(matcher))
                {
                    return CallRegExSymbolFunction<1>(matcher, regexp, args, varName, scriptContext);
                }
            }
        }

        JavascriptString* S = JavascriptConversion::ToString(args[0], scriptContext);
        // RegExpCreate(regexp, "g"): the value goes to the RegExp constructor
        // as-is; an undefined pattern becomes the empty regex (which is why
        // "a".matchAll(undefined) iterates empty matches), and a regexp
        // argument is CLONED under the new flags (CreateRegEx alone would
        // return the same object, whose own @@matchAll could still shadow
        // the prototype method Invoke is about to look up). Matches Node.
        JavascriptRegExp* rx = nullptr;
        if (VarIs<JavascriptRegExp>(regexp))
        {
            InternalString source = VarTo<JavascriptRegExp>(regexp)->GetSource();
            rx = JavascriptRegExp::CreateRegEx(
                source.GetBuffer(), source.GetLength(), UnifiedRegex::GlobalRegexFlag, scriptContext);
        }
        else
        {
            rx = JavascriptRegExp::CreateRegExNoCoerce(
                regexp,
                scriptContext->GetLibrary()->CreateStringFromCppLiteral(_u("g")),
                scriptContext);
        }

        // Invoke(rx, @@matchAll, <<S>>): a replaced or deleted prototype method
        // runs here, exactly as a plain call through the property would.
        PCWSTR const matchAllName = _u("RegExp.prototype[Symbol.matchAll]");
        Var matchAll = JavascriptOperators::GetProperty(rx, PropertyIds::_symbolMatchAll, scriptContext);
        if (!JavascriptConversion::IsCallable(matchAll))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_Invalid, matchAllName);
        }
        RecyclableObject* matchAllFn = UnsafeVarTo<RecyclableObject>(matchAll);
        ThreadContext* threadContext = scriptContext->GetThreadContext();
        return threadContext->ExecuteImplicitCall(matchAllFn, ImplicitCall_Accessor, [=]() -> Js::Var
        {
            return CALL_FUNCTION(threadContext, matchAllFn, CallInfo(CallFlags_Value, 2), rx, S);
        });
    }

    Var JavascriptString::EntryNormalize(RecyclableObject* function, CallInfo callInfo, ...)
    {
        using namespace PlatformAgnostic;

        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));

        JavascriptString *pThis = nullptr;
        GetThisStringArgument(args, scriptContext, _u("String.prototype.normalize"), &pThis);

        UnicodeText::NormalizationForm form = UnicodeText::NormalizationForm::C;

        if (args.Info.Count >= 2 && !(JavascriptOperators::IsUndefinedObject(args.Values[1])))
        {
            JavascriptString *formStr = JavascriptOperators::TryFromVar<JavascriptString>(args[1]);
            if (!formStr)
            {
                formStr = JavascriptConversion::ToString(args[1], scriptContext);
            }

            if (formStr->BufferEquals(_u("NFD"), 3))
            {
                form = UnicodeText::NormalizationForm::D;
            }
            else if (formStr->BufferEquals(_u("NFKC"), 4))
            {
                form = UnicodeText::NormalizationForm::KC;
            }
            else if (formStr->BufferEquals(_u("NFKD"), 4))
            {
                form = UnicodeText::NormalizationForm::KD;
            }
            else if (!formStr->BufferEquals(_u("NFC"), 3))
            {
                JavascriptError::ThrowRangeErrorVar(scriptContext, JSERR_InvalidNormalizationForm, formStr->GetString());
            }
        }

        if (UnicodeText::IsNormalizedString(form, pThis->GetSz(), pThis->GetLength()))
        {
            return pThis;
        }

        BEGIN_TEMP_ALLOCATOR(tempAllocator, scriptContext, _u("normalize"));

        charcount_t sizeEstimate = 0;
        char16* buffer = pThis->GetNormalizedString(form, tempAllocator, sizeEstimate);
        JavascriptString * retVal;
        if (buffer == nullptr)
        {
            Assert(sizeEstimate == 0);
            retVal = scriptContext->GetLibrary()->GetEmptyString();
        }
        else
        {
            retVal = JavascriptString::NewCopyBuffer(buffer, sizeEstimate, scriptContext);
        }

        END_TEMP_ALLOCATOR(tempAllocator, scriptContext);
        return retVal;
    }

    ///----------------------------------------------------------------------------
    /// String.raw(), as described in (ES6.0 (Draft 18): S21.1.2.4).
    ///----------------------------------------------------------------------------
    Var JavascriptString::EntryRaw(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));

        if (args.Info.Count < 2)
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_NeedObject, _u("String.raw"));
        }

        RecyclableObject* callSite;
        RecyclableObject* raw;
        Var rawVar;

        // Call ToObject on the first argument to get the callSite (which is also cooked string array)
        // ToObject returns false if the parameter is null or undefined
        if (!JavascriptConversion::ToObject(args[1], scriptContext, &callSite))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_NeedObject, _u("String.raw"));
        }

        // Get the raw property from the callSite object
        if (!callSite->GetProperty(callSite, Js::PropertyIds::raw, &rawVar, nullptr, scriptContext))
        {
            rawVar = scriptContext->GetLibrary()->GetUndefined();
        }

        if (!JavascriptConversion::ToObject(rawVar, scriptContext, &raw))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_NeedObject, _u("String.raw"));
        }

        int64 length = JavascriptConversion::ToLength(JavascriptOperators::OP_GetLength(raw, scriptContext), scriptContext);

        // If there are no raw strings (somehow), return empty string
        if (length <= 0)
        {
            return scriptContext->GetLibrary()->GetEmptyString();
        }

        // Get the first raw string
        Var var = JavascriptOperators::OP_GetElementI_UInt32(raw, 0, scriptContext);
        JavascriptString* string = JavascriptConversion::ToString(var, scriptContext);

        // If there is only one raw string, just return that one raw string (doesn't matter if there are replacements)
        if (length == 1)
        {
            return string;
        }

        // We aren't going to bail early so let's create a StringBuilder and put the first raw string in there
        CompoundString::Builder<64 * sizeof(void *) / sizeof(char16)> stringBuilder(scriptContext);
        stringBuilder.Append(string);

        // Each raw string is followed by a substitution expression except for the last one
        // We will always have one more string constant than substitution expression
        // `strcon1 ${expr1} strcon2 ${expr2} strcon3` = strcon1 + expr1 + strcon2 + expr2 + strcon3
        //
        // strcon1 --- step 1 (above)
        // expr1   \__ step 2
        // strcon2 /
        // expr2   \__ step 3
        // strcon3 /
        const auto append = [&] (Var var)
        {
            JavascriptString* string = JavascriptConversion::ToString(var, scriptContext);
                stringBuilder.Append(string);
        };
        uint32 loopMax = length >= UINT_MAX ? UINT_MAX-1 : (uint32)length;
        uint32 i = 1;
        uint32 argsCount = args.Info.Count;
        for (; i < loopMax; ++i)
        {
            // First append the next substitution expression if available
            if (i + 1 < argsCount)
            {
                append(args[i + 1]);
            }

            // Then append the next string (this will also cover the final string case)
            append(JavascriptOperators::OP_GetElementI_UInt32(raw, i, scriptContext));
        }

        // Length can be greater than uint32 max (unlikely in practice)
        for (int64 j = (int64)i; j < length; ++j)
        {
            // Append whatever is left in the array/object
            append(JavascriptOperators::OP_GetElementI(raw, JavascriptNumber::ToVar(j, scriptContext), scriptContext));
        }

        // CompoundString::Builder has saved our lives
        return stringBuilder.ToString();
    }

    Var JavascriptString::EntryReplace(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        PCWSTR const varName = _u("String.prototype.replace");

        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, varName);

        Assert(!(callInfo.Flags & CallFlags_New));

        auto fallback = [&](JavascriptString* stringObj)
        {
            return DoStringReplace(args, callInfo, stringObj, scriptContext);
        };
        return DelegateToRegExSymbolFunction<2>(args, PropertyIds::_symbolReplace, fallback, varName, scriptContext);
    }

    Var JavascriptString::DoStringReplace(Arguments& args, CallInfo& callInfo, JavascriptString* input, ScriptContext* scriptContext)
    {
        //
        // TODO: Move argument processing into DirectCall with proper handling.
        //

        JavascriptRegExp * pRegEx = nullptr;
        JavascriptString * pMatch = nullptr;

        JavascriptString * pReplace = nullptr;
        RecyclableObject* replacefn = nullptr;

        Var searchValArg = (args.Info.Count > 1) ? JavascriptRegExp::BoxIfStackInstance(args[1]) : scriptContext->GetLibrary()->GetNull();
        SearchValueHelper(scriptContext, searchValArg, &pRegEx, &pMatch);
        ReplaceValueHelper(scriptContext, ((args.Info.Count > 2) ? args[2] : scriptContext->GetLibrary()->GetUndefined()), &replacefn, &pReplace);

        if (pRegEx != nullptr)
        {
            if (replacefn != nullptr)
            {
                return RegexHelper::RegexReplaceFunction(scriptContext, pRegEx, input, replacefn);
            }
            else
            {
                return RegexHelper::RegexReplace(scriptContext, pRegEx, input, pReplace, RegexHelper::IsResultNotUsed(callInfo.Flags));
            }
        }

        AssertMsg(pMatch != nullptr, "Match string shouldn't be null");
        if (replacefn != nullptr)
        {
            return RegexHelper::StringReplace(scriptContext, pMatch, input, replacefn);
        }
        else
        {
            if (callInfo.Flags & CallFlags_NotUsed)
            {
                return scriptContext->GetLibrary()->GetEmptyString();
            }
            return StringReplaceLiteral(pMatch, input, pReplace, scriptContext);
        }
    }

    Var JavascriptString::EntryReplaceAll(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        PCWSTR const varName = _u("String.prototype.replaceAll");

        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, varName);

        Assert(!(callInfo.Flags & CallFlags_New));

        if (args.Info.Count == 0 || !JavascriptConversion::CheckObjectCoercible(args[0], scriptContext))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_This_NullOrUndefined, varName);
        }

        Var searchValue = (args.Info.Count > 1) ? args[1] : scriptContext->GetLibrary()->GetUndefined();
        Var replaceValue = (args.Info.Count > 2) ? args[2] : scriptContext->GetLibrary()->GetUndefined();

        // ES2025 String.prototype.replaceAll. IsRegExp, and only then the flags
        // check, happens before @@replace is read. @@replace is read only when
        // searchValue is an Object. A primitive does not consult
        // String.prototype[@@replace] or the other primitive prototypes.
        // String.prototype.replace still does; that lookup is pre-existing debt.
        // A missing flags property on a real regexp uses the internal global bit
        // (HasProperty, prototype chain, no getters). An own or inherited flags
        // value is Get'd; proxies and other regexp-like objects only Get("flags").
        // Undefined and null flags throw JSERR_NeedObject. Code unit 'g' counts
        // ('G' does not). JSERR_RegExpInvalid does not exist; the missing-g
        // TypeError is JSERR_FunctionArgument_Invalid. With ES6RegExSymbols on, a
        // missing or null/undefined @@replace falls through to the string path,
        // including for a real regexp. A non-callable @@replace throws. With
        // symbols off, a real regexp that passed the g check uses RegexReplace.
        if (!JavascriptOperators::IsUndefinedOrNull(searchValue))
        {
            const bool isRegExp = JavascriptRegExp::IsRegExpLike(searchValue, scriptContext);
            if (isRegExp)
            {
                bool hasGlobal = false;
                bool useInternalGlobal = false;
                if (VarIs<JavascriptRegExp>(searchValue))
                {
                    JavascriptRegExp* regEx = VarTo<JavascriptRegExp>(searchValue);
                    // Instance HasProperty is own-only. Operators::HasProperty walks
                    // the prototype and does not invoke getters.
                    if (!JavascriptOperators::HasProperty(regEx, PropertyIds::flags))
                    {
                        hasGlobal = (regEx->GetFlags() & UnifiedRegex::GlobalRegexFlag) != 0;
                        useInternalGlobal = true;
                    }
                }
                if (!useInternalGlobal)
                {
                    Var flags = JavascriptOperators::OP_GetProperty(searchValue, PropertyIds::flags, scriptContext);
                    TypeId flagsType = JavascriptOperators::GetTypeId(flags);
                    if (flagsType == TypeIds_Undefined || flagsType == TypeIds_Null)
                    {
                        JavascriptError::ThrowTypeError(scriptContext, JSERR_NeedObject, varName);
                    }
                    else
                    {
                        JavascriptString* flagsString = JavascriptConversion::ToString(flags, scriptContext);
                        const char16* flagsBuf = flagsString->GetString();
                        const CharCount flagsLength = flagsString->GetLength();
                        for (CharCount i = 0; i < flagsLength; i++)
                        {
                            if (flagsBuf[i] == _u('g'))
                            {
                                hasGlobal = true;
                                break;
                            }
                        }
                    }
                }
                if (!hasGlobal)
                {
                    JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_Invalid, varName);
                }
            }

            if (scriptContext->GetConfig()->IsES6RegExSymbolsEnabled())
            {
                // Non-objects skip @@replace. IsRegExpLike already returned
                // false for them, so this does not skip a flags check.
                if (JavascriptOperators::IsObject(searchValue))
                {
                    Var symbolFn = GetRegExSymbolFunction(searchValue, PropertyIds::_symbolReplace, scriptContext);
                    if (!JavascriptOperators::IsUndefinedOrNull(symbolFn))
                    {
                        if (!JavascriptConversion::IsCallable(symbolFn))
                        {
                            JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_Invalid, varName);
                        }
                        RecyclableObject* fnObj = UnsafeVarTo<RecyclableObject>(symbolFn);
                        ThreadContext* threadContext = scriptContext->GetThreadContext();
                        Var replaceArg = (args.Info.Count >= 3) ? args[2] : scriptContext->GetLibrary()->GetUndefined();
                        return threadContext->ExecuteImplicitCall(fnObj, ImplicitCall_Accessor, [=]() -> Js::Var
                        {
                            return CALL_FUNCTION(
                                threadContext,
                                fnObj,
                                CallInfo(CallFlags_Value, 3),
                                searchValue,
                                args[0],
                                replaceArg);
                        });
                    }
                }
            }
            else if (isRegExp && VarIs<JavascriptRegExp>(searchValue))
            {
                JavascriptString* input = JavascriptConversion::ToString(args[0], scriptContext);
                RecyclableObject* replacefn = nullptr;
                JavascriptString* replace = nullptr;
                ReplaceValueHelper(scriptContext, replaceValue, &replacefn, &replace);
                JavascriptRegExp* regEx = VarTo<JavascriptRegExp>(searchValue);
                if (replacefn != nullptr)
                {
                    return RegexHelper::RegexReplaceFunction(scriptContext, regEx, input, replacefn);
                }
                return RegexHelper::RegexReplace(
                    scriptContext, regEx, input, replace, RegexHelper::IsResultNotUsed(callInfo.Flags));
            }
        }

        JavascriptString* input = nullptr;
        GetThisStringArgument(args, scriptContext, varName, &input);
        JavascriptString* search = JavascriptConversion::ToString(searchValue, scriptContext);
        return DoStringReplaceAll(input, search, replaceValue, scriptContext);
    }

    // String.prototype.isWellFormed (ES2025 sec-string.prototype.iswellformed).
    // IsStringWellFormedUnicode: a string is well formed when every leading or
    // trailing surrogate code unit is paired with its counterpart. No user code
    // runs after the receiver coercion.
    Var JavascriptString::EntryIsWellFormed(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        JS_REENTRANCY_LOCK(jsReentLock, scriptContext->GetThreadContext());

        Assert(!(callInfo.Flags & CallFlags_New));

        // 1. Let O be ? RequireObjectCoercible(this value).
        // 2. Let S be ? ToString(O).
        JavascriptString* pThis = nullptr;
        JS_REENTRANT(jsReentLock, GetThisStringArgument(args, scriptContext, _u("String.prototype.isWellFormed"), &pThis));

        // 3. Return IsStringWellFormedUnicode(S).
        const char16* str = pThis->GetString();
        charcount_t len = pThis->GetLength();
        for (charcount_t i = 0; i < len; i++)
        {
            if (str[i] < 0xD800u || str[i] >= 0xE000u)
            {
                continue;
            }
            if (str[i] < 0xDC00u)
            {
                // Leading surrogate: well formed only when followed by a trailing one.
                if (i + 1 < len && str[i + 1] >= 0xDC00u && str[i + 1] < 0xE000u)
                {
                    i++;
                    continue;
                }
                return scriptContext->GetLibrary()->GetFalse();
            }
            // A trailing surrogate not preceded by a leading one is lone.
            if (i == 0 || str[i - 1] < 0xD800u || str[i - 1] >= 0xDC00u)
            {
                return scriptContext->GetLibrary()->GetFalse();
            }
        }
        return scriptContext->GetLibrary()->GetTrue();
    }

    // String.prototype.toWellFormed (ES2025 sec-string.prototype.towellformed).
    // Each lone surrogate code unit is replaced with U+FFFD; paired surrogates
    // and all other code units pass through untouched. The receiver itself is
    // returned when it is already well formed.
    Var JavascriptString::EntryToWellFormed(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        JS_REENTRANCY_LOCK(jsReentLock, scriptContext->GetThreadContext());

        Assert(!(callInfo.Flags & CallFlags_New));

        // 1. Let O be ? RequireObjectCoercible(this value).
        // 2. Let S be ? ToString(O).
        JavascriptString* pThis = nullptr;
        JS_REENTRANT(jsReentLock, GetThisStringArgument(args, scriptContext, _u("String.prototype.toWellFormed"), &pThis));

        // 3-11. Walk the code units; the first lone surrogate forces a copy, the
        // rest of the copy replaces each remaining lone surrogate with U+FFFD.
        const char16* str = pThis->GetString();
        charcount_t len = pThis->GetLength();
        charcount_t i = 0;
        for (; i < len; i++)
        {
            bool isLoneSurrogate =
                (str[i] >= 0xD800u && str[i] < 0xDC00u &&
                    !(i + 1 < len && str[i + 1] >= 0xDC00u && str[i + 1] < 0xE000u)) ||
                (str[i] >= 0xDC00u && str[i] < 0xE000u &&
                    !(i > 0 && str[i - 1] >= 0xD800u && str[i - 1] < 0xDC00u));
            if (isLoneSurrogate)
            {
                break;
            }
            if (str[i] >= 0xD800u && str[i] < 0xDC00u)
            {
                i++; // skip the paired trailing surrogate
            }
        }
        if (i >= len)
        {
            return pThis;
        }

        BufferStringBuilder builder(len, scriptContext);
        char16* out = builder.DangerousGetWritableBuffer();
        for (charcount_t j = 0; j < i; j++)
        {
            out[j] = str[j];
        }
        for (; i < len; i++)
        {
            if (str[i] >= 0xD800u && str[i] < 0xDC00u)
            {
                // Leading surrogate: copy it only when paired, U+FFFD when lone.
                if (i + 1 < len && str[i + 1] >= 0xDC00u && str[i + 1] < 0xE000u)
                {
                    out[i] = str[i];
                    i++;
                    out[i] = str[i];
                }
                else
                {
                    out[i] = 0xFFFD;
                }
            }
            else if (str[i] >= 0xDC00u && str[i] < 0xE000u)
            {
                // Trailing surrogate: lone here (any pairing was consumed above).
                out[i] = 0xFFFD;
            }
            else
            {
                out[i] = str[i];
            }
        }
        return builder.ToString();
    }

    Var JavascriptString::StringReplaceLiteral(JavascriptString* match, JavascriptString* input, JavascriptString* replace, ScriptContext* scriptContext)
    {
        const CharCount inputLength = input->GetLength();
        const CharCount matchLength = match->GetLength();
        if (matchLength > inputLength)
        {
            return input;
        }

        Var result = input;
        ENTER_PINNED_SCOPE(JavascriptString, pinnedInput);
        ENTER_PINNED_SCOPE(JavascriptString, pinnedMatch);
        ENTER_PINNED_SCOPE(JavascriptString, pinnedReplace);
        pinnedInput = input;
        pinnedMatch = match;
        pinnedReplace = replace;

        CharCount matchedIndex = 0;
        if (matchLength > 0)
        {
            const char16* inputBuf = pinnedInput->GetString();
            const char16* matchBuf = pinnedMatch->GetString();
            matchedIndex = (matchLength == 1)
                ? FindChar16Forward(inputBuf, inputLength, matchBuf[0], 0)
                : FindSubstr16Forward(inputBuf, inputLength, matchBuf, matchLength, 0);
        }

        if (matchedIndex != k_InvalidCharCount)
        {
            const CharCount replaceLength = pinnedReplace->GetLength();
            const char16* replaceStr = pinnedReplace->GetString();
            const bool hasEscapes = (replaceLength > 0) &&
                (FindChar16Forward(replaceStr, replaceLength, _u('$'), 0) != k_InvalidCharCount);

            if (!hasEscapes)
            {
                const uint64 newLength64 = static_cast<uint64>(inputLength - matchLength) + static_cast<uint64>(replaceLength);
                if (newLength64 > JavascriptString::MaxCharLength || (newLength64 + 1) >= (1u << 30))
                {
                    JavascriptError::ThrowRangeError(scriptContext, JSERR_OutOfBoundString);
                }
                const CharCount prefixLength = matchedIndex;
                const CharCount postfixLength = inputLength - prefixLength - matchLength;
                const CharCount newLength = static_cast<CharCount>(newLength64);
                BufferStringBuilder bufferString(newLength, scriptContext);
                const char16* inputStr = pinnedInput->GetString();
                replaceStr = pinnedReplace->GetString();
                bufferString.SetContent(
                    inputStr, prefixLength,
                    replaceStr, replaceLength,
                    inputStr + prefixLength + matchLength, postfixLength);
                result = bufferString.ToString();
            }
            else
            {
                result = RegexHelper::StringReplace(pinnedMatch, pinnedInput, pinnedReplace);
            }
        }

        LEAVE_PINNED_SCOPE();
        LEAVE_PINNED_SCOPE();
        LEAVE_PINNED_SCOPE();
        return result;
    }

    Var JavascriptString::DoStringReplaceAll(JavascriptString* input, JavascriptString* search, Var replaceValue, ScriptContext* scriptContext)
    {
        const CharCount inputLength = input->GetLength();
        const CharCount searchLength = search->GetLength();

        struct ReplaceAllTemp
        {
            ScriptContext* scriptContext;
            TempArenaAllocatorObject* temp;
            ArenaAllocator* alloc;
            ReplaceAllTemp(ScriptContext* sc)
                : scriptContext(sc)
                , temp(nullptr)
                , alloc(nullptr)
            {
            }
            void Ensure()
            {
                if (temp == nullptr)
                {
                    temp = scriptContext->GetTemporaryAllocator(_u("replaceAll"));
                    alloc = temp->GetAllocator();
                }
            }
            ~ReplaceAllTemp()
            {
                if (temp != nullptr)
                {
                    scriptContext->ReleaseTemporaryAllocator(temp);
                }
            }
            ReplaceAllTemp(const ReplaceAllTemp&) = delete;
            ReplaceAllTemp& operator=(const ReplaceAllTemp&) = delete;
        };

        JavascriptString* result = input;
        ENTER_PINNED_SCOPE(JavascriptString, pinnedInput);
        ENTER_PINNED_SCOPE(JavascriptString, pinnedSearch);
        ENTER_PINNED_SCOPE(JavascriptString, pinnedReplace);
        pinnedInput = input;
        pinnedSearch = search;
        pinnedReplace = nullptr;

        ReplaceAllTemp tempAlloc(scriptContext);
        static const CharCount StackCap = 64;
        CharCount stackPositions[StackCap];
        CharCount* positions = stackPositions;
        CharCount capacity = StackCap;
        CharCount matchCount = 0;

        if (searchLength == 0)
        {
            matchCount = inputLength + 1;
        }
        else if (searchLength <= inputLength)
        {
            const char16* inputBuf = pinnedInput->GetString();
            const char16* searchBuf = pinnedSearch->GetString();
            CharCount start = 0;
            for (;;)
            {
                const CharCount found = (searchLength == 1)
                    ? FindChar16Forward(inputBuf, inputLength, searchBuf[0], start)
                    : FindSubstr16Forward(inputBuf, inputLength, searchBuf, searchLength, start);
                if (found == k_InvalidCharCount)
                {
                    break;
                }
                if (matchCount == capacity)
                {
                    tempAlloc.Ensure();
                    const CharCount newCap = capacity * 2;
                    CharCount* grown = AnewArray(tempAlloc.alloc, CharCount, newCap);
                    memcpy(grown, positions, static_cast<size_t>(matchCount) * sizeof(CharCount));
                    positions = grown;
                    capacity = newCap;
                }
                positions[matchCount++] = found;
                start = found + searchLength;
            }
        }

        // Spec ToString(replaceValue) happens before any replacer call, and only
        // when replaceValue is not callable. ReplaceValueHelper does that.
        // Zero matches still convert a non-callable replacement; a callable is not invoked.
        RecyclableObject* replacefn = nullptr;
        JavascriptString* replace = nullptr;
        ReplaceValueHelper(scriptContext, replaceValue, &replacefn, &replace);
        pinnedReplace = replace;

        if (matchCount != 0)
        {
            bool handledFast = false;
            if (replacefn == nullptr)
            {
                const CharCount replaceLength = pinnedReplace->GetLength();
                const char16* replaceSrc = pinnedReplace->GetString();
                const bool hasEscapes = (replaceLength > 0) &&
                    (FindChar16Forward(replaceSrc, replaceLength, _u('$'), 0) != k_InvalidCharCount);
                if (!hasEscapes)
                {
                    const uint64 totalLen64 =
                        static_cast<uint64>(inputLength) -
                        static_cast<uint64>(matchCount) * static_cast<uint64>(searchLength) +
                        static_cast<uint64>(matchCount) * static_cast<uint64>(replaceLength);
                    if (totalLen64 > JavascriptString::MaxCharLength || (totalLen64 + 1) >= (1u << 30))
                    {
                        JavascriptError::ThrowRangeError(scriptContext, JSERR_OutOfBoundString);
                    }

                    const CharCount totalLen = static_cast<CharCount>(totalLen64);
                    BufferStringBuilder builder(totalLen, scriptContext);
                    char16* dst = builder.DangerousGetWritableBuffer();
                    const char16* inputBuf = pinnedInput->GetString();
                    replaceSrc = pinnedReplace->GetString();

                    if (searchLength == 0)
                    {
                        for (CharCount i = 0; i < inputLength; i++)
                        {
                            if (replaceLength != 0)
                            {
                                memcpy(dst, replaceSrc, static_cast<size_t>(replaceLength) * sizeof(char16));
                                dst += replaceLength;
                            }
                            *dst++ = inputBuf[i];
                        }
                        if (replaceLength != 0)
                        {
                            memcpy(dst, replaceSrc, static_cast<size_t>(replaceLength) * sizeof(char16));
                            dst += replaceLength;
                        }
                    }
                    else
                    {
                        CharCount endOfLastMatch = 0;
                        for (CharCount n = 0; n < matchCount; n++)
                        {
                            const CharCount pos = positions[n];
                            if (pos > endOfLastMatch)
                            {
                                const CharCount sliceLen = pos - endOfLastMatch;
                                memcpy(dst, inputBuf + endOfLastMatch, static_cast<size_t>(sliceLen) * sizeof(char16));
                                dst += sliceLen;
                            }
                            if (replaceLength != 0)
                            {
                                memcpy(dst, replaceSrc, static_cast<size_t>(replaceLength) * sizeof(char16));
                                dst += replaceLength;
                            }
                            endOfLastMatch = pos + searchLength;
                        }
                        if (endOfLastMatch < inputLength)
                        {
                            const CharCount tailLen = inputLength - endOfLastMatch;
                            memcpy(dst, inputBuf + endOfLastMatch, static_cast<size_t>(tailLen) * sizeof(char16));
                            dst += tailLen;
                        }
                    }
                    Assert(static_cast<CharCount>(dst - builder.DangerousGetWritableBuffer()) == totalLen);
                    result = builder.ToString();
                    handledFast = true;
                }
            }

            if (!handledFast)
            {
                if (searchLength == 0)
                {
                    tempAlloc.Ensure();
                    positions = AnewArray(tempAlloc.alloc, CharCount, matchCount);
                    for (CharCount i = 0; i < matchCount; i++)
                    {
                        positions[i] = i;
                    }
                }

                // Stable copy of the replacement text. Append can flatten the
                // JavascriptString, so the $ scan must not hold its GetString() pointer.
                const CharCount replaceLength = (replacefn == nullptr) ? pinnedReplace->GetLength() : 0;
                char16* replaceBuf = nullptr;
                if (replacefn == nullptr && replaceLength != 0)
                {
                    tempAlloc.Ensure();
                    replaceBuf = AnewArray(tempAlloc.alloc, char16, replaceLength);
                    const char16* src = pinnedReplace->GetString();
                    memcpy(replaceBuf, src, static_cast<size_t>(replaceLength) * sizeof(char16));
                }

                CompoundString::Builder<64 * sizeof(void *) / sizeof(char16)> builder(scriptContext);
                CharCount endOfLastMatch = 0;

                for (CharCount n = 0; n < matchCount; n++)
                {
                    const CharCount position = positions[n];
                    JavascriptString* functionalReplacement = nullptr;

                    if (replacefn != nullptr)
                    {
                        ThreadContext* threadContext = scriptContext->GetThreadContext();
                        JavascriptString* curSearch = pinnedSearch;
                        JavascriptString* curInput = pinnedInput;
                        Var replaceVar = threadContext->ExecuteImplicitCall(replacefn, ImplicitCall_Accessor,
                            [threadContext, replacefn, scriptContext, curSearch, position, curInput]() -> Js::Var
                            {
                                Var pThis = scriptContext->GetLibrary()->GetUndefined();
                                return CALL_FUNCTION(
                                    threadContext,
                                    replacefn,
                                    CallInfo(4),
                                    pThis,
                                    curSearch,
                                    JavascriptNumber::ToVar((int)position, scriptContext),
                                    curInput);
                            });
                        functionalReplacement = JavascriptConversion::ToString(replaceVar, scriptContext);
                    }

                    if (position > endOfLastMatch)
                    {
                        builder.Append(pinnedInput, endOfLastMatch, position - endOfLastMatch);
                    }

                    if (replacefn != nullptr)
                    {
                        if (functionalReplacement->GetLength() != 0)
                        {
                            builder.Append(functionalReplacement);
                        }
                    }
                    else if (replaceLength != 0)
                    {
                        // Same empty-capture GetSubstitution as RegexHelper::StringReplace,
                        // per match. $$ -> $, $& -> matched text, $` -> prefix, $' -> suffix.
                        // $1, $<name>, and any other $ escape stay literal, including the $.
                        // The default arm must ++j so the character after $ is not parsed again.
                        CharCount i = 0;
                        CharCount j = 0;
                        for (; j < replaceLength; ++j)
                        {
                            if (replaceBuf[j] == _u('$') && j + 1 < replaceLength)
                            {
                                switch (replaceBuf[j + 1])
                                {
                                case _u('$'):
                                    ++j;
                                    builder.Append(pinnedReplace, i, j - i);
                                    i = j + 1;
                                    break;

                                case _u('&'):
                                    builder.Append(pinnedReplace, i, j - i);
                                    builder.Append(searchLength == 0
                                        ? scriptContext->GetLibrary()->GetEmptyString()
                                        : VarTo<JavascriptString>(JavascriptString::SubstringCore(
                                            pinnedInput, (int)position, (int)searchLength, scriptContext)));
                                    ++j;
                                    i = j + 1;
                                    break;

                                case _u('`'):
                                    builder.Append(pinnedReplace, i, j - i);
                                    if (position != 0)
                                    {
                                        builder.Append(pinnedInput, 0, position);
                                    }
                                    ++j;
                                    i = j + 1;
                                    break;

                                case _u('\''):
                                    builder.Append(pinnedReplace, i, j - i);
                                    if (position + searchLength < inputLength)
                                    {
                                        builder.Append(pinnedInput, position + searchLength, inputLength - position - searchLength);
                                    }
                                    ++j;
                                    i = j + 1;
                                    break;

                                default:
                                    ++j;
                                    break;
                                }
                            }
                        }
                        if (i < replaceLength)
                        {
                            builder.Append(pinnedReplace, i, replaceLength - i);
                        }
                    }

                    endOfLastMatch = position + searchLength;
                }

                if (endOfLastMatch < inputLength)
                {
                    builder.Append(pinnedInput, endOfLastMatch, inputLength - endOfLastMatch);
                }

                result = builder.ToString();
            }
        }

        LEAVE_PINNED_SCOPE();
        LEAVE_PINNED_SCOPE();
        LEAVE_PINNED_SCOPE();
        return result;
    }

    void JavascriptString::SearchValueHelper(ScriptContext* scriptContext, Var aValue, JavascriptRegExp ** ppSearchRegEx, JavascriptString ** ppSearchString)
    {
        *ppSearchRegEx = nullptr;
        *ppSearchString = nullptr;

        // When the config is enabled, the operation is handled by a Symbol function (e.g. Symbol.replace).
        if (!scriptContext->GetConfig()->IsES6RegExSymbolsEnabled()
            && VarIs<JavascriptRegExp>(aValue))
        {
            *ppSearchRegEx = VarTo<JavascriptRegExp>(aValue);
        }
        else if (VarIs<JavascriptString>(aValue))
        {
            *ppSearchString = VarTo<JavascriptString>(aValue);
        }
        else
        {
            *ppSearchString = JavascriptConversion::ToString(aValue, scriptContext);
        }
    }

    void JavascriptString::ReplaceValueHelper(ScriptContext* scriptContext, Var aValue, RecyclableObject ** ppReplaceFn, JavascriptString ** ppReplaceString)
    {
        *ppReplaceFn = nullptr;
        *ppReplaceString = nullptr;

        if (JavascriptConversion::IsCallable(aValue))
        {
            *ppReplaceFn = VarTo<RecyclableObject>(aValue);
        }
        else if (VarIs<JavascriptString>(aValue))
        {
            *ppReplaceString = VarTo<JavascriptString>(aValue);
        }
        else
        {
            *ppReplaceString = JavascriptConversion::ToString(aValue, scriptContext);
        }
    }

    Var JavascriptString::EntrySearch(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));

        PCWSTR const varName = _u("String.prototype.search");

        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, varName);

        auto fallback = [&](JavascriptString* stringObj)
        {
            Var regExp = (args.Info.Count > 1) ? args[1] : scriptContext->GetLibrary()->GetUndefined();

            if (!scriptContext->GetConfig()->IsES6RegExSymbolsEnabled())
            {
                JavascriptRegExp * regExObj = JavascriptRegExp::CreateRegEx(regExp, nullptr, scriptContext);
                return RegexHelper::RegexSearch(scriptContext, regExObj, stringObj);
            }
            else
            {
                JavascriptRegExp * regExObj = JavascriptRegExp::CreateRegExNoCoerce(regExp, nullptr, scriptContext);
                Var symbolFn = GetRegExSymbolFunction(regExObj, PropertyIds::_symbolSearch, scriptContext);
                // RegExpCreate path: the method is invoked with the string S, not with the raw receiver.
                return CallRegExSymbolFunctionCore(symbolFn, regExObj, stringObj, false, nullptr, varName, scriptContext);
            }
        };
        return DelegateToRegExSymbolFunction<1>(args, PropertyIds::_symbolSearch, fallback, varName, scriptContext);
    }

    template<int argCount, typename FallbackFn>
    Var JavascriptString::DelegateToRegExSymbolFunction(ArgumentReader &args, PropertyId symbolPropertyId, FallbackFn fallback, PCWSTR varName, ScriptContext* scriptContext)
    {
        if (scriptContext->GetConfig()->IsES6RegExSymbolsEnabled())
        {
            if (args.Info.Count == 0 || !JavascriptConversion::CheckObjectCoercible(args[0], scriptContext))
            {
                JavascriptError::ThrowTypeError(scriptContext, JSERR_This_NullOrUndefined, varName);
            }

            if (args.Info.Count >= 2 && !JavascriptOperators::IsUndefinedOrNull(args[1]))
            {
                Var regExp = args[1];
                // 2025 spec: GetMethod(regexp, @@xxx) runs only when regexp is
                // an Object. A primitive never consults String.prototype's or
                // the other primitive prototypes' Symbol.* property, so a
                // logged getter there must not fire. Primitives fall through
                // to the string path below, same as replaceAll.
                if (JavascriptOperators::IsObject(regExp))
                {
                    FunctionInfo* expectedBuiltinInfo = nullptr;
                    switch (symbolPropertyId)
                    {
                    case PropertyIds::_symbolMatch:
                        expectedBuiltinInfo = &JavascriptRegExp::EntryInfo::SymbolMatch;
                        break;
                    case PropertyIds::_symbolReplace:
                        expectedBuiltinInfo = &JavascriptRegExp::EntryInfo::SymbolReplace;
                        break;
                    case PropertyIds::_symbolSplit:
                        expectedBuiltinInfo = &JavascriptRegExp::EntryInfo::SymbolSplit;
                        break;
                    case PropertyIds::_symbolSearch:
                        expectedBuiltinInfo = &JavascriptRegExp::EntryInfo::SymbolSearch;
                        break;
                    default:
                        Assert(false);
                        break;
                    }

                    // Box stack-allocated RegExp literals before entering user getters/methods
                    // unless both the instance and built-in RegExp.prototype[Symbol.*] are intact.
                    if (VarIs<JavascriptRegExp>(regExp)
                        && (!JavascriptRegExp::HasOriginalRegExType(VarTo<RecyclableObject>(regExp))
                            || !JavascriptRegExp::HasOriginalPrototypeMethod(scriptContext, symbolPropertyId, expectedBuiltinInfo)))
                    {
                        regExp = JavascriptRegExp::BoxIfStackInstance(regExp);
                    }

                    Var symbolFn = GetRegExSymbolFunction(regExp, symbolPropertyId, scriptContext);
                    if (!JavascriptOperators::IsUndefinedOrNull(symbolFn))
                    {
                        if (!VarIs<JavascriptFunction>(symbolFn)
                            || UnsafeVarTo<JavascriptFunction>(symbolFn)->GetFunctionInfo() != expectedBuiltinInfo)
                        {
                            regExp = JavascriptRegExp::BoxIfStackInstance(regExp);
                        }
                        return CallRegExSymbolFunction<argCount>(symbolFn, regExp, args, varName, scriptContext);
                    }
                    regExp = JavascriptRegExp::BoxIfStackInstance(regExp);
                }
            }
        }

        JavascriptString * pThis = nullptr;
        GetThisStringArgument(args, scriptContext, varName, &pThis);
        return fallback(pThis);
    }

    Var JavascriptString::GetRegExSymbolFunction(Var regExp, PropertyId propertyId, ScriptContext* scriptContext)
    {
        return JavascriptOperators::GetPropertyNoCache(
            JavascriptOperators::ToObject(regExp, scriptContext),
            propertyId,
            scriptContext);
    }

    Var JavascriptString::CallRegExSymbolFunctionCore(Var fn, Var regExp, Var arg1, bool hasArg2, Var arg2, PCWSTR const varName, ScriptContext* scriptContext)
    {
        if (!JavascriptConversion::IsCallable(fn))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_Invalid, varName);
        }

        RecyclableObject* fnObj = UnsafeVarTo<RecyclableObject>(fn);
        ThreadContext* threadContext = scriptContext->GetThreadContext();
        return threadContext->ExecuteImplicitCall(fnObj, ImplicitCall_Accessor, [=]() -> Js::Var
        {
            if (hasArg2)
            {
                return CALL_FUNCTION(threadContext, fnObj, CallInfo(CallFlags_Value, 3), regExp, arg1, arg2);
            }
            return CALL_FUNCTION(threadContext, fnObj, CallInfo(CallFlags_Value, 2), regExp, arg1);
        });
    }

    Var JavascriptString::MatchSymbolFallback(ScriptContext* scriptContext, JavascriptString* input, JavascriptRegExp* regExp)
    {
        PCWSTR const varName = _u("String.prototype.match");
        Var regExpVar = JavascriptRegExp::BoxIfStackInstance(static_cast<RecyclableObject*>(regExp));
        Var symbolFn = GetRegExSymbolFunction(regExpVar, PropertyIds::_symbolMatch, scriptContext);
        if (!JavascriptOperators::IsUndefinedOrNull(symbolFn))
        {
            return CallRegExSymbolFunctionCore(symbolFn, regExpVar, input, false, nullptr, varName, scriptContext);
        }

        JavascriptRegExp* regExObj = JavascriptRegExp::CreateRegExNoCoerce(regExpVar, nullptr, scriptContext);
        Var fallbackFn = GetRegExSymbolFunction(regExObj, PropertyIds::_symbolMatch, scriptContext);
        return CallRegExSymbolFunctionCore(fallbackFn, regExObj, input, false, nullptr, varName, scriptContext);
    }

    Var JavascriptString::ReplaceSymbolFallback(ScriptContext* scriptContext, JavascriptString* input, JavascriptRegExp* regExp, JavascriptString* replace, bool noResult)
    {
        PCWSTR const varName = _u("String.prototype.replace");
        Var regExpVar = JavascriptRegExp::BoxIfStackInstance(static_cast<RecyclableObject*>(regExp));
        Var symbolFn = GetRegExSymbolFunction(regExpVar, PropertyIds::_symbolReplace, scriptContext);
        if (!JavascriptOperators::IsUndefinedOrNull(symbolFn))
        {
            return CallRegExSymbolFunctionCore(symbolFn, regExpVar, input, true, replace, varName, scriptContext);
        }

        JavascriptString* searchStr = JavascriptConversion::ToString(regExpVar, scriptContext);
        if (noResult)
        {
            return scriptContext->GetLibrary()->GetEmptyString();
        }
        return StringReplaceLiteral(searchStr, input, replace, scriptContext);
    }

    Var JavascriptString::SplitSymbolFallback(ScriptContext* scriptContext, JavascriptString* input, JavascriptRegExp* regExp, CharCount limit, bool noResult)
    {
        PCWSTR const varName = _u("String.prototype.split");
        Var regExpVar = JavascriptRegExp::BoxIfStackInstance(static_cast<RecyclableObject*>(regExp));
        Var symbolFn = GetRegExSymbolFunction(regExpVar, PropertyIds::_symbolSplit, scriptContext);
        if (!JavascriptOperators::IsUndefinedOrNull(symbolFn))
        {
            // The two-operand JIT helper encodes a missing limit as UINT_MAX.
            // @@split still observes two arguments, just like CallRegExFunction<2>.
            Var limitVar = limit == UINT_MAX ? scriptContext->GetLibrary()->GetUndefined() : JavascriptNumber::ToVar(limit, scriptContext);
            return CallRegExSymbolFunctionCore(symbolFn, regExpVar, input, true, limitVar, varName, scriptContext);
        }

        JavascriptString* separator = JavascriptConversion::ToString(regExpVar, scriptContext);
        if (noResult)
        {
            return scriptContext->GetLibrary()->GetNull();
        }
        if (limit == 0)
        {
            return scriptContext->GetLibrary()->CreateArray(0);
        }
        return StringSplitLiteral(separator, input, limit, scriptContext);
    }

    template<int argCount>
    Var JavascriptString::CallRegExSymbolFunction(Var fn, Var regExp, Arguments& args, PCWSTR const varName, ScriptContext* scriptContext)
    {
        if (!JavascriptConversion::IsCallable(fn))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_Invalid, varName);
        }

        RecyclableObject* fnObj = UnsafeVarTo<RecyclableObject>(fn);
        return CallRegExFunction<argCount>(fnObj, regExp, args, scriptContext);
    }

    template<>
    Var JavascriptString::CallRegExFunction<1>(RecyclableObject* fnObj, Var regExp, Arguments& args, ScriptContext *scriptContext)
    {
        // args[0]: String
        return CallRegExSymbolFunctionCore(fnObj, regExp, args[0], false, nullptr, _u(""), scriptContext);
    }

    template<>
    Var JavascriptString::CallRegExFunction<2>(RecyclableObject* fnObj, Var regExp, Arguments& args, ScriptContext * scriptContext)
    {
        // args[0]: String
        // args[1]: RegExp (ignored since we need to create one when the argument is "undefined")
        // args[2]: Var

        // The specification passes both arguments (O, replaceValue) or (O, limit):
        // an absent second argument is passed as undefined, not omitted.
        Var arg2 = args.Info.Count >= 3 ? args[2] : scriptContext->GetLibrary()->GetUndefined();
        return CallRegExSymbolFunctionCore(fnObj, regExp, args[0], true, arg2, _u(""), scriptContext);
    }

    static inline int ConvertSliceArgToIndex(Var arg, int defaultVal, ScriptContext* scriptContext)
    {
        if (TaggedInt::Is(arg))
        {
            return TaggedInt::ToInt32(arg);
        }
        if (JavascriptOperators::IsUndefinedObject(arg))
        {
            return defaultVal;
        }
        return static_cast<int>(NumberUtilities::LwFromDblNearest(JavascriptConversion::ToInteger(arg, scriptContext)));
    }

    Var JavascriptString::EntrySlice(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));

        JavascriptString * pThis = nullptr;
        if (args.Info.Count > 0 && VarIs<JavascriptString>(args[0]))
        {
            pThis = UnsafeVarTo<JavascriptString>(args[0]);
        }
        else
        {
            GetThisStringArgument(args, scriptContext, _u("String.prototype.slice"), &pThis);
        }

        const int len = pThis->GetLength();

        if (args.Info.Count >= 3 && TaggedInt::Is(args[1]) && TaggedInt::Is(args[2]))
        {
            const int idxStart = TaggedInt::ToInt32(args[1]);
            const int idxEnd = TaggedInt::ToInt32(args[2]);
            if (static_cast<uint32>(idxStart) <= static_cast<uint32>(idxEnd) && static_cast<uint32>(idxEnd) <= static_cast<uint32>(len))
            {
                if (idxStart == 0 && idxEnd == len)
                {
                    return pThis;
                }
#ifdef ENABLE_SPECTRE_RUNTIME_MITIGATIONS
                pThis = (JavascriptString*)BreakSpeculation(pThis);
#endif
                return SubString::New(pThis, idxStart, idxEnd - idxStart, scriptContext);
            }
        }
        else if (args.Info.Count == 2 && TaggedInt::Is(args[1]))
        {
            const int idxStart = TaggedInt::ToInt32(args[1]);
            if (static_cast<uint32>(idxStart) <= static_cast<uint32>(len))
            {
                if (idxStart == 0)
                {
                    return pThis;
                }
#ifdef ENABLE_SPECTRE_RUNTIME_MITIGATIONS
                pThis = (JavascriptString*)BreakSpeculation(pThis);
#endif
                return SubString::New(pThis, idxStart, len - idxStart, scriptContext);
            }
        }

        int idxStart = 0;
        int idxEnd = len;

        if (args.Info.Count > 1)
        {
            idxStart = ConvertSliceArgToIndex(args[1], 0, scriptContext);
            if (args.Info.Count > 2)
            {
                idxEnd = ConvertSliceArgToIndex(args[2], len, scriptContext);
            }
        }

        if (idxStart < 0)
        {
            idxStart = max(len + idxStart, 0);
        }
        else if (idxStart > len)
        {
            idxStart = len;
        }

        if (idxEnd < 0)
        {
            idxEnd = max(len + idxEnd, 0);
        }
        else if (idxEnd > len)
        {
            idxEnd = len;
        }

        if (idxEnd < idxStart)
        {
            idxEnd = idxStart;
        }

        if (idxStart == 0 && idxEnd == len)
        {
            return pThis;
        }

#ifdef ENABLE_SPECTRE_RUNTIME_MITIGATIONS
        pThis = (JavascriptString*)BreakSpeculation(pThis);
#endif

        return SubstringCore(pThis, idxStart, idxEnd - idxStart, scriptContext);
    }

    Var JavascriptString::EntrySplit(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));

        PCWSTR const varName = _u("String.prototype.split");

        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, varName);

        auto fallback = [&](JavascriptString* stringObj)
        {
            return DoStringSplit(args, callInfo, stringObj, scriptContext);
        };
        return DelegateToRegExSymbolFunction<2>(args, PropertyIds::_symbolSplit, fallback, varName, scriptContext);
    }

    Var JavascriptString::DoStringSplit(Arguments& args, CallInfo& callInfo, JavascriptString* input, ScriptContext* scriptContext)
    {
        if (args.Info.Count == 1)
        {
            JavascriptArray* ary = scriptContext->GetLibrary()->CreateArray(1);
            ary->DirectSetItemAt(0, input);
            return ary;
        }
        else
        {
            uint32 limit;
            if (args.Info.Count < 3 || JavascriptOperators::IsUndefinedObject(args[2]))
            {
                limit = UINT_MAX;
            }
            else
            {
                limit = JavascriptConversion::ToUInt32(args[2], scriptContext);
            }

            // When the config is enabled, the operation is handled by RegExp.prototype[@@split].
            if (!scriptContext->GetConfig()->IsES6RegExSymbolsEnabled()
                && VarIs<JavascriptRegExp>(args[1]))
            {
                return RegexHelper::RegexSplit(scriptContext, UnsafeVarTo<JavascriptRegExp>(args[1]), input, limit,
                    RegexHelper::IsResultNotUsed(callInfo.Flags));
            }
            else
            {
                Var sepArg = JavascriptRegExp::BoxIfStackInstance(args[1]);
                JavascriptString* separator = JavascriptConversion::ToString(sepArg, scriptContext);

                if (callInfo.Flags & CallFlags_NotUsed)
                {
                    return scriptContext->GetLibrary()->GetNull();
                }

                if (!limit)
                {
                    JavascriptArray* ary = scriptContext->GetLibrary()->CreateArray(0);
                    return ary;
                }

                if (JavascriptOperators::GetTypeId(args[1]) == TypeIds_Undefined)
                {
                    JavascriptArray* ary = scriptContext->GetLibrary()->CreateArray(1);
                    ary->DirectSetItemAt(0, input);
                    return ary;
                }

                return StringSplitLiteral(separator, input, limit, scriptContext);
            }
        }
    }

    Var JavascriptString::StringSplitLiteral(JavascriptString* separator, JavascriptString* input, CharCount limit, ScriptContext* scriptContext)
    {
        Assert(limit > 0);
        JavascriptLibrary* const library = scriptContext->GetLibrary();
        const CharCount inputLen = input->GetLength();
        const CharCount sepLen = separator->GetLength();

        if (sepLen == 0)
        {
            const CharCount count = min(inputLen, limit);
            JavascriptArray* ary = library->CreateArray(count);
            if (count > 0)
            {
                ENTER_PINNED_SCOPE(JavascriptString, pinnedInput);
                pinnedInput = input;
                const char16* inputBuf = pinnedInput->GetString();
                CharStringCache& charCache = library->GetCharStringCache();
                for (CharCount i = 0; i < count; i++)
                {
                    ary->DirectSetItemAt(i, charCache.GetStringForChar(inputBuf[i]));
                }
                LEAVE_PINNED_SCOPE();
            }
            return ary;
        }

        if (sepLen > inputLen)
        {
            JavascriptArray* ary = library->CreateArray(1);
            ary->DirectSetItemAt(0, static_cast<Var>(input));
            return ary;
        }

        JavascriptArray* ary = nullptr;
        ENTER_PINNED_SCOPE(JavascriptString, pinnedInput);
        ENTER_PINNED_SCOPE(JavascriptString, pinnedSep);
        pinnedInput = input;
        pinnedSep = separator;

        const char16* const inputBuf = pinnedInput->GetString();
        const char16* const sepBuf = pinnedSep->GetString();
        const void* const inputOwner = SubString::ResolveOriginalStringReference(pinnedInput, inputBuf);
        const CharCount firstMatch = (sepLen == 1)
            ? FindChar16Forward(inputBuf, inputLen, sepBuf[0], 0)
            : FindSubstr16Forward(inputBuf, inputLen, sepBuf, sepLen, 0);

        if (firstMatch == k_InvalidCharCount)
        {
            ary = library->CreateArray(1);
            ary->DirectSetItemAt(0, static_cast<Var>(pinnedInput));
        }
        else
        {
            uint32 initialCapacity = 16;
            if (limit < 16)
            {
                initialCapacity = limit;
            }
            else if (inputLen >= 512)
            {
                initialCapacity = 64;
            }

            ary = library->CreateArray(0, initialCapacity);
            JavascriptString* const emptyStr = library->GetEmptyString();
            CharStringCache& charCache = library->GetCharStringCache();

            auto makeSegment = [&](CharCount start, CharCount segLen) -> JavascriptString*
            {
                if (segLen == 0)
                {
                    return emptyStr;
                }
                if (segLen == 1)
                {
                    return charCache.GetStringForChar(inputBuf[start]);
                }
                return SubString::NewWithBase(pinnedInput, inputBuf, inputOwner, start, segLen, scriptContext);
            };

            CharCount i = 0;
            CharCount prevOffset = 0;
            CharCount matchPos = firstMatch;
            for (;;)
            {
                ary->DirectSetItemAt(i++, makeSegment(prevOffset, matchPos - prevOffset));
                prevOffset = matchPos + sepLen;
                if (i >= limit)
                {
                    break;
                }
                matchPos = (sepLen == 1)
                    ? FindChar16Forward(inputBuf, inputLen, sepBuf[0], prevOffset)
                    : FindSubstr16Forward(inputBuf, inputLen, sepBuf, sepLen, prevOffset);
                if (matchPos == k_InvalidCharCount)
                {
                    ary->DirectSetItemAt(i++, makeSegment(prevOffset, inputLen - prevOffset));
                    break;
                }
            }
        }

        LEAVE_PINNED_SCOPE();
        LEAVE_PINNED_SCOPE();
        return ary;
    }

    Var JavascriptString::EntrySubstring(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));

        JavascriptString * pThis = nullptr;
        if (args.Info.Count > 0 && VarIs<JavascriptString>(args[0]))
        {
            pThis = UnsafeVarTo<JavascriptString>(args[0]);
        }
        else
        {
            GetThisStringArgument(args, scriptContext, _u("String.prototype.substring"), &pThis);
        }

        const int len = pThis->GetLength();

        if (args.Info.Count >= 3 && TaggedInt::Is(args[1]) && TaggedInt::Is(args[2]))
        {
            const int idxStart = TaggedInt::ToInt32(args[1]);
            const int idxEnd = TaggedInt::ToInt32(args[2]);
            if (static_cast<uint32>(idxStart) <= static_cast<uint32>(idxEnd) && static_cast<uint32>(idxEnd) <= static_cast<uint32>(len))
            {
                if (idxStart == 0 && idxEnd == len)
                {
                    return pThis;
                }
#ifdef ENABLE_SPECTRE_RUNTIME_MITIGATIONS
                pThis = (JavascriptString*)BreakSpeculation(pThis);
#endif
                return SubString::New(pThis, idxStart, idxEnd - idxStart, scriptContext);
            }
        }
        else if (args.Info.Count == 2 && TaggedInt::Is(args[1]))
        {
            const int idxStart = TaggedInt::ToInt32(args[1]);
            if (static_cast<uint32>(idxStart) <= static_cast<uint32>(len))
            {
                if (idxStart == 0)
                {
                    return pThis;
                }
#ifdef ENABLE_SPECTRE_RUNTIME_MITIGATIONS
                pThis = (JavascriptString*)BreakSpeculation(pThis);
#endif
                return SubString::New(pThis, idxStart, len - idxStart, scriptContext);
            }
        }

        int idxStart = 0;
        int idxEnd = len;

        if (args.Info.Count > 1)
        {
            idxStart = ConvertSliceArgToIndex(args[1], 0, scriptContext);
            if (args.Info.Count > 2)
            {
                idxEnd = ConvertSliceArgToIndex(args[2], len, scriptContext);
            }
        }

        idxStart = min(max(idxStart, 0), len);
        idxEnd = min(max(idxEnd, 0), len);
        if(idxEnd < idxStart)
        {
            //swap
            idxStart ^= idxEnd;
            idxEnd ^= idxStart;
            idxStart ^= idxEnd;
        }

        if (idxStart == 0 && idxEnd == len)
        {
            //return the string if we need to substring entire span
            return pThis;
        }

#ifdef ENABLE_SPECTRE_RUNTIME_MITIGATIONS
        pThis = (JavascriptString*)BreakSpeculation(pThis);
#endif

        return SubstringCore(pThis, idxStart, idxEnd - idxStart, scriptContext);
    }

    Var JavascriptString::EntrySubstr(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));

        JavascriptString * pThis = nullptr;
        if (args.Info.Count > 0 && VarIs<JavascriptString>(args[0]))
        {
            pThis = UnsafeVarTo<JavascriptString>(args[0]);
        }
        else
        {
            GetThisStringArgument(args, scriptContext, _u("String.prototype.substr"), &pThis);
        }

        const int len = pThis->GetLength();

        if (args.Info.Count >= 3 && TaggedInt::Is(args[1]) && TaggedInt::Is(args[2]))
        {
            const int idxStart = TaggedInt::ToInt32(args[1]);
            const int span = TaggedInt::ToInt32(args[2]);
            if (idxStart >= 0 && span >= 0 && idxStart <= len)
            {
                const int avail = len - idxStart;
                const int actualSpan = (span < avail) ? span : avail;
                if (idxStart == 0 && actualSpan == len)
                {
                    return pThis;
                }
#ifdef ENABLE_SPECTRE_RUNTIME_MITIGATIONS
                pThis = (JavascriptString*)BreakSpeculation(pThis);
#endif
                return SubString::New(pThis, idxStart, actualSpan, scriptContext);
            }
        }
        else if (args.Info.Count == 2 && TaggedInt::Is(args[1]))
        {
            const int idxStart = TaggedInt::ToInt32(args[1]);
            if (idxStart >= 0 && idxStart <= len)
            {
                if (idxStart == 0)
                {
                    return pThis;
                }
#ifdef ENABLE_SPECTRE_RUNTIME_MITIGATIONS
                pThis = (JavascriptString*)BreakSpeculation(pThis);
#endif
                return SubString::New(pThis, idxStart, len - idxStart, scriptContext);
            }
        }

        int idxStart = 0;
        int idxEnd = len;

        if (args.Info.Count > 1)
        {
            idxStart = ConvertSliceArgToIndex(args[1], 0, scriptContext);
            if (args.Info.Count > 2)
            {
                idxEnd = ConvertSliceArgToIndex(args[2], len, scriptContext);
            }
        }
        if (idxStart < 0)
        {
            idxStart = max(len + idxStart, 0);
        }
        else if (idxStart > len)
        {
            idxStart = len;
        }

        if (idxEnd < 0)
        {
            idxEnd = idxStart;
        }
        else if (idxEnd > len - idxStart)
        {
            idxEnd = len;
        }
        else
        {
            idxEnd += idxStart;
        }

        if (idxStart == 0 && idxEnd == len)
        {
            //return the string if we need to substr entire span
            return pThis;
        }

#ifdef ENABLE_SPECTRE_RUNTIME_MITIGATIONS
        pThis = (JavascriptString*)BreakSpeculation(pThis);
#endif

        Assert(0 <= idxStart && idxStart <= idxEnd && idxEnd <= len);
        return SubstringCore(pThis, idxStart, idxEnd - idxStart, scriptContext);
    }

    Var JavascriptString::SubstringCore(JavascriptString* pThis, int idxStart, int span, ScriptContext* scriptContext)
    {
        return SubString::New(pThis, idxStart, span, scriptContext);
    }

    Var JavascriptString::EntryPadStart(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));
        CHAKRATEL_LANGSTATS_INC_BUILTINCOUNT(String_Prototype_padStart);

        JavascriptString * pThis = nullptr;
        GetThisStringArgument(args, scriptContext, _u("String.prototype.padStart"), &pThis);

        return PadCore(args, pThis, true /*isPadStart*/, scriptContext);
    }

    Var JavascriptString::EntryPadEnd(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));
        CHAKRATEL_LANGSTATS_INC_BUILTINCOUNT(String_Prototype_padEnd);

        JavascriptString * pThis = nullptr;
        GetThisStringArgument(args, scriptContext, _u("String.prototype.padEnd"), &pThis);

        return PadCore(args, pThis, false /*isPadStart*/, scriptContext);
    }

    // Ownership & GC lifetime record (doc/memory-management.md section 3):
    //   - Allocation domain: Recycler leaf heap (`scriptContext->GetRecycler()`) via
    //     `RecyclerNewArrayLeaf` for flat buffers/chunks, and Recycler object heap for
    //     `ConcatString` / `LiteralString` / `SubString` nodes.
    //   - Borrowed inputs & GC pinning: `RepeatCore` and `PadCore` pin all live
    //     `JavascriptString*` handles with `ENTER_PINNED_SCOPE` across allocations and
    //     `GetString()` (which can flatten virtual strings and trigger GC), and re-read
    //     raw `char16*` pointers after allocation immediately before copying.
    //   - Owner transfer: Leaf buffers transfer to `JavascriptString::NewWithBuffer`;
    //     `ConcatString::New` invokes `CompoundString::GetImmutableOrScriptUnreferencedString`
    //     to preserve immutability and Recycler write barriers (`Field(...)`).
    //   - Failure / reentrancy: User coercions (`ToLength`, `ToString`) and length/overflow
    //     `RangeError` checks execute before pinning or allocation; OOM throws cleanly.
    static void FillRepeatedPattern(char16* dst, charcount_t totalLen, const char16* pattern, charcount_t patternLen)
    {
        Assert(patternLen > 0);
        if (totalLen == 0)
        {
            return;
        }
        if (patternLen == 1)
        {
            wmemset(dst, pattern[0], totalLen);
            return;
        }
        if (totalLen <= patternLen)
        {
            memcpy(dst, pattern, static_cast<size_t>(totalLen) * sizeof(char16));
            return;
        }

        memcpy(dst, pattern, static_cast<size_t>(patternLen) * sizeof(char16));
        charcount_t written = patternLen;
        while (written < totalLen)
        {
            const charcount_t toCopy = min(written, totalLen - written);
            memcpy(dst + written, dst, static_cast<size_t>(toCopy) * sizeof(char16));
            written += toCopy;
        }
    }

    JavascriptString* JavascriptString::PadCore(ArgumentReader& args, JavascriptString *mainString, bool isPadStart, ScriptContext* scriptContext)
    {
        Assert(mainString != nullptr);
        Assert(args.Info.Count > 0);

        if (args.Info.Count == 1)
        {
            return mainString;
        }

        int64 maxLength = JavascriptConversion::ToLength(args[1], scriptContext);
        charcount_t currentLength = mainString->GetLength();
        if (maxLength <= currentLength)
        {
            return mainString;
        }

        JavascriptString * fillerString = nullptr;
        if (args.Info.Count > 2 && !JavascriptOperators::IsUndefinedObject(args[2]))
        {
            JavascriptString *argStr = JavascriptConversion::ToString(args[2], scriptContext);
            if (argStr->GetLength() == 0)
            {
                return mainString;
            }
            fillerString = argStr;
        }

        // The recycler aborts the process for a single allocation at or above
        // MaxSingleAllocSizeInMB (2048 MB default); throw RangeError instead.
        if (maxLength > JavascriptString::MaxCharLength || (maxLength + 1) >= (1u << 30))
        {
            JavascriptError::ThrowRangeError(scriptContext, JSERR_OutOfBoundString);
        }

        const charcount_t finalLen = static_cast<charcount_t>(maxLength);
        const charcount_t fillLength = finalLen - currentLength;
        static const charcount_t k_PadLazyThreshold = 2048;

        if (finalLen <= k_PadLazyThreshold && mainString->IsFinalized() && (fillerString == nullptr || fillerString->IsFinalized()))
        {
            const charcount_t finalBufferCount = finalLen + 1;
            JavascriptString* result = nullptr;
            ENTER_PINNED_SCOPE(JavascriptString, pinnedMain);
            ENTER_PINNED_SCOPE(JavascriptString, pinnedFiller);
            pinnedMain = mainString;
            pinnedFiller = fillerString;

            char16* buffer = RecyclerNewArrayLeaf(scriptContext->GetRecycler(), char16, finalBufferCount);
            if (currentLength > 0)
            {
                const char16* mainRaw = pinnedMain->GetString();
                char16* mainDst = isPadStart ? (buffer + fillLength) : buffer;
                memcpy(mainDst, mainRaw, static_cast<size_t>(currentLength) * sizeof(char16));
            }

            char16* padDst = isPadStart ? buffer : (buffer + currentLength);
            if (pinnedFiller == nullptr)
            {
                wmemset(padDst, _u(' '), fillLength);
            }
            else
            {
                const charcount_t fillerLen = pinnedFiller->GetLength();
                const char16* fillerRaw = pinnedFiller->GetString();
                FillRepeatedPattern(padDst, fillLength, fillerRaw, fillerLen);
            }
            buffer[finalLen] = _u('\0');
            result = JavascriptString::NewWithBuffer(buffer, finalLen, scriptContext);

            LEAVE_PINNED_SCOPE();
            LEAVE_PINNED_SCOPE();
            return result;
        }

        JavascriptString* result = nullptr;
        ENTER_PINNED_SCOPE(JavascriptString, pinnedMain);
        ENTER_PINNED_SCOPE(JavascriptString, pinnedFiller);
        ENTER_PINNED_SCOPE(JavascriptString, pinnedPad);
        ENTER_PINNED_SCOPE(JavascriptString, pinnedRem);
        pinnedMain = mainString;
        pinnedFiller = (fillerString != nullptr)
            ? fillerString
            : scriptContext->GetLibrary()->GetCharStringCache().GetStringForChar(_u(' '));
        pinnedPad = nullptr;
        pinnedRem = nullptr;

        const charcount_t fillerLen = pinnedFiller->GetLength();
        if (fillLength <= fillerLen)
        {
            pinnedPad = SubString::New(pinnedFiller, 0, fillLength);
        }
        else if (fillerLen == 1)
        {
            pinnedPad = RepeatCore(pinnedFiller, fillLength, scriptContext);
        }
        else
        {
            const charcount_t fullCount = fillLength / fillerLen;
            const charcount_t rem = fillLength % fillerLen;
            pinnedPad = RepeatCore(pinnedFiller, fullCount, scriptContext);
            if (rem > 0)
            {
                pinnedRem = SubString::New(pinnedFiller, 0, rem);
                pinnedPad = ConcatString::New(pinnedPad, pinnedRem);
            }
        }

        result = (currentLength == 0)
            ? pinnedPad
            : (isPadStart ? ConcatString::New(pinnedPad, pinnedMain) : ConcatString::New(pinnedMain, pinnedPad));

        LEAVE_PINNED_SCOPE();
        LEAVE_PINNED_SCOPE();
        LEAVE_PINNED_SCOPE();
        LEAVE_PINNED_SCOPE();
        return result;
    }

#ifdef INTL_ICU
    static const char* MatchCaseSensitiveLocale(const char* tag, size_t len)
    {
        if (tag == nullptr || len < 2)
        {
            return nullptr;
        }
        if (len > 2 && tag[2] != '-' && tag[2] != '_')
        {
            return nullptr;
        }
        char c0 = (tag[0] >= 'A' && tag[0] <= 'Z') ? static_cast<char>(tag[0] + ('a' - 'A')) : tag[0];
        char c1 = (tag[1] >= 'A' && tag[1] <= 'Z') ? static_cast<char>(tag[1] + ('a' - 'A')) : tag[1];
        if (c0 == 't' && c1 == 'r') return "tr";
        if (c0 == 'a' && c1 == 'z') return "az";
        if (c0 == 'l' && c1 == 't') return "lt";
        if (c0 == 'e' && c1 == 'l') return "el";
        return nullptr;
    }

    static const char* ResolveDefaultCaseSensitiveLocale()
    {
        const char* icuDef = uloc_getDefault();
        if (icuDef == nullptr || icuDef[0] == '\0')
        {
            return nullptr;
        }
        UErrorCode err = U_ZERO_ERROR;
        char tagBuf[ULOC_FULLNAME_CAPACITY] = { 0 };
        int32_t tagLen = uloc_toLanguageTag(icuDef, tagBuf, static_cast<int32_t>(sizeof(tagBuf)), FALSE, &err);
        if (U_SUCCESS(err) && tagLen > 0 && static_cast<size_t>(tagLen) < sizeof(tagBuf))
        {
            return MatchCaseSensitiveLocale(tagBuf, static_cast<size_t>(tagLen));
        }
        return MatchCaseSensitiveLocale(icuDef, strlen(icuDef));
    }
#endif

    Var JavascriptString::EntryToLocaleLowerCase(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));

        JavascriptString * pThis = nullptr;
        GetThisStringArgument(args, scriptContext, _u("String.prototype.toLocaleLowerCase"), &pThis);

        // CanonicalizeLocaleList inside the helper can run user getters and GC.
        // Keep the receiver rooted for the whole locale-normalization window.
        JavascriptString * result = nullptr;
        ENTER_PINNED_SCOPE(JavascriptString, pinnedThis);
        pinnedThis = pThis;
        result = ToLocaleCaseHelper<false /* toUpper */>(pinnedThis, args, scriptContext);
        LEAVE_PINNED_SCOPE();
        return result;
    }

    Var JavascriptString::EntryToLocaleUpperCase(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));

        JavascriptString * pThis = nullptr;
        GetThisStringArgument(args, scriptContext, _u("String.prototype.toLocaleUpperCase"), &pThis);

        JavascriptString * result = nullptr;
        ENTER_PINNED_SCOPE(JavascriptString, pinnedThis);
        pinnedThis = pThis;
        result = ToLocaleCaseHelper<true /* toUpper */>(pinnedThis, args, scriptContext);
        LEAVE_PINNED_SCOPE();
        return result;
    }

    template<bool toUpper>
    JavascriptString* JavascriptString::ToLocaleCaseHelper(JavascriptString* pThis, Arguments& args, ScriptContext* scriptContext)
    {
#ifdef INTL_ICU
        const char* matchedLocale = nullptr;
        if (args.Info.Count <= 1 || JavascriptOperators::IsUndefined(args[1]))
        {
            if (pThis->GetLength() == 0)
            {
                return pThis;
            }
            matchedLocale = ResolveDefaultCaseSensitiveLocale();
        }
        else
        {
            // CanonicalizeLocaleList runs even for empty strings so invalid tags/objects throw per ECMA-402.
            JavascriptArray* requestedLocales = IntlModern::CanonicalizeLocaleList(args[1], scriptContext);
            if (pThis->GetLength() == 0)
            {
                return pThis;
            }
            if (requestedLocales->GetLength() > 0)
            {
                JavascriptString* firstLocale = VarTo<JavascriptString>(requestedLocales->DirectGetItem(0));
                IntlModern::ScopedAsciiString ascii;
                if (!ascii.Init(firstLocale))
                {
                    if (ascii.IsOom())
                    {
                        Throw::OutOfMemory();
                    }
                    matchedLocale = nullptr;
                }
                else
                {
                    matchedLocale = MatchCaseSensitiveLocale(ascii.Data(), ascii.Length());
                }
            }
            else
            {
                matchedLocale = ResolveDefaultCaseSensitiveLocale();
            }
        }

        if (matchedLocale != nullptr)
        {
            return ToCaseCoreForLocale<toUpper>(pThis, matchedLocale);
        }
        return ToCaseCore<toUpper, true>(pThis);
#else
        UNREFERENCED_PARAMETER(args);
        UNREFERENCED_PARAMETER(scriptContext);
        return ToCaseCore<toUpper, false>(pThis);
#endif
    }

#ifdef INTL_ICU
    template<bool toUpper>
    JavascriptString* JavascriptString::ToCaseCoreForLocale(JavascriptString* pThis, const char* locale)
    {
        using namespace PlatformAgnostic::UnicodeText;
        Assert(pThis->GetLength() > 0 && locale != nullptr);

        JavascriptString* result = nullptr;
        ENTER_PINNED_SCOPE(JavascriptString, pinnedThis);
        pinnedThis = pThis;

        ScriptContext* scriptContext = pinnedThis->type->GetScriptContext();
        ApiError error = ApiError::NoError;
        charcount_t pThisLength = pinnedThis->GetLength();

        charcount_t guessBufferLength = UInt32Math::Add(pThisLength, 1);
        char16* guessBuffer = RecyclerNewArrayLeaf(scriptContext->GetRecycler(), char16, guessBufferLength);
        ENTER_PINNED_SCOPE(char16, pinnedGuessBuffer);
        pinnedGuessBuffer = guessBuffer;

        // GetSz() can flatten/allocate; pinnedThis and pinnedGuessBuffer stay
        // visible to conservative scanning across ICU and string allocation.
        charcount_t requiredStringLength = ChangeStringLinguisticCaseForLocale<toUpper>(pinnedThis->GetSz(), pThisLength, pinnedGuessBuffer, guessBufferLength, locale, &error);
        if (error == ApiError::OutOfMemory)
        {
            Throw::OutOfMemory();
        }
        if (requiredStringLength == 0)
        {
            result = scriptContext->GetLibrary()->GetEmptyString();
        }
        else if (!IsValidCharCount(requiredStringLength))
        {
            JavascriptError::ThrowRangeError(scriptContext, JSERR_OutOfBoundString);
        }
        else if (error == ApiError::NoError)
        {
            if (requiredStringLength == 1)
            {
                result = scriptContext->GetLibrary()->GetCharStringCache().GetStringForChar(pinnedGuessBuffer[0]);
            }
            else
            {
                result = JavascriptString::NewWithBuffer(pinnedGuessBuffer, requiredStringLength, scriptContext);
            }
        }
        else
        {
            AssertOrFailFast(error == ApiError::InsufficientBuffer);

            charcount_t bufferLength = UInt32Math::Add(requiredStringLength, 1);
            char16* buffer = RecyclerNewArrayLeaf(scriptContext->GetRecycler(), char16, bufferLength);
            {
                ENTER_PINNED_SCOPE(char16, pinnedBuffer);
                pinnedBuffer = buffer;
                charcount_t actualStringLength = ChangeStringLinguisticCaseForLocale<toUpper>(pinnedThis->GetSz(), pThisLength, pinnedBuffer, bufferLength, locale, &error);
                if (error == ApiError::OutOfMemory)
                {
                    Throw::OutOfMemory();
                }
                AssertOrFailFast(actualStringLength == requiredStringLength && error == ApiError::NoError);
                if (actualStringLength == 1)
                {
                    result = scriptContext->GetLibrary()->GetCharStringCache().GetStringForChar(pinnedBuffer[0]);
                }
                else
                {
                    result = JavascriptString::NewWithBuffer(pinnedBuffer, actualStringLength, scriptContext);
                }
                LEAVE_PINNED_SCOPE();
            }
        }

        LEAVE_PINNED_SCOPE();
        LEAVE_PINNED_SCOPE();
        return result;
    }
#endif


    Var JavascriptString::EntryToLowerCase(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));

        JavascriptString * pThis = nullptr;
        GetThisStringArgument(args, scriptContext, _u("String.prototype.toLowerCase"), &pThis);

        return ToCaseCore<false, true>(pThis);
    }

    Var JavascriptString::EntryToString(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));

        if(args.Info.Count == 0)
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_This_NeedString, _u("String.prototype.toString"));
        }
        AssertMsg(args.Info.Count > 0, "Negative argument count");

        JavascriptString* str = nullptr;
        if (!GetThisValueVar(args[0], &str, scriptContext))
        {
            if (JavascriptOperators::GetTypeId(args[0]) == TypeIds_HostDispatch)
            {
                Var result;
                if (UnsafeVarTo<RecyclableObject>(args[0])->InvokeBuiltInOperationRemotely(EntryToString, args, &result))
                {
                    return result;
                }
            }

            JavascriptError::ThrowTypeError(scriptContext, JSERR_This_NeedString, _u("String.prototype.toString"));
        }

        return str;
    }

    Var JavascriptString::EntryToUpperCase(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));

        JavascriptString* pThis = nullptr;
        GetThisStringArgument(args, scriptContext, _u("String.prototype.toUpperCase"), &pThis);

        return ToCaseCore<true, true>(pThis);
    }

    // Strict bounds invariant: every SIMD load/store checks i + W <= len;
    // zero past-end reads or writes.
    static inline bool IsAscii16(const char16* p, charcount_t len)
    {
        charcount_t i = 0;
#if defined(CHAKRA_STRING_SEARCH_NEON)
        const uint16_t* up = reinterpret_cast<const uint16_t*>(p);
        if (len >= 8 && vmaxvq_u16(vld1q_u16(up)) >= 0x80u)
        {
            return false;
        }
        if (i + 32 <= len)
        {
            uint16x8_t acc0 = vdupq_n_u16(0);
            uint16x8_t acc1 = vdupq_n_u16(0);
            uint16x8_t acc2 = vdupq_n_u16(0);
            uint16x8_t acc3 = vdupq_n_u16(0);
            do
            {
                acc0 = vorrq_u16(acc0, vld1q_u16(up + i));
                acc1 = vorrq_u16(acc1, vld1q_u16(up + i + 8));
                acc2 = vorrq_u16(acc2, vld1q_u16(up + i + 16));
                acc3 = vorrq_u16(acc3, vld1q_u16(up + i + 24));
                i += 32;
            } while (i + 32 <= len);
            const uint16x8_t acc = vorrq_u16(vorrq_u16(acc0, acc1), vorrq_u16(acc2, acc3));
            if (vmaxvq_u16(acc) >= 0x80u)
            {
                return false;
            }
        }
        while (i + 8 <= len)
        {
            if (vmaxvq_u16(vld1q_u16(up + i)) >= 0x80u)
            {
                return false;
            }
            i += 8;
        }
#elif defined(CHAKRA_STRING_SEARCH_SSE2)
        const __m128i vMask = _mm_set1_epi16(static_cast<short>(0xFF80));
        const __m128i vZero = _mm_setzero_si128();
        auto load128 = [](const char16* ptr) -> __m128i
        {
#if defined(_MSC_VER) && !defined(__clang__)
            return _mm_loadu_si128(reinterpret_cast<const __m128i*>(ptr));
#else
            __m128i v;
            memcpy(&v, ptr, sizeof(v));
            return v;
#endif
        };
        if (len >= 8)
        {
            const __m128i v0 = load128(p);
            if (_mm_movemask_epi8(_mm_cmpeq_epi16(_mm_and_si128(v0, vMask), vZero)) != 0xFFFF)
            {
                return false;
            }
        }
        while (i + 32 <= len)
        {
            const __m128i acc = _mm_or_si128(
                _mm_or_si128(load128(p + i), load128(p + i + 8)),
                _mm_or_si128(load128(p + i + 16), load128(p + i + 24)));
            if (_mm_movemask_epi8(_mm_cmpeq_epi16(_mm_and_si128(acc, vMask), vZero)) != 0xFFFF)
            {
                return false;
            }
            i += 32;
        }
        while (i + 8 <= len)
        {
            const __m128i v = load128(p + i);
            if (_mm_movemask_epi8(_mm_cmpeq_epi16(_mm_and_si128(v, vMask), vZero)) != 0xFFFF)
            {
                return false;
            }
            i += 8;
        }
#endif
        for (; i < len; ++i)
        {
            if (p[i] >= 0x80u)
            {
                return false;
            }
        }
        return true;
    }

    template <bool toUpper>
    static inline void ConvertAsciiCase16(char16* dst, const char16* src, charcount_t len)
    {
        charcount_t i = 0;
#if defined(CHAKRA_STRING_SEARCH_NEON)
        const uint16_t lo = toUpper ? _u('a') : _u('A');
        const uint16x8_t vLo = vdupq_n_u16(lo);
        const uint16x8_t vSpan = vdupq_n_u16(25);
        const uint16x8_t vDiff = vdupq_n_u16(32);
        const uint16_t* up = reinterpret_cast<const uint16_t*>(src);
        uint16_t* dp = reinterpret_cast<uint16_t*>(dst);
        while (i + 32 <= len)
        {
            const uint16x8_t v0 = vld1q_u16(up + i);
            const uint16x8_t v1 = vld1q_u16(up + i + 8);
            const uint16x8_t v2 = vld1q_u16(up + i + 16);
            const uint16x8_t v3 = vld1q_u16(up + i + 24);
            const uint16x8_t m0 = vandq_u16(vcleq_u16(vsubq_u16(v0, vLo), vSpan), vDiff);
            const uint16x8_t m1 = vandq_u16(vcleq_u16(vsubq_u16(v1, vLo), vSpan), vDiff);
            const uint16x8_t m2 = vandq_u16(vcleq_u16(vsubq_u16(v2, vLo), vSpan), vDiff);
            const uint16x8_t m3 = vandq_u16(vcleq_u16(vsubq_u16(v3, vLo), vSpan), vDiff);
            vst1q_u16(dp + i, veorq_u16(v0, m0));
            vst1q_u16(dp + i + 8, veorq_u16(v1, m1));
            vst1q_u16(dp + i + 16, veorq_u16(v2, m2));
            vst1q_u16(dp + i + 24, veorq_u16(v3, m3));
            i += 32;
        }
        while (i + 8 <= len)
        {
            const uint16x8_t v = vld1q_u16(up + i);
            const uint16x8_t m = vandq_u16(vcleq_u16(vsubq_u16(v, vLo), vSpan), vDiff);
            vst1q_u16(dp + i, veorq_u16(v, m));
            i += 8;
        }
#elif defined(CHAKRA_STRING_SEARCH_SSE2)
        const __m128i vLoMinus1 = _mm_set1_epi16(static_cast<short>(toUpper ? (_u('a') - 1) : (_u('A') - 1)));
        const __m128i vHiPlus1 = _mm_set1_epi16(static_cast<short>(toUpper ? (_u('z') + 1) : (_u('Z') + 1)));
        const __m128i vDiff = _mm_set1_epi16(32);
        auto load128 = [](const char16* ptr) -> __m128i
        {
#if defined(_MSC_VER) && !defined(__clang__)
            return _mm_loadu_si128(reinterpret_cast<const __m128i*>(ptr));
#else
            __m128i v;
            memcpy(&v, ptr, sizeof(v));
            return v;
#endif
        };
        auto store128 = [](char16* ptr, __m128i v)
        {
#if defined(_MSC_VER) && !defined(__clang__)
            _mm_storeu_si128(reinterpret_cast<__m128i*>(ptr), v);
#else
            memcpy(ptr, &v, sizeof(v));
#endif
        };
        while (i + 32 <= len)
        {
            for (int k = 0; k < 4; ++k)
            {
                const __m128i v = load128(src + i + k * 8);
                const __m128i m = _mm_and_si128(
                    _mm_and_si128(_mm_cmpgt_epi16(v, vLoMinus1), _mm_cmpgt_epi16(vHiPlus1, v)),
                    vDiff);
                store128(dst + i + k * 8, _mm_xor_si128(v, m));
            }
            i += 32;
        }
        while (i + 8 <= len)
        {
            const __m128i v = load128(src + i);
            const __m128i m = _mm_and_si128(
                _mm_and_si128(_mm_cmpgt_epi16(v, vLoMinus1), _mm_cmpgt_epi16(vHiPlus1, v)),
                vDiff);
            store128(dst + i, _mm_xor_si128(v, m));
            i += 8;
        }
#endif
        const char16 loChar = toUpper ? _u('a') : _u('A');
        for (; i < len; ++i)
        {
            const char16 cur = src[i];
            dst[i] = (static_cast<uint16_t>(cur - loChar) <= 25u) ? static_cast<char16>(cur ^ 32u) : cur;
        }
    }

    template<bool toUpper, bool useInvariant>
    JavascriptString* JavascriptString::ToCaseCore(JavascriptString* pThis)
    {
        using namespace PlatformAgnostic::UnicodeText;
        if (pThis->GetLength() == 0)
        {
            return pThis;
        }

        ScriptContext* scriptContext = pThis->type->GetScriptContext();
        ApiError error = ApiError::NoError;
        charcount_t pThisLength = pThis->GetLength();

        JavascriptString* result = nullptr;
        ENTER_PINNED_SCOPE(JavascriptString, pinnedThis);
        pinnedThis = pThis;

        if (useInvariant)
        {
            const char16 *pThisString = pinnedThis->GetString();
            if (pThisLength == 1)
            {
                const char16 ch = pThisString[0];
                if (ch < 0x80u)
                {
                    const char16 loChar = toUpper ? _u('a') : _u('A');
                    const char16 outCh = (static_cast<uint16_t>(ch - loChar) <= 25u) ? static_cast<char16>(ch ^ 32u) : ch;
                    result = scriptContext->GetLibrary()->GetCharStringCache().GetStringForChar(outCh);
                }
            }
            else if (IsAscii16(pThisString, pThisLength))
            {
                char16 *ret = RecyclerNewArrayLeaf(scriptContext->GetRecycler(), char16, UInt32Math::Add(pThisLength, 1));
                pThisString = pinnedThis->GetString();
                ConvertAsciiCase16<toUpper>(ret, pThisString, pThisLength);
                ret[pThisLength] = 0;

                result = JavascriptString::NewWithBuffer(ret, pThisLength, scriptContext);
            }
        }

        if (result == nullptr)
        {
            // pre-flight to get the length required, as it may be longer than the original string
            // ICU and Win32(/POSIX) implementations of these functions differ slightly in how to get the required number of characters.
            // For Win32 (LCMapStringEx), you must provide nullptr/0, as providing a buffer that is too small will cause an error and will *not*
            // report the number of characters required. For ICU, however, you can provide a buffer that is too short, and it will still return
            // the length it actually needs.
#ifdef HAS_ICU
            charcount_t guessBufferLength = UInt32Math::Add(pThisLength, 1);
            char16 *guessBuffer = RecyclerNewArrayLeaf(scriptContext->GetRecycler(), char16, guessBufferLength);
#else
            charcount_t guessBufferLength = 0;
            char16 *guessBuffer = nullptr;
#endif

            charcount_t requiredStringLength = ChangeStringLinguisticCase<toUpper, useInvariant>(pinnedThis->GetSz(), pThisLength, guessBuffer, guessBufferLength, &error);
            if (error == ApiError::OutOfMemory)
            {
                Throw::OutOfMemory();
            }

            // We exit ToCaseCore early if the source string is 0-length, and casing a non-zero length string should
            // never result in a zero-length string.
            AssertOrFailFast(requiredStringLength > 0 && IsValidCharCount(requiredStringLength));

#ifdef HAS_ICU
            if (error == ApiError::NoError)
            {
                if (requiredStringLength == 1)
                {
                    result = scriptContext->GetLibrary()->GetCharStringCache().GetStringForChar(guessBuffer[0]);
                }
                else
                {
                    result = JavascriptString::NewWithBuffer(guessBuffer, requiredStringLength, scriptContext);
                }
            }
            else
            {
                AssertOrFailFast(error == ApiError::InsufficientBuffer);
#else
            AssertOrFailFast(error == ApiError::NoError);
            if (requiredStringLength == 1)
            {
                char16 buffer[2] = { pinnedThis->GetSz()[0], 0 };
                charcount_t actualStringLength = ChangeStringLinguisticCase<toUpper, useInvariant>(pinnedThis->GetSz(), pThisLength, buffer, 2, &error);
                AssertOrFailFast(actualStringLength == 1 && error == ApiError::NoError);
                result = scriptContext->GetLibrary()->GetCharStringCache().GetStringForChar(buffer[0]);
            }
            else
            {
#endif
                AssertOrFailFast(requiredStringLength > 1);

                charcount_t bufferLength = UInt32Math::Add(requiredStringLength, 1);
                char16* buffer = RecyclerNewArrayLeaf(scriptContext->GetRecycler(), char16, bufferLength);
                charcount_t actualStringLength = ChangeStringLinguisticCase<toUpper, useInvariant>(pinnedThis->GetSz(), pThisLength, buffer, bufferLength, &error);
                AssertOrFailFast(actualStringLength == requiredStringLength && error == ApiError::NoError);
                result = JavascriptString::NewWithBuffer(buffer, actualStringLength, scriptContext);
            }
        }

        LEAVE_PINNED_SCOPE();
        return result;
    }

    Var JavascriptString::EntryTrim(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        CHAKRATEL_LANGSTATS_INC_BUILTINCOUNT(String_Prototype_trim);

        Assert(!(callInfo.Flags & CallFlags_New));

        //15.5.4.20      The following steps are taken:
        //1.    Call CheckObjectCoercible passing the this value as its argument.
        //2.    Let S be the result of calling ToString, giving it the this value as its argument.
        //3.    Let T be a string value that is a copy of S with both leading and trailing white space removed. The definition of white space is the union of WhiteSpace and LineTerminator.
        //4.    Return T.

        JavascriptString* pThis = nullptr;
        GetThisStringArgument(args, scriptContext, _u("String.prototype.trim"), &pThis);
        return TrimLeftRightHelper<true /*trimLeft*/, true /*trimRight*/>(pThis, scriptContext);
    }

    Var JavascriptString::EntryTrimStart(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));

        // 1.Let O be  CheckObjectCoercible(this value) .
        // 2.Let S be  ToString(O) .
        // 3.ReturnIfAbrupt(S).
        // 4.Let T be a String value that is a copy of S with leading white space removed. The definition of white space is the union of WhiteSpace and )LineTerminator.
        //   When determining whether a Unicode code point is in Unicode general category "Zs", code unit sequences are interpreted as UTF-16 encoded code point sequences as specified in 6.1.4.
        // 5.Return T.

        JavascriptString* pThis = nullptr;
        GetThisStringArgument(args, scriptContext, _u("String.prototype.trimLeft"), &pThis);
        return TrimLeftRightHelper< true /*trimLeft*/, false /*trimRight*/>(pThis, scriptContext);
    }

    Var JavascriptString::EntryTrimEnd(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));

        // 1.Let O be  CheckObjectCoercible(this value) .
        // 2.Let S be  ToString(O) .
        // 3.ReturnIfAbrupt(S).
        // 4.Let T be a String value that is a copy of S with trailing white space removed.The definition of white space is the union of WhiteSpace and )LineTerminator.
        //   When determining whether a Unicode code point is in Unicode general category "Zs", code unit sequences are interpreted as UTF - 16 encoded code point sequences as specified in 6.1.4.
        // 5.Return T.

        JavascriptString* pThis = nullptr;
        GetThisStringArgument(args, scriptContext, _u("String.prototype.trimRight"), &pThis);
        return TrimLeftRightHelper<false /*trimLeft*/, true /*trimRight*/>(pThis, scriptContext);
    }

    template <bool trimLeft, bool trimRight>
    Var JavascriptString::TrimLeftRightHelper(JavascriptString* arg, ScriptContext* scriptContext)
    {
        static_assert(trimLeft || trimRight, "bad template instance of TrimLeftRightHelper()");

        const int len = arg->GetLength();
        if (len == 0)
        {
            return arg;
        }
        const char16 *string = arg->GetString();

        int idxStart = 0;
        if (trimLeft)
        {
            while (idxStart < len && string[idxStart] == _u(' '))
            {
                idxStart++;
            }
            for (; idxStart < len; idxStart++)
            {
                if (!IsWhiteSpaceCharacterFast(string[idxStart]))
                {
                    break;
                }
            }

            if (len == idxStart)
            {
                return scriptContext->GetLibrary()->GetEmptyString();
            }
        }

        int idxEnd = len - 1;
        if (trimRight)
        {
            const int minEnd = trimLeft ? idxStart : 0;
            while (idxEnd > minEnd && string[idxEnd] == _u(' '))
            {
                idxEnd--;
            }
            if (trimLeft)
            {
                for (; idxEnd > idxStart; idxEnd--)
                {
                    if (!IsWhiteSpaceCharacterFast(string[idxEnd]))
                    {
                        break;
                    }
                }
            }
            else
            {
                for (; idxEnd >= 0; idxEnd--)
                {
                    if (!IsWhiteSpaceCharacterFast(string[idxEnd]))
                    {
                        break;
                    }
                }
                if (idxEnd < 0)
                {
                    Assert(idxEnd == -1);
                    return scriptContext->GetLibrary()->GetEmptyString();
                }
            }
        }

        if (idxStart == 0 && idxEnd == len - 1)
        {
            AssertMsg(scriptContext == arg->GetScriptContext(), "Should have already marshaled the string in cross site thunk");
            return arg;
        }

        return SubString::New(arg, idxStart, idxEnd - idxStart + 1, scriptContext);
    }

    ///----------------------------------------------------------------------------
    /// Repeat() returns a new string equal to the toString(this) repeated n times,
    /// as described in (ES6.0: S21.1.3.13).
    ///----------------------------------------------------------------------------
    Var JavascriptString::EntryRepeat(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        AssertMsg(args.Info.Count > 0, "Should always have implicit 'this'");
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));
        CHAKRATEL_LANGSTATS_INC_BUILTINCOUNT(String_Prototype_repeat);

        JavascriptString* pThis = nullptr;
        GetThisStringArgument(args, scriptContext, _u("String.prototype.repeat"), &pThis);

        charcount_t count = 0;

        if (args.Info.Count > 1)
        {
            if (TaggedInt::Is(args[1]))
            {
                int32 signedCount = TaggedInt::ToInt32(args[1]);
                if (signedCount < 0)
                {
                    JavascriptError::ThrowRangeError(scriptContext, JSERR_ArgumentOutOfRange, _u("String.prototype.repeat"));
                }
                count = (uint32) signedCount;
            }
            else if (!JavascriptOperators::IsUndefinedObject(args[1]))
            {
                double countDbl = JavascriptConversion::ToInteger_Full(args[1], scriptContext);
                if (JavascriptNumber::IsPosInf(countDbl) || countDbl < 0.0)
                {
                    JavascriptError::ThrowRangeError(scriptContext, JSERR_ArgumentOutOfRange, _u("String.prototype.repeat"));
                }

                count = NumberUtilities::LuFromDblNearest(countDbl);
            }
        }

        if (count == 0 || pThis->GetLength() == 0)
        {
            return scriptContext->GetLibrary()->GetEmptyString();
        }
        else if (count == 1)
        {
            return pThis;
        }

        return RepeatCore(pThis, count, scriptContext);
    }

    JavascriptString* JavascriptString::RepeatCore(JavascriptString* currentString, charcount_t count, ScriptContext* scriptContext)
    {
        Assert(currentString != nullptr);
        Assert(currentString->GetLength() > 0);
        Assert(count > 0);

        if (count == 1)
        {
            return currentString;
        }

        charcount_t currentLength = currentString->GetLength();

        charcount_t finalCharCount = 0;
        bool hasOverflow = UInt32Math::Mul(count, currentLength, &finalCharCount);
        if (hasOverflow || !IsValidCharCount(finalCharCount))
        {
            JavascriptError::ThrowRangeError(scriptContext, JSERR_OutOfBoundString);
        }
        charcount_t finalBufferCount = finalCharCount + 1;

        // The recycler aborts the process for a single allocation at or above
        // MaxSingleAllocSizeInMB (2048 MB default), and MaxCharLength allows a
        // buffer whose char16 size exceeds that. Throw the spec-level
        // RangeError instead of dying in LargeAlloc.
        if (finalBufferCount >= (1u << 30))
        {
            JavascriptError::ThrowRangeError(scriptContext, JSERR_OutOfBoundString);
        }

        static const charcount_t k_RepeatLazyThreshold = 2048;
        if (finalCharCount <= k_RepeatLazyThreshold)
        {
            JavascriptString* result = nullptr;
            ENTER_PINNED_SCOPE(JavascriptString, pinnedCurrent);
            pinnedCurrent = currentString;

            char16* buffer = RecyclerNewArrayLeaf(scriptContext->GetRecycler(), char16, finalBufferCount);
            const char16* currentRawString = pinnedCurrent->GetString();
            FillRepeatedPattern(buffer, finalCharCount, currentRawString, currentLength);
            buffer[finalCharCount] = _u('\0');
            result = JavascriptString::NewWithBuffer(buffer, finalCharCount, scriptContext);

            LEAVE_PINNED_SCOPE();
            return result;
        }

        const charcount_t targetChunkLen = (finalCharCount > 65536) ? 1024 : 383;
        JavascriptString* result = nullptr;
        ENTER_PINNED_SCOPE(JavascriptString, pinnedCurrent);
        ENTER_PINNED_SCOPE(JavascriptString, pinnedChunk);
        ENTER_PINNED_SCOPE(JavascriptString, pinnedTail);
        ENTER_PINNED_SCOPE(JavascriptString, pinnedPower);
        ENTER_PINNED_SCOPE(JavascriptString, pinnedAcc);
        pinnedCurrent = currentString;
        pinnedChunk = nullptr;
        pinnedTail = nullptr;
        pinnedPower = nullptr;
        pinnedAcc = nullptr;

        charcount_t blockCount = count;
        if (currentLength < targetChunkLen)
        {
            const charcount_t chunkRepeats = targetChunkLen / currentLength;
            const charcount_t chunkLen = chunkRepeats * currentLength;
            blockCount = count / chunkRepeats;
            const charcount_t remCount = count % chunkRepeats;

            char16* chunkBuf = RecyclerNewArrayLeaf(scriptContext->GetRecycler(), char16, chunkLen + 1);
            const char16* currentRawString = pinnedCurrent->GetString();
            FillRepeatedPattern(chunkBuf, chunkLen, currentRawString, currentLength);
            chunkBuf[chunkLen] = _u('\0');
            pinnedChunk = JavascriptString::NewWithBuffer(chunkBuf, chunkLen, scriptContext);

            if (remCount == 1)
            {
                pinnedTail = pinnedCurrent;
            }
            else if (remCount > 1)
            {
                pinnedTail = SubString::New(pinnedChunk, 0, remCount * currentLength, scriptContext);
            }
        }
        else
        {
            pinnedChunk = pinnedCurrent;
        }

        pinnedPower = pinnedChunk;
        charcount_t n = blockCount;
        while (n > 0)
        {
            if (n & 1)
            {
                pinnedAcc = (pinnedAcc == nullptr) ? pinnedPower : ConcatString::New(pinnedAcc, pinnedPower);
            }
            n >>= 1;
            if (n > 0)
            {
                pinnedPower = ConcatString::New(pinnedPower, pinnedPower);
            }
        }

        if (pinnedTail != nullptr)
        {
            pinnedAcc = (pinnedAcc == nullptr) ? pinnedTail : ConcatString::New(pinnedAcc, pinnedTail);
        }

        result = pinnedAcc;
        LEAVE_PINNED_SCOPE();
        LEAVE_PINNED_SCOPE();
        LEAVE_PINNED_SCOPE();
        LEAVE_PINNED_SCOPE();
        LEAVE_PINNED_SCOPE();
        return result;
    }

    ///----------------------------------------------------------------------------
    /// StartsWith() returns true if the given string matches the beginning of the
    /// substring starting at the given position in toString(this), as described
    /// in (ES6.0: S21.1.3.18).
    ///----------------------------------------------------------------------------
    Var JavascriptString::EntryStartsWith(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        AssertMsg(args.Info.Count > 0, "Should always have implicit 'this'");
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));
        CHAKRATEL_LANGSTATS_INC_BUILTINCOUNT(String_Prototype_startsWith);

        ENTER_PINNED_SCOPE(JavascriptString, pThis);
        ENTER_PINNED_SCOPE(JavascriptString, pSearch);

        GetThisAndSearchStringArguments(args, scriptContext, _u("String.prototype.startsWith"), &pThis, &pSearch, false);

        const char16* thisStr = pThis->GetString();
        int thisStrLen = pThis->GetLength();

        const char16* searchStr = pSearch->GetString();
        int searchStrLen = pSearch->GetLength();

        int startPosition = 0;

        if (args.Info.Count > 2)
        {
            if (!JavascriptOperators::IsUndefinedObject(args[2]))
            {
                startPosition = ConvertToIndex(args[2], scriptContext); // this is to adjust corner cases like MAX_VALUE
                startPosition = min(max(startPosition, 0), thisStrLen);
            }
        }

        // Avoid signed 32-bit int overflow if startPosition is large by subtracting searchStrLen from thisStrLen instead of
        // adding searchStrLen and startPosition.  The subtraction cannot underflow because maximum string length is
        // MaxCharCount == INT_MAX-1.  I.e. the RHS can be == 0 - (INT_MAX-1) == 1 - INT_MAX which would not underflow.
        if (startPosition <= thisStrLen - searchStrLen)
        {
            Assert(searchStrLen <= thisStrLen - startPosition);
            if (wmemcmp(thisStr + startPosition, searchStr, searchStrLen) == 0)
            {
                return scriptContext->GetLibrary()->GetTrue();
            }
        }
        LEAVE_PINNED_SCOPE();   //  pSearch
        LEAVE_PINNED_SCOPE();  //  pThis

        return scriptContext->GetLibrary()->GetFalse();
    }

    ///----------------------------------------------------------------------------
    /// EndsWith() returns true if the given string matches the end of the
    /// substring ending at the given position in toString(this), as described
    /// in (ES6.0: S21.1.3.7).
    ///----------------------------------------------------------------------------
    Var JavascriptString::EntryEndsWith(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        AssertMsg(args.Info.Count > 0, "Should always have implicit 'this'");
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));
        CHAKRATEL_LANGSTATS_INC_BUILTINCOUNT(String_Prototype_endsWith);

        ENTER_PINNED_SCOPE(JavascriptString, pThis);
        ENTER_PINNED_SCOPE(JavascriptString, pSearch);

        GetThisAndSearchStringArguments(args, scriptContext, _u("String.prototype.endsWith"), &pThis, &pSearch, false);

        const char16* thisStr = pThis->GetString();
        int thisStrLen = pThis->GetLength();

        const char16* searchStr = pSearch->GetString();
        int searchStrLen = pSearch->GetLength();

        int endPosition = thisStrLen;

        if (args.Info.Count > 2)
        {
            if (!JavascriptOperators::IsUndefinedObject(args[2]))
            {
                endPosition = ConvertToIndex(args[2], scriptContext); // this is to adjust corner cases like MAX_VALUE
                endPosition = min(max(endPosition, 0), thisStrLen);
            }
        }

        int startPosition = endPosition - searchStrLen;

        if (startPosition >= 0)
        {
            Assert(startPosition <= thisStrLen);
            Assert(searchStrLen <= thisStrLen - startPosition);
            if (wmemcmp(thisStr + startPosition, searchStr, searchStrLen) == 0)
            {
                return scriptContext->GetLibrary()->GetTrue();
            }
        }
        LEAVE_PINNED_SCOPE();   //  pSearch
        LEAVE_PINNED_SCOPE();  //  pThis

        return scriptContext->GetLibrary()->GetFalse();
    }

    ///----------------------------------------------------------------------------
    /// Includes() returns true if the given string matches any substring (of the
    /// same length) of the substring starting at the given position in
    /// toString(this), as described in (ES6.0 (draft 33): S21.1.3.7).
    ///----------------------------------------------------------------------------
    Var JavascriptString::EntryIncludes(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        AssertMsg(args.Info.Count > 0, "Should always have implicit 'this'");
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));
        CHAKRATEL_LANGSTATS_INC_BUILTINCOUNT(String_Prototype_contains);

        return JavascriptBoolean::ToVar(IndexOf(args, scriptContext, _u("String.prototype.includes"), false) != -1, scriptContext);
    }

    Var JavascriptString::EntryValueOf(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));

        if(args.Info.Count == 0)
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_This_NeedString, _u("String.prototype.valueOf"));
        }
        AssertMsg(args.Info.Count > 0, "Negative argument count");

        JavascriptString* str = nullptr;
        if (!GetThisValueVar(args[0], &str, scriptContext))
        {
            if (JavascriptOperators::GetTypeId(args[0]) == TypeIds_HostDispatch)
            {
                Var result;
                if (UnsafeVarTo<RecyclableObject>(args[0])->InvokeBuiltInOperationRemotely(EntryValueOf, args, &result))
                {
                    return result;
                }
            }

            JavascriptError::ThrowTypeError(scriptContext, JSERR_This_NeedString, _u("String.prototype.valueOf"));
        }

        return str;
    }

    Var JavascriptString::EntrySymbolIterator(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);

        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();

        Assert(!(callInfo.Flags & CallFlags_New));

        if (args.Info.Count == 0)
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_This_NeedString, _u("String.prototype[Symbol.iterator]"));
        }
        AssertMsg(args.Info.Count > 0, "Negative argument count");

        if (!JavascriptConversion::CheckObjectCoercible(args[0], scriptContext))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_This_NullOrUndefined, _u("String.prototype[Symbol.iterator]"));
        }

        JavascriptString* str = JavascriptConversion::ToString(args[0], scriptContext);

        return scriptContext->GetLibrary()->CreateStringIterator(str);
    }

    const char16 * JavascriptString::GetSz()
    {
        Assert(m_pszValue[m_charLength] == _u('\0'));
        return m_pszValue;
    }

    void const * JavascriptString::GetOriginalStringReference()
    {
        // Just return the string buffer
        return GetString();
    }

    size_t JavascriptString::GetAllocatedByteCount() const
    {
        if (!this->IsFinalized())
        {
            return 0;
        }
        return this->m_charLength * sizeof(WCHAR);
    }

    bool JavascriptString::IsSubstring() const
    {
        return false;
    }

    bool JavascriptString::IsNegZero(JavascriptString *string)
    {
        return string->GetLength() == 2 && wmemcmp(string->GetString(), _u("-0"), 2) == 0;
    }

    void JavascriptString::FinishCopy(__inout_xcount(m_charLength) char16 *const buffer, StringCopyInfoStack &nestedStringTreeCopyInfos)
    {
        while (!nestedStringTreeCopyInfos.IsEmpty())
        {
            const StringCopyInfo copyInfo(nestedStringTreeCopyInfos.Pop());
            Assert(copyInfo.SourceString()->GetLength() <= GetLength());
            Assert(copyInfo.DestinationBuffer() >= buffer);
            Assert(copyInfo.DestinationBuffer() <= buffer + (GetLength() - copyInfo.SourceString()->GetLength()));
            copyInfo.SourceString()->Copy(copyInfo.DestinationBuffer(), nestedStringTreeCopyInfos, 0);
        }
    }

    void JavascriptString::CopyVirtual(
        _Out_writes_(m_charLength) char16 *const buffer,
        StringCopyInfoStack &nestedStringTreeCopyInfos,
        const byte recursionDepth)
    {
        Assert(buffer);
        Assert(!this->IsFinalized());   // CopyVirtual should only be called for unfinalized buffers
        CopyHelper(buffer, GetString(), GetLength());
    }

    char16* JavascriptString::GetSzCopy()
    {
        return AllocateLeafAndCopySz(this->GetScriptContext()->GetRecycler(), GetString(), GetLength());
    }

    LPCWSTR JavascriptString::GetSzCopy(ArenaAllocator* alloc)
    {
        return AllocateAndCopySz(alloc, GetString(), GetLength());
    }

    /*
    Table generated using the following:

    var invalidValue = 37;

    function toStringTable()
    {
        var stringTable = new Array(128);
        for(var i = 0; i < 128; i++)
        {
            var ch = i;
            if ('0'.charCodeAt(0) <= ch && '9'.charCodeAt(0) >= ch)
                ch -= '0'.charCodeAt(0);
            else if ('A'.charCodeAt(0)  <= ch && 'Z'.charCodeAt(0)  >= ch)
                ch -= 'A'.charCodeAt(0) - 10;
            else if ('a'.charCodeAt(0) <= ch && 'z'.charCodeAt(0) >= ch)
                ch -= 'a'.charCodeAt(0) - 10;
            else
                ch = 37;
            stringTable[i] = ch;
        }
        WScript.Echo("{" + stringTable + "}");
    }
    toStringTable();*/
    const char JavascriptString::stringToIntegerMap[] = {
        37,37,37,37,37,37,37,37,37,37,37,37,37,37,37,37,37,37,37,37,37,37,37,37,37,37,37,37,37,37,37,37,37,37,37,37,37,37,37,37
        ,37,37,37,37,37,37,37,37,0,1,2,3,4,5,6,7,8,9,37,37,37,37,37,37,37,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,
        28,29,30,31,32,33,34,35,37,37,37,37,37,37,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32,33,34,35,
        37,37,37,37,37};

    /*
    Table generated using the following:
    function logMaxUintTable()
    {
        var MAX_UINT = 4294967295;
        var logTable = new Array(37);
        logTable[0] = 0;
        logTable[1] = 0;
        for(var i = 2; i < logTable.length; i++)
        {
            logTable[i] = Math.floor(Math.log(MAX_UINT + 1) / Math.log(i));
        }
        WScript.Echo("{" + logTable + "}");
    }
    logMaxUintTable();
    */
    const uint8 JavascriptString::maxUintStringLengthTable[] =
        { 0,0,32,20,16,13,12,11,10,10,9,9,8,8,8,8,8,7,7,7,7,7,7,7,6,6,6,6,6,6,6,6,6,6,6,6,6 };

    // NumberUtil::FIntRadStrToDbl and parts of GlobalObject::EntryParseInt were refactored into ToInteger
    Var JavascriptString::ToInteger(int radix)
    {
        AssertMsg(radix == 0 || radix >= 2 && radix <= 36, "'radix' is invalid");
        const char16* pchStart = GetString();
        const char16* pchEnd =  pchStart + m_charLength;
        const char16 *pch = this->GetScriptContext()->GetCharClassifier()->SkipWhiteSpace(pchStart, pchEnd);
        bool isNegative = false;

        if (pch < pchEnd)
        {
            switch (*pch)
            {
            case '-':
                isNegative = true;
                // Fall through.
            case '+':
                pch++;
                break;
            }
        }

        if (0 == radix)
        {
            if (pch < pchEnd && '0' != pch[0])
            {
                radix = 10;
            }
            else if (pchEnd - pch >= 2 && ('x' == pch[1] || 'X' == pch[1]))
            {
                radix = 16;
                pch += 2;
            }
            else
            {
                 // ES5's 'parseInt' does not allow treating a string beginning with a '0' as an octal value. ES3 does not specify a
                 // behavior
                 radix = 10;
            }
        }
        else if (16 == radix)
        {
            if(pchEnd - pch >= 2 && '0' == pch[0] && ('x' == pch[1] || 'X' == pch[1]))
            {
                pch += 2;
            }
        }

        Assert(radix <= _countof(maxUintStringLengthTable));
        Assert(pchEnd >= pch);
        size_t length = pchEnd - pch;
        const char16 *const pchMin = pch;
        __analysis_assume(radix < _countof(maxUintStringLengthTable));
        if(length <= maxUintStringLengthTable[radix])
        {
            // Use uint32 as integer being parsed - much faster than BigInt
            uint32 value = 0;
            for ( ; pch < pchEnd ; pch++)
            {
                char16 ch = *pch;

                if(ch >= _countof(stringToIntegerMap) || (ch = stringToIntegerMap[ch]) >= radix)
                {
                    break;
                }
                uint32 beforeValue = value;
                value = value * radix + ch;
                AssertMsg(value >= beforeValue, "uint overflow");
            }

            if(pchMin == pch)
            {
                return GetScriptContext()->GetLibrary()->GetNaN();
            }

            if(isNegative)
            {
                // negative zero can only be represented by doubles
                if(value <= INT_MAX && value != 0)
                {
                    int32 result = -((int32)value);
                    return JavascriptNumber::ToVar(result, this->GetScriptContext());
                }
                double result = -((double)(value));
                return JavascriptNumber::New(result, this->GetScriptContext());
            }
            return JavascriptNumber::ToVar(value, this->GetScriptContext());
        }

        BigUInt bi;
        for ( ; pch < pchEnd ; pch++)
        {
            char16 ch = *pch;

            if(ch >= _countof(stringToIntegerMap) || (ch = stringToIntegerMap[ch]) >= radix)
            {
                break;
            }
            if (!bi.FMulAdd(radix, ch))
            {
                //Mimic IE8 which threw an OutOfMemory exception in this case.
                JavascriptError::ThrowOutOfMemoryError(GetScriptContext());
            }
            // If we ever have more than 32 ulongs, the result must be infinite.
            if (bi.Clu() > 32)
            {
                Var result = isNegative ?
                    GetScriptContext()->GetLibrary()->GetNegativeInfinite() :
                    GetScriptContext()->GetLibrary()->GetPositiveInfinite();
                return result;
            }
        }

        if (pchMin == pch)
        {
            return GetScriptContext()->GetLibrary()->GetNaN();
        }

        // Convert to a double.
        double result = bi.GetDbl();
        if(isNegative)
        {
            result = -result;
        }

        return Js::JavascriptNumber::ToVarIntCheck(result, GetScriptContext());
    }

    bool JavascriptString::ToDouble(double * result)
    {
        const char16* pch;
        int32 len = this->m_charLength;
        if (0 == len)
        {
            *result = 0;
            return true;
        }

        if (1 == len && NumberUtilities::IsDigit(this->GetString()[0]))
        {
            *result = (double)(this->GetString()[0] - '0');
            return true;
        }

        // TODO: Use GetString here instead of GetSz (need to modify DblFromHex and StrToDbl to take a length)
        for (pch = this->GetSz(); IsWhiteSpaceCharacter(*pch); pch++)
            ;
        if (pch == this->m_pszValue + len)
        {
            *result = 0;
            return true;
        }

        bool isNumericLiteral = false;
        if (*pch == '0')
        {
            const char16 *pchT = pch + 2;
            switch (pch[1])
            {
            case 'x':
            case 'X':

                *result = NumberUtilities::DblFromHex(pchT, &pch);
                isNumericLiteral = true;
                break;
            case 'o':
            case 'O':
                *result = NumberUtilities::DblFromOctal(pchT, &pch);
                isNumericLiteral = true;
                break;
            case 'b':
            case 'B':
                *result = NumberUtilities::DblFromBinary(pchT, &pch);
                isNumericLiteral = true;
                break;
            }
            if (pchT == pch && isNumericLiteral)
            {
                *result = JavascriptNumber::NaN;
                return false;
            }
        }
        if (!isNumericLiteral)
        {
            *result = NumberUtilities::StrToDbl(pch, &pch, GetScriptContext());
        }

        while (IsWhiteSpaceCharacter(*pch))
            pch++;
        if (pch != this->m_pszValue + len)
        {
            *result = JavascriptNumber::NaN;
            return false;
        }
        return true;
    }

    double JavascriptString::ToDouble()
    {
        double result;
        this->ToDouble(&result);
        return result;
    }

    bool JavascriptString::Equals(JavascriptString* aLeft, JavascriptString* aRight)
    {
        return JavascriptStringHelpers<JavascriptString>::Equals(aLeft, aRight);
    }

    //
    // LessThan implements algorithm of ES5 11.8.5 step 4
    // returns false for same string pattern
    //
    bool JavascriptString::LessThan(Var aLeft, Var aRight)
    {
        AssertMsg(VarIs<JavascriptString>(aLeft) && VarIs<JavascriptString>(aRight), "string LessThan");

        JavascriptString *leftString  = VarTo<JavascriptString>(aLeft);
        JavascriptString *rightString = VarTo<JavascriptString>(aRight);

        if (JavascriptString::strcmp(leftString, rightString) < 0)
        {
            return true;
        }
        return false;
    }

    // thisStringValue(value) abstract operation as defined in ES6.0 (Draft 25) Section 21.1.3
    BOOL JavascriptString::GetThisValueVar(Var aValue, JavascriptString** pString, ScriptContext* scriptContext)
    {
        Assert(pString);

        // 1. If Type(value) is String, return value.
        if (VarIs<JavascriptString>(aValue))
        {
            *pString = VarTo<JavascriptString>(aValue);
            return TRUE;
        }
        // 2. If Type(value) is Object and value has a [[StringData]] internal slot
        else if ( VarIs<JavascriptStringObject>(aValue))
        {
            JavascriptStringObject* pStringObj = VarTo<JavascriptStringObject>(aValue);

            // a. Let s be the value of value's [[StringData]] internal slot.
            // b. If s is not undefined, then return s.
            *pString = pStringObj->Unwrap();
            *pString = VarTo<JavascriptString>(CrossSite::MarshalVar(scriptContext,
              *pString, pStringObj->GetScriptContext()));
            return TRUE;
        }

        // 3. Throw a TypeError exception.
        // Note: We don't throw a TypeError here, choosing to return FALSE and let the caller throw the error
        return FALSE;
    }

#ifdef TAGENTRY
#undef TAGENTRY
#endif
#define TAGENTRY(name, ...) \
        Var JavascriptString::Entry##name(RecyclableObject* function, CallInfo callInfo, ...)   \
        {                                                                                       \
            PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);          \
                                                                                                \
            ARGUMENTS(args, callInfo);                                                          \
            ScriptContext* scriptContext = function->GetScriptContext();                        \
                                                                                                \
            Assert(!(callInfo.Flags & CallFlags_New));                                          \
                                                                                                \
            return StringBracketHelper(args, scriptContext, __VA_ARGS__);                       \
        }
#include "JavascriptStringTagEntries.h"
#undef TAGENTRY

    Var JavascriptString::StringBracketHelper(Arguments args, ScriptContext *scriptContext, __in_ecount(cchTag) char16 const *pszTag,
                                                charcount_t cchTag, __in_ecount_opt(cchProp) char16 const *pszProp, charcount_t cchProp)
    {
        charcount_t cchThis;
        charcount_t cchPropertyValue;
        charcount_t cchTotalChars;
        charcount_t ich;
        JavascriptString * pThis = nullptr;
        JavascriptString * pPropertyValue = nullptr;
        const char16 * propertyValueStr = nullptr;
        uint quotesCount = 0;
        const char16 quotStr[] = _u("&quot;");
        const charcount_t quotStrLen = _countof(quotStr) - 1;
        bool ES6FixesEnabled = scriptContext->GetConfig()->IsES6StringPrototypeFixEnabled();

        // Assemble the component pieces of a string tag function (ex: String.prototype.link).
        // In the general case, result is as below:
        //
        // pszProp = _u("href");
        // pszTag = _u("a");
        // pThis = VarTo<JavascriptString>(args[0]);
        // pPropertyValue = VarTo<JavascriptString>(args[1]);
        //
        // pResult = _u("<a href=\"[[pPropertyValue]]\">[[pThis]]</a>");
        //
        // cchTotalChars = 5                    // <></>
        //                 + cchTag * 2         // a
        //                 + cchProp            // href
        //                 + 4                  // _=""
        //                 + cchPropertyValue
        //                 + cchThis;
        //
        // Note: With ES6FixesEnabled, we need to escape quote characters (_u('"')) in pPropertyValue.
        // Note: Without ES6FixesEnabled, the tag and prop strings should be capitalized.

        if(args.Info.Count == 0)
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_NeedString);
        }

        if (ES6FixesEnabled)
        {
            if (!JavascriptConversion::CheckObjectCoercible(args[0], scriptContext))
            {
                JavascriptError::ThrowTypeError(scriptContext, JSERR_This_NullOrUndefined, pszTag);
            }
        }

        pThis = JavascriptOperators::TryFromVar<JavascriptString>(args[0]);
        if (!pThis)
        {
            pThis = JavascriptConversion::ToString(args[0], scriptContext);
        }

        cchThis = pThis->GetLength();
        cchTotalChars = UInt32Math::Add(cchTag, cchTag);

        // 5 is for the <></> characters
        cchTotalChars = UInt32Math::Add(cchTotalChars, 5);

        if (nullptr != pszProp)
        {
            // Need one string argument.
            if (args.Info.Count >= 2)
            {
                pPropertyValue = JavascriptOperators::TryFromVar<JavascriptString>(args[1]);
                if (!pPropertyValue)
                {
                    pPropertyValue = JavascriptConversion::ToString(args[1], scriptContext);
                }
            }
            else
            {
                pPropertyValue = scriptContext->GetLibrary()->GetUndefinedDisplayString();
            }

            cchPropertyValue = pPropertyValue->GetLength();
            propertyValueStr = pPropertyValue->GetString();

            if (ES6FixesEnabled)
            {
                // Count the number of " characters we need to escape.
                for (ich = 0; ich < cchPropertyValue; ich++)
                {
                    if (propertyValueStr[ich] == _u('"'))
                    {
                        ++quotesCount;
                    }
                }
            }

            cchTotalChars = UInt32Math::Add(cchTotalChars, cchProp);

            // 4 is for the _="" characters
            cchTotalChars = UInt32Math::Add(cchTotalChars, 4);

            if (ES6FixesEnabled)
            {
                // Account for the " escaping (&quot;)
                cchTotalChars = UInt32Math::Add(cchTotalChars, UInt32Math::Mul(quotesCount, quotStrLen)) - quotesCount;
            }
        }
        else
        {
            cchPropertyValue = 0;
            cchProp = 0;
        }
        cchTotalChars = UInt32Math::Add(cchTotalChars, cchThis);
        cchTotalChars = UInt32Math::Add(cchTotalChars, cchPropertyValue);
        if (!IsValidCharCount(cchTotalChars) || cchTotalChars < cchThis || cchTotalChars < cchPropertyValue)
        {
            Js::JavascriptError::ThrowOutOfMemoryError(scriptContext);
        }

        BufferStringBuilder builder(cchTotalChars, scriptContext);
        char16 *pResult = builder.DangerousGetWritableBuffer();

        *pResult++ = _u('<');
        for (ich = 0; ich < cchTag; ich++)
        {
            *pResult++ = ES6FixesEnabled ? pszTag[ich] : towupper(pszTag[ich]);
        }
        if (nullptr != pszProp)
        {
            *pResult++ = _u(' ');
            for (ich = 0; ich < cchProp; ich++)
            {
                *pResult++ = ES6FixesEnabled ? pszProp[ich] : towupper(pszProp[ich]);
            }
            *pResult++ = _u('=');
            *pResult++ = _u('"');

            Assert(propertyValueStr != nullptr);

            if (!ES6FixesEnabled || quotesCount == 0)
            {
                js_wmemcpy_s(pResult,
                    cchTotalChars - (pResult - builder.DangerousGetWritableBuffer() + 1),
                    propertyValueStr,
                    cchPropertyValue);

                pResult += cchPropertyValue;
            }
            else {
                for (ich = 0; ich < cchPropertyValue; ich++)
                {
                    if (propertyValueStr[ich] == _u('"'))
                    {
                        charcount_t destLengthLeft = (cchTotalChars - (charcount_t)(pResult - builder.DangerousGetWritableBuffer() + 1));

                        // Copy the quote string into result beginning at the index where the quote would appear
                        js_wmemcpy_s(pResult,
                            destLengthLeft,
                            quotStr,
                            quotStrLen);

                        // Move result ahead by the length of the quote string
                        pResult += quotStrLen;
                        // We ate one of the quotes
                        quotesCount--;

                        // We only need to check to see if we have no more quotes after eating a quote
                        if (quotesCount == 0)
                        {
                            // Skip the quote character.
                            // Note: If ich is currently the last character (cchPropertyValue-1), it becomes cchPropertyValue after incrementing.
                            // At that point, cchPropertyValue - ich == 0 so we will not increment pResult and will call memcpy for zero bytes.
                            ich++;

                            // Copy the rest from the property value string starting at the index after the last quote
                            js_wmemcpy_s(pResult,
                                destLengthLeft - quotStrLen,
                                propertyValueStr + ich,
                                cchPropertyValue - ich);

                            // Move result ahead by the length of the rest of the property string
                            pResult += (cchPropertyValue - ich);
                            break;
                        }
                    }
                    else
                    {
                        // Each non-quote character just gets copied into result string
                        *pResult++ = propertyValueStr[ich];
                    }
                }
            }

            *pResult++ = _u('"');
        }
        *pResult++ = _u('>');

        const char16 *pThisString = pThis->GetString();
        js_wmemcpy_s(pResult, cchTotalChars - (pResult - builder.DangerousGetWritableBuffer() + 1), pThisString, cchThis);
        pResult += cchThis;

        *pResult++ = _u('<');
        *pResult++ = _u('/');
        for (ich = 0; ich < cchTag; ich++)
        {
            *pResult++ = ES6FixesEnabled ? pszTag[ich] : towupper(pszTag[ich]);
        }
        *pResult++ = _u('>');

        // Assert we ended at the right place.
        AssertMsg((charcount_t)(pResult - builder.DangerousGetWritableBuffer()) == cchTotalChars, "Exceeded allocated string limit");

        return builder.ToString();
    }


    int JavascriptString::IndexOfUsingJmpTable(JmpTable jmpTable, const char16* inputStr, charcount_t len, const char16* searchStr, int searchLen, int position)
    {
        int result = -1;

        const char16 searchLast = searchStr[searchLen-1];

        uint32 lMatchedJump = searchLen;
        if (jmpTable[searchLast].shift > 0)
        {
            lMatchedJump = jmpTable[searchLast].shift;
        }

        char16 const * p = inputStr + position + searchLen-1;
        WCHAR c;
        while(p < inputStr + len)
        {
            // first character match, keep checking
            if (*p == searchLast)
            {
                if ( wmemcmp(p-searchLen+1, searchStr, searchLen) == 0 )
                {
                    break;
                }
                p += lMatchedJump;
            }
            else
            {
                c = *p;
                if ( 0 == ( c & ~0x7f ) && jmpTable[c].shift != 0 )
                {
                    p += jmpTable[c].shift;
                }
                else
                {
                    p += searchLen;
                }
            }
        }

        if (p >= inputStr+position && p < inputStr + len)
        {
            result = (int)(p - inputStr) - searchLen + 1;
        }

        return result;
    }

    int JavascriptString::LastIndexOfUsingJmpTable(JmpTable jmpTable, const char16* inputStr, charcount_t len, const char16* searchStr, charcount_t searchLen, charcount_t position)
    {
        Assert(searchLen > 0);
        const char16 searchFirst = searchStr[0];
        uint32 lMatchedJump = searchLen;
        if (jmpTable[searchFirst].shift > 0)
        {
            lMatchedJump = jmpTable[searchFirst].shift;
        }
        WCHAR c;
        char16 const * p = inputStr + min(len - searchLen, position);

        while (true)
        {
            uint32 remaining = (uint32)(p - inputStr);
            uint32 backwardOffset = 0;
            // first character match, keep checking
            if (*p == searchFirst)
            {
                if (wmemcmp(p, searchStr, searchLen) == 0)
                {
                    return (int)remaining;
                }
                backwardOffset = lMatchedJump;
            }
            else
            {
                c = *p;
                if (0 == (c & ~0x7f) && jmpTable[c].shift != 0)
                {
                    backwardOffset = jmpTable[c].shift;
                }
                else
                {
                    backwardOffset = searchLen;
                }
            }
            AssertOrFailFast(backwardOffset > 0);
            if (backwardOffset > remaining)
            {
                break;
            }
            p -= backwardOffset;
        }

        return -1;
    }

    bool JavascriptString::BuildLastCharForwardBoyerMooreTable(JmpTable jmpTable, const char16* searchStr, int searchLen)
    {
        AssertMsg(searchLen >= 1, "Table for non-empty string");
        memset(jmpTable, 0, sizeof(JmpTable));

        const char16 * p2 = searchStr + searchLen - 1;
        const char16 * const begin = searchStr;

        // Determine if we can do a partial ASCII Boyer-Moore
        while (p2 >= begin)
        {
            WCHAR c = *p2;
            if ( 0 == ( c & ~0x7f ))
            {
                if ( jmpTable[c].shift == 0 )
                {
                    jmpTable[c].shift = (uint32)(searchStr + searchLen - 1 - p2);
                }
            }
            else
            {
                return false;
            }
            p2--;
        }

        return true;
    }

    bool JavascriptString::BuildFirstCharBackwardBoyerMooreTable(JmpTable jmpTable, const char16* searchStr, int searchLen)
    {
        AssertMsg(searchLen >= 1, "Table for non-empty string");
        memset(jmpTable, 0, sizeof(JmpTable));

        const char16 * p2 = searchStr;
        const char16 * const end = searchStr + searchLen;

        // Determine if we can do a partial ASCII Boyer-Moore
        while (p2 < end)
        {
            WCHAR c = *p2;
            if ( 0 == ( c & ~0x7f ))
            {
                if ( jmpTable[c].shift == 0 )
                {
                    jmpTable[c].shift = (uint32)(p2 - searchStr);
                }
            }
            else
            {
                return false;
            }
            p2++;
        }

        return true;
    }

    // Ownership & GC lifetime record (doc/memory-management.md section 3):
    //   - Allocation domain & borrows: `FindChar16*` / `FindSubstr16*` operate purely on
    //     borrowed `const char16*` pointers into already-finalized `JavascriptString` buffers
    //     with zero heap allocations and zero GC triggers.
    //   - Caller pinning: Callers (`IndexOf`, `EntryLastIndexOf`, `strstr`,
    //     `StringReplaceLiteral`, `DoStringReplaceAll`, `StringSplitLiteral`) pin all
    //     `JavascriptString*` inputs with `ENTER_PINNED_SCOPE` across `GetString()`
    //     (which can flatten virtual strings and trigger GC) and across result allocation.
    //   - Bounds invariant: Every SIMD vector load of width W (`8`, `16`, or `32` char16s)
    //     is strictly guarded so `p + W <= end` (forward) or `p >= haystack` and
    //     `p + offset + W <= haystack + haystackLen` (reverse/2-anchor), guaranteeing
    //     zero reads before `haystack` or at/past `haystack + haystackLen`.
    static inline unsigned CountTrailingZeros32(uint32 value)
    {
        Assert(value != 0);
#if defined(_MSC_VER) && !defined(__clang__)
        unsigned long index = 0;
        _BitScanForward(&index, value);
        return static_cast<unsigned>(index);
#else
        return static_cast<unsigned>(__builtin_ctz(value));
#endif
    }

    static inline unsigned CountLeadingZeros32(uint32 value)
    {
        Assert(value != 0);
#if defined(_MSC_VER) && !defined(__clang__)
        unsigned long index = 0;
        _BitScanReverse(&index, value);
        return 31u - static_cast<unsigned>(index);
#else
        return static_cast<unsigned>(__builtin_clz(value));
#endif
    }

#if defined(CHAKRA_STRING_SEARCH_NEON)
    static inline unsigned CountTrailingZeros64(uint64 value)
    {
        Assert(value != 0);
#if defined(_MSC_VER) && !defined(__clang__)
        unsigned long index = 0;
        _BitScanForward64(&index, value);
        return static_cast<unsigned>(index);
#else
        return static_cast<unsigned>(__builtin_ctzll(value));
#endif
    }

    static inline unsigned CountLeadingZeros64(uint64 value)
    {
        Assert(value != 0);
#if defined(_MSC_VER) && !defined(__clang__)
        unsigned long index = 0;
        _BitScanReverse64(&index, value);
        return 63u - static_cast<unsigned>(index);
#else
        return static_cast<unsigned>(__builtin_clzll(value));
#endif
    }

    static inline uint64 NeonMask8(uint16x8_t cmp)
    {
        return vget_lane_u64(vreinterpret_u64_u8(vshrn_n_u16(cmp, 4)), 0);
    }
#endif

#if defined(CHAKRA_STRING_SEARCH_SSE2)
    static inline __m128i LoadChar16x8U(const char16* p)
    {
#if defined(_MSC_VER) && !defined(__clang__)
        return _mm_loadu_si128(reinterpret_cast<const __m128i*>(p));
#else
        __m128i v;
        memcpy(&v, p, sizeof(v));
        return v;
#endif
    }
#endif

    static inline bool VerifySubstrMatch(const char16* cand, const char16* needle, charcount_t needleLen)
    {
        Assert(needleLen >= 2);
        if (cand[0] != needle[0] || cand[1] != needle[1])
        {
            return false;
        }
        if (needleLen == 2)
        {
            return true;
        }
        if (needleLen <= 8)
        {
            for (charcount_t k = 2; k < needleLen; ++k)
            {
                if (cand[k] != needle[k])
                {
                    return false;
                }
            }
            return true;
        }
        return memcmp(cand + 2, needle + 2, static_cast<size_t>(needleLen - 2) * sizeof(char16)) == 0;
    }

    static inline unsigned AsciiCharRank(char16 ch)
    {
        // Approximate frequency rank (lower = rarer, 0 = non-ASCII / rarest, 255 = most common).
        static const uint8 k_AsciiFreqRank[128] = {
            0,   0,   0,   0,   0,   0,   0,   0,   0,   10,  15,  0,   0,   10,  0,   0,
            0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
            250, 5,   10,  5,   5,   5,   5,   10,  15,  15,  10,  10,  40,  20,  45,  25,
            30,  30,  25,  25,  25,  25,  25,  25,  25,  25,  20,  20,  15,  25,  15,  10,
            10,  120, 40,  70,  80,  150, 50,  50,  90,  115, 20,  30,  85,  65,  110, 115,
            55,  15,  105, 110, 130, 65,  35,  50,  20,  50,  15,  10,  10,  10,  25,  30,
            5,   180, 55,  95,  110, 220, 70,  65,  130, 175, 25,  40,  120, 85,  165, 175,
            75,  20,  160, 165, 195, 95,  45,  70,  25,  70,  20,  10,  10,  10,  5,   0
        };
        return (ch < 0x80u) ? static_cast<unsigned>(k_AsciiFreqRank[ch]) : 0u;
    }

    static inline void ChooseTwoAnchors(const char16* needle, charcount_t needleLen, charcount_t& outA1, charcount_t& outA2)
    {
        Assert(needleLen >= 2);
        if (needleLen == 2)
        {
            outA1 = 0;
            outA2 = 1;
            return;
        }

        const charcount_t scanLimit = min(needleLen, static_cast<charcount_t>(64));
        charcount_t best1 = 0;
        unsigned rank1 = AsciiCharRank(needle[0]);
        for (charcount_t k = 1; k < scanLimit; ++k)
        {
            const unsigned r = AsciiCharRank(needle[k]);
            if (r < rank1)
            {
                rank1 = r;
                best1 = k;
            }
        }
        if (needleLen > scanLimit)
        {
            const unsigned rLast = AsciiCharRank(needle[needleLen - 1]);
            if (rLast < rank1)
            {
                rank1 = rLast;
                best1 = needleLen - 1;
            }
        }

        charcount_t best2 = (best1 == 0) ? (needleLen - 1) : 0;
        unsigned rank2 = AsciiCharRank(needle[best2]);
        bool foundDifferent = (needle[best2] != needle[best1]);
        for (charcount_t k = 0; k < scanLimit; ++k)
        {
            if (k == best1 || needle[k] == needle[best1])
            {
                continue;
            }
            const unsigned r = AsciiCharRank(needle[k]);
            if (!foundDifferent || r < rank2)
            {
                foundDifferent = true;
                rank2 = r;
                best2 = k;
            }
        }
        if (needleLen > scanLimit && (needleLen - 1) != best1 && needle[needleLen - 1] != needle[best1])
        {
            const unsigned rLast = AsciiCharRank(needle[needleLen - 1]);
            if (!foundDifferent || rLast < rank2)
            {
                best2 = needleLen - 1;
            }
        }

        if (best1 <= best2)
        {
            outA1 = best1;
            outA2 = best2;
        }
        else
        {
            outA1 = best2;
            outA2 = best1;
        }
    }

    template <bool Reverse>
    static charcount_t TwoWaySearch(
        const char16* haystack,
        charcount_t haystackLen,
        const char16* needle,
        charcount_t needleLen,
        charcount_t startOrMaxPos)
    {
        Assert(needleLen >= 2);
        const charcount_t m = needleLen;
        const charcount_t hayViewLen = Reverse ? (startOrMaxPos + m) : (haystackLen - startOrMaxPos);
        if (hayViewLen < m)
        {
            return k_InvalidCharCount;
        }
        Assert(Reverse ? (hayViewLen <= haystackLen) : (startOrMaxPos <= haystackLen));

        auto getN = [needle, m](charcount_t idx) -> char16
        {
            return Reverse ? needle[m - 1 - idx] : needle[idx];
        };
        auto getH = [haystack, hayViewLen, startOrMaxPos](charcount_t idx) -> char16
        {
            return Reverse ? haystack[hayViewLen - 1 - idx] : haystack[startOrMaxPos + idx];
        };

        auto maximalSuffix = [&](bool reverseOrder, int64& outMs, charcount_t& outPeriod)
        {
            int64 ms = -1;
            int64 j = 0;
            charcount_t k = 1;
            charcount_t p = 1;
            while (j + static_cast<int64>(k) < static_cast<int64>(m))
            {
                const char16 a = getN(static_cast<charcount_t>(j + k));
                const char16 b = getN(static_cast<charcount_t>(ms + k));
                const bool lt = reverseOrder ? (a > b) : (a < b);
                if (lt)
                {
                    j += k;
                    k = 1;
                    p = static_cast<charcount_t>(j - ms);
                }
                else if (a == b)
                {
                    if (k != p)
                    {
                        ++k;
                    }
                    else
                    {
                        j += p;
                        k = 1;
                    }
                }
                else
                {
                    ms = j;
                    j = ms + 1;
                    k = 1;
                    p = 1;
                }
            }
            outMs = ms;
            outPeriod = p;
        };

        int64 ms1 = -1, ms2 = -1;
        charcount_t p1 = 1, p2 = 1;
        maximalSuffix(false, ms1, p1);
        maximalSuffix(true, ms2, p2);

        const int64 ell = (ms1 > ms2) ? ms1 : ms2;
        charcount_t per = (ms1 > ms2) ? p1 : p2;
        const charcount_t uLen = static_cast<charcount_t>(ell + 1);

        bool isPeriodic = (uLen <= per && per + uLen <= m);
        if (isPeriodic)
        {
            for (charcount_t idx = 0; idx < uLen; ++idx)
            {
                if (getN(idx) != getN(per + idx))
                {
                    isPeriodic = false;
                    break;
                }
            }
        }

        if (isPeriodic)
        {
            charcount_t j = 0;
            charcount_t memory = 0;
            while (j <= hayViewLen - m)
            {
                charcount_t i = (uLen > memory) ? uLen : memory;
                while (i < m && getN(i) == getH(j + i))
                {
                    ++i;
                }
                if (i < m)
                {
                    j += (i - uLen) + 1;
                    memory = 0;
                }
                else
                {
                    int64 k = static_cast<int64>(uLen) - 1;
                    while (k >= static_cast<int64>(memory) &&
                           getN(static_cast<charcount_t>(k)) == getH(j + static_cast<charcount_t>(k)))
                    {
                        --k;
                    }
                    if (k < static_cast<int64>(memory))
                    {
                        return Reverse ? (startOrMaxPos - j) : (startOrMaxPos + j);
                    }
                    j += per;
                    memory = m - per;
                }
            }
        }
        else
        {
            per = max(uLen, m - uLen) + 1;
            charcount_t j = 0;
            while (j <= hayViewLen - m)
            {
                charcount_t i = uLen;
                while (i < m && getN(i) == getH(j + i))
                {
                    ++i;
                }
                if (i < m)
                {
                    j += (i - uLen) + 1;
                }
                else
                {
                    int64 k = static_cast<int64>(uLen) - 1;
                    while (k >= 0 &&
                           getN(static_cast<charcount_t>(k)) == getH(j + static_cast<charcount_t>(k)))
                    {
                        --k;
                    }
                    if (k < 0)
                    {
                        return Reverse ? (startOrMaxPos - j) : (startOrMaxPos + j);
                    }
                    j += per;
                }
            }
        }

        return k_InvalidCharCount;
    }

    charcount_t JavascriptString::FindChar16Forward(const char16* haystack, charcount_t len, char16 ch, charcount_t startPos)
    {
        if (startPos >= len)
        {
            return k_InvalidCharCount;
        }

        const char16* p = haystack + startPos;
        const char16* const end = haystack + len;

#if defined(CHAKRA_STRING_SEARCH_NEON)
        const uint16x8_t vCh = vdupq_n_u16(static_cast<uint16_t>(ch));
        if (p + 8 <= end)
        {
            const uint16x8_t m0 = vceqq_u16(vld1q_u16(reinterpret_cast<const uint16_t*>(p)), vCh);
            const uint64 k0 = NeonMask8(m0);
            if (k0 != 0)
            {
                return static_cast<charcount_t>((p - haystack) + (CountTrailingZeros64(k0) >> 3));
            }
            p += 8;
        }
        while (p + 32 <= end)
        {
            const uint16_t* up = reinterpret_cast<const uint16_t*>(p);
            const uint16x8_t m0 = vceqq_u16(vld1q_u16(up), vCh);
            const uint16x8_t m1 = vceqq_u16(vld1q_u16(up + 8), vCh);
            const uint16x8_t m2 = vceqq_u16(vld1q_u16(up + 16), vCh);
            const uint16x8_t m3 = vceqq_u16(vld1q_u16(up + 24), vCh);
            const uint16x8_t mAll = vorrq_u16(vorrq_u16(m0, m1), vorrq_u16(m2, m3));
            if (vmaxvq_u32(vreinterpretq_u32_u16(mAll)) != 0)
            {
                const uint64 k0 = NeonMask8(m0);
                if (k0 != 0) return static_cast<charcount_t>((p - haystack) + (CountTrailingZeros64(k0) >> 3));
                const uint64 k1 = NeonMask8(m1);
                if (k1 != 0) return static_cast<charcount_t>((p - haystack) + 8 + (CountTrailingZeros64(k1) >> 3));
                const uint64 k2 = NeonMask8(m2);
                if (k2 != 0) return static_cast<charcount_t>((p - haystack) + 16 + (CountTrailingZeros64(k2) >> 3));
                const uint64 k3 = NeonMask8(m3);
                return static_cast<charcount_t>((p - haystack) + 24 + (CountTrailingZeros64(k3) >> 3));
            }
            p += 32;
        }
        if (p + 16 <= end)
        {
            const uint16_t* up = reinterpret_cast<const uint16_t*>(p);
            const uint16x8_t m0 = vceqq_u16(vld1q_u16(up), vCh);
            const uint16x8_t m1 = vceqq_u16(vld1q_u16(up + 8), vCh);
            const uint16x8_t mAll = vorrq_u16(m0, m1);
            if (vmaxvq_u32(vreinterpretq_u32_u16(mAll)) != 0)
            {
                const uint64 k0 = NeonMask8(m0);
                if (k0 != 0) return static_cast<charcount_t>((p - haystack) + (CountTrailingZeros64(k0) >> 3));
                const uint64 k1 = NeonMask8(m1);
                return static_cast<charcount_t>((p - haystack) + 8 + (CountTrailingZeros64(k1) >> 3));
            }
            p += 16;
        }
        if (p + 8 <= end)
        {
            const uint16x8_t m0 = vceqq_u16(vld1q_u16(reinterpret_cast<const uint16_t*>(p)), vCh);
            const uint64 k0 = NeonMask8(m0);
            if (k0 != 0)
            {
                return static_cast<charcount_t>((p - haystack) + (CountTrailingZeros64(k0) >> 3));
            }
            p += 8;
        }
#elif defined(CHAKRA_STRING_SEARCH_SSE2)
        const __m128i vCh = _mm_set1_epi16(static_cast<short>(ch));
        if (p + 8 <= end)
        {
            const int mask0 = _mm_movemask_epi8(_mm_cmpeq_epi16(LoadChar16x8U(p), vCh));
            if (mask0 != 0)
            {
                return static_cast<charcount_t>((p - haystack) + (CountTrailingZeros32(static_cast<uint32>(mask0)) >> 1));
            }
            p += 8;
        }
        while (p + 32 <= end)
        {
            const __m128i m0 = _mm_cmpeq_epi16(LoadChar16x8U(p), vCh);
            const __m128i m1 = _mm_cmpeq_epi16(LoadChar16x8U(p + 8), vCh);
            const __m128i m2 = _mm_cmpeq_epi16(LoadChar16x8U(p + 16), vCh);
            const __m128i m3 = _mm_cmpeq_epi16(LoadChar16x8U(p + 24), vCh);
            const __m128i mAll = _mm_or_si128(_mm_or_si128(m0, m1), _mm_or_si128(m2, m3));
            if (_mm_movemask_epi8(mAll) != 0)
            {
                const int mask0 = _mm_movemask_epi8(m0);
                if (mask0 != 0) return static_cast<charcount_t>((p - haystack) + (CountTrailingZeros32(static_cast<uint32>(mask0)) >> 1));
                const int mask1 = _mm_movemask_epi8(m1);
                if (mask1 != 0) return static_cast<charcount_t>((p - haystack) + 8 + (CountTrailingZeros32(static_cast<uint32>(mask1)) >> 1));
                const int mask2 = _mm_movemask_epi8(m2);
                if (mask2 != 0) return static_cast<charcount_t>((p - haystack) + 16 + (CountTrailingZeros32(static_cast<uint32>(mask2)) >> 1));
                const int mask3 = _mm_movemask_epi8(m3);
                return static_cast<charcount_t>((p - haystack) + 24 + (CountTrailingZeros32(static_cast<uint32>(mask3)) >> 1));
            }
            p += 32;
        }
        if (p + 16 <= end)
        {
            const __m128i m0 = _mm_cmpeq_epi16(LoadChar16x8U(p), vCh);
            const __m128i m1 = _mm_cmpeq_epi16(LoadChar16x8U(p + 8), vCh);
            if (_mm_movemask_epi8(_mm_or_si128(m0, m1)) != 0)
            {
                const int mask0 = _mm_movemask_epi8(m0);
                if (mask0 != 0) return static_cast<charcount_t>((p - haystack) + (CountTrailingZeros32(static_cast<uint32>(mask0)) >> 1));
                const int mask1 = _mm_movemask_epi8(m1);
                return static_cast<charcount_t>((p - haystack) + 8 + (CountTrailingZeros32(static_cast<uint32>(mask1)) >> 1));
            }
            p += 16;
        }
        if (p + 8 <= end)
        {
            const int mask0 = _mm_movemask_epi8(_mm_cmpeq_epi16(LoadChar16x8U(p), vCh));
            if (mask0 != 0)
            {
                return static_cast<charcount_t>((p - haystack) + (CountTrailingZeros32(static_cast<uint32>(mask0)) >> 1));
            }
            p += 8;
        }
#endif

        while (p < end)
        {
            if (*p == ch)
            {
                return static_cast<charcount_t>(p - haystack);
            }
            ++p;
        }
        return k_InvalidCharCount;
    }

    charcount_t JavascriptString::FindChar16Backward(const char16* haystack, charcount_t count, char16 ch)
    {
        if (count == 0)
        {
            return k_InvalidCharCount;
        }

        const char16* p = haystack + count;

#if defined(CHAKRA_STRING_SEARCH_NEON)
        const uint16x8_t vCh = vdupq_n_u16(static_cast<uint16_t>(ch));
        while (static_cast<size_t>(p - haystack) >= 32)
        {
            p -= 32;
            const uint16_t* up = reinterpret_cast<const uint16_t*>(p);
            const uint16x8_t m0 = vceqq_u16(vld1q_u16(up), vCh);
            const uint16x8_t m1 = vceqq_u16(vld1q_u16(up + 8), vCh);
            const uint16x8_t m2 = vceqq_u16(vld1q_u16(up + 16), vCh);
            const uint16x8_t m3 = vceqq_u16(vld1q_u16(up + 24), vCh);
            const uint16x8_t mAll = vorrq_u16(vorrq_u16(m0, m1), vorrq_u16(m2, m3));
            if (vmaxvq_u32(vreinterpretq_u32_u16(mAll)) != 0)
            {
                const uint64 k3 = NeonMask8(m3);
                if (k3 != 0) return static_cast<charcount_t>((p - haystack) + 24 + (7u - (CountLeadingZeros64(k3) >> 3)));
                const uint64 k2 = NeonMask8(m2);
                if (k2 != 0) return static_cast<charcount_t>((p - haystack) + 16 + (7u - (CountLeadingZeros64(k2) >> 3)));
                const uint64 k1 = NeonMask8(m1);
                if (k1 != 0) return static_cast<charcount_t>((p - haystack) + 8 + (7u - (CountLeadingZeros64(k1) >> 3)));
                const uint64 k0 = NeonMask8(m0);
                return static_cast<charcount_t>((p - haystack) + (7u - (CountLeadingZeros64(k0) >> 3)));
            }
        }
        if (static_cast<size_t>(p - haystack) >= 16)
        {
            p -= 16;
            const uint16_t* up = reinterpret_cast<const uint16_t*>(p);
            const uint16x8_t m0 = vceqq_u16(vld1q_u16(up), vCh);
            const uint16x8_t m1 = vceqq_u16(vld1q_u16(up + 8), vCh);
            if (vmaxvq_u32(vreinterpretq_u32_u16(vorrq_u16(m0, m1))) != 0)
            {
                const uint64 k1 = NeonMask8(m1);
                if (k1 != 0) return static_cast<charcount_t>((p - haystack) + 8 + (7u - (CountLeadingZeros64(k1) >> 3)));
                const uint64 k0 = NeonMask8(m0);
                return static_cast<charcount_t>((p - haystack) + (7u - (CountLeadingZeros64(k0) >> 3)));
            }
        }
        if (static_cast<size_t>(p - haystack) >= 8)
        {
            p -= 8;
            const uint16x8_t m0 = vceqq_u16(vld1q_u16(reinterpret_cast<const uint16_t*>(p)), vCh);
            const uint64 k0 = NeonMask8(m0);
            if (k0 != 0)
            {
                return static_cast<charcount_t>((p - haystack) + (7u - (CountLeadingZeros64(k0) >> 3)));
            }
        }
#elif defined(CHAKRA_STRING_SEARCH_SSE2)
        const __m128i vCh = _mm_set1_epi16(static_cast<short>(ch));
        while (static_cast<size_t>(p - haystack) >= 32)
        {
            p -= 32;
            const __m128i m0 = _mm_cmpeq_epi16(LoadChar16x8U(p), vCh);
            const __m128i m1 = _mm_cmpeq_epi16(LoadChar16x8U(p + 8), vCh);
            const __m128i m2 = _mm_cmpeq_epi16(LoadChar16x8U(p + 16), vCh);
            const __m128i m3 = _mm_cmpeq_epi16(LoadChar16x8U(p + 24), vCh);
            const __m128i mAll = _mm_or_si128(_mm_or_si128(m0, m1), _mm_or_si128(m2, m3));
            if (_mm_movemask_epi8(mAll) != 0)
            {
                const uint32 mask3 = static_cast<uint32>(_mm_movemask_epi8(m3)) & 0xFFFFu;
                if (mask3 != 0) return static_cast<charcount_t>((p - haystack) + 24 + ((31u - CountLeadingZeros32(mask3)) >> 1));
                const uint32 mask2 = static_cast<uint32>(_mm_movemask_epi8(m2)) & 0xFFFFu;
                if (mask2 != 0) return static_cast<charcount_t>((p - haystack) + 16 + ((31u - CountLeadingZeros32(mask2)) >> 1));
                const uint32 mask1 = static_cast<uint32>(_mm_movemask_epi8(m1)) & 0xFFFFu;
                if (mask1 != 0) return static_cast<charcount_t>((p - haystack) + 8 + ((31u - CountLeadingZeros32(mask1)) >> 1));
                const uint32 mask0 = static_cast<uint32>(_mm_movemask_epi8(m0)) & 0xFFFFu;
                return static_cast<charcount_t>((p - haystack) + ((31u - CountLeadingZeros32(mask0)) >> 1));
            }
        }
        if (static_cast<size_t>(p - haystack) >= 16)
        {
            p -= 16;
            const __m128i m0 = _mm_cmpeq_epi16(LoadChar16x8U(p), vCh);
            const __m128i m1 = _mm_cmpeq_epi16(LoadChar16x8U(p + 8), vCh);
            if (_mm_movemask_epi8(_mm_or_si128(m0, m1)) != 0)
            {
                const uint32 mask1 = static_cast<uint32>(_mm_movemask_epi8(m1)) & 0xFFFFu;
                if (mask1 != 0) return static_cast<charcount_t>((p - haystack) + 8 + ((31u - CountLeadingZeros32(mask1)) >> 1));
                const uint32 mask0 = static_cast<uint32>(_mm_movemask_epi8(m0)) & 0xFFFFu;
                return static_cast<charcount_t>((p - haystack) + ((31u - CountLeadingZeros32(mask0)) >> 1));
            }
        }
        if (static_cast<size_t>(p - haystack) >= 8)
        {
            p -= 8;
            const uint32 mask0 = static_cast<uint32>(_mm_movemask_epi8(_mm_cmpeq_epi16(LoadChar16x8U(p), vCh))) & 0xFFFFu;
            if (mask0 != 0)
            {
                return static_cast<charcount_t>((p - haystack) + ((31u - CountLeadingZeros32(mask0)) >> 1));
            }
        }
#endif

        while (p > haystack)
        {
            --p;
            if (*p == ch)
            {
                return static_cast<charcount_t>(p - haystack);
            }
        }
        return k_InvalidCharCount;
    }

    charcount_t JavascriptString::FindSubstr16Forward(
        const char16* haystack,
        charcount_t haystackLen,
        const char16* needle,
        charcount_t needleLen,
        charcount_t startPos)
    {
        if (needleLen == 0)
        {
            return (startPos <= haystackLen) ? startPos : k_InvalidCharCount;
        }
        if (startPos > haystackLen || needleLen > haystackLen - startPos)
        {
            return k_InvalidCharCount;
        }
        if (needleLen == 1)
        {
            return FindChar16Forward(haystack, haystackLen, needle[0], startPos);
        }

        charcount_t a1 = 0, a2 = needleLen - 1;
        ChooseTwoAnchors(needle, needleLen, a1, a2);
        const char16 c1 = needle[a1];
        const char16 c2 = needle[a2];
        const char16* const startPtr = haystack + startPos;
        const char16* const limit = haystack + (haystackLen - needleLen) + 1;
        const char16* p = startPtr;
        size_t falsePositives = 0;

#if defined(CHAKRA_STRING_SEARCH_NEON)
        const uint16x8_t vA1 = vdupq_n_u16(static_cast<uint16_t>(c1));
        const uint16x8_t vA2 = vdupq_n_u16(static_cast<uint16_t>(c2));
        while (p + 16 <= limit)
        {
            const uint16_t* u0 = reinterpret_cast<const uint16_t*>(p + a1);
            const uint16_t* u1 = reinterpret_cast<const uint16_t*>(p + a2);
            const uint16x8_t eqA = vandq_u16(vceqq_u16(vld1q_u16(u0), vA1), vceqq_u16(vld1q_u16(u1), vA2));
            const uint16x8_t eqB = vandq_u16(vceqq_u16(vld1q_u16(u0 + 8), vA1), vceqq_u16(vld1q_u16(u1 + 8), vA2));
            if (vmaxvq_u32(vreinterpretq_u32_u16(vorrq_u16(eqA, eqB))) != 0)
            {
                uint64 k0 = NeonMask8(eqA);
                while (k0 != 0)
                {
                    const unsigned lane = CountTrailingZeros64(k0) >> 3;
                    const char16* cand = p + lane;
                    if (VerifySubstrMatch(cand, needle, needleLen))
                    {
                        return static_cast<charcount_t>(cand - haystack);
                    }
                    ++falsePositives;
                    k0 &= ~(0xFFULL << (lane * 8));
                }
                uint64 k1 = NeonMask8(eqB);
                while (k1 != 0)
                {
                    const unsigned lane = CountTrailingZeros64(k1) >> 3;
                    const char16* cand = p + 8 + lane;
                    if (VerifySubstrMatch(cand, needle, needleLen))
                    {
                        return static_cast<charcount_t>(cand - haystack);
                    }
                    ++falsePositives;
                    k1 &= ~(0xFFULL << (lane * 8));
                }
                if (falsePositives > 64 && falsePositives * 8 > static_cast<size_t>(p - startPtr))
                {
                    const char16* nextStart = p + 16;
                    if (nextStart >= limit)
                    {
                        return k_InvalidCharCount;
                    }
                    return TwoWaySearch<false>(haystack, haystackLen, needle, needleLen, static_cast<charcount_t>(nextStart - haystack));
                }
            }
            p += 16;
        }
        if (p + 8 <= limit)
        {
            const uint16_t* u0 = reinterpret_cast<const uint16_t*>(p + a1);
            const uint16_t* u1 = reinterpret_cast<const uint16_t*>(p + a2);
            const uint16x8_t eqA = vandq_u16(vceqq_u16(vld1q_u16(u0), vA1), vceqq_u16(vld1q_u16(u1), vA2));
            uint64 k0 = NeonMask8(eqA);
            while (k0 != 0)
            {
                const unsigned lane = CountTrailingZeros64(k0) >> 3;
                const char16* cand = p + lane;
                if (VerifySubstrMatch(cand, needle, needleLen))
                {
                    return static_cast<charcount_t>(cand - haystack);
                }
                k0 &= ~(0xFFULL << (lane * 8));
            }
            p += 8;
        }
#elif defined(CHAKRA_STRING_SEARCH_SSE2)
        const __m128i vA1 = _mm_set1_epi16(static_cast<short>(c1));
        const __m128i vA2 = _mm_set1_epi16(static_cast<short>(c2));
        while (p + 16 <= limit)
        {
            const __m128i eqA = _mm_and_si128(_mm_cmpeq_epi16(LoadChar16x8U(p + a1), vA1), _mm_cmpeq_epi16(LoadChar16x8U(p + a2), vA2));
            const __m128i eqB = _mm_and_si128(_mm_cmpeq_epi16(LoadChar16x8U(p + a1 + 8), vA1), _mm_cmpeq_epi16(LoadChar16x8U(p + a2 + 8), vA2));
            if (_mm_movemask_epi8(_mm_or_si128(eqA, eqB)) != 0)
            {
                uint32 mask0 = static_cast<uint32>(_mm_movemask_epi8(eqA)) & 0xFFFFu;
                while (mask0 != 0)
                {
                    const unsigned lane = CountTrailingZeros32(mask0) >> 1;
                    const char16* cand = p + lane;
                    if (VerifySubstrMatch(cand, needle, needleLen))
                    {
                        return static_cast<charcount_t>(cand - haystack);
                    }
                    ++falsePositives;
                    mask0 &= ~(0x3u << (lane * 2));
                }
                uint32 mask1 = static_cast<uint32>(_mm_movemask_epi8(eqB)) & 0xFFFFu;
                while (mask1 != 0)
                {
                    const unsigned lane = CountTrailingZeros32(mask1) >> 1;
                    const char16* cand = p + 8 + lane;
                    if (VerifySubstrMatch(cand, needle, needleLen))
                    {
                        return static_cast<charcount_t>(cand - haystack);
                    }
                    ++falsePositives;
                    mask1 &= ~(0x3u << (lane * 2));
                }
                if (falsePositives > 64 && falsePositives * 8 > static_cast<size_t>(p - startPtr))
                {
                    const char16* nextStart = p + 16;
                    if (nextStart >= limit)
                    {
                        return k_InvalidCharCount;
                    }
                    return TwoWaySearch<false>(haystack, haystackLen, needle, needleLen, static_cast<charcount_t>(nextStart - haystack));
                }
            }
            p += 16;
        }
        if (p + 8 <= limit)
        {
            const __m128i eqA = _mm_and_si128(_mm_cmpeq_epi16(LoadChar16x8U(p + a1), vA1), _mm_cmpeq_epi16(LoadChar16x8U(p + a2), vA2));
            uint32 mask0 = static_cast<uint32>(_mm_movemask_epi8(eqA)) & 0xFFFFu;
            while (mask0 != 0)
            {
                const unsigned lane = CountTrailingZeros32(mask0) >> 1;
                const char16* cand = p + lane;
                if (VerifySubstrMatch(cand, needle, needleLen))
                {
                    return static_cast<charcount_t>(cand - haystack);
                }
                mask0 &= ~(0x3u << (lane * 2));
            }
            p += 8;
        }
#endif

        while (p < limit)
        {
            if (p[a1] == c1 && p[a2] == c2)
            {
                if (VerifySubstrMatch(p, needle, needleLen))
                {
                    return static_cast<charcount_t>(p - haystack);
                }
                ++falsePositives;
                if (falsePositives > 64 && falsePositives * 8 > static_cast<size_t>(p - startPtr))
                {
                    const char16* nextStart = p + 1;
                    if (nextStart >= limit)
                    {
                        return k_InvalidCharCount;
                    }
                    return TwoWaySearch<false>(haystack, haystackLen, needle, needleLen, static_cast<charcount_t>(nextStart - haystack));
                }
            }
            ++p;
        }
        return k_InvalidCharCount;
    }

    charcount_t JavascriptString::FindSubstr16Reverse(
        const char16* haystack,
        charcount_t haystackLen,
        const char16* needle,
        charcount_t needleLen,
        charcount_t maxStartPos)
    {
        if (needleLen == 0)
        {
            return min(maxStartPos, haystackLen);
        }
        if (needleLen > haystackLen)
        {
            return k_InvalidCharCount;
        }
        const charcount_t clampedMax = min(maxStartPos, haystackLen - needleLen);
        if (needleLen == 1)
        {
            return FindChar16Backward(haystack, clampedMax + 1, needle[0]);
        }

        charcount_t a1 = 0, a2 = needleLen - 1;
        ChooseTwoAnchors(needle, needleLen, a1, a2);
        const char16 c1 = needle[a1];
        const char16 c2 = needle[a2];
        const char16* const endPtr = haystack + clampedMax + 1;
        const char16* p = endPtr;
        size_t falsePositives = 0;

#if defined(CHAKRA_STRING_SEARCH_NEON)
        const uint16x8_t vA1 = vdupq_n_u16(static_cast<uint16_t>(c1));
        const uint16x8_t vA2 = vdupq_n_u16(static_cast<uint16_t>(c2));
        while (static_cast<size_t>(p - haystack) >= 16)
        {
            p -= 16;
            const uint16_t* u0 = reinterpret_cast<const uint16_t*>(p + a1);
            const uint16_t* u1 = reinterpret_cast<const uint16_t*>(p + a2);
            const uint16x8_t eqA = vandq_u16(vceqq_u16(vld1q_u16(u0), vA1), vceqq_u16(vld1q_u16(u1), vA2));
            const uint16x8_t eqB = vandq_u16(vceqq_u16(vld1q_u16(u0 + 8), vA1), vceqq_u16(vld1q_u16(u1 + 8), vA2));
            if (vmaxvq_u32(vreinterpretq_u32_u16(vorrq_u16(eqA, eqB))) != 0)
            {
                uint64 k1 = NeonMask8(eqB);
                while (k1 != 0)
                {
                    const unsigned lane = 7u - (CountLeadingZeros64(k1) >> 3);
                    const char16* cand = p + 8 + lane;
                    if (VerifySubstrMatch(cand, needle, needleLen))
                    {
                        return static_cast<charcount_t>(cand - haystack);
                    }
                    ++falsePositives;
                    k1 &= ~(0xFFULL << (lane * 8));
                }
                uint64 k0 = NeonMask8(eqA);
                while (k0 != 0)
                {
                    const unsigned lane = 7u - (CountLeadingZeros64(k0) >> 3);
                    const char16* cand = p + lane;
                    if (VerifySubstrMatch(cand, needle, needleLen))
                    {
                        return static_cast<charcount_t>(cand - haystack);
                    }
                    ++falsePositives;
                    k0 &= ~(0xFFULL << (lane * 8));
                }
                if (falsePositives > 64 && falsePositives * 8 > static_cast<size_t>(endPtr - p))
                {
                    if (p == haystack)
                    {
                        return k_InvalidCharCount;
                    }
                    return TwoWaySearch<true>(haystack, haystackLen, needle, needleLen, static_cast<charcount_t>((p - haystack) - 1));
                }
            }
        }
        if (static_cast<size_t>(p - haystack) >= 8)
        {
            p -= 8;
            const uint16_t* u0 = reinterpret_cast<const uint16_t*>(p + a1);
            const uint16_t* u1 = reinterpret_cast<const uint16_t*>(p + a2);
            const uint16x8_t eqA = vandq_u16(vceqq_u16(vld1q_u16(u0), vA1), vceqq_u16(vld1q_u16(u1), vA2));
            uint64 k0 = NeonMask8(eqA);
            while (k0 != 0)
            {
                const unsigned lane = 7u - (CountLeadingZeros64(k0) >> 3);
                const char16* cand = p + lane;
                if (VerifySubstrMatch(cand, needle, needleLen))
                {
                    return static_cast<charcount_t>(cand - haystack);
                }
                k0 &= ~(0xFFULL << (lane * 8));
            }
        }
#elif defined(CHAKRA_STRING_SEARCH_SSE2)
        const __m128i vA1 = _mm_set1_epi16(static_cast<short>(c1));
        const __m128i vA2 = _mm_set1_epi16(static_cast<short>(c2));
        while (static_cast<size_t>(p - haystack) >= 16)
        {
            p -= 16;
            const __m128i eqA = _mm_and_si128(_mm_cmpeq_epi16(LoadChar16x8U(p + a1), vA1), _mm_cmpeq_epi16(LoadChar16x8U(p + a2), vA2));
            const __m128i eqB = _mm_and_si128(_mm_cmpeq_epi16(LoadChar16x8U(p + a1 + 8), vA1), _mm_cmpeq_epi16(LoadChar16x8U(p + a2 + 8), vA2));
            if (_mm_movemask_epi8(_mm_or_si128(eqA, eqB)) != 0)
            {
                uint32 mask1 = static_cast<uint32>(_mm_movemask_epi8(eqB)) & 0xFFFFu;
                while (mask1 != 0)
                {
                    const unsigned lane = (31u - CountLeadingZeros32(mask1)) >> 1;
                    const char16* cand = p + 8 + lane;
                    if (VerifySubstrMatch(cand, needle, needleLen))
                    {
                        return static_cast<charcount_t>(cand - haystack);
                    }
                    ++falsePositives;
                    mask1 &= ~(0x3u << (lane * 2));
                }
                uint32 mask0 = static_cast<uint32>(_mm_movemask_epi8(eqA)) & 0xFFFFu;
                while (mask0 != 0)
                {
                    const unsigned lane = (31u - CountLeadingZeros32(mask0)) >> 1;
                    const char16* cand = p + lane;
                    if (VerifySubstrMatch(cand, needle, needleLen))
                    {
                        return static_cast<charcount_t>(cand - haystack);
                    }
                    ++falsePositives;
                    mask0 &= ~(0x3u << (lane * 2));
                }
                if (falsePositives > 64 && falsePositives * 8 > static_cast<size_t>(endPtr - p))
                {
                    if (p == haystack)
                    {
                        return k_InvalidCharCount;
                    }
                    return TwoWaySearch<true>(haystack, haystackLen, needle, needleLen, static_cast<charcount_t>((p - haystack) - 1));
                }
            }
        }
        if (static_cast<size_t>(p - haystack) >= 8)
        {
            p -= 8;
            const __m128i eqA = _mm_and_si128(_mm_cmpeq_epi16(LoadChar16x8U(p + a1), vA1), _mm_cmpeq_epi16(LoadChar16x8U(p + a2), vA2));
            uint32 mask0 = static_cast<uint32>(_mm_movemask_epi8(eqA)) & 0xFFFFu;
            while (mask0 != 0)
            {
                const unsigned lane = (31u - CountLeadingZeros32(mask0)) >> 1;
                const char16* cand = p + lane;
                if (VerifySubstrMatch(cand, needle, needleLen))
                {
                    return static_cast<charcount_t>(cand - haystack);
                }
                mask0 &= ~(0x3u << (lane * 2));
            }
        }
#endif

        while (p > haystack)
        {
            --p;
            if (p[a1] == c1 && p[a2] == c2)
            {
                if (VerifySubstrMatch(p, needle, needleLen))
                {
                    return static_cast<charcount_t>(p - haystack);
                }
                ++falsePositives;
                if (falsePositives > 64 && falsePositives * 8 > static_cast<size_t>(endPtr - p))
                {
                    if (p == haystack)
                    {
                        return k_InvalidCharCount;
                    }
                    return TwoWaySearch<true>(haystack, haystackLen, needle, needleLen, static_cast<charcount_t>((p - haystack) - 1));
                }
            }
        }
        return k_InvalidCharCount;
    }

    uint JavascriptString::strstr(JavascriptString *string, JavascriptString *substring, bool useBoyerMoore, uint start)
    {
        UNREFERENCED_PARAMETER(useBoyerMoore);

        const uint stringLenOrig = string->GetLength();
        const uint substringLen = substring->GetLength();
        if (start > stringLenOrig || substringLen > stringLenOrig - start)
        {
            return (uint)-1;
        }
        if (substringLen == 0)
        {
            // Preserve legacy strstr contract: empty needle returns 0 when start <= stringLenOrig.
            return 0;
        }

        uint result = (uint)-1;
        ENTER_PINNED_SCOPE(JavascriptString, pinnedString);
        ENTER_PINNED_SCOPE(JavascriptString, pinnedSubstring);
        pinnedString = string;
        pinnedSubstring = substring;

        const char16* stringOrig = pinnedString->GetString();
        const char16* substringSz = pinnedSubstring->GetString();
        const charcount_t found = (substringLen == 1)
            ? FindChar16Forward(stringOrig, stringLenOrig, substringSz[0], start)
            : FindSubstr16Forward(stringOrig, stringLenOrig, substringSz, substringLen, start);
        if (found != k_InvalidCharCount)
        {
            result = found;
        }

        LEAVE_PINNED_SCOPE();
        LEAVE_PINNED_SCOPE();
        return result;
    }

    int JavascriptString::strcmp(JavascriptString *string1, JavascriptString *string2)
    {
        uint string1Len = string1->GetLength();
        uint string2Len = string2->GetLength();

        // We want to pin the strings string1 and string2 because flattening of any of these strings could cause a GC and result in the other string getting collected if it was optimized
        // away by the compiler. We would normally have called the EnterPinnedScope/LeavePinnedScope methods here but it adds extra call instructions to the assembly code. As Equals
        // methods could get called a lot of times this can show up as regressions in benchmarks.
        volatile Js::JavascriptString** keepAliveString1 = (volatile Js::JavascriptString**)& string1;
        volatile Js::JavascriptString** keepAliveString2 = (volatile Js::JavascriptString**)& string2;
        auto keepAliveLambda = [&]() {
            UNREFERENCED_PARAMETER(keepAliveString1);
            UNREFERENCED_PARAMETER(keepAliveString2);
        };
        int result = wmemcmp(string1->GetString(), string2->GetString(), min(string1Len, string2Len));

        return (result == 0) ? (int)(string1Len - string2Len) : result;
    }

    /*static*/ charcount_t JavascriptString::SafeSzSize(charcount_t cch)
    {
        // JavascriptString::MaxCharLength is valid; however, we are incrementing below by 1 and want to make sure we aren't overflowing
        // Nor going outside of valid range.
        if (cch >= JavascriptString::MaxCharLength)
        {
            Throw::OutOfMemory();
        }

        // Compute cch + 1, checking for overflow
        ++cch;

        return cch;
    }

    charcount_t JavascriptString::SafeSzSize() const
    {
        return SafeSzSize(GetLength());
    }

    /*static*/ __ecount(length+1) char16* JavascriptString::AllocateLeafAndCopySz(_In_ Recycler* recycler, __in_ecount(length) const char16* content, charcount_t length)
    {
        // Note: Intentionally not using SafeSzSize nor hoisting common
        // sub-expression "length + 1" into a local variable otherwise
        // Prefast gets confused and cannot track buffer's length.

        // JavascriptString::MaxCharLength is valid; however, we are incrementing below by 1 and want to make sure we aren't overflowing
        // Nor going outside of valid range.
        if (length >= JavascriptString::MaxCharLength)
        {
            Throw::OutOfMemory();
        }

        charcount_t bufLen = length + 1;
        // Allocate recycler memory to store the string plus a terminating NUL
        char16* buffer = RecyclerNewArrayLeaf(recycler, char16, bufLen);
        js_wmemcpy_s(buffer, bufLen, content, length);
        buffer[length] = _u('\0');

        return buffer;
    }

    /*static*/ __ecount(length+1) char16* JavascriptString::AllocateAndCopySz(_In_ ArenaAllocator* arena, __in_ecount(length) const char16* content, charcount_t length)
    {
        // Note: Intentionally not using SafeSzSize nor hoisting common
        // sub-expression "length + 1" into a local variable otherwise
        // Prefast gets confused and cannot track buffer's length.

        // JavascriptString::MaxCharLength is valid; however, we are incrementing below by 1 and want to make sure we aren't overflowing
        // Nor going outside of valid range.
        if (length >= JavascriptString::MaxCharLength)
        {
            Throw::OutOfMemory();
        }

        // Allocate arena memory to store the string plus a terminating NUL
        char16* buffer = AnewArray(arena, char16, length + 1);
        js_wmemcpy_s(buffer, length + 1, content, length);
        buffer[length] = _u('\0');

        return buffer;
    }

    RecyclableObject * JavascriptString::CloneToScriptContext(ScriptContext* requestContext)
    {
        return JavascriptString::NewWithBuffer(this->GetSz(), this->GetLength(), requestContext);
    }

    charcount_t JavascriptString::ConvertToIndex(Var varIndex, ScriptContext *scriptContext)
    {
        if (TaggedInt::Is(varIndex))
        {
            return TaggedInt::ToInt32(varIndex);
        }
        return NumberUtilities::LwFromDblNearest(JavascriptConversion::ToInteger(varIndex, scriptContext));
    }

    char16* JavascriptString::GetNormalizedString(PlatformAgnostic::UnicodeText::NormalizationForm form, ArenaAllocator* tempAllocator, charcount_t& sizeOfNormalizedStringWithoutNullTerminator)
    {
        using namespace PlatformAgnostic;

        ScriptContext* scriptContext = this->GetScriptContext();
        if (this->GetLength() == 0)
        {
            sizeOfNormalizedStringWithoutNullTerminator = 0;
            return nullptr;
        }

        // IMPORTANT: Implementation Notes
        // Normalize string estimates the required size of the buffer based on averages and other data.
        // It is very hard to get a precise size from an input string without expanding/contracting it on the buffer.
        // It is estimated that the maximum size the string after an NFC is 6x the input length, and 18x for NFD. This approach isn't very feasible as well.
        // The approach taken is based on the simple example in the MSDN article.
        //  - Loop until the return value is either an error (apart from insufficient buffer size), or success.
        //  - Each time recreate a temporary buffer based on the last guess.
        //  - When creating the JS string, use the positive return value and copy the buffer across.
        // Design choice for "guesses" comes from data Windows collected; and in most cases the loop will not iterate more than 2 times.

        Assert(!UnicodeText::IsNormalizedString(form, this->GetSz(), this->GetLength()));

        //Get the first size estimate
        UnicodeText::ApiError error;
        int32 sizeEstimate = UnicodeText::NormalizeString(form, this->GetSz(), this->GetLength() + 1, nullptr, 0, &error);
        char16 *tmpBuffer = nullptr;
        //Loop while the size estimate is bigger than 0
        while (error == UnicodeText::ApiError::InsufficientBuffer)
        {
            tmpBuffer = AnewArray(tempAllocator, char16, sizeEstimate);
            sizeEstimate = UnicodeText::NormalizeString(form, this->GetSz(), this->GetLength() + 1, tmpBuffer, sizeEstimate, &error);

            // Success, sizeEstimate is the exact size including the null terminator
            if (sizeEstimate > 0)
            {
                sizeOfNormalizedStringWithoutNullTerminator = sizeEstimate - 1;
                return tmpBuffer;
            }

            // Anything less than 0, we have an error, flip sizeEstimate now. As both times we need to use it, we need positive anyways.
            sizeEstimate *= -1;

        }

        switch (error)
        {
            case UnicodeText::ApiError::InvalidParameter:
                //some invalid parameter, coding error
                AssertMsg(false, "Invalid Parameter- check pointers passed to NormalizeString");
                JavascriptError::ThrowRangeError(scriptContext, JSERR_FailedToNormalize);
                break;
            case UnicodeText::ApiError::InvalidUnicodeText:
                //the value returned is the negative index of an invalid unicode character
                JavascriptError::ThrowRangeErrorVar(scriptContext, JSERR_InvalidUnicodeCharacter, sizeEstimate);
                break;
            case UnicodeText::ApiError::NoError:
                //The actual size of the output string is zero.
                //Theoretically only empty input string should produce this, which is handled above, thus the code path should not be hit.
                AssertMsg(false, "This code path should not be hit, empty string case is handled above. Perhaps a false error (sizeEstimate <= 0; but lastError == 0; ERROR_SUCCESS and NO_ERRROR == 0)");
                sizeOfNormalizedStringWithoutNullTerminator = 0;
                return nullptr; // scriptContext->GetLibrary()->GetEmptyString();
                break;
            default:
                AssertMsg(false, "Unknown error");
                JavascriptError::ThrowRangeError(scriptContext, JSERR_FailedToNormalize);
                break;
        }
    }

    void JavascriptString::InstantiateForceInlinedMembers()
    {
        // Force-inlined functions defined in a translation unit need a reference from an extern non-force-inlined function in
        // the same translation unit to force an instantiation of the force-inlined function. Otherwise, if the force-inlined
        // function is not referenced in the same translation unit, it will not be generated and the linker is not able to find
        // the definition to inline the function in other translation units.
        Assert(false);

        JavascriptString *const s = nullptr;

        s->ConcatDestructive(nullptr);
    }

    JavascriptString *
    JavascriptString::Concat3(JavascriptString * pstLeft, JavascriptString * pstCenter, JavascriptString * pstRight)
    {
        ConcatStringMulti * concatString = ConcatStringMulti::New(3, pstLeft, pstCenter, pstLeft->GetScriptContext());
        concatString->SetItem(2, pstRight);
        return concatString;
    }

    PropertyQueryFlags JavascriptString::HasPropertyQuery(PropertyId propertyId, _Inout_opt_ PropertyValueInfo* info)
    {
        if (propertyId == PropertyIds::length)
        {
            return PropertyQueryFlags::Property_Found;
        }
        ScriptContext* scriptContext = GetScriptContext();
        charcount_t index;
        if (scriptContext->IsNumericPropertyId(propertyId, &index))
        {
            if (index < this->GetLength())
            {
                return PropertyQueryFlags::Property_Found;
            }
        }
        return PropertyQueryFlags::Property_NotFound;
    }

    BOOL JavascriptString::IsEnumerable(PropertyId propertyId)
    {
        ScriptContext* scriptContext = GetScriptContext();
        charcount_t index;
        if (scriptContext->IsNumericPropertyId(propertyId, &index))
        {
            if (index < this->GetLength())
            {
                return true;
            }
        }
        return false;
    }

    PropertyQueryFlags JavascriptString::GetPropertyQuery(Var originalInstance, PropertyId propertyId, Var* value, PropertyValueInfo* info, ScriptContext* requestContext)
    {
        return JavascriptConversion::BooleanToPropertyQueryFlags(GetPropertyBuiltIns(propertyId, value, requestContext));
    }
    PropertyQueryFlags JavascriptString::GetPropertyQuery(Var originalInstance, JavascriptString* propertyNameString, Var* value, PropertyValueInfo* info, ScriptContext* requestContext)
    {
        PropertyRecord const* propertyRecord;
        this->GetScriptContext()->FindPropertyRecord(propertyNameString, &propertyRecord);

        if (propertyRecord != nullptr && GetPropertyBuiltIns(propertyRecord->GetPropertyId(), value, requestContext))
        {
            return PropertyQueryFlags::Property_Found;
        }

        *value = requestContext->GetMissingPropertyResult();
        return PropertyQueryFlags::Property_NotFound;
    }
    bool JavascriptString::GetPropertyBuiltIns(PropertyId propertyId, Var* value, ScriptContext* requestContext)
    {
        if (propertyId == PropertyIds::length)
        {
            *value = JavascriptNumber::ToVar(this->GetLength(), requestContext);
            return true;
        }

        *value = requestContext->GetMissingPropertyResult();
        return false;
    }
    PropertyQueryFlags JavascriptString::GetPropertyReferenceQuery(Var originalInstance, PropertyId propertyId, Var* value, PropertyValueInfo* info, ScriptContext* requestContext)
    {
        return JavascriptString::GetPropertyQuery(originalInstance, propertyId, value, info, requestContext);
    }

    BOOL JavascriptString::SetItem(uint32 index, Var value, PropertyOperationFlags propertyOperationFlags)
    {
        if (this->HasItemAt(index))
        {
            JavascriptError::ThrowCantAssignIfStrictMode(propertyOperationFlags, this->GetScriptContext());

            return FALSE;
        }

        return __super::SetItem(index, value, propertyOperationFlags);
    }

    BOOL JavascriptString::DeleteItem(uint32 index, PropertyOperationFlags propertyOperationFlags)
    {
        if (this->HasItemAt(index))
        {
            JavascriptError::ThrowCantDeleteIfStrictMode(propertyOperationFlags, this->GetScriptContext(), TaggedInt::ToString(index, this->GetScriptContext())->GetString());

            return FALSE;
        }

        return __super::DeleteItem(index, propertyOperationFlags);
    }

    PropertyQueryFlags JavascriptString::HasItemQuery(uint32 index)
    {
        return JavascriptConversion::BooleanToPropertyQueryFlags(this->HasItemAt(index));
    }

    PropertyQueryFlags JavascriptString::GetItemQuery(Var originalInstance, uint32 index, Var* value, ScriptContext* requestContext)
    {
        // String should always be marshalled to the current context
        Assert(requestContext == this->GetScriptContext());
        return JavascriptConversion::BooleanToPropertyQueryFlags(this->GetItemAt(index, value));
    }

    PropertyQueryFlags JavascriptString::GetItemReferenceQuery(Var originalInstance, uint32 index, Var* value, ScriptContext* requestContext)
    {
        // String should always be marshalled to the current context
        return JavascriptConversion::BooleanToPropertyQueryFlags(this->GetItemAt(index, value));
    }

    BOOL JavascriptString::GetEnumerator(JavascriptStaticEnumerator * enumerator, EnumeratorFlags flags, ScriptContext* requestContext, EnumeratorCache * enumeratorCache)
    {
        return enumerator->Initialize(
            RecyclerNew(GetScriptContext()->GetRecycler(), JavascriptStringEnumerator, this, requestContext),
            nullptr, nullptr, flags, requestContext, enumeratorCache);
    }

    BOOL JavascriptString::DeleteProperty(PropertyId propertyId, PropertyOperationFlags propertyOperationFlags)
    {
        if (propertyId == PropertyIds::length)
        {
            JavascriptError::ThrowCantDeleteIfStrictMode(propertyOperationFlags, this->GetScriptContext(), this->GetScriptContext()->GetPropertyName(propertyId)->GetBuffer());

            return FALSE;
        }
        return __super::DeleteProperty(propertyId, propertyOperationFlags);
    }

    BOOL JavascriptString::DeleteProperty(JavascriptString *propertyNameString, PropertyOperationFlags propertyOperationFlags)
    {
        if (BuiltInPropertyRecords::length.Equals(propertyNameString))
        {
            JavascriptError::ThrowCantDeleteIfStrictMode(propertyOperationFlags, this->GetScriptContext(), propertyNameString->GetString());

            return FALSE;
        }
        return __super::DeleteProperty(propertyNameString, propertyOperationFlags);
    }

    BOOL JavascriptString::GetDiagValueString(StringBuilder<ArenaAllocator>* stringBuilder, ScriptContext* requestContext)
    {
        stringBuilder->Append(_u('"'));
        stringBuilder->Append(this->GetString(), this->GetLength());
        stringBuilder->Append(_u('"'));
        return TRUE;
    }

    BOOL JavascriptString::GetDiagTypeString(StringBuilder<ArenaAllocator>* stringBuilder, ScriptContext* requestContext)
    {
        stringBuilder->AppendCppLiteral(_u("String"));
        return TRUE;
    }

    RecyclableObject* JavascriptString::ToObject(ScriptContext * requestContext)
    {
        return requestContext->GetLibrary()->CreateStringObject(this);
    }

    Var JavascriptString::GetTypeOfString(ScriptContext * requestContext)
    {
        return requestContext->GetLibrary()->GetStringTypeDisplayString();
    }

    /* static */
    template <typename T>
    bool JavascriptStringHelpers<T>::Equals(T* aLeft, T* aRight)
    {
        if (aLeft == aRight) return true;

        // methods could get called a lot of times this can show up as regressions in benchmarks.
        volatile T** keepAliveLeftString = (volatile T**)& aLeft;
        volatile T** keepAliveRightString = (volatile T**)& aRight;
        auto keepAliveLambda = [&]() {
            UNREFERENCED_PARAMETER(keepAliveLeftString);
            UNREFERENCED_PARAMETER(keepAliveRightString);
        };

        if (aLeft->GetLength() != aRight->GetLength())
        {
            return false;
        }

        return JsUtil::CharacterBuffer<char16>::StaticEquals(aLeft->GetString(), aRight->GetString(), aLeft->GetLength());
    }

#if ENABLE_NATIVE_CODEGEN
    template bool JavascriptStringHelpers<JITJavascriptString>::Equals(JITJavascriptString* aLeft, JITJavascriptString* aRight);
#endif

}
