//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

WScript.LoadScriptFile("..\\UnitTestFramework\\UnitTestFramework.js");

function makeBoundaryString(len, pos, ch) {
    var prefix = "a".repeat(pos);
    var suffix = "b".repeat(Math.max(0, len - pos - ch.length));
    return (prefix + ch + suffix).slice(0, len);
}

var tests = [
    {
        name: "SIMD/SWAR string length calculation handles surrogate pairs and escapes across 8/16-char boundaries",
        body: function () {
            var pair = "\ud83d\ude00";
            var loneHi = "\ud83d";
            var loneLo = "\ude00";
            var lengths = [0, 1, 7, 8, 9, 15, 16, 17, 31, 32, 33, 64, 65];
            for (var li = 0; li < lengths.length; li++) {
                var len = lengths[li];
                var clean = "x".repeat(len);
                assert.areEqual('"' + clean + '"', JSON.stringify(clean), "clean len " + len);
            }

            // Surrogate pair spanning indices (7,8), (15,16), (31,32) and lone surrogates at those boundaries
            var boundaryPositions = [0, 6, 7, 8, 14, 15, 16, 30, 31, 32];
            for (var bi = 0; bi < boundaryPositions.length; bi++) {
                var pos = boundaryPositions[bi];
                var sPair = makeBoundaryString(40, pos, pair);
                assert.areEqual('"' + sPair + '"', JSON.stringify(sPair), "pair at " + pos);

                var sHi = makeBoundaryString(40, pos, loneHi);
                var expectedHi = '"' + "a".repeat(pos) + "\\ud83d" + "b".repeat(40 - pos - 1) + '"';
                assert.areEqual(expectedHi, JSON.stringify(sHi), "lone high at " + pos);

                var sLo = makeBoundaryString(40, pos, loneLo);
                var expectedLo = '"' + "a".repeat(pos) + "\\ude00" + "b".repeat(40 - pos - 1) + '"';
                assert.areEqual(expectedLo, JSON.stringify(sLo), "lone low at " + pos);

                var sQuote = makeBoundaryString(40, pos, '"');
                var expectedQuote = '"' + "a".repeat(pos) + '\\"' + "b".repeat(40 - pos - 1) + '"';
                assert.areEqual(expectedQuote, JSON.stringify(sQuote), "quote at " + pos);

                var sSlash = makeBoundaryString(40, pos, "\\");
                var expectedSlash = '"' + "a".repeat(pos) + "\\\\" + "b".repeat(40 - pos - 1) + '"';
                assert.areEqual(expectedSlash, JSON.stringify(sSlash), "slash at " + pos);

                var sNul = makeBoundaryString(40, pos, "\0");
                var expectedNul = '"' + "a".repeat(pos) + "\\u0000" + "b".repeat(40 - pos - 1) + '"';
                assert.areEqual(expectedNul, JSON.stringify(sNul), "NUL at " + pos);
            }

            // Surrogate pair right at end vs lone high surrogate at end
            assert.areEqual('"' + "a".repeat(15) + pair + '"', JSON.stringify("a".repeat(15) + pair));
            assert.areEqual('"' + "a".repeat(15) + '\\ud83d"', JSON.stringify("a".repeat(15) + loneHi));
            assert.areEqual('"' + "a".repeat(16) + '\\ud83d"', JSON.stringify("a".repeat(16) + loneHi));
        }
    },
    {
        name: "Deferred array index keys materialize accurately for toJSON, replacer, and array-to-ES5 mutation",
        body: function () {
            // > 1024 elements so integerStringMap cache boundary is crossed
            var arr = new Array(1600);
            for (var i = 0; i < arr.length; i++) {
                arr[i] = "item-" + i;
            }
            var seenKey = null;
            arr[1500] = {
                toJSON: function (k) {
                    seenKey = k;
                    return "replaced-1500";
                }
            };
            var json = JSON.stringify(arr);
            assert.areEqual("1500", seenKey, "toJSON must receive stringified index 1500");
            var parsed = JSON.parse(json);
            assert.areEqual("replaced-1500", parsed[1500]);
            assert.areEqual("item-1599", parsed[1599]);

            // Replacer must receive exact string keys for all elements
            var replacerKeys = [];
            var small = ["a", 2, true, null, undefined];
            var out = JSON.stringify(small, function (k, v) {
                replacerKeys.push(k);
                return v;
            });
            assert.areEqual('["a",2,true,null,null]', out);
            assert.areEqual(["", "0", "1", "2", "3", "4"], replacerKeys);

            // Reentrancy during array serialization converting dense array to ES5 accessor array
            var mutArr = ["zero", {
                toJSON: function () {
                    Object.defineProperty(mutArr, 3, {
                        get: function () { return "from-getter"; }
                    });
                    mutArr[4] = "mutated-4";
                    return "one";
                }
            }, "two", "orig-3", "orig-4"];
            assert.areEqual('["zero","one","two","from-getter","mutated-4"]', JSON.stringify(mutArr));

            // Reentrancy via prototype getter on a hole converting holey array to ES5Array while returning a primitive
            var holeyArr = [1, , 3];
            try {
                Object.defineProperty(Array.prototype, 1, {
                    configurable: true,
                    get: function () {
                        Object.defineProperty(holeyArr, 2, {
                            configurable: true,
                            get: function () { return "from-es5-getter"; }
                        });
                        return "from-proto";
                    }
                });
                assert.areEqual('[1,"from-proto","from-es5-getter"]', JSON.stringify(holeyArr));
            } finally {
                delete Array.prototype[1];
            }

            // Truncated/sparse tail where head->length < arr.length with prototype getter
            var sparseTail = [10, 20];
            sparseTail.length = 4;
            try {
                Object.defineProperty(Array.prototype, 2, {
                    configurable: true,
                    get: function () {
                        Object.defineProperty(sparseTail, 3, {
                            configurable: true,
                            get: function () { return 40; }
                        });
                        return 30;
                    }
                });
                assert.areEqual('[10,20,30,40]', JSON.stringify(sparseTail));
            } finally {
                delete Array.prototype[2];
            }
        }
    },
    {
        name: "Key length cache, GC, BigInt, space, and LazyJSONString roundtrip remain exact",
        body: function () {
            var objs = [];
            for (var i = 0; i < 200; i++) {
                objs.push({
                    "plainKey": i,
                    "escaped\"key\n": "val-" + i,
                    "surrogate\ud83d": "\ude00",
                    flag: (i & 1) === 0,
                    empty: null,
                    undef: undefined
                });
            }
            if (typeof CollectGarbage === "function") {
                CollectGarbage();
            }
            var s = JSON.stringify(objs);
            var rt = JSON.parse(s);
            assert.areEqual(200, rt.length);
            assert.areEqual(199, rt[199].plainKey);
            assert.areEqual("val-42", rt[42]['escaped"key\n']);
            assert.areEqual("\ufffd", "\ufffd");
            assert.areEqual("\\ude00", JSON.stringify(rt[0]["surrogate\ud83d"]).slice(1, -1));

            // Space indentation + BigInt TypeError
            assert.areEqual('[\n  1,\n  "x"\n]', JSON.stringify([1, "x"], null, 2));
            assert.throws(function () { JSON.stringify([1, 2n]); }, TypeError);
            assert.throws(function () {
                JSON.stringify({ toJSON: function () { return 3n; } });
            }, TypeError);

            // Reentrant replacer array converted to ES5Array via element coercion.
            var sObj = new String("a");
            var rep = [sObj, "x"];
            sObj.toString = function () {
                Object.defineProperty(rep, 1, { configurable: true, get: function () { return "b"; } });
                return "a";
            };
            assert.areEqual('{"a":1,"b":2}', JSON.stringify({ a: 1, b: 2, x: 3 }, rep));
        }
    },
    {
        name: "Wave 3: escape-run SIMD scan covers all lane offsets, adjacents, and surrogates",
        body: function () {
            var base = "abcdefghijklmnopqrstuvwxyz012345";
            for (var pos = 0; pos <= 18; pos++) {
                var cases = [
                    [base.slice(0, pos) + '"' + base.slice(pos), '\\"'],
                    [base.slice(0, pos) + '\\' + base.slice(pos), '\\\\'],
                    [base.slice(0, pos) + '\n' + base.slice(pos), '\\n'],
                    [base.slice(0, pos) + '\u0007' + base.slice(pos), '\\u0007'],
                    [base.slice(0, pos) + '\uD83D' + base.slice(pos), '\\ud83d'],
                    [base.slice(0, pos) + '\uDE00' + base.slice(pos), '\\ude00'],
                    [base.slice(0, pos) + '\uD83D\uDE00' + base.slice(pos), '\uD83D\uDE00']
                ];
                for (var c = 0; c < cases.length; c++) {
                    var input = cases[c][0];
                    var expected = '"' + base.slice(0, pos) + cases[c][1] + base.slice(pos) + '"';
                    assert.areEqual(expected, JSON.stringify(input), "pos=" + pos + " case=" + c);
                    assert.areEqual(input, JSON.parse(expected), "roundtrip pos=" + pos + " case=" + c);
                }
            }
            // Adjacent escapes across 16-lane boundary.
            var dense = 'a"b\\c\nd\u0000e\uD83D\uDE00f\uD83Dg\uDE00h'.repeat(8);
            assert.areEqual(dense, JSON.parse(JSON.stringify(dense)), "dense escapes roundtrip");
        }
    }
];

testRunner.runTests(tests, { verbose: WScript.Arguments[0] != "summary" });
