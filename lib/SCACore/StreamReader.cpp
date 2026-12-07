//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

#include "SCACorePch.h"

namespace Js
{
    void StreamReader::Read(void* pv, size_t cb)
    {
        if (cb == 0)
        {
            return;
        }
        if (cb > GetBytesInBuffer())
        {
            this->ThrowSCADataCorrupt();
        }
        // Read from buffer
        js_memcpy_s(pv, cb, m_buffer + m_current, cb);
        m_current += cb;
    }

    Var StreamReader::ReadHostObject()
    {
        Var object = nullptr;
        ScriptContext* scriptContext = GetScriptContext();
        BEGIN_LEAVE_SCRIPT(scriptContext)
        {
            object = m_stream->ReadHostObject();
        }
        END_LEAVE_SCRIPT(scriptContext);
        if (object == nullptr)
        {
            if (scriptContext->HasRecordedException())
            {
                scriptContext->RethrowRecordedException(nullptr);
            }
            this->ThrowSCADataCorrupt();
        }
        return object;
    }

    Var StreamReader::GetSharedArrayBufferFromId(uint32 id)
    {
        Var sab = nullptr;
        ScriptContext* scriptContext = GetScriptContext();
        BEGIN_LEAVE_SCRIPT(scriptContext)
        {
            sab = m_stream->GetSharedArrayBufferFromId(id);
        }
        END_LEAVE_SCRIPT(scriptContext);
        if (sab == nullptr)
        {
            if (scriptContext->HasRecordedException())
            {
                scriptContext->RethrowRecordedException(nullptr);
            }
            this->ThrowSCADataCorrupt();
        }
        return sab;
    }

    //
    // Overload to count for buffer position.
    //
    scaposition_t StreamReader::GetPosition() const
    {
        return static_cast<scaposition_t>(m_current);
    }
}
