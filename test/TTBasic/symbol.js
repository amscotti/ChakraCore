//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

var x = 'Hello';

var xs = Symbol("Hello");
var ys = xs;

var zs = Symbol("Hello");

// Symbols without a description: Symbol.prototype.description is undefined for them and the
// empty string for Symbol(""). A replay rebuilds every property record from the snapshot, so
// the difference must survive that.
var ns = Symbol();
var nus = Symbol(undefined);
var es = Symbol("");

var obj = {};
obj[x] = 1;
obj[xs] = 2;
obj[zs] = 3;
obj[ns] = 4;

var symObj = Object(zs);

WScript.SetTimeout(testFunction, 50);

/////////////////

function testFunction()
{
    telemetryLog(`typeof zs: ${typeof(zs)}`, true); //symbol
    telemetryLog(`typeof symObj: ${typeof(symObj)}`, true); //object
    
    telemetryLog(`xs == ys: ${xs == ys}`, true); //true
    telemetryLog(`xs == zs: ${xs == zs}`, true); //false

    telemetryLog(`obj[x]: ${obj[x]}`, true); //1
    telemetryLog(`obj.Hello: ${obj.Hello}`, true); //1

    telemetryLog(`obj[xs]: ${obj[xs]}`, true); //2
    telemetryLog(`obj[ys]: ${obj[ys]}`, true); //2

    telemetryLog(`obj[zs]: ${obj[zs]}`, true); //3
    telemetryLog(`obj[symObj]: ${obj[symObj]}`, true); //3

    telemetryLog(`ns.description: ${ns.description}`, true); //undefined
    telemetryLog(`nus.description: ${nus.description}`, true); //undefined
    telemetryLog(`es.description: "${es.description}"`, true); //""
    telemetryLog(`symbol method names: "${({ [ns]() {} })[ns].name}", "${({ [es]() {} })[es].name}"`, true);
    telemetryLog(`ns.description === undefined: ${ns.description === undefined}`, true); //true
    telemetryLog(`nus.description === undefined: ${nus.description === undefined}`, true); //true
    telemetryLog(`es.description === '': ${es.description === ''}`, true); //true
    telemetryLog(`String(ns): ${String(ns)}`, true); //Symbol()
    telemetryLog(`obj[ns]: ${obj[ns]}`, true); //4

    var late = Symbol();
    var lateObject = Object(Symbol());
    telemetryLog(`late.description: ${late.description}`, true); //undefined
    telemetryLog(`lateObject.description: ${lateObject.description}`, true); //undefined

    emitTTDLog(ttdLogURI);
}