//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#include "RuntimeLibraryPch.h"
#include "Library/TemporalShared.h"
#include "Library/TemporalInstant.h"
#include "Library/TemporalDuration.h"
#include "Library/TemporalPlainTime.h"
#include "Library/TemporalPlainDate.h"
#include "Library/TemporalPlainDateTime.h"
#include "Library/TemporalZonedDateTime.h"
#ifdef INTL_ICU
#include "PlatformAgnostic/ChakraICU.h"
// Guard against ChakraCore SAL macro `#define __valid` colliding with
// GCC 14 libstdc++ `<bits/parse_numbers.h>` pulled in by `<thread>`.
#pragma push_macro("__valid")
#undef __valid
#include <atomic>
#include <thread>
#pragma pop_macro("__valid")
#endif
#ifndef _WIN32
#include <time.h>
#endif
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>

// Ownership record (doc/memory-management.md section 3):
//
// Resource / creation call:   TemporalState (base of TemporalInstantState and future Temporal
//                             internal-slot payloads), call-local ScopedAsciiString scratch
//                             buffers, and call-local ICU4C handles (ScopedUEnumeration,
//                             ScopedUCalendar) under INTL_ICU.
// Domain / allocator:         Recycler heap (RecyclerNewLeaf for pure-POD TemporalState;
//                             RecyclerNewWithBarrier for TemporalZonedDateTimeState) for
//                             TemporalState attached via InternalPropertyIds::HiddenObject.
//                             ScopedAsciiString uses a 256-byte stack buffer with RAII
//                             NoCheckHeapNewArray / NoCheckHeapDeleteArray overflow.
//                             ICU4C handles live in the ICU library heap and are strictly
//                             call-local stack-RAII (ScopedUEnumeration / ScopedUCalendar).
//                             Under INTL_ICU, gIanaZoneTable is a bounded fixed-size static .bss
//                             table (1024 entries x 128B, zero heap allocation, zero exit
//                             destructor) published once via acquire/release std::atomic<int>.
// Physical base / release:    TemporalInstantState has no native handles and is reclaimed
//                             directly by Recycler leaf sweep. ScopedAsciiString frees any heap
//                             overflow buffer in ~ScopedAsciiString(). ICU handles close
//                             deterministically in ~ScopedICUObject().
// Logical / borrowed views:   No raw string pointer, scratch buffer, or ICU handle survives
//                             across user-visible JS coercions or GC allocations. All JS option
//                             reads and ToString/ToNumber/ToBigInt coercions complete before
//                             acquiring any ICU handle or constructing formatted output.
// Owner / transfer point:     TemporalState ownership transfers to the owning DynamicObject via
//                             SetInternalProperty(InternalPropertyIds::HiddenObject).
// Borrow invalidation:        TryGetRawState / TryGetAnyState validate HiddenObject through the
//                             common HiddenObjectState base (magic + HiddenObjectStateDomain::
//                             Temporal) before static_cast<TemporalState*>, eliminating strict-
//                             aliasing/vptr UB across IntlModernState and TemporalState.
// Reentrancy:                 OrdinaryCreateFromConstructor, GetOptionsObject, GetStringOption,
//                             GetRoundingIncrementOption, GetTemporalFractionalSecondDigitOption,
//                             and ParseDurationLikeArgument execute user getters/coercions while
//                             holding no native handles or borrowed raw views.
// Thread / context:           Owning ScriptContext thread only.
// Bounds / exhaustion:        ScopedAsciiString checks allocation overflow and maps OOM to
//                             ThrowOutOfMemoryError; ICU U_MEMORY_ALLOCATION_ERROR maps to
//                             ThrowOutOfMemoryError. 128-bit epoch/duration arithmetic checks
//                             bounds explicitly before conversion or publication.
// Tests:                      test/Temporal/temporal_t1_instant.js (under -CollectGarbage,
//                             -intl-, ASan, UBSan, FullJIT) and Test262 Date.prototype.
//                             toTemporalInstant, Temporal, Temporal.Now, Temporal.Instant suites.

namespace Js
{
    namespace Temporal
    {
        namespace
        {
            static const int gTemporalStateSentinel = 0;

            inline bool IsAsciiDigit(char ch)
            {
                return ch >= '0' && ch <= '9';
            }

            inline bool IsAsciiAlpha(char ch)
            {
                return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z');
            }

            inline bool IsAsciiLower(char ch)
            {
                return ch >= 'a' && ch <= 'z';
            }

            inline bool IsAsciiAlnum(char ch)
            {
                return IsAsciiAlpha(ch) || IsAsciiDigit(ch);
            }

            inline char ToAsciiLower(char ch)
            {
                return (ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch + ('a' - 'A')) : ch;
            }

            bool AsciiEqualsIgnoreCase(const char* a, size_t aLen, const char* b, size_t bLen)
            {
                if (aLen != bLen)
                {
                    return false;
                }
                for (size_t i = 0; i < aLen; ++i)
                {
                    if (ToAsciiLower(a[i]) != ToAsciiLower(b[i]))
                    {
                        return false;
                    }
                }
                return true;
            }

            bool StringEqualsLiteral(JavascriptString* str, const char16* lit)
            {
                if (str == nullptr || lit == nullptr)
                {
                    return false;
                }
                size_t litLen = wcslen(lit);
                return static_cast<size_t>(str->GetLength()) == litLen &&
                    wmemcmp(str->GetString(), lit, litLen) == 0;
            }

            bool ParseExactDigits(const char* s, size_t len, size_t pos, size_t count, int32* outVal)
            {
                if (pos + count > len)
                {
                    return false;
                }
                int32 v = 0;
                for (size_t i = 0; i < count; ++i)
                {
                    char ch = s[pos + i];
                    if (!IsAsciiDigit(ch))
                    {
                        return false;
                    }
                    v = v * 10 + (ch - '0');
                }
                *outVal = v;
                return true;
            }

            bool ParseFractionNanoseconds(const char* s, size_t len, size_t& pos, int32* outNs)
            {
                if (pos >= len || (s[pos] != '.' && s[pos] != ','))
                {
                    return false;
                }
                size_t start = pos + 1;
                size_t i = start;
                while (i < len && IsAsciiDigit(s[i]))
                {
                    ++i;
                }
                size_t digits = i - start;
                if (digits < 1 || digits > 9)
                {
                    return false;
                }
                int32 ns = 0;
                for (size_t k = 0; k < digits; ++k)
                {
                    ns = ns * 10 + (s[start + k] - '0');
                }
                for (size_t k = digits; k < 9; ++k)
                {
                    ns *= 10;
                }
                pos = i;
                *outNs = ns;
                return true;
            }

            bool ParseUtcOffsetAt(
                const char* s,
                size_t len,
                size_t& pos,
                bool allowSubMinute,
                Int128* outOffsetNs,
                bool* outHadSubMinute)
            {
                if (pos >= len || (s[pos] != '+' && s[pos] != '-'))
                {
                    return false;
                }
                int sign = (s[pos] == '-') ? -1 : 1;
                size_t p = pos + 1;

                int32 hh = 0;
                if (!ParseExactDigits(s, len, p, 2, &hh) || hh > 23)
                {
                    return false;
                }
                p += 2;

                int32 mm = 0;
                int32 ss = 0;
                int32 fracNs = 0;
                bool hadSubMinute = false;
                bool hasColon = false;
                bool hasMinutes = false;

                if (p < len && s[p] == ':')
                {
                    hasColon = true;
                    ++p;
                    if (!ParseExactDigits(s, len, p, 2, &mm) || mm > 59)
                    {
                        return false;
                    }
                    p += 2;
                    hasMinutes = true;
                }
                else if (p < len && IsAsciiDigit(s[p]))
                {
                    if (!ParseExactDigits(s, len, p, 2, &mm) || mm > 59)
                    {
                        return false;
                    }
                    p += 2;
                    hasMinutes = true;
                }

                if (hasMinutes && allowSubMinute)
                {
                    bool hasSeconds = false;
                    if (hasColon && p < len && s[p] == ':')
                    {
                        ++p;
                        if (!ParseExactDigits(s, len, p, 2, &ss) || ss > 59)
                        {
                            return false;
                        }
                        p += 2;
                        hasSeconds = true;
                        hadSubMinute = true;
                    }
                    else if (!hasColon && p < len && IsAsciiDigit(s[p]))
                    {
                        if (!ParseExactDigits(s, len, p, 2, &ss) || ss > 59)
                        {
                            return false;
                        }
                        p += 2;
                        hasSeconds = true;
                        hadSubMinute = true;
                    }

                    if (hasSeconds && p < len && (s[p] == '.' || s[p] == ','))
                    {
                        if (!ParseFractionNanoseconds(s, len, p, &fracNs))
                        {
                            return false;
                        }
                    }
                }

                Int128 mag = static_cast<Int128>(hh) * kNsPerHour +
                    static_cast<Int128>(mm) * kNsPerMinute +
                    static_cast<Int128>(ss) * kNsPerSecond +
                    static_cast<Int128>(fracNs);
                pos = p;
                *outOffsetNs = (sign < 0) ? -mag : mag;
                if (outHadSubMinute != nullptr)
                {
                    *outHadSubMinute = hadSubMinute;
                }
                return true;
            }

            bool IsValidTzLeadingChar(char ch)
            {
                return IsAsciiAlpha(ch) || ch == '.' || ch == '_';
            }

            bool IsValidTzChar(char ch)
            {
                return IsAsciiAlnum(ch) || ch == '.' || ch == '_' || ch == '+' || ch == '-';
            }

            bool IsValidAnnotationKey(const char* s, size_t len)
            {
                if (len == 0 || !(IsAsciiLower(s[0]) || s[0] == '_'))
                {
                    return false;
                }
                for (size_t i = 1; i < len; ++i)
                {
                    char ch = s[i];
                    if (!(IsAsciiLower(ch) || IsAsciiDigit(ch) || ch == '_' || ch == '-'))
                    {
                        return false;
                    }
                }
                return true;
            }

            bool IsValidAnnotationValue(const char* s, size_t len)
            {
                if (len == 0)
                {
                    return false;
                }
                size_t pos = 0;
                while (pos < len)
                {
                    size_t start = pos;
                    while (pos < len && s[pos] != '-')
                    {
                        if (!IsAsciiAlnum(s[pos]))
                        {
                            return false;
                        }
                        ++pos;
                    }
                    if (pos == start)
                    {
                        return false;
                    }
                    if (pos < len)
                    {
                        ++pos;
                        if (pos == len)
                        {
                            return false;
                        }
                    }
                }
                return true;
            }

#ifdef INTL_ICU
            // Non-IANA legacy 3-letter ICU timezone aliases from icu4c/source/tools/tzcode/icuzones.
            static const char* const gExcludedNonIanaZones[] = {
                "ACT", "AET", "AGT", "ART", "AST", "BET", "BST", "CAT", "CNT", "CST",
                "CTT", "EAT", "ECT", "IET", "IST", "JST", "MIT", "NET", "NST", "PLT",
                "PNT", "PRT", "PST", "SST", "VST", "Etc/Unknown", "Factory"
            };

            struct CldrToIanaEntry
            {
                const char* cldr;
                const char* iana;
            };

            static const CldrToIanaEntry gCldrToIanaPrimary[] = {
                { "Africa/Asmera", "Africa/Asmara" },
                { "America/Buenos_Aires", "America/Argentina/Buenos_Aires" },
                { "America/Catamarca", "America/Argentina/Catamarca" },
                { "America/Coral_Harbour", "America/Atikokan" },
                { "America/Cordoba", "America/Argentina/Cordoba" },
                { "America/Godthab", "America/Nuuk" },
                { "America/Indianapolis", "America/Indiana/Indianapolis" },
                { "America/Jujuy", "America/Argentina/Jujuy" },
                { "America/Louisville", "America/Kentucky/Louisville" },
                { "America/Mendoza", "America/Argentina/Mendoza" },
                { "America/Santa_Isabel", "America/Tijuana" },
                { "Asia/Calcutta", "Asia/Kolkata" },
                { "Asia/Katmandu", "Asia/Kathmandu" },
                { "Asia/Rangoon", "Asia/Yangon" },
                { "Asia/Saigon", "Asia/Ho_Chi_Minh" },
                { "Atlantic/Faeroe", "Atlantic/Faroe" },
                { "CST6CDT", "America/Chicago" },
                { "EST5EDT", "America/New_York" },
                { "Europe/Kiev", "Europe/Kyiv" },
                { "MST7MDT", "America/Denver" },
                { "PST8PDT", "America/Los_Angeles" },
                { "Pacific/Enderbury", "Pacific/Kanton" },
                { "Pacific/Ponape", "Pacific/Pohnpei" },
                { "Pacific/Truk", "Pacific/Chuuk" },
            };

            void CheckIcuOom(UErrorCode status, ScriptContext* scriptContext)
            {
                if (status == U_MEMORY_ALLOCATION_ERROR)
                {
                    JavascriptError::ThrowOutOfMemoryError(scriptContext);
                }
            }

            bool IsExcludedNonIanaZone(const char* s, size_t len)
            {
                if (len >= 8 && AsciiEqualsIgnoreCase(s, 8, "SystemV/", 8))
                {
                    return true;
                }
                for (size_t i = 0; i < _countof(gExcludedNonIanaZones); ++i)
                {
                    const char* ex = gExcludedNonIanaZones[i];
                    if (AsciiEqualsIgnoreCase(s, len, ex, strlen(ex)))
                    {
                        return true;
                    }
                }
                return false;
            }
#endif // INTL_ICU

            bool ParseRfc9557Annotations(
                const char* str,
                size_t len,
                size_t& pos,
                ParsedISODateTime* outParsed)
            {
                bool seenKeyValueAnnotation = false;
                int calendarCount = 0;
                bool anyCalendarCritical = false;

                while (pos < len && str[pos] == '[')
                {
                    ++pos;
                    bool critical = false;
                    if (pos < len && str[pos] == '!')
                    {
                        critical = true;
                        ++pos;
                    }

                    size_t contentStart = pos;
                    size_t eqPos = static_cast<size_t>(-1);
                    while (pos < len && str[pos] != ']')
                    {
                        if (str[pos] == '[' || str[pos] == '!')
                        {
                            return false;
                        }
                        if (str[pos] == '=' && eqPos == static_cast<size_t>(-1))
                        {
                            eqPos = pos;
                        }
                        ++pos;
                    }
                    if (pos >= len || str[pos] != ']')
                    {
                        return false;
                    }
                    size_t contentEnd = pos;
                    ++pos; // consume ']'

                    if (eqPos == static_cast<size_t>(-1))
                    {
                        // TimeZoneAnnotation must appear at most once and before any key=value annotation.
                        if (outParsed->hasTimeZoneAnnotation || seenKeyValueAnnotation)
                        {
                            return false;
                        }
                        const char* tzPtr = str + contentStart;
                        size_t tzLen = contentEnd - contentStart;
                        if (tzLen == 0 || tzLen >= sizeof(outParsed->timeZoneAnnotation))
                        {
                            return false;
                        }

                        Int128 tzOffsetNs = 0;
                        bool tzHadSubMinute = false;
                        if (ParseUtcOffsetNanoseconds(tzPtr, tzLen, false, &tzOffsetNs, &tzHadSubMinute))
                        {
                            outParsed->hasTimeZoneAnnotation = true;
                            outParsed->timeZoneAnnotationIsOffset = true;
                            js_memcpy_s(outParsed->timeZoneAnnotation, sizeof(outParsed->timeZoneAnnotation), tzPtr, tzLen);
                            outParsed->timeZoneAnnotation[tzLen] = '\0';
                        }
                        else if (IsValidTimeZoneIANAName(tzPtr, tzLen))
                        {
                            outParsed->hasTimeZoneAnnotation = true;
                            outParsed->timeZoneAnnotationIsOffset = false;
                            js_memcpy_s(outParsed->timeZoneAnnotation, sizeof(outParsed->timeZoneAnnotation), tzPtr, tzLen);
                            outParsed->timeZoneAnnotation[tzLen] = '\0';
                        }
                        else
                        {
                            return false;
                        }
                    }
                    else
                    {
                        seenKeyValueAnnotation = true;
                        const char* keyPtr = str + contentStart;
                        size_t keyLen = eqPos - contentStart;
                        const char* valPtr = str + eqPos + 1;
                        size_t valLen = contentEnd - (eqPos + 1);

                        if (!IsValidAnnotationKey(keyPtr, keyLen) || !IsValidAnnotationValue(valPtr, valLen))
                        {
                            return false;
                        }

                        if (keyLen == 4 && memcmp(keyPtr, "u-ca", 4) == 0)
                        {
                            if (critical)
                            {
                                anyCalendarCritical = true;
                            }
                            if (calendarCount == 0)
                            {
                                if (valLen >= sizeof(outParsed->calendarAnnotation))
                                {
                                    return false;
                                }
                                outParsed->hasCalendarAnnotation = true;
                                js_memcpy_s(outParsed->calendarAnnotation, sizeof(outParsed->calendarAnnotation), valPtr, valLen);
                                outParsed->calendarAnnotation[valLen] = '\0';
                            }
                            ++calendarCount;
                            if (calendarCount > 1 && anyCalendarCritical)
                            {
                                return false;
                            }
                        }
                        else if (critical)
                        {
                            return false;
                        }
                    }
                }
                return true;
            }
        } // namespace

        TemporalState::TemporalState(TemporalKind kind) :
            HiddenObjectState(&gTemporalStateSentinel, HiddenObjectStateDomain::Temporal, static_cast<uint8>(kind))
        {
        }

        bool TemporalState::IsValidState() const
        {
            return MatchesDomain(&gTemporalStateSentinel, HiddenObjectStateDomain::Temporal);
        }

        bool SetState(DynamicObject* obj, TemporalState* state)
        {
            Assert(obj != nullptr && state != nullptr);
            return obj->SetInternalProperty(InternalPropertyIds::HiddenObject, state, PropertyOperation_None, nullptr) != FALSE;
        }

        TemporalState* TryGetRawState(Var val, TemporalKind kind)
        {
            DynamicObject* obj = DynamicObject::TryVarToBaseDynamicObject(val);
            HiddenObjectState* baseState = TryGetHiddenObjectState(
                obj,
                &gTemporalStateSentinel,
                HiddenObjectStateDomain::Temporal);
            if (baseState == nullptr || baseState->GetRawKind() != static_cast<uint8>(kind))
            {
                return nullptr;
            }
            return static_cast<TemporalState*>(baseState);
        }

        TemporalState* TryGetAnyState(Var val)
        {
            DynamicObject* obj = DynamicObject::TryVarToBaseDynamicObject(val);
            HiddenObjectState* baseState = TryGetHiddenObjectState(
                obj,
                &gTemporalStateSentinel,
                HiddenObjectStateDomain::Temporal);
            return static_cast<TemporalState*>(baseState);
        }

        void __declspec(noreturn) ThrowTypeErrorMessage(ScriptContext* scriptContext, const char16* message)
        {
            Assert(scriptContext != nullptr);
            const char16* safeMsg = (message != nullptr) ? message : _u("");
            size_t msgLen = wcslen(safeMsg);
            char16* gcCopy = RecyclerNewArrayLeaf(scriptContext->GetRecycler(), char16, msgLen + 1);
            js_memcpy_s(gcCopy, (msgLen + 1) * sizeof(char16), safeMsg, (msgLen + 1) * sizeof(char16));

            JavascriptError* pError = scriptContext->GetLibrary()->CreateTypeError();
            JavascriptError::SetErrorMessageProperties(pError, E_FAIL, gcCopy, scriptContext);
            JavascriptExceptionOperators::Throw(pError, scriptContext);
        }

        void __declspec(noreturn) ThrowRangeErrorMessage(ScriptContext* scriptContext, const char16* message)
        {
            Assert(scriptContext != nullptr);
            const char16* safeMsg = (message != nullptr) ? message : _u("");
            size_t msgLen = wcslen(safeMsg);
            char16* gcCopy = RecyclerNewArrayLeaf(scriptContext->GetRecycler(), char16, msgLen + 1);
            js_memcpy_s(gcCopy, (msgLen + 1) * sizeof(char16), safeMsg, (msgLen + 1) * sizeof(char16));

            JavascriptError* pError = scriptContext->GetLibrary()->CreateRangeError();
            JavascriptError::SetErrorMessageProperties(pError, E_FAIL, gcCopy, scriptContext);
            JavascriptExceptionOperators::Throw(pError, scriptContext);
        }

        void __declspec(noreturn) ThrowInvalidReceiverTypeError(ScriptContext* scriptContext, const char16* methodName)
        {
            JavascriptError::ThrowTypeError(
                scriptContext,
                JSERR_FunctionArgument_NeedObject,
                methodName != nullptr ? methodName : _u("Temporal"));
        }

        DynamicObject* OrdinaryCreateFromConstructor(
            Var newTarget,
            ScriptContext* scriptContext,
            DynamicObject* (JavascriptLibrary::*getProto)() const)
        {
            Assert(newTarget != nullptr && scriptContext != nullptr);
            if (!VarIs<RecyclableObject>(newTarget))
            {
                JavascriptError::ThrowTypeError(scriptContext, JSERR_NeedObject);
            }

            RecyclableObject* newTargetObj = VarTo<RecyclableObject>(newTarget);
            Var proto = JavascriptOperators::GetPropertyNoCache(newTargetObj, PropertyIds::prototype, scriptContext);
            RecyclableObject* targetProto = nullptr;
            if (JavascriptOperators::IsObject(proto))
            {
                targetProto = VarTo<RecyclableObject>(proto);
            }
            else
            {
                ScriptContext* realmCtx = JavascriptOperators::GetFunctionRealm(newTargetObj, scriptContext);
                if (realmCtx == nullptr)
                {
                    realmCtx = scriptContext;
                }

                JavascriptLibrary* realmLib = realmCtx->GetLibrary();
                realmLib->EnsureTemporalObjectReady();
                DynamicObject* defaultProto = (realmLib->*getProto)();
                if (defaultProto == nullptr)
                {
                    JavascriptLibrary* curLib = scriptContext->GetLibrary();
                    curLib->EnsureTemporalObjectReady();
                    defaultProto = (curLib->*getProto)();
                }
                Assert(defaultProto != nullptr);
                targetProto = defaultProto;
            }

            if (CrossSite::NeedMarshalVar(targetProto, scriptContext))
            {
                Var marshaled = CrossSite::MarshalVar(scriptContext, targetProto);
                if (JavascriptOperators::IsObject(marshaled))
                {
                    targetProto = VarTo<RecyclableObject>(marshaled);
                }
            }
            return scriptContext->GetLibrary()->CreateObject(targetProto);
        }

        DynamicObject* RegisterTemporalClass(
            JavascriptLibrary* library,
            DynamicObject* temporalObject,
            const char16* className,
            FunctionInfo* ctorInfo,
            int length,
            const char16* toStringTag,
            DynamicObject* prototypeParent,
            RuntimeFunction** outCtor)
        {
            return TemporalBuiltIns::RegisterClassImpl(
                library,
                temporalObject,
                className,
                ctorInfo,
                length,
                toStringTag,
                prototypeParent,
                outCtor);
        }

        JavascriptFunction* AddTemporalMethod(
            JavascriptLibrary* library,
            DynamicObject* obj,
            const char16* methodName,
            FunctionInfo* functionInfo,
            int length)
        {
            return TemporalBuiltIns::AddMethodImpl(library, obj, methodName, functionInfo, length);
        }

        RuntimeFunction* AddTemporalGetter(
            JavascriptLibrary* library,
            DynamicObject* obj,
            const char16* propName,
            FunctionInfo* functionInfo)
        {
            return TemporalBuiltIns::AddGetterImpl(library, obj, propName, functionInfo);
        }

        void SetDataProperty(DynamicObject* obj, PropertyId propId, Var value)
        {
            Assert(obj != nullptr && value != nullptr);
            obj->SetPropertyWithAttributes(propId, value, PropertyDynamicTypeDefaults, nullptr, PropertyOperation_None, SideEffects_None);
        }

        void SetDataProperty(DynamicObject* obj, const char16* propName, Var value, ScriptContext* scriptContext)
        {
            Assert(obj != nullptr && propName != nullptr && scriptContext != nullptr);
            PropertyId propId = scriptContext->GetOrAddPropertyIdTracked(propName, static_cast<charcount_t>(wcslen(propName)));
            SetDataProperty(obj, propId, value);
        }

        JavascriptString* CreateAsciiString(const char* ascii, size_t len, ScriptContext* scriptContext)
        {
            Assert(scriptContext != nullptr);
            if (len == 0 || ascii == nullptr)
            {
                return scriptContext->GetLibrary()->GetEmptyString();
            }
            if (len > INT32_MAX - 1)
            {
                JavascriptError::ThrowOutOfMemoryError(scriptContext);
            }
            charcount_t charLen = static_cast<charcount_t>(len);
            char16* buf = RecyclerNewArrayLeaf(scriptContext->GetRecycler(), char16, charLen + 1);
            for (charcount_t i = 0; i < charLen; ++i)
            {
                buf[i] = static_cast<char16>(static_cast<unsigned char>(ascii[i]));
            }
            buf[charLen] = _u('\0');
            return JavascriptString::NewWithBuffer(buf, charLen, scriptContext);
        }

        JavascriptString* CreateAsciiString(const char* ascii, ScriptContext* scriptContext)
        {
            return CreateAsciiString(ascii, ascii != nullptr ? strlen(ascii) : 0, scriptContext);
        }

        ScopedAsciiString::ScopedAsciiString() :
            buf(stackBuf),
            len(0),
            heapCap(0),
            oom(false)
        {
            stackBuf[0] = '\0';
        }

        ScopedAsciiString::~ScopedAsciiString()
        {
            if (buf != stackBuf && buf != nullptr)
            {
                NoCheckHeapDeleteArray(heapCap, buf);
                buf = nullptr;
            }
        }

        bool ScopedAsciiString::Init(JavascriptString* str)
        {
            if (buf != stackBuf && buf != nullptr)
            {
                NoCheckHeapDeleteArray(heapCap, buf);
                buf = stackBuf;
                heapCap = 0;
            }
            len = 0;
            oom = false;
            stackBuf[0] = '\0';

            if (str == nullptr)
            {
                return false;
            }

            charcount_t charLen = str->GetLength();
            const char16* chars = str->GetString();
            for (charcount_t i = 0; i < charLen; ++i)
            {
                if (chars[i] == 0 || chars[i] > 0x7F)
                {
                    return false;
                }
            }

            size_t needed = static_cast<size_t>(charLen) + 1;
            if (needed > sizeof(stackBuf))
            {
                char* heapBuf = NoCheckHeapNewArray(char, needed);
                if (heapBuf == nullptr)
                {
                    oom = true;
                    return false;
                }
                buf = heapBuf;
                heapCap = needed;
            }

            for (charcount_t i = 0; i < charLen; ++i)
            {
                buf[i] = static_cast<char>(chars[i]);
            }
            buf[charLen] = '\0';
            len = charLen;
            return true;
        }

        Int128 FloorDiv128(Int128 num, Int128 den)
        {
            Assert(den > 0);
            Int128 q = num / den;
            Int128 r = num % den;
            if (r < 0)
            {
                q -= 1;
            }
            return q;
        }

        Int128 FloorMod128(Int128 num, Int128 den)
        {
            Assert(den > 0);
            Int128 r = num % den;
            if (r < 0)
            {
                r += den;
            }
            return r;
        }

        Int128 RoundNumberToIncrement(Int128 x, UInt128 increment, TemporalRoundingMode mode)
        {
            Assert(increment > 0);
            if (increment == 1 || x == 0)
            {
                return x;
            }

            bool neg = (x < 0);
            UInt128 absX = neg
                ? (static_cast<UInt128>(-(x + 1)) + 1)
                : static_cast<UInt128>(x);
            UInt128 q = absX / increment;
            UInt128 r = absX % increment;
            if (r == 0)
            {
                return x;
            }

            UInt128 remToNext = increment - r;
            int cmp = (r < remToNext) ? -1 : ((r == remToNext) ? 0 : 1);

            bool awayFromZero = false;
            switch (mode)
            {
            case TemporalRoundingMode::Trunc:
                awayFromZero = false;
                break;
            case TemporalRoundingMode::Expand:
                awayFromZero = true;
                break;
            case TemporalRoundingMode::Floor:
                awayFromZero = neg;
                break;
            case TemporalRoundingMode::Ceil:
                awayFromZero = !neg;
                break;
            case TemporalRoundingMode::HalfTrunc:
                awayFromZero = (cmp > 0);
                break;
            case TemporalRoundingMode::HalfExpand:
                awayFromZero = (cmp >= 0);
                break;
            case TemporalRoundingMode::HalfFloor:
                awayFromZero = (cmp > 0) || (cmp == 0 && neg);
                break;
            case TemporalRoundingMode::HalfCeil:
                awayFromZero = (cmp > 0) || (cmp == 0 && !neg);
                break;
            case TemporalRoundingMode::HalfEven:
                awayFromZero = (cmp > 0) || (cmp == 0 && ((q & 1) != 0));
                break;
            }

            UInt128 mag = (awayFromZero ? (q + 1) : q) * increment;
            return neg ? -static_cast<Int128>(mag) : static_cast<Int128>(mag);
        }

        Int128 RoundNumberToIncrementAsIfPositive(Int128 x, UInt128 increment, TemporalRoundingMode mode)
        {
            Assert(increment > 0);
            if (increment == 1)
            {
                return x;
            }

            Int128 incSigned = static_cast<Int128>(increment);
            Int128 q = FloorDiv128(x, incSigned);
            UInt128 r = static_cast<UInt128>(FloorMod128(x, incSigned));
            if (r == 0)
            {
                return x;
            }

            UInt128 remToNext = increment - r;
            int cmp = (r < remToNext) ? -1 : ((r == remToNext) ? 0 : 1);

            bool roundUp = false;
            switch (mode)
            {
            case TemporalRoundingMode::Trunc:
            case TemporalRoundingMode::Floor:
                roundUp = false;
                break;
            case TemporalRoundingMode::Expand:
            case TemporalRoundingMode::Ceil:
                roundUp = true;
                break;
            case TemporalRoundingMode::HalfTrunc:
            case TemporalRoundingMode::HalfFloor:
                roundUp = (cmp > 0);
                break;
            case TemporalRoundingMode::HalfExpand:
            case TemporalRoundingMode::HalfCeil:
                roundUp = (cmp >= 0);
                break;
            case TemporalRoundingMode::HalfEven:
                roundUp = (cmp > 0) || (cmp == 0 && ((q & 1) != 0));
                break;
            }

            return (roundUp ? (q + 1) : q) * incSigned;
        }

        bool TryBigIntToInt128(JavascriptBigInt* bi, Int128* outVal)
        {
            Assert(bi != nullptr && outVal != nullptr);
            uint32 unitCount = bi->GetMagnitudeUint32UnitCount();
            if (unitCount == 0)
            {
                *outVal = 0;
                return true;
            }
            if (unitCount > 4)
            {
                return false;
            }
            uint32 units[4] = { 0, 0, 0, 0 };
            bi->CopyMagnitudeToUint32Units(units, unitCount);
            UInt128 mag = static_cast<UInt128>(units[0]) |
                (static_cast<UInt128>(units[1]) << 32) |
                (static_cast<UInt128>(units[2]) << 64) |
                (static_cast<UInt128>(units[3]) << 96);

            const UInt128 kMaxPos = (static_cast<UInt128>(1) << 127) - 1;
            const UInt128 kMaxNegMag = static_cast<UInt128>(1) << 127;
            if (!bi->isNegative())
            {
                if (mag > kMaxPos)
                {
                    return false;
                }
                *outVal = static_cast<Int128>(mag);
                return true;
            }
            if (mag > kMaxNegMag)
            {
                return false;
            }
            if (mag == kMaxNegMag)
            {
                *outVal = -static_cast<Int128>(kMaxPos) - 1;
            }
            else
            {
                *outVal = -static_cast<Int128>(mag);
            }
            return true;
        }

        bool TryFiniteIntegralDoubleToInt128(double d, Int128* outVal)
        {
            Assert(outVal != nullptr);
            if (!NumberUtilities::IsFinite(d) || std::trunc(d) != d)
            {
                return false;
            }
            if (d == 0.0)
            {
                *outVal = 0;
                return true;
            }
            bool neg = (d < 0.0);
            double absD = neg ? -d : d;
            int exp = 0;
            double mant = std::frexp(absD, &exp);
            if (exp > 120)
            {
                return false;
            }
            uint64 sig = static_cast<uint64>(std::ldexp(mant, 53));
            UInt128 mag = (exp >= 53)
                ? (static_cast<UInt128>(sig) << (exp - 53))
                : static_cast<UInt128>(sig >> (53 - exp));
            *outVal = neg ? -static_cast<Int128>(mag) : static_cast<Int128>(mag);
            return true;
        }

        double Int128DivToDouble(Int128 num, UInt128 den)
        {
            Assert(den > 0);
            if (num == 0)
            {
                return 0.0;
            }
            bool neg = (num < 0);
            UInt128 absNum = neg
                ? (static_cast<UInt128>(-(num + 1)) + 1)
                : static_cast<UInt128>(num);

            UInt128 q = absNum / den;
            UInt128 r = absNum % den;
            if (r == 0)
            {
                double exact = static_cast<double>(q);
                return neg ? -exact : exact;
            }

            if (q >= (static_cast<UInt128>(1) << 53))
            {
                int exp = 0;
                UInt128 tmp = q;
                while (tmp > 1)
                {
                    tmp >>= 1;
                    ++exp;
                }
                int rshift = exp - 52;
                uint64 sig = static_cast<uint64>(q >> rshift);
                UInt128 droppedQ = q & ((static_cast<UInt128>(1) << rshift) - 1);
                UInt128 half = static_cast<UInt128>(1) << (rshift - 1);
                // Because r > 0, droppedQ + r/den is strictly > half whenever droppedQ >= half.
                if (droppedQ >= half)
                {
                    ++sig;
                    if (sig == (1ULL << 53))
                    {
                        sig >>= 1;
                        ++exp;
                    }
                }
                double res = std::ldexp(static_cast<double>(sig), exp - 52);
                return neg ? -res : res;
            }

            // q < 2^53 and r > 0: build exact 53-bit significand with remainder r < den.
            uint64 sig = static_cast<uint64>(q);
            int shiftBits = 0;
            if (sig == 0)
            {
                while (r < den)
                {
                    r <<= 1;
                    ++shiftBits;
                }
                r -= den;
                sig = 1;
            }
            while (sig < (1ULL << 52))
            {
                sig <<= 1;
                r <<= 1;
                if (r >= den)
                {
                    r -= den;
                    sig |= 1;
                }
                ++shiftBits;
            }
            UInt128 twiceR = r << 1;
            if (twiceR > den || (twiceR == den && (sig & 1) != 0))
            {
                ++sig;
                if (sig == (1ULL << 53))
                {
                    sig >>= 1;
                    --shiftBits;
                }
            }
            double res = std::ldexp(static_cast<double>(sig), -shiftBits);
            return neg ? -res : res;
        }

        double ToIntegerIfIntegral(Var val, ScriptContext* scriptContext, const char16* fieldName)
        {
            double d = JavascriptConversion::ToNumber(val, scriptContext);
            if (!NumberUtilities::IsFinite(d) || std::trunc(d) != d)
            {
                ThrowRangeErrorMessage(scriptContext, fieldName);
            }
            return d == 0.0 ? 0.0 : d;
        }

        double ToIntegerWithTruncation(Var val, ScriptContext* scriptContext, const char16* fieldName)
        {
            double d = JavascriptConversion::ToNumber(val, scriptContext);
            if (!NumberUtilities::IsFinite(d))
            {
                ThrowRangeErrorMessage(scriptContext, fieldName);
            }
            double t = std::trunc(d);
            return t == 0.0 ? 0.0 : t;
        }

        int UnitRank(TemporalUnit u)
        {
            switch (u)
            {
            case TemporalUnit::Year: return 0;
            case TemporalUnit::Month: return 1;
            case TemporalUnit::Week: return 2;
            case TemporalUnit::Day: return 3;
            case TemporalUnit::Hour: return 4;
            case TemporalUnit::Minute: return 5;
            case TemporalUnit::Second: return 6;
            case TemporalUnit::Millisecond: return 7;
            case TemporalUnit::Microsecond: return 8;
            case TemporalUnit::Nanosecond: return 9;
            default: return -1;
            }
        }

        TemporalUnit LargerOfTwoTemporalUnits(TemporalUnit u1, TemporalUnit u2)
        {
            return (UnitRank(u1) <= UnitRank(u2)) ? u1 : u2;
        }

        TemporalRoundingMode NegateRoundingMode(TemporalRoundingMode mode)
        {
            switch (mode)
            {
            case TemporalRoundingMode::Ceil: return TemporalRoundingMode::Floor;
            case TemporalRoundingMode::Floor: return TemporalRoundingMode::Ceil;
            case TemporalRoundingMode::HalfCeil: return TemporalRoundingMode::HalfFloor;
            case TemporalRoundingMode::HalfFloor: return TemporalRoundingMode::HalfCeil;
            default: return mode;
            }
        }

        Int128 ToEpochNanosecondsFromBigIntVar(Var val, ScriptContext* scriptContext)
        {
            JavascriptBigInt* bi = JavascriptConversion::ToBigInt(val, scriptContext);
            Int128 epochNs = 0;
            if (!TryBigIntToInt128(bi, &epochNs) || !IsValidEpochNanoseconds(epochNs))
            {
                ThrowRangeErrorMessage(scriptContext, _u("Epoch nanoseconds out of range"));
            }
            return epochNs;
        }

        JavascriptBigInt* Int128ToBigInt(Int128 val, ScriptContext* scriptContext)
        {
            if (val == 0)
            {
                return JavascriptBigInt::CreateZero(scriptContext);
            }
            bool isNegative = (val < 0);
            UInt128 mag = isNegative
                ? (static_cast<UInt128>(-(val + 1)) + 1)
                : static_cast<UInt128>(val);
            uint32 units[4];
            uint32 unitCount = 0;
            while (mag != 0 && unitCount < 4)
            {
                units[unitCount++] = static_cast<uint32>(mag & 0xFFFFFFFFULL);
                mag >>= 32;
            }
            return JavascriptBigInt::CreateFromUnits(units, unitCount, isNegative, scriptContext);
        }

        bool IsIsoLeapYear(int32 year)
        {
            return (year % 4 == 0) && ((year % 100 != 0) || (year % 400 == 0));
        }

        int32 IsoDaysInMonth(int32 year, int32 month)
        {
            static const int32 kDays[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
            if (month < 1 || month > 12)
            {
                return 0;
            }
            if (month == 2 && IsIsoLeapYear(year))
            {
                return 29;
            }
            return kDays[month - 1];
        }

        bool IsValidIsoDate(int32 year, int32 month, int32 day)
        {
            if (month < 1 || month > 12)
            {
                return false;
            }
            int32 maxDay = IsoDaysInMonth(year, month);
            return day >= 1 && day <= maxDay;
        }

        int64 IsoDateToEpochDays(int32 year, int32 month, int32 day)
        {
            int64 y = static_cast<int64>(year) - (month <= 2 ? 1 : 0);
            int64 era = (y >= 0 ? y : y - 399) / 400;
            int64 yoe = y - era * 400;
            int64 doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
            int64 doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
            return era * 146097 + doe - 719468;
        }

        void EpochDaysToIsoDate(int64 epochDays, int32* outYear, int32* outMonth, int32* outDay)
        {
            int64 z = epochDays + 719468;
            int64 era = (z >= 0 ? z : z - 146096) / 146097;
            int64 doe = z - era * 146097;
            int64 yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
            int64 y = yoe + era * 400;
            int64 doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
            int64 mp = (5 * doy + 2) / 153;
            int64 d = doy - (153 * mp + 2) / 5 + 1;
            int64 m = mp + (mp < 10 ? 3 : -9);
            y += (m <= 2 ? 1 : 0);
            *outYear = static_cast<int32>(y);
            *outMonth = static_cast<int32>(m);
            *outDay = static_cast<int32>(d);
        }

        Int128 GetUTCEpochNanoseconds(
            int32 year,
            int32 month,
            int32 day,
            int32 hour,
            int32 minute,
            int32 second,
            int32 millisecond,
            int32 microsecond,
            int32 nanosecond)
        {
            int64 epochDays = IsoDateToEpochDays(year, month, day);
            Int128 totalSeconds = static_cast<Int128>(epochDays) * 86400 +
                static_cast<Int128>(hour) * 3600 +
                static_cast<Int128>(minute) * 60 +
                static_cast<Int128>(second);
            return totalSeconds * kNsPerSecond +
                static_cast<Int128>(millisecond) * kNsPerMillisecond +
                static_cast<Int128>(microsecond) * kNsPerMicrosecond +
                static_cast<Int128>(nanosecond);
        }

        void EpochNanosecondsToIsoDateTime(
            Int128 epochNs,
            int32* outYear,
            int32* outMonth,
            int32* outDay,
            int32* outHour,
            int32* outMinute,
            int32* outSecond,
            int32* outMillisecond,
            int32* outMicrosecond,
            int32* outNanosecond)
        {
            Int128 epochDays = FloorDiv128(epochNs, kNsPerDay);
            int64 dayNs = static_cast<int64>(FloorMod128(epochNs, kNsPerDay));
            EpochDaysToIsoDate(static_cast<int64>(epochDays), outYear, outMonth, outDay);

            int64 totalSeconds = dayNs / 1000000000LL;
            int64 subSecNs = dayNs % 1000000000LL;

            *outHour = static_cast<int32>(totalSeconds / 3600);
            *outMinute = static_cast<int32>((totalSeconds % 3600) / 60);
            *outSecond = static_cast<int32>(totalSeconds % 60);
            *outMillisecond = static_cast<int32>(subSecNs / 1000000LL);
            *outMicrosecond = static_cast<int32>((subSecNs / 1000LL) % 1000LL);
            *outNanosecond = static_cast<int32>(subSecNs % 1000LL);
        }

        bool ParseUtcOffsetNanoseconds(
            const char* str,
            size_t len,
            bool allowSubMinute,
            Int128* outOffsetNs,
            bool* outHadSubMinute)
        {
            if (str == nullptr || len == 0)
            {
                return false;
            }
            size_t pos = 0;
            return ParseUtcOffsetAt(str, len, pos, allowSubMinute, outOffsetNs, outHadSubMinute) && pos == len;
        }

        bool ParseTemporalDateTimeString(const char* str, size_t len, ParsedISODateTime* outParsed)
        {
            if (str == nullptr || len == 0 || outParsed == nullptr)
            {
                return false;
            }
            memset(outParsed, 0, sizeof(*outParsed));

            size_t pos = 0;
            int32 year = 0;
            if (str[pos] == '+' || str[pos] == '-')
            {
                bool neg = (str[pos] == '-');
                ++pos;
                int32 absYear = 0;
                if (!ParseExactDigits(str, len, pos, 6, &absYear))
                {
                    return false;
                }
                if (neg && absYear == 0)
                {
                    // -000000 is explicitly forbidden by Temporal ISO grammar.
                    return false;
                }
                year = neg ? -absYear : absYear;
                pos += 6;
            }
            else
            {
                if (!ParseExactDigits(str, len, pos, 4, &year))
                {
                    return false;
                }
                pos += 4;
            }

            bool dateExtended = false;
            if (pos < len && str[pos] == '-')
            {
                dateExtended = true;
                ++pos;
            }

            int32 month = 0;
            if (!ParseExactDigits(str, len, pos, 2, &month))
            {
                return false;
            }
            pos += 2;

            if (dateExtended)
            {
                if (pos >= len || str[pos] != '-')
                {
                    return false;
                }
                ++pos;
            }

            int32 day = 0;
            if (!ParseExactDigits(str, len, pos, 2, &day))
            {
                return false;
            }
            pos += 2;

            if (!IsValidIsoDate(year, month, day))
            {
                return false;
            }

            outParsed->year = year;
            outParsed->month = month;
            outParsed->day = day;

            if (pos < len && (str[pos] == 'T' || str[pos] == 't' || str[pos] == ' '))
            {
                ++pos;
                outParsed->hasTime = true;

                int32 hour = 0;
                if (!ParseExactDigits(str, len, pos, 2, &hour) || hour > 23)
                {
                    return false;
                }
                pos += 2;

                int32 minute = 0;
                int32 second = 0;
                int32 fracNs = 0;
                bool hasMinutes = false;
                bool timeExtended = false;

                if (pos < len && str[pos] == ':')
                {
                    timeExtended = true;
                    ++pos;
                    if (!ParseExactDigits(str, len, pos, 2, &minute) || minute > 59)
                    {
                        return false;
                    }
                    pos += 2;
                    hasMinutes = true;
                }
                else if (pos < len && IsAsciiDigit(str[pos]))
                {
                    if (!ParseExactDigits(str, len, pos, 2, &minute) || minute > 59)
                    {
                        return false;
                    }
                    pos += 2;
                    hasMinutes = true;
                }

                if (hasMinutes)
                {
                    bool hasSeconds = false;
                    if (timeExtended && pos < len && str[pos] == ':')
                    {
                        ++pos;
                        if (!ParseExactDigits(str, len, pos, 2, &second) || second > 60)
                        {
                            return false;
                        }
                        pos += 2;
                        hasSeconds = true;
                    }
                    else if (!timeExtended && pos < len && IsAsciiDigit(str[pos]))
                    {
                        if (!ParseExactDigits(str, len, pos, 2, &second) || second > 60)
                        {
                            return false;
                        }
                        pos += 2;
                        hasSeconds = true;
                    }

                    if (hasSeconds)
                    {
                        if (second == 60)
                        {
                            second = 59;
                        }
                        if (pos < len && (str[pos] == '.' || str[pos] == ','))
                        {
                            if (!ParseFractionNanoseconds(str, len, pos, &fracNs))
                            {
                                return false;
                            }
                        }
                    }
                }

                outParsed->hour = hour;
                outParsed->minute = minute;
                outParsed->second = second;
                outParsed->millisecond = fracNs / 1000000;
                outParsed->microsecond = (fracNs / 1000) % 1000;
                outParsed->nanosecond = fracNs % 1000;

                if (pos < len && (str[pos] == 'Z' || str[pos] == 'z'))
                {
                    outParsed->hasZ = true;
                    outParsed->offsetNs = 0;
                    ++pos;
                }
                else if (pos < len && (str[pos] == '+' || str[pos] == '-'))
                {
                    Int128 offsetNs = 0;
                    bool hadSubMinute = false;
                    if (!ParseUtcOffsetAt(str, len, pos, true, &offsetNs, &hadSubMinute))
                    {
                        return false;
                    }
                    outParsed->hasOffset = true;
                    outParsed->offsetHasSubMinute = hadSubMinute;
                    outParsed->offsetNs = offsetNs;
                }
            }

            // Parse optional RFC 9557 annotations: [(!)?tz] followed by zero or more [(!)?key=value]
            if (!ParseRfc9557Annotations(str, len, pos, outParsed))
            {
                return false;
            }
            return pos == len;
        }

        bool ParseTemporalTimeString(const char* str, size_t len, ParsedISODateTime* outParsed)
        {
            if (str == nullptr || len == 0 || outParsed == nullptr)
            {
                return false;
            }
            memset(outParsed, 0, sizeof(*outParsed));

            // 1. Full ISO date-time string (must have time component and must NOT have Z designator).
            ParsedISODateTime dtParsed;
            if (ParseTemporalDateTimeString(str, len, &dtParsed))
            {
                if (!dtParsed.hasTime || dtParsed.hasZ)
                {
                    return false;
                }
                *outParsed = dtParsed;
                return true;
            }

            // 2. AnnotatedTime: [T|t] TimeSpec [TimeZoneUTCOffset (non-Z)] [RFC 9557 Annotations].
            size_t pos = 0;
            bool hasDesignator = false;
            if (str[pos] == 'T' || str[pos] == 't')
            {
                hasDesignator = true;
                ++pos;
            }

            int32 hour = 0;
            if (!ParseExactDigits(str, len, pos, 2, &hour) || hour > 23)
            {
                return false;
            }
            pos += 2;

            int32 minute = 0;
            int32 rawSecond = 0;
            int32 second = 0;
            int32 fracNs = 0;
            bool hasMinutes = false;
            bool hasSeconds = false;
            bool timeExtended = false;

            if (pos < len && str[pos] == ':')
            {
                timeExtended = true;
                ++pos;
                if (!ParseExactDigits(str, len, pos, 2, &minute) || minute > 59)
                {
                    return false;
                }
                pos += 2;
                hasMinutes = true;
            }
            else if (pos < len && IsAsciiDigit(str[pos]))
            {
                if (!ParseExactDigits(str, len, pos, 2, &minute) || minute > 59)
                {
                    return false;
                }
                pos += 2;
                hasMinutes = true;
            }

            if (hasMinutes)
            {
                if (timeExtended && pos < len && str[pos] == ':')
                {
                    ++pos;
                    if (!ParseExactDigits(str, len, pos, 2, &rawSecond) || rawSecond > 60)
                    {
                        return false;
                    }
                    pos += 2;
                    hasSeconds = true;
                }
                else if (!timeExtended && pos < len && IsAsciiDigit(str[pos]))
                {
                    if (!ParseExactDigits(str, len, pos, 2, &rawSecond) || rawSecond > 60)
                    {
                        return false;
                    }
                    pos += 2;
                    hasSeconds = true;
                }

                if (hasSeconds)
                {
                    second = (rawSecond == 60) ? 59 : rawSecond;
                    if (pos < len && (str[pos] == '.' || str[pos] == ','))
                    {
                        if (!ParseFractionNanoseconds(str, len, pos, &fracNs))
                        {
                            return false;
                        }
                    }
                }
            }

            // ES2026 TimeSpecWithOptionalTimeZoneNotAmbiguous checks when no leading 'T'/'t' is present.
            if (!hasDesignator && !timeExtended)
            {
                if (!hasMinutes)
                {
                    // HH-offset is ambiguous with MonthDay (MM-DD) when HH is 01..12.
                    if (pos < len && str[pos] == '-' && hour >= 1 && hour <= 12)
                    {
                        return false;
                    }
                }
                else if (!hasSeconds)
                {
                    // HHMM is ambiguous with MonthDay (MMDD) when HH is 01..12 and MM is 01..daysInMonth(2020, HH).
                    if (hour >= 1 && hour <= 12 && minute >= 1 && minute <= IsoDaysInMonth(2020, hour))
                    {
                        return false;
                    }
                    // HHMM-MM is ambiguous with YearMonth (YYYY-MM) when offset hour is 01..12.
                    if (pos < len && str[pos] == '-')
                    {
                        int32 offHh = 0;
                        if (ParseExactDigits(str, len, pos + 1, 2, &offHh) && offHh >= 1 && offHh <= 12)
                        {
                            return false;
                        }
                    }
                }
                else
                {
                    // HHMMSS is ambiguous with YearMonth (YYYYMM) when SS is 01..12.
                    if (rawSecond >= 1 && rawSecond <= 12)
                    {
                        return false;
                    }
                }
            }

            // Z / z designator is forbidden in TemporalTimeString.
            if (pos < len && (str[pos] == 'Z' || str[pos] == 'z'))
            {
                return false;
            }

            if (pos < len && (str[pos] == '+' || str[pos] == '-'))
            {
                Int128 offsetNs = 0;
                bool hadSubMinute = false;
                if (!ParseUtcOffsetAt(str, len, pos, true, &offsetNs, &hadSubMinute))
                {
                    return false;
                }
                outParsed->hasOffset = true;
                outParsed->offsetHasSubMinute = hadSubMinute;
                outParsed->offsetNs = offsetNs;
            }

            if (!ParseRfc9557Annotations(str, len, pos, outParsed))
            {
                return false;
            }

            if (pos != len)
            {
                return false;
            }

            outParsed->hasTime = true;
            outParsed->hour = hour;
            outParsed->minute = minute;
            outParsed->second = second;
            outParsed->millisecond = fracNs / 1000000;
            outParsed->microsecond = (fracNs / 1000) % 1000;
            outParsed->nanosecond = fracNs % 1000;
            return true;
        }

        bool ParseTemporalInstantString(const char* str, size_t len, Int128* outEpochNs)
        {
            if (str == nullptr || len == 0 || outEpochNs == nullptr)
            {
                return false;
            }
            ParsedISODateTime parsed;
            if (!ParseTemporalDateTimeString(str, len, &parsed))
            {
                return false;
            }
            if (!parsed.hasTime || (!parsed.hasZ && !parsed.hasOffset))
            {
                return false;
            }

            Int128 utcNs = GetUTCEpochNanoseconds(
                parsed.year,
                parsed.month,
                parsed.day,
                parsed.hour,
                parsed.minute,
                parsed.second,
                parsed.millisecond,
                parsed.microsecond,
                parsed.nanosecond);
            Int128 epochNs = parsed.hasOffset ? (utcNs - parsed.offsetNs) : utcNs;
            if (!IsValidEpochNanoseconds(epochNs))
            {
                return false;
            }
            *outEpochNs = epochNs;
            return true;
        }

        bool ParseTemporalTimeZoneString(
            const char* str,
            size_t len,
            char* outTzId,
            size_t outCap,
            bool* outIsOffset)
        {
            if (str == nullptr || len == 0 || outTzId == nullptr || outCap < 8)
            {
                return false;
            }

            Int128 offsetNs = 0;
            bool hadSubMinute = false;
            if (ParseUtcOffsetNanoseconds(str, len, false, &offsetNs, &hadSubMinute))
            {
                FormatMinuteOffsetString(offsetNs, outTzId, outCap);
                if (outIsOffset != nullptr)
                {
                    *outIsOffset = true;
                }
                return true;
            }

            if (IsValidTimeZoneIANAName(str, len))
            {
                if (len >= outCap)
                {
                    return false;
                }
                js_memcpy_s(outTzId, outCap, str, len);
                outTzId[len] = '\0';
                if (outIsOffset != nullptr)
                {
                    *outIsOffset = false;
                }
                return true;
            }

            ParsedISODateTime parsed;
            if (!ParseTemporalDateTimeString(str, len, &parsed))
            {
                return false;
            }

            if (parsed.hasTimeZoneAnnotation)
            {
                if (parsed.timeZoneAnnotationIsOffset)
                {
                    Int128 annOffsetNs = 0;
                    if (!ParseUtcOffsetNanoseconds(
                            parsed.timeZoneAnnotation,
                            strlen(parsed.timeZoneAnnotation),
                            false,
                            &annOffsetNs,
                            nullptr))
                    {
                        return false;
                    }
                    FormatMinuteOffsetString(annOffsetNs, outTzId, outCap);
                    if (outIsOffset != nullptr)
                    {
                        *outIsOffset = true;
                    }
                    return true;
                }

                size_t annLen = strlen(parsed.timeZoneAnnotation);
                if (annLen >= outCap)
                {
                    return false;
                }
                js_memcpy_s(outTzId, outCap, parsed.timeZoneAnnotation, annLen + 1);
                if (outIsOffset != nullptr)
                {
                    *outIsOffset = false;
                }
                return true;
            }

            if (parsed.hasZ)
            {
                js_memcpy_s(outTzId, outCap, "UTC", 4);
                if (outIsOffset != nullptr)
                {
                    *outIsOffset = false;
                }
                return true;
            }

            if (parsed.hasOffset)
            {
                if (parsed.offsetHasSubMinute)
                {
                    return false;
                }
                FormatMinuteOffsetString(parsed.offsetNs, outTzId, outCap);
                if (outIsOffset != nullptr)
                {
                    *outIsOffset = true;
                }
                return true;
            }

            return false;
        }

        bool ParseTemporalDurationString(const char* str, size_t len, ParsedDurationRecord* outDuration)
        {
            if (str == nullptr || len == 0 || outDuration == nullptr)
            {
                return false;
            }
            memset(outDuration, 0, sizeof(*outDuration));

            size_t pos = 0;
            int sign = 1;
            if (str[pos] == '+' || str[pos] == '-')
            {
                sign = (str[pos] == '-') ? -1 : 1;
                ++pos;
            }
            if (pos >= len || (str[pos] != 'P' && str[pos] != 'p'))
            {
                return false;
            }
            ++pos;

            auto parseUnsigned128 = [&](UInt128* outVal, bool* outOverflow) -> bool
            {
                if (pos >= len || !IsAsciiDigit(str[pos]))
                {
                    return false;
                }
                UInt128 val = 0;
                bool overflow = false;
                const UInt128 kCap = kMaxTimeDurationLimitNs;
                while (pos < len && IsAsciiDigit(str[pos]))
                {
                    unsigned digit = static_cast<unsigned>(str[pos] - '0');
                    if (!overflow)
                    {
                        if (val > (kCap - digit) / 10)
                        {
                            overflow = true;
                        }
                        else
                        {
                            val = val * 10 + digit;
                        }
                    }
                    ++pos;
                }
                *outVal = val;
                *outOverflow = overflow;
                return true;
            };

            bool anyComponent = false;
            bool inTime = false;
            int lastDateStage = -1; // 0=Y, 1=M, 2=W, 3=D
            int lastTimeStage = -1; // 0=H, 1=M, 2=S
            bool anyTimeComponent = false;

            UInt128 years = 0;
            UInt128 months = 0;
            UInt128 weeks = 0;
            UInt128 days = 0;
            UInt128 hours = 0;
            UInt128 minutes = 0;
            UInt128 seconds = 0;
            UInt128 extraSubSecNs = 0;
            bool rangeOverflow = false;

            while (pos < len)
            {
                if (str[pos] == 'T' || str[pos] == 't')
                {
                    if (inTime)
                    {
                        return false;
                    }
                    inTime = true;
                    ++pos;
                    if (pos >= len)
                    {
                        return false;
                    }
                    continue;
                }

                UInt128 intPart = 0;
                bool partOverflow = false;
                if (!parseUnsigned128(&intPart, &partOverflow))
                {
                    return false;
                }

                bool hasFraction = false;
                int32 fracNs = 0;
                if (pos < len && (str[pos] == '.' || str[pos] == ','))
                {
                    if (!inTime)
                    {
                        return false;
                    }
                    if (!ParseFractionNanoseconds(str, len, pos, &fracNs))
                    {
                        return false;
                    }
                    hasFraction = true;
                }

                if (pos >= len)
                {
                    return false;
                }

                char designator = str[pos];
                ++pos;

                if (!inTime)
                {
                    int stage = -1;
                    if (designator == 'Y' || designator == 'y') stage = 0;
                    else if (designator == 'M' || designator == 'm') stage = 1;
                    else if (designator == 'W' || designator == 'w') stage = 2;
                    else if (designator == 'D' || designator == 'd') stage = 3;
                    else return false;

                    if (stage <= lastDateStage)
                    {
                        return false;
                    }
                    lastDateStage = stage;
                    anyComponent = true;

                    if (partOverflow)
                    {
                        rangeOverflow = true;
                    }
                    else
                    {
                        if (stage == 0) years = intPart;
                        else if (stage == 1) months = intPart;
                        else if (stage == 2) weeks = intPart;
                        else days = intPart;
                    }
                }
                else
                {
                    int stage = -1;
                    if (designator == 'H' || designator == 'h') stage = 0;
                    else if (designator == 'M' || designator == 'm') stage = 1;
                    else if (designator == 'S' || designator == 's') stage = 2;
                    else return false;

                    if (stage <= lastTimeStage)
                    {
                        return false;
                    }
                    lastTimeStage = stage;
                    anyComponent = true;
                    anyTimeComponent = true;

                    if (partOverflow)
                    {
                        rangeOverflow = true;
                    }
                    else
                    {
                        if (stage == 0)
                        {
                            hours = intPart;
                            if (hasFraction)
                            {
                                // fracNs / 1e9 hours == fracNs * 3600 ns (exact integer).
                                extraSubSecNs = static_cast<UInt128>(fracNs) * 3600ULL;
                                if (pos != len)
                                {
                                    return false;
                                }
                            }
                        }
                        else if (stage == 1)
                        {
                            minutes = intPart;
                            if (hasFraction)
                            {
                                // fracNs / 1e9 minutes == fracNs * 60 ns (exact integer).
                                extraSubSecNs = static_cast<UInt128>(fracNs) * 60ULL;
                                if (pos != len)
                                {
                                    return false;
                                }
                            }
                        }
                        else
                        {
                            seconds = intPart;
                            if (hasFraction)
                            {
                                extraSubSecNs = static_cast<UInt128>(fracNs);
                                if (pos != len)
                                {
                                    return false;
                                }
                            }
                        }
                    }
                }
            }

            if (!anyComponent || (inTime && !anyTimeComponent))
            {
                return false;
            }
            if (rangeOverflow)
            {
                return false;
            }

            const UInt128 kMaxDateField = static_cast<UInt128>(1ULL << 32);
            if (years >= kMaxDateField || months >= kMaxDateField || weeks >= kMaxDateField)
            {
                return false;
            }

            // Compute total time duration in nanoseconds with overflow checks against 2^53 * 1e9.
            auto addScaledChecked = [&](UInt128 count, UInt128 scale, UInt128& acc) -> bool
            {
                if (count == 0)
                {
                    return true;
                }
                if (count > (kMaxTimeDurationLimitNs - 1) / scale)
                {
                    return false;
                }
                UInt128 term = count * scale;
                if (term >= kMaxTimeDurationLimitNs - acc)
                {
                    return false;
                }
                acc += term;
                return true;
            };

            UInt128 totalNs = 0;
            if (!addScaledChecked(days, static_cast<UInt128>(kNsPerDay), totalNs) ||
                !addScaledChecked(hours, static_cast<UInt128>(kNsPerHour), totalNs) ||
                !addScaledChecked(minutes, static_cast<UInt128>(kNsPerMinute), totalNs) ||
                !addScaledChecked(seconds, static_cast<UInt128>(kNsPerSecond), totalNs) ||
                !addScaledChecked(extraSubSecNs, 1ULL, totalNs))
            {
                return false;
            }

            // Propagate fractional hour/minute remainder into minutes/seconds/ms/us/ns.
            UInt128 addMin = extraSubSecNs / static_cast<UInt128>(kNsPerMinute);
            UInt128 remAfterMin = extraSubSecNs % static_cast<UInt128>(kNsPerMinute);
            UInt128 addSec = remAfterMin / static_cast<UInt128>(kNsPerSecond);
            UInt128 remAfterSec = remAfterMin % static_cast<UInt128>(kNsPerSecond);
            UInt128 ms = remAfterSec / static_cast<UInt128>(kNsPerMillisecond);
            UInt128 us = (remAfterSec / static_cast<UInt128>(kNsPerMicrosecond)) % 1000ULL;
            UInt128 ns = remAfterSec % 1000ULL;

            double signD = static_cast<double>(sign);
            outDuration->years = years == 0 ? 0.0 : signD * static_cast<double>(years);
            outDuration->months = months == 0 ? 0.0 : signD * static_cast<double>(months);
            outDuration->weeks = weeks == 0 ? 0.0 : signD * static_cast<double>(weeks);
            outDuration->days = days == 0 ? 0.0 : signD * static_cast<double>(days);
            outDuration->hours = hours == 0 ? 0.0 : signD * static_cast<double>(hours);
            outDuration->minutes = (minutes + addMin) == 0 ? 0.0 : signD * static_cast<double>(minutes + addMin);
            outDuration->seconds = (seconds + addSec) == 0 ? 0.0 : signD * static_cast<double>(seconds + addSec);
            outDuration->milliseconds = ms == 0 ? 0.0 : signD * static_cast<double>(ms);
            outDuration->microseconds = us == 0 ? 0.0 : signD * static_cast<double>(us);
            outDuration->nanoseconds = ns == 0 ? 0.0 : signD * static_cast<double>(ns);
            outDuration->totalTimeNs = (sign < 0) ? -static_cast<Int128>(totalNs) : static_cast<Int128>(totalNs);
            return true;
        }

        JavascriptString* FormatISODateTime(
            int32 year,
            int32 month,
            int32 day,
            int32 hour,
            int32 minute,
            int32 second,
            int32 millisecond,
            int32 microsecond,
            int32 nanosecond,
            int32 precision,
            bool hasTimeZoneOffset,
            Int128 offsetNs,
            ScriptContext* scriptContext)
        {
            char buf[96];
            size_t pos = 0;

            if (year < 0)
            {
                pos += static_cast<size_t>(snprintf(buf + pos, sizeof(buf) - pos, "-%06d", -year));
            }
            else if (year > 9999)
            {
                pos += static_cast<size_t>(snprintf(buf + pos, sizeof(buf) - pos, "+%06d", year));
            }
            else
            {
                pos += static_cast<size_t>(snprintf(buf + pos, sizeof(buf) - pos, "%04d", year));
            }

            pos += static_cast<size_t>(snprintf(
                buf + pos,
                sizeof(buf) - pos,
                "-%02d-%02dT%02d:%02d",
                month,
                day,
                hour,
                minute));

            if (precision != kPrecisionMinute)
            {
                pos += static_cast<size_t>(snprintf(buf + pos, sizeof(buf) - pos, ":%02d", second));

                int32 subSecNs = millisecond * 1000000 + microsecond * 1000 + nanosecond;
                if (precision == kPrecisionAuto)
                {
                    if (subSecNs != 0)
                    {
                        char fracBuf[12];
                        snprintf(fracBuf, sizeof(fracBuf), "%09d", subSecNs);
                        size_t fracLen = 9;
                        while (fracLen > 0 && fracBuf[fracLen - 1] == '0')
                        {
                            --fracLen;
                        }
                        buf[pos++] = '.';
                        js_memcpy_s(buf + pos, sizeof(buf) - pos, fracBuf, fracLen);
                        pos += fracLen;
                    }
                }
                else if (precision > 0 && precision <= 9)
                {
                    char fracBuf[12];
                    snprintf(fracBuf, sizeof(fracBuf), "%09d", subSecNs);
                    buf[pos++] = '.';
                    js_memcpy_s(buf + pos, sizeof(buf) - pos, fracBuf, static_cast<size_t>(precision));
                    pos += static_cast<size_t>(precision);
                }
            }

            if (hasTimeZoneOffset)
            {
                char offsetBuf[16];
                FormatMinuteOffsetString(offsetNs, offsetBuf, sizeof(offsetBuf));
                size_t offLen = strlen(offsetBuf);
                js_memcpy_s(buf + pos, sizeof(buf) - pos, offsetBuf, offLen);
                pos += offLen;
            }
            else
            {
                buf[pos++] = 'Z';
            }
            buf[pos] = '\0';

            return CreateAsciiString(buf, pos, scriptContext);
        }

        JavascriptString* FormatISOTime(
            int32 hour,
            int32 minute,
            int32 second,
            int32 millisecond,
            int32 microsecond,
            int32 nanosecond,
            int32 precision,
            ScriptContext* scriptContext)
        {
            char buf[64];
            size_t pos = static_cast<size_t>(snprintf(buf, sizeof(buf), "%02d:%02d", hour, minute));

            if (precision != kPrecisionMinute)
            {
                pos += static_cast<size_t>(snprintf(buf + pos, sizeof(buf) - pos, ":%02d", second));

                int32 subSecNs = millisecond * 1000000 + microsecond * 1000 + nanosecond;
                if (precision == kPrecisionAuto)
                {
                    if (subSecNs != 0)
                    {
                        char fracBuf[12];
                        snprintf(fracBuf, sizeof(fracBuf), "%09d", subSecNs);
                        size_t fracLen = 9;
                        while (fracLen > 0 && fracBuf[fracLen - 1] == '0')
                        {
                            --fracLen;
                        }
                        buf[pos++] = '.';
                        js_memcpy_s(buf + pos, sizeof(buf) - pos, fracBuf, fracLen);
                        pos += fracLen;
                    }
                }
                else if (precision > 0 && precision <= 9)
                {
                    char fracBuf[12];
                    snprintf(fracBuf, sizeof(fracBuf), "%09d", subSecNs);
                    buf[pos++] = '.';
                    js_memcpy_s(buf + pos, sizeof(buf) - pos, fracBuf, static_cast<size_t>(precision));
                    pos += static_cast<size_t>(precision);
                }
            }

            buf[pos] = '\0';
            return CreateAsciiString(buf, pos, scriptContext);
        }

        JavascriptString* FormatEpochNanosecondsToISOString(
            Int128 epochNs,
            bool hasTimeZoneOffset,
            Int128 offsetNs,
            int32 precision,
            ScriptContext* scriptContext)
        {
            Int128 localNs = hasTimeZoneOffset ? (epochNs + offsetNs) : epochNs;
            int32 year = 0, month = 0, day = 0;
            int32 hour = 0, minute = 0, second = 0;
            int32 ms = 0, us = 0, ns = 0;
            EpochNanosecondsToIsoDateTime(localNs, &year, &month, &day, &hour, &minute, &second, &ms, &us, &ns);
            return FormatISODateTime(
                year, month, day, hour, minute, second, ms, us, ns,
                precision, hasTimeZoneOffset, offsetNs, scriptContext);
        }

        RecyclableObject* GetOptionsObject(Var options, ScriptContext* scriptContext)
        {
            if (JavascriptOperators::IsUndefined(options))
            {
                return nullptr;
            }
            if (!JavascriptOperators::IsObject(options))
            {
                ThrowTypeErrorMessage(scriptContext, _u("Temporal options must be an object or undefined"));
            }
            return VarTo<RecyclableObject>(options);
        }

        bool GetStringOption(
            RecyclableObject* options,
            const char16* propName,
            const char16* const* allowedValues,
            size_t allowedCount,
            size_t* outIndex,
            ScriptContext* scriptContext)
        {
            Assert(propName != nullptr && scriptContext != nullptr);
            if (options == nullptr)
            {
                return false;
            }
            PropertyId pid = scriptContext->GetOrAddPropertyIdTracked(propName, static_cast<charcount_t>(wcslen(propName)));
            Var val = JavascriptOperators::GetProperty(options, pid, scriptContext);
            if (JavascriptOperators::IsUndefined(val))
            {
                return false;
            }
            JavascriptString* strVal = JavascriptConversion::ToString(val, scriptContext);
            for (size_t i = 0; i < allowedCount; ++i)
            {
                if (StringEqualsLiteral(strVal, allowedValues[i]))
                {
                    if (outIndex != nullptr)
                    {
                        *outIndex = i;
                    }
                    return true;
                }
            }
            ThrowRangeErrorMessage(scriptContext, propName);
        }

        TemporalUnit ParseTemporalUnitString(
            JavascriptString* unitStr,
            TemporalUnitGroup unitGroup,
            bool allowAuto,
            bool allowDay)
        {
            if (unitStr == nullptr)
            {
                return TemporalUnit::Unset;
            }

            if (allowAuto && StringEqualsLiteral(unitStr, _u("auto")))
            {
                return TemporalUnit::Auto;
            }

            TemporalUnit parsed = TemporalUnit::Unset;
            if (StringEqualsLiteral(unitStr, _u("year")) || StringEqualsLiteral(unitStr, _u("years")))
            {
                parsed = TemporalUnit::Year;
            }
            else if (StringEqualsLiteral(unitStr, _u("month")) || StringEqualsLiteral(unitStr, _u("months")))
            {
                parsed = TemporalUnit::Month;
            }
            else if (StringEqualsLiteral(unitStr, _u("week")) || StringEqualsLiteral(unitStr, _u("weeks")))
            {
                parsed = TemporalUnit::Week;
            }
            else if (StringEqualsLiteral(unitStr, _u("day")) || StringEqualsLiteral(unitStr, _u("days")))
            {
                parsed = TemporalUnit::Day;
            }
            else if (StringEqualsLiteral(unitStr, _u("hour")) || StringEqualsLiteral(unitStr, _u("hours")))
            {
                parsed = TemporalUnit::Hour;
            }
            else if (StringEqualsLiteral(unitStr, _u("minute")) || StringEqualsLiteral(unitStr, _u("minutes")))
            {
                parsed = TemporalUnit::Minute;
            }
            else if (StringEqualsLiteral(unitStr, _u("second")) || StringEqualsLiteral(unitStr, _u("seconds")))
            {
                parsed = TemporalUnit::Second;
            }
            else if (StringEqualsLiteral(unitStr, _u("millisecond")) || StringEqualsLiteral(unitStr, _u("milliseconds")))
            {
                parsed = TemporalUnit::Millisecond;
            }
            else if (StringEqualsLiteral(unitStr, _u("microsecond")) || StringEqualsLiteral(unitStr, _u("microseconds")))
            {
                parsed = TemporalUnit::Microsecond;
            }
            else if (StringEqualsLiteral(unitStr, _u("nanosecond")) || StringEqualsLiteral(unitStr, _u("nanoseconds")))
            {
                parsed = TemporalUnit::Nanosecond;
            }
            else
            {
                return TemporalUnit::Unset;
            }

            bool isDateUnit = (parsed == TemporalUnit::Year || parsed == TemporalUnit::Month ||
                parsed == TemporalUnit::Week || parsed == TemporalUnit::Day);
            if (unitGroup == TemporalUnitGroup::Date && !isDateUnit)
            {
                return TemporalUnit::Unset;
            }
            if (unitGroup == TemporalUnitGroup::Time)
            {
                if (parsed == TemporalUnit::Day)
                {
                    return allowDay ? TemporalUnit::Day : TemporalUnit::Unset;
                }
                if (isDateUnit)
                {
                    return TemporalUnit::Unset;
                }
            }
            return parsed;
        }

        TemporalUnit GetTemporalUnitValuedOption(
            RecyclableObject* options,
            const char16* propName,
            TemporalUnitGroup unitGroup,
            bool allowAuto,
            bool allowDay,
            bool required,
            TemporalUnit defaultUnit,
            ScriptContext* scriptContext)
        {
            Assert(propName != nullptr && scriptContext != nullptr);
            if (options == nullptr)
            {
                if (required)
                {
                    ThrowRangeErrorMessage(scriptContext, propName);
                }
                return defaultUnit;
            }

            PropertyId pid = scriptContext->GetOrAddPropertyIdTracked(propName, static_cast<charcount_t>(wcslen(propName)));
            Var val = JavascriptOperators::GetProperty(options, pid, scriptContext);
            if (JavascriptOperators::IsUndefined(val))
            {
                if (required)
                {
                    ThrowRangeErrorMessage(scriptContext, propName);
                }
                return defaultUnit;
            }

            JavascriptString* unitStr = JavascriptConversion::ToString(val, scriptContext);
            TemporalUnit parsed = ParseTemporalUnitString(unitStr, unitGroup, allowAuto, allowDay);
            if (parsed == TemporalUnit::Unset)
            {
                ThrowRangeErrorMessage(scriptContext, propName);
            }
            return parsed;
        }

        TemporalRoundingMode GetRoundingModeOption(
            RecyclableObject* options,
            TemporalRoundingMode defaultMode,
            ScriptContext* scriptContext)
        {
            static const char16* const kModes[] = {
                _u("ceil"),
                _u("floor"),
                _u("expand"),
                _u("trunc"),
                _u("halfCeil"),
                _u("halfFloor"),
                _u("halfExpand"),
                _u("halfTrunc"),
                _u("halfEven")
            };
            size_t idx = 0;
            if (!GetStringOption(options, _u("roundingMode"), kModes, _countof(kModes), &idx, scriptContext))
            {
                return defaultMode;
            }
            return static_cast<TemporalRoundingMode>(idx);
        }

        TemporalOverflow GetTemporalOverflowOption(
            RecyclableObject* options,
            ScriptContext* scriptContext)
        {
            static const char16* const kOverflow[] = {
                _u("constrain"),
                _u("reject")
            };
            size_t idx = 0;
            if (!GetStringOption(options, _u("overflow"), kOverflow, _countof(kOverflow), &idx, scriptContext))
            {
                return TemporalOverflow::Constrain;
            }
            return static_cast<TemporalOverflow>(idx);
        }

        TemporalDisambiguation GetTemporalDisambiguationOption(
            RecyclableObject* options,
            ScriptContext* scriptContext)
        {
            static const char16* const kValues[] = {
                _u("compatible"),
                _u("earlier"),
                _u("later"),
                _u("reject")
            };
            size_t idx = 0;
            if (!GetStringOption(options, _u("disambiguation"), kValues, _countof(kValues), &idx, scriptContext))
            {
                return TemporalDisambiguation::Compatible;
            }
            return static_cast<TemporalDisambiguation>(idx);
        }

        TemporalOffsetOption GetTemporalOffsetOption(
            RecyclableObject* options,
            TemporalOffsetOption defaultOpt,
            ScriptContext* scriptContext)
        {
            static const char16* const kValues[] = {
                _u("prefer"),
                _u("use"),
                _u("ignore"),
                _u("reject")
            };
            size_t idx = 0;
            if (!GetStringOption(options, _u("offset"), kValues, _countof(kValues), &idx, scriptContext))
            {
                return defaultOpt;
            }
            return static_cast<TemporalOffsetOption>(idx);
        }

        TemporalShowOffset GetTemporalShowOffsetOption(
            RecyclableObject* options,
            ScriptContext* scriptContext)
        {
            static const char16* const kValues[] = {
                _u("auto"),
                _u("never")
            };
            size_t idx = 0;
            if (!GetStringOption(options, _u("offset"), kValues, _countof(kValues), &idx, scriptContext))
            {
                return TemporalShowOffset::Auto;
            }
            return static_cast<TemporalShowOffset>(idx);
        }

        TemporalShowTimeZoneName GetTemporalShowTimeZoneNameOption(
            RecyclableObject* options,
            ScriptContext* scriptContext)
        {
            static const char16* const kValues[] = {
                _u("auto"),
                _u("never"),
                _u("critical")
            };
            size_t idx = 0;
            if (!GetStringOption(options, _u("timeZoneName"), kValues, _countof(kValues), &idx, scriptContext))
            {
                return TemporalShowTimeZoneName::Auto;
            }
            return static_cast<TemporalShowTimeZoneName>(idx);
        }

        int64 GetRoundingIncrementOption(RecyclableObject* options, ScriptContext* scriptContext)
        {
            if (options == nullptr)
            {
                return 1;
            }
            PropertyId pid = scriptContext->GetOrAddPropertyIdTracked(_u("roundingIncrement"), 17);
            Var val = JavascriptOperators::GetProperty(options, pid, scriptContext);
            if (JavascriptOperators::IsUndefined(val))
            {
                return 1;
            }
            double num = JavascriptConversion::ToNumber(val, scriptContext);
            if (!NumberUtilities::IsFinite(num))
            {
                ThrowRangeErrorMessage(scriptContext, _u("roundingIncrement"));
            }
            double intVal = std::trunc(num);
            if (intVal < 1.0 || intVal > 1000000000.0)
            {
                ThrowRangeErrorMessage(scriptContext, _u("roundingIncrement"));
            }
            return static_cast<int64>(intVal);
        }

        int32 GetTemporalFractionalSecondDigitOption(RecyclableObject* options, ScriptContext* scriptContext)
        {
            if (options == nullptr)
            {
                return kPrecisionAuto;
            }
            PropertyId pid = scriptContext->GetOrAddPropertyIdTracked(_u("fractionalSecondDigits"), 22);
            Var val = JavascriptOperators::GetProperty(options, pid, scriptContext);
            if (JavascriptOperators::IsUndefined(val))
            {
                return kPrecisionAuto;
            }

            if (TaggedInt::Is(val) || JavascriptNumber::Is(val))
            {
                double num = TaggedInt::Is(val)
                    ? static_cast<double>(TaggedInt::ToInt32(val))
                    : JavascriptNumber::GetValue(val);
                if (!NumberUtilities::IsFinite(num))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("fractionalSecondDigits"));
                }
                double floored = std::floor(num);
                if (floored < 0.0 || floored > 9.0)
                {
                    ThrowRangeErrorMessage(scriptContext, _u("fractionalSecondDigits"));
                }
                return static_cast<int32>(floored);
            }

            JavascriptString* strVal = JavascriptConversion::ToString(val, scriptContext);
            if (StringEqualsLiteral(strVal, _u("auto")))
            {
                return kPrecisionAuto;
            }
            ThrowRangeErrorMessage(scriptContext, _u("fractionalSecondDigits"));
        }

        void ValidateTemporalRoundingIncrement(
            int64 increment,
            int64 dividend,
            bool inclusive,
            ScriptContext* scriptContext)
        {
            int64 maxVal = inclusive ? dividend : (dividend - 1);
            if (increment < 1 || increment > maxVal || (dividend % increment) != 0)
            {
                ThrowRangeErrorMessage(scriptContext, _u("roundingIncrement"));
            }
        }

        SecondsStringPrecisionRecord ToSecondsStringPrecisionRecord(
            TemporalUnit smallestUnit,
            int32 fractionalSecondDigits)
        {
            SecondsStringPrecisionRecord rec;
            switch (smallestUnit)
            {
            case TemporalUnit::Minute:
                rec.precision = kPrecisionMinute;
                rec.unit = TemporalUnit::Minute;
                rec.increment = 1;
                return rec;
            case TemporalUnit::Second:
                rec.precision = 0;
                rec.unit = TemporalUnit::Second;
                rec.increment = 1;
                return rec;
            case TemporalUnit::Millisecond:
                rec.precision = 3;
                rec.unit = TemporalUnit::Millisecond;
                rec.increment = 1;
                return rec;
            case TemporalUnit::Microsecond:
                rec.precision = 6;
                rec.unit = TemporalUnit::Microsecond;
                rec.increment = 1;
                return rec;
            case TemporalUnit::Nanosecond:
                rec.precision = 9;
                rec.unit = TemporalUnit::Nanosecond;
                rec.increment = 1;
                return rec;
            default:
                break;
            }

            if (fractionalSecondDigits == kPrecisionAuto)
            {
                rec.precision = kPrecisionAuto;
                rec.unit = TemporalUnit::Nanosecond;
                rec.increment = 1;
                return rec;
            }
            if (fractionalSecondDigits == 0)
            {
                rec.precision = 0;
                rec.unit = TemporalUnit::Second;
                rec.increment = 1;
                return rec;
            }
            if (fractionalSecondDigits <= 3)
            {
                static const int64 kInc[3] = { 100, 10, 1 };
                rec.precision = fractionalSecondDigits;
                rec.unit = TemporalUnit::Millisecond;
                rec.increment = kInc[fractionalSecondDigits - 1];
                return rec;
            }
            if (fractionalSecondDigits <= 6)
            {
                static const int64 kInc[3] = { 100, 10, 1 };
                rec.precision = fractionalSecondDigits;
                rec.unit = TemporalUnit::Microsecond;
                rec.increment = kInc[fractionalSecondDigits - 4];
                return rec;
            }
            static const int64 kInc[3] = { 100, 10, 1 };
            rec.precision = fractionalSecondDigits;
            rec.unit = TemporalUnit::Nanosecond;
            rec.increment = kInc[fractionalSecondDigits - 7];
            return rec;
        }

        DifferenceSettings GetDifferenceSettings(
            bool isSince,
            RecyclableObject* options,
            TemporalUnitGroup unitGroup,
            TemporalUnit fallbackSmallestUnit,
            TemporalUnit smallestLargestDefaultUnit,
            bool allowDay,
            ScriptContext* scriptContext)
        {
            // ECMA-262 GetDifferenceSettings alphabetical read order:
            // largestUnit, roundingIncrement, roundingMode, smallestUnit.
            // Parse all unit strings against the full Temporal unit vocabulary first,
            // then validate against unitGroup after all 4 options have been read.
            TemporalUnit largestUnit = GetTemporalUnitValuedOption(
                options,
                _u("largestUnit"),
                TemporalUnitGroup::DateTime,
                true,
                true,
                false,
                TemporalUnit::Auto,
                scriptContext);
            int64 roundingIncrement = GetRoundingIncrementOption(options, scriptContext);
            TemporalRoundingMode roundingMode = GetRoundingModeOption(options, TemporalRoundingMode::Trunc, scriptContext);
            TemporalUnit smallestUnit = GetTemporalUnitValuedOption(
                options,
                _u("smallestUnit"),
                TemporalUnitGroup::DateTime,
                false,
                true,
                false,
                fallbackSmallestUnit,
                scriptContext);

            auto isAllowedInGroup = [&](TemporalUnit u) -> bool
            {
                if (u == TemporalUnit::Auto)
                {
                    return true;
                }
                bool isDate = (u == TemporalUnit::Year || u == TemporalUnit::Month ||
                    u == TemporalUnit::Week || u == TemporalUnit::Day);
                if (unitGroup == TemporalUnitGroup::Date)
                {
                    return isDate;
                }
                if (unitGroup == TemporalUnitGroup::Time)
                {
                    return u == TemporalUnit::Day ? allowDay : !isDate;
                }
                return true;
            };

            if (!isAllowedInGroup(largestUnit) || !isAllowedInGroup(smallestUnit))
            {
                ThrowRangeErrorMessage(scriptContext, _u("Invalid unit for difference settings"));
            }

            if (largestUnit == TemporalUnit::Auto)
            {
                largestUnit = (UnitRank(smallestLargestDefaultUnit) <= UnitRank(smallestUnit))
                    ? smallestLargestDefaultUnit
                    : smallestUnit;
            }

            if (UnitRank(largestUnit) > UnitRank(smallestUnit))
            {
                ThrowRangeErrorMessage(scriptContext, _u("largestUnit must be larger than or equal to smallestUnit"));
            }

            int64 maxIncrement = 0;
            switch (smallestUnit)
            {
            case TemporalUnit::Hour: maxIncrement = 24; break;
            case TemporalUnit::Minute: maxIncrement = 60; break;
            case TemporalUnit::Second: maxIncrement = 60; break;
            case TemporalUnit::Millisecond: maxIncrement = 1000; break;
            case TemporalUnit::Microsecond: maxIncrement = 1000; break;
            case TemporalUnit::Nanosecond: maxIncrement = 1000; break;
            default: maxIncrement = 0; break;
            }
            if (maxIncrement > 0)
            {
                ValidateTemporalRoundingIncrement(roundingIncrement, maxIncrement, false, scriptContext);
            }

            if (isSince)
            {
                roundingMode = NegateRoundingMode(roundingMode);
            }

            DifferenceSettings settings;
            settings.smallestUnit = smallestUnit;
            settings.largestUnit = largestUnit;
            settings.roundingMode = roundingMode;
            settings.roundingIncrement = roundingIncrement;
            return settings;
        }

        int64 UnitToNanoseconds(TemporalUnit unit)
        {
            switch (unit)
            {
            case TemporalUnit::Day: return 86400000000000LL;
            case TemporalUnit::Hour: return 3600000000000LL;
            case TemporalUnit::Minute: return 60000000000LL;
            case TemporalUnit::Second: return 1000000000LL;
            case TemporalUnit::Millisecond: return 1000000LL;
            case TemporalUnit::Microsecond: return 1000LL;
            case TemporalUnit::Nanosecond: return 1LL;
            default: return 0;
            }
        }

        void ParseDurationLikeArgument(
            Var durationLike,
            ParsedDurationRecord* outDuration,
            ScriptContext* scriptContext)
        {
            Assert(outDuration != nullptr && scriptContext != nullptr);
            memset(outDuration, 0, sizeof(*outDuration));

            if (VarIs<JavascriptString>(durationLike))
            {
                ScopedAsciiString ascii;
                if (!ascii.Init(VarTo<JavascriptString>(durationLike)))
                {
                    if (ascii.IsOom())
                    {
                        JavascriptError::ThrowOutOfMemoryError(scriptContext);
                    }
                    ThrowRangeErrorMessage(scriptContext, _u("Invalid ISO duration string"));
                }
                if (!ParseTemporalDurationString(ascii.Data(), ascii.Length(), outDuration))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Invalid ISO duration string"));
                }
                return;
            }

            if (!JavascriptOperators::IsObject(durationLike))
            {
                ThrowTypeErrorMessage(scriptContext, _u("Duration argument must be an object or string"));
            }

            RecyclableObject* obj = VarTo<RecyclableObject>(durationLike);
            // Read all 10 fields in strict alphabetical order per ECMA-262 ToTemporalPartialDurationRecord:
            // days, hours, microseconds, milliseconds, minutes, months, nanoseconds, seconds, weeks, years.
            static const char16* const kFieldNames[10] = {
                _u("days"),
                _u("hours"),
                _u("microseconds"),
                _u("milliseconds"),
                _u("minutes"),
                _u("months"),
                _u("nanoseconds"),
                _u("seconds"),
                _u("weeks"),
                _u("years")
            };

            double values[10] = { 0 };
            bool anyDefined = false;

            for (size_t i = 0; i < 10; ++i)
            {
                PropertyId pid = scriptContext->GetOrAddPropertyIdTracked(
                    kFieldNames[i],
                    static_cast<charcount_t>(wcslen(kFieldNames[i])));
                Var propVal = JavascriptOperators::GetProperty(obj, pid, scriptContext);
                if (!JavascriptOperators::IsUndefined(propVal))
                {
                    anyDefined = true;
                    values[i] = ToIntegerIfIntegral(propVal, scriptContext, kFieldNames[i]);
                }
            }

            if (!anyDefined)
            {
                ThrowTypeErrorMessage(scriptContext, _u("Duration object must define at least one duration field"));
            }

            // Validate uniform sign across all non-zero components.
            int sign = 0;
            for (size_t i = 0; i < 10; ++i)
            {
                if (values[i] != 0.0)
                {
                    int curSign = (values[i] < 0.0) ? -1 : 1;
                    if (sign == 0)
                    {
                        sign = curSign;
                    }
                    else if (sign != curSign)
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("Duration fields must not have mixed signs"));
                    }
                }
            }

            // Validate years, months, weeks < 2^32.
            const double kMaxDateUnit = 4294967296.0;
            if (std::fabs(values[9]) >= kMaxDateUnit ||
                std::fabs(values[5]) >= kMaxDateUnit ||
                std::fabs(values[8]) >= kMaxDateUnit)
            {
                ThrowRangeErrorMessage(scriptContext, _u("Duration date field out of range"));
            }

            // Combine days + time units into exact Int128 nanoseconds and check |total| < 2^53 * 1e9.
            const int timeIndices[7] = { 0, 1, 4, 7, 3, 2, 6 }; // days, hours, minutes, seconds, ms, us, ns
            const UInt128 timeScales[7] = {
                static_cast<UInt128>(kNsPerDay),
                static_cast<UInt128>(kNsPerHour),
                static_cast<UInt128>(kNsPerMinute),
                static_cast<UInt128>(kNsPerSecond),
                static_cast<UInt128>(kNsPerMillisecond),
                static_cast<UInt128>(kNsPerMicrosecond),
                1ULL
            };

            UInt128 totalMagNs = 0;
            for (size_t k = 0; k < 7; ++k)
            {
                double v = values[timeIndices[k]];
                if (v == 0.0)
                {
                    continue;
                }
                Int128 iv = 0;
                if (!TryFiniteIntegralDoubleToInt128(v, &iv))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Duration time field out of range"));
                }
                UInt128 absIv = (iv < 0) ? (static_cast<UInt128>(-(iv + 1)) + 1) : static_cast<UInt128>(iv);
                if (absIv > (kMaxTimeDurationLimitNs - 1) / timeScales[k])
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Duration time field out of range"));
                }
                UInt128 term = absIv * timeScales[k];
                if (term >= kMaxTimeDurationLimitNs - totalMagNs)
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Duration time total out of range"));
                }
                totalMagNs += term;
            }

            outDuration->days = values[0];
            outDuration->hours = values[1];
            outDuration->microseconds = values[2];
            outDuration->milliseconds = values[3];
            outDuration->minutes = values[4];
            outDuration->months = values[5];
            outDuration->nanoseconds = values[6];
            outDuration->seconds = values[7];
            outDuration->weeks = values[8];
            outDuration->years = values[9];
            outDuration->totalTimeNs = (sign < 0) ? -static_cast<Int128>(totalMagNs) : static_cast<Int128>(totalMagNs);
        }

        Int128 GetSystemEpochNanoseconds(ScriptContext* scriptContext)
        {
#if ENABLE_TTD
            if (scriptContext->ShouldPerformReplayAction() || scriptContext->ShouldPerformRecordAction())
            {
                double resTime = scriptContext->GetThreadContext()->GetHiResTimer()->Now();
                if (scriptContext->ShouldPerformReplayAction())
                {
                    scriptContext->GetThreadContext()->TTDLog->ReplayDateTimeEvent(&resTime);
                }
                else
                {
                    scriptContext->GetThreadContext()->TTDLog->RecordDateTimeEvent(resTime);
                }
                Int128 ns = static_cast<Int128>(static_cast<int64>(resTime)) * kNsPerMillisecond;
                return ns;
            }
#endif

#ifdef _WIN32
            FILETIME ft;
            GetSystemTimePreciseAsFileTime(&ft);
            uint64 ticks100ns = (static_cast<uint64>(ft.dwHighDateTime) << 32) | static_cast<uint64>(ft.dwLowDateTime);
            Int128 epochNs = (static_cast<Int128>(ticks100ns) - static_cast<Int128>(116444736000000000ULL)) * 100;
            if (IsValidEpochNanoseconds(epochNs))
            {
                return epochNs;
            }
#else
            struct timespec ts;
            if (clock_gettime(CLOCK_REALTIME, &ts) == 0)
            {
                Int128 epochNs = static_cast<Int128>(ts.tv_sec) * kNsPerSecond + static_cast<Int128>(ts.tv_nsec);
                if (IsValidEpochNanoseconds(epochNs))
                {
                    return epochNs;
                }
            }
#endif
            double fallbackMs = scriptContext->GetThreadContext()->GetHiResTimer()->Now();
            return static_cast<Int128>(static_cast<int64>(fallbackMs)) * kNsPerMillisecond;
        }

        void GetSystemTimeZoneIdentifier(char* outId, size_t outCap, ScriptContext* scriptContext)
        {
            Assert(outId != nullptr && outCap >= 4);
#ifdef INTL_ICU
            if (scriptContext != nullptr && scriptContext->IsIntlEnabled())
            {
                UChar tzU16[128];
                UErrorCode status = U_ZERO_ERROR;
                int32_t tzLen = ucal_getDefaultTimeZone(tzU16, static_cast<int32_t>(_countof(tzU16)), &status);
                CheckIcuOom(status, scriptContext);
#if !defined(WINDOWS10_ICU) && defined(U_ICU_VERSION_MAJOR_NUM) && U_ICU_VERSION_MAJOR_NUM >= 65
                if (U_FAILURE(status) || tzLen <= 0 || tzLen >= static_cast<int32_t>(_countof(tzU16)))
                {
                    status = U_ZERO_ERROR;
                    tzLen = ucal_getHostTimeZone(tzU16, static_cast<int32_t>(_countof(tzU16)), &status);
                    CheckIcuOom(status, scriptContext);
                }
#endif
                if (U_SUCCESS(status) && tzLen > 0 && static_cast<size_t>(tzLen) < _countof(tzU16))
                {
                    char ascii[128];
                    bool allAscii = true;
                    for (int32_t i = 0; i < tzLen; ++i)
                    {
                        if (tzU16[i] == 0 || tzU16[i] > 0x7F)
                        {
                            allAscii = false;
                            break;
                        }
                        ascii[i] = static_cast<char>(tzU16[i]);
                    }
                    if (allAscii)
                    {
                        ascii[tzLen] = '\0';
                        char matched[128];
                        if (TryMatchIanaTimeZone(ascii, static_cast<size_t>(tzLen), matched, sizeof(matched), scriptContext))
                        {
                            CanonicalizePrimaryTimeZoneId(matched, outId, outCap, scriptContext);
                            return;
                        }
                    }
                }
            }
#else
            (void)scriptContext;
#endif
            js_memcpy_s(outId, outCap, "UTC", 4);
        }

        bool ResolveTimeZoneOffsetForInstant(
            const char* tzInput,
            size_t tzInputLen,
            Int128 epochNs,
            Int128* outOffsetNs,
            ScriptContext* scriptContext)
        {
            if (tzInput == nullptr || tzInputLen == 0 || outOffsetNs == nullptr)
            {
                return false;
            }

            // Offset time zone string: (+/-)HH[:MM] or (+/-)HHMM (no sub-minute precision).
            Int128 directOffsetNs = 0;
            if (ParseUtcOffsetNanoseconds(tzInput, tzInputLen, false, &directOffsetNs, nullptr))
            {
                *outOffsetNs = directOffsetNs;
                return true;
            }

            // UTC is always available regardless of Intl / ICU enablement.
            if (AsciiEqualsIgnoreCase(tzInput, tzInputLen, "UTC", 3))
            {
                *outOffsetNs = 0;
                return true;
            }

#ifdef INTL_ICU
            if (scriptContext != nullptr && scriptContext->IsIntlEnabled())
            {
                char matched[128];
                if (!TryMatchIanaTimeZone(tzInput, tzInputLen, matched, sizeof(matched), scriptContext))
                {
                    return false;
                }

                size_t matchedLen = strlen(matched);
                if (IsUtcAlias(matched, matchedLen))
                {
                    *outOffsetNs = 0;
                    return true;
                }

                UChar tzU16[128];
                for (size_t i = 0; i < matchedLen; ++i)
                {
                    tzU16[i] = static_cast<UChar>(static_cast<unsigned char>(matched[i]));
                }

                UErrorCode status = U_ZERO_ERROR;
                PlatformAgnostic::ICUHelpers::ScopedUCalendar cal(
                    ucal_open(tzU16, static_cast<int32_t>(matchedLen), "en_US_POSIX", UCAL_GREGORIAN, &status));
                CheckIcuOom(status, scriptContext);
                if (U_FAILURE(status) || cal == nullptr)
                {
                    return false;
                }

                ucal_setGregorianChange(cal, -std::numeric_limits<double>::max(), &status);
                if (U_FAILURE(status))
                {
                    status = U_ZERO_ERROR;
                }

                double epochMs = static_cast<double>(FloorDiv128(epochNs, kNsPerMillisecond));
                ucal_setMillis(cal, epochMs, &status);
                CheckIcuOom(status, scriptContext);
                if (U_FAILURE(status))
                {
                    return false;
                }

                int32_t rawOffsetMs = ucal_get(cal, UCAL_ZONE_OFFSET, &status);
                int32_t dstOffsetMs = ucal_get(cal, UCAL_DST_OFFSET, &status);
                CheckIcuOom(status, scriptContext);
                if (U_FAILURE(status))
                {
                    return false;
                }

                *outOffsetNs = (static_cast<Int128>(rawOffsetMs) + static_cast<Int128>(dstOffsetMs)) * kNsPerMillisecond;
                return true;
            }
#else
            (void)epochNs;
            (void)scriptContext;
#endif
            return false;
        }

        void FormatMinuteOffsetString(Int128 offsetNs, char* outBuf, size_t outCap)
        {
            Assert(outCap >= 7);
            Int128 roundedNs = RoundNumberToIncrement(offsetNs, static_cast<UInt128>(kNsPerMinute), TemporalRoundingMode::HalfExpand);
            int64 totalMinutes = static_cast<int64>(roundedNs / kNsPerMinute);
            char sign = (totalMinutes < 0) ? '-' : '+';
            int64 absMinutes = (totalMinutes < 0) ? -totalMinutes : totalMinutes;
            int64 hh = absMinutes / 60;
            int64 mm = absMinutes % 60;
            snprintf(outBuf, outCap, "%c%02lld:%02lld", sign, static_cast<long long>(hh), static_cast<long long>(mm));
        }

        void FormatExactOffsetString(Int128 offsetNs, char* outBuf, size_t outCap)
        {
            Assert(outCap >= 24);
            char sign = (offsetNs < 0) ? '-' : '+';
            UInt128 absNs = (offsetNs < 0) ? static_cast<UInt128>(-offsetNs) : static_cast<UInt128>(offsetNs);
            uint64 totalSec = static_cast<uint64>(absNs / static_cast<UInt128>(kNsPerSecond));
            uint64 subNs = static_cast<uint64>(absNs % static_cast<UInt128>(kNsPerSecond));
            uint64 hh = totalSec / 3600ULL;
            uint64 mm = (totalSec % 3600ULL) / 60ULL;
            uint64 ss = totalSec % 60ULL;
            if (ss == 0ULL && subNs == 0ULL)
            {
                snprintf(outBuf, outCap, "%c%02llu:%02llu", sign,
                    static_cast<unsigned long long>(hh), static_cast<unsigned long long>(mm));
            }
            else if (subNs == 0ULL)
            {
                snprintf(outBuf, outCap, "%c%02llu:%02llu:%02llu", sign,
                    static_cast<unsigned long long>(hh), static_cast<unsigned long long>(mm),
                    static_cast<unsigned long long>(ss));
            }
            else
            {
                char frac[10];
                snprintf(frac, sizeof(frac), "%09llu", static_cast<unsigned long long>(subNs));
                int end = 8;
                while (end > 0 && frac[end] == '0')
                {
                    frac[end] = '\0';
                    --end;
                }
                snprintf(outBuf, outCap, "%c%02llu:%02llu:%02llu.%s", sign,
                    static_cast<unsigned long long>(hh), static_cast<unsigned long long>(mm),
                    static_cast<unsigned long long>(ss), frac);
            }
        }

        bool IsUtcAlias(const char* s, size_t len)
        {
            static const char* const kUtcAliases[] = {
                "UTC", "Etc/UTC", "Etc/GMT", "Etc/UCT", "GMT",
                "Etc/GMT+0", "Etc/GMT-0", "Etc/GMT0", "Etc/Greenwich",
                "Etc/Universal", "Etc/Zulu", "GMT+0", "GMT-0", "GMT0",
                "Greenwich", "UCT", "Universal", "Zulu"
            };
            for (size_t i = 0; i < _countof(kUtcAliases); ++i)
            {
                const char* alias = kUtcAliases[i];
                if (AsciiEqualsIgnoreCase(s, len, alias, strlen(alias)))
                {
                    return true;
                }
            }
            return false;
        }

        bool IsValidTimeZoneIANAName(const char* s, size_t len)
        {
            if (s == nullptr || len == 0)
            {
                return false;
            }
            size_t pos = 0;
            while (pos < len)
            {
                size_t compStart = pos;
                if (!IsValidTzLeadingChar(s[pos]))
                {
                    return false;
                }
                ++pos;
                while (pos < len && s[pos] != '/')
                {
                    if (!IsValidTzChar(s[pos]))
                    {
                        return false;
                    }
                    ++pos;
                }
                size_t compLen = pos - compStart;
                if ((compLen == 1 && s[compStart] == '.') ||
                    (compLen == 2 && s[compStart] == '.' && s[compStart + 1] == '.'))
                {
                    return false;
                }
                if (pos < len)
                {
                    // Trailing '/' is invalid.
                    ++pos;
                    if (pos == len)
                    {
                        return false;
                    }
                }
            }
            return true;
        }

#ifdef INTL_ICU
        namespace
        {
            struct IanaZoneTableEntry
            {
                char canonical[64];
                char primary[64];
            };

            static constexpr size_t kMaxIanaZoneTableEntries = 1024;
            static IanaZoneTableEntry gIanaZoneTable[kMaxIanaZoneTableEntries];
            static size_t gIanaZoneTableCount = 0;
            static std::atomic<int> gIanaZoneTableState(0); // 0=uninit, 1=initializing, 2=ready

            int AsciiCompareIgnoreCase(const char* a, size_t aLen, const char* b, size_t bLen)
            {
                size_t minLen = (aLen < bLen) ? aLen : bLen;
                for (size_t i = 0; i < minLen; ++i)
                {
                    unsigned char ca = static_cast<unsigned char>(a[i]);
                    unsigned char cb = static_cast<unsigned char>(b[i]);
                    if (ca >= 'A' && ca <= 'Z') ca = static_cast<unsigned char>(ca - 'A' + 'a');
                    if (cb >= 'A' && cb <= 'Z') cb = static_cast<unsigned char>(cb - 'A' + 'a');
                    if (ca != cb)
                    {
                        return (ca < cb) ? -1 : 1;
                    }
                }
                if (aLen != bLen)
                {
                    return (aLen < bLen) ? -1 : 1;
                }
                return 0;
            }

            void CanonicalizePrimaryTimeZoneIdIcuUncached(
                const char* inputId,
                char* outId,
                size_t outCap,
                bool* outOom)
            {
                size_t inLen = strlen(inputId);
                if (IsUtcAlias(inputId, inLen))
                {
                    js_memcpy_s(outId, outCap, "UTC", 4);
                    return;
                }

                if (inLen > 0 && inLen < 128)
                {
                    UChar inU16[128];
                    for (size_t i = 0; i < inLen; ++i)
                    {
                        inU16[i] = static_cast<UChar>(static_cast<unsigned char>(inputId[i]));
                    }

#if !defined(WINDOWS10_ICU) && defined(U_ICU_VERSION_MAJOR_NUM) && U_ICU_VERSION_MAJOR_NUM >= 76
                    UChar ianaU16[128];
                    UErrorCode ianaStatus = U_ZERO_ERROR;
                    int32_t ianaLen = ucal_getIanaTimeZoneID(
                        inU16,
                        static_cast<int32_t>(inLen),
                        ianaU16,
                        static_cast<int32_t>(_countof(ianaU16)),
                        &ianaStatus);
                    if (ianaStatus == U_MEMORY_ALLOCATION_ERROR && outOom != nullptr)
                    {
                        *outOom = true;
                        return;
                    }
                    char ianaAscii[128];
                    if (!ICU_FAILURE(ianaStatus) && ianaLen > 0 &&
                        static_cast<size_t>(ianaLen) < sizeof(ianaAscii) &&
                        static_cast<size_t>(ianaLen) < outCap)
                    {
                        bool allAscii = true;
                        for (int32_t i = 0; i < ianaLen; ++i)
                        {
                            if (ianaU16[i] == 0 || ianaU16[i] > 0x7F)
                            {
                                allAscii = false;
                                break;
                            }
                            ianaAscii[i] = static_cast<char>(ianaU16[i]);
                        }
                        if (allAscii)
                        {
                            ianaAscii[ianaLen] = '\0';
                            if (IsUtcAlias(ianaAscii, static_cast<size_t>(ianaLen)))
                            {
                                js_memcpy_s(outId, outCap, "UTC", 4);
                                return;
                            }
                            for (size_t i = 0; i < _countof(gCldrToIanaPrimary); ++i)
                            {
                                if (strcmp(ianaAscii, gCldrToIanaPrimary[i].cldr) == 0)
                                {
                                    size_t mappedLen = strlen(gCldrToIanaPrimary[i].iana);
                                    if (mappedLen < outCap)
                                    {
                                        js_memcpy_s(outId, outCap, gCldrToIanaPrimary[i].iana, mappedLen + 1);
                                        return;
                                    }
                                }
                            }
                            js_memcpy_s(outId, outCap, ianaAscii, static_cast<size_t>(ianaLen) + 1);
                            return;
                        }
                    }
#endif

                    UChar canonU16[128];
                    UBool isSystemId = FALSE;
                    UErrorCode status = U_ZERO_ERROR;
                    int32_t canonLen = ucal_getCanonicalTimeZoneID(
                        inU16,
                        static_cast<int32_t>(inLen),
                        canonU16,
                        static_cast<int32_t>(_countof(canonU16)),
                        &isSystemId,
                        &status);
                    if (status == U_MEMORY_ALLOCATION_ERROR && outOom != nullptr)
                    {
                        *outOom = true;
                        return;
                    }
                    char canonAscii[128];
                    if (!ICU_FAILURE(status) && canonLen > 0 &&
                        static_cast<size_t>(canonLen) < sizeof(canonAscii) &&
                        static_cast<size_t>(canonLen) < outCap)
                    {
                        bool allAscii = true;
                        for (int32_t i = 0; i < canonLen; ++i)
                        {
                            if (canonU16[i] == 0 || canonU16[i] > 0x7F)
                            {
                                allAscii = false;
                                break;
                            }
                            canonAscii[i] = static_cast<char>(canonU16[i]);
                        }
                        if (allAscii)
                        {
                            canonAscii[canonLen] = '\0';
                            if (IsUtcAlias(canonAscii, static_cast<size_t>(canonLen)))
                            {
                                js_memcpy_s(outId, outCap, "UTC", 4);
                                return;
                            }
                            for (size_t i = 0; i < _countof(gCldrToIanaPrimary); ++i)
                            {
                                if (strcmp(canonAscii, gCldrToIanaPrimary[i].cldr) == 0)
                                {
                                    size_t mappedLen = strlen(gCldrToIanaPrimary[i].iana);
                                    if (mappedLen < outCap)
                                    {
                                        js_memcpy_s(outId, outCap, gCldrToIanaPrimary[i].iana, mappedLen + 1);
                                        return;
                                    }
                                }
                            }
                            js_memcpy_s(outId, outCap, canonAscii, static_cast<size_t>(canonLen) + 1);
                            return;
                        }
                    }
                }

                if (inLen < outCap)
                {
                    js_memcpy_s(outId, outCap, inputId, inLen + 1);
                }
                else if (outCap >= 4)
                {
                    js_memcpy_s(outId, outCap, "UTC", 4);
                }
            }

            bool EnsureIanaZoneTableReady(ScriptContext* scriptContext)
            {
                int state = gIanaZoneTableState.load(std::memory_order_acquire);
                if (state == 2)
                {
                    return true;
                }
                for (;;)
                {
                    int expected = 0;
                    if (gIanaZoneTableState.compare_exchange_strong(
                            expected, 1, std::memory_order_acq_rel, std::memory_order_acquire))
                    {
                        bool oom = false;
                        size_t count = 0;
                        UErrorCode status = U_ZERO_ERROR;
                        PlatformAgnostic::ICUHelpers::ScopedUEnumeration zones(
                            ucal_openTimeZoneIDEnumeration(UCAL_ZONE_TYPE_ANY, nullptr, nullptr, &status));
                        if (status == U_MEMORY_ALLOCATION_ERROR)
                        {
                            oom = true;
                        }
                        else if (U_FAILURE(status) || zones == nullptr)
                        {
                            gIanaZoneTableState.store(0, std::memory_order_release);
                            return false;
                        }
                        else
                        {
                            for (;;)
                            {
                                int32_t elemLen = 0;
                                const char* elem = uenum_next(zones, &elemLen, &status);
                                if (status == U_MEMORY_ALLOCATION_ERROR)
                                {
                                    oom = true;
                                    break;
                                }
                                if (elem == nullptr || U_FAILURE(status))
                                {
                                    break;
                                }
                                if (elemLen <= 0 ||
                                    static_cast<size_t>(elemLen) >= sizeof(gIanaZoneTable[0].canonical) ||
                                    IsExcludedNonIanaZone(elem, static_cast<size_t>(elemLen)))
                                {
                                    continue;
                                }
                                if (count >= kMaxIanaZoneTableEntries)
                                {
                                    break;
                                }
                                IanaZoneTableEntry& entry = gIanaZoneTable[count];
                                js_memcpy_s(entry.canonical, sizeof(entry.canonical), elem, static_cast<size_t>(elemLen));
                                entry.canonical[elemLen] = '\0';
                                CanonicalizePrimaryTimeZoneIdIcuUncached(
                                    entry.canonical, entry.primary, sizeof(entry.primary), &oom);
                                if (oom)
                                {
                                    break;
                                }
                                ++count;
                            }
                        }

                        if (oom)
                        {
                            gIanaZoneTableState.store(0, std::memory_order_release);
                            JavascriptError::ThrowOutOfMemoryError(scriptContext);
                        }

                        // Sort gIanaZoneTable[0..count) by case-insensitive ASCII canonical name (insertion/shell sort).
                        for (size_t gap = count / 2; gap > 0; gap /= 2)
                        {
                            for (size_t i = gap; i < count; ++i)
                            {
                                IanaZoneTableEntry temp = gIanaZoneTable[i];
                                size_t tempLen = strlen(temp.canonical);
                                size_t j = i;
                                while (j >= gap)
                                {
                                    const char* prev = gIanaZoneTable[j - gap].canonical;
                                    if (AsciiCompareIgnoreCase(prev, strlen(prev), temp.canonical, tempLen) <= 0)
                                    {
                                        break;
                                    }
                                    gIanaZoneTable[j] = gIanaZoneTable[j - gap];
                                    j -= gap;
                                }
                                gIanaZoneTable[j] = temp;
                            }
                        }

                        gIanaZoneTableCount = count;
                        gIanaZoneTableState.store(2, std::memory_order_release);
                        return true;
                    }
                    if (expected == 2)
                    {
                        return true;
                    }
                    // Another thread is currently initializing; yield briefly until state != 1.
                    while ((state = gIanaZoneTableState.load(std::memory_order_acquire)) == 1)
                    {
                        std::this_thread::yield();
                    }
                    if (state == 2)
                    {
                        return true;
                    }
                }
            }

            const IanaZoneTableEntry* LookupIanaZoneEntry(
                const char* tzAscii,
                size_t tzLen,
                ScriptContext* scriptContext)
            {
                if (tzAscii == nullptr || tzLen == 0 || tzLen >= sizeof(gIanaZoneTable[0].canonical) ||
                    IsExcludedNonIanaZone(tzAscii, tzLen))
                {
                    return nullptr;
                }
                if (!EnsureIanaZoneTableReady(scriptContext))
                {
                    return nullptr;
                }
                size_t lo = 0;
                size_t hi = gIanaZoneTableCount;
                while (lo < hi)
                {
                    size_t mid = lo + (hi - lo) / 2;
                    const char* cand = gIanaZoneTable[mid].canonical;
                    int cmp = AsciiCompareIgnoreCase(cand, strlen(cand), tzAscii, tzLen);
                    if (cmp == 0)
                    {
                        return &gIanaZoneTable[mid];
                    }
                    if (cmp < 0)
                    {
                        lo = mid + 1;
                    }
                    else
                    {
                        hi = mid;
                    }
                }
                return nullptr;
            }
        } // namespace
#endif

#ifdef INTL_ICU
        bool TryMatchIanaTimeZone(
            const char* tzAscii,
            size_t tzLen,
            char* outId,
            size_t outCap,
            ScriptContext* scriptContext)
        {
            const IanaZoneTableEntry* entry = LookupIanaZoneEntry(tzAscii, tzLen, scriptContext);
            if (entry == nullptr)
            {
                return false;
            }
            size_t len = strlen(entry->canonical);
            if (len >= outCap)
            {
                return false;
            }
            js_memcpy_s(outId, outCap, entry->canonical, len + 1);
            return true;
        }
#endif

        void CanonicalizePrimaryTimeZoneId(
            const char* inputId,
            char* outId,
            size_t outCap,
            ScriptContext* scriptContext)
        {
            size_t inLen = strlen(inputId);
            if (IsUtcAlias(inputId, inLen))
            {
                js_memcpy_s(outId, outCap, "UTC", 4);
                return;
            }

#ifdef INTL_ICU
            if (scriptContext != nullptr && scriptContext->IsIntlEnabled() && inLen > 0 && inLen < 128)
            {
                const IanaZoneTableEntry* entry = LookupIanaZoneEntry(inputId, inLen, scriptContext);
                if (entry != nullptr)
                {
                    size_t primLen = strlen(entry->primary);
                    if (primLen < outCap)
                    {
                        js_memcpy_s(outId, outCap, entry->primary, primLen + 1);
                        return;
                    }
                }
                bool oom = false;
                CanonicalizePrimaryTimeZoneIdIcuUncached(inputId, outId, outCap, &oom);
                if (oom)
                {
                    JavascriptError::ThrowOutOfMemoryError(scriptContext);
                }
                return;
            }
#else
            (void)scriptContext;
#endif

            if (inLen < outCap)
            {
                js_memcpy_s(outId, outCap, inputId, inLen + 1);
            }
            else if (outCap >= 4)
            {
                js_memcpy_s(outId, outCap, "UTC", 4);
            }
        }

        void ParseTimeZoneIdentifier(
            Var tzVal,
            char* outId,
            size_t outCap,
            ScriptContext* scriptContext)
        {
            Assert(outId != nullptr && outCap >= 8 && scriptContext != nullptr);
            if (!VarIs<JavascriptString>(tzVal))
            {
                ThrowTypeErrorMessage(scriptContext, _u("Time zone must be a string"));
            }

            ScopedAsciiString ascii;
            if (!ascii.Init(VarTo<JavascriptString>(tzVal)))
            {
                if (ascii.IsOom())
                {
                    JavascriptError::ThrowOutOfMemoryError(scriptContext);
                }
                ThrowRangeErrorMessage(scriptContext, _u("Invalid time zone identifier"));
            }

            Int128 offsetNs = 0;
            if (ParseUtcOffsetNanoseconds(ascii.Data(), ascii.Length(), false, &offsetNs, nullptr))
            {
                FormatMinuteOffsetString(offsetNs, outId, outCap);
                return;
            }

            if (!IsValidTimeZoneIANAName(ascii.Data(), ascii.Length()))
            {
                ThrowRangeErrorMessage(scriptContext, _u("Invalid time zone identifier"));
            }

            if (AsciiEqualsIgnoreCase(ascii.Data(), ascii.Length(), "UTC", 3))
            {
                js_memcpy_s(outId, outCap, "UTC", 4);
                return;
            }

#ifdef INTL_ICU
            if (scriptContext->IsIntlEnabled())
            {
                char matched[128];
                if (TryMatchIanaTimeZone(ascii.Data(), ascii.Length(), matched, sizeof(matched), scriptContext))
                {
                    size_t mLen = strlen(matched);
                    if (mLen < outCap)
                    {
                        js_memcpy_s(outId, outCap, matched, mLen + 1);
                        return;
                    }
                }
            }
#endif
            ThrowRangeErrorMessage(scriptContext, _u("Unknown time zone identifier"));
        }

        bool TimeZoneEquals(
            const char* tzA,
            const char* tzB,
            ScriptContext* scriptContext)
        {
            Assert(tzA != nullptr && tzB != nullptr);
            if (strcmp(tzA, tzB) == 0)
            {
                return true;
            }
            if (tzA[0] == '+' || tzA[0] == '-' || tzB[0] == '+' || tzB[0] == '-')
            {
                return false;
            }
            char primA[128];
            char primB[128];
            CanonicalizePrimaryTimeZoneId(tzA, primA, sizeof(primA), scriptContext);
            CanonicalizePrimaryTimeZoneId(tzB, primB, sizeof(primB), scriptContext);
            return strcmp(primA, primB) == 0;
        }

        void ToTemporalTimeZoneIdentifier(
            Var tzVal,
            char* outId,
            size_t outCap,
            ScriptContext* scriptContext)
        {
            Assert(outId != nullptr && outCap >= 8 && scriptContext != nullptr);

            if (TryGetZonedDateTimeTimeZone(tzVal, outId, outCap))
            {
                return;
            }

            // Non-ZonedDateTime objects (and non-string primitives) throw TypeError per ECMA-262 ToTemporalTimeZoneIdentifier.
            if (!VarIs<JavascriptString>(tzVal))
            {
                ThrowTypeErrorMessage(scriptContext, _u("Time zone must be a string or Temporal.ZonedDateTime"));
            }

            ScopedAsciiString ascii;
            if (!ascii.Init(VarTo<JavascriptString>(tzVal)))
            {
                if (ascii.IsOom())
                {
                    JavascriptError::ThrowOutOfMemoryError(scriptContext);
                }
                ThrowRangeErrorMessage(scriptContext, _u("Invalid time zone identifier"));
            }

            bool isOffset = false;
            if (!ParseTemporalTimeZoneString(ascii.Data(), ascii.Length(), outId, outCap, &isOffset))
            {
                ThrowRangeErrorMessage(scriptContext, _u("Invalid time zone identifier"));
            }

            if (isOffset)
            {
                return;
            }

            if (AsciiEqualsIgnoreCase(outId, strlen(outId), "UTC", 3))
            {
                js_memcpy_s(outId, outCap, "UTC", 4);
                return;
            }

#ifdef INTL_ICU
            if (scriptContext->IsIntlEnabled())
            {
                char matched[128];
                if (TryMatchIanaTimeZone(outId, strlen(outId), matched, sizeof(matched), scriptContext))
                {
                    size_t mLen = strlen(matched);
                    if (mLen < outCap)
                    {
                        js_memcpy_s(outId, outCap, matched, mLen + 1);
                        return;
                    }
                }
            }
#endif
            ThrowRangeErrorMessage(scriptContext, _u("Unknown time zone identifier"));
        }

        const char16* TryGetDebuggerDisplayName(const FunctionInfo* functionInfo)
        {
            if (const char16* name = TryGetInstantDebuggerDisplayName(functionInfo))
            {
                return name;
            }
            if (const char16* name = TryGetDurationDebuggerDisplayName(functionInfo))
            {
                return name;
            }
            if (const char16* name = TryGetPlainTimeDebuggerDisplayName(functionInfo))
            {
                return name;
            }
            if (const char16* name = TryGetPlainDateDebuggerDisplayName(functionInfo))
            {
                return name;
            }
            if (const char16* name = TryGetPlainDateTimeDebuggerDisplayName(functionInfo))
            {
                return name;
            }
            return TryGetZonedDateTimeDebuggerDisplayName(functionInfo);
        }
    } // namespace Temporal

    void TemporalBuiltIns::Initialize(JavascriptLibrary* library, DynamicObject* temporalObject)
    {
        Assert(library != nullptr && temporalObject != nullptr);
        SetToStringTagImpl(library, temporalObject, _u("Temporal"));
        Temporal::InitializeNow(library, temporalObject);
        Temporal::InitializeInstant(library, temporalObject);
        Temporal::InitializeDuration(library, temporalObject);
        Temporal::InitializePlainTime(library, temporalObject);
        Temporal::InitializePlainDate(library, temporalObject);
        Temporal::InitializePlainYearMonth(library, temporalObject);
        Temporal::InitializePlainMonthDay(library, temporalObject);
        Temporal::InitializePlainDateTime(library, temporalObject);
        Temporal::InitializeZonedDateTime(library, temporalObject);
    }

    DynamicObject* TemporalBuiltIns::RegisterClassImpl(
        JavascriptLibrary* library,
        DynamicObject* temporalObject,
        const char16* className,
        FunctionInfo* ctorInfo,
        int length,
        const char16* toStringTag,
        DynamicObject* prototypeParent,
        RuntimeFunction** outCtor)
    {
        Assert(library != nullptr && temporalObject != nullptr && className != nullptr && ctorInfo != nullptr);
        ScriptContext* scriptContext = library->GetScriptContext();

        DynamicObject* proto = (prototypeParent != nullptr)
            ? library->CreateObject(prototypeParent)
            : library->CreateObject();

        if (toStringTag != nullptr)
        {
            SetToStringTagImpl(library, proto, toStringTag);
        }

        PropertyId classPid = scriptContext->GetOrAddPropertyIdTracked(className, static_cast<charcount_t>(wcslen(className)));
        RuntimeFunction* ctor = library->DefaultCreateFunction(ctorInfo, length, proto, nullptr, classPid);
        library->AddMember(proto, PropertyIds::constructor, ctor, PropertyWritable | PropertyConfigurable);
        library->AddMember(temporalObject, classPid, ctor, PropertyBuiltInMethodDefaults);

        if (outCtor != nullptr)
        {
            *outCtor = ctor;
        }
        return proto;
    }

    JavascriptFunction* TemporalBuiltIns::AddMethodImpl(
        JavascriptLibrary* library,
        DynamicObject* obj,
        const char16* methodName,
        FunctionInfo* functionInfo,
        int length)
    {
        Assert(library != nullptr && obj != nullptr && methodName != nullptr && functionInfo != nullptr);
        ScriptContext* scriptContext = library->GetScriptContext();
        PropertyId pid = scriptContext->GetOrAddPropertyIdTracked(methodName, static_cast<charcount_t>(wcslen(methodName)));
        return library->AddFunctionToLibraryObject(obj, pid, functionInfo, length);
    }

    RuntimeFunction* TemporalBuiltIns::AddGetterImpl(
        JavascriptLibrary* library,
        DynamicObject* obj,
        const char16* propName,
        FunctionInfo* functionInfo)
    {
        Assert(library != nullptr && obj != nullptr && propName != nullptr && functionInfo != nullptr);
        ScriptContext* scriptContext = library->GetScriptContext();
        PropertyId pid = scriptContext->GetOrAddPropertyIdTracked(propName, static_cast<charcount_t>(wcslen(propName)));
        return library->AddGetterToLibraryObject(obj, pid, functionInfo);
    }

    void TemporalBuiltIns::SetToStringTagImpl(
        JavascriptLibrary* library,
        DynamicObject* obj,
        const char16* toStringTag)
    {
        Assert(library != nullptr && obj != nullptr && toStringTag != nullptr);
        ScriptContext* scriptContext = library->GetScriptContext();
        JavascriptString* tagStr = JavascriptString::NewCopySz(toStringTag, scriptContext);
        library->AddMember(obj, PropertyIds::_symbolToStringTag, tagStr, PropertyConfigurable);
    }

    void TemporalBuiltIns::AddMemberImpl(
        JavascriptLibrary* library,
        DynamicObject* obj,
        const char16* propName,
        Var value,
        PropertyAttributes attributes)
    {
        Assert(library != nullptr && obj != nullptr && propName != nullptr && value != nullptr);
        ScriptContext* scriptContext = library->GetScriptContext();
        PropertyId pid = scriptContext->GetOrAddPropertyIdTracked(propName, static_cast<charcount_t>(wcslen(propName)));
        library->AddMember(obj, pid, value, attributes);
    }
} // namespace Js
