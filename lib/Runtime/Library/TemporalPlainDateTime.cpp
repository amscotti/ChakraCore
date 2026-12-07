//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#include "RuntimeLibraryPch.h"
#include "Library/TemporalPlainDateTime.h"
#include "Library/TemporalZonedDateTime.h"
#include "Library/TemporalPlainDate.h"
#include "Library/TemporalDuration.h"
#ifdef INTL_ICU
#include "Library/IntlDateTimeFormat.h"
#endif
#include <cmath>
#include <cstdio>
#include <cstring>

// Ownership record (doc/memory-management.md section 3):
//
// Resource / creation call:   TemporalPlainDateTimeState allocated via RecyclerNewLeaf inside
//                             CreatePlainDateTime / CreatePlainDateTimeWithNewTarget; local
//                             FunctionInfo descriptors live in static read-only storage inside
//                             this TU.
// Domain / allocator:         Recycler leaf heap (TemporalPlainDateTimeState contains only POD
//                             fields: HiddenObjectState header + 16-byte packed payload of
//                             int32 isoYear, uint8 isoMonth/isoDay/hour/minute/second,
//                             TemporalCalendarId calendarId, uint16 millisecond/microsecond/
//                             nanosecond). Zero GC pointers, zero native heap handles, zero
//                             finalizer needed.
// Physical base / release:    Owned exclusively by Recycler via owning DynamicObject's
//                             InternalPropertyIds::HiddenObject internal property.
// Logical / borrowed views:   All methods copy PlainDateTimeRecord by value onto the C++ stack
//                             before performing any user-visible coercion, option read, calendar
//                             projection, or ICU call. No TemporalPlainDateTimeState* pointer is
//                             dereferenced across user-code reentrancy or GC allocations.
// Owner / transfer point:     Created in CreatePlainDateTime / CreatePlainDateTimeWithNewTarget
//                             and published via SetState(obj, state) before returning to script.
// Borrow invalidation:        Validated via RequireState<TemporalPlainDateTimeState> /
//                             TryGetPlainDateTime through HiddenObjectState (magic +
//                             HiddenObjectStateDomain::Temporal + TemporalKind::PlainDateTime).
//                             Cross-realm receivers work via DynamicObject::TryVarToBaseDynamicObject.
// Reentrancy:                 Constructor coerces all 10 arguments in order before creating the
//                             object via OrdinaryCreateFromConstructor; from/with/add/subtract/
//                             until/since/round/equals/toString complete all JS property reads in
//                             exact ECMA-262 alphabetical order before date/time arithmetic;
//                             Now.plainDateTimeISO resolves the timeZone argument before querying
//                             the system clock and ICU time-zone offset.
// Thread / context:           Owning ScriptContext thread only.
// Bounds / exhaustion:        ISO date-time validated strictly within
//                             (kMinEpochNanoseconds - kNsPerDay, kMaxEpochNanoseconds + kNsPerDay),
//                             i.e. [-271821-04-19T00:00:00.000000001, +275760-09-13T23:59:59.999999999].
// Tests:                      test/Temporal/temporal_t4_plain_datetime.js (under -CollectGarbage,
//                             -intl-, ASan, UBSan, FullJIT) and Test262 built-ins/Temporal +
//                             intl402/Temporal {PlainDateTime,Now/plainDateTimeISO} and cross-type
//                             PlainDate/PlainTime/Duration suites.

namespace Js
{
    namespace Temporal
    {
        namespace
        {
            Var EntryNowPlainDateTimeISO(RecyclableObject* function, CallInfo callInfo, ...);

            Var EntryPlainDateTimeNewInstance(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeFrom(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeCompare(RecyclableObject* function, CallInfo callInfo, ...);

            Var EntryPlainDateTimeGetCalendarId(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeGetEra(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeGetEraYear(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeGetYear(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeGetMonth(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeGetMonthCode(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeGetDay(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeGetHour(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeGetMinute(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeGetSecond(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeGetMillisecond(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeGetMicrosecond(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeGetNanosecond(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeGetDayOfWeek(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeGetDayOfYear(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeGetWeekOfYear(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeGetYearOfWeek(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeGetDaysInWeek(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeGetDaysInMonth(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeGetDaysInYear(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeGetMonthsInYear(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeGetInLeapYear(RecyclableObject* function, CallInfo callInfo, ...);

            Var EntryPlainDateTimeWith(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeWithPlainTime(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeWithCalendar(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeAdd(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeSubtract(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeUntil(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeSince(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeRound(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeEquals(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeToString(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeToLocaleString(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeToJSON(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeValueOf(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeToZonedDateTime(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeToPlainDate(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainDateTimeToPlainTime(RecyclableObject* function, CallInfo callInfo, ...);

            FunctionInfo gNowPlainDateTimeISOInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryNowPlainDateTimeISO),
                FunctionInfo::ErrorOnNew);

            FunctionInfo gPlainDateTimeNewInstanceInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeNewInstance),
                FunctionInfo::SkipDefaultNewObject);
            FunctionInfo gPlainDateTimeFromInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeFrom),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeCompareInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeCompare),
                FunctionInfo::ErrorOnNew);

            FunctionInfo gPlainDateTimeGetCalendarIdInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeGetCalendarId),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeGetEraInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeGetEra),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeGetEraYearInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeGetEraYear),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeGetYearInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeGetYear),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeGetMonthInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeGetMonth),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeGetMonthCodeInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeGetMonthCode),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeGetDayInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeGetDay),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeGetHourInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeGetHour),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeGetMinuteInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeGetMinute),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeGetSecondInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeGetSecond),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeGetMillisecondInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeGetMillisecond),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeGetMicrosecondInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeGetMicrosecond),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeGetNanosecondInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeGetNanosecond),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeGetDayOfWeekInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeGetDayOfWeek),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeGetDayOfYearInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeGetDayOfYear),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeGetWeekOfYearInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeGetWeekOfYear),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeGetYearOfWeekInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeGetYearOfWeek),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeGetDaysInWeekInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeGetDaysInWeek),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeGetDaysInMonthInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeGetDaysInMonth),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeGetDaysInYearInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeGetDaysInYear),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeGetMonthsInYearInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeGetMonthsInYear),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeGetInLeapYearInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeGetInLeapYear),
                FunctionInfo::ErrorOnNew);

            FunctionInfo gPlainDateTimeWithInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeWith),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeWithPlainTimeInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeWithPlainTime),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeWithCalendarInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeWithCalendar),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeAddInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeAdd),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeSubtractInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeSubtract),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeUntilInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeUntil),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeSinceInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeSince),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeRoundInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeRound),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeEqualsInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeEquals),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeToStringInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeToString),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeToLocaleStringInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeToLocaleString),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeToJSONInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeToJSON),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeValueOfInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeValueOf),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeToZonedDateTimeInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeToZonedDateTime),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeToPlainDateInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeToPlainDate),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainDateTimeToPlainTimeInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainDateTimeToPlainTime),
                FunctionInfo::ErrorOnNew);

            inline double NormalizeZero(double d)
            {
                return (d == 0.0) ? 0.0 : d;
            }

            inline UInt128 AbsInt128(Int128 v)
            {
                return (v < 0)
                    ? (static_cast<UInt128>(-(v + 1)) + 1)
                    : static_cast<UInt128>(v);
            }

            inline int32 SafeDoubleToInt32InRange(
                double d,
                int32 minVal,
                int32 maxVal,
                ScriptContext* scriptContext,
                const char16* msg)
            {
                if (!NumberUtilities::IsFinite(d) ||
                    d < static_cast<double>(minVal) ||
                    d > static_cast<double>(maxVal))
                {
                    ThrowRangeErrorMessage(scriptContext, msg);
                }
                return static_cast<int32>(d);
            }

            inline int32 ClampDoubleToInt32(double val, int32 minVal, int32 maxVal)
            {
                if (val <= static_cast<double>(minVal))
                {
                    return minVal;
                }
                if (val >= static_cast<double>(maxVal))
                {
                    return maxVal;
                }
                return static_cast<int32>(val);
            }

            inline int32 ToPositiveIntegerClamped(Var val, ScriptContext* scriptContext, const char16* fieldName)
            {
                double d = ToIntegerWithTruncation(val, scriptContext, fieldName);
                if (d < 1.0)
                {
                    ThrowRangeErrorMessage(scriptContext, fieldName);
                }
                return (d > 1000000.0) ? 1000000 : static_cast<int32>(d);
            }

            PlainTimeRecord RegulateDateTimeTime(
                double hour,
                double minute,
                double second,
                double millisecond,
                double microsecond,
                double nanosecond,
                TemporalOverflow overflow,
                ScriptContext* scriptContext)
            {
                PlainTimeRecord rec;
                if (overflow == TemporalOverflow::Constrain)
                {
                    rec.hour = ClampDoubleToInt32(hour, 0, 23);
                    rec.minute = ClampDoubleToInt32(minute, 0, 59);
                    rec.second = ClampDoubleToInt32(second, 0, 59);
                    rec.millisecond = ClampDoubleToInt32(millisecond, 0, 999);
                    rec.microsecond = ClampDoubleToInt32(microsecond, 0, 999);
                    rec.nanosecond = ClampDoubleToInt32(nanosecond, 0, 999);
                    return rec;
                }

                if (hour < 0.0 || hour > 23.0 ||
                    minute < 0.0 || minute > 59.0 ||
                    second < 0.0 || second > 59.0 ||
                    millisecond < 0.0 || millisecond > 999.0 ||
                    microsecond < 0.0 || microsecond > 999.0 ||
                    nanosecond < 0.0 || nanosecond > 999.0)
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Temporal.PlainDateTime time field out of range"));
                }

                rec.hour = static_cast<int32>(hour);
                rec.minute = static_cast<int32>(minute);
                rec.second = static_cast<int32>(second);
                rec.millisecond = static_cast<int32>(millisecond);
                rec.microsecond = static_cast<int32>(microsecond);
                rec.nanosecond = static_cast<int32>(nanosecond);
                return rec;
            }

            struct TimeFieldBag
            {
                bool hasHour;
                double hour;
                bool hasMinute;
                double minute;
                bool hasSecond;
                double second;
                bool hasMillisecond;
                double millisecond;
                bool hasMicrosecond;
                double microsecond;
                bool hasNanosecond;
                double nanosecond;
            };

            // Reads calendar + time fields in exact ECMA-262 alphabetical order:
            // day, [era, eraYear], hour, microsecond, millisecond, minute,
            // month, monthCode, nanosecond, second, year.
            void PrepareDateTimeFields(
                TemporalCalendarId cal,
                RecyclableObject* bag,
                bool requireAny,
                CalendarFieldBag* outCalFields,
                TimeFieldBag* outTimeFields,
                ScriptContext* scriptContext)
            {
                memset(outCalFields, 0, sizeof(*outCalFields));
                memset(outTimeFields, 0, sizeof(*outTimeFields));
                bool includeEras = CalendarHasEras(cal);
                bool anyDefined = false;

                auto ReadOptTimeField = [&](const char16* name, size_t nameLen, bool* outHas, double* outVal)
                {
                    PropertyId pid = scriptContext->GetOrAddPropertyIdTracked(name, static_cast<charcount_t>(nameLen));
                    Var val = JavascriptOperators::GetProperty(bag, pid, scriptContext);
                    if (!JavascriptOperators::IsUndefined(val))
                    {
                        anyDefined = true;
                        *outHas = true;
                        *outVal = ToIntegerWithTruncation(val, scriptContext, name);
                    }
                };

                // 1. day
                {
                    PropertyId pid = scriptContext->GetOrAddPropertyIdTracked(_u("day"), 3);
                    Var val = JavascriptOperators::GetProperty(bag, pid, scriptContext);
                    if (!JavascriptOperators::IsUndefined(val))
                    {
                        anyDefined = true;
                        outCalFields->hasDay = true;
                        outCalFields->day = ToPositiveIntegerClamped(val, scriptContext, _u("day"));
                    }
                }

                // 2. era, eraYear (iff calendar has eras)
                if (includeEras)
                {
                    PropertyId eraPid = scriptContext->GetOrAddPropertyIdTracked(_u("era"), 3);
                    Var eraVal = JavascriptOperators::GetProperty(bag, eraPid, scriptContext);
                    if (!JavascriptOperators::IsUndefined(eraVal))
                    {
                        anyDefined = true;
                        outCalFields->hasEra = true;
                        JavascriptString* eraStr = JavascriptConversion::ToString(eraVal, scriptContext);
                        ScopedAsciiString ascii;
                        if (ascii.Init(eraStr) && ascii.Length() < sizeof(outCalFields->era))
                        {
                            outCalFields->eraAsciiValid = true;
                            js_memcpy_s(outCalFields->era, sizeof(outCalFields->era), ascii.Data(), ascii.Length() + 1);
                        }
                        else
                        {
                            if (ascii.IsOom())
                            {
                                JavascriptError::ThrowOutOfMemoryError(scriptContext);
                            }
                            outCalFields->eraAsciiValid = false;
                            outCalFields->era[0] = '\0';
                        }
                    }

                    PropertyId eyPid = scriptContext->GetOrAddPropertyIdTracked(_u("eraYear"), 7);
                    Var eyVal = JavascriptOperators::GetProperty(bag, eyPid, scriptContext);
                    if (!JavascriptOperators::IsUndefined(eyVal))
                    {
                        anyDefined = true;
                        outCalFields->hasEraYear = true;
                        outCalFields->eraYear = ToIntegerWithTruncation(eyVal, scriptContext, _u("eraYear"));
                    }
                }

                // 3-6. hour, microsecond, millisecond, minute
                ReadOptTimeField(_u("hour"), 4, &outTimeFields->hasHour, &outTimeFields->hour);
                ReadOptTimeField(_u("microsecond"), 11, &outTimeFields->hasMicrosecond, &outTimeFields->microsecond);
                ReadOptTimeField(_u("millisecond"), 11, &outTimeFields->hasMillisecond, &outTimeFields->millisecond);
                ReadOptTimeField(_u("minute"), 6, &outTimeFields->hasMinute, &outTimeFields->minute);

                // 7. month
                {
                    PropertyId monthPid = scriptContext->GetOrAddPropertyIdTracked(_u("month"), 5);
                    Var monthVal = JavascriptOperators::GetProperty(bag, monthPid, scriptContext);
                    if (!JavascriptOperators::IsUndefined(monthVal))
                    {
                        anyDefined = true;
                        outCalFields->hasMonth = true;
                        outCalFields->month = ToPositiveIntegerClamped(monthVal, scriptContext, _u("month"));
                    }
                }

                // 8. monthCode
                {
                    PropertyId mcPid = scriptContext->GetOrAddPropertyIdTracked(_u("monthCode"), 9);
                    Var mcVal = JavascriptOperators::GetProperty(bag, mcPid, scriptContext);
                    if (!JavascriptOperators::IsUndefined(mcVal))
                    {
                        anyDefined = true;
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
                        outCalFields->hasMonthCode = true;
                        outCalFields->monthCode = parsedMc;
                    }
                }

                // 9-10. nanosecond, second
                ReadOptTimeField(_u("nanosecond"), 10, &outTimeFields->hasNanosecond, &outTimeFields->nanosecond);
                ReadOptTimeField(_u("second"), 6, &outTimeFields->hasSecond, &outTimeFields->second);

                // 11. year
                {
                    PropertyId yearPid = scriptContext->GetOrAddPropertyIdTracked(_u("year"), 4);
                    Var yearVal = JavascriptOperators::GetProperty(bag, yearPid, scriptContext);
                    if (!JavascriptOperators::IsUndefined(yearVal))
                    {
                        anyDefined = true;
                        outCalFields->hasYear = true;
                        outCalFields->year = ToIntegerWithTruncation(yearVal, scriptContext, _u("year"));
                    }
                }

                if (requireAny && !anyDefined)
                {
                    ThrowTypeErrorMessage(
                        scriptContext,
                        _u("Temporal.PlainDateTime.prototype.with requires at least one recognized field"));
                }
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

            DynamicObject* AddOrSubtractPlainDateTime(
                Var thisArg,
                Var durArg,
                Var optionsVar,
                bool isSubtract,
                ScriptContext* scriptContext,
                const char16* methodName)
            {
                TemporalPlainDateTimeState* state = RequireState<TemporalPlainDateTimeState>(
                    thisArg, TemporalKind::PlainDateTime, scriptContext, methodName);
                PlainDateTimeRecord base = state->ToRecord();

                ParsedDurationRecord dur;
                ToTemporalDurationRecord(durArg, &dur, scriptContext);
                if (isSubtract)
                {
                    dur = NegateDurationRecord(dur);
                }

                RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);
                TemporalOverflow overflow = GetTemporalOverflowOption(options, scriptContext);

                // Note: dur.totalTimeNs already includes dur.days * kNsPerDay.
                Int128 baseTimeNs = PlainTimeToNanoseconds(base.time);
                Int128 totalNs = baseTimeNs + dur.totalTimeNs;
                Int128 totalDays128 = FloorDiv128(totalNs, kNsPerDay);
                Int128 remTimeNs = FloorMod128(totalNs, kNsPerDay);

                if (totalDays128 < -300000000 || totalDays128 > 300000000)
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Resulting Temporal.PlainDateTime is out of range"));
                }

                CalendarDateDuration dateDur;
                dateDur.years = static_cast<int64>(dur.years);
                dateDur.months = static_cast<int64>(dur.months);
                dateDur.weeks = static_cast<int64>(dur.weeks);
                dateDur.days = static_cast<int64>(totalDays128);

                IsoDateRecord addedDate = CalendarDateAdd(
                    base.calendarId,
                    base.date,
                    dateDur,
                    overflow,
                    scriptContext);
                PlainTimeRecord newTime = NanosecondsToPlainTime(remTimeNs);

                if (!IsIsoDateTimeWithinLimits(addedDate, newTime))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Resulting Temporal.PlainDateTime is out of range"));
                }

                PlainDateTimeRecord res;
                res.date = addedDate;
                res.time = newTime;
                res.calendarId = base.calendarId;
                return CreatePlainDateTime(res, scriptContext);
            }

            DynamicObject* DifferencePlainDateTime(
                Var thisArg,
                Var otherArg,
                Var optionsVar,
                bool isSince,
                ScriptContext* scriptContext,
                const char16* methodName)
            {
                TemporalPlainDateTimeState* state = RequireState<TemporalPlainDateTimeState>(
                    thisArg, TemporalKind::PlainDateTime, scriptContext, methodName);
                PlainDateTimeRecord dt1 = state->ToRecord();
                PlainDateTimeRecord dt2 = ToTemporalPlainDateTimeRecord(otherArg, nullptr, false, scriptContext);

                if (dt1.calendarId != dt2.calendarId)
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Cannot compute difference between PlainDateTimes with different calendars"));
                }

                RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);
                DifferenceSettings settings = GetDifferenceSettings(
                    isSince,
                    options,
                    TemporalUnitGroup::DateTime,
                    TemporalUnit::Nanosecond,
                    TemporalUnit::Day,
                    true,
                    scriptContext);

                if (CompareIsoDateTimes(dt1, dt2) == 0)
                {
                    ParsedDurationRecord zero;
                    memset(&zero, 0, sizeof(zero));
                    return CreateDuration(zero, scriptContext);
                }

                // ES2026 DifferenceISODateTime: adjust dt2.date by timeSign when date and time
                // have opposite non-zero signs, then call CalendarDateUntil(dt1.date, adjustedDate2).
                Int128 timeDiff = PlainTimeToNanoseconds(dt2.time) - PlainTimeToNanoseconds(dt1.time);
                int timeSign = (timeDiff > 0) ? 1 : ((timeDiff < 0) ? -1 : 0);
                int dateSign = CompareIsoDates(dt2.date, dt1.date);
                IsoDateRecord adjustedDate2 = dt2.date;
                if (timeSign != 0 && timeSign == -dateSign)
                {
                    int64 adjEpochDays = IsoDateToEpochDays(dt2.date.year, dt2.date.month, dt2.date.day) + timeSign;
                    int32 ay = 0, am = 0, ad = 0;
                    EpochDaysToIsoDate(adjEpochDays, &ay, &am, &ad);
                    adjustedDate2.year = ay;
                    adjustedDate2.month = static_cast<uint8>(am);
                    adjustedDate2.day = static_cast<uint8>(ad);
                    timeDiff -= static_cast<Int128>(timeSign) * kNsPerDay;
                }

                TemporalUnit dateLargest = LargerOfTwoTemporalUnits(TemporalUnit::Day, settings.largestUnit);
                CalendarDateDuration dateDiff = CalendarDateUntil(
                    dt1.calendarId,
                    dt1.date,
                    adjustedDate2,
                    dateLargest,
                    scriptContext);

                ParsedDurationRecord result;
                if (UnitRank(settings.smallestUnit) >= UnitRank(TemporalUnit::Hour))
                {
                    // Time smallestUnit: keep (years, months, weeks) in the date portion and fold
                    // ONLY days + timeDiff into the TimeDuration before rounding so halfEven ties
                    // match ES2026 RoundRelativeDuration identically (e.g. P1MT4H inc=8 -> P1M).
                    Int128 timeDurNs = static_cast<Int128>(dateDiff.days) * kNsPerDay + timeDiff;
                    UInt128 incNs = static_cast<UInt128>(settings.roundingIncrement) *
                        static_cast<UInt128>(UnitToNanoseconds(settings.smallestUnit));
                    Int128 roundedTimeNs = RoundNumberToIncrement(timeDurNs, incNs, settings.roundingMode);
                    if (AbsInt128(roundedTimeNs) >= kMaxTimeDurationLimitNs)
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("Resulting Temporal.Duration is out of range"));
                    }

                    if (UnitRank(settings.largestUnit) >= UnitRank(TemporalUnit::Hour))
                    {
                        if (!BalanceTimeDurationToRecord(roundedTimeNs, settings.largestUnit, &result))
                        {
                            ThrowRangeErrorMessage(scriptContext, _u("Resulting Temporal.Duration is out of range"));
                        }
                    }
                    else if (settings.largestUnit == TemporalUnit::Day)
                    {
                        int64 days = static_cast<int64>(roundedTimeNs / kNsPerDay);
                        Int128 remTime = roundedTimeNs % kNsPerDay;
                        result = MakeDurationFromDateAndTime(0, 0, 0, days, remTime, TemporalUnit::Day, scriptContext);
                    }
                    else
                    {
                        // largestUnit is Year, Month, or Week: re-balance if day carry crossed calendar boundary.
                        int64 extraDays = static_cast<int64>(roundedTimeNs / kNsPerDay);
                        Int128 remTime = roundedTimeNs % kNsPerDay;
                        if (extraDays == dateDiff.days)
                        {
                            result = MakeDurationFromDateAndTime(
                                dateDiff.years, dateDiff.months, dateDiff.weeks, dateDiff.days,
                                remTime, settings.largestUnit, scriptContext);
                        }
                        else
                        {
                            CalendarDateDuration shifted = { dateDiff.years, dateDiff.months, dateDiff.weeks, extraDays };
                            IsoDateRecord endIso;
                            if (!TryCalendarDateAdd(
                                    dt1.calendarId,
                                    dt1.date,
                                    shifted,
                                    TemporalOverflow::Constrain,
                                    false,
                                    &endIso,
                                    scriptContext))
                            {
                                ThrowRangeErrorMessage(scriptContext, _u("Resulting Temporal.Duration is out of range"));
                            }
                            CalendarDateDuration balanced = CalendarDateUntil(
                                dt1.calendarId,
                                dt1.date,
                                endIso,
                                settings.largestUnit,
                                scriptContext);
                            int bSign = (extraDays > 0) ? 1 : ((extraDays < 0) ? -1 : 0);
                            if (bSign == 0)
                            {
                                bSign = (balanced.years > 0 || balanced.months > 0 || balanced.weeks > 0 || balanced.days > 0) ? 1 :
                                    ((balanced.years < 0 || balanced.months < 0 || balanced.weeks < 0 || balanced.days < 0) ? -1 : 0);
                            }
                            BubblePlainDateDuration(
                                dt1.calendarId,
                                dt1.date,
                                bSign,
                                settings.largestUnit,
                                TemporalUnit::Day,
                                true,
                                balanced.years,
                                balanced.months,
                                balanced.weeks,
                                balanced.days,
                                scriptContext);
                            result = MakeDurationFromDateAndTime(
                                balanced.years, balanced.months, balanced.weeks, balanced.days,
                                remTime, settings.largestUnit, scriptContext);
                        }
                    }
                }
                else
                {
                    // Date smallestUnit (Year, Month, Week, Day): anchor at dt1.date with relaxed bounds.
                    ParsedDurationRecord unrounded = MakeDurationFromDateAndTime(
                        dateDiff.years,
                        dateDiff.months,
                        dateDiff.weeks,
                        dateDiff.days,
                        timeDiff,
                        settings.largestUnit,
                        scriptContext);
                    result = RoundRelativeDurationPlainDate(
                        unrounded,
                        dt1.date,
                        dt1.calendarId,
                        settings.largestUnit,
                        settings.smallestUnit,
                        settings.roundingIncrement,
                        settings.roundingMode,
                        true,
                        scriptContext);
                }

                if (isSince)
                {
                    result = NegateDurationRecord(result);
                }
                return CreateDuration(result, scriptContext);
            }

            // -----------------------------------------------------------------
            // Temporal.Now.plainDateTimeISO
            // -----------------------------------------------------------------
            Var EntryNowPlainDateTimeISO(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.Now.plainDateTimeISO"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undef = scriptContext->GetLibrary()->GetUndefined();
                Var tzArg = args.Info.Count > 1 ? args[1] : undef;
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

                PlainDateTimeRecord rec;
                rec.date.year = y;
                rec.date.month = static_cast<uint8>(m);
                rec.date.day = static_cast<uint8>(d);
                rec.time.hour = hh;
                rec.time.minute = mm;
                rec.time.second = ss;
                rec.time.millisecond = ms;
                rec.time.microsecond = us;
                rec.time.nanosecond = ns;
                rec.calendarId = TemporalCalendarId::Iso8601;
                return CreatePlainDateTime(rec, scriptContext);
            }

            // -----------------------------------------------------------------
            // Temporal.PlainDateTime Constructor & Statics
            // -----------------------------------------------------------------
            Var EntryPlainDateTimeNewInstance(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDateTime"));

                if (!(callInfo.Flags & CallFlags_New))
                {
                    JavascriptError::ThrowTypeError(
                        scriptContext,
                        JSERR_ClassConstructorCannotBeCalledWithoutNew,
                        _u("Temporal.PlainDateTime"));
                }
                Var newTarget = args.HasNewTarget() ? args.GetNewTarget() : function;
                if (newTarget == nullptr || JavascriptOperators::IsUndefined(newTarget))
                {
                    JavascriptError::ThrowTypeError(
                        scriptContext,
                        JSERR_ClassConstructorCannotBeCalledWithoutNew,
                        _u("Temporal.PlainDateTime"));
                }

                Var undef = scriptContext->GetLibrary()->GetUndefined();
                double yd = ToIntegerWithTruncation(args.Info.Count > 1 ? args[1] : undef, scriptContext, _u("isoYear"));
                double md = ToIntegerWithTruncation(args.Info.Count > 2 ? args[2] : undef, scriptContext, _u("isoMonth"));
                double dd = ToIntegerWithTruncation(args.Info.Count > 3 ? args[3] : undef, scriptContext, _u("isoDay"));

                auto ReadOptTimeArg = [&](uint32 idx, const char16* name) -> double
                {
                    if (args.Info.Count <= idx || JavascriptOperators::IsUndefined(args[idx]))
                    {
                        return 0.0;
                    }
                    return ToIntegerWithTruncation(args[idx], scriptContext, name);
                };

                double hd = ReadOptTimeArg(4, _u("hour"));
                double mind = ReadOptTimeArg(5, _u("minute"));
                double sd = ReadOptTimeArg(6, _u("second"));
                double msd = ReadOptTimeArg(7, _u("millisecond"));
                double usd = ReadOptTimeArg(8, _u("microsecond"));
                double nsd = ReadOptTimeArg(9, _u("nanosecond"));

                Var calArg = args.Info.Count > 10 ? args[10] : undef;
                TemporalCalendarId cal = JavascriptOperators::IsUndefined(calArg)
                    ? TemporalCalendarId::Iso8601
                    : CanonicalizeCalendarVar(calArg, scriptContext);

                int32 y = SafeDoubleToInt32InRange(yd, -271821, 275760, scriptContext, _u("Invalid ISO year"));
                int32 m = SafeDoubleToInt32InRange(md, 1, 12, scriptContext, _u("Invalid ISO month"));
                int32 d = SafeDoubleToInt32InRange(dd, 1, 31, scriptContext, _u("Invalid ISO day"));
                if (!IsValidIsoDate(y, m, d))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Invalid ISO date"));
                }

                int32 hh = SafeDoubleToInt32InRange(hd, 0, 23, scriptContext, _u("Invalid hour"));
                int32 mm = SafeDoubleToInt32InRange(mind, 0, 59, scriptContext, _u("Invalid minute"));
                int32 ss = SafeDoubleToInt32InRange(sd, 0, 59, scriptContext, _u("Invalid second"));
                int32 ms = SafeDoubleToInt32InRange(msd, 0, 999, scriptContext, _u("Invalid millisecond"));
                int32 us = SafeDoubleToInt32InRange(usd, 0, 999, scriptContext, _u("Invalid microsecond"));
                int32 ns = SafeDoubleToInt32InRange(nsd, 0, 999, scriptContext, _u("Invalid nanosecond"));

                if (!IsIsoDateTimeWithinLimits(y, m, d, hh, mm, ss, ms, us, ns))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Temporal.PlainDateTime is outside representable range"));
                }

                PlainDateTimeRecord rec;
                rec.date.year = y;
                rec.date.month = static_cast<uint8>(m);
                rec.date.day = static_cast<uint8>(d);
                rec.time.hour = hh;
                rec.time.minute = mm;
                rec.time.second = ss;
                rec.time.millisecond = ms;
                rec.time.microsecond = us;
                rec.time.nanosecond = ns;
                rec.calendarId = cal;
                return CreatePlainDateTimeWithNewTarget(rec, newTarget, scriptContext);
            }

            Var EntryPlainDateTimeFrom(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDateTime.from"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undef = scriptContext->GetLibrary()->GetUndefined();
                Var item = args.Info.Count > 1 ? args[1] : undef;
                Var optionsVar = args.Info.Count > 2 ? args[2] : undef;
                PlainDateTimeRecord rec = ToTemporalPlainDateTimeRecord(item, optionsVar, true, scriptContext);
                return CreatePlainDateTime(rec, scriptContext);
            }

            Var EntryPlainDateTimeCompare(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDateTime.compare"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undef = scriptContext->GetLibrary()->GetUndefined();
                PlainDateTimeRecord a = ToTemporalPlainDateTimeRecord(
                    args.Info.Count > 1 ? args[1] : undef, nullptr, false, scriptContext);
                PlainDateTimeRecord b = ToTemporalPlainDateTimeRecord(
                    args.Info.Count > 2 ? args[2] : undef, nullptr, false, scriptContext);
                return TaggedInt::ToVarUnchecked(CompareIsoDateTimes(a, b));
            }

            // -----------------------------------------------------------------
            // Temporal.PlainDateTime Prototype Getters (22)
            // -----------------------------------------------------------------
            CalendarDateRecord GetPlainDateTimeCalendarDate(
                Var thisArg,
                ScriptContext* scriptContext,
                const char16* methodName)
            {
                TemporalPlainDateTimeState* state = RequireState<TemporalPlainDateTimeState>(
                    thisArg, TemporalKind::PlainDateTime, scriptContext, methodName);
                IsoDateRecord iso = state->ToIsoDate();
                TemporalCalendarId cal = state->GetCalendarId();
                CalendarDateRecord cd;
                CalendarIsoToDate(cal, iso, &cd, scriptContext);
                return cd;
            }

            Var EntryPlainDateTimeGetCalendarId(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDateTime.prototype.calendarId"));
                Assert(!(callInfo.Flags & CallFlags_New));

                TemporalPlainDateTimeState* state = RequireState<TemporalPlainDateTimeState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainDateTime,
                    scriptContext,
                    _u("get Temporal.PlainDateTime.prototype.calendarId"));
                return CreateAsciiString(CalendarIdToAscii(state->GetCalendarId()), scriptContext);
            }

            Var EntryPlainDateTimeGetEra(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDateTime.prototype.era"));
                Assert(!(callInfo.Flags & CallFlags_New));

                CalendarDateRecord cd = GetPlainDateTimeCalendarDate(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    scriptContext,
                    _u("get Temporal.PlainDateTime.prototype.era"));
                if (!cd.hasEra || cd.era == nullptr)
                {
                    return scriptContext->GetLibrary()->GetUndefined();
                }
                return CreateAsciiString(cd.era, scriptContext);
            }

            Var EntryPlainDateTimeGetEraYear(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDateTime.prototype.eraYear"));
                Assert(!(callInfo.Flags & CallFlags_New));

                CalendarDateRecord cd = GetPlainDateTimeCalendarDate(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    scriptContext,
                    _u("get Temporal.PlainDateTime.prototype.eraYear"));
                if (!cd.hasEra)
                {
                    return scriptContext->GetLibrary()->GetUndefined();
                }
                return JavascriptNumber::ToVar(cd.eraYear, scriptContext);
            }

            Var EntryPlainDateTimeGetYear(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDateTime.prototype.year"));
                Assert(!(callInfo.Flags & CallFlags_New));

                TemporalPlainDateTimeState* state = RequireState<TemporalPlainDateTimeState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainDateTime,
                    scriptContext,
                    _u("get Temporal.PlainDateTime.prototype.year"));
                if (state->GetCalendarId() == TemporalCalendarId::Iso8601)
                {
                    return JavascriptNumber::ToVar(state->ToIsoDate().year, scriptContext);
                }
                CalendarDateRecord cd;
                CalendarIsoToDate(state->GetCalendarId(), state->ToIsoDate(), &cd, scriptContext);
                return JavascriptNumber::ToVar(cd.year, scriptContext);
            }

            Var EntryPlainDateTimeGetMonth(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDateTime.prototype.month"));
                Assert(!(callInfo.Flags & CallFlags_New));

                TemporalPlainDateTimeState* state = RequireState<TemporalPlainDateTimeState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainDateTime,
                    scriptContext,
                    _u("get Temporal.PlainDateTime.prototype.month"));
                if (state->GetCalendarId() == TemporalCalendarId::Iso8601)
                {
                    return TaggedInt::ToVarUnchecked(state->ToIsoDate().month);
                }
                CalendarDateRecord cd;
                CalendarIsoToDate(state->GetCalendarId(), state->ToIsoDate(), &cd, scriptContext);
                return TaggedInt::ToVarUnchecked(cd.month);
            }

            Var EntryPlainDateTimeGetMonthCode(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDateTime.prototype.monthCode"));
                Assert(!(callInfo.Flags & CallFlags_New));

                CalendarDateRecord cd = GetPlainDateTimeCalendarDate(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    scriptContext,
                    _u("get Temporal.PlainDateTime.prototype.monthCode"));
                return CreateAsciiString(cd.monthCode, scriptContext);
            }

            Var EntryPlainDateTimeGetDay(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDateTime.prototype.day"));
                Assert(!(callInfo.Flags & CallFlags_New));

                TemporalPlainDateTimeState* state = RequireState<TemporalPlainDateTimeState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainDateTime,
                    scriptContext,
                    _u("get Temporal.PlainDateTime.prototype.day"));
                if (state->GetCalendarId() == TemporalCalendarId::Iso8601)
                {
                    return TaggedInt::ToVarUnchecked(state->ToIsoDate().day);
                }
                CalendarDateRecord cd;
                CalendarIsoToDate(state->GetCalendarId(), state->ToIsoDate(), &cd, scriptContext);
                return TaggedInt::ToVarUnchecked(cd.day);
            }

            Var EntryPlainDateTimeGetHour(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDateTime.prototype.hour"));
                Assert(!(callInfo.Flags & CallFlags_New));

                TemporalPlainDateTimeState* state = RequireState<TemporalPlainDateTimeState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainDateTime,
                    scriptContext,
                    _u("get Temporal.PlainDateTime.prototype.hour"));
                return TaggedInt::ToVarUnchecked(state->ToPlainTime().hour);
            }

            Var EntryPlainDateTimeGetMinute(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDateTime.prototype.minute"));
                Assert(!(callInfo.Flags & CallFlags_New));

                TemporalPlainDateTimeState* state = RequireState<TemporalPlainDateTimeState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainDateTime,
                    scriptContext,
                    _u("get Temporal.PlainDateTime.prototype.minute"));
                return TaggedInt::ToVarUnchecked(state->ToPlainTime().minute);
            }

            Var EntryPlainDateTimeGetSecond(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDateTime.prototype.second"));
                Assert(!(callInfo.Flags & CallFlags_New));

                TemporalPlainDateTimeState* state = RequireState<TemporalPlainDateTimeState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainDateTime,
                    scriptContext,
                    _u("get Temporal.PlainDateTime.prototype.second"));
                return TaggedInt::ToVarUnchecked(state->ToPlainTime().second);
            }

            Var EntryPlainDateTimeGetMillisecond(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDateTime.prototype.millisecond"));
                Assert(!(callInfo.Flags & CallFlags_New));

                TemporalPlainDateTimeState* state = RequireState<TemporalPlainDateTimeState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainDateTime,
                    scriptContext,
                    _u("get Temporal.PlainDateTime.prototype.millisecond"));
                return TaggedInt::ToVarUnchecked(state->ToPlainTime().millisecond);
            }

            Var EntryPlainDateTimeGetMicrosecond(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDateTime.prototype.microsecond"));
                Assert(!(callInfo.Flags & CallFlags_New));

                TemporalPlainDateTimeState* state = RequireState<TemporalPlainDateTimeState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainDateTime,
                    scriptContext,
                    _u("get Temporal.PlainDateTime.prototype.microsecond"));
                return TaggedInt::ToVarUnchecked(state->ToPlainTime().microsecond);
            }

            Var EntryPlainDateTimeGetNanosecond(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDateTime.prototype.nanosecond"));
                Assert(!(callInfo.Flags & CallFlags_New));

                TemporalPlainDateTimeState* state = RequireState<TemporalPlainDateTimeState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainDateTime,
                    scriptContext,
                    _u("get Temporal.PlainDateTime.prototype.nanosecond"));
                return TaggedInt::ToVarUnchecked(state->ToPlainTime().nanosecond);
            }

            Var EntryPlainDateTimeGetDayOfWeek(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDateTime.prototype.dayOfWeek"));
                Assert(!(callInfo.Flags & CallFlags_New));

                CalendarDateRecord cd = GetPlainDateTimeCalendarDate(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    scriptContext,
                    _u("get Temporal.PlainDateTime.prototype.dayOfWeek"));
                return TaggedInt::ToVarUnchecked(cd.dayOfWeek);
            }

            Var EntryPlainDateTimeGetDayOfYear(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDateTime.prototype.dayOfYear"));
                Assert(!(callInfo.Flags & CallFlags_New));

                CalendarDateRecord cd = GetPlainDateTimeCalendarDate(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    scriptContext,
                    _u("get Temporal.PlainDateTime.prototype.dayOfYear"));
                return TaggedInt::ToVarUnchecked(cd.dayOfYear);
            }

            Var EntryPlainDateTimeGetWeekOfYear(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDateTime.prototype.weekOfYear"));
                Assert(!(callInfo.Flags & CallFlags_New));

                CalendarDateRecord cd = GetPlainDateTimeCalendarDate(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    scriptContext,
                    _u("get Temporal.PlainDateTime.prototype.weekOfYear"));
                if (!cd.hasWeek)
                {
                    return scriptContext->GetLibrary()->GetUndefined();
                }
                return TaggedInt::ToVarUnchecked(cd.weekOfYear);
            }

            Var EntryPlainDateTimeGetYearOfWeek(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDateTime.prototype.yearOfWeek"));
                Assert(!(callInfo.Flags & CallFlags_New));

                CalendarDateRecord cd = GetPlainDateTimeCalendarDate(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    scriptContext,
                    _u("get Temporal.PlainDateTime.prototype.yearOfWeek"));
                if (!cd.hasWeek)
                {
                    return scriptContext->GetLibrary()->GetUndefined();
                }
                return JavascriptNumber::ToVar(cd.yearOfWeek, scriptContext);
            }

            Var EntryPlainDateTimeGetDaysInWeek(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDateTime.prototype.daysInWeek"));
                Assert(!(callInfo.Flags & CallFlags_New));

                RequireState<TemporalPlainDateTimeState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainDateTime,
                    scriptContext,
                    _u("get Temporal.PlainDateTime.prototype.daysInWeek"));
                return TaggedInt::ToVarUnchecked(7);
            }

            Var EntryPlainDateTimeGetDaysInMonth(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDateTime.prototype.daysInMonth"));
                Assert(!(callInfo.Flags & CallFlags_New));

                CalendarDateRecord cd = GetPlainDateTimeCalendarDate(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    scriptContext,
                    _u("get Temporal.PlainDateTime.prototype.daysInMonth"));
                return TaggedInt::ToVarUnchecked(cd.daysInMonth);
            }

            Var EntryPlainDateTimeGetDaysInYear(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDateTime.prototype.daysInYear"));
                Assert(!(callInfo.Flags & CallFlags_New));

                CalendarDateRecord cd = GetPlainDateTimeCalendarDate(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    scriptContext,
                    _u("get Temporal.PlainDateTime.prototype.daysInYear"));
                return TaggedInt::ToVarUnchecked(cd.daysInYear);
            }

            Var EntryPlainDateTimeGetMonthsInYear(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDateTime.prototype.monthsInYear"));
                Assert(!(callInfo.Flags & CallFlags_New));

                CalendarDateRecord cd = GetPlainDateTimeCalendarDate(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    scriptContext,
                    _u("get Temporal.PlainDateTime.prototype.monthsInYear"));
                return TaggedInt::ToVarUnchecked(cd.monthsInYear);
            }

            Var EntryPlainDateTimeGetInLeapYear(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainDateTime.prototype.inLeapYear"));
                Assert(!(callInfo.Flags & CallFlags_New));

                CalendarDateRecord cd = GetPlainDateTimeCalendarDate(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    scriptContext,
                    _u("get Temporal.PlainDateTime.prototype.inLeapYear"));
                return scriptContext->GetLibrary()->GetTrueOrFalse(cd.inLeapYear);
            }

            // -----------------------------------------------------------------
            // Temporal.PlainDateTime Prototype Methods
            // -----------------------------------------------------------------
            Var EntryPlainDateTimeWith(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDateTime.prototype.with"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undef = scriptContext->GetLibrary()->GetUndefined();
                TemporalPlainDateTimeState* state = RequireState<TemporalPlainDateTimeState>(
                    args.Info.Count > 0 ? args[0] : undef,
                    TemporalKind::PlainDateTime,
                    scriptContext,
                    _u("Temporal.PlainDateTime.prototype.with"));
                PlainDateTimeRecord base = state->ToRecord();

                Var bagArg = args.Info.Count > 1 ? args[1] : undef;
                RejectTemporalLikeObject(bagArg, scriptContext);
                RecyclableObject* bag = VarTo<RecyclableObject>(bagArg);

                CalendarFieldBag partialCal;
                TimeFieldBag partialTime;
                PrepareDateTimeFields(base.calendarId, bag, true, &partialCal, &partialTime, scriptContext);

                RecyclableObject* options = GetOptionsObject(args.Info.Count > 2 ? args[2] : undef, scriptContext);
                TemporalOverflow overflow = GetTemporalOverflowOption(options, scriptContext);

                CalendarFieldBag baseFields = IsoDateToBaseCalendarFields(
                    base.calendarId, base.date, CalendarResolveType::Date, scriptContext);
                CalendarFieldBag mergedCal = CalendarMergeFields(base.calendarId, baseFields, partialCal);
                IsoDateRecord newDate = CalendarDateFromFields(base.calendarId, mergedCal, overflow, scriptContext);

                PlainTimeRecord newTime = RegulateDateTimeTime(
                    partialTime.hasHour ? partialTime.hour : static_cast<double>(base.time.hour),
                    partialTime.hasMinute ? partialTime.minute : static_cast<double>(base.time.minute),
                    partialTime.hasSecond ? partialTime.second : static_cast<double>(base.time.second),
                    partialTime.hasMillisecond ? partialTime.millisecond : static_cast<double>(base.time.millisecond),
                    partialTime.hasMicrosecond ? partialTime.microsecond : static_cast<double>(base.time.microsecond),
                    partialTime.hasNanosecond ? partialTime.nanosecond : static_cast<double>(base.time.nanosecond),
                    overflow,
                    scriptContext);

                if (!IsIsoDateTimeWithinLimits(newDate, newTime))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Resulting Temporal.PlainDateTime is out of range"));
                }

                PlainDateTimeRecord res;
                res.date = newDate;
                res.time = newTime;
                res.calendarId = base.calendarId;
                return CreatePlainDateTime(res, scriptContext);
            }

            Var EntryPlainDateTimeWithPlainTime(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDateTime.prototype.withPlainTime"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undef = scriptContext->GetLibrary()->GetUndefined();
                TemporalPlainDateTimeState* state = RequireState<TemporalPlainDateTimeState>(
                    args.Info.Count > 0 ? args[0] : undef,
                    TemporalKind::PlainDateTime,
                    scriptContext,
                    _u("Temporal.PlainDateTime.prototype.withPlainTime"));
                PlainDateTimeRecord base = state->ToRecord();

                PlainTimeRecord newTime = { 0, 0, 0, 0, 0, 0 };
                Var ptArg = args.Info.Count > 1 ? args[1] : undef;
                if (!JavascriptOperators::IsUndefined(ptArg))
                {
                    newTime = ToTemporalPlainTimeRecord(ptArg, nullptr, false, scriptContext);
                }

                if (!IsIsoDateTimeWithinLimits(base.date, newTime))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Resulting Temporal.PlainDateTime is out of range"));
                }

                PlainDateTimeRecord res;
                res.date = base.date;
                res.time = newTime;
                res.calendarId = base.calendarId;
                return CreatePlainDateTime(res, scriptContext);
            }

            Var EntryPlainDateTimeWithCalendar(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDateTime.prototype.withCalendar"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undef = scriptContext->GetLibrary()->GetUndefined();
                TemporalPlainDateTimeState* state = RequireState<TemporalPlainDateTimeState>(
                    args.Info.Count > 0 ? args[0] : undef,
                    TemporalKind::PlainDateTime,
                    scriptContext,
                    _u("Temporal.PlainDateTime.prototype.withCalendar"));
                PlainDateTimeRecord base = state->ToRecord();

                TemporalCalendarId newCal = ToTemporalCalendarIdentifier(
                    args.Info.Count > 1 ? args[1] : undef, scriptContext);
                base.calendarId = newCal;
                return CreatePlainDateTime(base, scriptContext);
            }

            Var EntryPlainDateTimeAdd(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDateTime.prototype.add"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undef = scriptContext->GetLibrary()->GetUndefined();
                return AddOrSubtractPlainDateTime(
                    args.Info.Count > 0 ? args[0] : undef,
                    args.Info.Count > 1 ? args[1] : undef,
                    args.Info.Count > 2 ? args[2] : undef,
                    false,
                    scriptContext,
                    _u("Temporal.PlainDateTime.prototype.add"));
            }

            Var EntryPlainDateTimeSubtract(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDateTime.prototype.subtract"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undef = scriptContext->GetLibrary()->GetUndefined();
                return AddOrSubtractPlainDateTime(
                    args.Info.Count > 0 ? args[0] : undef,
                    args.Info.Count > 1 ? args[1] : undef,
                    args.Info.Count > 2 ? args[2] : undef,
                    true,
                    scriptContext,
                    _u("Temporal.PlainDateTime.prototype.subtract"));
            }

            Var EntryPlainDateTimeUntil(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDateTime.prototype.until"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undef = scriptContext->GetLibrary()->GetUndefined();
                return DifferencePlainDateTime(
                    args.Info.Count > 0 ? args[0] : undef,
                    args.Info.Count > 1 ? args[1] : undef,
                    args.Info.Count > 2 ? args[2] : undef,
                    false,
                    scriptContext,
                    _u("Temporal.PlainDateTime.prototype.until"));
            }

            Var EntryPlainDateTimeSince(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDateTime.prototype.since"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undef = scriptContext->GetLibrary()->GetUndefined();
                return DifferencePlainDateTime(
                    args.Info.Count > 0 ? args[0] : undef,
                    args.Info.Count > 1 ? args[1] : undef,
                    args.Info.Count > 2 ? args[2] : undef,
                    true,
                    scriptContext,
                    _u("Temporal.PlainDateTime.prototype.since"));
            }

            Var EntryPlainDateTimeRound(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDateTime.prototype.round"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undef = scriptContext->GetLibrary()->GetUndefined();
                TemporalPlainDateTimeState* state = RequireState<TemporalPlainDateTimeState>(
                    args.Info.Count > 0 ? args[0] : undef,
                    TemporalKind::PlainDateTime,
                    scriptContext,
                    _u("Temporal.PlainDateTime.prototype.round"));
                PlainDateTimeRecord base = state->ToRecord();

                Var roundTo = args.Info.Count > 1 ? args[1] : undef;
                if (JavascriptOperators::IsUndefined(roundTo))
                {
                    ThrowTypeErrorMessage(scriptContext, _u("Temporal.PlainDateTime.prototype.round requires roundTo argument"));
                }

                int64 roundingIncrement = 1;
                TemporalRoundingMode roundingMode = TemporalRoundingMode::HalfExpand;
                TemporalUnit smallestUnit = TemporalUnit::Unset;

                if (VarIs<JavascriptString>(roundTo))
                {
                    smallestUnit = ParseTemporalUnitString(
                        VarTo<JavascriptString>(roundTo),
                        TemporalUnitGroup::Time,
                        false,
                        true);
                    if (smallestUnit == TemporalUnit::Unset)
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("smallestUnit"));
                    }
                }
                else if (JavascriptOperators::IsObject(roundTo))
                {
                    RecyclableObject* options = VarTo<RecyclableObject>(roundTo);
                    // Exact ECMA-262 alphabetical read order: roundingIncrement, roundingMode, smallestUnit.
                    roundingIncrement = GetRoundingIncrementOption(options, scriptContext);
                    roundingMode = GetRoundingModeOption(options, TemporalRoundingMode::HalfExpand, scriptContext);
                    smallestUnit = GetTemporalUnitValuedOption(
                        options,
                        _u("smallestUnit"),
                        TemporalUnitGroup::Time,
                        false,
                        true,
                        true,
                        TemporalUnit::Unset,
                        scriptContext);
                }
                else
                {
                    ThrowTypeErrorMessage(scriptContext, _u("roundTo must be a string or object"));
                }

                int64 maximum = 1;
                bool inclusive = false;
                switch (smallestUnit)
                {
                case TemporalUnit::Day:
                    maximum = 1;
                    inclusive = true;
                    break;
                case TemporalUnit::Hour:
                    maximum = 24;
                    break;
                case TemporalUnit::Minute:
                case TemporalUnit::Second:
                    maximum = 60;
                    break;
                case TemporalUnit::Millisecond:
                case TemporalUnit::Microsecond:
                case TemporalUnit::Nanosecond:
                    maximum = 1000;
                    break;
                default:
                    ThrowRangeErrorMessage(scriptContext, _u("smallestUnit"));
                }
                ValidateTemporalRoundingIncrement(roundingIncrement, maximum, inclusive, scriptContext);

                if (smallestUnit == TemporalUnit::Nanosecond && roundingIncrement == 1)
                {
                    return CreatePlainDateTime(base, scriptContext);
                }

                PlainDateTimeRecord rounded = RoundIsoDateTime(
                    base, roundingIncrement, smallestUnit, roundingMode, scriptContext);
                return CreatePlainDateTime(rounded, scriptContext);
            }

            Var EntryPlainDateTimeEquals(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDateTime.prototype.equals"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undef = scriptContext->GetLibrary()->GetUndefined();
                TemporalPlainDateTimeState* state = RequireState<TemporalPlainDateTimeState>(
                    args.Info.Count > 0 ? args[0] : undef,
                    TemporalKind::PlainDateTime,
                    scriptContext,
                    _u("Temporal.PlainDateTime.prototype.equals"));
                PlainDateTimeRecord a = state->ToRecord();
                PlainDateTimeRecord b = ToTemporalPlainDateTimeRecord(
                    args.Info.Count > 1 ? args[1] : undef, nullptr, false, scriptContext);

                bool eq = (CompareIsoDateTimes(a, b) == 0) && (a.calendarId == b.calendarId);
                return scriptContext->GetLibrary()->GetTrueOrFalse(eq);
            }

            Var EntryPlainDateTimeToString(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDateTime.prototype.toString"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undef = scriptContext->GetLibrary()->GetUndefined();
                TemporalPlainDateTimeState* state = RequireState<TemporalPlainDateTimeState>(
                    args.Info.Count > 0 ? args[0] : undef,
                    TemporalKind::PlainDateTime,
                    scriptContext,
                    _u("Temporal.PlainDateTime.prototype.toString"));
                PlainDateTimeRecord base = state->ToRecord();

                RecyclableObject* options = GetOptionsObject(args.Info.Count > 1 ? args[1] : undef, scriptContext);

                // Exact ECMA-262 alphabetical option read order:
                // calendarName, fractionalSecondDigits, roundingMode, smallestUnit.
                CalendarDisplayMode calMode = GetTemporalCalendarNameOption(options, scriptContext);
                int32 digits = GetTemporalFractionalSecondDigitOption(options, scriptContext);
                TemporalRoundingMode roundingMode = GetRoundingModeOption(options, TemporalRoundingMode::Trunc, scriptContext);
                TemporalUnit smallestUnit = GetTemporalUnitValuedOption(
                    options,
                    _u("smallestUnit"),
                    TemporalUnitGroup::DateTime,
                    false,
                    true,
                    false,
                    TemporalUnit::Unset,
                    scriptContext);

                if (smallestUnit != TemporalUnit::Unset &&
                    smallestUnit != TemporalUnit::Minute &&
                    smallestUnit != TemporalUnit::Second &&
                    smallestUnit != TemporalUnit::Millisecond &&
                    smallestUnit != TemporalUnit::Microsecond &&
                    smallestUnit != TemporalUnit::Nanosecond)
                {
                    ThrowRangeErrorMessage(scriptContext, _u("smallestUnit"));
                }

                SecondsStringPrecisionRecord prec = ToSecondsStringPrecisionRecord(smallestUnit, digits);
                PlainDateTimeRecord rounded = RoundIsoDateTime(
                    base, prec.increment, prec.unit, roundingMode, scriptContext);
                return FormatPlainDateTimeISOString(rounded, prec.precision, calMode, scriptContext);
            }

            Var EntryPlainDateTimeToLocaleString(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDateTime.prototype.toLocaleString"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                TemporalPlainDateTimeState* state = RequireState<TemporalPlainDateTimeState>(
                    args.Info.Count > 0 ? args[0] : undefinedVar,
                    TemporalKind::PlainDateTime,
                    scriptContext,
                    _u("Temporal.PlainDateTime.prototype.toLocaleString"));
                PlainDateTimeRecord rec = state->ToRecord();

#ifdef INTL_ICU
                if (scriptContext->IsIntlEnabled())
                {
                    Var locales = args.Info.Count > 1 ? args[1] : undefinedVar;
                    Var options = args.Info.Count > 2 ? args[2] : undefinedVar;
                    IntlDateTimeFormat::TemporalFormatInput input = {};
                    input.kind = IntlDateTimeFormat::TemporalFormatKind::PlainDateTime;
                    double dayMs = static_cast<double>(IsoDateToEpochDays(rec.date.year, rec.date.month, rec.date.day)) * 86400000.0;
                    double timeMs = static_cast<double>(
                        (static_cast<int64>(rec.time.hour) * 3600LL +
                         static_cast<int64>(rec.time.minute) * 60LL +
                         static_cast<int64>(rec.time.second)) * 1000LL +
                        static_cast<int64>(rec.time.millisecond));
                    input.epochMs = dayMs + timeMs;
                    input.calendarId = CalendarIdToAscii(rec.calendarId);
                    return IntlDateTimeFormat::FormatTemporalToLocaleString(
                        input, locales, options, scriptContext);
                }
#endif
                return FormatPlainDateTimeISOString(rec, kPrecisionAuto, CalendarDisplayMode::Auto, scriptContext);
            }

            Var EntryPlainDateTimeToJSON(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDateTime.prototype.toJSON"));
                Assert(!(callInfo.Flags & CallFlags_New));

                TemporalPlainDateTimeState* state = RequireState<TemporalPlainDateTimeState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainDateTime,
                    scriptContext,
                    _u("Temporal.PlainDateTime.prototype.toJSON"));
                PlainDateTimeRecord rec = state->ToRecord();
                return FormatPlainDateTimeISOString(rec, kPrecisionAuto, CalendarDisplayMode::Auto, scriptContext);
            }

            Var EntryPlainDateTimeValueOf(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDateTime.prototype.valueOf"));
                Assert(!(callInfo.Flags & CallFlags_New));

                ThrowTypeErrorMessage(scriptContext, _u("Cannot convert Temporal.PlainDateTime to primitive value"));
            }

            Var EntryPlainDateTimeToZonedDateTime(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDateTime.prototype.toZonedDateTime"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                TemporalPlainDateTimeState* state = RequireState<TemporalPlainDateTimeState>(
                    args.Info.Count > 0 ? args[0] : undefinedVar,
                    TemporalKind::PlainDateTime,
                    scriptContext,
                    _u("Temporal.PlainDateTime.prototype.toZonedDateTime"));
                PlainDateTimeRecord dt = state->ToRecord();

                Var tzArg = args.Info.Count > 1 ? args[1] : undefinedVar;
                Var optsArg = args.Info.Count > 2 ? args[2] : undefinedVar;
                char tzId[128];
                ToTemporalTimeZoneIdentifier(tzArg, tzId, sizeof(tzId), scriptContext);

                RecyclableObject* options = GetOptionsObject(optsArg, scriptContext);
                TemporalDisambiguation disambig = GetTemporalDisambiguationOption(options, scriptContext);

                Int128 epochNs = GetEpochNanosecondsFor(tzId, dt.date, dt.time, disambig, scriptContext);
                return CreateZonedDateTime(epochNs, tzId, dt.calendarId, scriptContext);
            }

            Var EntryPlainDateTimeToPlainDate(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDateTime.prototype.toPlainDate"));
                Assert(!(callInfo.Flags & CallFlags_New));

                TemporalPlainDateTimeState* state = RequireState<TemporalPlainDateTimeState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainDateTime,
                    scriptContext,
                    _u("Temporal.PlainDateTime.prototype.toPlainDate"));
                return CreatePlainDate(state->ToIsoDate(), state->GetCalendarId(), scriptContext);
            }

            Var EntryPlainDateTimeToPlainTime(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainDateTime.prototype.toPlainTime"));
                Assert(!(callInfo.Flags & CallFlags_New));

                TemporalPlainDateTimeState* state = RequireState<TemporalPlainDateTimeState>(
                    args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined(),
                    TemporalKind::PlainDateTime,
                    scriptContext,
                    _u("Temporal.PlainDateTime.prototype.toPlainTime"));
                return CreatePlainTime(state->ToPlainTime(), scriptContext);
            }
        } // namespace

        void InitializeNowPlainDateTime(JavascriptLibrary* library, DynamicObject* nowObject)
        {
            Assert(library != nullptr && nowObject != nullptr);
            AddTemporalMethod(library, nowObject, _u("plainDateTimeISO"), &gNowPlainDateTimeISOInfo, 0);
        }

        void InitializePlainDateTime(JavascriptLibrary* library, DynamicObject* temporalObject)
        {
            Assert(library != nullptr && temporalObject != nullptr);

            RuntimeFunction* ctor = nullptr;
            DynamicObject* proto = RegisterTemporalClass(
                library,
                temporalObject,
                _u("PlainDateTime"),
                &gPlainDateTimeNewInstanceInfo,
                3,
                _u("Temporal.PlainDateTime"),
                nullptr,
                &ctor);

            library->SetTemporalPlainDateTimePrototype(proto);

            // Static methods on Temporal.PlainDateTime
            AddTemporalMethod(library, ctor, _u("from"), &gPlainDateTimeFromInfo, 1);
            AddTemporalMethod(library, ctor, _u("compare"), &gPlainDateTimeCompareInfo, 2);

            // Prototype getters (22) on Temporal.PlainDateTime.prototype
            AddTemporalGetter(library, proto, _u("calendarId"), &gPlainDateTimeGetCalendarIdInfo);
            AddTemporalGetter(library, proto, _u("era"), &gPlainDateTimeGetEraInfo);
            AddTemporalGetter(library, proto, _u("eraYear"), &gPlainDateTimeGetEraYearInfo);
            AddTemporalGetter(library, proto, _u("year"), &gPlainDateTimeGetYearInfo);
            AddTemporalGetter(library, proto, _u("month"), &gPlainDateTimeGetMonthInfo);
            AddTemporalGetter(library, proto, _u("monthCode"), &gPlainDateTimeGetMonthCodeInfo);
            AddTemporalGetter(library, proto, _u("day"), &gPlainDateTimeGetDayInfo);
            AddTemporalGetter(library, proto, _u("hour"), &gPlainDateTimeGetHourInfo);
            AddTemporalGetter(library, proto, _u("minute"), &gPlainDateTimeGetMinuteInfo);
            AddTemporalGetter(library, proto, _u("second"), &gPlainDateTimeGetSecondInfo);
            AddTemporalGetter(library, proto, _u("millisecond"), &gPlainDateTimeGetMillisecondInfo);
            AddTemporalGetter(library, proto, _u("microsecond"), &gPlainDateTimeGetMicrosecondInfo);
            AddTemporalGetter(library, proto, _u("nanosecond"), &gPlainDateTimeGetNanosecondInfo);
            AddTemporalGetter(library, proto, _u("dayOfWeek"), &gPlainDateTimeGetDayOfWeekInfo);
            AddTemporalGetter(library, proto, _u("dayOfYear"), &gPlainDateTimeGetDayOfYearInfo);
            AddTemporalGetter(library, proto, _u("weekOfYear"), &gPlainDateTimeGetWeekOfYearInfo);
            AddTemporalGetter(library, proto, _u("yearOfWeek"), &gPlainDateTimeGetYearOfWeekInfo);
            AddTemporalGetter(library, proto, _u("daysInWeek"), &gPlainDateTimeGetDaysInWeekInfo);
            AddTemporalGetter(library, proto, _u("daysInMonth"), &gPlainDateTimeGetDaysInMonthInfo);
            AddTemporalGetter(library, proto, _u("daysInYear"), &gPlainDateTimeGetDaysInYearInfo);
            AddTemporalGetter(library, proto, _u("monthsInYear"), &gPlainDateTimeGetMonthsInYearInfo);
            AddTemporalGetter(library, proto, _u("inLeapYear"), &gPlainDateTimeGetInLeapYearInfo);

            // Prototype methods (16 + constructor) on Temporal.PlainDateTime.prototype
            AddTemporalMethod(library, proto, _u("with"), &gPlainDateTimeWithInfo, 1);
            AddTemporalMethod(library, proto, _u("withPlainTime"), &gPlainDateTimeWithPlainTimeInfo, 0);
            AddTemporalMethod(library, proto, _u("withCalendar"), &gPlainDateTimeWithCalendarInfo, 1);
            AddTemporalMethod(library, proto, _u("add"), &gPlainDateTimeAddInfo, 1);
            AddTemporalMethod(library, proto, _u("subtract"), &gPlainDateTimeSubtractInfo, 1);
            AddTemporalMethod(library, proto, _u("until"), &gPlainDateTimeUntilInfo, 1);
            AddTemporalMethod(library, proto, _u("since"), &gPlainDateTimeSinceInfo, 1);
            AddTemporalMethod(library, proto, _u("round"), &gPlainDateTimeRoundInfo, 1);
            AddTemporalMethod(library, proto, _u("equals"), &gPlainDateTimeEqualsInfo, 1);
            AddTemporalMethod(library, proto, _u("toString"), &gPlainDateTimeToStringInfo, 0);
            AddTemporalMethod(library, proto, _u("toLocaleString"), &gPlainDateTimeToLocaleStringInfo, 0);
            AddTemporalMethod(library, proto, _u("toJSON"), &gPlainDateTimeToJSONInfo, 0);
            AddTemporalMethod(library, proto, _u("valueOf"), &gPlainDateTimeValueOfInfo, 0);
            AddTemporalMethod(library, proto, _u("toZonedDateTime"), &gPlainDateTimeToZonedDateTimeInfo, 1);
            AddTemporalMethod(library, proto, _u("toPlainDate"), &gPlainDateTimeToPlainDateInfo, 0);
            AddTemporalMethod(library, proto, _u("toPlainTime"), &gPlainDateTimeToPlainTimeInfo, 0);
            proto->SetHasNoEnumerableProperties(true);
        }

        bool IsIsoDateTimeWithinLimits(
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
            if (!IsValidIsoDate(year, month, day) ||
                !IsValidPlainTime(hour, minute, second, millisecond, microsecond, nanosecond))
            {
                return false;
            }
            Int128 t = GetUTCEpochNanoseconds(
                year, month, day, hour, minute, second, millisecond, microsecond, nanosecond);
            return (t > kMinEpochNanoseconds - kNsPerDay) && (t < kMaxEpochNanoseconds + kNsPerDay);
        }

        bool IsIsoDateTimeWithinLimits(const IsoDateRecord& date, const PlainTimeRecord& time)
        {
            return IsIsoDateTimeWithinLimits(
                date.year, date.month, date.day,
                time.hour, time.minute, time.second,
                time.millisecond, time.microsecond, time.nanosecond);
        }

        int32 CompareIsoDateTimes(const PlainDateTimeRecord& a, const PlainDateTimeRecord& b)
        {
            int32 dCmp = CompareIsoDates(a.date, b.date);
            if (dCmp != 0)
            {
                return dCmp;
            }
            Int128 t1 = PlainTimeToNanoseconds(a.time);
            Int128 t2 = PlainTimeToNanoseconds(b.time);
            return (t1 < t2) ? -1 : ((t1 > t2) ? 1 : 0);
        }

        PlainDateTimeRecord RoundIsoDateTime(
            const PlainDateTimeRecord& dt,
            int64 increment,
            TemporalUnit smallestUnit,
            TemporalRoundingMode roundingMode,
            ScriptContext* scriptContext)
        {
            Int128 dayNs = PlainTimeToNanoseconds(dt.time);
            UInt128 incNs = static_cast<UInt128>(increment) *
                static_cast<UInt128>(UnitToNanoseconds(smallestUnit));
            Int128 roundedNs = RoundNumberToIncrementAsIfPositive(dayNs, incNs, roundingMode);

            int64 deltaDays = 0;
            if (roundedNs >= kNsPerDay)
            {
                deltaDays = static_cast<int64>(roundedNs / kNsPerDay);
                roundedNs = roundedNs % kNsPerDay;
            }

            IsoDateRecord newDate = dt.date;
            if (deltaDays != 0)
            {
                int64 epochDays = IsoDateToEpochDays(dt.date.year, dt.date.month, dt.date.day) + deltaDays;
                int32 ny = 0, nm = 0, nd = 0;
                EpochDaysToIsoDate(epochDays, &ny, &nm, &nd);
                newDate.year = ny;
                newDate.month = static_cast<uint8>(nm);
                newDate.day = static_cast<uint8>(nd);
            }

            PlainTimeRecord newTime = NanosecondsToPlainTime(roundedNs);
            if (!IsIsoDateTimeWithinLimits(newDate, newTime))
            {
                ThrowRangeErrorMessage(scriptContext, _u("Rounded Temporal.PlainDateTime is out of range"));
            }

            PlainDateTimeRecord res;
            res.date = newDate;
            res.time = newTime;
            res.calendarId = dt.calendarId;
            return res;
        }

        DynamicObject* CreatePlainDateTime(const PlainDateTimeRecord& rec, ScriptContext* scriptContext)
        {
            Assert(scriptContext != nullptr);
            Assert(IsIsoDateTimeWithinLimits(rec.date, rec.time));

            JavascriptLibrary* library = scriptContext->GetLibrary();
            library->EnsureTemporalObjectReady();
            DynamicObject* proto = library->GetTemporalPlainDateTimePrototype();
            Assert(proto != nullptr);

            DynamicObject* obj = library->CreateObject(proto);
            TemporalPlainDateTimeState* state = TemporalPlainDateTimeState::New(scriptContext->GetRecycler(), rec);
            BOOL attached = SetState(obj, state);
            AssertOrFailFast(attached != FALSE);
            return obj;
        }

        DynamicObject* CreatePlainDateTimeWithNewTarget(
            const PlainDateTimeRecord& rec,
            Var newTarget,
            ScriptContext* scriptContext)
        {
            Assert(scriptContext != nullptr);
            Assert(IsIsoDateTimeWithinLimits(rec.date, rec.time));

            DynamicObject* obj = OrdinaryCreateFromConstructor(
                newTarget,
                scriptContext,
                &JavascriptLibrary::GetTemporalPlainDateTimePrototype);
            TemporalPlainDateTimeState* state = TemporalPlainDateTimeState::New(scriptContext->GetRecycler(), rec);
            BOOL attached = SetState(obj, state);
            AssertOrFailFast(attached != FALSE);
            return obj;
        }

        bool TryGetPlainDateTime(Var val, PlainDateTimeRecord* outDt)
        {
            TemporalPlainDateTimeState* state = TryGetState<TemporalPlainDateTimeState>(
                val, TemporalKind::PlainDateTime);
            if (state == nullptr)
            {
                return false;
            }
            if (outDt != nullptr)
            {
                *outDt = state->ToRecord();
            }
            return true;
        }

        PlainDateTimeRecord ToTemporalPlainDateTimeRecord(
            Var item,
            Var optionsVar,
            bool hasOptions,
            ScriptContext* scriptContext)
        {
            Assert(scriptContext != nullptr);

            if (JavascriptOperators::IsObject(item))
            {
                PlainDateTimeRecord existingDt;
                if (TryGetPlainDateTime(item, &existingDt))
                {
                    if (hasOptions)
                    {
                        RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);
                        (void)GetTemporalOverflowOption(options, scriptContext);
                    }
                    return existingDt;
                }

                IsoDateRecord existingDate;
                TemporalCalendarId existingCal;
                if (TryGetPlainDate(item, &existingDate, &existingCal))
                {
                    if (hasOptions)
                    {
                        RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);
                        (void)GetTemporalOverflowOption(options, scriptContext);
                    }
                    PlainTimeRecord zeroTime = { 0, 0, 0, 0, 0, 0 };
                    if (!IsIsoDateTimeWithinLimits(existingDate, zeroTime))
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("Temporal.PlainDateTime is outside representable range"));
                    }
                    PlainDateTimeRecord rec;
                    rec.date = existingDate;
                    rec.time = zeroTime;
                    rec.calendarId = existingCal;
                    return rec;
                }

                ZonedDateTimeRecord existingZdt;
                if (TryGetZonedDateTime(item, &existingZdt))
                {
                    if (hasOptions)
                    {
                        RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);
                        (void)GetTemporalOverflowOption(options, scriptContext);
                    }
                    return GetZonedDateTimeLocalIsoDateTime(
                        existingZdt.epochNs,
                        existingZdt.timeZoneId,
                        existingZdt.calendarId,
                        scriptContext);
                }

                RecyclableObject* obj = VarTo<RecyclableObject>(item);
                TemporalCalendarId cal = GetTemporalCalendarIdentifierWithISODefault(obj, scriptContext);

                CalendarFieldBag calFields;
                TimeFieldBag timeFields;
                PrepareDateTimeFields(cal, obj, false, &calFields, &timeFields, scriptContext);

                TemporalOverflow overflow = TemporalOverflow::Constrain;
                if (hasOptions)
                {
                    RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);
                    overflow = GetTemporalOverflowOption(options, scriptContext);
                }

                IsoDateRecord resolvedDate = CalendarDateFromFields(cal, calFields, overflow, scriptContext);
                PlainTimeRecord resolvedTime = RegulateDateTimeTime(
                    timeFields.hasHour ? timeFields.hour : 0.0,
                    timeFields.hasMinute ? timeFields.minute : 0.0,
                    timeFields.hasSecond ? timeFields.second : 0.0,
                    timeFields.hasMillisecond ? timeFields.millisecond : 0.0,
                    timeFields.hasMicrosecond ? timeFields.microsecond : 0.0,
                    timeFields.hasNanosecond ? timeFields.nanosecond : 0.0,
                    overflow,
                    scriptContext);

                if (!IsIsoDateTimeWithinLimits(resolvedDate, resolvedTime))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Temporal.PlainDateTime is outside representable range"));
                }

                PlainDateTimeRecord rec;
                rec.date = resolvedDate;
                rec.time = resolvedTime;
                rec.calendarId = cal;
                return rec;
            }

            if (!VarIs<JavascriptString>(item))
            {
                ThrowTypeErrorMessage(scriptContext, _u("Expected a string or object for Temporal.PlainDateTime"));
            }

            ScopedAsciiString ascii;
            if (!ascii.Init(VarTo<JavascriptString>(item)))
            {
                if (ascii.IsOom())
                {
                    JavascriptError::ThrowOutOfMemoryError(scriptContext);
                }
                ThrowRangeErrorMessage(scriptContext, _u("Invalid ISO date-time string"));
            }

            ParsedISODateTime parsed;
            if (!ParseTemporalDateTimeString(ascii.Data(), ascii.Length(), &parsed) || parsed.hasZ)
            {
                ThrowRangeErrorMessage(scriptContext, _u("Invalid ISO date-time string"));
            }

            TemporalCalendarId cal = TemporalCalendarId::Iso8601;
            if (parsed.hasCalendarAnnotation)
            {
                if (!CanonicalizeCalendarString(parsed.calendarAnnotation, strlen(parsed.calendarAnnotation), &cal))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Invalid calendar in ISO date-time string"));
                }
            }

            PlainDateTimeRecord rec;
            rec.date.year = parsed.year;
            rec.date.month = static_cast<uint8>(parsed.month);
            rec.date.day = static_cast<uint8>(parsed.day);
            rec.time.hour = parsed.hour;
            rec.time.minute = parsed.minute;
            rec.time.second = parsed.second;
            rec.time.millisecond = parsed.millisecond;
            rec.time.microsecond = parsed.microsecond;
            rec.time.nanosecond = parsed.nanosecond;
            rec.calendarId = cal;

            if (!IsIsoDateTimeWithinLimits(rec.date, rec.time))
            {
                ThrowRangeErrorMessage(scriptContext, _u("ISO date-time is outside representable Temporal range"));
            }

            if (hasOptions)
            {
                RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);
                (void)GetTemporalOverflowOption(options, scriptContext);
            }

            return rec;
        }

        JavascriptString* FormatPlainDateTimeISOString(
            const PlainDateTimeRecord& dt,
            int32 precision,
            CalendarDisplayMode mode,
            ScriptContext* scriptContext)
        {
            char buf[128];
            size_t pos = 0;

            if (dt.date.year < 0)
            {
                pos += static_cast<size_t>(snprintf(buf + pos, sizeof(buf) - pos, "-%06d", -dt.date.year));
            }
            else if (dt.date.year > 9999)
            {
                pos += static_cast<size_t>(snprintf(buf + pos, sizeof(buf) - pos, "+%06d", dt.date.year));
            }
            else
            {
                pos += static_cast<size_t>(snprintf(buf + pos, sizeof(buf) - pos, "%04d", dt.date.year));
            }

            pos += static_cast<size_t>(snprintf(
                buf + pos,
                sizeof(buf) - pos,
                "-%02d-%02dT%02d:%02d",
                static_cast<int>(dt.date.month),
                static_cast<int>(dt.date.day),
                dt.time.hour,
                dt.time.minute));

            if (precision != kPrecisionMinute)
            {
                pos += static_cast<size_t>(snprintf(buf + pos, sizeof(buf) - pos, ":%02d", dt.time.second));
                int32 subSecNs = dt.time.millisecond * 1000000 + dt.time.microsecond * 1000 + dt.time.nanosecond;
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

            bool emitCal = false;
            bool critical = false;
            if (mode == CalendarDisplayMode::Auto)
            {
                emitCal = (dt.calendarId != TemporalCalendarId::Iso8601);
            }
            else if (mode == CalendarDisplayMode::Always)
            {
                emitCal = true;
            }
            else if (mode == CalendarDisplayMode::Critical)
            {
                emitCal = true;
                critical = true;
            }

            if (emitCal)
            {
                pos += static_cast<size_t>(snprintf(
                    buf + pos,
                    sizeof(buf) - pos,
                    "[%su-ca=%s]",
                    critical ? "!" : "",
                    CalendarIdToAscii(dt.calendarId)));
            }

            buf[pos] = '\0';
            return CreateAsciiString(buf, pos, scriptContext);
        }

        const char16* TryGetPlainDateTimeDebuggerDisplayName(const FunctionInfo* functionInfo)
        {
            if (functionInfo == &gNowPlainDateTimeISOInfo) return _u("Temporal.Now.plainDateTimeISO");

            if (functionInfo == &gPlainDateTimeNewInstanceInfo) return _u("Temporal.PlainDateTime");
            if (functionInfo == &gPlainDateTimeFromInfo) return _u("Temporal.PlainDateTime.from");
            if (functionInfo == &gPlainDateTimeCompareInfo) return _u("Temporal.PlainDateTime.compare");

            if (functionInfo == &gPlainDateTimeGetCalendarIdInfo) return _u("get Temporal.PlainDateTime.prototype.calendarId");
            if (functionInfo == &gPlainDateTimeGetEraInfo) return _u("get Temporal.PlainDateTime.prototype.era");
            if (functionInfo == &gPlainDateTimeGetEraYearInfo) return _u("get Temporal.PlainDateTime.prototype.eraYear");
            if (functionInfo == &gPlainDateTimeGetYearInfo) return _u("get Temporal.PlainDateTime.prototype.year");
            if (functionInfo == &gPlainDateTimeGetMonthInfo) return _u("get Temporal.PlainDateTime.prototype.month");
            if (functionInfo == &gPlainDateTimeGetMonthCodeInfo) return _u("get Temporal.PlainDateTime.prototype.monthCode");
            if (functionInfo == &gPlainDateTimeGetDayInfo) return _u("get Temporal.PlainDateTime.prototype.day");
            if (functionInfo == &gPlainDateTimeGetHourInfo) return _u("get Temporal.PlainDateTime.prototype.hour");
            if (functionInfo == &gPlainDateTimeGetMinuteInfo) return _u("get Temporal.PlainDateTime.prototype.minute");
            if (functionInfo == &gPlainDateTimeGetSecondInfo) return _u("get Temporal.PlainDateTime.prototype.second");
            if (functionInfo == &gPlainDateTimeGetMillisecondInfo) return _u("get Temporal.PlainDateTime.prototype.millisecond");
            if (functionInfo == &gPlainDateTimeGetMicrosecondInfo) return _u("get Temporal.PlainDateTime.prototype.microsecond");
            if (functionInfo == &gPlainDateTimeGetNanosecondInfo) return _u("get Temporal.PlainDateTime.prototype.nanosecond");
            if (functionInfo == &gPlainDateTimeGetDayOfWeekInfo) return _u("get Temporal.PlainDateTime.prototype.dayOfWeek");
            if (functionInfo == &gPlainDateTimeGetDayOfYearInfo) return _u("get Temporal.PlainDateTime.prototype.dayOfYear");
            if (functionInfo == &gPlainDateTimeGetWeekOfYearInfo) return _u("get Temporal.PlainDateTime.prototype.weekOfYear");
            if (functionInfo == &gPlainDateTimeGetYearOfWeekInfo) return _u("get Temporal.PlainDateTime.prototype.yearOfWeek");
            if (functionInfo == &gPlainDateTimeGetDaysInWeekInfo) return _u("get Temporal.PlainDateTime.prototype.daysInWeek");
            if (functionInfo == &gPlainDateTimeGetDaysInMonthInfo) return _u("get Temporal.PlainDateTime.prototype.daysInMonth");
            if (functionInfo == &gPlainDateTimeGetDaysInYearInfo) return _u("get Temporal.PlainDateTime.prototype.daysInYear");
            if (functionInfo == &gPlainDateTimeGetMonthsInYearInfo) return _u("get Temporal.PlainDateTime.prototype.monthsInYear");
            if (functionInfo == &gPlainDateTimeGetInLeapYearInfo) return _u("get Temporal.PlainDateTime.prototype.inLeapYear");

            if (functionInfo == &gPlainDateTimeWithInfo) return _u("Temporal.PlainDateTime.prototype.with");
            if (functionInfo == &gPlainDateTimeWithPlainTimeInfo) return _u("Temporal.PlainDateTime.prototype.withPlainTime");
            if (functionInfo == &gPlainDateTimeWithCalendarInfo) return _u("Temporal.PlainDateTime.prototype.withCalendar");
            if (functionInfo == &gPlainDateTimeAddInfo) return _u("Temporal.PlainDateTime.prototype.add");
            if (functionInfo == &gPlainDateTimeSubtractInfo) return _u("Temporal.PlainDateTime.prototype.subtract");
            if (functionInfo == &gPlainDateTimeUntilInfo) return _u("Temporal.PlainDateTime.prototype.until");
            if (functionInfo == &gPlainDateTimeSinceInfo) return _u("Temporal.PlainDateTime.prototype.since");
            if (functionInfo == &gPlainDateTimeRoundInfo) return _u("Temporal.PlainDateTime.prototype.round");
            if (functionInfo == &gPlainDateTimeEqualsInfo) return _u("Temporal.PlainDateTime.prototype.equals");
            if (functionInfo == &gPlainDateTimeToStringInfo) return _u("Temporal.PlainDateTime.prototype.toString");
            if (functionInfo == &gPlainDateTimeToLocaleStringInfo) return _u("Temporal.PlainDateTime.prototype.toLocaleString");
            if (functionInfo == &gPlainDateTimeToJSONInfo) return _u("Temporal.PlainDateTime.prototype.toJSON");
            if (functionInfo == &gPlainDateTimeValueOfInfo) return _u("Temporal.PlainDateTime.prototype.valueOf");
            if (functionInfo == &gPlainDateTimeToZonedDateTimeInfo) return _u("Temporal.PlainDateTime.prototype.toZonedDateTime");
            if (functionInfo == &gPlainDateTimeToPlainDateInfo) return _u("Temporal.PlainDateTime.prototype.toPlainDate");
            if (functionInfo == &gPlainDateTimeToPlainTimeInfo) return _u("Temporal.PlainDateTime.prototype.toPlainTime");
            return nullptr;
        }
    } // namespace Temporal
} // namespace Js
