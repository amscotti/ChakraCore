//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#pragma once

#include "Library/TemporalShared.h"

namespace Js
{
    namespace Temporal
    {
        static constexpr int64 kMinIsoEpochDays = -100000001LL; // -271821-04-19
        static constexpr int64 kMaxIsoEpochDays = 100000000LL;  // +275760-09-13

        struct IsoDateRecord
        {
            int32 year;
            uint8 month;
            uint8 day;
        };

        struct CalendarDateRecord
        {
            int32 year;
            int32 month;
            int32 day;
            int32 dayOfWeek;
            int32 dayOfYear;
            int32 daysInMonth;
            int32 daysInYear;
            int32 monthsInYear;
            int32 weekOfYear;
            int32 yearOfWeek;
            bool hasWeek;
            bool inLeapYear;
            bool hasEra;
            const char* era;
            int32 eraYear;
            char monthCode[6];
        };

        struct ParsedMonthCode
        {
            int32 monthNumber;
            bool isLeapMonth;
        };

        struct CalendarFieldBag
        {
            bool hasYear;
            double year;
            bool hasEra;
            bool eraAsciiValid;
            char era[32];
            bool hasEraYear;
            double eraYear;
            bool hasMonth;
            int32 month;
            bool hasMonthCode;
            ParsedMonthCode monthCode;
            bool hasDay;
            int32 day;
        };

        enum class CalendarResolveType : uint8
        {
            Date = 0,
            YearMonth = 1,
            MonthDay = 2
        };

        enum class CalendarDisplayMode : uint8
        {
            Auto = 0,
            Always = 1,
            Never = 2,
            Critical = 3
        };

        struct CalendarDateDuration
        {
            int64 years;
            int64 months;
            int64 weeks;
            int64 days;
        };

        // ISO date limits & comparison
        bool IsIsoDateWithinLimits(int32 year, int32 month, int32 day);
        bool IsIsoYearMonthWithinLimits(int32 year, int32 month);
        int32 CompareIsoDates(const IsoDateRecord& a, const IsoDateRecord& b);

        // Calendar identification, metadata, and canonicalization
        const char* CalendarIdToAscii(TemporalCalendarId id);
        bool CalendarHasEras(TemporalCalendarId id);
        bool CanonicalizeCalendarString(const char* str, size_t len, TemporalCalendarId* outId);
        bool TryGetCalendarIdFromTemporalObject(Var val, TemporalCalendarId* outId);
        TemporalCalendarId CanonicalizeCalendarVar(Var val, ScriptContext* scriptContext);
        TemporalCalendarId ToTemporalCalendarIdentifier(Var val, ScriptContext* scriptContext);
        TemporalCalendarId GetTemporalCalendarIdentifierWithISODefault(
            RecyclableObject* obj,
            ScriptContext* scriptContext);
        CalendarDisplayMode GetTemporalCalendarNameOption(
            RecyclableObject* options,
            ScriptContext* scriptContext);

        // ISO string parsing and formatting
        bool ParseMonthCodeString(const char* str, size_t len, ParsedMonthCode* outParsed);
        void FormatMonthCode(int32 monthNumber, bool isLeapMonth, char outBuf[6]);
        bool ParseTemporalYearMonthString(
            const char* str,
            size_t len,
            ParsedISODateTime* outParsed,
            bool* outHasDay);
        bool ParseTemporalMonthDayString(
            const char* str,
            size_t len,
            ParsedISODateTime* outParsed,
            bool* outHasYear);
        bool ParseTemporalCalendarString(
            const char* str,
            size_t len,
            TemporalCalendarId* outId);

        JavascriptString* FormatPlainDateISOString(
            const IsoDateRecord& iso,
            TemporalCalendarId cal,
            CalendarDisplayMode mode,
            ScriptContext* scriptContext);
        JavascriptString* FormatPlainYearMonthISOString(
            const IsoDateRecord& iso,
            TemporalCalendarId cal,
            CalendarDisplayMode mode,
            ScriptContext* scriptContext);
        JavascriptString* FormatPlainMonthDayISOString(
            const IsoDateRecord& iso,
            TemporalCalendarId cal,
            CalendarDisplayMode mode,
            ScriptContext* scriptContext);

        // Calendar projection, field resolution, and arithmetic
        void CalendarIsoToDate(
            TemporalCalendarId cal,
            const IsoDateRecord& iso,
            CalendarDateRecord* outDate,
            ScriptContext* scriptContext);

        void RejectTemporalLikeObject(Var item, ScriptContext* scriptContext);
        void PrepareCalendarFields(
            TemporalCalendarId cal,
            RecyclableObject* bag,
            bool includeDay,
            bool includeYear,
            bool requireAny,
            CalendarFieldBag* outFields,
            ScriptContext* scriptContext);
        CalendarFieldBag IsoDateToBaseCalendarFields(
            TemporalCalendarId cal,
            const IsoDateRecord& iso,
            CalendarResolveType type,
            ScriptContext* scriptContext);
        CalendarFieldBag CalendarMergeFields(
            TemporalCalendarId cal,
            const CalendarFieldBag& baseFields,
            const CalendarFieldBag& partialFields);

        IsoDateRecord CalendarDateFromFields(
            TemporalCalendarId cal,
            const CalendarFieldBag& fields,
            TemporalOverflow overflow,
            ScriptContext* scriptContext);
        IsoDateRecord CalendarYearMonthFromFields(
            TemporalCalendarId cal,
            const CalendarFieldBag& fields,
            TemporalOverflow overflow,
            ScriptContext* scriptContext);
        IsoDateRecord CalendarMonthDayFromFields(
            TemporalCalendarId cal,
            const CalendarFieldBag& fields,
            TemporalOverflow overflow,
            ScriptContext* scriptContext);

        bool TryCalendarDateAdd(
            TemporalCalendarId cal,
            const IsoDateRecord& iso,
            const CalendarDateDuration& dur,
            TemporalOverflow overflow,
            bool checkIsoDateLimits,
            IsoDateRecord* outIso,
            ScriptContext* scriptContext);
        IsoDateRecord CalendarDateAdd(
            TemporalCalendarId cal,
            const IsoDateRecord& iso,
            const CalendarDateDuration& dur,
            TemporalOverflow overflow,
            ScriptContext* scriptContext);
        CalendarDateDuration CalendarDateUntil(
            TemporalCalendarId cal,
            const IsoDateRecord& one,
            const IsoDateRecord& two,
            TemporalUnit largestUnit,
            ScriptContext* scriptContext);
    } // namespace Temporal
} // namespace Js
