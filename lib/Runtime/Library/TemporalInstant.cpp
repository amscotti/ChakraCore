//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#include "RuntimeLibraryPch.h"
#include "Library/TemporalInstant.h"
#include "Library/TemporalDuration.h"
#include "Library/TemporalPlainTime.h"
#include "Library/TemporalPlainDate.h"
#include "Library/TemporalPlainDateTime.h"
#include "Library/TemporalZonedDateTime.h"
#ifdef INTL_ICU
#include "Library/IntlDateTimeFormat.h"
#endif

// Ownership record (doc/memory-management.md section 3):
//
// Resource / creation call:   TemporalInstantState allocated via RecyclerNewLeaf inside
//                             CreateInstant / CreateInstantWithNewTarget; local FunctionInfo
//                             descriptors live in static read-only storage inside this TU.
// Domain / allocator:         Recycler leaf heap (TemporalInstantState contains only POD fields:
//                             HiddenObjectState header + int64/uint64 halves of Int128 epochNs).
//                             No native heap handles, no GC-pointer fields, no finalizer needed.
// Physical base / release:    Owned exclusively by Recycler via owning DynamicObject's
//                             InternalPropertyIds::HiddenObject internal property.
// Logical / borrowed views:   All methods extract the POD Int128 epochNanoseconds value onto the
//                             C++ stack before performing any user-visible coercion or calling
//                             into ICU/Intl. No TemporalInstantState* pointer is dereferenced
//                             across user-code reentrancy or GC allocations.
// Owner / transfer point:     Created in CreateInstant / CreateInstantWithNewTarget and published
//                             via SetState(obj, state) before returning obj to script.
// Borrow invalidation:        Validated via RequireState<TemporalInstantState> through
//                             HiddenObjectState (magic + HiddenObjectStateDomain::Temporal +
//                             TemporalKind::Instant). Cross-realm receivers work via
//                             DynamicObject::TryVarToBaseDynamicObject.
// Reentrancy:                 Constructor runs ToBigInt before OrdinaryCreateFromConstructor;
//                             add/subtract run ParseDurationLikeArgument; round reads options
//                             in alphabetical order before algorithmic validation; toString
//                             reads all 4 options in alphabetical order before ICU timezone
//                             offset lookup; toLocaleString delegates to IntlDateTimeFormat::
//                             FormatDate after extracting epochMs onto the stack.
// Thread / context:           Owning ScriptContext thread only.
// Bounds / exhaustion:        Epoch nanoseconds validated strictly within [-8.64e21, +8.64e21].
// Tests:                      test/Temporal/temporal_t1_instant.js and Test262 Temporal.Now +
//                             Temporal.Instant suites.

namespace Js
{
    namespace Temporal
    {
        namespace
        {
            Var EntryNowTimeZoneId(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryNowInstant(RecyclableObject* function, CallInfo callInfo, ...);

            Var EntryInstantNewInstance(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryInstantFrom(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryInstantFromEpochMilliseconds(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryInstantFromEpochNanoseconds(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryInstantCompare(RecyclableObject* function, CallInfo callInfo, ...);

            Var EntryInstantGetEpochMilliseconds(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryInstantGetEpochNanoseconds(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryInstantAdd(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryInstantSubtract(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryInstantUntil(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryInstantSince(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryInstantRound(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryInstantEquals(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryInstantToString(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryInstantToLocaleString(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryInstantToJSON(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryInstantValueOf(RecyclableObject* function, CallInfo callInfo, ...);
            Var EntryInstantToZonedDateTimeISO(RecyclableObject* function, CallInfo callInfo, ...);

            FunctionInfo gNowTimeZoneIdInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryNowTimeZoneId),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gNowInstantInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryNowInstant),
                FunctionInfo::ErrorOnNew);

            FunctionInfo gInstantNewInstanceInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryInstantNewInstance),
                FunctionInfo::SkipDefaultNewObject);
            FunctionInfo gInstantFromInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryInstantFrom),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gInstantFromEpochMillisecondsInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryInstantFromEpochMilliseconds),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gInstantFromEpochNanosecondsInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryInstantFromEpochNanoseconds),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gInstantCompareInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryInstantCompare),
                FunctionInfo::ErrorOnNew);

            FunctionInfo gInstantGetEpochMillisecondsInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryInstantGetEpochMilliseconds),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gInstantGetEpochNanosecondsInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryInstantGetEpochNanoseconds),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gInstantAddInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryInstantAdd),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gInstantSubtractInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryInstantSubtract),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gInstantUntilInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryInstantUntil),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gInstantSinceInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryInstantSince),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gInstantRoundInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryInstantRound),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gInstantEqualsInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryInstantEquals),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gInstantToStringInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryInstantToString),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gInstantToLocaleStringInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryInstantToLocaleString),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gInstantToJSONInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryInstantToJSON),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gInstantValueOfInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryInstantValueOf),
                FunctionInfo::ErrorOnNew);
            FunctionInfo gInstantToZonedDateTimeISOInfo(
                FORCE_NO_WRITE_BARRIER_TAG(EntryInstantToZonedDateTimeISO),
                FunctionInfo::ErrorOnNew);

            DynamicObject* AddOrSubtractInstant(
                Var thisArg,
                Var durationLike,
                bool isSubtract,
                ScriptContext* scriptContext,
                const char16* methodName)
            {
                TemporalInstantState* state = RequireState<TemporalInstantState>(
                    thisArg,
                    TemporalKind::Instant,
                    scriptContext,
                    methodName);
                Int128 epochNs = state->GetEpochNanoseconds();

                ParsedDurationRecord dur;
                ToTemporalDurationRecord(durationLike, &dur, scriptContext);

                if (dur.years != 0.0 || dur.months != 0.0 || dur.weeks != 0.0 || dur.days != 0.0)
                {
                    ThrowRangeErrorMessage(
                        scriptContext,
                        _u("Temporal.Instant duration cannot include years, months, weeks, or days"));
                }

                Int128 deltaNs = isSubtract ? -dur.totalTimeNs : dur.totalTimeNs;
                Int128 resultNs = epochNs + deltaNs;
                if (!IsValidEpochNanoseconds(resultNs))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Resulting Temporal.Instant is out of range"));
                }
                return CreateInstant(resultNs, scriptContext);
            }

            DynamicObject* DifferenceInstant(
                Var thisArg,
                Var otherArg,
                Var optionsVar,
                bool isSince,
                ScriptContext* scriptContext,
                const char16* methodName)
            {
                TemporalInstantState* state = RequireState<TemporalInstantState>(
                    thisArg,
                    TemporalKind::Instant,
                    scriptContext,
                    methodName);
                Int128 thisEpochNs = state->GetEpochNanoseconds();
                Int128 otherEpochNs = ToTemporalInstantEpochNanoseconds(otherArg, scriptContext);

                RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);
                DifferenceSettings settings = GetDifferenceSettings(
                    isSince,
                    options,
                    TemporalUnitGroup::Time,
                    TemporalUnit::Nanosecond,
                    TemporalUnit::Second,
                    false,
                    scriptContext);

                Int128 diffNs = otherEpochNs - thisEpochNs;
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

            Var EntryNowTimeZoneId(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.Now.timeZoneId"));
                Assert(!(callInfo.Flags & CallFlags_New));

                char tzId[128];
                GetSystemTimeZoneIdentifier(tzId, sizeof(tzId), scriptContext);
                return CreateAsciiString(tzId, scriptContext);
            }

            Var EntryNowInstant(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.Now.instant"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Int128 epochNs = GetSystemEpochNanoseconds(scriptContext);
                return CreateInstant(epochNs, scriptContext);
            }

            Var EntryInstantNewInstance(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.Instant"));

                if (!(callInfo.Flags & CallFlags_New))
                {
                    JavascriptError::ThrowTypeError(
                        scriptContext,
                        JSERR_ClassConstructorCannotBeCalledWithoutNew,
                        _u("Temporal.Instant"));
                }
                Var newTarget = args.HasNewTarget() ? args.GetNewTarget() : function;
                if (newTarget == nullptr || JavascriptOperators::IsUndefined(newTarget))
                {
                    JavascriptError::ThrowTypeError(
                        scriptContext,
                        JSERR_ClassConstructorCannotBeCalledWithoutNew,
                        _u("Temporal.Instant"));
                }

                Var arg = args.Info.Count > 1 ? args[1] : scriptContext->GetLibrary()->GetUndefined();
                Int128 epochNs = ToEpochNanosecondsFromBigIntVar(arg, scriptContext);
                return CreateInstantWithNewTarget(epochNs, newTarget, scriptContext);
            }

            Var EntryInstantFrom(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.Instant.from"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var item = args.Info.Count > 1 ? args[1] : scriptContext->GetLibrary()->GetUndefined();
                Int128 epochNs = ToTemporalInstantEpochNanoseconds(item, scriptContext);
                return CreateInstant(epochNs, scriptContext);
            }

            Var EntryInstantFromEpochMilliseconds(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.Instant.fromEpochMilliseconds"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var arg = args.Info.Count > 1 ? args[1] : scriptContext->GetLibrary()->GetUndefined();
                double ms = JavascriptConversion::ToNumber(arg, scriptContext);
                Int128 msInt = 0;
                if (!TryFiniteIntegralDoubleToInt128(ms, &msInt) ||
                    msInt < kMinEpochMilliseconds ||
                    msInt > kMaxEpochMilliseconds)
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Temporal.Instant.fromEpochMilliseconds"));
                }
                return CreateInstant(msInt * kNsPerMillisecond, scriptContext);
            }

            Var EntryInstantFromEpochNanoseconds(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.Instant.fromEpochNanoseconds"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var arg = args.Info.Count > 1 ? args[1] : scriptContext->GetLibrary()->GetUndefined();
                Int128 epochNs = ToEpochNanosecondsFromBigIntVar(arg, scriptContext);
                return CreateInstant(epochNs, scriptContext);
            }

            Var EntryInstantCompare(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.Instant.compare"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var one = args.Info.Count > 1 ? args[1] : undefinedVar;
                Var two = args.Info.Count > 2 ? args[2] : undefinedVar;

                Int128 ns1 = ToTemporalInstantEpochNanoseconds(one, scriptContext);
                Int128 ns2 = ToTemporalInstantEpochNanoseconds(two, scriptContext);

                int32 cmp = (ns1 < ns2) ? -1 : ((ns1 > ns2) ? 1 : 0);
                return TaggedInt::ToVarUnchecked(cmp);
            }

            Var EntryInstantGetEpochMilliseconds(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.Instant.prototype.epochMilliseconds"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                TemporalInstantState* state = RequireState<TemporalInstantState>(
                    thisArg,
                    TemporalKind::Instant,
                    scriptContext,
                    _u("get Temporal.Instant.prototype.epochMilliseconds"));

                Int128 ms = FloorDiv128(state->GetEpochNanoseconds(), kNsPerMillisecond);
                return JavascriptNumber::ToVarNoCheck(static_cast<double>(ms), scriptContext);
            }

            Var EntryInstantGetEpochNanoseconds(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("get Temporal.Instant.prototype.epochNanoseconds"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                TemporalInstantState* state = RequireState<TemporalInstantState>(
                    thisArg,
                    TemporalKind::Instant,
                    scriptContext,
                    _u("get Temporal.Instant.prototype.epochNanoseconds"));

                return Int128ToBigInt(state->GetEpochNanoseconds(), scriptContext);
            }

            Var EntryInstantAdd(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.Instant.prototype.add"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                Var durArg = args.Info.Count > 1 ? args[1] : undefinedVar;
                return AddOrSubtractInstant(thisArg, durArg, false, scriptContext, _u("Temporal.Instant.prototype.add"));
            }

            Var EntryInstantSubtract(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.Instant.prototype.subtract"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                Var durArg = args.Info.Count > 1 ? args[1] : undefinedVar;
                return AddOrSubtractInstant(thisArg, durArg, true, scriptContext, _u("Temporal.Instant.prototype.subtract"));
            }

            Var EntryInstantUntil(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.Instant.prototype.until"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                Var other = args.Info.Count > 1 ? args[1] : undefinedVar;
                Var options = args.Info.Count > 2 ? args[2] : undefinedVar;
                return DifferenceInstant(thisArg, other, options, false, scriptContext, _u("Temporal.Instant.prototype.until"));
            }

            Var EntryInstantSince(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.Instant.prototype.since"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                Var other = args.Info.Count > 1 ? args[1] : undefinedVar;
                Var options = args.Info.Count > 2 ? args[2] : undefinedVar;
                return DifferenceInstant(thisArg, other, options, true, scriptContext, _u("Temporal.Instant.prototype.since"));
            }

            Var EntryInstantRound(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.Instant.prototype.round"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                TemporalInstantState* state = RequireState<TemporalInstantState>(
                    thisArg,
                    TemporalKind::Instant,
                    scriptContext,
                    _u("Temporal.Instant.prototype.round"));
                Int128 epochNs = state->GetEpochNanoseconds();

                Var roundTo = args.Info.Count > 1 ? args[1] : undefinedVar;
                if (JavascriptOperators::IsUndefined(roundTo))
                {
                    ThrowTypeErrorMessage(scriptContext, _u("Temporal.Instant.prototype.round requires a roundTo argument"));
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
                case TemporalUnit::Minute: maximum = 1440; break;
                case TemporalUnit::Second: maximum = 86400; break;
                case TemporalUnit::Millisecond: maximum = 86400000; break;
                case TemporalUnit::Microsecond: maximum = 86400000000LL; break;
                case TemporalUnit::Nanosecond: maximum = 86400000000000LL; break;
                default:
                    ThrowRangeErrorMessage(scriptContext, _u("smallestUnit"));
                }

                ValidateTemporalRoundingIncrement(roundingIncrement, maximum, true, scriptContext);

                UInt128 unitNs = static_cast<UInt128>(UnitToNanoseconds(smallestUnit));
                UInt128 incrementNs = static_cast<UInt128>(roundingIncrement) * unitNs;
                Int128 roundedNs = RoundNumberToIncrementAsIfPositive(epochNs, incrementNs, roundingMode);
                return CreateInstant(roundedNs, scriptContext);
            }

            Var EntryInstantEquals(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.Instant.prototype.equals"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                TemporalInstantState* state = RequireState<TemporalInstantState>(
                    thisArg,
                    TemporalKind::Instant,
                    scriptContext,
                    _u("Temporal.Instant.prototype.equals"));
                Int128 thisEpochNs = state->GetEpochNanoseconds();

                Var other = args.Info.Count > 1 ? args[1] : undefinedVar;
                Int128 otherEpochNs = ToTemporalInstantEpochNanoseconds(other, scriptContext);
                return scriptContext->GetLibrary()->GetTrueOrFalse(thisEpochNs == otherEpochNs);
            }

            Var EntryInstantToString(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.Instant.prototype.toString"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                TemporalInstantState* state = RequireState<TemporalInstantState>(
                    thisArg,
                    TemporalKind::Instant,
                    scriptContext,
                    _u("Temporal.Instant.prototype.toString"));
                Int128 epochNs = state->GetEpochNanoseconds();

                Var optionsVar = args.Info.Count > 1 ? args[1] : undefinedVar;
                RecyclableObject* options = GetOptionsObject(optionsVar, scriptContext);

                // Exact ECMA-262 alphabetical option read order:
                // fractionalSecondDigits, roundingMode, smallestUnit, timeZone.
                // Read smallestUnit as any valid Temporal unit first, then read timeZone,
                // then perform algorithmic unit-group validation before converting timeZone.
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

                Var tzVal = undefinedVar;
                if (options != nullptr)
                {
                    PropertyId tzPid = scriptContext->GetOrAddPropertyIdTracked(_u("timeZone"), 8);
                    tzVal = JavascriptOperators::GetProperty(options, tzPid, scriptContext);
                }

                // Algorithmic validation of smallestUnit (minute..nanosecond only) after all options are read.
                if (smallestUnit != TemporalUnit::Unset &&
                    smallestUnit != TemporalUnit::Minute &&
                    smallestUnit != TemporalUnit::Second &&
                    smallestUnit != TemporalUnit::Millisecond &&
                    smallestUnit != TemporalUnit::Microsecond &&
                    smallestUnit != TemporalUnit::Nanosecond)
                {
                    ThrowRangeErrorMessage(scriptContext, _u("smallestUnit"));
                }

                bool hasTimeZone = false;
                char tzId[128] = { 0 };
                if (!JavascriptOperators::IsUndefined(tzVal))
                {
                    ToTemporalTimeZoneIdentifier(tzVal, tzId, sizeof(tzId), scriptContext);
                    hasTimeZone = true;
                }

                // All user coercions are complete; now perform rounding and optional ICU offset lookup.
                SecondsStringPrecisionRecord prec = ToSecondsStringPrecisionRecord(smallestUnit, digits);
                UInt128 incrementNs = static_cast<UInt128>(prec.increment) * static_cast<UInt128>(UnitToNanoseconds(prec.unit));
                Int128 roundedNs = RoundNumberToIncrementAsIfPositive(epochNs, incrementNs, roundingMode);

                Int128 offsetNs = 0;
                if (hasTimeZone)
                {
                    if (!ResolveTimeZoneOffsetForInstant(tzId, strlen(tzId), roundedNs, &offsetNs, scriptContext))
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("Failed to resolve time zone offset"));
                    }
                }

                return FormatEpochNanosecondsToISOString(roundedNs, hasTimeZone, offsetNs, prec.precision, scriptContext);
            }

            Var EntryInstantToLocaleString(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.Instant.prototype.toLocaleString"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                TemporalInstantState* state = RequireState<TemporalInstantState>(
                    thisArg,
                    TemporalKind::Instant,
                    scriptContext,
                    _u("Temporal.Instant.prototype.toLocaleString"));
                Int128 epochNs = state->GetEpochNanoseconds();

#ifdef INTL_ICU
                if (scriptContext->IsIntlEnabled())
                {
                    Var locales = args.Info.Count > 1 ? args[1] : undefinedVar;
                    Var options = args.Info.Count > 2 ? args[2] : undefinedVar;
                    IntlDateTimeFormat::TemporalFormatInput input = {};
                    input.kind = IntlDateTimeFormat::TemporalFormatKind::Instant;
                    input.epochMs = static_cast<double>(FloorDiv128(epochNs, kNsPerMillisecond));
                    return IntlDateTimeFormat::FormatTemporalToLocaleString(
                        input, locales, options, scriptContext);
                }
#endif
                return FormatEpochNanosecondsToISOString(epochNs, false, 0, kPrecisionAuto, scriptContext);
            }

            Var EntryInstantToJSON(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.Instant.prototype.toJSON"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var thisArg = args.Info.Count > 0 ? args[0] : scriptContext->GetLibrary()->GetUndefined();
                TemporalInstantState* state = RequireState<TemporalInstantState>(
                    thisArg,
                    TemporalKind::Instant,
                    scriptContext,
                    _u("Temporal.Instant.prototype.toJSON"));

                return FormatEpochNanosecondsToISOString(
                    state->GetEpochNanoseconds(),
                    false,
                    0,
                    kPrecisionAuto,
                    scriptContext);
            }

            Var EntryInstantValueOf(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.Instant.prototype.valueOf"));
                Assert(!(callInfo.Flags & CallFlags_New));

                ThrowTypeErrorMessage(scriptContext, _u("Cannot convert Temporal.Instant to primitive value"));
            }

            Var EntryInstantToZonedDateTimeISO(RecyclableObject* function, CallInfo callInfo, ...)
            {
                PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
                ARGUMENTS(args, callInfo);
                ScriptContext* scriptContext = function->GetScriptContext();
                AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Temporal.Instant.prototype.toZonedDateTimeISO"));
                Assert(!(callInfo.Flags & CallFlags_New));

                Var undefinedVar = scriptContext->GetLibrary()->GetUndefined();
                Var thisArg = args.Info.Count > 0 ? args[0] : undefinedVar;
                TemporalInstantState* state = RequireState<TemporalInstantState>(
                    thisArg,
                    TemporalKind::Instant,
                    scriptContext,
                    _u("Temporal.Instant.prototype.toZonedDateTimeISO"));
                Int128 epochNs = state->GetEpochNanoseconds();

                Var tzArg = args.Info.Count > 1 ? args[1] : undefinedVar;
                char tzId[128];
                ToTemporalTimeZoneIdentifier(tzArg, tzId, sizeof(tzId), scriptContext);
                return CreateZonedDateTime(epochNs, tzId, TemporalCalendarId::Iso8601, scriptContext);
            }
        } // namespace

        void InitializeNow(JavascriptLibrary* library, DynamicObject* temporalObject)
        {
            Assert(library != nullptr && temporalObject != nullptr);
            DynamicObject* nowObj = library->CreateObject();
            TemporalBuiltIns::SetToStringTagImpl(library, nowObj, _u("Temporal.Now"));
            AddTemporalMethod(library, nowObj, _u("timeZoneId"), &gNowTimeZoneIdInfo, 0);
            AddTemporalMethod(library, nowObj, _u("instant"), &gNowInstantInfo, 0);
            InitializeNowPlainTime(library, nowObj);
            InitializeNowPlainDate(library, nowObj);
            InitializeNowPlainDateTime(library, nowObj);
            InitializeNowZonedDateTime(library, nowObj);
            nowObj->SetHasNoEnumerableProperties(true);
            TemporalBuiltIns::AddMemberImpl(library, temporalObject, _u("Now"), nowObj, PropertyBuiltInMethodDefaults);
        }

        void InitializeInstant(JavascriptLibrary* library, DynamicObject* temporalObject)
        {
            Assert(library != nullptr && temporalObject != nullptr);

            RuntimeFunction* ctor = nullptr;
            DynamicObject* proto = RegisterTemporalClass(
                library,
                temporalObject,
                _u("Instant"),
                &gInstantNewInstanceInfo,
                1,
                _u("Temporal.Instant"),
                nullptr,
                &ctor);

            library->SetTemporalInstantPrototype(proto);

            // Static methods on Temporal.Instant
            AddTemporalMethod(library, ctor, _u("from"), &gInstantFromInfo, 1);
            AddTemporalMethod(library, ctor, _u("fromEpochMilliseconds"), &gInstantFromEpochMillisecondsInfo, 1);
            AddTemporalMethod(library, ctor, _u("fromEpochNanoseconds"), &gInstantFromEpochNanosecondsInfo, 1);
            AddTemporalMethod(library, ctor, _u("compare"), &gInstantCompareInfo, 2);

            // Prototype accessors and methods on Temporal.Instant.prototype
            AddTemporalGetter(library, proto, _u("epochMilliseconds"), &gInstantGetEpochMillisecondsInfo);
            AddTemporalGetter(library, proto, _u("epochNanoseconds"), &gInstantGetEpochNanosecondsInfo);
            AddTemporalMethod(library, proto, _u("add"), &gInstantAddInfo, 1);
            AddTemporalMethod(library, proto, _u("subtract"), &gInstantSubtractInfo, 1);
            AddTemporalMethod(library, proto, _u("until"), &gInstantUntilInfo, 1);
            AddTemporalMethod(library, proto, _u("since"), &gInstantSinceInfo, 1);
            AddTemporalMethod(library, proto, _u("round"), &gInstantRoundInfo, 1);
            AddTemporalMethod(library, proto, _u("equals"), &gInstantEqualsInfo, 1);
            AddTemporalMethod(library, proto, _u("toString"), &gInstantToStringInfo, 0);
            AddTemporalMethod(library, proto, _u("toLocaleString"), &gInstantToLocaleStringInfo, 0);
            AddTemporalMethod(library, proto, _u("toJSON"), &gInstantToJSONInfo, 0);
            AddTemporalMethod(library, proto, _u("valueOf"), &gInstantValueOfInfo, 0);
            AddTemporalMethod(library, proto, _u("toZonedDateTimeISO"), &gInstantToZonedDateTimeISOInfo, 1);
            proto->SetHasNoEnumerableProperties(true);
        }

        DynamicObject* CreateInstant(Int128 epochNanoseconds, ScriptContext* scriptContext)
        {
            Assert(scriptContext != nullptr);
            Assert(IsValidEpochNanoseconds(epochNanoseconds));

            JavascriptLibrary* library = scriptContext->GetLibrary();
            library->EnsureTemporalObjectReady();
            DynamicObject* proto = library->GetTemporalInstantPrototype();
            Assert(proto != nullptr);

            DynamicObject* obj = library->CreateObject(proto);
            TemporalInstantState* state = TemporalInstantState::New(scriptContext->GetRecycler(), epochNanoseconds);
            BOOL attached = SetState(obj, state);
            AssertOrFailFast(attached != FALSE);
            return obj;
        }

        DynamicObject* CreateInstantWithNewTarget(
            Int128 epochNanoseconds,
            Var newTarget,
            ScriptContext* scriptContext)
        {
            Assert(scriptContext != nullptr);
            Assert(IsValidEpochNanoseconds(epochNanoseconds));

            DynamicObject* obj = OrdinaryCreateFromConstructor(
                newTarget,
                scriptContext,
                &JavascriptLibrary::GetTemporalInstantPrototype);
            TemporalInstantState* state = TemporalInstantState::New(scriptContext->GetRecycler(), epochNanoseconds);
            BOOL attached = SetState(obj, state);
            AssertOrFailFast(attached != FALSE);
            return obj;
        }

        Int128 ToTemporalInstantEpochNanoseconds(Var item, ScriptContext* scriptContext)
        {
            Assert(scriptContext != nullptr);

            if (JavascriptOperators::IsObject(item))
            {
                TemporalInstantState* instantState = TryGetState<TemporalInstantState>(item, TemporalKind::Instant);
                if (instantState != nullptr)
                {
                    return instantState->GetEpochNanoseconds();
                }

                TemporalZonedDateTimeState* zdtState = TryGetState<TemporalZonedDateTimeState>(item, TemporalKind::ZonedDateTime);
                if (zdtState != nullptr)
                {
                    return zdtState->GetEpochNanoseconds();
                }

                item = JavascriptConversion::ToPrimitive<JavascriptHint::HintString>(item, scriptContext);
            }

            if (!VarIs<JavascriptString>(item))
            {
                ThrowTypeErrorMessage(scriptContext, _u("Temporal.Instant argument must be a string or Temporal.Instant"));
            }

            ScopedAsciiString ascii;
            if (!ascii.Init(VarTo<JavascriptString>(item)))
            {
                if (ascii.IsOom())
                {
                    JavascriptError::ThrowOutOfMemoryError(scriptContext);
                }
                ThrowRangeErrorMessage(scriptContext, _u("Invalid ISO instant string"));
            }

            Int128 epochNs = 0;
            if (!ParseTemporalInstantString(ascii.Data(), ascii.Length(), &epochNs))
            {
                ThrowRangeErrorMessage(scriptContext, _u("Invalid ISO instant string"));
            }
            return epochNs;
        }

        const char16* TryGetInstantDebuggerDisplayName(const FunctionInfo* functionInfo)
        {
            if (functionInfo == &gNowTimeZoneIdInfo) return _u("Temporal.Now.timeZoneId");
            if (functionInfo == &gNowInstantInfo) return _u("Temporal.Now.instant");
            if (functionInfo == &gInstantNewInstanceInfo) return _u("Temporal.Instant");
            if (functionInfo == &gInstantFromInfo) return _u("Temporal.Instant.from");
            if (functionInfo == &gInstantFromEpochMillisecondsInfo) return _u("Temporal.Instant.fromEpochMilliseconds");
            if (functionInfo == &gInstantFromEpochNanosecondsInfo) return _u("Temporal.Instant.fromEpochNanoseconds");
            if (functionInfo == &gInstantCompareInfo) return _u("Temporal.Instant.compare");
            if (functionInfo == &gInstantGetEpochMillisecondsInfo) return _u("get Temporal.Instant.prototype.epochMilliseconds");
            if (functionInfo == &gInstantGetEpochNanosecondsInfo) return _u("get Temporal.Instant.prototype.epochNanoseconds");
            if (functionInfo == &gInstantAddInfo) return _u("Temporal.Instant.prototype.add");
            if (functionInfo == &gInstantSubtractInfo) return _u("Temporal.Instant.prototype.subtract");
            if (functionInfo == &gInstantUntilInfo) return _u("Temporal.Instant.prototype.until");
            if (functionInfo == &gInstantSinceInfo) return _u("Temporal.Instant.prototype.since");
            if (functionInfo == &gInstantRoundInfo) return _u("Temporal.Instant.prototype.round");
            if (functionInfo == &gInstantEqualsInfo) return _u("Temporal.Instant.prototype.equals");
            if (functionInfo == &gInstantToStringInfo) return _u("Temporal.Instant.prototype.toString");
            if (functionInfo == &gInstantToLocaleStringInfo) return _u("Temporal.Instant.prototype.toLocaleString");
            if (functionInfo == &gInstantToJSONInfo) return _u("Temporal.Instant.prototype.toJSON");
            if (functionInfo == &gInstantValueOfInfo) return _u("Temporal.Instant.prototype.valueOf");
            if (functionInfo == &gInstantToZonedDateTimeISOInfo) return _u("Temporal.Instant.prototype.toZonedDateTimeISO");
            return nullptr;
        }
    } // namespace Temporal
} // namespace Js
