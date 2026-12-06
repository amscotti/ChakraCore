//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft Corporation and contributors. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

#include "WasmReaderPch.h"

#ifdef ENABLE_WASM

namespace Wasm
{

    const WasmConstExpr& WasmGlobal::GetInitExpr() const
    {
        if (GetReferenceType() == GlobalReferenceTypes::ImportedReference || !m_init.IsValid())
        {
            throw WasmCompilationException(_u("Global does not have a constant initializer expression"));
        }
        return m_init;
    }

} // namespace Wasm
#endif // ENABLE_WASM
