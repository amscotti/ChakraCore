//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#pragma once

namespace Js
{
    class ModuleRecordBase;
    class ModuleNamespace;
    typedef SList<PropertyId> ExportedNames;
    typedef SList<ModuleRecordBase*> ExportModuleRecordList;
    struct ModuleNameRecord
    {
        ModuleNameRecord(const ModuleNameRecord& other)
            :module(other.module), bindingName(other.bindingName)
        {}
        ModuleNameRecord(ModuleRecordBase* module, PropertyId bindingName)
            :module(module), bindingName(bindingName)
        {}
        ModuleNameRecord() {}
        Field(ModuleRecordBase*) module;
        Field(PropertyId) bindingName;
    };
    typedef SList<ModuleNameRecord> ResolveSet;

    // ModuleRecord need to keep rootFunction etc. alive.
    class ModuleRecordBase : public FinalizableObject
    {
    public:
        static const uint32 ModuleMagicNumber;
        // Non-string sentinel stored in ModuleNameRecord::bindingName for namespace
        // bindings (`import * as ns` / `export * as ns`). Never collides with any
        // literal string export name (including `"*"` or `""`).
        static const PropertyId NamespaceBindingPropertyId = Constants::NoProperty;
        static const PropertyId DeferredNamespaceBindingPropertyId = (PropertyId)-2;
        static const PropertyId SourceBindingPropertyId = (PropertyId)-3;
        ModuleRecordBase(JavascriptLibrary* library) :
            namespaceObject(nullptr), deferredNamespaceObject(nullptr), moduleSourceObject(nullptr), wasEvaluated(false),
            javascriptLibrary(library),  magicNumber(ModuleMagicNumber){};
        bool WasEvaluated() { return wasEvaluated; }
        void SetWasEvaluated() { Assert(!wasEvaluated); wasEvaluated = true; }
        JavascriptLibrary* GetRealm() { return javascriptLibrary; }  // TODO: do we need to provide this method ?
        virtual ModuleNamespace* GetNamespace() { return namespaceObject; }
        virtual void SetNamespace(ModuleNamespace* moduleNamespace) { namespaceObject = moduleNamespace; }
        virtual ModuleNamespace* GetDeferredNamespace() { return deferredNamespaceObject; }
        virtual void SetDeferredNamespace(ModuleNamespace* moduleNamespace) { deferredNamespaceObject = moduleNamespace; }
        virtual Var GetModuleSource() { return moduleSourceObject; }
        virtual void SetModuleSource(Var moduleSource) { moduleSourceObject = moduleSource; }

        virtual ExportedNames* GetExportedNames(ExportModuleRecordList* exportStarSet) = 0;
        // return false when "ambiguous".
        // otherwise nullptr means "null" where we have circular reference/cannot resolve.
        virtual bool ResolveExport(PropertyId exportName, ResolveSet* resolveSet, ModuleNameRecord** exportRecord) = 0;
        virtual bool ModuleDeclarationInstantiation() = 0;
        virtual void GenerateRootFunction() = 0;
        virtual Var ModuleEvaluation() = 0;
        virtual bool IsSourceTextModuleRecord() { return false; }

    protected:
        Field(uint32) magicNumber;
        Field(ModuleNamespace*) namespaceObject;
        Field(ModuleNamespace*) deferredNamespaceObject;
        Field(Var) moduleSourceObject;
        Field(bool) wasEvaluated;
        Field(JavascriptLibrary*) javascriptLibrary;
    };
}
