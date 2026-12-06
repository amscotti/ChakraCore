//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Shared-library C++ JsRT regression test runner for Wave H1-B1:
//   - JsGetContinuationPreservedEmbedderData / JsSetContinuationPreservedEmbedderData
//   - Automatic AsyncLocalStorage propagation across await, for await, Promise.then, thenables, GC
//   - JsSetPromiseHook (Init/Before/After/Resolve lifecycle, reentrancy, exception safety, unhook)
//   - JsGetPromiseState / JsGetPromiseResult

#include "jsrt_async_context_tests.h"
#include <stdio.h>

int main()
{
    if (JsrtAsyncContextTests::RunAll() != 0)
    {
        return 1;
    }
    printf("PASS\n");
    return 0;
}
