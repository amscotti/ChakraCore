//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#pragma once

namespace Js
{
#ifdef INTL_ICU
    namespace Temporal
    {
        struct ParsedDurationRecord;
    }

    class IntlDurationFormat
    {
    public:
        class EntryInfo
        {
        public:
            static FunctionInfo NewInstance;
            static FunctionInfo SupportedLocalesOf;
            static FunctionInfo Format;
            static FunctionInfo FormatToParts;
            static FunctionInfo ResolvedOptions;
        };

        static void Initialize(JavascriptLibrary* library, DynamicObject* intlObject);

        static JavascriptString* FormatDurationRecord(
            const Temporal::ParsedDurationRecord& duration,
            Var locales,
            Var options,
            ScriptContext* scriptContext);

        static Var EntryNewInstance(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntrySupportedLocalesOf(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryFormat(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryFormatToParts(RecyclableObject* function, CallInfo callInfo, ...);
        static Var EntryResolvedOptions(RecyclableObject* function, CallInfo callInfo, ...);
    };
#endif
}
