//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#include "RuntimeLibraryPch.h"
#include "Library/TemporalZonedDateTime.h"
#include "Library/TemporalInstant.h"
#include "Library/TemporalDuration.h"
#include "Library/TemporalPlainDate.h"
#ifdef INTL_ICU
#include "PlatformAgnostic/ChakraICU.h"
#include "Library/IntlDateTimeFormat.h"
#endif
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>

// Ownership record (doc/memory-management.md section 3):
//
// Resource / creation call:   TemporalZonedDateTimeState allocated via RecyclerNewWithBarrier
//                             inside CreateZonedDateTime / CreateZonedDateTimeWithNewTarget;
//                             immutable ASCII JavascriptString* timeZoneId via CreateAsciiString;
//                             bounded 4-entry MRU (tzId[128], UCalendar*) cache owned by
//                             ScriptContext under INTL_ICU for IANA time zone offset/local/
//                             transition queries (opened via ucal_open + ucal_setGregorianChange).
// Domain / allocator:         Recycler traced heap with write barrier (NOT leaf, NOT finalized):
//                             TemporalZonedDateTimeState stores Field(JavascriptString*) timeZoneId
//                             alongside FieldNoBarrier POD scalars (epochNsHi, epochNsLo,
//                             calendarId, cachedOffsetNs). No native handles are stored on the
//                             Recycler object, so no Dispose/finalizer is needed. ICU UCalendar*
//                             handles live in the ICU heap and are owned by ScriptContext's fixed
//                             4-entry MRU array (zero dynamic container allocations).
// Physical base / release:    TemporalZonedDateTimeState is traced and reclaimed directly by the
//                             Recycler; Field(JavascriptString*) maintains software/card-table
//                             write-barrier invariants. Cached UCalendar* handles are closed via
//                             ucal_close on LRU eviction, on DateUtilities::GetTimeZoneCacheGeneration()
//                             change (JsResetTimeZoneCache), and idempotently in
//                             ScriptContext::InternalClose() / ~ScriptContext().
// Logical / borrowed views:   Every entry point copies (epochNs, calendarId, knownOffsetNs,
//                             timeZoneId[128]) onto the C++ stack via TryGetZonedDateTime /
//                             CopyZonedDateTimeRecord before any JS option read, coercion, calendar
//                             projection, or ICU call. Cross-realm getters and cloning methods
//                             materialize a local-realm JavascriptString copy when
//                             tzStr->GetScriptContext() != scriptContext.
// Owner / transfer point:     State transfers to owning DynamicObject via SetState()
//                             (InternalPropertyIds::HiddenObject, TemporalKind::ZonedDateTime)
//                             checked with AssertOrFailFast(attached != FALSE). UCalendar* ownership
//                             transfers immediately to ScriptContext in GetOrOpenTemporalTzCalendar.
// Borrow invalidation:        No TemporalZonedDateTimeState*, raw JavascriptString* buffer, or
//                             borrowed UCalendar* survives across user-code reentrancy or GC
//                             allocations. Leaf ICU helpers never execute JS or re-enter the MRU
//                             cache while borrowing a UCalendar*.
// Reentrancy:                 Constructor, from, compare, with, withPlainTime, withTimeZone,
//                             withCalendar, add, subtract, until, since, round, equals, toString,
//                             getTimeZoneTransition, Now.zonedDateTimeISO, and Duration ZDT
//                             relativeTo complete all JS getters/coercions while holding zero ICU
//                             handles and zero raw GC pointers.
// Thread / context:           Owning ScriptContext thread only.
// Bounds / exhaustion:        epochNs is strictly validated within [-8.64e21, +8.64e21]; cached
//                             offset fits in int64 (+/-8.64e13 ns, INT64_MIN sentinel); ScriptContext
//                             calendar cache is fixed at 4 entries; all ICU calls use @stable <= 73
//                             C APIs (ucal_open, ucal_setGregorianChange, ucal_setMillis, ucal_get,
//                             ucal_getTimeZoneOffsetFromLocal, ucal_getTimeZoneTransitionDate) and
//                             map U_MEMORY_ALLOCATION_ERROR to ThrowOutOfMemoryError. Under
//                             !INTL_ICU or -intl-, "UTC" and +/-HH:MM offset time zones remain
//                             fully functional.
// Tests:                      test/Temporal/temporal_t5_zoned_datetime.js under default,
//                             -CollectGarbage, -intl-, -ForceNative, cross-realm, cross-domain
//                             HiddenObjectState, -ForceSoftwareWriteBarrier -VerifyBarrierBit,
//                             ASan/UBSan, and full Test262 built-ins/Temporal + intl402/Temporal.

namespace Js
{
    namespace Temporal
    {
        namespace
        {
            inline UInt128 AbsInt128(Int128 x)
            {
                return (x < 0) ? (static_cast<UInt128>(-(x + 1)) + 1) : static_cast<UInt128>(x);
            }

            inline double NormalizeZero(double d)
            {
                return (d == 0.0) ? 0.0 : d;
            }

            inline int32 ClampDoubleToInt32(double d, int32 minVal, int32 maxVal)
            {
                if (d < static_cast<double>(minVal))
                {
                    return minVal;
                }
                if (d > static_cast<double>(maxVal))
                {
                    return maxVal;
                }
                return static_cast<int32>(d);
            }

            inline bool IsOffsetTimeZoneId(const char* tzId)
            {
                return tzId != nullptr && (tzId[0] == '+' || tzId[0] == '-');
            }

            void CopyZonedDateTimeRecord(const TemporalZonedDateTimeState* state, ZonedDateTimeRecord* outRec)
            {
                Assert(state != nullptr && outRec != nullptr);
                outRec->epochNs = state->GetEpochNanoseconds();
                outRec->calendarId = state->GetCalendarId();
                outRec->knownOffsetNs = state->GetCachedOffsetNanoseconds();
                JavascriptString* tzStr = state->GetTimeZoneIdString();
                Assert(tzStr != nullptr);
                charcount_t len = tzStr->GetLength();
                const char16* chars = tzStr->GetString();
                size_t copyLen = static_cast<size_t>(len);
                if (copyLen >= sizeof(outRec->timeZoneId))
                {
                    copyLen = sizeof(outRec->timeZoneId) - 1;
                }
                for (size_t i = 0; i < copyLen; ++i)
                {
                    outRec->timeZoneId[i] = static_cast<char>(chars[i] & 0x7F);
                }
                outRec->timeZoneId[copyLen] = '\0';
            }

            PlainTimeRecord RegulatePlainTime(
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
                    ThrowRangeErrorMessage(scriptContext, _u("Time field out of range"));
                }

                rec.hour = static_cast<int32>(hour);
                rec.minute = static_cast<int32>(minute);
                rec.second = static_cast<int32>(second);
                rec.millisecond = static_cast<int32>(millisecond);
                rec.microsecond = static_cast<int32>(microsecond);
                rec.nanosecond = static_cast<int32>(nanosecond);
                return rec;
            }

            Int128 ExtractTimeOnlyNanoseconds(const ParsedDurationRecord& dur)
            {
                Int128 h = 0, m = 0, s = 0, ms = 0, us = 0, ns = 0;
                (void)TryFiniteIntegralDoubleToInt128(dur.hours, &h);
                (void)TryFiniteIntegralDoubleToInt128(dur.minutes, &m);
                (void)TryFiniteIntegralDoubleToInt128(dur.seconds, &s);
                (void)TryFiniteIntegralDoubleToInt128(dur.milliseconds, &ms);
                (void)TryFiniteIntegralDoubleToInt128(dur.microseconds, &us);
                (void)TryFiniteIntegralDoubleToInt128(dur.nanoseconds, &ns);
                return h * kNsPerHour +
                    m * kNsPerMinute +
                    s * kNsPerSecond +
                    ms * kNsPerMillisecond +
                    us * kNsPerMicrosecond +
                    ns;
            }

            IsoDateRecord AddDaysToIsoDate(const IsoDateRecord& iso, int64 daysDelta)
            {
                int64 epochDays = IsoDateToEpochDays(iso.year, iso.month, iso.day) + daysDelta;
                int32 y = 0, m = 0, d = 0;
                EpochDaysToIsoDate(epochDays, &y, &m, &d);
                IsoDateRecord out;
                out.year = y;
                out.month = static_cast<uint8>(m);
                out.day = static_cast<uint8>(d);
                return out;
            }

            int32 ComparePlainTimeRecords(const PlainTimeRecord& a, const PlainTimeRecord& b)
            {
                Int128 na = PlainTimeToNanoseconds(a);
                Int128 nb = PlainTimeToNanoseconds(b);
                return (na < nb) ? -1 : ((na > nb) ? 1 : 0);
            }

            // -----------------------------------------------------------------
            // ICU4C 74+ (@stable <= 73) Time Zone Query Helpers
            // -----------------------------------------------------------------
#ifdef INTL_ICU
            void CheckIcuOomZdt(UErrorCode status, ScriptContext* scriptContext)
            {
                if (status == U_MEMORY_ALLOCATION_ERROR)
                {
                    JavascriptError::ThrowOutOfMemoryError(scriptContext);
                }
            }

            UCalendar* OpenIcuCalendarForTimeZone(
                const char* tzId,
                ScriptContext* scriptContext)
            {
                if (tzId == nullptr)
                {
                    return nullptr;
                }
                size_t len = strlen(tzId);
                if (len == 0 || len >= 128)
                {
                    return nullptr;
                }
                UChar tzU16[128];
                for (size_t i = 0; i < len; ++i)
                {
                    tzU16[i] = static_cast<UChar>(static_cast<unsigned char>(tzId[i]));
                }

                UErrorCode status = U_ZERO_ERROR;
                UCalendar* raw = ucal_open(tzU16, static_cast<int32_t>(len), "en_US_POSIX", UCAL_GREGORIAN, &status);
                if (U_FAILURE(status) || raw == nullptr)
                {
                    if (raw != nullptr)
                    {
                        ucal_close(raw);
                    }
                    CheckIcuOomZdt(status, scriptContext);
                    return nullptr;
                }

                ucal_setGregorianChange(raw, -std::numeric_limits<double>::max(), &status);
                if (status == U_MEMORY_ALLOCATION_ERROR)
                {
                    ucal_close(raw);
                    JavascriptError::ThrowOutOfMemoryError(scriptContext);
                }
                return raw;
            }

            void* OpenIcuCalendarForTimeZoneVoid(
                const char* tzId,
                ScriptContext* scriptContext)
            {
                return static_cast<void*>(OpenIcuCalendarForTimeZone(tzId, scriptContext));
            }

            // Borrows a cached UCalendar* owned by ScriptContext's 4-entry MRU cache.
            // Caller MUST NOT close it and MUST NOT invoke JS or re-enter the cache while borrowing.
            UCalendar* BorrowIcuCalendarForTimeZone(
                const char* tzId,
                ScriptContext* scriptContext)
            {
                Assert(scriptContext != nullptr);
                return reinterpret_cast<UCalendar*>(
                    scriptContext->GetOrOpenTemporalTzCalendar(tzId, &OpenIcuCalendarForTimeZoneVoid));
            }

            bool GetIcuOffsetAtEpochMs(
                UCalendar* cal,
                double epochMs,
                Int128* outOffsetNs,
                ScriptContext* scriptContext)
            {
                UErrorCode status = U_ZERO_ERROR;
                ucal_setMillis(cal, epochMs, &status);
                CheckIcuOomZdt(status, scriptContext);
                if (U_FAILURE(status))
                {
                    return false;
                }
                int32_t rawOffsetMs = ucal_get(cal, UCAL_ZONE_OFFSET, &status);
                int32_t dstOffsetMs = ucal_get(cal, UCAL_DST_OFFSET, &status);
                CheckIcuOomZdt(status, scriptContext);
                if (U_FAILURE(status))
                {
                    return false;
                }
                *outOffsetNs = (static_cast<Int128>(rawOffsetMs) + static_cast<Int128>(dstOffsetMs)) * kNsPerMillisecond;
                return true;
            }
#endif // INTL_ICU

            void GetPossibleEpochNanoseconds(
                const char* tzId,
                const IsoDateRecord& date,
                const PlainTimeRecord& time,
                Int128 outCandidates[2],
                int* outCount,
                Int128* outOffF,
                Int128* outOffL,
                ScriptContext* scriptContext,
                Int128 outCandOffsets[2] = nullptr)
            {
                Int128 wallUtcNs = GetUTCEpochNanoseconds(
                    date.year, date.month, date.day,
                    time.hour, time.minute, time.second,
                    time.millisecond, time.microsecond, time.nanosecond);

                if (IsOffsetTimeZoneId(tzId))
                {
                    Int128 off = 0;
                    (void)ParseUtcOffsetNanoseconds(tzId, strlen(tzId), false, &off, nullptr);
                    outCandidates[0] = wallUtcNs - off;
                    if (outCandOffsets != nullptr)
                    {
                        outCandOffsets[0] = off;
                    }
                    *outCount = 1;
                    *outOffF = off;
                    *outOffL = off;
                    return;
                }

                if (IsUtcAlias(tzId, strlen(tzId)))
                {
                    outCandidates[0] = wallUtcNs;
                    if (outCandOffsets != nullptr)
                    {
                        outCandOffsets[0] = 0;
                    }
                    *outCount = 1;
                    *outOffF = 0;
                    *outOffL = 0;
                    return;
                }

#ifdef INTL_ICU
                if (scriptContext != nullptr && scriptContext->IsIntlEnabled())
                {
                    UCalendar* cal = BorrowIcuCalendarForTimeZone(tzId, scriptContext);
                    if (cal != nullptr)
                    {
                        double wallUtcMs = static_cast<double>(FloorDiv128(wallUtcNs, kNsPerMillisecond));
                        UErrorCode status = U_ZERO_ERROR;
                        ucal_setMillis(cal, wallUtcMs, &status);
                        CheckIcuOomZdt(status, scriptContext);

                        int32_t rawF = 0, dstF = 0, rawL = 0, dstL = 0;
                        UErrorCode stF = U_ZERO_ERROR;
                        UErrorCode stL = U_ZERO_ERROR;
                        ucal_getTimeZoneOffsetFromLocal(
                            cal, UCAL_TZ_LOCAL_FORMER, UCAL_TZ_LOCAL_FORMER, &rawF, &dstF, &stF);
                        CheckIcuOomZdt(stF, scriptContext);
                        ucal_getTimeZoneOffsetFromLocal(
                            cal, UCAL_TZ_LOCAL_LATTER, UCAL_TZ_LOCAL_LATTER, &rawL, &dstL, &stL);
                        CheckIcuOomZdt(stL, scriptContext);

                        if (U_SUCCESS(stF) && U_SUCCESS(stL))
                        {
                            Int128 offF = (static_cast<Int128>(rawF) + static_cast<Int128>(dstF)) * kNsPerMillisecond;
                            Int128 offL = (static_cast<Int128>(rawL) + static_cast<Int128>(dstL)) * kNsPerMillisecond;
                            *outOffF = offF;
                            *outOffL = offL;

                            Int128 c1 = wallUtcNs - offF;
                            Int128 check1 = 0;
                            bool valid1 = GetIcuOffsetAtEpochMs(
                                cal, static_cast<double>(FloorDiv128(c1, kNsPerMillisecond)), &check1, scriptContext) &&
                                (check1 == offF);

                            bool valid2 = false;
                            Int128 c2 = 0;
                            if (offL != offF)
                            {
                                c2 = wallUtcNs - offL;
                                Int128 check2 = 0;
                                valid2 = GetIcuOffsetAtEpochMs(
                                    cal, static_cast<double>(FloorDiv128(c2, kNsPerMillisecond)), &check2, scriptContext) &&
                                    (check2 == offL);
                            }

                            if (valid1 && valid2)
                            {
                                *outCount = 2;
                                if (c1 <= c2)
                                {
                                    outCandidates[0] = c1;
                                    outCandidates[1] = c2;
                                    if (outCandOffsets != nullptr)
                                    {
                                        outCandOffsets[0] = offF;
                                        outCandOffsets[1] = offL;
                                    }
                                }
                                else
                                {
                                    outCandidates[0] = c2;
                                    outCandidates[1] = c1;
                                    if (outCandOffsets != nullptr)
                                    {
                                        outCandOffsets[0] = offL;
                                        outCandOffsets[1] = offF;
                                    }
                                }
                            }
                            else if (valid1)
                            {
                                *outCount = 1;
                                outCandidates[0] = c1;
                                if (outCandOffsets != nullptr)
                                {
                                    outCandOffsets[0] = offF;
                                }
                            }
                            else if (valid2)
                            {
                                *outCount = 1;
                                outCandidates[0] = c2;
                                if (outCandOffsets != nullptr)
                                {
                                    outCandOffsets[0] = offL;
                                }
                            }
                            else
                            {
                                *outCount = 0;
                            }
                            return;
                        }
                    }
                }
#else
                (void)scriptContext;
#endif
                outCandidates[0] = wallUtcNs;
                if (outCandOffsets != nullptr)
                {
                    outCandOffsets[0] = 0;
                }
                *outCount = 1;
                *outOffF = 0;
                *outOffL = 0;
            }

            bool GetNamedTimeZoneTransition(
                const char* tzId,
                Int128 epochNs,
                bool isNext,
                Int128* outTrNs,
                ScriptContext* scriptContext)
            {
                if (IsOffsetTimeZoneId(tzId) || IsUtcAlias(tzId, strlen(tzId)))
                {
                    return false;
                }

#ifdef INTL_ICU
                if (scriptContext != nullptr && scriptContext->IsIntlEnabled())
                {
                    UCalendar* cal = BorrowIcuCalendarForTimeZone(tzId, scriptContext);
                    if (cal == nullptr)
                    {
                        return false;
                    }

                    Int128 seedMsInt = FloorDiv128(epochNs, kNsPerMillisecond);
                    if (!isNext && FloorMod128(epochNs, kNsPerMillisecond) > 0)
                    {
                        seedMsInt += 1;
                    }
                    double seedMs = static_cast<double>(seedMsInt);

                    for (int iter = 0; iter < 128; ++iter)
                    {
                        UErrorCode status = U_ZERO_ERROR;
                        ucal_setMillis(cal, seedMs, &status);
                        CheckIcuOomZdt(status, scriptContext);
                        if (U_FAILURE(status))
                        {
                            return false;
                        }

                        UDate trMs = 0.0;
                        UBool found = ucal_getTimeZoneTransitionDate(
                            cal,
                            isNext ? UCAL_TZ_TRANSITION_NEXT : UCAL_TZ_TRANSITION_PREVIOUS,
                            &trMs,
                            &status);
                        CheckIcuOomZdt(status, scriptContext);
                        if (!found || U_FAILURE(status) || !NumberUtilities::IsFinite(trMs))
                        {
                            return false;
                        }

                        if (trMs < static_cast<double>(kMinEpochMilliseconds) ||
                            trMs > static_cast<double>(kMaxEpochMilliseconds))
                        {
                            return false;
                        }

                        int64 trMsInt = static_cast<int64>(std::floor(trMs));
                        Int128 trNs = static_cast<Int128>(trMsInt) * kNsPerMillisecond;
                        if (!IsValidEpochNanoseconds(trNs))
                        {
                            return false;
                        }

                        Int128 offBefore = 0;
                        Int128 offAfter = 0;
                        if (GetIcuOffsetAtEpochMs(cal, trMs - 1.0, &offBefore, scriptContext) &&
                            GetIcuOffsetAtEpochMs(cal, trMs, &offAfter, scriptContext) &&
                            offBefore != offAfter)
                        {
                            *outTrNs = trNs;
                            return true;
                        }

                        // Skip zero-offset-delta rule changes (e.g. Europe/London 1968-10-27).
                        if (trMs == seedMs)
                        {
                            return false;
                        }
                        seedMs = trMs;
                    }
                }
#else
                (void)epochNs;
                (void)isNext;
                (void)outTrNs;
                (void)scriptContext;
#endif
                return false;
            }

            Int128 DisambiguatePossibleEpochNanoseconds(
                const char* tzId,
                const IsoDateRecord& date,
                const PlainTimeRecord& time,
                const Int128 candidates[2],
                int count,
                Int128 offF,
                Int128 offL,
                TemporalDisambiguation disambiguation,
                ScriptContext* scriptContext)
            {
                Int128 result = 0;
                if (count == 1)
                {
                    result = candidates[0];
                }
                else if (count == 2)
                {
                    if (disambiguation == TemporalDisambiguation::Reject)
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("Ambiguous local time in time zone"));
                    }
                    result = (disambiguation == TemporalDisambiguation::Later) ? candidates[1] : candidates[0];
                }
                else
                {
                    // Spring-forward or dateline gap (0 matching instants).
                    if (disambiguation == TemporalDisambiguation::Reject)
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("Skipped local time in time zone"));
                    }

                    Int128 wallUtcNs = GetUTCEpochNanoseconds(
                        date.year, date.month, date.day,
                        time.hour, time.minute, time.second,
                        time.millisecond, time.microsecond, time.nanosecond);
                    Int128 gapNs = offL - offF;
                    if (gapNs <= 0)
                    {
                        gapNs = kNsPerHour;
                    }

                    Int128 shiftedWallNs = (disambiguation == TemporalDisambiguation::Earlier)
                        ? (wallUtcNs - gapNs)
                        : (wallUtcNs + gapNs);
                    int32 sy = 0, sm = 0, sd = 0, sh = 0, smin = 0, ss = 0, sms = 0, sus = 0, sns = 0;
                    EpochNanosecondsToIsoDateTime(shiftedWallNs, &sy, &sm, &sd, &sh, &smin, &ss, &sms, &sus, &sns);
                    IsoDateRecord sDate = { sy, static_cast<uint8>(sm), static_cast<uint8>(sd) };
                    PlainTimeRecord sTime = { sh, smin, ss, sms, sus, sns };

                    Int128 shiftedCands[2];
                    int shiftedCount = 0;
                    Int128 sOffF = 0, sOffL = 0;
                    GetPossibleEpochNanoseconds(
                        tzId, sDate, sTime, shiftedCands, &shiftedCount, &sOffF, &sOffL, scriptContext);
                    if (shiftedCount > 0)
                    {
                        result = (disambiguation == TemporalDisambiguation::Earlier)
                            ? shiftedCands[0]
                            : shiftedCands[shiftedCount - 1];
                    }
                    else
                    {
                        result = (disambiguation == TemporalDisambiguation::Earlier)
                            ? (wallUtcNs - offF)
                            : (wallUtcNs - offL);
                    }
                }

                if (!IsValidEpochNanoseconds(result))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("ZonedDateTime epochNanoseconds out of range"));
                }
                return result;
            }

            // -----------------------------------------------------------------
            // ZonedDateTime Arithmetic, Difference, Rounding & Duration RelativeTo
            // -----------------------------------------------------------------
            bool TryAddZonedDateTimeDatePart(
                Int128 startEpochNs,
                const PlainDateTimeRecord& startDt,
                const char* tzId,
                TemporalCalendarId cal,
                const CalendarDateDuration& dateDur,
                TemporalOverflow overflow,
                Int128* outEpochNs,
                ScriptContext* scriptContext)
            {
                if (dateDur.years == 0 && dateDur.months == 0 && dateDur.weeks == 0 && dateDur.days == 0)
                {
                    *outEpochNs = startEpochNs;
                    return true;
                }

                IsoDateRecord addedDate;
                if (!TryCalendarDateAdd(cal, startDt.date, dateDur, overflow, true, &addedDate, scriptContext))
                {
                    return false;
                }
                if (!IsIsoDateTimeWithinLimits(addedDate, startDt.time))
                {
                    return false;
                }

                Int128 cands[2];
                int count = 0;
                Int128 offF = 0, offL = 0;
                GetPossibleEpochNanoseconds(tzId, addedDate, startDt.time, cands, &count, &offF, &offL, scriptContext);

                Int128 res = 0;
                if (count == 1)
                {
                    res = cands[0];
                }
                else if (count == 2)
                {
                    res = cands[0];
                }
                else
                {
                    Int128 wallUtcNs = GetUTCEpochNanoseconds(
                        addedDate.year, addedDate.month, addedDate.day,
                        startDt.time.hour, startDt.time.minute, startDt.time.second,
                        startDt.time.millisecond, startDt.time.microsecond, startDt.time.nanosecond);
                    Int128 gapNs = (offL > offF) ? (offL - offF) : kNsPerHour;
                    Int128 shiftedWallNs = wallUtcNs + gapNs;
                    int32 sy = 0, sm = 0, sd = 0, sh = 0, smin = 0, ss = 0, sms = 0, sus = 0, sns = 0;
                    EpochNanosecondsToIsoDateTime(shiftedWallNs, &sy, &sm, &sd, &sh, &smin, &ss, &sms, &sus, &sns);
                    IsoDateRecord sDate = { sy, static_cast<uint8>(sm), static_cast<uint8>(sd) };
                    PlainTimeRecord sTime = { sh, smin, ss, sms, sus, sns };
                    Int128 sCands[2];
                    int sCount = 0;
                    Int128 sOffF = 0, sOffL = 0;
                    GetPossibleEpochNanoseconds(tzId, sDate, sTime, sCands, &sCount, &sOffF, &sOffL, scriptContext);
                    res = (sCount > 0) ? sCands[sCount - 1] : (wallUtcNs - offL);
                }

                if (!IsValidEpochNanoseconds(res))
                {
                    return false;
                }
                *outEpochNs = res;
                return true;
            }

            Int128 AddZonedDateTimeDatePart(
                Int128 startEpochNs,
                const PlainDateTimeRecord& startDt,
                const char* tzId,
                TemporalCalendarId cal,
                const CalendarDateDuration& dateDur,
                TemporalOverflow overflow,
                ScriptContext* scriptContext)
            {
                if (dateDur.years == 0 && dateDur.months == 0 && dateDur.weeks == 0 && dateDur.days == 0)
                {
                    return startEpochNs;
                }
                IsoDateRecord addedDate = CalendarDateAdd(cal, startDt.date, dateDur, overflow, scriptContext);
                return GetEpochNanosecondsFor(tzId, addedDate, startDt.time, TemporalDisambiguation::Compatible, scriptContext);
            }

            Int128 AddZonedDateTime(
                Int128 startEpochNs,
                const char* tzId,
                TemporalCalendarId cal,
                const ParsedDurationRecord& dur,
                TemporalOverflow overflow,
                ScriptContext* scriptContext)
            {
                if (dur.years == 0.0 && dur.months == 0.0 && dur.weeks == 0.0 && dur.days == 0.0)
                {
                    Int128 res = startEpochNs + dur.totalTimeNs;
                    if (!IsValidEpochNanoseconds(res))
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("ZonedDateTime epochNanoseconds out of range"));
                    }
                    return res;
                }

                Int128 years128 = 0, months128 = 0, weeks128 = 0, days128 = 0;
                if (!TryFiniteIntegralDoubleToInt128(dur.years, &years128) ||
                    !TryFiniteIntegralDoubleToInt128(dur.months, &months128) ||
                    !TryFiniteIntegralDoubleToInt128(dur.weeks, &weeks128) ||
                    !TryFiniteIntegralDoubleToInt128(dur.days, &days128) ||
                    years128 < -1000000000 || years128 > 1000000000 ||
                    months128 < -1000000000 || months128 > 1000000000 ||
                    weeks128 < -1000000000 || weeks128 > 1000000000 ||
                    days128 < -300000000 || days128 > 300000000)
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Duration exceeds representable ZonedDateTime range"));
                }

                PlainDateTimeRecord startDt = GetZonedDateTimeLocalIsoDateTime(startEpochNs, tzId, cal, scriptContext);
                CalendarDateDuration datePart;
                datePart.years = static_cast<int64>(years128);
                datePart.months = static_cast<int64>(months128);
                datePart.weeks = static_cast<int64>(weeks128);
                datePart.days = static_cast<int64>(days128);

                Int128 intermediateNs = AddZonedDateTimeDatePart(startEpochNs, startDt, tzId, cal, datePart, overflow, scriptContext);
                Int128 timeOnlyNs = ExtractTimeOnlyNanoseconds(dur);
                Int128 res = intermediateNs + timeOnlyNs;
                if (!IsValidEpochNanoseconds(res))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("ZonedDateTime epochNanoseconds out of range"));
                }
                return res;
            }

            struct UnroundedZdtDiff
            {
                int64 years;
                int64 months;
                int64 weeks;
                int64 days;
                Int128 timeNs;
            };

            UnroundedZdtDiff DifferenceZonedDateTimeUnrounded(
                Int128 ns1,
                Int128 ns2,
                const char* tzId,
                TemporalCalendarId cal,
                TemporalUnit largestUnit,
                ScriptContext* scriptContext)
            {
                UnroundedZdtDiff out;
                memset(&out, 0, sizeof(out));
                if (ns1 == ns2)
                {
                    return out;
                }

                if (UnitRank(largestUnit) >= UnitRank(TemporalUnit::Hour))
                {
                    out.timeNs = ns2 - ns1;
                    return out;
                }

                int sign = (ns2 > ns1) ? 1 : -1;
                PlainDateTimeRecord dt1 = GetZonedDateTimeLocalIsoDateTime(ns1, tzId, cal, scriptContext);
                PlainDateTimeRecord dt2 = GetZonedDateTimeLocalIsoDateTime(ns2, tzId, cal, scriptContext);

                if (CompareIsoDates(dt1.date, dt2.date) == 0)
                {
                    out.timeNs = ns2 - ns1;
                    return out;
                }

                int64 dayCorrection = (ComparePlainTimeRecords(dt2.time, dt1.time) == -sign) ? 1 : 0;
                IsoDateRecord intermediateDate = dt2.date;
                Int128 timeDiffNs = ns2 - ns1;
                bool matched = false;

                for (int attempt = 0; attempt < 3; ++attempt)
                {
                    intermediateDate = AddDaysToIsoDate(dt2.date, -dayCorrection * static_cast<int64>(sign));
                    if (CompareIsoDates(dt1.date, intermediateDate) != -sign)
                    {
                        out.timeNs = ns2 - ns1;
                        return out;
                    }

                    Int128 intermediateNs = 0;
                    if (IsIsoDateTimeWithinLimits(intermediateDate, dt1.time))
                    {
                        Int128 cands[2];
                        int count = 0;
                        Int128 offF = 0, offL = 0;
                        GetPossibleEpochNanoseconds(tzId, intermediateDate, dt1.time, cands, &count, &offF, &offL, scriptContext);
                        if (count > 0)
                        {
                            intermediateNs = cands[0];
                        }
                        else
                        {
                            intermediateNs = DisambiguatePossibleEpochNanoseconds(
                                tzId, intermediateDate, dt1.time, cands, count, offF, offL,
                                TemporalDisambiguation::Compatible, scriptContext);
                        }
                    }
                    else
                    {
                        intermediateNs = GetEpochNanosecondsFor(
                            tzId, intermediateDate, dt1.time, TemporalDisambiguation::Compatible, scriptContext);
                    }

                    timeDiffNs = ns2 - intermediateNs;
                    if (timeDiffNs == 0 || ((timeDiffNs > 0) ? 1 : -1) == sign)
                    {
                        matched = true;
                        break;
                    }
                    ++dayCorrection;
                }

                if (!matched)
                {
                    out.timeNs = ns2 - ns1;
                    return out;
                }

                CalendarDateDuration dateDiff = CalendarDateUntil(cal, dt1.date, intermediateDate, largestUnit, scriptContext);
                out.years = dateDiff.years;
                out.months = dateDiff.months;
                out.weeks = dateDiff.weeks;
                out.days = dateDiff.days;
                out.timeNs = timeDiffNs;
                return out;
            }

            int64 ApplyRationalRounding(
                int64 r1,
                int64 r2,
                UInt128 absNum,
                UInt128 absDen,
                int sign,
                TemporalRoundingMode mode,
                int64 increment)
            {
                if (absNum == 0)
                {
                    return r1;
                }

                bool roundUpMag = false;
                switch (mode)
                {
                case TemporalRoundingMode::Trunc:
                    roundUpMag = false;
                    break;
                case TemporalRoundingMode::Expand:
                    roundUpMag = true;
                    break;
                case TemporalRoundingMode::Ceil:
                    roundUpMag = (sign > 0);
                    break;
                case TemporalRoundingMode::Floor:
                    roundUpMag = (sign < 0);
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
                        roundUpMag = true;
                    }
                    else if (twiceNum < absDen)
                    {
                        roundUpMag = false;
                    }
                    else
                    {
                        switch (mode)
                        {
                        case TemporalRoundingMode::HalfTrunc:
                            roundUpMag = false;
                            break;
                        case TemporalRoundingMode::HalfExpand:
                            roundUpMag = true;
                            break;
                        case TemporalRoundingMode::HalfCeil:
                            roundUpMag = (sign > 0);
                            break;
                        case TemporalRoundingMode::HalfFloor:
                            roundUpMag = (sign < 0);
                            break;
                        case TemporalRoundingMode::HalfEven:
                        {
                            int64 q = (r1 / increment);
                            roundUpMag = ((q & 1) != 0);
                            break;
                        }
                        default:
                            break;
                        }
                    }
                    break;
                }
                }
                return roundUpMag ? r2 : r1;
            }

            ParsedDurationRecord MakeZdtDurationRecord(
                int64 years,
                int64 months,
                int64 weeks,
                int64 days,
                Int128 timeNs,
                TemporalUnit largestUnit,
                ScriptContext* scriptContext)
            {
                if (AbsInt128(timeNs) >= kMaxTimeDurationLimitNs)
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Resulting Temporal.Duration is out of range"));
                }

                TemporalUnit timeLargest = (UnitRank(largestUnit) <= UnitRank(TemporalUnit::Day))
                    ? TemporalUnit::Hour
                    : largestUnit;

                ParsedDurationRecord out;
                if (!BalanceTimeDurationToRecord(timeNs, timeLargest, &out))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Resulting Temporal.Duration is out of range"));
                }

                out.years = NormalizeZero(static_cast<double>(years));
                out.months = NormalizeZero(static_cast<double>(months));
                out.weeks = NormalizeZero(static_cast<double>(weeks));
                out.days = NormalizeZero(static_cast<double>(days));

                if (!IsValidDuration(out, &out.totalTimeNs))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Resulting Temporal.Duration is out of range"));
                }
                return out;
            }

            // ES2026 BubbleRelativeDuration for ZonedDateTime.
            // Returns true if bubbling occurred (in which case timeNs is cleared to 0 per ES2026).
            bool BubbleZdtRelativeDuration(
                int sign,
                int64& y,
                int64& m,
                int64& w,
                int64& d,
                Int128 thresholdEpochNs,
                Int128 startEpochNs,
                const PlainDateTimeRecord& startDt,
                const char* tzId,
                TemporalCalendarId cal,
                TemporalUnit largestUnit,
                TemporalUnit smallestUnit,
                ScriptContext* scriptContext)
            {
                if (UnitRank(largestUnit) >= UnitRank(smallestUnit))
                {
                    return false;
                }

                bool bubbled = false;
                // Step 1: Day -> Week (ONLY when largestUnit == Week!)
                if (UnitRank(smallestUnit) >= UnitRank(TemporalUnit::Day) && largestUnit == TemporalUnit::Week)
                {
                    for (;;)
                    {
                        CalendarDateDuration cand = { y, m, w + sign, 0 };
                        Int128 candNs = 0;
                        if (!TryAddZonedDateTimeDatePart(startEpochNs, startDt, tzId, cal, cand, TemporalOverflow::Constrain, &candNs, scriptContext))
                        {
                            break;
                        }
                        bool reached = (sign > 0) ? (candNs <= thresholdEpochNs) : (candNs >= thresholdEpochNs);
                        if (!reached)
                        {
                            break;
                        }
                        w += sign;
                        d = 0;
                        bubbled = true;
                    }
                    return bubbled;
                }

                // Step 2: Day -> Month (when largestUnit is Month or Year; note Week never bubbles to Month)
                if ((UnitRank(smallestUnit) >= UnitRank(TemporalUnit::Day)) &&
                    (largestUnit == TemporalUnit::Month || largestUnit == TemporalUnit::Year))
                {
                    for (;;)
                    {
                        CalendarDateDuration cand = { y, m + sign, 0, 0 };
                        Int128 candNs = 0;
                        if (!TryAddZonedDateTimeDatePart(startEpochNs, startDt, tzId, cal, cand, TemporalOverflow::Constrain, &candNs, scriptContext))
                        {
                            break;
                        }
                        bool reached = (sign > 0) ? (candNs <= thresholdEpochNs) : (candNs >= thresholdEpochNs);
                        if (!reached)
                        {
                            break;
                        }
                        m += sign;
                        w = 0;
                        d = 0;
                        bubbled = true;
                    }
                }

                // Step 3: Month -> Year (when largestUnit == Year and smallestUnit != Week)
                if (largestUnit == TemporalUnit::Year && smallestUnit != TemporalUnit::Week)
                {
                    for (;;)
                    {
                        CalendarDateDuration cand = { y + sign, 0, 0, 0 };
                        Int128 candNs = 0;
                        if (!TryAddZonedDateTimeDatePart(startEpochNs, startDt, tzId, cal, cand, TemporalOverflow::Constrain, &candNs, scriptContext))
                        {
                            break;
                        }
                        bool reached = (sign > 0) ? (candNs <= thresholdEpochNs) : (candNs >= thresholdEpochNs);
                        if (!reached)
                        {
                            break;
                        }
                        y += sign;
                        m = 0;
                        w = 0;
                        d = 0;
                        bubbled = true;
                    }
                }

                return bubbled;
            }

            ParsedDurationRecord RoundZdtDifference(
                const UnroundedZdtDiff& unrounded,
                Int128 startEpochNs,
                Int128 destEpochNs,
                const char* tzId,
                TemporalCalendarId cal,
                TemporalUnit largestUnit,
                TemporalUnit smallestUnit,
                int64 roundingIncrement,
                TemporalRoundingMode roundingMode,
                bool probeNextUnitWhenZero,
                ScriptContext* scriptContext)
            {
                int sign = (destEpochNs > startEpochNs) ? 1 : ((destEpochNs < startEpochNs) ? -1 : 0);

                // Case 0: Zero duration
                if (sign == 0)
                {
                    bool needsRounding = !(smallestUnit == TemporalUnit::Nanosecond && roundingIncrement == 1);
                    if (probeNextUnitWhenZero && needsRounding && UnitRank(largestUnit) <= UnitRank(TemporalUnit::Day))
                    {
                        PlainDateTimeRecord startDt = GetZonedDateTimeLocalIsoDateTime(startEpochNs, tzId, cal, scriptContext);
                        TemporalUnit probeUnit = (UnitRank(smallestUnit) <= UnitRank(TemporalUnit::Day))
                            ? smallestUnit
                            : TemporalUnit::Day;
                        int64 probeStep = (UnitRank(smallestUnit) <= UnitRank(TemporalUnit::Day))
                            ? roundingIncrement
                            : 1;
                        CalendarDateDuration probeDur = { 0, 0, 0, 0 };
                        switch (probeUnit)
                        {
                        case TemporalUnit::Year: probeDur.years = probeStep; break;
                        case TemporalUnit::Month: probeDur.months = probeStep; break;
                        case TemporalUnit::Week: probeDur.weeks = probeStep; break;
                        case TemporalUnit::Day: probeDur.days = probeStep; break;
                        default: break;
                        }
                        (void)AddZonedDateTimeDatePart(startEpochNs, startDt, tzId, cal, probeDur, TemporalOverflow::Constrain, scriptContext);
                    }
                    ParsedDurationRecord zero;
                    memset(&zero, 0, sizeof(zero));
                    return zero;
                }

                // Fast path: no rounding needed (smallestUnit == Nanosecond && increment == 1)
                if (smallestUnit == TemporalUnit::Nanosecond && roundingIncrement == 1)
                {
                    return MakeZdtDurationRecord(
                        unrounded.years, unrounded.months, unrounded.weeks, unrounded.days,
                        unrounded.timeNs, largestUnit, scriptContext);
                }

                // Case A: Time largestUnit (Hour..Nanosecond) -> pure time duration rounding
                if (UnitRank(largestUnit) >= UnitRank(TemporalUnit::Hour))
                {
                    UInt128 incNs = static_cast<UInt128>(roundingIncrement) *
                        static_cast<UInt128>(UnitToNanoseconds(smallestUnit));
                    Int128 roundedNs = RoundNumberToIncrement(unrounded.timeNs, incNs, roundingMode);
                    return MakeZdtDurationRecord(0, 0, 0, 0, roundedNs, largestUnit, scriptContext);
                }

                PlainDateTimeRecord startDt = GetZonedDateTimeLocalIsoDateTime(startEpochNs, tzId, cal, scriptContext);

                // Case B: Calendar/Day smallestUnit (Year, Month, Week, Day) -> NudgeToCalendarUnit + Bubble
                if (UnitRank(smallestUnit) <= UnitRank(TemporalUnit::Day))
                {
                    int64 fixedY = 0, fixedM = 0, fixedW = 0;
                    int64 baseVal = 0;
                    switch (smallestUnit)
                    {
                    case TemporalUnit::Year:
                        baseVal = unrounded.years;
                        break;
                    case TemporalUnit::Month:
                        fixedY = (largestUnit == TemporalUnit::Year) ? unrounded.years : 0;
                        baseVal = unrounded.months;
                        break;
                    case TemporalUnit::Week:
                        fixedY = (largestUnit == TemporalUnit::Year) ? unrounded.years : 0;
                        fixedM = (largestUnit == TemporalUnit::Year || largestUnit == TemporalUnit::Month) ? unrounded.months : 0;
                        baseVal = unrounded.weeks;
                        break;
                    case TemporalUnit::Day:
                        fixedY = (largestUnit == TemporalUnit::Year) ? unrounded.years : 0;
                        fixedM = (largestUnit == TemporalUnit::Year || largestUnit == TemporalUnit::Month) ? unrounded.months : 0;
                        fixedW = (largestUnit == TemporalUnit::Week) ? unrounded.weeks : 0;
                        baseVal = unrounded.days;
                        break;
                    default:
                        break;
                    }

                    auto makeDurForVal = [&](int64 v) -> CalendarDateDuration
                    {
                        CalendarDateDuration dd = { fixedY, fixedM, fixedW, 0 };
                        switch (smallestUnit)
                        {
                        case TemporalUnit::Year: dd.years = v; break;
                        case TemporalUnit::Month: dd.months = v; break;
                        case TemporalUnit::Week: dd.weeks = v; break;
                        case TemporalUnit::Day: dd.days = v; break;
                        default: break;
                        }
                        return dd;
                    };

                    int64 r1 = (baseVal / roundingIncrement) * roundingIncrement;
                    int64 r2 = r1 + static_cast<int64>(sign) * roundingIncrement;

                    Int128 startNs = AddZonedDateTimeDatePart(startEpochNs, startDt, tzId, cal, makeDurForVal(r1), TemporalOverflow::Constrain, scriptContext);
                    Int128 endNs = AddZonedDateTimeDatePart(startEpochNs, startDt, tzId, cal, makeDurForVal(r2), TemporalOverflow::Constrain, scriptContext);

                    // Guard against skipped-day / clamped zero-length intervals (e.g. Pacific/Apia 2011-12-30)
                    int zeroGuard = 0;
                    while (endNs == startNs && zeroGuard < 16)
                    {
                        r2 += static_cast<int64>(sign) * roundingIncrement;
                        endNs = AddZonedDateTimeDatePart(startEpochNs, startDt, tzId, cal, makeDurForVal(r2), TemporalOverflow::Constrain, scriptContext);
                        ++zeroGuard;
                    }

                    // Step back if r1 overshot destEpochNs due to DST gap disambiguation
                    int backGuard = 0;
                    while (backGuard < 4)
                    {
                        Int128 numCheck = destEpochNs - startNs;
                        if (numCheck == 0 || ((numCheck > 0) == (sign > 0)))
                        {
                            break;
                        }
                        r2 = r1;
                        endNs = startNs;
                        r1 -= static_cast<int64>(sign) * roundingIncrement;
                        startNs = AddZonedDateTimeDatePart(startEpochNs, startDt, tzId, cal, makeDurForVal(r1), TemporalOverflow::Constrain, scriptContext);
                        ++backGuard;
                    }

                    Int128 num = destEpochNs - startNs;
                    Int128 den = endNs - startNs;

                    // Advance if clamping or DST shift leaves |num| >= |den|
                    int fwdGuard = 0;
                    while (den != 0 && AbsInt128(num) >= AbsInt128(den) &&
                           num != 0 && ((num > 0) == (sign > 0)) && fwdGuard < 32)
                    {
                        r1 = r2;
                        r2 += static_cast<int64>(sign) * roundingIncrement;
                        startNs = endNs;
                        endNs = AddZonedDateTimeDatePart(startEpochNs, startDt, tzId, cal, makeDurForVal(r2), TemporalOverflow::Constrain, scriptContext);
                        while (endNs == startNs && fwdGuard < 32)
                        {
                            r2 += static_cast<int64>(sign) * roundingIncrement;
                            endNs = AddZonedDateTimeDatePart(startEpochNs, startDt, tzId, cal, makeDurForVal(r2), TemporalOverflow::Constrain, scriptContext);
                            ++fwdGuard;
                        }
                        num = destEpochNs - startNs;
                        den = endNs - startNs;
                        ++fwdGuard;
                    }

                    if (den == 0)
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("Zero-length calendar interval in ZonedDateTime rounding"));
                    }

                    int64 roundedVal = ApplyRationalRounding(
                        r1, r2, AbsInt128(num), AbsInt128(den), sign, roundingMode, roundingIncrement);

                    int64 y = fixedY, m = fixedM, w = fixedW, d = 0;
                    switch (smallestUnit)
                    {
                    case TemporalUnit::Year: y = roundedVal; break;
                    case TemporalUnit::Month: m = roundedVal; break;
                    case TemporalUnit::Week: w = roundedVal; break;
                    case TemporalUnit::Day: d = roundedVal; break;
                    default: break;
                    }

                    if (roundedVal == r2 && UnitRank(largestUnit) < UnitRank(smallestUnit))
                    {
                        (void)BubbleZdtRelativeDuration(
                            sign, y, m, w, d, endNs, startEpochNs, startDt, tzId, cal, largestUnit, smallestUnit, scriptContext);
                    }
                    return MakeZdtDurationRecord(y, m, w, d, 0, largestUnit, scriptContext);
                }

                // Case C: Time smallestUnit (Hour..Nanosecond) with Date largestUnit (Year..Day)
                // -> NudgeToZonedTime + AdjustRoundedDurationDays + BubbleRelativeDuration
                int64 y = unrounded.years;
                int64 m = unrounded.months;
                int64 w = unrounded.weeks;
                int64 d = unrounded.days;

                CalendarDateDuration curDateDur = { y, m, w, d };
                CalendarDateDuration nextDateDur = { y, m, w, d + static_cast<int64>(sign) };
                Int128 dayStartNs = AddZonedDateTimeDatePart(startEpochNs, startDt, tzId, cal, curDateDur, TemporalOverflow::Constrain, scriptContext);
                Int128 dayEndNs = AddZonedDateTimeDatePart(startEpochNs, startDt, tzId, cal, nextDateDur, TemporalOverflow::Constrain, scriptContext);
                Int128 daySpan = dayEndNs - dayStartNs;

                UInt128 incNs = static_cast<UInt128>(roundingIncrement) *
                    static_cast<UInt128>(UnitToNanoseconds(smallestUnit));
                Int128 roundedTimeNs = RoundNumberToIncrement(unrounded.timeNs, incNs, roundingMode);

                bool didExpandDays = false;
                if (daySpan != 0 && roundedTimeNs != 0 &&
                    ((roundedTimeNs > 0) == (sign > 0)) &&
                    AbsInt128(roundedTimeNs) >= AbsInt128(daySpan))
                {
                    didExpandDays = true;
                    int adjustGuard = 0;
                    while (daySpan != 0 && roundedTimeNs != 0 &&
                           ((roundedTimeNs > 0) == (sign > 0)) &&
                           AbsInt128(roundedTimeNs) >= AbsInt128(daySpan) &&
                           adjustGuard < 64)
                    {
                        d += static_cast<int64>(sign);
                        Int128 remNs = roundedTimeNs - daySpan;
                        roundedTimeNs = RoundNumberToIncrement(remNs, incNs, roundingMode);
                        dayStartNs = dayEndNs;
                        CalendarDateDuration nextStep = { y, m, w, d + static_cast<int64>(sign) };
                        if (!TryAddZonedDateTimeDatePart(startEpochNs, startDt, tzId, cal, nextStep, TemporalOverflow::Constrain, &dayEndNs, scriptContext))
                        {
                            if (roundedTimeNs != 0)
                            {
                                ThrowRangeErrorMessage(scriptContext, _u("Rounded Temporal.Duration exceeds ZonedDateTime range"));
                            }
                            break;
                        }
                        daySpan = dayEndNs - dayStartNs;
                        ++adjustGuard;
                    }
                }

                if (didExpandDays && UnitRank(largestUnit) < UnitRank(TemporalUnit::Day))
                {
                    if (BubbleZdtRelativeDuration(
                            sign, y, m, w, d, dayStartNs, startEpochNs, startDt, tzId, cal,
                            largestUnit, TemporalUnit::Day, scriptContext))
                    {
                        roundedTimeNs = 0;
                    }
                }

                return MakeZdtDurationRecord(y, m, w, d, roundedTimeNs, largestUnit, scriptContext);
            }

            // -----------------------------------------------------------------
            // Entry Point Forward Declarations & FunctionInfo Tables
            // -----------------------------------------------------------------
            Var EntryNowZonedDateTimeISO(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtNewInstance(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtFrom(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtCompare(RecyclableObject* function, CallInfo callInfo, ...);

            Var EntryZdtGetTimeZoneId(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtGetCalendarId(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtGetEra(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtGetEraYear(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtGetYear(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtGetMonth(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtGetMonthCode(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtGetDay(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtGetHour(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtGetMinute(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtGetSecond(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtGetMillisecond(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtGetMicrosecond(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtGetNanosecond(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtGetEpochMilliseconds(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtGetEpochNanoseconds(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtGetDayOfWeek(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtGetDayOfYear(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtGetWeekOfYear(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtGetYearOfWeek(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtGetHoursInDay(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtGetDaysInWeek(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtGetDaysInMonth(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtGetDaysInYear(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtGetMonthsInYear(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtGetInLeapYear(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtGetOffsetNanoseconds(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtGetOffset(RecyclableObject* function, CallInfo callInfo, ...);

            Var EntryZdtWith(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtWithPlainTime(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtWithTimeZone(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtWithCalendar(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtAdd(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtSubtract(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtUntil(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtSince(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtRound(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtEquals(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtToString(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtToLocaleString(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtToJSON(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtValueOf(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtStartOfDay(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtGetTimeZoneTransition(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtToInstant(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtToPlainDate(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtToPlainTime(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryZdtToPlainDateTime(RecyclableObject* function, CallInfo callInfo, ...);

            FunctionInfo gNowZonedDateTimeISOInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryNowZonedDateTimeISO), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtNewInstanceInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtNewInstance), FunctionInfo::SkipDefaultNewObject);
            FunctionInfo gZdtFromInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtFrom), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtCompareInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtCompare), FunctionInfo::ErrorOnNew);

            FunctionInfo gZdtGetTimeZoneIdInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtGetTimeZoneId), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtGetCalendarIdInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtGetCalendarId), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtGetEraInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtGetEra), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtGetEraYearInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtGetEraYear), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtGetYearInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtGetYear), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtGetMonthInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtGetMonth), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtGetMonthCodeInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtGetMonthCode), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtGetDayInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtGetDay), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtGetHourInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtGetHour), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtGetMinuteInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtGetMinute), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtGetSecondInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtGetSecond), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtGetMillisecondInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtGetMillisecond), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtGetMicrosecondInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtGetMicrosecond), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtGetNanosecondInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtGetNanosecond), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtGetEpochMillisecondsInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtGetEpochMilliseconds), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtGetEpochNanosecondsInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtGetEpochNanoseconds), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtGetDayOfWeekInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtGetDayOfWeek), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtGetDayOfYearInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtGetDayOfYear), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtGetWeekOfYearInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtGetWeekOfYear), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtGetYearOfWeekInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtGetYearOfWeek), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtGetHoursInDayInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtGetHoursInDay), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtGetDaysInWeekInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtGetDaysInWeek), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtGetDaysInMonthInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtGetDaysInMonth), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtGetDaysInYearInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtGetDaysInYear), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtGetMonthsInYearInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtGetMonthsInYear), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtGetInLeapYearInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtGetInLeapYear), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtGetOffsetNanosecondsInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtGetOffsetNanoseconds), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtGetOffsetInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtGetOffset), FunctionInfo::ErrorOnNew);

            FunctionInfo gZdtWithInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtWith), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtWithPlainTimeInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtWithPlainTime), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtWithTimeZoneInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtWithTimeZone), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtWithCalendarInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtWithCalendar), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtAddInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtAdd), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtSubtractInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtSubtract), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtUntilInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtUntil), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtSinceInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtSince), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtRoundInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtRound), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtEqualsInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtEquals), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtToStringInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtToString), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtToLocaleStringInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtToLocaleString), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtToJSONInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtToJSON), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtValueOfInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtValueOf), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtStartOfDayInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtStartOfDay), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtGetTimeZoneTransitionInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtGetTimeZoneTransition), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtToInstantInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtToInstant), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtToPlainDateInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtToPlainDate), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtToPlainTimeInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtToPlainTime), FunctionInfo::ErrorOnNew);
            FunctionInfo gZdtToPlainDateTimeInfo(FORCE_NO_WRITE_BARRIER_TAG(EntryZdtToPlainDateTime), FunctionInfo::ErrorOnNew);

            JavascriptString* FormatZonedDateTimeISOStringWithOffset(
                Int128 epochNs,
                Int128 offsetNs,
                const char* tzId,
                TemporalCalendarId cal,
                int32 precision,
                TemporalShowOffset showOffset,
                TemporalShowTimeZoneName showTimeZoneName,
                CalendarDisplayMode calendarDisplayMode,
                ScriptContext* scriptContext)
            {
                int32 y = 0, m = 0, d = 0, h = 0, mi = 0, s = 0, ms = 0, us = 0, ns = 0;
                EpochNanosecondsToIsoDateTime(epochNs + offsetNs, &y, &m, &d, &h, &mi, &s, &ms, &us, &ns);

                char buf[256];
                int pos = 0;
                if (y < 0)
                {
                    pos += snprintf(buf + pos, sizeof(buf) - static_cast<size_t>(pos), "-%06d", -y);
                }
                else if (y > 9999)
                {
                    pos += snprintf(buf + pos, sizeof(buf) - static_cast<size_t>(pos), "+%06d", y);
                }
                else
                {
                    pos += snprintf(buf + pos, sizeof(buf) - static_cast<size_t>(pos), "%04d", y);
                }

                pos += snprintf(buf + pos, sizeof(buf) - static_cast<size_t>(pos), "-%02d-%02dT%02d:%02d", m, d, h, mi);

                if (precision != kPrecisionMinute)
                {
                    pos += snprintf(buf + pos, sizeof(buf) - static_cast<size_t>(pos), ":%02d", s);
                    int32 fracNs = ms * 1000000 + us * 1000 + ns;
                    if (precision == kPrecisionAuto)
                    {
                        if (fracNs > 0)
                        {
                            char frac[10];
                            snprintf(frac, sizeof(frac), "%09d", fracNs);
                            int end = 8;
                            while (end > 0 && frac[end] == '0')
                            {
                                frac[end] = '\0';
                                --end;
                            }
                            pos += snprintf(buf + pos, sizeof(buf) - static_cast<size_t>(pos), ".%s", frac);
                        }
                    }
                    else if (precision > 0)
                    {
                        char frac[10];
                        snprintf(frac, sizeof(frac), "%09d", fracNs);
                        frac[precision] = '\0';
                        pos += snprintf(buf + pos, sizeof(buf) - static_cast<size_t>(pos), ".%s", frac);
                    }
                }

                if (showOffset == TemporalShowOffset::Auto)
                {
                    char offBuf[16];
                    FormatMinuteOffsetString(offsetNs, offBuf, sizeof(offBuf));
                    pos += snprintf(buf + pos, sizeof(buf) - static_cast<size_t>(pos), "%s", offBuf);
                }

                if (showTimeZoneName == TemporalShowTimeZoneName::Auto)
                {
                    pos += snprintf(buf + pos, sizeof(buf) - static_cast<size_t>(pos), "[%s]", tzId);
                }
                else if (showTimeZoneName == TemporalShowTimeZoneName::Critical)
                {
                    pos += snprintf(buf + pos, sizeof(buf) - static_cast<size_t>(pos), "[!%s]", tzId);
                }

                if (calendarDisplayMode == CalendarDisplayMode::Always ||
                    (calendarDisplayMode == CalendarDisplayMode::Auto && cal != TemporalCalendarId::Iso8601))
                {
                    pos += snprintf(buf + pos, sizeof(buf) - static_cast<size_t>(pos), "[u-ca=%s]", CalendarIdToAscii(cal));
                }
                else if (calendarDisplayMode == CalendarDisplayMode::Critical)
                {
                    pos += snprintf(buf + pos, sizeof(buf) - static_cast<size_t>(pos), "[!u-ca=%s]", CalendarIdToAscii(cal));
                }

                return CreateAsciiString(buf, static_cast<size_t>(pos), scriptContext);
            }

            Int128 InterpretISODateTimeOffsetWithKnownOffset(
                const char* tzId,
                const IsoDateRecord& date,
                const PlainTimeRecord& time,
                OffsetBehaviour offsetBehaviour,
                Int128 offsetNs,
                TemporalOffsetOption offsetOption,
                TemporalDisambiguation disambiguation,
                MatchBehaviour matchBehaviour,
                int64* outKnownOffsetNs,
                ScriptContext* scriptContext)
            {
                if (outKnownOffsetNs != nullptr)
                {
                    *outKnownOffsetNs = TemporalZonedDateTimeState::kUncachedOffsetNs;
                }
                if (offsetBehaviour == OffsetBehaviour::Exact)
                {
                    Int128 epochNs = GetUTCEpochNanoseconds(
                        date.year, date.month, date.day,
                        time.hour, time.minute, time.second,
                        time.millisecond, time.microsecond, time.nanosecond);
                    if (!IsValidEpochNanoseconds(epochNs))
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("ZonedDateTime epochNanoseconds out of range"));
                    }
                    return epochNs;
                }

                if (offsetBehaviour == OffsetBehaviour::Wall || offsetOption == TemporalOffsetOption::Ignore)
                {
                    if (!IsIsoDateTimeWithinLimits(date, time))
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("ISO date-time is outside representable Temporal limits"));
                    }
                    Int128 cands[2];
                    Int128 candOffsets[2] = { 0, 0 };
                    int count = 0;
                    Int128 offF = 0, offL = 0;
                    GetPossibleEpochNanoseconds(tzId, date, time, cands, &count, &offF, &offL, scriptContext, candOffsets);
                    Int128 res = DisambiguatePossibleEpochNanoseconds(
                        tzId, date, time, cands, count, offF, offL, disambiguation, scriptContext);
                    if (outKnownOffsetNs != nullptr && count > 0)
                    {
                        for (int i = 0; i < count; ++i)
                        {
                            if (cands[i] == res)
                            {
                                *outKnownOffsetNs = static_cast<int64>(candOffsets[i]);
                                break;
                            }
                        }
                    }
                    return res;
                }

                if (offsetOption == TemporalOffsetOption::Use)
                {
                    Int128 epochNs = GetUTCEpochNanoseconds(
                        date.year, date.month, date.day,
                        time.hour, time.minute, time.second,
                        time.millisecond, time.microsecond, time.nanosecond) - offsetNs;
                    if (!IsValidEpochNanoseconds(epochNs))
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("ZonedDateTime epochNanoseconds out of range"));
                    }
                    return epochNs;
                }

                // offsetOption is Prefer or Reject: per ES2026 InterpretISODateTimeOffset,
                // CheckISODaysRange(date) (|epochDays| <= 10^8) is enforced before wall-clock resolution.
                int64 epochDays = IsoDateToEpochDays(date.year, date.month, date.day);
                if (epochDays < -100000000LL || epochDays > 100000000LL ||
                    !IsIsoDateTimeWithinLimits(date, time))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("ISO date-time is outside representable Temporal limits"));
                }

                Int128 cands[2];
                Int128 candOffsets[2] = { 0, 0 };
                int count = 0;
                Int128 offF = 0, offL = 0;
                GetPossibleEpochNanoseconds(tzId, date, time, cands, &count, &offF, &offL, scriptContext, candOffsets);

                for (int i = 0; i < count; ++i)
                {
                    // Reuse verified candidate offset directly from GetPossibleEpochNanoseconds.
                    Int128 candOff = candOffsets[i];
                    bool matched = false;
                    if (matchBehaviour == MatchBehaviour::Exact)
                    {
                        matched = (candOff == offsetNs);
                    }
                    else
                    {
                        Int128 roundedCand = RoundNumberToIncrement(
                            candOff, static_cast<UInt128>(kNsPerMinute), TemporalRoundingMode::HalfExpand);
                        matched = (roundedCand == offsetNs);
                    }
                    if (matched)
                    {
                        if (!IsValidEpochNanoseconds(cands[i]))
                        {
                            ThrowRangeErrorMessage(scriptContext, _u("ZonedDateTime epochNanoseconds out of range"));
                        }
                        if (outKnownOffsetNs != nullptr)
                        {
                            *outKnownOffsetNs = static_cast<int64>(candOff);
                        }
                        return cands[i];
                    }
                }

                if (offsetOption == TemporalOffsetOption::Reject)
                {
                    ThrowRangeErrorMessage(scriptContext, _u("UTC offset does not match time zone"));
                }

                Int128 res = DisambiguatePossibleEpochNanoseconds(
                    tzId, date, time, cands, count, offF, offL, disambiguation, scriptContext);
                if (outKnownOffsetNs != nullptr && count > 0)
                {
                    for (int i = 0; i < count; ++i)
                    {
                        if (cands[i] == res)
                        {
                            *outKnownOffsetNs = static_cast<int64>(candOffsets[i]);
                            break;
                        }
                    }
                }
                return res;
            }

            Int128 ResolveZonedDateTimeFromParsedStringWithOffset(
                const ParsedISODateTime& parsed,
                const char* resolvedTzId,
                TemporalOffsetOption offsetOption,
                TemporalDisambiguation disambiguation,
                int64* outKnownOffsetNs,
                ScriptContext* scriptContext)
            {
                if (outKnownOffsetNs != nullptr)
                {
                    *outKnownOffsetNs = TemporalZonedDateTimeState::kUncachedOffsetNs;
                }
                IsoDateRecord date = { parsed.year, static_cast<uint8>(parsed.month), static_cast<uint8>(parsed.day) };
                if (!parsed.hasTime)
                {
                    if (!IsIsoDateWithinLimits(date.year, date.month, date.day))
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("ISO date is outside representable Temporal limits"));
                    }
                    return GetStartOfDay(resolvedTzId, date, scriptContext);
                }

                PlainTimeRecord time = {
                    parsed.hour, parsed.minute, parsed.second,
                    parsed.millisecond, parsed.microsecond, parsed.nanosecond
                };

                OffsetBehaviour ob = OffsetBehaviour::Wall;
                if (parsed.hasZ)
                {
                    ob = OffsetBehaviour::Exact;
                }
                else if (parsed.hasOffset)
                {
                    ob = OffsetBehaviour::Option;
                }

                MatchBehaviour mb = parsed.offsetHasSubMinute ? MatchBehaviour::Exact : MatchBehaviour::Minutes;
                return InterpretISODateTimeOffsetWithKnownOffset(
                    resolvedTzId, date, time, ob, parsed.offsetNs, offsetOption, disambiguation, mb, outKnownOffsetNs, scriptContext);
            }

            // -----------------------------------------------------------------
            // Shared Conversion: ToTemporalZonedDateTime
            // -----------------------------------------------------------------
            ZonedDateTimeRecord ToTemporalZonedDateTimeRecord(
                Var item,
                Var optionsVar,
                bool hasOptions,
                ScriptContext* scriptContext)
            {
                ZonedDateTimeRecord existing;
                if (TryGetZonedDateTime(item, &existing))
                {
                    if (hasOptions)
                    {
                        RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);
                        (void)GetTemporalDisambiguationOption(options, scriptContext);
                        (void)GetTemporalOffsetOption(options, TemporalOffsetOption::Reject, scriptContext);
                        (void)GetTemporalOverflowOption(options, scriptContext);
                    }
                    return existing;
                }

                if (VarIs<JavascriptString>(item))
                {
                    ScopedAsciiString ascii;
                    if (!ascii.Init(VarTo<JavascriptString>(item)))
                    {
                        if (ascii.IsOom())
                        {
                            JavascriptError::ThrowOutOfMemoryError(scriptContext);
                        }
                        ThrowRangeErrorMessage(scriptContext, _u("Invalid ISO ZonedDateTime string"));
                    }

                    ParsedISODateTime parsed;
                    if (!ParseTemporalDateTimeString(ascii.Data(), ascii.Length(), &parsed))
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("Invalid ISO ZonedDateTime string"));
                    }

                    if (!parsed.hasTimeZoneAnnotation)
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("Temporal.ZonedDateTime string requires a time zone annotation"));
                    }

                    char resolvedTzId[128];
                    if (!ResolveParsedTimeZoneAnnotation(parsed, resolvedTzId, sizeof(resolvedTzId), scriptContext))
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("Unknown time zone annotation in ZonedDateTime string"));
                    }

                    TemporalCalendarId cal = TemporalCalendarId::Iso8601;
                    if (parsed.hasCalendarAnnotation)
                    {
                        if (!CanonicalizeCalendarString(parsed.calendarAnnotation, strlen(parsed.calendarAnnotation), &cal))
                        {
                            ThrowRangeErrorMessage(scriptContext, _u("Invalid calendar annotation in ZonedDateTime string"));
                        }
                    }

                    TemporalDisambiguation disambiguation = TemporalDisambiguation::Compatible;
                    TemporalOffsetOption offsetOption = TemporalOffsetOption::Reject;
                    if (hasOptions)
                    {
                        RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);
                        disambiguation = GetTemporalDisambiguationOption(options, scriptContext);
                        offsetOption = GetTemporalOffsetOption(options, TemporalOffsetOption::Reject, scriptContext);
                        (void)GetTemporalOverflowOption(options, scriptContext);
                    }

                    ZonedDateTimeRecord out;
                    out.knownOffsetNs = TemporalZonedDateTimeState::kUncachedOffsetNs;
                    out.epochNs = ResolveZonedDateTimeFromParsedStringWithOffset(
                        parsed, resolvedTzId, offsetOption, disambiguation, &out.knownOffsetNs, scriptContext);
                    out.calendarId = cal;
                    size_t tzLen = strlen(resolvedTzId);
                    js_memcpy_s(out.timeZoneId, sizeof(out.timeZoneId), resolvedTzId, tzLen + 1);
                    return out;
                }

                if (!JavascriptOperators::IsObject(item))
                {
                    ThrowTypeErrorMessage(scriptContext, _u("Temporal.ZonedDateTime argument must be an object or string"));
                }

                // Exact ECMA-262 alphabetical property read order:
                // calendar, day, [era, eraYear], hour, microsecond, millisecond, minute, month,
                // monthCode, nanosecond, offset, second, timeZone, year -> then options
                // (disambiguation, offset, overflow).
                RecyclableObject* bag = VarTo<RecyclableObject>(item);
                TemporalCalendarId cal = GetTemporalCalendarIdentifierWithISODefault(bag, scriptContext);
                bool hasEras = CalendarHasEras(cal);
                CalendarFieldBag fields;
                memset(&fields, 0, sizeof(fields));

                auto readOptPosInt = [&](const char16* name, size_t nameLen, bool* outHas, int32* outVal)
                {
                    PropertyId pid = scriptContext->GetOrAddPropertyIdTracked(name, static_cast<charcount_t>(nameLen));
                    Var val = JavascriptOperators::GetProperty(bag, pid, scriptContext);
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

                auto readOptTimeInt = [&](const char16* name, size_t nameLen, double* outVal)
                {
                    PropertyId pid = scriptContext->GetOrAddPropertyIdTracked(name, static_cast<charcount_t>(nameLen));
                    Var val = JavascriptOperators::GetProperty(bag, pid, scriptContext);
                    if (!JavascriptOperators::IsUndefined(val))
                    {
                        *outVal = ToIntegerWithTruncation(val, scriptContext, name);
                    }
                };

                readOptPosInt(_u("day"), 3, &fields.hasDay, &fields.day);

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
                readOptTimeInt(_u("hour"), 4, &hour);
                readOptTimeInt(_u("microsecond"), 11, &microsecond);
                readOptTimeInt(_u("millisecond"), 11, &millisecond);
                readOptTimeInt(_u("minute"), 6, &minute);

                readOptPosInt(_u("month"), 5, &fields.hasMonth, &fields.month);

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

                readOptTimeInt(_u("nanosecond"), 10, &nanosecond);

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

                readOptTimeInt(_u("second"), 6, &second);

                char tzId[128];
                {
                    PropertyId tzPid = scriptContext->GetOrAddPropertyIdTracked(_u("timeZone"), 8);
                    Var tzVal = JavascriptOperators::GetProperty(bag, tzPid, scriptContext);
                    if (JavascriptOperators::IsUndefined(tzVal))
                    {
                        ThrowTypeErrorMessage(scriptContext, _u("Temporal.ZonedDateTime property bag requires timeZone"));
                    }
                    ToTemporalTimeZoneIdentifier(tzVal, tzId, sizeof(tzId), scriptContext);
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

                TemporalDisambiguation disambiguation = TemporalDisambiguation::Compatible;
                TemporalOffsetOption offsetOption = TemporalOffsetOption::Reject;
                TemporalOverflow overflow = TemporalOverflow::Constrain;
                if (hasOptions)
                {
                    RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);
                    disambiguation = GetTemporalDisambiguationOption(options, scriptContext);
                    offsetOption = GetTemporalOffsetOption(options, TemporalOffsetOption::Reject, scriptContext);
                    overflow = GetTemporalOverflowOption(options, scriptContext);
                }

                IsoDateRecord date = CalendarDateFromFields(cal, fields, overflow, scriptContext);
                PlainTimeRecord time = RegulatePlainTime(
                    hour, minute, second, millisecond, microsecond, nanosecond, overflow, scriptContext);

                OffsetBehaviour ob = hasOffset ? OffsetBehaviour::Option : OffsetBehaviour::Wall;
                int64 knownOffsetNs = TemporalZonedDateTimeState::kUncachedOffsetNs;
                Int128 epochNs = InterpretISODateTimeOffsetWithKnownOffset(
                    tzId, date, time, ob, offsetNs, offsetOption, disambiguation, MatchBehaviour::Exact, &knownOffsetNs, scriptContext);

                ZonedDateTimeRecord out;
                out.epochNs = epochNs;
                out.calendarId = cal;
                out.knownOffsetNs = knownOffsetNs;
                size_t tzLen = strlen(tzId);
                js_memcpy_s(out.timeZoneId, sizeof(out.timeZoneId), tzId, tzLen + 1);
                return out;
            }

            // -----------------------------------------------------------------
            // Entry Point Implementations
            // -----------------------------------------------------------------
            Var EntryNowZonedDateTimeISO(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.Now.zonedDateTimeISO"));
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
                return CreateZonedDateTime(epochNs, tzId, TemporalCalendarId::Iso8601, scriptContext);
            }

            Var EntryZdtNewInstance(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.ZonedDateTime"));

                if (!(callInfo.Flags & CallFlags_New))
                {
                    JavascriptError::ThrowTypeError(
                        scriptContext,
                        JSERR_ClassConstructorCannotBeCalledWithoutNew,
                        _u("Temporal.ZonedDateTime"));
                }

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var newTarget = (callInfo.Flags & CallFlags_NewTarget) ? args.GetNewTarget() : function;
                Var epochArg = args.Info.Count > 1 ? args[1] : undefinedVar;
                Var tzArg = args.Info.Count > 2 ? args[2] : undefinedVar;
                Var calArg = args.Info.Count > 3 ? args[3] : undefinedVar;

                Int128 epochNs = ToEpochNanosecondsFromBigIntVar(epochArg, scriptContext);
                char tzId[128];
                ParseTimeZoneIdentifier(tzArg, tzId, sizeof(tzId), scriptContext);

                TemporalCalendarId cal = TemporalCalendarId::Iso8601;
                if (!JavascriptOperators::IsUndefined(calArg))
                {
                    cal = CanonicalizeCalendarVar(calArg, scriptContext);
                }

                return CreateZonedDateTimeWithNewTarget(epochNs, tzId, cal, newTarget, scriptContext);
            }

            Var EntryZdtFrom(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.ZonedDateTime.from"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var item = args.Info.Count > 1 ? args[1] : undefinedVar;
                Var optionsVar = args.Info.Count > 2 ? args[2] : undefinedVar;
                ZonedDateTimeRecord rec = ToTemporalZonedDateTimeRecord(item, optionsVar, true, scriptContext);
                return CreateZonedDateTime(rec.epochNs, rec.timeZoneId, rec.calendarId, scriptContext, rec.knownOffsetNs);
            }

            Var EntryZdtCompare(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.ZonedDateTime.compare"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var one = args.Info.Count > 1 ? args[1] : undefinedVar;
                Var two = args.Info.Count > 2 ? args[2] : undefinedVar;
                ZonedDateTimeRecord r1 = ToTemporalZonedDateTimeRecord(one, undefinedVar, false, scriptContext);
                ZonedDateTimeRecord r2 = ToTemporalZonedDateTimeRecord(two, undefinedVar, false, scriptContext);
                int32 cmp = (r1.epochNs < r2.epochNs) ? -1 : ((r1.epochNs > r2.epochNs) ? 1 : 0);
                return TaggedInt::ToVarUnchecked(cmp);
            }

            // -----------------------------------------------------------------
            // 28 Prototype Getters
            // -----------------------------------------------------------------
            Var EntryZdtGetTimeZoneId(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.ZonedDateTime.prototype.timeZoneId"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                TemporalZonedDateTimeState* state = RequireState<TemporalZonedDateTimeState>(
                    thisArg, TemporalKind::ZonedDateTime, scriptContext, _u("get Temporal.ZonedDateTime.prototype.timeZoneId"));
                JavascriptString* tzStr = state->GetTimeZoneIdString();
                if (tzStr->GetScriptContext() == scriptContext)
                {
                    return tzStr;
                }
                return JavascriptString::NewCopyBuffer(tzStr->GetString(), tzStr->GetLength(), scriptContext);
            }

            Var EntryZdtGetCalendarId(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.ZonedDateTime.prototype.calendarId"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                TemporalZonedDateTimeState* state = RequireState<TemporalZonedDateTimeState>(
                    thisArg, TemporalKind::ZonedDateTime, scriptContext, _u("get Temporal.ZonedDateTime.prototype.calendarId"));
                return CreateAsciiString(CalendarIdToAscii(state->GetCalendarId()), scriptContext);
            }

            Int128 GetOrComputeStateOffsetNanoseconds(
                TemporalZonedDateTimeState* state,
                const ZonedDateTimeRecord& rec,
                ScriptContext* scriptContext)
            {
                if (state->HasCachedOffsetNanoseconds())
                {
                    return static_cast<Int128>(state->GetCachedOffsetNanoseconds());
                }
                Int128 offNs = GetOffsetNanosecondsFor(rec.timeZoneId, rec.epochNs, scriptContext);
                state->SetCachedOffsetNanoseconds(static_cast<int64>(offNs));
                return offNs;
            }

            PlainDateTimeRecord GetLocalDateTimeFromOffset(
                Int128 epochNs,
                Int128 offsetNs,
                TemporalCalendarId cal)
            {
                int32 y = 0, m = 0, d = 0, h = 0, mi = 0, s = 0, ms = 0, us = 0, ns = 0;
                EpochNanosecondsToIsoDateTime(epochNs + offsetNs, &y, &m, &d, &h, &mi, &s, &ms, &us, &ns);
                PlainDateTimeRecord dt;
                dt.date.year = y;
                dt.date.month = static_cast<uint8>(m);
                dt.date.day = static_cast<uint8>(d);
                dt.time.hour = h;
                dt.time.minute = mi;
                dt.time.second = s;
                dt.time.millisecond = ms;
                dt.time.microsecond = us;
                dt.time.nanosecond = ns;
                dt.calendarId = cal;
                return dt;
            }

            PlainDateTimeRecord GetLocalDateTimeFromZdtState(
                TemporalZonedDateTimeState* state,
                const ZonedDateTimeRecord& rec,
                ScriptContext* scriptContext)
            {
                Int128 offNs = GetOrComputeStateOffsetNanoseconds(state, rec, scriptContext);
                return GetLocalDateTimeFromOffset(rec.epochNs, offNs, rec.calendarId);
            }

            CalendarDateRecord GetCalendarDateFromZdtThis(
                Var thisArg,
                ScriptContext* scriptContext,
                const char16* methodName)
            {
                TemporalZonedDateTimeState* state = RequireState<TemporalZonedDateTimeState>(
                    thisArg, TemporalKind::ZonedDateTime, scriptContext, methodName);
                ZonedDateTimeRecord rec;
                CopyZonedDateTimeRecord(state, &rec);
                PlainDateTimeRecord local = GetLocalDateTimeFromZdtState(state, rec, scriptContext);
                CalendarDateRecord calDate;
                CalendarIsoToDate(rec.calendarId, local.date, &calDate, scriptContext);
                return calDate;
            }

            PlainDateTimeRecord GetLocalDateTimeFromZdtThis(
                Var thisArg,
                ScriptContext* scriptContext,
                const char16* methodName)
            {
                TemporalZonedDateTimeState* state = RequireState<TemporalZonedDateTimeState>(
                    thisArg, TemporalKind::ZonedDateTime, scriptContext, methodName);
                ZonedDateTimeRecord rec;
                CopyZonedDateTimeRecord(state, &rec);
                return GetLocalDateTimeFromZdtState(state, rec, scriptContext);
            }

            Var EntryZdtGetEra(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.ZonedDateTime.prototype.era"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                CalendarDateRecord calDate = GetCalendarDateFromZdtThis(thisArg, scriptContext, _u("get Temporal.ZonedDateTime.prototype.era"));
                if (!calDate.hasEra)
                {
                    return scriptContext->GetLibrary()->GetUndefined();
                }
                return CreateAsciiString(calDate.era, scriptContext);
            }

            Var EntryZdtGetEraYear(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.ZonedDateTime.prototype.eraYear"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                CalendarDateRecord calDate = GetCalendarDateFromZdtThis(thisArg, scriptContext, _u("get Temporal.ZonedDateTime.prototype.eraYear"));
                if (!calDate.hasEra)
                {
                    return scriptContext->GetLibrary()->GetUndefined();
                }
                return JavascriptNumber::ToVar(calDate.eraYear, scriptContext);
            }

            Var EntryZdtGetYear(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.ZonedDateTime.prototype.year"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                PlainDateTimeRecord local = GetLocalDateTimeFromZdtThis(thisArg, scriptContext, _u("get Temporal.ZonedDateTime.prototype.year"));
                if (local.calendarId == TemporalCalendarId::Iso8601)
                {
                    return JavascriptNumber::ToVar(local.date.year, scriptContext);
                }
                CalendarDateRecord calDate;
                CalendarIsoToDate(local.calendarId, local.date, &calDate, scriptContext);
                return JavascriptNumber::ToVar(calDate.year, scriptContext);
            }

            Var EntryZdtGetMonth(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.ZonedDateTime.prototype.month"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                PlainDateTimeRecord local = GetLocalDateTimeFromZdtThis(thisArg, scriptContext, _u("get Temporal.ZonedDateTime.prototype.month"));
                if (local.calendarId == TemporalCalendarId::Iso8601)
                {
                    return TaggedInt::ToVarUnchecked(local.date.month);
                }
                CalendarDateRecord calDate;
                CalendarIsoToDate(local.calendarId, local.date, &calDate, scriptContext);
                return TaggedInt::ToVarUnchecked(calDate.month);
            }

            Var EntryZdtGetMonthCode(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.ZonedDateTime.prototype.monthCode"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                CalendarDateRecord calDate = GetCalendarDateFromZdtThis(thisArg, scriptContext, _u("get Temporal.ZonedDateTime.prototype.monthCode"));
                return CreateAsciiString(calDate.monthCode, scriptContext);
            }

            Var EntryZdtGetDay(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.ZonedDateTime.prototype.day"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                PlainDateTimeRecord local = GetLocalDateTimeFromZdtThis(thisArg, scriptContext, _u("get Temporal.ZonedDateTime.prototype.day"));
                if (local.calendarId == TemporalCalendarId::Iso8601)
                {
                    return TaggedInt::ToVarUnchecked(local.date.day);
                }
                CalendarDateRecord calDate;
                CalendarIsoToDate(local.calendarId, local.date, &calDate, scriptContext);
                return TaggedInt::ToVarUnchecked(calDate.day);
            }

            Var EntryZdtGetHour(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.ZonedDateTime.prototype.hour"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                PlainDateTimeRecord dt = GetLocalDateTimeFromZdtThis(thisArg, scriptContext, _u("get Temporal.ZonedDateTime.prototype.hour"));
                return TaggedInt::ToVarUnchecked(dt.time.hour);
            }

            Var EntryZdtGetMinute(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.ZonedDateTime.prototype.minute"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                PlainDateTimeRecord dt = GetLocalDateTimeFromZdtThis(thisArg, scriptContext, _u("get Temporal.ZonedDateTime.prototype.minute"));
                return TaggedInt::ToVarUnchecked(dt.time.minute);
            }

            Var EntryZdtGetSecond(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.ZonedDateTime.prototype.second"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                PlainDateTimeRecord dt = GetLocalDateTimeFromZdtThis(thisArg, scriptContext, _u("get Temporal.ZonedDateTime.prototype.second"));
                return TaggedInt::ToVarUnchecked(dt.time.second);
            }

            Var EntryZdtGetMillisecond(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.ZonedDateTime.prototype.millisecond"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                PlainDateTimeRecord dt = GetLocalDateTimeFromZdtThis(thisArg, scriptContext, _u("get Temporal.ZonedDateTime.prototype.millisecond"));
                return TaggedInt::ToVarUnchecked(dt.time.millisecond);
            }

            Var EntryZdtGetMicrosecond(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.ZonedDateTime.prototype.microsecond"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                PlainDateTimeRecord dt = GetLocalDateTimeFromZdtThis(thisArg, scriptContext, _u("get Temporal.ZonedDateTime.prototype.microsecond"));
                return TaggedInt::ToVarUnchecked(dt.time.microsecond);
            }

            Var EntryZdtGetNanosecond(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.ZonedDateTime.prototype.nanosecond"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                PlainDateTimeRecord dt = GetLocalDateTimeFromZdtThis(thisArg, scriptContext, _u("get Temporal.ZonedDateTime.prototype.nanosecond"));
                return TaggedInt::ToVarUnchecked(dt.time.nanosecond);
            }

            Var EntryZdtGetEpochMilliseconds(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.ZonedDateTime.prototype.epochMilliseconds"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                TemporalZonedDateTimeState* state = RequireState<TemporalZonedDateTimeState>(
                    thisArg, TemporalKind::ZonedDateTime, scriptContext, _u("get Temporal.ZonedDateTime.prototype.epochMilliseconds"));
                int64 ms = static_cast<int64>(FloorDiv128(state->GetEpochNanoseconds(), kNsPerMillisecond));
                return JavascriptNumber::ToVar(ms, scriptContext);
            }

            Var EntryZdtGetEpochNanoseconds(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.ZonedDateTime.prototype.epochNanoseconds"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                TemporalZonedDateTimeState* state = RequireState<TemporalZonedDateTimeState>(
                    thisArg, TemporalKind::ZonedDateTime, scriptContext, _u("get Temporal.ZonedDateTime.prototype.epochNanoseconds"));
                return Int128ToBigInt(state->GetEpochNanoseconds(), scriptContext);
            }

            Var EntryZdtGetDayOfWeek(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.ZonedDateTime.prototype.dayOfWeek"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                CalendarDateRecord calDate = GetCalendarDateFromZdtThis(thisArg, scriptContext, _u("get Temporal.ZonedDateTime.prototype.dayOfWeek"));
                return TaggedInt::ToVarUnchecked(calDate.dayOfWeek);
            }

            Var EntryZdtGetDayOfYear(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.ZonedDateTime.prototype.dayOfYear"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                CalendarDateRecord calDate = GetCalendarDateFromZdtThis(thisArg, scriptContext, _u("get Temporal.ZonedDateTime.prototype.dayOfYear"));
                return TaggedInt::ToVarUnchecked(calDate.dayOfYear);
            }

            Var EntryZdtGetWeekOfYear(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.ZonedDateTime.prototype.weekOfYear"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                CalendarDateRecord calDate = GetCalendarDateFromZdtThis(thisArg, scriptContext, _u("get Temporal.ZonedDateTime.prototype.weekOfYear"));
                if (!calDate.hasWeek)
                {
                    return scriptContext->GetLibrary()->GetUndefined();
                }
                return TaggedInt::ToVarUnchecked(calDate.weekOfYear);
            }

            Var EntryZdtGetYearOfWeek(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.ZonedDateTime.prototype.yearOfWeek"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                CalendarDateRecord calDate = GetCalendarDateFromZdtThis(thisArg, scriptContext, _u("get Temporal.ZonedDateTime.prototype.yearOfWeek"));
                if (!calDate.hasWeek)
                {
                    return scriptContext->GetLibrary()->GetUndefined();
                }
                return JavascriptNumber::ToVar(calDate.yearOfWeek, scriptContext);
            }

            Var EntryZdtGetHoursInDay(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.ZonedDateTime.prototype.hoursInDay"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                TemporalZonedDateTimeState* state = RequireState<TemporalZonedDateTimeState>(
                    thisArg, TemporalKind::ZonedDateTime, scriptContext, _u("get Temporal.ZonedDateTime.prototype.hoursInDay"));
                ZonedDateTimeRecord rec;
                CopyZonedDateTimeRecord(state, &rec);

                PlainDateTimeRecord local = GetLocalDateTimeFromZdtState(state, rec, scriptContext);
                IsoDateRecord tomorrow = AddDaysToIsoDate(local.date, 1);

                Int128 todayStart = GetStartOfDay(rec.timeZoneId, local.date, scriptContext);
                Int128 tomorrowStart = GetStartOfDay(rec.timeZoneId, tomorrow, scriptContext);
                Int128 diffNs = tomorrowStart - todayStart;
                if (diffNs <= 0)
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Non-positive day length in time zone"));
                }
                double hours = Int128DivToDouble(diffNs, static_cast<UInt128>(kNsPerHour));
                return JavascriptNumber::ToVarNoCheck(hours, scriptContext);
            }

            Var EntryZdtGetDaysInWeek(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.ZonedDateTime.prototype.daysInWeek"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                (void)RequireState<TemporalZonedDateTimeState>(
                    thisArg, TemporalKind::ZonedDateTime, scriptContext, _u("get Temporal.ZonedDateTime.prototype.daysInWeek"));
                return TaggedInt::ToVarUnchecked(7);
            }

            Var EntryZdtGetDaysInMonth(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.ZonedDateTime.prototype.daysInMonth"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                CalendarDateRecord calDate = GetCalendarDateFromZdtThis(thisArg, scriptContext, _u("get Temporal.ZonedDateTime.prototype.daysInMonth"));
                return TaggedInt::ToVarUnchecked(calDate.daysInMonth);
            }

            Var EntryZdtGetDaysInYear(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.ZonedDateTime.prototype.daysInYear"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                CalendarDateRecord calDate = GetCalendarDateFromZdtThis(thisArg, scriptContext, _u("get Temporal.ZonedDateTime.prototype.daysInYear"));
                return TaggedInt::ToVarUnchecked(calDate.daysInYear);
            }

            Var EntryZdtGetMonthsInYear(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.ZonedDateTime.prototype.monthsInYear"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                CalendarDateRecord calDate = GetCalendarDateFromZdtThis(thisArg, scriptContext, _u("get Temporal.ZonedDateTime.prototype.monthsInYear"));
                return TaggedInt::ToVarUnchecked(calDate.monthsInYear);
            }

            Var EntryZdtGetInLeapYear(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.ZonedDateTime.prototype.inLeapYear"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                CalendarDateRecord calDate = GetCalendarDateFromZdtThis(thisArg, scriptContext, _u("get Temporal.ZonedDateTime.prototype.inLeapYear"));
                return scriptContext->GetLibrary()->GetTrueOrFalse(calDate.inLeapYear);
            }

            Var EntryZdtGetOffsetNanoseconds(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.ZonedDateTime.prototype.offsetNanoseconds"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                TemporalZonedDateTimeState* state = RequireState<TemporalZonedDateTimeState>(
                    thisArg, TemporalKind::ZonedDateTime, scriptContext, _u("get Temporal.ZonedDateTime.prototype.offsetNanoseconds"));
                ZonedDateTimeRecord rec;
                CopyZonedDateTimeRecord(state, &rec);
                Int128 offNs = GetOrComputeStateOffsetNanoseconds(state, rec, scriptContext);
                return JavascriptNumber::ToVarNoCheck(NormalizeZero(static_cast<double>(static_cast<int64>(offNs))), scriptContext);
            }

            Var EntryZdtGetOffset(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.ZonedDateTime.prototype.offset"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                TemporalZonedDateTimeState* state = RequireState<TemporalZonedDateTimeState>(
                    thisArg, TemporalKind::ZonedDateTime, scriptContext, _u("get Temporal.ZonedDateTime.prototype.offset"));
                ZonedDateTimeRecord rec;
                CopyZonedDateTimeRecord(state, &rec);
                Int128 offNs = GetOrComputeStateOffsetNanoseconds(state, rec, scriptContext);
                char buf[32];
                FormatExactOffsetString(offNs, buf, sizeof(buf));
                return CreateAsciiString(buf, scriptContext);
            }

            // -----------------------------------------------------------------
            // 20 Prototype Methods
            // -----------------------------------------------------------------
            Var EntryZdtWith(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.ZonedDateTime.prototype.with"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                TemporalZonedDateTimeState* state = RequireState<TemporalZonedDateTimeState>(
                    thisArg, TemporalKind::ZonedDateTime, scriptContext, _u("Temporal.ZonedDateTime.prototype.with"));
                ZonedDateTimeRecord base;
                CopyZonedDateTimeRecord(state, &base);

                Var item = args.Info.Count > 1 ? args[1] : undefinedVar;
                Var optionsVar = args.Info.Count > 2 ? args[2] : undefinedVar;

                if (!JavascriptOperators::IsObject(item))
                {
                    ThrowTypeErrorMessage(scriptContext, _u("Temporal.ZonedDateTime.prototype.with requires an object"));
                }
                RejectTemporalLikeObject(item, scriptContext);

                RecyclableObject* bag = VarTo<RecyclableObject>(item);
                bool hasEras = CalendarHasEras(base.calendarId);
                CalendarFieldBag partialDate;
                memset(&partialDate, 0, sizeof(partialDate));
                bool anyDefined = false;

                auto readOptPosInt = [&](const char16* name, size_t nameLen, bool* outHas, int32* outVal)
                {
                    PropertyId pid = scriptContext->GetOrAddPropertyIdTracked(name, static_cast<charcount_t>(nameLen));
                    Var val = JavascriptOperators::GetProperty(bag, pid, scriptContext);
                    if (!JavascriptOperators::IsUndefined(val))
                    {
                        anyDefined = true;
                        double d = ToIntegerWithTruncation(val, scriptContext, name);
                        if (d < 1.0)
                        {
                            ThrowRangeErrorMessage(scriptContext, name);
                        }
                        *outHas = true;
                        *outVal = (d > 1000000.0) ? 1000000 : static_cast<int32>(d);
                    }
                };

                bool hasHour = false, hasMicrosecond = false, hasMillisecond = false, hasMinute = false;
                bool hasNanosecond = false, hasSecond = false;
                double hour = 0.0, microsecond = 0.0, millisecond = 0.0, minute = 0.0;
                double nanosecond = 0.0, second = 0.0;

                auto readOptTimeInt = [&](const char16* name, size_t nameLen, bool* outHas, double* outVal)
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

                // Exact alphabetical order: day, [era, eraYear], hour, microsecond, millisecond,
                // minute, month, monthCode, nanosecond, offset, second, year.
                readOptPosInt(_u("day"), 3, &partialDate.hasDay, &partialDate.day);

                if (hasEras)
                {
                    PropertyId eraPid = scriptContext->GetOrAddPropertyIdTracked(_u("era"), 3);
                    Var eraVal = JavascriptOperators::GetProperty(bag, eraPid, scriptContext);
                    if (!JavascriptOperators::IsUndefined(eraVal))
                    {
                        anyDefined = true;
                        partialDate.hasEra = true;
                        JavascriptString* eraStr = JavascriptConversion::ToString(eraVal, scriptContext);
                        ScopedAsciiString ascii;
                        if (ascii.Init(eraStr) && ascii.Length() < sizeof(partialDate.era))
                        {
                            partialDate.eraAsciiValid = true;
                            js_memcpy_s(partialDate.era, sizeof(partialDate.era), ascii.Data(), ascii.Length() + 1);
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
                        anyDefined = true;
                        partialDate.hasEraYear = true;
                        partialDate.eraYear = ToIntegerWithTruncation(eyVal, scriptContext, _u("eraYear"));
                    }
                }

                readOptTimeInt(_u("hour"), 4, &hasHour, &hour);
                readOptTimeInt(_u("microsecond"), 11, &hasMicrosecond, &microsecond);
                readOptTimeInt(_u("millisecond"), 11, &hasMillisecond, &millisecond);
                readOptTimeInt(_u("minute"), 6, &hasMinute, &minute);

                readOptPosInt(_u("month"), 5, &partialDate.hasMonth, &partialDate.month);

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
                        partialDate.hasMonthCode = true;
                        partialDate.monthCode = parsedMc;
                    }
                }

                readOptTimeInt(_u("nanosecond"), 10, &hasNanosecond, &nanosecond);

                bool hasOffset = false;
                Int128 customOffsetNs = 0;
                {
                    PropertyId offPid = scriptContext->GetOrAddPropertyIdTracked(_u("offset"), 6);
                    Var offVal = JavascriptOperators::GetProperty(bag, offPid, scriptContext);
                    if (!JavascriptOperators::IsUndefined(offVal))
                    {
                        anyDefined = true;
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
                        if (!ParseUtcOffsetNanoseconds(ascii.Data(), ascii.Length(), true, &customOffsetNs, nullptr))
                        {
                            ThrowRangeErrorMessage(scriptContext, _u("Invalid offset"));
                        }
                        hasOffset = true;
                    }
                }

                readOptTimeInt(_u("second"), 6, &hasSecond, &second);

                {
                    PropertyId yearPid = scriptContext->GetOrAddPropertyIdTracked(_u("year"), 4);
                    Var yearVal = JavascriptOperators::GetProperty(bag, yearPid, scriptContext);
                    if (!JavascriptOperators::IsUndefined(yearVal))
                    {
                        anyDefined = true;
                        partialDate.hasYear = true;
                        partialDate.year = ToIntegerWithTruncation(yearVal, scriptContext, _u("year"));
                    }
                }

                if (!anyDefined)
                {
                    ThrowTypeErrorMessage(scriptContext, _u("Temporal.ZonedDateTime.prototype.with requires at least one valid field"));
                }

                RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);
                TemporalDisambiguation disambiguation = GetTemporalDisambiguationOption(options, scriptContext);
                TemporalOffsetOption offsetOption = GetTemporalOffsetOption(options, TemporalOffsetOption::Prefer, scriptContext);
                TemporalOverflow overflow = GetTemporalOverflowOption(options, scriptContext);

                Int128 baseOffsetNs = (base.knownOffsetNs != TemporalZonedDateTimeState::kUncachedOffsetNs)
                    ? static_cast<Int128>(base.knownOffsetNs)
                    : GetOffsetNanosecondsFor(base.timeZoneId, base.epochNs, scriptContext);
                PlainDateTimeRecord baseDt;
                int32 by = 0, bm = 0, bd = 0, bh = 0, bmin = 0, bs = 0, bms = 0, bus = 0, bns = 0;
                EpochNanosecondsToIsoDateTime(base.epochNs + baseOffsetNs, &by, &bm, &bd, &bh, &bmin, &bs, &bms, &bus, &bns);
                baseDt.date.year = by;
                baseDt.date.month = static_cast<uint8>(bm);
                baseDt.date.day = static_cast<uint8>(bd);
                baseDt.time.hour = bh;
                baseDt.time.minute = bmin;
                baseDt.time.second = bs;
                baseDt.time.millisecond = bms;
                baseDt.time.microsecond = bus;
                baseDt.time.nanosecond = bns;
                baseDt.calendarId = base.calendarId;

                CalendarFieldBag baseFields = IsoDateToBaseCalendarFields(
                    base.calendarId, baseDt.date, CalendarResolveType::Date, scriptContext);
                CalendarFieldBag mergedFields = CalendarMergeFields(base.calendarId, baseFields, partialDate);
                IsoDateRecord newDate = CalendarDateFromFields(base.calendarId, mergedFields, overflow, scriptContext);

                PlainTimeRecord newTime = RegulatePlainTime(
                    hasHour ? hour : static_cast<double>(baseDt.time.hour),
                    hasMinute ? minute : static_cast<double>(baseDt.time.minute),
                    hasSecond ? second : static_cast<double>(baseDt.time.second),
                    hasMillisecond ? millisecond : static_cast<double>(baseDt.time.millisecond),
                    hasMicrosecond ? microsecond : static_cast<double>(baseDt.time.microsecond),
                    hasNanosecond ? nanosecond : static_cast<double>(baseDt.time.nanosecond),
                    overflow,
                    scriptContext);

                Int128 effectiveOffsetNs = hasOffset ? customOffsetNs : baseOffsetNs;
                int64 newKnownOffsetNs = TemporalZonedDateTimeState::kUncachedOffsetNs;
                Int128 newEpochNs = InterpretISODateTimeOffsetWithKnownOffset(
                    base.timeZoneId,
                    newDate,
                    newTime,
                    OffsetBehaviour::Option,
                    effectiveOffsetNs,
                    offsetOption,
                    disambiguation,
                    MatchBehaviour::Exact,
                    &newKnownOffsetNs,
                    scriptContext);

                return CreateZonedDateTime(newEpochNs, base.timeZoneId, base.calendarId, scriptContext, newKnownOffsetNs);
            }

            Var EntryZdtWithPlainTime(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.ZonedDateTime.prototype.withPlainTime"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                TemporalZonedDateTimeState* state = RequireState<TemporalZonedDateTimeState>(
                    thisArg, TemporalKind::ZonedDateTime, scriptContext, _u("Temporal.ZonedDateTime.prototype.withPlainTime"));
                ZonedDateTimeRecord base;
                CopyZonedDateTimeRecord(state, &base);

                Var ptArg = args.Info.Count > 1 ? args[1] : undefinedVar;
                PlainDateTimeRecord local = GetLocalDateTimeFromZdtState(state, base, scriptContext);

                Int128 newEpochNs = 0;
                if (JavascriptOperators::IsUndefined(ptArg))
                {
                    newEpochNs = GetStartOfDay(base.timeZoneId, local.date, scriptContext);
                }
                else
                {
                    PlainTimeRecord pt = ToTemporalPlainTimeRecord(ptArg, nullptr, false, scriptContext);
                    newEpochNs = GetEpochNanosecondsFor(
                        base.timeZoneId, local.date, pt, TemporalDisambiguation::Compatible, scriptContext);
                }
                return CreateZonedDateTime(newEpochNs, base.timeZoneId, base.calendarId, scriptContext);
            }

            Var EntryZdtWithTimeZone(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.ZonedDateTime.prototype.withTimeZone"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                TemporalZonedDateTimeState* state = RequireState<TemporalZonedDateTimeState>(
                    thisArg, TemporalKind::ZonedDateTime, scriptContext, _u("Temporal.ZonedDateTime.prototype.withTimeZone"));
                ZonedDateTimeRecord base;
                CopyZonedDateTimeRecord(state, &base);

                Var tzArg = args.Info.Count > 1 ? args[1] : undefinedVar;
                char newTzId[128];
                ToTemporalTimeZoneIdentifier(tzArg, newTzId, sizeof(newTzId), scriptContext);
                return CreateZonedDateTime(base.epochNs, newTzId, base.calendarId, scriptContext);
            }

            Var EntryZdtWithCalendar(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.ZonedDateTime.prototype.withCalendar"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                TemporalZonedDateTimeState* state = RequireState<TemporalZonedDateTimeState>(
                    thisArg, TemporalKind::ZonedDateTime, scriptContext, _u("Temporal.ZonedDateTime.prototype.withCalendar"));
                ZonedDateTimeRecord base;
                CopyZonedDateTimeRecord(state, &base);

                Var calArg = args.Info.Count > 1 ? args[1] : undefinedVar;
                TemporalCalendarId newCal = ToTemporalCalendarIdentifier(calArg, scriptContext);
                return CreateZonedDateTime(base.epochNs, base.timeZoneId, newCal, scriptContext, base.knownOffsetNs);
            }

            DynamicObject* AddOrSubtractZonedDateTime(
                Var thisArg,
                Var durationLike,
                Var optionsVar,
                bool isSubtract,
                ScriptContext* scriptContext,
                const char16* methodName)
            {
                TemporalZonedDateTimeState* state = RequireState<TemporalZonedDateTimeState>(
                    thisArg, TemporalKind::ZonedDateTime, scriptContext, methodName);
                ZonedDateTimeRecord base;
                CopyZonedDateTimeRecord(state, &base);

                ParsedDurationRecord dur;
                ToTemporalDurationRecord(durationLike, &dur, scriptContext);

                RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);
                TemporalOverflow overflow = GetTemporalOverflowOption(options, scriptContext);

                if (isSubtract)
                {
                    dur.years = NormalizeZero(-dur.years);
                    dur.months = NormalizeZero(-dur.months);
                    dur.weeks = NormalizeZero(-dur.weeks);
                    dur.days = NormalizeZero(-dur.days);
                    dur.hours = NormalizeZero(-dur.hours);
                    dur.minutes = NormalizeZero(-dur.minutes);
                    dur.seconds = NormalizeZero(-dur.seconds);
                    dur.milliseconds = NormalizeZero(-dur.milliseconds);
                    dur.microseconds = NormalizeZero(-dur.microseconds);
                    dur.nanoseconds = NormalizeZero(-dur.nanoseconds);
                    dur.totalTimeNs = -dur.totalTimeNs;
                }

                Int128 newEpochNs = AddZonedDateTime(
                    base.epochNs, base.timeZoneId, base.calendarId, dur, overflow, scriptContext);
                return CreateZonedDateTime(newEpochNs, base.timeZoneId, base.calendarId, scriptContext);
            }

            Var EntryZdtAdd(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.ZonedDateTime.prototype.add"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                Var durArg = args.Info.Count > 1 ? args[1] : undefinedVar;
                Var optsArg = args.Info.Count > 2 ? args[2] : undefinedVar;
                return AddOrSubtractZonedDateTime(thisArg, durArg, optsArg, false, scriptContext, _u("Temporal.ZonedDateTime.prototype.add"));
            }

            Var EntryZdtSubtract(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.ZonedDateTime.prototype.subtract"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                Var durArg = args.Info.Count > 1 ? args[1] : undefinedVar;
                Var optsArg = args.Info.Count > 2 ? args[2] : undefinedVar;
                return AddOrSubtractZonedDateTime(thisArg, durArg, optsArg, true, scriptContext, _u("Temporal.ZonedDateTime.prototype.subtract"));
            }

            DynamicObject* DifferenceTemporalZonedDateTime(
                Var thisArg,
                Var otherArg,
                Var optionsVar,
                bool isSince,
                ScriptContext* scriptContext,
                const char16* methodName)
            {
                TemporalZonedDateTimeState* state = RequireState<TemporalZonedDateTimeState>(
                    thisArg, TemporalKind::ZonedDateTime, scriptContext, methodName);
                ZonedDateTimeRecord z1;
                CopyZonedDateTimeRecord(state, &z1);

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                ZonedDateTimeRecord z2 = ToTemporalZonedDateTimeRecord(otherArg, undefinedVar, false, scriptContext);

                if (z1.calendarId != z2.calendarId)
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Cannot compute difference between ZonedDateTimes with different calendars"));
                }

                RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);
                DifferenceSettings settings = GetDifferenceSettings(
                    isSince,
                    options,
                    TemporalUnitGroup::DateTime,
                    TemporalUnit::Nanosecond,
                    TemporalUnit::Hour,
                    true,
                    scriptContext);

                if (UnitRank(settings.largestUnit) <= UnitRank(TemporalUnit::Day))
                {
                    if (!TimeZoneEquals(z1.timeZoneId, z2.timeZoneId, scriptContext))
                    {
                        ThrowRangeErrorMessage(
                            scriptContext,
                            _u("Cannot compute date-unit difference between ZonedDateTimes with different time zones"));
                    }
                }

                if (z1.epochNs == z2.epochNs)
                {
                    ParsedDurationRecord zero;
                    memset(&zero, 0, sizeof(zero));
                    return CreateDuration(zero, scriptContext);
                }

                UnroundedZdtDiff unrounded = DifferenceZonedDateTimeUnrounded(
                    z1.epochNs, z2.epochNs, z1.timeZoneId, z1.calendarId, settings.largestUnit, scriptContext);

                ParsedDurationRecord result = RoundZdtDifference(
                    unrounded,
                    z1.epochNs,
                    z2.epochNs,
                    z1.timeZoneId,
                    z1.calendarId,
                    settings.largestUnit,
                    settings.smallestUnit,
                    settings.roundingIncrement,
                    settings.roundingMode,
                    false,
                    scriptContext);

                if (isSince)
                {
                    result.years = NormalizeZero(-result.years);
                    result.months = NormalizeZero(-result.months);
                    result.weeks = NormalizeZero(-result.weeks);
                    result.days = NormalizeZero(-result.days);
                    result.hours = NormalizeZero(-result.hours);
                    result.minutes = NormalizeZero(-result.minutes);
                    result.seconds = NormalizeZero(-result.seconds);
                    result.milliseconds = NormalizeZero(-result.milliseconds);
                    result.microseconds = NormalizeZero(-result.microseconds);
                    result.nanoseconds = NormalizeZero(-result.nanoseconds);
                    result.totalTimeNs = -result.totalTimeNs;
                }

                return CreateDuration(result, scriptContext);
            }

            Var EntryZdtUntil(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.ZonedDateTime.prototype.until"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                Var otherArg = args.Info.Count > 1 ? args[1] : undefinedVar;
                Var optsArg = args.Info.Count > 2 ? args[2] : undefinedVar;
                return DifferenceTemporalZonedDateTime(thisArg, otherArg, optsArg, false, scriptContext, _u("Temporal.ZonedDateTime.prototype.until"));
            }

            Var EntryZdtSince(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.ZonedDateTime.prototype.since"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                Var otherArg = args.Info.Count > 1 ? args[1] : undefinedVar;
                Var optsArg = args.Info.Count > 2 ? args[2] : undefinedVar;
                return DifferenceTemporalZonedDateTime(thisArg, otherArg, optsArg, true, scriptContext, _u("Temporal.ZonedDateTime.prototype.since"));
            }

            Var EntryZdtRound(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.ZonedDateTime.prototype.round"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                TemporalZonedDateTimeState* state = RequireState<TemporalZonedDateTimeState>(
                    thisArg, TemporalKind::ZonedDateTime, scriptContext, _u("Temporal.ZonedDateTime.prototype.round"));
                ZonedDateTimeRecord base;
                CopyZonedDateTimeRecord(state, &base);

                Var roundTo = args.Info.Count > 1 ? args[1] : undefinedVar;
                if (JavascriptOperators::IsUndefined(roundTo))
                {
                    ThrowTypeErrorMessage(scriptContext, _u("Temporal.ZonedDateTime.prototype.round requires a roundTo argument"));
                }

                int64 roundingIncrement = 1;
                TemporalRoundingMode roundingMode = TemporalRoundingMode::HalfExpand;
                TemporalUnit smallestUnit = TemporalUnit::Unset;

                if (VarIs<JavascriptString>(roundTo))
                {
                    smallestUnit = ParseTemporalUnitString(
                        VarTo<JavascriptString>(roundTo), TemporalUnitGroup::Time, false, true);
                    if (smallestUnit == TemporalUnit::Unset)
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("smallestUnit"));
                    }
                }
                else
                {
                    RecyclableObject* options = GetOptionsObject(roundTo, scriptContext);
                    // Exact alphabetical read order: roundingIncrement, roundingMode, smallestUnit.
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

                int64 dividend = 1;
                bool inclusive = false;
                switch (smallestUnit)
                {
                case TemporalUnit::Day: dividend = 1; inclusive = true; break;
                case TemporalUnit::Hour: dividend = 24; break;
                case TemporalUnit::Minute: dividend = 60; break;
                case TemporalUnit::Second: dividend = 60; break;
                case TemporalUnit::Millisecond: dividend = 1000; break;
                case TemporalUnit::Microsecond: dividend = 1000; break;
                case TemporalUnit::Nanosecond: dividend = 1000; break;
                default:
                    ThrowRangeErrorMessage(scriptContext, _u("smallestUnit"));
                }
                ValidateTemporalRoundingIncrement(roundingIncrement, dividend, inclusive, scriptContext);

                if (smallestUnit == TemporalUnit::Nanosecond && roundingIncrement == 1)
                {
                    return CreateZonedDateTime(base.epochNs, base.timeZoneId, base.calendarId, scriptContext, base.knownOffsetNs);
                }

                Int128 origOffsetNs = (base.knownOffsetNs != TemporalZonedDateTimeState::kUncachedOffsetNs)
                    ? static_cast<Int128>(base.knownOffsetNs)
                    : GetOffsetNanosecondsFor(base.timeZoneId, base.epochNs, scriptContext);
                PlainDateTimeRecord local;
                int32 y = 0, mo = 0, da = 0, h = 0, mi = 0, s = 0, ms = 0, us = 0, ns = 0;
                EpochNanosecondsToIsoDateTime(base.epochNs + origOffsetNs, &y, &mo, &da, &h, &mi, &s, &ms, &us, &ns);
                local.date.year = y;
                local.date.month = static_cast<uint8>(mo);
                local.date.day = static_cast<uint8>(da);
                local.time.hour = h;
                local.time.minute = mi;
                local.time.second = s;
                local.time.millisecond = ms;
                local.time.microsecond = us;
                local.time.nanosecond = ns;
                local.calendarId = base.calendarId;

                if (smallestUnit == TemporalUnit::Day)
                {
                    IsoDateRecord tomorrow = AddDaysToIsoDate(local.date, 1);
                    Int128 startNs = GetStartOfDay(base.timeZoneId, local.date, scriptContext);
                    Int128 endNs = GetStartOfDay(base.timeZoneId, tomorrow, scriptContext);
                    Int128 dayLengthNs = endNs - startNs;
                    if (dayLengthNs <= 0)
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("Non-positive day length in time zone"));
                    }

                    Int128 nsSinceStart = base.epochNs - startNs;
                    Int128 denomNs = dayLengthNs;
                    if (nsSinceStart >= dayLengthNs)
                    {
                        // Backward shift crossed midnight (e.g. Antarctica/Casey 2010-03-04):
                        // round strictly between startNs (startOfDay(today)) and endNs (startOfDay(tomorrow))
                        // using the later occurrence of tomorrow's midnight as span denominator.
                        PlainTimeRecord midnight = { 0, 0, 0, 0, 0, 0 };
                        Int128 tomCands[2];
                        int tomCount = 0;
                        Int128 tOffF = 0, tOffL = 0;
                        GetPossibleEpochNanoseconds(
                            base.timeZoneId, tomorrow, midnight, tomCands, &tomCount, &tOffF, &tOffL, scriptContext);
                        if (tomCount == 2 && tomCands[1] > base.epochNs)
                        {
                            denomNs = tomCands[1] - startNs;
                        }
                        else
                        {
                            nsSinceStart = PlainTimeToNanoseconds(local.time);
                            denomNs = kNsPerDay;
                        }
                    }
                    Int128 roundedOffset = RoundNumberToIncrementAsIfPositive(
                        nsSinceStart, static_cast<UInt128>(denomNs), roundingMode);
                    Int128 resultNs = (roundedOffset == 0) ? startNs : endNs;
                    if (!IsValidEpochNanoseconds(resultNs))
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("Rounded ZonedDateTime is out of range"));
                    }
                    return CreateZonedDateTime(resultNs, base.timeZoneId, base.calendarId, scriptContext);
                }

                // Sub-day rounding: round wall-clock PlainDateTime and re-resolve with original offset preferred.
                PlainDateTimeRecord roundedDt = RoundIsoDateTime(
                    local, roundingIncrement, smallestUnit, roundingMode, scriptContext);
                int64 resultOffsetNs = TemporalZonedDateTimeState::kUncachedOffsetNs;
                Int128 resultNs = InterpretISODateTimeOffsetWithKnownOffset(
                    base.timeZoneId,
                    roundedDt.date,
                    roundedDt.time,
                    OffsetBehaviour::Option,
                    origOffsetNs,
                    TemporalOffsetOption::Prefer,
                    TemporalDisambiguation::Compatible,
                    MatchBehaviour::Exact,
                    &resultOffsetNs,
                    scriptContext);
                return CreateZonedDateTime(resultNs, base.timeZoneId, base.calendarId, scriptContext, resultOffsetNs);
            }

            Var EntryZdtEquals(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.ZonedDateTime.prototype.equals"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                TemporalZonedDateTimeState* state = RequireState<TemporalZonedDateTimeState>(
                    thisArg, TemporalKind::ZonedDateTime, scriptContext, _u("Temporal.ZonedDateTime.prototype.equals"));
                ZonedDateTimeRecord z1;
                CopyZonedDateTimeRecord(state, &z1);

                Var otherArg = args.Info.Count > 1 ? args[1] : undefinedVar;
                ZonedDateTimeRecord z2 = ToTemporalZonedDateTimeRecord(otherArg, undefinedVar, false, scriptContext);

                bool eq = (z1.epochNs == z2.epochNs) &&
                    (z1.calendarId == z2.calendarId) &&
                    TimeZoneEquals(z1.timeZoneId, z2.timeZoneId, scriptContext);
                return scriptContext->GetLibrary()->GetTrueOrFalse(eq);
            }

            Var EntryZdtToString(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.ZonedDateTime.prototype.toString"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                TemporalZonedDateTimeState* state = RequireState<TemporalZonedDateTimeState>(
                    thisArg, TemporalKind::ZonedDateTime, scriptContext, _u("Temporal.ZonedDateTime.prototype.toString"));
                ZonedDateTimeRecord base;
                CopyZonedDateTimeRecord(state, &base);

                Var optsArg = args.Info.Count > 1 ? args[1] : undefinedVar;
                RecyclableObject* options = GetOptionsObject(optsArg, scriptContext);

                // Exact alphabetical option read order:
                // calendarName, fractionalSecondDigits, offset, roundingMode, smallestUnit, timeZoneName.
                CalendarDisplayMode calMode = GetTemporalCalendarNameOption(options, scriptContext);
                int32 digits = GetTemporalFractionalSecondDigitOption(options, scriptContext);
                TemporalShowOffset showOffset = GetTemporalShowOffsetOption(options, scriptContext);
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
                TemporalShowTimeZoneName showTzName = GetTemporalShowTimeZoneNameOption(options, scriptContext);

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
                UInt128 incNs = static_cast<UInt128>(prec.increment) *
                    static_cast<UInt128>(UnitToNanoseconds(prec.unit));
                Int128 roundedEpochNs = (incNs == 1)
                    ? base.epochNs
                    : RoundNumberToIncrementAsIfPositive(base.epochNs, incNs, roundingMode);

                Int128 offNs = 0;
                if (roundedEpochNs == base.epochNs &&
                    base.knownOffsetNs != TemporalZonedDateTimeState::kUncachedOffsetNs)
                {
                    offNs = static_cast<Int128>(base.knownOffsetNs);
                }
                else
                {
                    offNs = GetOffsetNanosecondsFor(base.timeZoneId, roundedEpochNs, scriptContext);
                    if (roundedEpochNs == base.epochNs)
                    {
                        TemporalZonedDateTimeState* freshState = TryGetState<TemporalZonedDateTimeState>(
                            thisArg, TemporalKind::ZonedDateTime);
                        if (freshState != nullptr)
                        {
                            freshState->SetCachedOffsetNanoseconds(static_cast<int64>(offNs));
                        }
                    }
                }

                return FormatZonedDateTimeISOStringWithOffset(
                    roundedEpochNs,
                    offNs,
                    base.timeZoneId,
                    base.calendarId,
                    prec.precision,
                    showOffset,
                    showTzName,
                    calMode,
                    scriptContext);
            }

            Var EntryZdtToLocaleString(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.ZonedDateTime.prototype.toLocaleString"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                TemporalZonedDateTimeState* state = RequireState<TemporalZonedDateTimeState>(
                    thisArg, TemporalKind::ZonedDateTime, scriptContext, _u("Temporal.ZonedDateTime.prototype.toLocaleString"));
                ZonedDateTimeRecord base;
                CopyZonedDateTimeRecord(state, &base);

#ifdef INTL_ICU
                if (scriptContext->IsIntlEnabled())
                {
                    Var locales = args.Info.Count > 1 ? args[1] : undefinedVar;
                    Var options = args.Info.Count > 2 ? args[2] : undefinedVar;
                    IntlDateTimeFormat::TemporalFormatInput input = {};
                    input.kind = IntlDateTimeFormat::TemporalFormatKind::ZonedDateTime;
                    input.epochMs = static_cast<double>(FloorDiv128(base.epochNs, kNsPerMillisecond));
                    input.calendarId = CalendarIdToAscii(base.calendarId);
                    size_t tzLen = strlen(base.timeZoneId);
                    if (tzLen < sizeof(input.timeZoneId))
                    {
                        js_memcpy_s(input.timeZoneId, sizeof(input.timeZoneId), base.timeZoneId, tzLen + 1);
                    }
                    return IntlDateTimeFormat::FormatTemporalToLocaleString(
                        input, locales, options, scriptContext);
                }
#endif
                return FormatZonedDateTimeISOString(
                    base.epochNs,
                    base.timeZoneId,
                    base.calendarId,
                    kPrecisionAuto,
                    TemporalShowOffset::Auto,
                    TemporalShowTimeZoneName::Auto,
                    CalendarDisplayMode::Auto,
                    scriptContext);
            }

            Var EntryZdtToJSON(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.ZonedDateTime.prototype.toJSON"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                TemporalZonedDateTimeState* state = RequireState<TemporalZonedDateTimeState>(
                    thisArg, TemporalKind::ZonedDateTime, scriptContext, _u("Temporal.ZonedDateTime.prototype.toJSON"));
                ZonedDateTimeRecord base;
                CopyZonedDateTimeRecord(state, &base);
                Int128 offNs = GetOrComputeStateOffsetNanoseconds(state, base, scriptContext);

                return FormatZonedDateTimeISOStringWithOffset(
                    base.epochNs,
                    offNs,
                    base.timeZoneId,
                    base.calendarId,
                    kPrecisionAuto,
                    TemporalShowOffset::Auto,
                    TemporalShowTimeZoneName::Auto,
                    CalendarDisplayMode::Auto,
                    scriptContext);
            }

            Var EntryZdtValueOf(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.ZonedDateTime.prototype.valueOf"));
                Assert(!(callInfo.Flags & CallFlags_New));

                ThrowTypeErrorMessage(scriptContext, _u("Cannot convert Temporal.ZonedDateTime to primitive value"));
            }

            Var EntryZdtStartOfDay(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.ZonedDateTime.prototype.startOfDay"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                TemporalZonedDateTimeState* state = RequireState<TemporalZonedDateTimeState>(
                    thisArg, TemporalKind::ZonedDateTime, scriptContext, _u("Temporal.ZonedDateTime.prototype.startOfDay"));
                ZonedDateTimeRecord base;
                CopyZonedDateTimeRecord(state, &base);

                PlainDateTimeRecord local = GetLocalDateTimeFromZdtState(state, base, scriptContext);
                Int128 startNs = GetStartOfDay(base.timeZoneId, local.date, scriptContext);
                return CreateZonedDateTime(startNs, base.timeZoneId, base.calendarId, scriptContext);
            }

            Var EntryZdtGetTimeZoneTransition(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.ZonedDateTime.prototype.getTimeZoneTransition"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                TemporalZonedDateTimeState* state = RequireState<TemporalZonedDateTimeState>(
                    thisArg, TemporalKind::ZonedDateTime, scriptContext, _u("Temporal.ZonedDateTime.prototype.getTimeZoneTransition"));
                ZonedDateTimeRecord base;
                CopyZonedDateTimeRecord(state, &base);

                Var dirParam = args.Info.Count > 1 ? args[1] : undefinedVar;
                if (JavascriptOperators::IsUndefined(dirParam))
                {
                    ThrowTypeErrorMessage(
                        scriptContext,
                        _u("Temporal.ZonedDateTime.prototype.getTimeZoneTransition requires a direction argument"));
                }

                bool isNext = false;
                if (VarIs<JavascriptString>(dirParam))
                {
                    JavascriptString* str = VarTo<JavascriptString>(dirParam);
                    if (str->GetLength() == 4 && memcmp(str->GetString(), _u("next"), 4 * sizeof(char16)) == 0)
                    {
                        isNext = true;
                    }
                    else if (str->GetLength() == 8 && memcmp(str->GetString(), _u("previous"), 8 * sizeof(char16)) == 0)
                    {
                        isNext = false;
                    }
                    else
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("direction"));
                    }
                }
                else
                {
                    RecyclableObject* options = GetOptionsObject(dirParam, scriptContext);
                    static const char16* const kDirections[] = { _u("next"), _u("previous") };
                    size_t idx = 0;
                    if (!GetStringOption(options, _u("direction"), kDirections, _countof(kDirections), &idx, scriptContext))
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("direction"));
                    }
                    isNext = (idx == 0);
                }

                Int128 trNs = 0;
                if (!GetNamedTimeZoneTransition(base.timeZoneId, base.epochNs, isNext, &trNs, scriptContext))
                {
                    return scriptContext->GetLibrary()->GetNull();
                }
                return CreateZonedDateTime(trNs, base.timeZoneId, base.calendarId, scriptContext);
            }

            Var EntryZdtToInstant(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.ZonedDateTime.prototype.toInstant"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                TemporalZonedDateTimeState* state = RequireState<TemporalZonedDateTimeState>(
                    thisArg, TemporalKind::ZonedDateTime, scriptContext, _u("Temporal.ZonedDateTime.prototype.toInstant"));
                return CreateInstant(state->GetEpochNanoseconds(), scriptContext);
            }

            Var EntryZdtToPlainDate(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.ZonedDateTime.prototype.toPlainDate"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                PlainDateTimeRecord local = GetLocalDateTimeFromZdtThis(
                    thisArg, scriptContext, _u("Temporal.ZonedDateTime.prototype.toPlainDate"));
                return CreatePlainDate(local.date, local.calendarId, scriptContext);
            }

            Var EntryZdtToPlainTime(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.ZonedDateTime.prototype.toPlainTime"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                PlainDateTimeRecord local = GetLocalDateTimeFromZdtThis(
                    thisArg, scriptContext, _u("Temporal.ZonedDateTime.prototype.toPlainTime"));
                return CreatePlainTime(local.time, scriptContext);
            }

            Var EntryZdtToPlainDateTime(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.ZonedDateTime.prototype.toPlainDateTime"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                PlainDateTimeRecord local = GetLocalDateTimeFromZdtThis(
                    thisArg, scriptContext, _u("Temporal.ZonedDateTime.prototype.toPlainDateTime"));
                return CreatePlainDateTime(local, scriptContext);
            }
        } // namespace

        // ---------------------------------------------------------------------
        // Public Exported Helpers & Initializers
        // ---------------------------------------------------------------------
        void InitializeNowZonedDateTime(JavascriptLibrary* library, DynamicObject* nowObject)
        {
            Assert(library != nullptr && nowObject != nullptr);
            AddTemporalMethod(library, nowObject, _u("zonedDateTimeISO"), &gNowZonedDateTimeISOInfo, 0);
        }

        void InitializeZonedDateTime(JavascriptLibrary* library, DynamicObject* temporalObject)
        {
            Assert(library != nullptr && temporalObject != nullptr);

            RuntimeFunction* ctor = nullptr;
            DynamicObject* proto = RegisterTemporalClass(
                library,
                temporalObject,
                _u("ZonedDateTime"),
                &gZdtNewInstanceInfo,
                2,
                _u("Temporal.ZonedDateTime"),
                nullptr,
                &ctor);
            library->SetTemporalZonedDateTimePrototype(proto);

            AddTemporalMethod(library, ctor, _u("from"), &gZdtFromInfo, 1);
            AddTemporalMethod(library, ctor, _u("compare"), &gZdtCompareInfo, 2);

            // 28 Prototype Getters
            AddTemporalGetter(library, proto, _u("timeZoneId"), &gZdtGetTimeZoneIdInfo);
            AddTemporalGetter(library, proto, _u("calendarId"), &gZdtGetCalendarIdInfo);
            AddTemporalGetter(library, proto, _u("era"), &gZdtGetEraInfo);
            AddTemporalGetter(library, proto, _u("eraYear"), &gZdtGetEraYearInfo);
            AddTemporalGetter(library, proto, _u("year"), &gZdtGetYearInfo);
            AddTemporalGetter(library, proto, _u("month"), &gZdtGetMonthInfo);
            AddTemporalGetter(library, proto, _u("monthCode"), &gZdtGetMonthCodeInfo);
            AddTemporalGetter(library, proto, _u("day"), &gZdtGetDayInfo);
            AddTemporalGetter(library, proto, _u("hour"), &gZdtGetHourInfo);
            AddTemporalGetter(library, proto, _u("minute"), &gZdtGetMinuteInfo);
            AddTemporalGetter(library, proto, _u("second"), &gZdtGetSecondInfo);
            AddTemporalGetter(library, proto, _u("millisecond"), &gZdtGetMillisecondInfo);
            AddTemporalGetter(library, proto, _u("microsecond"), &gZdtGetMicrosecondInfo);
            AddTemporalGetter(library, proto, _u("nanosecond"), &gZdtGetNanosecondInfo);
            AddTemporalGetter(library, proto, _u("epochMilliseconds"), &gZdtGetEpochMillisecondsInfo);
            AddTemporalGetter(library, proto, _u("epochNanoseconds"), &gZdtGetEpochNanosecondsInfo);
            AddTemporalGetter(library, proto, _u("dayOfWeek"), &gZdtGetDayOfWeekInfo);
            AddTemporalGetter(library, proto, _u("dayOfYear"), &gZdtGetDayOfYearInfo);
            AddTemporalGetter(library, proto, _u("weekOfYear"), &gZdtGetWeekOfYearInfo);
            AddTemporalGetter(library, proto, _u("yearOfWeek"), &gZdtGetYearOfWeekInfo);
            AddTemporalGetter(library, proto, _u("hoursInDay"), &gZdtGetHoursInDayInfo);
            AddTemporalGetter(library, proto, _u("daysInWeek"), &gZdtGetDaysInWeekInfo);
            AddTemporalGetter(library, proto, _u("daysInMonth"), &gZdtGetDaysInMonthInfo);
            AddTemporalGetter(library, proto, _u("daysInYear"), &gZdtGetDaysInYearInfo);
            AddTemporalGetter(library, proto, _u("monthsInYear"), &gZdtGetMonthsInYearInfo);
            AddTemporalGetter(library, proto, _u("inLeapYear"), &gZdtGetInLeapYearInfo);
            AddTemporalGetter(library, proto, _u("offsetNanoseconds"), &gZdtGetOffsetNanosecondsInfo);
            AddTemporalGetter(library, proto, _u("offset"), &gZdtGetOffsetInfo);

            // 20 Prototype Methods
            AddTemporalMethod(library, proto, _u("with"), &gZdtWithInfo, 1);
            AddTemporalMethod(library, proto, _u("withPlainTime"), &gZdtWithPlainTimeInfo, 0);
            AddTemporalMethod(library, proto, _u("withTimeZone"), &gZdtWithTimeZoneInfo, 1);
            AddTemporalMethod(library, proto, _u("withCalendar"), &gZdtWithCalendarInfo, 1);
            AddTemporalMethod(library, proto, _u("add"), &gZdtAddInfo, 1);
            AddTemporalMethod(library, proto, _u("subtract"), &gZdtSubtractInfo, 1);
            AddTemporalMethod(library, proto, _u("until"), &gZdtUntilInfo, 1);
            AddTemporalMethod(library, proto, _u("since"), &gZdtSinceInfo, 1);
            AddTemporalMethod(library, proto, _u("round"), &gZdtRoundInfo, 1);
            AddTemporalMethod(library, proto, _u("equals"), &gZdtEqualsInfo, 1);
            AddTemporalMethod(library, proto, _u("toString"), &gZdtToStringInfo, 0);
            AddTemporalMethod(library, proto, _u("toLocaleString"), &gZdtToLocaleStringInfo, 0);
            AddTemporalMethod(library, proto, _u("toJSON"), &gZdtToJSONInfo, 0);
            AddTemporalMethod(library, proto, _u("valueOf"), &gZdtValueOfInfo, 0);
            AddTemporalMethod(library, proto, _u("startOfDay"), &gZdtStartOfDayInfo, 0);
            AddTemporalMethod(library, proto, _u("getTimeZoneTransition"), &gZdtGetTimeZoneTransitionInfo, 1);
            AddTemporalMethod(library, proto, _u("toInstant"), &gZdtToInstantInfo, 0);
            AddTemporalMethod(library, proto, _u("toPlainDate"), &gZdtToPlainDateInfo, 0);
            AddTemporalMethod(library, proto, _u("toPlainTime"), &gZdtToPlainTimeInfo, 0);
            AddTemporalMethod(library, proto, _u("toPlainDateTime"), &gZdtToPlainDateTimeInfo, 0);

            proto->SetHasNoEnumerableProperties(true);
        }

        DynamicObject* CreateZonedDateTime(
            Int128 epochNs,
            const char* tzId,
            TemporalCalendarId cal,
            ScriptContext* scriptContext,
            int64 precomputedOffsetNs)
        {
            Assert(scriptContext != nullptr && tzId != nullptr);
            Assert(IsValidEpochNanoseconds(epochNs));

            JavascriptLibrary* library = scriptContext->GetLibrary();
            library->EnsureTemporalObjectReady();
            DynamicObject* proto = library->GetTemporalZonedDateTimePrototype();
            Assert(proto != nullptr);

            JavascriptString* tzStr = CreateAsciiString(tzId, scriptContext);
            DynamicObject* obj = library->CreateObject(proto);
            TemporalZonedDateTimeState* state = TemporalZonedDateTimeState::New(
                scriptContext->GetRecycler(), epochNs, tzStr, cal, precomputedOffsetNs);
            BOOL attached = SetState(obj, state);
            AssertOrFailFast(attached != FALSE);
            return obj;
        }

        DynamicObject* CreateZonedDateTimeWithNewTarget(
            Int128 epochNs,
            const char* tzId,
            TemporalCalendarId cal,
            Var newTarget,
            ScriptContext* scriptContext,
            int64 precomputedOffsetNs)
        {
            Assert(scriptContext != nullptr && tzId != nullptr);
            Assert(IsValidEpochNanoseconds(epochNs));

            DynamicObject* obj = OrdinaryCreateFromConstructor(
                newTarget,
                scriptContext,
                &JavascriptLibrary::GetTemporalZonedDateTimePrototype);
            JavascriptString* tzStr = CreateAsciiString(tzId, scriptContext);
            TemporalZonedDateTimeState* state = TemporalZonedDateTimeState::New(
                scriptContext->GetRecycler(), epochNs, tzStr, cal, precomputedOffsetNs);
            BOOL attached = SetState(obj, state);
            AssertOrFailFast(attached != FALSE);
            return obj;
        }

        bool TryGetZonedDateTime(Var val, ZonedDateTimeRecord* outRec)
        {
            TemporalZonedDateTimeState* state = TryGetState<TemporalZonedDateTimeState>(
                val, TemporalKind::ZonedDateTime);
            if (state == nullptr)
            {
                return false;
            }
            if (outRec != nullptr)
            {
                CopyZonedDateTimeRecord(state, outRec);
            }
            return true;
        }

        bool TryGetZonedDateTimeTimeZone(Var val, char* outId, size_t outCap)
        {
            TemporalZonedDateTimeState* state = TryGetState<TemporalZonedDateTimeState>(
                val, TemporalKind::ZonedDateTime);
            if (state == nullptr || outId == nullptr || outCap == 0)
            {
                return false;
            }
            JavascriptString* tzStr = state->GetTimeZoneIdString();
            Assert(tzStr != nullptr);
            size_t len = static_cast<size_t>(tzStr->GetLength());
            if (len >= outCap)
            {
                return false;
            }
            const char16* chars = tzStr->GetString();
            for (size_t i = 0; i < len; ++i)
            {
                outId[i] = static_cast<char>(chars[i] & 0x7F);
            }
            outId[len] = '\0';
            return true;
        }

        Int128 GetOffsetNanosecondsFor(const char* tzId, Int128 epochNs, ScriptContext* scriptContext)
        {
            Assert(tzId != nullptr);
            if (IsOffsetTimeZoneId(tzId))
            {
                Int128 off = 0;
                (void)ParseUtcOffsetNanoseconds(tzId, strlen(tzId), false, &off, nullptr);
                return off;
            }
            if (IsUtcAlias(tzId, strlen(tzId)))
            {
                return 0;
            }

#ifdef INTL_ICU
            if (scriptContext != nullptr && scriptContext->IsIntlEnabled())
            {
                UCalendar* cal = BorrowIcuCalendarForTimeZone(tzId, scriptContext);
                if (cal != nullptr)
                {
                    Int128 off = 0;
                    if (GetIcuOffsetAtEpochMs(
                            cal, static_cast<double>(FloorDiv128(epochNs, kNsPerMillisecond)), &off, scriptContext))
                    {
                        return off;
                    }
                }
            }
#else
            (void)epochNs;
            (void)scriptContext;
#endif
            return 0;
        }

        PlainDateTimeRecord GetZonedDateTimeLocalIsoDateTime(
            Int128 epochNs,
            const char* tzId,
            TemporalCalendarId cal,
            ScriptContext* scriptContext)
        {
            Int128 offsetNs = GetOffsetNanosecondsFor(tzId, epochNs, scriptContext);
            int32 y = 0, m = 0, d = 0, h = 0, mi = 0, s = 0, ms = 0, us = 0, ns = 0;
            EpochNanosecondsToIsoDateTime(epochNs + offsetNs, &y, &m, &d, &h, &mi, &s, &ms, &us, &ns);
            PlainDateTimeRecord dt;
            dt.date.year = y;
            dt.date.month = static_cast<uint8>(m);
            dt.date.day = static_cast<uint8>(d);
            dt.time.hour = h;
            dt.time.minute = mi;
            dt.time.second = s;
            dt.time.millisecond = ms;
            dt.time.microsecond = us;
            dt.time.nanosecond = ns;
            dt.calendarId = cal;
            return dt;
        }

        Int128 GetEpochNanosecondsFor(
            const char* tzId,
            const IsoDateRecord& date,
            const PlainTimeRecord& time,
            TemporalDisambiguation disambiguation,
            ScriptContext* scriptContext)
        {
            if (!IsIsoDateTimeWithinLimits(date, time))
            {
                ThrowRangeErrorMessage(scriptContext, _u("ISO date-time is outside representable Temporal limits"));
            }
            Int128 cands[2];
            int count = 0;
            Int128 offF = 0, offL = 0;
            GetPossibleEpochNanoseconds(tzId, date, time, cands, &count, &offF, &offL, scriptContext);
            return DisambiguatePossibleEpochNanoseconds(
                tzId, date, time, cands, count, offF, offL, disambiguation, scriptContext);
        }

        Int128 GetStartOfDay(
            const char* tzId,
            const IsoDateRecord& date,
            ScriptContext* scriptContext)
        {
            PlainTimeRecord midnight = { 0, 0, 0, 0, 0, 0 };
            Int128 cands[2];
            int count = 0;
            Int128 offF = 0, offL = 0;
            GetPossibleEpochNanoseconds(tzId, date, midnight, cands, &count, &offF, &offL, scriptContext);

            Int128 result = 0;
            if (count > 0)
            {
                result = cands[0];
            }
            else
            {
                // Midnight falls in a forward transition gap (e.g. America/Sao_Paulo, America/Toronto 1919, Pacific/Apia).
                Int128 midnightUtcNs = GetUTCEpochNanoseconds(date.year, date.month, date.day, 0, 0, 0, 0, 0, 0);
                Int128 searchNs = midnightUtcNs - offL;
                bool found = false;
                for (int iter = 0; iter < 16; ++iter)
                {
                    Int128 trNs = 0;
                    if (!GetNamedTimeZoneTransition(tzId, searchNs, true, &trNs, scriptContext))
                    {
                        break;
                    }
                    PlainDateTimeRecord trDt = GetZonedDateTimeLocalIsoDateTime(
                        trNs, tzId, TemporalCalendarId::Iso8601, scriptContext);
                    if (CompareIsoDates(trDt.date, date) >= 0)
                    {
                        result = trNs;
                        found = true;
                        break;
                    }
                    searchNs = trNs;
                }
                if (!found)
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Unable to compute startOfDay for time zone"));
                }
            }

            if (!IsValidEpochNanoseconds(result))
            {
                ThrowRangeErrorMessage(scriptContext, _u("startOfDay is outside representable Temporal epoch range"));
            }
            return result;
        }

        Int128 InterpretISODateTimeOffset(
            const char* tzId,
            const IsoDateRecord& date,
            const PlainTimeRecord& time,
            OffsetBehaviour offsetBehaviour,
            Int128 offsetNs,
            TemporalOffsetOption offsetOption,
            TemporalDisambiguation disambiguation,
            MatchBehaviour matchBehaviour,
            ScriptContext* scriptContext)
        {
            return InterpretISODateTimeOffsetWithKnownOffset(
                tzId, date, time, offsetBehaviour, offsetNs, offsetOption, disambiguation, matchBehaviour, nullptr, scriptContext);
        }

        bool ResolveParsedTimeZoneAnnotation(
            const ParsedISODateTime& parsed,
            char* outTzId,
            size_t outCap,
            ScriptContext* scriptContext)
        {
            if (!parsed.hasTimeZoneAnnotation || outTzId == nullptr || outCap < 8)
            {
                return false;
            }
            size_t annLen = strlen(parsed.timeZoneAnnotation);
            if (parsed.timeZoneAnnotationIsOffset)
            {
                Int128 annOff = 0;
                if (!ParseUtcOffsetNanoseconds(parsed.timeZoneAnnotation, annLen, false, &annOff, nullptr))
                {
                    return false;
                }
                FormatMinuteOffsetString(annOff, outTzId, outCap);
                return true;
            }

            if (annLen == 3 &&
                (parsed.timeZoneAnnotation[0] == 'U' || parsed.timeZoneAnnotation[0] == 'u') &&
                (parsed.timeZoneAnnotation[1] == 'T' || parsed.timeZoneAnnotation[1] == 't') &&
                (parsed.timeZoneAnnotation[2] == 'C' || parsed.timeZoneAnnotation[2] == 'c'))
            {
                js_memcpy_s(outTzId, outCap, "UTC", 4);
                return true;
            }

#ifdef INTL_ICU
            if (scriptContext != nullptr && scriptContext->IsIntlEnabled())
            {
                char matched[128];
                if (TryMatchIanaTimeZone(parsed.timeZoneAnnotation, annLen, matched, sizeof(matched), scriptContext))
                {
                    size_t mLen = strlen(matched);
                    if (mLen < outCap)
                    {
                        js_memcpy_s(outTzId, outCap, matched, mLen + 1);
                        return true;
                    }
                }
            }
#else
            (void)scriptContext;
#endif
            return false;
        }

        Int128 ResolveZonedDateTimeFromParsedString(
            const ParsedISODateTime& parsed,
            const char* resolvedTzId,
            TemporalOffsetOption offsetOption,
            TemporalDisambiguation disambiguation,
            ScriptContext* scriptContext)
        {
            return ResolveZonedDateTimeFromParsedStringWithOffset(
                parsed, resolvedTzId, offsetOption, disambiguation, nullptr, scriptContext);
        }

        // ---------------------------------------------------------------------
        // Duration ZonedDateTime relativeTo Exported Implementations
        // ---------------------------------------------------------------------
        int32 CompareRelativeDurationsZonedDateTime(
            const ParsedDurationRecord& d1,
            const ParsedDurationRecord& d2,
            Int128 relEpochNs,
            const char* tzId,
            TemporalCalendarId cal,
            ScriptContext* scriptContext)
        {
            Int128 end1 = AddZonedDateTime(relEpochNs, tzId, cal, d1, TemporalOverflow::Constrain, scriptContext);
            Int128 end2 = AddZonedDateTime(relEpochNs, tzId, cal, d2, TemporalOverflow::Constrain, scriptContext);
            return (end1 < end2) ? -1 : ((end1 > end2) ? 1 : 0);
        }

        ParsedDurationRecord RoundRelativeDurationZonedDateTime(
            const ParsedDurationRecord& dur,
            Int128 relEpochNs,
            const char* tzId,
            TemporalCalendarId cal,
            TemporalUnit largestUnit,
            TemporalUnit smallestUnit,
            int64 roundingIncrement,
            TemporalRoundingMode roundingMode,
            ScriptContext* scriptContext)
        {
            Int128 destEpochNs = AddZonedDateTime(relEpochNs, tzId, cal, dur, TemporalOverflow::Constrain, scriptContext);
            UnroundedZdtDiff unrounded = DifferenceZonedDateTimeUnrounded(
                relEpochNs, destEpochNs, tzId, cal, largestUnit, scriptContext);
            return RoundZdtDifference(
                unrounded,
                relEpochNs,
                destEpochNs,
                tzId,
                cal,
                largestUnit,
                smallestUnit,
                roundingIncrement,
                roundingMode,
                true,
                scriptContext);
        }

        double TotalRelativeDurationZonedDateTime(
            const ParsedDurationRecord& dur,
            Int128 relEpochNs,
            const char* tzId,
            TemporalCalendarId cal,
            TemporalUnit unit,
            ScriptContext* scriptContext)
        {
            Int128 destEpochNs = AddZonedDateTime(relEpochNs, tzId, cal, dur, TemporalOverflow::Constrain, scriptContext);
            Int128 totalNs = destEpochNs - relEpochNs;

            if (UnitRank(unit) >= UnitRank(TemporalUnit::Hour))
            {
                return NormalizeZero(Int128DivToDouble(totalNs, static_cast<UInt128>(UnitToNanoseconds(unit))));
            }

            int sign = (totalNs > 0) ? 1 : ((totalNs < 0) ? -1 : 0);
            int stepSign = (sign == 0) ? 1 : sign;
            PlainDateTimeRecord startDt = GetZonedDateTimeLocalIsoDateTime(relEpochNs, tzId, cal, scriptContext);

            int64 r1 = 0;
            if (sign != 0)
            {
                UnroundedZdtDiff unrounded = DifferenceZonedDateTimeUnrounded(
                    relEpochNs, destEpochNs, tzId, cal, unit, scriptContext);
                switch (unit)
                {
                case TemporalUnit::Year: r1 = unrounded.years; break;
                case TemporalUnit::Month: r1 = unrounded.months; break;
                case TemporalUnit::Week: r1 = unrounded.weeks; break;
                case TemporalUnit::Day: r1 = unrounded.days; break;
                default: break;
                }
            }
            int64 r2 = r1 + static_cast<int64>(stepSign);

            auto makeDur = [&](int64 v) -> CalendarDateDuration
            {
                CalendarDateDuration dd = { 0, 0, 0, 0 };
                switch (unit)
                {
                case TemporalUnit::Year: dd.years = v; break;
                case TemporalUnit::Month: dd.months = v; break;
                case TemporalUnit::Week: dd.weeks = v; break;
                case TemporalUnit::Day: dd.days = v; break;
                default: break;
                }
                return dd;
            };

            Int128 startNs = AddZonedDateTimeDatePart(relEpochNs, startDt, tzId, cal, makeDur(r1), TemporalOverflow::Constrain, scriptContext);
            Int128 endNs = AddZonedDateTimeDatePart(relEpochNs, startDt, tzId, cal, makeDur(r2), TemporalOverflow::Constrain, scriptContext);

            if (sign == 0)
            {
                return 0.0;
            }

            int zeroGuard = 0;
            while (endNs == startNs && zeroGuard < 16)
            {
                r2 += static_cast<int64>(stepSign);
                endNs = AddZonedDateTimeDatePart(relEpochNs, startDt, tzId, cal, makeDur(r2), TemporalOverflow::Constrain, scriptContext);
                ++zeroGuard;
            }

            int backGuard = 0;
            while (backGuard < 4)
            {
                Int128 numCheck = destEpochNs - startNs;
                if (numCheck == 0 || ((numCheck > 0) == (sign > 0)))
                {
                    break;
                }
                r2 = r1;
                endNs = startNs;
                r1 -= static_cast<int64>(stepSign);
                startNs = AddZonedDateTimeDatePart(relEpochNs, startDt, tzId, cal, makeDur(r1), TemporalOverflow::Constrain, scriptContext);
                ++backGuard;
            }

            Int128 num = destEpochNs - startNs;
            Int128 den = endNs - startNs;
            int fwdGuard = 0;
            while (den != 0 && AbsInt128(num) >= AbsInt128(den) &&
                   num != 0 && ((num > 0) == (sign > 0)) && fwdGuard < 32)
            {
                r1 = r2;
                r2 += static_cast<int64>(stepSign);
                startNs = endNs;
                endNs = AddZonedDateTimeDatePart(relEpochNs, startDt, tzId, cal, makeDur(r2), TemporalOverflow::Constrain, scriptContext);
                while (endNs == startNs && fwdGuard < 32)
                {
                    r2 += static_cast<int64>(stepSign);
                    endNs = AddZonedDateTimeDatePart(relEpochNs, startDt, tzId, cal, makeDur(r2), TemporalOverflow::Constrain, scriptContext);
                    ++fwdGuard;
                }
                num = destEpochNs - startNs;
                den = endNs - startNs;
                ++fwdGuard;
            }

            if (den == 0)
            {
                ThrowRangeErrorMessage(scriptContext, _u("Zero-length calendar interval in Temporal.Duration.prototype.total"));
            }

            UInt128 absDen = AbsInt128(den);
            Int128 absNumSigned = static_cast<Int128>(AbsInt128(num));
            Int128 totalNum = static_cast<Int128>(r1) * static_cast<Int128>(absDen) +
                ((sign > 0) ? absNumSigned : -absNumSigned);
            return NormalizeZero(Int128DivToDouble(totalNum, absDen));
        }

        JavascriptString* FormatZonedDateTimeISOString(
            Int128 epochNs,
            const char* tzId,
            TemporalCalendarId cal,
            int32 precision,
            TemporalShowOffset showOffset,
            TemporalShowTimeZoneName showTimeZoneName,
            CalendarDisplayMode calendarDisplayMode,
            ScriptContext* scriptContext)
        {
            Int128 offsetNs = GetOffsetNanosecondsFor(tzId, epochNs, scriptContext);
            return FormatZonedDateTimeISOStringWithOffset(
                epochNs, offsetNs, tzId, cal, precision, showOffset, showTimeZoneName, calendarDisplayMode, scriptContext);
        }

        const char16* TryGetZonedDateTimeDebuggerDisplayName(const FunctionInfo* functionInfo)
        {
            if (functionInfo == &gNowZonedDateTimeISOInfo) return _u("Temporal.Now.zonedDateTimeISO");
            if (functionInfo == &gZdtNewInstanceInfo) return _u("Temporal.ZonedDateTime");
            if (functionInfo == &gZdtFromInfo) return _u("Temporal.ZonedDateTime.from");
            if (functionInfo == &gZdtCompareInfo) return _u("Temporal.ZonedDateTime.compare");
            if (functionInfo == &gZdtGetTimeZoneIdInfo) return _u("get Temporal.ZonedDateTime.prototype.timeZoneId");
            if (functionInfo == &gZdtGetCalendarIdInfo) return _u("get Temporal.ZonedDateTime.prototype.calendarId");
            if (functionInfo == &gZdtGetEraInfo) return _u("get Temporal.ZonedDateTime.prototype.era");
            if (functionInfo == &gZdtGetEraYearInfo) return _u("get Temporal.ZonedDateTime.prototype.eraYear");
            if (functionInfo == &gZdtGetYearInfo) return _u("get Temporal.ZonedDateTime.prototype.year");
            if (functionInfo == &gZdtGetMonthInfo) return _u("get Temporal.ZonedDateTime.prototype.month");
            if (functionInfo == &gZdtGetMonthCodeInfo) return _u("get Temporal.ZonedDateTime.prototype.monthCode");
            if (functionInfo == &gZdtGetDayInfo) return _u("get Temporal.ZonedDateTime.prototype.day");
            if (functionInfo == &gZdtGetHourInfo) return _u("get Temporal.ZonedDateTime.prototype.hour");
            if (functionInfo == &gZdtGetMinuteInfo) return _u("get Temporal.ZonedDateTime.prototype.minute");
            if (functionInfo == &gZdtGetSecondInfo) return _u("get Temporal.ZonedDateTime.prototype.second");
            if (functionInfo == &gZdtGetMillisecondInfo) return _u("get Temporal.ZonedDateTime.prototype.millisecond");
            if (functionInfo == &gZdtGetMicrosecondInfo) return _u("get Temporal.ZonedDateTime.prototype.microsecond");
            if (functionInfo == &gZdtGetNanosecondInfo) return _u("get Temporal.ZonedDateTime.prototype.nanosecond");
            if (functionInfo == &gZdtGetEpochMillisecondsInfo) return _u("get Temporal.ZonedDateTime.prototype.epochMilliseconds");
            if (functionInfo == &gZdtGetEpochNanosecondsInfo) return _u("get Temporal.ZonedDateTime.prototype.epochNanoseconds");
            if (functionInfo == &gZdtGetDayOfWeekInfo) return _u("get Temporal.ZonedDateTime.prototype.dayOfWeek");
            if (functionInfo == &gZdtGetDayOfYearInfo) return _u("get Temporal.ZonedDateTime.prototype.dayOfYear");
            if (functionInfo == &gZdtGetWeekOfYearInfo) return _u("get Temporal.ZonedDateTime.prototype.weekOfYear");
            if (functionInfo == &gZdtGetYearOfWeekInfo) return _u("get Temporal.ZonedDateTime.prototype.yearOfWeek");
            if (functionInfo == &gZdtGetHoursInDayInfo) return _u("get Temporal.ZonedDateTime.prototype.hoursInDay");
            if (functionInfo == &gZdtGetDaysInWeekInfo) return _u("get Temporal.ZonedDateTime.prototype.daysInWeek");
            if (functionInfo == &gZdtGetDaysInMonthInfo) return _u("get Temporal.ZonedDateTime.prototype.daysInMonth");
            if (functionInfo == &gZdtGetDaysInYearInfo) return _u("get Temporal.ZonedDateTime.prototype.daysInYear");
            if (functionInfo == &gZdtGetMonthsInYearInfo) return _u("get Temporal.ZonedDateTime.prototype.monthsInYear");
            if (functionInfo == &gZdtGetInLeapYearInfo) return _u("get Temporal.ZonedDateTime.prototype.inLeapYear");
            if (functionInfo == &gZdtGetOffsetNanosecondsInfo) return _u("get Temporal.ZonedDateTime.prototype.offsetNanoseconds");
            if (functionInfo == &gZdtGetOffsetInfo) return _u("get Temporal.ZonedDateTime.prototype.offset");
            if (functionInfo == &gZdtWithInfo) return _u("Temporal.ZonedDateTime.prototype.with");
            if (functionInfo == &gZdtWithPlainTimeInfo) return _u("Temporal.ZonedDateTime.prototype.withPlainTime");
            if (functionInfo == &gZdtWithTimeZoneInfo) return _u("Temporal.ZonedDateTime.prototype.withTimeZone");
            if (functionInfo == &gZdtWithCalendarInfo) return _u("Temporal.ZonedDateTime.prototype.withCalendar");
            if (functionInfo == &gZdtAddInfo) return _u("Temporal.ZonedDateTime.prototype.add");
            if (functionInfo == &gZdtSubtractInfo) return _u("Temporal.ZonedDateTime.prototype.subtract");
            if (functionInfo == &gZdtUntilInfo) return _u("Temporal.ZonedDateTime.prototype.until");
            if (functionInfo == &gZdtSinceInfo) return _u("Temporal.ZonedDateTime.prototype.since");
            if (functionInfo == &gZdtRoundInfo) return _u("Temporal.ZonedDateTime.prototype.round");
            if (functionInfo == &gZdtEqualsInfo) return _u("Temporal.ZonedDateTime.prototype.equals");
            if (functionInfo == &gZdtToStringInfo) return _u("Temporal.ZonedDateTime.prototype.toString");
            if (functionInfo == &gZdtToLocaleStringInfo) return _u("Temporal.ZonedDateTime.prototype.toLocaleString");
            if (functionInfo == &gZdtToJSONInfo) return _u("Temporal.ZonedDateTime.prototype.toJSON");
            if (functionInfo == &gZdtValueOfInfo) return _u("Temporal.ZonedDateTime.prototype.valueOf");
            if (functionInfo == &gZdtStartOfDayInfo) return _u("Temporal.ZonedDateTime.prototype.startOfDay");
            if (functionInfo == &gZdtGetTimeZoneTransitionInfo) return _u("Temporal.ZonedDateTime.prototype.getTimeZoneTransition");
            if (functionInfo == &gZdtToInstantInfo) return _u("Temporal.ZonedDateTime.prototype.toInstant");
            if (functionInfo == &gZdtToPlainDateInfo) return _u("Temporal.ZonedDateTime.prototype.toPlainDate");
            if (functionInfo == &gZdtToPlainTimeInfo) return _u("Temporal.ZonedDateTime.prototype.toPlainTime");
            if (functionInfo == &gZdtToPlainDateTimeInfo) return _u("Temporal.ZonedDateTime.prototype.toPlainDateTime");
            return nullptr;
        }
    } // namespace Temporal
} // namespace Js
