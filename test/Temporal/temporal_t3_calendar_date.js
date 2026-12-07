//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

function assertEqual(actual, expected, msg) {
    if (actual !== expected && !(Number.isNaN(actual) && Number.isNaN(expected))) {
        throw new Error((msg || "Assertion failed") + ": expected " + String(expected) + ", got " + String(actual));
    }
}

function assertThrows(ErrCtor, fn, msg) {
    var threw = false;
    try {
        fn();
    } catch (e) {
        threw = true;
        if (!(e instanceof ErrCtor)) {
            throw new Error((msg || "Wrong error") + ": expected " + ErrCtor.name + ", got " + e);
        }
    }
    if (!threw) {
        throw new Error((msg || "Expected throw") + " (" + ErrCtor.name + ")");
    }
}

// 1. Canonical calendar IDs, aliases, and explicit rejections
var canonicalCals = [
    "iso8601", "buddhist", "chinese", "coptic", "dangi", "ethioaa",
    "ethiopic", "gregory", "hebrew", "indian", "islamic-civil",
    "islamic-tbla", "islamic-umalqura", "japanese", "persian", "roc"
];
for (var i = 0; i < canonicalCals.length; ++i) {
    var c = canonicalCals[i];
    var pd = new Temporal.PlainDate(2024, 6, 15, c);
    assertEqual(pd.calendarId, c, "canonical calendarId " + c);
    assertEqual(pd.daysInWeek, 7, "daysInWeek " + c);
    assertEqual(pd.dayOfWeek, 6, "2024-06-15 is Saturday (6) in " + c);
    if (c === "iso8601") {
        assertEqual(pd.weekOfYear, 24, "iso8601 weekOfYear");
        assertEqual(pd.yearOfWeek, 2024, "iso8601 yearOfWeek");
    } else {
        assertEqual(pd.weekOfYear, undefined, c + " weekOfYear undefined");
        assertEqual(pd.yearOfWeek, undefined, c + " yearOfWeek undefined");
    }
}
assertEqual(new Temporal.PlainDate(2024, 7, 2, "ISLAMICC").calendarId, "islamic-civil", "islamicc alias");
assertEqual(new Temporal.PlainDate(2024, 7, 2, "ethiopic-amete-alem").calendarId, "ethioaa", "ethioaa alias");
assertThrows(RangeError, function () { new Temporal.PlainDate(2024, 1, 1, "islamic"); }, "reject islamic");
assertThrows(RangeError, function () { new Temporal.PlainDate(2024, 1, 1, "islamic-rgsa"); }, "reject islamic-rgsa");
assertThrows(RangeError, function () { new Temporal.PlainDate(2024, 1, 1, "2024-01-01"); }, "ctor rejects ISO date string as calendar");
assertThrows(TypeError, function () { new Temporal.PlainDate(2024, 1, 1, 123); }, "ctor rejects non-string calendar");

// 2. Japanese 7 eras & Meiji 6 (1873-01-01) cutoff + lenient era remapping
var jpMeiji5 = Temporal.PlainDate.from({ calendar: "japanese", era: "meiji", eraYear: 5, monthCode: "M12", day: 31 }, { overflow: "reject" });
assertEqual(jpMeiji5.era, "ce", "Meiji 5 resolves to ce");
assertEqual(jpMeiji5.eraYear, 1872, "Meiji 5 eraYear");
var jpMeiji6 = Temporal.PlainDate.from({ calendar: "japanese", era: "ce", eraYear: 1873, monthCode: "M01", day: 1 }, { overflow: "reject" });
assertEqual(jpMeiji6.era, "meiji", "1873-01-01 resolves to meiji");
assertEqual(jpMeiji6.eraYear, 6, "1873-01-01 is Meiji 6");
var jpReiwaBefore = Temporal.PlainDate.from({ calendar: "japanese", era: "reiwa", eraYear: 1, monthCode: "M04", day: 30 }, { overflow: "reject" });
assertEqual(jpReiwaBefore.era, "heisei", "Reiwa 1 before May remaps to heisei");
assertEqual(jpReiwaBefore.eraYear, 31, "Reiwa 1 before May remaps to 31");
var jpBce = Temporal.PlainDate.from({ calendar: "japanese", era: "bc", eraYear: 1, month: 1, day: 1 });
assertEqual(jpBce.era, "bce", "bc canonicalizes to bce");
assertEqual(jpBce.year, 0, "1 BCE == year 0");

// 3. Ethiopic forward-counting aa vs ethioaa single era
var ethAm0 = Temporal.PlainDate.from({ calendar: "ethiopic", era: "am", eraYear: 0, monthCode: "M01", day: 1 }, { overflow: "reject" });
assertEqual(ethAm0.era, "aa", "ethiopic AM 0 -> AA");
assertEqual(ethAm0.eraYear, 5500, "ethiopic AM 0 -> AA 5500");
assertEqual(ethAm0.year, 0, "ethiopic AM 0 arithmetic year");
var ethAa0 = Temporal.PlainDate.from({ calendar: "ethiopic", era: "aa", eraYear: 0, monthCode: "M01", day: 1 }, { overflow: "reject" });
assertEqual(ethAa0.era, "aa", "ethiopic AA 0 stays AA");
assertEqual(ethAa0.eraYear, 0, "ethiopic AA 0 eraYear");
assertEqual(ethAa0.year, -5500, "ethiopic AA 0 arithmetic year");

// 4. Hebrew leap month M05L -> M06 constrain, Persian Nowruz, Extreme dates
var hebNonLeap = Temporal.PlainDate.from({ calendar: "hebrew", year: 5783, monthCode: "M05L", day: 30 });
assertEqual(hebNonLeap.monthCode, "M06", "Hebrew M05L constrains to M06");
assertEqual(hebNonLeap.day, 29, "Hebrew M06 has 29 days");
assertThrows(RangeError, function () {
    Temporal.PlainDate.from({ calendar: "hebrew", year: 5783, monthCode: "M05L", day: 1 }, { overflow: "reject" });
}, "Hebrew M05L rejected in common year");

var persNowruz = Temporal.PlainDate.from({ calendar: "persian", year: 1403, month: 1, day: 1 }).withCalendar("iso8601");
assertEqual(persNowruz.toString(), "2024-03-20", "Persian 1403-01-01 Nowruz");
var minPd = new Temporal.PlainDate(-271821, 4, 19, "persian");
assertEqual(minPd.year, -272442, "Persian min extreme year");
assertEqual(minPd.month, 1, "Persian min extreme month");
assertEqual(minPd.day, 9, "Persian min extreme day");
var maxPd = new Temporal.PlainDate(275760, 9, 13, "persian");
assertEqual(maxPd.year, 275139, "Persian max extreme year");
assertEqual(maxPd.month, 7, "Persian max extreme month");
assertEqual(maxPd.day, 12, "Persian max extreme day");

// Chinese / Dangi extreme +/-250000 roundtrip
var chExtremePos = Temporal.PlainDate.from({ calendar: "chinese", year: 250000, month: 1, day: 1 });
assertEqual(chExtremePos.year, 250000, "Chinese +250000 roundtrip");
var chExtremeNeg = Temporal.PlainDate.from({ calendar: "chinese", year: -250000, month: 1, day: 1 });
assertEqual(chExtremeNeg.year, -250000, "Chinese -250000 roundtrip");

// 5. PlainDate arithmetic, until/since, rounding, toString, subclassing
var pd1 = Temporal.PlainDate.from("2020-02-29");
assertEqual(pd1.add({ years: 1 }).toString(), "2021-02-28", "leap day + 1y constrain");
assertThrows(RangeError, function () { pd1.add({ years: 1 }, { overflow: "reject" }); }, "leap day + 1y reject");
assertEqual(pd1.add({ years: 1, months: 1 }, { overflow: "reject" }).toString(), "2021-03-29", "leap day + 1y1m reject ok");
assertEqual(pd1.until("2021-03-31", { largestUnit: "year" }).toString(), "P1Y1M2D", "2020-02-29 until 2021-03-31");
assertEqual(Temporal.PlainDate.from("2024-01-01").until("2025-12-20", { largestUnit: "year", smallestUnit: "month", roundingMode: "halfExpand" }).toString(), "P2Y", "PlainDate until month bubble");
assertEqual(Temporal.PlainDate.from("2024-01-01").until("2025-02-26", { largestUnit: "year", smallestUnit: "day", roundingIncrement: 10, roundingMode: "halfExpand" }).toString(), "P1Y2M", "PlainDate until day inc bubble");
assertEqual(pd1.toString({ calendarName: "critical" }), "2020-02-29[!u-ca=iso8601]", "toString critical");
assertThrows(TypeError, function () { pd1.valueOf(); }, "PlainDate valueOf throws");

class SubPlainDate extends Temporal.PlainDate {}
var subPd = new SubPlainDate(2024, 2, 29);
assertEqual(subPd instanceof SubPlainDate, true, "SubPlainDate instanceof");
assertEqual(subPd.year, 2024, "SubPlainDate year");

// 6. PlainYearMonth limits, add negative anchor, until, toPlainDate, toString
var ymMin = new Temporal.PlainYearMonth(-271821, 4, "iso8601", 1);
assertEqual(ymMin.toString(), "-271821-04", "PlainYearMonth min -271821-04");
var ymMax = new Temporal.PlainYearMonth(275760, 9, "iso8601", 30);
assertEqual(ymMax.toString(), "+275760-09", "PlainYearMonth max +275760-09");
var ymMar = Temporal.PlainYearMonth.from("2024-03");
assertThrows(RangeError, function () { ymMar.add({ days: 1 }); }, "PYM add lower unit throws");
assertEqual(ymMar.add({ months: -1 }).toString(), "2024-02", "PYM add -1m constrain");
assertEqual(ymMar.add({ months: -1 }, { overflow: "reject" }).toString(), "2024-02", "PYM 2024-03 add -1m reject succeeds");
assertEqual(Temporal.PlainYearMonth.from("2020-01").until("2022-07").toString(), "P2Y6M", "PYM until default");
assertEqual(new Temporal.PlainYearMonth(2024, 1, "gregory", 15).toString({ calendarName: "never" }), "2024-01-15", "PYM non-ISO never keeps day");
assertEqual(Temporal.PlainYearMonth.from("2024-02").toPlainDate({ day: 29 }).toString(), "2024-02-29", "PYM toPlainDate");

// 7. PlainMonthDay referenceISOYear rules across calendars
var pmdCopticLeap = Temporal.PlainMonthDay.from({ calendar: "coptic", monthCode: "M13", day: 6 });
assertEqual(pmdCopticLeap.toString({ calendarName: "always" }), "1971-09-11[u-ca=coptic]", "Coptic M13-06 ref year 1971");
var pmdHebLeap = Temporal.PlainMonthDay.from({ calendar: "hebrew", monthCode: "M05L", day: 30 });
assertEqual(pmdHebLeap.toString({ calendarName: "always" }), "1970-03-08[u-ca=hebrew]", "Hebrew M05L-30 ref year 1970");
assertEqual(Temporal.PlainMonthDay.from("02-29").toPlainDate({ year: 2023 }).toString(), "2023-02-28", "PMD 02-29 toPlainDate 2023 constrains");
assertThrows(TypeError, function () {
    Temporal.PlainMonthDay.from({ calendar: "gregory", month: 5, day: 1 });
}, "non-ISO PMD month without monthCode/year throws TypeError");

// 8. Temporal.Now.plainDateISO
var today = Temporal.Now.plainDateISO("UTC");
assertEqual(today instanceof Temporal.PlainDate, true, "Now.plainDateISO returns PlainDate");
assertEqual(today.calendarId, "iso8601", "Now.plainDateISO calendar is iso8601");

// 8b. Leap-month & boundary regressions (Hebrew M05L wrapping, Chinese leap, minYearMonth)
var h5784_30 = Temporal.PlainDate.from({ year: 5784, monthCode: "M05L", day: 30, calendar: "hebrew" });
var h5785_29 = Temporal.PlainDate.from({ year: 5785, monthCode: "M06", day: 29, calendar: "hebrew" });
assertEqual(h5784_30.until(h5785_29, { largestUnit: "years" }).toString(), "P12M29D", "Hebrew M05L-30 -> M06-29 is 12m29d");
assertEqual(h5785_29.since(h5784_30, { largestUnit: "years" }).toString(), "P1Y29D", "Hebrew M06-29 since M05L-30 is 1y29d");
assertEqual(h5784_30.since(h5785_29, { largestUnit: "years" }).toString(), "-P12M29D", "Hebrew M05L-30 since M06-29 is -12m29d");
var h5784_1 = Temporal.PlainDate.from({ year: 5784, monthCode: "M05L", day: 1, calendar: "hebrew" });
var h5783_1 = Temporal.PlainDate.from({ year: 5783, monthCode: "M06", day: 1, calendar: "hebrew" });
assertEqual(h5784_1.until(h5783_1, { largestUnit: "years" }).toString(), "-P12M", "Hebrew M05L-01 -> 5783-M06-01 backwards is -12m");
var hc = new Temporal.PlainDate(1967, 2, 28, "hebrew");
var hd = new Temporal.PlainDate(1968, 3, 1, "hebrew");
assertEqual(hc.until(hd, { largestUnit: "years" }).toString(), "P12M13D", "Hebrew 1967-02-28 until 1968-03-01");
assertEqual(hd.since(hc, { largestUnit: "years" }).toString(), "P1Y13D", "Hebrew 1968-03-01 since 1967-02-28");
var minYM = new Temporal.PlainYearMonth(-271821, 4);
var maxYM = new Temporal.PlainYearMonth(275760, 9);
assertEqual(minYM.until(minYM).toString(), "PT0S", "minYearMonth.until(minYearMonth) is PT0S");
assertEqual(minYM.since(minYM).toString(), "PT0S", "minYearMonth.since(minYearMonth) is PT0S");
assertThrows(RangeError, function () { minYM.until(maxYM); }, "minYearMonth.until(maxYM) throws RangeError");
assertThrows(RangeError, function () { minYM.add({ days: 1 }); }, "PlainYearMonth.add lower unit throws RangeError");

// 9. Duration PlainDate-relativeTo (compare, round, total)
assertEqual(Temporal.Duration.compare("P1M", "P30D", { relativeTo: "2024-01-01" }), 1, "Jan 1M > 30D");
assertEqual(Temporal.Duration.compare("P1M", "P30D", { relativeTo: "2024-02-01" }), -1, "Feb 2024 1M < 30D");
assertEqual(Temporal.Duration.compare("P1M", "P30D", { relativeTo: "2024-04-01" }), 0, "Apr 1M == 30D");
assertEqual(Temporal.Duration.from({ days: 40 }).round({ largestUnit: "month", relativeTo: "2024-01-01" }).toString(), "P1M9D", "Duration.round P40D Jan");
assertEqual(Temporal.Duration.from("P1Y6M").round({ smallestUnit: "year", roundingMode: "halfExpand", relativeTo: "2024-01-01" }).toString(), "P1Y", "Duration.round P1Y6M halfExpand");
assertEqual(Temporal.Duration.from("P1Y").total({ unit: "days", relativeTo: "2024-01-01" }), 366, "Duration.total leap year");
assertEqual(Temporal.Duration.from("P1Y").total({ unit: "days", relativeTo: "2023-01-01" }), 365, "Duration.total common year");
assertEqual(Temporal.Duration.from({ days: 15, hours: 12 }).total({ unit: "months", relativeTo: "2024-01-01" }), 0.5, "Duration.total 15.5d in Jan = 0.5m");
assertEqual(Temporal.Duration.from("P1Y").total({ unit: "days", relativeTo: "2024-01-01[u-ca=hebrew]" }), 385, "Duration.total Hebrew leap year");

// 10. Reentrancy, cross-domain HiddenObjectState rejection, and GC stress
var readLog = [];
var proxyBag = new Proxy({ calendar: "gregory", era: "ce", eraYear: 2024, month: 6, day: 15 }, {
    get: function (t, p) {
        readLog.push(String(p));
        return t[p];
    }
});
var fromProxy = Temporal.PlainDate.from(proxyBag);
assertEqual(readLog.join(","), "calendar,day,era,eraYear,month,monthCode,year", "PrepareCalendarFields alphabetical order");
assertEqual(fromProxy.toString(), "2024-06-15[u-ca=gregory]", "fromProxy result");

assertThrows(TypeError, function () {
    Temporal.PlainDate.prototype.toString.call(new Temporal.PlainYearMonth(2024, 1));
}, "PlainYearMonth rejected by PlainDate.prototype.toString");
assertThrows(TypeError, function () {
    Temporal.PlainMonthDay.prototype.toString.call(new Temporal.PlainDate(2024, 1, 1));
}, "PlainDate rejected by PlainMonthDay.prototype.toString");
if (typeof Intl !== "undefined" && typeof Intl.Collator === "function") {
    assertThrows(TypeError, function () {
        Intl.Collator.prototype.resolvedOptions.call(new Temporal.PlainDate(2024, 1, 1));
    }, "Cross-domain PlainDate rejected by Intl.Collator");
    assertThrows(TypeError, function () {
        Temporal.PlainDate.prototype.toString.call(new Intl.Collator());
    }, "Cross-domain Intl.Collator rejected by PlainDate");
}

for (var k = 0; k < 2000; ++k) {
    var d = new Temporal.PlainDate(2000 + (k % 50), 1 + (k % 12), 1 + (k % 28), canonicalCals[k % canonicalCals.length]);
    var ym = d.toPlainYearMonth();
    var md = d.toPlainMonthDay();
    if (ym.calendarId !== d.calendarId || md.calendarId !== d.calendarId) {
        throw new Error("GC stress calendar mismatch");
    }
}

print("PASS");
