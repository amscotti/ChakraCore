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
        struct PlainTimeRecord
        {
            int32 hour;
            int32 minute;
            int32 second;
            int32 millisecond;
            int32 microsecond;
            int32 nanosecond;
        };

        class TemporalPlainTimeState : public TemporalState
        {
        private:
            FieldNoBarrier(int32) hour;
            FieldNoBarrier(int32) minute;
            FieldNoBarrier(int32) second;
            FieldNoBarrier(int32) millisecond;
            FieldNoBarrier(int32) microsecond;
            FieldNoBarrier(int32) nanosecond;

        public:
            explicit TemporalPlainTimeState(const PlainTimeRecord& rec) :
                TemporalState(TemporalKind::PlainTime),
                hour(rec.hour),
                minute(rec.minute),
                second(rec.second),
                millisecond(rec.millisecond),
                microsecond(rec.microsecond),
                nanosecond(rec.nanosecond)
            {
            }

            static TemporalPlainTimeState* New(Recycler* recycler, const PlainTimeRecord& rec)
            {
                return RecyclerNewLeaf(recycler, TemporalPlainTimeState, rec);
            }

            int32 GetHour() const { return hour; }
            int32 GetMinute() const { return minute; }
            int32 GetSecond() const { return second; }
            int32 GetMillisecond() const { return millisecond; }
            int32 GetMicrosecond() const { return microsecond; }
            int32 GetNanosecond() const { return nanosecond; }

            PlainTimeRecord ToRecord() const
            {
                PlainTimeRecord rec;
                rec.hour = hour;
                rec.minute = minute;
                rec.second = second;
                rec.millisecond = millisecond;
                rec.microsecond = microsecond;
                rec.nanosecond = nanosecond;
                return rec;
            }
        };

        void InitializeNowPlainTime(JavascriptLibrary* library, DynamicObject* nowObject);
        void InitializePlainTime(JavascriptLibrary* library, DynamicObject* temporalObject);

        bool IsValidPlainTime(int32 hour, int32 minute, int32 second, int32 ms, int32 us, int32 ns);
        Int128 PlainTimeToNanoseconds(const PlainTimeRecord& rec);
        PlainTimeRecord NanosecondsToPlainTime(Int128 dayNs);

        DynamicObject* CreatePlainTime(const PlainTimeRecord& rec, ScriptContext* scriptContext);
        DynamicObject* CreatePlainTimeWithNewTarget(
            const PlainTimeRecord& rec,
            Var newTarget,
            ScriptContext* scriptContext);

        bool TryGetPlainTime(Var val, PlainTimeRecord* outTime);
        PlainTimeRecord ToTemporalPlainTimeRecord(
            Var item,
            Var optionsVar,
            bool hasOptions,
            ScriptContext* scriptContext);

        const char16* TryGetPlainTimeDebuggerDisplayName(const FunctionInfo* functionInfo);
    } // namespace Temporal
} // namespace Js
