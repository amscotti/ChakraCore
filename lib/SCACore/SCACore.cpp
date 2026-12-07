//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

#include "SCACorePch.h"

namespace Js
{
    namespace SCACore
    {
        HRESULT ValidateTransferableVars(Var *vars, size_t count)
        {
            if (count > 0 && vars == nullptr)
            {
                return E_INVALIDARG;
            }
            for (size_t i = 0; i < count; i++)
            {
                if (vars[i] == nullptr)
                {
                    return E_SCA_TRANSFERABLE_UNSUPPORTED;
                }
                Js::TypeId typeId = Js::JavascriptOperators::GetTypeId(vars[i]);
                if (typeId != TypeIds_ArrayBuffer)
                {
                    return E_SCA_TRANSFERABLE_UNSUPPORTED;
                }

                ArrayBuffer* ab = VarTo<ArrayBuffer>(vars[i]);
                if (ab->IsImmutable() || ab->IsWebAssemblyArrayBuffer())
                {
                    return E_SCA_TRANSFERABLE_UNSUPPORTED;
                }

                if (Js::JavascriptOperators::IsObjectDetached(vars[i]))
                {
                    return E_SCA_TRANSFERABLE_NEUTERED;
                }

                for (size_t j = 0; j < i; j++)
                {
                    if (vars[j] == vars[i])
                    {
                        return E_SCA_TRANSFERABLE_UNSUPPORTED;
                    }
                }
            }
            return S_OK;
        }

        Serializer::~Serializer()
        {
            if (m_transferableVars != nullptr)
            {
                HeapDeleteArray(m_cTransferableVars, m_transferableVars);
                m_transferableVars = nullptr;
                m_cTransferableVars = 0;
            }
            if (m_sharedContentsList != nullptr)
            {
                for (int i = 0; i < m_sharedContentsList->Count(); i++)
                {
                    SharedContents* sc = m_sharedContentsList->Item(i);
                    if (sc != nullptr)
                    {
                        sc->ReleaseAndDeleteIfZero();
                    }
                }
                HeapDelete(m_sharedContentsList);
                m_sharedContentsList = nullptr;
            }
        }

        HRESULT Serializer::SetTransferableVars(Var *vars, size_t count)
        {
            if (m_transferableVars != nullptr)
            {
                return E_FAIL;
            }
            else if (count > 0)
            {
                HRESULT hr = ValidateTransferableVars(vars, count);
                if (hr != S_OK)
                {
                    return hr;
                }
                m_transferableVars = HeapNewArray(Var, count);
                for (size_t i = 0; i < count; i++)
                {
                    m_transferableVars[i] = vars[i];
                }
                m_cTransferableVars = count;
            }
            return S_OK;
        }

        bool Serializer::WriteValue(Var rootObject)
        {
            ScriptContext *scriptContext = m_streamWriter.GetScriptContext();
            if (m_sharedContentsList == nullptr)
            {
                typedef JsUtil::List<SharedContents*, HeapAllocator> SharedContentsList;
                m_sharedContentsList = HeapNew(SharedContentsList, &HeapAllocator::Instance);
            }
            BEGIN_JS_RUNTIME_CALL(scriptContext)
            {
                Js::SCASerializationEngine::Serialize(rootObject, &m_streamWriter, m_transferableVars, m_cTransferableVars, m_sharedContentsList);
            }
            END_JS_RUNTIME_CALL(scriptContext)
            return true;
        }

        bool Serializer::DetachArrayBuffer()
        {
            for (size_t i = 0; i < m_cTransferableVars; i++)
            {
                if (m_transferableVars[i] == nullptr || !VarIs<ArrayBuffer>(m_transferableVars[i]))
                {
                    return false;
                }
                ArrayBuffer* ab = VarTo<ArrayBuffer>(m_transferableVars[i]);
                if (ab->IsImmutable() || ab->IsWebAssemblyArrayBuffer())
                {
                    return false;
                }
                if (!ab->IsDetached())
                {
                    ab->DetachAndRelease();
                }
            }
            return true;
        }

        void Serializer::WriteRawBytes(const void* source, size_t length)
        {
            ScriptContext *scriptContext = m_streamWriter.GetScriptContext();
            BEGIN_JS_RUNTIME_CALL(scriptContext)
            {
                m_streamWriter.Write(source, length);
            }
            END_JS_RUNTIME_CALL(scriptContext)
        }

        bool Serializer::Release(byte** data, size_t *dataLength)
        {
            *data = m_streamWriter.GetBuffer();
            *dataLength = m_streamWriter.GetLength();
            return true;
        }

        Deserializer::~Deserializer()
        {
            if (m_transferableVars != nullptr)
            {
                HeapDeleteArray(m_cTransferableVars, m_transferableVars);
                m_transferableVars = nullptr;
                m_cTransferableVars = 0;
            }
        }

        bool Deserializer::ReadRawBytes(size_t length, void **data)
        {
            return m_streamReader.TryReadRawBytes(data, length);
        }

        bool Deserializer::ReadBytes(size_t length, void **data)
        {
            return m_streamReader.TryReadBytes(*data, length);
        }

        Var Deserializer::ReadValue()
        {
            Var returnedValue = nullptr;
            ScriptContext *scriptContext = m_streamReader.GetScriptContext();
            BEGIN_JS_RUNTIME_CALL(scriptContext)
            {
                returnedValue = Js::SCADeserializationEngine::Deserialize(&m_streamReader, m_transferableVars, m_cTransferableVars);
            }
            END_JS_RUNTIME_CALL(scriptContext)
            return returnedValue;
        }

        HRESULT Deserializer::SetTransferableVars(Var *vars, size_t count)
        {
            if (m_transferableVars != nullptr)
            {
                return E_FAIL;
            }
            else if (count > 0)
            {
                HRESULT hr = ValidateTransferableVars(vars, count);
                if (hr != S_OK)
                {
                    return hr;
                }
                m_transferableVars = HeapNewArray(Var, count);
                for (size_t i = 0; i < count; i++)
                {
                    m_transferableVars[i] = vars[i];
                }
                m_cTransferableVars = count;
            }
            return S_OK;
        }

    }

}


