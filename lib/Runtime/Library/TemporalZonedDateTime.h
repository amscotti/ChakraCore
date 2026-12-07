//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#pragma once

#include "Library/TemporalPlainDateTime.h"

namespace Js
{
    namespace Temporal
    {
        enum class OffsetBehaviour : uint8
        {
            Option = 0,
            Exact = 1,
            Wall = 2
        };

        enum class MatchBehaviour : uint8
        {
            Exact = 0,
            Minutes = 1
        };

        struct ZonedDateTimeRecord
        {
            Int128 epochNs;
            TemporalCalendarId calendarId;
            int64 knownOffsetNs; // INT64_MIN when unknown; valid offsets are within +/-8.64e13 ns
            char timeZoneId[128];
        };

        class TemporalZonedDateTimeState : public TemporalState
        {
        public:
            static constexpr int64 kUncachedOffsetNs = INT64_MIN;

        private:
            // Stored as two 64-bit scalars to avoid 16-byte alignment padding in the Recycler.
            // timeZoneId is a write-barriered GC pointer to an immutable ASCII JavascriptString,
            // so this state MUST be allocated with RecyclerNewWithBarrier (never RecyclerNewLeaf).
            // cachedOffsetNs is a lazily populated immutable UTC offset in nanoseconds
            // (kUncachedOffsetNs until first computed; valid offsets fit well within int64).
            FieldNoBarrier(int64) epochNsHi;
            FieldNoBarrier(uint64) epochNsLo;
            Field(JavascriptString*) timeZoneId;
            FieldNoBarrier(TemporalCalendarId) calendarId;
            FieldNoBarrier(int64) cachedOffsetNs;

        public:
            TemporalZonedDateTimeState(
                Int128 epochNs,
                JavascriptString* tzId,
                TemporalCalendarId cal,
                int64 precomputedOffsetNs = kUncachedOffsetNs) :
                TemporalState(TemporalKind::ZonedDateTime),
                epochNsHi(static_cast<int64>(static_cast<UInt128>(epochNs) >> 64)),
                epochNsLo(static_cast<uint64>(static_cast<UInt128>(epochNs))),
                timeZoneId(tzId),
                calendarId(cal),
                cachedOffsetNs(precomputedOffsetNs)
            {
                Assert(tzId != nullptr);
            }

            static TemporalZonedDateTimeState* New(
                Recycler* recycler,
                Int128 epochNs,
                JavascriptString* tzId,
                TemporalCalendarId cal,
                int64 precomputedOffsetNs = kUncachedOffsetNs)
            {
                return RecyclerNewWithBarrier(
                    recycler, TemporalZonedDateTimeState, epochNs, tzId, cal, precomputedOffsetNs);
            }

            Int128 GetEpochNanoseconds() const
            {
                UInt128 combined = (static_cast<UInt128>(static_cast<uint64>(epochNsHi)) << 64) |
                    static_cast<UInt128>(epochNsLo);
                return static_cast<Int128>(combined);
            }

            JavascriptString* GetTimeZoneIdString() const { return timeZoneId; }
            TemporalCalendarId GetCalendarId() const { return calendarId; }
            bool HasCachedOffsetNanoseconds() const { return cachedOffsetNs != kUncachedOffsetNs; }
            int64 GetCachedOffsetNanoseconds() const { return cachedOffsetNs; }
            void SetCachedOffsetNanoseconds(int64 offNs) { cachedOffsetNs = offNs; }
        };

        void InitializeNowZonedDateTime(JavascriptLibrary* library, DynamicObject* nowObject);
        void InitializeZonedDateTime(JavascriptLibrary* library, DynamicObject* temporalObject);

        DynamicObject* CreateZonedDateTime(
            Int128 epochNs,
            const char* tzId,
            TemporalCalendarId cal,
            ScriptContext* scriptContext,
            int64 precomputedOffsetNs = TemporalZonedDateTimeState::kUncachedOffsetNs);
        DynamicObject* CreateZonedDateTimeWithNewTarget(
            Int128 epochNs,
            const char* tzId,
            TemporalCalendarId cal,
            Var newTarget,
            ScriptContext* scriptContext,
            int64 precomputedOffsetNs = TemporalZonedDateTimeState::kUncachedOffsetNs);

        bool TryGetZonedDateTime(Var val, ZonedDateTimeRecord* outRec);
        bool TryGetZonedDateTimeTimeZone(Var val, char* outId, size_t outCap);

        // ICU4C 74+ (@stable <= 73) IANA & offset time zone engine
        Int128 GetOffsetNanosecondsFor(const char* tzId, Int128 epochNs, ScriptContext* scriptContext);
        PlainDateTimeRecord GetZonedDateTimeLocalIsoDateTime(
            Int128 epochNs,
            const char* tzId,
            TemporalCalendarId cal,
            ScriptContext* scriptContext);
        Int128 GetEpochNanosecondsFor(
            const char* tzId,
            const IsoDateRecord& date,
            const PlainTimeRecord& time,
            TemporalDisambiguation disambiguation,
            ScriptContext* scriptContext);
        Int128 GetStartOfDay(
            const char* tzId,
            const IsoDateRecord& date,
            ScriptContext* scriptContext);
        Int128 InterpretISODateTimeOffset(
            const char* tzId,
            const IsoDateRecord& date,
            const PlainTimeRecord& time,
            OffsetBehaviour offsetBehaviour,
            Int128 offsetNs,
            TemporalOffsetOption offsetOption,
            TemporalDisambiguation disambiguation,
            MatchBehaviour matchBehaviour,
            ScriptContext* scriptContext);
        bool ResolveParsedTimeZoneAnnotation(
            const ParsedISODateTime& parsed,
            char* outTzId,
            size_t outCap,
            ScriptContext* scriptContext);
        Int128 ResolveZonedDateTimeFromParsedString(
            const ParsedISODateTime& parsed,
            const char* resolvedTzId,
            TemporalOffsetOption offsetOption,
            TemporalDisambiguation disambiguation,
            ScriptContext* scriptContext);

        // Shared ZonedDateTime relativeTo helpers for Temporal.Duration.{compare,round,total}
        int32 CompareRelativeDurationsZonedDateTime(
            const ParsedDurationRecord& d1,
            const ParsedDurationRecord& d2,
            Int128 relEpochNs,
            const char* tzId,
            TemporalCalendarId cal,
            ScriptContext* scriptContext);
        ParsedDurationRecord RoundRelativeDurationZonedDateTime(
            const ParsedDurationRecord& dur,
            Int128 relEpochNs,
            const char* tzId,
            TemporalCalendarId cal,
            TemporalUnit largestUnit,
            TemporalUnit smallestUnit,
            int64 roundingIncrement,
            TemporalRoundingMode roundingMode,
            ScriptContext* scriptContext);
        double TotalRelativeDurationZonedDateTime(
            const ParsedDurationRecord& dur,
            Int128 relEpochNs,
            const char* tzId,
            TemporalCalendarId cal,
            TemporalUnit unit,
            ScriptContext* scriptContext);

        JavascriptString* FormatZonedDateTimeISOString(
            Int128 epochNs,
            const char* tzId,
            TemporalCalendarId cal,
            int32 precision,
            TemporalShowOffset showOffset,
            TemporalShowTimeZoneName showTimeZoneName,
            CalendarDisplayMode calendarDisplayMode,
            ScriptContext* scriptContext);

        const char16* TryGetZonedDateTimeDebuggerDisplayName(const FunctionInfo* functionInfo);
    } // namespace Temporal
} // namespace Js
