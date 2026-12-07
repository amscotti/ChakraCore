//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

function assert(cond, msg) {
    if (!cond) {
        throw new Error("ASSERTION FAILED: " + msg);
    }
}

function assertEq(actual, expected, msg) {
    if (actual !== expected && !(Number.isNaN(actual) && Number.isNaN(expected))) {
        throw new Error("ASSERTION FAILED: " + msg + " (got " + String(actual) + ", expected " + String(expected) + ")");
    }
}

function assertThrows(errType, fn, msg) {
    let threw = false;
    try {
        fn();
    } catch (e) {
        threw = true;
        if (!(e instanceof errType)) {
            throw new Error("ASSERTION FAILED: " + msg + " (expected " + errType.name + ", got " + e + ")");
        }
    }
    if (!threw) {
        throw new Error("ASSERTION FAILED: " + msg + " (did not throw)");
    }
}

const hasIntl = typeof Intl !== "undefined";
const ZDT = Temporal.ZonedDateTime;
const Instant = Temporal.Instant;
const Duration = Temporal.Duration;
const PD = Temporal.PlainDate;
const PT = Temporal.PlainTime;
const PDT = Temporal.PlainDateTime;

// 1. Metadata, constructor, subclassing, TZ normalization
assertEq(typeof ZDT, "function", "Temporal.ZonedDateTime exists");
assertEq(ZDT.length, 2, "ZDT ctor length");
assertEq(ZDT.prototype[Symbol.toStringTag], "Temporal.ZonedDateTime", "toStringTag");
assertThrows(TypeError, () => ZDT(0n, "UTC"), "ctor requires new");
assertThrows(TypeError, () => new ZDT(0, "UTC"), "ctor requires BigInt");
assertThrows(TypeError, () => new ZDT(0n, new ZDT(0n, "UTC")), "ctor rejects ZDT arg 2");
assertThrows(RangeError, () => new ZDT(0n, "Z"), "ctor rejects Z");
assertThrows(RangeError, () => new ZDT(0n, "2020-01-01[UTC]"), "ctor rejects ISO string");
assertThrows(RangeError, () => new ZDT(8640000000000000000001n, "UTC"), "ctor > max");
assertThrows(RangeError, () => new ZDT(-8640000000000000000001n, "UTC"), "ctor < min");

assertEq(new ZDT(0n, "-00:00").timeZoneId, "+00:00", "-00:00 normalizes to +00:00");
assertEq(new ZDT(0n, "+0100").timeZoneId, "+01:00", "+0100 normalizes to +01:00");
assertEq(new ZDT(0n, "+01").timeZoneId, "+01:00", "+01 normalizes to +01:00");
assertEq(new ZDT(0n, "utc").timeZoneId, "UTC", "utc normalizes to UTC");
assertEq(new ZDT(0n, "UTC").equals(new ZDT(0n, "+00:00")), false, "UTC != +00:00");

class SubZDT extends ZDT {}
const sub = new SubZDT(1000000000n, "+02:30", "iso8601");
assert(sub instanceof SubZDT && sub instanceof ZDT, "subclassing works");
assertEq(sub.epochNanoseconds, 1000000000n, "sub epochNs");
assertEq(sub.epochMilliseconds, 1000, "sub epochMs");
assertEq(sub.timeZoneId, "+02:30", "sub tz");
assertEq(sub.offset, "+02:30", "sub offset");
assertEq(sub.offsetNanoseconds, 9000000000000, "sub offsetNs");
assertEq(sub.hour, 2, "sub hour");
assertEq(sub.minute, 30, "sub minute");
assertEq(sub.second, 1, "sub second");
assertEq(sub.hoursInDay, 24, "offset tz hoursInDay");
assertEq(sub.getTimeZoneTransition("next"), null, "offset tz next transition is null");
assertEq(sub.getTimeZoneTransition("previous"), null, "offset tz prev transition is null");
assertThrows(TypeError, () => sub.valueOf(), "valueOf throws TypeError");

// 2. Basic offset & UTC operations (always work even under -intl-)
const z0 = ZDT.from("2024-06-15T10:20:30.123456789+05:30[+05:30]");
assertEq(z0.year, 2024, "year");
assertEq(z0.month, 6, "month");
assertEq(z0.monthCode, "M06", "monthCode");
assertEq(z0.day, 15, "day");
assertEq(z0.hour, 10, "hour");
assertEq(z0.minute, 20, "minute");
assertEq(z0.second, 30, "second");
assertEq(z0.millisecond, 123, "ms");
assertEq(z0.microsecond, 456, "us");
assertEq(z0.nanosecond, 789, "ns");
assertEq(z0.dayOfWeek, 6, "dayOfWeek");
assertEq(z0.daysInWeek, 7, "daysInWeek");
assertEq(z0.daysInMonth, 30, "daysInMonth");
assertEq(z0.daysInYear, 366, "daysInYear");
assertEq(z0.monthsInYear, 12, "monthsInYear");
assertEq(z0.inLeapYear, true, "inLeapYear");
assertEq(z0.era, undefined, "iso era");
assertEq(z0.eraYear, undefined, "iso eraYear");
assertEq(z0.toString(), "2024-06-15T10:20:30.123456789+05:30[+05:30]", "toString");
assertEq(z0.toJSON(), "2024-06-15T10:20:30.123456789+05:30[+05:30]", "toJSON");
assertEq(z0.toString({ offset: "never", timeZoneName: "critical", calendarName: "always", smallestUnit: "minute" }),
    "2024-06-15T10:20[!+05:30][u-ca=iso8601]", "toString options");
assertEq(z0.startOfDay().toString(), "2024-06-15T00:00:00+05:30[+05:30]", "startOfDay");
assertEq(z0.toPlainDate().toString(), "2024-06-15", "toPlainDate");
assertEq(z0.toPlainTime().toString(), "10:20:30.123456789", "toPlainTime");
assertEq(z0.toPlainDateTime().toString(), "2024-06-15T10:20:30.123456789", "toPlainDateTime");
assertEq(z0.toInstant().epochNanoseconds, z0.epochNanoseconds, "toInstant");

// Cross-type bridges (UTC/offset)
assertEq(Instant.from(z0).epochNanoseconds, z0.epochNanoseconds, "Instant.from(ZDT)");
assertEq(Instant.fromEpochNanoseconds(0n).toZonedDateTimeISO("+03:00").toString(), "1970-01-01T03:00:00+03:00[+03:00]", "Instant.toZonedDateTimeISO");
assertEq(PD.from(z0).toString(), "2024-06-15", "PlainDate.from(ZDT)");
assertEq(PT.from(z0).toString(), "10:20:30.123456789", "PlainTime.from(ZDT)");
assertEq(PDT.from(z0).toString(), "2024-06-15T10:20:30.123456789", "PlainDateTime.from(ZDT)");
assertEq(new PD(2024, 6, 15).toZonedDateTime({ timeZone: "+05:30", plainTime: "10:20:30" }).toString(),
    "2024-06-15T10:20:30+05:30[+05:30]", "PlainDate.toZonedDateTime obj");
assertEq(new PDT(2024, 6, 15, 10, 20, 30).toZonedDateTime("+05:30").toString(),
    "2024-06-15T10:20:30+05:30[+05:30]", "PlainDateTime.toZonedDateTime");
assertEq(Temporal.Now.zonedDateTimeISO("+02:00").timeZoneId, "+02:00", "Now.zonedDateTimeISO offset");
assertEq(Temporal.Now.zonedDateTimeISO("UTC").calendarId, "iso8601", "Now.zonedDateTimeISO UTC");

// Z[tz] exact behaviour vs -00:00[tz]
assertEq(ZDT.from("2020-01-01T00:00:00Z[+05:00]", { offset: "reject" }).toString(),
    "2020-01-01T05:00:00+05:00[+05:00]", "Z ignores offset:reject");
assertThrows(RangeError, () => ZDT.from("2020-01-01T00:00:00-00:00[+05:00]", { offset: "reject" }),
    "-00:00 respects offset:reject");
assertEq(ZDT.from("2020-01-01T00:00:00-00:00[+05:00]", { offset: "use" }).toString(),
    "2020-01-01T05:00:00+05:00[+05:00]", "-00:00 with offset:use");

// ZDT.from & ZDT.prototype.with overflow and field mutation checks
assertThrows(RangeError,
    () => ZDT.from({ year: 2020, month: 2, day: 31, timeZone: "UTC" }, { overflow: "reject" }),
    "ZDT.from overflow:reject rejects Feb 31");
assertEq(
    ZDT.from({ year: 2020, month: 2, day: 31, timeZone: "UTC" }, { overflow: "constrain" }).toString(),
    "2020-02-29T00:00:00+00:00[UTC]",
    "ZDT.from overflow:constrain clamps Feb 31 to leap day Feb 29");
assertThrows(RangeError,
    () => ZDT.from("2020-04-30T00:00:00+00:00[UTC]").with({ day: 31 }, { overflow: "reject" }),
    "ZDT.prototype.with overflow:reject rejects Apr 31");
assertEq(
    ZDT.from("2020-04-30T00:00:00+00:00[UTC]").with({ day: 31 }, { overflow: "constrain" }).toString(),
    "2020-04-30T00:00:00+00:00[UTC]",
    "ZDT.prototype.with overflow:constrain clamps Apr 31 to Apr 30");
assertEq(
    ZDT.from("1970-01-01T00:00:00+00:00[UTC]").with({ second: 5 }).epochNanoseconds,
    5_000_000_000n,
    "ZDT.prototype.with({ second: 5 }) updates epochNanoseconds from epoch");
assertEq(
    ZDT.from("2020-01-01T00:00:00+00:00[UTC]").with({ second: 5 }).epochNanoseconds,
    1577836805_000_000_000n,
    "ZDT.prototype.with({ second: 5 }) updates epochNanoseconds on 2020-01-01");

// Extreme epoch boundaries
const maxZ = new ZDT(8640000000000000000000n, "UTC");
const minZ = new ZDT(-8640000000000000000000n, "UTC");
assertEq(maxZ.round("nanosecond").epochNanoseconds, maxZ.epochNanoseconds, "maxZ round ns");
assertThrows(RangeError, () => maxZ.round("day"), "maxZ round day throws");
assertThrows(RangeError, () => maxZ.hoursInDay, "maxZ hoursInDay throws");
assertThrows(RangeError, () => new ZDT(-8640000000000000000000n, "+01:00").startOfDay(), "minZ +01:00 startOfDay throws");
assertEq(maxZ.until(maxZ, { smallestUnit: "day" }).toString(), "PT0S", "maxZ.until(maxZ) returns PT0S");
assertThrows(RangeError, () => new Duration().round({ smallestUnit: "day", relativeTo: maxZ }), "blank dur round day at maxZ throws");
assertEq(Duration.compare({ days: 1 }, { days: 1 }, { relativeTo: maxZ }), 0, "equal durations compare 0 at maxZ");
assertEq(Duration.compare({ hours: 1 }, { hours: 2 }, { relativeTo: maxZ }), -1, "time-only compare at maxZ");

// 3. Full IANA ICU4C TimeZone Engine & DST / Transition / Duration tests (when Intl enabled)
if (hasIntl) {
    // Link preservation & TimeZoneEquals
    assertEq(new ZDT(0n, "asia/calcutta").timeZoneId, "Asia/Calcutta", "link case preserved");
    assertEq(new ZDT(0n, "etc/utc").timeZoneId, "Etc/UTC", "Etc/UTC preserved");
    assertEq(new ZDT(0n, "etc/greenwich").timeZoneId, "Etc/Greenwich", "Etc/Greenwich preserved");
    assertEq(new ZDT(0n, "Asia/Calcutta").equals(new ZDT(0n, "Asia/Kolkata")), true, "Calcutta == Kolkata");
    assertEq(new ZDT(0n, "Etc/UTC").equals(new ZDT(0n, "UTC")), true, "Etc/UTC == UTC");
    assertEq(new ZDT(0n, "Etc/Greenwich").equals(new ZDT(0n, "UTC")), true, "Etc/Greenwich == UTC");
    assertEq(new ZDT(0n, "US/Eastern").equals(new ZDT(0n, "America/New_York")), true, "US/Eastern == America/New_York");
    assertThrows(RangeError, () => new ZDT(0n, "SystemV/EST5EDT"), "SystemV excluded");
    assertThrows(RangeError, () => new ZDT(0n, "Factory"), "Factory excluded");
    assertThrows(RangeError, () => new ZDT(0n, "ACT"), "ACT excluded");

    // DST spring-forward gap (America/New_York 2020-03-08 02:30)
    const gapWall = { year: 2020, month: 3, day: 8, hour: 2, minute: 30, timeZone: "America/New_York" };
    assertEq(ZDT.from(gapWall, { disambiguation: "compatible" }).toString(), "2020-03-08T03:30:00-04:00[America/New_York]", "gap compatible");
    assertEq(ZDT.from(gapWall, { disambiguation: "later" }).toString(), "2020-03-08T03:30:00-04:00[America/New_York]", "gap later");
    assertEq(ZDT.from(gapWall, { disambiguation: "earlier" }).toString(), "2020-03-08T01:30:00-05:00[America/New_York]", "gap earlier");
    assertThrows(RangeError, () => ZDT.from(gapWall, { disambiguation: "reject" }), "gap reject");

    // DST fall-back overlap (America/New_York 2020-11-01 01:30)
    const ovWall = { year: 2020, month: 11, day: 1, hour: 1, minute: 30, timeZone: "America/New_York" };
    assertEq(ZDT.from(ovWall, { disambiguation: "compatible" }).toString(), "2020-11-01T01:30:00-04:00[America/New_York]", "ov compatible");
    assertEq(ZDT.from(ovWall, { disambiguation: "earlier" }).toString(), "2020-11-01T01:30:00-04:00[America/New_York]", "ov earlier");
    assertEq(ZDT.from(ovWall, { disambiguation: "later" }).toString(), "2020-11-01T01:30:00-05:00[America/New_York]", "ov later");
    assertThrows(RangeError, () => ZDT.from(ovWall, { disambiguation: "reject" }), "ov reject");

    // DST fall-back overlap offset option handling (prefer / ignore / reject)
    const ovStrEst = "2020-11-01T01:30:00-05:00[America/New_York]";
    const ovBagEst = { year: 2020, month: 11, day: 1, hour: 1, minute: 30, offset: "-05:00", timeZone: "America/New_York" };
    const ovStrWrong = "2020-11-01T01:30:00+00:00[America/New_York]";
    const ovBagWrong = { year: 2020, month: 11, day: 1, hour: 1, minute: 30, offset: "+00:00", timeZone: "America/New_York" };
    assertEq(ZDT.from(ovStrEst, { offset: "prefer" }).toString(), "2020-11-01T01:30:00-05:00[America/New_York]", "ov string -05:00 prefer keeps -05:00");
    assertEq(ZDT.from(ovBagEst, { offset: "prefer" }).toString(), "2020-11-01T01:30:00-05:00[America/New_York]", "ov bag -05:00 prefer keeps -05:00");
    assertEq(ZDT.from(ovStrWrong, { offset: "prefer" }).toString(), "2020-11-01T01:30:00-04:00[America/New_York]", "ov string +00:00 prefer falls back to compatible -04:00");
    assertEq(ZDT.from(ovBagWrong, { offset: "prefer" }).toString(), "2020-11-01T01:30:00-04:00[America/New_York]", "ov bag +00:00 prefer falls back to compatible -04:00");
    assertEq(ZDT.from(ovStrEst, { offset: "ignore" }).toString(), "2020-11-01T01:30:00-04:00[America/New_York]", "ov string -05:00 ignore uses compatible -04:00");
    assertEq(ZDT.from(ovBagEst, { offset: "ignore" }).toString(), "2020-11-01T01:30:00-04:00[America/New_York]", "ov bag -05:00 ignore uses compatible -04:00");
    assertThrows(RangeError, () => ZDT.from(ovStrWrong, { offset: "reject" }), "ov string +00:00 reject throws RangeError");
    assertThrows(RangeError, () => ZDT.from(ovBagWrong, { offset: "reject" }), "ov bag +00:00 reject throws RangeError");

    // Midnight gaps: America/Sao_Paulo 2018-11-04 & America/Toronto 1919-03-31
    assertEq(ZDT.from("2018-11-04[America/Sao_Paulo]").toString(), "2018-11-04T01:00:00-02:00[America/Sao_Paulo]", "Sao Paulo midnight gap");
    assertEq(ZDT.from("1919-03-31[America/Toronto]").toString(), "1919-03-31T00:30:00-04:00[America/Toronto]", "Toronto 1919 midnight gap");
    assertEq(ZDT.from({ year: 1919, month: 3, day: 31, timeZone: "America/Toronto" }).toString(),
        "1919-03-31T01:00:00-04:00[America/Toronto]", "Toronto 1919 bag disambiguates 00:00 -> 01:00");
    assertEq(ZDT.from("1919-03-31T12:00[America/Toronto]").startOfDay().toString(),
        "1919-03-31T00:30:00-04:00[America/Toronto]", "Toronto 1919 startOfDay");
    assertEq(ZDT.from("1919-03-31T12:00[America/Toronto]").withPlainTime().toString(),
        "1919-03-31T00:30:00-04:00[America/Toronto]", "Toronto 1919 withPlainTime()");

    // 24h dateline skip: Pacific/Apia 2011-12-30
    const apia29 = ZDT.from("2011-12-29T12:00:00-10:00[Pacific/Apia]");
    assertEq(apia29.hoursInDay, 24, "Apia 2011-12-29 hoursInDay is 24");
    assertEq(apia29.add({ days: 1 }).toString(), "2011-12-31T12:00:00+14:00[Pacific/Apia]", "Apia add P1D skips Dec 30");
    assertEq(apia29.until(ZDT.from("2011-12-31T12:00:00+14:00[Pacific/Apia]"), { largestUnit: "day" }).toString(), "P2D", "Apia until P2D");
    assertEq(Duration.from({ hours: 25 }).round({ largestUnit: "days", relativeTo: apia29 }).toString(), "P2DT1H", "Apia 25h in days");

    // Zero-offset-delta transition filtering: Europe/London 1968-10-27
    const lon = ZDT.from("1968-02-19T00:00:00[Europe/London]");
    const nextLon = lon.getTimeZoneTransition("next");
    assert(nextLon !== null, "London has next transition after 1968-02-19");
    assertEq(nextLon.year, 1971, "London skips 1968-10-27 zero-delta rule change to 1971");
    assertEq(nextLon.withCalendar("gregory").getTimeZoneTransition("previous").calendarId, "gregory", "transition preserves calendarId");
    // Sub-millisecond previous transition boundary
    const trPlus1ns = new ZDT(nextLon.epochNanoseconds + 1n, "Europe/London");
    assertEq(trPlus1ns.getTimeZoneTransition("previous").epochNanoseconds, nextLon.epochNanoseconds, "sub-ms previous transition");

    // Sub-minute historical offsets: NY 1880 (-04:56:02) & Monrovia 1971 (-00:44:30)
    const ny1880 = ZDT.from("1880-01-01T12:00:00-04:56[America/New_York]");
    assertEq(ny1880.offset, "-04:56:02", "NY 1880 exact offset");
    assertEq(ny1880.toString(), "1880-01-01T12:00:00-04:56[America/New_York]", "NY 1880 rounded minute toString");
    assertThrows(RangeError, () => ZDT.from("1880-01-01T12:00:00-04:56:00[America/New_York]"), "NY 1880 exact :00 rejected");
    assertThrows(RangeError, () => ZDT.from({ year: 1880, month: 1, day: 1, hour: 12, offset: "-04:56", timeZone: "America/New_York" }),
        "NY 1880 bag requires exact offset");
    assertEq(ZDT.from({ year: 1880, month: 1, day: 1, hour: 12, offset: "-04:56:02", timeZone: "America/New_York" }).offset,
        "-04:56:02", "NY 1880 bag accepts exact -04:56:02");
    const monrovia = ZDT.from("1971-01-01T12:00:00-00:45[Africa/Monrovia]");
    assertEq(monrovia.offset, "-00:44:30", "Monrovia exact offset");
    assertEq(monrovia.toString(), "1971-01-01T12:00:00-00:45[Africa/Monrovia]", "Monrovia halfExpand -00:45");

    // ZDT.prototype.round on 25h day & fall-back overlap & midnight gap
    assertEq(ZDT.from("2020-11-01T00:00[America/New_York]").hoursInDay, 25, "25h day");
    assertEq(ZDT.from("2020-03-08T00:00[America/New_York]").hoursInDay, 23, "23h day");
    assertEq(ZDT.from("2020-11-01T01:15-04:00[America/New_York]").round("hour").toString(),
        "2020-11-01T01:00:00-04:00[America/New_York]", "overlap 1st round hour");
    assertEq(ZDT.from("2020-11-01T01:15-05:00[America/New_York]").round("hour").toString(),
        "2020-11-01T01:00:00-05:00[America/New_York]", "overlap 2nd round hour");
    assertEq(ZDT.from("2020-11-01T11:30-05:00[America/New_York]").round("day").toString(),
        "2020-11-02T00:00:00-05:00[America/New_York]", "25h day halfExpand at 12.5h rounds up");
    assertEq(ZDT.from("2018-11-04T01:45-02:00[America/Sao_Paulo]").round({ smallestUnit: "hour", roundingIncrement: 2 }).toString(),
        "2018-11-04T02:00:00-02:00[America/Sao_Paulo]", "midnight gap sub-day wall rounding");

    // ZDT.prototype.until / since across DST & different timezones
    const zUtc = new ZDT(0n, "UTC");
    const zNy = new ZDT(3600_000_000_000n, "America/New_York");
    assertEq(zUtc.until(zNy).toString(), "PT1H", "diff TZ allowed for default largestUnit=hour");
    assertThrows(RangeError, () => zUtc.until(zNy, { largestUnit: "day" }), "diff TZ rejected for day");
    const nyNov2 = ZDT.from("2020-11-02T01:30-05:00[America/New_York]");
    assertEq(nyNov2.until(ZDT.from("2020-11-01T01:30-04:00[America/New_York]"), { largestUnit: "day" }).toString(), "-P1D", "backwards overlap -P1D");
    assertEq(nyNov2.until(ZDT.from("2020-11-01T01:30-05:00[America/New_York]"), { largestUnit: "day" }).toString(), "-PT24H", "backwards overlap -PT24H");

    // Duration ZDT-relativeTo (AdjustRoundedDurationDays, BubbleRelativeDuration, 23h/25h total & compare)
    const d13h = new Duration(0, 0, 0, 0, 13);
    const z23 = ZDT.from("2024-03-10T00:00:00[America/New_York]");
    assertEq(d13h.round({ relativeTo: z23, largestUnit: "years", smallestUnit: "hours", roundingIncrement: 12, roundingMode: "ceil" }).toString(),
        "P1DT12H", "AdjustRoundedDurationDays 23h day");
    const z25 = ZDT.from("2024-11-03T00:00:00[America/New_York]");
    assertEq(Duration.from({ hours: 24 }).total({ unit: "days", relativeTo: z25 }), 0.96, "24h / 25h day = 0.96");
    assertEq(Duration.from({ days: 1 }).total({ unit: "hours", relativeTo: z25 }), 25, "1d in 25h day = 25h");
    assertEq(Duration.compare({ days: 1 }, { hours: 24 }, { relativeTo: z25 }), 1, "P1D > PT24H on 25h day");
    assertEq(Duration.compare({ days: 1 }, { hours: 24 }, { relativeTo: z23 }), -1, "P1D < PT24H on 23h day");
    const zFeb11 = ZDT.from("2024-02-11T00:00:00[America/New_York]");
    assertEq(Duration.from({ days: 28, hours: 13 }).round({
        relativeTo: zFeb11, largestUnit: "months", smallestUnit: "hours", roundingIncrement: 12, roundingMode: "ceil"
    }).toString(), "P1M", "BubbleRelativeDuration clears sub-day remainder");

    // All 16 canonical calendars on ZonedDateTime
    const calendars = [
        "iso8601", "buddhist", "chinese", "coptic", "dangi", "ethioaa", "ethiopic",
        "gregory", "hebrew", "indian", "islamic-civil", "islamic-tbla",
        "islamic-umalqura", "japanese", "persian", "roc"
    ];
    for (const cal of calendars) {
        const zc = new ZDT(1700000000_000_000_000n, "America/New_York", cal);
        assertEq(zc.calendarId, cal, "cal " + cal);
        assert(zc.year !== 0 || cal === "iso8601", "cal year " + cal);
        assert(zc.month >= 1 && zc.month <= 13, "cal month " + cal);
        assert(zc.day >= 1 && zc.day <= 36, "cal day " + cal);
    }
}

// 4. Alphabetical Proxy read orders & reentrant throw safety
{
    const log = [];
    const bag = new Proxy({ year: 2024, month: 5, day: 10, timeZone: "UTC" }, {
        get(t, k, r) { log.push("b." + String(k)); return Reflect.get(t, k, r); }
    });
    const opts = new Proxy({}, {
        get(t, k, r) { log.push("o." + String(k)); return Reflect.get(t, k, r); }
    });
    ZDT.from(bag, opts);
    assertEq(log.join(","),
        "b.calendar,b.day,b.hour,b.microsecond,b.millisecond,b.minute,b.month,b.monthCode,b.nanosecond,b.offset,b.second,b.timeZone,b.year,o.disambiguation,o.offset,o.overflow",
        "ZDT.from alphabetical read order");
}
{
    const log = [];
    const z = new ZDT(0n, "UTC");
    z.toString(new Proxy({}, { get(t, k, r) { log.push(String(k)); return Reflect.get(t, k, r); } }));
    assertEq(log.join(","), "calendarName,fractionalSecondDigits,offset,roundingMode,smallestUnit,timeZoneName",
        "ZDT.toString alphabetical read order");
}

// 5. Cross-domain HiddenObjectState safety
assertThrows(TypeError, () => Object.getOwnPropertyDescriptor(ZDT.prototype, "timeZoneId").get.call(new Instant(0n)),
    "Instant rejected by ZDT getter");
assertThrows(TypeError, () => Object.getOwnPropertyDescriptor(ZDT.prototype, "epochNanoseconds").get.call(new PDT(2020, 1, 1)),
    "PDT rejected by ZDT getter");
if (hasIntl) {
    const dtf = new Intl.DateTimeFormat("en");
    assertThrows(TypeError, () => ZDT.prototype.toString.call(dtf), "Intl.DateTimeFormat rejected by ZDT.toString");
}

// 6. Cross-realm isolation (timeZoneId string materialization)
if (typeof WScript !== "undefined" && typeof WScript.LoadScript === "function") {
    const other = WScript.LoadScript("var z = new Temporal.ZonedDateTime(0n, '+03:45');", "samethread");
    const tzFromOther = Object.getOwnPropertyDescriptor(ZDT.prototype, "timeZoneId").get.call(other.z);
    assertEq(tzFromOther, "+03:45", "cross-realm timeZoneId getter");
    assertEq(ZDT.prototype.withTimeZone.call(other.z, "-04:00").timeZoneId, "-04:00", "cross-realm withTimeZone");
    assertEq(ZDT.prototype.equals.call(other.z, new ZDT(0n, "+03:45")), true, "cross-realm equals");
}

// 7. Heavy GC & RecyclerNewWithBarrier write-barrier stress on Field(JavascriptString*) timeZoneId
{
    const kept = [];
    for (let i = 0; i < 600; ++i) {
        const hh = String(i % 24).padStart(2, "0");
        const mm = String((i * 7) % 60).padStart(2, "0");
        const sign = (i % 2 === 0) ? "+" : "-";
        const tz = sign + hh + ":" + mm;
        const z = new ZDT(BigInt(i) * 1_000_000_000n, tz);
        if (i % 10 === 0) {
            kept.push({ z, expectedTz: (hh === "00" && mm === "00") ? "+00:00" : tz });
        }
    }
    if (typeof CollectGarbage === "function") {
        CollectGarbage();
    }
    for (const item of kept) {
        assertEq(item.z.timeZoneId, item.expectedTz, "retained ZDT timeZoneId survived GC");
        const cloned = item.z.with({ second: 5 });
        assertEq(cloned.timeZoneId, item.expectedTz, "cloning ZDT after GC");
        assertEq(cloned.second, 5, "cloning ZDT after GC applies second");
    }
}

print("PASS");
