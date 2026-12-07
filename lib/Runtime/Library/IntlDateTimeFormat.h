//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#pragma once

namespace Js
{
#ifdef INTL_ICU
    class IntlDateTimeFormat
    {
    public:
        enum class DateTimeRequired : uint8
        {
            Date = 0,
            Time = 1,
            Any = 2
        };

        enum class DateTimeDefaults : uint8
        {
            Date = 0,
            Time = 1,
            All = 2
        };

        class EntryInfo
        {
        public:
            static FunctionInfo NewInstance;
            static FunctionInfo SupportedLocalesOf;
            static FunctionInfo GetFormat;
            static FunctionInfo BoundFormat;
            static FunctionInfo FormatToParts;
            static FunctionInfo FormatRange;
            static FunctionInfo FormatRangeToParts;
            static FunctionInfo ResolvedOptions;
        };

        static void Initialize(JavascriptLibrary* library, DynamicObject* intlObject);

        static JavascriptString* FormatDate(
            double timeValue,
            Var locales,
            Var options,
            DateTimeRequired required,
            DateTimeDefaults defaults,
            ScriptContext* scriptContext);

        enum class TemporalFormatKind : uint8
        {
            Instant = 0,
            PlainDate = 1,
            PlainTime = 2,
            PlainDateTime = 3,
            PlainYearMonth = 4,
            PlainMonthDay = 5,
            ZonedDateTime = 6
        };

        struct TemporalFormatInput
        {
            TemporalFormatKind kind;
            double epochMs;
            const char* calendarId; // Static canonical ASCII calendar ID ("iso8601", ...), or nullptr.
            char timeZoneId[128];   // Self-contained ASCII timezone ID for ZonedDateTime, else empty.
        };

        static JavascriptString* FormatTemporalToLocaleString(
            const TemporalFormatInput& input,
            Var locales,
            Var options,
            ScriptContext* scriptContext);

        static Var EntryNewInstance(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntrySupportedLocalesOf(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryGetFormat(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryBoundFormat(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryFormatToParts(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryFormatRange(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryFormatRangeToParts(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryResolvedOptions(RecyclableObject* function, CallInfo callInfo, ...);
    };
#endif
}
