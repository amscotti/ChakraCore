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
