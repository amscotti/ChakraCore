//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#pragma once

#include "Library/HiddenObjectState.h"

namespace Js
{
    class TemporalBuiltIns
    {
    public:
        static void Initialize(JavascriptLibrary* library, DynamicObject* temporalObject);

        static DynamicObject* RegisterClassImpl(
            JavascriptLibrary* library,
            DynamicObject* temporalObject,
            const char16* className,
            FunctionInfo* ctorInfo,
            int length,
            const char16* toStringTag,
            DynamicObject* prototypeParent,
            RuntimeFunction** outCtor);

        static JavascriptFunction* AddMethodImpl(
            JavascriptLibrary* library,
            DynamicObject* obj,
            const char16* methodName,
            FunctionInfo* functionInfo,
            int length);

        static RuntimeFunction* AddGetterImpl(
            JavascriptLibrary* library,
            DynamicObject* obj,
            const char16* propName,
            FunctionInfo* functionInfo);

        static void SetToStringTagImpl(
            JavascriptLibrary* library,
            DynamicObject* obj,
            const char16* toStringTag);

        static void AddMemberImpl(
            JavascriptLibrary* library,
            DynamicObject* obj,
            const char16* propName,
            Var value,
            PropertyAttributes attributes);
    };

    namespace Temporal
    {
        using Int128 = __int128;
        using UInt128 = unsigned __int128;

        static constexpr Int128 kNsPerMicrosecond = 1000;
        static constexpr Int128 kNsPerMillisecond = 1000000;
        static constexpr Int128 kNsPerSecond = 1000000000;
        static constexpr Int128 kNsPerMinute = static_cast<Int128>(60) * kNsPerSecond;
        static constexpr Int128 kNsPerHour = static_cast<Int128>(3600) * kNsPerSecond;
        static constexpr Int128 kNsPerDay = static_cast<Int128>(86400) * kNsPerSecond;
        static constexpr Int128 kMaxEpochMilliseconds = 8640000000000000LL;
        static constexpr Int128 kMinEpochMilliseconds = -8640000000000000LL;
        static constexpr Int128 kMaxEpochNanoseconds =
            static_cast<Int128>(8640000000000000LL) * kNsPerMillisecond;
        static constexpr Int128 kMinEpochNanoseconds = -kMaxEpochNanoseconds;
        static constexpr UInt128 kMaxTimeDurationLimitNs =
            static_cast<UInt128>(9007199254740992ULL) * static_cast<UInt128>(1000000000ULL);
        static constexpr int32 kPrecisionMinute = -2;
        static constexpr int32 kPrecisionAuto = -1;

        enum class TemporalKind : uint8
        {
            Instant = 0,
            Duration = 1,
            PlainTime = 2,
            PlainDate = 3,
            PlainYearMonth = 4,
            PlainMonthDay = 5,
            PlainDateTime = 6,
            ZonedDateTime = 7
        };

        enum class TemporalCalendarId : uint8
        {
            Iso8601 = 0,
            Buddhist = 1,
            Chinese = 2,
            Coptic = 3,
            Dangi = 4,
            Ethioaa = 5,
            Ethiopic = 6,
            Gregory = 7,
            Hebrew = 8,
            Indian = 9,
            IslamicCivil = 10,
            IslamicTbla = 11,
            IslamicUmalqura = 12,
            Japanese = 13,
            Persian = 14,
            Roc = 15
        };

        enum class TemporalUnit : uint8
        {
            Unset = 0,
            Auto = 1,
            Year = 2,
            Month = 3,
            Week = 4,
            Day = 5,
            Hour = 6,
            Minute = 7,
            Second = 8,
            Millisecond = 9,
            Microsecond = 10,
            Nanosecond = 11
        };

        enum class TemporalUnitGroup : uint8
        {
            Date = 0,
            Time = 1,
            DateTime = 2
        };

        enum class TemporalRoundingMode : uint8
        {
            Ceil = 0,
            Floor = 1,
            Expand = 2,
            Trunc = 3,
            HalfCeil = 4,
            HalfFloor = 5,
            HalfExpand = 6,
            HalfTrunc = 7,
            HalfEven = 8
        };

        enum class TemporalOverflow : uint8
        {
            Constrain = 0,
            Reject = 1
        };

        enum class TemporalDisambiguation : uint8
        {
            Compatible = 0,
            Earlier = 1,
            Later = 2,
            Reject = 3
        };

        enum class TemporalOffsetOption : uint8
        {
            Prefer = 0,
            Use = 1,
            Ignore = 2,
            Reject = 3
        };

        enum class TemporalShowOffset : uint8
        {
            Auto = 0,
            Never = 1
        };

        enum class TemporalShowTimeZoneName : uint8
        {
            Auto = 0,
            Never = 1,
            Critical = 2
        };

        class TemporalState : public HiddenObjectState
        {
        protected:
            explicit TemporalState(TemporalKind kind);

        public:
            bool IsValidState() const;
            TemporalKind GetKind() const { return static_cast<TemporalKind>(GetRawKind()); }
        };

        bool SetState(DynamicObject* obj, TemporalState* state);
        TemporalState* TryGetRawState(Var val, TemporalKind kind);
        TemporalState* TryGetAnyState(Var val);

        void __declspec(noreturn) ThrowTypeErrorMessage(ScriptContext* scriptContext, const char16* message);
        void __declspec(noreturn) ThrowRangeErrorMessage(ScriptContext* scriptContext, const char16* message);
        void __declspec(noreturn) ThrowInvalidReceiverTypeError(ScriptContext* scriptContext, const char16* methodName);

        template <typename T>
        inline T* TryGetState(Var val, TemporalKind kind)
        {
            return static_cast<T*>(TryGetRawState(val, kind));
        }

        template <typename T>
        inline T* RequireState(Var val, TemporalKind kind, ScriptContext* scriptContext, const char16* methodName)
        {
            T* state = TryGetState<T>(val, kind);
            if (state == nullptr)
            {
                ThrowInvalidReceiverTypeError(scriptContext, methodName);
            }
            return state;
        }

        DynamicObject* OrdinaryCreateFromConstructor(
            Var newTarget,
            ScriptContext* scriptContext,
            DynamicObject* (JavascriptLibrary::*getProto)() const);

        DynamicObject* RegisterTemporalClass(
            JavascriptLibrary* library,
            DynamicObject* temporalObject,
            const char16* className,
            FunctionInfo* ctorInfo,
            int length,
            const char16* toStringTag,
            DynamicObject* prototypeParent,
            RuntimeFunction** outCtor);

        JavascriptFunction* AddTemporalMethod(
            JavascriptLibrary* library,
            DynamicObject* obj,
            const char16* methodName,
            FunctionInfo* functionInfo,
            int length);

        RuntimeFunction* AddTemporalGetter(
            JavascriptLibrary* library,
            DynamicObject* obj,
            const char16* propName,
            FunctionInfo* functionInfo);

        void SetDataProperty(DynamicObject* obj, PropertyId propId, Var value);
        void SetDataProperty(DynamicObject* obj, const char16* propName, Var value, ScriptContext* scriptContext);

        JavascriptString* CreateAsciiString(const char* ascii, size_t len, ScriptContext* scriptContext);
        JavascriptString* CreateAsciiString(const char* ascii, ScriptContext* scriptContext);

        class ScopedAsciiString
        {
        private:
            char stackBuf[256];
            char* buf;
            size_t len;
            size_t heapCap;
            bool oom;

        public:
            ScopedAsciiString();
            ~ScopedAsciiString();

            ScopedAsciiString(const ScopedAsciiString&) = delete;
            ScopedAsciiString& operator=(const ScopedAsciiString&) = delete;

            bool Init(JavascriptString* str);
            const char* Data() const { return buf; }
            size_t Length() const { return len; }
            bool IsOom() const { return oom; }
        };

        // 128-bit math, rounding, and BigInt bridge
        inline bool IsValidEpochNanoseconds(Int128 ns)
        {
            return ns >= kMinEpochNanoseconds && ns <= kMaxEpochNanoseconds;
        }

        Int128 FloorDiv128(Int128 num, Int128 den);
        Int128 FloorMod128(Int128 num, Int128 den);

        Int128 RoundNumberToIncrement(Int128 x, UInt128 increment, TemporalRoundingMode mode);
        Int128 RoundNumberToIncrementAsIfPositive(Int128 x, UInt128 increment, TemporalRoundingMode mode);

        bool TryBigIntToInt128(JavascriptBigInt* bi, Int128* outVal);
        bool TryFiniteIntegralDoubleToInt128(double d, Int128* outVal);
        double Int128DivToDouble(Int128 num, UInt128 den);
        double ToIntegerIfIntegral(Var val, ScriptContext* scriptContext, const char16* fieldName);
        double ToIntegerWithTruncation(Var val, ScriptContext* scriptContext, const char16* fieldName);
        int UnitRank(TemporalUnit u);
        TemporalUnit LargerOfTwoTemporalUnits(TemporalUnit u1, TemporalUnit u2);
        TemporalRoundingMode NegateRoundingMode(TemporalRoundingMode mode);
        Int128 ToEpochNanosecondsFromBigIntVar(Var val, ScriptContext* scriptContext);
        JavascriptBigInt* Int128ToBigInt(Int128 val, ScriptContext* scriptContext);

        // Proleptic Gregorian ISO date-time conversions
        bool IsIsoLeapYear(int32 year);
        int32 IsoDaysInMonth(int32 year, int32 month);
        bool IsValidIsoDate(int32 year, int32 month, int32 day);
        int64 IsoDateToEpochDays(int32 year, int32 month, int32 day);
        void EpochDaysToIsoDate(int64 epochDays, int32* outYear, int32* outMonth, int32* outDay);
        Int128 GetUTCEpochNanoseconds(
            int32 year,
            int32 month,
            int32 day,
            int32 hour,
            int32 minute,
            int32 second,
            int32 millisecond,
            int32 microsecond,
            int32 nanosecond);
        void EpochNanosecondsToIsoDateTime(
            Int128 epochNs,
            int32* outYear,
            int32* outMonth,
            int32* outDay,
            int32* outHour,
            int32* outMinute,
            int32* outSecond,
            int32* outMillisecond,
            int32* outMicrosecond,
            int32* outNanosecond);

        // Parsed IXDTF / ISO 8601 representations
        struct ParsedISODateTime
        {
            int32 year;
            int32 month;
            int32 day;
            int32 hour;
            int32 minute;
            int32 second;
            int32 millisecond;
            int32 microsecond;
            int32 nanosecond;
            bool hasTime;
            bool hasZ;
            bool hasOffset;
            bool offsetHasSubMinute;
            Int128 offsetNs;
            bool hasTimeZoneAnnotation;
            bool timeZoneAnnotationIsOffset;
            char timeZoneAnnotation[128];
            bool hasCalendarAnnotation;
            char calendarAnnotation[64];
        };

        struct ParsedDurationRecord
        {
            double years;
            double months;
            double weeks;
            double days;
            double hours;
            double minutes;
            double seconds;
            double milliseconds;
            double microseconds;
            double nanoseconds;
            Int128 totalTimeNs;
        };

        bool ParseTemporalInstantString(const char* str, size_t len, Int128* outEpochNs);
        bool ParseTemporalDateTimeString(const char* str, size_t len, ParsedISODateTime* outParsed);
        bool ParseTemporalTimeString(const char* str, size_t len, ParsedISODateTime* outParsed);
        bool ParseUtcOffsetNanoseconds(
            const char* str,
            size_t len,
            bool allowSubMinute,
            Int128* outOffsetNs,
            bool* outHadSubMinute);
        bool ParseTemporalTimeZoneString(
            const char* str,
            size_t len,
            char* outTzId,
            size_t outCap,
            bool* outIsOffset);
        bool ParseTemporalDurationString(const char* str, size_t len, ParsedDurationRecord* outDuration);

        // ISO formatting helpers
        JavascriptString* FormatISODateTime(
            int32 year,
            int32 month,
            int32 day,
            int32 hour,
            int32 minute,
            int32 second,
            int32 millisecond,
            int32 microsecond,
            int32 nanosecond,
            int32 precision,
            bool hasTimeZoneOffset,
            Int128 offsetNs,
            ScriptContext* scriptContext);

        JavascriptString* FormatISOTime(
            int32 hour,
            int32 minute,
            int32 second,
            int32 millisecond,
            int32 microsecond,
            int32 nanosecond,
            int32 precision,
            ScriptContext* scriptContext);

        JavascriptString* FormatEpochNanosecondsToISOString(
            Int128 epochNs,
            bool hasTimeZoneOffset,
            Int128 offsetNs,
            int32 precision,
            ScriptContext* scriptContext);

        // Shared option parsing helpers (ECMA-262 property-read order & error semantics)
        RecyclableObject* GetOptionsObject(Var options, ScriptContext* scriptContext);
        bool GetStringOption(
            RecyclableObject* options,
            const char16* propName,
            const char16* const* allowedValues,
            size_t allowedCount,
            size_t* outIndex,
            ScriptContext* scriptContext);
        TemporalUnit ParseTemporalUnitString(
            JavascriptString* unitStr,
            TemporalUnitGroup unitGroup,
            bool allowAuto,
            bool allowDay);
        TemporalUnit GetTemporalUnitValuedOption(
            RecyclableObject* options,
            const char16* propName,
            TemporalUnitGroup unitGroup,
            bool allowAuto,
            bool allowDay,
            bool required,
            TemporalUnit defaultUnit,
            ScriptContext* scriptContext);
        TemporalRoundingMode GetRoundingModeOption(
            RecyclableObject* options,
            TemporalRoundingMode defaultMode,
            ScriptContext* scriptContext);
        TemporalOverflow GetTemporalOverflowOption(
            RecyclableObject* options,
            ScriptContext* scriptContext);
        TemporalDisambiguation GetTemporalDisambiguationOption(
            RecyclableObject* options,
            ScriptContext* scriptContext);
        TemporalOffsetOption GetTemporalOffsetOption(
            RecyclableObject* options,
            TemporalOffsetOption defaultOpt,
            ScriptContext* scriptContext);
        TemporalShowOffset GetTemporalShowOffsetOption(
            RecyclableObject* options,
            ScriptContext* scriptContext);
        TemporalShowTimeZoneName GetTemporalShowTimeZoneNameOption(
            RecyclableObject* options,
            ScriptContext* scriptContext);
        int64 GetRoundingIncrementOption(RecyclableObject* options, ScriptContext* scriptContext);
        int32 GetTemporalFractionalSecondDigitOption(RecyclableObject* options, ScriptContext* scriptContext);
        void ValidateTemporalRoundingIncrement(
            int64 increment,
            int64 dividend,
            bool inclusive,
            ScriptContext* scriptContext);

        struct SecondsStringPrecisionRecord
        {
            int32 precision; // kPrecisionMinute (-2), kPrecisionAuto (-1), or 0..9
            TemporalUnit unit;
            int64 increment;
        };

        SecondsStringPrecisionRecord ToSecondsStringPrecisionRecord(
            TemporalUnit smallestUnit,
            int32 fractionalSecondDigits);

        struct DifferenceSettings
        {
            TemporalUnit smallestUnit;
            TemporalUnit largestUnit;
            TemporalRoundingMode roundingMode;
            int64 roundingIncrement;
        };

        DifferenceSettings GetDifferenceSettings(
            bool isSince,
            RecyclableObject* options,
            TemporalUnitGroup unitGroup,
            TemporalUnit fallbackSmallestUnit,
            TemporalUnit smallestLargestDefaultUnit,
            bool allowDay,
            ScriptContext* scriptContext);

        int64 UnitToNanoseconds(TemporalUnit unit);
        void ParseDurationLikeArgument(
            Var durationLike,
            ParsedDurationRecord* outDuration,
            ScriptContext* scriptContext);

        // System wall-clock & time zone helpers (ICU4C 74+ safe under INTL_ICU; UTC fallback otherwise)
        void FormatMinuteOffsetString(Int128 offsetNs, char* outBuf, size_t outCap);
        void FormatExactOffsetString(Int128 offsetNs, char* outBuf, size_t outCap);
        bool IsUtcAlias(const char* s, size_t len);
        bool IsValidTimeZoneIANAName(const char* s, size_t len);
#ifdef INTL_ICU
        bool TryMatchIanaTimeZone(
            const char* tzAscii,
            size_t tzLen,
            char* outId,
            size_t outCap,
            ScriptContext* scriptContext);
#endif
        void CanonicalizePrimaryTimeZoneId(
            const char* inputId,
            char* outId,
            size_t outCap,
            ScriptContext* scriptContext);
        void ParseTimeZoneIdentifier(
            Var tzVal,
            char* outId,
            size_t outCap,
            ScriptContext* scriptContext);
        bool TimeZoneEquals(
            const char* tzA,
            const char* tzB,
            ScriptContext* scriptContext);
        Int128 GetSystemEpochNanoseconds(ScriptContext* scriptContext);
        void GetSystemTimeZoneIdentifier(char* outId, size_t outCap, ScriptContext* scriptContext);
        bool ResolveTimeZoneOffsetForInstant(
            const char* tzInput,
            size_t tzInputLen,
            Int128 epochNs,
            Int128* outOffsetNs,
            ScriptContext* scriptContext);
        void ToTemporalTimeZoneIdentifier(
            Var tzVal,
            char* outId,
            size_t outCap,
            ScriptContext* scriptContext);

        // Debugger helper
        const char16* TryGetDebuggerDisplayName(const FunctionInfo* functionInfo);
    } // namespace Temporal
} // namespace Js
