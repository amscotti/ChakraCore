//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#pragma once

namespace Js
{
    class SubString sealed : public JavascriptString
    {
        Field(void const *) originalFullStringReference;          // Only here to prevent recycler to free this buffer.
        Field(void const *) unused; // Recycler would allocate this space anyway due to bucket sizing, so make it explicit

        SubString(void const * originalFullStringReference, const char16* subString, charcount_t length, StaticType *stringTypeStatic, ScriptContext *scriptContext) :
            JavascriptString(stringTypeStatic)
        {
            this->SetBuffer(subString);
            this->originalFullStringReference = originalFullStringReference;
            this->SetLengthUnchecked(length);

#ifdef PROFILE_STRINGS
            StringProfiler::RecordNewString(scriptContext, this->UnsafeGetBuffer(), this->GetLength());
#endif
            UNREFERENCED_PARAMETER(scriptContext);
        }

        SubString(void const * originalFullStringReference, const char16* subString, charcount_t length, ScriptContext *scriptContext) :
            SubString(originalFullStringReference, subString, length, scriptContext->GetLibrary()->GetStringTypeStatic(), scriptContext)
        {
        }

    protected:
        DEFINE_VTABLE_CTOR(SubString, JavascriptString);

    public:
        static inline JavascriptString* New(JavascriptString* string, charcount_t start, charcount_t length, ScriptContext* scriptContext);
        static inline JavascriptString* New(JavascriptString* string, charcount_t start, charcount_t length);
        static inline const void* ResolveOriginalStringReference(JavascriptString* string, const char16* base);
        static inline JavascriptString* NewWithBase(
            JavascriptString* string,
            const char16* base,
            const void* originalFullStringReference,
            charcount_t start,
            charcount_t length,
            ScriptContext* scriptContext);
        static JavascriptString* New(const char16* stringStr, charcount_t start, charcount_t length, ScriptContext *scriptContext);
        virtual const char16* GetSz() override;
        virtual void const * GetOriginalStringReference() override;
        virtual size_t GetAllocatedByteCount() const override;
        virtual bool IsSubstring() const override;
        virtual void CachePropertyRecord(_In_ PropertyRecord const* propertyRecord) override;
    };

    inline const void* SubString::ResolveOriginalStringReference(JavascriptString* string, const char16* base)
    {
        if (VirtualTableInfo<LiteralStringWithPropertyStringPtr>::HasVirtualTable(string))
        {
            LiteralStringWithPropertyStringPtr * lstr = static_cast<LiteralStringWithPropertyStringPtr*>(string);
            return lstr->HasPropertyRecord() ? lstr->GetOriginalStringReference() : base;
        }
        if (VirtualTableInfo<LiteralString>::HasVirtualTable(string))
        {
            return base;
        }
        if (VirtualTableInfo<SubString>::HasVirtualTable(string))
        {
            SubString * sub = static_cast<SubString*>(string);
            return sub->originalFullStringReference != nullptr ? sub->originalFullStringReference : base;
        }
        return string->GetOriginalStringReference();
    }

    inline JavascriptString* SubString::NewWithBase(
        JavascriptString* string,
        const char16* base,
        const void* originalFullStringReference,
        charcount_t start,
        charcount_t length,
        ScriptContext* scriptContext)
    {
        AssertMsg(IsValidCharCount(start), "start is out of range");
        AssertMsg(IsValidCharCount(length), "length is out of range");
        Assert(scriptContext == string->GetScriptContext());

        JavascriptLibrary *library = scriptContext->GetLibrary();
        if (!length)
        {
            return library->GetEmptyString();
        }

        const charcount_t strLen = string->GetLength();
        AssertOrFailFast(start <= strLen && length <= strLen - start);

        if (length == strLen)
        {
            return string;
        }

        if (length == 1)
        {
            const char16 ch = base[start];
            return library->GetCharStringCache().GetStringForChar(ch);
        }

        const char16 * subString = base + start;
        Recycler* recycler = scriptContext->GetRecycler();

#if SYSINFO_IMAGE_BASE_AVAILABLE
        AssertMsg(AutoSystemInfo::IsJscriptModulePointer((void*)originalFullStringReference)
            || recycler->IsValidObject((void*)originalFullStringReference)
            || (VirtualTableInfo<PropertyRecord>::HasVirtualTable((void*)originalFullStringReference) && ((PropertyRecord*)originalFullStringReference)->IsBound())
            || (string->GetLength() == 1 && originalFullStringReference == library->GetCharStringCache().GetStringForChar(string->GetString()[0])->UnsafeGetBuffer()),
            "Owning pointer for SubString must be static or GC pointer, property record bound by thread allocator, or character buffer in global string cache");
#endif

        return RecyclerNew(recycler, SubString, originalFullStringReference, subString, length, library->GetStringTypeStatic(), scriptContext);
    }

    inline JavascriptString* SubString::New(JavascriptString* string, charcount_t start, charcount_t length, ScriptContext* scriptContext)
    {
        AssertMsg(IsValidCharCount(start), "start is out of range");
        AssertMsg(IsValidCharCount(length), "length is out of range");
        Assert(scriptContext == string->GetScriptContext());

        JavascriptLibrary *library = scriptContext->GetLibrary();
        if (!length)
        {
            return library->GetEmptyString();
        }

        const charcount_t strLen = string->GetLength();
        AssertOrFailFast(start <= strLen && length <= strLen - start);

        if (length == strLen)
        {
            return string;
        }

        if (length == 1)
        {
            const char16 ch = string->GetString()[start];
            return library->GetCharStringCache().GetStringForChar(ch);
        }

        const char16 * base = string->GetString();
        const char16 * subString = base + start;
        void const * originalFullStringReference;

        if (VirtualTableInfo<LiteralStringWithPropertyStringPtr>::HasVirtualTable(string))
        {
            LiteralStringWithPropertyStringPtr * lstr = static_cast<LiteralStringWithPropertyStringPtr*>(string);
            originalFullStringReference = lstr->HasPropertyRecord() ? lstr->GetOriginalStringReference() : base;
        }
        else if (VirtualTableInfo<LiteralString>::HasVirtualTable(string))
        {
            originalFullStringReference = base;
        }
        else if (VirtualTableInfo<SubString>::HasVirtualTable(string))
        {
            SubString * sub = static_cast<SubString*>(string);
            originalFullStringReference = sub->originalFullStringReference != nullptr ? sub->originalFullStringReference : base;
        }
        else
        {
            originalFullStringReference = string->GetOriginalStringReference();
        }

        Recycler* recycler = scriptContext->GetRecycler();

#if SYSINFO_IMAGE_BASE_AVAILABLE
        AssertMsg(AutoSystemInfo::IsJscriptModulePointer((void*)originalFullStringReference)
            || recycler->IsValidObject((void*)originalFullStringReference)
            || (VirtualTableInfo<PropertyRecord>::HasVirtualTable((void*)originalFullStringReference) && ((PropertyRecord*)originalFullStringReference)->IsBound())
            || (string->GetLength() == 1 && originalFullStringReference == library->GetCharStringCache().GetStringForChar(string->GetString()[0])->UnsafeGetBuffer()),
            "Owning pointer for SubString must be static or GC pointer, property record bound by thread allocator, or character buffer in global string cache");
#endif

        return RecyclerNew(recycler, SubString, originalFullStringReference, subString, length, library->GetStringTypeStatic(), scriptContext);
    }

    inline JavascriptString* SubString::New(JavascriptString* string, charcount_t start, charcount_t length)
    {
        return SubString::New(string, start, length, string->GetScriptContext());
    }
}
