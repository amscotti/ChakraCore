//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#include "RuntimeLibraryPch.h"
#include "Library/IntlModernShared.h"
#include "Library/IntlPluralRules.h"

#ifdef INTL_ICU

// Ownership record (doc/memory-management.md section 3):
//
// Resource / creation call:   UPluralRules* from uplrules_openForType, UNumberFormatter* from
//                             unumf_openForSkeletonAndLocale, and UNumberRangeFormatter* from
//                             unumrf_openForSkeletonWithCollapseAndIdentityFallback (in
//                             EntryNewInstance -> ResolveAndOpenPluralRules); UEnumeration*
//                             transiently via ScopedUEnumeration from uplrules_getKeywords;
//                             UFormattedNumber* / UFormattedNumberRange* transiently via
//                             ScopedUFormattedNumber / ScopedUFormattedNumberRange in select /
//                             selectRange.
// Domain / allocator:         ICU library heap for UPluralRules*, UNumberFormatter*,
//                             UNumberRangeFormatter*, UEnumeration*, UFormattedNumber*, and
//                             UFormattedNumberRange*; Recycler heap (RecyclerNewWithBarrierFinalized)
//                             for IntlPluralRulesState reachable via InternalPropertyIds::HiddenObject.
// Physical base / release:    Owned ICU formatters closed via uplrules_close, unumf_close, and
//                             unumrf_close in IntlPluralRulesState::Dispose() or via RAII
//                             ScopedUPluralRules / ScopedUNumberFormatter /
//                             ScopedUNumberRangeFormatter on failure paths before transfer. Retained
//                             JS string pointers (locale, type, notation, compactDisplay) reside
//                             in Field() write-barrier slots; digitOptions, pluralCategoryMask, and
//                             raw ICU handles use FieldNoBarrier().
// Logical / borrowed views:   No ICU-owned pointer or Recycler buffer survives across user JS
//                             execution or GC allocation. EntrySelect and EntrySelectRange finish all
//                             ToNumber argument coercions before reacquiring live ICU handles.
// Owner / transfer point:     IntlPluralRulesState is the sole owner of its UPluralRules*,
//                             UNumberFormatter*, and UNumberRangeFormatter* once constructed. Scoped
//                             ICU wrappers hold them across opening/keyword enumeration and only
//                             transfer ownership into IntlPluralRulesState::New inside a guarded
//                             allocation block. If IntlModern::SetState fails, the unpublished state
//                             is collected/finalized by the Recycler.
// Borrow invalidation:        All user-visible coercions (newTarget.prototype, CanonicalizeLocaleList,
//                             CoerceOptionsToObject, option reads, SetNumberFormatDigitOptions, and
//                             select / selectRange ToNumber coercions) complete before acquiring ICU
//                             formatters or invoking uplrules_* / unumf_* / unumrf_*.
// Thread/context:             Owning ScriptContext thread; Dispose() is idempotent (closes all 3 ICU
//                             handles, clears Field() pointers, calls InvalidateMagic()) for Recycler
//                             Finalize/Dispose and shutdown.
// Bounds / exhaustion:        Fixed-size state; skeleton stack buffer is 512 UChars (sufficient for
//                             maximum 100 fraction digits + 21 integer digits + notation/rounding
//                             tokens); keyword buffer is 32 UChars; ICU U_MEMORY_ALLOCATION_ERROR
//                             maps to JS OOM.
// Tests:                      test/Intl/PluralRules.js, test/Intl/common.js,
//                             test/Intl/IntlLongBcp47Locale.js, test/Intl/IntlHardeningRegression.js,
//                             and test/intl402/PluralRules/.

namespace Js
{
    namespace
    {
        static const char16* const gLocaleMatcherValues[] = { _u("best fit"), _u("lookup") };
        static const char16* const gTypeValues[] = { _u("cardinal"), _u("ordinal") };
        static const char16* const gNotationValues[] = {
            _u("standard"), _u("scientific"), _u("engineering"), _u("compact")
        };
        static const char16* const gCompactDisplayValues[] = { _u("short"), _u("long") };

        static const char* const gPluralCategoryAscii[6] = {
            "zero", "one", "two", "few", "many", "other"
        };
        static const char16* const gPluralCategoryWide[6] = {
            _u("zero"), _u("one"), _u("two"), _u("few"), _u("many"), _u("other")
        };

        class IntlPluralRulesState : public IntlModern::IntlModernState
        {
        private:
            FieldNoBarrier(UPluralRules*) pluralRules;
            FieldNoBarrier(UNumberFormatter*) numberFormatter;
            FieldNoBarrier(UNumberRangeFormatter*) rangeFormatter;
            Field(JavascriptString*) locale;
            Field(JavascriptString*) type;
            Field(JavascriptString*) notation;
            Field(JavascriptString*) compactDisplay;
            FieldNoBarrier(IntlModern::NumberDigitOptions) digitOptions;
            FieldNoBarrier(uint8) pluralCategoryMask;

        public:
            IntlPluralRulesState(
                UPluralRules* pluralRules,
                UNumberFormatter* numberFormatter,
                UNumberRangeFormatter* rangeFormatter,
                JavascriptString* locale,
                JavascriptString* type,
                JavascriptString* notation,
                JavascriptString* compactDisplay,
                const IntlModern::NumberDigitOptions& digitOptions,
                uint8 pluralCategoryMask) :
                IntlModern::IntlModernState(IntlModern::IntlModernKind::PluralRules),
                pluralRules(pluralRules),
                numberFormatter(numberFormatter),
                rangeFormatter(rangeFormatter),
                locale(locale),
                type(type),
                notation(notation),
                compactDisplay(compactDisplay),
                digitOptions(digitOptions),
                pluralCategoryMask(pluralCategoryMask)
            {
            }

            static IntlPluralRulesState* New(
                Recycler* recycler,
                UPluralRules* pluralRules,
                UNumberFormatter* numberFormatter,
                UNumberRangeFormatter* rangeFormatter,
                JavascriptString* locale,
                JavascriptString* type,
                JavascriptString* notation,
                JavascriptString* compactDisplay,
                const IntlModern::NumberDigitOptions& digitOptions,
                uint8 pluralCategoryMask)
            {
                return RecyclerNewWithBarrierFinalized(
                    recycler,
                    IntlPluralRulesState,
                    pluralRules,
                    numberFormatter,
                    rangeFormatter,
                    locale,
                    type,
                    notation,
                    compactDisplay,
                    digitOptions,
                    pluralCategoryMask);
            }

            UPluralRules* GetPluralRules() const { return pluralRules; }
            UNumberFormatter* GetNumberFormatter() const { return numberFormatter; }
            UNumberRangeFormatter* GetRangeFormatter() const { return rangeFormatter; }
            JavascriptString* GetLocale() const { return locale; }
            JavascriptString* GetType() const { return type; }
            JavascriptString* GetNotation() const { return notation; }
            JavascriptString* GetCompactDisplay() const { return compactDisplay; }
            const IntlModern::NumberDigitOptions& GetDigitOptions() const { return digitOptions; }
            uint8 GetPluralCategoryMask() const { return pluralCategoryMask; }

            virtual void Dispose(bool /* isShutdown */) override
            {
                if (pluralRules != nullptr)
                {
                    uplrules_close(pluralRules);
                    pluralRules = nullptr;
                }
                if (numberFormatter != nullptr)
                {
                    unumf_close(numberFormatter);
                    numberFormatter = nullptr;
                }
                if (rangeFormatter != nullptr)
                {
                    unumrf_close(rangeFormatter);
                    rangeFormatter = nullptr;
                }
                locale = nullptr;
                type = nullptr;
                notation = nullptr;
                compactDisplay = nullptr;
                pluralCategoryMask = 0;
                InvalidateMagic();
            }
        };

        void __declspec(noreturn) ThrowIcuFailure(ScriptContext* scriptContext, UErrorCode status)
        {
            if (status == U_MEMORY_ALLOCATION_ERROR)
            {
                JavascriptError::ThrowOutOfMemoryError(scriptContext);
            }
            IntlModern::ThrowRangeErrorMessage(scriptContext, _u("Intl.PluralRules: internal ICU failure"));
        }

        bool StringEqualsLiteral(JavascriptString* str, const char16* lit)
        {
            if (str == nullptr || lit == nullptr)
            {
                return false;
            }
            size_t len = wcslen(lit);
            return str->GetLength() == len && wmemcmp(str->GetSz(), lit, len) == 0;
        }

        void BaseTagToIcuLocaleId(
            const char* baseTag,
            size_t baseLen,
            char* outIcu,
            size_t outCap,
            ScriptContext* scriptContext)
        {
            Assert(baseTag != nullptr && outIcu != nullptr && outCap > 0);
            if (baseLen >= outCap)
            {
                IntlModern::ThrowRangeErrorMessage(scriptContext, _u("Intl.PluralRules: resolved locale too long"));
            }
            for (size_t i = 0; i < baseLen; ++i)
            {
                outIcu[i] = (baseTag[i] == '-') ? '_' : baseTag[i];
            }
            outIcu[baseLen] = '\0';
        }

        bool AppendUCharAscii(UChar* buf, size_t cap, size_t* inOutLen, const char* ascii)
        {
            size_t addLen = strlen(ascii);
            if (*inOutLen + addLen >= cap)
            {
                return false;
            }
            for (size_t i = 0; i < addLen; ++i)
            {
                buf[(*inOutLen)++] = static_cast<UChar>(static_cast<unsigned char>(ascii[i]));
            }
            buf[*inOutLen] = 0;
            return true;
        }

        uint8 ComputePluralCategoryMask(UPluralRules* pr, ScriptContext* scriptContext)
        {
            uint8 mask = 0;
            UErrorCode err = U_ZERO_ERROR;
            PlatformAgnostic::ICUHelpers::ScopedUEnumeration keywords(uplrules_getKeywords(pr, &err));
            if (err == U_MEMORY_ALLOCATION_ERROR)
            {
                JavascriptError::ThrowOutOfMemoryError(scriptContext);
            }
            if (U_SUCCESS(err) && keywords != nullptr)
            {
                const char* kw = nullptr;
                int32_t kwLen = 0;
                while ((kw = uenum_next(keywords, &kwLen, &err)) != nullptr && U_SUCCESS(err))
                {
                    for (uint8 i = 0; i < 6; ++i)
                    {
                        if (strlen(gPluralCategoryAscii[i]) == static_cast<size_t>(kwLen) &&
                            strncmp(kw, gPluralCategoryAscii[i], static_cast<size_t>(kwLen)) == 0)
                        {
                            mask |= static_cast<uint8>(1u << i);
                            break;
                        }
                    }
                }
            }
            mask |= static_cast<uint8>(1u << 5); // "other" is always included
            return mask;
        }

        IntlPluralRulesState* CreatePluralRulesState(
            Var localesArg,
            Var optionsArg,
            ScriptContext* scriptContext)
        {
            Assert(scriptContext != nullptr);
            JavascriptArray* requestedLocales = IntlModern::CanonicalizeLocaleList(localesArg, scriptContext);
            RecyclableObject* options = IntlModern::CoerceOptionsToObject(optionsArg, scriptContext);

            // ECMA-402 InitializePluralRules option read order:
            // localeMatcher, type, notation, compactDisplay, then SetNumberFormatDigitOptions.
            (void)IntlModern::GetStringOption(
                options, PropertyIds::localeMatcher, _u("localeMatcher"), gLocaleMatcherValues, _countof(gLocaleMatcherValues), nullptr, scriptContext);
            JavascriptString* typeStr = IntlModern::GetStringOption(
                options, PropertyIds::type, _u("type"), gTypeValues, _countof(gTypeValues), _u("cardinal"), scriptContext);
            JavascriptString* notationStr = IntlModern::GetStringOption(
                options, _u("notation"), gNotationValues, _countof(gNotationValues), _u("standard"), scriptContext);
            const bool isCompact = StringEqualsLiteral(notationStr, _u("compact"));
            JavascriptString* compactDisplayOptStr = IntlModern::GetStringOption(
                options, _u("compactDisplay"), gCompactDisplayValues, _countof(gCompactDisplayValues),
                isCompact ? _u("short") : nullptr, scriptContext);
            JavascriptString* compactDisplayStr = isCompact ? compactDisplayOptStr : nullptr;

            IntlModern::NumberDigitOptions digitOptions = {};
            IntlModern::SetNumberFormatDigitOptions(options, 0, 3, isCompact, &digitOptions, scriptContext);

            // Resolve locale against ICU locales; %PluralRules%.[[RelevantExtensionKeys]] = [].
            char matchedBase[ULOC_FULLNAME_CAPACITY] = { 0 };
            size_t matchedLen = 0;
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
                        IntlModern::IntlModernKind::PluralRules,
                        ascii.Data(),
                        baseLen,
                        matchedBase,
                        sizeof(matchedBase),
                        &matchedLen,
                        scriptContext))
                {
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

            char icuLocale[ULOC_FULLNAME_CAPACITY] = { 0 };
            BaseTagToIcuLocaleId(matchedBase, matchedLen, icuLocale, sizeof(icuLocale), scriptContext);

            // Build ICU number skeleton matching notation + digit/rounding options.
            UChar skeleton[512] = { 0 };
            size_t skelLen = 0;
            if (isCompact)
            {
                const char* compactTok = StringEqualsLiteral(compactDisplayStr, _u("long")) ? "compact-long" : "compact-short";
                if (!AppendUCharAscii(skeleton, _countof(skeleton), &skelLen, compactTok))
                {
                    ThrowIcuFailure(scriptContext, U_BUFFER_OVERFLOW_ERROR);
                }
            }
            else if (StringEqualsLiteral(notationStr, _u("scientific")))
            {
                if (!AppendUCharAscii(skeleton, _countof(skeleton), &skelLen, "scientific"))
                {
                    ThrowIcuFailure(scriptContext, U_BUFFER_OVERFLOW_ERROR);
                }
            }
            else if (StringEqualsLiteral(notationStr, _u("engineering")))
            {
                if (!AppendUCharAscii(skeleton, _countof(skeleton), &skelLen, "engineering"))
                {
                    ThrowIcuFailure(scriptContext, U_BUFFER_OVERFLOW_ERROR);
                }
            }

            if (!IntlModern::AppendDigitAndRoundingSkeleton(digitOptions, skeleton, _countof(skeleton), &skelLen))
            {
                ThrowIcuFailure(scriptContext, U_BUFFER_OVERFLOW_ERROR);
            }

            const bool isOrdinal = StringEqualsLiteral(typeStr, _u("ordinal"));
            UErrorCode status = U_ZERO_ERROR;
            UPluralRules* pr = uplrules_openForType(
                icuLocale, isOrdinal ? UPLURAL_TYPE_ORDINAL : UPLURAL_TYPE_CARDINAL, &status);
            if (ICU_FAILURE(status) || pr == nullptr)
            {
                if (pr != nullptr)
                {
                    uplrules_close(pr);
                }
                ThrowIcuFailure(scriptContext, status);
            }

            UNumberFormatter* nf = nullptr;
            UNumberRangeFormatter* nrf = nullptr;
            uint8 pluralCategoryMask = 0;
            JavascriptString* resolvedLocale = nullptr;
            IntlPluralRulesState* state = nullptr;

            try
            {
                status = U_ZERO_ERROR;
                nf = unumf_openForSkeletonAndLocale(skeleton, static_cast<int32_t>(skelLen), icuLocale, &status);
                if (ICU_FAILURE(status) || nf == nullptr)
                {
                    ThrowIcuFailure(scriptContext, status);
                }

                status = U_ZERO_ERROR;
                nrf = unumrf_openForSkeletonWithCollapseAndIdentityFallback(
                    skeleton,
                    static_cast<int32_t>(skelLen),
                    UNUM_RANGE_COLLAPSE_AUTO,
                    UNUM_IDENTITY_FALLBACK_APPROXIMATELY_OR_SINGLE_VALUE,
                    icuLocale,
                    nullptr,
                    &status);
                if (ICU_FAILURE(status) || nrf == nullptr)
                {
                    ThrowIcuFailure(scriptContext, status);
                }

                pluralCategoryMask = ComputePluralCategoryMask(pr, scriptContext);
                resolvedLocale = IntlModern::CreateAsciiString(matchedBase, matchedLen, scriptContext);

                // Ownership transfers atomically into IntlPluralRulesState if RecyclerNew succeeds;
                // catch below releases any un-transferred handles on OOM/error.
                state = IntlPluralRulesState::New(
                    scriptContext->GetRecycler(),
                    pr,
                    nf,
                    nrf,
                    resolvedLocale,
                    typeStr,
                    notationStr,
                    compactDisplayStr,
                    digitOptions,
                    pluralCategoryMask);
                pr = nullptr;
                nf = nullptr;
                nrf = nullptr;
            }
            catch (...)
            {
                if (nrf != nullptr)
                {
                    unumrf_close(nrf);
                }
                if (nf != nullptr)
                {
                    unumf_close(nf);
                }
                if (pr != nullptr)
                {
                    uplrules_close(pr);
                }
                throw;
            }

            return state;
        }
    } // namespace

    void IntlPluralRules::Initialize(JavascriptLibrary* library, DynamicObject* intlObject)
    {
        Assert(library != nullptr && intlObject != nullptr);
        if (JavascriptOperators::HasProperty(intlObject, PropertyIds::PluralRules))
        {
            intlObject->DeleteProperty(PropertyIds::PluralRules, PropertyOperation_None);
        }

        RuntimeFunction* ctor = nullptr;
        DynamicObject* proto = IntlModern::RegisterIntlClass(
            library,
            intlObject,
            _u("PluralRules"),
            &EntryInfo::NewInstance,
            0,
            _u("Intl.PluralRules"),
            nullptr,
            &ctor);

        library->SetIntlPluralRulesPrototype(proto);

        IntlModern::AddIntlMethod(library, ctor, _u("supportedLocalesOf"), &EntryInfo::SupportedLocalesOf, 1);
        IntlModern::AddIntlMethod(library, proto, _u("select"), &EntryInfo::Select, 1);
        IntlModern::AddIntlMethod(library, proto, _u("selectRange"), &EntryInfo::SelectRange, 2);
        IntlModern::AddIntlMethod(library, proto, _u("resolvedOptions"), &EntryInfo::ResolvedOptions, 0);
    }

    Var IntlPluralRules::EntryNewInstance(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Intl.PluralRules"));

        if (!(callInfo.Flags & CallFlags_New))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_ClassConstructorCannotBeCalledWithoutNew, _u("Intl.PluralRules"));
        }

        Var newTarget = args.HasNewTarget() ? args.GetNewTarget() : function;
        if (newTarget == nullptr || JavascriptOperators::IsUndefined(newTarget))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_ClassConstructorCannotBeCalledWithoutNew, _u("Intl.PluralRules"));
        }

        Var undefined = scriptContext->GetLibrary()->GetUndefined();
        Var locales = args.Info.Count > 1 ? args[1] : undefined;
        Var optionsArg = args.Info.Count > 2 ? args[2] : undefined;

        DynamicObject* pluralRulesObj = IntlModern::OrdinaryCreateFromConstructor(
            newTarget, scriptContext, &JavascriptLibrary::GetIntlPluralRulesPrototype);

        IntlPluralRulesState* state = CreatePluralRulesState(locales, optionsArg, scriptContext);
        if (!IntlModern::SetState(pluralRulesObj, state))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_DefineProperty_NotExtensible, _u("Intl.PluralRules"));
        }
        return pluralRulesObj;
    }

    Var IntlPluralRules::EntrySupportedLocalesOf(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Intl.PluralRules.supportedLocalesOf"));
        Assert(!(callInfo.Flags & CallFlags_New));

        Var undefined = scriptContext->GetLibrary()->GetUndefined();
        Var locales = args.Info.Count > 1 ? args[1] : undefined;
        Var options = args.Info.Count > 2 ? args[2] : undefined;
        return IntlModern::SupportedLocales(IntlModern::IntlModernKind::PluralRules, locales, options, scriptContext);
    }

    Var IntlPluralRules::EntrySelect(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Intl.PluralRules.prototype.select"));
        Assert(!(callInfo.Flags & CallFlags_New));

        Var receiver = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
        IntlPluralRulesState* state = IntlModern::RequireState<IntlPluralRulesState>(
            receiver, IntlModern::IntlModernKind::PluralRules, scriptContext, _u("Intl.PluralRules.prototype.select"));

        Var arg = args.Info.Count > 1 ? args[1] : scriptContext->GetLibrary()->GetUndefined();
        double n = JavascriptConversion::ToNumber(arg, scriptContext);

        // Reacquire live ICU handles after user ToNumber coercion.
        if (!state->IsValidState() || state->GetPluralRules() == nullptr || state->GetNumberFormatter() == nullptr)
        {
            IntlModern::ThrowInvalidReceiverTypeError(scriptContext, _u("Intl.PluralRules.prototype.select"));
        }

        if (!NumberUtilities::IsFinite(n))
        {
            return IntlModern::CreateAsciiString("other", 5, scriptContext);
        }

        UErrorCode status = U_ZERO_ERROR;
        PlatformAgnostic::ICUHelpers::ScopedUFormattedNumber formatted(unumf_openResult(&status));
        if (ICU_FAILURE(status) || formatted == nullptr)
        {
            ThrowIcuFailure(scriptContext, status);
        }

        unumf_formatDouble(state->GetNumberFormatter(), n, formatted, &status);
        if (ICU_FAILURE(status))
        {
            ThrowIcuFailure(scriptContext, status);
        }

        UChar keyword[32] = { 0 };
        int32_t kwLen = uplrules_selectFormatted(
            state->GetPluralRules(),
            formatted,
            keyword,
            static_cast<int32_t>(_countof(keyword)),
            &status);
        if (ICU_FAILURE(status) || kwLen <= 0 || kwLen >= static_cast<int32_t>(_countof(keyword)))
        {
            ThrowIcuFailure(scriptContext, status);
        }

        return IntlModern::CreateUtf16String(keyword, kwLen, scriptContext);
    }

    Var IntlPluralRules::EntrySelectRange(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Intl.PluralRules.prototype.selectRange"));
        Assert(!(callInfo.Flags & CallFlags_New));

        Var receiver = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
        IntlPluralRulesState* state = IntlModern::RequireState<IntlPluralRulesState>(
            receiver, IntlModern::IntlModernKind::PluralRules, scriptContext, _u("Intl.PluralRules.prototype.selectRange"));

        if (args.Info.Count <= 1 || JavascriptOperators::IsUndefined(args[1]) ||
            args.Info.Count <= 2 || JavascriptOperators::IsUndefined(args[2]))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_Invalid, _u("Intl.PluralRules.prototype.selectRange"));
        }

        double x = JavascriptConversion::ToNumber(args[1], scriptContext);
        double y = JavascriptConversion::ToNumber(args[2], scriptContext);

        if (NumberUtilities::IsNan(x) || NumberUtilities::IsNan(y))
        {
            IntlModern::ThrowRangeErrorMessage(scriptContext, _u("Intl.PluralRules.prototype.selectRange: argument is NaN"));
        }

        // Reacquire live ICU handles after both ToNumber coercions.
        if (!state->IsValidState() || state->GetPluralRules() == nullptr || state->GetRangeFormatter() == nullptr)
        {
            IntlModern::ThrowInvalidReceiverTypeError(scriptContext, _u("Intl.PluralRules.prototype.selectRange"));
        }

        UErrorCode status = U_ZERO_ERROR;
        PlatformAgnostic::ICUHelpers::ScopedUFormattedNumberRange formattedRange(unumrf_openResult(&status));
        if (ICU_FAILURE(status) || formattedRange == nullptr)
        {
            ThrowIcuFailure(scriptContext, status);
        }

        unumrf_formatDoubleRange(state->GetRangeFormatter(), x, y, formattedRange, &status);
        if (ICU_FAILURE(status))
        {
            ThrowIcuFailure(scriptContext, status);
        }

        UChar keyword[32] = { 0 };
        int32_t kwLen = uplrules_selectForRange(
            state->GetPluralRules(),
            formattedRange,
            keyword,
            static_cast<int32_t>(_countof(keyword)),
            &status);
        if (ICU_FAILURE(status) || kwLen <= 0 || kwLen >= static_cast<int32_t>(_countof(keyword)))
        {
            ThrowIcuFailure(scriptContext, status);
        }

        return IntlModern::CreateUtf16String(keyword, kwLen, scriptContext);
    }

    Var IntlPluralRules::EntryResolvedOptions(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Intl.PluralRules.prototype.resolvedOptions"));
        Assert(!(callInfo.Flags & CallFlags_New));

        Var receiver = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
        IntlPluralRulesState* state = IntlModern::RequireState<IntlPluralRulesState>(
            receiver, IntlModern::IntlModernKind::PluralRules, scriptContext, _u("Intl.PluralRules.prototype.resolvedOptions"));

        JavascriptLibrary* library = scriptContext->GetLibrary();
        DynamicObject* result = IntlModern::CreatePlainDataObject(scriptContext);
        const IntlModern::NumberDigitOptions& d = state->GetDigitOptions();

        IntlModern::SetDataProperty(result, PropertyIds::locale, state->GetLocale());
        IntlModern::SetDataProperty(result, PropertyIds::type, state->GetType());
        IntlModern::SetDataProperty(result, _u("notation"), state->GetNotation(), scriptContext);
        if (state->GetCompactDisplay() != nullptr)
        {
            IntlModern::SetDataProperty(result, _u("compactDisplay"), state->GetCompactDisplay(), scriptContext);
        }

        IntlModern::SetDataProperty(
            result,
            PropertyIds::minimumIntegerDigits,
            TaggedInt::ToVarUnchecked(d.minimumIntegerDigits));

        if (d.hasFractionDigits)
        {
            IntlModern::SetDataProperty(
                result,
                PropertyIds::minimumFractionDigits,
                TaggedInt::ToVarUnchecked(d.minimumFractionDigits));
            IntlModern::SetDataProperty(
                result,
                PropertyIds::maximumFractionDigits,
                TaggedInt::ToVarUnchecked(d.maximumFractionDigits));
        }

        if (d.hasSignificantDigits)
        {
            IntlModern::SetDataProperty(
                result,
                PropertyIds::minimumSignificantDigits,
                TaggedInt::ToVarUnchecked(d.minimumSignificantDigits));
            IntlModern::SetDataProperty(
                result,
                PropertyIds::maximumSignificantDigits,
                TaggedInt::ToVarUnchecked(d.maximumSignificantDigits));
        }

        JavascriptArray* categories = library->CreateArray(0);
        uint8 mask = state->GetPluralCategoryMask();
        uint32 catIdx = 0;
        for (uint8 i = 0; i < 6; ++i)
        {
            if (mask & static_cast<uint8>(1u << i))
            {
                categories->DirectSetItemAt(catIdx++, JavascriptString::NewCopySz(gPluralCategoryWide[i], scriptContext));
            }
        }
        IntlModern::SetDataProperty(result, _u("pluralCategories"), categories, scriptContext);

        IntlModern::SetDataProperty(
            result,
            _u("roundingIncrement"),
            TaggedInt::ToVarUnchecked(d.roundingIncrement),
            scriptContext);

        const char16* rmName = IntlModern::GetRoundingModeName(d.roundingMode);
        IntlModern::SetDataProperty(
            result,
            _u("roundingMode"),
            JavascriptString::NewCopySz(rmName, scriptContext),
            scriptContext);

        const char16* rpName = IntlModern::GetRoundingPriorityName(d.roundingType);
        IntlModern::SetDataProperty(
            result,
            _u("roundingPriority"),
            JavascriptString::NewCopySz(rpName, scriptContext),
            scriptContext);

        IntlModern::SetDataProperty(
            result,
            _u("trailingZeroDisplay"),
            JavascriptString::NewCopySz(d.stripTrailingZerosIfInteger ? _u("stripIfInteger") : _u("auto"), scriptContext),
            scriptContext);

        return result;
    }
} // namespace Js

#endif // INTL_ICU
