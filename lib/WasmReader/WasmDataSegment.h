//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

#pragma once

namespace Wasm
{

class WasmDataSegment
{
public:
    WasmDataSegment(ArenaAllocator* alloc, const WasmConstExpr& initExpr, uint32 _source_size, const byte* _data, uint32 memIdx = 0);
    WasmDataSegment(ArenaAllocator* alloc, uint32 _source_size, const byte* _data);
    const WasmConstExpr& GetOffsetExpr() const { return m_initExpr; }
    uint32 GetSourceSize() const;
    const byte* GetData() const;
    bool IsPassive() const { return m_isPassive; }
    uint32 GetMemIndex() const { return m_memIdx; }

private:
    ArenaAllocator* m_alloc;
    WasmConstExpr m_initExpr;
    uint32 m_sourceSize;
    const byte* m_data;
    uint32 m_memIdx;
    bool m_isPassive;
};

} // namespace Wasm
