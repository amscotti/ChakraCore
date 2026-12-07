//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#pragma once

#include "Library/TemporalCalendar.h"
#include "Library/TemporalPlainTime.h"

namespace Js
{
    namespace Temporal
    {
        struct PlainDateTimeRecord
        {
            IsoDateRecord date;
            PlainTimeRecord time;
            TemporalCalendarId calendarId;
        };

        class TemporalPlainDateTimeState : public TemporalState
        {
        private:
            // Pure-POD 16-byte payload (4-byte aligned, zero internal padding) after TemporalState header.
            // calendarId (uint8) sits immediately after second (uint8) so uint16 fields start on offset 10.
            FieldNoBarrier(int32) isoYear;
            FieldNoBarrier(uint8) isoMonth;
            FieldNoBarrier(uint8) isoDay;
            FieldNoBarrier(uint8) hour;
            FieldNoBarrier(uint8) minute;
            FieldNoBarrier(uint8) second;
            FieldNoBarrier(TemporalCalendarId) calendarId;
            FieldNoBarrier(uint16) millisecond;
            FieldNoBarrier(uint16) microsecond;
            FieldNoBarrier(uint16) nanosecond;

        public:
            explicit TemporalPlainDateTimeState(const PlainDateTimeRecord& rec) :
                TemporalState(TemporalKind::PlainDateTime),
                isoYear(rec.date.year),
                isoMonth(rec.date.month),
                isoDay(rec.date.day),
                hour(static_cast<uint8>(rec.time.hour)),
                minute(static_cast<uint8>(rec.time.minute)),
                second(static_cast<uint8>(rec.time.second)),
                calendarId(rec.calendarId),
                millisecond(static_cast<uint16>(rec.time.millisecond)),
                microsecond(static_cast<uint16>(rec.time.microsecond)),
                nanosecond(static_cast<uint16>(rec.time.nanosecond))
            {
            }

            static TemporalPlainDateTimeState* New(Recycler* recycler, const PlainDateTimeRecord& rec)
            {
                return RecyclerNewLeaf(recycler, TemporalPlainDateTimeState, rec);
            }

            IsoDateRecord ToIsoDate() const
            {
                IsoDateRecord rec;
                rec.year = isoYear;
                rec.month = isoMonth;
                rec.day = isoDay;
                return rec;
            }

            PlainTimeRecord ToPlainTime() const
            {
                PlainTimeRecord rec;
                rec.hour = static_cast<int32>(hour);
                rec.minute = static_cast<int32>(minute);
                rec.second = static_cast<int32>(second);
                rec.millisecond = static_cast<int32>(millisecond);
                rec.microsecond = static_cast<int32>(microsecond);
                rec.nanosecond = static_cast<int32>(nanosecond);
                return rec;
            }

            TemporalCalendarId GetCalendarId() const { return calendarId; }

            PlainDateTimeRecord ToRecord() const
            {
                PlainDateTimeRecord rec;
                rec.date = ToIsoDate();
                rec.time = ToPlainTime();
                rec.calendarId = calendarId;
                return rec;
            }
        };

        void InitializeNowPlainDateTime(JavascriptLibrary* library, DynamicObject* nowObject);
        void InitializePlainDateTime(JavascriptLibrary* library, DynamicObject* temporalObject);

        bool IsIsoDateTimeWithinLimits(
            int32 year,
            int32 month,
            int32 day,
            int32 hour,
            int32 minute,
            int32 second,
            int32 millisecond,
            int32 microsecond,
            int32 nanosecond);
        bool IsIsoDateTimeWithinLimits(const IsoDateRecord& date, const PlainTimeRecord& time);
        int32 CompareIsoDateTimes(const PlainDateTimeRecord& a, const PlainDateTimeRecord& b);

        PlainDateTimeRecord RoundIsoDateTime(
            const PlainDateTimeRecord& dt,
            int64 increment,
            TemporalUnit smallestUnit,
            TemporalRoundingMode roundingMode,
            ScriptContext* scriptContext);

        DynamicObject* CreatePlainDateTime(const PlainDateTimeRecord& rec, ScriptContext* scriptContext);
        DynamicObject* CreatePlainDateTimeWithNewTarget(
            const PlainDateTimeRecord& rec,
            Var newTarget,
            ScriptContext* scriptContext);

        bool TryGetPlainDateTime(Var val, PlainDateTimeRecord* outDt);
        PlainDateTimeRecord ToTemporalPlainDateTimeRecord(
            Var item,
            Var optionsVar,
            bool hasOptions,
            ScriptContext* scriptContext);

        JavascriptString* FormatPlainDateTimeISOString(
            const PlainDateTimeRecord& dt,
            int32 precision,
            CalendarDisplayMode mode,
            ScriptContext* scriptContext);

        const char16* TryGetPlainDateTimeDebuggerDisplayName(const FunctionInfo* functionInfo);
    } // namespace Temporal
} // namespace Js
