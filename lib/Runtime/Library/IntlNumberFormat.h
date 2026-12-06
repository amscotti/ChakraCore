//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#pragma once

namespace Js
{
#ifdef INTL_ICU
    class JavascriptBigInt;

    class IntlNumberFormat
    {
    public:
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

        static JavascriptString* FormatNumber(double value, Var locales, Var options, ScriptContext* scriptContext);
        static JavascriptString* FormatBigInt(JavascriptBigInt* bigint, Var locales, Var options, ScriptContext* scriptContext);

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
