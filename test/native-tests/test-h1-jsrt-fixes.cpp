//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Standalone native runner for Wave H1-A2 JsRT / ESM / Interrupt / SCA P0 bugfix tests.

#include "jsrt_h1_fixes_tests.h"

int main()
{
    if (JsrtH1FixesTests::RunAll() != 0)
    {
        return 1;
    }
    printf("PASS\n");
    return 0;
}
