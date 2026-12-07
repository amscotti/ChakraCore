//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

#include "SCACorePch.h"

namespace Js
{
    void StreamWriter::Write(const void* pv, size_t cb)
    {
        if (cb == 0)
        {
            return;
        }
        ScriptContext* scriptContext = GetScriptContext();
        if (cb > UINT32_MAX || m_current > UINT32_MAX - cb)
        {
            throw Js::OutOfMemoryException();
        }
        size_t newSize = m_current + cb;
        if (newSize > m_capacity)
        {
            size_t doubled = (m_capacity <= (UINT32_MAX / 2)) ? (m_capacity * 2) : UINT32_MAX;
            size_t targetSize = newSize > doubled ? newSize : doubled;
            size_t newCapacity = (targetSize <= UINT32_MAX - 100) ? (targetSize + 100) : newSize;
            byte* newBuffer = nullptr;
            size_t actualCapacity = 0;
            BEGIN_LEAVE_SCRIPT(scriptContext)
            {
                newBuffer = m_stream->ExtendBuffer(m_buffer, newCapacity, &actualCapacity);
            }
            END_LEAVE_SCRIPT(scriptContext);
            if (newBuffer == nullptr || actualCapacity < newSize)
            {
                throw Js::OutOfMemoryException();
            }
            m_buffer = newBuffer;
            m_capacity = actualCapacity;
        }

        Assert(m_buffer != nullptr);
        js_memcpy_s(m_buffer + m_current, cb, pv, cb);
        m_current += cb;
    }

    void StreamWriter::WriteHostObject(void* data)
    {
        ScriptContext* scriptContext = GetScriptContext();
        bool written = false;
        BEGIN_LEAVE_SCRIPT(scriptContext)
        {
            written = m_stream->WriteHostObject(data);
        }
        END_LEAVE_SCRIPT(scriptContext);
        if (!written)
        {
            if (scriptContext->HasRecordedException())
            {
                scriptContext->RethrowRecordedException(nullptr);
            }
            this->ThrowSCAUnsupported();
        }
    }

    //
    // Overload to count for buffer position.
    //
    scaposition_t StreamWriter::GetPosition() const
    {
        // If this overflows, we will throw during Flush/RealWrite. So skip checking here.
        return static_cast<scaposition_t>(m_current);
    }
}
