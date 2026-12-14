//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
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

function assertThrowsTypeError(fn, label)
{
    var threw = false;
    try
    {
        fn();
    }
    catch (e)
    {
        threw = (e instanceof TypeError);
    }
    assertEq(threw, true, label);
}

var mut = new ArrayBuffer(16);
var mutView = new Int32Array(mut);
mutView[0] = 10;
mutView[1] = 20;
mutView[2] = 30;
mutView[3] = 40;

var src = new ArrayBuffer(16);
var srcU8 = new Uint8Array(src);
for (var i = 0; i < srcU8.length; ++i)
{
    srcU8[i] = i + 1;
}
var iab = src.transferToImmutable();
var iabAlias = iab;
var iabEmpty = (new ArrayBuffer(0)).transferToImmutable();
var iabSlice = mut.sliceToImmutable(4, 12);

var view = new Uint8Array(iab);

function verifyImmutableState(label)
{
    var dv = new DataView(iabSlice);
    assertEq(mut.immutable, false, label + " mut.immutable");
    assertEq(src.detached, true, label + " src.detached");
    assertEq(src.immutable, false, label + " src.immutable");
    assertEq(iab.immutable, true, label + " iab.immutable");
    assertEq(iab === iabAlias, true, label + " iab alias");
    assertEq(iab.byteLength, 16, label + " iab.byteLength");
    assertEq(iabEmpty.immutable, true, label + " iabEmpty.immutable");
    assertEq(iabEmpty.byteLength, 0, label + " iabEmpty.byteLength");
    assertEq(iabSlice.immutable, true, label + " iabSlice.immutable");
    assertEq(iabSlice.byteLength, 8, label + " iabSlice.byteLength");

    for (var j = 0; j < 16; ++j)
    {
        assertEq(view[j], j + 1, label + " view[" + j + "]");
    }
    assertEq(dv.getInt32(0, true), 20, label + " dv[0]");
    assertEq(dv.getInt32(4, true), 30, label + " dv[4]");

    view[0] = 255;
    assertEq(view[0], 1, label + " sloppy write no-op");
    assertThrowsTypeError(function () { "use strict"; view[1] = 255; }, label + " strict write throws");
    assertEq(view[1], 2, label + " strict write unchanged");
    assertThrowsTypeError(function () { dv.setInt32(0, 999, true); }, label + " DataView set throws");
    assertThrowsTypeError(function () { iab.transfer(); }, label + " transfer throws");
    assertEq(iab.immutable, true, label + " iab still immutable");
}

WScript.SetTimeout(step1, 20);

function step1()
{
    verifyImmutableState("step1");
    if (typeof telemetryLog === "function")
    {
        telemetryLog("step1 ok", true);
    }
    WScript.SetTimeout(step2, 20);
}

function step2()
{
    verifyImmutableState("step2");

    var subCopy = iabSlice.sliceToImmutable(0, 4);
    assertEq(subCopy.immutable, true, "step2 subCopy.immutable");
    assertEq(subCopy.byteLength, 4, "step2 subCopy.byteLength");
    assertEq(new Int32Array(subCopy)[0], 20, "step2 subCopy data");

    mutView[0] = 777;
    assertEq(mutView[0], 777, "step2 mut still mutable");

    if (typeof telemetryLog === "function")
    {
        telemetryLog("step2 ok", true);
    }
    else
    {
        print("pass");
    }

    if (typeof emitTTDLog === "function" && typeof ttdLogURI !== "undefined")
    {
        emitTTDLog(ttdLogURI);
    }
}
