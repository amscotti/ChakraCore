//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#include "RuntimeLibraryPch.h"
#include "Library/TemporalPlainTime.h"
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
// Resource / creation call:   TemporalPlainTimeState allocated via RecyclerNewLeaf inside
//                             CreatePlainTime / CreatePlainTimeWithNewTarget; static FunctionInfo
//                             descriptors live in read-only static storage inside this TU.
// Domain / allocator:         Recycler leaf heap (TemporalPlainTimeState contains only POD fields:
//                             HiddenObjectState header + 6 int32 time components). Zero GC
//                             pointers, zero native heap handles, zero finalizer needed.
// Physical base / release:    Owned exclusively by Recycler via owning DynamicObject's
//                             InternalPropertyIds::HiddenObject internal property.
// Logical / borrowed views:   All methods copy PlainTimeRecord by value onto the C++ stack before
//                             performing any user-visible coercion, option read, or delegation to
//                             IntlDateTimeFormat. No TemporalPlainTimeState* pointer is
//                             dereferenced across user-code reentrancy or GC allocations.
// Owner / transfer point:     Created in CreatePlainTime / CreatePlainTimeWithNewTarget and
//                             published via SetState(obj, state) before returning obj to script.
// Borrow invalidation:        Validated via RequireState<TemporalPlainTimeState> / TryGetPlainTime
//                             through HiddenObjectState (magic + HiddenObjectStateDomain::Temporal
//                             + TemporalKind::PlainTime). Cross-realm receivers are supported via
//                             DynamicObject::TryVarToBaseDynamicObject.
// Reentrancy:                 Constructor runs ToIntegerWithTruncation on all 6 arguments and
//                             validates IsValidPlainTime before OrdinaryCreateFromConstructor.
//                             from/with/add/subtract/until/since/round/equals/toString complete
//                             all JS property reads and coercions in exact ECMA-262 order before
//                             performing modular 24-hour arithmetic or Intl/ICU formatting.
//                             Now.plainTimeISO resolves the timeZone argument before querying
//                             the system clock and ICU time-zone offset.
// Thread / context:           Owning ScriptContext thread only.
// Bounds / exhaustion:        Hour [0,23], minute/second [0,59], ms/us/ns [0,999]; constrain mode
//                             clamps finite doubles before int32 conversion to prevent UB.
// Tests:                      test/Temporal/temporal_t2_duration_time.js (under -CollectGarbage,
//                             -intl-, ASan, UBSan, FullJIT) and Test262 Temporal.PlainTime +
//                             Temporal.Now.plainTimeISO + intl402/Temporal/PlainTime suites.

namespace Js
{
    namespace Temporal
    {
        namespace
        {
            Var EntryNowPlainTimeISO(RecyclableObject* function, CallInfo callInfo, ...);

            Var EntryPlainTimeNewInstance(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainTimeFrom(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainTimeCompare(RecyclableObject* function, CallInfo callInfo, ...);

            Var EntryPlainTimeGetHour(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainTimeGetMinute(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainTimeGetSecond(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainTimeGetMillisecond(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainTimeGetMicrosecond(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainTimeGetNanosecond(RecyclableObject* function, CallInfo callInfo, ...);

            Var EntryPlainTimeWith(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainTimeAdd(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainTimeSubtract(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainTimeUntil(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainTimeSince(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainTimeRound(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainTimeEquals(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainTimeToString(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainTimeToJSON(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainTimeToLocaleString(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryPlainTimeValueOf(RecyclableObject* function, CallInfo callInfo, ...);

            FunctionInfo gNowPlainTimeISOInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryNowPlainTimeISO),
                FunctionInfo::ErrorOnNew);

            FunctionInfo gPlainTimeNewInstanceInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainTimeNewInstance),
                FunctionInfo::SkipDefaultNewObject);
            FunctionInfo gPlainTimeFromInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainTimeFrom),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainTimeCompareInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainTimeCompare),
                FunctionInfo::ErrorOnNew);

            FunctionInfo gPlainTimeGetHourInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainTimeGetHour),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainTimeGetMinuteInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainTimeGetMinute),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainTimeGetSecondInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainTimeGetSecond),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainTimeGetMillisecondInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainTimeGetMillisecond),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainTimeGetMicrosecondInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainTimeGetMicrosecond),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainTimeGetNanosecondInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainTimeGetNanosecond),
                FunctionInfo::ErrorOnNew);

            FunctionInfo gPlainTimeWithInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainTimeWith),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainTimeAddInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainTimeAdd),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainTimeSubtractInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainTimeSubtract),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainTimeUntilInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainTimeUntil),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainTimeSinceInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainTimeSince),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainTimeRoundInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainTimeRound),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainTimeEqualsInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainTimeEquals),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainTimeToStringInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainTimeToString),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainTimeToJSONInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainTimeToJSON),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainTimeToLocaleStringInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainTimeToLocaleString),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gPlainTimeValueOfInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryPlainTimeValueOf),
                FunctionInfo::ErrorOnNew);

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

            PlainTimeRecord RegulateTime(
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
                    ThrowRangeErrorMessage(scriptContext, _u("Temporal.PlainTime field out of range"));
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
                // Time-only portion (hours..nanoseconds), ignoring years/months/weeks/days per ES2026.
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

            DynamicObject* AddOrSubtractPlainTime(
                Var thisArg,
                Var durationLike,
                bool isSubtract,
                ScriptContext* scriptContext,
                const char16* methodName)
            {
                TemporalPlainTimeState* state = RequireState<TemporalPlainTimeState>(
                    thisArg, TemporalKind::PlainTime, scriptContext, methodName);
                PlainTimeRecord base = state->ToRecord();

                ParsedDurationRecord dur;
                ToTemporalDurationRecord(durationLike, &dur, scriptContext);

                Int128 deltaNs = ExtractTimeOnlyNanoseconds(dur);
                if (isSubtract)
                {
                    deltaNs = -deltaNs;
                }

                Int128 baseNs = PlainTimeToNanoseconds(base);
                Int128 wrappedNs = FloorMod128(baseNs + deltaNs, kNsPerDay);
                return CreatePlainTime(NanosecondsToPlainTime(wrappedNs), scriptContext);
            }

            DynamicObject* DifferencePlainTime(
                Var thisArg,
                Var otherArg,
                Var optionsVar,
                bool isSince,
                ScriptContext* scriptContext,
                const char16* methodName)
            {
                TemporalPlainTimeState* state = RequireState<TemporalPlainTimeState>(
                    thisArg, TemporalKind::PlainTime, scriptContext, methodName);
                PlainTimeRecord t1 = state->ToRecord();
                PlainTimeRecord t2 = ToTemporalPlainTimeRecord(otherArg, nullptr, false, scriptContext);

                RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);
                DifferenceSettings settings = GetDifferenceSettings(
                    isSince,
                    options,
                    TemporalUnitGroup::Time,
                    TemporalUnit::Nanosecond,
                    TemporalUnit::Hour,
                    false,
                    scriptContext);

                Int128 diffNs = PlainTimeToNanoseconds(t2) - PlainTimeToNanoseconds(t1);
                UInt128 unitNs = static_cast<UInt128>(UnitToNanoseconds(settings.smallestUnit));
                UInt128 incrementNs = static_cast<UInt128>(settings.roundingIncrement) * unitNs;
                Int128 roundedNs = RoundNumberToIncrement(diffNs, incrementNs, settings.roundingMode);
                if (isSince)
                {
                    roundedNs = -roundedNs;
                }

                ParsedDurationRecord result;
                if (!BalanceTimeDurationToRecord(roundedNs, settings.largestUnit, &result))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Resulting Temporal.Duration is out of range"));
                }
                return CreateDuration(result, scriptContext);
            }

            Var EntryNowPlainTimeISO(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.Now.plainTimeISO"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var tzArg = args.Info.Count > 1 ? args[1] : scriptContext->GetLibrary()->GetUndefined();
                char tzId[128] = { 0 };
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
                    ThrowRangeErrorMessage(scriptContext, _u("Failed to resolve time zone offset"));
                }

                Int128 localNs = epochNs + offsetNs;
                int32 year = 0, month = 0, day = 0;
                PlainTimeRecord rec = {};
                EpochNanosecondsToIsoDateTime(
                    localNs,
                    &year,
                    &month,
                    &day,
                    &rec.hour,
                    &rec.minute,
                    &rec.second,
                    &rec.millisecond,
                    &rec.microsecond,
                    &rec.nanosecond);
                return CreatePlainTime(rec, scriptContext);
            }

            Var EntryPlainTimeNewInstance(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainTime"));

                if (!(callInfo.Flags & CallFlags_New))
                {
                    JavascriptError::ThrowTypeError(
                        scriptContext,
                        JSERR_ClassConstructorCannotBeCalledWithoutNew,
                        _u("Temporal.PlainTime"));
                }
                Var newTarget = args.HasNewTarget() ? args.GetNewTarget() : function;
                if (newTarget == nullptr || JavascriptOperators::IsUndefined(newTarget))
                {
                    JavascriptError::ThrowTypeError(
                        scriptContext,
                        JSERR_ClassConstructorCannotBeCalledWithoutNew,
                        _u("Temporal.PlainTime"));
                }

                static const char16* const kArgNames[6] = {
                    _u("hour"),
                    _u("minute"),
                    _u("second"),
                    _u("millisecond"),
                    _u("microsecond"),
                    _u("nanosecond")
                };

                double vals[6] = { 0 };
                for (unsigned i = 0; i < 6; ++i)
                {
                    if (args.Info.Count > i + 1 && !JavascriptOperators::IsUndefined(args[i + 1]))
                    {
                        vals[i] = ToIntegerWithTruncation(args[i + 1], scriptContext, kArgNames[i]);
                    }
                }

                PlainTimeRecord rec = RegulateTime(
                    vals[0], vals[1], vals[2], vals[3], vals[4], vals[5],
                    TemporalOverflow::Reject,
                    scriptContext);
                return CreatePlainTimeWithNewTarget(rec, newTarget, scriptContext);
            }

            Var EntryPlainTimeFrom(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainTime.from"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var item = args.Info.Count > 1 ? args[1] : undefinedVar;
                Var options = args.Info.Count > 2 ? args[2] : undefinedVar;
                PlainTimeRecord rec = ToTemporalPlainTimeRecord(item, options, true, scriptContext);
                return CreatePlainTime(rec, scriptContext);
            }

            Var EntryPlainTimeCompare(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainTime.compare"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var one = args.Info.Count > 1 ? args[1] : undefinedVar;
                Var two = args.Info.Count > 2 ? args[2] : undefinedVar;

                PlainTimeRecord t1 = ToTemporalPlainTimeRecord(one, nullptr, false, scriptContext);
                PlainTimeRecord t2 = ToTemporalPlainTimeRecord(two, nullptr, false, scriptContext);
                Int128 ns1 = PlainTimeToNanoseconds(t1);
                Int128 ns2 = PlainTimeToNanoseconds(t2);
                int32 cmp = (ns1 < ns2) ? -1 : ((ns1 > ns2) ? 1 : 0);
                return TaggedInt::ToVarUnchecked(cmp);
            }

            Var EntryPlainTimeGetHour(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainTime.prototype.hour"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                TemporalPlainTimeState* state = RequireState<TemporalPlainTimeState>(
                    thisArg, TemporalKind::PlainTime, scriptContext, _u("get Temporal.PlainTime.prototype.hour"));
                return TaggedInt::ToVarUnchecked(state->GetHour());
            }

            Var EntryPlainTimeGetMinute(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainTime.prototype.minute"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                TemporalPlainTimeState* state = RequireState<TemporalPlainTimeState>(
                    thisArg, TemporalKind::PlainTime, scriptContext, _u("get Temporal.PlainTime.prototype.minute"));
                return TaggedInt::ToVarUnchecked(state->GetMinute());
            }

            Var EntryPlainTimeGetSecond(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainTime.prototype.second"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                TemporalPlainTimeState* state = RequireState<TemporalPlainTimeState>(
                    thisArg, TemporalKind::PlainTime, scriptContext, _u("get Temporal.PlainTime.prototype.second"));
                return TaggedInt::ToVarUnchecked(state->GetSecond());
            }

            Var EntryPlainTimeGetMillisecond(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainTime.prototype.millisecond"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                TemporalPlainTimeState* state = RequireState<TemporalPlainTimeState>(
                    thisArg, TemporalKind::PlainTime, scriptContext, _u("get Temporal.PlainTime.prototype.millisecond"));
                return TaggedInt::ToVarUnchecked(state->GetMillisecond());
            }

            Var EntryPlainTimeGetMicrosecond(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainTime.prototype.microsecond"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                TemporalPlainTimeState* state = RequireState<TemporalPlainTimeState>(
                    thisArg, TemporalKind::PlainTime, scriptContext, _u("get Temporal.PlainTime.prototype.microsecond"));
                return TaggedInt::ToVarUnchecked(state->GetMicrosecond());
            }

            Var EntryPlainTimeGetNanosecond(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.PlainTime.prototype.nanosecond"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                TemporalPlainTimeState* state = RequireState<TemporalPlainTimeState>(
                    thisArg, TemporalKind::PlainTime, scriptContext, _u("get Temporal.PlainTime.prototype.nanosecond"));
                return TaggedInt::ToVarUnchecked(state->GetNanosecond());
            }

            Var EntryPlainTimeWith(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainTime.prototype.with"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                TemporalPlainTimeState* state = RequireState<TemporalPlainTimeState>(
                    thisArg, TemporalKind::PlainTime, scriptContext, _u("Temporal.PlainTime.prototype.with"));
                PlainTimeRecord base = state->ToRecord();

                Var timeLike = args.Info.Count > 1 ? args[1] : undefinedVar;
                Var optionsVar = args.Info.Count > 2 ? args[2] : undefinedVar;

                // IsPartialTemporalObject: must be a non-Temporal object without calendar or timeZone.
                if (!JavascriptOperators::IsObject(timeLike) || TryGetAnyState(timeLike) != nullptr)
                {
                    ThrowTypeErrorMessage(scriptContext, _u("Temporal.PlainTime.prototype.with requires a partial time object"));
                }
                RecyclableObject* obj = VarTo<RecyclableObject>(timeLike);

                PropertyId calPid = scriptContext->GetOrAddPropertyIdTracked(_u("calendar"), 8);
                Var calVal = JavascriptOperators::GetProperty(obj, calPid, scriptContext);
                if (!JavascriptOperators::IsUndefined(calVal))
                {
                    ThrowTypeErrorMessage(scriptContext, _u("Temporal.PlainTime.prototype.with object must not have calendar"));
                }
                PropertyId tzPid = scriptContext->GetOrAddPropertyIdTracked(_u("timeZone"), 8);
                Var tzVal = JavascriptOperators::GetProperty(obj, tzPid, scriptContext);
                if (!JavascriptOperators::IsUndefined(tzVal))
                {
                    ThrowTypeErrorMessage(scriptContext, _u("Temporal.PlainTime.prototype.with object must not have timeZone"));
                }

                // Exact ECMA-262 alphabetical property read order:
                // hour, microsecond, millisecond, minute, nanosecond, second.
                static const char16* const kFieldNames[6] = {
                    _u("hour"),
                    _u("microsecond"),
                    _u("millisecond"),
                    _u("minute"),
                    _u("nanosecond"),
                    _u("second")
                };
                double vals[6] = {
                    static_cast<double>(base.hour),
                    static_cast<double>(base.microsecond),
                    static_cast<double>(base.millisecond),
                    static_cast<double>(base.minute),
                    static_cast<double>(base.nanosecond),
                    static_cast<double>(base.second)
                };

                bool anyDefined = false;
                for (size_t i = 0; i < 6; ++i)
                {
                    PropertyId pid = scriptContext->GetOrAddPropertyIdTracked(
                        kFieldNames[i],
                        static_cast<charcount_t>(wcslen(kFieldNames[i])));
                    Var propVal = JavascriptOperators::GetProperty(obj, pid, scriptContext);
                    if (!JavascriptOperators::IsUndefined(propVal))
                    {
                        anyDefined = true;
                        vals[i] = ToIntegerWithTruncation(propVal, scriptContext, kFieldNames[i]);
                    }
                }

                if (!anyDefined)
                {
                    ThrowTypeErrorMessage(
                        scriptContext,
                        _u("Temporal.PlainTime.prototype.with object must define at least one time field"));
                }

                RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);
                TemporalOverflow overflow = GetTemporalOverflowOption(options, scriptContext);

                PlainTimeRecord result = RegulateTime(
                    vals[0], vals[3], vals[5], vals[2], vals[1], vals[4],
                    overflow,
                    scriptContext);
                return CreatePlainTime(result, scriptContext);
            }

            Var EntryPlainTimeAdd(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainTime.prototype.add"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                Var dur = args.Info.Count > 1 ? args[1] : undefinedVar;
                return AddOrSubtractPlainTime(thisArg, dur, false, scriptContext, _u("Temporal.PlainTime.prototype.add"));
            }

            Var EntryPlainTimeSubtract(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainTime.prototype.subtract"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                Var dur = args.Info.Count > 1 ? args[1] : undefinedVar;
                return AddOrSubtractPlainTime(thisArg, dur, true, scriptContext, _u("Temporal.PlainTime.prototype.subtract"));
            }

            Var EntryPlainTimeUntil(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainTime.prototype.until"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                Var other = args.Info.Count > 1 ? args[1] : undefinedVar;
                Var options = args.Info.Count > 2 ? args[2] : undefinedVar;
                return DifferencePlainTime(thisArg, other, options, false, scriptContext, _u("Temporal.PlainTime.prototype.until"));
            }

            Var EntryPlainTimeSince(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainTime.prototype.since"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                Var other = args.Info.Count > 1 ? args[1] : undefinedVar;
                Var options = args.Info.Count > 2 ? args[2] : undefinedVar;
                return DifferencePlainTime(thisArg, other, options, true, scriptContext, _u("Temporal.PlainTime.prototype.since"));
            }

            Var EntryPlainTimeRound(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainTime.prototype.round"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                TemporalPlainTimeState* state = RequireState<TemporalPlainTimeState>(
                    thisArg, TemporalKind::PlainTime, scriptContext, _u("Temporal.PlainTime.prototype.round"));
                PlainTimeRecord base = state->ToRecord();

                Var roundTo = args.Info.Count > 1 ? args[1] : undefinedVar;
                if (JavascriptOperators::IsUndefined(roundTo))
                {
                    ThrowTypeErrorMessage(scriptContext, _u("Temporal.PlainTime.prototype.round requires a roundTo argument"));
                }

                TemporalUnit smallestUnit = TemporalUnit::Unset;
                int64 roundingIncrement = 1;
                TemporalRoundingMode roundingMode = TemporalRoundingMode::HalfExpand;

                if (VarIs<JavascriptString>(roundTo))
                {
                    smallestUnit = ParseTemporalUnitString(
                        VarTo<JavascriptString>(roundTo),
                        TemporalUnitGroup::Time,
                        false,
                        false);
                    if (smallestUnit == TemporalUnit::Unset)
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("smallestUnit"));
                    }
                }
                else
                {
                    RecyclableObject* options = GetOptionsObject(roundTo, scriptContext);
                    // Exact ECMA-262 alphabetical option read order:
                    // roundingIncrement, roundingMode, smallestUnit.
                    roundingIncrement = GetRoundingIncrementOption(options, scriptContext);
                    roundingMode = GetRoundingModeOption(options, TemporalRoundingMode::HalfExpand, scriptContext);
                    smallestUnit = GetTemporalUnitValuedOption(
                        options,
                        _u("smallestUnit"),
                        TemporalUnitGroup::Time,
                        false,
                        false,
                        true,
                        TemporalUnit::Unset,
                        scriptContext);
                }

                int64 maximum = 0;
                switch (smallestUnit)
                {
                case TemporalUnit::Hour: maximum = 24; break;
                case TemporalUnit::Minute: maximum = 60; break;
                case TemporalUnit::Second: maximum = 60; break;
                case TemporalUnit::Millisecond: maximum = 1000; break;
                case TemporalUnit::Microsecond: maximum = 1000; break;
                case TemporalUnit::Nanosecond: maximum = 1000; break;
                default:
                    ThrowRangeErrorMessage(scriptContext, _u("smallestUnit"));
                }
                ValidateTemporalRoundingIncrement(roundingIncrement, maximum, false, scriptContext);

                Int128 baseNs = PlainTimeToNanoseconds(base);
                UInt128 incrementNs = static_cast<UInt128>(roundingIncrement) *
                    static_cast<UInt128>(UnitToNanoseconds(smallestUnit));
                Int128 roundedNs = RoundNumberToIncrement(baseNs, incrementNs, roundingMode);
                Int128 wrappedNs = FloorMod128(roundedNs, kNsPerDay);
                return CreatePlainTime(NanosecondsToPlainTime(wrappedNs), scriptContext);
            }

            Var EntryPlainTimeEquals(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainTime.prototype.equals"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                TemporalPlainTimeState* state = RequireState<TemporalPlainTimeState>(
                    thisArg, TemporalKind::PlainTime, scriptContext, _u("Temporal.PlainTime.prototype.equals"));
                PlainTimeRecord t1 = state->ToRecord();

                Var other = args.Info.Count > 1 ? args[1] : undefinedVar;
                PlainTimeRecord t2 = ToTemporalPlainTimeRecord(other, nullptr, false, scriptContext);
                bool eq = (PlainTimeToNanoseconds(t1) == PlainTimeToNanoseconds(t2));
                return scriptContext->GetLibrary()->GetTrueOrFalse(eq);
            }

            Var EntryPlainTimeToString(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainTime.prototype.toString"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                TemporalPlainTimeState* state = RequireState<TemporalPlainTimeState>(
                    thisArg, TemporalKind::PlainTime, scriptContext, _u("Temporal.PlainTime.prototype.toString"));
                PlainTimeRecord base = state->ToRecord();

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
                    smallestUnit != TemporalUnit::Minute &&
                    smallestUnit != TemporalUnit::Second &&
                    smallestUnit != TemporalUnit::Millisecond &&
                    smallestUnit != TemporalUnit::Microsecond &&
                    smallestUnit != TemporalUnit::Nanosecond)
                {
                    ThrowRangeErrorMessage(scriptContext, _u("smallestUnit"));
                }

                SecondsStringPrecisionRecord prec = ToSecondsStringPrecisionRecord(smallestUnit, digits);
                Int128 baseNs = PlainTimeToNanoseconds(base);
                UInt128 incrementNs = static_cast<UInt128>(prec.increment) *
                    static_cast<UInt128>(UnitToNanoseconds(prec.unit));
                Int128 roundedNs = RoundNumberToIncrement(baseNs, incrementNs, roundingMode);
                PlainTimeRecord formatted = NanosecondsToPlainTime(FloorMod128(roundedNs, kNsPerDay));

                return FormatISOTime(
                    formatted.hour,
                    formatted.minute,
                    formatted.second,
                    formatted.millisecond,
                    formatted.microsecond,
                    formatted.nanosecond,
                    prec.precision,
                    scriptContext);
            }

            Var EntryPlainTimeToJSON(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainTime.prototype.toJSON"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                TemporalPlainTimeState* state = RequireState<TemporalPlainTimeState>(
                    thisArg, TemporalKind::PlainTime, scriptContext, _u("Temporal.PlainTime.prototype.toJSON"));
                PlainTimeRecord rec = state->ToRecord();
                return FormatISOTime(
                    rec.hour, rec.minute, rec.second, rec.millisecond, rec.microsecond, rec.nanosecond,
                    kPrecisionAuto, scriptContext);
            }

            Var EntryPlainTimeToLocaleString(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainTime.prototype.toLocaleString"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                TemporalPlainTimeState* state = RequireState<TemporalPlainTimeState>(
                    thisArg, TemporalKind::PlainTime, scriptContext, _u("Temporal.PlainTime.prototype.toLocaleString"));
                PlainTimeRecord rec = state->ToRecord();

#ifdef INTL_ICU
                if (scriptContext->IsIntlEnabled())
                {
                    Var locales = args.Info.Count > 1 ? args[1] : undefinedVar;
                    Var options = args.Info.Count > 2 ? args[2] : undefinedVar;
                    IntlDateTimeFormat::TemporalFormatInput input = {};
                    input.kind = IntlDateTimeFormat::TemporalFormatKind::PlainTime;
                    input.epochMs = static_cast<double>(
                        (static_cast<int64>(rec.hour) * 3600LL +
                         static_cast<int64>(rec.minute) * 60LL +
                         static_cast<int64>(rec.second)) * 1000LL +
                        static_cast<int64>(rec.millisecond));
                    return IntlDateTimeFormat::FormatTemporalToLocaleString(
                        input, locales, options, scriptContext);
                }
#endif
                return FormatISOTime(
                    rec.hour, rec.minute, rec.second, rec.millisecond, rec.microsecond, rec.nanosecond,
                    kPrecisionAuto, scriptContext);
            }

            Var EntryPlainTimeValueOf(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.PlainTime.prototype.valueOf"));
                Assert(!(callInfo.Flags & CallFlags_New));

                ThrowTypeErrorMessage(scriptContext, _u("Cannot convert Temporal.PlainTime to primitive value"));
            }
        } // namespace

        void InitializeNowPlainTime(JavascriptLibrary* library, DynamicObject* nowObject)
        {
            Assert(library != nullptr && nowObject != nullptr);
            AddTemporalMethod(library, nowObject, _u("plainTimeISO"), &gNowPlainTimeISOInfo, 0);
        }

        void InitializePlainTime(JavascriptLibrary* library, DynamicObject* temporalObject)
        {
            Assert(library != nullptr && temporalObject != nullptr);

            RuntimeFunction* ctor = nullptr;
            DynamicObject* proto = RegisterTemporalClass(
                library,
                temporalObject,
                _u("PlainTime"),
                &gPlainTimeNewInstanceInfo,
                0,
                _u("Temporal.PlainTime"),
                nullptr,
                &ctor);

            library->SetTemporalPlainTimePrototype(proto);

            // Static methods on Temporal.PlainTime
            AddTemporalMethod(library, ctor, _u("from"), &gPlainTimeFromInfo, 1);
            AddTemporalMethod(library, ctor, _u("compare"), &gPlainTimeCompareInfo, 2);

            // Prototype getters on Temporal.PlainTime.prototype
            AddTemporalGetter(library, proto, _u("hour"), &gPlainTimeGetHourInfo);
            AddTemporalGetter(library, proto, _u("minute"), &gPlainTimeGetMinuteInfo);
            AddTemporalGetter(library, proto, _u("second"), &gPlainTimeGetSecondInfo);
            AddTemporalGetter(library, proto, _u("millisecond"), &gPlainTimeGetMillisecondInfo);
            AddTemporalGetter(library, proto, _u("microsecond"), &gPlainTimeGetMicrosecondInfo);
            AddTemporalGetter(library, proto, _u("nanosecond"), &gPlainTimeGetNanosecondInfo);

            // Prototype methods on Temporal.PlainTime.prototype
            AddTemporalMethod(library, proto, _u("with"), &gPlainTimeWithInfo, 1);
            AddTemporalMethod(library, proto, _u("add"), &gPlainTimeAddInfo, 1);
            AddTemporalMethod(library, proto, _u("subtract"), &gPlainTimeSubtractInfo, 1);
            AddTemporalMethod(library, proto, _u("until"), &gPlainTimeUntilInfo, 1);
            AddTemporalMethod(library, proto, _u("since"), &gPlainTimeSinceInfo, 1);
            AddTemporalMethod(library, proto, _u("round"), &gPlainTimeRoundInfo, 1);
            AddTemporalMethod(library, proto, _u("equals"), &gPlainTimeEqualsInfo, 1);
            AddTemporalMethod(library, proto, _u("toString"), &gPlainTimeToStringInfo, 0);
            AddTemporalMethod(library, proto, _u("toJSON"), &gPlainTimeToJSONInfo, 0);
            AddTemporalMethod(library, proto, _u("toLocaleString"), &gPlainTimeToLocaleStringInfo, 0);
            AddTemporalMethod(library, proto, _u("valueOf"), &gPlainTimeValueOfInfo, 0);
            proto->SetHasNoEnumerableProperties(true);
        }

        bool IsValidPlainTime(int32 hour, int32 minute, int32 second, int32 ms, int32 us, int32 ns)
        {
            return hour >= 0 && hour <= 23 &&
                minute >= 0 && minute <= 59 &&
                second >= 0 && second <= 59 &&
                ms >= 0 && ms <= 999 &&
                us >= 0 && us <= 999 &&
                ns >= 0 && ns <= 999;
        }

        Int128 PlainTimeToNanoseconds(const PlainTimeRecord& rec)
        {
            return static_cast<Int128>(rec.hour) * kNsPerHour +
                static_cast<Int128>(rec.minute) * kNsPerMinute +
                static_cast<Int128>(rec.second) * kNsPerSecond +
                static_cast<Int128>(rec.millisecond) * kNsPerMillisecond +
                static_cast<Int128>(rec.microsecond) * kNsPerMicrosecond +
                static_cast<Int128>(rec.nanosecond);
        }

        PlainTimeRecord NanosecondsToPlainTime(Int128 dayNs)
        {
            Assert(dayNs >= 0 && dayNs < kNsPerDay);
            int64 nsVal = static_cast<int64>(dayNs);
            int64 totalSeconds = nsVal / 1000000000LL;
            int64 subSecNs = nsVal % 1000000000LL;

            PlainTimeRecord rec;
            rec.hour = static_cast<int32>(totalSeconds / 3600);
            rec.minute = static_cast<int32>((totalSeconds % 3600) / 60);
            rec.second = static_cast<int32>(totalSeconds % 60);
            rec.millisecond = static_cast<int32>(subSecNs / 1000000LL);
            rec.microsecond = static_cast<int32>((subSecNs / 1000LL) % 1000LL);
            rec.nanosecond = static_cast<int32>(subSecNs % 1000LL);
            return rec;
        }

        DynamicObject* CreatePlainTime(const PlainTimeRecord& rec, ScriptContext* scriptContext)
        {
            Assert(scriptContext != nullptr);
            Assert(IsValidPlainTime(rec.hour, rec.minute, rec.second, rec.millisecond, rec.microsecond, rec.nanosecond));

            JavascriptLibrary* library = scriptContext->GetLibrary();
            library->EnsureTemporalObjectReady();
            DynamicObject* proto = library->GetTemporalPlainTimePrototype();
            Assert(proto != nullptr);

            DynamicObject* obj = library->CreateObject(proto);
            TemporalPlainTimeState* state = TemporalPlainTimeState::New(scriptContext->GetRecycler(), rec);
            BOOL attached = SetState(obj, state);
            AssertOrFailFast(attached != FALSE);
            return obj;
        }

        DynamicObject* CreatePlainTimeWithNewTarget(
            const PlainTimeRecord& rec,
            Var newTarget,
            ScriptContext* scriptContext)
        {
            Assert(scriptContext != nullptr);
            Assert(IsValidPlainTime(rec.hour, rec.minute, rec.second, rec.millisecond, rec.microsecond, rec.nanosecond));

            DynamicObject* obj = OrdinaryCreateFromConstructor(
                newTarget,
                scriptContext,
                &JavascriptLibrary::GetTemporalPlainTimePrototype);
            TemporalPlainTimeState* state = TemporalPlainTimeState::New(scriptContext->GetRecycler(), rec);
            BOOL attached = SetState(obj, state);
            AssertOrFailFast(attached != FALSE);
            return obj;
        }

        bool TryGetPlainTime(Var val, PlainTimeRecord* outTime)
        {
            Assert(outTime != nullptr);
            TemporalPlainTimeState* state = TryGetState<TemporalPlainTimeState>(val, TemporalKind::PlainTime);
            if (state == nullptr)
            {
                return false;
            }
            *outTime = state->ToRecord();
            return true;
        }

        PlainTimeRecord ToTemporalPlainTimeRecord(
            Var item,
            Var optionsVar,
            bool hasOptions,
            ScriptContext* scriptContext)
        {
            Assert(scriptContext != nullptr);

            if (JavascriptOperators::IsObject(item))
            {
                PlainTimeRecord existing;
                if (TryGetPlainTime(item, &existing))
                {
                    if (hasOptions)
                    {
                        RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);
                        (void)GetTemporalOverflowOption(options, scriptContext);
                    }
                    return existing;
                }

                PlainDateTimeRecord existingDt;
                if (TryGetPlainDateTime(item, &existingDt))
                {
                    if (hasOptions)
                    {
                        RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);
                        (void)GetTemporalOverflowOption(options, scriptContext);
                    }
                    return existingDt.time;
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
                        scriptContext).time;
                }

                RecyclableObject* obj = VarTo<RecyclableObject>(item);
                static const char16* const kFieldNames[6] = {
                    _u("hour"),
                    _u("microsecond"),
                    _u("millisecond"),
                    _u("minute"),
                    _u("nanosecond"),
                    _u("second")
                };

                double vals[6] = { 0 };
                bool anyDefined = false;
                for (size_t i = 0; i < 6; ++i)
                {
                    PropertyId pid = scriptContext->GetOrAddPropertyIdTracked(
                        kFieldNames[i],
                        static_cast<charcount_t>(wcslen(kFieldNames[i])));
                    Var propVal = JavascriptOperators::GetProperty(obj, pid, scriptContext);
                    if (!JavascriptOperators::IsUndefined(propVal))
                    {
                        anyDefined = true;
                        vals[i] = ToIntegerWithTruncation(propVal, scriptContext, kFieldNames[i]);
                    }
                }

                if (!anyDefined)
                {
                    ThrowTypeErrorMessage(
                        scriptContext,
                        _u("Temporal.PlainTime object must define at least one time field"));
                }

                TemporalOverflow overflow = TemporalOverflow::Constrain;
                if (hasOptions)
                {
                    RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);
                    overflow = GetTemporalOverflowOption(options, scriptContext);
                }

                return RegulateTime(
                    vals[0], vals[3], vals[5], vals[2], vals[1], vals[4],
                    overflow,
                    scriptContext);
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
                    ThrowRangeErrorMessage(scriptContext, _u("Invalid ISO time string"));
                }

                ParsedISODateTime parsed;
                if (!ParseTemporalTimeString(ascii.Data(), ascii.Length(), &parsed))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Invalid ISO time string"));
                }

                if (hasOptions)
                {
                    RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);
                    (void)GetTemporalOverflowOption(options, scriptContext);
                }

                PlainTimeRecord rec;
                rec.hour = parsed.hour;
                rec.minute = parsed.minute;
                rec.second = parsed.second;
                rec.millisecond = parsed.millisecond;
                rec.microsecond = parsed.microsecond;
                rec.nanosecond = parsed.nanosecond;
                return rec;
            }

            ThrowTypeErrorMessage(scriptContext, _u("Temporal.PlainTime argument must be a string or object"));
        }

        const char16* TryGetPlainTimeDebuggerDisplayName(const FunctionInfo* functionInfo)
        {
            if (functionInfo == &gNowPlainTimeISOInfo) return _u("Temporal.Now.plainTimeISO");
            if (functionInfo == &gPlainTimeNewInstanceInfo) return _u("Temporal.PlainTime");
            if (functionInfo == &gPlainTimeFromInfo) return _u("Temporal.PlainTime.from");
            if (functionInfo == &gPlainTimeCompareInfo) return _u("Temporal.PlainTime.compare");
            if (functionInfo == &gPlainTimeGetHourInfo) return _u("get Temporal.PlainTime.prototype.hour");
            if (functionInfo == &gPlainTimeGetMinuteInfo) return _u("get Temporal.PlainTime.prototype.minute");
            if (functionInfo == &gPlainTimeGetSecondInfo) return _u("get Temporal.PlainTime.prototype.second");
            if (functionInfo == &gPlainTimeGetMillisecondInfo) return _u("get Temporal.PlainTime.prototype.millisecond");
            if (functionInfo == &gPlainTimeGetMicrosecondInfo) return _u("get Temporal.PlainTime.prototype.microsecond");
            if (functionInfo == &gPlainTimeGetNanosecondInfo) return _u("get Temporal.PlainTime.prototype.nanosecond");
            if (functionInfo == &gPlainTimeWithInfo) return _u("Temporal.PlainTime.prototype.with");
            if (functionInfo == &gPlainTimeAddInfo) return _u("Temporal.PlainTime.prototype.add");
            if (functionInfo == &gPlainTimeSubtractInfo) return _u("Temporal.PlainTime.prototype.subtract");
            if (functionInfo == &gPlainTimeUntilInfo) return _u("Temporal.PlainTime.prototype.until");
            if (functionInfo == &gPlainTimeSinceInfo) return _u("Temporal.PlainTime.prototype.since");
            if (functionInfo == &gPlainTimeRoundInfo) return _u("Temporal.PlainTime.prototype.round");
            if (functionInfo == &gPlainTimeEqualsInfo) return _u("Temporal.PlainTime.prototype.equals");
            if (functionInfo == &gPlainTimeToStringInfo) return _u("Temporal.PlainTime.prototype.toString");
            if (functionInfo == &gPlainTimeToJSONInfo) return _u("Temporal.PlainTime.prototype.toJSON");
            if (functionInfo == &gPlainTimeToLocaleStringInfo) return _u("Temporal.PlainTime.prototype.toLocaleString");
            if (functionInfo == &gPlainTimeValueOfInfo) return _u("Temporal.PlainTime.prototype.valueOf");
            return nullptr;
        }
    } // namespace Temporal
} // namespace Js
