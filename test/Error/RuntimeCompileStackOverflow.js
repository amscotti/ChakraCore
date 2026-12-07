//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

try {
eval('var test = ' + Array(150000).join('"0123456789"+') + '""');
WScript.Echo("Should had a StackOverflow exception");
} catch (ex) { WScript.Echo(ex.message); }
