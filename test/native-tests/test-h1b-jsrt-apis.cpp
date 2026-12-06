//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Standalone native runner for Wave H1-B3 core public JsRT API tests.

#include "jsrt_h1b_apis_tests.h"

int main()
{
    if (JsrtH1bApisTests::RunAll() != 0)
    {
        return 1;
    }
    printf("PASS\n");
    return 0;
}
