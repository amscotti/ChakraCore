//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

function assertEqual(actual, expected, msg) {
    if (!Object.is(actual, expected)) {
        throw new Error((msg || "Assertion failed") + ": expected " + String(expected) + ", got " + String(actual));
    }
}

function assertThrows(ErrorType, fn, msg) {
    let threw = false;
    try {
        fn();
    } catch (e) {
        threw = true;
        if (!(e instanceof ErrorType)) {
            throw new Error((msg || "Wrong error type") + ": expected " + ErrorType.name + ", got " + e);
        }
    }
    if (!threw) {
        throw new Error((msg || "Expected exception") + ": did not throw " + ErrorType.name);
    }
}

function maybeGC() {
    if (typeof CollectGarbage === "function") {
        CollectGarbage();
    }
}

// =========================================================================
// 1. Temporal.Duration constructor, descriptors, bounds, and subclassing
// =========================================================================
assertEqual(Temporal.Duration.length, 0, "Duration.length");
assertEqual(Temporal.Duration.from.length, 1, "Duration.from.length");
assertEqual(Temporal.Duration.compare.length, 2, "Duration.compare.length");
assertEqual(Temporal.Duration.prototype[Symbol.toStringTag], "Temporal.Duration", "Duration toStringTag");
assertEqual(Object.keys(Temporal.Duration.prototype).length, 0, "Duration.prototype non-enumerable");

assertThrows(TypeError, () => Temporal.Duration(), "Duration requires new");
assertThrows(RangeError, () => new Temporal.Duration(1, -1), "Duration mixed sign");
assertThrows(RangeError, () => new Temporal.Duration(1.5), "Duration non-integral");
assertThrows(RangeError, () => new Temporal.Duration(NaN), "Duration NaN");
assertThrows(RangeError, () => new Temporal.Duration(Infinity), "Duration Infinity");
assertThrows(RangeError, () => new Temporal.Duration(4294967296), "Duration years == 2^32");
assertThrows(RangeError, () => new Temporal.Duration(0, 4294967296), "Duration months == 2^32");
assertThrows(RangeError, () => new Temporal.Duration(0, 0, 4294967296), "Duration weeks == 2^32");
assertThrows(RangeError, () => new Temporal.Duration(0, 0, 0, 0, 0, 0, 9007199254740992), "Duration sec == 2^53");

// Invalid Duration validates BEFORE reading newTarget.prototype
{
    const log = [];
    const nt = (function() {}).bind();
    Object.defineProperty(nt, "prototype", {
        get() {
            log.push("prototype");
            return Temporal.Duration.prototype;
        }
    });
    assertThrows(RangeError, () => Reflect.construct(Temporal.Duration, [1, -1], nt), "Duration invalid before nt.proto");
    assertEqual(log.length, 0, "Duration nt.prototype not read on invalid args");
}

const dZero = new Temporal.Duration(-0, -0, -0, -0, -0, -0, -0, -0, -0, -0);
assertEqual(dZero.years, 0, "Duration -0 normalized to +0");
assertEqual(dZero.sign, 0, "Duration zero sign");
assertEqual(dZero.blank, true, "Duration zero blank");
assertEqual(dZero.toString(), "PT0S", "Duration zero toString");

const dMax = new Temporal.Duration(4294967295, 4294967295, 4294967295, 104249991374, 0, 0, 27391, 999, 999, 999);
assertEqual(dMax.years, 4294967295, "dMax years");
assertEqual(dMax.days, 104249991374, "dMax days");
assertEqual(dMax.sign, 1, "dMax sign");
assertEqual(dMax.blank, false, "dMax blank");
assertThrows(RangeError, () => new Temporal.Duration(0, 0, 0, 104249991374, 0, 0, 27392), "dMax + 1s overflow");

class SubDuration extends Temporal.Duration {}
const subDur = new SubDuration(1, 2, 3, 4, 5, 6, 7, 8, 9, 10);
assertEqual(subDur instanceof SubDuration, true, "SubDuration instanceof SubDuration");
assertEqual(subDur instanceof Temporal.Duration, true, "SubDuration instanceof Duration");
assertEqual(subDur.toString(), "P1Y2M3W4DT5H6M7.00800901S", "SubDuration toString");

// =========================================================================
// 2. Temporal.Duration.from, with, negated, abs, add, subtract, compare
// =========================================================================
const dCopy = Temporal.Duration.from(subDur);
assertEqual(dCopy !== subDur, true, "Duration.from returns fresh object");
assertEqual(dCopy.toString(), "P1Y2M3W4DT5H6M7.00800901S", "Duration.from copy");

const dFracH = Temporal.Duration.from("PT1.5H");
assertEqual(dFracH.hours, 1, "PT1.5H hours");
assertEqual(dFracH.minutes, 30, "PT1.5H minutes");
const dFracM = Temporal.Duration.from("-PT0.123456789M");
assertEqual(dFracM.seconds, -7, "-PT0.123456789M sec");
assertEqual(dFracM.milliseconds, -407, "-PT0.123456789M ms");
assertEqual(dFracM.microseconds, -407, "-PT0.123456789M us");
assertEqual(dFracM.nanoseconds, -340, "-PT0.123456789M ns");
assertThrows(RangeError, () => Temporal.Duration.from("PT1.5H1M"), "fractional hours followed by minutes");
assertThrows(RangeError, () => Temporal.Duration.from("P1.5D"), "fractional days rejected");
assertThrows(TypeError, () => Temporal.Duration.from({}), "empty bag rejected");
assertThrows(TypeError, () => Temporal.Duration.from(123), "number rejected");

{
    const log = [];
    const proxy = new Proxy({ hours: 2, seconds: 5 }, {
        get(t, p) {
            log.push(String(p));
            maybeGC();
            return t[p];
        }
    });
    const dProxy = Temporal.Duration.from(proxy);
    assertEqual(dProxy.toString(), "PT2H5S", "Duration.from proxy");
    assertEqual(
        log.join(","),
        "days,hours,microseconds,milliseconds,minutes,months,nanoseconds,seconds,weeks,years",
        "Duration.from alphabetical read order"
    );
}

assertEqual(subDur.with({ minutes: 99 }).toString(), "P1Y2M3W4DT5H99M7.00800901S", "Duration.with");
assertThrows(RangeError, () => subDur.with({ minutes: -1 }), "Duration.with mixed sign");
assertThrows(TypeError, () => subDur.with({}), "Duration.with empty object");
assertThrows(TypeError, () => subDur.with("PT1S"), "Duration.with string");

assertEqual(subDur.negated().toString(), "-P1Y2M3W4DT5H6M7.00800901S", "Duration.negated");
assertEqual(subDur.negated().abs().toString(), "P1Y2M3W4DT5H6M7.00800901S", "Duration.abs");
assertEqual(dZero.negated().seconds, 0, "Duration zero negated +0");
assertEqual(dZero.abs().seconds, 0, "Duration zero abs +0");

assertEqual(Temporal.Duration.from({ days: 1, hours: 12 }).add({ hours: 18 }).toString(), "P2DT6H", "Duration.add 24h days");
assertEqual(Temporal.Duration.from({ hours: 20 }).add({ hours: 10 }).toString(), "PT30H", "Duration.add preserves largestUnit hour");
assertEqual(Temporal.Duration.from({ seconds: 50 }).add({ seconds: 20 }).toString(), "PT70S", "Duration.add preserves largestUnit second");
assertEqual(Temporal.Duration.from({ hours: 1 }).subtract({ minutes: 90 }).toString(), "-PT30M", "Duration.subtract crossing zero");
assertThrows(RangeError, () => Temporal.Duration.from({ years: 1 }).add({ days: 1 }), "Duration.add rejects years");
assertThrows(RangeError, () => Temporal.Duration.from({ months: 1 }).add({ days: 1 }), "Duration.add rejects months");
assertThrows(RangeError, () => Temporal.Duration.from({ weeks: 1 }).add({ days: 1 }), "Duration.add rejects weeks");
assertThrows(RangeError, () => Temporal.Duration.from({ days: 1 }).subtract({ years: 1 }), "Duration.subtract rejects rhs years");

assertEqual(Temporal.Duration.compare({ days: 1 }, { hours: 24 }), 0, "Duration.compare 1d == 24h");
assertEqual(Temporal.Duration.compare({ days: 1 }, { hours: 23 }), 1, "Duration.compare 1d > 23h");
assertEqual(Temporal.Duration.compare({ seconds: -10 }, { seconds: -5 }), -1, "Duration.compare neg");
assertEqual(Temporal.Duration.compare({ years: 1 }, { years: 1 }), 0, "Duration.compare exact equal years");
assertThrows(RangeError, () => Temporal.Duration.compare({ years: 1 }, { years: 2 }), "Duration.compare diff years needs relativeTo");
assertThrows(TypeError, () => Temporal.Duration.compare({ days: 1 }, { days: 1 }, { relativeTo: 123 }), "Duration.compare bad primitive relativeTo");

// =========================================================================
// 3. Temporal.Duration.prototype.{round, total, toString, toJSON, valueOf}
// =========================================================================
const dPosHalf = Temporal.Duration.from({ seconds: 1, milliseconds: 500 });
const dNegHalf = Temporal.Duration.from({ seconds: -1, milliseconds: -500 });
const durModesPos = {
    ceil: "PT2S", floor: "PT1S", expand: "PT2S", trunc: "PT1S",
    halfCeil: "PT2S", halfFloor: "PT1S", halfExpand: "PT2S", halfTrunc: "PT1S", halfEven: "PT2S"
};
const durModesNeg = {
    ceil: "-PT1S", floor: "-PT2S", expand: "-PT2S", trunc: "-PT1S",
    halfCeil: "-PT1S", halfFloor: "-PT2S", halfExpand: "-PT2S", halfTrunc: "-PT1S", halfEven: "-PT2S"
};
for (const mode of Object.keys(durModesPos)) {
    assertEqual(dPosHalf.round({ smallestUnit: "second", roundingMode: mode }).toString(), durModesPos[mode], "Duration.round pos " + mode);
    assertEqual(dNegHalf.round({ smallestUnit: "second", roundingMode: mode }).toString(), durModesNeg[mode], "Duration.round neg " + mode);
}
assertEqual(Temporal.Duration.from({ hours: 36 }).round({ largestUnit: "day" }).toString(), "P1DT12H", "Duration.round largestUnit day");
assertEqual(Temporal.Duration.from({ days: 1, hours: 1 }).round({ largestUnit: "hour" }).toString(), "PT25H", "Duration.round largestUnit hour");
assertEqual(Temporal.Duration.from({ days: 3 }).round({ smallestUnit: "day", roundingIncrement: 2 }).toString(), "P4D", "Duration.round day inc 2");
assertThrows(RangeError, () => dPosHalf.round({}), "Duration.round empty options");
assertThrows(RangeError, () => dPosHalf.round({ smallestUnit: "hour", roundingIncrement: 24 }), "Duration.round 24h inc rejected");
assertThrows(RangeError, () => Temporal.Duration.from({ years: 1 }).round({ smallestUnit: "second" }), "Duration.round years requires relativeTo");
assertThrows(TypeError, () => dPosHalf.round(), "Duration.round undefined");

assertEqual(Temporal.Duration.from({ hours: 36 }).total("day"), 1.5, "Duration.total day");
assertEqual(Temporal.Duration.from({ hours: -36 }).total({ unit: "day" }), -1.5, "Duration.total neg day");
assertEqual(Temporal.Duration.from({ seconds: 1, nanoseconds: 1 }).total("second"), 1.000000001, "Duration.total exact division");
assertEqual(dZero.total("day"), 0, "Duration.total zero is +0");
assertThrows(RangeError, () => Temporal.Duration.from({ years: 1 }).total("year"), "Duration.total years requires relativeTo");
assertThrows(TypeError, () => dPosHalf.total(), "Duration.total undefined");

assertEqual(Temporal.Duration.from({ minutes: 1, seconds: 59, milliseconds: 600 }).toString({ smallestUnit: "second", roundingMode: "halfExpand" }), "PT2M0S", "Duration.toString carry into min");
assertEqual(Temporal.Duration.from({ years: 1, hours: 25 }).toString({ smallestUnit: "second" }), "P1Y1DT1H0S", "Duration.toString P1Y H25 carry into days");
assertEqual(Temporal.Duration.from({ years: 1 }).toString({ fractionalSecondDigits: 2 }), "P1YT0.00S", "Duration.toString fsd 2");
assertEqual(Temporal.Duration.from({ milliseconds: -500 }).toString({ smallestUnit: "second", roundingMode: "trunc" }), "PT0S", "Duration.toString neg rounded to 0 has no minus");
assertEqual(Temporal.Duration.from({ years: -1, milliseconds: -500 }).toString({ smallestUnit: "second", roundingMode: "trunc" }), "-P1YT0S", "Duration.toString neg year keeps minus");
assertThrows(RangeError, () => dPosHalf.toString({ smallestUnit: "minute" }), "Duration.toString rejects minute");
assertEqual(subDur.toJSON(), "P1Y2M3W4DT5H6M7.00800901S", "Duration.toJSON");
assertThrows(TypeError, () => subDur.valueOf(), "Duration.valueOf throws TypeError");

// =========================================================================
// 4. Temporal.Instant.prototype.{until, since} + direct Duration fast path
// =========================================================================
const i0 = new Temporal.Instant(0n);
const i1 = new Temporal.Instant(3661002003004n);
assertEqual(i0.until(i1).toString(), "PT3661.002003004S", "Instant.until default largestUnit second");
assertEqual(i0.until(i1, { largestUnit: "hour" }).toString(), "PT1H1M1.002003004S", "Instant.until largestUnit hour");
assertEqual(i1.since(i0).toString(), "PT3661.002003004S", "Instant.since positive");
assertEqual(i0.since(i1).toString(), "-PT3661.002003004S", "Instant.since negative");
assertEqual(i0.until(new Temporal.Instant(1500000000n), { smallestUnit: "second", roundingMode: "ceil" }).toString(), "PT2S", "Instant.until ceil");
assertEqual(new Temporal.Instant(1500000000n).since(i0, { smallestUnit: "second", roundingMode: "ceil" }).toString(), "PT2S", "Instant.since ceil");
assertEqual(new Temporal.Instant(1500000000n).since(i0, { smallestUnit: "second", roundingMode: "floor" }).toString(), "PT1S", "Instant.since floor");
assertEqual(
    new Temporal.Instant(-8640000000000000000000n).until(new Temporal.Instant(8640000000000000000000n)).toString(),
    "PT17280000000000S",
    "Instant.until full epoch span"
);
assertThrows(RangeError, () => i0.until(i1, { largestUnit: "day" }), "Instant.until rejects day");
assertThrows(RangeError, () => i0.since(i1, { smallestUnit: "day" }), "Instant.since rejects day");
assertThrows(RangeError, () => i0.until(i1, { smallestUnit: "hour", roundingIncrement: 24 }), "Instant.until rejects 24h inc");

// =========================================================================
// 5. Temporal.PlainTime & Temporal.Now.plainTimeISO
// =========================================================================
assertEqual(Temporal.PlainTime.length, 0, "PlainTime.length");
assertEqual(Temporal.PlainTime.from.length, 1, "PlainTime.from.length");
assertEqual(Temporal.PlainTime.compare.length, 2, "PlainTime.compare.length");
assertEqual(Temporal.Now.plainTimeISO.length, 0, "Now.plainTimeISO.length");
assertEqual(Temporal.PlainTime.prototype[Symbol.toStringTag], "Temporal.PlainTime", "PlainTime toStringTag");
assertThrows(TypeError, () => Temporal.PlainTime(), "PlainTime requires new");
assertThrows(TypeError, () => new Temporal.Now.plainTimeISO(), "Now.plainTimeISO not constructible");

const pt0 = new Temporal.PlainTime();
assertEqual(pt0.toString(), "00:00:00", "PlainTime default");
const ptTrunc = new Temporal.PlainTime(1.9, 2.9, 3.9, 4.9, 5.9, 6.9);
assertEqual(ptTrunc.toString(), "01:02:03.004005006", "PlainTime truncation");
assertEqual(new Temporal.PlainTime(-0.9).toString(), "00:00:00", "PlainTime -0.9 -> 0");
assertThrows(RangeError, () => new Temporal.PlainTime(24), "PlainTime hour 24");
assertThrows(RangeError, () => new Temporal.PlainTime(-1), "PlainTime hour -1");
assertThrows(RangeError, () => new Temporal.PlainTime(NaN), "PlainTime NaN");

class SubPlainTime extends Temporal.PlainTime {}
const subPt = new SubPlainTime(12, 34, 56, 789, 123, 456);
assertEqual(subPt instanceof SubPlainTime, true, "SubPlainTime instanceof");
assertEqual(subPt.hour, 12, "SubPlainTime hour");
assertEqual(subPt.minute, 34, "SubPlainTime minute");
assertEqual(subPt.second, 56, "SubPlainTime second");
assertEqual(subPt.millisecond, 789, "SubPlainTime ms");
assertEqual(subPt.microsecond, 123, "SubPlainTime us");
assertEqual(subPt.nanosecond, 456, "SubPlainTime ns");

// PlainTime.from ISO grammar (including ambiguity and Z rejection)
assertEqual(Temporal.PlainTime.from("12:34:56.789").toString(), "12:34:56.789", "PT.from extended");
assertEqual(Temporal.PlainTime.from("T123456").toString(), "12:34:56", "PT.from T compact");
assertEqual(Temporal.PlainTime.from("2020-01-01T12:34:56+02:00[UTC]").toString(), "12:34:56", "PT.from datetime+offset+tz");
assertEqual(Temporal.PlainTime.from("23:59:60").toString(), "23:59:59", "PT.from leap second");
assertEqual(Temporal.PlainTime.from("0230").toString(), "02:30:00", "PT.from 0230 unambiguous");
assertEqual(Temporal.PlainTime.from("202013").toString(), "20:20:13", "PT.from 202013 unambiguous");
assertEqual(Temporal.PlainTime.from("T202001").toString(), "20:20:01", "PT.from T202001 unambiguous");
assertThrows(RangeError, () => Temporal.PlainTime.from("2020-01-01"), "PT.from date-only rejected");
assertThrows(RangeError, () => Temporal.PlainTime.from("2020-01-01T12:34:56Z"), "PT.from datetime Z rejected");
assertThrows(RangeError, () => Temporal.PlainTime.from("12:34:56Z"), "PT.from time Z rejected");
assertThrows(RangeError, () => Temporal.PlainTime.from("202001"), "PT.from 202001 ambiguous YYYYMM");
assertThrows(RangeError, () => Temporal.PlainTime.from("0229"), "PT.from 0229 ambiguous MMDD");
assertThrows(RangeError, () => Temporal.PlainTime.from("2020-01"), "PT.from 2020-01 ambiguous YYYY-MM");
assertThrows(RangeError, () => Temporal.PlainTime.from("01-01"), "PT.from 01-01 ambiguous MM-DD");

// PlainTime.from bag & overflow
assertEqual(Temporal.PlainTime.from({ hour: 25, minute: -5, second: 90 }).toString(), "23:00:59", "PT.from constrain");
assertThrows(RangeError, () => Temporal.PlainTime.from({ hour: 25 }, { overflow: "reject" }), "PT.from reject");
assertThrows(RangeError, () => Temporal.PlainTime.from("12:00:00", { overflow: "bogus" }), "PT.from string validates overflow");
assertThrows(RangeError, () => Temporal.PlainTime.from(subPt, { overflow: "bogus" }), "PT.from PlainTime validates overflow");
assertThrows(TypeError, () => Temporal.PlainTime.from({}), "PT.from empty bag");

// PlainTime.compare, equals, with, add, subtract, until, since, round, toString, toJSON, valueOf
assertEqual(Temporal.PlainTime.compare("09:00", "10:00"), -1, "PT.compare <");
assertEqual(Temporal.PlainTime.compare("10:00", "10:00:00"), 0, "PT.compare ==");
assertEqual(Temporal.PlainTime.compare("11:00", "10:00"), 1, "PT.compare >");
assertEqual(subPt.equals("12:34:56.789123456"), true, "PT.equals true");
assertEqual(subPt.equals("12:34:56"), false, "PT.equals false");

assertEqual(subPt.with({ hour: 5 }).toString(), "05:34:56.789123456", "PT.with");
assertThrows(TypeError, () => subPt.with(subPt), "PT.with rejects Temporal object");
assertThrows(TypeError, () => subPt.with({ hour: 5, calendar: "iso8601" }), "PT.with rejects calendar");
assertThrows(TypeError, () => subPt.with({ hour: 5, timeZone: "UTC" }), "PT.with rejects timeZone");
assertThrows(TypeError, () => subPt.with({}), "PT.with rejects empty bag");

assertEqual(new Temporal.PlainTime(23, 30).add({ hours: 2 }).toString(), "01:30:00", "PT.add midnight wrap");
assertEqual(new Temporal.PlainTime(1, 0).subtract({ hours: 2 }).toString(), "23:00:00", "PT.subtract midnight wrap");
assertEqual(new Temporal.PlainTime(12, 0).add({ years: 5, days: 3, hours: 1 }).toString(), "13:00:00", "PT.add ignores date units");
assertEqual(new Temporal.PlainTime(10, 0).until(new Temporal.PlainTime(12, 30, 45)).toString(), "PT2H30M45S", "PT.until");
assertEqual(new Temporal.PlainTime(12, 30, 45).since(new Temporal.PlainTime(10, 0)).toString(), "PT2H30M45S", "PT.since");
assertThrows(RangeError, () => new Temporal.PlainTime(10, 0).until(new Temporal.PlainTime(12, 0), { largestUnit: "day" }), "PT.until rejects day");

assertEqual(new Temporal.PlainTime(23, 59, 59, 600).round("second").toString(), "00:00:00", "PT.round midnight wrap");
assertThrows(RangeError, () => new Temporal.PlainTime(12, 0).round({ smallestUnit: "hour", roundingIncrement: 24 }), "PT.round 24h inc rejected");
assertThrows(RangeError, () => new Temporal.PlainTime(12, 0).round("day"), "PT.round day rejected");
assertEqual(new Temporal.PlainTime(23, 59, 59, 600).toString({ smallestUnit: "second", roundingMode: "ceil" }), "00:00:00", "PT.toString midnight wrap");
assertEqual(new Temporal.PlainTime(12, 34, 56).toString({ smallestUnit: "minute" }), "12:34", "PT.toString minute");
assertEqual(subPt.toJSON(), "12:34:56.789123456", "PT.toJSON");
assertThrows(TypeError, () => subPt.valueOf(), "PT.valueOf throws TypeError");

const nowPtUtc = Temporal.Now.plainTimeISO("UTC");
assertEqual(nowPtUtc instanceof Temporal.PlainTime, true, "Now.plainTimeISO(UTC)");
const nowPtOff = Temporal.Now.plainTimeISO("+05:30");
assertEqual(nowPtOff instanceof Temporal.PlainTime, true, "Now.plainTimeISO(+05:30)");
const nowPtSys = Temporal.Now.plainTimeISO();
assertEqual(nowPtSys instanceof Temporal.PlainTime, true, "Now.plainTimeISO()");

// =========================================================================
// 6. Tainted Temporal.Duration.prototype direct-slot fast paths (incl. Intl.DurationFormat)
// =========================================================================
{
    const durForTaint = new Temporal.Duration(0, 0, 0, 0, 1, 2, 3, 4, 5, 6);
    const fullDurForTaint = new Temporal.Duration(1, 2, 3, 4, 5, 6, 7, 8, 9, 10);
    const savedDescs = {};
    const fields = ["years", "months", "weeks", "days", "hours", "minutes", "seconds", "milliseconds", "microseconds", "nanoseconds"];

    let expectedDfStr = null;
    let expectedDfPartsLen = 0;
    let expectedDurLocaleStr = fullDurForTaint.toLocaleString("en");
    if (typeof Intl !== "undefined") {
        const df = new Intl.DurationFormat("en");
        expectedDfStr = df.format(fullDurForTaint);
        expectedDfPartsLen = df.formatToParts(fullDurForTaint).length;
    }

    for (const f of fields) {
        savedDescs[f] = Object.getOwnPropertyDescriptor(Temporal.Duration.prototype, f);
        Object.defineProperty(Temporal.Duration.prototype, f, {
            configurable: true,
            get() {
                throw new Error("Tainted Duration.prototype." + f + " must not be called");
            }
        });
    }

    try {
        assertEqual(Temporal.Duration.from(fullDurForTaint).toString(), "P1Y2M3W4DT5H6M7.00800901S", "Duration.from skips tainted getters");
        assertEqual(Temporal.Duration.compare(durForTaint, durForTaint), 0, "Duration.compare skips tainted getters");
        assertEqual(i0.add(durForTaint).epochNanoseconds, 3723004005006n, "Instant.add skips tainted getters");
        assertEqual(i1.subtract(durForTaint).epochNanoseconds, -62002002002n, "Instant.subtract skips tainted getters");
        assertEqual(pt0.add(durForTaint).toString(), "01:02:03.004005006", "PlainTime.add skips tainted getters");
        assertEqual(fullDurForTaint.toLocaleString("en"), expectedDurLocaleStr, "Duration.toLocaleString skips tainted getters");

        if (typeof Intl !== "undefined") {
            const df = new Intl.DurationFormat("en");
            assertEqual(df.format(fullDurForTaint), expectedDfStr, "Intl.DurationFormat.format skips tainted getters");
            assertEqual(df.formatToParts(fullDurForTaint).length, expectedDfPartsLen, "Intl.DurationFormat.formatToParts skips tainted getters");
        }
    } finally {
        for (const f of fields) {
            Object.defineProperty(Temporal.Duration.prototype, f, savedDescs[f]);
        }
    }
}

// =========================================================================
// 7. PlainTime.prototype.toLocaleString + Intl checks
// =========================================================================
if (typeof Intl !== "undefined") {
    const ptLoc = new Temporal.PlainTime(14, 30, 15);
    assertEqual(ptLoc.toLocaleString("en", { timeZone: "UTC" }), ptLoc.toLocaleString("en", { timeZone: "America/Los_Angeles" }), "PT.toLocaleString ignores timeZone");
    assertThrows(TypeError, () => ptLoc.toLocaleString("en", { dateStyle: "short" }), "PT.toLocaleString rejects dateStyle");
    assertThrows(TypeError, () => ptLoc.toLocaleString("en", { dateStyle: "full", timeStyle: "full" }), "PT.toLocaleString rejects dateStyle+timeStyle");
    const eraRes = ptLoc.toLocaleString("en", { era: "narrow" });
    assertEqual(eraRes.includes("2:30") && !eraRes.includes("AD"), true, "PT.toLocaleString ignores era");
}

// =========================================================================
// 8. Cross-domain HiddenObjectState rejection & cross-realm receivers
// =========================================================================
const rawJson = JSON.rawJSON("42");
assertThrows(TypeError, () => Temporal.Duration.prototype.toString.call(rawJson), "rawJSON -> Duration.toString");
assertThrows(TypeError, () => Temporal.PlainTime.prototype.toString.call(rawJson), "rawJSON -> PlainTime.toString");
assertThrows(TypeError, () => Temporal.Duration.prototype.toString.call(i0), "Instant -> Duration.toString");
assertThrows(TypeError, () => Temporal.Duration.prototype.toString.call(pt0), "PlainTime -> Duration.toString");
assertThrows(TypeError, () => Temporal.PlainTime.prototype.toString.call(dZero), "Duration -> PlainTime.toString");
assertThrows(TypeError, () => Temporal.PlainTime.prototype.toString.call(i0), "Instant -> PlainTime.toString");
assertThrows(TypeError, () => Temporal.Instant.prototype.until.call(dZero, i0), "Duration -> Instant.until");
assertThrows(TypeError, () => Temporal.Instant.prototype.since.call(pt0, i0), "PlainTime -> Instant.since");

if (typeof Intl !== "undefined") {
    const df = new Intl.DurationFormat("en");
    const dtf = new Intl.DateTimeFormat("en", { timeZone: "UTC" });
    assertThrows(TypeError, () => Temporal.Duration.prototype.toString.call(df), "Intl.DurationFormat -> Duration.toString");
    assertThrows(TypeError, () => Temporal.PlainTime.prototype.toString.call(dtf), "Intl.DateTimeFormat -> PlainTime.toString");
    assertThrows(TypeError, () => Intl.DurationFormat.prototype.resolvedOptions.call(dZero), "Duration -> Intl.DurationFormat.resolvedOptions");
    assertThrows(TypeError, () => Intl.DateTimeFormat.prototype.resolvedOptions.call(pt0), "PlainTime -> Intl.DateTimeFormat.resolvedOptions");
}

if (typeof WScript !== "undefined" && typeof WScript.LoadScript === "function") {
    const otherRealm = WScript.LoadScript(
        "var rDur = new Temporal.Duration(0, 0, 0, 1, 2, 3); var rPt = new Temporal.PlainTime(11, 22, 33);",
        "samethread"
    );
    assertEqual(Temporal.Duration.prototype.toString.call(otherRealm.rDur), "P1DT2H3M", "cross-realm Duration.toString");
    assertEqual(Temporal.PlainTime.prototype.toString.call(otherRealm.rPt), "11:22:33", "cross-realm PlainTime.toString");
    assertEqual(Temporal.Duration.from(otherRealm.rDur).days, 1, "cross-realm Duration.from");
    assertEqual(Temporal.PlainTime.from(otherRealm.rPt).hour, 11, "cross-realm PlainTime.from");
    if (typeof Intl !== "undefined") {
        assertEqual(typeof new Intl.DurationFormat("en").format(otherRealm.rDur), "string", "cross-realm Intl.DurationFormat.format");
    }
}

// =========================================================================
// 9. Reentrancy + GC stress loop
// =========================================================================
for (let i = 0; i < 60; ++i) {
    const d = new Temporal.Duration(0, 0, 0, i, i % 24, i % 60, i % 60, i * 10);
    const r = d.round({ largestUnit: "day", smallestUnit: "second", roundingMode: "halfExpand" });
    const t = new Temporal.PlainTime(i % 24, i % 60, i % 60, i * 10);
    const t2 = t.add(r);
    const diff = t.until(t2);
    if (i % 15 === 0) {
        maybeGC();
    }
    assertEqual(typeof diff.toString(), "string", "stress diff toString");
}

print("PASS");
