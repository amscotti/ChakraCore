//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft Corporation and contributors. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

#pragma once

namespace Wasm
{

    enum class ElemSegmentMode : uint8
    {
        Active = 0,
        Passive = 1,
        Declarative = 2
    };

    class WasmElementSegment
    {
    public:
        WasmElementSegment(ArenaAllocator* alloc, const uint32 index, const WasmConstExpr& initExpr, const uint32 numElem, ElemSegmentMode mode = ElemSegmentMode::Active, WasmTypes::WasmType elemType = WasmTypes::FuncRef, bool isExprs = false);
        WasmElementSegment(ArenaAllocator* alloc, const uint32 numElem, ElemSegmentMode mode, WasmTypes::WasmType elemType = WasmTypes::FuncRef, bool isExprs = false);
        void AddElement(const uint32 funcIndex);
        uint32 GetElement(const uint32 tableIndex) const;
        void AddElementExpr(const WasmConstExpr& expr);
        const WasmConstExpr& GetElementExpr(const uint32 elemIndex) const;
        uint32 GetNumElements() const { return m_numElem; }
        const WasmConstExpr& GetOffsetExpr() const { return m_offsetExpr; }
        uint32 GetTableIndex() const { return m_index; }
        ElemSegmentMode GetMode() const { return m_mode; }
        WasmTypes::WasmType GetElementType() const { return m_elemType; }
        bool IsExprs() const { return m_isExprs; }
        bool IsActive() const { return m_mode == ElemSegmentMode::Active; }
        bool IsPassive() const { return m_mode == ElemSegmentMode::Passive; }
        bool IsDeclarative() const { return m_mode == ElemSegmentMode::Declarative; }
    private:
        ArenaAllocator* m_alloc;
        uint32 m_index;
        const WasmConstExpr m_offsetExpr;
        uint32 m_numElem;
        uint32 m_offset;
        uint32 m_elemIdx;
        uint32* m_elems;
        WasmConstExpr* m_exprs;
        WasmTypes::WasmType m_elemType;
        ElemSegmentMode m_mode;
        bool m_isExprs;

        void Init();
        void InitExprs();
    };
} // Namespace Wasm
