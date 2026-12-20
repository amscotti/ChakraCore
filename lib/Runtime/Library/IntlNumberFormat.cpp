//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#include "RuntimeLibraryPch.h"
#include "Library/IntlModernShared.h"
#include "Library/IntlNumberFormat.h"
#include "Library/JavascriptBigInt.h"
#include <limits>

#ifdef INTL_ICU

// Ownership record (doc/memory-management.md section 3):
//
// Resource / creation call:   UNumberFormatter* from unumf_openForSkeletonAndLocale and
//                             UNumberRangeFormatter* from
//                             unumrf_openForSkeletonWithCollapseAndIdentityFallback (in
//                             EntryNewInstance -> ResolveNumberFormatConfig); lazily opened
//                             reusable UFormattedNumber* from unumf_openResult cached on
//                             IntlNumberFormatState for EntryBoundFormat/EntryFormatToParts;
//                             transient ScopedUNumberFormatter in FormatNumber / FormatBigInt,
//                             transient ScopedUNumberingSystem in ResolveNumberFormatConfig, and
//                             transient ScopedUFormattedNumber / ScopedUFormattedNumberRange /
//                             ScopedUConstrainedFieldPosition in one-shot format and range calls.
// Domain / allocator:         ICU library heap for UNumberFormatter*, UNumberRangeFormatter*,
//                             UNumberingSystem*, UFormattedNumber*, UFormattedNumberRange*, and
//                             UConstrainedFieldPosition*; Recycler heap
//                             (RecyclerNewWithBarrierFinalized) for IntlNumberFormatState reachable
//                             via InternalPropertyIds::HiddenObject (and linked with the bound
//                             format RuntimeFunction via IntlBoundState, plus fallback-wrapped
//                             objects via per-realm %Intl%.[[FallbackSymbol]]). Heap-allocated
//                             non-decimal integer scratch buffers use NoCheckHeapNewArray /
//                             NoCheckHeapDeleteArray in strict RAII scopes when Decimal strings
//                             exceed stack capacity.
// Physical base / release:    Owned ICU formatters and cached UFormattedNumber* are closed via
//                             unumf_close, unumrf_close, and unumf_closeResult in
//                             IntlNumberFormatState::Dispose() or via RAII cleanup on exception
//                             paths before ownership transfer. All retained JS pointers (locale,
//                             numberingSystem, style, currency*, unit*, notation, compactDisplay,
//                             signDisplay, boundFormat) live in Field() write-barrier slots;
//                             digitOptions, useGrouping, styleKind, and ICU pointers use
//                             FieldNoBarrier().
// Logical / borrowed views:   No ICU-owned pointer, UFormattedValue const UChar* view, or raw char*
//                             decimal buffer survives across user JS execution or GC allocation.
//                             BoundFormat / FormatToParts / FormatRange / FormatRangeToParts finish
//                             all ToIntlMathematicalValue (ToPrimitive/ToString/valueOf) coercions
//                             and FallbackSymbol PropertyGet traps before acquiring or reusing
//                             ICU handles.
// Owner / transfer point:     IntlNumberFormatState is the sole owner of its UNumberFormatter*,
//                             UNumberRangeFormatter*, and lazily opened cachedFormattedNumber.
//                             Handles are opened and transferred inside a guarded try/catch around
//                             IntlNumberFormatState::New (or closed on failure before storing in
//                             EnsureFormattedNumber) so OOM or ICU failure never leaks a handle.
// Borrow invalidation:        All user-visible coercions (newTarget.prototype, CanonicalizeLocaleList,
//                             CoerceOptionsToObject, all 17 option reads, OrdinaryHasInstance without
//                             Symbol.hasInstance, FallbackSymbol DefineOwnProperty/GetProperty, and
//                             ToIntlMathematicalValue coercions) run strictly before ICU handle
//                             acquisition or formatting.
// Thread/context:             Owning ScriptContext thread; Dispose() is idempotent for Recycler
//                             Finalize/Dispose and shutdown.
// Bounds / exhaustion:        Skeleton buffer is 512 UChars; stack math buffer is 256 bytes (with
//                             RAII heap fallback for arbitrarily large strings/BigInts); interval
//                             part vectors grow explicitly; ICU U_MEMORY_ALLOCATION_ERROR maps to JS
//                             OOM.
// Tests:                      test/Intl/NumberFormat.js, test/Intl/NumberFormatOptions.js,
//                             test/Intl/common.js, test/Intl/IntlReturnedValueTests.js,
//                             test/Intl/IntlHiddenInternals.js, and test/intl402/NumberFormat/.

namespace Js
{
    namespace
    {
        enum class NumberStyle : uint8
        {
            Decimal = 0,
            Percent = 1,
            Currency = 2,
            Unit = 3
        };

        enum class UseGroupingMode : uint8
        {
            Off = 0,
            Min2 = 1,
            Auto = 2,
            Always = 3
        };

        static const char16* const gLocaleMatcherValues[] = { _u("best fit"), _u("lookup") };
        static const char16* const gStyleValues[] = { _u("decimal"), _u("percent"), _u("currency"), _u("unit") };
        static const char16* const gCurrencyDisplayValues[] = { _u("code"), _u("symbol"), _u("narrowSymbol"), _u("name") };
        static const char16* const gCurrencySignValues[] = { _u("standard"), _u("accounting") };
        static const char16* const gUnitDisplayValues[] = { _u("short"), _u("narrow"), _u("long") };
        static const char16* const gNotationValues[] = {
            _u("standard"), _u("scientific"), _u("engineering"), _u("compact")
        };
        static const char16* const gCompactDisplayValues[] = { _u("short"), _u("long") };
        static const char16* const gSignDisplayValues[] = {
            _u("auto"), _u("never"), _u("always"), _u("exceptZero"), _u("negative")
        };
        static const char16* const gUseGroupingValues[] = { _u("min2"), _u("auto"), _u("always") };

        // Sanctioned simple unit identifiers (kept in sync with IntlEnumeration.cpp).
        static const char* const gSanctionedUnits[] = {
            "acre",
            "bit",
            "byte",
            "celsius",
            "centimeter",
            "day",
            "degree",
            "fahrenheit",
            "fluid-ounce",
            "foot",
            "gallon",
            "gigabit",
            "gigabyte",
            "gram",
            "hectare",
            "hour",
            "inch",
            "kilobit",
            "kilobyte",
            "kilogram",
            "kilometer",
            "liter",
            "megabit",
            "megabyte",
            "meter",
            "microsecond",
            "mile",
            "mile-scandinavian",
            "milliliter",
            "millimeter",
            "millisecond",
            "minute",
            "month",
            "nanosecond",
            "ounce",
            "percent",
            "petabyte",
            "pound",
            "second",
            "stone",
            "terabit",
            "terabyte",
            "week",
            "yard",
            "year"
        };

        class IntlNumberFormatState : public IntlModern::IntlModernState
        {
        private:
            FieldNoBarrier(UNumberFormatter*) numberFormatter;
            FieldNoBarrier(UNumberRangeFormatter*) rangeFormatter;
            FieldNoBarrier(UFormattedNumber*) cachedFormattedNumber;
            Field(JavascriptString*) locale;
            Field(JavascriptString*) numberingSystem;
            Field(JavascriptString*) style;
            Field(JavascriptString*) currency;
            Field(JavascriptString*) currencyDisplay;
            Field(JavascriptString*) currencySign;
            Field(JavascriptString*) unit;
            Field(JavascriptString*) unitDisplay;
            Field(JavascriptString*) notation;
            Field(JavascriptString*) compactDisplay;
            Field(JavascriptString*) signDisplay;
            Field(RuntimeFunction*) boundFormat;
            FieldNoBarrier(IntlModern::NumberDigitOptions) digitOptions;
            FieldNoBarrier(UseGroupingMode) useGrouping;
            FieldNoBarrier(NumberStyle) styleKind;

        public:
            IntlNumberFormatState(
                UNumberFormatter* numberFormatter,
                UNumberRangeFormatter* rangeFormatter,
                JavascriptString* locale,
                JavascriptString* numberingSystem,
                JavascriptString* style,
                JavascriptString* currency,
                JavascriptString* currencyDisplay,
                JavascriptString* currencySign,
                JavascriptString* unit,
                JavascriptString* unitDisplay,
                JavascriptString* notation,
                JavascriptString* compactDisplay,
                JavascriptString* signDisplay,
                const IntlModern::NumberDigitOptions& digitOptions,
                UseGroupingMode useGrouping,
                NumberStyle styleKind) :
                IntlModern::IntlModernState(IntlModern::IntlModernKind::NumberFormat),
                numberFormatter(numberFormatter),
                rangeFormatter(rangeFormatter),
                cachedFormattedNumber(nullptr),
                locale(locale),
                numberingSystem(numberingSystem),
                style(style),
                currency(currency),
                currencyDisplay(currencyDisplay),
                currencySign(currencySign),
                unit(unit),
                unitDisplay(unitDisplay),
                notation(notation),
                compactDisplay(compactDisplay),
                signDisplay(signDisplay),
                boundFormat(nullptr),
                digitOptions(digitOptions),
                useGrouping(useGrouping),
                styleKind(styleKind)
            {
            }

            static IntlNumberFormatState* New(
                Recycler* recycler,
                UNumberFormatter* numberFormatter,
                UNumberRangeFormatter* rangeFormatter,
                JavascriptString* locale,
                JavascriptString* numberingSystem,
                JavascriptString* style,
                JavascriptString* currency,
                JavascriptString* currencyDisplay,
                JavascriptString* currencySign,
                JavascriptString* unit,
                JavascriptString* unitDisplay,
                JavascriptString* notation,
                JavascriptString* compactDisplay,
                JavascriptString* signDisplay,
                const IntlModern::NumberDigitOptions& digitOptions,
                UseGroupingMode useGrouping,
                NumberStyle styleKind)
            {
                return RecyclerNewWithBarrierFinalized(
                    recycler,
                    IntlNumberFormatState,
                    numberFormatter,
                    rangeFormatter,
                    locale,
                    numberingSystem,
                    style,
                    currency,
                    currencyDisplay,
                    currencySign,
                    unit,
                    unitDisplay,
                    notation,
                    compactDisplay,
                    signDisplay,
                    digitOptions,
                    useGrouping,
                    styleKind);
            }

            UNumberFormatter* GetNumberFormatter() const { return numberFormatter; }
            UNumberRangeFormatter* GetRangeFormatter() const { return rangeFormatter; }
            UFormattedNumber* GetCachedFormattedNumber() const { return cachedFormattedNumber; }
            void SetCachedFormattedNumber(UFormattedNumber* fn) { cachedFormattedNumber = fn; }
            JavascriptString* GetLocale() const { return locale; }
            JavascriptString* GetNumberingSystem() const { return numberingSystem; }
            JavascriptString* GetStyle() const { return style; }
            JavascriptString* GetCurrency() const { return currency; }
            JavascriptString* GetCurrencyDisplay() const { return currencyDisplay; }
            JavascriptString* GetCurrencySign() const { return currencySign; }
            JavascriptString* GetUnit() const { return unit; }
            JavascriptString* GetUnitDisplay() const { return unitDisplay; }
            JavascriptString* GetNotation() const { return notation; }
            JavascriptString* GetCompactDisplay() const { return compactDisplay; }
            JavascriptString* GetSignDisplay() const { return signDisplay; }
            RuntimeFunction* GetBoundFormat() const { return boundFormat; }
            void SetBoundFormat(RuntimeFunction* fn) { boundFormat = fn; }
            const IntlModern::NumberDigitOptions& GetDigitOptions() const { return digitOptions; }
            UseGroupingMode GetUseGrouping() const { return useGrouping; }
            NumberStyle GetStyleKind() const { return styleKind; }

            virtual void Dispose(bool /* isShutdown */) override
            {
                if (cachedFormattedNumber != nullptr)
                {
                    unumf_closeResult(cachedFormattedNumber);
                    cachedFormattedNumber = nullptr;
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
                numberingSystem = nullptr;
                style = nullptr;
                currency = nullptr;
                currencyDisplay = nullptr;
                currencySign = nullptr;
                unit = nullptr;
                unitDisplay = nullptr;
                notation = nullptr;
                compactDisplay = nullptr;
                signDisplay = nullptr;
                boundFormat = nullptr;
                InvalidateMagic();
            }
        };

        void __declspec(noreturn) ThrowIcuFailure(ScriptContext* scriptContext, UErrorCode status)
        {
            if (status == U_MEMORY_ALLOCATION_ERROR)
            {
                JavascriptError::ThrowOutOfMemoryError(scriptContext);
            }
            IntlModern::ThrowRangeErrorMessage(scriptContext, _u("Intl.NumberFormat: internal ICU failure"));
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

        bool IsSimpleSanctionedUnit(const char* str, size_t len)
        {
            for (size_t i = 0; i < _countof(gSanctionedUnits); ++i)
            {
                size_t ulen = strlen(gSanctionedUnits[i]);
                if (ulen == len && strncmp(str, gSanctionedUnits[i], len) == 0)
                {
                    return true;
                }
            }
            return false;
        }

        bool IsWellFormedUnitIdentifier(const char* str, size_t len)
        {
            if (str == nullptr || len == 0)
            {
                return false;
            }
            if (IsSimpleSanctionedUnit(str, len))
            {
                return true;
            }
            if (len < 7)
            {
                return false;
            }
            for (size_t i = 1; i + 5 <= len; ++i)
            {
                if (memcmp(str + i, "-per-", 5) == 0)
                {
                    size_t numLen = i;
                    size_t denStart = i + 5;
                    size_t denLen = len - denStart;
                    return IsSimpleSanctionedUnit(str, numLen) && IsSimpleSanctionedUnit(str + denStart, denLen);
                }
            }
            return false;
        }

        bool AppendUCharAscii(UChar* buf, size_t cap, size_t* inOutLen, const char* ascii, size_t asciiLen)
        {
            if (*inOutLen + asciiLen >= cap)
            {
                return false;
            }
            for (size_t i = 0; i < asciiLen; ++i)
            {
                buf[(*inOutLen)++] = static_cast<UChar>(static_cast<unsigned char>(ascii[i]));
            }
            buf[*inOutLen] = 0;
            return true;
        }

        bool AppendUCharLiteral(UChar* buf, size_t cap, size_t* inOutLen, const char* ascii)
        {
            return AppendUCharAscii(buf, cap, inOutLen, ascii, strlen(ascii));
        }

        struct ResolvedNumberFormatConfig
        {
            char icuLocale[ULOC_FULLNAME_CAPACITY];
            char resolvedLocaleTag[ULOC_FULLNAME_CAPACITY + 40];
            size_t resolvedLocaleLen;
            char resolvedNu[32];
            NumberStyle styleKind;
            char upperCurrency[4];
            char unitAscii[64];
            UseGroupingMode useGrouping;
            IntlModern::NumberDigitOptions digitOptions;
            UChar skeleton[512];
            size_t skeletonLen;

            JavascriptString* style;
            JavascriptString* currency;
            JavascriptString* currencyDisplay;
            JavascriptString* currencySign;
            JavascriptString* unit;
            JavascriptString* unitDisplay;
            JavascriptString* notation;
            JavascriptString* compactDisplay;
            JavascriptString* signDisplay;
        };

        void ResolveNumberFormatConfig(
            Var localesArg,
            Var optionsArg,
            ScriptContext* scriptContext,
            ResolvedNumberFormatConfig* cfg)
        {
            Assert(scriptContext != nullptr && cfg != nullptr);
            memset(cfg, 0, sizeof(*cfg));

            JavascriptArray* requestedLocales = IntlModern::CanonicalizeLocaleList(localesArg, scriptContext);
            RecyclableObject* options = IntlModern::CoerceOptionsToObject(optionsArg, scriptContext);

            // 1. localeMatcher
            (void)IntlModern::GetStringOption(
                options, PropertyIds::localeMatcher, _u("localeMatcher"), gLocaleMatcherValues, _countof(gLocaleMatcherValues), nullptr, scriptContext);

            // 2. numberingSystem
            JavascriptString* optNuStr = IntlModern::GetStringOption(
                options, PropertyIds::numberingSystem, _u("numberingSystem"), nullptr, 0, nullptr, scriptContext);
            char optNu[32] = { 0 };
            bool hasOptNu = false;
            if (optNuStr != nullptr)
            {
                IntlModern::ScopedAsciiString nuAscii;
                if (!nuAscii.Init(optNuStr))
                {
                    if (nuAscii.IsOom())
                    {
                        JavascriptError::ThrowOutOfMemoryError(scriptContext);
                    }
                    IntlModern::ThrowRangeErrorMessage(scriptContext, _u("Intl.NumberFormat: invalid numberingSystem"));
                }
                if (!IntlModern::IsUnicodeTypeNonterminal(nuAscii.Data(), nuAscii.Length()))
                {
                    IntlModern::ThrowRangeErrorMessage(scriptContext, _u("Intl.NumberFormat: invalid numberingSystem"));
                }
                if (nuAscii.Length() < sizeof(optNu))
                {
                    for (size_t i = 0; i < nuAscii.Length(); ++i)
                    {
                        optNu[i] = IntlModern::ToAsciiLower(nuAscii.Data()[i]);
                    }
                    optNu[nuAscii.Length()] = '\0';
                    hasOptNu = true;
                }
            }

            // 3-8. SetNumberFormatUnitOptions (exact read & validation order).
            JavascriptString* styleStr = IntlModern::GetStringOption(
                options, _u("style"), gStyleValues, _countof(gStyleValues), _u("decimal"), scriptContext);
            NumberStyle styleKind = NumberStyle::Decimal;
            if (StringEqualsLiteral(styleStr, _u("percent")))
            {
                styleKind = NumberStyle::Percent;
            }
            else if (StringEqualsLiteral(styleStr, _u("currency")))
            {
                styleKind = NumberStyle::Currency;
            }
            else if (StringEqualsLiteral(styleStr, _u("unit")))
            {
                styleKind = NumberStyle::Unit;
            }
            cfg->styleKind = styleKind;
            cfg->style = styleStr;

            JavascriptString* currencyOptStr = IntlModern::GetStringOption(
                options, PropertyIds::currency, _u("currency"), nullptr, 0, nullptr, scriptContext);
            bool hasCurrency = (currencyOptStr != nullptr);
            if (!hasCurrency)
            {
                if (styleKind == NumberStyle::Currency)
                {
                    JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_Invalid, _u("Currency code was not specified"));
                }
            }
            else
            {
                bool validCur = (currencyOptStr->GetLength() == 3);
                if (validCur)
                {
                    const char16* csz = currencyOptStr->GetSz();
                    for (int i = 0; i < 3; ++i)
                    {
                        if (csz[i] > 0x7F || !IntlModern::IsAsciiAlpha(static_cast<char>(csz[i])))
                        {
                            validCur = false;
                            break;
                        }
                        cfg->upperCurrency[i] = IntlModern::ToAsciiUpper(static_cast<char>(csz[i]));
                    }
                    cfg->upperCurrency[3] = '\0';
                }
                if (!validCur)
                {
                    CompoundString* cs = CompoundString::NewWithCharCapacity(64, scriptContext->GetLibrary());
                    cs->Append(_u("Currency code '"));
                    cs->Append(currencyOptStr);
                    cs->Append(_u("' is invalid"));
                    IntlModern::ThrowRangeErrorMessage(scriptContext, cs->GetSz());
                }
            }

            const bool isCurrencyStyle = (styleKind == NumberStyle::Currency);
            JavascriptString* currencyDisplayOptStr = IntlModern::GetStringOption(
                options, PropertyIds::currencyDisplay, _u("currencyDisplay"), gCurrencyDisplayValues, _countof(gCurrencyDisplayValues),
                isCurrencyStyle ? _u("symbol") : nullptr, scriptContext);
            JavascriptString* currencySignOptStr = IntlModern::GetStringOption(
                options, _u("currencySign"), gCurrencySignValues, _countof(gCurrencySignValues),
                isCurrencyStyle ? _u("standard") : nullptr, scriptContext);

            JavascriptString* unitOptStr = IntlModern::GetStringOption(
                options, _u("unit"), nullptr, 0, nullptr, scriptContext);
            bool hasUnit = (unitOptStr != nullptr);
            if (!hasUnit)
            {
                if (styleKind == NumberStyle::Unit)
                {
                    JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_Invalid, _u("Unit was not specified"));
                }
            }
            else
            {
                IntlModern::ScopedAsciiString unitAscii;
                if (!unitAscii.Init(unitOptStr))
                {
                    if (unitAscii.IsOom())
                    {
                        JavascriptError::ThrowOutOfMemoryError(scriptContext);
                    }
                    IntlModern::ThrowRangeErrorMessage(scriptContext, _u("Intl.NumberFormat: invalid unit"));
                }
                if (unitAscii.Length() >= sizeof(cfg->unitAscii) ||
                    !IsWellFormedUnitIdentifier(unitAscii.Data(), unitAscii.Length()))
                {
                    IntlModern::ThrowRangeErrorMessage(scriptContext, _u("Intl.NumberFormat: invalid unit identifier"));
                }
                js_memcpy_s(cfg->unitAscii, sizeof(cfg->unitAscii), unitAscii.Data(), unitAscii.Length() + 1);
            }

            JavascriptString* unitDisplayOptStr = IntlModern::GetStringOption(
                options, _u("unitDisplay"), gUnitDisplayValues, _countof(gUnitDisplayValues),
                styleKind == NumberStyle::Unit ? _u("short") : nullptr, scriptContext);

            if (styleKind == NumberStyle::Currency)
            {
                cfg->currency = IntlModern::CreateAsciiString(cfg->upperCurrency, 3, scriptContext);
                cfg->currencyDisplay = currencyDisplayOptStr;
                cfg->currencySign = currencySignOptStr;
            }
            else if (styleKind == NumberStyle::Unit)
            {
                cfg->unit = unitOptStr;
                cfg->unitDisplay = unitDisplayOptStr;
            }

            // 9. notation
            JavascriptString* notationStr = IntlModern::GetStringOption(
                options, _u("notation"), gNotationValues, _countof(gNotationValues), _u("standard"), scriptContext);
            cfg->notation = notationStr;
            const bool isCompact = StringEqualsLiteral(notationStr, _u("compact"));
            const bool isStandardNotation = StringEqualsLiteral(notationStr, _u("standard"));

            // 10. SetNumberFormatDigitOptions
            int32 mnfdDefault = 0;
            int32 mxfdDefault = (styleKind == NumberStyle::Percent) ? 0 : 3;
            if (styleKind == NumberStyle::Currency && isStandardNotation)
            {
                UChar curU16[4] = {
                    static_cast<UChar>(cfg->upperCurrency[0]),
                    static_cast<UChar>(cfg->upperCurrency[1]),
                    static_cast<UChar>(cfg->upperCurrency[2]),
                    0
                };
                UErrorCode curErr = U_ZERO_ERROR;
                int32_t cDigits = ucurr_getDefaultFractionDigits(curU16, &curErr);
                if (U_FAILURE(curErr) || cDigits < 0)
                {
                    cDigits = 2;
                }
                mnfdDefault = cDigits;
                mxfdDefault = cDigits;
            }
            IntlModern::SetNumberFormatDigitOptions(options, mnfdDefault, mxfdDefault, isCompact, &cfg->digitOptions, scriptContext);

            // 11. compactDisplay
            JavascriptString* compactDisplayOpt = IntlModern::GetStringOption(
                options, _u("compactDisplay"), gCompactDisplayValues, _countof(gCompactDisplayValues),
                isCompact ? _u("short") : nullptr, scriptContext);
            cfg->compactDisplay = isCompact ? compactDisplayOpt : nullptr;

            // 12. useGrouping (GetBooleanOrStringNumberFormatOption)
            UseGroupingMode fallbackGrouping = isCompact ? UseGroupingMode::Min2 : UseGroupingMode::Auto;
            UseGroupingMode resolvedGrouping = fallbackGrouping;
            if (options != nullptr)
            {
                Var ugVal = JavascriptOperators::GetProperty(options, PropertyIds::useGrouping, scriptContext);
                if (!JavascriptOperators::IsUndefined(ugVal))
                {
                    if (JavascriptOperators::GetTypeId(ugVal) == TypeIds_Boolean &&
                        VarTo<JavascriptBoolean>(ugVal)->GetValue() == TRUE)
                    {
                        resolvedGrouping = UseGroupingMode::Always;
                    }
                    else if (!JavascriptConversion::ToBoolean(ugVal, scriptContext))
                    {
                        resolvedGrouping = UseGroupingMode::Off;
                    }
                    else
                    {
                        JavascriptString* ugStr = JavascriptConversion::ToString(ugVal, scriptContext);
                        if (StringEqualsLiteral(ugStr, _u("true")) || StringEqualsLiteral(ugStr, _u("false")))
                        {
                            resolvedGrouping = fallbackGrouping;
                        }
                        else if (StringEqualsLiteral(ugStr, _u("min2")))
                        {
                            resolvedGrouping = UseGroupingMode::Min2;
                        }
                        else if (StringEqualsLiteral(ugStr, _u("auto")))
                        {
                            resolvedGrouping = UseGroupingMode::Auto;
                        }
                        else if (StringEqualsLiteral(ugStr, _u("always")))
                        {
                            resolvedGrouping = UseGroupingMode::Always;
                        }
                        else
                        {
                            IntlModern::ThrowOptionRangeError(
                                scriptContext, _u("useGrouping"), ugStr, gUseGroupingValues, _countof(gUseGroupingValues));
                        }
                    }
                }
            }
            cfg->useGrouping = resolvedGrouping;

            // 13. signDisplay
            cfg->signDisplay = IntlModern::GetStringOption(
                options, _u("signDisplay"), gSignDisplayValues, _countof(gSignDisplayValues), _u("auto"), scriptContext);

            // Resolve best available locale and -u-nu-.
            char matchedBase[ULOC_FULLNAME_CAPACITY] = { 0 };
            size_t matchedLen = 0;
            char tagNu[32] = { 0 };
            bool hasTagNu = false;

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
                        IntlModern::IntlModernKind::NumberFormat,
                        ascii.Data(),
                        baseLen,
                        matchedBase,
                        sizeof(matchedBase),
                        &matchedLen,
                        scriptContext))
                {
                    IntlModern::ExtractUnicodeExtensionKeyword(
                        ascii.Data(), ascii.Length(), "nu", tagNu, sizeof(tagNu), &hasTagNu);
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

            const size_t icuCopyLen = (matchedLen < sizeof(cfg->icuLocale)) ? matchedLen : (sizeof(cfg->icuLocale) - 1);
            for (size_t i = 0; i < icuCopyLen; ++i)
            {
                cfg->icuLocale[i] = (matchedBase[i] == '-') ? '_' : matchedBase[i];
            }
            cfg->icuLocale[icuCopyLen] = '\0';

            // Query default numbering system for matched locale.
            char defaultNu[32] = "latn";
            {
                UErrorCode nsErr = U_ZERO_ERROR;
                PlatformAgnostic::ICUHelpers::ScopedUNumberingSystem ns(unumsys_open(cfg->icuLocale, &nsErr));
                if (U_SUCCESS(nsErr) && ns != nullptr)
                {
                    const char* name = unumsys_getName(ns);
                    if (name != nullptr && name[0] != '\0' && !unumsys_isAlgorithmic(ns))
                    {
                        size_t nlen = strlen(name);
                        if (nlen < sizeof(defaultNu))
                        {
                            js_memcpy_s(defaultNu, sizeof(defaultNu), name, nlen + 1);
                        }
                    }
                }
            }

            bool optNuValid = hasOptNu && IntlModern::IsSupportedNumberingSystem(optNu, strlen(optNu));
            bool tagNuValid = hasTagNu && IntlModern::IsSupportedNumberingSystem(tagNu, strlen(tagNu));
            bool emitNuExt = false;

            if (optNuValid)
            {
                js_memcpy_s(cfg->resolvedNu, sizeof(cfg->resolvedNu), optNu, strlen(optNu) + 1);
                emitNuExt = (tagNuValid && strcmp(optNu, tagNu) == 0);
            }
            else if (tagNuValid)
            {
                js_memcpy_s(cfg->resolvedNu, sizeof(cfg->resolvedNu), tagNu, strlen(tagNu) + 1);
                emitNuExt = true;
            }
            else
            {
                js_memcpy_s(cfg->resolvedNu, sizeof(cfg->resolvedNu), defaultNu, strlen(defaultNu) + 1);
                emitNuExt = false;
            }

            if (emitNuExt)
            {
                int n = snprintf(cfg->resolvedLocaleTag, sizeof(cfg->resolvedLocaleTag), "%s-u-nu-%s", matchedBase, cfg->resolvedNu);
                cfg->resolvedLocaleLen = (n > 0 && static_cast<size_t>(n) < sizeof(cfg->resolvedLocaleTag)) ? static_cast<size_t>(n) : matchedLen;
            }
            else
            {
                js_memcpy_s(cfg->resolvedLocaleTag, sizeof(cfg->resolvedLocaleTag), matchedBase, matchedLen + 1);
                cfg->resolvedLocaleLen = matchedLen;
            }

            // Build ICU number skeleton.
            UChar* skel = cfg->skeleton;
            size_t skelLen = 0;
            const size_t skelCap = _countof(cfg->skeleton);

            if (!AppendUCharLiteral(skel, skelCap, &skelLen, "numbering-system/") ||
                !AppendUCharAscii(skel, skelCap, &skelLen, cfg->resolvedNu, strlen(cfg->resolvedNu)))
            {
                ThrowIcuFailure(scriptContext, U_BUFFER_OVERFLOW_ERROR);
            }

            if (styleKind == NumberStyle::Percent)
            {
                if (!AppendUCharLiteral(skel, skelCap, &skelLen, " percent scale/100"))
                {
                    ThrowIcuFailure(scriptContext, U_BUFFER_OVERFLOW_ERROR);
                }
            }
            else if (styleKind == NumberStyle::Currency)
            {
                const char* widthTok = " unit-width-short";
                if (StringEqualsLiteral(cfg->currencyDisplay, _u("narrowSymbol")))
                {
                    widthTok = " unit-width-narrow";
                }
                else if (StringEqualsLiteral(cfg->currencyDisplay, _u("code")))
                {
                    widthTok = " unit-width-iso-code";
                }
                else if (StringEqualsLiteral(cfg->currencyDisplay, _u("name")))
                {
                    widthTok = " unit-width-full-name";
                }

                if (!AppendUCharLiteral(skel, skelCap, &skelLen, " currency/") ||
                    !AppendUCharAscii(skel, skelCap, &skelLen, cfg->upperCurrency, 3) ||
                    !AppendUCharLiteral(skel, skelCap, &skelLen, widthTok))
                {
                    ThrowIcuFailure(scriptContext, U_BUFFER_OVERFLOW_ERROR);
                }
            }
            else if (styleKind == NumberStyle::Unit)
            {
                const char* widthTok = " unit-width-short";
                if (StringEqualsLiteral(cfg->unitDisplay, _u("narrow")))
                {
                    widthTok = " unit-width-narrow";
                }
                else if (StringEqualsLiteral(cfg->unitDisplay, _u("long")))
                {
                    widthTok = " unit-width-full-name";
                }

                if (!AppendUCharLiteral(skel, skelCap, &skelLen, " unit/") ||
                    !AppendUCharAscii(skel, skelCap, &skelLen, cfg->unitAscii, strlen(cfg->unitAscii)) ||
                    !AppendUCharLiteral(skel, skelCap, &skelLen, widthTok))
                {
                    ThrowIcuFailure(scriptContext, U_BUFFER_OVERFLOW_ERROR);
                }
            }

            if (isCompact)
            {
                const char* compactTok = StringEqualsLiteral(cfg->compactDisplay, _u("long")) ? " compact-long" : " compact-short";
                if (!AppendUCharLiteral(skel, skelCap, &skelLen, compactTok))
                {
                    ThrowIcuFailure(scriptContext, U_BUFFER_OVERFLOW_ERROR);
                }
            }
            else if (StringEqualsLiteral(cfg->notation, _u("scientific")))
            {
                if (!AppendUCharLiteral(skel, skelCap, &skelLen, " scientific"))
                {
                    ThrowIcuFailure(scriptContext, U_BUFFER_OVERFLOW_ERROR);
                }
            }
            else if (StringEqualsLiteral(cfg->notation, _u("engineering")))
            {
                if (!AppendUCharLiteral(skel, skelCap, &skelLen, " engineering"))
                {
                    ThrowIcuFailure(scriptContext, U_BUFFER_OVERFLOW_ERROR);
                }
            }

            const char* groupTok = " group-auto";
            if (resolvedGrouping == UseGroupingMode::Off)
            {
                groupTok = " group-off";
            }
            else if (resolvedGrouping == UseGroupingMode::Min2)
            {
                groupTok = " group-min2";
            }
            else if (resolvedGrouping == UseGroupingMode::Always)
            {
                groupTok = " group-on-aligned";
            }
            if (!AppendUCharLiteral(skel, skelCap, &skelLen, groupTok))
            {
                ThrowIcuFailure(scriptContext, U_BUFFER_OVERFLOW_ERROR);
            }

            const bool isAccounting = (styleKind == NumberStyle::Currency &&
                StringEqualsLiteral(cfg->currencySign, _u("accounting")));
            const char* signTok = nullptr;
            if (StringEqualsLiteral(cfg->signDisplay, _u("never")))
            {
                signTok = " sign-never";
            }
            else if (StringEqualsLiteral(cfg->signDisplay, _u("always")))
            {
                signTok = isAccounting ? " sign-accounting-always" : " sign-always";
            }
            else if (StringEqualsLiteral(cfg->signDisplay, _u("exceptZero")))
            {
                signTok = isAccounting ? " sign-accounting-except-zero" : " sign-except-zero";
            }
            else if (StringEqualsLiteral(cfg->signDisplay, _u("negative")))
            {
                signTok = isAccounting ? " sign-accounting-negative" : " sign-negative";
            }
            else
            {
                signTok = isAccounting ? " sign-accounting" : " sign-auto";
            }
            if (!AppendUCharLiteral(skel, skelCap, &skelLen, signTok))
            {
                ThrowIcuFailure(scriptContext, U_BUFFER_OVERFLOW_ERROR);
            }

            if (!IntlModern::AppendDigitAndRoundingSkeleton(cfg->digitOptions, skel, skelCap, &skelLen))
            {
                ThrowIcuFailure(scriptContext, U_BUFFER_OVERFLOW_ERROR);
            }
            cfg->skeletonLen = skelLen;
        }

        // Convert ToIntlMathematicalValue result: either an exact double (NaN/+/-Inf/-0/small number)
        // or a heap/stack ASCII decimal string (for strings & BigInts).
        struct MathValue
        {
            enum class Kind : uint8
            {
                Double = 0,
                Decimal = 1
            };

            Kind kind;
            double numValue;
            char stackDec[256];
            char* heapDec;
            size_t heapCap;
            size_t decLen;
            bool isNegative;
            bool isNaN;
            bool isInfinite;

            MathValue() :
                kind(Kind::Double),
                numValue(0.0),
                heapDec(nullptr),
                heapCap(0),
                decLen(0),
                isNegative(false),
                isNaN(false),
                isInfinite(false)
            {
                stackDec[0] = '\0';
            }

            MathValue(const MathValue&) = delete;
            MathValue& operator=(const MathValue&) = delete;

            ~MathValue()
            {
                if (heapDec != nullptr)
                {
                    NoCheckHeapDeleteArray(heapCap, heapDec);
                    heapDec = nullptr;
                    heapCap = 0;
                }
            }

            const char* DecimalData() const
            {
                return (heapDec != nullptr) ? heapDec : stackDec;
            }

            void SetDouble(double d)
            {
                kind = Kind::Double;
                numValue = d;
                isNaN = NumberUtilities::IsNan(d);
                isInfinite = !isNaN && !NumberUtilities::IsFinite(d);
                isNegative = !isNaN && (signbit(d) != 0);
            }

            bool AllocDecimalBuffer(size_t needBytes, ScriptContext* scriptContext, char** outBuf)
            {
                if (heapDec != nullptr)
                {
                    NoCheckHeapDeleteArray(heapCap, heapDec);
                    heapDec = nullptr;
                    heapCap = 0;
                }
                if (needBytes <= sizeof(stackDec))
                {
                    *outBuf = stackDec;
                    return true;
                }
                heapDec = NoCheckHeapNewArray(char, needBytes);
                if (heapDec == nullptr)
                {
                    JavascriptError::ThrowOutOfMemoryError(scriptContext);
                }
                heapCap = needBytes;
                *outBuf = heapDec;
                return true;
            }

            void MaterializeAsDecimal(ScriptContext* scriptContext)
            {
                if (kind == Kind::Decimal)
                {
                    return;
                }
                const char* lit = nullptr;
                if (isNaN)
                {
                    lit = "NaN";
                }
                else if (isInfinite)
                {
                    lit = isNegative ? "-Infinity" : "Infinity";
                }
                else if (numValue == 0.0 && isNegative)
                {
                    lit = "-0";
                }
                if (lit != nullptr)
                {
                    size_t n = strlen(lit);
                    char* dst = nullptr;
                    AllocDecimalBuffer(n + 1, scriptContext, &dst);
                    js_memcpy_s(dst, n + 1, lit, n + 1);
                    decLen = n;
                    kind = Kind::Decimal;
                    return;
                }

                JavascriptString* s = JavascriptNumber::ToStringRadix10(numValue, scriptContext);
                charcount_t slen = s->GetLength();
                const char16* ssz = s->GetSz();
                char* dst = nullptr;
                AllocDecimalBuffer(static_cast<size_t>(slen) + 1, scriptContext, &dst);
                for (charcount_t i = 0; i < slen; ++i)
                {
                    dst[i] = static_cast<char>(ssz[i]);
                }
                dst[slen] = '\0';
                decLen = slen;
                kind = Kind::Decimal;
            }
        };

        bool IsESWhiteSpaceOrLineTerminator(char16 ch)
        {
            if (ch == _u(' ') || (ch >= _u('\t') && ch <= _u('\r')) || ch == 0x00A0 ||
                ch == 0x1680 || (ch >= 0x2000 && ch <= 0x200A) ||
                ch == 0x2028 || ch == 0x2029 || ch == 0x202F || ch == 0x205F ||
                ch == 0x3000 || ch == 0xFEFF)
            {
                return true;
            }
            return false;
        }

        int DigitValueForRadix(char16 ch, int radix)
        {
            int d = -1;
            if (ch >= _u('0') && ch <= _u('9'))
            {
                d = ch - _u('0');
            }
            else if (ch >= _u('a') && ch <= _u('f'))
            {
                d = 10 + (ch - _u('a'));
            }
            else if (ch >= _u('A') && ch <= _u('F'))
            {
                d = 10 + (ch - _u('A'));
            }
            return (d >= 0 && d < radix) ? d : -1;
        }

        bool IsValidDecimalString(const char16* s, charcount_t len, bool* outHasLeadingPlus, bool* outIsNegative)
        {
            *outHasLeadingPlus = false;
            *outIsNegative = false;
            if (len == 0)
            {
                return false;
            }

            charcount_t pos = 0;
            if (s[pos] == _u('+'))
            {
                *outHasLeadingPlus = true;
                ++pos;
            }
            else if (s[pos] == _u('-'))
            {
                *outIsNegative = true;
                ++pos;
            }

            bool hasIntDigits = false;
            while (pos < len && s[pos] >= _u('0') && s[pos] <= _u('9'))
            {
                hasIntDigits = true;
                ++pos;
            }

            bool hasFracDigits = false;
            if (pos < len && s[pos] == _u('.'))
            {
                ++pos;
                while (pos < len && s[pos] >= _u('0') && s[pos] <= _u('9'))
                {
                    hasFracDigits = true;
                    ++pos;
                }
            }

            if (!hasIntDigits && !hasFracDigits)
            {
                return false;
            }

            if (pos < len && (s[pos] == _u('e') || s[pos] == _u('E')))
            {
                ++pos;
                if (pos < len && (s[pos] == _u('+') || s[pos] == _u('-')))
                {
                    ++pos;
                }
                bool hasExpDigits = false;
                while (pos < len && s[pos] >= _u('0') && s[pos] <= _u('9'))
                {
                    hasExpDigits = true;
                    ++pos;
                }
                if (!hasExpDigits)
                {
                    return false;
                }
            }

            return pos == len;
        }

        struct DecimalStringProperties
        {
            bool isZero;
            int64 adjustedExponent;
        };

        // Analyze an already-validated ASCII decimal string. adjustedExponent
        // is the base-10 exponent of the most significant nonzero digit (for
        // example 1.23e-400 has adjustedExponent -400); parsing saturates on
        // absurdly large exponents so arithmetic cannot overflow.
        DecimalStringProperties AnalyzeValidDecimalString(const char16* s, charcount_t len)
        {
            charcount_t pos = 0;
            if (pos < len && (s[pos] == _u('+') || s[pos] == _u('-')))
            {
                ++pos;
            }

            uint64 digitIndex = 0;
            uint64 integerDigits = 0;
            uint64 firstSignificantIndex = 0;
            bool seenDot = false;
            bool hasNonZero = false;
            while (pos < len && s[pos] != _u('e') && s[pos] != _u('E'))
            {
                if (s[pos] == _u('.'))
                {
                    integerDigits = digitIndex;
                    seenDot = true;
                }
                else if (s[pos] >= _u('0') && s[pos] <= _u('9'))
                {
                    if (!hasNonZero && s[pos] != _u('0'))
                    {
                        hasNonZero = true;
                        firstSignificantIndex = digitIndex;
                    }
                    ++digitIndex;
                }
                ++pos;
            }
            if (!seenDot)
            {
                integerDigits = digitIndex;
            }
            if (!hasNonZero)
            {
                return { true, 0 };
            }

            int64 exponent = 0;
            if (pos < len && (s[pos] == _u('e') || s[pos] == _u('E')))
            {
                ++pos;
                bool negativeExponent = false;
                if (pos < len && (s[pos] == _u('+') || s[pos] == _u('-')))
                {
                    negativeExponent = (s[pos] == _u('-'));
                    ++pos;
                }
                static const int64 kExponentSaturation = 4000000000000000000LL;
                while (pos < len && s[pos] >= _u('0') && s[pos] <= _u('9'))
                {
                    const int64 digit = s[pos] - _u('0');
                    if (exponent <= (kExponentSaturation - digit) / 10)
                    {
                        exponent = exponent * 10 + digit;
                    }
                    else
                    {
                        exponent = kExponentSaturation;
                    }
                    ++pos;
                }
                if (negativeExponent)
                {
                    exponent = -exponent;
                }
            }

            const int64 adjustedExponent =
                exponent + static_cast<int64>(integerDigits) - 1 -
                static_cast<int64>(firstSignificantIndex);
            return { false, adjustedExponent };
        }

        void ToIntlMathematicalValue(Var val, ScriptContext* scriptContext, MathValue* outVal)
        {
            Assert(scriptContext != nullptr && outVal != nullptr);
            Var prim = JavascriptConversion::ToPrimitive<JavascriptHint::HintNumber>(val, scriptContext);

            if (VarIs<JavascriptBigInt>(prim))
            {
                JavascriptString* decStr = VarTo<JavascriptBigInt>(prim)->ToString(scriptContext);
                const char16* sz = decStr->GetSz();
                charcount_t len = decStr->GetLength();
                char* dst = nullptr;
                outVal->AllocDecimalBuffer(static_cast<size_t>(len) + 1, scriptContext, &dst);
                for (charcount_t i = 0; i < len; ++i)
                {
                    dst[i] = static_cast<char>(sz[i]);
                }
                dst[len] = '\0';
                outVal->kind = MathValue::Kind::Decimal;
                outVal->decLen = len;
                outVal->isNaN = false;
                outVal->isInfinite = false;
                outVal->isNegative = (len > 0 && dst[0] == '-');
                return;
            }

            if (VarIs<JavascriptSymbol>(prim))
            {
                JavascriptError::ThrowTypeError(scriptContext, JSERR_NeedNumber);
            }

            if (JavascriptOperators::IsUndefined(prim))
            {
                outVal->SetDouble(std::numeric_limits<double>::quiet_NaN());
                return;
            }
            if (JavascriptOperators::IsNull(prim))
            {
                outVal->SetDouble(0.0);
                return;
            }
            if (JavascriptOperators::GetTypeId(prim) == TypeIds_Boolean)
            {
                outVal->SetDouble(VarTo<JavascriptBoolean>(prim)->GetValue() ? 1.0 : 0.0);
                return;
            }
            if (JavascriptNumber::Is(prim) || TaggedInt::Is(prim))
            {
                outVal->SetDouble(JavascriptConversion::ToNumber(prim, scriptContext));
                return;
            }

            if (VarIs<JavascriptString>(prim))
            {
                JavascriptString* str = VarTo<JavascriptString>(prim);
                const char16* sz = str->GetSz();
                charcount_t len = str->GetLength();

                charcount_t start = 0;
                while (start < len && IsESWhiteSpaceOrLineTerminator(sz[start]))
                {
                    ++start;
                }
                charcount_t end = len;
                while (end > start && IsESWhiteSpaceOrLineTerminator(sz[end - 1]))
                {
                    --end;
                }
                const charcount_t trimmedLen = end - start;
                const char16* ts = sz + start;

                if (trimmedLen == 0)
                {
                    outVal->SetDouble(0.0);
                    return;
                }
                if (trimmedLen == 8 && wmemcmp(ts, _u("Infinity"), 8) == 0)
                {
                    outVal->SetDouble(std::numeric_limits<double>::infinity());
                    return;
                }
                if (trimmedLen == 9 && wmemcmp(ts, _u("+Infinity"), 9) == 0)
                {
                    outVal->SetDouble(std::numeric_limits<double>::infinity());
                    return;
                }
                if (trimmedLen == 9 && wmemcmp(ts, _u("-Infinity"), 9) == 0)
                {
                    outVal->SetDouble(-std::numeric_limits<double>::infinity());
                    return;
                }

                // Check non-decimal integer literal: 0x / 0b / 0o
                if (trimmedLen >= 3 && ts[0] == _u('0'))
                {
                    int radix = 0;
                    if (ts[1] == _u('x') || ts[1] == _u('X'))
                    {
                        radix = 16;
                    }
                    else if (ts[1] == _u('b') || ts[1] == _u('B'))
                    {
                        radix = 2;
                    }
                    else if (ts[1] == _u('o') || ts[1] == _u('O'))
                    {
                        radix = 8;
                    }
                    if (radix != 0)
                    {
                        bool allValid = true;
                        for (charcount_t i = 2; i < trimmedLen; ++i)
                        {
                            if (DigitValueForRadix(ts[i], radix) < 0)
                            {
                                allValid = false;
                                break;
                            }
                        }
                        if (allValid)
                        {
                            JavascriptBigInt* bi = JavascriptBigInt::CreateFromString(ts, trimmedLen, scriptContext);
                            if (bi == nullptr)
                            {
                                outVal->SetDouble(std::numeric_limits<double>::quiet_NaN());
                                return;
                            }
                            JavascriptString* decStr = bi->ToString(scriptContext);
                            const char16* dsz = decStr->GetSz();
                            charcount_t dlen = decStr->GetLength();
                            char* dst = nullptr;
                            outVal->AllocDecimalBuffer(static_cast<size_t>(dlen) + 1, scriptContext, &dst);
                            for (charcount_t i = 0; i < dlen; ++i)
                            {
                                dst[i] = static_cast<char>(dsz[i]);
                            }
                            dst[dlen] = '\0';
                            outVal->kind = MathValue::Kind::Decimal;
                            outVal->decLen = dlen;
                            outVal->isNaN = false;
                            outVal->isInfinite = false;
                            outVal->isNegative = false;
                            return;
                        }
                        outVal->SetDouble(std::numeric_limits<double>::quiet_NaN());
                        return;
                    }
                }

                bool hasPlus = false;
                bool isNeg = false;
                if (IsValidDecimalString(ts, trimmedLen, &hasPlus, &isNeg))
                {
                    // ECMA-402 ToIntlMathematicalValue applies RoundMVResult to
                    // string Mathematical Values. Overflow to +/-infinity and true
                    // zero are returned as Numbers, avoiding unbounded decimal
                    // expansion and ICU range failures. Nonzero values that merely
                    // underflow IEEE-754 double are kept as decimal strings while
                    // their effective exponent is within ICU's supported range, so
                    // scientific notation preserves them like Node/V8 does.
                    const DecimalStringProperties props = AnalyzeValidDecimalString(ts, trimmedLen);
                    if (props.isZero)
                    {
                        outVal->SetDouble(isNeg ? -0.0 : 0.0);
                        return;
                    }
                    double rounded = JavascriptConversion::ToNumber(prim, scriptContext);
                    if (std::isinf(rounded))
                    {
                        outVal->SetDouble(rounded);
                        return;
                    }
                    if (props.adjustedExponent < -999999999LL || props.adjustedExponent > 999999999LL)
                    {
                        if (props.adjustedExponent < 0)
                        {
                            outVal->SetDouble(isNeg ? -0.0 : 0.0);
                        }
                        else
                        {
                            outVal->SetDouble(isNeg
                                ? -std::numeric_limits<double>::infinity()
                                : std::numeric_limits<double>::infinity());
                        }
                        return;
                    }

                    const charcount_t copyStart = hasPlus ? 1 : 0;
                    const charcount_t copyLen = trimmedLen - copyStart;
                    char* dst = nullptr;
                    outVal->AllocDecimalBuffer(static_cast<size_t>(copyLen) + 1, scriptContext, &dst);
                    for (charcount_t i = 0; i < copyLen; ++i)
                    {
                        dst[i] = static_cast<char>(ts[copyStart + i]);
                    }
                    dst[copyLen] = '\0';
                    outVal->kind = MathValue::Kind::Decimal;
                    outVal->decLen = copyLen;
                    outVal->isNaN = false;
                    outVal->isInfinite = false;
                    outVal->isNegative = isNeg;
                    return;
                }

                outVal->SetDouble(std::numeric_limits<double>::quiet_NaN());
                return;
            }

            outVal->SetDouble(JavascriptConversion::ToNumber(prim, scriptContext));
        }

        const char* MapIcuNumberFieldToPartType(
            int32_t icuField,
            NumberStyle styleKind,
            UChar firstChar,
            bool isNaN,
            bool isInfinite,
            bool isNegative)
        {
            switch (icuField)
            {
                case UNUM_INTEGER_FIELD:
                    if (isNaN)
                    {
                        return "nan";
                    }
                    if (isInfinite)
                    {
                        return "infinity";
                    }
                    return "integer";
                case UNUM_FRACTION_FIELD:
                    return "fraction";
                case UNUM_DECIMAL_SEPARATOR_FIELD:
                    return "decimal";
                case UNUM_GROUPING_SEPARATOR_FIELD:
                    return "group";
                case UNUM_EXPONENT_SYMBOL_FIELD:
                    return "exponentSeparator";
                case UNUM_EXPONENT_SIGN_FIELD:
                    return "exponentMinusSign";
                case UNUM_EXPONENT_FIELD:
                    return "exponentInteger";
                case UNUM_CURRENCY_FIELD:
                    return "currency";
                case UNUM_PERCENT_FIELD:
                    return (styleKind == NumberStyle::Unit) ? "unit" : "percentSign";
                case UNUM_PERMILL_FIELD:
                    return "perMille";
                case UNUM_SIGN_FIELD:
                    if (firstChar == u'+')
                    {
                        return "plusSign";
                    }
                    if (firstChar == u'-' || firstChar == 0x2212)
                    {
                        return "minusSign";
                    }
                    return isNegative ? "minusSign" : "plusSign";
                case UNUM_MEASURE_UNIT_FIELD:
                    return "unit";
                case UNUM_COMPACT_FIELD:
                    return "compact";
                case UNUM_APPROXIMATELY_SIGN_FIELD:
                    return "approximatelySign";
                default:
                    return "literal";
            }
        }

        struct FormattedFieldSpan
        {
            int32_t category;
            int32_t field;
            int32_t begin;
            int32_t end;
        };

        void AppendInt32SortedUnique(JsUtil::List<int32_t, ArenaAllocator>* boundaries, int32_t val)
        {
            int count = boundaries->Count();
            for (int i = 0; i < count; ++i)
            {
                int32_t cur = boundaries->Item(i);
                if (cur == val)
                {
                    return;
                }
                if (cur > val)
                {
                    boundaries->Add(0);
                    for (int j = count; j > i; --j)
                    {
                        boundaries->Item(j, boundaries->Item(j - 1));
                    }
                    boundaries->Item(i, val);
                    return;
                }
            }
            boundaries->Add(val);
        }

        UFormattedNumber* EnsureFormattedNumber(IntlNumberFormatState* state, ScriptContext* scriptContext)
        {
            UFormattedNumber* formatted = state->GetCachedFormattedNumber();
            if (formatted == nullptr)
            {
                UErrorCode status = U_ZERO_ERROR;
                formatted = unumf_openResult(&status);
                if (ICU_FAILURE(status) || formatted == nullptr)
                {
                    if (formatted != nullptr)
                    {
                        unumf_closeResult(formatted);
                    }
                    ThrowIcuFailure(scriptContext, status);
                }
                state->SetCachedFormattedNumber(formatted);
            }
            return formatted;
        }

        JavascriptString* FormatSingleToString(
            UNumberFormatter* nf,
            UFormattedNumber* reusableFormatted,
            const MathValue& val,
            ScriptContext* scriptContext)
        {
            UErrorCode status = U_ZERO_ERROR;
            PlatformAgnostic::ICUHelpers::ScopedUFormattedNumber localFormatted(
                reusableFormatted == nullptr ? unumf_openResult(&status) : nullptr);
            UFormattedNumber* formatted = reusableFormatted != nullptr
                ? reusableFormatted
                : static_cast<UFormattedNumber*>(localFormatted);
            if (ICU_FAILURE(status) || formatted == nullptr)
            {
                ThrowIcuFailure(scriptContext, status);
            }

            if (val.kind == MathValue::Kind::Decimal)
            {
                unumf_formatDecimal(nf, val.DecimalData(), static_cast<int32_t>(val.decLen), formatted, &status);
            }
            else
            {
                unumf_formatDouble(nf, val.numValue, formatted, &status);
            }
            if (ICU_FAILURE(status))
            {
                ThrowIcuFailure(scriptContext, status);
            }

            const UFormattedValue* fv = unumf_resultAsValue(formatted, &status);
            if (ICU_FAILURE(status) || fv == nullptr)
            {
                ThrowIcuFailure(scriptContext, status);
            }

            int32_t strLen = 0;
            const UChar* str = ufmtval_getString(fv, &strLen, &status);
            if (ICU_FAILURE(status) || str == nullptr)
            {
                ThrowIcuFailure(scriptContext, status);
            }

            return IntlModern::CreateUtf16String(str, strLen, scriptContext);
        }

        JavascriptArray* PartitionFormattedValueParts(
            const UFormattedValue* fv,
            NumberStyle styleKind,
            bool isRange,
            const MathValue& x,
            const MathValue& y,
            ScriptContext* scriptContext)
        {
            UErrorCode status = U_ZERO_ERROR;
            int32_t strLen = 0;
            const UChar* str = ufmtval_getString(fv, &strLen, &status);
            if (ICU_FAILURE(status) || str == nullptr)
            {
                ThrowIcuFailure(scriptContext, status);
            }

            JavascriptLibrary* library = scriptContext->GetLibrary();
            JavascriptArray* parts = library->CreateArray(0);
            if (strLen == 0)
            {
                return parts;
            }

            ArenaAllocator arena(_u("IntlNumberParts"), scriptContext->GetThreadContext()->GetPageAllocator(), Throw::OutOfMemory);
            JsUtil::List<FormattedFieldSpan, ArenaAllocator>* numSpans =
                JsUtil::List<FormattedFieldSpan, ArenaAllocator>::New(&arena, 16);
            JsUtil::List<FormattedFieldSpan, ArenaAllocator>* rangeSpans =
                JsUtil::List<FormattedFieldSpan, ArenaAllocator>::New(&arena, 4);
            JsUtil::List<int32_t, ArenaAllocator>* boundaries =
                JsUtil::List<int32_t, ArenaAllocator>::New(&arena, 32);

            boundaries->Add(0);
            AppendInt32SortedUnique(boundaries, strLen);

            PlatformAgnostic::ICUHelpers::ScopedUConstrainedFieldPosition cfpos(ucfpos_open(&status));
            if (ICU_FAILURE(status) || cfpos == nullptr)
            {
                ThrowIcuFailure(scriptContext, status);
            }

            while (ufmtval_nextPosition(fv, cfpos, &status))
            {
                if (ICU_FAILURE(status))
                {
                    ThrowIcuFailure(scriptContext, status);
                }
                int32_t cat = ucfpos_getCategory(cfpos, &status);
                int32_t fld = ucfpos_getField(cfpos, &status);
                int32_t beg = 0;
                int32_t end = 0;
                ucfpos_getIndexes(cfpos, &beg, &end, &status);
                if (ICU_FAILURE(status))
                {
                    ThrowIcuFailure(scriptContext, status);
                }
                if (beg >= end || beg < 0 || end > strLen)
                {
                    continue;
                }

                FormattedFieldSpan span = { cat, fld, beg, end };
                if (cat == UFIELD_CATEGORY_NUMBER)
                {
                    numSpans->Add(span);
                    AppendInt32SortedUnique(boundaries, beg);
                    AppendInt32SortedUnique(boundaries, end);
                }
                else if (isRange && cat == UFIELD_CATEGORY_NUMBER_RANGE_SPAN)
                {
                    rangeSpans->Add(span);
                    AppendInt32SortedUnique(boundaries, beg);
                    AppendInt32SortedUnique(boundaries, end);
                }
            }
            if (ICU_FAILURE(status))
            {
                ThrowIcuFailure(scriptContext, status);
            }

            PropertyId sourcePid = isRange
                ? scriptContext->GetOrAddPropertyIdTracked(_u("source"), 6)
                : Constants::NoProperty;

            uint32 partIdx = 0;
            const uint32 bCount = boundaries->Count();
            for (uint32 i = 0; i + 1 < bCount; ++i)
            {
                int32_t b = boundaries->Item(i);
                int32_t e = boundaries->Item(i + 1);
                if (b >= e)
                {
                    continue;
                }

                int32_t rangeSrc = -1; // -1 = shared, 0 = startRange, 1 = endRange
                if (isRange)
                {
                    const uint32 rCount = rangeSpans->Count();
                    for (uint32 j = 0; j < rCount; ++j)
                    {
                        const FormattedFieldSpan& rs = rangeSpans->Item(j);
                        if (rs.begin <= b && e <= rs.end)
                        {
                            rangeSrc = rs.field;
                            break;
                        }
                    }
                }

                bool hasField = false;
                int32_t bestField = -1;
                int32_t bestLen = strLen + 1;
                const uint32 nCount = numSpans->Count();
                for (uint32 j = 0; j < nCount; ++j)
                {
                    const FormattedFieldSpan& ns = numSpans->Item(j);
                    if (ns.begin <= b && e <= ns.end)
                    {
                        int32_t spanLen = ns.end - ns.begin;
                        if (!hasField || spanLen <= bestLen)
                        {
                            hasField = true;
                            bestField = ns.field;
                            bestLen = spanLen;
                        }
                    }
                }

                bool isNaN = false;
                bool isInf = false;
                bool isNeg = false;
                if (!isRange || rangeSrc == 0)
                {
                    isNaN = x.isNaN;
                    isInf = x.isInfinite;
                    isNeg = x.isNegative;
                }
                else if (rangeSrc == 1)
                {
                    isNaN = y.isNaN;
                    isInf = y.isInfinite;
                    isNeg = y.isNegative;
                }
                else
                {
                    isNaN = x.isNaN && y.isNaN;
                    isInf = x.isInfinite && y.isInfinite;
                    isNeg = x.isNegative && y.isNegative;
                }

                const char* partType = hasField
                    ? MapIcuNumberFieldToPartType(bestField, styleKind, str[b], isNaN, isInf, isNeg)
                    : "literal";

                DynamicObject* item = IntlModern::CreatePlainDataObject(scriptContext);
                IntlModern::SetDataProperty(
                    item, PropertyIds::type, IntlModern::CreateAsciiString(partType, scriptContext));
                IntlModern::SetDataProperty(
                    item, PropertyIds::value, IntlModern::CreateUtf16String(str + b, e - b, scriptContext));
                if (isRange)
                {
                    const char* srcName = "shared";
                    if (rangeSrc == 0)
                    {
                        srcName = "startRange";
                    }
                    else if (rangeSrc == 1)
                    {
                        srcName = "endRange";
                    }
                    IntlModern::SetDataProperty(
                        item, sourcePid, IntlModern::CreateAsciiString(srcName, scriptContext));
                }

                parts->DirectSetItemAt(partIdx++, item);
            }

            return parts;
        }

        IntlNumberFormatState* CreateNumberFormatState(
            Var localesArg,
            Var optionsArg,
            ScriptContext* scriptContext)
        {
            ResolvedNumberFormatConfig cfg;
            ResolveNumberFormatConfig(localesArg, optionsArg, scriptContext, &cfg);

            UErrorCode status = U_ZERO_ERROR;
            UNumberFormatter* nf = unumf_openForSkeletonAndLocale(
                cfg.skeleton, static_cast<int32_t>(cfg.skeletonLen), cfg.icuLocale, &status);
            if (ICU_FAILURE(status) || nf == nullptr)
            {
                if (nf != nullptr)
                {
                    unumf_close(nf);
                }
                ThrowIcuFailure(scriptContext, status);
            }

            UNumberRangeFormatter* nrf = nullptr;
            IntlNumberFormatState* state = nullptr;
            try
            {
                status = U_ZERO_ERROR;
                nrf = unumrf_openForSkeletonWithCollapseAndIdentityFallback(
                    cfg.skeleton,
                    static_cast<int32_t>(cfg.skeletonLen),
                    UNUM_RANGE_COLLAPSE_AUTO,
                    UNUM_IDENTITY_FALLBACK_APPROXIMATELY,
                    cfg.icuLocale,
                    nullptr,
                    &status);
                if (ICU_FAILURE(status) || nrf == nullptr)
                {
                    ThrowIcuFailure(scriptContext, status);
                }

                JavascriptString* resolvedLocale = IntlModern::CreateAsciiString(
                    cfg.resolvedLocaleTag, cfg.resolvedLocaleLen, scriptContext);
                JavascriptString* resolvedNu = IntlModern::CreateAsciiString(cfg.resolvedNu, scriptContext);

                state = IntlNumberFormatState::New(
                    scriptContext->GetRecycler(),
                    nf,
                    nrf,
                    resolvedLocale,
                    resolvedNu,
                    cfg.style,
                    cfg.currency,
                    cfg.currencyDisplay,
                    cfg.currencySign,
                    cfg.unit,
                    cfg.unitDisplay,
                    cfg.notation,
                    cfg.compactDisplay,
                    cfg.signDisplay,
                    cfg.digitOptions,
                    cfg.useGrouping,
                    cfg.styleKind);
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
                throw;
            }

            return state;
        }

        IntlNumberFormatState* UnwrapNumberFormat(
            Var receiver,
            ScriptContext* scriptContext,
            const char16* methodName)
        {
            IntlNumberFormatState* direct = IntlModern::TryGetState<IntlNumberFormatState>(
                receiver, IntlModern::IntlModernKind::NumberFormat);
            if (direct != nullptr)
            {
                return direct;
            }

            JavascriptLibrary* library = scriptContext->GetLibrary();
            if (JavascriptOperators::IsObject(receiver) &&
                IntlModern::OrdinaryHasInstanceWithoutSymbol(
                    library->GetIntlNumberFormatPrototype(), receiver, scriptContext))
            {
                JavascriptSymbol* fallbackSym = library->GetOrCreateIntlFallbackSymbol();
                PropertyId symPid = fallbackSym->GetValue()->GetPropertyId();
                Var unwrapped = JavascriptOperators::GetProperty(
                    VarTo<RecyclableObject>(receiver), symPid, scriptContext);
                IntlNumberFormatState* fallbackState = IntlModern::TryGetState<IntlNumberFormatState>(
                    unwrapped, IntlModern::IntlModernKind::NumberFormat);
                if (fallbackState != nullptr)
                {
                    return fallbackState;
                }
            }

            IntlModern::ThrowInvalidReceiverTypeError(scriptContext, methodName);
        }

        const UFormattedValue* FormatRangeValue(
            IntlNumberFormatState* state,
            MathValue& x,
            MathValue& y,
            PlatformAgnostic::ICUHelpers::ScopedUFormattedNumberRange& formattedRange,
            ScriptContext* scriptContext)
        {
            UErrorCode status = U_ZERO_ERROR;
            if (x.kind == MathValue::Kind::Double && y.kind == MathValue::Kind::Double)
            {
                unumrf_formatDoubleRange(state->GetRangeFormatter(), x.numValue, y.numValue, formattedRange, &status);
            }
            else
            {
                x.MaterializeAsDecimal(scriptContext);
                y.MaterializeAsDecimal(scriptContext);
                unumrf_formatDecimalRange(
                    state->GetRangeFormatter(),
                    x.DecimalData(),
                    static_cast<int32_t>(x.decLen),
                    y.DecimalData(),
                    static_cast<int32_t>(y.decLen),
                    formattedRange,
                    &status);
            }
            if (ICU_FAILURE(status))
            {
                ThrowIcuFailure(scriptContext, status);
            }

            const UFormattedValue* fv = unumrf_resultAsValue(formattedRange, &status);
            if (ICU_FAILURE(status) || fv == nullptr)
            {
                ThrowIcuFailure(scriptContext, status);
            }
            return fv;
        }
    } // namespace

    void IntlNumberFormat::Initialize(JavascriptLibrary* library, DynamicObject* intlObject)
    {
        Assert(library != nullptr && intlObject != nullptr);
        if (JavascriptOperators::HasProperty(intlObject, PropertyIds::NumberFormat))
        {
            intlObject->DeleteProperty(PropertyIds::NumberFormat, PropertyOperation_None);
        }

        RuntimeFunction* ctor = nullptr;
        DynamicObject* proto = IntlModern::RegisterIntlClass(
            library,
            intlObject,
            _u("NumberFormat"),
            &EntryInfo::NewInstance,
            0,
            _u("Intl.NumberFormat"),
            nullptr,
            &ctor);

        library->SetIntlNumberFormatPrototype(proto);

        IntlModern::AddIntlMethod(library, ctor, _u("supportedLocalesOf"), &EntryInfo::SupportedLocalesOf, 1);
        IntlModern::AddIntlGetter(library, proto, _u("format"), &EntryInfo::GetFormat);
        IntlModern::AddIntlMethod(library, proto, _u("formatToParts"), &EntryInfo::FormatToParts, 1);
        IntlModern::AddIntlMethod(library, proto, _u("formatRange"), &EntryInfo::FormatRange, 2);
        IntlModern::AddIntlMethod(library, proto, _u("formatRangeToParts"), &EntryInfo::FormatRangeToParts, 2);
        IntlModern::AddIntlMethod(library, proto, _u("resolvedOptions"), &EntryInfo::ResolvedOptions, 0);
    }

    JavascriptString* IntlNumberFormat::FormatNumber(
        double value,
        Var locales,
        Var options,
        ScriptContext* scriptContext)
    {
        Assert(scriptContext != nullptr);
        ResolvedNumberFormatConfig cfg;
        ResolveNumberFormatConfig(locales, options, scriptContext, &cfg);

        UErrorCode status = U_ZERO_ERROR;
        PlatformAgnostic::ICUHelpers::ScopedUNumberFormatter nf(
            unumf_openForSkeletonAndLocale(cfg.skeleton, static_cast<int32_t>(cfg.skeletonLen), cfg.icuLocale, &status));
        if (ICU_FAILURE(status) || nf == nullptr)
        {
            ThrowIcuFailure(scriptContext, status);
        }

        MathValue mv;
        mv.SetDouble(value);
        return FormatSingleToString(nf, nullptr, mv, scriptContext);
    }

    JavascriptString* IntlNumberFormat::FormatBigInt(
        JavascriptBigInt* bigint,
        Var locales,
        Var options,
        ScriptContext* scriptContext)
    {
        Assert(bigint != nullptr && scriptContext != nullptr);
        ResolvedNumberFormatConfig cfg;
        ResolveNumberFormatConfig(locales, options, scriptContext, &cfg);

        UErrorCode status = U_ZERO_ERROR;
        PlatformAgnostic::ICUHelpers::ScopedUNumberFormatter nf(
            unumf_openForSkeletonAndLocale(cfg.skeleton, static_cast<int32_t>(cfg.skeletonLen), cfg.icuLocale, &status));
        if (ICU_FAILURE(status) || nf == nullptr)
        {
            ThrowIcuFailure(scriptContext, status);
        }

        MathValue mv;
        ToIntlMathematicalValue(bigint, scriptContext, &mv);
        return FormatSingleToString(nf, nullptr, mv, scriptContext);
    }

    Var IntlNumberFormat::EntryNewInstance(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Intl.NumberFormat"));

        const bool isConstruct = ((callInfo.Flags & CallFlags_New) != 0);
        Var newTarget = (isConstruct && args.HasNewTarget())
            ? args.GetNewTarget()
            : function;
        if (newTarget == nullptr || JavascriptOperators::IsUndefined(newTarget))
        {
            newTarget = function;
        }

        Var undefined = scriptContext->GetLibrary()->GetUndefined();
        Var locales = args.Info.Count > 1 ? args[1] : undefined;
        Var optionsArg = args.Info.Count > 2 ? args[2] : undefined;

        DynamicObject* nfObj = IntlModern::OrdinaryCreateFromConstructor(
            newTarget, scriptContext, &JavascriptLibrary::GetIntlNumberFormatPrototype);

        IntlNumberFormatState* state = CreateNumberFormatState(locales, optionsArg, scriptContext);
        if (!IntlModern::SetState(nfObj, state))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_DefineProperty_NotExtensible, _u("Intl.NumberFormat"));
        }

        // ChainNumberFormat for legacy Intl.NumberFormat.call(this) pattern.
        JavascriptLibrary* library = scriptContext->GetLibrary();
        if (!isConstruct &&
            args.Info.Count > 0 &&
            args[0] != nullptr &&
            JavascriptOperators::IsObject(args[0]) &&
            IntlModern::OrdinaryHasInstanceWithoutSymbol(
                library->GetIntlNumberFormatPrototype(), args[0], scriptContext))
        {
            RecyclableObject* thisObj = VarTo<RecyclableObject>(args[0]);
            JavascriptSymbol* fallbackSym = library->GetOrCreateIntlFallbackSymbol();
            PropertyId symPid = fallbackSym->GetValue()->GetPropertyId();

            PropertyDescriptor desc;
            desc.SetValue(nfObj);
            desc.SetWritable(false);
            desc.SetEnumerable(false);
            desc.SetConfigurable(false);
            JavascriptOperators::DefineOwnPropertyDescriptor(
                thisObj, symPid, desc, true, scriptContext, PropertyOperation_StrictMode);
            return thisObj;
        }

        return nfObj;
    }

    Var IntlNumberFormat::EntrySupportedLocalesOf(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Intl.NumberFormat.supportedLocalesOf"));
        Assert(!(callInfo.Flags & CallFlags_New));

        Var undefined = scriptContext->GetLibrary()->GetUndefined();
        Var locales = args.Info.Count > 1 ? args[1] : undefined;
        Var options = args.Info.Count > 2 ? args[2] : undefined;
        return IntlModern::SupportedLocales(IntlModern::IntlModernKind::NumberFormat, locales, options, scriptContext);
    }

    Var IntlNumberFormat::EntryGetFormat(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get format"));
        Assert(!(callInfo.Flags & CallFlags_New));

        Var receiver = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
        IntlNumberFormatState* state = UnwrapNumberFormat(
            receiver, scriptContext, _u("Intl.NumberFormat.prototype.format"));

        RuntimeFunction* bound = state->GetBoundFormat();
        if (bound == nullptr)
        {
            bound = IntlModern::CreateBoundIntlFunction(
                scriptContext->GetLibrary(),
                &EntryInfo::BoundFormat,
                1,
                state);
            state->SetBoundFormat(bound);
        }
        return CrossSite::MarshalVar(scriptContext, bound);
    }

    Var IntlNumberFormat::EntryBoundFormat(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Intl.NumberFormat.prototype.format"));
        Assert(!(callInfo.Flags & CallFlags_New));

        IntlNumberFormatState* state = IntlModern::TryGetBoundTarget<IntlNumberFormatState>(
            function, IntlModern::IntlModernKind::NumberFormat);
        if (state == nullptr)
        {
            IntlModern::ThrowInvalidReceiverTypeError(scriptContext, _u("Intl.NumberFormat.prototype.format"));
        }

        Var val = args.Info.Count > 1 ? args[1] : scriptContext->GetLibrary()->GetUndefined();
        MathValue mv;
        ToIntlMathematicalValue(val, scriptContext, &mv);

        // Reacquire live UNumberFormatter* after user-visible coercion.
        UNumberFormatter* nf = (state->IsValidState()) ? state->GetNumberFormatter() : nullptr;
        if (nf == nullptr)
        {
            IntlModern::ThrowInvalidReceiverTypeError(scriptContext, _u("Intl.NumberFormat.prototype.format"));
        }

        return FormatSingleToString(nf, EnsureFormattedNumber(state, scriptContext), mv, scriptContext);
    }

    Var IntlNumberFormat::EntryFormatToParts(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Intl.NumberFormat.prototype.formatToParts"));
        Assert(!(callInfo.Flags & CallFlags_New));

        Var receiver = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
        IntlNumberFormatState* state = IntlModern::RequireState<IntlNumberFormatState>(
            receiver, IntlModern::IntlModernKind::NumberFormat, scriptContext, _u("Intl.NumberFormat.prototype.formatToParts"));

        Var val = args.Info.Count > 1 ? args[1] : scriptContext->GetLibrary()->GetUndefined();
        MathValue mv;
        ToIntlMathematicalValue(val, scriptContext, &mv);

        UNumberFormatter* nf = (state->IsValidState()) ? state->GetNumberFormatter() : nullptr;
        if (nf == nullptr)
        {
            IntlModern::ThrowInvalidReceiverTypeError(scriptContext, _u("Intl.NumberFormat.prototype.formatToParts"));
        }

        UErrorCode status = U_ZERO_ERROR;
        UFormattedNumber* formatted = EnsureFormattedNumber(state, scriptContext);

        if (mv.kind == MathValue::Kind::Decimal)
        {
            unumf_formatDecimal(nf, mv.DecimalData(), static_cast<int32_t>(mv.decLen), formatted, &status);
        }
        else
        {
            unumf_formatDouble(nf, mv.numValue, formatted, &status);
        }
        if (ICU_FAILURE(status))
        {
            ThrowIcuFailure(scriptContext, status);
        }

        const UFormattedValue* fv = unumf_resultAsValue(formatted, &status);
        if (ICU_FAILURE(status) || fv == nullptr)
        {
            ThrowIcuFailure(scriptContext, status);
        }

        MathValue unusedY;
        return PartitionFormattedValueParts(fv, state->GetStyleKind(), false, mv, unusedY, scriptContext);
    }

    Var IntlNumberFormat::EntryFormatRange(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Intl.NumberFormat.prototype.formatRange"));
        Assert(!(callInfo.Flags & CallFlags_New));

        Var receiver = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
        IntlNumberFormatState* state = IntlModern::RequireState<IntlNumberFormatState>(
            receiver, IntlModern::IntlModernKind::NumberFormat, scriptContext, _u("Intl.NumberFormat.prototype.formatRange"));

        if (args.Info.Count <= 1 || JavascriptOperators::IsUndefined(args[1]) ||
            args.Info.Count <= 2 || JavascriptOperators::IsUndefined(args[2]))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_Invalid, _u("Intl.NumberFormat.prototype.formatRange"));
        }

        MathValue x;
        ToIntlMathematicalValue(args[1], scriptContext, &x);
        MathValue y;
        ToIntlMathematicalValue(args[2], scriptContext, &y);

        if (x.isNaN || y.isNaN)
        {
            IntlModern::ThrowRangeErrorMessage(scriptContext, _u("Intl.NumberFormat.prototype.formatRange: argument is NaN"));
        }

        if (!state->IsValidState() || state->GetRangeFormatter() == nullptr)
        {
            IntlModern::ThrowInvalidReceiverTypeError(scriptContext, _u("Intl.NumberFormat.prototype.formatRange"));
        }

        UErrorCode status = U_ZERO_ERROR;
        PlatformAgnostic::ICUHelpers::ScopedUFormattedNumberRange formattedRange(unumrf_openResult(&status));
        if (ICU_FAILURE(status) || formattedRange == nullptr)
        {
            ThrowIcuFailure(scriptContext, status);
        }

        const UFormattedValue* fv = FormatRangeValue(state, x, y, formattedRange, scriptContext);
        int32_t strLen = 0;
        const UChar* str = ufmtval_getString(fv, &strLen, &status);
        if (ICU_FAILURE(status) || str == nullptr)
        {
            ThrowIcuFailure(scriptContext, status);
        }
        return IntlModern::CreateUtf16String(str, strLen, scriptContext);
    }

    Var IntlNumberFormat::EntryFormatRangeToParts(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Intl.NumberFormat.prototype.formatRangeToParts"));
        Assert(!(callInfo.Flags & CallFlags_New));

        Var receiver = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
        IntlNumberFormatState* state = IntlModern::RequireState<IntlNumberFormatState>(
            receiver, IntlModern::IntlModernKind::NumberFormat, scriptContext, _u("Intl.NumberFormat.prototype.formatRangeToParts"));

        if (args.Info.Count <= 1 || JavascriptOperators::IsUndefined(args[1]) ||
            args.Info.Count <= 2 || JavascriptOperators::IsUndefined(args[2]))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_Invalid, _u("Intl.NumberFormat.prototype.formatRangeToParts"));
        }

        MathValue x;
        ToIntlMathematicalValue(args[1], scriptContext, &x);
        MathValue y;
        ToIntlMathematicalValue(args[2], scriptContext, &y);

        if (x.isNaN || y.isNaN)
        {
            IntlModern::ThrowRangeErrorMessage(scriptContext, _u("Intl.NumberFormat.prototype.formatRangeToParts: argument is NaN"));
        }

        if (!state->IsValidState() || state->GetRangeFormatter() == nullptr)
        {
            IntlModern::ThrowInvalidReceiverTypeError(scriptContext, _u("Intl.NumberFormat.prototype.formatRangeToParts"));
        }

        UErrorCode status = U_ZERO_ERROR;
        PlatformAgnostic::ICUHelpers::ScopedUFormattedNumberRange formattedRange(unumrf_openResult(&status));
        if (ICU_FAILURE(status) || formattedRange == nullptr)
        {
            ThrowIcuFailure(scriptContext, status);
        }

        const UFormattedValue* fv = FormatRangeValue(state, x, y, formattedRange, scriptContext);
        return PartitionFormattedValueParts(fv, state->GetStyleKind(), true, x, y, scriptContext);
    }

    Var IntlNumberFormat::EntryResolvedOptions(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Intl.NumberFormat.prototype.resolvedOptions"));
        Assert(!(callInfo.Flags & CallFlags_New));

        Var receiver = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
        IntlNumberFormatState* state = UnwrapNumberFormat(
            receiver, scriptContext, _u("Intl.NumberFormat.prototype.resolvedOptions"));

        JavascriptLibrary* library = scriptContext->GetLibrary();
        DynamicObject* result = IntlModern::CreatePlainDataObject(scriptContext);
        const IntlModern::NumberDigitOptions& d = state->GetDigitOptions();

        IntlModern::SetDataProperty(result, PropertyIds::locale, state->GetLocale());
        IntlModern::SetDataProperty(result, PropertyIds::numberingSystem, state->GetNumberingSystem());
        IntlModern::SetDataProperty(result, _u("style"), state->GetStyle(), scriptContext);

        if (state->GetStyleKind() == NumberStyle::Currency)
        {
            IntlModern::SetDataProperty(result, PropertyIds::currency, state->GetCurrency());
            IntlModern::SetDataProperty(result, PropertyIds::currencyDisplay, state->GetCurrencyDisplay());
            IntlModern::SetDataProperty(result, _u("currencySign"), state->GetCurrencySign(), scriptContext);
        }
        else if (state->GetStyleKind() == NumberStyle::Unit)
        {
            IntlModern::SetDataProperty(result, _u("unit"), state->GetUnit(), scriptContext);
            IntlModern::SetDataProperty(result, _u("unitDisplay"), state->GetUnitDisplay(), scriptContext);
        }

        IntlModern::SetDataProperty(
            result, PropertyIds::minimumIntegerDigits, TaggedInt::ToVarUnchecked(d.minimumIntegerDigits));

        if (d.hasFractionDigits)
        {
            IntlModern::SetDataProperty(
                result, PropertyIds::minimumFractionDigits, TaggedInt::ToVarUnchecked(d.minimumFractionDigits));
            IntlModern::SetDataProperty(
                result, PropertyIds::maximumFractionDigits, TaggedInt::ToVarUnchecked(d.maximumFractionDigits));
        }

        if (d.hasSignificantDigits)
        {
            IntlModern::SetDataProperty(
                result, PropertyIds::minimumSignificantDigits, TaggedInt::ToVarUnchecked(d.minimumSignificantDigits));
            IntlModern::SetDataProperty(
                result, PropertyIds::maximumSignificantDigits, TaggedInt::ToVarUnchecked(d.maximumSignificantDigits));
        }

        Var ugVal = library->GetFalse();
        if (state->GetUseGrouping() == UseGroupingMode::Min2)
        {
            ugVal = IntlModern::CreateAsciiString("min2", 4, scriptContext);
        }
        else if (state->GetUseGrouping() == UseGroupingMode::Auto)
        {
            ugVal = IntlModern::CreateAsciiString("auto", 4, scriptContext);
        }
        else if (state->GetUseGrouping() == UseGroupingMode::Always)
        {
            ugVal = IntlModern::CreateAsciiString("always", 6, scriptContext);
        }
        IntlModern::SetDataProperty(result, PropertyIds::useGrouping, ugVal);

        IntlModern::SetDataProperty(result, _u("notation"), state->GetNotation(), scriptContext);
        if (state->GetCompactDisplay() != nullptr)
        {
            IntlModern::SetDataProperty(result, _u("compactDisplay"), state->GetCompactDisplay(), scriptContext);
        }
        IntlModern::SetDataProperty(result, _u("signDisplay"), state->GetSignDisplay(), scriptContext);

        IntlModern::SetDataProperty(
            result, _u("roundingIncrement"), TaggedInt::ToVarUnchecked(d.roundingIncrement), scriptContext);
        IntlModern::SetDataProperty(
            result,
            _u("roundingMode"),
            JavascriptString::NewCopySz(IntlModern::GetRoundingModeName(d.roundingMode), scriptContext),
            scriptContext);
        IntlModern::SetDataProperty(
            result,
            _u("roundingPriority"),
            JavascriptString::NewCopySz(IntlModern::GetRoundingPriorityName(d.roundingType), scriptContext),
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
