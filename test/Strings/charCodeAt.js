//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------


function write(v) { WScript.Echo(v + ""); }

function allChars(s, len) {
    write("AllChars : " + s + ". Length : " + len);
    for (var i=0; i<len; ++i) {
        write(s.charCodeAt(i));
    }
}

function firstChar(obj, showOutput) {
    if (showOutput != false)
        write(">> FirstChar : " + obj);
        
    try {
        write(String.prototype.charCodeAt.call(obj, 0));
    } catch (e) {
        write("Got a exception. " + e.message);
        return;
    }
    
    if (showOutput != false)
        write("<< FirstChar.");
}

allChars("Hello", 5);
allChars("Hello" + "World", 10);

var objs = [ /*null,*/ undefined, 0, 1.1, new Number(10), new String("Hello"), 
             true, false, new Boolean(true), new Object() ];
 
firstChar(null, false);

for (var i=0; i<objs.length; ++i) {
    firstChar(objs[i]);
}

(function testIntConstArgOutFallback() {
    function constIndexCharCodeAt(s, cond) {
        var idx = cond ? 1 : 1;
        return s.charCodeAt(idx) | 0;
    }
    function constNegIndexCharCodeAt(s, cond) {
        var idx = cond ? -1 : -1;
        return s.charCodeAt(idx);
    }
    function constOobCharAt(s, cond) {
        var idx = cond ? 99 : 99;
        return s.charAt(idx);
    }
    function ropeSum(s) {
        var sum = 0;
        for (var i = 0; i < s.length; i++) {
            sum = (sum + s.charCodeAt(i)) | 0;
        }
        return sum;
    }
    var customObj = { charCodeAt: function (x) { return x + 40; }, charAt: function (x) { return "x" + x; } };
    var rope = ("ab" + "cd").concat("ef");
    for (var k = 0; k < 200; k++) {
        if (constIndexCharCodeAt("ab", k & 1) !== 98) throw new Error("constIndex string");
        if (constIndexCharCodeAt("", k & 1) !== 0) throw new Error("constIndex OOB pipe");
        if (!Number.isNaN(constNegIndexCharCodeAt("ab", k & 1))) throw new Error("constNegIndex");
        if (constOobCharAt("ab", k & 1) !== "") throw new Error("constOobCharAt");
        if (ropeSum(rope) !== 597) throw new Error("ropeSum");
    }
    if (constIndexCharCodeAt(customObj, 0) !== 41) throw new Error("constIndex fallback obj");
    if (constNegIndexCharCodeAt(customObj, 1) !== 39) throw new Error("constNegIndex fallback obj");
    if (constOobCharAt(customObj, 1) !== "x99") throw new Error("constOobCharAt fallback obj");
    if (ropeSum({ length: 2, charCodeAt: function (i) { return 10 + i; } }) !== 21) throw new Error("non-string loop");
})();
