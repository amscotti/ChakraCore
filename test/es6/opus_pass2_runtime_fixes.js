//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

WScript.LoadScriptFile("..\\UnitTestFramework\\UnitTestFramework.js");

var tests = [
    {
        name: "2A-1: Map and Set clear + re-insert/delete stress across small and large capacities",
        body: function () {
            var counts = [10, 80, 250];
            for (var c = 0; c < counts.length; ++c) {
                var n = counts[c];
                var m = new Map();
                var s = new Set();

                for (var round = 0; round < 3; ++round) {
                    for (var i = 0; i < n; ++i) {
                        var k = "k" + i;
                        m.set(k, i + round * 1000);
                        s.add(k);
                    }
                    assert.areEqual(n, m.size);
                    assert.areEqual(n, s.size);

                    m.clear();
                    s.clear();
                    assert.areEqual(0, m.size);
                    assert.areEqual(0, s.size);
                    assert.areEqual(0, Array.from(m).length);
                    assert.areEqual(0, Array.from(s).length);

                    // Re-insert subset, update, and delete
                    for (var j = 0; j < n; j += 2) {
                        var key = "k" + j;
                        m.set(key, j * 2);
                        s.add(key);
                    }
                    assert.areEqual(Math.ceil(n / 2), m.size);
                    assert.areEqual(Math.ceil(n / 2), s.size);
                    for (var j2 = 0; j2 < n; j2 += 4) {
                        var delKey = "k" + j2;
                        assert.isTrue(m.delete(delKey));
                        assert.isTrue(s.delete(delKey));
                        assert.isFalse(m.has(delKey));
                        assert.isFalse(s.has(delKey));
                    }
                    m.clear();
                    s.clear();
                }
            }
        }
    },
    {
        name: "2B-1: Small-int string cache survives forced GC cycles",
        body: function () {
            var nums = [];
            for (var i = 0; i < 1024; ++i) {
                nums.push(i);
            }
            for (var round = 0; round < 5; ++round) {
                var joined = nums.join(",");
                assert.isTrue(joined.indexOf("0,1,2,3") === 0);
                assert.isTrue(joined.indexOf(",1022,1023") !== -1);
                for (var j = 0; j < 1024; j += 31) {
                    assert.areEqual("" + j, String(j));
                }
                if (typeof CollectGarbage === "function") {
                    CollectGarbage();
                }
            }
        }
    },
    {
        name: "2B-2: Uint8Array.prototype.setFromBase64 64+/128+/256+ char SIMD decode (including SAB)",
        body: function () {
            if (typeof Uint8Array.prototype.setFromBase64 !== "function") {
                return;
            }

            // Build deterministic binary payloads and encode via toBase64 / verify round-trip
            var sizes = [48, 96, 144, 192, 195];
            for (var si = 0; si < sizes.length; ++si) {
                var len = sizes[si];
                var src = new Uint8Array(len);
                for (var i = 0; i < len; ++i) {
                    src[i] = (i * 37 + 13) & 0xff;
                }
                var b64 = src.toBase64();
                assert.isTrue(b64.length >= 64);

                var dst = new Uint8Array(len + 8);
                dst.fill(0xaa);
                var res = dst.setFromBase64(b64);
                assert.areEqual(b64.length, res.read);
                assert.areEqual(len, res.written);
                for (var j = 0; j < len; ++j) {
                    assert.areEqual(src[j], dst[j], "mismatch at " + j + " for len=" + len);
                }
                for (var k = len; k < dst.length; ++k) {
                    assert.areEqual(0xaa, dst[k], "sentinel corrupted at " + k);
                }

                // Base64url without padding
                var b64url = src.toBase64({ alphabet: "base64url", omitPadding: true });
                var dstUrl = new Uint8Array(len);
                var resUrl = dstUrl.setFromBase64(b64url, { alphabet: "base64url" });
                assert.areEqual(b64url.length, resUrl.read);
                assert.areEqual(len, resUrl.written);
                for (var j2 = 0; j2 < len; ++j2) {
                    assert.areEqual(src[j2], dstUrl[j2]);
                }

                // SharedArrayBuffer-backed Uint8Array
                if (typeof SharedArrayBuffer === "function") {
                    var sab = new SharedArrayBuffer(len + 4);
                    var sabView = new Uint8Array(sab);
                    sabView.fill(0x55);
                    var sabRes = sabView.setFromBase64(b64);
                    assert.areEqual(b64.length, sabRes.read);
                    assert.areEqual(len, sabRes.written);
                    for (var j3 = 0; j3 < len; ++j3) {
                        assert.areEqual(src[j3], sabView[j3]);
                    }
                    for (var k2 = len; k2 < sabView.length; ++k2) {
                        assert.areEqual(0x55, sabView[k2]);
                    }
                }
            }
        }
    }
];

testRunner.runTests(tests, { verbose: WScript.Arguments[0] != "summary" });
