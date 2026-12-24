//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#include "RuntimeLibraryPch.h"
#include "Library/IntlModernShared.h"
#include "Library/IntlDateTimeFormat.h"
#include "Library/JavascriptDate.h"
#include "Library/TemporalInstant.h"
#include "Library/TemporalPlainDate.h"
#include "Library/TemporalZonedDateTime.h"
#include <cmath>
#include <limits>

#ifdef INTL_ICU

// Ownership record (doc/memory-management.md section 3):
//
// Resource / creation call:   UDateFormat* from udat_open (eagerly created in EntryNewInstance ->
//                             CreateDateTimeFormatState); lazy UDateIntervalFormat* from
//                             udtitvfmt_open (created on first formatRange / formatRangeToParts in
//                             EnsureRangeFormatter); lazy per-Temporal-kind UDateFormat*
//                             (temporalDateFormats[6]) and UDateIntervalFormat*
//                             (temporalRangeFormats[6]) caches on IntlDateTimeFormatState for
//                             Instant..PlainMonthDay (Instant reuses state->dateFormat and
//                             state->rangeFormatter directly without mutation whenever explicit
//                             styles or primary components match); transient stack-RAII
//                             ScopedUDateFormat and ScopedUDateIntervalFormat in one-shot
//                             FormatDate and FormatTemporalToLocaleString, plus transient
//                             ScopedUDateTimePatternGenerator, ScopedUEnumeration,
//                             ScopedUNumberingSystem, ScopedULocaleDisplayNames, ScopedUCalendar,
//                             ScopedUFieldPositionIterator, ScopedUFormattedDateInterval, and
//                             ScopedUConstrainedFieldPosition.
// Domain / allocator:         ICU library heap for all ICU handles; Recycler heap
//                             (RecyclerNewWithBarrierFinalized) for IntlDateTimeFormatState
//                             reachable via InternalPropertyIds::HiddenObject (referenced by bound
//                             format RuntimeFunction via IntlBoundState, and fallback-wrapped
//                             objects via per-realm %Intl%.[[FallbackSymbol]]). Transient UTF-16
//                             formatting buffers and part arrays use stack buffers with strict RAII
//                             NoCheckHeapNewArray / NoCheckHeapDeleteArray fallback when needed.
// Physical base / release:    Owned UDateFormat* and UDateIntervalFormat* handles (main plus all
//                             6 lazy Temporal cache slots) are closed via udat_close and
//                             udtitvfmt_close in IntlDateTimeFormatState::Dispose(), or via
//                             ScopedICUObject / guarded try-catch rollback on failure before
//                             ownership transfer. All retained JS pointers (resolved option strings,
//                             ICU locale/tz/skeleton strings, boundFormat) live in Field(...)
//                             write-barrier slots; ICU pointers and POD fields (including the
//                             16-byte RequestedOptions struct and temporalEffectiveFsd[6]) live in
//                             FieldNoBarrier(...). state->dateFormat is never mutated after
//                             construction; plain Temporal kinds use separate UTC-bound cached
//                             UDateFormat* slots so Date/Instant timezone state is never disturbed.
// Logical / borrowed views:   No ICU handle, UFormattedValue const UChar* pointer, or raw scratch
//                             buffer survives across user JS execution or GC allocation. All
//                             Temporal state is copied into stack-local POD TemporalFormatInput
//                             structs and all user-visible coercions complete before ICU handle
//                             acquisition or use; formatted UChar buffers are copied into Recycler
//                             JavascriptStrings before RAII handles close.
// Owner / transfer point:     IntlDateTimeFormatState is the sole owner of its UDateFormat*,
//                             UDateIntervalFormat*, temporalDateFormats[6], and
//                             temporalRangeFormats[6]. EntryNewInstance transfers the main
//                             UDateFormat* inside a try/catch around IntlDateTimeFormatState::New
//                             so OOM cannot leak the handle; lazy Temporal cache openers close
//                             handles on failure before publishing into the state slot.
// Borrow invalidation:        newTarget.prototype lookup, CanonicalizeLocaleList,
//                             CoerceOptionsToObject, all 20 single-pass option reads,
//                             OrdinaryHasInstanceWithoutSymbol, FallbackSymbol define/get,
//                             ToDateTimeFormattable / ToNumber coercions on date/startDate/endDate,
//                             calendar compatibility checks, and option-overlap validation all run
//                             strictly before acquiring, caching, or invoking ICU handles. State
//                             validity is rechecked after every user coercion.
// Thread / context:           Owning ScriptContext thread only; Dispose() is idempotent across GC
//                             finalization and runtime shutdown.
// Bounds / exhaustion:        Fixed-size cache (at most 6 UDateFormat* + 6 UDateIntervalFormat*
//                             per IntlDateTimeFormatState); stack scratch buffers (256 UChars,
//                             32 parts) grow explicitly with checked overflow bounds; ICU
//                             U_MEMORY_ALLOCATION_ERROR maps to JS OutOfMemoryError.
// Tests:                      test/Intl/DateTimeFormat.js, test/Intl/common.js,
//                             test/Intl/IntlPlatform.js, test/Intl/IntlTaintingPreInitTests.js,
//                             test/Intl/IntlReturnedValueTests.js,
//                             test/DebuggerCommon/ES6_intl_simple_attach.js,
//                             test/Temporal/temporal_t6_intl_dtf.js, and
//                             test/intl402/{DateTimeFormat,Date,FallbackSymbol,Temporal}/.

namespace Js
{
    namespace
    {
        // UDAT_RELATED_YEAR_FIELD (34) and UDAT_TIME_SEPARATOR_FIELD (37) are hidden when
        // U_HIDE_INTERNAL_API is defined, but ICU still emits their stable numeric values in
        // UFieldPositionIterator and UFormattedValue field positions (e.g. Chinese/Dangi calendars).
        constexpr int32_t kRelatedYearField = UDAT_TIMEZONE_ISO_LOCAL_FIELD + 1;
        constexpr int32_t kTimeSeparatorField = UDAT_FLEXIBLE_DAY_PERIOD_FIELD + 1;

        static const char16* const gLocaleMatcherValues[] = { _u("lookup"), _u("best fit") };
        static const char16* const gHourCycleValues[] = { _u("h11"), _u("h12"), _u("h23"), _u("h24") };
        static const char16* const gNarrowShortLongValues[] = { _u("narrow"), _u("short"), _u("long") };
        static const char16* const gTwoDigitNumericValues[] = { _u("2-digit"), _u("numeric") };
        static const char16* const gMonthValues[] = { _u("2-digit"), _u("numeric"), _u("narrow"), _u("short"), _u("long") };
        static const char16* const gTimeZoneNameValues[] = {
            _u("short"), _u("long"), _u("shortOffset"), _u("longOffset"), _u("shortGeneric"), _u("longGeneric")
        };
        static const char16* const gFormatMatcherValues[] = { _u("basic"), _u("best fit") };
        static const char16* const gStyleValues[] = { _u("full"), _u("long"), _u("medium"), _u("short") };

        // Non-IANA legacy 3-letter ICU timezone aliases from icu4c/source/tools/tzcode/icuzones.
        static const char* const gExcludedNonIanaZones[] = {
            "ACT", "AET", "AGT", "ART", "AST", "BET", "BST", "CAT", "CNT", "CST",
            "CTT", "EAT", "ECT", "IET", "IST", "JST", "MIT", "NET", "NST", "PLT",
            "PNT", "PRT", "PST", "SST", "VST", "Etc/Unknown", "Factory"
        };

        void __declspec(noreturn) ThrowIcuFailure(ScriptContext* scriptContext, UErrorCode status)
        {
            if (status == U_MEMORY_ALLOCATION_ERROR)
            {
                JavascriptError::ThrowOutOfMemoryError(scriptContext);
            }
            IntlModern::ThrowRangeErrorMessage(scriptContext, _u("Intl.DateTimeFormat: internal ICU failure"));
        }

        void CheckIcuOom(UErrorCode status, ScriptContext* scriptContext)
        {
            if (status == U_MEMORY_ALLOCATION_ERROR)
            {
                JavascriptError::ThrowOutOfMemoryError(scriptContext);
            }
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

        bool CopyAsciiLower(const char* src, size_t len, char* dst, size_t dstCap)
        {
            if (src == nullptr || len == 0 || len >= dstCap)
            {
                return false;
            }
            for (size_t i = 0; i < len; ++i)
            {
                unsigned char ch = static_cast<unsigned char>(src[i]);
                if (ch == 0 || ch > 0x7F)
                {
                    return false;
                }
                dst[i] = IntlModern::ToAsciiLower(static_cast<char>(ch));
            }
            dst[len] = '\0';
            return true;
        }

        bool AsciiEqualsIgnoreCase(const char* a, size_t aLen, const char* b, size_t bLen)
        {
            if (aLen != bLen)
            {
                return false;
            }
            for (size_t i = 0; i < aLen; ++i)
            {
                if (IntlModern::ToAsciiLower(a[i]) != IntlModern::ToAsciiLower(b[i]))
                {
                    return false;
                }
            }
            return true;
        }

        bool AppendAscii(char* dst, size_t cap, size_t* inOutLen, const char* src, size_t srcLen)
        {
            if (*inOutLen + srcLen >= cap)
            {
                return false;
            }
            if (srcLen > 0)
            {
                js_memcpy_s(dst + *inOutLen, cap - *inOutLen, src, srcLen);
                *inOutLen += srcLen;
            }
            dst[*inOutLen] = '\0';
            return true;
        }

        bool AppendUCharRepeat(UChar* dst, size_t cap, size_t* inOutLen, UChar ch, size_t count)
        {
            if (*inOutLen + count >= cap)
            {
                return false;
            }
            for (size_t i = 0; i < count; ++i)
            {
                dst[(*inOutLen)++] = ch;
            }
            dst[*inOutLen] = 0;
            return true;
        }

        // RAII growable UTF-16 buffer for ICU formatting/pattern calls.
        template <typename T, size_t StackCap>
        class ScopedScratchArray
        {
        private:
            T stackBuf[StackCap];
            T* data;
            size_t cap;

        public:
            ScopedScratchArray() : data(stackBuf), cap(StackCap) {}

            ~ScopedScratchArray()
            {
                if (data != stackBuf)
                {
                    NoCheckHeapDeleteArray(cap, data);
                }
            }

            ScopedScratchArray(const ScopedScratchArray&) = delete;
            ScopedScratchArray& operator=(const ScopedScratchArray&) = delete;

            T* Data() { return data; }
            const T* Data() const { return data; }
            size_t Capacity() const { return cap; }

            bool Reserve(size_t needed, ScriptContext* scriptContext)
            {
                if (needed <= cap)
                {
                    return true;
                }
                if (needed > static_cast<size_t>(INT32_MAX) / 2)
                {
                    JavascriptError::ThrowOutOfMemoryError(scriptContext);
                }
                size_t newCap = cap;
                while (newCap < needed)
                {
                    newCap = (newCap > static_cast<size_t>(INT32_MAX) / 4) ? needed : newCap * 2;
                }
                T* next = NoCheckHeapNewArray(T, newCap);
                if (next == nullptr)
                {
                    JavascriptError::ThrowOutOfMemoryError(scriptContext);
                }
                js_memcpy_s(next, newCap * sizeof(T), data, cap * sizeof(T));
                if (data != stackBuf)
                {
                    NoCheckHeapDeleteArray(cap, data);
                }
                data = next;
                cap = newCap;
                return true;
            }
        };

        constexpr uint8 kReqFlagHasPrimary = 1u << 0;
        constexpr uint8 kReqFlagHasStyle = 1u << 1;

        // Compact 16-byte POD capture of raw user-requested options BEFORE legacy Date defaults
        // are applied. Stored via FieldNoBarrier inside IntlDateTimeFormatState so Temporal
        // formatting can synthesize exact per-type formats on demand without mutating state.
        struct RequestedOptions
        {
            uint8 weekday;      // 0=none, 1=narrow, 2=short, 3=long
            uint8 era;          // 0=none, 1=narrow, 2=short, 3=long
            uint8 year;         // 0=none, 1=numeric, 2=2-digit
            uint8 month;        // 0=none, 1=numeric, 2=2-digit, 3=narrow, 4=short, 5=long
            uint8 day;          // 0=none, 1=numeric, 2=2-digit
            uint8 dayPeriod;    // 0=none, 1=narrow, 2=short, 3=long
            uint8 hour;         // 0=none, 1=numeric, 2=2-digit
            uint8 minute;       // 0=none, 1=numeric, 2=2-digit
            uint8 second;       // 0=none, 1=numeric, 2=2-digit
            uint8 fsd;          // 0=none, 1..3
            uint8 timeZoneName; // 0=none, 1=short, 2=long, 3=shortOffset, 4=longOffset, 5=shortGeneric, 6=longGeneric
            uint8 dateStyle;    // 0=none, 1=full, 2=long, 3=medium, 4=short
            uint8 timeStyle;    // 0=none, 1=full, 2=long, 3=medium, 4=short
            uint8 hourCycle;    // 0=none, 1=h11, 2=h12, 3=h23, 4=h24
            uint8 flags;        // kReqFlagHasPrimary | kReqFlagHasStyle
            uint8 reserved;
        };
        static_assert(sizeof(RequestedOptions) == 16, "RequestedOptions must stay 16B POD");

        uint8 EncodeNarrowShortLong(JavascriptString* s)
        {
            if (s == nullptr) return 0;
            if (StringEqualsLiteral(s, _u("narrow"))) return 1;
            if (StringEqualsLiteral(s, _u("short"))) return 2;
            return 3;
        }

        uint8 EncodeNumericTwoDigit(JavascriptString* s)
        {
            if (s == nullptr) return 0;
            return StringEqualsLiteral(s, _u("2-digit")) ? 2 : 1;
        }

        uint8 EncodeMonthOption(JavascriptString* s)
        {
            if (s == nullptr) return 0;
            if (StringEqualsLiteral(s, _u("numeric"))) return 1;
            if (StringEqualsLiteral(s, _u("2-digit"))) return 2;
            if (StringEqualsLiteral(s, _u("narrow"))) return 3;
            if (StringEqualsLiteral(s, _u("short"))) return 4;
            return 5;
        }

        uint8 EncodeTimeZoneNameOption(JavascriptString* s)
        {
            if (s == nullptr) return 0;
            if (StringEqualsLiteral(s, _u("short"))) return 1;
            if (StringEqualsLiteral(s, _u("long"))) return 2;
            if (StringEqualsLiteral(s, _u("shortOffset"))) return 3;
            if (StringEqualsLiteral(s, _u("longOffset"))) return 4;
            if (StringEqualsLiteral(s, _u("shortGeneric"))) return 5;
            return 6;
        }

        uint8 EncodeStyleOption(JavascriptString* s)
        {
            if (s == nullptr) return 0;
            if (StringEqualsLiteral(s, _u("full"))) return 1;
            if (StringEqualsLiteral(s, _u("long"))) return 2;
            if (StringEqualsLiteral(s, _u("medium"))) return 3;
            return 4;
        }

        UDateFormatStyle DecodeIcuStyleCode(uint8 code)
        {
            switch (code)
            {
            case 1: return UDAT_FULL;
            case 2: return UDAT_LONG;
            case 3: return UDAT_MEDIUM;
            case 4: return UDAT_SHORT;
            default: return UDAT_NONE;
            }
        }

        uint8 EncodeHourCycleCode(const char* hc)
        {
            if (hc == nullptr) return 0;
            if (strcmp(hc, "h11") == 0) return 1;
            if (strcmp(hc, "h12") == 0) return 2;
            if (strcmp(hc, "h23") == 0) return 3;
            if (strcmp(hc, "h24") == 0) return 4;
            return 0;
        }

        const char* DecodeHourCycleCode(uint8 code)
        {
            switch (code)
            {
            case 1: return "h11";
            case 2: return "h12";
            case 3: return "h23";
            case 4: return "h24";
            default: return nullptr;
            }
        }

        void BuildSkeletonFromRequested(
            const RequestedOptions& opts,
            UChar* skelBuf,
            size_t skelCap,
            size_t* outLen)
        {
            size_t skelLen = 0;
            if (opts.weekday != 0)
            {
                size_t cnt = (opts.weekday == 1) ? 5 : ((opts.weekday == 3) ? 4 : 3);
                AppendUCharRepeat(skelBuf, skelCap, &skelLen, 'E', cnt);
            }
            if (opts.era != 0)
            {
                size_t cnt = (opts.era == 1) ? 5 : ((opts.era == 3) ? 4 : 1);
                AppendUCharRepeat(skelBuf, skelCap, &skelLen, 'G', cnt);
            }
            if (opts.year != 0)
            {
                AppendUCharRepeat(skelBuf, skelCap, &skelLen, 'y', (opts.year == 2) ? 2 : 1);
            }
            if (opts.month != 0)
            {
                size_t cnt = (opts.month == 1) ? 1 :
                    ((opts.month == 2) ? 2 :
                    ((opts.month == 4) ? 3 :
                    ((opts.month == 5) ? 4 : 5)));
                AppendUCharRepeat(skelBuf, skelCap, &skelLen, 'M', cnt);
            }
            if (opts.day != 0)
            {
                AppendUCharRepeat(skelBuf, skelCap, &skelLen, 'd', (opts.day == 2) ? 2 : 1);
            }
            if (opts.hour != 0)
            {
                AppendUCharRepeat(skelBuf, skelCap, &skelLen, 'j', (opts.hour == 2) ? 2 : 1);
            }
            if (opts.dayPeriod != 0)
            {
                size_t cnt = (opts.dayPeriod == 1) ? 5 : ((opts.dayPeriod == 3) ? 4 : 1);
                AppendUCharRepeat(skelBuf, skelCap, &skelLen, 'B', cnt);
            }
            if (opts.minute != 0)
            {
                AppendUCharRepeat(skelBuf, skelCap, &skelLen, 'm', (opts.minute == 2) ? 2 : 1);
            }
            if (opts.second != 0)
            {
                AppendUCharRepeat(skelBuf, skelCap, &skelLen, 's', (opts.second == 2) ? 2 : 1);
            }
            if (opts.fsd > 0)
            {
                AppendUCharRepeat(skelBuf, skelCap, &skelLen, 'S', static_cast<size_t>(opts.fsd));
            }
            if (opts.timeZoneName != 0)
            {
                switch (opts.timeZoneName)
                {
                case 1: AppendUCharRepeat(skelBuf, skelCap, &skelLen, 'z', 1); break;
                case 2: AppendUCharRepeat(skelBuf, skelCap, &skelLen, 'z', 4); break;
                case 3: AppendUCharRepeat(skelBuf, skelCap, &skelLen, 'O', 1); break;
                case 4: AppendUCharRepeat(skelBuf, skelCap, &skelLen, 'O', 4); break;
                case 5: AppendUCharRepeat(skelBuf, skelCap, &skelLen, 'v', 1); break;
                default: AppendUCharRepeat(skelBuf, skelCap, &skelLen, 'v', 4); break;
                }
            }
            skelBuf[skelLen] = 0;
            *outLen = skelLen;
        }

        class IntlDateTimeFormatState : public IntlModern::IntlModernState
        {
        public:
            static const size_t kTemporalCacheSlots = 6; // Instant(0)..PlainMonthDay(5)

        private:
            FieldNoBarrier(UDateFormat*) dateFormat;
            FieldNoBarrier(UDateIntervalFormat*) rangeFormatter;
            FieldNoBarrier(UDateFormat*) temporalDateFormats[kTemporalCacheSlots];
            FieldNoBarrier(UDateIntervalFormat*) temporalRangeFormats[kTemporalCacheSlots];
            Field(JavascriptString*) locale;
            Field(JavascriptString*) calendar;
            Field(JavascriptString*) numberingSystem;
            Field(JavascriptString*) timeZone;
            Field(JavascriptString*) hourCycle;
            Field(JavascriptString*) weekday;
            Field(JavascriptString*) era;
            Field(JavascriptString*) year;
            Field(JavascriptString*) month;
            Field(JavascriptString*) day;
            Field(JavascriptString*) dayPeriod;
            Field(JavascriptString*) hour;
            Field(JavascriptString*) minute;
            Field(JavascriptString*) second;
            Field(JavascriptString*) timeZoneName;
            Field(JavascriptString*) dateStyle;
            Field(JavascriptString*) timeStyle;
            Field(JavascriptString*) icuLocaleStr;
            Field(JavascriptString*) icuTimeZoneStr;
            Field(JavascriptString*) intervalSkeletonStr;
            Field(RuntimeFunction*) boundFormat;
            FieldNoBarrier(int32) fractionalSecondDigits;
            FieldNoBarrier(RequestedOptions) requested;
            FieldNoBarrier(int8) temporalEffectiveFsd[kTemporalCacheSlots];

        public:
            IntlDateTimeFormatState(
                UDateFormat* dateFormat,
                JavascriptString* locale,
                JavascriptString* calendar,
                JavascriptString* numberingSystem,
                JavascriptString* timeZone,
                JavascriptString* hourCycle,
                JavascriptString* weekday,
                JavascriptString* era,
                JavascriptString* year,
                JavascriptString* month,
                JavascriptString* day,
                JavascriptString* dayPeriod,
                JavascriptString* hour,
                JavascriptString* minute,
                JavascriptString* second,
                int32 fractionalSecondDigits,
                JavascriptString* timeZoneName,
                JavascriptString* dateStyle,
                JavascriptString* timeStyle,
                JavascriptString* icuLocaleStr,
                JavascriptString* icuTimeZoneStr,
                JavascriptString* intervalSkeletonStr,
                const RequestedOptions& requested) :
                IntlModern::IntlModernState(IntlModern::IntlModernKind::DateTimeFormat),
                dateFormat(dateFormat),
                rangeFormatter(nullptr),
                locale(locale),
                calendar(calendar),
                numberingSystem(numberingSystem),
                timeZone(timeZone),
                hourCycle(hourCycle),
                weekday(weekday),
                era(era),
                year(year),
                month(month),
                day(day),
                dayPeriod(dayPeriod),
                hour(hour),
                minute(minute),
                second(second),
                timeZoneName(timeZoneName),
                dateStyle(dateStyle),
                timeStyle(timeStyle),
                icuLocaleStr(icuLocaleStr),
                icuTimeZoneStr(icuTimeZoneStr),
                intervalSkeletonStr(intervalSkeletonStr),
                boundFormat(nullptr),
                fractionalSecondDigits(fractionalSecondDigits),
                requested(requested)
            {
                for (size_t i = 0; i < kTemporalCacheSlots; ++i)
                {
                    temporalDateFormats[i] = nullptr;
                    temporalRangeFormats[i] = nullptr;
                    temporalEffectiveFsd[i] = -1;
                }
            }

            static IntlDateTimeFormatState* New(
                Recycler* recycler,
                UDateFormat* dateFormat,
                JavascriptString* locale,
                JavascriptString* calendar,
                JavascriptString* numberingSystem,
                JavascriptString* timeZone,
                JavascriptString* hourCycle,
                JavascriptString* weekday,
                JavascriptString* era,
                JavascriptString* year,
                JavascriptString* month,
                JavascriptString* day,
                JavascriptString* dayPeriod,
                JavascriptString* hour,
                JavascriptString* minute,
                JavascriptString* second,
                int32 fractionalSecondDigits,
                JavascriptString* timeZoneName,
                JavascriptString* dateStyle,
                JavascriptString* timeStyle,
                JavascriptString* icuLocaleStr,
                JavascriptString* icuTimeZoneStr,
                JavascriptString* intervalSkeletonStr,
                const RequestedOptions& requested)
            {
                return RecyclerNewWithBarrierFinalized(
                    recycler,
                    IntlDateTimeFormatState,
                    dateFormat,
                    locale,
                    calendar,
                    numberingSystem,
                    timeZone,
                    hourCycle,
                    weekday,
                    era,
                    year,
                    month,
                    day,
                    dayPeriod,
                    hour,
                    minute,
                    second,
                    fractionalSecondDigits,
                    timeZoneName,
                    dateStyle,
                    timeStyle,
                    icuLocaleStr,
                    icuTimeZoneStr,
                    intervalSkeletonStr,
                    requested);
            }

            UDateFormat* GetDateFormat() const { return dateFormat; }
            UDateIntervalFormat* GetRangeFormatter() const { return rangeFormatter; }
            void SetRangeFormatter(UDateIntervalFormat* itv) { rangeFormatter = itv; }
            UDateFormat* GetTemporalDateFormat(size_t slot) const
            {
                Assert(slot < kTemporalCacheSlots);
                return temporalDateFormats[slot];
            }
            void SetTemporalDateFormat(size_t slot, UDateFormat* df, int32 effectiveFsd)
            {
                Assert(slot < kTemporalCacheSlots);
                temporalDateFormats[slot] = df;
                temporalEffectiveFsd[slot] = static_cast<int8>(effectiveFsd);
            }
            int32 GetTemporalEffectiveFsd(size_t slot) const
            {
                Assert(slot < kTemporalCacheSlots);
                return static_cast<int32>(temporalEffectiveFsd[slot]);
            }
            UDateIntervalFormat* GetTemporalRangeFormat(size_t slot) const
            {
                Assert(slot < kTemporalCacheSlots);
                return temporalRangeFormats[slot];
            }
            void SetTemporalRangeFormat(size_t slot, UDateIntervalFormat* itv)
            {
                Assert(slot < kTemporalCacheSlots);
                temporalRangeFormats[slot] = itv;
            }

            JavascriptString* GetLocale() const { return locale; }
            JavascriptString* GetCalendar() const { return calendar; }
            JavascriptString* GetNumberingSystem() const { return numberingSystem; }
            JavascriptString* GetTimeZone() const { return timeZone; }
            JavascriptString* GetHourCycle() const { return hourCycle; }
            JavascriptString* GetWeekday() const { return weekday; }
            JavascriptString* GetEra() const { return era; }
            JavascriptString* GetYear() const { return year; }
            JavascriptString* GetMonth() const { return month; }
            JavascriptString* GetDay() const { return day; }
            JavascriptString* GetDayPeriod() const { return dayPeriod; }
            JavascriptString* GetHour() const { return hour; }
            JavascriptString* GetMinute() const { return minute; }
            JavascriptString* GetSecond() const { return second; }
            int32 GetFractionalSecondDigits() const { return fractionalSecondDigits; }
            const RequestedOptions& GetRequestedOptions() const { return requested; }
            JavascriptString* GetTimeZoneName() const { return timeZoneName; }
            JavascriptString* GetDateStyle() const { return dateStyle; }
            JavascriptString* GetTimeStyle() const { return timeStyle; }
            JavascriptString* GetIcuLocaleStr() const { return icuLocaleStr; }
            JavascriptString* GetIcuTimeZoneStr() const { return icuTimeZoneStr; }
            JavascriptString* GetIntervalSkeletonStr() const { return intervalSkeletonStr; }
            RuntimeFunction* GetBoundFormat() const { return boundFormat; }
            void SetBoundFormat(RuntimeFunction* fn) { boundFormat = fn; }

            virtual void Dispose(bool isShutdown) override
            {
                for (size_t i = 0; i < kTemporalCacheSlots; ++i)
                {
                    if (temporalRangeFormats[i] != nullptr)
                    {
                        udtitvfmt_close(temporalRangeFormats[i]);
                        temporalRangeFormats[i] = nullptr;
                    }
                    if (temporalDateFormats[i] != nullptr)
                    {
                        udat_close(temporalDateFormats[i]);
                        temporalDateFormats[i] = nullptr;
                    }
                    temporalEffectiveFsd[i] = -1;
                }
                if (rangeFormatter != nullptr)
                {
                    udtitvfmt_close(rangeFormatter);
                    rangeFormatter = nullptr;
                }
                if (dateFormat != nullptr)
                {
                    udat_close(dateFormat);
                    dateFormat = nullptr;
                }
                locale = nullptr;
                calendar = nullptr;
                numberingSystem = nullptr;
                timeZone = nullptr;
                hourCycle = nullptr;
                weekday = nullptr;
                era = nullptr;
                year = nullptr;
                month = nullptr;
                day = nullptr;
                dayPeriod = nullptr;
                hour = nullptr;
                minute = nullptr;
                second = nullptr;
                timeZoneName = nullptr;
                dateStyle = nullptr;
                timeStyle = nullptr;
                icuLocaleStr = nullptr;
                icuTimeZoneStr = nullptr;
                intervalSkeletonStr = nullptr;
                boundFormat = nullptr;
                IntlModernState::Dispose(isShutdown);
            }
        };

        double TimeClipDouble(double time)
        {
            if (!std::isfinite(time) || std::fabs(time) > 8.64e15)
            {
                return std::numeric_limits<double>::quiet_NaN();
            }
            double clipped = std::trunc(time);
            return (clipped == 0.0) ? 0.0 : clipped;
        }

        double GetCurrentEpochTime(RecyclableObject* function, ScriptContext* scriptContext)
        {
            Var nowVar = JavascriptDate::EntryNow(function, CallInfo(CallFlags_Value, 0));
            return JavascriptConversion::ToNumber(nowVar, scriptContext);
        }

        // Canonicalize a calendar identifier (ASCII lowercase + BCP 47 alias normalization).
        bool CanonicalizeCalendarId(const char* raw, size_t rawLen, char* outBuf, size_t outCap)
        {
            char lower[64];
            if (!CopyAsciiLower(raw, rawLen, lower, sizeof(lower)))
            {
                return false;
            }
            const char* mapped = uloc_toUnicodeLocaleType("ca", lower);
            const char* src = (mapped != nullptr && mapped[0] != '\0') ? mapped : lower;
            return CopyAsciiLower(src, strlen(src), outBuf, outCap);
        }

        // Matches IntlEnumeration.cpp::IsCalendarAcceptedByDisplayNames so AvailableCalendars and
        // DateTimeFormat stay strictly 1:1 (calendars-accepted-by-DateTimeFormat.js).
        bool IsCalendarAcceptedByDisplayNames(
            ULocaleDisplayNames* ldn,
            const char* calendarType,
            ScriptContext* scriptContext)
        {
            if (ldn == nullptr)
            {
                return true;
            }
            const char* legacyType = uloc_toLegacyType("calendar", calendarType);
            if (legacyType == nullptr || legacyType[0] == '\0')
            {
                legacyType = calendarType;
            }
            UChar dispBuf[256];
            UErrorCode dispStatus = U_ZERO_ERROR;
            int32_t dispLen = uldn_keyValueDisplayName(
                ldn,
                "calendar",
                legacyType,
                dispBuf,
                static_cast<int32_t>(_countof(dispBuf)),
                &dispStatus);
            CheckIcuOom(dispStatus, scriptContext);
            return (U_SUCCESS(dispStatus) || dispStatus == U_BUFFER_OVERFLOW_ERROR) && dispLen > 0;
        }

        bool IsAvailableCalendar(const char* canonicalCa, ScriptContext* scriptContext)
        {
            if (canonicalCa == nullptr || canonicalCa[0] == '\0')
            {
                return false;
            }
            if (strcmp(canonicalCa, "islamic") == 0 ||
                strcmp(canonicalCa, "islamic-rgsa") == 0 ||
                strcmp(canonicalCa, "unknown") == 0)
            {
                return false;
            }

            UErrorCode status = U_ZERO_ERROR;
            PlatformAgnostic::ICUHelpers::ScopedUEnumeration values(
                ucal_getKeywordValuesForLocale("calendar", "und", FALSE, &status));
            CheckIcuOom(status, scriptContext);
            if (U_FAILURE(status) || values == nullptr)
            {
                return false;
            }

            bool found = false;
            for (;;)
            {
                int32_t elemLen = 0;
                const char* elem = uenum_next(values, &elemLen, &status);
                CheckIcuOom(status, scriptContext);
                if (elem == nullptr || U_FAILURE(status))
                {
                    break;
                }
                char norm[64];
                if (elemLen > 0 &&
                    CanonicalizeCalendarId(elem, static_cast<size_t>(elemLen), norm, sizeof(norm)) &&
                    strcmp(norm, canonicalCa) == 0)
                {
                    found = true;
                    break;
                }
            }
            if (!found)
            {
                return false;
            }

            UErrorCode ldnStatus = U_ZERO_ERROR;
            UDisplayContext ldnContexts[4] = {
                UDISPCTX_STANDARD_NAMES,
                UDISPCTX_CAPITALIZATION_NONE,
                UDISPCTX_LENGTH_FULL,
                UDISPCTX_NO_SUBSTITUTE
            };
            PlatformAgnostic::ICUHelpers::ScopedULocaleDisplayNames ldn(
                uldn_openForContext("en", ldnContexts, static_cast<int32_t>(_countof(ldnContexts)), &ldnStatus));
            CheckIcuOom(ldnStatus, scriptContext);
            return IsCalendarAcceptedByDisplayNames(
                U_SUCCESS(ldnStatus) ? static_cast<ULocaleDisplayNames*>(ldn) : nullptr,
                canonicalCa,
                scriptContext);
        }

        void GetDefaultCalendarForLocale(const char* icuBase, char* outBuf, size_t outCap, ScriptContext* scriptContext)
        {
            UErrorCode status = U_ZERO_ERROR;
            PlatformAgnostic::ICUHelpers::ScopedUEnumeration values(
                ucal_getKeywordValuesForLocale("calendar", icuBase, TRUE, &status));
            CheckIcuOom(status, scriptContext);

            if (U_SUCCESS(status) && values != nullptr)
            {
                for (;;)
                {
                    int32_t elemLen = 0;
                    const char* elem = uenum_next(values, &elemLen, &status);
                    CheckIcuOom(status, scriptContext);
                    if (elem == nullptr || U_FAILURE(status))
                    {
                        break;
                    }
                    char norm[64];
                    if (elemLen <= 0 || !CanonicalizeCalendarId(elem, static_cast<size_t>(elemLen), norm, sizeof(norm)))
                    {
                        continue;
                    }
                    if (strcmp(norm, "islamic") == 0)
                    {
                        js_memcpy_s(norm, sizeof(norm), "islamic-tbla", 13);
                    }
                    else if (strcmp(norm, "islamic-rgsa") == 0)
                    {
                        js_memcpy_s(norm, sizeof(norm), "islamic-umalqura", 17);
                    }
                    if (IsAvailableCalendar(norm, scriptContext))
                    {
                        size_t nLen = strlen(norm);
                        if (nLen < outCap)
                        {
                            js_memcpy_s(outBuf, outCap, norm, nLen + 1);
                            return;
                        }
                    }
                }
            }
            js_memcpy_s(outBuf, outCap, "gregory", 8);
        }

        bool IsDeprecatedIslamicCalendar(const char* ca)
        {
            return ca != nullptr &&
                (strcmp(ca, "islamic") == 0 || strcmp(ca, "islamic-rgsa") == 0);
        }

        void ResolveDeprecatedIslamicFallback(
            const char* ca,
            const char* defaultCal,
            char* outBuf,
            size_t outCap,
            ScriptContext* scriptContext)
        {
            const char* primary = (strcmp(ca, "islamic-rgsa") == 0) ? "islamic-umalqura" : "islamic-tbla";
            const char* secondary = (strcmp(ca, "islamic-rgsa") == 0) ? "islamic-tbla" : "islamic-civil";
            const char* chosen = defaultCal;
            if (IsAvailableCalendar(primary, scriptContext))
            {
                chosen = primary;
            }
            else if (IsAvailableCalendar(secondary, scriptContext))
            {
                chosen = secondary;
            }
            size_t len = strlen(chosen);
            js_memcpy_s(outBuf, outCap, chosen, len + 1);
        }

        bool IsValidHourCycleValue(const char* hc)
        {
            return hc != nullptr &&
                (strcmp(hc, "h11") == 0 || strcmp(hc, "h12") == 0 ||
                 strcmp(hc, "h23") == 0 || strcmp(hc, "h24") == 0);
        }

        void GetDefaultNumberingSystemForLocale(const char* icuBase, char* outBuf, size_t outCap, ScriptContext* scriptContext)
        {
            UErrorCode status = U_ZERO_ERROR;
            PlatformAgnostic::ICUHelpers::ScopedUNumberingSystem ns(unumsys_open(icuBase, &status));
            CheckIcuOom(status, scriptContext);
            if (U_SUCCESS(status) && ns != nullptr && !unumsys_isAlgorithmic(ns) && unumsys_getRadix(ns) == 10)
            {
                const char* name = unumsys_getName(ns);
                if (name != nullptr && CopyAsciiLower(name, strlen(name), outBuf, outCap))
                {
                    return;
                }
            }
            js_memcpy_s(outBuf, outCap, "latn", 5);
        }

        // Strict ECMA-402 IsTimeZoneOffsetString: ASCII (+/-)HH[:MM | MM], 00<=HH<=23, 00<=MM<=59.
        bool TryParseOffsetTimeZone(
            const char* s,
            size_t len,
            char* outResolved,
            size_t resolvedCap,
            char* outIcu,
            size_t icuCap)
        {
            if (s == nullptr || (len != 3 && len != 5 && len != 6))
            {
                return false;
            }
            char sign = s[0];
            if (sign != '+' && sign != '-')
            {
                return false;
            }
            if (!IntlModern::IsAsciiDigit(s[1]) || !IntlModern::IsAsciiDigit(s[2]))
            {
                return false;
            }
            int hh = (s[1] - '0') * 10 + (s[2] - '0');
            int mm = 0;
            if (len == 5)
            {
                if (!IntlModern::IsAsciiDigit(s[3]) || !IntlModern::IsAsciiDigit(s[4]))
                {
                    return false;
                }
                mm = (s[3] - '0') * 10 + (s[4] - '0');
            }
            else if (len == 6)
            {
                if (s[3] != ':' || !IntlModern::IsAsciiDigit(s[4]) || !IntlModern::IsAsciiDigit(s[5]))
                {
                    return false;
                }
                mm = (s[4] - '0') * 10 + (s[5] - '0');
            }
            if (hh < 0 || hh > 23 || mm < 0 || mm > 59)
            {
                return false;
            }
            if (hh == 0 && mm == 0)
            {
                sign = '+';
            }
            int rLen = snprintf(outResolved, resolvedCap, "%c%02d:%02d", sign, hh, mm);
            int iLen = snprintf(outIcu, icuCap, "GMT%c%02d:%02d", sign, hh, mm);
            return rLen == 6 && iLen == 9;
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

        bool TryMatchIanaTimeZone(
            const char* tzAscii,
            size_t tzLen,
            char* outId,
            size_t outCap,
            ScriptContext* scriptContext)
        {
            if (tzAscii == nullptr || tzLen == 0 || IsExcludedNonIanaZone(tzAscii, tzLen))
            {
                return false;
            }
            UErrorCode status = U_ZERO_ERROR;
            PlatformAgnostic::ICUHelpers::ScopedUEnumeration zones(
                ucal_openTimeZoneIDEnumeration(UCAL_ZONE_TYPE_ANY, nullptr, nullptr, &status));
            CheckIcuOom(status, scriptContext);
            if (U_FAILURE(status) || zones == nullptr)
            {
                return false;
            }
            for (;;)
            {
                int32_t elemLen = 0;
                const char* elem = uenum_next(zones, &elemLen, &status);
                CheckIcuOom(status, scriptContext);
                if (elem == nullptr || U_FAILURE(status))
                {
                    break;
                }
                if (elemLen > 0 &&
                    static_cast<size_t>(elemLen) == tzLen &&
                    AsciiEqualsIgnoreCase(elem, static_cast<size_t>(elemLen), tzAscii, tzLen))
                {
                    if (static_cast<size_t>(elemLen) >= outCap)
                    {
                        return false;
                    }
                    js_memcpy_s(outId, outCap, elem, static_cast<size_t>(elemLen));
                    outId[elemLen] = '\0';
                    return true;
                }
            }
            return false;
        }

        void ResolveIcuTimeZoneId(
            const char* resolvedTz,
            char* outIcuTz,
            size_t outCap,
            ScriptContext* scriptContext)
        {
            size_t inLen = strlen(resolvedTz);
            if (inLen > 0 && inLen < 128)
            {
                UChar inU16[128];
                for (size_t i = 0; i < inLen; ++i)
                {
                    inU16[i] = static_cast<UChar>(static_cast<unsigned char>(resolvedTz[i]));
                }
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
                CheckIcuOom(status, scriptContext);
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
                        if (strcmp(canonAscii, "Etc/GMT") == 0 ||
                            strcmp(canonAscii, "Etc/UTC") == 0 ||
                            strcmp(canonAscii, "Etc/UCT") == 0 ||
                            strcmp(canonAscii, "GMT") == 0)
                        {
                            js_memcpy_s(outIcuTz, outCap, "UTC", 4);
                            return;
                        }
                        js_memcpy_s(outIcuTz, outCap, canonAscii, static_cast<size_t>(canonLen) + 1);
                        return;
                    }
                }
            }
            js_memcpy_s(outIcuTz, outCap, resolvedTz, inLen + 1);
        }

        void GetDefaultTimeZone(char* outId, size_t outCap, ScriptContext* scriptContext)
        {
            UChar tzU16[128];
            UErrorCode status = U_ZERO_ERROR;
            int32_t tzLen = ucal_getDefaultTimeZone(tzU16, static_cast<int32_t>(_countof(tzU16)), &status);
            CheckIcuOom(status, scriptContext);
            if (U_SUCCESS(status) && tzLen > 0 && static_cast<size_t>(tzLen) < sizeof(tzU16) / sizeof(tzU16[0]))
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
                        if (strcmp(matched, "Etc/UTC") == 0 ||
                            strcmp(matched, "Etc/GMT") == 0 ||
                            strcmp(matched, "Etc/UCT") == 0 ||
                            strcmp(matched, "GMT") == 0)
                        {
                            js_memcpy_s(outId, outCap, "UTC", 4);
                            return;
                        }
                        size_t mLen = strlen(matched);
                        if (mLen < outCap)
                        {
                            js_memcpy_s(outId, outCap, matched, mLen + 1);
                            return;
                        }
                    }
                }
            }
            js_memcpy_s(outId, outCap, "UTC", 4);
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

        UDateFormatStyle ToIcuStyle(JavascriptString* styleStr)
        {
            if (styleStr == nullptr)
            {
                return UDAT_NONE;
            }
            if (StringEqualsLiteral(styleStr, _u("full")))
            {
                return UDAT_FULL;
            }
            if (StringEqualsLiteral(styleStr, _u("long")))
            {
                return UDAT_LONG;
            }
            if (StringEqualsLiteral(styleStr, _u("medium")))
            {
                return UDAT_MEDIUM;
            }
            return UDAT_SHORT;
        }

        const char* HourSymbolToCycle(UChar ch)
        {
            switch (ch)
            {
            case 'K': return "h11";
            case 'h': return "h12";
            case 'H': return "h23";
            case 'k': return "h24";
            default: return nullptr;
            }
        }

        UChar HourCycleToSymbol(const char* hc)
        {
            if (hc == nullptr)
            {
                return 'j';
            }
            if (strcmp(hc, "h11") == 0) return 'K';
            if (strcmp(hc, "h12") == 0) return 'h';
            if (strcmp(hc, "h23") == 0) return 'H';
            if (strcmp(hc, "h24") == 0) return 'k';
            return 'j';
        }

        const char* ExtractHourCycleFromPattern(const UChar* pattern, int32_t len)
        {
            bool inQuote = false;
            for (int32_t i = 0; i < len; ++i)
            {
                UChar ch = pattern[i];
                if (ch == '\'')
                {
                    if (i + 1 < len && pattern[i + 1] == '\'')
                    {
                        ++i;
                    }
                    else
                    {
                        inQuote = !inQuote;
                    }
                    continue;
                }
                if (inQuote)
                {
                    continue;
                }
                const char* hc = HourSymbolToCycle(ch);
                if (hc != nullptr)
                {
                    return hc;
                }
            }
            return nullptr;
        }

        // Replace unquoted hour pattern symbols (h/H/K/k) with the explicit hourCycle symbol.
        void ReplaceHourCycleInPattern(UChar* pattern, int32_t len, UChar targetChar)
        {
            bool inQuote = false;
            for (int32_t i = 0; i < len; ++i)
            {
                UChar ch = pattern[i];
                if (ch == '\'')
                {
                    if (i + 1 < len && pattern[i + 1] == '\'')
                    {
                        ++i;
                    }
                    else
                    {
                        inQuote = !inQuote;
                    }
                    continue;
                }
                if (inQuote)
                {
                    continue;
                }
                if (ch == 'h' || ch == 'H' || ch == 'K' || ch == 'k')
                {
                    pattern[i] = targetChar;
                }
            }
        }

        // Query locale's preferred 12-hour (h11/h12) or 24-hour (h23/h24) hourCycle via udatpg.
        const char* ResolvePreferredHourCycleForHour12(
            const char* icuBaseLocale,
            bool wantHour12,
            ScriptContext* scriptContext)
        {
            UErrorCode status = U_ZERO_ERROR;
            PlatformAgnostic::ICUHelpers::ScopedUDateTimePatternGenerator dtpg(
                udatpg_open(icuBaseLocale, &status));
            CheckIcuOom(status, scriptContext);
            if (U_SUCCESS(status) && dtpg != nullptr)
            {
                UChar skel[2] = { wantHour12 ? static_cast<UChar>('h') : static_cast<UChar>('H'), 0 };
                UChar pat[64];
                int32_t patLen = udatpg_getBestPatternWithOptions(
                    dtpg,
                    skel,
                    1,
                    UDATPG_MATCH_ALL_FIELDS_LENGTH,
                    pat,
                    static_cast<int32_t>(_countof(pat)),
                    &status);
                CheckIcuOom(status, scriptContext);
                if (U_SUCCESS(status) && patLen > 0 && patLen < static_cast<int32_t>(_countof(pat)))
                {
                    const char* hc = ExtractHourCycleFromPattern(pat, patLen);
                    if (hc != nullptr)
                    {
                        bool is12 = (strcmp(hc, "h11") == 0 || strcmp(hc, "h12") == 0);
                        if (is12 == wantHour12)
                        {
                            return hc;
                        }
                    }
                }
            }
            return wantHour12 ? "h12" : "h23";
        }

        void SetProlepticGregorianIfApplicable(UDateFormat* df, ScriptContext* scriptContext)
        {
            UErrorCode status = U_ZERO_ERROR;
            UCalendar* cal = const_cast<UCalendar*>(udat_getCalendar(df));
            if (cal == nullptr)
            {
                return;
            }
            const char* calType = ucal_getType(cal, &status);
            CheckIcuOom(status, scriptContext);
            if (U_SUCCESS(status) && calType != nullptr &&
                (strcmp(calType, "gregorian") == 0 || strcmp(calType, "iso8601") == 0))
            {
                ucal_setGregorianChange(cal, -std::numeric_limits<double>::max(), &status);
                if (ICU_FAILURE(status))
                {
                    ThrowIcuFailure(scriptContext, status);
                }
            }
        }

        struct ResolvedDateTimeConfig
        {
            JavascriptString* locale;
            JavascriptString* calendar;
            JavascriptString* numberingSystem;
            JavascriptString* timeZone;
            JavascriptString* hourCycle;
            JavascriptString* weekday;
            JavascriptString* era;
            JavascriptString* year;
            JavascriptString* month;
            JavascriptString* day;
            JavascriptString* dayPeriod;
            JavascriptString* hour;
            JavascriptString* minute;
            JavascriptString* second;
            int32 fractionalSecondDigits;
            JavascriptString* timeZoneName;
            JavascriptString* dateStyle;
            JavascriptString* timeStyle;

            char icuLocale[ULOC_FULLNAME_CAPACITY + 96];
            char icuTimeZone[128];
            UChar intervalSkeleton[128];
            int32_t intervalSkeletonLen;
            UChar pattern[256];
            int32_t patternLen;
            bool useStyle;
            UDateFormatStyle uDateStyle;
            UDateFormatStyle uTimeStyle;
            RequestedOptions requested;

            ResolvedDateTimeConfig() :
                locale(nullptr),
                calendar(nullptr),
                numberingSystem(nullptr),
                timeZone(nullptr),
                hourCycle(nullptr),
                weekday(nullptr),
                era(nullptr),
                year(nullptr),
                month(nullptr),
                day(nullptr),
                dayPeriod(nullptr),
                hour(nullptr),
                minute(nullptr),
                second(nullptr),
                fractionalSecondDigits(0),
                timeZoneName(nullptr),
                dateStyle(nullptr),
                timeStyle(nullptr),
                intervalSkeletonLen(0),
                patternLen(0),
                useStyle(false),
                uDateStyle(UDAT_NONE),
                uTimeStyle(UDAT_NONE),
                requested{}
            {
                icuLocale[0] = '\0';
                icuTimeZone[0] = '\0';
                intervalSkeleton[0] = 0;
                pattern[0] = 0;
            }
        };

        void ScanPatternIntoResolvedComponents(
            const UChar* pattern,
            int32_t patLen,
            ResolvedDateTimeConfig* cfg,
            ScriptContext* scriptContext)
        {
            bool inQuote = false;
            int32_t i = 0;
            while (i < patLen)
            {
                UChar ch = pattern[i];
                if (ch == '\'')
                {
                    if (i + 1 < patLen && pattern[i + 1] == '\'')
                    {
                        i += 2;
                    }
                    else
                    {
                        inQuote = !inQuote;
                        ++i;
                    }
                    continue;
                }
                if (inQuote)
                {
                    ++i;
                    continue;
                }

                int32_t j = i + 1;
                while (j < patLen && pattern[j] == ch)
                {
                    ++j;
                }
                int32_t runLen = j - i;

                switch (ch)
                {
                case 'E':
                case 'e':
                case 'c':
                    cfg->weekday = IntlModern::CreateAsciiString(
                        (runLen >= 5) ? "narrow" : (runLen == 4 ? "long" : "short"), scriptContext);
                    break;
                case 'G':
                    cfg->era = IntlModern::CreateAsciiString(
                        (runLen >= 5) ? "narrow" : (runLen == 4 ? "long" : "short"), scriptContext);
                    break;
                case 'y':
                case 'u':
                case 'r':
                    cfg->year = IntlModern::CreateAsciiString(
                        (runLen == 2) ? "2-digit" : "numeric", scriptContext);
                    break;
                case 'U':
                    if (cfg->year == nullptr)
                    {
                        cfg->year = IntlModern::CreateAsciiString("numeric", scriptContext);
                    }
                    break;
                case 'M':
                case 'L':
                    cfg->month = IntlModern::CreateAsciiString(
                        (runLen == 1) ? "numeric" :
                        (runLen == 2) ? "2-digit" :
                        (runLen == 3) ? "short" :
                        (runLen == 4) ? "long" : "narrow",
                        scriptContext);
                    break;
                case 'd':
                    cfg->day = IntlModern::CreateAsciiString(
                        (runLen == 2) ? "2-digit" : "numeric", scriptContext);
                    break;
                case 'B':
                    cfg->dayPeriod = IntlModern::CreateAsciiString(
                        (runLen >= 5) ? "narrow" : (runLen == 4 ? "long" : "short"), scriptContext);
                    break;
                case 'h':
                case 'H':
                case 'K':
                case 'k':
                    cfg->hour = IntlModern::CreateAsciiString(
                        (runLen == 2) ? "2-digit" : "numeric", scriptContext);
                    cfg->hourCycle = IntlModern::CreateAsciiString(HourSymbolToCycle(ch), scriptContext);
                    break;
                case 'm':
                    cfg->minute = IntlModern::CreateAsciiString(
                        (runLen == 2) ? "2-digit" : "numeric", scriptContext);
                    break;
                case 's':
                    cfg->second = IntlModern::CreateAsciiString(
                        (runLen == 2) ? "2-digit" : "numeric", scriptContext);
                    break;
                case 'S':
                    cfg->fractionalSecondDigits = (runLen >= 3) ? 3 : (runLen == 2 ? 2 : 1);
                    break;
                case 'z':
                    cfg->timeZoneName = IntlModern::CreateAsciiString(
                        (runLen >= 4) ? "long" : "short", scriptContext);
                    break;
                case 'O':
                    cfg->timeZoneName = IntlModern::CreateAsciiString(
                        (runLen >= 4) ? "longOffset" : "shortOffset", scriptContext);
                    break;
                case 'v':
                    cfg->timeZoneName = IntlModern::CreateAsciiString(
                        (runLen >= 4) ? "longGeneric" : "shortGeneric", scriptContext);
                    break;
                case 'Z':
                case 'V':
                case 'X':
                case 'x':
                    cfg->timeZoneName = IntlModern::CreateAsciiString(
                        (runLen >= 4) ? "long" : "short", scriptContext);
                    break;
                default:
                    break;
                }

                i = j;
            }
        }

        UDateFormat* OpenConfiguredDateFormat(
            const ResolvedDateTimeConfig& cfg,
            ScriptContext* scriptContext)
        {
            UChar tzU16[128];
            size_t tzLen = strlen(cfg.icuTimeZone);
            Assert(tzLen < _countof(tzU16));
            for (size_t i = 0; i < tzLen; ++i)
            {
                tzU16[i] = static_cast<UChar>(static_cast<unsigned char>(cfg.icuTimeZone[i]));
            }
            tzU16[tzLen] = 0;

            UErrorCode status = U_ZERO_ERROR;
            UDateFormat* df = nullptr;
            if (cfg.useStyle)
            {
                df = udat_open(
                    cfg.uTimeStyle,
                    cfg.uDateStyle,
                    cfg.icuLocale,
                    tzU16,
                    static_cast<int32_t>(tzLen),
                    nullptr,
                    0,
                    &status);
            }
            else
            {
                df = udat_open(
                    UDAT_PATTERN,
                    UDAT_PATTERN,
                    cfg.icuLocale,
                    tzU16,
                    static_cast<int32_t>(tzLen),
                    cfg.pattern,
                    cfg.patternLen,
                    &status);
            }
            if (ICU_FAILURE(status) || df == nullptr)
            {
                if (df != nullptr)
                {
                    udat_close(df);
                }
                ThrowIcuFailure(scriptContext, status);
            }

            try
            {
                SetProlepticGregorianIfApplicable(df, scriptContext);
            }
            catch (...)
            {
                udat_close(df);
                throw;
            }
            return df;
        }

        // Implements ECMA-402 CreateDateTimeFormat option resolution (single-pass order).
        // Returns an open owned UDateFormat* when openFormatter is true, or nullptr when false.
        UDateFormat* ResolveDateTimeFormatConfig(
            Var localesArg,
            Var optionsArg,
            IntlDateTimeFormat::DateTimeRequired required,
            IntlDateTimeFormat::DateTimeDefaults defaults,
            ScriptContext* scriptContext,
            ResolvedDateTimeConfig* cfg,
            const char* forcedTimeZone = nullptr,
            bool openFormatter = true)
        {
            Assert(scriptContext != nullptr && cfg != nullptr);

            // Step 1-2: CanonicalizeLocaleList + CoerceOptionsToObject.
            JavascriptArray* requestedLocales = IntlModern::CanonicalizeLocaleList(localesArg, scriptContext);
            RecyclableObject* options = IntlModern::CoerceOptionsToObject(optionsArg, scriptContext);

            // Step 4: localeMatcher.
            (void)IntlModern::GetStringOption(
                options,
                PropertyIds::localeMatcher,
                _u("localeMatcher"),
                gLocaleMatcherValues,
                _countof(gLocaleMatcherValues),
                nullptr,
                scriptContext);

            // Step 6-8: calendar.
            char optCal[64] = { 0 };
            bool hasOptCal = false;
            JavascriptString* calOptStr = IntlModern::GetStringOption(
                options, _u("calendar"), nullptr, 0, nullptr, scriptContext);
            if (calOptStr != nullptr)
            {
                IntlModern::ScopedAsciiString calAscii;
                if (!calAscii.Init(calOptStr))
                {
                    if (calAscii.IsOom())
                    {
                        JavascriptError::ThrowOutOfMemoryError(scriptContext);
                    }
                    IntlModern::ThrowRangeErrorMessage(scriptContext, _u("Intl.DateTimeFormat: invalid calendar option"));
                }
                if (!IntlModern::IsUnicodeTypeNonterminal(calAscii.Data(), calAscii.Length()))
                {
                    IntlModern::ThrowRangeErrorMessage(scriptContext, _u("Intl.DateTimeFormat: invalid calendar option"));
                }
                if (CanonicalizeCalendarId(calAscii.Data(), calAscii.Length(), optCal, sizeof(optCal)))
                {
                    hasOptCal = true;
                }
            }

            // Step 9-11: numberingSystem.
            char optNu[64] = { 0 };
            bool hasOptNu = false;
            JavascriptString* nuOptStr = IntlModern::GetStringOption(
                options, _u("numberingSystem"), nullptr, 0, nullptr, scriptContext);
            if (nuOptStr != nullptr)
            {
                IntlModern::ScopedAsciiString nuAscii;
                if (!nuAscii.Init(nuOptStr))
                {
                    if (nuAscii.IsOom())
                    {
                        JavascriptError::ThrowOutOfMemoryError(scriptContext);
                    }
                    IntlModern::ThrowRangeErrorMessage(scriptContext, _u("Intl.DateTimeFormat: invalid numberingSystem option"));
                }
                if (!IntlModern::IsUnicodeTypeNonterminal(nuAscii.Data(), nuAscii.Length()))
                {
                    IntlModern::ThrowRangeErrorMessage(scriptContext, _u("Intl.DateTimeFormat: invalid numberingSystem option"));
                }
                if (CopyAsciiLower(nuAscii.Data(), nuAscii.Length(), optNu, sizeof(optNu)))
                {
                    hasOptNu = true;
                }
            }

            // Step 12-15: hour12, hourCycle.
            int optHour12 = IntlModern::GetBoolOption(options, PropertyIds::hour12, -1, scriptContext);
            JavascriptString* optHourCycleStr = IntlModern::GetStringOption(
                options,
                _u("hourCycle"),
                gHourCycleValues,
                _countof(gHourCycleValues),
                nullptr,
                scriptContext);

            char optHc[8] = { 0 };
            bool hasOptHc = false;
            bool optHcIsNull = (optHour12 != -1);
            if (!optHcIsNull && optHourCycleStr != nullptr)
            {
                IntlModern::ScopedAsciiString hcAscii;
                if (hcAscii.Init(optHourCycleStr) && hcAscii.Length() < sizeof(optHc))
                {
                    js_memcpy_s(optHc, sizeof(optHc), hcAscii.Data(), hcAscii.Length() + 1);
                    hasOptHc = true;
                }
            }

            // Step 16-28: ResolveLocale over udat_getAvailable with relevant keys [ca, hc, nu].
            char matchedBase[ULOC_FULLNAME_CAPACITY] = { 0 };
            size_t matchedLen = 0;
            char tagCa[64] = { 0 };
            char tagHc[16] = { 0 };
            char tagNu[64] = { 0 };
            bool hasTagCa = false;
            bool hasTagHc = false;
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
                if (IntlModern::BestAvailableLocaleTag(
                        IntlModern::IntlModernKind::DateTimeFormat,
                        ascii.Data(),
                        baseLen,
                        matchedBase,
                        sizeof(matchedBase),
                        &matchedLen,
                        scriptContext))
                {
                    (void)IntlModern::ExtractUnicodeExtensionKeyword(
                        ascii.Data(), ascii.Length(), "ca", tagCa, sizeof(tagCa), &hasTagCa);
                    (void)IntlModern::ExtractUnicodeExtensionKeyword(
                        ascii.Data(), ascii.Length(), "hc", tagHc, sizeof(tagHc), &hasTagHc);
                    (void)IntlModern::ExtractUnicodeExtensionKeyword(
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
                        defBaseLen > 0 && defBaseLen < sizeof(matchedBase))
                    {
                        js_memcpy_s(matchedBase, sizeof(matchedBase), defAscii.Data(), defBaseLen);
                        matchedBase[defBaseLen] = '\0';
                        matchedLen = defBaseLen;
                    }
                }
                if (matchedLen == 0)
                {
                    js_memcpy_s(matchedBase, sizeof(matchedBase), "en-US", 6);
                    matchedLen = 5;
                }
            }

            // Convert matchedBase BCP 47 tag to ICU locale ID.
            char icuBase[ULOC_FULLNAME_CAPACITY] = { 0 };
            {
                UErrorCode err = U_ZERO_ERROR;
                int32_t parsed = 0;
                int32_t icuLen = uloc_forLanguageTag(
                    matchedBase, icuBase, static_cast<int32_t>(sizeof(icuBase)), &parsed, &err);
                CheckIcuOom(err, scriptContext);
                if (U_FAILURE(err) || icuLen <= 0 || static_cast<size_t>(icuLen) >= sizeof(icuBase))
                {
                    size_t copyLen = (matchedLen < sizeof(icuBase) - 1) ? matchedLen : (sizeof(icuBase) - 1);
                    for (size_t i = 0; i < copyLen; ++i)
                    {
                        icuBase[i] = (matchedBase[i] == '-') ? '_' : matchedBase[i];
                    }
                    icuBase[copyLen] = '\0';
                }
            }

            // Resolve ca (calendar).
            char defaultCal[64] = { 0 };
            GetDefaultCalendarForLocale(icuBase, defaultCal, sizeof(defaultCal), scriptContext);
            char resolvedCal[64] = { 0 };
            js_memcpy_s(resolvedCal, sizeof(resolvedCal), defaultCal, strlen(defaultCal) + 1);
            bool emitCaExt = false;

            if (hasTagCa && tagCa[0] != '\0')
            {
                char normTagCa[64] = { 0 };
                if (CanonicalizeCalendarId(tagCa, strlen(tagCa), normTagCa, sizeof(normTagCa)))
                {
                    if (IsAvailableCalendar(normTagCa, scriptContext))
                    {
                        js_memcpy_s(resolvedCal, sizeof(resolvedCal), normTagCa, strlen(normTagCa) + 1);
                        emitCaExt = true;
                    }
                    else if (IsDeprecatedIslamicCalendar(normTagCa))
                    {
                        ResolveDeprecatedIslamicFallback(normTagCa, defaultCal, resolvedCal, sizeof(resolvedCal), scriptContext);
                        emitCaExt = false;
                    }
                }
            }

            if (hasOptCal)
            {
                if (IsAvailableCalendar(optCal, scriptContext))
                {
                    if (strcmp(optCal, resolvedCal) != 0)
                    {
                        js_memcpy_s(resolvedCal, sizeof(resolvedCal), optCal, strlen(optCal) + 1);
                        emitCaExt = false;
                    }
                }
                else if (IsDeprecatedIslamicCalendar(optCal))
                {
                    ResolveDeprecatedIslamicFallback(optCal, defaultCal, resolvedCal, sizeof(resolvedCal), scriptContext);
                    emitCaExt = false;
                }
            }

            // Resolve hc (hourCycle).
            char resolvedHc[8] = { 0 };
            bool emitHcExt = false;
            if (hasTagHc && IsValidHourCycleValue(tagHc))
            {
                js_memcpy_s(resolvedHc, sizeof(resolvedHc), tagHc, strlen(tagHc) + 1);
                emitHcExt = true;
            }
            if (optHcIsNull)
            {
                resolvedHc[0] = '\0';
                emitHcExt = false;
            }
            else if (hasOptHc && IsValidHourCycleValue(optHc))
            {
                if (strcmp(optHc, resolvedHc) != 0)
                {
                    js_memcpy_s(resolvedHc, sizeof(resolvedHc), optHc, strlen(optHc) + 1);
                    emitHcExt = false;
                }
            }

            // Resolve nu (numberingSystem).
            char defaultNu[64] = { 0 };
            GetDefaultNumberingSystemForLocale(icuBase, defaultNu, sizeof(defaultNu), scriptContext);
            char resolvedNu[64] = { 0 };
            js_memcpy_s(resolvedNu, sizeof(resolvedNu), defaultNu, strlen(defaultNu) + 1);
            bool emitNuExt = false;

            if (hasTagNu && tagNu[0] != '\0')
            {
                char normTagNu[64] = { 0 };
                if (CopyAsciiLower(tagNu, strlen(tagNu), normTagNu, sizeof(normTagNu)) &&
                    IntlModern::IsSupportedNumberingSystem(normTagNu, strlen(normTagNu)))
                {
                    js_memcpy_s(resolvedNu, sizeof(resolvedNu), normTagNu, strlen(normTagNu) + 1);
                    emitNuExt = true;
                }
            }

            if (hasOptNu && IntlModern::IsSupportedNumberingSystem(optNu, strlen(optNu)))
            {
                if (strcmp(optNu, resolvedNu) != 0)
                {
                    js_memcpy_s(resolvedNu, sizeof(resolvedNu), optNu, strlen(optNu) + 1);
                    emitNuExt = false;
                }
            }

            // Construct resolved BCP 47 locale tag with -u- extensions in alphabetical key order (ca < hc < nu).
            char resolvedLocaleTag[ULOC_FULLNAME_CAPACITY + 96] = { 0 };
            size_t locLen = 0;
            AppendAscii(resolvedLocaleTag, sizeof(resolvedLocaleTag), &locLen, matchedBase, matchedLen);
            if (emitCaExt || emitHcExt || emitNuExt)
            {
                AppendAscii(resolvedLocaleTag, sizeof(resolvedLocaleTag), &locLen, "-u", 2);
                if (emitCaExt)
                {
                    AppendAscii(resolvedLocaleTag, sizeof(resolvedLocaleTag), &locLen, "-ca-", 4);
                    AppendAscii(resolvedLocaleTag, sizeof(resolvedLocaleTag), &locLen, resolvedCal, strlen(resolvedCal));
                }
                if (emitHcExt)
                {
                    AppendAscii(resolvedLocaleTag, sizeof(resolvedLocaleTag), &locLen, "-hc-", 4);
                    AppendAscii(resolvedLocaleTag, sizeof(resolvedLocaleTag), &locLen, resolvedHc, strlen(resolvedHc));
                }
                if (emitNuExt)
                {
                    AppendAscii(resolvedLocaleTag, sizeof(resolvedLocaleTag), &locLen, "-nu-", 4);
                    AppendAscii(resolvedLocaleTag, sizeof(resolvedLocaleTag), &locLen, resolvedNu, strlen(resolvedNu));
                }
            }

            // Step 29-31: timeZone.
            char resolvedTz[128] = { 0 };
            char icuTz[128] = { 0 };
            Var tzVar = (options != nullptr)
                ? JavascriptOperators::GetPropertyNoCache(options, PropertyIds::timeZone, scriptContext)
                : scriptContext->GetLibrary()->GetUndefined();
            if (forcedTimeZone != nullptr)
            {
                if (!JavascriptOperators::IsUndefined(tzVar))
                {
                    JavascriptError::ThrowTypeError(
                        scriptContext,
                        JSERR_FunctionArgument_Invalid,
                        _u("Temporal.ZonedDateTime.prototype.toLocaleString: timeZone option is not allowed"));
                }
                size_t ftzLen = strlen(forcedTimeZone);
                if (!TryParseOffsetTimeZone(
                        forcedTimeZone, ftzLen, resolvedTz, sizeof(resolvedTz), icuTz, sizeof(icuTz)))
                {
                    char primaryTz[128] = { 0 };
                    Temporal::CanonicalizePrimaryTimeZoneId(forcedTimeZone, primaryTz, sizeof(primaryTz), scriptContext);
                    size_t pLen = strlen(primaryTz);
                    if (pLen > 0 && pLen < sizeof(resolvedTz))
                    {
                        js_memcpy_s(resolvedTz, sizeof(resolvedTz), primaryTz, pLen + 1);
                    }
                    else
                    {
                        js_memcpy_s(resolvedTz, sizeof(resolvedTz), forcedTimeZone, ftzLen + 1);
                    }
                    ResolveIcuTimeZoneId(resolvedTz, icuTz, sizeof(icuTz), scriptContext);
                }
            }
            else if (JavascriptOperators::IsUndefined(tzVar))
            {
                GetDefaultTimeZone(resolvedTz, sizeof(resolvedTz), scriptContext);
                js_memcpy_s(icuTz, sizeof(icuTz), resolvedTz, strlen(resolvedTz) + 1);
            }
            else
            {
                JavascriptString* tzStr = JavascriptConversion::ToString(tzVar, scriptContext);
                IntlModern::ScopedAsciiString tzAscii;
                if (!tzAscii.Init(tzStr))
                {
                    if (tzAscii.IsOom())
                    {
                        JavascriptError::ThrowOutOfMemoryError(scriptContext);
                    }
                    IntlModern::ThrowRangeErrorMessage(scriptContext, _u("Intl.DateTimeFormat: invalid timeZone"));
                }
                if (!TryParseOffsetTimeZone(
                        tzAscii.Data(), tzAscii.Length(), resolvedTz, sizeof(resolvedTz), icuTz, sizeof(icuTz)))
                {
                    if (!TryMatchIanaTimeZone(
                            tzAscii.Data(), tzAscii.Length(), resolvedTz, sizeof(resolvedTz), scriptContext))
                    {
                        IntlModern::ThrowRangeErrorMessage(scriptContext, _u("Intl.DateTimeFormat: invalid timeZone"));
                    }
                    ResolveIcuTimeZoneId(resolvedTz, icuTz, sizeof(icuTz), scriptContext);
                }
            }

            // Step 36: 11 format components in exact Table 7 order.
            JavascriptString* reqWeekday = IntlModern::GetStringOption(
                options, PropertyIds::weekday, _u("weekday"), gNarrowShortLongValues, _countof(gNarrowShortLongValues), nullptr, scriptContext);
            JavascriptString* reqEra = IntlModern::GetStringOption(
                options, PropertyIds::era, _u("era"), gNarrowShortLongValues, _countof(gNarrowShortLongValues), nullptr, scriptContext);
            JavascriptString* reqYear = IntlModern::GetStringOption(
                options, PropertyIds::year, _u("year"), gTwoDigitNumericValues, _countof(gTwoDigitNumericValues), nullptr, scriptContext);
            JavascriptString* reqMonth = IntlModern::GetStringOption(
                options, PropertyIds::month, _u("month"), gMonthValues, _countof(gMonthValues), nullptr, scriptContext);
            JavascriptString* reqDay = IntlModern::GetStringOption(
                options, PropertyIds::day, _u("day"), gTwoDigitNumericValues, _countof(gTwoDigitNumericValues), nullptr, scriptContext);
            JavascriptString* reqDayPeriod = IntlModern::GetStringOption(
                options, _u("dayPeriod"), gNarrowShortLongValues, _countof(gNarrowShortLongValues), nullptr, scriptContext);
            JavascriptString* reqHour = IntlModern::GetStringOption(
                options, PropertyIds::hour, _u("hour"), gTwoDigitNumericValues, _countof(gTwoDigitNumericValues), nullptr, scriptContext);
            JavascriptString* reqMinute = IntlModern::GetStringOption(
                options, PropertyIds::minute, _u("minute"), gTwoDigitNumericValues, _countof(gTwoDigitNumericValues), nullptr, scriptContext);
            JavascriptString* reqSecond = IntlModern::GetStringOption(
                options, PropertyIds::second, _u("second"), gTwoDigitNumericValues, _countof(gTwoDigitNumericValues), nullptr, scriptContext);
            int32 reqFsd = IntlModern::GetNumberOption(
                options, _u("fractionalSecondDigits"), 1, 3, 0, scriptContext);
            JavascriptString* reqTimeZoneName = IntlModern::GetStringOption(
                options, PropertyIds::timeZoneName, _u("timeZoneName"), gTimeZoneNameValues, _countof(gTimeZoneNameValues), nullptr, scriptContext);

            // Step 37: formatMatcher.
            (void)IntlModern::GetStringOption(
                options,
                _u("formatMatcher"),
                gFormatMatcherValues,
                _countof(gFormatMatcherValues),
                nullptr,
                scriptContext);

            // Step 38-41: dateStyle, timeStyle.
            JavascriptString* reqDateStyle = IntlModern::GetStringOption(
                options, _u("dateStyle"), gStyleValues, _countof(gStyleValues), nullptr, scriptContext);
            JavascriptString* reqTimeStyle = IntlModern::GetStringOption(
                options, _u("timeStyle"), gStyleValues, _countof(gStyleValues), nullptr, scriptContext);

            bool hasExplicitFormatComponents =
                reqWeekday != nullptr || reqEra != nullptr || reqYear != nullptr ||
                reqMonth != nullptr || reqDay != nullptr || reqDayPeriod != nullptr ||
                reqHour != nullptr || reqMinute != nullptr || reqSecond != nullptr ||
                reqFsd != 0 || reqTimeZoneName != nullptr;

            // Only the 9 primary date/time components suppress defaults; era and timeZoneName
            // still conflict with dateStyle/timeStyle above, but alone do not suppress defaults.
            bool hasExplicitPrimaryComponent =
                reqWeekday != nullptr || reqYear != nullptr || reqMonth != nullptr ||
                reqDay != nullptr || reqDayPeriod != nullptr || reqHour != nullptr ||
                reqMinute != nullptr || reqSecond != nullptr || reqFsd != 0;

            // Capture raw requested options BEFORE legacy Date defaults mutate reqYear..reqSecond.
            cfg->requested.weekday = EncodeNarrowShortLong(reqWeekday);
            cfg->requested.era = EncodeNarrowShortLong(reqEra);
            cfg->requested.year = EncodeNumericTwoDigit(reqYear);
            cfg->requested.month = EncodeMonthOption(reqMonth);
            cfg->requested.day = EncodeNumericTwoDigit(reqDay);
            cfg->requested.dayPeriod = EncodeNarrowShortLong(reqDayPeriod);
            cfg->requested.hour = EncodeNumericTwoDigit(reqHour);
            cfg->requested.minute = EncodeNumericTwoDigit(reqMinute);
            cfg->requested.second = EncodeNumericTwoDigit(reqSecond);
            cfg->requested.fsd = static_cast<uint8>(reqFsd);
            cfg->requested.timeZoneName = EncodeTimeZoneNameOption(reqTimeZoneName);
            cfg->requested.dateStyle = EncodeStyleOption(reqDateStyle);
            cfg->requested.timeStyle = EncodeStyleOption(reqTimeStyle);
            cfg->requested.flags =
                (hasExplicitPrimaryComponent ? kReqFlagHasPrimary : 0) |
                ((reqDateStyle != nullptr || reqTimeStyle != nullptr) ? kReqFlagHasStyle : 0);
            cfg->requested.reserved = 0;

            // Step 42: style vs explicit component / required conflict checks.
            if (reqDateStyle != nullptr || reqTimeStyle != nullptr)
            {
                if (hasExplicitFormatComponents)
                {
                    JavascriptError::ThrowTypeError(
                        scriptContext,
                        JSERR_FunctionArgument_Invalid,
                        _u("Intl.DateTimeFormat: dateStyle/timeStyle cannot be used with component options"));
                }
                if (required == IntlDateTimeFormat::DateTimeRequired::Date && reqTimeStyle != nullptr)
                {
                    JavascriptError::ThrowTypeError(
                        scriptContext,
                        JSERR_FunctionArgument_Invalid,
                        _u("Date.prototype.toLocaleDateString: timeStyle cannot be used"));
                }
                if (required == IntlDateTimeFormat::DateTimeRequired::Time && reqDateStyle != nullptr)
                {
                    JavascriptError::ThrowTypeError(
                        scriptContext,
                        JSERR_FunctionArgument_Invalid,
                        _u("Date.prototype.toLocaleTimeString: dateStyle cannot be used"));
                }
            }
            else if (openFormatter)
            {
                // Step 43: apply legacy Date defaults if needed.
                bool needDefaults = true;
                if (required == IntlDateTimeFormat::DateTimeRequired::Date ||
                    required == IntlDateTimeFormat::DateTimeRequired::Any)
                {
                    if (reqWeekday != nullptr || reqYear != nullptr || reqMonth != nullptr || reqDay != nullptr)
                    {
                        needDefaults = false;
                    }
                }
                if (required == IntlDateTimeFormat::DateTimeRequired::Time ||
                    required == IntlDateTimeFormat::DateTimeRequired::Any)
                {
                    if (reqDayPeriod != nullptr || reqHour != nullptr || reqMinute != nullptr ||
                        reqSecond != nullptr || reqFsd != 0)
                    {
                        needDefaults = false;
                    }
                }
                if (needDefaults)
                {
                    JavascriptString* numericStr = IntlModern::CreateAsciiString("numeric", 7, scriptContext);
                    if (defaults == IntlDateTimeFormat::DateTimeDefaults::Date ||
                        defaults == IntlDateTimeFormat::DateTimeDefaults::All)
                    {
                        reqYear = numericStr;
                        reqMonth = numericStr;
                        reqDay = numericStr;
                    }
                    if (defaults == IntlDateTimeFormat::DateTimeDefaults::Time ||
                        defaults == IntlDateTimeFormat::DateTimeDefaults::All)
                    {
                        reqHour = numericStr;
                        reqMinute = numericStr;
                        reqSecond = numericStr;
                    }
                }
            }

            // Capture user-requested hourCycle unconditionally so Temporal formatting can apply
            // hour12/hourCycle/-u-hc- even when legacy Date defaults omit hour.
            const char* requestedHc = nullptr;
            if (optHour12 != -1)
            {
                requestedHc = ResolvePreferredHourCycleForHour12(icuBase, optHour12 == 1, scriptContext);
            }
            else if (resolvedHc[0] != '\0')
            {
                requestedHc = resolvedHc;
            }
            cfg->requested.hourCycle = EncodeHourCycleCode(requestedHc);

            // Determine effective hourCycle for legacy Date ICU locale when hour/timeStyle is present.
            const char* effectiveHc = nullptr;
            bool needHourCycle = (reqTimeStyle != nullptr) || (reqHour != nullptr);
            if (needHourCycle)
            {
                effectiveHc = requestedHc;
            }

            // Build ICU locale string with resolved calendar, numberingSystem, and effective hours.
            js_memcpy_s(cfg->icuLocale, sizeof(cfg->icuLocale), icuBase, strlen(icuBase) + 1);
            const char* legacyCal = uloc_toLegacyType("calendar", resolvedCal);
            SetIcuKeyword("calendar", (legacyCal != nullptr && legacyCal[0] != '\0') ? legacyCal : resolvedCal, cfg->icuLocale, sizeof(cfg->icuLocale), scriptContext);
            SetIcuKeyword("numbers", resolvedNu, cfg->icuLocale, sizeof(cfg->icuLocale), scriptContext);
            if (effectiveHc != nullptr)
            {
                SetIcuKeyword("hours", effectiveHc, cfg->icuLocale, sizeof(cfg->icuLocale), scriptContext);
            }

            js_memcpy_s(cfg->icuTimeZone, sizeof(cfg->icuTimeZone), icuTz, strlen(icuTz) + 1);

            cfg->locale = IntlModern::CreateAsciiString(resolvedLocaleTag, locLen, scriptContext);
            cfg->calendar = IntlModern::CreateAsciiString(resolvedCal, strlen(resolvedCal), scriptContext);
            cfg->numberingSystem = IntlModern::CreateAsciiString(resolvedNu, strlen(resolvedNu), scriptContext);
            cfg->timeZone = IntlModern::CreateAsciiString(resolvedTz, strlen(resolvedTz), scriptContext);
            cfg->dateStyle = reqDateStyle;
            cfg->timeStyle = reqTimeStyle;

            if (!openFormatter)
            {
                return nullptr;
            }

            if (reqDateStyle != nullptr || reqTimeStyle != nullptr)
            {
                cfg->useStyle = true;
                cfg->uDateStyle = ToIcuStyle(reqDateStyle);
                cfg->uTimeStyle = ToIcuStyle(reqTimeStyle);

                UDateFormat* df = OpenConfiguredDateFormat(*cfg, scriptContext);
                try
                {
                    UErrorCode status = U_ZERO_ERROR;
                    int32_t patLen = udat_toPattern(
                        df, FALSE, cfg->pattern, static_cast<int32_t>(_countof(cfg->pattern)), &status);
                    if (ICU_FAILURE(status) || patLen < 0 || patLen >= static_cast<int32_t>(_countof(cfg->pattern)))
                    {
                        ThrowIcuFailure(scriptContext, status);
                    }
                    cfg->patternLen = patLen;
                    cfg->pattern[patLen] = 0;

                    if (reqTimeStyle != nullptr)
                    {
                        const char* patHc = ExtractHourCycleFromPattern(cfg->pattern, patLen);
                        if (patHc != nullptr)
                        {
                            cfg->hourCycle = IntlModern::CreateAsciiString(patHc, strlen(patHc), scriptContext);
                        }
                        else if (effectiveHc != nullptr)
                        {
                            cfg->hourCycle = IntlModern::CreateAsciiString(effectiveHc, strlen(effectiveHc), scriptContext);
                        }
                    }

                    PlatformAgnostic::ICUHelpers::ScopedUDateTimePatternGenerator dtpg(
                        udatpg_open(cfg->icuLocale, &status));
                    if (ICU_FAILURE(status) || dtpg == nullptr)
                    {
                        ThrowIcuFailure(scriptContext, status);
                    }
                    int32_t skelLen = udatpg_getSkeleton(
                        dtpg,
                        cfg->pattern,
                        patLen,
                        cfg->intervalSkeleton,
                        static_cast<int32_t>(_countof(cfg->intervalSkeleton)),
                        &status);
                    if (ICU_FAILURE(status) || skelLen < 0 || skelLen >= static_cast<int32_t>(_countof(cfg->intervalSkeleton)))
                    {
                        ThrowIcuFailure(scriptContext, status);
                    }
                    cfg->intervalSkeletonLen = skelLen;
                    cfg->intervalSkeleton[skelLen] = 0;
                }
                catch (...)
                {
                    udat_close(df);
                    throw;
                }
                return df;
            }

            // Component mode: build LDML skeleton.
            cfg->useStyle = false;
            size_t skelLen = 0;
            if (reqWeekday != nullptr)
            {
                size_t cnt = StringEqualsLiteral(reqWeekday, _u("narrow")) ? 5 :
                    (StringEqualsLiteral(reqWeekday, _u("long")) ? 4 : 3);
                AppendUCharRepeat(cfg->intervalSkeleton, _countof(cfg->intervalSkeleton), &skelLen, 'E', cnt);
            }
            if (reqEra != nullptr)
            {
                size_t cnt = StringEqualsLiteral(reqEra, _u("narrow")) ? 5 :
                    (StringEqualsLiteral(reqEra, _u("long")) ? 4 : 1);
                AppendUCharRepeat(cfg->intervalSkeleton, _countof(cfg->intervalSkeleton), &skelLen, 'G', cnt);
            }
            if (reqYear != nullptr)
            {
                size_t cnt = StringEqualsLiteral(reqYear, _u("2-digit")) ? 2 : 1;
                AppendUCharRepeat(cfg->intervalSkeleton, _countof(cfg->intervalSkeleton), &skelLen, 'y', cnt);
            }
            if (reqMonth != nullptr)
            {
                size_t cnt = StringEqualsLiteral(reqMonth, _u("numeric")) ? 1 :
                    (StringEqualsLiteral(reqMonth, _u("2-digit")) ? 2 :
                    (StringEqualsLiteral(reqMonth, _u("short")) ? 3 :
                    (StringEqualsLiteral(reqMonth, _u("long")) ? 4 : 5)));
                AppendUCharRepeat(cfg->intervalSkeleton, _countof(cfg->intervalSkeleton), &skelLen, 'M', cnt);
            }
            if (reqDay != nullptr)
            {
                size_t cnt = StringEqualsLiteral(reqDay, _u("2-digit")) ? 2 : 1;
                AppendUCharRepeat(cfg->intervalSkeleton, _countof(cfg->intervalSkeleton), &skelLen, 'd', cnt);
            }
            if (reqHour != nullptr)
            {
                size_t cnt = StringEqualsLiteral(reqHour, _u("2-digit")) ? 2 : 1;
                AppendUCharRepeat(cfg->intervalSkeleton, _countof(cfg->intervalSkeleton), &skelLen, 'j', cnt);
            }
            if (reqDayPeriod != nullptr)
            {
                size_t cnt = StringEqualsLiteral(reqDayPeriod, _u("narrow")) ? 5 :
                    (StringEqualsLiteral(reqDayPeriod, _u("long")) ? 4 : 1);
                AppendUCharRepeat(cfg->intervalSkeleton, _countof(cfg->intervalSkeleton), &skelLen, 'B', cnt);
            }
            if (reqMinute != nullptr)
            {
                size_t cnt = StringEqualsLiteral(reqMinute, _u("2-digit")) ? 2 : 1;
                AppendUCharRepeat(cfg->intervalSkeleton, _countof(cfg->intervalSkeleton), &skelLen, 'm', cnt);
            }
            if (reqSecond != nullptr)
            {
                size_t cnt = StringEqualsLiteral(reqSecond, _u("2-digit")) ? 2 : 1;
                AppendUCharRepeat(cfg->intervalSkeleton, _countof(cfg->intervalSkeleton), &skelLen, 's', cnt);
            }
            if (reqFsd > 0)
            {
                AppendUCharRepeat(cfg->intervalSkeleton, _countof(cfg->intervalSkeleton), &skelLen, 'S', static_cast<size_t>(reqFsd));
            }
            if (reqTimeZoneName != nullptr)
            {
                if (StringEqualsLiteral(reqTimeZoneName, _u("short")))
                {
                    AppendUCharRepeat(cfg->intervalSkeleton, _countof(cfg->intervalSkeleton), &skelLen, 'z', 1);
                }
                else if (StringEqualsLiteral(reqTimeZoneName, _u("long")))
                {
                    AppendUCharRepeat(cfg->intervalSkeleton, _countof(cfg->intervalSkeleton), &skelLen, 'z', 4);
                }
                else if (StringEqualsLiteral(reqTimeZoneName, _u("shortOffset")))
                {
                    AppendUCharRepeat(cfg->intervalSkeleton, _countof(cfg->intervalSkeleton), &skelLen, 'O', 1);
                }
                else if (StringEqualsLiteral(reqTimeZoneName, _u("longOffset")))
                {
                    AppendUCharRepeat(cfg->intervalSkeleton, _countof(cfg->intervalSkeleton), &skelLen, 'O', 4);
                }
                else if (StringEqualsLiteral(reqTimeZoneName, _u("shortGeneric")))
                {
                    AppendUCharRepeat(cfg->intervalSkeleton, _countof(cfg->intervalSkeleton), &skelLen, 'v', 1);
                }
                else
                {
                    AppendUCharRepeat(cfg->intervalSkeleton, _countof(cfg->intervalSkeleton), &skelLen, 'v', 4);
                }
            }
            cfg->intervalSkeletonLen = static_cast<int32_t>(skelLen);
            cfg->intervalSkeleton[skelLen] = 0;

            UErrorCode status = U_ZERO_ERROR;
            PlatformAgnostic::ICUHelpers::ScopedUDateTimePatternGenerator dtpg(
                udatpg_open(cfg->icuLocale, &status));
            if (ICU_FAILURE(status) || dtpg == nullptr)
            {
                ThrowIcuFailure(scriptContext, status);
            }
            const UDateTimePatternMatchOptions matchOpts =
                (reqHour != nullptr && StringEqualsLiteral(reqHour, _u("2-digit")))
                    ? UDATPG_MATCH_HOUR_FIELD_LENGTH
                    : UDATPG_MATCH_NO_OPTIONS;
            int32_t patLen = udatpg_getBestPatternWithOptions(
                dtpg,
                cfg->intervalSkeleton,
                cfg->intervalSkeletonLen,
                matchOpts,
                cfg->pattern,
                static_cast<int32_t>(_countof(cfg->pattern)),
                &status);
            if (ICU_FAILURE(status) || patLen < 0 || patLen >= static_cast<int32_t>(_countof(cfg->pattern)))
            {
                ThrowIcuFailure(scriptContext, status);
            }
            cfg->patternLen = patLen;
            cfg->pattern[patLen] = 0;

            if (effectiveHc != nullptr)
            {
                ReplaceHourCycleInPattern(cfg->pattern, patLen, HourCycleToSymbol(effectiveHc));
            }

            ScanPatternIntoResolvedComponents(cfg->pattern, patLen, cfg, scriptContext);
            if (cfg->hour == nullptr)
            {
                cfg->hourCycle = nullptr;
            }

            return OpenConfiguredDateFormat(*cfg, scriptContext);
        }

        IntlDateTimeFormatState* CreateDateTimeFormatState(
            Var localesArg,
            Var optionsArg,
            IntlDateTimeFormat::DateTimeRequired required,
            IntlDateTimeFormat::DateTimeDefaults defaults,
            ScriptContext* scriptContext)
        {
            ResolvedDateTimeConfig cfg;
            UDateFormat* df = ResolveDateTimeFormatConfig(
                localesArg, optionsArg, required, defaults, scriptContext, &cfg);

            IntlDateTimeFormatState* state = nullptr;
            try
            {
                JavascriptString* icuLocStr = IntlModern::CreateAsciiString(cfg.icuLocale, strlen(cfg.icuLocale), scriptContext);
                JavascriptString* icuTzStr = IntlModern::CreateAsciiString(cfg.icuTimeZone, strlen(cfg.icuTimeZone), scriptContext);
                JavascriptString* skelStr = IntlModern::CreateUtf16String(cfg.intervalSkeleton, cfg.intervalSkeletonLen, scriptContext);

                state = IntlDateTimeFormatState::New(
                    scriptContext->GetRecycler(),
                    df,
                    cfg.locale,
                    cfg.calendar,
                    cfg.numberingSystem,
                    cfg.timeZone,
                    cfg.hourCycle,
                    cfg.weekday,
                    cfg.era,
                    cfg.year,
                    cfg.month,
                    cfg.day,
                    cfg.dayPeriod,
                    cfg.hour,
                    cfg.minute,
                    cfg.second,
                    cfg.fractionalSecondDigits,
                    cfg.timeZoneName,
                    cfg.dateStyle,
                    cfg.timeStyle,
                    icuLocStr,
                    icuTzStr,
                    skelStr,
                    cfg.requested);
                df = nullptr; // Ownership transferred to state.
            }
            catch (...)
            {
                if (df != nullptr)
                {
                    udat_close(df);
                }
                throw;
            }
            return state;
        }

        IntlDateTimeFormatState* UnwrapDateTimeFormat(
            Var receiver,
            ScriptContext* scriptContext,
            const char16* methodName)
        {
            IntlDateTimeFormatState* direct = IntlModern::TryGetState<IntlDateTimeFormatState>(
                receiver, IntlModern::IntlModernKind::DateTimeFormat);
            if (direct != nullptr)
            {
                return direct;
            }

            JavascriptLibrary* library = scriptContext->GetLibrary();
            if (JavascriptOperators::IsObject(receiver) &&
                IntlModern::OrdinaryHasInstanceWithoutSymbol(
                    library->GetIntlDateTimeFormatPrototype(), receiver, scriptContext))
            {
                JavascriptSymbol* fallbackSym = library->GetOrCreateIntlFallbackSymbol();
                PropertyId symPid = fallbackSym->GetValue()->GetPropertyId();
                Var unwrapped = JavascriptOperators::GetProperty(
                    VarTo<RecyclableObject>(receiver), symPid, scriptContext);
                IntlDateTimeFormatState* fallbackState = IntlModern::TryGetState<IntlDateTimeFormatState>(
                    unwrapped, IntlModern::IntlModernKind::DateTimeFormat);
                if (fallbackState != nullptr)
                {
                    return fallbackState;
                }
            }

            IntlModern::ThrowInvalidReceiverTypeError(scriptContext, methodName);
        }

        const char16* MapDateFieldToPartType(int32_t fieldKind)
        {
            switch (fieldKind)
            {
            case UDAT_ERA_FIELD:
                return _u("era");
            case UDAT_YEAR_FIELD:
            case UDAT_EXTENDED_YEAR_FIELD:
                return _u("year");
            case UDAT_YEAR_NAME_FIELD:
                return _u("yearName");
            case kRelatedYearField:
                return _u("relatedYear");
            case UDAT_MONTH_FIELD:
            case UDAT_STANDALONE_MONTH_FIELD:
                return _u("month");
            case UDAT_DATE_FIELD:
                return _u("day");
            case UDAT_HOUR_OF_DAY1_FIELD:
            case UDAT_HOUR_OF_DAY0_FIELD:
            case UDAT_HOUR1_FIELD:
            case UDAT_HOUR0_FIELD:
                return _u("hour");
            case UDAT_MINUTE_FIELD:
                return _u("minute");
            case UDAT_SECOND_FIELD:
                return _u("second");
            case UDAT_FRACTIONAL_SECOND_FIELD:
                return _u("fractionalSecond");
            case UDAT_DAY_OF_WEEK_FIELD:
            case UDAT_DOW_LOCAL_FIELD:
            case UDAT_STANDALONE_DAY_FIELD:
                return _u("weekday");
            case UDAT_AM_PM_FIELD:
            case UDAT_AM_PM_MIDNIGHT_NOON_FIELD:
            case UDAT_FLEXIBLE_DAY_PERIOD_FIELD:
                return _u("dayPeriod");
            case UDAT_TIMEZONE_FIELD:
            case UDAT_TIMEZONE_RFC_FIELD:
            case UDAT_TIMEZONE_GENERIC_FIELD:
            case UDAT_TIMEZONE_SPECIAL_FIELD:
            case UDAT_TIMEZONE_LOCALIZED_GMT_OFFSET_FIELD:
            case UDAT_TIMEZONE_ISO_FIELD:
            case UDAT_TIMEZONE_ISO_LOCAL_FIELD:
                return _u("timeZoneName");
            case kTimeSeparatorField:
                return _u("literal");
            default:
                return _u("unknown");
            }
        }

        struct RawPart
        {
            const char16* type;
            const char16* source; // nullptr for formatToParts
            int32_t start;
            int32_t end;
        };

        void AppendPart(
            ScopedScratchArray<RawPart, 32>& parts,
            size_t* inOutCount,
            const char16* type,
            const char16* source,
            int32_t start,
            int32_t end,
            ScriptContext* scriptContext)
        {
            if (start >= end)
            {
                return;
            }
            // Coalesce adjacent literal parts sharing the same source.
            if (*inOutCount > 0 && wcscmp(type, _u("literal")) == 0)
            {
                RawPart& prev = parts.Data()[*inOutCount - 1];
                if (wcscmp(prev.type, _u("literal")) == 0 && prev.source == source && prev.end == start)
                {
                    prev.end = end;
                    return;
                }
            }
            parts.Reserve(*inOutCount + 1, scriptContext);
            RawPart& dst = parts.Data()[(*inOutCount)++];
            dst.type = type;
            dst.source = source;
            dst.start = start;
            dst.end = end;
        }

        JavascriptArray* MaterializePartsArray(
            const UChar* text,
            int32_t textLen,
            const RawPart* parts,
            size_t partCount,
            bool includeSource,
            ScriptContext* scriptContext)
        {
            JavascriptArray* arr = scriptContext->GetLibrary()->CreateArray(static_cast<uint32>(partCount));
            PropertyId sourcePid = includeSource
                ? scriptContext->GetOrAddPropertyIdTracked(_u("source"), 6)
                : Constants::NoProperty;

            for (size_t i = 0; i < partCount; ++i)
            {
                const RawPart& p = parts[i];
                Assert(p.start >= 0 && p.start <= p.end && p.end <= textLen);
                DynamicObject* item = IntlModern::CreatePlainDataObject(scriptContext);
                JavascriptString* typeStr = JavascriptString::NewCopySz(p.type, scriptContext);
                JavascriptString* valStr = IntlModern::CreateUtf16String(
                    text + p.start, p.end - p.start, scriptContext);
                IntlModern::SetDataProperty(item, PropertyIds::type, typeStr);
                IntlModern::SetDataProperty(item, PropertyIds::value, valStr);
                if (includeSource)
                {
                    JavascriptString* srcStr = JavascriptString::NewCopySz(
                        p.source != nullptr ? p.source : _u("shared"), scriptContext);
                    IntlModern::SetDataProperty(item, sourcePid, srcStr);
                }
                arr->DirectSetItemAt(static_cast<uint32>(i), item);
            }
            return arr;
        }

        JavascriptString* FormatSingleDateToString(
            UDateFormat* df,
            double x,
            ScriptContext* scriptContext)
        {
            ScopedScratchArray<UChar, 256> buf;
            UErrorCode status = U_ZERO_ERROR;
            int32_t len = udat_format(df, x, buf.Data(), static_cast<int32_t>(buf.Capacity()), nullptr, &status);
            if (ICU_BUFFER_FAILURE(status))
            {
                buf.Reserve(static_cast<size_t>(len) + 1, scriptContext);
                status = U_ZERO_ERROR;
                len = udat_format(df, x, buf.Data(), static_cast<int32_t>(buf.Capacity()), nullptr, &status);
            }
            if (ICU_FAILURE(status) || len < 0)
            {
                ThrowIcuFailure(scriptContext, status);
            }
            return IntlModern::CreateUtf16String(buf.Data(), len, scriptContext);
        }

        JavascriptArray* FormatSingleDateToParts(
            UDateFormat* df,
            double x,
            bool includeSourceShared,
            ScriptContext* scriptContext)
        {
            UErrorCode status = U_ZERO_ERROR;
            PlatformAgnostic::ICUHelpers::ScopedUFieldPositionIterator fpi(ufieldpositer_open(&status));
            if (ICU_FAILURE(status) || fpi == nullptr)
            {
                ThrowIcuFailure(scriptContext, status);
            }

            ScopedScratchArray<UChar, 256> buf;
            int32_t len = udat_formatForFields(df, x, buf.Data(), static_cast<int32_t>(buf.Capacity()), fpi, &status);
            if (ICU_BUFFER_FAILURE(status))
            {
                buf.Reserve(static_cast<size_t>(len) + 1, scriptContext);
                status = U_ZERO_ERROR;
                len = udat_formatForFields(df, x, buf.Data(), static_cast<int32_t>(buf.Capacity()), fpi, &status);
            }
            if (ICU_FAILURE(status) || len < 0)
            {
                ThrowIcuFailure(scriptContext, status);
            }

            const char16* sharedSrc = includeSourceShared ? _u("shared") : nullptr;
            ScopedScratchArray<RawPart, 32> parts;
            size_t partCount = 0;

            int32_t lastEnd = 0;
            int32_t partStart = 0;
            int32_t partEnd = 0;
            for (int32_t fieldKind = ufieldpositer_next(fpi, &partStart, &partEnd);
                 fieldKind >= 0;
                 fieldKind = ufieldpositer_next(fpi, &partStart, &partEnd))
            {
                if (partStart < lastEnd || partEnd > len || partStart >= partEnd)
                {
                    continue;
                }
                if (partStart > lastEnd)
                {
                    AppendPart(parts, &partCount, _u("literal"), sharedSrc, lastEnd, partStart, scriptContext);
                }
                AppendPart(parts, &partCount, MapDateFieldToPartType(fieldKind), sharedSrc, partStart, partEnd, scriptContext);
                lastEnd = partEnd;
            }
            if (lastEnd < len)
            {
                AppendPart(parts, &partCount, _u("literal"), sharedSrc, lastEnd, len, scriptContext);
            }

            return MaterializePartsArray(buf.Data(), len, parts.Data(), partCount, includeSourceShared, scriptContext);
        }

        UDateIntervalFormat* EnsureRangeFormatter(IntlDateTimeFormatState* state, ScriptContext* scriptContext)
        {
            UDateIntervalFormat* itv = state->GetRangeFormatter();
            if (itv != nullptr)
            {
                return itv;
            }

            IntlModern::ScopedAsciiString locAscii;
            if (!locAscii.Init(state->GetIcuLocaleStr()))
            {
                if (locAscii.IsOom())
                {
                    JavascriptError::ThrowOutOfMemoryError(scriptContext);
                }
                IntlModern::ThrowRangeErrorMessage(scriptContext, _u("Intl.DateTimeFormat: invalid internal locale"));
            }

            JavascriptString* tzStr = state->GetIcuTimeZoneStr();
            JavascriptString* skelStr = state->GetIntervalSkeletonStr();

            UErrorCode status = U_ZERO_ERROR;
            itv = udtitvfmt_open(
                locAscii.Data(),
                reinterpret_cast<const UChar*>(skelStr->GetString()),
                static_cast<int32_t>(skelStr->GetLength()),
                reinterpret_cast<const UChar*>(tzStr->GetString()),
                static_cast<int32_t>(tzStr->GetLength()),
                &status);
            if (ICU_FAILURE(status) || itv == nullptr)
            {
                if (itv != nullptr)
                {
                    udtitvfmt_close(itv);
                }
                ThrowIcuFailure(scriptContext, status);
            }
            state->SetRangeFormatter(itv);
            return itv;
        }

        bool AreTimesPracticallyEqualForFsd(double x, double y, int32 fsd)
        {
            if (x == y)
            {
                return true;
            }
            if (fsd == 1 || fsd == 2)
            {
                double unit = (fsd == 1) ? 100.0 : 10.0;
                return std::floor(x / unit) == std::floor(y / unit);
            }
            return false;
        }

        const char16* SourceForInterval(
            int32_t start,
            int32_t end,
            bool hasStartSpan,
            int32_t startSpanBegin,
            int32_t startSpanEnd,
            bool hasEndSpan,
            int32_t endSpanBegin,
            int32_t endSpanEnd)
        {
            if (hasStartSpan && start >= startSpanBegin && end <= startSpanEnd)
            {
                return _u("startRange");
            }
            if (hasEndSpan && start >= endSpanBegin && end <= endSpanEnd)
            {
                return _u("endRange");
            }
            return _u("shared");
        }

        // Split a literal range [gapStart, gapEnd) across start/end range span boundaries.
        void AppendLiteralGapWithSpans(
            ScopedScratchArray<RawPart, 32>& parts,
            size_t* inOutCount,
            int32_t gapStart,
            int32_t gapEnd,
            bool hasStartSpan,
            int32_t startSpanBegin,
            int32_t startSpanEnd,
            bool hasEndSpan,
            int32_t endSpanBegin,
            int32_t endSpanEnd,
            ScriptContext* scriptContext)
        {
            if (gapStart >= gapEnd)
            {
                return;
            }
            int32_t pts[6];
            size_t ptCount = 0;
            pts[ptCount++] = gapStart;
            pts[ptCount++] = gapEnd;
            if (hasStartSpan)
            {
                if (startSpanBegin > gapStart && startSpanBegin < gapEnd) pts[ptCount++] = startSpanBegin;
                if (startSpanEnd > gapStart && startSpanEnd < gapEnd) pts[ptCount++] = startSpanEnd;
            }
            if (hasEndSpan)
            {
                if (endSpanBegin > gapStart && endSpanBegin < gapEnd) pts[ptCount++] = endSpanBegin;
                if (endSpanEnd > gapStart && endSpanEnd < gapEnd) pts[ptCount++] = endSpanEnd;
            }
            // Insertion sort tiny boundary array (at most 6 entries).
            for (size_t i = 1; i < ptCount; ++i)
            {
                int32_t key = pts[i];
                size_t j = i;
                while (j > 0 && pts[j - 1] > key)
                {
                    pts[j] = pts[j - 1];
                    --j;
                }
                pts[j] = key;
            }
            for (size_t i = 0; i + 1 < ptCount; ++i)
            {
                int32_t a = pts[i];
                int32_t b = pts[i + 1];
                if (a < b)
                {
                    const char16* src = SourceForInterval(
                        a, b, hasStartSpan, startSpanBegin, startSpanEnd, hasEndSpan, endSpanBegin, endSpanEnd);
                    AppendPart(parts, inOutCount, _u("literal"), src, a, b, scriptContext);
                }
            }
        }

        Var FormatDateRangeCore(
            UDateFormat* df,
            UDateIntervalFormat* itv,
            int32 fsd,
            double x,
            double y,
            bool toParts,
            ScriptContext* scriptContext)
        {
            if (AreTimesPracticallyEqualForFsd(x, y, fsd))
            {
                return toParts
                    ? static_cast<Var>(FormatSingleDateToParts(df, x, true, scriptContext))
                    : static_cast<Var>(FormatSingleDateToString(df, x, scriptContext));
            }

            Assert(itv != nullptr);

            UErrorCode status = U_ZERO_ERROR;
            const UCalendar* baseCal = udat_getCalendar(df);
            if (baseCal == nullptr)
            {
                ThrowIcuFailure(scriptContext, U_INTERNAL_PROGRAM_ERROR);
            }
            PlatformAgnostic::ICUHelpers::ScopedUCalendar fromCal(ucal_clone(baseCal, &status));
            if (ICU_FAILURE(status) || fromCal == nullptr)
            {
                ThrowIcuFailure(scriptContext, status);
            }
            PlatformAgnostic::ICUHelpers::ScopedUCalendar toCal(ucal_clone(baseCal, &status));
            if (ICU_FAILURE(status) || toCal == nullptr)
            {
                ThrowIcuFailure(scriptContext, status);
            }

            ucal_setMillis(fromCal, x, &status);
            if (ICU_FAILURE(status))
            {
                ThrowIcuFailure(scriptContext, status);
            }
            ucal_setMillis(toCal, y, &status);
            if (ICU_FAILURE(status))
            {
                ThrowIcuFailure(scriptContext, status);
            }

            PlatformAgnostic::ICUHelpers::ScopedUFormattedDateInterval formattedRange(udtitvfmt_openResult(&status));
            if (ICU_FAILURE(status) || formattedRange == nullptr)
            {
                ThrowIcuFailure(scriptContext, status);
            }

            udtitvfmt_formatCalendarToResult(itv, fromCal, toCal, formattedRange, &status);
            if (ICU_FAILURE(status))
            {
                ThrowIcuFailure(scriptContext, status);
            }

            const UFormattedValue* fv = udtitvfmt_resultAsValue(formattedRange, &status);
            if (ICU_FAILURE(status) || fv == nullptr)
            {
                ThrowIcuFailure(scriptContext, status);
            }

            int32_t strLen = 0;
            const UChar* str = ufmtval_getString(fv, &strLen, &status);
            if (ICU_FAILURE(status) || str == nullptr || strLen < 0)
            {
                ThrowIcuFailure(scriptContext, status);
            }

            PlatformAgnostic::ICUHelpers::ScopedUConstrainedFieldPosition cfpos(ucfpos_open(&status));
            if (ICU_FAILURE(status) || cfpos == nullptr)
            {
                ThrowIcuFailure(scriptContext, status);
            }

            bool hasStartSpan = false;
            int32_t startSpanBegin = 0;
            int32_t startSpanEnd = 0;
            bool hasEndSpan = false;
            int32_t endSpanBegin = 0;
            int32_t endSpanEnd = 0;

            struct DateFieldSpan
            {
                int32_t field;
                int32_t start;
                int32_t end;
            };
            ScopedScratchArray<DateFieldSpan, 32> dateFields;
            size_t fieldCount = 0;

            while (ufmtval_nextPosition(fv, cfpos, &status))
            {
                if (ICU_FAILURE(status))
                {
                    ThrowIcuFailure(scriptContext, status);
                }
                int32_t cat = ucfpos_getCategory(cfpos, &status);
                int32_t fld = ucfpos_getField(cfpos, &status);
                int32_t begin = 0;
                int32_t limit = 0;
                ucfpos_getIndexes(cfpos, &begin, &limit, &status);
                if (ICU_FAILURE(status))
                {
                    ThrowIcuFailure(scriptContext, status);
                }
                if (begin < 0 || limit > strLen || begin >= limit)
                {
                    continue;
                }
                if (cat == UFIELD_CATEGORY_DATE_INTERVAL_SPAN)
                {
                    if (fld == 0)
                    {
                        hasStartSpan = true;
                        startSpanBegin = begin;
                        startSpanEnd = limit;
                    }
                    else if (fld == 1)
                    {
                        hasEndSpan = true;
                        endSpanBegin = begin;
                        endSpanEnd = limit;
                    }
                }
                else if (cat == UFIELD_CATEGORY_DATE && toParts)
                {
                    dateFields.Reserve(fieldCount + 1, scriptContext);
                    dateFields.Data()[fieldCount++] = { fld, begin, limit };
                }
            }
            if (ICU_FAILURE(status))
            {
                ThrowIcuFailure(scriptContext, status);
            }

            // If ICU collapsed the interval to a single date (no start/end spans), use
            // dateFormat directly so formatRange/formatRangeToParts match format/formatToParts
            // identically (including dateStyle/timeStyle connectors).
            if (!hasStartSpan && !hasEndSpan)
            {
                return toParts
                    ? static_cast<Var>(FormatSingleDateToParts(df, x, true, scriptContext))
                    : static_cast<Var>(FormatSingleDateToString(df, x, scriptContext));
            }

            if (!toParts)
            {
                return IntlModern::CreateUtf16String(str, strLen, scriptContext);
            }

            ScopedScratchArray<RawPart, 32> parts;
            size_t partCount = 0;
            int32_t lastEnd = 0;
            for (size_t i = 0; i < fieldCount; ++i)
            {
                const DateFieldSpan& f = dateFields.Data()[i];
                if (f.start < lastEnd)
                {
                    continue;
                }
                if (f.start > lastEnd)
                {
                    AppendLiteralGapWithSpans(
                        parts, &partCount, lastEnd, f.start,
                        hasStartSpan, startSpanBegin, startSpanEnd,
                        hasEndSpan, endSpanBegin, endSpanEnd,
                        scriptContext);
                }
                const char16* src = SourceForInterval(
                    f.start, f.end,
                    hasStartSpan, startSpanBegin, startSpanEnd,
                    hasEndSpan, endSpanBegin, endSpanEnd);
                AppendPart(parts, &partCount, MapDateFieldToPartType(f.field), src, f.start, f.end, scriptContext);
                lastEnd = f.end;
            }
            if (lastEnd < strLen)
            {
                AppendLiteralGapWithSpans(
                    parts, &partCount, lastEnd, strLen,
                    hasStartSpan, startSpanBegin, startSpanEnd,
                    hasEndSpan, endSpanBegin, endSpanEnd,
                    scriptContext);
            }

            return MaterializePartsArray(str, strLen, parts.Data(), partCount, true, scriptContext);
        }

        Var FormatDateRangeImpl(
            IntlDateTimeFormatState* state,
            double x,
            double y,
            bool toParts,
            ScriptContext* scriptContext)
        {
            UDateFormat* df = state->GetDateFormat();
            int32 fsd = state->GetFractionalSecondDigits();
            if (AreTimesPracticallyEqualForFsd(x, y, fsd))
            {
                return toParts
                    ? static_cast<Var>(FormatSingleDateToParts(df, x, true, scriptContext))
                    : static_cast<Var>(FormatSingleDateToString(df, x, scriptContext));
            }
            UDateIntervalFormat* itv = EnsureRangeFormatter(state, scriptContext);
            return FormatDateRangeCore(df, itv, fsd, x, y, toParts, scriptContext);
        }

        // Extracts a self-contained stack POD TemporalFormatInput from any of the 7 date/time
        // Temporal objects. Returns false for Temporal.Duration and all non-Temporal values so
        // they fall through to legacy ToNumber coercion per ECMA-402 ToDateTimeFormattable.
        bool TryExtractTemporalFormatInput(Var val, IntlDateTimeFormat::TemporalFormatInput* out)
        {
            Temporal::TemporalState* raw = Temporal::TryGetAnyState(val);
            if (raw == nullptr)
            {
                return false;
            }
            out->calendarId = nullptr;
            out->timeZoneId[0] = '\0';

            switch (raw->GetKind())
            {
            case Temporal::TemporalKind::Instant:
            {
                Temporal::TemporalInstantState* st = static_cast<Temporal::TemporalInstantState*>(raw);
                out->kind = IntlDateTimeFormat::TemporalFormatKind::Instant;
                out->epochMs = static_cast<double>(
                    Temporal::FloorDiv128(st->GetEpochNanoseconds(), Temporal::kNsPerMillisecond));
                return true;
            }
            case Temporal::TemporalKind::PlainDate:
            {
                Temporal::TemporalPlainDateState* st = static_cast<Temporal::TemporalPlainDateState*>(raw);
                Temporal::IsoDateRecord iso = st->ToIsoDate();
                out->kind = IntlDateTimeFormat::TemporalFormatKind::PlainDate;
                out->epochMs = static_cast<double>(Temporal::IsoDateToEpochDays(iso.year, iso.month, iso.day)) * 86400000.0 + 43200000.0;
                out->calendarId = Temporal::CalendarIdToAscii(st->GetCalendarId());
                return true;
            }
            case Temporal::TemporalKind::PlainTime:
            {
                Temporal::TemporalPlainTimeState* st = static_cast<Temporal::TemporalPlainTimeState*>(raw);
                out->kind = IntlDateTimeFormat::TemporalFormatKind::PlainTime;
                out->epochMs = static_cast<double>(
                    (static_cast<int64>(st->GetHour()) * 3600LL +
                     static_cast<int64>(st->GetMinute()) * 60LL +
                     static_cast<int64>(st->GetSecond())) * 1000LL +
                    static_cast<int64>(st->GetMillisecond()));
                return true;
            }
            case Temporal::TemporalKind::PlainDateTime:
            {
                Temporal::TemporalPlainDateTimeState* st = static_cast<Temporal::TemporalPlainDateTimeState*>(raw);
                Temporal::PlainDateTimeRecord rec = st->ToRecord();
                double dayMs = static_cast<double>(Temporal::IsoDateToEpochDays(rec.date.year, rec.date.month, rec.date.day)) * 86400000.0;
                double timeMs = static_cast<double>(
                    (static_cast<int64>(rec.time.hour) * 3600LL +
                     static_cast<int64>(rec.time.minute) * 60LL +
                     static_cast<int64>(rec.time.second)) * 1000LL +
                    static_cast<int64>(rec.time.millisecond));
                out->kind = IntlDateTimeFormat::TemporalFormatKind::PlainDateTime;
                out->epochMs = dayMs + timeMs;
                out->calendarId = Temporal::CalendarIdToAscii(rec.calendarId);
                return true;
            }
            case Temporal::TemporalKind::PlainYearMonth:
            {
                Temporal::TemporalPlainYearMonthState* st = static_cast<Temporal::TemporalPlainYearMonthState*>(raw);
                Temporal::IsoDateRecord iso = st->ToIsoDate();
                out->kind = IntlDateTimeFormat::TemporalFormatKind::PlainYearMonth;
                out->epochMs = static_cast<double>(Temporal::IsoDateToEpochDays(iso.year, iso.month, iso.day)) * 86400000.0 + 43200000.0;
                out->calendarId = Temporal::CalendarIdToAscii(st->GetCalendarId());
                return true;
            }
            case Temporal::TemporalKind::PlainMonthDay:
            {
                Temporal::TemporalPlainMonthDayState* st = static_cast<Temporal::TemporalPlainMonthDayState*>(raw);
                Temporal::IsoDateRecord iso = st->ToIsoDate();
                out->kind = IntlDateTimeFormat::TemporalFormatKind::PlainMonthDay;
                out->epochMs = static_cast<double>(Temporal::IsoDateToEpochDays(iso.year, iso.month, iso.day)) * 86400000.0 + 43200000.0;
                out->calendarId = Temporal::CalendarIdToAscii(st->GetCalendarId());
                return true;
            }
            case Temporal::TemporalKind::ZonedDateTime:
            {
                Temporal::TemporalZonedDateTimeState* st = static_cast<Temporal::TemporalZonedDateTimeState*>(raw);
                out->kind = IntlDateTimeFormat::TemporalFormatKind::ZonedDateTime;
                out->epochMs = static_cast<double>(
                    Temporal::FloorDiv128(st->GetEpochNanoseconds(), Temporal::kNsPerMillisecond));
                out->calendarId = Temporal::CalendarIdToAscii(st->GetCalendarId());
                JavascriptString* tzStr = st->GetTimeZoneIdString();
                if (tzStr != nullptr)
                {
                    charcount_t tzLen = tzStr->GetLength();
                    if (tzLen < sizeof(out->timeZoneId))
                    {
                        const char16* chars = tzStr->GetString();
                        for (charcount_t i = 0; i < tzLen; ++i)
                        {
                            out->timeZoneId[i] = static_cast<char>(chars[i] & 0x7F);
                        }
                        out->timeZoneId[tzLen] = '\0';
                    }
                }
                return true;
            }
            default:
                return false;
            }
        }

        void CheckTemporalCalendarCompatibility(
            IntlDateTimeFormat::TemporalFormatKind kind,
            const char* inputCalendarId,
            JavascriptString* dtfCalendarStr,
            ScriptContext* scriptContext)
        {
            if (kind == IntlDateTimeFormat::TemporalFormatKind::Instant ||
                kind == IntlDateTimeFormat::TemporalFormatKind::PlainTime)
            {
                return;
            }
            Assert(inputCalendarId != nullptr && dtfCalendarStr != nullptr);

            IntlModern::ScopedAsciiString dtfCalAscii;
            if (!dtfCalAscii.Init(dtfCalendarStr))
            {
                if (dtfCalAscii.IsOom())
                {
                    JavascriptError::ThrowOutOfMemoryError(scriptContext);
                }
                IntlModern::ThrowRangeErrorMessage(scriptContext, _u("Intl.DateTimeFormat: incompatible calendar"));
            }

            bool strictMatch =
                (kind == IntlDateTimeFormat::TemporalFormatKind::PlainYearMonth ||
                 kind == IntlDateTimeFormat::TemporalFormatKind::PlainMonthDay);
            if (!strictMatch && strcmp(inputCalendarId, "iso8601") == 0)
            {
                return;
            }
            if (strcmp(inputCalendarId, dtfCalAscii.Data()) != 0)
            {
                IntlModern::ThrowRangeErrorMessage(
                    scriptContext,
                    _u("Intl.DateTimeFormat: Temporal object calendar does not match DateTimeFormat calendar"));
            }
        }

        uint8 DowngradeFullLongStyleToMedium(uint8 styleCode)
        {
            if (styleCode == 1 || styleCode == 2)
            {
                return 3; // UDAT_MEDIUM
            }
            return styleCode;
        }

        bool IsYearMonthSkeletonChar(UChar ch)
        {
            return ch == 'G' || ch == 'y' || ch == 'Y' || ch == 'u' ||
                ch == 'U' || ch == 'r' || ch == 'M' || ch == 'L';
        }

        bool IsMonthDaySkeletonChar(UChar ch)
        {
            return ch == 'M' || ch == 'L' || ch == 'd';
        }

        // Synthesizes a call-local owned UDateFormat* tailored for a specific Temporal type per
        // ECMA-402 GetDateTimeFormat / AdjustDateTimeFormatOptions. Never mutates any cached
        // IntlDateTimeFormatState; caller immediately adopts the returned handle in ScopedUDateFormat.
        UDateFormat* SynthesizeTemporalDateFormat(
            const RequestedOptions& req,
            const char* baseIcuLocale,
            const char* baseIcuTimeZone,
            IntlDateTimeFormat::TemporalFormatKind kind,
            char* outFinalIcuLocale,
            size_t finalLocaleCap,
            char* outFinalIcuTz,
            size_t finalTzCap,
            UChar* outIntervalSkeleton,
            size_t skelCap,
            int32_t* outIntervalSkeletonLen,
            int32* outEffectiveFsd,
            ScriptContext* scriptContext)
        {
            const bool isPlain =
                (kind != IntlDateTimeFormat::TemporalFormatKind::Instant &&
                 kind != IntlDateTimeFormat::TemporalFormatKind::ZonedDateTime);
            const char* chosenTz = isPlain ? "UTC" : baseIcuTimeZone;
            size_t tzLen = strlen(chosenTz);
            if (tzLen >= finalTzCap)
            {
                IntlModern::ThrowRangeErrorMessage(scriptContext, _u("Intl.DateTimeFormat: invalid internal timeZone"));
            }
            js_memcpy_s(outFinalIcuTz, finalTzCap, chosenTz, tzLen + 1);

            size_t locLen = strlen(baseIcuLocale);
            if (locLen >= finalLocaleCap)
            {
                IntlModern::ThrowRangeErrorMessage(scriptContext, _u("Intl.DateTimeFormat: invalid internal locale"));
            }
            js_memcpy_s(outFinalIcuLocale, finalLocaleCap, baseIcuLocale, locLen + 1);

            UChar tzU16[128];
            Assert(tzLen < _countof(tzU16));
            for (size_t i = 0; i < tzLen; ++i)
            {
                tzU16[i] = static_cast<UChar>(static_cast<unsigned char>(chosenTz[i]));
            }
            tzU16[tzLen] = 0;

            if (outEffectiveFsd != nullptr)
            {
                *outEffectiveFsd = 0;
            }
            if (outIntervalSkeletonLen != nullptr)
            {
                *outIntervalSkeletonLen = 0;
            }
            if (outIntervalSkeleton != nullptr && skelCap > 0)
            {
                outIntervalSkeleton[0] = 0;
            }

            if ((req.flags & kReqFlagHasStyle) != 0)
            {
                uint8 effDateStyle = 0;
                uint8 effTimeStyle = 0;
                bool filterYearMonth = false;
                bool filterMonthDay = false;

                switch (kind)
                {
                case IntlDateTimeFormat::TemporalFormatKind::Instant:
                case IntlDateTimeFormat::TemporalFormatKind::ZonedDateTime:
                    effDateStyle = req.dateStyle;
                    effTimeStyle = req.timeStyle;
                    break;
                case IntlDateTimeFormat::TemporalFormatKind::PlainDateTime:
                    effDateStyle = req.dateStyle;
                    effTimeStyle = DowngradeFullLongStyleToMedium(req.timeStyle);
                    break;
                case IntlDateTimeFormat::TemporalFormatKind::PlainDate:
                    if (req.dateStyle == 0)
                    {
                        JavascriptError::ThrowTypeError(
                            scriptContext,
                            JSERR_FunctionArgument_Invalid,
                            _u("Intl.DateTimeFormat: cannot format Temporal.PlainDate with timeStyle only"));
                    }
                    effDateStyle = req.dateStyle;
                    break;
                case IntlDateTimeFormat::TemporalFormatKind::PlainTime:
                    if (req.timeStyle == 0)
                    {
                        JavascriptError::ThrowTypeError(
                            scriptContext,
                            JSERR_FunctionArgument_Invalid,
                            _u("Intl.DateTimeFormat: cannot format Temporal.PlainTime with dateStyle only"));
                    }
                    effTimeStyle = DowngradeFullLongStyleToMedium(req.timeStyle);
                    break;
                case IntlDateTimeFormat::TemporalFormatKind::PlainYearMonth:
                    if (req.dateStyle == 0)
                    {
                        JavascriptError::ThrowTypeError(
                            scriptContext,
                            JSERR_FunctionArgument_Invalid,
                            _u("Intl.DateTimeFormat: cannot format Temporal.PlainYearMonth with timeStyle only"));
                    }
                    effDateStyle = req.dateStyle;
                    filterYearMonth = true;
                    break;
                case IntlDateTimeFormat::TemporalFormatKind::PlainMonthDay:
                    if (req.dateStyle == 0)
                    {
                        JavascriptError::ThrowTypeError(
                            scriptContext,
                            JSERR_FunctionArgument_Invalid,
                            _u("Intl.DateTimeFormat: cannot format Temporal.PlainMonthDay with timeStyle only"));
                    }
                    effDateStyle = req.dateStyle;
                    filterMonthDay = true;
                    break;
                }

                if (effTimeStyle != 0 && req.hourCycle != 0)
                {
                    const char* hcStr = DecodeHourCycleCode(req.hourCycle);
                    if (hcStr != nullptr)
                    {
                        SetIcuKeyword("hours", hcStr, outFinalIcuLocale, finalLocaleCap, scriptContext);
                    }
                }

                UErrorCode status = U_ZERO_ERROR;
                if (filterYearMonth || filterMonthDay)
                {
                    PlatformAgnostic::ICUHelpers::ScopedUDateFormat styleDf(
                        udat_open(
                            UDAT_NONE,
                            DecodeIcuStyleCode(effDateStyle),
                            outFinalIcuLocale,
                            tzU16,
                            static_cast<int32_t>(tzLen),
                            nullptr,
                            0,
                            &status));
                    if (ICU_FAILURE(status) || styleDf == nullptr)
                    {
                        ThrowIcuFailure(scriptContext, status);
                    }

                    UChar rawPat[256];
                    int32_t rawPatLen = udat_toPattern(
                        styleDf, FALSE, rawPat, static_cast<int32_t>(_countof(rawPat)), &status);
                    if (ICU_FAILURE(status) || rawPatLen < 0 || rawPatLen >= static_cast<int32_t>(_countof(rawPat)))
                    {
                        ThrowIcuFailure(scriptContext, status);
                    }

                    PlatformAgnostic::ICUHelpers::ScopedUDateTimePatternGenerator dtpg(
                        udatpg_open(outFinalIcuLocale, &status));
                    if (ICU_FAILURE(status) || dtpg == nullptr)
                    {
                        ThrowIcuFailure(scriptContext, status);
                    }

                    UChar rawSkel[128];
                    int32_t rawSkelLen = udatpg_getSkeleton(
                        dtpg, rawPat, rawPatLen, rawSkel, static_cast<int32_t>(_countof(rawSkel)), &status);
                    if (ICU_FAILURE(status) || rawSkelLen < 0 || rawSkelLen >= static_cast<int32_t>(_countof(rawSkel)))
                    {
                        ThrowIcuFailure(scriptContext, status);
                    }

                    UChar filtSkel[128];
                    int32_t filtLen = 0;
                    for (int32_t i = 0; i < rawSkelLen; ++i)
                    {
                        bool keep = filterYearMonth
                            ? IsYearMonthSkeletonChar(rawSkel[i])
                            : IsMonthDaySkeletonChar(rawSkel[i]);
                        if (keep && filtLen + 1 < static_cast<int32_t>(_countof(filtSkel)))
                        {
                            filtSkel[filtLen++] = rawSkel[i];
                        }
                    }
                    if (filtLen == 0)
                    {
                        if (filterYearMonth)
                        {
                            filtSkel[0] = 'y';
                            filtSkel[1] = 'M';
                            filtLen = 2;
                        }
                        else
                        {
                            filtSkel[0] = 'M';
                            filtSkel[1] = 'd';
                            filtLen = 2;
                        }
                    }
                    filtSkel[filtLen] = 0;

                    if (outIntervalSkeleton != nullptr && outIntervalSkeletonLen != nullptr &&
                        static_cast<size_t>(filtLen) < skelCap)
                    {
                        js_memcpy_s(outIntervalSkeleton, skelCap * sizeof(UChar), filtSkel, static_cast<size_t>(filtLen + 1) * sizeof(UChar));
                        *outIntervalSkeletonLen = filtLen;
                    }

                    UChar finalPat[256];
                    int32_t finalPatLen = udatpg_getBestPatternWithOptions(
                        dtpg,
                        filtSkel,
                        filtLen,
                        UDATPG_MATCH_HOUR_FIELD_LENGTH,
                        finalPat,
                        static_cast<int32_t>(_countof(finalPat)),
                        &status);
                    if (ICU_FAILURE(status) || finalPatLen < 0 || finalPatLen >= static_cast<int32_t>(_countof(finalPat)))
                    {
                        ThrowIcuFailure(scriptContext, status);
                    }

                    UDateFormat* df = udat_open(
                        UDAT_PATTERN,
                        UDAT_PATTERN,
                        outFinalIcuLocale,
                        tzU16,
                        static_cast<int32_t>(tzLen),
                        finalPat,
                        finalPatLen,
                        &status);
                    if (ICU_FAILURE(status) || df == nullptr)
                    {
                        if (df != nullptr)
                        {
                            udat_close(df);
                        }
                        ThrowIcuFailure(scriptContext, status);
                    }
                    try
                    {
                        SetProlepticGregorianIfApplicable(df, scriptContext);
                    }
                    catch (...)
                    {
                        udat_close(df);
                        throw;
                    }
                    return df;
                }

                UDateFormat* df = udat_open(
                    DecodeIcuStyleCode(effTimeStyle),
                    DecodeIcuStyleCode(effDateStyle),
                    outFinalIcuLocale,
                    tzU16,
                    static_cast<int32_t>(tzLen),
                    nullptr,
                    0,
                    &status);
                if (ICU_FAILURE(status) || df == nullptr)
                {
                    if (df != nullptr)
                    {
                        udat_close(df);
                    }
                    ThrowIcuFailure(scriptContext, status);
                }
                try
                {
                    SetProlepticGregorianIfApplicable(df, scriptContext);
                    if (outIntervalSkeleton != nullptr && outIntervalSkeletonLen != nullptr)
                    {
                        UChar pat[256];
                        int32_t patLen = udat_toPattern(
                            df, FALSE, pat, static_cast<int32_t>(_countof(pat)), &status);
                        if (ICU_FAILURE(status) || patLen < 0 || patLen >= static_cast<int32_t>(_countof(pat)))
                        {
                            ThrowIcuFailure(scriptContext, status);
                        }
                        PlatformAgnostic::ICUHelpers::ScopedUDateTimePatternGenerator dtpg(
                            udatpg_open(outFinalIcuLocale, &status));
                        if (ICU_FAILURE(status) || dtpg == nullptr)
                        {
                            ThrowIcuFailure(scriptContext, status);
                        }
                        int32_t sLen = udatpg_getSkeleton(
                            dtpg, pat, patLen, outIntervalSkeleton, static_cast<int32_t>(skelCap), &status);
                        if (ICU_FAILURE(status) || sLen < 0 || static_cast<size_t>(sLen) >= skelCap)
                        {
                            ThrowIcuFailure(scriptContext, status);
                        }
                        outIntervalSkeleton[sLen] = 0;
                        *outIntervalSkeletonLen = sLen;
                    }
                }
                catch (...)
                {
                    udat_close(df);
                    throw;
                }
                return df;
            }

            // Component mode: either apply per-type defaults (when no primary component was
            // requested) or filter the requested components to the type's allowed subset.
            RequestedOptions eff = {};
            if ((req.flags & kReqFlagHasPrimary) == 0)
            {
                switch (kind)
                {
                case IntlDateTimeFormat::TemporalFormatKind::Instant:
                    eff.era = req.era;
                    eff.year = 1;
                    eff.month = 1;
                    eff.day = 1;
                    eff.hour = 1;
                    eff.minute = 1;
                    eff.second = 1;
                    eff.timeZoneName = req.timeZoneName;
                    break;
                case IntlDateTimeFormat::TemporalFormatKind::ZonedDateTime:
                    eff.era = req.era;
                    eff.year = 1;
                    eff.month = 1;
                    eff.day = 1;
                    eff.hour = 1;
                    eff.minute = 1;
                    eff.second = 1;
                    eff.timeZoneName = (req.timeZoneName != 0) ? req.timeZoneName : 1; // "short"
                    break;
                case IntlDateTimeFormat::TemporalFormatKind::PlainDateTime:
                    eff.era = req.era;
                    eff.year = 1;
                    eff.month = 1;
                    eff.day = 1;
                    eff.hour = 1;
                    eff.minute = 1;
                    eff.second = 1;
                    break;
                case IntlDateTimeFormat::TemporalFormatKind::PlainDate:
                    eff.era = req.era;
                    eff.year = 1;
                    eff.month = 1;
                    eff.day = 1;
                    break;
                case IntlDateTimeFormat::TemporalFormatKind::PlainTime:
                    eff.hour = 1;
                    eff.minute = 1;
                    eff.second = 1;
                    break;
                case IntlDateTimeFormat::TemporalFormatKind::PlainYearMonth:
                    eff.era = req.era;
                    eff.year = 1;
                    eff.month = 1;
                    break;
                case IntlDateTimeFormat::TemporalFormatKind::PlainMonthDay:
                    eff.month = 1;
                    eff.day = 1;
                    break;
                }
            }
            else
            {
                switch (kind)
                {
                case IntlDateTimeFormat::TemporalFormatKind::Instant:
                case IntlDateTimeFormat::TemporalFormatKind::ZonedDateTime:
                    eff = req;
                    break;
                case IntlDateTimeFormat::TemporalFormatKind::PlainDateTime:
                    eff = req;
                    eff.timeZoneName = 0;
                    break;
                case IntlDateTimeFormat::TemporalFormatKind::PlainDate:
                    eff.weekday = req.weekday;
                    eff.era = req.era;
                    eff.year = req.year;
                    eff.month = req.month;
                    eff.day = req.day;
                    break;
                case IntlDateTimeFormat::TemporalFormatKind::PlainTime:
                    eff.dayPeriod = req.dayPeriod;
                    eff.hour = req.hour;
                    eff.minute = req.minute;
                    eff.second = req.second;
                    eff.fsd = req.fsd;
                    break;
                case IntlDateTimeFormat::TemporalFormatKind::PlainYearMonth:
                    eff.era = req.era;
                    eff.year = req.year;
                    eff.month = req.month;
                    break;
                case IntlDateTimeFormat::TemporalFormatKind::PlainMonthDay:
                    eff.month = req.month;
                    eff.day = req.day;
                    break;
                }

                bool hasAnyAllowed =
                    eff.weekday != 0 || eff.era != 0 || eff.year != 0 || eff.month != 0 ||
                    eff.day != 0 || eff.dayPeriod != 0 || eff.hour != 0 || eff.minute != 0 ||
                    eff.second != 0 || eff.fsd != 0 || eff.timeZoneName != 0;
                if (!hasAnyAllowed)
                {
                    JavascriptError::ThrowTypeError(
                        scriptContext,
                        JSERR_FunctionArgument_Invalid,
                        _u("Intl.DateTimeFormat: no overlapping format options for Temporal object"));
                }
            }

            if (outEffectiveFsd != nullptr)
            {
                *outEffectiveFsd = static_cast<int32>(eff.fsd);
            }

            const char* effectiveHc = nullptr;
            if (eff.hour != 0 && req.hourCycle != 0)
            {
                effectiveHc = DecodeHourCycleCode(req.hourCycle);
                if (effectiveHc != nullptr)
                {
                    SetIcuKeyword("hours", effectiveHc, outFinalIcuLocale, finalLocaleCap, scriptContext);
                }
            }

            UChar skel[128];
            size_t skelLen = 0;
            BuildSkeletonFromRequested(eff, skel, _countof(skel), &skelLen);

            if (outIntervalSkeleton != nullptr && outIntervalSkeletonLen != nullptr && skelLen < skelCap)
            {
                js_memcpy_s(outIntervalSkeleton, skelCap * sizeof(UChar), skel, (skelLen + 1) * sizeof(UChar));
                *outIntervalSkeletonLen = static_cast<int32_t>(skelLen);
            }

            UErrorCode status = U_ZERO_ERROR;
            PlatformAgnostic::ICUHelpers::ScopedUDateTimePatternGenerator dtpg(
                udatpg_open(outFinalIcuLocale, &status));
            if (ICU_FAILURE(status) || dtpg == nullptr)
            {
                ThrowIcuFailure(scriptContext, status);
            }

            const UDateTimePatternMatchOptions matchOpts =
                (eff.hour == 2) ? UDATPG_MATCH_HOUR_FIELD_LENGTH : UDATPG_MATCH_NO_OPTIONS;
            UChar pattern[256];
            int32_t patLen = udatpg_getBestPatternWithOptions(
                dtpg,
                skel,
                static_cast<int32_t>(skelLen),
                matchOpts,
                pattern,
                static_cast<int32_t>(_countof(pattern)),
                &status);
            if (ICU_FAILURE(status) || patLen < 0 || patLen >= static_cast<int32_t>(_countof(pattern)))
            {
                ThrowIcuFailure(scriptContext, status);
            }
            pattern[patLen] = 0;

            if (effectiveHc != nullptr)
            {
                ReplaceHourCycleInPattern(pattern, patLen, HourCycleToSymbol(effectiveHc));
            }

            UDateFormat* df = udat_open(
                UDAT_PATTERN,
                UDAT_PATTERN,
                outFinalIcuLocale,
                tzU16,
                static_cast<int32_t>(tzLen),
                pattern,
                patLen,
                &status);
            if (ICU_FAILURE(status) || df == nullptr)
            {
                if (df != nullptr)
                {
                    udat_close(df);
                }
                ThrowIcuFailure(scriptContext, status);
            }
            try
            {
                SetProlepticGregorianIfApplicable(df, scriptContext);
            }
            catch (...)
            {
                udat_close(df);
                throw;
            }
            return df;
        }

        // Returns true when state->dateFormat (and state->rangeFormatter) already matches
        // ECMA-402 formatting for Temporal.Instant (either explicit style mode or at least one
        // explicit primary component), so Instant can reuse state->dateFormat with zero mutation.
        bool CanReuseMainFormatterForInstant(const RequestedOptions& req)
        {
            return (req.flags & (kReqFlagHasStyle | kReqFlagHasPrimary)) != 0;
        }

        // Lazily opens and caches the per-Temporal-kind UDateFormat* on IntlDateTimeFormatState.
        // Calendar compatibility checks must run BEFORE calling this helper; option/style overlap
        // validation runs inside SynthesizeTemporalDateFormat before any handle is published.
        UDateFormat* EnsureTemporalDateFormat(
            IntlDateTimeFormatState* state,
            IntlDateTimeFormat::TemporalFormatKind kind,
            int32* outEffectiveFsd,
            ScriptContext* scriptContext)
        {
            size_t slot = static_cast<size_t>(kind);
            Assert(slot < IntlDateTimeFormatState::kTemporalCacheSlots);
            UDateFormat* cached = state->GetTemporalDateFormat(slot);
            if (cached != nullptr)
            {
                if (outEffectiveFsd != nullptr)
                {
                    *outEffectiveFsd = state->GetTemporalEffectiveFsd(slot);
                }
                return cached;
            }

            IntlModern::ScopedAsciiString baseLoc;
            if (!baseLoc.Init(state->GetIcuLocaleStr()))
            {
                if (baseLoc.IsOom())
                {
                    JavascriptError::ThrowOutOfMemoryError(scriptContext);
                }
                IntlModern::ThrowRangeErrorMessage(scriptContext, _u("Intl.DateTimeFormat: invalid internal locale"));
            }
            IntlModern::ScopedAsciiString baseTz;
            if (!baseTz.Init(state->GetIcuTimeZoneStr()))
            {
                if (baseTz.IsOom())
                {
                    JavascriptError::ThrowOutOfMemoryError(scriptContext);
                }
                IntlModern::ThrowRangeErrorMessage(scriptContext, _u("Intl.DateTimeFormat: invalid internal timeZone"));
            }

            char finalIcuLocale[ULOC_FULLNAME_CAPACITY + 96];
            char finalIcuTz[128];
            int32 effectiveFsd = 0;
            UDateFormat* df = SynthesizeTemporalDateFormat(
                state->GetRequestedOptions(),
                baseLoc.Data(),
                baseTz.Data(),
                kind,
                finalIcuLocale,
                sizeof(finalIcuLocale),
                finalIcuTz,
                sizeof(finalIcuTz),
                nullptr,
                0,
                nullptr,
                &effectiveFsd,
                scriptContext);

            state->SetTemporalDateFormat(slot, df, effectiveFsd);
            if (outEffectiveFsd != nullptr)
            {
                *outEffectiveFsd = effectiveFsd;
            }
            return df;
        }

        // Lazily opens and caches the per-Temporal-kind UDateIntervalFormat* on
        // IntlDateTimeFormatState, deriving its skeleton from the already-cached UDateFormat*.
        UDateIntervalFormat* EnsureTemporalRangeFormatter(
            IntlDateTimeFormatState* state,
            IntlDateTimeFormat::TemporalFormatKind kind,
            UDateFormat* df,
            ScriptContext* scriptContext)
        {
            size_t slot = static_cast<size_t>(kind);
            Assert(slot < IntlDateTimeFormatState::kTemporalCacheSlots && df != nullptr);
            UDateIntervalFormat* cached = state->GetTemporalRangeFormat(slot);
            if (cached != nullptr)
            {
                return cached;
            }

            IntlModern::ScopedAsciiString baseLoc;
            if (!baseLoc.Init(state->GetIcuLocaleStr()))
            {
                if (baseLoc.IsOom())
                {
                    JavascriptError::ThrowOutOfMemoryError(scriptContext);
                }
                IntlModern::ThrowRangeErrorMessage(scriptContext, _u("Intl.DateTimeFormat: invalid internal locale"));
            }
            IntlModern::ScopedAsciiString baseTz;
            if (!baseTz.Init(state->GetIcuTimeZoneStr()))
            {
                if (baseTz.IsOom())
                {
                    JavascriptError::ThrowOutOfMemoryError(scriptContext);
                }
                IntlModern::ThrowRangeErrorMessage(scriptContext, _u("Intl.DateTimeFormat: invalid internal timeZone"));
            }

            const RequestedOptions& req = state->GetRequestedOptions();
            const bool isPlain =
                (kind != IntlDateTimeFormat::TemporalFormatKind::Instant &&
                 kind != IntlDateTimeFormat::TemporalFormatKind::ZonedDateTime);
            const char* chosenTz = isPlain ? "UTC" : baseTz.Data();
            size_t tzLen = strlen(chosenTz);
            UChar tzU16[128];
            if (tzLen >= _countof(tzU16))
            {
                IntlModern::ThrowRangeErrorMessage(scriptContext, _u("Intl.DateTimeFormat: invalid internal timeZone"));
            }
            for (size_t i = 0; i < tzLen; ++i)
            {
                tzU16[i] = static_cast<UChar>(static_cast<unsigned char>(chosenTz[i]));
            }
            tzU16[tzLen] = 0;

            char finalIcuLocale[ULOC_FULLNAME_CAPACITY + 96];
            size_t locLen = baseLoc.Length();
            if (locLen >= sizeof(finalIcuLocale))
            {
                IntlModern::ThrowRangeErrorMessage(scriptContext, _u("Intl.DateTimeFormat: invalid internal locale"));
            }
            js_memcpy_s(finalIcuLocale, sizeof(finalIcuLocale), baseLoc.Data(), locLen + 1);

            UChar intervalSkel[128];
            int32_t intervalSkelLen = 0;

            if ((req.flags & kReqFlagHasStyle) != 0)
            {
                bool hasEffTimeStyle =
                    (kind == IntlDateTimeFormat::TemporalFormatKind::Instant ||
                     kind == IntlDateTimeFormat::TemporalFormatKind::PlainDateTime ||
                     kind == IntlDateTimeFormat::TemporalFormatKind::PlainTime) &&
                    req.timeStyle != 0;
                if (hasEffTimeStyle && req.hourCycle != 0)
                {
                    const char* hcStr = DecodeHourCycleCode(req.hourCycle);
                    if (hcStr != nullptr)
                    {
                        SetIcuKeyword("hours", hcStr, finalIcuLocale, sizeof(finalIcuLocale), scriptContext);
                    }
                }

                UErrorCode status = U_ZERO_ERROR;
                UChar pat[256];
                int32_t patLen = udat_toPattern(
                    df, FALSE, pat, static_cast<int32_t>(_countof(pat)), &status);
                if (ICU_FAILURE(status) || patLen < 0 || patLen >= static_cast<int32_t>(_countof(pat)))
                {
                    ThrowIcuFailure(scriptContext, status);
                }
                PlatformAgnostic::ICUHelpers::ScopedUDateTimePatternGenerator dtpg(
                    udatpg_open(finalIcuLocale, &status));
                if (ICU_FAILURE(status) || dtpg == nullptr)
                {
                    ThrowIcuFailure(scriptContext, status);
                }
                int32_t sLen = udatpg_getSkeleton(
                    dtpg, pat, patLen, intervalSkel, static_cast<int32_t>(_countof(intervalSkel)), &status);
                if (ICU_FAILURE(status) || sLen < 0 || sLen >= static_cast<int32_t>(_countof(intervalSkel)))
                {
                    ThrowIcuFailure(scriptContext, status);
                }
                intervalSkel[sLen] = 0;
                intervalSkelLen = sLen;
            }
            else
            {
                RequestedOptions eff = {};
                if ((req.flags & kReqFlagHasPrimary) == 0)
                {
                    switch (kind)
                    {
                    case IntlDateTimeFormat::TemporalFormatKind::Instant:
                        eff.era = req.era;
                        eff.year = 1;
                        eff.month = 1;
                        eff.day = 1;
                        eff.hour = 1;
                        eff.minute = 1;
                        eff.second = 1;
                        eff.timeZoneName = req.timeZoneName;
                        break;
                    case IntlDateTimeFormat::TemporalFormatKind::PlainDateTime:
                        eff.era = req.era;
                        eff.year = 1;
                        eff.month = 1;
                        eff.day = 1;
                        eff.hour = 1;
                        eff.minute = 1;
                        eff.second = 1;
                        break;
                    case IntlDateTimeFormat::TemporalFormatKind::PlainDate:
                        eff.era = req.era;
                        eff.year = 1;
                        eff.month = 1;
                        eff.day = 1;
                        break;
                    case IntlDateTimeFormat::TemporalFormatKind::PlainTime:
                        eff.hour = 1;
                        eff.minute = 1;
                        eff.second = 1;
                        break;
                    case IntlDateTimeFormat::TemporalFormatKind::PlainYearMonth:
                        eff.era = req.era;
                        eff.year = 1;
                        eff.month = 1;
                        break;
                    case IntlDateTimeFormat::TemporalFormatKind::PlainMonthDay:
                        eff.month = 1;
                        eff.day = 1;
                        break;
                    default:
                        break;
                    }
                }
                else
                {
                    switch (kind)
                    {
                    case IntlDateTimeFormat::TemporalFormatKind::Instant:
                        eff = req;
                        break;
                    case IntlDateTimeFormat::TemporalFormatKind::PlainDateTime:
                        eff = req;
                        eff.timeZoneName = 0;
                        break;
                    case IntlDateTimeFormat::TemporalFormatKind::PlainDate:
                        eff.weekday = req.weekday;
                        eff.era = req.era;
                        eff.year = req.year;
                        eff.month = req.month;
                        eff.day = req.day;
                        break;
                    case IntlDateTimeFormat::TemporalFormatKind::PlainTime:
                        eff.dayPeriod = req.dayPeriod;
                        eff.hour = req.hour;
                        eff.minute = req.minute;
                        eff.second = req.second;
                        eff.fsd = req.fsd;
                        break;
                    case IntlDateTimeFormat::TemporalFormatKind::PlainYearMonth:
                        eff.era = req.era;
                        eff.year = req.year;
                        eff.month = req.month;
                        break;
                    case IntlDateTimeFormat::TemporalFormatKind::PlainMonthDay:
                        eff.month = req.month;
                        eff.day = req.day;
                        break;
                    default:
                        break;
                    }
                }
                if (eff.hour != 0 && req.hourCycle != 0)
                {
                    const char* hcStr = DecodeHourCycleCode(req.hourCycle);
                    if (hcStr != nullptr)
                    {
                        SetIcuKeyword("hours", hcStr, finalIcuLocale, sizeof(finalIcuLocale), scriptContext);
                    }
                }
                size_t skelLen = 0;
                BuildSkeletonFromRequested(eff, intervalSkel, _countof(intervalSkel), &skelLen);
                intervalSkelLen = static_cast<int32_t>(skelLen);
            }

            UErrorCode status = U_ZERO_ERROR;
            UDateIntervalFormat* itv = udtitvfmt_open(
                finalIcuLocale,
                intervalSkel,
                intervalSkelLen,
                tzU16,
                static_cast<int32_t>(tzLen),
                &status);
            if (ICU_FAILURE(status) || itv == nullptr)
            {
                if (itv != nullptr)
                {
                    udtitvfmt_close(itv);
                }
                ThrowIcuFailure(scriptContext, status);
            }
            state->SetTemporalRangeFormat(slot, itv);
            return itv;
        }

        Var FormatTemporalSingleUncached(
            const RequestedOptions& req,
            JavascriptString* dtfCalStr,
            const char* baseIcuLocale,
            const char* baseIcuTz,
            const IntlDateTimeFormat::TemporalFormatInput& input,
            bool toParts,
            ScriptContext* scriptContext)
        {
            CheckTemporalCalendarCompatibility(input.kind, input.calendarId, dtfCalStr, scriptContext);

            char finalIcuLocale[ULOC_FULLNAME_CAPACITY + 96];
            char finalIcuTz[128];
            PlatformAgnostic::ICUHelpers::ScopedUDateFormat df(
                SynthesizeTemporalDateFormat(
                    req,
                    baseIcuLocale,
                    baseIcuTz,
                    input.kind,
                    finalIcuLocale,
                    sizeof(finalIcuLocale),
                    finalIcuTz,
                    sizeof(finalIcuTz),
                    nullptr,
                    0,
                    nullptr,
                    nullptr,
                    scriptContext));

            return toParts
                ? static_cast<Var>(FormatSingleDateToParts(df, input.epochMs, false, scriptContext))
                : static_cast<Var>(FormatSingleDateToString(df, input.epochMs, scriptContext));
        }

        Var FormatTemporalSingleCached(
            IntlDateTimeFormatState* state,
            const IntlDateTimeFormat::TemporalFormatInput& input,
            bool toParts,
            ScriptContext* scriptContext)
        {
            CheckTemporalCalendarCompatibility(input.kind, input.calendarId, state->GetCalendar(), scriptContext);

            UDateFormat* df = nullptr;
            if (input.kind == IntlDateTimeFormat::TemporalFormatKind::Instant &&
                CanReuseMainFormatterForInstant(state->GetRequestedOptions()))
            {
                df = state->GetDateFormat();
            }
            else
            {
                df = EnsureTemporalDateFormat(state, input.kind, nullptr, scriptContext);
            }

            return toParts
                ? static_cast<Var>(FormatSingleDateToParts(df, input.epochMs, false, scriptContext))
                : static_cast<Var>(FormatSingleDateToString(df, input.epochMs, scriptContext));
        }

        Var FormatTemporalRange(
            IntlDateTimeFormatState* state,
            const IntlDateTimeFormat::TemporalFormatInput& xInput,
            const IntlDateTimeFormat::TemporalFormatInput& yInput,
            bool toParts,
            ScriptContext* scriptContext)
        {
            CheckTemporalCalendarCompatibility(xInput.kind, xInput.calendarId, state->GetCalendar(), scriptContext);
            CheckTemporalCalendarCompatibility(yInput.kind, yInput.calendarId, state->GetCalendar(), scriptContext);

            if (xInput.kind == IntlDateTimeFormat::TemporalFormatKind::Instant &&
                CanReuseMainFormatterForInstant(state->GetRequestedOptions()))
            {
                return FormatDateRangeImpl(state, xInput.epochMs, yInput.epochMs, toParts, scriptContext);
            }

            int32 effectiveFsd = 0;
            UDateFormat* df = EnsureTemporalDateFormat(state, xInput.kind, &effectiveFsd, scriptContext);

            if (AreTimesPracticallyEqualForFsd(xInput.epochMs, yInput.epochMs, effectiveFsd))
            {
                return toParts
                    ? static_cast<Var>(FormatSingleDateToParts(df, xInput.epochMs, true, scriptContext))
                    : static_cast<Var>(FormatSingleDateToString(df, xInput.epochMs, scriptContext));
            }

            UDateIntervalFormat* itv = EnsureTemporalRangeFormatter(state, xInput.kind, df, scriptContext);
            return FormatDateRangeCore(df, itv, effectiveFsd, xInput.epochMs, yInput.epochMs, toParts, scriptContext);
        }
    } // namespace

    void IntlDateTimeFormat::Initialize(JavascriptLibrary* library, DynamicObject* intlObject)
    {
        Assert(library != nullptr && intlObject != nullptr);
        if (JavascriptOperators::HasProperty(intlObject, PropertyIds::DateTimeFormat))
        {
            intlObject->DeleteProperty(PropertyIds::DateTimeFormat, PropertyOperation_None);
        }

        RuntimeFunction* ctor = nullptr;
        DynamicObject* proto = IntlModern::RegisterIntlClass(
            library,
            intlObject,
            _u("DateTimeFormat"),
            &EntryInfo::NewInstance,
            0,
            _u("Intl.DateTimeFormat"),
            nullptr,
            &ctor);

        library->SetIntlDateTimeFormatPrototype(proto);

        IntlModern::AddIntlMethod(library, ctor, _u("supportedLocalesOf"), &EntryInfo::SupportedLocalesOf, 1);
        IntlModern::AddIntlGetter(library, proto, _u("format"), &EntryInfo::GetFormat);
        IntlModern::AddIntlMethod(library, proto, _u("formatToParts"), &EntryInfo::FormatToParts, 1);
        IntlModern::AddIntlMethod(library, proto, _u("formatRange"), &EntryInfo::FormatRange, 2);
        IntlModern::AddIntlMethod(library, proto, _u("formatRangeToParts"), &EntryInfo::FormatRangeToParts, 2);
        IntlModern::AddIntlMethod(library, proto, _u("resolvedOptions"), &EntryInfo::ResolvedOptions, 0);
    }

    JavascriptString* IntlDateTimeFormat::FormatDate(
        double timeValue,
        Var locales,
        Var options,
        DateTimeRequired required,
        DateTimeDefaults defaults,
        ScriptContext* scriptContext)
    {
        Assert(scriptContext != nullptr);
        double x = TimeClipDouble(timeValue);
        if (JavascriptNumber::IsNan(x))
        {
            return IntlModern::CreateAsciiString("Invalid Date", 12, scriptContext);
        }

        ResolvedDateTimeConfig cfg;
        PlatformAgnostic::ICUHelpers::ScopedUDateFormat df(
            ResolveDateTimeFormatConfig(locales, options, required, defaults, scriptContext, &cfg));
        return FormatSingleDateToString(df, x, scriptContext);
    }

    JavascriptString* IntlDateTimeFormat::FormatTemporalToLocaleString(
        const TemporalFormatInput& input,
        Var locales,
        Var options,
        ScriptContext* scriptContext)
    {
        Assert(scriptContext != nullptr);

        DateTimeRequired required = DateTimeRequired::Any;
        DateTimeDefaults defaults = DateTimeDefaults::All;
        const char* forcedTimeZone = nullptr;

        switch (input.kind)
        {
        case TemporalFormatKind::Instant:
            required = DateTimeRequired::Any;
            defaults = DateTimeDefaults::All;
            break;
        case TemporalFormatKind::ZonedDateTime:
            required = DateTimeRequired::Any;
            defaults = DateTimeDefaults::All;
            forcedTimeZone = input.timeZoneId;
            break;
        case TemporalFormatKind::PlainDateTime:
            required = DateTimeRequired::Any;
            defaults = DateTimeDefaults::All;
            break;
        case TemporalFormatKind::PlainDate:
        case TemporalFormatKind::PlainYearMonth:
        case TemporalFormatKind::PlainMonthDay:
            required = DateTimeRequired::Date;
            defaults = DateTimeDefaults::Date;
            break;
        case TemporalFormatKind::PlainTime:
            required = DateTimeRequired::Time;
            defaults = DateTimeDefaults::Time;
            break;
        }

        ResolvedDateTimeConfig cfg;
        (void)ResolveDateTimeFormatConfig(
            locales,
            options,
            required,
            defaults,
            scriptContext,
            &cfg,
            forcedTimeZone,
            false);

        return VarTo<JavascriptString>(FormatTemporalSingleUncached(
            cfg.requested,
            cfg.calendar,
            cfg.icuLocale,
            cfg.icuTimeZone,
            input,
            false,
            scriptContext));
    }

    Var IntlDateTimeFormat::EntryNewInstance(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Intl.DateTimeFormat"));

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

        DynamicObject* dtfObj = IntlModern::OrdinaryCreateFromConstructor(
            newTarget, scriptContext, &JavascriptLibrary::GetIntlDateTimeFormatPrototype);

        IntlDateTimeFormatState* state = CreateDateTimeFormatState(
            locales, optionsArg, DateTimeRequired::Any, DateTimeDefaults::Date, scriptContext);
        if (!IntlModern::SetState(dtfObj, state))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_DefineProperty_NotExtensible, _u("Intl.DateTimeFormat"));
        }

        // ChainDateTimeFormat for legacy Intl.DateTimeFormat.call(this) pattern.
        JavascriptLibrary* library = scriptContext->GetLibrary();
        if (!isConstruct &&
            args.Info.Count > 0 &&
            args[0] != nullptr &&
            JavascriptOperators::IsObject(args[0]) &&
            IntlModern::OrdinaryHasInstanceWithoutSymbol(
                library->GetIntlDateTimeFormatPrototype(), args[0], scriptContext))
        {
            RecyclableObject* thisObj = VarTo<RecyclableObject>(args[0]);
            JavascriptSymbol* fallbackSym = library->GetOrCreateIntlFallbackSymbol();
            PropertyId symPid = fallbackSym->GetValue()->GetPropertyId();

            PropertyDescriptor desc;
            desc.SetValue(dtfObj);
            desc.SetWritable(false);
            desc.SetEnumerable(false);
            desc.SetConfigurable(false);
            JavascriptOperators::DefineOwnPropertyDescriptor(
                thisObj, symPid, desc, true, scriptContext, PropertyOperation_StrictMode);
            return thisObj;
        }

        return dtfObj;
    }

    Var IntlDateTimeFormat::EntrySupportedLocalesOf(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Intl.DateTimeFormat.supportedLocalesOf"));
        Assert(!(callInfo.Flags & CallFlags_New));

        Var undefined = scriptContext->GetLibrary()->GetUndefined();
        Var locales = args.Info.Count > 1 ? args[1] : undefined;
        Var options = args.Info.Count > 2 ? args[2] : undefined;
        return IntlModern::SupportedLocales(IntlModern::IntlModernKind::DateTimeFormat, locales, options, scriptContext);
    }

    Var IntlDateTimeFormat::EntryGetFormat(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get format"));
        Assert(!(callInfo.Flags & CallFlags_New));

        Var receiver = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
        IntlDateTimeFormatState* state = UnwrapDateTimeFormat(
            receiver, scriptContext, _u("Intl.DateTimeFormat.prototype.format"));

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

    Var IntlDateTimeFormat::EntryBoundFormat(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Intl.DateTimeFormat.prototype.format"));
        Assert(!(callInfo.Flags & CallFlags_New));

        IntlDateTimeFormatState* state = IntlModern::TryGetBoundTarget<IntlDateTimeFormatState>(
            function, IntlModern::IntlModernKind::DateTimeFormat);
        if (state == nullptr)
        {
            IntlModern::ThrowInvalidReceiverTypeError(scriptContext, _u("Intl.DateTimeFormat.prototype.format"));
        }

        if (args.Info.Count > 1 && !JavascriptOperators::IsUndefined(args[1]))
        {
            TemporalFormatInput tInput;
            if (TryExtractTemporalFormatInput(args[1], &tInput))
            {
                if (tInput.kind == TemporalFormatKind::ZonedDateTime)
                {
                    JavascriptError::ThrowTypeError(
                        scriptContext,
                        JSERR_FunctionArgument_Invalid,
                        _u("Intl.DateTimeFormat.prototype.format: Temporal.ZonedDateTime is not supported"));
                }
                if (!state->IsValidState() || state->GetDateFormat() == nullptr)
                {
                    IntlModern::ThrowInvalidReceiverTypeError(scriptContext, _u("Intl.DateTimeFormat.prototype.format"));
                }
                return FormatTemporalSingleCached(state, tInput, false, scriptContext);
            }
        }

        double rawTime = 0.0;
        if (args.Info.Count <= 1 || JavascriptOperators::IsUndefined(args[1]))
        {
            rawTime = GetCurrentEpochTime(function, scriptContext);
        }
        else
        {
            rawTime = JavascriptConversion::ToNumber(args[1], scriptContext);
        }

        double x = TimeClipDouble(rawTime);
        if (JavascriptNumber::IsNan(x))
        {
            JavascriptError::ThrowRangeError(scriptContext, JSERR_InvalidDate);
        }

        // Reacquire live UDateFormat* after user-visible coercion.
        UDateFormat* df = (state->IsValidState()) ? state->GetDateFormat() : nullptr;
        if (df == nullptr)
        {
            IntlModern::ThrowInvalidReceiverTypeError(scriptContext, _u("Intl.DateTimeFormat.prototype.format"));
        }

        return FormatSingleDateToString(df, x, scriptContext);
    }

    Var IntlDateTimeFormat::EntryFormatToParts(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Intl.DateTimeFormat.prototype.formatToParts"));
        Assert(!(callInfo.Flags & CallFlags_New));

        Var receiver = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
        IntlDateTimeFormatState* state = IntlModern::RequireState<IntlDateTimeFormatState>(
            receiver, IntlModern::IntlModernKind::DateTimeFormat, scriptContext, _u("Intl.DateTimeFormat.prototype.formatToParts"));

        if (args.Info.Count > 1 && !JavascriptOperators::IsUndefined(args[1]))
        {
            TemporalFormatInput tInput;
            if (TryExtractTemporalFormatInput(args[1], &tInput))
            {
                if (tInput.kind == TemporalFormatKind::ZonedDateTime)
                {
                    JavascriptError::ThrowTypeError(
                        scriptContext,
                        JSERR_FunctionArgument_Invalid,
                        _u("Intl.DateTimeFormat.prototype.formatToParts: Temporal.ZonedDateTime is not supported"));
                }
                if (!state->IsValidState() || state->GetDateFormat() == nullptr)
                {
                    IntlModern::ThrowInvalidReceiverTypeError(scriptContext, _u("Intl.DateTimeFormat.prototype.formatToParts"));
                }
                return FormatTemporalSingleCached(state, tInput, true, scriptContext);
            }
        }

        double rawTime = 0.0;
        if (args.Info.Count <= 1 || JavascriptOperators::IsUndefined(args[1]))
        {
            rawTime = GetCurrentEpochTime(function, scriptContext);
        }
        else
        {
            rawTime = JavascriptConversion::ToNumber(args[1], scriptContext);
        }

        double x = TimeClipDouble(rawTime);
        if (JavascriptNumber::IsNan(x))
        {
            JavascriptError::ThrowRangeError(scriptContext, JSERR_InvalidDate);
        }

        UDateFormat* df = (state->IsValidState()) ? state->GetDateFormat() : nullptr;
        if (df == nullptr)
        {
            IntlModern::ThrowInvalidReceiverTypeError(scriptContext, _u("Intl.DateTimeFormat.prototype.formatToParts"));
        }

        return FormatSingleDateToParts(df, x, false, scriptContext);
    }

    Var IntlDateTimeFormat::EntryFormatRange(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Intl.DateTimeFormat.prototype.formatRange"));
        Assert(!(callInfo.Flags & CallFlags_New));

        Var receiver = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
        IntlDateTimeFormatState* state = IntlModern::RequireState<IntlDateTimeFormatState>(
            receiver, IntlModern::IntlModernKind::DateTimeFormat, scriptContext, _u("Intl.DateTimeFormat.prototype.formatRange"));

        if (args.Info.Count <= 1 || JavascriptOperators::IsUndefined(args[1]) ||
            args.Info.Count <= 2 || JavascriptOperators::IsUndefined(args[2]))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_Invalid, _u("Intl.DateTimeFormat.prototype.formatRange"));
        }

        TemporalFormatInput xTemp;
        TemporalFormatInput yTemp;
        double rawX = 0.0;
        double rawY = 0.0;
        bool xIsTemporal = TryExtractTemporalFormatInput(args[1], &xTemp);
        if (!xIsTemporal)
        {
            rawX = JavascriptConversion::ToNumber(args[1], scriptContext);
        }
        bool yIsTemporal = TryExtractTemporalFormatInput(args[2], &yTemp);
        if (!yIsTemporal)
        {
            rawY = JavascriptConversion::ToNumber(args[2], scriptContext);
        }

        if (xIsTemporal || yIsTemporal)
        {
            if (!xIsTemporal || !yIsTemporal ||
                xTemp.kind != yTemp.kind ||
                xTemp.kind == TemporalFormatKind::ZonedDateTime)
            {
                JavascriptError::ThrowTypeError(
                    scriptContext,
                    JSERR_FunctionArgument_Invalid,
                    _u("Intl.DateTimeFormat.prototype.formatRange: arguments must be compatible Temporal objects"));
            }
            if (!state->IsValidState() || state->GetDateFormat() == nullptr)
            {
                IntlModern::ThrowInvalidReceiverTypeError(scriptContext, _u("Intl.DateTimeFormat.prototype.formatRange"));
            }
            return FormatTemporalRange(state, xTemp, yTemp, false, scriptContext);
        }

        double x = TimeClipDouble(rawX);
        if (JavascriptNumber::IsNan(x))
        {
            JavascriptError::ThrowRangeError(scriptContext, JSERR_InvalidDate);
        }
        double y = TimeClipDouble(rawY);
        if (JavascriptNumber::IsNan(y))
        {
            JavascriptError::ThrowRangeError(scriptContext, JSERR_InvalidDate);
        }

        if (!state->IsValidState() || state->GetDateFormat() == nullptr)
        {
            IntlModern::ThrowInvalidReceiverTypeError(scriptContext, _u("Intl.DateTimeFormat.prototype.formatRange"));
        }

        return FormatDateRangeImpl(state, x, y, false, scriptContext);
    }

    Var IntlDateTimeFormat::EntryFormatRangeToParts(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Intl.DateTimeFormat.prototype.formatRangeToParts"));
        Assert(!(callInfo.Flags & CallFlags_New));

        Var receiver = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
        IntlDateTimeFormatState* state = IntlModern::RequireState<IntlDateTimeFormatState>(
            receiver, IntlModern::IntlModernKind::DateTimeFormat, scriptContext, _u("Intl.DateTimeFormat.prototype.formatRangeToParts"));

        if (args.Info.Count <= 1 || JavascriptOperators::IsUndefined(args[1]) ||
            args.Info.Count <= 2 || JavascriptOperators::IsUndefined(args[2]))
        {
            JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_Invalid, _u("Intl.DateTimeFormat.prototype.formatRangeToParts"));
        }

        TemporalFormatInput xTemp;
        TemporalFormatInput yTemp;
        double rawX = 0.0;
        double rawY = 0.0;
        bool xIsTemporal = TryExtractTemporalFormatInput(args[1], &xTemp);
        if (!xIsTemporal)
        {
            rawX = JavascriptConversion::ToNumber(args[1], scriptContext);
        }
        bool yIsTemporal = TryExtractTemporalFormatInput(args[2], &yTemp);
        if (!yIsTemporal)
        {
            rawY = JavascriptConversion::ToNumber(args[2], scriptContext);
        }

        if (xIsTemporal || yIsTemporal)
        {
            if (!xIsTemporal || !yIsTemporal ||
                xTemp.kind != yTemp.kind ||
                xTemp.kind == TemporalFormatKind::ZonedDateTime)
            {
                JavascriptError::ThrowTypeError(
                    scriptContext,
                    JSERR_FunctionArgument_Invalid,
                    _u("Intl.DateTimeFormat.prototype.formatRangeToParts: arguments must be compatible Temporal objects"));
            }
            if (!state->IsValidState() || state->GetDateFormat() == nullptr)
            {
                IntlModern::ThrowInvalidReceiverTypeError(scriptContext, _u("Intl.DateTimeFormat.prototype.formatRangeToParts"));
            }
            return FormatTemporalRange(state, xTemp, yTemp, true, scriptContext);
        }

        double x = TimeClipDouble(rawX);
        if (JavascriptNumber::IsNan(x))
        {
            JavascriptError::ThrowRangeError(scriptContext, JSERR_InvalidDate);
        }
        double y = TimeClipDouble(rawY);
        if (JavascriptNumber::IsNan(y))
        {
            JavascriptError::ThrowRangeError(scriptContext, JSERR_InvalidDate);
        }

        if (!state->IsValidState() || state->GetDateFormat() == nullptr)
        {
            IntlModern::ThrowInvalidReceiverTypeError(scriptContext, _u("Intl.DateTimeFormat.prototype.formatRangeToParts"));
        }

        return FormatDateRangeImpl(state, x, y, true, scriptContext);
    }

    Var IntlDateTimeFormat::EntryResolvedOptions(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Intl.DateTimeFormat.prototype.resolvedOptions"));
        Assert(!(callInfo.Flags & CallFlags_New));

        Var receiver = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
        IntlDateTimeFormatState* state = UnwrapDateTimeFormat(
            receiver, scriptContext, _u("Intl.DateTimeFormat.prototype.resolvedOptions"));

        JavascriptLibrary* library = scriptContext->GetLibrary();
        DynamicObject* result = IntlModern::CreatePlainDataObject(scriptContext);

        IntlModern::SetDataProperty(result, PropertyIds::locale, state->GetLocale());
        IntlModern::SetDataProperty(result, PropertyIds::calendar, state->GetCalendar());
        IntlModern::SetDataProperty(result, PropertyIds::numberingSystem, state->GetNumberingSystem());
        IntlModern::SetDataProperty(result, PropertyIds::timeZone, state->GetTimeZone());

        JavascriptString* hc = state->GetHourCycle();
        if (hc != nullptr)
        {
            IntlModern::SetDataProperty(result, _u("hourCycle"), hc, scriptContext);
            bool isHour12 = StringEqualsLiteral(hc, _u("h11")) || StringEqualsLiteral(hc, _u("h12"));
            IntlModern::SetDataProperty(
                result, PropertyIds::hour12, isHour12 ? library->GetTrue() : library->GetFalse());
        }

        if (state->GetDateStyle() != nullptr || state->GetTimeStyle() != nullptr)
        {
            if (state->GetDateStyle() != nullptr)
            {
                IntlModern::SetDataProperty(result, _u("dateStyle"), state->GetDateStyle(), scriptContext);
            }
            if (state->GetTimeStyle() != nullptr)
            {
                IntlModern::SetDataProperty(result, _u("timeStyle"), state->GetTimeStyle(), scriptContext);
            }
        }
        else
        {
            if (state->GetWeekday() != nullptr)
            {
                IntlModern::SetDataProperty(result, PropertyIds::weekday, state->GetWeekday());
            }
            if (state->GetEra() != nullptr)
            {
                IntlModern::SetDataProperty(result, PropertyIds::era, state->GetEra());
            }
            if (state->GetYear() != nullptr)
            {
                IntlModern::SetDataProperty(result, PropertyIds::year, state->GetYear());
            }
            if (state->GetMonth() != nullptr)
            {
                IntlModern::SetDataProperty(result, PropertyIds::month, state->GetMonth());
            }
            if (state->GetDay() != nullptr)
            {
                IntlModern::SetDataProperty(result, PropertyIds::day, state->GetDay());
            }
            if (state->GetDayPeriod() != nullptr)
            {
                IntlModern::SetDataProperty(result, _u("dayPeriod"), state->GetDayPeriod(), scriptContext);
            }
            if (state->GetHour() != nullptr)
            {
                IntlModern::SetDataProperty(result, PropertyIds::hour, state->GetHour());
            }
            if (state->GetMinute() != nullptr)
            {
                IntlModern::SetDataProperty(result, PropertyIds::minute, state->GetMinute());
            }
            if (state->GetSecond() != nullptr)
            {
                IntlModern::SetDataProperty(result, PropertyIds::second, state->GetSecond());
            }
            if (state->GetFractionalSecondDigits() > 0)
            {
                IntlModern::SetDataProperty(
                    result,
                    _u("fractionalSecondDigits"),
                    TaggedInt::ToVarUnchecked(state->GetFractionalSecondDigits()),
                    scriptContext);
            }
            if (state->GetTimeZoneName() != nullptr)
            {
                IntlModern::SetDataProperty(result, PropertyIds::timeZoneName, state->GetTimeZoneName());
            }
        }

        return result;
    }
} // namespace Js

#endif // INTL_ICU
