//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#pragma once

#include "Library/TemporalCalendar.h"

namespace Js
{
    namespace Temporal
    {
        class TemporalPlainDateState : public TemporalState
        {
        private:
            // Pure-POD 8-byte payload after TemporalState header; natural alignment in Recycler leaf buckets.
            FieldNoBarrier(int32) isoYear;
            FieldNoBarrier(uint8) isoMonth;
            FieldNoBarrier(uint8) isoDay;
            FieldNoBarrier(TemporalCalendarId) calendarId;
            FieldNoBarrier(uint8) reserved;

        public:
            TemporalPlainDateState(const IsoDateRecord& iso, TemporalCalendarId cal) :
                TemporalState(TemporalKind::PlainDate),
                isoYear(iso.year),
                isoMonth(iso.month),
                isoDay(iso.day),
                calendarId(cal),
                reserved(0)
            {
            }

            static TemporalPlainDateState* New(Recycler* recycler, const IsoDateRecord& iso, TemporalCalendarId cal)
            {
                return RecyclerNewLeaf(recycler, TemporalPlainDateState, iso, cal);
            }

            IsoDateRecord ToIsoDate() const
            {
                IsoDateRecord rec;
                rec.year = isoYear;
                rec.month = isoMonth;
                rec.day = isoDay;
                return rec;
            }

            TemporalCalendarId GetCalendarId() const { return calendarId; }
        };

        class TemporalPlainYearMonthState : public TemporalState
        {
        private:
            FieldNoBarrier(int32) isoYear;
            FieldNoBarrier(uint8) isoMonth;
            FieldNoBarrier(uint8) isoDay;
            FieldNoBarrier(TemporalCalendarId) calendarId;
            FieldNoBarrier(uint8) reserved;

        public:
            TemporalPlainYearMonthState(const IsoDateRecord& iso, TemporalCalendarId cal) :
                TemporalState(TemporalKind::PlainYearMonth),
                isoYear(iso.year),
                isoMonth(iso.month),
                isoDay(iso.day),
                calendarId(cal),
                reserved(0)
            {
            }

            static TemporalPlainYearMonthState* New(
                Recycler* recycler,
                const IsoDateRecord& iso,
                TemporalCalendarId cal)
            {
                return RecyclerNewLeaf(recycler, TemporalPlainYearMonthState, iso, cal);
            }

            IsoDateRecord ToIsoDate() const
            {
                IsoDateRecord rec;
                rec.year = isoYear;
                rec.month = isoMonth;
                rec.day = isoDay;
                return rec;
            }

            TemporalCalendarId GetCalendarId() const { return calendarId; }
        };

        class TemporalPlainMonthDayState : public TemporalState
        {
        private:
            FieldNoBarrier(int32) isoYear;
            FieldNoBarrier(uint8) isoMonth;
            FieldNoBarrier(uint8) isoDay;
            FieldNoBarrier(TemporalCalendarId) calendarId;
            FieldNoBarrier(uint8) reserved;

        public:
            TemporalPlainMonthDayState(const IsoDateRecord& iso, TemporalCalendarId cal) :
                TemporalState(TemporalKind::PlainMonthDay),
                isoYear(iso.year),
                isoMonth(iso.month),
                isoDay(iso.day),
                calendarId(cal),
                reserved(0)
            {
            }

            static TemporalPlainMonthDayState* New(
                Recycler* recycler,
                const IsoDateRecord& iso,
                TemporalCalendarId cal)
            {
                return RecyclerNewLeaf(recycler, TemporalPlainMonthDayState, iso, cal);
            }

            IsoDateRecord ToIsoDate() const
            {
                IsoDateRecord rec;
                rec.year = isoYear;
                rec.month = isoMonth;
                rec.day = isoDay;
                return rec;
            }

            TemporalCalendarId GetCalendarId() const { return calendarId; }
        };

        struct RelativeToRecord
        {
            bool hasPlainDate;
            bool hasZonedDateTime;
            IsoDateRecord plainDate;
            Int128 zonedEpochNs;
            TemporalCalendarId calendarId;
            char zonedTimeZoneId[128];
        };

        void InitializeNowPlainDate(JavascriptLibrary* library, DynamicObject* nowObject);
        void InitializePlainDate(JavascriptLibrary* library, DynamicObject* temporalObject);
        void InitializePlainYearMonth(JavascriptLibrary* library, DynamicObject* temporalObject);
        void InitializePlainMonthDay(JavascriptLibrary* library, DynamicObject* temporalObject);

        DynamicObject* CreatePlainDate(
            const IsoDateRecord& iso,
            TemporalCalendarId cal,
            ScriptContext* scriptContext);
        DynamicObject* CreatePlainDateWithNewTarget(
            const IsoDateRecord& iso,
            TemporalCalendarId cal,
            Var newTarget,
            ScriptContext* scriptContext);

        DynamicObject* CreatePlainYearMonth(
            const IsoDateRecord& iso,
            TemporalCalendarId cal,
            ScriptContext* scriptContext);
        DynamicObject* CreatePlainYearMonthWithNewTarget(
            const IsoDateRecord& iso,
            TemporalCalendarId cal,
            Var newTarget,
            ScriptContext* scriptContext);

        DynamicObject* CreatePlainMonthDay(
            const IsoDateRecord& iso,
            TemporalCalendarId cal,
            ScriptContext* scriptContext);
        DynamicObject* CreatePlainMonthDayWithNewTarget(
            const IsoDateRecord& iso,
            TemporalCalendarId cal,
            Var newTarget,
            ScriptContext* scriptContext);

        bool TryGetPlainDate(Var val, IsoDateRecord* outIso, TemporalCalendarId* outCal);
        bool TryGetPlainYearMonth(Var val, IsoDateRecord* outIso, TemporalCalendarId* outCal);
        bool TryGetPlainMonthDay(Var val, IsoDateRecord* outIso, TemporalCalendarId* outCal);

        void ToTemporalPlainDate(
            Var item,
            Var optionsVar,
            bool hasOptions,
            IsoDateRecord* outIso,
            TemporalCalendarId* outCal,
            ScriptContext* scriptContext);
        void ToTemporalPlainYearMonth(
            Var item,
            Var optionsVar,
            bool hasOptions,
            IsoDateRecord* outIso,
            TemporalCalendarId* outCal,
            ScriptContext* scriptContext);
        void ToTemporalPlainMonthDay(
            Var item,
            Var optionsVar,
            bool hasOptions,
            IsoDateRecord* outIso,
            TemporalCalendarId* outCal,
            ScriptContext* scriptContext);

        // Shared PlainDate relativeTo helpers for Duration.{compare,round,total} & PlainDate/YearMonth.{until,since}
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
            ScriptContext* scriptContext);
        RelativeToRecord GetTemporalRelativeToOption(
            RecyclableObject* options,
            ScriptContext* scriptContext);
        int32 CompareRelativeDurationsPlainDate(
            const ParsedDurationRecord& d1,
            const ParsedDurationRecord& d2,
            const IsoDateRecord& relIso,
            TemporalCalendarId cal,
            ScriptContext* scriptContext);
        ParsedDurationRecord RoundRelativeDurationPlainDate(
            const ParsedDurationRecord& dur,
            const IsoDateRecord& relIso,
            TemporalCalendarId cal,
            TemporalUnit largestUnit,
            TemporalUnit smallestUnit,
            int64 roundingIncrement,
            TemporalRoundingMode roundingMode,
            bool allowRelaxedIsoBounds,
            ScriptContext* scriptContext);
        double TotalRelativeDurationPlainDate(
            const ParsedDurationRecord& dur,
            const IsoDateRecord& relIso,
            TemporalCalendarId cal,
            TemporalUnit unit,
            ScriptContext* scriptContext);

        const char16* TryGetPlainDateDebuggerDisplayName(const FunctionInfo* functionInfo);
    } // namespace Temporal
} // namespace Js
