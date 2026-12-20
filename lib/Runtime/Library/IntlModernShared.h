//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#pragma once

#include "Library/HiddenObjectState.h"

#ifdef INTL_ICU
#include "PlatformAgnostic/ChakraICU.h"
#endif

namespace Js
{
#ifdef INTL_ICU
    class IntlModernBuiltIns
    {
    public:
        class EntryInfo
        {
        public:
            static FunctionInfo GetCanonicalLocales;
        };

        static Var EntryGetCanonicalLocales(RecyclableObject* function, CallInfo callInfo, ...);

        static DynamicObject* RegisterClassImpl(
            JavascriptLibrary* library,
            DynamicObject* intlObject,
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
        static RuntimeFunction* CreateBoundFunctionImpl(
            JavascriptLibrary* library,
            FunctionInfo* functionInfo,
            int length);
    };

    namespace IntlModern
    {
        enum class IntlModernKind : uint8
        {
            Locale,
            ListFormat,
            RelativeTimeFormat,
            DisplayNames,
            Segmenter,
            Segments,
            SegmentIterator,
            DurationFormat,
            Collator,
            PluralRules,
            NumberFormat,
            DateTimeFormat,
            BoundFunction
        };

        class IntlModernState : public HiddenObjectState
        {
        protected:
            explicit IntlModernState(IntlModernKind kind);

        public:
            bool IsValidState() const;
            IntlModernKind GetKind() const { return static_cast<IntlModernKind>(GetRawKind()); }

            virtual JavascriptString* GetLocaleTag() const { return nullptr; }
        };

        bool SetState(DynamicObject* obj, IntlModernState* state);
        IntlModernState* TryGetRawState(Var val, IntlModernKind kind);
        RuntimeFunction* CreateBoundIntlFunction(
            JavascriptLibrary* library,
            FunctionInfo* functionInfo,
            int length,
            IntlModernState* target);
        IntlModernState* TryGetBoundTargetRaw(Var fnVal, IntlModernKind expectedTargetKind);

        template <typename T>
        inline T* TryGetBoundTarget(Var fnVal, IntlModernKind expectedTargetKind)
        {
            return static_cast<T*>(TryGetBoundTargetRaw(fnVal, expectedTargetKind));
        }

        void ThrowInvalidReceiverTypeError(ScriptContext* scriptContext, const char16* methodName);

        template <typename T>
        inline T* TryGetState(Var val, IntlModernKind kind)
        {
            return static_cast<T*>(TryGetRawState(val, kind));
        }

        template <typename T>
        inline T* RequireState(Var val, IntlModernKind kind, ScriptContext* scriptContext, const char16* methodName)
        {
            T* state = TryGetState<T>(val, kind);
            if (state == nullptr)
            {
                ThrowInvalidReceiverTypeError(scriptContext, methodName);
            }
            return state;
        }

        JavascriptString* GetLocaleTagFromState(IntlModernState* localeState);
        JavascriptString* TryGetLocaleTagIfLocaleObject(Var val);

        DynamicObject* OrdinaryCreateFromConstructor(
            Var newTarget,
            ScriptContext* scriptContext,
            DynamicObject* (JavascriptLibrary::*getProto)() const);

        DynamicObject* RegisterIntlClass(
            JavascriptLibrary* library,
            DynamicObject* intlObject,
            const char16* className,
            FunctionInfo* ctorInfo,
            int length,
            const char16* toStringTag,
            DynamicObject* prototypeParent = nullptr,
            RuntimeFunction** outCtor = nullptr);

        JavascriptFunction* AddIntlMethod(
            JavascriptLibrary* library,
            DynamicObject* obj,
            const char16* methodName,
            FunctionInfo* functionInfo,
            int length);

        RuntimeFunction* AddIntlGetter(
            JavascriptLibrary* library,
            DynamicObject* obj,
            const char16* propName,
            FunctionInfo* functionInfo);

        DynamicObject* CreatePlainDataObject(ScriptContext* scriptContext);
        void SetDataProperty(DynamicObject* obj, PropertyId propId, Var value);
        void SetDataProperty(DynamicObject* obj, const char16* propName, Var value, ScriptContext* scriptContext);

        JavascriptString* CreateAsciiString(const char* ascii, size_t len, ScriptContext* scriptContext);
        JavascriptString* CreateAsciiString(const char* ascii, ScriptContext* scriptContext);
        JavascriptString* CreateUtf16String(const UChar* utf16, int32_t len, ScriptContext* scriptContext);

        class ScopedAsciiString
        {
        private:
            char stackBuf[256];
            char* buf;
            size_t len;
            bool isAscii;
            bool oom;

        public:
            ScopedAsciiString();
            ~ScopedAsciiString();

            ScopedAsciiString(const ScopedAsciiString&) = delete;
            ScopedAsciiString& operator=(const ScopedAsciiString&) = delete;

            bool Init(JavascriptString* str);
            const char* Data() const { return buf; }
            size_t Length() const { return len; }
            bool IsAscii() const { return isAscii; }
            bool IsOom() const { return oom; }
        };

        void __declspec(noreturn) ThrowRangeErrorMessage(ScriptContext* scriptContext, const char16* message);
        void __declspec(noreturn) ThrowLocaleRangeError(ScriptContext* scriptContext, JavascriptString* tag);
        void __declspec(noreturn) ThrowOptionRangeError(
            ScriptContext* scriptContext,
            const char16* optionName,
            JavascriptString* optionValue,
            const char16* const* expectedValues,
            size_t expectedCount);

        bool IsAsciiAlpha(char ch);
        bool IsAsciiDigit(char ch);
        bool IsAsciiAlnum(char ch);
        char ToAsciiLower(char ch);
        char ToAsciiUpper(char ch);

        bool IsUnicodeLanguageSubtag(const char* sub, size_t len);
        bool IsUnicodeScriptSubtag(const char* sub, size_t len);
        bool IsUnicodeRegionSubtag(const char* sub, size_t len);
        bool IsUnicodeVariantSubtag(const char* sub, size_t len);
        bool IsUnicodeTypeNonterminal(const char* str, size_t len);
        bool IsValidUnicodeLanguageId(const char* tag, size_t len);
        bool IsStructurallyValidUnicodeLanguageTag(const char* tag, size_t len);

        bool TryCanonicalizeUnicodeLocaleId(
            const char* tag,
            size_t len,
            ScriptContext* scriptContext,
            JavascriptString** outCanonical);
        JavascriptString* CanonicalizeUnicodeLocaleId(const char* tag, size_t len, ScriptContext* scriptContext);
        JavascriptString* ValidateAndCanonicalizeUnicodeLocaleId(JavascriptString* tag, ScriptContext* scriptContext);

        JavascriptString* MaximizeLocaleId(const char* canonicalTag, size_t len, ScriptContext* scriptContext);
        JavascriptString* MinimizeLocaleId(const char* canonicalTag, size_t len, ScriptContext* scriptContext);

        JavascriptArray* CanonicalizeLocaleList(Var locales, ScriptContext* scriptContext);

        RecyclableObject* GetOptionsObject(Var options, ScriptContext* scriptContext);
        RecyclableObject* CoerceOptionsToObject(Var options, ScriptContext* scriptContext);

        // `fallback`, when non-null, must have static storage duration: the
        // returned JavascriptString may wrap it without copying.
        JavascriptString* GetStringOption(
            RecyclableObject* options,
            PropertyId propId,
            const char16* optionName,
            const char16* const* values,
            size_t valueCount,
            const char16* fallback,
            ScriptContext* scriptContext);
        // `fallback`, when non-null, must have static storage duration: the
        // returned JavascriptString may wrap it without copying.
        JavascriptString* GetStringOption(
            RecyclableObject* options,
            const char16* optionName,
            const char16* const* values,
            size_t valueCount,
            const char16* fallback,
            ScriptContext* scriptContext);

        int GetBoolOption(RecyclableObject* options, PropertyId propId, int fallback, ScriptContext* scriptContext);
        int GetBoolOption(RecyclableObject* options, const char16* propName, int fallback, ScriptContext* scriptContext);

        enum class NumberRoundingType : uint8
        {
            FractionDigits = 0,
            SignificantDigits = 1,
            MorePrecision = 2,
            LessPrecision = 3
        };

        enum class NumberRoundingMode : uint8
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

        struct NumberDigitOptions
        {
            int32 minimumIntegerDigits;
            int32 minimumFractionDigits;
            int32 maximumFractionDigits;
            int32 minimumSignificantDigits;
            int32 maximumSignificantDigits;
            int32 roundingIncrement;
            NumberRoundingType roundingType;
            NumberRoundingMode roundingMode;
            bool stripTrailingZerosIfInteger;
            bool hasFractionDigits;
            bool hasSignificantDigits;
        };

        int32 DefaultNumberOption(
            Var value,
            int32 minimum,
            int32 maximum,
            int32 fallback,
            bool hasFallback,
            bool* outIsUndefined,
            ScriptContext* scriptContext);
        int32 GetNumberOption(
            RecyclableObject* options,
            PropertyId propId,
            int32 minimum,
            int32 maximum,
            int32 fallback,
            ScriptContext* scriptContext);
        int32 GetNumberOption(
            RecyclableObject* options,
            const char16* propName,
            int32 minimum,
            int32 maximum,
            int32 fallback,
            ScriptContext* scriptContext);

        void SetNumberFormatDigitOptions(
            RecyclableObject* options,
            int32 mnfdDefault,
            int32 mxfdDefault,
            bool isCompactNotation,
            NumberDigitOptions* outOpts,
            ScriptContext* scriptContext);

        bool AppendDigitAndRoundingSkeleton(
            const NumberDigitOptions& opts,
            UChar* buf,
            size_t cap,
            size_t* inOutLen);

        const char16* GetRoundingModeName(NumberRoundingMode mode);
        const char16* GetRoundingPriorityName(NumberRoundingType type);

        JavascriptString* GetDefaultLocale(ScriptContext* scriptContext);
        bool IsSupportedNumberingSystem(const char* nu, size_t len);
        bool StripUnicodeAndPrivateExtensionsTag(const char* tag, size_t len, size_t* outBaseLen);
        bool BestAvailableLocaleTag(
            IntlModernKind kind,
            const char* baseTag,
            size_t baseLen,
            char* outBuf,
            size_t outCap,
            size_t* outLen,
            ScriptContext* scriptContext = nullptr);

        const char16* TryGetDebuggerDisplayName(const FunctionInfo* functionInfo);
        bool OrdinaryHasInstanceWithoutSymbol(RecyclableObject* targetProto, Var objVal, ScriptContext* scriptContext);
        bool ExtractUnicodeExtensionKeyword(
            const char* canonicalTag,
            size_t len,
            const char key[2],
            char* outVal,
            size_t outCap,
            bool* outPresent);

        struct ResolvedLocale
        {
            JavascriptString* locale;
            JavascriptString* dataLocale;
            JavascriptString* numberingSystem;
        };

        ResolvedLocale ResolveLocale(
            IntlModernKind kind,
            JavascriptArray* requestedLocales,
            const char16* localeMatcher,
            const char16* const* relevantExtensionKeys,
            size_t keyCount,
            const char16* overrideNumberingSystem,
            ScriptContext* scriptContext);

        JavascriptArray* SupportedLocales(
            IntlModernKind kind,
            Var locales,
            Var options,
            ScriptContext* scriptContext);
    }
#endif
}
