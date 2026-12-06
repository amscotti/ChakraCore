//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft Corporation and contributors. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

#pragma once

namespace Wasm
{
    class WasmGlobal
    {
    public:
        WasmGlobal(GlobalReferenceTypes::Type refType, uint32 offset, WasmTypes::WasmType type, bool isMutable, const WasmConstExpr& init) :
            m_rType(refType),
            m_type(type),
            m_isMutable(isMutable),
            m_isExternal(false),
            m_offset(offset),
            m_init(init)
        {};
        WasmTypes::WasmType GetType() const { return m_type; }
        bool IsMutable() const { return m_isMutable; }
        bool IsExternal() const { return m_isExternal; }
        void SetExternal(bool isExternal) { m_isExternal = isExternal; }
        uint32 GetOffset() const { return m_offset; }
        void SetOffset(uint32 offset) { m_offset = offset; }
        GlobalReferenceTypes::Type GetReferenceType() const { return m_rType; }

        const WasmConstExpr& GetInitExpr() const;
    private:
        GlobalReferenceTypes::Type m_rType;
        WasmTypes::WasmType m_type;
        bool m_isMutable;
        bool m_isExternal;
        uint32 m_offset;
        WasmConstExpr m_init;
    };
} // namespace Wasm
