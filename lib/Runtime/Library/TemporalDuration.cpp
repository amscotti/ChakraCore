//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#include "RuntimeLibraryPch.h"
#include "Library/TemporalDuration.h"
#include "Library/TemporalPlainDate.h"
#include "Library/TemporalZonedDateTime.h"
#ifdef INTL_ICU
#include "Library/IntlDurationFormat.h"
#endif
#include <cmath>
#include <cstdio>
#include <cstring>

// Ownership record (doc/memory-management.md section 3):
//
// Resource / creation call:   TemporalDurationState allocated via RecyclerNewLeaf inside
//                             CreateDuration / CreateDurationWithNewTarget; static FunctionInfo
//                             descriptors live in read-only static storage inside this TU.
// Domain / allocator:         Recycler leaf heap (TemporalDurationState contains only POD fields:
//                             HiddenObjectState header + 10 double duration fields + int64/uint64
//                             halves of Int128 totalTimeNs). Zero GC pointers, zero native heap
//                             handles, zero finalizer needed.
// Physical base / release:    Owned exclusively by Recycler via owning DynamicObject's
//                             InternalPropertyIds::HiddenObject internal property.
// Logical / borrowed views:   All methods copy ParsedDurationRecord by value onto the C++ stack
//                             before performing any user-visible coercion, option read, or
//                             delegation to IntlDurationFormat. No TemporalDurationState* pointer
//                             is dereferenced across user-code reentrancy or GC allocations.
// Owner / transfer point:     Created in CreateDuration / CreateDurationWithNewTarget and
//                             published via SetState(obj, state) before returning obj to script.
// Borrow invalidation:        Validated via RequireState<TemporalDurationState> / TryGetDuration
//                             through HiddenObjectState (magic + HiddenObjectStateDomain::Temporal
//                             + TemporalKind::Duration). Cross-realm instances are supported via
//                             DynamicObject::TryVarToBaseDynamicObject.
// Reentrancy:                 Constructor coerces all 10 numeric arguments and validates
//                             IsValidDuration before OrdinaryCreateFromConstructor. with/add/
//                             subtract/compare/round/total/toString complete all JS property reads
//                             and coercions before 128-bit balancing/rounding/formatting.
//                             toLocaleString copies the POD record onto the stack and delegates
//                             to IntlDurationFormat::FormatDuration without touching user getters
//                             on Temporal.Duration.prototype.
// Thread / context:           Owning ScriptContext thread only.
// Bounds / exhaustion:        Years/months/weeks strictly < 2^32; combined days..nanoseconds
//                             strictly < 2^53 * 10^9 ns checked in exact 128-bit arithmetic.
// Tests:                      test/Temporal/temporal_t2_duration_time.js (under -CollectGarbage,
//                             -intl-, ASan, UBSan, FullJIT) and Test262 Temporal.Duration +
//                             intl402/DurationFormat suites.

namespace Js
{
    namespace Temporal
    {
        namespace
        {
            Var EntryDurationNewInstance(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryDurationFrom(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryDurationCompare(RecyclableObject* function, CallInfo callInfo, ...);

            Var EntryDurationGetYears(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryDurationGetMonths(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryDurationGetWeeks(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryDurationGetDays(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryDurationGetHours(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryDurationGetMinutes(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryDurationGetSeconds(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryDurationGetMilliseconds(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryDurationGetMicroseconds(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryDurationGetNanoseconds(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryDurationGetSign(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryDurationGetBlank(RecyclableObject* function, CallInfo callInfo, ...);

            Var EntryDurationWith(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryDurationNegated(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryDurationAbs(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryDurationAdd(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryDurationSubtract(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryDurationRound(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryDurationTotal(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryDurationToString(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryDurationToJSON(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryDurationToLocaleString(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryDurationValueOf(RecyclableObject* function, CallInfo callInfo, ...);

            FunctionInfo gDurationNewInstanceInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryDurationNewInstance),
                FunctionInfo::SkipDefaultNewObject);
            FunctionInfo gDurationFromInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryDurationFrom),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gDurationCompareInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryDurationCompare),
                FunctionInfo::ErrorOnNew);

            FunctionInfo gDurationGetYearsInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryDurationGetYears),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gDurationGetMonthsInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryDurationGetMonths),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gDurationGetWeeksInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryDurationGetWeeks),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gDurationGetDaysInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryDurationGetDays),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gDurationGetHoursInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryDurationGetHours),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gDurationGetMinutesInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryDurationGetMinutes),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gDurationGetSecondsInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryDurationGetSeconds),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gDurationGetMillisecondsInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryDurationGetMilliseconds),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gDurationGetMicrosecondsInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryDurationGetMicroseconds),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gDurationGetNanosecondsInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryDurationGetNanoseconds),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gDurationGetSignInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryDurationGetSign),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gDurationGetBlankInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryDurationGetBlank),
                FunctionInfo::ErrorOnNew);

            FunctionInfo gDurationWithInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryDurationWith),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gDurationNegatedInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryDurationNegated),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gDurationAbsInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryDurationAbs),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gDurationAddInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryDurationAdd),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gDurationSubtractInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryDurationSubtract),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gDurationRoundInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryDurationRound),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gDurationTotalInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryDurationTotal),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gDurationToStringInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryDurationToString),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gDurationToJSONInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryDurationToJSON),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gDurationToLocaleStringInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryDurationToLocaleString),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gDurationValueOfInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryDurationValueOf),
                FunctionInfo::ErrorOnNew);

            inline double NormalizeZero(double d)
            {
                return d == 0.0 ? 0.0 : d;
            }

            inline UInt128 AbsInt128(Int128 v)
            {
                return (v < 0)
                    ? (static_cast<UInt128>(-(v + 1)) + 1)
                    : static_cast<UInt128>(v);
            }

            inline UInt128 AbsExactIntegralDouble(double d)
            {
                Int128 iv = 0;
                bool ok = TryFiniteIntegralDoubleToInt128(d, &iv);
                Assert(ok);
                (void)ok;
                return AbsInt128(iv);
            }

            void AppendUInt128Decimal(char* buf, size_t cap, size_t& pos, UInt128 val)
            {
                char tmp[48];
                size_t n = 0;
                if (val == 0)
                {
                    tmp[n++] = '0';
                }
                else
                {
                    while (val != 0 && n < sizeof(tmp))
                    {
                        tmp[n++] = static_cast<char>('0' + static_cast<unsigned>(val % 10));
                        val /= 10;
                    }
                }
                while (n > 0 && pos + 1 < cap)
                {
                    buf[pos++] = tmp[--n];
                }
            }

            bool IsCalendarUnit(TemporalUnit unit)
            {
                return unit == TemporalUnit::Year ||
                    unit == TemporalUnit::Month ||
                    unit == TemporalUnit::Week;
            }

            JavascriptString* FormatDurationComponentsToISOString(
                int sign,
                UInt128 years,
                UInt128 months,
                UInt128 weeks,
                UInt128 days,
                UInt128 hours,
                UInt128 minutes,
                UInt128 subSecTotalNs,
                int32 precision,
                ScriptContext* scriptContext)
            {
                char buf[256];
                size_t pos = 0;

                if (sign < 0)
                {
                    buf[pos++] = '-';
                }
                buf[pos++] = 'P';

                if (years != 0)
                {
                    AppendUInt128Decimal(buf, sizeof(buf), pos, years);
                    buf[pos++] = 'Y';
                }
                if (months != 0)
                {
                    AppendUInt128Decimal(buf, sizeof(buf), pos, months);
                    buf[pos++] = 'M';
                }
                if (weeks != 0)
                {
                    AppendUInt128Decimal(buf, sizeof(buf), pos, weeks);
                    buf[pos++] = 'W';
                }
                if (days != 0)
                {
                    AppendUInt128Decimal(buf, sizeof(buf), pos, days);
                    buf[pos++] = 'D';
                }

                bool allZero = (years == 0 && months == 0 && weeks == 0 && days == 0 &&
                    hours == 0 && minutes == 0 && subSecTotalNs == 0);
                bool emitSeconds = (subSecTotalNs != 0) || allZero || (precision != kPrecisionAuto);

                if (hours != 0 || minutes != 0 || emitSeconds)
                {
                    buf[pos++] = 'T';
                    if (hours != 0)
                    {
                        AppendUInt128Decimal(buf, sizeof(buf), pos, hours);
                        buf[pos++] = 'H';
                    }
                    if (minutes != 0)
                    {
                        AppendUInt128Decimal(buf, sizeof(buf), pos, minutes);
                        buf[pos++] = 'M';
                    }
                    if (emitSeconds)
                    {
                        UInt128 wholeSec = subSecTotalNs / static_cast<UInt128>(kNsPerSecond);
                        uint32 fracNs = static_cast<uint32>(subSecTotalNs % static_cast<UInt128>(kNsPerSecond));
                        AppendUInt128Decimal(buf, sizeof(buf), pos, wholeSec);

                        if (precision == kPrecisionAuto)
                        {
                            if (fracNs != 0)
                            {
                                char fracBuf[12];
                                snprintf(fracBuf, sizeof(fracBuf), "%09u", fracNs);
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
                            snprintf(fracBuf, sizeof(fracBuf), "%09u", fracNs);
                            buf[pos++] = '.';
                            js_memcpy_s(buf + pos, sizeof(buf) - pos, fracBuf, static_cast<size_t>(precision));
                            pos += static_cast<size_t>(precision);
                        }
                        buf[pos++] = 'S';
                    }
                }

                buf[pos] = '\0';
                return CreateAsciiString(buf, pos, scriptContext);
            }

            JavascriptString* FormatDurationToISOString(
                const ParsedDurationRecord& rec,
                int32 precision,
                ScriptContext* scriptContext)
            {
                UInt128 years = AbsExactIntegralDouble(rec.years);
                UInt128 months = AbsExactIntegralDouble(rec.months);
                UInt128 weeks = AbsExactIntegralDouble(rec.weeks);
                UInt128 days = AbsExactIntegralDouble(rec.days);
                UInt128 hours = AbsExactIntegralDouble(rec.hours);
                UInt128 minutes = AbsExactIntegralDouble(rec.minutes);

                UInt128 subSecTotalNs =
                    AbsExactIntegralDouble(rec.seconds) * static_cast<UInt128>(kNsPerSecond) +
                    AbsExactIntegralDouble(rec.milliseconds) * static_cast<UInt128>(kNsPerMillisecond) +
                    AbsExactIntegralDouble(rec.microseconds) * static_cast<UInt128>(kNsPerMicrosecond) +
                    AbsExactIntegralDouble(rec.nanoseconds);

                return FormatDurationComponentsToISOString(
                    DurationSign(rec),
                    years,
                    months,
                    weeks,
                    days,
                    hours,
                    minutes,
                    subSecTotalNs,
                    precision,
                    scriptContext);
            }

            DynamicObject* AddOrSubtractDuration(
                Var thisArg,
                Var otherArg,
                bool isSubtract,
                ScriptContext* scriptContext,
                const char16* methodName)
            {
                TemporalDurationState* state = RequireState<TemporalDurationState>(
                    thisArg,
                    TemporalKind::Duration,
                    scriptContext,
                    methodName);
                ParsedDurationRecord d1 = state->ToRecord();

                ParsedDurationRecord d2;
                ToTemporalDurationRecord(otherArg, &d2, scriptContext);
                if (isSubtract)
                {
                    d2.years = NormalizeZero(-d2.years);
                    d2.months = NormalizeZero(-d2.months);
                    d2.weeks = NormalizeZero(-d2.weeks);
                    d2.days = NormalizeZero(-d2.days);
                    d2.hours = NormalizeZero(-d2.hours);
                    d2.minutes = NormalizeZero(-d2.minutes);
                    d2.seconds = NormalizeZero(-d2.seconds);
                    d2.milliseconds = NormalizeZero(-d2.milliseconds);
                    d2.microseconds = NormalizeZero(-d2.microseconds);
                    d2.nanoseconds = NormalizeZero(-d2.nanoseconds);
                    d2.totalTimeNs = -d2.totalTimeNs;
                }

                if (d1.years != 0.0 || d1.months != 0.0 || d1.weeks != 0.0 ||
                    d2.years != 0.0 || d2.months != 0.0 || d2.weeks != 0.0)
                {
                    ThrowRangeErrorMessage(
                        scriptContext,
                        _u("Temporal.Duration add/subtract cannot operate on durations with years, months, or weeks"));
                }

                TemporalUnit lu1 = DefaultDurationLargestUnit(d1);
                TemporalUnit lu2 = DefaultDurationLargestUnit(d2);
                TemporalUnit largestUnit = LargerOfTwoTemporalUnits(lu1, lu2);

                Int128 sumNs = d1.totalTimeNs + d2.totalTimeNs;
                if (AbsInt128(sumNs) >= kMaxTimeDurationLimitNs)
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Resulting Temporal.Duration is out of range"));
                }

                ParsedDurationRecord result;
                if (!BalanceTimeDurationToRecord(sumNs, largestUnit, &result))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Resulting Temporal.Duration is out of range"));
                }
                return CreateDuration(result, scriptContext);
            }

            Var EntryDurationNewInstance(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.Duration"));

                if (!(callInfo.Flags & CallFlags_New))
                {
                    JavascriptError::ThrowTypeError(
                        scriptContext,
                        JSERR_ClassConstructorCannotBeCalledWithoutNew,
                        _u("Temporal.Duration"));
                }
                Var newTarget = args.HasNewTarget() ? args.GetNewTarget() : function;
                if (newTarget == nullptr || JavascriptOperators::IsUndefined(newTarget))
                {
                    JavascriptError::ThrowTypeError(
                        scriptContext,
                        JSERR_ClassConstructorCannotBeCalledWithoutNew,
                        _u("Temporal.Duration"));
                }

                static const char16* const kArgNames[10] = {
                    _u("years"),
                    _u("months"),
                    _u("weeks"),
                    _u("days"),
                    _u("hours"),
                    _u("minutes"),
                    _u("seconds"),
                    _u("milliseconds"),
                    _u("microseconds"),
                    _u("nanoseconds")
                };

                double vals[10] = { 0 };
                for (unsigned i = 0; i < 10; ++i)
                {
                    if (args.Info.Count > i + 1 && !JavascriptOperators::IsUndefined(args[i + 1]))
                    {
                        vals[i] = ToIntegerIfIntegral(args[i + 1], scriptContext, kArgNames[i]);
                    }
                }

                ParsedDurationRecord rec;
                rec.years = vals[0];
                rec.months = vals[1];
                rec.weeks = vals[2];
                rec.days = vals[3];
                rec.hours = vals[4];
                rec.minutes = vals[5];
                rec.seconds = vals[6];
                rec.milliseconds = vals[7];
                rec.microseconds = vals[8];
                rec.nanoseconds = vals[9];
                rec.totalTimeNs = 0;

                if (!IsValidDuration(rec, &rec.totalTimeNs))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Invalid Temporal.Duration"));
                }

                return CreateDurationWithNewTarget(rec, newTarget, scriptContext);
            }

            Var EntryDurationFrom(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.Duration.from"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var item = args.Info.Count > 1 ? args[1] : scriptContext->GetLibrary()->GetUndefined();
                ParsedDurationRecord rec;
                ToTemporalDurationRecord(item, &rec, scriptContext);
                return CreateDuration(rec, scriptContext);
            }

            Var EntryDurationCompare(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.Duration.compare"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var one = args.Info.Count > 1 ? args[1] : undefinedVar;
                Var two = args.Info.Count > 2 ? args[2] : undefinedVar;
                Var optionsVar = args.Info.Count > 3 ? args[3] : undefinedVar;

                ParsedDurationRecord d1;
                ParsedDurationRecord d2;
                ToTemporalDurationRecord(one, &d1, scriptContext);
                ToTemporalDurationRecord(two, &d2, scriptContext);

                RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);
                RelativeToRecord rel = GetTemporalRelativeToOption(options, scriptContext);

                if (d1.years == d2.years &&
                    d1.months == d2.months &&
                    d1.weeks == d2.weeks &&
                    d1.days == d2.days &&
                    d1.hours == d2.hours &&
                    d1.minutes == d2.minutes &&
                    d1.seconds == d2.seconds &&
                    d1.milliseconds == d2.milliseconds &&
                    d1.microseconds == d2.microseconds &&
                    d1.nanoseconds == d2.nanoseconds)
                {
                    return TaggedInt::ToVarUnchecked(0);
                }

                bool hasCalendarUnits = (d1.years != 0.0 || d1.months != 0.0 || d1.weeks != 0.0 ||
                    d2.years != 0.0 || d2.months != 0.0 || d2.weeks != 0.0);
                bool hasDateUnits = hasCalendarUnits || d1.days != 0.0 || d2.days != 0.0;
                if (rel.hasZonedDateTime && hasDateUnits)
                {
                    int32 cmp = CompareRelativeDurationsZonedDateTime(
                        d1, d2, rel.zonedEpochNs, rel.zonedTimeZoneId, rel.calendarId, scriptContext);
                    return TaggedInt::ToVarUnchecked(cmp);
                }
                if (hasCalendarUnits)
                {
                    if (!rel.hasPlainDate)
                    {
                        ThrowRangeErrorMessage(
                            scriptContext,
                            _u("Temporal.Duration.compare requires relativeTo for durations with years, months, or weeks"));
                    }
                    int32 cmp = CompareRelativeDurationsPlainDate(d1, d2, rel.plainDate, rel.calendarId, scriptContext);
                    return TaggedInt::ToVarUnchecked(cmp);
                }

                int32 cmp = (d1.totalTimeNs < d2.totalTimeNs) ? -1 : ((d1.totalTimeNs > d2.totalTimeNs) ? 1 : 0);
                return TaggedInt::ToVarUnchecked(cmp);
            }

            Var EntryDurationGetYears(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.Duration.prototype.years"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                TemporalDurationState* state = RequireState<TemporalDurationState>(
                    thisArg, TemporalKind::Duration, scriptContext, _u("get Temporal.Duration.prototype.years"));
                return JavascriptNumber::ToVarNoCheck(state->GetYears(), scriptContext);
            }

            Var EntryDurationGetMonths(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.Duration.prototype.months"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                TemporalDurationState* state = RequireState<TemporalDurationState>(
                    thisArg, TemporalKind::Duration, scriptContext, _u("get Temporal.Duration.prototype.months"));
                return JavascriptNumber::ToVarNoCheck(state->GetMonths(), scriptContext);
            }

            Var EntryDurationGetWeeks(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.Duration.prototype.weeks"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                TemporalDurationState* state = RequireState<TemporalDurationState>(
                    thisArg, TemporalKind::Duration, scriptContext, _u("get Temporal.Duration.prototype.weeks"));
                return JavascriptNumber::ToVarNoCheck(state->GetWeeks(), scriptContext);
            }

            Var EntryDurationGetDays(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.Duration.prototype.days"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                TemporalDurationState* state = RequireState<TemporalDurationState>(
                    thisArg, TemporalKind::Duration, scriptContext, _u("get Temporal.Duration.prototype.days"));
                return JavascriptNumber::ToVarNoCheck(state->GetDays(), scriptContext);
            }

            Var EntryDurationGetHours(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.Duration.prototype.hours"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                TemporalDurationState* state = RequireState<TemporalDurationState>(
                    thisArg, TemporalKind::Duration, scriptContext, _u("get Temporal.Duration.prototype.hours"));
                return JavascriptNumber::ToVarNoCheck(state->GetHours(), scriptContext);
            }

            Var EntryDurationGetMinutes(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.Duration.prototype.minutes"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                TemporalDurationState* state = RequireState<TemporalDurationState>(
                    thisArg, TemporalKind::Duration, scriptContext, _u("get Temporal.Duration.prototype.minutes"));
                return JavascriptNumber::ToVarNoCheck(state->GetMinutes(), scriptContext);
            }

            Var EntryDurationGetSeconds(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.Duration.prototype.seconds"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                TemporalDurationState* state = RequireState<TemporalDurationState>(
                    thisArg, TemporalKind::Duration, scriptContext, _u("get Temporal.Duration.prototype.seconds"));
                return JavascriptNumber::ToVarNoCheck(state->GetSeconds(), scriptContext);
            }

            Var EntryDurationGetMilliseconds(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.Duration.prototype.milliseconds"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                TemporalDurationState* state = RequireState<TemporalDurationState>(
                    thisArg, TemporalKind::Duration, scriptContext, _u("get Temporal.Duration.prototype.milliseconds"));
                return JavascriptNumber::ToVarNoCheck(state->GetMilliseconds(), scriptContext);
            }

            Var EntryDurationGetMicroseconds(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.Duration.prototype.microseconds"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                TemporalDurationState* state = RequireState<TemporalDurationState>(
                    thisArg, TemporalKind::Duration, scriptContext, _u("get Temporal.Duration.prototype.microseconds"));
                return JavascriptNumber::ToVarNoCheck(state->GetMicroseconds(), scriptContext);
            }

            Var EntryDurationGetNanoseconds(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.Duration.prototype.nanoseconds"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                TemporalDurationState* state = RequireState<TemporalDurationState>(
                    thisArg, TemporalKind::Duration, scriptContext, _u("get Temporal.Duration.prototype.nanoseconds"));
                return JavascriptNumber::ToVarNoCheck(state->GetNanoseconds(), scriptContext);
            }

            Var EntryDurationGetSign(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.Duration.prototype.sign"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                TemporalDurationState* state = RequireState<TemporalDurationState>(
                    thisArg, TemporalKind::Duration, scriptContext, _u("get Temporal.Duration.prototype.sign"));
                return TaggedInt::ToVarUnchecked(DurationSign(state->ToRecord()));
            }

            Var EntryDurationGetBlank(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.Duration.prototype.blank"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                TemporalDurationState* state = RequireState<TemporalDurationState>(
                    thisArg, TemporalKind::Duration, scriptContext, _u("get Temporal.Duration.prototype.blank"));
                return scriptContext->GetLibrary()->GetTrueOrFalse(DurationSign(state->ToRecord()) == 0);
            }

            Var EntryDurationWith(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.Duration.prototype.with"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                TemporalDurationState* state = RequireState<TemporalDurationState>(
                    thisArg, TemporalKind::Duration, scriptContext, _u("Temporal.Duration.prototype.with"));
                ParsedDurationRecord merged = state->ToRecord();

                Var durationLike = args.Info.Count > 1 ? args[1] : undefinedVar;
                if (!JavascriptOperators::IsObject(durationLike))
                {
                    ThrowTypeErrorMessage(scriptContext, _u("Temporal.Duration.prototype.with requires an object"));
                }

                RecyclableObject* obj = VarTo<RecyclableObject>(durationLike);
                // Exact ECMA-262 ToTemporalPartialDurationRecord alphabetical property read order.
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
                double* targets[10] = {
                    &merged.days,
                    &merged.hours,
                    &merged.microseconds,
                    &merged.milliseconds,
                    &merged.minutes,
                    &merged.months,
                    &merged.nanoseconds,
                    &merged.seconds,
                    &merged.weeks,
                    &merged.years
                };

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
                        *(targets[i]) = ToIntegerIfIntegral(propVal, scriptContext, kFieldNames[i]);
                    }
                }

                if (!anyDefined)
                {
                    ThrowTypeErrorMessage(
                        scriptContext,
                        _u("Temporal.Duration.prototype.with object must define at least one duration field"));
                }

                if (!IsValidDuration(merged, &merged.totalTimeNs))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Invalid Temporal.Duration"));
                }

                return CreateDuration(merged, scriptContext);
            }

            Var EntryDurationNegated(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.Duration.prototype.negated"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                TemporalDurationState* state = RequireState<TemporalDurationState>(
                    thisArg, TemporalKind::Duration, scriptContext, _u("Temporal.Duration.prototype.negated"));
                ParsedDurationRecord rec = state->ToRecord();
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
                return CreateDuration(rec, scriptContext);
            }

            Var EntryDurationAbs(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.Duration.prototype.abs"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                TemporalDurationState* state = RequireState<TemporalDurationState>(
                    thisArg, TemporalKind::Duration, scriptContext, _u("Temporal.Duration.prototype.abs"));
                ParsedDurationRecord rec = state->ToRecord();
                rec.years = NormalizeZero(std::fabs(rec.years));
                rec.months = NormalizeZero(std::fabs(rec.months));
                rec.weeks = NormalizeZero(std::fabs(rec.weeks));
                rec.days = NormalizeZero(std::fabs(rec.days));
                rec.hours = NormalizeZero(std::fabs(rec.hours));
                rec.minutes = NormalizeZero(std::fabs(rec.minutes));
                rec.seconds = NormalizeZero(std::fabs(rec.seconds));
                rec.milliseconds = NormalizeZero(std::fabs(rec.milliseconds));
                rec.microseconds = NormalizeZero(std::fabs(rec.microseconds));
                rec.nanoseconds = NormalizeZero(std::fabs(rec.nanoseconds));
                rec.totalTimeNs = rec.totalTimeNs < 0 ? -rec.totalTimeNs : rec.totalTimeNs;
                return CreateDuration(rec, scriptContext);
            }

            Var EntryDurationAdd(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.Duration.prototype.add"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                Var other = args.Info.Count > 1 ? args[1] : undefinedVar;
                return AddOrSubtractDuration(thisArg, other, false, scriptContext, _u("Temporal.Duration.prototype.add"));
            }

            Var EntryDurationSubtract(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.Duration.prototype.subtract"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                Var other = args.Info.Count > 1 ? args[1] : undefinedVar;
                return AddOrSubtractDuration(thisArg, other, true, scriptContext, _u("Temporal.Duration.prototype.subtract"));
            }

            Var EntryDurationRound(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.Duration.prototype.round"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                TemporalDurationState* state = RequireState<TemporalDurationState>(
                    thisArg, TemporalKind::Duration, scriptContext, _u("Temporal.Duration.prototype.round"));
                ParsedDurationRecord rec = state->ToRecord();

                Var roundTo = args.Info.Count > 1 ? args[1] : undefinedVar;
                if (JavascriptOperators::IsUndefined(roundTo))
                {
                    ThrowTypeErrorMessage(scriptContext, _u("Temporal.Duration.prototype.round requires a roundTo argument"));
                }

                TemporalUnit largestUnit = TemporalUnit::Unset;
                TemporalUnit smallestUnit = TemporalUnit::Unset;
                int64 roundingIncrement = 1;
                TemporalRoundingMode roundingMode = TemporalRoundingMode::HalfExpand;
                RelativeToRecord rel;
                memset(&rel, 0, sizeof(rel));

                if (VarIs<JavascriptString>(roundTo))
                {
                    smallestUnit = ParseTemporalUnitString(
                        VarTo<JavascriptString>(roundTo),
                        TemporalUnitGroup::DateTime,
                        false,
                        true);
                    if (smallestUnit == TemporalUnit::Unset)
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("smallestUnit"));
                    }
                    largestUnit = TemporalUnit::Auto;
                }
                else
                {
                    RecyclableObject* options = GetOptionsObject(roundTo, scriptContext);
                    // Exact ECMA-262 alphabetical option read order:
                    // largestUnit, relativeTo, roundingIncrement, roundingMode, smallestUnit.
                    largestUnit = GetTemporalUnitValuedOption(
                        options,
                        _u("largestUnit"),
                        TemporalUnitGroup::DateTime,
                        true,
                        true,
                        false,
                        TemporalUnit::Unset,
                        scriptContext);
                    rel = GetTemporalRelativeToOption(options, scriptContext);
                    roundingIncrement = GetRoundingIncrementOption(options, scriptContext);
                    roundingMode = GetRoundingModeOption(options, TemporalRoundingMode::HalfExpand, scriptContext);
                    smallestUnit = GetTemporalUnitValuedOption(
                        options,
                        _u("smallestUnit"),
                        TemporalUnitGroup::DateTime,
                        false,
                        true,
                        false,
                        TemporalUnit::Unset,
                        scriptContext);
                }

                if (largestUnit == TemporalUnit::Unset && smallestUnit == TemporalUnit::Unset)
                {
                    ThrowRangeErrorMessage(
                        scriptContext,
                        _u("Temporal.Duration.prototype.round requires largestUnit or smallestUnit"));
                }

                TemporalUnit defaultLargestUnit = DefaultDurationLargestUnit(rec);
                if (smallestUnit == TemporalUnit::Unset)
                {
                    smallestUnit = TemporalUnit::Nanosecond;
                }
                if (largestUnit == TemporalUnit::Unset || largestUnit == TemporalUnit::Auto)
                {
                    largestUnit = LargerOfTwoTemporalUnits(defaultLargestUnit, smallestUnit);
                }

                if (UnitRank(largestUnit) > UnitRank(smallestUnit))
                {
                    ThrowRangeErrorMessage(
                        scriptContext,
                        _u("largestUnit must be larger than or equal to smallestUnit"));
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
                else if (roundingIncrement > 1 && largestUnit != smallestUnit)
                {
                    ThrowRangeErrorMessage(
                        scriptContext,
                        _u("roundingIncrement > 1 is only allowed for date smallestUnit when largestUnit equals smallestUnit"));
                }

                if (rel.hasZonedDateTime)
                {
                    ParsedDurationRecord result = RoundRelativeDurationZonedDateTime(
                        rec,
                        rel.zonedEpochNs,
                        rel.zonedTimeZoneId,
                        rel.calendarId,
                        largestUnit,
                        smallestUnit,
                        roundingIncrement,
                        roundingMode,
                        scriptContext);
                    return CreateDuration(result, scriptContext);
                }

                if (rel.hasPlainDate)
                {
                    ParsedDurationRecord result = RoundRelativeDurationPlainDate(
                        rec,
                        rel.plainDate,
                        rel.calendarId,
                        largestUnit,
                        smallestUnit,
                        roundingIncrement,
                        roundingMode,
                        false,
                        scriptContext);
                    return CreateDuration(result, scriptContext);
                }

                if (rec.years != 0.0 || rec.months != 0.0 || rec.weeks != 0.0 ||
                    IsCalendarUnit(largestUnit) || IsCalendarUnit(smallestUnit))
                {
                    ThrowRangeErrorMessage(
                        scriptContext,
                        _u("Temporal.Duration.prototype.round requires relativeTo for years, months, or weeks"));
                }

                UInt128 unitNs = static_cast<UInt128>(UnitToNanoseconds(smallestUnit));
                UInt128 incrementNs = static_cast<UInt128>(roundingIncrement) * unitNs;
                Int128 roundedNs = RoundNumberToIncrement(rec.totalTimeNs, incrementNs, roundingMode);
                if (AbsInt128(roundedNs) >= kMaxTimeDurationLimitNs)
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Rounded Temporal.Duration is out of range"));
                }

                ParsedDurationRecord result;
                if (!BalanceTimeDurationToRecord(roundedNs, largestUnit, &result))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Rounded Temporal.Duration is out of range"));
                }
                return CreateDuration(result, scriptContext);
            }

            Var EntryDurationTotal(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.Duration.prototype.total"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                TemporalDurationState* state = RequireState<TemporalDurationState>(
                    thisArg, TemporalKind::Duration, scriptContext, _u("Temporal.Duration.prototype.total"));
                ParsedDurationRecord rec = state->ToRecord();

                Var totalOf = args.Info.Count > 1 ? args[1] : undefinedVar;
                if (JavascriptOperators::IsUndefined(totalOf))
                {
                    ThrowTypeErrorMessage(scriptContext, _u("Temporal.Duration.prototype.total requires a totalOf argument"));
                }

                TemporalUnit unit = TemporalUnit::Unset;
                RelativeToRecord rel;
                memset(&rel, 0, sizeof(rel));
                if (VarIs<JavascriptString>(totalOf))
                {
                    unit = ParseTemporalUnitString(
                        VarTo<JavascriptString>(totalOf),
                        TemporalUnitGroup::DateTime,
                        false,
                        true);
                    if (unit == TemporalUnit::Unset)
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("unit"));
                    }
                }
                else
                {
                    RecyclableObject* options = GetOptionsObject(totalOf, scriptContext);
                    // Exact ECMA-262 alphabetical option read order: relativeTo, unit.
                    rel = GetTemporalRelativeToOption(options, scriptContext);
                    unit = GetTemporalUnitValuedOption(
                        options,
                        _u("unit"),
                        TemporalUnitGroup::DateTime,
                        false,
                        true,
                        true,
                        TemporalUnit::Unset,
                        scriptContext);
                }

                if (rel.hasZonedDateTime)
                {
                    double total = TotalRelativeDurationZonedDateTime(
                        rec, rel.zonedEpochNs, rel.zonedTimeZoneId, rel.calendarId, unit, scriptContext);
                    return JavascriptNumber::ToVarNoCheck(NormalizeZero(total), scriptContext);
                }

                if (rel.hasPlainDate)
                {
                    double total = TotalRelativeDurationPlainDate(rec, rel.plainDate, rel.calendarId, unit, scriptContext);
                    return JavascriptNumber::ToVarNoCheck(NormalizeZero(total), scriptContext);
                }

                if (rec.years != 0.0 || rec.months != 0.0 || rec.weeks != 0.0 || IsCalendarUnit(unit))
                {
                    ThrowRangeErrorMessage(
                        scriptContext,
                        _u("Temporal.Duration.prototype.total requires relativeTo for years, months, or weeks"));
                }

                UInt128 unitNs = static_cast<UInt128>(UnitToNanoseconds(unit));
                double total = Int128DivToDouble(rec.totalTimeNs, unitNs);
                return JavascriptNumber::ToVarNoCheck(NormalizeZero(total), scriptContext);
            }

            Var EntryDurationToString(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.Duration.prototype.toString"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                TemporalDurationState* state = RequireState<TemporalDurationState>(
                    thisArg, TemporalKind::Duration, scriptContext, _u("Temporal.Duration.prototype.toString"));
                ParsedDurationRecord rec = state->ToRecord();

                Var optionsVar = args.Info.Count > 1 ? args[1] : undefinedVar;
                RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);

                // Exact ECMA-262 alphabetical option read order:
                // fractionalSecondDigits, roundingMode, smallestUnit.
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
                    smallestUnit != TemporalUnit::Second &&
                    smallestUnit != TemporalUnit::Millisecond &&
                    smallestUnit != TemporalUnit::Microsecond &&
                    smallestUnit != TemporalUnit::Nanosecond)
                {
                    ThrowRangeErrorMessage(scriptContext, _u("smallestUnit"));
                }

                SecondsStringPrecisionRecord prec = ToSecondsStringPrecisionRecord(smallestUnit, digits);
                if (prec.unit == TemporalUnit::Nanosecond && prec.increment == 1)
                {
                    return FormatDurationToISOString(rec, prec.precision, scriptContext);
                }

                // Rounding path: round total time duration (days..nanoseconds) and balance
                // according to DefaultTemporalLargestUnit (clamped to Day for calendar units).
                TemporalUnit largestUnit = DefaultDurationLargestUnit(rec);
                TemporalUnit balanceLargest = (UnitRank(largestUnit) <= UnitRank(TemporalUnit::Day))
                    ? TemporalUnit::Day
                    : largestUnit;

                UInt128 incrementNs = static_cast<UInt128>(prec.increment) *
                    static_cast<UInt128>(UnitToNanoseconds(prec.unit));
                Int128 roundedTimeNs = RoundNumberToIncrement(rec.totalTimeNs, incrementNs, roundingMode);
                if (AbsInt128(roundedTimeNs) >= kMaxTimeDurationLimitNs)
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Rounded Temporal.Duration is out of range"));
                }

                UInt128 years = AbsExactIntegralDouble(rec.years);
                UInt128 months = AbsExactIntegralDouble(rec.months);
                UInt128 weeks = AbsExactIntegralDouble(rec.weeks);

                int finalSign = 0;
                if (rec.years < 0.0 || rec.months < 0.0 || rec.weeks < 0.0 || roundedTimeNs < 0)
                {
                    finalSign = -1;
                }
                else if (rec.years > 0.0 || rec.months > 0.0 || rec.weeks > 0.0 || roundedTimeNs > 0)
                {
                    finalSign = 1;
                }

                UInt128 rem = AbsInt128(roundedTimeNs);
                UInt128 days = 0;
                UInt128 hours = 0;
                UInt128 minutes = 0;
                if (balanceLargest == TemporalUnit::Day)
                {
                    days = rem / static_cast<UInt128>(kNsPerDay);
                    rem %= static_cast<UInt128>(kNsPerDay);
                }
                if (UnitRank(balanceLargest) <= UnitRank(TemporalUnit::Hour))
                {
                    hours = rem / static_cast<UInt128>(kNsPerHour);
                    rem %= static_cast<UInt128>(kNsPerHour);
                }
                if (UnitRank(balanceLargest) <= UnitRank(TemporalUnit::Minute))
                {
                    minutes = rem / static_cast<UInt128>(kNsPerMinute);
                    rem %= static_cast<UInt128>(kNsPerMinute);
                }

                return FormatDurationComponentsToISOString(
                    finalSign,
                    years,
                    months,
                    weeks,
                    days,
                    hours,
                    minutes,
                    rem,
                    prec.precision,
                    scriptContext);
            }

            Var EntryDurationToJSON(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.Duration.prototype.toJSON"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                TemporalDurationState* state = RequireState<TemporalDurationState>(
                    thisArg, TemporalKind::Duration, scriptContext, _u("Temporal.Duration.prototype.toJSON"));
                return FormatDurationToISOString(state->ToRecord(), kPrecisionAuto, scriptContext);
            }

            Var EntryDurationToLocaleString(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.Duration.prototype.toLocaleString"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                TemporalDurationState* state = RequireState<TemporalDurationState>(
                    thisArg, TemporalKind::Duration, scriptContext, _u("Temporal.Duration.prototype.toLocaleString"));
                ParsedDurationRecord rec = state->ToRecord();

#ifdef INTL_ICU
                if (scriptContext->IsIntlEnabled())
                {
                    Var locales = args.Info.Count > 1 ? args[1] : undefinedVar;
                    Var options = args.Info.Count > 2 ? args[2] : undefinedVar;
                    return IntlDurationFormat::FormatDurationRecord(rec, locales, options, scriptContext);
                }
#endif
                return FormatDurationToISOString(rec, kPrecisionAuto, scriptContext);
            }

            Var EntryDurationValueOf(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.Duration.prototype.valueOf"));
                Assert(!(callInfo.Flags & CallFlags_New));

                ThrowTypeErrorMessage(scriptContext, _u("Cannot convert Temporal.Duration to primitive value"));
            }
        } // namespace

        void InitializeDuration(JavascriptLibrary* library, DynamicObject* temporalObject)
        {
            Assert(library != nullptr && temporalObject != nullptr);

            RuntimeFunction* ctor = nullptr;
            DynamicObject* proto = RegisterTemporalClass(
                library,
                temporalObject,
                _u("Duration"),
                &gDurationNewInstanceInfo,
                0,
                _u("Temporal.Duration"),
                nullptr,
                &ctor);

            library->SetTemporalDurationPrototype(proto);

            // Static methods on Temporal.Duration
            AddTemporalMethod(library, ctor, _u("from"), &gDurationFromInfo, 1);
            AddTemporalMethod(library, ctor, _u("compare"), &gDurationCompareInfo, 2);

            // Prototype getters on Temporal.Duration.prototype
            AddTemporalGetter(library, proto, _u("years"), &gDurationGetYearsInfo);
            AddTemporalGetter(library, proto, _u("months"), &gDurationGetMonthsInfo);
            AddTemporalGetter(library, proto, _u("weeks"), &gDurationGetWeeksInfo);
            AddTemporalGetter(library, proto, _u("days"), &gDurationGetDaysInfo);
            AddTemporalGetter(library, proto, _u("hours"), &gDurationGetHoursInfo);
            AddTemporalGetter(library, proto, _u("minutes"), &gDurationGetMinutesInfo);
            AddTemporalGetter(library, proto, _u("seconds"), &gDurationGetSecondsInfo);
            AddTemporalGetter(library, proto, _u("milliseconds"), &gDurationGetMillisecondsInfo);
            AddTemporalGetter(library, proto, _u("microseconds"), &gDurationGetMicrosecondsInfo);
            AddTemporalGetter(library, proto, _u("nanoseconds"), &gDurationGetNanosecondsInfo);
            AddTemporalGetter(library, proto, _u("sign"), &gDurationGetSignInfo);
            AddTemporalGetter(library, proto, _u("blank"), &gDurationGetBlankInfo);

            // Prototype methods on Temporal.Duration.prototype
            AddTemporalMethod(library, proto, _u("with"), &gDurationWithInfo, 1);
            AddTemporalMethod(library, proto, _u("negated"), &gDurationNegatedInfo, 0);
            AddTemporalMethod(library, proto, _u("abs"), &gDurationAbsInfo, 0);
            AddTemporalMethod(library, proto, _u("add"), &gDurationAddInfo, 1);
            AddTemporalMethod(library, proto, _u("subtract"), &gDurationSubtractInfo, 1);
            AddTemporalMethod(library, proto, _u("round"), &gDurationRoundInfo, 1);
            AddTemporalMethod(library, proto, _u("total"), &gDurationTotalInfo, 1);
            AddTemporalMethod(library, proto, _u("toString"), &gDurationToStringInfo, 0);
            AddTemporalMethod(library, proto, _u("toJSON"), &gDurationToJSONInfo, 0);
            AddTemporalMethod(library, proto, _u("toLocaleString"), &gDurationToLocaleStringInfo, 0);
            AddTemporalMethod(library, proto, _u("valueOf"), &gDurationValueOfInfo, 0);
            proto->SetHasNoEnumerableProperties(true);
        }

        int DurationSign(const ParsedDurationRecord& rec)
        {
            const double fields[10] = {
                rec.years, rec.months, rec.weeks, rec.days,
                rec.hours, rec.minutes, rec.seconds,
                rec.milliseconds, rec.microseconds, rec.nanoseconds
            };
            for (size_t i = 0; i < 10; ++i)
            {
                if (fields[i] < 0.0)
                {
                    return -1;
                }
                if (fields[i] > 0.0)
                {
                    return 1;
                }
            }
            return 0;
        }

        TemporalUnit DefaultDurationLargestUnit(const ParsedDurationRecord& rec)
        {
            if (rec.years != 0.0) return TemporalUnit::Year;
            if (rec.months != 0.0) return TemporalUnit::Month;
            if (rec.weeks != 0.0) return TemporalUnit::Week;
            if (rec.days != 0.0) return TemporalUnit::Day;
            if (rec.hours != 0.0) return TemporalUnit::Hour;
            if (rec.minutes != 0.0) return TemporalUnit::Minute;
            if (rec.seconds != 0.0) return TemporalUnit::Second;
            if (rec.milliseconds != 0.0) return TemporalUnit::Millisecond;
            if (rec.microseconds != 0.0) return TemporalUnit::Microsecond;
            return TemporalUnit::Nanosecond;
        }

        bool IsValidDuration(const ParsedDurationRecord& rec, Int128* outTotalTimeNs)
        {
            const double fields[10] = {
                rec.years, rec.months, rec.weeks, rec.days,
                rec.hours, rec.minutes, rec.seconds,
                rec.milliseconds, rec.microseconds, rec.nanoseconds
            };

            int sign = 0;
            for (size_t i = 0; i < 10; ++i)
            {
                double v = fields[i];
                if (!NumberUtilities::IsFinite(v) || std::trunc(v) != v)
                {
                    return false;
                }
                if (v != 0.0)
                {
                    int curSign = (v < 0.0) ? -1 : 1;
                    if (sign == 0)
                    {
                        sign = curSign;
                    }
                    else if (sign != curSign)
                    {
                        return false;
                    }
                }
            }

            const double kMaxDateUnit = 4294967296.0;
            if (std::fabs(rec.years) >= kMaxDateUnit ||
                std::fabs(rec.months) >= kMaxDateUnit ||
                std::fabs(rec.weeks) >= kMaxDateUnit)
            {
                return false;
            }

            const double timeFields[7] = {
                rec.days, rec.hours, rec.minutes, rec.seconds,
                rec.milliseconds, rec.microseconds, rec.nanoseconds
            };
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
                double v = timeFields[k];
                if (v == 0.0)
                {
                    continue;
                }
                Int128 iv = 0;
                if (!TryFiniteIntegralDoubleToInt128(v, &iv))
                {
                    return false;
                }
                UInt128 absIv = AbsInt128(iv);
                if (absIv > (kMaxTimeDurationLimitNs - 1) / timeScales[k])
                {
                    return false;
                }
                UInt128 term = absIv * timeScales[k];
                if (term >= kMaxTimeDurationLimitNs - totalMagNs)
                {
                    return false;
                }
                totalMagNs += term;
            }

            if (outTotalTimeNs != nullptr)
            {
                *outTotalTimeNs = (sign < 0)
                    ? -static_cast<Int128>(totalMagNs)
                    : static_cast<Int128>(totalMagNs);
            }
            return true;
        }

        bool BalanceTimeDurationToRecord(
            Int128 totalTimeNs,
            TemporalUnit largestUnit,
            ParsedDurationRecord* outRec)
        {
            Assert(outRec != nullptr);
            memset(outRec, 0, sizeof(*outRec));

            if (AbsInt128(totalTimeNs) >= kMaxTimeDurationLimitNs)
            {
                return false;
            }

            int sign = (totalTimeNs < 0) ? -1 : ((totalTimeNs > 0) ? 1 : 0);
            UInt128 rem = AbsInt128(totalTimeNs);

            UInt128 d = 0, h = 0, m = 0, s = 0, ms = 0, us = 0, ns = 0;
            int rank = UnitRank(largestUnit);

            if (rank <= UnitRank(TemporalUnit::Day))
            {
                d = rem / static_cast<UInt128>(kNsPerDay);
                rem %= static_cast<UInt128>(kNsPerDay);
            }
            if (rank <= UnitRank(TemporalUnit::Hour))
            {
                h = rem / static_cast<UInt128>(kNsPerHour);
                rem %= static_cast<UInt128>(kNsPerHour);
            }
            if (rank <= UnitRank(TemporalUnit::Minute))
            {
                m = rem / static_cast<UInt128>(kNsPerMinute);
                rem %= static_cast<UInt128>(kNsPerMinute);
            }
            if (rank <= UnitRank(TemporalUnit::Second))
            {
                s = rem / static_cast<UInt128>(kNsPerSecond);
                rem %= static_cast<UInt128>(kNsPerSecond);
            }
            if (rank <= UnitRank(TemporalUnit::Millisecond))
            {
                ms = rem / static_cast<UInt128>(kNsPerMillisecond);
                rem %= static_cast<UInt128>(kNsPerMillisecond);
            }
            if (rank <= UnitRank(TemporalUnit::Microsecond))
            {
                us = rem / static_cast<UInt128>(kNsPerMicrosecond);
                rem %= static_cast<UInt128>(kNsPerMicrosecond);
            }
            ns = rem;

            auto toSignedDouble = [sign](UInt128 val) -> double
            {
                if (val == 0)
                {
                    return 0.0;
                }
                double dv = static_cast<double>(val);
                return sign < 0 ? -dv : dv;
            };

            outRec->days = toSignedDouble(d);
            outRec->hours = toSignedDouble(h);
            outRec->minutes = toSignedDouble(m);
            outRec->seconds = toSignedDouble(s);
            outRec->milliseconds = toSignedDouble(ms);
            outRec->microseconds = toSignedDouble(us);
            outRec->nanoseconds = toSignedDouble(ns);

            // Revalidate after IEEE-754 double rounding (e.g., 2^53*1e9 - 1 rounding up to 2^53*1e9).
            return IsValidDuration(*outRec, &outRec->totalTimeNs);
        }

        DynamicObject* CreateDuration(const ParsedDurationRecord& rec, ScriptContext* scriptContext)
        {
            Assert(scriptContext != nullptr);
            JavascriptLibrary* library = scriptContext->GetLibrary();
            library->EnsureTemporalObjectReady();
            DynamicObject* proto = library->GetTemporalDurationPrototype();
            Assert(proto != nullptr);

            DynamicObject* obj = library->CreateObject(proto);
            TemporalDurationState* state = TemporalDurationState::New(scriptContext->GetRecycler(), rec);
            BOOL attached = SetState(obj, state);
            AssertOrFailFast(attached != FALSE);
            return obj;
        }

        DynamicObject* CreateDurationWithNewTarget(
            const ParsedDurationRecord& rec,
            Var newTarget,
            ScriptContext* scriptContext)
        {
            Assert(scriptContext != nullptr);
            DynamicObject* obj = OrdinaryCreateFromConstructor(
                newTarget,
                scriptContext,
                &JavascriptLibrary::GetTemporalDurationPrototype);
            TemporalDurationState* state = TemporalDurationState::New(scriptContext->GetRecycler(), rec);
            BOOL attached = SetState(obj, state);
            AssertOrFailFast(attached != FALSE);
            return obj;
        }

        bool TryGetDuration(Var val, ParsedDurationRecord* outDuration)
        {
            Assert(outDuration != nullptr);
            TemporalDurationState* state = TryGetState<TemporalDurationState>(val, TemporalKind::Duration);
            if (state == nullptr)
            {
                return false;
            }
            *outDuration = state->ToRecord();
            return true;
        }

        void ToTemporalDurationRecord(
            Var item,
            ParsedDurationRecord* outDuration,
            ScriptContext* scriptContext)
        {
            Assert(outDuration != nullptr && scriptContext != nullptr);
            if (TryGetDuration(item, outDuration))
            {
                return;
            }
            ParseDurationLikeArgument(item, outDuration, scriptContext);
        }

        const char16* TryGetDurationDebuggerDisplayName(const FunctionInfo* functionInfo)
        {
            if (functionInfo == &gDurationNewInstanceInfo) return _u("Temporal.Duration");
            if (functionInfo == &gDurationFromInfo) return _u("Temporal.Duration.from");
            if (functionInfo == &gDurationCompareInfo) return _u("Temporal.Duration.compare");
            if (functionInfo == &gDurationGetYearsInfo) return _u("get Temporal.Duration.prototype.years");
            if (functionInfo == &gDurationGetMonthsInfo) return _u("get Temporal.Duration.prototype.months");
            if (functionInfo == &gDurationGetWeeksInfo) return _u("get Temporal.Duration.prototype.weeks");
            if (functionInfo == &gDurationGetDaysInfo) return _u("get Temporal.Duration.prototype.days");
            if (functionInfo == &gDurationGetHoursInfo) return _u("get Temporal.Duration.prototype.hours");
            if (functionInfo == &gDurationGetMinutesInfo) return _u("get Temporal.Duration.prototype.minutes");
            if (functionInfo == &gDurationGetSecondsInfo) return _u("get Temporal.Duration.prototype.seconds");
            if (functionInfo == &gDurationGetMillisecondsInfo) return _u("get Temporal.Duration.prototype.milliseconds");
            if (functionInfo == &gDurationGetMicrosecondsInfo) return _u("get Temporal.Duration.prototype.microseconds");
            if (functionInfo == &gDurationGetNanosecondsInfo) return _u("get Temporal.Duration.prototype.nanoseconds");
            if (functionInfo == &gDurationGetSignInfo) return _u("get Temporal.Duration.prototype.sign");
            if (functionInfo == &gDurationGetBlankInfo) return _u("get Temporal.Duration.prototype.blank");
            if (functionInfo == &gDurationWithInfo) return _u("Temporal.Duration.prototype.with");
            if (functionInfo == &gDurationNegatedInfo) return _u("Temporal.Duration.prototype.negated");
            if (functionInfo == &gDurationAbsInfo) return _u("Temporal.Duration.prototype.abs");
            if (functionInfo == &gDurationAddInfo) return _u("Temporal.Duration.prototype.add");
            if (functionInfo == &gDurationSubtractInfo) return _u("Temporal.Duration.prototype.subtract");
            if (functionInfo == &gDurationRoundInfo) return _u("Temporal.Duration.prototype.round");
            if (functionInfo == &gDurationTotalInfo) return _u("Temporal.Duration.prototype.total");
            if (functionInfo == &gDurationToStringInfo) return _u("Temporal.Duration.prototype.toString");
            if (functionInfo == &gDurationToJSONInfo) return _u("Temporal.Duration.prototype.toJSON");
            if (functionInfo == &gDurationToLocaleStringInfo) return _u("Temporal.Duration.prototype.toLocaleString");
            if (functionInfo == &gDurationValueOfInfo) return _u("Temporal.Duration.prototype.valueOf");
            return nullptr;
        }
    } // namespace Temporal
} // namespace Js
