//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

#pragma once
namespace Js
{
    //
    // A simple stream reader that hides low level stream details.
    //
    class StreamReader: public ScriptContextHolder
    {
    private:
        HostReadStream *m_stream;
        byte *m_buffer;
        size_t m_current;
        size_t m_length;

        // ULONG RealRead(void* pv, ULONG cb);

    public:
        StreamReader(ScriptContext* scriptContext, byte* buffer, size_t length, HostReadStream *stream)
            : ScriptContextHolder(scriptContext),
            m_stream(stream),
            m_buffer(buffer),
            m_current(0),
            m_length(length)
        {
        }

        //
        // Get number of bytes left for read in the buffer.
        //
        size_t GetBytesInBuffer() const
        {
            return m_length - m_current;
        }

        Var ReadHostObject();
        Var GetSharedArrayBufferFromId(uint32 id);
        void Read(void* pv, size_t cb);

        bool TryReadRawBytes(void** pv, size_t cb)
        {
            if (cb > GetBytesInBuffer())
            {
                return false;
            }
            *pv = (m_buffer + m_current);
            m_current += cb;
            return true;
        }

        bool TryReadBytes(void* pv, size_t cb)
        {
            if (cb > GetBytesInBuffer() || (cb > 0 && pv == nullptr))
            {
                return false;
            }
            if (cb > 0)
            {
                js_memcpy_s(pv, cb, m_buffer + m_current, cb);
                m_current += cb;
            }
            return true;
        }

        template <typename T>
        void Read(T* value)
        {
            if (GetBytesInBuffer() >= sizeof(T))
            {
                memcpy(value, m_buffer + m_current, sizeof(T));
                m_current += sizeof(T);
            }
            else
            {
                this->ThrowSCADataCorrupt();
            }
        }

        scaposition_t GetPosition() const;
    };

}
