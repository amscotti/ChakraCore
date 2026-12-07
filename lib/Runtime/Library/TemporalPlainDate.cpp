//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#include "RuntimeLibraryPch.h"
#include "Library/TemporalPlainDate.h"
#include "Library/TemporalPlainDateTime.h"
#include "Library/TemporalZonedDateTime.h"
#include "Library/TemporalDuration.h"
#ifdef INTL_ICU
#include "Library/IntlDateTimeFormat.h"
#endif
#include <cmath>
#include <cstring>

// Ownership record (doc/memory-management.md section 3):
//
// Resource / creation call:   TemporalPlainDateState, TemporalPlainYearMonthState, and
//                             TemporalPlainMonthDayState allocated via RecyclerNewLeaf inside
//                             CreatePlain{Date,YearMonth,MonthDay}*; static FunctionInfo
//                             descriptors live in read-only static storage inside this TU.
// Domain / allocator:         Recycler leaf heap (each state holds only HiddenObjectState header
//                             plus 8 bytes of POD: int32 isoYear, uint8 isoMonth, uint8 isoDay,
//                             TemporalCalendarId calendarId, uint8 reserved). Zero GC pointers,
//                             zero native heap handles, zero finalizer queue pressure.
// Physical base / release:    Owned exclusively by Recycler via owning DynamicObject's
//                             InternalPropertyIds::HiddenObject internal property.
// Logical / borrowed views:   All methods copy IsoDateRecord and TemporalCalendarId by value onto
//                             the C++ stack before performing any JS property read, coercion, or
//                             calendar/ICU computation. No state pointer is dereferenced across
//                             user-code reentrancy or GC allocations.
// Owner / transfer point:     Created in CreatePlain* / CreatePlain*WithNewTarget and published
//                             via SetState(obj, state) before returning obj to script.
// Borrow invalidation:        Validated via RequireState / TryGetState through HiddenObjectState
//                             (magic + HiddenObjectStateDomain::Temporal + TemporalKind).
//                             Cross-realm receivers work via DynamicObject::TryVarToBaseDynamicObject.
// Reentrancy:                 Constructors coerce all numeric and calendar arguments before
//                             OrdinaryCreateFromConstructor. All from/with/add/subtract/until/
//                             since/equals/toPlain*/toString methods perform JS reads in exact
//                             ECMA-262 alphabetical order before invoking TemporalCalendar.cpp
//                             (which acquires any ScopedUCalendar only after JS coercions finish).
// Thread / context:           Owning ScriptContext thread only.
// Bounds / exhaustion:        PlainDate/PlainMonthDay enforce ISODateWithinLimits [-271821-04-19,
//                             +275760-09-13]; PlainYearMonth enforces ISOYearMonthWithinLimits
//                             [-271821-04, +275760-09]. Relative duration rounding uses exact
//                             128-bit integer cross-multiplication with zero floating-point drift.
// Tests:                      test/Temporal/temporal_t3_calendar_date.js (under -CollectGarbage,
//                             -intl-, ASan, UBSan, FullJIT) and Test262 built-ins/Temporal +
//                             intl402/Temporal {PlainDate,PlainYearMonth,PlainMonthDay,Now,Duration}.

namespace Js
{
    namespace Temporal
    {
        namespace
        {
            // Forward declarations for Now.plainDateISO
            Var EntryNowPlainDateISO(RecyclableObject* function, CallInfo callInfo, ...);

            // Forward declarations for PlainDate
            Var EntryPlainDateNewInstance(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateFrom(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateCompare(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateGetCalendarId(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateGetEra(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateGetEraYear(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateGetYear(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateGetMonth(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateGetMonthCode(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateGetDay(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateGetDayOfWeek(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateGetDayOfYear(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateGetWeekOfYear(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateGetYearOfWeek(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateGetDaysInWeek(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateGetDaysInMonth(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateGetDaysInYear(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateGetMonthsInYear(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateGetInLeapYear(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateToPlainYearMonth(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateToPlainMonthDay(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateAdd(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateSubtract(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateWith(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateWithCalendar(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateUntil(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateSince(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateEquals(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateToPlainDateTime(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateToZonedDateTime(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateToString(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateToLocaleString(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateToJSON(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateValueOf(RecyclableObject* function, CallInfo callInfo, ...);

            // Forward declarations for PlainYearMonth
            Var EntryPlainYearMonthNewInstance(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainYearMonthFrom(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainYearMonthCompare(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainYearMonthGetCalendarId(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainYearMonthGetEra(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainYearMonthGetEraYear(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainYearMonthGetYear(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainYearMonthGetMonth(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainYearMonthGetMonthCode(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainYearMonthGetDaysInYear(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainYearMonthGetDaysInMonth(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainYearMonthGetMonthsInYear(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainYearMonthGetInLeapYear(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainYearMonthWith(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainYearMonthAdd(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainYearMonthSubtract(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainYearMonthUntil(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainYearMonthSince(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainYearMonthEquals(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainYearMonthToString(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainYearMonthToLocaleString(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainYearMonthToJSON(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainYearMonthValueOf(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainYearMonthToPlainDate(RecyclableObject* function, CallInfo callInfo, ...);

            // Forward declarations for PlainMonthDay
            Var EntryPlainMonthDayNewInstance(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainMonthDayFrom(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainMonthDayGetCalendarId(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainMonthDayGetMonthCode(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainMonthDayGetDay(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainMonthDayWith(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainMonthDayEquals(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainMonthDayToString(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainMonthDayToLocaleString(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainMonthDayToJSON(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainMonthDayValueOf(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainMonthDayToPlainDate(RecyclableObject* function, CallInfo callInfo, ...);

            // TU-local FunctionInfo descriptors
            FunctionInfo gNowPlainDateISOInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryNowPlainDateISO), FunctionInfo::ErrorOnNew);

            FunctionInfo gPlainDateNewInstanceInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateNewInstance), FunctionInfo::SkipDefaultNewObject);
            FunctionInfo gPlainDateFromInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateFrom), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateCompareInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateCompare), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateGetCalendarIdInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateGetCalendarId), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateGetEraInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateGetEra), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateGetEraYearInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateGetEraYear), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateGetYearInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateGetYear), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateGetMonthInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateGetMonth), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateGetMonthCodeInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateGetMonthCode), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateGetDayInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateGetDay), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateGetDayOfWeekInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateGetDayOfWeek), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateGetDayOfYearInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateGetDayOfYear), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateGetWeekOfYearInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateGetWeekOfYear), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateGetYearOfWeekInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateGetYearOfWeek), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateGetDaysInWeekInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateGetDaysInWeek), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateGetDaysInMonthInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateGetDaysInMonth), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateGetDaysInYearInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateGetDaysInYear), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateGetMonthsInYearInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateGetMonthsInYear), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateGetInLeapYearInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateGetInLeapYear), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateToPlainYearMonthInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateToPlainYearMonth), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateToPlainMonthDayInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateToPlainMonthDay), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateAddInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateAdd), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateSubtractInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateSubtract), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateWithInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateWith), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateWithCalendarInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateWithCalendar), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateUntilInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateUntil), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateSinceInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateSince), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateEqualsInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateEquals), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateToPlainDateTimeInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateToPlainDateTime), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateToZonedDateTimeInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateToZonedDateTime), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateToStringInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateToString), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateToLocaleStringInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateToLocaleString), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateToJSONInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateToJSON), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateValueOfInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateValueOf), FunctionInfo::ErrorOnNew);

            FunctionInfo gPlainYearMonthNewInstanceInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainYearMonthNewInstance), FunctionInfo::SkipDefaultNewObject);
            FunctionInfo gPlainYearMonthFromInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainYearMonthFrom), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainYearMonthCompareInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainYearMonthCompare), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainYearMonthGetCalendarIdInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainYearMonthGetCalendarId), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainYearMonthGetEraInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainYearMonthGetEra), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainYearMonthGetEraYearInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainYearMonthGetEraYear), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainYearMonthGetYearInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainYearMonthGetYear), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainYearMonthGetMonthInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainYearMonthGetMonth), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainYearMonthGetMonthCodeInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainYearMonthGetMonthCode), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainYearMonthGetDaysInYearInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainYearMonthGetDaysInYear), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainYearMonthGetDaysInMonthInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainYearMonthGetDaysInMonth), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainYearMonthGetMonthsInYearInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainYearMonthGetMonthsInYear), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainYearMonthGetInLeapYearInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainYearMonthGetInLeapYear), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainYearMonthWithInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainYearMonthWith), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainYearMonthAddInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainYearMonthAdd), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainYearMonthSubtractInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainYearMonthSubtract), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainYearMonthUntilInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainYearMonthUntil), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainYearMonthSinceInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainYearMonthSince), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainYearMonthEqualsInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainYearMonthEquals), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainYearMonthToStringInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainYearMonthToString), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainYearMonthToLocaleStringInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainYearMonthToLocaleString), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainYearMonthToJSONInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainYearMonthToJSON), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainYearMonthValueOfInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainYearMonthValueOf), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainYearMonthToPlainDateInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainYearMonthToPlainDate), FunctionInfo::ErrorOnNew);

            FunctionInfo gPlainMonthDayNewInstanceInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainMonthDayNewInstance), FunctionInfo::SkipDefaultNewObject);
            FunctionInfo gPlainMonthDayFromInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainMonthDayFrom), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainMonthDayGetCalendarIdInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainMonthDayGetCalendarId), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainMonthDayGetMonthCodeInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainMonthDayGetMonthCode), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainMonthDayGetDayInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainMonthDayGetDay), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainMonthDayWithInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainMonthDayWith), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainMonthDayEqualsInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainMonthDayEquals), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainMonthDayToStringInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainMonthDayToString), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainMonthDayToLocaleStringInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainMonthDayToLocaleString), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainMonthDayToJSONInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainMonthDayToJSON), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainMonthDayValueOfInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainMonthDayValueOf), FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainMonthDayToPlainDateInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryPlainMonthDayToPlainDate), FunctionInfo::ErrorOnNew);

            inline UInt128 AbsInt128(Int128 v)
            {
                return (v < 0)
                    ? (static_cast<UInt128>(-(v + 1)) + 1)
                    : static_cast<UInt128>(v);
            }

            inline double NormalizeZero(double d)
            {
                return d == 0.0 ? 0.0 : d;
            }

            inline int32 SafeDoubleToInt32InRange(
                double d,
                int32 minVal,
                int32 maxVal,
                ScriptContext* scriptContext,
                const char16* msg)
            {
                if (d < static_cast<double>(minVal) || d > static_cast<double>(maxVal))
                {
                    ThrowRangeErrorMessage(scriptContext, msg);
                }
                return static_cast<int32>(d);
            }

            inline Var Int32ToVar(int32 v, ScriptContext* scriptContext)
            {
                return JavascriptNumber::ToVar(v, scriptContext);
            }

            inline Int128 DateDiffNanoseconds(const IsoDateRecord& from, const IsoDateRecord& to)
            {
                int64 d1 = IsoDateToEpochDays(from.year, from.month, from.day);
                int64 d2 = IsoDateToEpochDays(to.year, to.month, to.day);
                return static_cast<Int128>(d2 - d1) * kNsPerDay;
            }

            // Exact rational rounding of r1 + sign * (absNum / absDen) * increment, where 0 <= absNum < absDen
            // and r1 is a multiple of increment, r2 = r1 + sign * increment.
            int64 ApplyRationalRounding(
                int64 r1,
                int64 r2,
                UInt128 absNum,
                UInt128 absDen,
                int sign,
                TemporalRoundingMode mode,
                int64 increment)
            {
                Assert(absDen > 0);
                if (absNum == 0)
                {
                    return r1;
                }
                bool roundAway = false;
                switch (mode)
                {
                case TemporalRoundingMode::Trunc:
                    roundAway = false;
                    break;
                case TemporalRoundingMode::Expand:
                    roundAway = true;
                    break;
                case TemporalRoundingMode::Ceil:
                    roundAway = (sign > 0);
                    break;
                case TemporalRoundingMode::Floor:
                    roundAway = (sign < 0);
                    break;
                case TemporalRoundingMode::HalfTrunc:
                case TemporalRoundingMode::HalfExpand:
                case TemporalRoundingMode::HalfCeil:
                case TemporalRoundingMode::HalfFloor:
                case TemporalRoundingMode::HalfEven:
                {
                    UInt128 twiceNum = absNum * 2;
                    if (twiceNum > absDen)
                    {
                        roundAway = true;
                    }
                    else if (twiceNum < absDen)
                    {
                        roundAway = false;
                    }
                    else
                    {
                        if (mode == TemporalRoundingMode::HalfTrunc) roundAway = false;
                        else if (mode == TemporalRoundingMode::HalfExpand) roundAway = true;
                        else if (mode == TemporalRoundingMode::HalfCeil) roundAway = (sign > 0);
                        else if (mode == TemporalRoundingMode::HalfFloor) roundAway = (sign < 0);
                        else
                        {
                            int64 q = r1 / increment;
                            roundAway = ((q % 2) != 0);
                        }
                    }
                    break;
                }
                }
                return roundAway ? r2 : r1;
            }

            ParsedDurationRecord MakeDurationFromDateAndTime(
                int64 years,
                int64 months,
                int64 weeks,
                int64 days,
                Int128 subDayTimeNs,
                TemporalUnit largestUnit,
                ScriptContext* scriptContext)
            {
                ParsedDurationRecord rec;
                memset(&rec, 0, sizeof(rec));
                rec.years = NormalizeZero(static_cast<double>(years));
                rec.months = NormalizeZero(static_cast<double>(months));
                rec.weeks = NormalizeZero(static_cast<double>(weeks));
                rec.days = NormalizeZero(static_cast<double>(days));

                if (subDayTimeNs != 0)
                {
                    ParsedDurationRecord timeRec;
                    TemporalUnit timeLargest = (UnitRank(largestUnit) <= UnitRank(TemporalUnit::Hour))
                        ? TemporalUnit::Hour
                        : largestUnit;
                    if (!BalanceTimeDurationToRecord(subDayTimeNs, timeLargest, &timeRec))
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("Duration is out of range"));
                    }
                    rec.hours = timeRec.hours;
                    rec.minutes = timeRec.minutes;
                    rec.seconds = timeRec.seconds;
                    rec.milliseconds = timeRec.milliseconds;
                    rec.microseconds = timeRec.microseconds;
                    rec.nanoseconds = timeRec.nanoseconds;
                }

                if (!IsValidDuration(rec, &rec.totalTimeNs))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Duration is out of range"));
                }
                return rec;
            }

            ParsedDurationRecord NegateDurationRecord(const ParsedDurationRecord& src)
            {
                ParsedDurationRecord rec = src;
                rec.years = NormalizeZero(-rec.years);
                rec.months = NormalizeZero(-rec.months);
                rec.weeks = NormalizeZero(-rec.weeks);
                rec.days = NormalizeZero(-rec.days);
                rec.hours = NormalizeZero(-rec.hours);
                rec.minutes = NormalizeZero(-rec.minutes);
                rec.seconds = NormalizeZero(-rec.seconds);
                rec.milliseconds = NormalizeZero(-rec.milliseconds);
                rec.microseconds = NormalizeZero(-rec.microseconds);
                rec.nanoseconds = NormalizeZero(-rec.nanoseconds);
                rec.totalTimeNs = -rec.totalTimeNs;
                return rec;
            }

            // Convert a duration's date + time components into total nanoseconds relative to `relIso`.
            // Throws RangeError if intermediate date addition exceeds representable limits.
            Int128 DurationToRelativeNanoseconds(
                const ParsedDurationRecord& dur,
                const IsoDateRecord& relIso,
                TemporalCalendarId cal,
                bool allowRelaxedIsoBounds,
                ScriptContext* scriptContext)
            {
                Int128 daysPartNs = static_cast<Int128>(static_cast<int64>(dur.days)) * kNsPerDay;
                Int128 subDayNs = dur.totalTimeNs - daysPartNs;
                Int128 extraDays128 = subDayNs / kNsPerDay;
                Int128 remTimeNs = subDayNs % kNsPerDay;

                // Ensure total date components fit in int64 before adding to relIso
                if (dur.years < -1000000.0 || dur.years > 1000000.0 ||
                    dur.months < -12000000.0 || dur.months > 12000000.0 ||
                    dur.weeks < -50000000.0 || dur.weeks > 50000000.0 ||
                    dur.days < -300000000.0 || dur.days > 300000000.0 ||
                    extraDays128 < -300000000 || extraDays128 > 300000000)
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Duration is out of range relative to PlainDate"));
                }

                CalendarDateDuration cd;
                cd.years = static_cast<int64>(dur.years);
                cd.months = static_cast<int64>(dur.months);
                cd.weeks = static_cast<int64>(dur.weeks);
                cd.days = static_cast<int64>(dur.days) + static_cast<int64>(extraDays128);

                IsoDateRecord endIso;
                if (!TryCalendarDateAdd(
                        cal,
                        relIso,
                        cd,
                        TemporalOverflow::Constrain,
                        !allowRelaxedIsoBounds,
                        &endIso,
                        scriptContext))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Duration is out of range relative to PlainDate"));
                }

                return DateDiffNanoseconds(relIso, endIso) + remTimeNs;
            }

            // -----------------------------------------------------------------
            // Shared PlainDate / PlainYearMonth / PlainMonthDay Method Helpers
            // -----------------------------------------------------------------
            DynamicObject* AddOrSubtractPlainDate(
                Var thisArg,
                Var durationLike,
                Var optionsVar,
                bool isSubtract,
                ScriptContext* scriptContext,
                const char16* methodName)
            {
                TemporalPlainDateState* state = RequireState<TemporalPlainDateState>(
                    thisArg, TemporalKind::PlainDate, scriptContext, methodName);
                IsoDateRecord iso = state->ToIsoDate();
                TemporalCalendarId cal = state->GetCalendarId();

                ParsedDurationRecord dur;
                ToTemporalDurationRecord(durationLike, &dur, scriptContext);
                if (isSubtract)
                {
                    dur = NegateDurationRecord(dur);
                }

                RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);
                TemporalOverflow overflow = GetTemporalOverflowOption(options, scriptContext);

                // Balance time units into whole 24-hour days (truncating sub-day remainder toward 0).
                Int128 wholeDays128 = dur.totalTimeNs / kNsPerDay;
                if (dur.years < -1000000.0 || dur.years > 1000000.0 ||
                    dur.months < -12000000.0 || dur.months > 12000000.0 ||
                    dur.weeks < -50000000.0 || dur.weeks > 50000000.0 ||
                    wholeDays128 < -300000000 || wholeDays128 > 300000000)
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Date arithmetic result is outside representable Temporal range"));
                }

                CalendarDateDuration cDur;
                cDur.years = static_cast<int64>(dur.years);
                cDur.months = static_cast<int64>(dur.months);
                cDur.weeks = static_cast<int64>(dur.weeks);
                cDur.days = static_cast<int64>(wholeDays128);

                IsoDateRecord result = CalendarDateAdd(cal, iso, cDur, overflow, scriptContext);
                return CreatePlainDate(result, cal, scriptContext);
            }

            DynamicObject* DifferencePlainDate(
                Var thisArg,
                Var otherArg,
                Var optionsVar,
                bool isSince,
                ScriptContext* scriptContext,
                const char16* methodName)
            {
                TemporalPlainDateState* state = RequireState<TemporalPlainDateState>(
                    thisArg, TemporalKind::PlainDate, scriptContext, methodName);
                IsoDateRecord iso1 = state->ToIsoDate();
                TemporalCalendarId cal1 = state->GetCalendarId();

                IsoDateRecord iso2;
                TemporalCalendarId cal2;
                ToTemporalPlainDate(otherArg, scriptContext->GetLibrary()->GetUndefined(), false, &iso2, &cal2, scriptContext);

                if (cal1 != cal2)
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Cannot compute difference between PlainDates with different calendars"));
                }

                RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);
                DifferenceSettings settings = GetDifferenceSettings(
                    isSince,
                    options,
                    TemporalUnitGroup::Date,
                    TemporalUnit::Day,
                    TemporalUnit::Day,
                    true,
                    scriptContext);

                if (CompareIsoDates(iso1, iso2) == 0)
                {
                    ParsedDurationRecord zero;
                    memset(&zero, 0, sizeof(zero));
                    return CreateDuration(zero, scriptContext);
                }

                CalendarDateDuration rawDiff = CalendarDateUntil(cal1, iso1, iso2, settings.largestUnit, scriptContext);
                ParsedDurationRecord durRec = MakeDurationFromDateAndTime(
                    rawDiff.years,
                    rawDiff.months,
                    rawDiff.weeks,
                    rawDiff.days,
                    0,
                    settings.largestUnit,
                    scriptContext);

                if (settings.smallestUnit != TemporalUnit::Day || settings.roundingIncrement != 1)
                {
                    durRec = RoundRelativeDurationPlainDate(
                        durRec,
                        iso1,
                        cal1,
                        settings.largestUnit,
                        settings.smallestUnit,
                        settings.roundingIncrement,
                        settings.roundingMode,
                        false,
                        scriptContext);
                }

                if (isSince)
                {
                    durRec = NegateDurationRecord(durRec);
                }
                return CreateDuration(durRec, scriptContext);
            }

            DynamicObject* AddOrSubtractPlainYearMonth(
                Var thisArg,
                Var durationLike,
                Var optionsVar,
                bool isSubtract,
                ScriptContext* scriptContext,
                const char16* methodName)
            {
                TemporalPlainYearMonthState* state = RequireState<TemporalPlainYearMonthState>(
                    thisArg, TemporalKind::PlainYearMonth, scriptContext, methodName);
                IsoDateRecord iso = state->ToIsoDate();
                TemporalCalendarId cal = state->GetCalendarId();

                ParsedDurationRecord dur;
                ToTemporalDurationRecord(durationLike, &dur, scriptContext);
                if (isSubtract)
                {
                    dur = NegateDurationRecord(dur);
                }

                RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);
                TemporalOverflow overflow = GetTemporalOverflowOption(options, scriptContext);

                // ES2026 AddDurationToYearMonth:
                // Reject any lower-than-month unit (weeks, days, hours..nanoseconds) AFTER reading options.
                if (dur.weeks != 0.0 || dur.days != 0.0 || dur.totalTimeNs != 0)
                {
                    ThrowRangeErrorMessage(
                        scriptContext,
                        _u("Temporal.PlainYearMonth add/subtract does not support weeks, days, or time units"));
                }

                // Convert receiver to calendar day 1 with strict ISODateWithinLimits!
                CalendarFieldBag anchorFields = IsoDateToBaseCalendarFields(cal, iso, CalendarResolveType::YearMonth, scriptContext);
                anchorFields.hasDay = true;
                anchorFields.day = 1;
                IsoDateRecord anchorIso = CalendarDateFromFields(cal, anchorFields, TemporalOverflow::Constrain, scriptContext);

                if (dur.years < -1000000.0 || dur.years > 1000000.0 ||
                    dur.months < -12000000.0 || dur.months > 12000000.0)
                {
                    ThrowRangeErrorMessage(scriptContext, _u("PlainYearMonth arithmetic result is outside representable range"));
                }

                CalendarDateDuration cDur;
                cDur.years = static_cast<int64>(dur.years);
                cDur.months = static_cast<int64>(dur.months);
                cDur.weeks = 0;
                cDur.days = 0;

                IsoDateRecord addedIso;
                if (!TryCalendarDateAdd(cal, anchorIso, cDur, overflow, false, &addedIso, scriptContext))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("PlainYearMonth arithmetic result is outside representable range"));
                }

                CalendarFieldBag outFields = IsoDateToBaseCalendarFields(cal, addedIso, CalendarResolveType::YearMonth, scriptContext);
                IsoDateRecord normalized = CalendarYearMonthFromFields(cal, outFields, TemporalOverflow::Constrain, scriptContext);
                return CreatePlainYearMonth(normalized, cal, scriptContext);
            }

            DynamicObject* DifferencePlainYearMonth(
                Var thisArg,
                Var otherArg,
                Var optionsVar,
                bool isSince,
                ScriptContext* scriptContext,
                const char16* methodName)
            {
                TemporalPlainYearMonthState* state = RequireState<TemporalPlainYearMonthState>(
                    thisArg, TemporalKind::PlainYearMonth, scriptContext, methodName);
                IsoDateRecord iso1 = state->ToIsoDate();
                TemporalCalendarId cal1 = state->GetCalendarId();

                IsoDateRecord iso2;
                TemporalCalendarId cal2;
                ToTemporalPlainYearMonth(otherArg, scriptContext->GetLibrary()->GetUndefined(), false, &iso2, &cal2, scriptContext);

                if (cal1 != cal2)
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Cannot compute difference between PlainYearMonths with different calendars"));
                }

                RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);
                DifferenceSettings settings = GetDifferenceSettings(
                    isSince,
                    options,
                    TemporalUnitGroup::Date,
                    TemporalUnit::Month,
                    TemporalUnit::Year,
                    false,
                    scriptContext);

                if (settings.largestUnit == TemporalUnit::Week || settings.largestUnit == TemporalUnit::Day ||
                    settings.smallestUnit == TemporalUnit::Week || settings.smallestUnit == TemporalUnit::Day)
                {
                    ThrowRangeErrorMessage(scriptContext, _u("PlainYearMonth difference only supports year and month units"));
                }

                // ES2026 step 6: Return zero immediately if internal ISODates are equal
                // (before CalendarDateFromFields with day: 1, which throws for minYearMonth -271821-04).
                if (CompareIsoDates(iso1, iso2) == 0)
                {
                    ParsedDurationRecord zero;
                    memset(&zero, 0, sizeof(zero));
                    return CreateDuration(zero, scriptContext);
                }

                // Anchor both operands at calendar day 1 with strict ISODateWithinLimits!
                CalendarFieldBag f1 = IsoDateToBaseCalendarFields(cal1, iso1, CalendarResolveType::YearMonth, scriptContext);
                CalendarFieldBag f2 = IsoDateToBaseCalendarFields(cal2, iso2, CalendarResolveType::YearMonth, scriptContext);
                f1.hasDay = true;
                f1.day = 1;
                f2.hasDay = true;
                f2.day = 1;
                IsoDateRecord start1 = CalendarDateFromFields(cal1, f1, TemporalOverflow::Constrain, scriptContext);
                IsoDateRecord start2 = CalendarDateFromFields(cal2, f2, TemporalOverflow::Constrain, scriptContext);

                if (CompareIsoDates(start1, start2) == 0)
                {
                    ParsedDurationRecord zero;
                    memset(&zero, 0, sizeof(zero));
                    return CreateDuration(zero, scriptContext);
                }

                CalendarDateDuration rawDiff = CalendarDateUntil(cal1, start1, start2, settings.largestUnit, scriptContext);
                ParsedDurationRecord durRec = MakeDurationFromDateAndTime(
                    rawDiff.years,
                    rawDiff.months,
                    0,
                    0,
                    0,
                    settings.largestUnit,
                    scriptContext);

                if (settings.smallestUnit != TemporalUnit::Month || settings.roundingIncrement != 1)
                {
                    durRec = RoundRelativeDurationPlainDate(
                        durRec,
                        start1,
                        cal1,
                        settings.largestUnit,
                        settings.smallestUnit,
                        settings.roundingIncrement,
                        settings.roundingMode,
                        true,
                        scriptContext);
                }

                if (isSince)
                {
                    durRec = NegateDurationRecord(durRec);
                }
                return CreateDuration(durRec, scriptContext);
            }

            // -----------------------------------------------------------------
            // Temporal.Now.plainDateISO
            // -----------------------------------------------------------------
            Var EntryNowPlainDateISO(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.Now.plainDateISO"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var tzArg = args.Info.Count > 1 ? args[1] : scriptContext->GetLibrary()->GetUndefined();
                char tzId[128];
                if (JavascriptOperators::IsUndefined(tzArg))
                {
                    GetSystemTimeZoneIdentifier(tzId, sizeof(tzId), scriptContext);
                }
                else
                {
                    ToTemporalTimeZoneIdentifier(tzArg, tzId, sizeof(tzId), scriptContext);
                }

                Int128 epochNs = GetSystemEpochNanoseconds(scriptContext);
                Int128 offsetNs = 0;
                if (!ResolveTimeZoneOffsetForInstant(tzId, strlen(tzId), epochNs, &offsetNs, scriptContext))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Unknown time zone identifier"));
                }

                int32 y = 0, m = 0, d = 0, hh = 0, mm = 0, ss = 0, ms = 0, us = 0, ns = 0;
                EpochNanosecondsToIsoDateTime(epochNs + offsetNs, &y, &m, &d, &hh, &mm, &ss, &ms, &us, &ns);
                IsoDateRecord iso = { y, static_cast<uint8>(m), static_cast<uint8>(d) };
                return CreatePlainDate(iso, TemporalCalendarId::Iso8601, scriptContext);
            }

            // -----------------------------------------------------------------
            // Temporal.PlainDate Entry Points
            // -----------------------------------------------------------------
            Var EntryPlainDateNewInstance(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDate"));

                if (!(callInfo.Flags & CallFlags_New))
                {
                    JavascriptError::ThrowTypeError(scriptContext, JSERR_ClassConstructorCannotBeCalledWithoutNew, _u("Temporal.PlainDate"));
                }
                Var newTarget = args.HasNewTarget() ? args.GetNewTarget() : function;
                if (newTarget == nullptr || JavascriptOperators::IsUndefined(newTarget))
                {
                    JavascriptError::ThrowTypeError(scriptContext, JSERR_ClassConstructorCannotBeCalledWithoutNew, _u("Temporal.PlainDate"));
                }

                Var undef = scriptContext->GetLibrary()->GetUndefined();
                double yd = ToIntegerWithTruncation(args.Info.Count > 1 ? args[1] : undef, scriptContext, _u("isoYear"));
                double md = ToIntegerWithTruncation(args.Info.Count > 2 ? args[2] : undef, scriptContext, _u("isoMonth"));
                double dd = ToIntegerWithTruncation(args.Info.Count > 3 ? args[3] : undef, scriptContext, _u("isoDay"));
                Var calArg = args.Info.Count > 4 ? args[4] : undef;
                TemporalCalendarId cal = JavascriptOperators::IsUndefined(calArg)
                    ? TemporalCalendarId::Iso8601
                    : CanonicalizeCalendarVar(calArg, scriptContext);

                int32 y = SafeDoubleToInt32InRange(yd, -271821, 275760, scriptContext, _u("Invalid ISO year"));
                int32 m = SafeDoubleToInt32InRange(md, 1, 12, scriptContext, _u("Invalid ISO month"));
                int32 d = SafeDoubleToInt32InRange(dd, 1, 31, scriptContext, _u("Invalid ISO day"));
                if (!IsIsoDateWithinLimits(y, m, d))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Invalid Temporal.PlainDate"));
                }

                IsoDateRecord iso = { y, static_cast<uint8>(m), static_cast<uint8>(d) };
                return CreatePlainDateWithNewTarget(iso, cal, newTarget, scriptContext);
            }

            Var EntryPlainDateFrom(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDate.from"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undef = scriptContext->GetLibrary()->GetUndefined();
                Var item = args.Info.Count > 1 ? args[1] : undef;
                Var optionsVar = args.Info.Count > 2 ? args[2] : undef;

                IsoDateRecord iso;
                TemporalCalendarId cal;
                ToTemporalPlainDate(item, optionsVar, true, &iso, &cal, scriptContext);
                return CreatePlainDate(iso, cal, scriptContext);
            }

            Var EntryPlainDateCompare(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDate.compare"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undef = scriptContext->GetLibrary()->GetUndefined();
                IsoDateRecord iso1, iso2;
                TemporalCalendarId cal1, cal2;
                ToTemporalPlainDate(args.Info.Count > 1 ? args[1] : undef, undef, false, &iso1, &cal1, scriptContext);
                ToTemporalPlainDate(args.Info.Count > 2 ? args[2] : undef, undef, false, &iso2, &cal2, scriptContext);
                return TaggedInt::ToVarUnchecked(CompareIsoDates(iso1, iso2));
            }

            Var EntryPlainDateGetCalendarId(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDate.prototype.calendarId"));
                Assert(!(callInfo.Flags & CallFlags_New));
                TemporalPlainDateState* state = RequireState<TemporalPlainDateState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainDate, scriptContext, _u("get Temporal.PlainDate.prototype.calendarId"));
                return CreateAsciiString(CalendarIdToAscii(state->GetCalendarId()), scriptContext);
            }

            Var EntryPlainDateGetEra(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDate.prototype.era"));
                Assert(!(callInfo.Flags & CallFlags_New));
                TemporalPlainDateState* state = RequireState<TemporalPlainDateState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainDate, scriptContext, _u("get Temporal.PlainDate.prototype.era"));
                CalendarDateRecord cd;
                CalendarIsoToDate(state->GetCalendarId(), state->ToIsoDate(), &cd, scriptContext);
                if (!cd.hasEra || cd.era == nullptr)
                {
                    return scriptContext->GetLibrary()->GetUndefined();
                }
                return CreateAsciiString(cd.era, scriptContext);
            }

            Var EntryPlainDateGetEraYear(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDate.prototype.eraYear"));
                Assert(!(callInfo.Flags & CallFlags_New));
                TemporalPlainDateState* state = RequireState<TemporalPlainDateState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainDate, scriptContext, _u("get Temporal.PlainDate.prototype.eraYear"));
                CalendarDateRecord cd;
                CalendarIsoToDate(state->GetCalendarId(), state->ToIsoDate(), &cd, scriptContext);
                if (!cd.hasEra)
                {
                    return scriptContext->GetLibrary()->GetUndefined();
                }
                return Int32ToVar(cd.eraYear, scriptContext);
            }

            Var EntryPlainDateGetYear(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDate.prototype.year"));
                Assert(!(callInfo.Flags & CallFlags_New));
                TemporalPlainDateState* state = RequireState<TemporalPlainDateState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainDate, scriptContext, _u("get Temporal.PlainDate.prototype.year"));
                if (state->GetCalendarId() == TemporalCalendarId::Iso8601)
                {
                    return Int32ToVar(state->ToIsoDate().year, scriptContext);
                }
                CalendarDateRecord cd;
                CalendarIsoToDate(state->GetCalendarId(), state->ToIsoDate(), &cd, scriptContext);
                return Int32ToVar(cd.year, scriptContext);
            }

            Var EntryPlainDateGetMonth(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDate.prototype.month"));
                Assert(!(callInfo.Flags & CallFlags_New));
                TemporalPlainDateState* state = RequireState<TemporalPlainDateState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainDate, scriptContext, _u("get Temporal.PlainDate.prototype.month"));
                if (state->GetCalendarId() == TemporalCalendarId::Iso8601)
                {
                    return TaggedInt::ToVarUnchecked(state->ToIsoDate().month);
                }
                CalendarDateRecord cd;
                CalendarIsoToDate(state->GetCalendarId(), state->ToIsoDate(), &cd, scriptContext);
                return TaggedInt::ToVarUnchecked(cd.month);
            }

            Var EntryPlainDateGetMonthCode(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDate.prototype.monthCode"));
                Assert(!(callInfo.Flags & CallFlags_New));
                TemporalPlainDateState* state = RequireState<TemporalPlainDateState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainDate, scriptContext, _u("get Temporal.PlainDate.prototype.monthCode"));
                CalendarDateRecord cd;
                CalendarIsoToDate(state->GetCalendarId(), state->ToIsoDate(), &cd, scriptContext);
                return CreateAsciiString(cd.monthCode, scriptContext);
            }

            Var EntryPlainDateGetDay(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDate.prototype.day"));
                Assert(!(callInfo.Flags & CallFlags_New));
                TemporalPlainDateState* state = RequireState<TemporalPlainDateState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainDate, scriptContext, _u("get Temporal.PlainDate.prototype.day"));
                if (state->GetCalendarId() == TemporalCalendarId::Iso8601)
                {
                    return TaggedInt::ToVarUnchecked(state->ToIsoDate().day);
                }
                CalendarDateRecord cd;
                CalendarIsoToDate(state->GetCalendarId(), state->ToIsoDate(), &cd, scriptContext);
                return TaggedInt::ToVarUnchecked(cd.day);
            }

            Var EntryPlainDateGetDayOfWeek(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDate.prototype.dayOfWeek"));
                Assert(!(callInfo.Flags & CallFlags_New));
                TemporalPlainDateState* state = RequireState<TemporalPlainDateState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainDate, scriptContext, _u("get Temporal.PlainDate.prototype.dayOfWeek"));
                CalendarDateRecord cd;
                CalendarIsoToDate(state->GetCalendarId(), state->ToIsoDate(), &cd, scriptContext);
                return TaggedInt::ToVarUnchecked(cd.dayOfWeek);
            }

            Var EntryPlainDateGetDayOfYear(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDate.prototype.dayOfYear"));
                Assert(!(callInfo.Flags & CallFlags_New));
                TemporalPlainDateState* state = RequireState<TemporalPlainDateState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainDate, scriptContext, _u("get Temporal.PlainDate.prototype.dayOfYear"));
                CalendarDateRecord cd;
                CalendarIsoToDate(state->GetCalendarId(), state->ToIsoDate(), &cd, scriptContext);
                return TaggedInt::ToVarUnchecked(cd.dayOfYear);
            }

            Var EntryPlainDateGetWeekOfYear(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDate.prototype.weekOfYear"));
                Assert(!(callInfo.Flags & CallFlags_New));
                TemporalPlainDateState* state = RequireState<TemporalPlainDateState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainDate, scriptContext, _u("get Temporal.PlainDate.prototype.weekOfYear"));
                CalendarDateRecord cd;
                CalendarIsoToDate(state->GetCalendarId(), state->ToIsoDate(), &cd, scriptContext);
                if (!cd.hasWeek)
                {
                    return scriptContext->GetLibrary()->GetUndefined();
                }
                return TaggedInt::ToVarUnchecked(cd.weekOfYear);
            }

            Var EntryPlainDateGetYearOfWeek(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDate.prototype.yearOfWeek"));
                Assert(!(callInfo.Flags & CallFlags_New));
                TemporalPlainDateState* state = RequireState<TemporalPlainDateState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainDate, scriptContext, _u("get Temporal.PlainDate.prototype.yearOfWeek"));
                CalendarDateRecord cd;
                CalendarIsoToDate(state->GetCalendarId(), state->ToIsoDate(), &cd, scriptContext);
                if (!cd.hasWeek)
                {
                    return scriptContext->GetLibrary()->GetUndefined();
                }
                return Int32ToVar(cd.yearOfWeek, scriptContext);
            }

            Var EntryPlainDateGetDaysInWeek(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDate.prototype.daysInWeek"));
                Assert(!(callInfo.Flags & CallFlags_New));
                RequireState<TemporalPlainDateState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainDate, scriptContext, _u("get Temporal.PlainDate.prototype.daysInWeek"));
                return TaggedInt::ToVarUnchecked(7);
            }

            Var EntryPlainDateGetDaysInMonth(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDate.prototype.daysInMonth"));
                Assert(!(callInfo.Flags & CallFlags_New));
                TemporalPlainDateState* state = RequireState<TemporalPlainDateState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainDate, scriptContext, _u("get Temporal.PlainDate.prototype.daysInMonth"));
                CalendarDateRecord cd;
                CalendarIsoToDate(state->GetCalendarId(), state->ToIsoDate(), &cd, scriptContext);
                return TaggedInt::ToVarUnchecked(cd.daysInMonth);
            }

            Var EntryPlainDateGetDaysInYear(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDate.prototype.daysInYear"));
                Assert(!(callInfo.Flags & CallFlags_New));
                TemporalPlainDateState* state = RequireState<TemporalPlainDateState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainDate, scriptContext, _u("get Temporal.PlainDate.prototype.daysInYear"));
                CalendarDateRecord cd;
                CalendarIsoToDate(state->GetCalendarId(), state->ToIsoDate(), &cd, scriptContext);
                return TaggedInt::ToVarUnchecked(cd.daysInYear);
            }

            Var EntryPlainDateGetMonthsInYear(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDate.prototype.monthsInYear"));
                Assert(!(callInfo.Flags & CallFlags_New));
                TemporalPlainDateState* state = RequireState<TemporalPlainDateState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainDate, scriptContext, _u("get Temporal.PlainDate.prototype.monthsInYear"));
                CalendarDateRecord cd;
                CalendarIsoToDate(state->GetCalendarId(), state->ToIsoDate(), &cd, scriptContext);
                return TaggedInt::ToVarUnchecked(cd.monthsInYear);
            }

            Var EntryPlainDateGetInLeapYear(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDate.prototype.inLeapYear"));
                Assert(!(callInfo.Flags & CallFlags_New));
                TemporalPlainDateState* state = RequireState<TemporalPlainDateState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainDate, scriptContext, _u("get Temporal.PlainDate.prototype.inLeapYear"));
                CalendarDateRecord cd;
                CalendarIsoToDate(state->GetCalendarId(), state->ToIsoDate(), &cd, scriptContext);
                return scriptContext->GetLibrary()->GetTrueOrFalse(cd.inLeapYear);
            }

            Var EntryPlainDateToPlainYearMonth(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDate.prototype.toPlainYearMonth"));
                Assert(!(callInfo.Flags & CallFlags_New));
                TemporalPlainDateState* state = RequireState<TemporalPlainDateState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainDate, scriptContext, _u("Temporal.PlainDate.prototype.toPlainYearMonth"));
                IsoDateRecord iso = state->ToIsoDate();
                TemporalCalendarId cal = state->GetCalendarId();
                CalendarFieldBag fields = IsoDateToBaseCalendarFields(cal, iso, CalendarResolveType::YearMonth, scriptContext);
                IsoDateRecord ymIso = CalendarYearMonthFromFields(cal, fields, TemporalOverflow::Constrain, scriptContext);
                return CreatePlainYearMonth(ymIso, cal, scriptContext);
            }

            Var EntryPlainDateToPlainMonthDay(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDate.prototype.toPlainMonthDay"));
                Assert(!(callInfo.Flags & CallFlags_New));
                TemporalPlainDateState* state = RequireState<TemporalPlainDateState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainDate, scriptContext, _u("Temporal.PlainDate.prototype.toPlainMonthDay"));
                IsoDateRecord iso = state->ToIsoDate();
                TemporalCalendarId cal = state->GetCalendarId();
                CalendarFieldBag fields = IsoDateToBaseCalendarFields(cal, iso, CalendarResolveType::MonthDay, scriptContext);
                IsoDateRecord mdIso = CalendarMonthDayFromFields(cal, fields, TemporalOverflow::Constrain, scriptContext);
                return CreatePlainMonthDay(mdIso, cal, scriptContext);
            }

            Var EntryPlainDateAdd(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDate.prototype.add"));
                Assert(!(callInfo.Flags & CallFlags_New));
                Var undef = scriptContext->GetLibrary()->GetUndefined();
                return AddOrSubtractPlainDate(
                    args.Info.Count > 0 ? args[0] : undef,
                    args.Info.Count > 1 ? args[1] : undef,
                    args.Info.Count > 2 ? args[2] : undef,
                    false,
                    scriptContext,
                    _u("Temporal.PlainDate.prototype.add"));
            }

            Var EntryPlainDateSubtract(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDate.prototype.subtract"));
                Assert(!(callInfo.Flags & CallFlags_New));
                Var undef = scriptContext->GetLibrary()->GetUndefined();
                return AddOrSubtractPlainDate(
                    args.Info.Count > 0 ? args[0] : undef,
                    args.Info.Count > 1 ? args[1] : undef,
                    args.Info.Count > 2 ? args[2] : undef,
                    true,
                    scriptContext,
                    _u("Temporal.PlainDate.prototype.subtract"));
            }

            Var EntryPlainDateWith(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDate.prototype.with"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undef = scriptContext->GetLibrary()->GetUndefined();
                TemporalPlainDateState* state = RequireState<TemporalPlainDateState>(
                    args.Info.Count > 0 ? args[0] : undef,
                    TemporalKind::PlainDate, scriptContext, _u("Temporal.PlainDate.prototype.with"));
                IsoDateRecord iso = state->ToIsoDate();
                TemporalCalendarId cal = state->GetCalendarId();

                Var dateLike = args.Info.Count > 1 ? args[1] : undef;
                RejectTemporalLikeObject(dateLike, scriptContext);

                CalendarFieldBag partial;
                PrepareCalendarFields(cal, VarTo<RecyclableObject>(dateLike), true, true, true, &partial, scriptContext);

                RecyclableObject* options = GetOptionsObject(args.Info.Count > 2 ? args[2] : undef, scriptContext);
                TemporalOverflow overflow = GetTemporalOverflowOption(options, scriptContext);

                CalendarFieldBag baseFields = IsoDateToBaseCalendarFields(cal, iso, CalendarResolveType::Date, scriptContext);
                CalendarFieldBag merged = CalendarMergeFields(cal, baseFields, partial);
                IsoDateRecord result = CalendarDateFromFields(cal, merged, overflow, scriptContext);
                return CreatePlainDate(result, cal, scriptContext);
            }

            Var EntryPlainDateWithCalendar(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDate.prototype.withCalendar"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undef = scriptContext->GetLibrary()->GetUndefined();
                TemporalPlainDateState* state = RequireState<TemporalPlainDateState>(
                    args.Info.Count > 0 ? args[0] : undef,
                    TemporalKind::PlainDate, scriptContext, _u("Temporal.PlainDate.prototype.withCalendar"));
                IsoDateRecord iso = state->ToIsoDate();
                TemporalCalendarId newCal = ToTemporalCalendarIdentifier(args.Info.Count > 1 ? args[1] : undef, scriptContext);
                return CreatePlainDate(iso, newCal, scriptContext);
            }

            Var EntryPlainDateUntil(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDate.prototype.until"));
                Assert(!(callInfo.Flags & CallFlags_New));
                Var undef = scriptContext->GetLibrary()->GetUndefined();
                return DifferencePlainDate(
                    args.Info.Count > 0 ? args[0] : undef,
                    args.Info.Count > 1 ? args[1] : undef,
                    args.Info.Count > 2 ? args[2] : undef,
                    false,
                    scriptContext,
                    _u("Temporal.PlainDate.prototype.until"));
            }

            Var EntryPlainDateSince(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDate.prototype.since"));
                Assert(!(callInfo.Flags & CallFlags_New));
                Var undef = scriptContext->GetLibrary()->GetUndefined();
                return DifferencePlainDate(
                    args.Info.Count > 0 ? args[0] : undef,
                    args.Info.Count > 1 ? args[1] : undef,
                    args.Info.Count > 2 ? args[2] : undef,
                    true,
                    scriptContext,
                    _u("Temporal.PlainDate.prototype.since"));
            }

            Var EntryPlainDateEquals(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDate.prototype.equals"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undef = scriptContext->GetLibrary()->GetUndefined();
                TemporalPlainDateState* state = RequireState<TemporalPlainDateState>(
                    args.Info.Count > 0 ? args[0] : undef,
                    TemporalKind::PlainDate, scriptContext, _u("Temporal.PlainDate.prototype.equals"));
                IsoDateRecord iso1 = state->ToIsoDate();
                TemporalCalendarId cal1 = state->GetCalendarId();

                IsoDateRecord iso2;
                TemporalCalendarId cal2;
                ToTemporalPlainDate(args.Info.Count > 1 ? args[1] : undef, undef, false, &iso2, &cal2, scriptContext);

                bool eq = (CompareIsoDates(iso1, iso2) == 0) && (cal1 == cal2);
                return scriptContext->GetLibrary()->GetTrueOrFalse(eq);
            }

            Var EntryPlainDateToPlainDateTime(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDate.prototype.toPlainDateTime"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undef = scriptContext->GetLibrary()->GetUndefined();
                TemporalPlainDateState* state = RequireState<TemporalPlainDateState>(
                    args.Info.Count > 0 ? args[0] : undef,
                    TemporalKind::PlainDate, scriptContext, _u("Temporal.PlainDate.prototype.toPlainDateTime"));
                IsoDateRecord iso = state->ToIsoDate();
                TemporalCalendarId cal = state->GetCalendarId();

                PlainTimeRecord time = { 0, 0, 0, 0, 0, 0 };
                Var ptArg = args.Info.Count > 1 ? args[1] : undef;
                if (!JavascriptOperators::IsUndefined(ptArg))
                {
                    time = ToTemporalPlainTimeRecord(ptArg, nullptr, false, scriptContext);
                }

                if (!IsIsoDateTimeWithinLimits(iso, time))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Resulting Temporal.PlainDateTime is out of range"));
                }

                PlainDateTimeRecord rec;
                rec.date = iso;
                rec.time = time;
                rec.calendarId = cal;
                return CreatePlainDateTime(rec, scriptContext);
            }

            Var EntryPlainDateToZonedDateTime(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDate.prototype.toZonedDateTime"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undef = scriptContext->GetLibrary()->GetUndefined();
                TemporalPlainDateState* state = RequireState<TemporalPlainDateState>(
                    args.Info.Count > 0 ? args[0] : undef,
                    TemporalKind::PlainDate, scriptContext, _u("Temporal.PlainDate.prototype.toZonedDateTime"));
                IsoDateRecord iso = state->ToIsoDate();
                TemporalCalendarId cal = state->GetCalendarId();

                Var item = args.Info.Count > 1 ? args[1] : undef;
                char tzId[128];
                Var plainTimeVar = undef;

                if (JavascriptOperators::IsObject(item))
                {
                    RecyclableObject* obj = VarTo<RecyclableObject>(item);
                    PropertyId tzPid = scriptContext->GetOrAddPropertyIdTracked(_u("timeZone"), 8);
                    Var tzLike = JavascriptOperators::GetProperty(obj, tzPid, scriptContext);
                    if (JavascriptOperators::IsUndefined(tzLike))
                    {
                        ToTemporalTimeZoneIdentifier(item, tzId, sizeof(tzId), scriptContext);
                    }
                    else
                    {
                        ToTemporalTimeZoneIdentifier(tzLike, tzId, sizeof(tzId), scriptContext);
                        PropertyId ptPid = scriptContext->GetOrAddPropertyIdTracked(_u("plainTime"), 9);
                        plainTimeVar = JavascriptOperators::GetProperty(obj, ptPid, scriptContext);
                    }
                }
                else
                {
                    ToTemporalTimeZoneIdentifier(item, tzId, sizeof(tzId), scriptContext);
                }

                Int128 epochNs = 0;
                if (JavascriptOperators::IsUndefined(plainTimeVar))
                {
                    epochNs = GetStartOfDay(tzId, iso, scriptContext);
                }
                else
                {
                    PlainTimeRecord pt = ToTemporalPlainTimeRecord(plainTimeVar, nullptr, false, scriptContext);
                    epochNs = GetEpochNanosecondsFor(tzId, iso, pt, TemporalDisambiguation::Compatible, scriptContext);
                }
                return CreateZonedDateTime(epochNs, tzId, cal, scriptContext);
            }

            Var EntryPlainDateToString(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDate.prototype.toString"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undef = scriptContext->GetLibrary()->GetUndefined();
                TemporalPlainDateState* state = RequireState<TemporalPlainDateState>(
                    args.Info.Count > 0 ? args[0] : undef,
                    TemporalKind::PlainDate, scriptContext, _u("Temporal.PlainDate.prototype.toString"));
                IsoDateRecord iso = state->ToIsoDate();
                TemporalCalendarId cal = state->GetCalendarId();

                RecyclableObject* options = GetOptionsObject(args.Info.Count > 1 ? args[1] : undef, scriptContext);
                CalendarDisplayMode mode = GetTemporalCalendarNameOption(options, scriptContext);
                return FormatPlainDateISOString(iso, cal, mode, scriptContext);
            }

            Var EntryPlainDateToLocaleString(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDate.prototype.toLocaleString"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                TemporalPlainDateState* state = RequireState<TemporalPlainDateState>(
                    args.Info.Count > 0 ? args[0] : undefinedVar,
                    TemporalKind::PlainDate, scriptContext, _u("Temporal.PlainDate.prototype.toLocaleString"));
                IsoDateRecord iso = state->ToIsoDate();
                TemporalCalendarId cal = state->GetCalendarId();

#ifdef INTL_ICU
                if (scriptContext->IsIntlEnabled())
                {
                    Var locales = args.Info.Count > 1 ? args[1] : undefinedVar;
                    Var options = args.Info.Count > 2 ? args[2] : undefinedVar;
                    IntlDateTimeFormat::TemporalFormatInput input = {};
                    input.kind = IntlDateTimeFormat::TemporalFormatKind::PlainDate;
                    input.epochMs = static_cast<double>(IsoDateToEpochDays(iso.year, iso.month, iso.day)) * 86400000.0 + 43200000.0;
                    input.calendarId = CalendarIdToAscii(cal);
                    return IntlDateTimeFormat::FormatTemporalToLocaleString(
                        input, locales, options, scriptContext);
                }
#endif
                return FormatPlainDateISOString(iso, cal, CalendarDisplayMode::Auto, scriptContext);
            }

            Var EntryPlainDateToJSON(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDate.prototype.toJSON"));
                Assert(!(callInfo.Flags & CallFlags_New));

                TemporalPlainDateState* state = RequireState<TemporalPlainDateState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainDate, scriptContext, _u("Temporal.PlainDate.prototype.toJSON"));
                return FormatPlainDateISOString(state->ToIsoDate(), state->GetCalendarId(), CalendarDisplayMode::Auto, scriptContext);
            }

            Var EntryPlainDateValueOf(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDate.prototype.valueOf"));
                Assert(!(callInfo.Flags & CallFlags_New));
                ThrowTypeErrorMessage(scriptContext, _u("Temporal.PlainDate does not support valueOf()"));
            }

            // -----------------------------------------------------------------
            // Temporal.PlainYearMonth Entry Points
            // -----------------------------------------------------------------
            Var EntryPlainYearMonthNewInstance(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainYearMonth"));

                if (!(callInfo.Flags & CallFlags_New))
                {
                    JavascriptError::ThrowTypeError(scriptContext, JSERR_ClassConstructorCannotBeCalledWithoutNew, _u("Temporal.PlainYearMonth"));
                }
                Var newTarget = args.HasNewTarget() ? args.GetNewTarget() : function;
                if (newTarget == nullptr || JavascriptOperators::IsUndefined(newTarget))
                {
                    JavascriptError::ThrowTypeError(scriptContext, JSERR_ClassConstructorCannotBeCalledWithoutNew, _u("Temporal.PlainYearMonth"));
                }

                Var undef = scriptContext->GetLibrary()->GetUndefined();
                double yd = ToIntegerWithTruncation(args.Info.Count > 1 ? args[1] : undef, scriptContext, _u("isoYear"));
                double md = ToIntegerWithTruncation(args.Info.Count > 2 ? args[2] : undef, scriptContext, _u("isoMonth"));
                Var calArg = args.Info.Count > 3 ? args[3] : undef;
                TemporalCalendarId cal = JavascriptOperators::IsUndefined(calArg)
                    ? TemporalCalendarId::Iso8601
                    : CanonicalizeCalendarVar(calArg, scriptContext);
                Var refDayArg = args.Info.Count > 4 ? args[4] : undef;
                double rd = JavascriptOperators::IsUndefined(refDayArg)
                    ? 1.0
                    : ToIntegerWithTruncation(refDayArg, scriptContext, _u("referenceISODay"));

                int32 y = SafeDoubleToInt32InRange(yd, -271821, 275760, scriptContext, _u("Invalid ISO year"));
                int32 m = SafeDoubleToInt32InRange(md, 1, 12, scriptContext, _u("Invalid ISO month"));
                int32 d = SafeDoubleToInt32InRange(rd, 1, 31, scriptContext, _u("Invalid referenceISODay"));
                if (!IsValidIsoDate(y, m, d) || !IsIsoYearMonthWithinLimits(y, m))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Invalid Temporal.PlainYearMonth"));
                }

                IsoDateRecord iso = { y, static_cast<uint8>(m), static_cast<uint8>(d) };
                return CreatePlainYearMonthWithNewTarget(iso, cal, newTarget, scriptContext);
            }

            Var EntryPlainYearMonthFrom(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainYearMonth.from"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undef = scriptContext->GetLibrary()->GetUndefined();
                IsoDateRecord iso;
                TemporalCalendarId cal;
                ToTemporalPlainYearMonth(
                    args.Info.Count > 1 ? args[1] : undef,
                    args.Info.Count > 2 ? args[2] : undef,
                    true,
                    &iso,
                    &cal,
                    scriptContext);
                return CreatePlainYearMonth(iso, cal, scriptContext);
            }

            Var EntryPlainYearMonthCompare(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainYearMonth.compare"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undef = scriptContext->GetLibrary()->GetUndefined();
                IsoDateRecord iso1, iso2;
                TemporalCalendarId cal1, cal2;
                ToTemporalPlainYearMonth(args.Info.Count > 1 ? args[1] : undef, undef, false, &iso1, &cal1, scriptContext);
                ToTemporalPlainYearMonth(args.Info.Count > 2 ? args[2] : undef, undef, false, &iso2, &cal2, scriptContext);
                return TaggedInt::ToVarUnchecked(CompareIsoDates(iso1, iso2));
            }

            Var EntryPlainYearMonthGetCalendarId(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainYearMonth.prototype.calendarId"));
                Assert(!(callInfo.Flags & CallFlags_New));
                TemporalPlainYearMonthState* state = RequireState<TemporalPlainYearMonthState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainYearMonth, scriptContext, _u("get Temporal.PlainYearMonth.prototype.calendarId"));
                return CreateAsciiString(CalendarIdToAscii(state->GetCalendarId()), scriptContext);
            }

            Var EntryPlainYearMonthGetEra(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainYearMonth.prototype.era"));
                Assert(!(callInfo.Flags & CallFlags_New));
                TemporalPlainYearMonthState* state = RequireState<TemporalPlainYearMonthState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainYearMonth, scriptContext, _u("get Temporal.PlainYearMonth.prototype.era"));
                CalendarDateRecord cd;
                CalendarIsoToDate(state->GetCalendarId(), state->ToIsoDate(), &cd, scriptContext);
                if (!cd.hasEra || cd.era == nullptr)
                {
                    return scriptContext->GetLibrary()->GetUndefined();
                }
                return CreateAsciiString(cd.era, scriptContext);
            }

            Var EntryPlainYearMonthGetEraYear(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainYearMonth.prototype.eraYear"));
                Assert(!(callInfo.Flags & CallFlags_New));
                TemporalPlainYearMonthState* state = RequireState<TemporalPlainYearMonthState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainYearMonth, scriptContext, _u("get Temporal.PlainYearMonth.prototype.eraYear"));
                CalendarDateRecord cd;
                CalendarIsoToDate(state->GetCalendarId(), state->ToIsoDate(), &cd, scriptContext);
                if (!cd.hasEra)
                {
                    return scriptContext->GetLibrary()->GetUndefined();
                }
                return Int32ToVar(cd.eraYear, scriptContext);
            }

            Var EntryPlainYearMonthGetYear(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainYearMonth.prototype.year"));
                Assert(!(callInfo.Flags & CallFlags_New));
                TemporalPlainYearMonthState* state = RequireState<TemporalPlainYearMonthState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainYearMonth, scriptContext, _u("get Temporal.PlainYearMonth.prototype.year"));
                CalendarDateRecord cd;
                CalendarIsoToDate(state->GetCalendarId(), state->ToIsoDate(), &cd, scriptContext);
                return Int32ToVar(cd.year, scriptContext);
            }

            Var EntryPlainYearMonthGetMonth(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainYearMonth.prototype.month"));
                Assert(!(callInfo.Flags & CallFlags_New));
                TemporalPlainYearMonthState* state = RequireState<TemporalPlainYearMonthState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainYearMonth, scriptContext, _u("get Temporal.PlainYearMonth.prototype.month"));
                CalendarDateRecord cd;
                CalendarIsoToDate(state->GetCalendarId(), state->ToIsoDate(), &cd, scriptContext);
                return TaggedInt::ToVarUnchecked(cd.month);
            }

            Var EntryPlainYearMonthGetMonthCode(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainYearMonth.prototype.monthCode"));
                Assert(!(callInfo.Flags & CallFlags_New));
                TemporalPlainYearMonthState* state = RequireState<TemporalPlainYearMonthState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainYearMonth, scriptContext, _u("get Temporal.PlainYearMonth.prototype.monthCode"));
                CalendarDateRecord cd;
                CalendarIsoToDate(state->GetCalendarId(), state->ToIsoDate(), &cd, scriptContext);
                return CreateAsciiString(cd.monthCode, scriptContext);
            }

            Var EntryPlainYearMonthGetDaysInYear(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainYearMonth.prototype.daysInYear"));
                Assert(!(callInfo.Flags & CallFlags_New));
                TemporalPlainYearMonthState* state = RequireState<TemporalPlainYearMonthState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainYearMonth, scriptContext, _u("get Temporal.PlainYearMonth.prototype.daysInYear"));
                CalendarDateRecord cd;
                CalendarIsoToDate(state->GetCalendarId(), state->ToIsoDate(), &cd, scriptContext);
                return TaggedInt::ToVarUnchecked(cd.daysInYear);
            }

            Var EntryPlainYearMonthGetDaysInMonth(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainYearMonth.prototype.daysInMonth"));
                Assert(!(callInfo.Flags & CallFlags_New));
                TemporalPlainYearMonthState* state = RequireState<TemporalPlainYearMonthState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainYearMonth, scriptContext, _u("get Temporal.PlainYearMonth.prototype.daysInMonth"));
                CalendarDateRecord cd;
                CalendarIsoToDate(state->GetCalendarId(), state->ToIsoDate(), &cd, scriptContext);
                return TaggedInt::ToVarUnchecked(cd.daysInMonth);
            }

            Var EntryPlainYearMonthGetMonthsInYear(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainYearMonth.prototype.monthsInYear"));
                Assert(!(callInfo.Flags & CallFlags_New));
                TemporalPlainYearMonthState* state = RequireState<TemporalPlainYearMonthState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainYearMonth, scriptContext, _u("get Temporal.PlainYearMonth.prototype.monthsInYear"));
                CalendarDateRecord cd;
                CalendarIsoToDate(state->GetCalendarId(), state->ToIsoDate(), &cd, scriptContext);
                return TaggedInt::ToVarUnchecked(cd.monthsInYear);
            }

            Var EntryPlainYearMonthGetInLeapYear(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainYearMonth.prototype.inLeapYear"));
                Assert(!(callInfo.Flags & CallFlags_New));
                TemporalPlainYearMonthState* state = RequireState<TemporalPlainYearMonthState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainYearMonth, scriptContext, _u("get Temporal.PlainYearMonth.prototype.inLeapYear"));
                CalendarDateRecord cd;
                CalendarIsoToDate(state->GetCalendarId(), state->ToIsoDate(), &cd, scriptContext);
                return scriptContext->GetLibrary()->GetTrueOrFalse(cd.inLeapYear);
            }

            Var EntryPlainYearMonthWith(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainYearMonth.prototype.with"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undef = scriptContext->GetLibrary()->GetUndefined();
                TemporalPlainYearMonthState* state = RequireState<TemporalPlainYearMonthState>(
                    args.Info.Count > 0 ? args[0] : undef,
                    TemporalKind::PlainYearMonth, scriptContext, _u("Temporal.PlainYearMonth.prototype.with"));
                IsoDateRecord iso = state->ToIsoDate();
                TemporalCalendarId cal = state->GetCalendarId();

                Var ymLike = args.Info.Count > 1 ? args[1] : undef;
                RejectTemporalLikeObject(ymLike, scriptContext);

                CalendarFieldBag partial;
                PrepareCalendarFields(cal, VarTo<RecyclableObject>(ymLike), false, true, true, &partial, scriptContext);

                RecyclableObject* options = GetOptionsObject(args.Info.Count > 2 ? args[2] : undef, scriptContext);
                TemporalOverflow overflow = GetTemporalOverflowOption(options, scriptContext);

                CalendarFieldBag baseFields = IsoDateToBaseCalendarFields(cal, iso, CalendarResolveType::YearMonth, scriptContext);
                CalendarFieldBag merged = CalendarMergeFields(cal, baseFields, partial);
                IsoDateRecord result = CalendarYearMonthFromFields(cal, merged, overflow, scriptContext);
                return CreatePlainYearMonth(result, cal, scriptContext);
            }

            Var EntryPlainYearMonthAdd(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainYearMonth.prototype.add"));
                Assert(!(callInfo.Flags & CallFlags_New));
                Var undef = scriptContext->GetLibrary()->GetUndefined();
                return AddOrSubtractPlainYearMonth(
                    args.Info.Count > 0 ? args[0] : undef,
                    args.Info.Count > 1 ? args[1] : undef,
                    args.Info.Count > 2 ? args[2] : undef,
                    false,
                    scriptContext,
                    _u("Temporal.PlainYearMonth.prototype.add"));
            }

            Var EntryPlainYearMonthSubtract(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainYearMonth.prototype.subtract"));
                Assert(!(callInfo.Flags & CallFlags_New));
                Var undef = scriptContext->GetLibrary()->GetUndefined();
                return AddOrSubtractPlainYearMonth(
                    args.Info.Count > 0 ? args[0] : undef,
                    args.Info.Count > 1 ? args[1] : undef,
                    args.Info.Count > 2 ? args[2] : undef,
                    true,
                    scriptContext,
                    _u("Temporal.PlainYearMonth.prototype.subtract"));
            }

            Var EntryPlainYearMonthUntil(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainYearMonth.prototype.until"));
                Assert(!(callInfo.Flags & CallFlags_New));
                Var undef = scriptContext->GetLibrary()->GetUndefined();
                return DifferencePlainYearMonth(
                    args.Info.Count > 0 ? args[0] : undef,
                    args.Info.Count > 1 ? args[1] : undef,
                    args.Info.Count > 2 ? args[2] : undef,
                    false,
                    scriptContext,
                    _u("Temporal.PlainYearMonth.prototype.until"));
            }

            Var EntryPlainYearMonthSince(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainYearMonth.prototype.since"));
                Assert(!(callInfo.Flags & CallFlags_New));
                Var undef = scriptContext->GetLibrary()->GetUndefined();
                return DifferencePlainYearMonth(
                    args.Info.Count > 0 ? args[0] : undef,
                    args.Info.Count > 1 ? args[1] : undef,
                    args.Info.Count > 2 ? args[2] : undef,
                    true,
                    scriptContext,
                    _u("Temporal.PlainYearMonth.prototype.since"));
            }

            Var EntryPlainYearMonthEquals(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainYearMonth.prototype.equals"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undef = scriptContext->GetLibrary()->GetUndefined();
                TemporalPlainYearMonthState* state = RequireState<TemporalPlainYearMonthState>(
                    args.Info.Count > 0 ? args[0] : undef,
                    TemporalKind::PlainYearMonth, scriptContext, _u("Temporal.PlainYearMonth.prototype.equals"));
                IsoDateRecord iso1 = state->ToIsoDate();
                TemporalCalendarId cal1 = state->GetCalendarId();

                IsoDateRecord iso2;
                TemporalCalendarId cal2;
                ToTemporalPlainYearMonth(args.Info.Count > 1 ? args[1] : undef, undef, false, &iso2, &cal2, scriptContext);

                bool eq = (CompareIsoDates(iso1, iso2) == 0) && (cal1 == cal2);
                return scriptContext->GetLibrary()->GetTrueOrFalse(eq);
            }

            Var EntryPlainYearMonthToString(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainYearMonth.prototype.toString"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undef = scriptContext->GetLibrary()->GetUndefined();
                TemporalPlainYearMonthState* state = RequireState<TemporalPlainYearMonthState>(
                    args.Info.Count > 0 ? args[0] : undef,
                    TemporalKind::PlainYearMonth, scriptContext, _u("Temporal.PlainYearMonth.prototype.toString"));
                IsoDateRecord iso = state->ToIsoDate();
                TemporalCalendarId cal = state->GetCalendarId();

                RecyclableObject* options = GetOptionsObject(args.Info.Count > 1 ? args[1] : undef, scriptContext);
                CalendarDisplayMode mode = GetTemporalCalendarNameOption(options, scriptContext);
                return FormatPlainYearMonthISOString(iso, cal, mode, scriptContext);
            }

            Var EntryPlainYearMonthToLocaleString(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainYearMonth.prototype.toLocaleString"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                TemporalPlainYearMonthState* state = RequireState<TemporalPlainYearMonthState>(
                    args.Info.Count > 0 ? args[0] : undefinedVar,
                    TemporalKind::PlainYearMonth, scriptContext, _u("Temporal.PlainYearMonth.prototype.toLocaleString"));
                IsoDateRecord iso = state->ToIsoDate();
                TemporalCalendarId cal = state->GetCalendarId();

#ifdef INTL_ICU
                if (scriptContext->IsIntlEnabled())
                {
                    Var locales = args.Info.Count > 1 ? args[1] : undefinedVar;
                    Var options = args.Info.Count > 2 ? args[2] : undefinedVar;
                    IntlDateTimeFormat::TemporalFormatInput input = {};
                    input.kind = IntlDateTimeFormat::TemporalFormatKind::PlainYearMonth;
                    input.epochMs = static_cast<double>(IsoDateToEpochDays(iso.year, iso.month, iso.day)) * 86400000.0 + 43200000.0;
                    input.calendarId = CalendarIdToAscii(cal);
                    return IntlDateTimeFormat::FormatTemporalToLocaleString(
                        input, locales, options, scriptContext);
                }
#endif
                return FormatPlainYearMonthISOString(iso, cal, CalendarDisplayMode::Auto, scriptContext);
            }

            Var EntryPlainYearMonthToJSON(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainYearMonth.prototype.toJSON"));
                Assert(!(callInfo.Flags & CallFlags_New));

                TemporalPlainYearMonthState* state = RequireState<TemporalPlainYearMonthState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainYearMonth, scriptContext, _u("Temporal.PlainYearMonth.prototype.toJSON"));
                return FormatPlainYearMonthISOString(state->ToIsoDate(), state->GetCalendarId(), CalendarDisplayMode::Auto, scriptContext);
            }

            Var EntryPlainYearMonthValueOf(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainYearMonth.prototype.valueOf"));
                Assert(!(callInfo.Flags & CallFlags_New));
                ThrowTypeErrorMessage(scriptContext, _u("Temporal.PlainYearMonth does not support valueOf()"));
            }

            Var EntryPlainYearMonthToPlainDate(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainYearMonth.prototype.toPlainDate"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undef = scriptContext->GetLibrary()->GetUndefined();
                TemporalPlainYearMonthState* state = RequireState<TemporalPlainYearMonthState>(
                    args.Info.Count > 0 ? args[0] : undef,
                    TemporalKind::PlainYearMonth, scriptContext, _u("Temporal.PlainYearMonth.prototype.toPlainDate"));
                IsoDateRecord iso = state->ToIsoDate();
                TemporalCalendarId cal = state->GetCalendarId();

                Var item = args.Info.Count > 1 ? args[1] : undef;
                if (!JavascriptOperators::IsObject(item))
                {
                    ThrowTypeErrorMessage(scriptContext, _u("Temporal.PlainYearMonth.prototype.toPlainDate requires an object"));
                }

                // Read ONLY "day" per ECMA-262 PrepareCalendarFields(cal, item, [day], [], [])
                RecyclableObject* obj = VarTo<RecyclableObject>(item);
                PropertyId dayPid = scriptContext->GetOrAddPropertyIdTracked(_u("day"), 3);
                Var dayVal = JavascriptOperators::GetProperty(obj, dayPid, scriptContext);
                CalendarFieldBag partial;
                memset(&partial, 0, sizeof(partial));
                if (!JavascriptOperators::IsUndefined(dayVal))
                {
                    double d = ToIntegerWithTruncation(dayVal, scriptContext, _u("day"));
                    if (d < 1.0)
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("day"));
                    }
                    partial.hasDay = true;
                    partial.day = (d > 1000000.0) ? 1000000 : static_cast<int32>(d);
                }

                CalendarFieldBag baseFields = IsoDateToBaseCalendarFields(cal, iso, CalendarResolveType::YearMonth, scriptContext);
                CalendarFieldBag merged = CalendarMergeFields(cal, baseFields, partial);
                IsoDateRecord result = CalendarDateFromFields(cal, merged, TemporalOverflow::Constrain, scriptContext);
                return CreatePlainDate(result, cal, scriptContext);
            }

            // -----------------------------------------------------------------
            // Temporal.PlainMonthDay Entry Points
            // -----------------------------------------------------------------
            Var EntryPlainMonthDayNewInstance(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainMonthDay"));

                if (!(callInfo.Flags & CallFlags_New))
                {
                    JavascriptError::ThrowTypeError(scriptContext, JSERR_ClassConstructorCannotBeCalledWithoutNew, _u("Temporal.PlainMonthDay"));
                }
                Var newTarget = args.HasNewTarget() ? args.GetNewTarget() : function;
                if (newTarget == nullptr || JavascriptOperators::IsUndefined(newTarget))
                {
                    JavascriptError::ThrowTypeError(scriptContext, JSERR_ClassConstructorCannotBeCalledWithoutNew, _u("Temporal.PlainMonthDay"));
                }

                Var undef = scriptContext->GetLibrary()->GetUndefined();
                double md = ToIntegerWithTruncation(args.Info.Count > 1 ? args[1] : undef, scriptContext, _u("isoMonth"));
                double dd = ToIntegerWithTruncation(args.Info.Count > 2 ? args[2] : undef, scriptContext, _u("isoDay"));
                Var calArg = args.Info.Count > 3 ? args[3] : undef;
                TemporalCalendarId cal = JavascriptOperators::IsUndefined(calArg)
                    ? TemporalCalendarId::Iso8601
                    : CanonicalizeCalendarVar(calArg, scriptContext);
                Var refYearArg = args.Info.Count > 4 ? args[4] : undef;
                double yd = JavascriptOperators::IsUndefined(refYearArg)
                    ? 1972.0
                    : ToIntegerWithTruncation(refYearArg, scriptContext, _u("referenceISOYear"));

                int32 y = SafeDoubleToInt32InRange(yd, -271821, 275760, scriptContext, _u("Invalid referenceISOYear"));
                int32 m = SafeDoubleToInt32InRange(md, 1, 12, scriptContext, _u("Invalid ISO month"));
                int32 d = SafeDoubleToInt32InRange(dd, 1, 31, scriptContext, _u("Invalid ISO day"));
                if (!IsIsoDateWithinLimits(y, m, d))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Invalid Temporal.PlainMonthDay"));
                }

                IsoDateRecord iso = { y, static_cast<uint8>(m), static_cast<uint8>(d) };
                return CreatePlainMonthDayWithNewTarget(iso, cal, newTarget, scriptContext);
            }

            Var EntryPlainMonthDayFrom(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainMonthDay.from"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undef = scriptContext->GetLibrary()->GetUndefined();
                IsoDateRecord iso;
                TemporalCalendarId cal;
                ToTemporalPlainMonthDay(
                    args.Info.Count > 1 ? args[1] : undef,
                    args.Info.Count > 2 ? args[2] : undef,
                    true,
                    &iso,
                    &cal,
                    scriptContext);
                return CreatePlainMonthDay(iso, cal, scriptContext);
            }

            Var EntryPlainMonthDayGetCalendarId(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainMonthDay.prototype.calendarId"));
                Assert(!(callInfo.Flags & CallFlags_New));
                TemporalPlainMonthDayState* state = RequireState<TemporalPlainMonthDayState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainMonthDay, scriptContext, _u("get Temporal.PlainMonthDay.prototype.calendarId"));
                return CreateAsciiString(CalendarIdToAscii(state->GetCalendarId()), scriptContext);
            }

            Var EntryPlainMonthDayGetMonthCode(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainMonthDay.prototype.monthCode"));
                Assert(!(callInfo.Flags & CallFlags_New));
                TemporalPlainMonthDayState* state = RequireState<TemporalPlainMonthDayState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainMonthDay, scriptContext, _u("get Temporal.PlainMonthDay.prototype.monthCode"));
                CalendarDateRecord cd;
                CalendarIsoToDate(state->GetCalendarId(), state->ToIsoDate(), &cd, scriptContext);
                return CreateAsciiString(cd.monthCode, scriptContext);
            }

            Var EntryPlainMonthDayGetDay(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainMonthDay.prototype.day"));
                Assert(!(callInfo.Flags & CallFlags_New));
                TemporalPlainMonthDayState* state = RequireState<TemporalPlainMonthDayState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainMonthDay, scriptContext, _u("get Temporal.PlainMonthDay.prototype.day"));
                CalendarDateRecord cd;
                CalendarIsoToDate(state->GetCalendarId(), state->ToIsoDate(), &cd, scriptContext);
                return TaggedInt::ToVarUnchecked(cd.day);
            }

            Var EntryPlainMonthDayWith(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainMonthDay.prototype.with"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undef = scriptContext->GetLibrary()->GetUndefined();
                TemporalPlainMonthDayState* state = RequireState<TemporalPlainMonthDayState>(
                    args.Info.Count > 0 ? args[0] : undef,
                    TemporalKind::PlainMonthDay, scriptContext, _u("Temporal.PlainMonthDay.prototype.with"));
                IsoDateRecord iso = state->ToIsoDate();
                TemporalCalendarId cal = state->GetCalendarId();

                Var mdLike = args.Info.Count > 1 ? args[1] : undef;
                RejectTemporalLikeObject(mdLike, scriptContext);

                CalendarFieldBag partial;
                PrepareCalendarFields(cal, VarTo<RecyclableObject>(mdLike), true, true, true, &partial, scriptContext);

                RecyclableObject* options = GetOptionsObject(args.Info.Count > 2 ? args[2] : undef, scriptContext);
                TemporalOverflow overflow = GetTemporalOverflowOption(options, scriptContext);

                CalendarFieldBag baseFields = IsoDateToBaseCalendarFields(cal, iso, CalendarResolveType::MonthDay, scriptContext);
                CalendarFieldBag merged = CalendarMergeFields(cal, baseFields, partial);
                IsoDateRecord result = CalendarMonthDayFromFields(cal, merged, overflow, scriptContext);
                return CreatePlainMonthDay(result, cal, scriptContext);
            }

            Var EntryPlainMonthDayEquals(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainMonthDay.prototype.equals"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undef = scriptContext->GetLibrary()->GetUndefined();
                TemporalPlainMonthDayState* state = RequireState<TemporalPlainMonthDayState>(
                    args.Info.Count > 0 ? args[0] : undef,
                    TemporalKind::PlainMonthDay, scriptContext, _u("Temporal.PlainMonthDay.prototype.equals"));
                IsoDateRecord iso1 = state->ToIsoDate();
                TemporalCalendarId cal1 = state->GetCalendarId();

                IsoDateRecord iso2;
                TemporalCalendarId cal2;
                ToTemporalPlainMonthDay(args.Info.Count > 1 ? args[1] : undef, undef, false, &iso2, &cal2, scriptContext);

                bool eq = (CompareIsoDates(iso1, iso2) == 0) && (cal1 == cal2);
                return scriptContext->GetLibrary()->GetTrueOrFalse(eq);
            }

            Var EntryPlainMonthDayToString(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainMonthDay.prototype.toString"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undef = scriptContext->GetLibrary()->GetUndefined();
                TemporalPlainMonthDayState* state = RequireState<TemporalPlainMonthDayState>(
                    args.Info.Count > 0 ? args[0] : undef,
                    TemporalKind::PlainMonthDay, scriptContext, _u("Temporal.PlainMonthDay.prototype.toString"));
                IsoDateRecord iso = state->ToIsoDate();
                TemporalCalendarId cal = state->GetCalendarId();

                RecyclableObject* options = GetOptionsObject(args.Info.Count > 1 ? args[1] : undef, scriptContext);
                CalendarDisplayMode mode = GetTemporalCalendarNameOption(options, scriptContext);
                return FormatPlainMonthDayISOString(iso, cal, mode, scriptContext);
            }

            Var EntryPlainMonthDayToLocaleString(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainMonthDay.prototype.toLocaleString"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                TemporalPlainMonthDayState* state = RequireState<TemporalPlainMonthDayState>(
                    args.Info.Count > 0 ? args[0] : undefinedVar,
                    TemporalKind::PlainMonthDay, scriptContext, _u("Temporal.PlainMonthDay.prototype.toLocaleString"));
                IsoDateRecord iso = state->ToIsoDate();
                TemporalCalendarId cal = state->GetCalendarId();

#ifdef INTL_ICU
                if (scriptContext->IsIntlEnabled())
                {
                    Var locales = args.Info.Count > 1 ? args[1] : undefinedVar;
                    Var options = args.Info.Count > 2 ? args[2] : undefinedVar;
                    IntlDateTimeFormat::TemporalFormatInput input = {};
                    input.kind = IntlDateTimeFormat::TemporalFormatKind::PlainMonthDay;
                    input.epochMs = static_cast<double>(IsoDateToEpochDays(iso.year, iso.month, iso.day)) * 86400000.0 + 43200000.0;
                    input.calendarId = CalendarIdToAscii(cal);
                    return IntlDateTimeFormat::FormatTemporalToLocaleString(
                        input, locales, options, scriptContext);
                }
#endif
                return FormatPlainMonthDayISOString(iso, cal, CalendarDisplayMode::Auto, scriptContext);
            }

            Var EntryPlainMonthDayToJSON(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainMonthDay.prototype.toJSON"));
                Assert(!(callInfo.Flags & CallFlags_New));

                TemporalPlainMonthDayState* state = RequireState<TemporalPlainMonthDayState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainMonthDay, scriptContext, _u("Temporal.PlainMonthDay.prototype.toJSON"));
                return FormatPlainMonthDayISOString(state->ToIsoDate(), state->GetCalendarId(), CalendarDisplayMode::Auto, scriptContext);
            }

            Var EntryPlainMonthDayValueOf(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainMonthDay.prototype.valueOf"));
                Assert(!(callInfo.Flags & CallFlags_New));
                ThrowTypeErrorMessage(scriptContext, _u("Temporal.PlainMonthDay does not support valueOf()"));
            }

            Var EntryPlainMonthDayToPlainDate(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainMonthDay.prototype.toPlainDate"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undef = scriptContext->GetLibrary()->GetUndefined();
                TemporalPlainMonthDayState* state = RequireState<TemporalPlainMonthDayState>(
                    args.Info.Count > 0 ? args[0] : undef,
                    TemporalKind::PlainMonthDay, scriptContext, _u("Temporal.PlainMonthDay.prototype.toPlainDate"));
                IsoDateRecord iso = state->ToIsoDate();
                TemporalCalendarId cal = state->GetCalendarId();

                Var item = args.Info.Count > 1 ? args[1] : undef;
                if (!JavascriptOperators::IsObject(item))
                {
                    ThrowTypeErrorMessage(scriptContext, _u("Temporal.PlainMonthDay.prototype.toPlainDate requires an object"));
                }

                // Read ONLY [era, eraYear,] year in alphabetical order per ECMA-262
                RecyclableObject* obj = VarTo<RecyclableObject>(item);
                CalendarFieldBag partial;
                memset(&partial, 0, sizeof(partial));
                if (CalendarHasEras(cal))
                {
                    PropertyId eraPid = scriptContext->GetOrAddPropertyIdTracked(_u("era"), 3);
                    Var eraVal = JavascriptOperators::GetProperty(obj, eraPid, scriptContext);
                    if (!JavascriptOperators::IsUndefined(eraVal))
                    {
                        partial.hasEra = true;
                        JavascriptString* eraStr = JavascriptConversion::ToString(eraVal, scriptContext);
                        ScopedAsciiString ascii;
                        if (ascii.Init(eraStr) && ascii.Length() < sizeof(partial.era))
                        {
                            partial.eraAsciiValid = true;
                            js_memcpy_s(partial.era, sizeof(partial.era), ascii.Data(), ascii.Length() + 1);
                        }
                        else if (ascii.IsOom())
                        {
                            JavascriptError::ThrowOutOfMemoryError(scriptContext);
                        }
                    }

                    PropertyId eraYearPid = scriptContext->GetOrAddPropertyIdTracked(_u("eraYear"), 7);
                    Var eraYearVal = JavascriptOperators::GetProperty(obj, eraYearPid, scriptContext);
                    if (!JavascriptOperators::IsUndefined(eraYearVal))
                    {
                        partial.hasEraYear = true;
                        partial.eraYear = ToIntegerWithTruncation(eraYearVal, scriptContext, _u("eraYear"));
                    }
                }
                PropertyId yearPid = scriptContext->GetOrAddPropertyIdTracked(_u("year"), 4);
                Var yearVal = JavascriptOperators::GetProperty(obj, yearPid, scriptContext);
                if (!JavascriptOperators::IsUndefined(yearVal))
                {
                    partial.hasYear = true;
                    partial.year = ToIntegerWithTruncation(yearVal, scriptContext, _u("year"));
                }

                CalendarFieldBag baseFields = IsoDateToBaseCalendarFields(cal, iso, CalendarResolveType::MonthDay, scriptContext);
                CalendarFieldBag merged = CalendarMergeFields(cal, baseFields, partial);
                IsoDateRecord result = CalendarDateFromFields(cal, merged, TemporalOverflow::Constrain, scriptContext);
                return CreatePlainDate(result, cal, scriptContext);
            }
        } // namespace

        // ---------------------------------------------------------------------
        // Public Initialization, Creation & Extraction Helpers
        // ---------------------------------------------------------------------
        void InitializeNowPlainDate(JavascriptLibrary* library, DynamicObject* nowObject)
        {
            Assert(library != nullptr && nowObject != nullptr);
            AddTemporalMethod(library, nowObject, _u("plainDateISO"), &gNowPlainDateISOInfo, 0);
        }

        void InitializePlainDate(JavascriptLibrary* library, DynamicObject* temporalObject)
        {
            Assert(library != nullptr && temporalObject != nullptr);
            RuntimeFunction* ctor = nullptr;
            DynamicObject* proto = RegisterTemporalClass(
                library,
                temporalObject,
                _u("PlainDate"),
                &gPlainDateNewInstanceInfo,
                3,
                _u("Temporal.PlainDate"),
                nullptr,
                &ctor);

            library->SetTemporalPlainDatePrototype(proto);

            AddTemporalMethod(library, ctor, _u("from"), &gPlainDateFromInfo, 1);
            AddTemporalMethod(library, ctor, _u("compare"), &gPlainDateCompareInfo, 2);

            AddTemporalGetter(library, proto, _u("calendarId"), &gPlainDateGetCalendarIdInfo);
            AddTemporalGetter(library, proto, _u("era"), &gPlainDateGetEraInfo);
            AddTemporalGetter(library, proto, _u("eraYear"), &gPlainDateGetEraYearInfo);
            AddTemporalGetter(library, proto, _u("year"), &gPlainDateGetYearInfo);
            AddTemporalGetter(library, proto, _u("month"), &gPlainDateGetMonthInfo);
            AddTemporalGetter(library, proto, _u("monthCode"), &gPlainDateGetMonthCodeInfo);
            AddTemporalGetter(library, proto, _u("day"), &gPlainDateGetDayInfo);
            AddTemporalGetter(library, proto, _u("dayOfWeek"), &gPlainDateGetDayOfWeekInfo);
            AddTemporalGetter(library, proto, _u("dayOfYear"), &gPlainDateGetDayOfYearInfo);
            AddTemporalGetter(library, proto, _u("weekOfYear"), &gPlainDateGetWeekOfYearInfo);
            AddTemporalGetter(library, proto, _u("yearOfWeek"), &gPlainDateGetYearOfWeekInfo);
            AddTemporalGetter(library, proto, _u("daysInWeek"), &gPlainDateGetDaysInWeekInfo);
            AddTemporalGetter(library, proto, _u("daysInMonth"), &gPlainDateGetDaysInMonthInfo);
            AddTemporalGetter(library, proto, _u("daysInYear"), &gPlainDateGetDaysInYearInfo);
            AddTemporalGetter(library, proto, _u("monthsInYear"), &gPlainDateGetMonthsInYearInfo);
            AddTemporalGetter(library, proto, _u("inLeapYear"), &gPlainDateGetInLeapYearInfo);

            AddTemporalMethod(library, proto, _u("toPlainYearMonth"), &gPlainDateToPlainYearMonthInfo, 0);
            AddTemporalMethod(library, proto, _u("toPlainMonthDay"), &gPlainDateToPlainMonthDayInfo, 0);
            AddTemporalMethod(library, proto, _u("add"), &gPlainDateAddInfo, 1);
            AddTemporalMethod(library, proto, _u("subtract"), &gPlainDateSubtractInfo, 1);
            AddTemporalMethod(library, proto, _u("with"), &gPlainDateWithInfo, 1);
            AddTemporalMethod(library, proto, _u("withCalendar"), &gPlainDateWithCalendarInfo, 1);
            AddTemporalMethod(library, proto, _u("until"), &gPlainDateUntilInfo, 1);
            AddTemporalMethod(library, proto, _u("since"), &gPlainDateSinceInfo, 1);
            AddTemporalMethod(library, proto, _u("equals"), &gPlainDateEqualsInfo, 1);
            AddTemporalMethod(library, proto, _u("toPlainDateTime"), &gPlainDateToPlainDateTimeInfo, 0);
            AddTemporalMethod(library, proto, _u("toZonedDateTime"), &gPlainDateToZonedDateTimeInfo, 1);
            AddTemporalMethod(library, proto, _u("toString"), &gPlainDateToStringInfo, 0);
            AddTemporalMethod(library, proto, _u("toLocaleString"), &gPlainDateToLocaleStringInfo, 0);
            AddTemporalMethod(library, proto, _u("toJSON"), &gPlainDateToJSONInfo, 0);
            AddTemporalMethod(library, proto, _u("valueOf"), &gPlainDateValueOfInfo, 0);
        }

        void InitializePlainYearMonth(JavascriptLibrary* library, DynamicObject* temporalObject)
        {
            Assert(library != nullptr && temporalObject != nullptr);
            RuntimeFunction* ctor = nullptr;
            DynamicObject* proto = RegisterTemporalClass(
                library,
                temporalObject,
                _u("PlainYearMonth"),
                &gPlainYearMonthNewInstanceInfo,
                2,
                _u("Temporal.PlainYearMonth"),
                nullptr,
                &ctor);

            library->SetTemporalPlainYearMonthPrototype(proto);

            AddTemporalMethod(library, ctor, _u("from"), &gPlainYearMonthFromInfo, 1);
            AddTemporalMethod(library, ctor, _u("compare"), &gPlainYearMonthCompareInfo, 2);

            AddTemporalGetter(library, proto, _u("calendarId"), &gPlainYearMonthGetCalendarIdInfo);
            AddTemporalGetter(library, proto, _u("era"), &gPlainYearMonthGetEraInfo);
            AddTemporalGetter(library, proto, _u("eraYear"), &gPlainYearMonthGetEraYearInfo);
            AddTemporalGetter(library, proto, _u("year"), &gPlainYearMonthGetYearInfo);
            AddTemporalGetter(library, proto, _u("month"), &gPlainYearMonthGetMonthInfo);
            AddTemporalGetter(library, proto, _u("monthCode"), &gPlainYearMonthGetMonthCodeInfo);
            AddTemporalGetter(library, proto, _u("daysInYear"), &gPlainYearMonthGetDaysInYearInfo);
            AddTemporalGetter(library, proto, _u("daysInMonth"), &gPlainYearMonthGetDaysInMonthInfo);
            AddTemporalGetter(library, proto, _u("monthsInYear"), &gPlainYearMonthGetMonthsInYearInfo);
            AddTemporalGetter(library, proto, _u("inLeapYear"), &gPlainYearMonthGetInLeapYearInfo);

            AddTemporalMethod(library, proto, _u("with"), &gPlainYearMonthWithInfo, 1);
            AddTemporalMethod(library, proto, _u("add"), &gPlainYearMonthAddInfo, 1);
            AddTemporalMethod(library, proto, _u("subtract"), &gPlainYearMonthSubtractInfo, 1);
            AddTemporalMethod(library, proto, _u("until"), &gPlainYearMonthUntilInfo, 1);
            AddTemporalMethod(library, proto, _u("since"), &gPlainYearMonthSinceInfo, 1);
            AddTemporalMethod(library, proto, _u("equals"), &gPlainYearMonthEqualsInfo, 1);
            AddTemporalMethod(library, proto, _u("toString"), &gPlainYearMonthToStringInfo, 0);
            AddTemporalMethod(library, proto, _u("toLocaleString"), &gPlainYearMonthToLocaleStringInfo, 0);
            AddTemporalMethod(library, proto, _u("toJSON"), &gPlainYearMonthToJSONInfo, 0);
            AddTemporalMethod(library, proto, _u("valueOf"), &gPlainYearMonthValueOfInfo, 0);
            AddTemporalMethod(library, proto, _u("toPlainDate"), &gPlainYearMonthToPlainDateInfo, 1);
        }

        void InitializePlainMonthDay(JavascriptLibrary* library, DynamicObject* temporalObject)
        {
            Assert(library != nullptr && temporalObject != nullptr);
            RuntimeFunction* ctor = nullptr;
            DynamicObject* proto = RegisterTemporalClass(
                library,
                temporalObject,
                _u("PlainMonthDay"),
                &gPlainMonthDayNewInstanceInfo,
                2,
                _u("Temporal.PlainMonthDay"),
                nullptr,
                &ctor);

            library->SetTemporalPlainMonthDayPrototype(proto);

            AddTemporalMethod(library, ctor, _u("from"), &gPlainMonthDayFromInfo, 1);

            AddTemporalGetter(library, proto, _u("calendarId"), &gPlainMonthDayGetCalendarIdInfo);
            AddTemporalGetter(library, proto, _u("monthCode"), &gPlainMonthDayGetMonthCodeInfo);
            AddTemporalGetter(library, proto, _u("day"), &gPlainMonthDayGetDayInfo);

            AddTemporalMethod(library, proto, _u("with"), &gPlainMonthDayWithInfo, 1);
            AddTemporalMethod(library, proto, _u("equals"), &gPlainMonthDayEqualsInfo, 1);
            AddTemporalMethod(library, proto, _u("toString"), &gPlainMonthDayToStringInfo, 0);
            AddTemporalMethod(library, proto, _u("toLocaleString"), &gPlainMonthDayToLocaleStringInfo, 0);
            AddTemporalMethod(library, proto, _u("toJSON"), &gPlainMonthDayToJSONInfo, 0);
            AddTemporalMethod(library, proto, _u("valueOf"), &gPlainMonthDayValueOfInfo, 0);
            AddTemporalMethod(library, proto, _u("toPlainDate"), &gPlainMonthDayToPlainDateInfo, 1);
        }

        DynamicObject* CreatePlainDate(const IsoDateRecord& iso, TemporalCalendarId cal, ScriptContext* scriptContext)
        {
            JavascriptLibrary* library = scriptContext->GetLibrary();
            library->EnsureTemporalObjectReady();
            DynamicObject* proto = library->GetTemporalPlainDatePrototype();
            Assert(proto != nullptr);
            DynamicObject* obj = library->CreateObject(proto);
            TemporalPlainDateState* state = TemporalPlainDateState::New(scriptContext->GetRecycler(), iso, cal);
            BOOL attached = SetState(obj, state);
            AssertOrFailFast(attached != FALSE);
            return obj;
        }

        DynamicObject* CreatePlainDateWithNewTarget(
            const IsoDateRecord& iso,
            TemporalCalendarId cal,
            Var newTarget,
            ScriptContext* scriptContext)
        {
            DynamicObject* obj = OrdinaryCreateFromConstructor(
                newTarget, scriptContext, &JavascriptLibrary::GetTemporalPlainDatePrototype);
            TemporalPlainDateState* state = TemporalPlainDateState::New(scriptContext->GetRecycler(), iso, cal);
            BOOL attached = SetState(obj, state);
            AssertOrFailFast(attached != FALSE);
            return obj;
        }

        DynamicObject* CreatePlainYearMonth(const IsoDateRecord& iso, TemporalCalendarId cal, ScriptContext* scriptContext)
        {
            JavascriptLibrary* library = scriptContext->GetLibrary();
            library->EnsureTemporalObjectReady();
            DynamicObject* proto = library->GetTemporalPlainYearMonthPrototype();
            Assert(proto != nullptr);
            DynamicObject* obj = library->CreateObject(proto);
            TemporalPlainYearMonthState* state = TemporalPlainYearMonthState::New(scriptContext->GetRecycler(), iso, cal);
            BOOL attached = SetState(obj, state);
            AssertOrFailFast(attached != FALSE);
            return obj;
        }

        DynamicObject* CreatePlainYearMonthWithNewTarget(
            const IsoDateRecord& iso,
            TemporalCalendarId cal,
            Var newTarget,
            ScriptContext* scriptContext)
        {
            DynamicObject* obj = OrdinaryCreateFromConstructor(
                newTarget, scriptContext, &JavascriptLibrary::GetTemporalPlainYearMonthPrototype);
            TemporalPlainYearMonthState* state = TemporalPlainYearMonthState::New(scriptContext->GetRecycler(), iso, cal);
            BOOL attached = SetState(obj, state);
            AssertOrFailFast(attached != FALSE);
            return obj;
        }

        DynamicObject* CreatePlainMonthDay(const IsoDateRecord& iso, TemporalCalendarId cal, ScriptContext* scriptContext)
        {
            JavascriptLibrary* library = scriptContext->GetLibrary();
            library->EnsureTemporalObjectReady();
            DynamicObject* proto = library->GetTemporalPlainMonthDayPrototype();
            Assert(proto != nullptr);
            DynamicObject* obj = library->CreateObject(proto);
            TemporalPlainMonthDayState* state = TemporalPlainMonthDayState::New(scriptContext->GetRecycler(), iso, cal);
            BOOL attached = SetState(obj, state);
            AssertOrFailFast(attached != FALSE);
            return obj;
        }

        DynamicObject* CreatePlainMonthDayWithNewTarget(
            const IsoDateRecord& iso,
            TemporalCalendarId cal,
            Var newTarget,
            ScriptContext* scriptContext)
        {
            DynamicObject* obj = OrdinaryCreateFromConstructor(
                newTarget, scriptContext, &JavascriptLibrary::GetTemporalPlainMonthDayPrototype);
            TemporalPlainMonthDayState* state = TemporalPlainMonthDayState::New(scriptContext->GetRecycler(), iso, cal);
            BOOL attached = SetState(obj, state);
            AssertOrFailFast(attached != FALSE);
            return obj;
        }

        bool TryGetPlainDate(Var val, IsoDateRecord* outIso, TemporalCalendarId* outCal)
        {
            TemporalPlainDateState* state = TryGetState<TemporalPlainDateState>(val, TemporalKind::PlainDate);
            if (state == nullptr)
            {
                return false;
            }
            if (outIso != nullptr) *outIso = state->ToIsoDate();
            if (outCal != nullptr) *outCal = state->GetCalendarId();
            return true;
        }

        bool TryGetPlainYearMonth(Var val, IsoDateRecord* outIso, TemporalCalendarId* outCal)
        {
            TemporalPlainYearMonthState* state = TryGetState<TemporalPlainYearMonthState>(val, TemporalKind::PlainYearMonth);
            if (state == nullptr)
            {
                return false;
            }
            if (outIso != nullptr) *outIso = state->ToIsoDate();
            if (outCal != nullptr) *outCal = state->GetCalendarId();
            return true;
        }

        bool TryGetPlainMonthDay(Var val, IsoDateRecord* outIso, TemporalCalendarId* outCal)
        {
            TemporalPlainMonthDayState* state = TryGetState<TemporalPlainMonthDayState>(val, TemporalKind::PlainMonthDay);
            if (state == nullptr)
            {
                return false;
            }
            if (outIso != nullptr) *outIso = state->ToIsoDate();
            if (outCal != nullptr) *outCal = state->GetCalendarId();
            return true;
        }

        // ---------------------------------------------------------------------
        // ToTemporalPlainDate / ToTemporalPlainYearMonth / ToTemporalPlainMonthDay
        // ---------------------------------------------------------------------
        void ToTemporalPlainDate(
            Var item,
            Var optionsVar,
            bool hasOptions,
            IsoDateRecord* outIso,
            TemporalCalendarId* outCal,
            ScriptContext* scriptContext)
        {
            if (TryGetPlainDate(item, outIso, outCal))
            {
                if (hasOptions)
                {
                    RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);
                    GetTemporalOverflowOption(options, scriptContext);
                }
                return;
            }

            PlainDateTimeRecord existingDt;
            if (TryGetPlainDateTime(item, &existingDt))
            {
                if (hasOptions)
                {
                    RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);
                    GetTemporalOverflowOption(options, scriptContext);
                }
                *outIso = existingDt.date;
                *outCal = existingDt.calendarId;
                return;
            }

            ZonedDateTimeRecord existingZdt;
            if (TryGetZonedDateTime(item, &existingZdt))
            {
                if (hasOptions)
                {
                    RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);
                    GetTemporalOverflowOption(options, scriptContext);
                }
                PlainDateTimeRecord local = GetZonedDateTimeLocalIsoDateTime(
                    existingZdt.epochNs, existingZdt.timeZoneId, existingZdt.calendarId, scriptContext);
                *outIso = local.date;
                *outCal = existingZdt.calendarId;
                return;
            }

            if (JavascriptOperators::IsObject(item))
            {
                RecyclableObject* obj = VarTo<RecyclableObject>(item);
                TemporalCalendarId cal = GetTemporalCalendarIdentifierWithISODefault(obj, scriptContext);
                CalendarFieldBag fields;
                PrepareCalendarFields(cal, obj, true, true, false, &fields, scriptContext);

                TemporalOverflow overflow = TemporalOverflow::Constrain;
                if (hasOptions)
                {
                    RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);
                    overflow = GetTemporalOverflowOption(options, scriptContext);
                }

                *outIso = CalendarDateFromFields(cal, fields, overflow, scriptContext);
                *outCal = cal;
                return;
            }

            if (!VarIs<JavascriptString>(item))
            {
                ThrowTypeErrorMessage(scriptContext, _u("Expected a string or object for Temporal.PlainDate"));
            }

            ScopedAsciiString ascii;
            if (!ascii.Init(VarTo<JavascriptString>(item)))
            {
                if (ascii.IsOom())
                {
                    JavascriptError::ThrowOutOfMemoryError(scriptContext);
                }
                ThrowRangeErrorMessage(scriptContext, _u("Invalid ISO date string"));
            }

            ParsedISODateTime parsed;
            if (!ParseTemporalDateTimeString(ascii.Data(), ascii.Length(), &parsed) || parsed.hasZ)
            {
                ThrowRangeErrorMessage(scriptContext, _u("Invalid ISO date string"));
            }

            TemporalCalendarId cal = TemporalCalendarId::Iso8601;
            if (parsed.hasCalendarAnnotation)
            {
                if (!CanonicalizeCalendarString(parsed.calendarAnnotation, strlen(parsed.calendarAnnotation), &cal))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Invalid calendar in ISO date string"));
                }
            }

            if (!IsIsoDateWithinLimits(parsed.year, parsed.month, parsed.day))
            {
                ThrowRangeErrorMessage(scriptContext, _u("ISO date is outside the representable Temporal range"));
            }

            if (hasOptions)
            {
                RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);
                GetTemporalOverflowOption(options, scriptContext);
            }

            outIso->year = parsed.year;
            outIso->month = static_cast<uint8>(parsed.month);
            outIso->day = static_cast<uint8>(parsed.day);
            *outCal = cal;
        }

        void ToTemporalPlainYearMonth(
            Var item,
            Var optionsVar,
            bool hasOptions,
            IsoDateRecord* outIso,
            TemporalCalendarId* outCal,
            ScriptContext* scriptContext)
        {
            if (TryGetPlainYearMonth(item, outIso, outCal))
            {
                if (hasOptions)
                {
                    RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);
                    GetTemporalOverflowOption(options, scriptContext);
                }
                return;
            }

            if (JavascriptOperators::IsObject(item))
            {
                RecyclableObject* obj = VarTo<RecyclableObject>(item);
                TemporalCalendarId cal = GetTemporalCalendarIdentifierWithISODefault(obj, scriptContext);
                CalendarFieldBag fields;
                PrepareCalendarFields(cal, obj, false, true, false, &fields, scriptContext);

                TemporalOverflow overflow = TemporalOverflow::Constrain;
                if (hasOptions)
                {
                    RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);
                    overflow = GetTemporalOverflowOption(options, scriptContext);
                }

                *outIso = CalendarYearMonthFromFields(cal, fields, overflow, scriptContext);
                *outCal = cal;
                return;
            }

            if (!VarIs<JavascriptString>(item))
            {
                ThrowTypeErrorMessage(scriptContext, _u("Expected a string or object for Temporal.PlainYearMonth"));
            }

            ScopedAsciiString ascii;
            if (!ascii.Init(VarTo<JavascriptString>(item)))
            {
                if (ascii.IsOom())
                {
                    JavascriptError::ThrowOutOfMemoryError(scriptContext);
                }
                ThrowRangeErrorMessage(scriptContext, _u("Invalid ISO year-month string"));
            }

            ParsedISODateTime parsed;
            bool hasDay = false;
            if (!ParseTemporalYearMonthString(ascii.Data(), ascii.Length(), &parsed, &hasDay) || parsed.hasZ)
            {
                ThrowRangeErrorMessage(scriptContext, _u("Invalid ISO year-month string"));
            }

            TemporalCalendarId cal = TemporalCalendarId::Iso8601;
            if (parsed.hasCalendarAnnotation)
            {
                if (!CanonicalizeCalendarString(parsed.calendarAnnotation, strlen(parsed.calendarAnnotation), &cal))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Invalid calendar in ISO year-month string"));
                }
            }

            // Non-ISO calendars require a full date string (with day) to establish reference day!
            if (!hasDay && cal != TemporalCalendarId::Iso8601)
            {
                ThrowRangeErrorMessage(scriptContext, _u("Non-ISO PlainYearMonth string requires a day component"));
            }

            if (cal == TemporalCalendarId::Iso8601)
            {
                if (!IsIsoYearMonthWithinLimits(parsed.year, parsed.month))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("ISO year-month is outside the representable Temporal range"));
                }
            }
            else if (!IsIsoDateWithinLimits(parsed.year, parsed.month, parsed.day))
            {
                ThrowRangeErrorMessage(scriptContext, _u("ISO date is outside the representable Temporal range"));
            }

            if (hasOptions)
            {
                RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);
                GetTemporalOverflowOption(options, scriptContext);
            }

            IsoDateRecord rawIso = { parsed.year, static_cast<uint8>(parsed.month), static_cast<uint8>(parsed.day) };
            if (cal == TemporalCalendarId::Iso8601)
            {
                outIso->year = rawIso.year;
                outIso->month = rawIso.month;
                outIso->day = 1;
            }
            else
            {
                CalendarFieldBag fields = IsoDateToBaseCalendarFields(cal, rawIso, CalendarResolveType::YearMonth, scriptContext);
                *outIso = CalendarYearMonthFromFields(cal, fields, TemporalOverflow::Constrain, scriptContext);
            }
            *outCal = cal;
        }

        void ToTemporalPlainMonthDay(
            Var item,
            Var optionsVar,
            bool hasOptions,
            IsoDateRecord* outIso,
            TemporalCalendarId* outCal,
            ScriptContext* scriptContext)
        {
            if (TryGetPlainMonthDay(item, outIso, outCal))
            {
                if (hasOptions)
                {
                    RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);
                    GetTemporalOverflowOption(options, scriptContext);
                }
                return;
            }

            if (JavascriptOperators::IsObject(item))
            {
                RecyclableObject* obj = VarTo<RecyclableObject>(item);
                TemporalCalendarId cal = GetTemporalCalendarIdentifierWithISODefault(obj, scriptContext);
                CalendarFieldBag fields;
                PrepareCalendarFields(cal, obj, true, true, false, &fields, scriptContext);

                TemporalOverflow overflow = TemporalOverflow::Constrain;
                if (hasOptions)
                {
                    RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);
                    overflow = GetTemporalOverflowOption(options, scriptContext);
                }

                *outIso = CalendarMonthDayFromFields(cal, fields, overflow, scriptContext);
                *outCal = cal;
                return;
            }

            if (!VarIs<JavascriptString>(item))
            {
                ThrowTypeErrorMessage(scriptContext, _u("Expected a string or object for Temporal.PlainMonthDay"));
            }

            ScopedAsciiString ascii;
            if (!ascii.Init(VarTo<JavascriptString>(item)))
            {
                if (ascii.IsOom())
                {
                    JavascriptError::ThrowOutOfMemoryError(scriptContext);
                }
                ThrowRangeErrorMessage(scriptContext, _u("Invalid ISO month-day string"));
            }

            ParsedISODateTime parsed;
            bool hasYear = false;
            if (!ParseTemporalMonthDayString(ascii.Data(), ascii.Length(), &parsed, &hasYear) || parsed.hasZ)
            {
                ThrowRangeErrorMessage(scriptContext, _u("Invalid ISO month-day string"));
            }

            TemporalCalendarId cal = TemporalCalendarId::Iso8601;
            if (parsed.hasCalendarAnnotation)
            {
                if (!CanonicalizeCalendarString(parsed.calendarAnnotation, strlen(parsed.calendarAnnotation), &cal))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Invalid calendar in ISO month-day string"));
                }
            }

            if (!hasYear && cal != TemporalCalendarId::Iso8601)
            {
                ThrowRangeErrorMessage(scriptContext, _u("Non-ISO PlainMonthDay string requires a year component"));
            }

            if (cal != TemporalCalendarId::Iso8601 && !IsIsoDateWithinLimits(parsed.year, parsed.month, parsed.day))
            {
                ThrowRangeErrorMessage(scriptContext, _u("ISO date is outside the representable Temporal range"));
            }

            if (hasOptions)
            {
                RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);
                GetTemporalOverflowOption(options, scriptContext);
            }

            IsoDateRecord rawIso = { parsed.year, static_cast<uint8>(parsed.month), static_cast<uint8>(parsed.day) };
            if (cal == TemporalCalendarId::Iso8601)
            {
                outIso->year = 1972;
                outIso->month = rawIso.month;
                outIso->day = rawIso.day;
            }
            else
            {
                CalendarFieldBag fields = IsoDateToBaseCalendarFields(cal, rawIso, CalendarResolveType::MonthDay, scriptContext);
                *outIso = CalendarMonthDayFromFields(cal, fields, TemporalOverflow::Constrain, scriptContext);
            }
            *outCal = cal;
        }

        // ---------------------------------------------------------------------
        // Duration PlainDate relativeTo Integration Helpers
        // ---------------------------------------------------------------------
        RelativeToRecord GetTemporalRelativeToOption(
            RecyclableObject* options,
            ScriptContext* scriptContext)
        {
            RelativeToRecord res;
            memset(&res, 0, sizeof(res));
            if (options == nullptr)
            {
                return res;
            }

            PropertyId pid = scriptContext->GetOrAddPropertyIdTracked(_u("relativeTo"), 10);
            Var rt = JavascriptOperators::GetProperty(options, pid, scriptContext);
            if (JavascriptOperators::IsUndefined(rt))
            {
                return res;
            }

            if (TryGetPlainDate(rt, &res.plainDate, &res.calendarId))
            {
                res.hasPlainDate = true;
                return res;
            }

            PlainDateTimeRecord pdtRel;
            if (TryGetPlainDateTime(rt, &pdtRel))
            {
                res.hasPlainDate = true;
                res.plainDate = pdtRel.date;
                res.calendarId = pdtRel.calendarId;
                return res;
            }

            ZonedDateTimeRecord zdtRel;
            if (TryGetZonedDateTime(rt, &zdtRel))
            {
                res.hasZonedDateTime = true;
                res.zonedEpochNs = zdtRel.epochNs;
                res.calendarId = zdtRel.calendarId;
                size_t tzLen = strlen(zdtRel.timeZoneId);
                js_memcpy_s(res.zonedTimeZoneId, sizeof(res.zonedTimeZoneId), zdtRel.timeZoneId, tzLen + 1);
                return res;
            }

            if (VarIs<JavascriptString>(rt))
            {
                ScopedAsciiString ascii;
                if (!ascii.Init(VarTo<JavascriptString>(rt)))
                {
                    if (ascii.IsOom())
                    {
                        JavascriptError::ThrowOutOfMemoryError(scriptContext);
                    }
                    ThrowRangeErrorMessage(scriptContext, _u("Invalid relativeTo ISO string"));
                }

                ParsedISODateTime parsed;
                if (!ParseTemporalDateTimeString(ascii.Data(), ascii.Length(), &parsed))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Invalid relativeTo ISO string"));
                }

                if (parsed.hasZ && !parsed.hasTimeZoneAnnotation)
                {
                    ThrowRangeErrorMessage(scriptContext, _u("relativeTo string with Z requires a time zone annotation"));
                }

                TemporalCalendarId cal = TemporalCalendarId::Iso8601;
                if (parsed.hasCalendarAnnotation)
                {
                    if (!CanonicalizeCalendarString(parsed.calendarAnnotation, strlen(parsed.calendarAnnotation), &cal))
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("Invalid calendar in relativeTo string"));
                    }
                }

                if (parsed.hasTimeZoneAnnotation)
                {
                    char resolvedTzId[128];
                    if (!ResolveParsedTimeZoneAnnotation(parsed, resolvedTzId, sizeof(resolvedTzId), scriptContext))
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("Unknown time zone annotation in relativeTo string"));
                    }
                    Int128 epochNs = ResolveZonedDateTimeFromParsedString(
                        parsed,
                        resolvedTzId,
                        TemporalOffsetOption::Reject,
                        TemporalDisambiguation::Compatible,
                        scriptContext);
                    res.hasZonedDateTime = true;
                    res.zonedEpochNs = epochNs;
                    res.calendarId = cal;
                    size_t tzLen = strlen(resolvedTzId);
                    js_memcpy_s(res.zonedTimeZoneId, sizeof(res.zonedTimeZoneId), resolvedTzId, tzLen + 1);
                    return res;
                }

                if (!IsIsoDateWithinLimits(parsed.year, parsed.month, parsed.day))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("relativeTo date is outside the representable range"));
                }

                res.hasPlainDate = true;
                res.plainDate.year = parsed.year;
                res.plainDate.month = static_cast<uint8>(parsed.month);
                res.plainDate.day = static_cast<uint8>(parsed.day);
                res.calendarId = cal;
                return res;
            }

            if (!JavascriptOperators::IsObject(rt))
            {
                ThrowTypeErrorMessage(scriptContext, _u("relativeTo must be a string or object"));
            }

            // ES2026 ToRelativeTemporalObject property-bag exact alphabetical read order:
            // calendar, day, [era, eraYear], hour, microsecond, millisecond, minute, month,
            // monthCode, nanosecond, offset, second, timeZone, year.
            RecyclableObject* bag = VarTo<RecyclableObject>(rt);
            TemporalCalendarId cal = GetTemporalCalendarIdentifierWithISODefault(bag, scriptContext);
            bool hasEras = CalendarHasEras(cal);
            CalendarFieldBag fields;
            memset(&fields, 0, sizeof(fields));

            auto ReadOptPosInt = [&](const char16* name, size_t nameLen, bool* outHas, int32* outVal)
            {
                PropertyId fpid = scriptContext->GetOrAddPropertyIdTracked(name, static_cast<charcount_t>(nameLen));
                Var val = JavascriptOperators::GetProperty(bag, fpid, scriptContext);
                if (!JavascriptOperators::IsUndefined(val))
                {
                    double d = ToIntegerWithTruncation(val, scriptContext, name);
                    if (d < 1.0)
                    {
                        ThrowRangeErrorMessage(scriptContext, name);
                    }
                    *outHas = true;
                    *outVal = (d > 1000000.0) ? 1000000 : static_cast<int32>(d);
                }
            };

            auto ReadOptTimeInt = [&](const char16* name, size_t nameLen, double* outVal)
            {
                PropertyId fpid = scriptContext->GetOrAddPropertyIdTracked(name, static_cast<charcount_t>(nameLen));
                Var val = JavascriptOperators::GetProperty(bag, fpid, scriptContext);
                if (!JavascriptOperators::IsUndefined(val))
                {
                    *outVal = ToIntegerWithTruncation(val, scriptContext, name);
                }
            };

            ReadOptPosInt(_u("day"), 3, &fields.hasDay, &fields.day);

            if (hasEras)
            {
                PropertyId eraPid = scriptContext->GetOrAddPropertyIdTracked(_u("era"), 3);
                Var eraVal = JavascriptOperators::GetProperty(bag, eraPid, scriptContext);
                if (!JavascriptOperators::IsUndefined(eraVal))
                {
                    fields.hasEra = true;
                    JavascriptString* eraStr = JavascriptConversion::ToString(eraVal, scriptContext);
                    ScopedAsciiString ascii;
                    if (ascii.Init(eraStr) && ascii.Length() < sizeof(fields.era))
                    {
                        fields.eraAsciiValid = true;
                        js_memcpy_s(fields.era, sizeof(fields.era), ascii.Data(), ascii.Length() + 1);
                    }
                    else if (ascii.IsOom())
                    {
                        JavascriptError::ThrowOutOfMemoryError(scriptContext);
                    }
                }

                PropertyId eyPid = scriptContext->GetOrAddPropertyIdTracked(_u("eraYear"), 7);
                Var eyVal = JavascriptOperators::GetProperty(bag, eyPid, scriptContext);
                if (!JavascriptOperators::IsUndefined(eyVal))
                {
                    fields.hasEraYear = true;
                    fields.eraYear = ToIntegerWithTruncation(eyVal, scriptContext, _u("eraYear"));
                }
            }

            double hour = 0.0, microsecond = 0.0, millisecond = 0.0, minute = 0.0;
            double nanosecond = 0.0, second = 0.0;
            ReadOptTimeInt(_u("hour"), 4, &hour);
            ReadOptTimeInt(_u("microsecond"), 11, &microsecond);
            ReadOptTimeInt(_u("millisecond"), 11, &millisecond);
            ReadOptTimeInt(_u("minute"), 6, &minute);

            ReadOptPosInt(_u("month"), 5, &fields.hasMonth, &fields.month);

            {
                PropertyId mcPid = scriptContext->GetOrAddPropertyIdTracked(_u("monthCode"), 9);
                Var mcVal = JavascriptOperators::GetProperty(bag, mcPid, scriptContext);
                if (!JavascriptOperators::IsUndefined(mcVal))
                {
                    Var prim = JavascriptOperators::IsObject(mcVal)
                        ? JavascriptConversion::ToPrimitive<JavascriptHint::HintString>(mcVal, scriptContext)
                        : mcVal;
                    if (!VarIs<JavascriptString>(prim))
                    {
                        ThrowTypeErrorMessage(scriptContext, _u("monthCode"));
                    }
                    ScopedAsciiString ascii;
                    if (!ascii.Init(VarTo<JavascriptString>(prim)))
                    {
                        if (ascii.IsOom())
                        {
                            JavascriptError::ThrowOutOfMemoryError(scriptContext);
                        }
                        ThrowRangeErrorMessage(scriptContext, _u("Invalid monthCode"));
                    }
                    ParsedMonthCode parsedMc;
                    if (!ParseMonthCodeString(ascii.Data(), ascii.Length(), &parsedMc))
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("Invalid monthCode"));
                    }
                    fields.hasMonthCode = true;
                    fields.monthCode = parsedMc;
                }
            }

            ReadOptTimeInt(_u("nanosecond"), 10, &nanosecond);

            bool hasOffset = false;
            Int128 offsetNs = 0;
            {
                PropertyId offPid = scriptContext->GetOrAddPropertyIdTracked(_u("offset"), 6);
                Var offVal = JavascriptOperators::GetProperty(bag, offPid, scriptContext);
                if (!JavascriptOperators::IsUndefined(offVal))
                {
                    Var prim = JavascriptOperators::IsObject(offVal)
                        ? JavascriptConversion::ToPrimitive<JavascriptHint::HintString>(offVal, scriptContext)
                        : offVal;
                    if (!VarIs<JavascriptString>(prim))
                    {
                        ThrowTypeErrorMessage(scriptContext, _u("offset"));
                    }
                    ScopedAsciiString ascii;
                    if (!ascii.Init(VarTo<JavascriptString>(prim)))
                    {
                        if (ascii.IsOom())
                        {
                            JavascriptError::ThrowOutOfMemoryError(scriptContext);
                        }
                        ThrowRangeErrorMessage(scriptContext, _u("Invalid offset"));
                    }
                    if (!ParseUtcOffsetNanoseconds(ascii.Data(), ascii.Length(), true, &offsetNs, nullptr))
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("Invalid offset"));
                    }
                    hasOffset = true;
                }
            }

            ReadOptTimeInt(_u("second"), 6, &second);

            bool hasTz = false;
            char tzBuf[128] = { 0 };
            {
                PropertyId tzPid = scriptContext->GetOrAddPropertyIdTracked(_u("timeZone"), 8);
                Var tzVal = JavascriptOperators::GetProperty(bag, tzPid, scriptContext);
                if (!JavascriptOperators::IsUndefined(tzVal))
                {
                    hasTz = true;
                    ToTemporalTimeZoneIdentifier(tzVal, tzBuf, sizeof(tzBuf), scriptContext);
                }
            }

            {
                PropertyId yearPid = scriptContext->GetOrAddPropertyIdTracked(_u("year"), 4);
                Var yearVal = JavascriptOperators::GetProperty(bag, yearPid, scriptContext);
                if (!JavascriptOperators::IsUndefined(yearVal))
                {
                    fields.hasYear = true;
                    fields.year = ToIntegerWithTruncation(yearVal, scriptContext, _u("year"));
                }
            }

            IsoDateRecord resolved = CalendarDateFromFields(cal, fields, TemporalOverflow::Constrain, scriptContext);
            if (hasTz)
            {
                auto clampField = [](double v, int32 lo, int32 hi) -> int32
                {
                    if (v < static_cast<double>(lo)) return lo;
                    if (v > static_cast<double>(hi)) return hi;
                    return static_cast<int32>(v);
                };
                PlainTimeRecord pt;
                pt.hour = clampField(hour, 0, 23);
                pt.minute = clampField(minute, 0, 59);
                pt.second = clampField(second, 0, 59);
                pt.millisecond = clampField(millisecond, 0, 999);
                pt.microsecond = clampField(microsecond, 0, 999);
                pt.nanosecond = clampField(nanosecond, 0, 999);

                OffsetBehaviour ob = hasOffset ? OffsetBehaviour::Option : OffsetBehaviour::Wall;
                Int128 epochNs = InterpretISODateTimeOffset(
                    tzBuf,
                    resolved,
                    pt,
                    ob,
                    offsetNs,
                    TemporalOffsetOption::Reject,
                    TemporalDisambiguation::Compatible,
                    MatchBehaviour::Exact,
                    scriptContext);
                res.hasZonedDateTime = true;
                res.zonedEpochNs = epochNs;
                res.calendarId = cal;
                size_t tzLen = strlen(tzBuf);
                js_memcpy_s(res.zonedTimeZoneId, sizeof(res.zonedTimeZoneId), tzBuf, tzLen + 1);
                return res;
            }

            res.hasPlainDate = true;
            res.plainDate = resolved;
            res.calendarId = cal;
            return res;
        }

        // ES2026 BubbleRelativeDuration for PlainDate
        void BubblePlainDateDuration(
            TemporalCalendarId cal,
            const IsoDateRecord& relIso,
            int sign,
            TemporalUnit largestUnit,
            TemporalUnit smallestUnit,
            bool allowRelaxedIsoBounds,
            int64& years,
            int64& months,
            int64& weeks,
            int64& days,
            ScriptContext* scriptContext)
        {
            if (sign == 0)
            {
                return;
            }
            if (smallestUnit == TemporalUnit::Day &&
                (largestUnit == TemporalUnit::Month || largestUnit == TemporalUnit::Year))
            {
                CalendarDateDuration cur = { years, months, weeks, days };
                IsoDateRecord endIso;
                if (!TryCalendarDateAdd(cal, relIso, cur, TemporalOverflow::Constrain, !allowRelaxedIsoBounds, &endIso, scriptContext))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Rounded duration exceeds representable date range"));
                }
                while (true)
                {
                    CalendarDateDuration nextM = { years, months + sign, 0, 0 };
                    IsoDateRecord nextMonthIso;
                    if (!TryCalendarDateAdd(cal, relIso, nextM, TemporalOverflow::Constrain, !allowRelaxedIsoBounds, &nextMonthIso, scriptContext))
                    {
                        break;
                    }
                    if (CompareIsoDates(endIso, nextMonthIso) * sign >= 0)
                    {
                        months += sign;
                        days = 0;
                        weeks = 0;
                    }
                    else
                    {
                        break;
                    }
                }
            }

            if ((smallestUnit == TemporalUnit::Day || smallestUnit == TemporalUnit::Month) &&
                largestUnit == TemporalUnit::Year && months != 0)
            {
                CalendarDateDuration cur = { years, months, 0, 0 };
                IsoDateRecord endIso;
                if (!TryCalendarDateAdd(cal, relIso, cur, TemporalOverflow::Constrain, !allowRelaxedIsoBounds, &endIso, scriptContext))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Rounded duration exceeds representable date range"));
                }
                while (true)
                {
                    CalendarDateDuration nextY = { years + sign, 0, 0, 0 };
                    IsoDateRecord nextYearIso;
                    if (!TryCalendarDateAdd(cal, relIso, nextY, TemporalOverflow::Constrain, !allowRelaxedIsoBounds, &nextYearIso, scriptContext))
                    {
                        break;
                    }
                    if (CompareIsoDates(endIso, nextYearIso) * sign >= 0)
                    {
                        years += sign;
                        months = 0;
                    }
                    else
                    {
                        break;
                    }
                }
            }
        }

        int32 CompareRelativeDurationsPlainDate(
            const ParsedDurationRecord& d1,
            const ParsedDurationRecord& d2,
            const IsoDateRecord& relIso,
            TemporalCalendarId cal,
            ScriptContext* scriptContext)
        {
            Int128 ns1 = DurationToRelativeNanoseconds(d1, relIso, cal, false, scriptContext);
            Int128 ns2 = DurationToRelativeNanoseconds(d2, relIso, cal, false, scriptContext);
            return (ns1 < ns2) ? -1 : ((ns1 > ns2) ? 1 : 0);
        }

        ParsedDurationRecord RoundRelativeDurationPlainDate(
            const ParsedDurationRecord& dur,
            const IsoDateRecord& relIso,
            TemporalCalendarId cal,
            TemporalUnit largestUnit,
            TemporalUnit smallestUnit,
            int64 roundingIncrement,
            TemporalRoundingMode roundingMode,
            bool allowRelaxedIsoBounds,
            ScriptContext* scriptContext)
        {
            Int128 targetTotalNs = DurationToRelativeNanoseconds(dur, relIso, cal, allowRelaxedIsoBounds, scriptContext);
            int sign = (targetTotalNs > 0) ? 1 : ((targetTotalNs < 0) ? -1 : 0);
            if (sign == 0)
            {
                ParsedDurationRecord zero;
                memset(&zero, 0, sizeof(zero));
                return zero;
            }
            if (!allowRelaxedIsoBounds && IsoDateToEpochDays(relIso.year, relIso.month, relIso.day) < -100000000LL)
            {
                ThrowRangeErrorMessage(scriptContext, _u("relativeTo date is outside ISO date-time limits at midnight"));
            }

            // Case 1: Time smallestUnit (Hour..Nanosecond)
            if (UnitRank(smallestUnit) >= UnitRank(TemporalUnit::Hour))
            {
                UInt128 incNs = static_cast<UInt128>(roundingIncrement) *
                    static_cast<UInt128>(UnitToNanoseconds(smallestUnit));
                Int128 roundedTotalNs = RoundNumberToIncrement(targetTotalNs, incNs, roundingMode);
                if (AbsInt128(roundedTotalNs) >= kMaxTimeDurationLimitNs)
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Rounded Temporal.Duration is out of range"));
                }

                if (UnitRank(largestUnit) >= UnitRank(TemporalUnit::Day))
                {
                    ParsedDurationRecord out;
                    if (!BalanceTimeDurationToRecord(roundedTotalNs, largestUnit, &out))
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("Rounded Temporal.Duration is out of range"));
                    }
                    return out;
                }

                // largestUnit is Year, Month, or Week
                Int128 origWholeDays = targetTotalNs / kNsPerDay;
                Int128 wholeDays = roundedTotalNs / kNsPerDay;
                Int128 remTimeNs = roundedTotalNs % kNsPerDay;
                if (wholeDays < -300000000 || wholeDays > 300000000)
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Rounded Temporal.Duration is out of range"));
                }
                CalendarDateDuration dayShift = { 0, 0, 0, static_cast<int64>(wholeDays) };
                IsoDateRecord targetIso;
                if (!TryCalendarDateAdd(cal, relIso, dayShift, TemporalOverflow::Constrain, !allowRelaxedIsoBounds, &targetIso, scriptContext))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Rounded Temporal.Duration is out of range"));
                }
                CalendarDateDuration balanced = CalendarDateUntil(cal, relIso, targetIso, largestUnit, scriptContext);
                if (AbsInt128(wholeDays) > AbsInt128(origWholeDays))
                {
                    int rSign = (roundedTotalNs > 0) ? 1 : ((roundedTotalNs < 0) ? -1 : 0);
                    BubblePlainDateDuration(
                        cal,
                        relIso,
                        rSign,
                        largestUnit,
                        TemporalUnit::Day,
                        allowRelaxedIsoBounds,
                        balanced.years,
                        balanced.months,
                        balanced.weeks,
                        balanced.days,
                        scriptContext);
                }
                return MakeDurationFromDateAndTime(
                    balanced.years, balanced.months, balanced.weeks, balanced.days, remTimeNs, largestUnit, scriptContext);
            }

            // Case 2: Day smallestUnit
            if (smallestUnit == TemporalUnit::Day)
            {
                if (largestUnit == TemporalUnit::Day)
                {
                    UInt128 incNs = static_cast<UInt128>(roundingIncrement) * static_cast<UInt128>(kNsPerDay);
                    Int128 roundedNs = RoundNumberToIncrement(targetTotalNs, incNs, roundingMode);
                    if (AbsInt128(roundedNs) >= kMaxTimeDurationLimitNs)
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("Rounded Temporal.Duration is out of range"));
                    }
                    return MakeDurationFromDateAndTime(0, 0, 0, static_cast<int64>(roundedNs / kNsPerDay), 0, TemporalUnit::Day, scriptContext);
                }

                // largestUnit is Year, Month, or Week
                Int128 wholeDays = targetTotalNs / kNsPerDay;
                Int128 remTimeNs = targetTotalNs % kNsPerDay;
                CalendarDateDuration dayShift = { 0, 0, 0, static_cast<int64>(wholeDays) };
                IsoDateRecord destIso;
                if (!TryCalendarDateAdd(cal, relIso, dayShift, TemporalOverflow::Constrain, !allowRelaxedIsoBounds, &destIso, scriptContext))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Rounded Temporal.Duration is out of range"));
                }
                CalendarDateDuration unrounded = CalendarDateUntil(cal, relIso, destIso, largestUnit, scriptContext);

                Int128 remDayNs = static_cast<Int128>(unrounded.days) * kNsPerDay + remTimeNs;
                UInt128 incNs = static_cast<UInt128>(roundingIncrement) * static_cast<UInt128>(kNsPerDay);
                Int128 roundedRemNs = RoundNumberToIncrement(remDayNs, incNs, roundingMode);
                int64 roundedDays = static_cast<int64>(roundedRemNs / kNsPerDay);

                int64 y = unrounded.years;
                int64 m = unrounded.months;
                int64 w = unrounded.weeks;
                int64 d = roundedDays;
                if (largestUnit == TemporalUnit::Week)
                {
                    int64 totalW = w * 7LL + d;
                    w = totalW / 7LL;
                    d = totalW % 7LL;
                }
                else
                {
                    BubblePlainDateDuration(cal, relIso, sign, largestUnit, TemporalUnit::Day, allowRelaxedIsoBounds, y, m, w, d, scriptContext);
                }
                return MakeDurationFromDateAndTime(y, m, w, d, 0, largestUnit, scriptContext);
            }

            // Compute unrounded date decomposition from relIso -> destIso (truncating sub-day toward 0)
            Int128 wholeDays = targetTotalNs / kNsPerDay;
            CalendarDateDuration dayShift = { 0, 0, 0, static_cast<int64>(wholeDays) };
            IsoDateRecord destIso;
            if (!TryCalendarDateAdd(cal, relIso, dayShift, TemporalOverflow::Constrain, !allowRelaxedIsoBounds, &destIso, scriptContext))
            {
                ThrowRangeErrorMessage(scriptContext, _u("Rounded Temporal.Duration is out of range"));
            }

            // Case 3: Week smallestUnit
            if (smallestUnit == TemporalUnit::Week)
            {
                if (largestUnit == TemporalUnit::Week)
                {
                    UInt128 incNs = static_cast<UInt128>(roundingIncrement) * static_cast<UInt128>(7) * static_cast<UInt128>(kNsPerDay);
                    Int128 roundedNs = RoundNumberToIncrement(targetTotalNs, incNs, roundingMode);
                    int64 weeks = static_cast<int64>(roundedNs / (static_cast<Int128>(7) * kNsPerDay));
                    return MakeDurationFromDateAndTime(0, 0, weeks, 0, 0, TemporalUnit::Week, scriptContext);
                }

                // largestUnit is Year or Month: keep (years, months), round remaining days+time into weeks (no bubble to months!)
                CalendarDateDuration unrounded = CalendarDateUntil(cal, relIso, destIso, largestUnit, scriptContext);
                CalendarDateDuration ymOnly = { unrounded.years, unrounded.months, 0, 0 };
                IsoDateRecord midIso;
                if (!TryCalendarDateAdd(cal, relIso, ymOnly, TemporalOverflow::Constrain, !allowRelaxedIsoBounds, &midIso, scriptContext))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Rounded Temporal.Duration is out of range"));
                }
                Int128 remNs = targetTotalNs - DateDiffNanoseconds(relIso, midIso);
                UInt128 incNs = static_cast<UInt128>(roundingIncrement) * static_cast<UInt128>(7) * static_cast<UInt128>(kNsPerDay);
                Int128 roundedWeekNs = RoundNumberToIncrement(remNs, incNs, roundingMode);
                int64 weeks = static_cast<int64>(roundedWeekNs / (static_cast<Int128>(7) * kNsPerDay));
                return MakeDurationFromDateAndTime(unrounded.years, unrounded.months, weeks, 0, 0, largestUnit, scriptContext);
            }

            // Case 4: Month smallestUnit
            if (smallestUnit == TemporalUnit::Month)
            {
                CalendarDateDuration unrounded = CalendarDateUntil(cal, relIso, destIso, largestUnit, scriptContext);
                int64 fixedYears = (largestUnit == TemporalUnit::Year) ? unrounded.years : 0;
                int64 r1 = (unrounded.months / roundingIncrement) * roundingIncrement;
                int64 r2 = r1 + sign * roundingIncrement;

                IsoDateRecord startIso, endIso;
                CalendarDateDuration d1 = { fixedYears, r1, 0, 0 };
                CalendarDateDuration d2 = { fixedYears, r2, 0, 0 };
                if (!TryCalendarDateAdd(cal, relIso, d1, TemporalOverflow::Constrain, !allowRelaxedIsoBounds, &startIso, scriptContext) ||
                    !TryCalendarDateAdd(cal, relIso, d2, TemporalOverflow::Constrain, !allowRelaxedIsoBounds, &endIso, scriptContext))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Rounded Temporal.Duration exceeds representable date range"));
                }

                Int128 startNs = DateDiffNanoseconds(relIso, startIso);
                Int128 endNs = DateDiffNanoseconds(relIso, endIso);
                Int128 num = targetTotalNs - startNs;
                Int128 den = endNs - startNs;
                Assert(den != 0);

                // Handle rare day-clamping edge where |num| >= |den|
                while (AbsInt128(num) >= AbsInt128(den) && ((num > 0) == (sign > 0)))
                {
                    r1 = r2;
                    r2 += sign * roundingIncrement;
                    startIso = endIso;
                    startNs = endNs;
                    CalendarDateDuration dNext = { fixedYears, r2, 0, 0 };
                    if (!TryCalendarDateAdd(cal, relIso, dNext, TemporalOverflow::Constrain, !allowRelaxedIsoBounds, &endIso, scriptContext))
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("Rounded Temporal.Duration exceeds representable date range"));
                    }
                    endNs = DateDiffNanoseconds(relIso, endIso);
                    num = targetTotalNs - startNs;
                    den = endNs - startNs;
                }

                int64 roundedMonths = ApplyRationalRounding(
                    r1, r2, AbsInt128(num), AbsInt128(den), sign, roundingMode, roundingIncrement);

                int64 y = fixedYears;
                int64 m = roundedMonths;
                int64 w = 0;
                int64 d = 0;
                if (largestUnit == TemporalUnit::Year)
                {
                    BubblePlainDateDuration(cal, relIso, sign, TemporalUnit::Year, TemporalUnit::Month, allowRelaxedIsoBounds, y, m, w, d, scriptContext);
                }
                return MakeDurationFromDateAndTime(y, m, 0, 0, 0, largestUnit, scriptContext);
            }

            // Case 5: Year smallestUnit (largestUnit == Year)
            CalendarDateDuration unrounded = CalendarDateUntil(cal, relIso, destIso, TemporalUnit::Year, scriptContext);
            int64 r1 = (unrounded.years / roundingIncrement) * roundingIncrement;
            int64 r2 = r1 + sign * roundingIncrement;

            IsoDateRecord startIso, endIso;
            CalendarDateDuration d1 = { r1, 0, 0, 0 };
            CalendarDateDuration d2 = { r2, 0, 0, 0 };
            if (!TryCalendarDateAdd(cal, relIso, d1, TemporalOverflow::Constrain, !allowRelaxedIsoBounds, &startIso, scriptContext) ||
                !TryCalendarDateAdd(cal, relIso, d2, TemporalOverflow::Constrain, !allowRelaxedIsoBounds, &endIso, scriptContext))
            {
                ThrowRangeErrorMessage(scriptContext, _u("Rounded Temporal.Duration exceeds representable date range"));
            }

            Int128 startNs = DateDiffNanoseconds(relIso, startIso);
            Int128 endNs = DateDiffNanoseconds(relIso, endIso);
            Int128 num = targetTotalNs - startNs;
            Int128 den = endNs - startNs;
            Assert(den != 0);

            while (AbsInt128(num) >= AbsInt128(den) && ((num > 0) == (sign > 0)))
            {
                r1 = r2;
                r2 += sign * roundingIncrement;
                startIso = endIso;
                startNs = endNs;
                CalendarDateDuration dNext = { r2, 0, 0, 0 };
                if (!TryCalendarDateAdd(cal, relIso, dNext, TemporalOverflow::Constrain, !allowRelaxedIsoBounds, &endIso, scriptContext))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Rounded Temporal.Duration exceeds representable date range"));
                }
                endNs = DateDiffNanoseconds(relIso, endIso);
                num = targetTotalNs - startNs;
                den = endNs - startNs;
            }

            int64 roundedYears = ApplyRationalRounding(
                r1, r2, AbsInt128(num), AbsInt128(den), sign, roundingMode, roundingIncrement);
            return MakeDurationFromDateAndTime(roundedYears, 0, 0, 0, 0, TemporalUnit::Year, scriptContext);
        }

        double TotalRelativeDurationPlainDate(
            const ParsedDurationRecord& dur,
            const IsoDateRecord& relIso,
            TemporalCalendarId cal,
            TemporalUnit unit,
            ScriptContext* scriptContext)
        {
            Int128 targetTotalNs = DurationToRelativeNanoseconds(dur, relIso, cal, false, scriptContext);
            if (targetTotalNs == 0)
            {
                return 0.0;
            }
            if (IsoDateToEpochDays(relIso.year, relIso.month, relIso.day) < -100000000LL)
            {
                ThrowRangeErrorMessage(scriptContext, _u("relativeTo date is outside ISO date-time limits at midnight"));
            }

            // Fixed-length units (Week, Day, Hour..Nanosecond) for PlainDate
            if (unit == TemporalUnit::Week)
            {
                return NormalizeZero(Int128DivToDouble(targetTotalNs, static_cast<UInt128>(7) * static_cast<UInt128>(kNsPerDay)));
            }
            if (UnitRank(unit) >= UnitRank(TemporalUnit::Day))
            {
                return NormalizeZero(Int128DivToDouble(targetTotalNs, static_cast<UInt128>(UnitToNanoseconds(unit))));
            }

            // Calendar-length units (Year or Month)
            int sign = (targetTotalNs > 0) ? 1 : -1;
            Int128 wholeDays = targetTotalNs / kNsPerDay;
            CalendarDateDuration dayShift = { 0, 0, 0, static_cast<int64>(wholeDays) };
            IsoDateRecord destIso = CalendarDateAdd(cal, relIso, dayShift, TemporalOverflow::Constrain, scriptContext);
            CalendarDateDuration unrounded = CalendarDateUntil(cal, relIso, destIso, unit, scriptContext);

            int64 r1 = (unit == TemporalUnit::Year) ? unrounded.years : unrounded.months;
            int64 r2 = r1 + sign;

            CalendarDateDuration d1 = (unit == TemporalUnit::Year)
                ? CalendarDateDuration{ r1, 0, 0, 0 }
                : CalendarDateDuration{ 0, r1, 0, 0 };
            CalendarDateDuration d2 = (unit == TemporalUnit::Year)
                ? CalendarDateDuration{ r2, 0, 0, 0 }
                : CalendarDateDuration{ 0, r2, 0, 0 };

            IsoDateRecord startIso = CalendarDateAdd(cal, relIso, d1, TemporalOverflow::Constrain, scriptContext);
            IsoDateRecord endIso = CalendarDateAdd(cal, relIso, d2, TemporalOverflow::Constrain, scriptContext);

            Int128 startNs = DateDiffNanoseconds(relIso, startIso);
            Int128 endNs = DateDiffNanoseconds(relIso, endIso);
            Int128 num = targetTotalNs - startNs;
            Int128 den = endNs - startNs;
            Assert(den != 0);

            while (AbsInt128(num) >= AbsInt128(den) && ((num > 0) == (sign > 0)))
            {
                r1 = r2;
                r2 += sign;
                startIso = endIso;
                startNs = endNs;
                CalendarDateDuration dNext = (unit == TemporalUnit::Year)
                    ? CalendarDateDuration{ r2, 0, 0, 0 }
                    : CalendarDateDuration{ 0, r2, 0, 0 };
                endIso = CalendarDateAdd(cal, relIso, dNext, TemporalOverflow::Constrain, scriptContext);
                endNs = DateDiffNanoseconds(relIso, endIso);
                num = targetTotalNs - startNs;
                den = endNs - startNs;
            }

            UInt128 absDen = AbsInt128(den);
            Int128 totalNum = static_cast<Int128>(r1) * static_cast<Int128>(absDen) +
                (sign > 0 ? static_cast<Int128>(AbsInt128(num)) : -static_cast<Int128>(AbsInt128(num)));
            return NormalizeZero(Int128DivToDouble(totalNum, absDen));
        }

        const char16* TryGetPlainDateDebuggerDisplayName(const FunctionInfo* functionInfo)
        {
            if (functionInfo == &gNowPlainDateISOInfo) return _u("Temporal.Now.plainDateISO");

            if (functionInfo == &gPlainDateNewInstanceInfo) return _u("Temporal.PlainDate");
            if (functionInfo == &gPlainDateFromInfo) return _u("Temporal.PlainDate.from");
            if (functionInfo == &gPlainDateCompareInfo) return _u("Temporal.PlainDate.compare");
            if (functionInfo == &gPlainDateGetCalendarIdInfo) return _u("get Temporal.PlainDate.prototype.calendarId");
            if (functionInfo == &gPlainDateGetEraInfo) return _u("get Temporal.PlainDate.prototype.era");
            if (functionInfo == &gPlainDateGetEraYearInfo) return _u("get Temporal.PlainDate.prototype.eraYear");
            if (functionInfo == &gPlainDateGetYearInfo) return _u("get Temporal.PlainDate.prototype.year");
            if (functionInfo == &gPlainDateGetMonthInfo) return _u("get Temporal.PlainDate.prototype.month");
            if (functionInfo == &gPlainDateGetMonthCodeInfo) return _u("get Temporal.PlainDate.prototype.monthCode");
            if (functionInfo == &gPlainDateGetDayInfo) return _u("get Temporal.PlainDate.prototype.day");
            if (functionInfo == &gPlainDateGetDayOfWeekInfo) return _u("get Temporal.PlainDate.prototype.dayOfWeek");
            if (functionInfo == &gPlainDateGetDayOfYearInfo) return _u("get Temporal.PlainDate.prototype.dayOfYear");
            if (functionInfo == &gPlainDateGetWeekOfYearInfo) return _u("get Temporal.PlainDate.prototype.weekOfYear");
            if (functionInfo == &gPlainDateGetYearOfWeekInfo) return _u("get Temporal.PlainDate.prototype.yearOfWeek");
            if (functionInfo == &gPlainDateGetDaysInWeekInfo) return _u("get Temporal.PlainDate.prototype.daysInWeek");
            if (functionInfo == &gPlainDateGetDaysInMonthInfo) return _u("get Temporal.PlainDate.prototype.daysInMonth");
            if (functionInfo == &gPlainDateGetDaysInYearInfo) return _u("get Temporal.PlainDate.prototype.daysInYear");
            if (functionInfo == &gPlainDateGetMonthsInYearInfo) return _u("get Temporal.PlainDate.prototype.monthsInYear");
            if (functionInfo == &gPlainDateGetInLeapYearInfo) return _u("get Temporal.PlainDate.prototype.inLeapYear");
            if (functionInfo == &gPlainDateToPlainYearMonthInfo) return _u("Temporal.PlainDate.prototype.toPlainYearMonth");
            if (functionInfo == &gPlainDateToPlainMonthDayInfo) return _u("Temporal.PlainDate.prototype.toPlainMonthDay");
            if (functionInfo == &gPlainDateAddInfo) return _u("Temporal.PlainDate.prototype.add");
            if (functionInfo == &gPlainDateSubtractInfo) return _u("Temporal.PlainDate.prototype.subtract");
            if (functionInfo == &gPlainDateWithInfo) return _u("Temporal.PlainDate.prototype.with");
            if (functionInfo == &gPlainDateWithCalendarInfo) return _u("Temporal.PlainDate.prototype.withCalendar");
            if (functionInfo == &gPlainDateUntilInfo) return _u("Temporal.PlainDate.prototype.until");
            if (functionInfo == &gPlainDateSinceInfo) return _u("Temporal.PlainDate.prototype.since");
            if (functionInfo == &gPlainDateEqualsInfo) return _u("Temporal.PlainDate.prototype.equals");
            if (functionInfo == &gPlainDateToPlainDateTimeInfo) return _u("Temporal.PlainDate.prototype.toPlainDateTime");
            if (functionInfo == &gPlainDateToZonedDateTimeInfo) return _u("Temporal.PlainDate.prototype.toZonedDateTime");
            if (functionInfo == &gPlainDateToStringInfo) return _u("Temporal.PlainDate.prototype.toString");
            if (functionInfo == &gPlainDateToLocaleStringInfo) return _u("Temporal.PlainDate.prototype.toLocaleString");
            if (functionInfo == &gPlainDateToJSONInfo) return _u("Temporal.PlainDate.prototype.toJSON");
            if (functionInfo == &gPlainDateValueOfInfo) return _u("Temporal.PlainDate.prototype.valueOf");

            if (functionInfo == &gPlainYearMonthNewInstanceInfo) return _u("Temporal.PlainYearMonth");
            if (functionInfo == &gPlainYearMonthFromInfo) return _u("Temporal.PlainYearMonth.from");
            if (functionInfo == &gPlainYearMonthCompareInfo) return _u("Temporal.PlainYearMonth.compare");
            if (functionInfo == &gPlainYearMonthGetCalendarIdInfo) return _u("get Temporal.PlainYearMonth.prototype.calendarId");
            if (functionInfo == &gPlainYearMonthGetEraInfo) return _u("get Temporal.PlainYearMonth.prototype.era");
            if (functionInfo == &gPlainYearMonthGetEraYearInfo) return _u("get Temporal.PlainYearMonth.prototype.eraYear");
            if (functionInfo == &gPlainYearMonthGetYearInfo) return _u("get Temporal.PlainYearMonth.prototype.year");
            if (functionInfo == &gPlainYearMonthGetMonthInfo) return _u("get Temporal.PlainYearMonth.prototype.month");
            if (functionInfo == &gPlainYearMonthGetMonthCodeInfo) return _u("get Temporal.PlainYearMonth.prototype.monthCode");
            if (functionInfo == &gPlainYearMonthGetDaysInYearInfo) return _u("get Temporal.PlainYearMonth.prototype.daysInYear");
            if (functionInfo == &gPlainYearMonthGetDaysInMonthInfo) return _u("get Temporal.PlainYearMonth.prototype.daysInMonth");
            if (functionInfo == &gPlainYearMonthGetMonthsInYearInfo) return _u("get Temporal.PlainYearMonth.prototype.monthsInYear");
            if (functionInfo == &gPlainYearMonthGetInLeapYearInfo) return _u("get Temporal.PlainYearMonth.prototype.inLeapYear");
            if (functionInfo == &gPlainYearMonthWithInfo) return _u("Temporal.PlainYearMonth.prototype.with");
            if (functionInfo == &gPlainYearMonthAddInfo) return _u("Temporal.PlainYearMonth.prototype.add");
            if (functionInfo == &gPlainYearMonthSubtractInfo) return _u("Temporal.PlainYearMonth.prototype.subtract");
            if (functionInfo == &gPlainYearMonthUntilInfo) return _u("Temporal.PlainYearMonth.prototype.until");
            if (functionInfo == &gPlainYearMonthSinceInfo) return _u("Temporal.PlainYearMonth.prototype.since");
            if (functionInfo == &gPlainYearMonthEqualsInfo) return _u("Temporal.PlainYearMonth.prototype.equals");
            if (functionInfo == &gPlainYearMonthToStringInfo) return _u("Temporal.PlainYearMonth.prototype.toString");
            if (functionInfo == &gPlainYearMonthToLocaleStringInfo) return _u("Temporal.PlainYearMonth.prototype.toLocaleString");
            if (functionInfo == &gPlainYearMonthToJSONInfo) return _u("Temporal.PlainYearMonth.prototype.toJSON");
            if (functionInfo == &gPlainYearMonthValueOfInfo) return _u("Temporal.PlainYearMonth.prototype.valueOf");
            if (functionInfo == &gPlainYearMonthToPlainDateInfo) return _u("Temporal.PlainYearMonth.prototype.toPlainDate");

            if (functionInfo == &gPlainMonthDayNewInstanceInfo) return _u("Temporal.PlainMonthDay");
            if (functionInfo == &gPlainMonthDayFromInfo) return _u("Temporal.PlainMonthDay.from");
            if (functionInfo == &gPlainMonthDayGetCalendarIdInfo) return _u("get Temporal.PlainMonthDay.prototype.calendarId");
            if (functionInfo == &gPlainMonthDayGetMonthCodeInfo) return _u("get Temporal.PlainMonthDay.prototype.monthCode");
            if (functionInfo == &gPlainMonthDayGetDayInfo) return _u("get Temporal.PlainMonthDay.prototype.day");
            if (functionInfo == &gPlainMonthDayWithInfo) return _u("Temporal.PlainMonthDay.prototype.with");
            if (functionInfo == &gPlainMonthDayEqualsInfo) return _u("Temporal.PlainMonthDay.prototype.equals");
            if (functionInfo == &gPlainMonthDayToStringInfo) return _u("Temporal.PlainMonthDay.prototype.toString");
            if (functionInfo == &gPlainMonthDayToLocaleStringInfo) return _u("Temporal.PlainMonthDay.prototype.toLocaleString");
            if (functionInfo == &gPlainMonthDayToJSONInfo) return _u("Temporal.PlainMonthDay.prototype.toJSON");
            if (functionInfo == &gPlainMonthDayValueOfInfo) return _u("Temporal.PlainMonthDay.prototype.valueOf");
            if (functionInfo == &gPlainMonthDayToPlainDateInfo) return _u("Temporal.PlainMonthDay.prototype.toPlainDate");

            return nullptr;
        }
    } // namespace Temporal
} // namespace Js
