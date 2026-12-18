//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

function assertEq(actual, expected, label)
{
    if (actual !== expected)
    {
        throw new Error(label + ": expected " + String(expected) + ", got " + String(actual));
    }
}

var savedAccess = null;
var savedAddInit = null;

function dec(value, context)
{
    if (context.kind === "accessor")
    {
        savedAccess = context.access;
    }
    savedAddInit = context.addInitializer;
    return value;
}

class C
{
    @dec accessor x = 7;
    @dec m() { return 9; }
}

var inst = new C();

WScript.SetTimeout(step1, 20);

function step1()
{
    assertEq(inst.x, 7, "step1 x");
    assertEq(savedAccess.get(inst), 7, "step1 access.get");
    assertEq(savedAccess.has(inst), true, "step1 access.has");
    assertEq(savedAccess.get.name, "get", "step1 access.get.name");
    assertEq(savedAccess.get.length, 1, "step1 access.get.length");
    assertEq(savedAccess.has.name, "has", "step1 access.has.name");
    assertEq(savedAccess.has.length, 1, "step1 access.has.length");
    assertEq(savedAddInit.name, "addInitializer", "step1 addInit.name");
    assertEq(savedAddInit.length, 1, "step1 addInit.length");
    assertEq(inst.m(), 9, "step1 m");
    var addInitThrew = false;
    try
    {
        savedAddInit(function () {});
    }
    catch (e)
    {
        addInitThrew = (e instanceof TypeError);
    }
    assertEq(addInitThrew, true, "step1 addInitializer finished");
    telemetryLog("step1 ok", true);
    WScript.SetTimeout(step2, 20);
}

function step2()
{
    assertEq(inst.x, 7, "step2 x");
    assertEq(savedAccess.get(inst), 7, "step2 access.get");
    assertEq(savedAccess.has(inst), true, "step2 access.has");
    assertEq(savedAccess.get.name, "get", "step2 access.get.name");
    assertEq(savedAddInit.name, "addInitializer", "step2 addInit.name");
    telemetryLog("step2 ok", true);
    emitTTDLog(ttdLogURI);
}
