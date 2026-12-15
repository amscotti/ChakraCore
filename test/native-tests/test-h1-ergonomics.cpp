//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Standalone native runner for Wave 5 H1 host ergonomics tests (J-P1-3, J-P1-4, J-P1-5).

#include "jsrt_h1_ergonomics_tests.h"

int main()
{
    if (JsrtH1ErgonomicsTests::RunAll() != 0)
    {
        return 1;
    }
    printf("PASS\n");
    return 0;
}
