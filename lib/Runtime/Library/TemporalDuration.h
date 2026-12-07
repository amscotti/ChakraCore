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
        class TemporalDurationState : public TemporalState
        {
        private:
            // Pure-POD exact integral IEEE-754 double slots matching ES2026 Temporal.Duration
            // internal slots ([[Years]]..[[Nanoseconds]]), plus the exact 128-bit total time
            // duration in nanoseconds stored as two 64-bit halves for natural 8-byte alignment
            // in Recycler leaf buckets.
            FieldNoBarrier(double) years;
            FieldNoBarrier(double) months;
            FieldNoBarrier(double) weeks;
            FieldNoBarrier(double) days;
            FieldNoBarrier(double) hours;
            FieldNoBarrier(double) minutes;
            FieldNoBarrier(double) seconds;
            FieldNoBarrier(double) milliseconds;
            FieldNoBarrier(double) microseconds;
            FieldNoBarrier(double) nanoseconds;
            FieldNoBarrier(int64) totalTimeNsHi;
            FieldNoBarrier(uint64) totalTimeNsLo;

        public:
            explicit TemporalDurationState(const ParsedDurationRecord& rec) :
                TemporalState(TemporalKind::Duration),
                years(rec.years == 0.0 ? 0.0 : rec.years),
                months(rec.months == 0.0 ? 0.0 : rec.months),
                weeks(rec.weeks == 0.0 ? 0.0 : rec.weeks),
                days(rec.days == 0.0 ? 0.0 : rec.days),
                hours(rec.hours == 0.0 ? 0.0 : rec.hours),
                minutes(rec.minutes == 0.0 ? 0.0 : rec.minutes),
                seconds(rec.seconds == 0.0 ? 0.0 : rec.seconds),
                milliseconds(rec.milliseconds == 0.0 ? 0.0 : rec.milliseconds),
                microseconds(rec.microseconds == 0.0 ? 0.0 : rec.microseconds),
                nanoseconds(rec.nanoseconds == 0.0 ? 0.0 : rec.nanoseconds),
                totalTimeNsHi(static_cast<int64>(static_cast<UInt128>(rec.totalTimeNs) >> 64)),
                totalTimeNsLo(static_cast<uint64>(static_cast<UInt128>(rec.totalTimeNs)))
            {
            }

            static TemporalDurationState* New(Recycler* recycler, const ParsedDurationRecord& rec)
            {
                return RecyclerNewLeaf(recycler, TemporalDurationState, rec);
            }

            double GetYears() const { return years; }
            double GetMonths() const { return months; }
            double GetWeeks() const { return weeks; }
            double GetDays() const { return days; }
            double GetHours() const { return hours; }
            double GetMinutes() const { return minutes; }
            double GetSeconds() const { return seconds; }
            double GetMilliseconds() const { return milliseconds; }
            double GetMicroseconds() const { return microseconds; }
            double GetNanoseconds() const { return nanoseconds; }

            Int128 GetTotalTimeNanoseconds() const
            {
                UInt128 combined = (static_cast<UInt128>(static_cast<uint64>(totalTimeNsHi)) << 64) |
                    static_cast<UInt128>(totalTimeNsLo);
                return static_cast<Int128>(combined);
            }

            ParsedDurationRecord ToRecord() const
            {
                ParsedDurationRecord rec;
                rec.years = years;
                rec.months = months;
                rec.weeks = weeks;
                rec.days = days;
                rec.hours = hours;
                rec.minutes = minutes;
                rec.seconds = seconds;
                rec.milliseconds = milliseconds;
                rec.microseconds = microseconds;
                rec.nanoseconds = nanoseconds;
                rec.totalTimeNs = GetTotalTimeNanoseconds();
                return rec;
            }
        };

        void InitializeDuration(JavascriptLibrary* library, DynamicObject* temporalObject);

        int DurationSign(const ParsedDurationRecord& rec);
        TemporalUnit DefaultDurationLargestUnit(const ParsedDurationRecord& rec);
        bool IsValidDuration(const ParsedDurationRecord& rec, Int128* outTotalTimeNs);
        bool BalanceTimeDurationToRecord(
            Int128 totalTimeNs,
            TemporalUnit largestUnit,
            ParsedDurationRecord* outRec);

        DynamicObject* CreateDuration(const ParsedDurationRecord& rec, ScriptContext* scriptContext);
        DynamicObject* CreateDurationWithNewTarget(
            const ParsedDurationRecord& rec,
            Var newTarget,
            ScriptContext* scriptContext);

        bool TryGetDuration(Var val, ParsedDurationRecord* outDuration);
        void ToTemporalDurationRecord(
            Var item,
            ParsedDurationRecord* outDuration,
            ScriptContext* scriptContext);

        const char16* TryGetDurationDebuggerDisplayName(const FunctionInfo* functionInfo);
    } // namespace Temporal
} // namespace Js
