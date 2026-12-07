//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

#pragma once

namespace Js
{
    namespace SCACore
    {
        // Ownership record (doc/memory-management.md section 3):
        // Resource: SCACore::Serializer (HeapNew in JsVarSerializer, deleted in ~ChakraCoreStreamWriter).
        //   - m_transferableVars: HeapNewArray copy of caller's transferable Var list (elements are
        //     borrowed JS refs that must stay rooted by the caller until serialization/detach completes;
        //     the native array itself is freed in ~Serializer).
        //   - m_sharedContentsList: HeapNew list of SharedContents* retained via AddRef() during
        //     WriteValue so SAB backing storage stays live across the serializer's lifetime and is
        //     assigned stable 0-based uint32 IDs in the stream (never raw pointers). Every entry is
        //     released via ReleaseAndDeleteIfZero() in ~Serializer (JsVarSerializerFree).
        class Serializer
        {
        public:
            Serializer(ScriptContext *scriptContext, HostStream *stream)
                : m_streamWriter(scriptContext, stream)
            {
            }

            ~Serializer();

            HRESULT SetTransferableVars(Var *vars, size_t count);

            void WriteRawBytes(const void* source, size_t length);
            bool WriteValue(Var rootObject);
            bool DetachArrayBuffer();

            bool Release(byte** data, size_t *dataLength);

        private:
            StreamWriter m_streamWriter;
            Var* m_transferableVars = nullptr;
            size_t m_cTransferableVars = 0;
            JsUtil::List<SharedContents*, HeapAllocator>* m_sharedContentsList = nullptr;
        };

        class Deserializer
        {
        public:
            Deserializer(void *data, size_t length, ScriptContext *scriptContext, HostReadStream *stream)
                : m_streamReader(scriptContext, (byte*)data, length, stream)
            {
            }

            ~Deserializer();

            HRESULT SetTransferableVars(Var *vars, size_t count);

            bool ReadRawBytes(size_t length, void **data);
            bool ReadBytes(size_t length, void **data);
            Var ReadValue();

        private:
            StreamReader m_streamReader;
            Var* m_transferableVars = nullptr;
            size_t m_cTransferableVars = 0;
        };
    }

}

