//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#include "RuntimeLibraryPch.h"
#include "Library/IntlModernShared.h"
#include "Library/IntlCollator.h"

#ifdef INTL_ICU

// Ownership record (doc/memory-management.md section 3):
//
// Resource / creation call:   UCollator* from ucol_open (EntryNewInstance -> ResolveAndOpenCollator);
//                             transient ScopedUCollator in CompareStrings and ScopedUEnumeration in
//                             IsLocaleCollationSupported.
// Domain / allocator:         ICU library heap for UCollator* / UEnumeration*; Recycler heap
//                             (RecyclerNewWithBarrierFinalized) for IntlCollatorState reachable via
//                             InternalPropertyIds::HiddenObject and linked symmetrically with the
//                             bound compare RuntimeFunction via IntlBoundState. Temporary
//                             normalization scratch uses Chakra TempAllocator inside leaf calls.
// Physical base / release:    UCollator* closed via ucol_close in IntlCollatorState::Dispose() or
//                             explicitly inside ScopedUCollator. Retained JS pointers (locale,
//                             usage, sensitivity, collation, caseFirst, boundCompare) live in
//                             Field() write-barrier slots; booleans and raw UCollator* use
//                             FieldNoBarrier().
// Logical / borrowed views:   No ICU-owned pointer or Recycler char16* buffer survives across user
//                             JS execution or GC allocation. EntryBoundCompare completes ToString(x)
//                             and ToString(y) before reacquiring the live UCollator* and normalizing.
// Owner / transfer point:     IntlCollatorState is the sole owner of its UCollator*. A try/catch
//                             around IntlCollatorState::New closes collator if Recycler allocation
//                             throws OOM. If IntlModern::SetState fails, the unpublished state is
//                             finalized by the Recycler.
// Borrow invalidation:        All user-visible coercions (newTarget.prototype, CanonicalizeLocaleList,
//                             CoerceOptionsToObject, option property reads, and argument ToString)
//                             finish before ResolveAndOpenCollator or ucol_strcoll.
// Thread/context:             Owning ScriptContext thread; Dispose() is idempotent (nulls collator,
//                             clears boundCompare, calls InvalidateMagic()) for Recycler Finalize/
//                             Dispose and shutdown.
// Bounds / exhaustion:        Fixed-size state; stack buffers bounded by ULOC_FULLNAME_CAPACITY; ICU
//                             U_MEMORY_ALLOCATION_ERROR maps to JS OOM.
// Tests:                      test/Intl/Collator.js, test/Intl/IntlReturnedValueTests.js,
//                             test/Intl/IntlInternalsHiddenFromExceptionStackTest.js, and
//                             test/intl402/Collator/.

namespace Js
{
    namespace
    {
        static const char16* const gUsageValues[] = { _u("sort"), _u("search") };
        static const char16* const gLocaleMatcherValues[] = { _u("best fit"), _u("lookup") };
        static const char16* const gCaseFirstValues[] = { _u("upper"), _u("lower"), _u("false") };
        static const char16* const gSensitivityValues[] = { _u("base"), _u("accent"), _u("case"), _u("variant") };

        class IntlCollatorState : public IntlModern::IntlModernState
        {
        private:
            FieldNoBarrier(UCollator*) collator;
            Field(JavascriptString*) locale;
            Field(JavascriptString*) usage;
            Field(JavascriptString*) sensitivity;
            Field(JavascriptString*) collation;
            Field(JavascriptString*) caseFirst;
            Field(RuntimeFunction*) boundCompare;
            FieldNoBarrier(bool) ignorePunctuation;
            FieldNoBarrier(bool) numeric;

        public:
            IntlCollatorState(
                UCollator* collator,
                JavascriptString* locale,
                JavascriptString* usage,
                JavascriptString* sensitivity,
                JavascriptString* collation,
                JavascriptString* caseFirst,
                bool ignorePunctuation,
                bool numeric) :
                IntlModern::IntlModernState(IntlModern::IntlModernKind::Collator),
                collator(collator),
                locale(locale),
                usage(usage),
                sensitivity(sensitivity),
                collation(collation),
                caseFirst(caseFirst),
                boundCompare(nullptr),
                ignorePunctuation(ignorePunctuation),
                numeric(numeric)
            {
            }

            static IntlCollatorState* New(
                Recycler* recycler,
                UCollator* collator,
                JavascriptString* locale,
                JavascriptString* usage,
                JavascriptString* sensitivity,
                JavascriptString* collation,
                JavascriptString* caseFirst,
                bool ignorePunctuation,
                bool numeric)
            {
                return RecyclerNewWithBarrierFinalized(
                    recycler,
                    IntlCollatorState,
                    collator,
                    locale,
                    usage,
                    sensitivity,
                    collation,
                    caseFirst,
                    ignorePunctuation,
                    numeric);
            }

            UCollator* GetCollator() const { return collator; }
            JavascriptString* GetLocale() const { return locale; }
            JavascriptString* GetUsage() const { return usage; }
            JavascriptString* GetSensitivity() const { return sensitivity; }
            JavascriptString* GetCollation() const { return collation; }
            JavascriptString* GetCaseFirst() const { return caseFirst; }
            bool GetIgnorePunctuation() const { return ignorePunctuation; }
            bool GetNumeric() const { return numeric; }

            RuntimeFunction* GetBoundCompare() const { return boundCompare; }
            void SetBoundCompare(RuntimeFunction* fn) { boundCompare = fn; }

            virtual JavascriptString* GetLocaleTag() const override { return locale; }

            virtual void Dispose(bool /* isShutdown */) override
            {
                if (collator != nullptr)
                {
                    ucol_close(collator);
                    collator = nullptr;
                }
                boundCompare = nullptr;
                InvalidateMagic();
            }
        };

        void ThrowIcuFailure(ScriptContext* scriptContext, UErrorCode status)
        {
            if (status == U_MEMORY_ALLOCATION_ERROR)
            {
                JavascriptError::ThrowOutOfMemoryError(scriptContext);
            }
            IntlModern::ThrowRangeErrorMessage(scriptContext, _u("Intl.Collator: internal ICU failure"));
        }

        bool StringEqualsLiteral(JavascriptString* str, const char16* literal)
        {
            return str != nullptr && wcscmp(str->GetSz(), literal) == 0;
        }

        bool CopyAsciiLower(const char* src, size_t len, char* out, size_t outCap)
        {
            if (src == nullptr || len == 0 || len >= outCap)
            {
                return false;
            }
            for (size_t i = 0; i < len; ++i)
            {
                out[i] = IntlModern::ToAsciiLower(src[i]);
            }
            out[len] = '\0';
            return true;
        }

        void BaseTagToIcuLocaleId(const char* baseTag, size_t baseLen, char* out, size_t outCap, ScriptContext* scriptContext)
        {
            if (baseLen >= outCap)
            {
                IntlModern::ThrowRangeErrorMessage(scriptContext, _u("Intl.Collator: locale id too long"));
            }
            for (size_t i = 0; i < baseLen; ++i)
            {
                out[i] = (baseTag[i] == '-') ? '_' : baseTag[i];
            }
            out[baseLen] = '\0';
        }

        bool IsLocaleCollationSupported(const char* icuBase, const char* bcpCollation, ScriptContext* scriptContext)
        {
            if (bcpCollation == nullptr || bcpCollation[0] == '\0')
            {
                return false;
            }
            if (strcmp(bcpCollation, "default") == 0 ||
                strcmp(bcpCollation, "standard") == 0 ||
                strcmp(bcpCollation, "search") == 0)
            {
                return false;
            }

            UErrorCode status = U_ZERO_ERROR;
            PlatformAgnostic::ICUHelpers::ScopedUEnumeration values(
                ucol_getKeywordValuesForLocale("collation", icuBase, FALSE, &status));
            if (status == U_MEMORY_ALLOCATION_ERROR)
            {
                JavascriptError::ThrowOutOfMemoryError(scriptContext);
            }
            if (U_FAILURE(status) || values == nullptr)
            {
                return false;
            }

            int32_t elemLen = 0;
            const char* elem = nullptr;
            while ((elem = uenum_next(values, &elemLen, &status)) != nullptr)
            {
                if (status == U_MEMORY_ALLOCATION_ERROR)
                {
                    JavascriptError::ThrowOutOfMemoryError(scriptContext);
                }
                if (U_FAILURE(status))
                {
                    break;
                }
                if (strcmp(elem, "standard") == 0 || strcmp(elem, "search") == 0)
                {
                    continue;
                }
                const char* unicodeType = uloc_toUnicodeLocaleType("collation", elem);
                if (unicodeType == nullptr)
                {
                    unicodeType = elem;
                }
                if (strcmp(unicodeType, bcpCollation) == 0)
                {
                    return true;
                }
            }
            return false;
        }

        void SetIcuKeyword(const char* key, const char* value, char* icuLocale, size_t cap, ScriptContext* scriptContext)
        {
            UErrorCode status = U_ZERO_ERROR;
            uloc_setKeywordValue(key, value, icuLocale, static_cast<int32_t>(cap), &status);
            if (ICU_FAILURE(status))
            {
                ThrowIcuFailure(scriptContext, status);
            }
        }

        UCollator* ResolveAndOpenCollator(
            Var localesArg,
            Var optionsArg,
            ScriptContext* scriptContext,
            JavascriptString** outLocale,
            JavascriptString** outUsage,
            JavascriptString** outSensitivity,
            JavascriptString** outCollation,
            JavascriptString** outCaseFirst,
            bool* outIgnorePunctuation,
            bool* outNumeric)
        {
            Assert(scriptContext != nullptr);
            JavascriptArray* requestedLocales = IntlModern::CanonicalizeLocaleList(localesArg, scriptContext);
            RecyclableObject* options = IntlModern::CoerceOptionsToObject(optionsArg, scriptContext);

            // ECMA-402 InitializeCollator option reading order:
            // usage, localeMatcher, collation, numeric, caseFirst, sensitivity, ignorePunctuation.
            JavascriptString* usageStr = IntlModern::GetStringOption(
                options, PropertyIds::usage, _u("usage"), gUsageValues, _countof(gUsageValues), _u("sort"), scriptContext);
            (void)IntlModern::GetStringOption(
                options, PropertyIds::localeMatcher, _u("localeMatcher"), gLocaleMatcherValues, _countof(gLocaleMatcherValues), _u("best fit"), scriptContext);

            JavascriptString* collationOptStr = nullptr;
            char optCollation[32] = { 0 };
            bool hasOptCollation = false;
            if (options != nullptr)
            {
                PropertyId collationPid = scriptContext->GetOrAddPropertyIdTracked(_u("collation"), 9);
                collationOptStr = IntlModern::GetStringOption(
                    options, collationPid, _u("collation"), nullptr, 0, nullptr, scriptContext);
                if (collationOptStr != nullptr)
                {
                    IntlModern::ScopedAsciiString colAscii;
                    if (!colAscii.Init(collationOptStr))
                    {
                        if (colAscii.IsOom())
                        {
                            JavascriptError::ThrowOutOfMemoryError(scriptContext);
                        }
                        IntlModern::ThrowRangeErrorMessage(scriptContext, _u("Intl.Collator: invalid collation option"));
                    }
                    if (!IntlModern::IsUnicodeTypeNonterminal(colAscii.Data(), colAscii.Length()))
                    {
                        IntlModern::ThrowRangeErrorMessage(scriptContext, _u("Intl.Collator: invalid collation option"));
                    }
                    if (!CopyAsciiLower(colAscii.Data(), colAscii.Length(), optCollation, sizeof(optCollation)))
                    {
                        IntlModern::ThrowRangeErrorMessage(scriptContext, _u("Intl.Collator: collation option too long"));
                    }
                    hasOptCollation = true;
                }
            }

            int optNumeric = IntlModern::GetBoolOption(options, PropertyIds::numeric, -1, scriptContext);

            PropertyId caseFirstPid = scriptContext->GetOrAddPropertyIdTracked(_u("caseFirst"), 9);
            JavascriptString* optCaseFirstStr = IntlModern::GetStringOption(
                options, caseFirstPid, _u("caseFirst"), gCaseFirstValues, _countof(gCaseFirstValues), nullptr, scriptContext);

            JavascriptString* optSensitivityStr = IntlModern::GetStringOption(
                options, PropertyIds::sensitivity, _u("sensitivity"), gSensitivityValues, _countof(gSensitivityValues), nullptr, scriptContext);

            PropertyId ignorePunctPid = scriptContext->GetOrAddPropertyIdTracked(_u("ignorePunctuation"), 17);
            int optIgnorePunct = IntlModern::GetBoolOption(options, ignorePunctPid, -1, scriptContext);

            // Resolve best available locale against ucol_getAvailable().
            char matchedBase[ULOC_FULLNAME_CAPACITY] = { 0 };
            size_t matchedLen = 0;
            char tagCo[32] = { 0 };
            char tagKf[32] = { 0 };
            char tagKn[32] = { 0 };
            bool hasTagCo = false;
            bool hasTagKf = false;
            bool hasTagKn = false;

            uint32 reqLen = (requestedLocales != nullptr) ? requestedLocales->GetLength() : 0;
            for (uint32 i = 0; i < reqLen; ++i)
            {
                Var itemVar = requestedLocales->DirectGetItem(i);
                if (!VarIs<JavascriptString>(itemVar))
                {
                    continue;
                }
                IntlModern::ScopedAsciiString ascii;
                if (!ascii.Init(VarTo<JavascriptString>(itemVar)))
                {
                    if (ascii.IsOom())
                    {
                        JavascriptError::ThrowOutOfMemoryError(scriptContext);
                    }
                    continue;
                }

                size_t baseLen = 0;
                if (!IntlModern::StripUnicodeAndPrivateExtensionsTag(ascii.Data(), ascii.Length(), &baseLen))
                {
                    continue;
                }

                if (baseLen < sizeof(matchedBase) &&
                    IntlModern::BestAvailableLocaleTag(
                        IntlModern::IntlModernKind::Collator,
                        ascii.Data(),
                        baseLen,
                        matchedBase,
                        sizeof(matchedBase),
                        &matchedLen,
                        scriptContext))
                {
                    IntlModern::ExtractUnicodeExtensionKeyword(
                        ascii.Data(), ascii.Length(), "co", tagCo, sizeof(tagCo), &hasTagCo);
                    IntlModern::ExtractUnicodeExtensionKeyword(
                        ascii.Data(), ascii.Length(), "kf", tagKf, sizeof(tagKf), &hasTagKf);
                    IntlModern::ExtractUnicodeExtensionKeyword(
                        ascii.Data(), ascii.Length(), "kn", tagKn, sizeof(tagKn), &hasTagKn);
                    break;
                }
            }

            if (matchedLen == 0)
            {
                JavascriptString* defLocale = IntlModern::GetDefaultLocale(scriptContext);
                IntlModern::ScopedAsciiString defAscii;
                if (defAscii.Init(defLocale))
                {
                    size_t defBaseLen = 0;
                    if (IntlModern::StripUnicodeAndPrivateExtensionsTag(defAscii.Data(), defAscii.Length(), &defBaseLen) &&
                        defBaseLen > 0 &&
                        defBaseLen < sizeof(matchedBase))
                    {
                        js_memcpy_s(matchedBase, sizeof(matchedBase), defAscii.Data(), defBaseLen);
                        matchedBase[defBaseLen] = '\0';
                        matchedLen = defBaseLen;
                    }
                }
                if (matchedLen == 0)
                {
                    js_memcpy_s(matchedBase, sizeof(matchedBase), "en", 3);
                    matchedLen = 2;
                }
            }

            char icuBase[ULOC_FULLNAME_CAPACITY] = { 0 };
            BaseTagToIcuLocaleId(matchedBase, matchedLen, icuBase, sizeof(icuBase), scriptContext);

            const bool isSearch = StringEqualsLiteral(usageStr, _u("search"));

            // Resolve collation ("co"): search usage always uses "default" (with ICU collation=search).
            char resolvedCo[32] = "default";
            bool emitCoExt = false;
            if (!isSearch)
            {
                bool optCoSupported = hasOptCollation && IsLocaleCollationSupported(icuBase, optCollation, scriptContext);
                bool tagCoSupported = hasTagCo && IsLocaleCollationSupported(icuBase, tagCo, scriptContext);

                if (optCoSupported)
                {
                    js_memcpy_s(resolvedCo, sizeof(resolvedCo), optCollation, strlen(optCollation) + 1);
                    emitCoExt = (tagCoSupported && strcmp(optCollation, tagCo) == 0);
                }
                else if (tagCoSupported)
                {
                    js_memcpy_s(resolvedCo, sizeof(resolvedCo), tagCo, strlen(tagCo) + 1);
                    emitCoExt = true;
                }
            }

            // Build ICU locale id and open UCollator for the base locale (+ collation).
            char icuLocale[ULOC_FULLNAME_CAPACITY * 2] = { 0 };
            js_memcpy_s(icuLocale, sizeof(icuLocale), icuBase, strlen(icuBase) + 1);
            if (isSearch)
            {
                SetIcuKeyword("collation", "search", icuLocale, sizeof(icuLocale), scriptContext);
            }
            else if (strcmp(resolvedCo, "default") != 0)
            {
                const char* legacyCo = uloc_toLegacyType("collation", resolvedCo);
                SetIcuKeyword("collation", legacyCo != nullptr ? legacyCo : resolvedCo, icuLocale, sizeof(icuLocale), scriptContext);
            }

            UErrorCode status = U_ZERO_ERROR;
            UCollator* coll = ucol_open(icuLocale, &status);
            if (ICU_FAILURE(status) || coll == nullptr)
            {
                if (coll != nullptr)
                {
                    ucol_close(coll);
                }
                ThrowIcuFailure(scriptContext, status);
            }

            // Ensure coll is always closed if option formatting / OOM throws before ownership transfer.
            try
            {
                // Query locale defaults before applying overrides.
                UErrorCode attrErr = U_ZERO_ERROR;
                UColAttributeValue defKfVal = ucol_getAttribute(coll, UCOL_CASE_FIRST, &attrErr);
                const char* defaultKf = "false";
                if (U_SUCCESS(attrErr))
                {
                    if (defKfVal == UCOL_UPPER_FIRST)
                    {
                        defaultKf = "upper";
                    }
                    else if (defKfVal == UCOL_LOWER_FIRST)
                    {
                        defaultKf = "lower";
                    }
                }

                attrErr = U_ZERO_ERROR;
                UColAttributeValue defKnVal = ucol_getAttribute(coll, UCOL_NUMERIC_COLLATION, &attrErr);
                const bool defaultNumeric = (U_SUCCESS(attrErr) && defKnVal == UCOL_ON);

                attrErr = U_ZERO_ERROR;
                UColAttributeValue defAltVal = ucol_getAttribute(coll, UCOL_ALTERNATE_HANDLING, &attrErr);
                const bool defaultIgnorePunct = (U_SUCCESS(attrErr) && defAltVal == UCOL_SHIFTED);

                // Resolve caseFirst ("kf"): options override -u-kf-; preserve -u-kf- in locale only when equal.
                char optKfBuf[16] = { 0 };
                bool hasOptKf = false;
                if (optCaseFirstStr != nullptr)
                {
                    if (StringEqualsLiteral(optCaseFirstStr, _u("upper")))
                    {
                        js_memcpy_s(optKfBuf, sizeof(optKfBuf), "upper", 6);
                        hasOptKf = true;
                    }
                    else if (StringEqualsLiteral(optCaseFirstStr, _u("lower")))
                    {
                        js_memcpy_s(optKfBuf, sizeof(optKfBuf), "lower", 6);
                        hasOptKf = true;
                    }
                    else
                    {
                        js_memcpy_s(optKfBuf, sizeof(optKfBuf), "false", 6);
                        hasOptKf = true;
                    }
                }
                const bool tagKfValid = hasTagKf &&
                    (strcmp(tagKf, "upper") == 0 || strcmp(tagKf, "lower") == 0 || strcmp(tagKf, "false") == 0);
                char resolvedKf[16] = { 0 };
                bool emitKfExt = false;
                if (hasOptKf)
                {
                    js_memcpy_s(resolvedKf, sizeof(resolvedKf), optKfBuf, strlen(optKfBuf) + 1);
                    emitKfExt = (tagKfValid && strcmp(optKfBuf, tagKf) == 0);
                }
                else if (tagKfValid)
                {
                    js_memcpy_s(resolvedKf, sizeof(resolvedKf), tagKf, strlen(tagKf) + 1);
                    emitKfExt = true;
                }
                else
                {
                    js_memcpy_s(resolvedKf, sizeof(resolvedKf), defaultKf, strlen(defaultKf) + 1);
                    emitKfExt = false;
                }

                // Resolve numeric ("kn"): options override -u-kn-; preserve -u-kn- in locale only when equal.
                bool tagKnValid = false;
                bool tagKnBool = false;
                if (hasTagKn)
                {
                    if (strcmp(tagKn, "true") == 0 || tagKn[0] == '\0')
                    {
                        tagKnValid = true;
                        tagKnBool = true;
                    }
                    else if (strcmp(tagKn, "false") == 0)
                    {
                        tagKnValid = true;
                        tagKnBool = false;
                    }
                }
                bool resolvedNumeric = defaultNumeric;
                bool emitKnExt = false;
                if (optNumeric != -1)
                {
                    resolvedNumeric = (optNumeric == 1);
                    emitKnExt = (tagKnValid && resolvedNumeric == tagKnBool);
                }
                else if (tagKnValid)
                {
                    resolvedNumeric = tagKnBool;
                    emitKnExt = true;
                }

                const bool resolvedIgnorePunct = (optIgnorePunct != -1) ? (optIgnorePunct == 1) : defaultIgnorePunct;
                JavascriptString* resolvedSensitivity = optSensitivityStr != nullptr
                    ? optSensitivityStr
                    : IntlModern::CreateAsciiString("variant", 7, scriptContext);

                // Configure UCollator attributes according to resolved options.
                status = U_ZERO_ERROR;
                ucol_setAttribute(coll, UCOL_NORMALIZATION_MODE, UCOL_ON, &status);

                if (StringEqualsLiteral(resolvedSensitivity, _u("base")))
                {
                    ucol_setStrength(coll, UCOL_PRIMARY);
                    ucol_setAttribute(coll, UCOL_CASE_LEVEL, UCOL_OFF, &status);
                }
                else if (StringEqualsLiteral(resolvedSensitivity, _u("accent")))
                {
                    ucol_setStrength(coll, UCOL_SECONDARY);
                    ucol_setAttribute(coll, UCOL_CASE_LEVEL, UCOL_OFF, &status);
                }
                else if (StringEqualsLiteral(resolvedSensitivity, _u("case")))
                {
                    ucol_setStrength(coll, UCOL_PRIMARY);
                    ucol_setAttribute(coll, UCOL_CASE_LEVEL, UCOL_ON, &status);
                }
                else
                {
                    ucol_setStrength(coll, UCOL_TERTIARY);
                    ucol_setAttribute(coll, UCOL_CASE_LEVEL, UCOL_OFF, &status);
                }

                ucol_setAttribute(
                    coll,
                    UCOL_ALTERNATE_HANDLING,
                    resolvedIgnorePunct ? UCOL_SHIFTED : UCOL_NON_IGNORABLE,
                    &status);

                ucol_setAttribute(
                    coll,
                    UCOL_NUMERIC_COLLATION,
                    resolvedNumeric ? UCOL_ON : UCOL_OFF,
                    &status);

                UColAttributeValue targetKf = UCOL_OFF;
                if (strcmp(resolvedKf, "upper") == 0)
                {
                    targetKf = UCOL_UPPER_FIRST;
                }
                else if (strcmp(resolvedKf, "lower") == 0)
                {
                    targetKf = UCOL_LOWER_FIRST;
                }
                ucol_setAttribute(coll, UCOL_CASE_FIRST, targetKf, &status);

                if (ICU_FAILURE(status))
                {
                    ThrowIcuFailure(scriptContext, status);
                }

                // Assemble canonical resolved locale tag in alphabetical key order: co, kf, kn.
                char finalTag[ULOC_FULLNAME_CAPACITY + 96] = { 0 };
                js_memcpy_s(finalTag, sizeof(finalTag), matchedBase, matchedLen + 1);
                if (emitCoExt || emitKfExt || emitKnExt)
                {
                    size_t pos = matchedLen;
                    auto appendPiece = [&](const char* piece)
                    {
                        size_t plen = strlen(piece);
                        if (pos + plen >= sizeof(finalTag))
                        {
                            IntlModern::ThrowRangeErrorMessage(scriptContext, _u("Intl.Collator: resolved locale too long"));
                        }
                        js_memcpy_s(finalTag + pos, sizeof(finalTag) - pos, piece, plen + 1);
                        pos += plen;
                    };
                    appendPiece("-u");
                    if (emitCoExt)
                    {
                        appendPiece("-co-");
                        appendPiece(resolvedCo);
                    }
                    if (emitKfExt)
                    {
                        appendPiece("-kf-");
                        appendPiece(resolvedKf);
                    }
                    if (emitKnExt)
                    {
                        appendPiece(resolvedNumeric ? "-kn" : "-kn-false");
                    }
                }

                if (outLocale != nullptr)
                {
                    *outLocale = IntlModern::CreateAsciiString(finalTag, scriptContext);
                }
                if (outUsage != nullptr)
                {
                    *outUsage = usageStr;
                }
                if (outSensitivity != nullptr)
                {
                    *outSensitivity = resolvedSensitivity;
                }
                if (outCollation != nullptr)
                {
                    *outCollation = IntlModern::CreateAsciiString(resolvedCo, scriptContext);
                }
                if (outCaseFirst != nullptr)
                {
                    *outCaseFirst = IntlModern::CreateAsciiString(resolvedKf, scriptContext);
                }
                if (outIgnorePunctuation != nullptr)
                {
                    *outIgnorePunctuation = resolvedIgnorePunct;
                }
                if (outNumeric != nullptr)
                {
                    *outNumeric = resolvedNumeric;
                }
                return coll;
            }
            catch (...)
            {
                ucol_close(coll);
                throw;
            }
        }

        int CompareNormalizedStrings(UCollator* coll, JavascriptString* left, JavascriptString* right, ScriptContext* scriptContext)
        {
            Assert(coll != nullptr && left != nullptr && right != nullptr && scriptContext != nullptr);

            const char16* leftRaw = left->GetSz();
            charcount_t leftLen = left->GetLength();
            const char16* rightRaw = right->GetSz();
            charcount_t rightLen = right->GetLength();

            // Pure-ASCII strings (< 0x80) are unconditionally in Unicode Normalization Form C,
            // so skip TempArenaAllocator setup and ICU NFC normalization checks on the hot path.
            bool bothAscii = true;
            for (charcount_t i = 0; i < leftLen; ++i)
            {
                if (leftRaw[i] >= 0x80)
                {
                    bothAscii = false;
                    break;
                }
            }
            if (bothAscii)
            {
                for (charcount_t i = 0; i < rightLen; ++i)
                {
                    if (rightRaw[i] >= 0x80)
                    {
                        bothAscii = false;
                        break;
                    }
                }
            }
            if (bothAscii)
            {
                static_assert(UCOL_LESS == -1 && UCOL_EQUAL == 0 && UCOL_GREATER == 1,
                    "ucol_strcoll return values must match ECMA-402 CompareStrings");
                UCollationResult res = ucol_strcoll(
                    coll,
                    reinterpret_cast<const UChar*>(leftRaw),
                    static_cast<int32_t>(leftLen),
                    reinterpret_cast<const UChar*>(rightRaw),
                    static_cast<int32_t>(rightLen));
                return static_cast<int>(res);
            }

            // Keep both source JavascriptStrings anchored on the stack across temp normalization.
            BEGIN_TEMP_ALLOCATOR(tempAllocator, scriptContext, _u("IntlCollator_Compare"));

            const char16* leftNormalized = nullptr;
            charcount_t leftNormalizedLength = 0;
            if (UnicodeText::IsNormalizedString(UnicodeText::NormalizationForm::C, leftRaw, leftLen))
            {
                leftNormalized = leftRaw;
                leftNormalizedLength = leftLen;
            }
            else
            {
                leftNormalized = left->GetNormalizedString(UnicodeText::NormalizationForm::C, tempAllocator, leftNormalizedLength);
            }

            const char16* rightNormalized = nullptr;
            charcount_t rightNormalizedLength = 0;
            if (UnicodeText::IsNormalizedString(UnicodeText::NormalizationForm::C, rightRaw, rightLen))
            {
                rightNormalized = rightRaw;
                rightNormalizedLength = rightLen;
            }
            else
            {
                rightNormalized = right->GetNormalizedString(UnicodeText::NormalizationForm::C, tempAllocator, rightNormalizedLength);
            }

            static_assert(UCOL_LESS == -1 && UCOL_EQUAL == 0 && UCOL_GREATER == 1,
                "ucol_strcoll return values must match ECMA-402 CompareStrings");
            UCollationResult res = ucol_strcoll(
                coll,
                reinterpret_cast<const UChar*>(leftNormalized),
                static_cast<int32_t>(leftNormalizedLength),
                reinterpret_cast<const UChar*>(rightNormalized),
                static_cast<int32_t>(rightNormalizedLength));

            END_TEMP_ALLOCATOR(tempAllocator, scriptContext);
            return static_cast<int>(res);
        }

        UCollator* GetLiveCollator(IntlCollatorState* state, ScriptContext* scriptContext)
        {
            UCollator* coll = (state != nullptr && state->IsValidState()) ? state->GetCollator() : nullptr;
            if (coll == nullptr)
            {
                IntlModern::ThrowInvalidReceiverTypeError(scriptContext, _u("Intl.Collator"));
            }
            return coll;
        }
    } // namespace

    void IntlCollator::Initialize(JavascriptLibrary* library, DynamicObject* intlObject)
    {
        Assert(library != nullptr && intlObject != nullptr);
        if (JavascriptOperators::HasProperty(intlObject, PropertyIds::Collator))
        {
            intlObject->DeleteProperty(PropertyIds::Collator, PropertyOperation_None);
        }

        RuntimeFunction* ctor = nullptr;
        DynamicObject* proto = IntlModern::RegisterIntlClass(
            library,
            intlObject,
            _u("Collator"),
            &EntryInfo::NewInstance,
            0,
            _u("Intl.Collator"),
            nullptr,
            &ctor);

        library->SetIntlCollatorPrototype(proto);

        IntlModern::AddIntlMethod(library, ctor, _u("supportedLocalesOf"), &EntryInfo::SupportedLocalesOf, 1);
        IntlModern::AddIntlGetter(library, proto, _u("compare"), &EntryInfo::GetCompare);
        IntlModern::AddIntlMethod(library, proto, _u("resolvedOptions"), &EntryInfo::ResolvedOptions, 0);
    }

    Var IntlCollator::CompareStrings(
        JavascriptString* left,
        JavascriptString* right,
        Var locales,
        Var options,
        ScriptContext* scriptContext)
    {
        Assert(left != nullptr && right != nullptr && scriptContext != nullptr);
        PlatformAgnostic::ICUHelpers::ScopedUCollator coll(
            ResolveAndOpenCollator(locales, options, scriptContext, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr));
        int cmp = CompareNormalizedStrings(coll, left, right, scriptContext);
        return JavascriptNumber::ToVar(cmp, scriptContext);
    }

    Var IntlCollator::EntryNewInstance(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Intl.Collator"));

        Var newTarget = ((callInfo.Flags & CallFlags_New) && args.HasNewTarget())
            ? args.GetNewTarget()
            : function;
        if (newTarget == nullptr || JavascriptOperators::IsUndefined(newTarget))
        {
            newTarget = function;
        }

        Var undefined = scriptContext->GetLibrary()->GetUndefined();
        Var locales = args.Info.Count > 1 ? args[1] : undefined;
        Var optionsArg = args.Info.Count > 2 ? args[2] : undefined;

        // 1. OrdinaryCreateFromConstructor (may run user code via newTarget.prototype).
        DynamicObject* collatorObj = IntlModern::OrdinaryCreateFromConstructor(
            newTarget, scriptContext, &JavascriptLibrary::GetIntlCollatorPrototype);

        // 2. Canonicalize locales, read options in spec order, and open ICU UCollator.
        JavascriptString* resolvedLocale = nullptr;
        JavascriptString* usage = nullptr;
        JavascriptString* sensitivity = nullptr;
        JavascriptString* collation = nullptr;
        JavascriptString* caseFirst = nullptr;
        bool ignorePunctuation = false;
        bool numeric = false;

        UCollator* coll = ResolveAndOpenCollator(
            locales,
            optionsArg,
            scriptContext,
            &resolvedLocale,
            &usage,
            &sensitivity,
            &collation,
            &caseFirst,
            &ignorePunctuation,
            &numeric);

        // Ownership of `coll` transfers to IntlCollatorState here. If Recycler allocation throws
        // OOM, close `coll` explicitly.
        IntlCollatorState* state = nullptr;
        try
        {
            state = IntlCollatorState::New(
                scriptContext->GetRecycler(),
                coll,
                resolvedLocale,
                usage,
                sensitivity,
                collation,
                caseFirst,
                ignorePunctuation,
                numeric);
        }
        catch (...)
        {
            ucol_close(coll);
            throw;
        }

        if (!IntlModern::SetState(collatorObj, state))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_DefineProperty_NotExtensible, _u("Intl.Collator"));
        }
        return collatorObj;
    }

    Var IntlCollator::EntrySupportedLocalesOf(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Intl.Collator.supportedLocalesOf"));
        Assert(!(callInfo.Flags & CallFlags_New));

        Var undefined = scriptContext->GetLibrary()->GetUndefined();
        Var locales = args.Info.Count > 1 ? args[1] : undefined;
        Var options = args.Info.Count > 2 ? args[2] : undefined;
        return IntlModern::SupportedLocales(IntlModern::IntlModernKind::Collator, locales, options, scriptContext);
    }

    Var IntlCollator::EntryGetCompare(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get compare"));
        Assert(!(callInfo.Flags & CallFlags_New));

        Var receiver = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
        IntlCollatorState* state = IntlModern::RequireState<IntlCollatorState>(
            receiver, IntlModern::IntlModernKind::Collator, scriptContext, _u("Intl.Collator.prototype.compare"));

        RuntimeFunction* bound = state->GetBoundCompare();
        if (bound == nullptr)
        {
            bound = IntlModern::CreateBoundIntlFunction(
                scriptContext->GetLibrary(),
                &EntryInfo::BoundCompare,
                2,
                state);
            state->SetBoundCompare(bound);
        }
        return CrossSite::MarshalVar(scriptContext, bound);
    }

    Var IntlCollator::EntryBoundCompare(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Intl.Collator.prototype.compare"));
        Assert(!(callInfo.Flags & CallFlags_New));

        IntlCollatorState* state = IntlModern::TryGetBoundTarget<IntlCollatorState>(function, IntlModern::IntlModernKind::Collator);
        if (state == nullptr)
        {
            IntlModern::ThrowInvalidReceiverTypeError(scriptContext, _u("Intl.Collator.prototype.compare"));
        }

        JavascriptLibrary* library = scriptContext->GetLibrary();
        JavascriptString* left = args.Info.Count > 1
            ? JavascriptConversion::ToString(args[1], scriptContext)
            : library->GetUndefinedDisplayString();
        JavascriptString* right = args.Info.Count > 2
            ? JavascriptConversion::ToString(args[2], scriptContext)
            : library->GetUndefinedDisplayString();

        // Reacquire live UCollator after both ToString coercions (user code may run).
        UCollator* coll = GetLiveCollator(state, scriptContext);
        int cmp = CompareNormalizedStrings(coll, left, right, scriptContext);
        return JavascriptNumber::ToVar(cmp, scriptContext);
    }

    Var IntlCollator::EntryResolvedOptions(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Intl.Collator.prototype.resolvedOptions"));
        Assert(!(callInfo.Flags & CallFlags_New));

        Var receiver = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
        IntlCollatorState* state = IntlModern::RequireState<IntlCollatorState>(
            receiver, IntlModern::IntlModernKind::Collator, scriptContext, _u("Intl.Collator.prototype.resolvedOptions"));

        JavascriptLibrary* library = scriptContext->GetLibrary();
        DynamicObject* result = IntlModern::CreatePlainDataObject(scriptContext);
        IntlModern::SetDataProperty(result, PropertyIds::locale, state->GetLocale());
        IntlModern::SetDataProperty(result, PropertyIds::usage, state->GetUsage());
        IntlModern::SetDataProperty(result, PropertyIds::sensitivity, state->GetSensitivity());
        IntlModern::SetDataProperty(
            result,
            _u("ignorePunctuation"),
            state->GetIgnorePunctuation() ? library->GetTrue() : library->GetFalse(),
            scriptContext);
        IntlModern::SetDataProperty(result, _u("collation"), state->GetCollation(), scriptContext);
        IntlModern::SetDataProperty(
            result,
            PropertyIds::numeric,
            state->GetNumeric() ? library->GetTrue() : library->GetFalse());
        IntlModern::SetDataProperty(result, _u("caseFirst"), state->GetCaseFirst(), scriptContext);
        return result;
    }
} // namespace Js

#endif // INTL_ICU
