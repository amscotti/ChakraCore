//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft Corporation and contributors. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

#include "WasmReaderPch.h"

#ifdef ENABLE_WASM

namespace Wasm
{
    WasmElementSegment::WasmElementSegment(ArenaAllocator* alloc, const uint32 index, const WasmConstExpr& initExpr, const uint32 numElem, ElemSegmentMode mode, WasmTypes::WasmType elemType, bool isExprs) :
        m_alloc(alloc),
        m_index(index),
        m_offsetExpr(initExpr),
        m_numElem(numElem),
        m_offset(0),
        m_elemIdx(0),
        m_elems(nullptr),
        m_exprs(nullptr),
        m_elemType(elemType),
        m_mode(mode),
        m_isExprs(isExprs)
    {}

    WasmElementSegment::WasmElementSegment(ArenaAllocator* alloc, const uint32 numElem, ElemSegmentMode mode, WasmTypes::WasmType elemType, bool isExprs) :
        m_alloc(alloc),
        m_index(0),
        m_offsetExpr(),
        m_numElem(numElem),
        m_offset(0),
        m_elemIdx(0),
        m_elems(nullptr),
        m_exprs(nullptr),
        m_elemType(elemType),
        m_mode(mode),
        m_isExprs(isExprs)
    {
        Assert(mode != ElemSegmentMode::Active);
    }

    void WasmElementSegment::Init()
    {
        Assert(m_numElem > 0);
        Assert(!m_isExprs);
        m_elems = AnewArray(m_alloc, uint32, m_numElem);
        memset(m_elems, Js::Constants::UninitializedValue, m_numElem * sizeof(uint32));
    }

    void WasmElementSegment::InitExprs()
    {
        Assert(m_numElem > 0);
        Assert(m_isExprs);
        m_exprs = AnewArrayZ(m_alloc, WasmConstExpr, m_numElem);
    }

    void WasmElementSegment::AddElement(const uint32 funcIndex)
    {
        Assert(!m_isExprs);
        if (m_elems == nullptr)
        {
            Init();
        }
        Assert(m_elemIdx < m_numElem);
        m_elems[m_elemIdx++] = funcIndex;
    }

    uint32 WasmElementSegment::GetElement(const uint32 tableIndex) const
    {
        Assert(!m_isExprs && m_elems != nullptr);
        return m_elems[tableIndex];
    }

    void WasmElementSegment::AddElementExpr(const WasmConstExpr& expr)
    {
        Assert(m_isExprs);
        if (m_exprs == nullptr)
        {
            InitExprs();
        }
        Assert(m_elemIdx < m_numElem);
        m_exprs[m_elemIdx++] = expr;
    }

    const WasmConstExpr& WasmElementSegment::GetElementExpr(const uint32 elemIndex) const
    {
        Assert(m_isExprs && m_exprs != nullptr && elemIndex < m_numElem);
        return m_exprs[elemIndex];
    }
} // namespace Wasm

#endif // ENABLE_WASM
