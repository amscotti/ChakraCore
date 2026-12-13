#-------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
# Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
#-------------------------------------------------------------------------------------------------------
# Design A for comparison: the flag on the JavascriptSymbol object, carried by the explicit clone of a symbol value.
import pathlib
def rep(path, old, new):
    p = pathlib.Path(path)
    with open(p, encoding="utf-8", newline="") as f: t = f.read()
    assert t.count(old) == 1, (path, old[:50], t.count(old))
    with open(p, "w", encoding="utf-8", newline="") as f: f.write(t.replace(old, new))
rep("lib/Runtime/Library/JavascriptSymbol.h",
'''        JavascriptSymbol(const PropertyRecord* val, StaticType* type) :
            RecyclableObject(type),
            propertyRecordUsageCache(type, val)
        {
            Assert(type->GetTypeId() == TypeIds_Symbol);
        }

        const PropertyRecord* GetValue() { return propertyRecordUsageCache.GetPropertyRecord(); }''',
'''        Field(bool) hasDescription;

    public:
        JavascriptSymbol(const PropertyRecord* val, StaticType* type, bool hasDescription = true) :
            RecyclableObject(type),
            propertyRecordUsageCache(type, val),
            hasDescription(hasDescription)
        {
            Assert(type->GetTypeId() == TypeIds_Symbol);
        }

        const PropertyRecord* GetValue() { return propertyRecordUsageCache.GetPropertyRecord(); }
        bool HasDescription() const { return (bool)hasDescription; }
        void SetHasDescription(bool value) { hasDescription = value; }''')
rep("lib/Runtime/Library/JavascriptLibrary.h",
'''        JavascriptSymbol* CreateSymbol(JavascriptString* description);
        JavascriptSymbol* CreateSymbol(const char16* description, int descriptionLength);''',
'''        JavascriptSymbol* CreateSymbol(JavascriptString* description, bool hasDescription = true);
        JavascriptSymbol* CreateSymbol(const char16* description, int descriptionLength, bool hasDescription = true);''')
rep("lib/Runtime/Library/JavascriptLibrary.h",
'''        JavascriptSymbol* CreateSymbol(const PropertyRecord* propertyRecord);''',
'''        JavascriptSymbol* CreateSymbol(const PropertyRecord* propertyRecord, bool hasDescription = true);''')
rep("lib/Runtime/Library/JavascriptLibrary.cpp",
'''    JavascriptSymbol* JavascriptLibrary::CreateSymbol(JavascriptString* description)
    {
        return this->CreateSymbol(description->GetString(), (int)description->GetLength());
    }

    JavascriptSymbol* JavascriptLibrary::CreateSymbol(const char16* description, int descriptionLength)
    {''',
'''    JavascriptSymbol* JavascriptLibrary::CreateSymbol(JavascriptString* description, bool hasDescription)
    {
        return this->CreateSymbol(description->GetString(), (int)description->GetLength(), hasDescription);
    }

    JavascriptSymbol* JavascriptLibrary::CreateSymbol(const char16* description, int descriptionLength, bool hasDescription)
    {''')
rep("lib/Runtime/Library/JavascriptLibrary.cpp",
'''        JavascriptSymbol* symbol = RecyclerNew(this->GetRecycler(), JavascriptSymbol, propertyRecord, symbolTypeStatic);''',
'''        JavascriptSymbol* symbol = RecyclerNew(this->GetRecycler(), JavascriptSymbol, propertyRecord, symbolTypeStatic, hasDescription);''')
rep("lib/Runtime/Library/JavascriptLibrary.cpp", '''        return this->CreateSymbol(propertyRecord);
    }''', '''        return this->CreateSymbol(propertyRecord, hasDescription);
    }''')
rep("lib/Runtime/Library/JavascriptLibrary.cpp", '''    JavascriptSymbol* JavascriptLibrary::CreateSymbol(const PropertyRecord* propertyRecord)
    {''', '''    JavascriptSymbol* JavascriptLibrary::CreateSymbol(const PropertyRecord* propertyRecord, bool hasDescription)
    {''')
rep("lib/Runtime/Library/JavascriptSymbol.cpp",
'''            description = scriptContext->GetLibrary()->GetEmptyString();
        }

        return scriptContext->GetLibrary()->CreateSymbol(description);''',
'''            return scriptContext->GetLibrary()->CreateSymbol(scriptContext->GetLibrary()->GetEmptyString(), false);
        }

        return scriptContext->GetLibrary()->CreateSymbol(description);''')
rep("lib/Runtime/Library/JavascriptSymbol.cpp",
'''            return TryInvokeRemotelyOrThrow(EntryDescription, scriptContext, args, JSERR_This_NeedSymbol, _u("Symbol.prototype.description"));
        }

        return scriptContext->GetPropertyString(val->GetPropertyId());''',
'''            return TryInvokeRemotelyOrThrow(EntryDescription, scriptContext, args, JSERR_This_NeedSymbol, _u("Symbol.prototype.description"));
        }

        JavascriptSymbol* symbol = VarIs<JavascriptSymbolObject>(aValue) ? VarTo<JavascriptSymbol>(VarTo<JavascriptSymbolObject>(aValue)->Unwrap()) : VarTo<JavascriptSymbol>(aValue);
        if (!symbol->HasDescription())
        {
            return scriptContext->GetLibrary()->GetUndefined();
        }
        return scriptContext->GetPropertyString(val->GetPropertyId());''')
rep("lib/Runtime/Library/JavascriptSymbol.cpp",
'''        return requestContext->GetSymbol(this->GetValue());''',
'''        JavascriptSymbol* clone = requestContext->GetSymbol(this->GetValue());
        clone->SetHasDescription(this->HasDescription());
        return clone;''')
print("design A applied")
