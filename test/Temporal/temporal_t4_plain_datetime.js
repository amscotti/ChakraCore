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

// 1. Constructor, descriptors, subclassing, and exact ISO date-time limits
assertEqual(Temporal.PlainDateTime.length, 3, "PlainDateTime.length");
assertEqual(Temporal.PlainDateTime.name, "PlainDateTime", "PlainDateTime.name");
assertEqual(Temporal.PlainDateTime.from.length, 1, "PlainDateTime.from.length");
assertEqual(Temporal.PlainDateTime.compare.length, 2, "PlainDateTime.compare.length");
assertEqual(Temporal.PlainDateTime.prototype[Symbol.toStringTag], "Temporal.PlainDateTime", "toStringTag");
assertEqual(Temporal.Now.plainDateTimeISO.length, 0, "Now.plainDateTimeISO.length");

assertThrows(TypeError, function () { Temporal.PlainDateTime(2024, 1, 1); }, "requires new");
assertThrows(TypeError, function () { new Temporal.PlainDateTime(2024, 1, 1, 0, 0, 0, 0, 0, 0, 123); }, "ctor non-string cal");
assertThrows(RangeError, function () { new Temporal.PlainDateTime(2024, 1, 1, 0, 0, 0, 0, 0, 0, "2024-01-01"); }, "ctor ISO string cal");

var minPdt = new Temporal.PlainDateTime(-271821, 4, 19, 0, 0, 0, 0, 0, 1);
assertEqual(minPdt.toString(), "-271821-04-19T00:00:00.000000001", "min valid PDT");
assertThrows(RangeError, function () { new Temporal.PlainDateTime(-271821, 4, 19, 0, 0, 0, 0, 0, 0); }, "min invalid PDT");

var maxPdt = new Temporal.PlainDateTime(275760, 9, 13, 23, 59, 59, 999, 999, 999);
assertEqual(maxPdt.toString(), "+275760-09-13T23:59:59.999999999", "max valid PDT");
assertThrows(RangeError, function () { new Temporal.PlainDateTime(275760, 9, 14, 0, 0, 0, 0, 0, 0); }, "max invalid PDT");
assertThrows(RangeError, function () {
    maxPdt.toString({ smallestUnit: "second", roundingMode: "halfExpand" });
}, "max PDT toString round overflow");

class SubPDT extends Temporal.PlainDateTime {}
var sub = new SubPDT(2024, 6, 15, 13, 45, 30, 123, 456, 789, "gregory");
assertEqual(sub instanceof SubPDT, true, "SubPDT instanceof");
assertEqual(sub instanceof Temporal.PlainDateTime, true, "SubPDT instanceof PDT");
assertEqual(sub.calendarId, "gregory", "SubPDT calendarId");
assertEqual(sub.era, "ce", "SubPDT era");
assertEqual(sub.eraYear, 2024, "SubPDT eraYear");
assertEqual(sub.hour, 13, "SubPDT hour");
assertEqual(sub.minute, 45, "SubPDT minute");
assertEqual(sub.second, 30, "SubPDT second");
assertEqual(sub.millisecond, 123, "SubPDT ms");
assertEqual(sub.microsecond, 456, "SubPDT us");
assertEqual(sub.nanosecond, 789, "SubPDT ns");

// 2. All 16 canonical calendars & 22 getters
var canonicalCals = [
    "iso8601", "buddhist", "chinese", "coptic", "dangi", "ethioaa",
    "ethiopic", "gregory", "hebrew", "indian", "islamic-civil",
    "islamic-tbla", "islamic-umalqura", "japanese", "persian", "roc"
];
for (var i = 0; i < canonicalCals.length; ++i) {
    var c = canonicalCals[i];
    var dt = new Temporal.PlainDateTime(2024, 6, 15, 10, 20, 30, 1, 2, 3, c);
    assertEqual(dt.calendarId, c, "cal " + c);
    assertEqual(dt.daysInWeek, 7, "daysInWeek " + c);
    assertEqual(dt.dayOfWeek, 6, "dayOfWeek " + c);
    assertEqual(dt.hour, 10, "hour " + c);
    assertEqual(dt.nanosecond, 3, "ns " + c);
    if (c === "iso8601") {
        assertEqual(dt.weekOfYear, 24, "iso weekOfYear");
        assertEqual(dt.yearOfWeek, 2024, "iso yearOfWeek");
    } else {
        assertEqual(dt.weekOfYear, undefined, c + " weekOfYear undefined");
        assertEqual(dt.yearOfWeek, undefined, c + " yearOfWeek undefined");
    }
}

// 3. from(), compare(), equals(), with(), withPlainTime(), withCalendar()
assertThrows(RangeError, function () { Temporal.PlainDateTime.from("2024-01-01T12:00:00Z"); }, "from rejects Z");
assertThrows(RangeError, function () { Temporal.PlainDateTime.from("2024-01-01T12:00:00Z[UTC]"); }, "from rejects Z[UTC]");
assertEqual(Temporal.PlainDateTime.from("2024-01-01").toString(), "2024-01-01T00:00:00", "from date-only string");
assertEqual(Temporal.PlainDateTime.from("2024-01-01T12:00:00+02:00[Invalid/Zone]").toString(), "2024-01-01T12:00:00", "from ignores non-Z tz");

var cmpA = new Temporal.PlainDateTime(2024, 1, 1, 12, 0, 0, 0, 0, 0, "iso8601");
var cmpB = new Temporal.PlainDateTime(2024, 1, 1, 12, 0, 0, 0, 0, 0, "gregory");
assertEqual(Temporal.PlainDateTime.compare(cmpA, cmpB), 0, "compare ignores calendar");
assertEqual(cmpA.equals(cmpB), false, "equals checks calendar");
assertEqual(cmpA.equals(cmpB.withCalendar("iso8601")), true, "equals after withCalendar");

assertEqual(cmpA.with({ hour: 15, nanosecond: 9 }).toString(), "2024-01-01T15:00:00.000000009", "with time");
assertEqual(cmpB.with({ era: "ce", eraYear: 2025, minute: 30 }).toString(), "2025-01-01T12:30:00[u-ca=gregory]", "with era+time");
assertThrows(TypeError, function () { cmpA.with({}); }, "with empty throws TypeError");
assertThrows(TypeError, function () { cmpA.with({ calendar: "iso8601", year: 2025 }); }, "with calendar throws");
assertThrows(TypeError, function () { cmpA.with({ timeZone: "UTC", year: 2025 }); }, "with timeZone throws");
assertEqual(cmpA.withPlainTime().toString(), "2024-01-01T00:00:00", "withPlainTime()");
assertEqual(cmpA.withPlainTime("08:15:30").toString(), "2024-01-01T08:15:30", "withPlainTime(str)");
assertThrows(RangeError, function () { new Temporal.PlainDateTime(-271821, 4, 19, 12).withPlainTime(); }, "min PDT withPlainTime() throws");

// 4. add(), subtract(), round(), toString(), valueOf()
assertEqual(Temporal.PlainDateTime.from("2024-01-31T23:00").add({ months: 1, hours: 2 }).toString(), "2024-03-01T01:00:00", "add constrain order");
assertThrows(RangeError, function () {
    Temporal.PlainDateTime.from("2024-01-31T23:00").add({ months: 1, hours: 2 }, { overflow: "reject" });
}, "add reject order");
assertEqual(Temporal.PlainDateTime.from("2024-03-01T01:00").subtract({ days: 1, hours: 2 }).toString(), "2024-02-28T23:00:00", "subtract leap year");
assertEqual(Temporal.PlainDateTime.from("2024-01-01T12:00").round({ smallestUnit: "day", roundingMode: "halfEven" }).toString(), "2024-01-01T00:00:00", "round day halfEven");
assertEqual(Temporal.PlainDateTime.from("2024-01-01T12:00").round({ smallestUnit: "day", roundingMode: "halfExpand" }).toString(), "2024-01-02T00:00:00", "round day halfExpand");
assertThrows(RangeError, function () { cmpA.round({ smallestUnit: "day", roundingIncrement: 2 }); }, "round day inc=2 throws");
assertThrows(RangeError, function () { cmpA.round("month"); }, "round month throws");
assertEqual(cmpA.toString({ smallestUnit: "minute", calendarName: "critical" }), "2024-01-01T12:00[!u-ca=iso8601]", "toString minute critical");
assertThrows(TypeError, function () { cmpA.valueOf(); }, "valueOf throws");

// 5. DifferenceISODateTime (dt2.date adjustment, since anchor, halfEven time rounding)
assertEqual(Temporal.PlainDateTime.from("2024-01-01T10:00").until("2024-01-02T09:00").toString(), "PT23H", "opposite sign until");
assertEqual(Temporal.PlainDateTime.from("2024-01-31T12:00").until("2024-03-01T06:00", { largestUnit: "month" }).toString(), "P29DT18H", "dt2.date adjust forward");
assertEqual(Temporal.PlainDateTime.from("2024-03-31T06:00").until("2024-01-31T12:00", { largestUnit: "month" }).toString(), "-P1M28DT18H", "dt2.date adjust backward");
assertEqual(Temporal.PlainDateTime.from("2024-03-30T12:00").since("2024-01-31T12:00", { largestUnit: "month" }).toString(), "P1M29D", "since anchored at this");
assertEqual(Temporal.PlainDateTime.from("2024-01-01T00:00").until("2024-01-31T23:59:59.999", { largestUnit: "month", smallestUnit: "second", roundingMode: "halfExpand" }).toString(), "P1M", "time round bubbles to month");
assertEqual(Temporal.PlainDateTime.from("2024-01-01T00:00").until("2024-01-02T04:00", { largestUnit: "month", smallestUnit: "hour", roundingIncrement: 8, roundingMode: "halfEven" }).toString(), "P1DT8H", "P1DT4H halfEven inc=8");
assertEqual(Temporal.PlainDateTime.from("2024-01-01T00:00").until("2024-02-01T04:00", { largestUnit: "month", smallestUnit: "hour", roundingIncrement: 8, roundingMode: "halfEven" }).toString(), "P1M", "P1MT4H halfEven inc=8");
assertEqual(Temporal.PlainDateTime.from("2024-01-01T00:00").until("2024-01-03T05:00", { largestUnit: "hour" }).toString(), "PT53H", "largestUnit hour");

// 6. Cross-type bridges (PlainDate, PlainTime, Now.plainDateTimeISO, Duration PDT-relativeTo)
var pd = new Temporal.PlainDate(2024, 6, 15, "hebrew");
assertEqual(pd.toPlainDateTime().toString(), "2024-06-15T00:00:00[u-ca=hebrew]", "PD.toPlainDateTime()");
assertEqual(pd.toPlainDateTime("14:30:15").toString(), "2024-06-15T14:30:15[u-ca=hebrew]", "PD.toPlainDateTime(str)");
assertThrows(RangeError, function () { new Temporal.PlainDate(-271821, 4, 19).toPlainDateTime(); }, "min PD.toPlainDateTime() throws");
assertEqual(new Temporal.PlainDate(-271821, 4, 19).toPlainDateTime(new Temporal.PlainTime(0, 0, 0, 0, 0, 1)).toString(), "-271821-04-19T00:00:00.000000001", "min PD.toPlainDateTime(1ns)");

var dtHeb = new Temporal.PlainDateTime(2024, 6, 15, 14, 30, 15, 1, 2, 3, "hebrew");
assertEqual(Temporal.PlainDate.from(dtHeb).toString(), "2024-06-15[u-ca=hebrew]", "PD.from(PDT)");
assertEqual(Temporal.PlainTime.from(dtHeb).toString(), "14:30:15.001002003", "PT.from(PDT)");
assertEqual(dtHeb.toPlainDate().toString(), "2024-06-15[u-ca=hebrew]", "PDT.toPlainDate()");
assertEqual(dtHeb.toPlainTime().toString(), "14:30:15.001002003", "PDT.toPlainTime()");
assertEqual(Temporal.PlainDate.from("2024-06-15[u-ca=hebrew]").equals(dtHeb), true, "PD.equals(PDT)");
assertEqual(Temporal.PlainTime.from("14:30:15.001002003").equals(dtHeb), true, "PT.equals(PDT)");
assertEqual(Temporal.PlainDate.from("2024-01-01").withCalendar(dtHeb).calendarId, "hebrew", "PD.withCalendar(PDT)");

var nowDt = Temporal.Now.plainDateTimeISO("UTC");
assertEqual(nowDt instanceof Temporal.PlainDateTime, true, "Now.plainDateTimeISO instanceof");
assertEqual(nowDt.calendarId, "iso8601", "Now.plainDateTimeISO cal");

assertEqual(Temporal.Duration.compare("P1M", "P31D", { relativeTo: new Temporal.PlainDateTime(2024, 1, 31, 23, 59) }), -1, "Dur.compare PDT rel");
assertEqual(Temporal.Duration.from({ hours: 2 }).total({ unit: "month", relativeTo: new Temporal.PlainDateTime(2024, 1, 31, 23) }),
    Temporal.Duration.from({ hours: 2 }).total({ unit: "month", relativeTo: new Temporal.PlainDate(2024, 1, 31) }),
    "Dur.total PDT rel matches PD");
assertEqual(Temporal.Duration.from({ days: 40 }).round({ largestUnit: "month", relativeTo: new Temporal.PlainDateTime(2024, 1, 1, 23, 59) }).toString(), "P1M9D", "Dur.round PDT rel");

// 7. Reentrancy (exact alphabetical read orders), cross-domain HiddenObjectState, cross-realm, GC stress
var log = [];
var optsProxy = new Proxy({ overflow: "constrain" }, { get: function (t, k) { log.push("opt:" + String(k)); return t[k]; } });
var bagProxy = new Proxy({ calendar: "gregory", year: 2024, month: 6, day: 15, hour: 10 }, {
    get: function (t, k) { log.push("bag:" + String(k)); return t[k]; }
});
Temporal.PlainDateTime.from(bagProxy, optsProxy);
assertEqual(
    log.join(","),
    "bag:calendar,bag:day,bag:era,bag:eraYear,bag:hour,bag:microsecond,bag:millisecond,bag:minute,bag:month,bag:monthCode,bag:nanosecond,bag:second,bag:year,opt:overflow",
    "PDT.from alphabetical read order"
);

log = [];
cmpB.with(new Proxy({ day: 20, hour: 5 }, { get: function (t, k) { log.push(String(k)); return t[k]; } }), optsProxy);
assertEqual(
    log.join(","),
    "calendar,timeZone,day,era,eraYear,hour,microsecond,millisecond,minute,month,monthCode,nanosecond,second,year,opt:overflow",
    "PDT.with alphabetical read order"
);

log = [];
cmpA.toString(new Proxy({}, { get: function (t, k) { log.push(String(k)); return undefined; } }));
assertEqual(log.join(","), "calendarName,fractionalSecondDigits,roundingMode,smallestUnit", "PDT.toString read order");

assertThrows(TypeError, function () {
    Temporal.PlainDateTime.prototype.toString.call(new Temporal.PlainDate(2024, 1, 1));
}, "PlainDate rejected by PlainDateTime.prototype.toString");
assertThrows(TypeError, function () {
    Temporal.PlainDate.prototype.toString.call(cmpA);
}, "PlainDateTime rejected by PlainDate.prototype.toString");
if (typeof Intl !== "undefined" && typeof Intl.Collator === "function") {
    assertThrows(TypeError, function () {
        Intl.Collator.prototype.resolvedOptions.call(cmpA);
    }, "Cross-domain PDT rejected by Intl.Collator");
    assertThrows(TypeError, function () {
        Temporal.PlainDateTime.prototype.toString.call(new Intl.Collator());
    }, "Cross-domain Intl.Collator rejected by PDT");
}

if (typeof WScript !== "undefined" && typeof WScript.LoadScript === "function") {
    var other = WScript.LoadScript("var crossPdt = new Temporal.PlainDateTime(2024, 5, 6, 7, 8, 9, 10, 11, 12, 'gregory');", "samethread");
    assertEqual(Temporal.PlainDateTime.prototype.toString.call(other.crossPdt), "2024-05-06T07:08:09.010011012[u-ca=gregory]", "cross-realm PDT toString");
    assertEqual(Temporal.PlainDateTime.from(other.crossPdt).equals(other.crossPdt), true, "cross-realm PDT from/equals");
}

for (var k = 0; k < 2000; ++k) {
    var cur = new Temporal.PlainDateTime(2000 + (k % 50), 1 + (k % 12), 1 + (k % 28), k % 24, k % 60, k % 60, k % 1000, k % 1000, k % 1000, canonicalCals[k % canonicalCals.length]);
    var dPart = cur.toPlainDate();
    var tPart = cur.toPlainTime();
    if (dPart.calendarId !== cur.calendarId || tPart.nanosecond !== cur.nanosecond) {
        throw new Error("GC stress mismatch");
    }
}

print("PASS");
