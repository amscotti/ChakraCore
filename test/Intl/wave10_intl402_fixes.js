//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// Wave 10 ECMA-402 audit regression tests:
// 1. Intl.supportedValuesOf("currency") matches Intl.DisplayNames("en", {type:"currency", fallback:"none"})
//    across all 17,576 AAA..ZZZ codes (ES2025 AvailableCurrencies()) and works with Intl.NumberFormat.
// 2. Repeated enumeration under CollectGarbage() exercises pinned array construction.
// 3. DateTimeFormat with hanidec numberingSystem preserves 2-digit numerals and CLDR dayPeriod formatting.

WScript.LoadScriptFile("..\\UnitTestFramework\\UnitTestFramework.js");

function collect() {
    if (typeof CollectGarbage === "function") {
        CollectGarbage();
    }
}

const tests = [
    {
        name: "Intl.supportedValuesOf('currency') exact parity with DisplayNames across all AAA..ZZZ",
        body: function () {
            const currencies = Intl.supportedValuesOf("currency");
            const currencySet = new Set(currencies);
            const dn = new Intl.DisplayNames("en", { type: "currency", fallback: "none" });

            assert.areEqual(currencies.length, currencySet.size, "no duplicate currency codes");
            assert.isTrue(currencySet.has("ADP"), "historical currency ADP supported by DisplayNames is enumerated");
            assert.isTrue(currencySet.has("USD"), "USD is enumerated");

            for (let i = 0x41; i <= 0x5A; ++i) {
                for (let j = 0x41; j <= 0x5A; ++j) {
                    for (let k = 0x41; k <= 0x5A; ++k) {
                        const code = String.fromCharCode(i, j, k);
                        const hasDisplayName = typeof dn.of(code) === "string";
                        assert.areEqual(
                            hasDisplayName,
                            currencySet.has(code),
                            code + " parity between DisplayNames and supportedValuesOf"
                        );
                    }
                }
            }

            for (const code of currencies) {
                const nf = new Intl.NumberFormat("en", { style: "currency", currency: code });
                assert.areEqual(code, nf.resolvedOptions().currency, code + " NumberFormat round-trip");
            }
        }
    },
    {
        name: "Intl.supportedValuesOf GC stability for currency and unit arrays",
        body: function () {
            const baselineCur = Intl.supportedValuesOf("currency");
            const baselineUnit = Intl.supportedValuesOf("unit");
            for (let round = 0; round < 5; ++round) {
                collect();
                assert.areEqual(baselineCur, Intl.supportedValuesOf("currency"), "currency round " + round);
                collect();
                assert.areEqual(baselineUnit, Intl.supportedValuesOf("unit"), "unit round " + round);
            }
        }
    },
    {
        name: "DateTimeFormat en-US-u-nu-hanidec 2-digit formatting preserves CLDR output",
        body: function () {
            const time = new Date(2024, 0, 1, 2, 35, 6, 789);
            const dtf = new Intl.DateTimeFormat("en-US-u-nu-hanidec", {
                hour: "2-digit",
                minute: "2-digit",
                second: "2-digit"
            });
            const formatted = dtf.format(time);
            assert.isTrue(
                /^\u3007\u4e8c:\u4e09\u4e94:\u3007\u516d[\s\u202f]AM$/.test(formatted),
                "unexpected hanidec 2-digit format: " + JSON.stringify(formatted)
            );
            const parts = dtf.formatToParts(time);
            assert.areEqual(formatted, parts.map(p => p.value).join(""), "formatToParts matches format");
            const hourPart = parts.find(p => p.type === "hour");
            assert.areEqual("\u3007\u4e8c", hourPart && hourPart.value, "hanidec 2-digit hour part");
        }
    }
];

testRunner.runTests(tests, { verbose: WScript.Arguments[0] != "summary" });
