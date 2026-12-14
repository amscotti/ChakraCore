//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// Focused regression audit for Intl.DateTimeFormat and Intl.NumberFormat formatRange / formatRangeToParts.

WScript.LoadScriptFile("..\\UnitTestFramework\\UnitTestFramework.js");

function joinPartValues(parts) {
    return parts.map(p => p.value).join("");
}

const tests = [
    {
        name: "Intl.DateTimeFormat.prototype.formatRange/ToParts brand, coercion, and error handling",
        body: function () {
            const dtf = new Intl.DateTimeFormat("en-US", {
                year: "numeric",
                month: "short",
                day: "numeric",
                timeZone: "UTC"
            });

            assert.throws(() => dtf.formatRange.call({}, 0, 1000), TypeError);
            assert.throws(() => dtf.formatRangeToParts.call({}, 0, 1000), TypeError);

            // RequireInternalSlot: legacy FallbackSymbol wrapper is rejected by formatRange/formatRangeToParts.
            const legacyWrapped = Intl.DateTimeFormat.call(Object.create(Intl.DateTimeFormat.prototype));
            assert.isTrue(legacyWrapped.format(0).length > 0);
            assert.throws(() => dtf.formatRange.call(legacyWrapped, 0, 1000), TypeError);
            assert.throws(() => dtf.formatRangeToParts.call(legacyWrapped, 0, 1000), TypeError);

            // Missing or undefined start/end throws TypeError before ToNumber coercion.
            let coerced = false;
            const spy = { valueOf() { coerced = true; return 0; } };
            assert.throws(() => dtf.formatRange(undefined, spy), TypeError);
            assert.isFalse(coerced, "undefined start should throw before coercing end");
            assert.throws(() => dtf.formatRange(spy, undefined), TypeError);
            assert.isFalse(coerced, "undefined end should throw before coercing start");
            assert.throws(() => dtf.formatRangeToParts(undefined, spy), TypeError);
            assert.throws(() => dtf.formatRangeToParts(spy, undefined), TypeError);
            assert.isFalse(coerced);

            // Both arguments are coerced before throwing RangeError on NaN / out-of-TimeClip.
            const order = [];
            const nanObj = { valueOf() { order.push("x"); return NaN; } };
            const okObj = { valueOf() { order.push("y"); return 86400000; } };
            assert.throws(() => dtf.formatRange(nanObj, okObj), RangeError);
            assert.areEqual(["x", "y"], order, "formatRange coerces both arguments before RangeError");

            order.length = 0;
            assert.throws(() => dtf.formatRangeToParts(nanObj, okObj), RangeError);
            assert.areEqual(["x", "y"], order, "formatRangeToParts coerces both arguments before RangeError");

            assert.throws(() => dtf.formatRange(8.64e15 + 1, 0), RangeError);
            assert.throws(() => dtf.formatRange(0, -8.64e15 - 1), RangeError);
        }
    },
    {
        name: "Intl.DateTimeFormat.prototype.formatRange/ToParts collapsing, fractionalSecondDigits, styles, and DST",
        body: function () {
            const dtf = new Intl.DateTimeFormat("en-US", {
                year: "numeric",
                month: "short",
                day: "numeric",
                timeZone: "UTC"
            });

            // -0 and +0 collapse identically to format / formatToParts with source: "shared".
            assert.areEqual(dtf.format(0), dtf.formatRange(-0, 0));
            const zeroParts = dtf.formatRangeToParts(-0, 0);
            assert.areEqual(dtf.format(0), joinPartValues(zeroParts));
            assert.isTrue(zeroParts.every(p => p.source === "shared"), "-0..0 parts are all shared");

            // Same formatted day collapses to single date.
            const dayA = Date.UTC(2025, 4, 15, 1, 0, 0);
            const dayB = Date.UTC(2025, 4, 15, 22, 0, 0);
            assert.areEqual(dtf.format(dayA), dtf.formatRange(dayA, dayB));
            assert.isTrue(dtf.formatRangeToParts(dayA, dayB).every(p => p.source === "shared"));

            // Reversed range does not throw and preserves startRange/shared/endRange.
            const revParts = dtf.formatRangeToParts(Date.UTC(2025, 5, 10), Date.UTC(2025, 5, 1));
            assert.isTrue(revParts.some(p => p.source === "startRange"));
            assert.isTrue(revParts.some(p => p.source === "endRange"));
            assert.areEqual(dtf.formatRange(Date.UTC(2025, 5, 10), Date.UTC(2025, 5, 1)), joinPartValues(revParts));

            // fractionalSecondDigits practically-equal collapse vs distinct fractional ticks.
            const dtfFsd1 = new Intl.DateTimeFormat("en-US", {
                hour: "numeric",
                minute: "numeric",
                second: "numeric",
                fractionalSecondDigits: 1,
                timeZone: "UTC"
            });
            assert.areEqual(dtfFsd1.format(1000), dtfFsd1.formatRange(1000, 1050));
            assert.isTrue(dtfFsd1.formatRangeToParts(1000, 1050).every(p => p.source === "shared"));

            const fsdDiffParts = dtfFsd1.formatRangeToParts(1000, 1200);
            assert.areEqual(dtfFsd1.formatRange(1000, 1200), joinPartValues(fsdDiffParts));
            assert.isTrue(fsdDiffParts.some(p => p.type === "fractionalSecond" && p.source === "startRange"));
            assert.isTrue(fsdDiffParts.some(p => p.type === "fractionalSecond" && p.source === "endRange"));

            // dateStyle + timeStyle collapsing and range formatting.
            const dtfStyle = new Intl.DateTimeFormat("en-US", {
                dateStyle: "medium",
                timeStyle: "short",
                timeZone: "UTC"
            });
            const s1 = Date.UTC(2025, 0, 1, 10, 0, 0);
            const s1b = Date.UTC(2025, 0, 1, 10, 0, 30);
            const s2 = Date.UTC(2025, 0, 2, 11, 0, 0);
            assert.areEqual(dtfStyle.format(s1), dtfStyle.formatRange(s1, s1b));
            assert.isTrue(dtfStyle.formatRangeToParts(s1, s1b).every(p => p.source === "shared"));
            const styleRangeParts = dtfStyle.formatRangeToParts(s1, s2);
            assert.areEqual(dtfStyle.formatRange(s1, s2), joinPartValues(styleRangeParts));
            assert.isTrue(styleRangeParts.some(p => p.source === "startRange"));
            assert.isTrue(styleRangeParts.some(p => p.source === "endRange"));

            // hourCycle h24 and DST timeZoneName.
            const h24 = new Intl.DateTimeFormat("en-US", {
                hour: "2-digit",
                minute: "2-digit",
                hourCycle: "h24",
                timeZone: "UTC"
            });
            assert.isTrue(h24.formatRange(Date.UTC(2025, 0, 1, 0, 5), Date.UTC(2025, 0, 1, 13, 5)).indexOf("24:05") >= 0);

            const dst = new Intl.DateTimeFormat("en-US", {
                month: "short",
                day: "numeric",
                timeZoneName: "short",
                timeZone: "America/New_York"
            });
            const dstParts = dst.formatRangeToParts(Date.UTC(2025, 2, 1), Date.UTC(2025, 2, 15));
            const tzParts = dstParts.filter(p => p.type === "timeZoneName");
            assert.areEqual(2, tzParts.length);
            assert.areEqual("EST", tzParts[0].value);
            assert.areEqual("EDT", tzParts[1].value);
        }
    },
    {
        name: "Intl.DateTimeFormat Temporal formatRange/ToParts when Temporal is enabled",
        body: function () {
            if (typeof Temporal === "undefined") {
                return;
            }
            const dtf = new Intl.DateTimeFormat("en-US");
            const d1 = Temporal.PlainDate.from("2025-01-01");
            const d2 = Temporal.PlainDate.from("2025-01-05");
            const parts = dtf.formatRangeToParts(d1, d2);
            assert.areEqual(dtf.formatRange(d1, d2), joinPartValues(parts));
            assert.isTrue(parts.some(p => p.source === "startRange"));
            assert.isTrue(parts.some(p => p.source === "endRange"));
            assert.isTrue(dtf.formatRangeToParts(d1, d1).every(p => p.source === "shared"));

            assert.throws(() => dtf.formatRange(d1, Date.UTC(2025, 0, 5)), TypeError);
            assert.throws(() => dtf.formatRange(d1, Temporal.PlainTime.from("12:00:00")), TypeError);
            assert.throws(() => dtf.formatRange(
                Temporal.ZonedDateTime.from("2025-01-01[UTC]"),
                Temporal.ZonedDateTime.from("2025-01-02[UTC]")
            ), TypeError);
        }
    },
    {
        name: "Intl.NumberFormat.prototype.formatRange/ToParts brand, coercion, BigInt, signs, and styles",
        body: function () {
            const nf = new Intl.NumberFormat("en-US");

            assert.throws(() => nf.formatRange.call({}, 1, 2), TypeError);
            assert.throws(() => nf.formatRangeToParts.call({}, 1, 2), TypeError);

            const legacyWrapped = Intl.NumberFormat.call(Object.create(Intl.NumberFormat.prototype));
            assert.areEqual("123", legacyWrapped.format(123));
            assert.throws(() => nf.formatRange.call(legacyWrapped, 1, 2), TypeError);
            assert.throws(() => nf.formatRangeToParts.call(legacyWrapped, 1, 2), TypeError);

            assert.throws(() => nf.formatRange(undefined, 1), TypeError);
            assert.throws(() => nf.formatRange(1, undefined), TypeError);
            assert.throws(() => nf.formatRangeToParts(undefined, 1), TypeError);
            assert.throws(() => nf.formatRangeToParts(1, undefined), TypeError);

            // Both arguments are coerced before RangeError on NaN.
            const order = [];
            const nanObj = { valueOf() { order.push("x"); return NaN; } };
            const okObj = { valueOf() { order.push("y"); return 5; } };
            assert.throws(() => nf.formatRange(nanObj, okObj), RangeError);
            assert.areEqual(["x", "y"], order);
            order.length = 0;
            assert.throws(() => nf.formatRangeToParts(nanObj, okObj), RangeError);
            assert.areEqual(["x", "y"], order);
            assert.throws(() => nf.formatRange("not-a-number", 1), RangeError);
            assert.throws(() => nf.formatRange(Symbol("s"), 1), TypeError);

            // -0 / +0 distinction vs collapse.
            assert.areEqual("-0 \u2013 0", nf.formatRange(-0, 0));
            assert.areEqual("0\u2013-0", nf.formatRange(0, -0));
            assert.areEqual("~-0", nf.formatRange(-0, -0));
            assert.areEqual("~-0", nf.formatRange("-0", "-0"));

            const negZeroParts = nf.formatRangeToParts(-0, -0);
            assert.isTrue(negZeroParts.some(p => p.type === "approximatelySign" && p.source === "shared"));
            assert.isTrue(negZeroParts.some(p => p.type === "minusSign" && p.source === "shared"));

            const signAlways = new Intl.NumberFormat("en-US", { signDisplay: "always" });
            const signParts = signAlways.formatRangeToParts(-0, 0);
            assert.isTrue(signParts.some(p => p.type === "minusSign" && p.source === "startRange"));
            assert.isTrue(signParts.some(p => p.type === "plusSign" && p.source === "endRange"));

            // Exact BigInt and mathematical decimal string precision.
            assert.areEqual(
                "123,456,789,012,345,678,901\u2013123,456,789,012,345,678,902",
                nf.formatRange(123456789012345678901n, 123456789012345678902n)
            );
            assert.areEqual("16\u201320", nf.formatRange("0x10", "0b10100"));
            const bigParts = nf.formatRangeToParts(123456789012345678901n, 123456789012345678902n);
            assert.areEqual(
                nf.formatRange(123456789012345678901n, 123456789012345678902n),
                joinPartValues(bigParts)
            );
            assert.isTrue(bigParts.some(p => p.source === "startRange" && p.value === "901"));
            assert.isTrue(bigParts.some(p => p.source === "endRange" && p.value === "902"));

            // Infinity, accounting currency, percentSign, unit, and compact styles.
            const infParts = nf.formatRangeToParts(Infinity, -Infinity);
            assert.isTrue(infParts.some(p => p.type === "infinity" && p.source === "startRange"));
            assert.isTrue(infParts.some(p => p.type === "minusSign" && p.source === "endRange"));
            assert.isTrue(infParts.some(p => p.type === "infinity" && p.source === "endRange"));

            const acct = new Intl.NumberFormat("en-US", {
                style: "currency",
                currency: "USD",
                currencySign: "accounting"
            });
            const acctParts = acct.formatRangeToParts(-1, 1);
            assert.areEqual(acct.formatRange(-1, 1), joinPartValues(acctParts));
            assert.isTrue(acctParts.some(p => p.type === "currency" && p.source === "startRange"));
            assert.isTrue(acctParts.some(p => p.type === "currency" && p.source === "endRange"));

            const pct = new Intl.NumberFormat("en-US", { style: "percent" });
            const pctParts = pct.formatRangeToParts(0.1, 0.5);
            assert.isTrue(pctParts.some(p => p.type === "percentSign"));

            const unit = new Intl.NumberFormat("en-US", { style: "unit", unit: "meter" });
            const unitParts = unit.formatRangeToParts(1, 5);
            assert.isTrue(unitParts.some(p => p.type === "unit" && p.source === "shared"));

            const compact = new Intl.NumberFormat("en-US", { notation: "compact" });
            const compactParts = compact.formatRangeToParts(1000, 5000);
            assert.areEqual(compact.formatRange(1000, 5000), joinPartValues(compactParts));
            assert.isTrue(compactParts.some(p => p.type === "compact"));
        }
    }
];

testRunner.runTests(tests, { verbose: WScript.Arguments[0] != "summary" });
