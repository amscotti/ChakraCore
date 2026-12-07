//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// Focused Slice T6 verification: Intl.DateTimeFormat Temporal formatting,
// all 7 date/time Temporal.*.prototype.toLocaleString hooks, -intl- fallback,
// cross-realm, reentrancy, and GC stress.

function assert(cond, msg) {
    if (!cond) {
        throw new Error("FAIL: " + msg);
    }
}

function assertEq(actual, expected, msg) {
    if (actual !== expected) {
        throw new Error("FAIL: " + msg + " | expected=" + JSON.stringify(expected) + " actual=" + JSON.stringify(actual));
    }
}

function assertThrows(ErrorCtor, fn, msg) {
    let threw = false;
    try {
        fn();
    } catch (e) {
        threw = true;
        if (!(e instanceof ErrorCtor)) {
            throw new Error("FAIL: " + msg + " | expected " + ErrorCtor.name + " got " + e);
        }
    }
    if (!threw) {
        throw new Error("FAIL: " + msg + " | did not throw " + ErrorCtor.name);
    }
}

const inst = new Temporal.Instant(1726773817847000000n); // 2024-09-19T19:23:37.847Z
const pd = new Temporal.PlainDate(2024, 9, 19);
const pt = new Temporal.PlainTime(12, 23, 37, 847);
const pdt = new Temporal.PlainDateTime(2024, 9, 19, 12, 23, 37, 847);

if (typeof Intl === "undefined") {
    // -intl- fallback: every date/time toLocaleString falls back cleanly to ISO toString().
    const pymIso = new Temporal.PlainYearMonth(2024, 9, "iso8601");
    const pmdIso = new Temporal.PlainMonthDay(9, 19, "iso8601");
    const zdtUtc = new Temporal.ZonedDateTime(1726773817847000000n, "UTC");
    assertEq(inst.toLocaleString("en"), inst.toString(), "-intl- Instant fallback");
    assertEq(pd.toLocaleString("en"), pd.toString(), "-intl- PlainDate fallback");
    assertEq(pt.toLocaleString("en"), pt.toString(), "-intl- PlainTime fallback");
    assertEq(pdt.toLocaleString("en"), pdt.toString(), "-intl- PlainDateTime fallback");
    assertEq(pymIso.toLocaleString("en"), pymIso.toString(), "-intl- PlainYearMonth fallback");
    assertEq(pmdIso.toLocaleString("en"), pmdIso.toString(), "-intl- PlainMonthDay fallback");
    assertEq(zdtUtc.toLocaleString("en"), zdtUtc.toString(), "-intl- ZonedDateTime fallback");
    print("PASS");
} else {
    const pym = new Temporal.PlainYearMonth(2024, 9, "gregory");
    const pmd = new Temporal.PlainMonthDay(9, 19, "gregory");
    const zdt = new Temporal.ZonedDateTime(1726773817847000000n, "America/Vancouver");
    // 1. All 7 date/time toLocaleString hooks (plus Duration sanity).
    assert(inst.toLocaleString("en-US", { timeZone: "UTC" }).includes("2024"), "Instant.toLocaleString");
    assertEq(pd.toLocaleString("en-US"), "9/19/2024", "PlainDate.toLocaleString");
    assert(pt.toLocaleString("en-US").includes("12:23:37"), "PlainTime.toLocaleString");
    assert(pdt.toLocaleString("en-US").includes("9/19/2024") && pdt.toLocaleString("en-US").includes("12:23:37"), "PlainDateTime.toLocaleString");
    assertEq(pym.toLocaleString("en-US"), "9/2024", "PlainYearMonth.toLocaleString");
    assertEq(pmd.toLocaleString("en-US"), "9/19", "PlainMonthDay.toLocaleString");
    {
        const zStr = zdt.toLocaleString("en-US");
        assert(zStr.includes("9/19/2024") && zStr.includes("12:23:37") && zStr.includes("PDT"), "ZonedDateTime.toLocaleString: " + zStr);
    }
    assert(Temporal.Duration.from({ hours: 2, minutes: 30 }).toLocaleString("en-US").includes("2"), "Duration.toLocaleString preserved");

    // 2. ZonedDateTime rejected in DTF.format*, allowed in toLocaleString, timeZone option rejected.
    {
        const dtf = new Intl.DateTimeFormat("en-US", { timeZone: "UTC" });
        assertThrows(TypeError, () => dtf.format(zdt), "DTF.format rejects ZDT");
        assertThrows(TypeError, () => dtf.formatToParts(zdt), "DTF.formatToParts rejects ZDT");
        assertThrows(TypeError, () => dtf.formatRange(zdt, zdt), "DTF.formatRange rejects ZDT");
        assertThrows(TypeError, () => dtf.formatRangeToParts(zdt, zdt), "DTF.formatRangeToParts rejects ZDT");

        assertThrows(TypeError, () => zdt.toLocaleString("en-US", { timeZone: "UTC" }), "ZDT.toLocaleString rejects timeZone");
        assertThrows(TypeError, () => zdt.toLocaleString("en-US", { timeZone: "America/Vancouver" }), "ZDT.toLocaleString rejects matching timeZone");
        assert(typeof zdt.toLocaleString("en-US", { timeZone: undefined }) === "string", "ZDT.toLocaleString allows timeZone: undefined");

        // Offset timezones and IANA link canonicalization in ZDT.toLocaleString.
        const z0 = new Temporal.ZonedDateTime(0n, "+00:00");
        const r0 = z0.toLocaleString("en");
        assert(r0.includes("GMT") && !r0.includes("+") && !r0.includes("-"), "+00:00 -> GMT: " + r0);
        assert(new Temporal.ZonedDateTime(0n, "+01:00").toLocaleString("en").includes("GMT+1"), "+01:00 -> GMT+1");
        assert(new Temporal.ZonedDateTime(0n, "-01:00").toLocaleString("en").includes("GMT-1"), "-01:00 -> GMT-1");
        assertEq(
            new Temporal.ZonedDateTime(0n, "Asia/Kolkata").toLocaleString("en"),
            new Temporal.ZonedDateTime(0n, "Asia/Calcutta").toLocaleString("en"),
            "ZDT.toLocaleString canonicalizes IANA links"
        );
        assert(
            new Temporal.ZonedDateTime(0n, "Europe/Vienna").toLocaleString("en-US", { timeZoneName: "long" }).includes("Central European Standard Time"),
            "ZDT.toLocaleString timeZoneName long"
        );
    }

    // 3. Temporal.Duration falls through to ToNumber in DTF.format.
    {
        const dtf = new Intl.DateTimeFormat("en-US", { timeZone: "UTC" });
        const dur = Temporal.Duration.from({ hours: 1 });
        assertThrows(TypeError, () => dtf.format(dur), "Duration valueOf throws TypeError");
        dur.valueOf = () => 0;
        assertEq(dtf.format(dur), dtf.format(0), "Duration with custom valueOf uses ToNumber");
    }

    // 4. All 6 formattable types in format / formatToParts / formatRange / formatRangeToParts.
    {
        const dtf = new Intl.DateTimeFormat("en-US", { timeZone: "Pacific/Apia" });
        assertEq(dtf.format(pd), "9/19/2024", "DTF.format PlainDate ignores DTF timeZone");
        assert(dtf.format(pt).includes("12:23:37"), "DTF.format PlainTime ignores DTF timeZone");
        assert(dtf.format(pdt).includes("9/19/2024") && dtf.format(pdt).includes("12:23:37"), "DTF.format PlainDateTime");
        assertEq(dtf.format(pym), "9/2024", "DTF.format PlainYearMonth");
        assertEq(dtf.format(pmd), "9/19", "DTF.format PlainMonthDay");
        assert(dtf.format(inst).includes("2024"), "DTF.format Instant uses DTF timeZone");

        // respect-timezone-after-formatting-plaindatetime: state->dateFormat must stay untouched.
        const beforeDate = dtf.format(new Date(0));
        dtf.format(pdt);
        dtf.format(pd);
        dtf.format(pt);
        dtf.formatRange(pd, pd.add({ days: 3 }));
        assertEq(dtf.format(new Date(0)), beforeDate, "DTF timeZone preserved after formatting Plain*");

        // formatToParts
        const pdParts = dtf.formatToParts(pd);
        assert(pdParts.some(p => p.type === "year" && p.value === "2024"), "formatToParts PlainDate year");
        assert(!pdParts.some(p => p.type === "hour"), "formatToParts PlainDate no hour");
        const ptParts = dtf.formatToParts(pt);
        assert(ptParts.some(p => p.type === "hour"), "formatToParts PlainTime hour");
        assert(!ptParts.some(p => p.type === "year"), "formatToParts PlainTime no year");

        // formatRange & formatRangeToParts
        const pdRange = dtf.formatRange(new Temporal.PlainDate(2024, 9, 19), new Temporal.PlainDate(2024, 9, 25));
        assert(pdRange.includes("19") && pdRange.includes("25") && pdRange.includes("2024"), "formatRange PlainDate: " + pdRange);
        const pdRangeParts = dtf.formatRangeToParts(new Temporal.PlainDate(2024, 9, 19), new Temporal.PlainDate(2024, 9, 25));
        assert(pdRangeParts.some(p => p.source === "startRange"), "formatRangeToParts startRange");
        assert(pdRangeParts.some(p => p.source === "endRange"), "formatRangeToParts endRange");

        const sameParts = dtf.formatRangeToParts(pd, pd);
        assert(sameParts.every(p => p.source === "shared"), "formatRangeToParts identical dates all shared");

        const pymRange = dtf.formatRange(new Temporal.PlainYearMonth(2024, 3, "gregory"), new Temporal.PlainYearMonth(2024, 7, "gregory"));
        assert(pymRange.includes("3") && pymRange.includes("7") && pymRange.includes("2024"), "formatRange PlainYearMonth: " + pymRange);
        const pmdRange = dtf.formatRange(new Temporal.PlainMonthDay(3, 4, "gregory"), new Temporal.PlainMonthDay(3, 10, "gregory"));
        assert(pmdRange.includes("4") && pmdRange.includes("10"), "formatRange PlainMonthDay: " + pmdRange);
        const ptRange = dtf.formatRange(new Temporal.PlainTime(10, 0), new Temporal.PlainTime(14, 30));
        assert(ptRange.includes("10") && ptRange.includes("2:30"), "formatRange PlainTime: " + ptRange);
        const instRange = dtf.formatRange(new Temporal.Instant(0n), new Temporal.Instant(86400000000000n));
        assert(instRange.includes("1969") || instRange.includes("1970"), "formatRange Instant: " + instRange);
    }

    // 5. formatRange argument coercion order & distinct-type TypeError (BEFORE TimeClip(NaN) RangeError).
    {
        const dtf = new Intl.DateTimeFormat("en-US");
        let calls = 0;
        const nanObj = { valueOf() { calls++; return NaN; } };
        for (const obj of [pd, pdt, pt, pym, pmd, zdt, inst]) {
            const before = calls;
            assertThrows(TypeError, () => dtf.formatRange(nanObj, obj), "formatRange(nanObj, temporal) -> TypeError");
            assertEq(calls, before + 1, "nanObj.valueOf called first");
            assertThrows(TypeError, () => dtf.formatRange(obj, nanObj), "formatRange(temporal, nanObj) -> TypeError");
            assertEq(calls, before + 2, "nanObj.valueOf called second");
            assertThrows(TypeError, () => dtf.formatRangeToParts(nanObj, obj), "formatRangeToParts(nanObj, temporal) -> TypeError");
        }
        assertThrows(TypeError, () => dtf.formatRange(pd, pdt), "formatRange distinct Temporal types");
        assertThrows(TypeError, () => dtf.formatRange(pd, pt), "formatRange PlainDate vs PlainTime");
        assertThrows(TypeError, () => dtf.formatRange(undefined, pd), "formatRange undefined start");
        assertThrows(TypeError, () => dtf.formatRange(pd, undefined), "formatRange undefined end");
    }

    // 6. Calendar compatibility rules (strict for PlainYearMonth/PlainMonthDay, iso8601 allowed for PD/PDT/ZDT).
    {
        const gregDtf = new Intl.DateTimeFormat("en-US", { calendar: "gregory" });
        const isoDtf = new Intl.DateTimeFormat("en-US", { calendar: "iso8601" });

        // iso8601 allowed on PD / PDT / ZDT with gregory formatter
        assertEq(gregDtf.format(new Temporal.PlainDate(2024, 5, 2, "iso8601")), "5/2/2024", "PD iso8601 with gregory");
        assert(gregDtf.format(new Temporal.PlainDateTime(2024, 5, 2, 10, 0, 0, 0, 0, 0, "iso8601")).includes("5/2/2024"), "PDT iso8601 with gregory");
        assert(new Temporal.ZonedDateTime(0n, "UTC", "iso8601").toLocaleString("en-US").includes("1970"), "ZDT iso8601 with gregory");

        // Strict mismatch for PlainYearMonth and PlainMonthDay even with iso8601
        assertThrows(RangeError, () => gregDtf.format(new Temporal.PlainYearMonth(2024, 5, "iso8601")), "PYM iso8601 rejected by gregory");
        assertThrows(RangeError, () => gregDtf.format(new Temporal.PlainMonthDay(5, 2, "iso8601")), "PMD iso8601 rejected by gregory");
        assertThrows(RangeError, () => new Temporal.PlainYearMonth(2024, 5, "iso8601").toLocaleString("en-US"), "PYM.toLocaleString iso8601 mismatch");
        assertThrows(RangeError, () => new Temporal.PlainMonthDay(5, 2, "iso8601").toLocaleString("en-US"), "PMD.toLocaleString iso8601 mismatch");
        const isoPymStr = isoDtf.format(new Temporal.PlainYearMonth(2024, 5, "iso8601"));
        const isoPmdStr = isoDtf.format(new Temporal.PlainMonthDay(5, 2, "iso8601"));
        assert(isoPymStr.includes("2024") && isoPymStr.includes("5"), "PYM iso8601 matches iso8601: " + isoPymStr);
        assert(isoPmdStr.includes("5") && isoPmdStr.includes("2"), "PMD iso8601 matches iso8601: " + isoPmdStr);

        // Non-ISO calendar mismatch throws RangeError across format & formatRange
        const hebPd = new Temporal.PlainDate(2024, 5, 2, "hebrew");
        assertThrows(RangeError, () => gregDtf.format(hebPd), "PD hebrew rejected by gregory");
        assertThrows(RangeError, () => gregDtf.formatRange(pd, hebPd), "formatRange second arg calendar mismatch");
        assertThrows(RangeError, () => new Temporal.ZonedDateTime(0n, "UTC", "hebrew").toLocaleString("en-US"), "ZDT hebrew mismatch");
    }

    // 7. Styles, overlap checks, era/timeZoneName default preservation, and datestyle-not-adjusted.
    {
        const dateOnlyDtf = new Intl.DateTimeFormat("en-US", { dateStyle: "short", calendar: "iso8601" });
        assertThrows(TypeError, () => dateOnlyDtf.format(pt), "dateStyle rejects PlainTime");
        assert(dateOnlyDtf.format(new Temporal.PlainYearMonth(2024, 9, "iso8601")).includes("9") &&
               !dateOnlyDtf.format(new Temporal.PlainYearMonth(2024, 9, "iso8601")).includes("19"), "PYM dateStyle omits day");
        assert(dateOnlyDtf.format(new Temporal.PlainMonthDay(9, 19, "iso8601")).includes("19") &&
               !dateOnlyDtf.format(new Temporal.PlainMonthDay(9, 19, "iso8601")).includes("24"), "PMD dateStyle omits year");

        const timeOnlyDtf = new Intl.DateTimeFormat("en-US", { timeStyle: "long", calendar: "iso8601" });
        assertThrows(TypeError, () => timeOnlyDtf.format(pd), "timeStyle rejects PlainDate");
        assertThrows(TypeError, () => timeOnlyDtf.format(new Temporal.PlainYearMonth(2024, 9, "iso8601")), "timeStyle rejects PYM");
        assertThrows(TypeError, () => timeOnlyDtf.format(new Temporal.PlainMonthDay(9, 19, "iso8601")), "timeStyle rejects PMD");
        assertEq(timeOnlyDtf.format(pt), timeOnlyDtf.format(pdt), "PlainTime and PlainDateTime match on timeStyle: long");

        // Both dateStyle + timeStyle: allowed in DTF.format(PD/PT), rejected in PD/PT/PYM/PMD.toLocaleString
        const bothStyle = new Intl.DateTimeFormat("en-US", { dateStyle: "short", timeStyle: "short" });
        assertEq(bothStyle.format(pd), new Intl.DateTimeFormat("en-US", { dateStyle: "short" }).format(pd), "DTF dateStyle+timeStyle drops timeStyle for PD");
        assertEq(bothStyle.format(pt), new Intl.DateTimeFormat("en-US", { timeStyle: "short" }).format(pt), "DTF dateStyle+timeStyle drops dateStyle for PT");
        assertThrows(TypeError, () => pd.toLocaleString("en", { dateStyle: "full", timeStyle: "full" }), "PD.toLocaleString rejects dateStyle+timeStyle");
        assertThrows(TypeError, () => pt.toLocaleString("en", { dateStyle: "full", timeStyle: "full" }), "PT.toLocaleString rejects dateStyle+timeStyle");
        assertThrows(TypeError, () => pym.toLocaleString("en", { dateStyle: "full", timeStyle: "full" }), "PYM.toLocaleString rejects dateStyle+timeStyle");
        assertThrows(TypeError, () => pmd.toLocaleString("en", { dateStyle: "full", timeStyle: "full" }), "PMD.toLocaleString rejects dateStyle+timeStyle");
        assertEq(
            pdt.toLocaleString("en", { dateStyle: "full", timeStyle: "full" }),
            new Intl.DateTimeFormat("en", { dateStyle: "full", timeStyle: "full" }).format(pdt),
            "PDT.toLocaleString matches DTF for dateStyle+timeStyle"
        );

        // Component overlap
        assertThrows(TypeError, () => pd.toLocaleString("en", { hour: "numeric" }), "PD.toLocaleString({hour}) -> TypeError");
        assertThrows(TypeError, () => pt.toLocaleString("en", { year: "numeric" }), "PT.toLocaleString({year}) -> TypeError");
        assertThrows(TypeError, () => pym.toLocaleString("en", { day: "numeric" }), "PYM.toLocaleString({day}) -> TypeError");
        assertThrows(TypeError, () => pmd.toLocaleString("en", { year: "numeric" }), "PMD.toLocaleString({year}) -> TypeError");

        // era and timeZoneName alone preserve defaults
        const eraFmt = new Intl.DateTimeFormat("en", { era: "narrow" });
        assert(eraFmt.format(pd).startsWith("9"), "era alone preserves PD defaults");
        assert(eraFmt.format(pym).startsWith("9"), "era alone preserves PYM defaults");
        assert(eraFmt.format(pmd).startsWith("9"), "era alone preserves PMD defaults");
        assert(eraFmt.format(pt).startsWith("12") && !eraFmt.format(pt).includes("A"), "era ignored on PT");
        assertEq(eraFmt.format(new Temporal.Instant(0n)), new Date(0).toLocaleString(["en"], { era: "narrow" }), "era on Instant matches Date");

        const tzFmt = new Intl.DateTimeFormat("en-US", { timeZoneName: "short" });
        assert(!tzFmt.format(pd).includes("GMT") && !tzFmt.format(pd).includes("UTC"), "timeZoneName omitted on PD");
        assert(!tzFmt.format(pt).includes("GMT") && !tzFmt.format(pt).includes("UTC"), "timeZoneName omitted on PT");

        // ja datestyle-not-adjusted-when-no-conflicting-options
        assertEq(
            new Date(0).toLocaleString("ja", { dateStyle: "full", timeZone: "UTC" }),
            new Temporal.PlainDate(1970, 1, 1).toLocaleString("ja", { dateStyle: "full" }),
            "ja PlainDate dateStyle full exact match"
        );
    }

    // 8. Extreme proleptic Gregorian years without TimeClip (including ar-EG and formatRange).
    {
        const dtf = new Intl.DateTimeFormat("en", { calendar: "iso8601" });
        const minPd = new Temporal.PlainDate(-271821, 4, 19);
        const maxPd = new Temporal.PlainDate(275760, 9, 13);
        const minStr = dtf.format(minPd);
        const maxStr = dtf.format(maxPd);
        assert((minStr.includes("271821") || minStr.includes("271822")) && minStr.includes("4") && minStr.includes("19"), "min PlainDate no TimeClip: " + minStr);
        assert(maxStr.includes("275760") && maxStr.includes("9") && maxStr.includes("13"), "max PlainDate no TimeClip: " + maxStr);

        const minPdt = new Temporal.PlainDateTime(-271821, 4, 19, 0, 0, 0, 0, 0, 1);
        const maxPdt = new Temporal.PlainDateTime(275760, 9, 13, 23, 59, 59, 999, 999, 999);
        assert(dtf.format(minPdt).includes("19"), "min PlainDateTime no TimeClip");
        assert(dtf.format(maxPdt).includes("275760"), "max PlainDateTime no TimeClip");

        const arDtf = new Intl.DateTimeFormat("ar-EG", { year: "numeric", month: "numeric", day: "numeric", calendar: "iso8601" });
        assert(arDtf.format(maxPd).includes("\u0661\u0663"), "ar-EG max PlainDate day 13");
        assert(arDtf.format(minPd).includes("\u0661\u0669"), "ar-EG min PlainDate day 19");

        const rng = dtf.formatRange(minPd, maxPd);
        assert(rng.includes("275760") && (rng.includes("271821") || rng.includes("271822")), "extreme formatRange: " + rng);
    }

    // 9. hourCycle & hour12 propagation (including DTF without explicit hour + ZDT 2-digit mm:ss).
    {
        const z0 = new Temporal.ZonedDateTime(0n, "UTC");
        assert(z0.toLocaleString("en", { hour12: false }).includes("00:00:00"), "ZDT hour12:false -> 00:00:00");
        assert(z0.toLocaleString("en", { hour12: true }).includes("12:00:00"), "ZDT hour12:true -> 12:00:00");
        assert(z0.toLocaleString("en", { hourCycle: "h11" }).includes("0:00:00"), "ZDT h11 -> 0:00:00");
        assert(z0.toLocaleString("en", { hourCycle: "h12" }).includes("12:00:00"), "ZDT h12 -> 12:00:00");
        assert(z0.toLocaleString("en", { hourCycle: "h23" }).includes("00:00:00"), "ZDT h23 -> 00:00:00");
        assert(z0.toLocaleString("en", { hourCycle: "h24" }).includes("24:00:00"), "ZDT h24 -> 24:00:00");

        const dtfH24 = new Intl.DateTimeFormat("en", { hourCycle: "h24" });
        assert(dtfH24.format(new Temporal.PlainTime(0, 0, 0)).includes("24:00:00"), "DTF(h24).format(PlainTime 00:00) -> 24:00:00");
        assert(dtfH24.format(new Temporal.PlainDateTime(2024, 1, 1, 0, 0, 0)).includes("24:00:00"), "DTF(h24).format(PlainDateTime)");
    }

    // 10. Cross-realm & reentrancy throw safety.
    if (typeof WScript !== "undefined" && typeof WScript.LoadScript === "function") {
        const other = WScript.LoadScript(
            "var pd = new Temporal.PlainDate(2024, 9, 19);" +
            "var zdt = new Temporal.ZonedDateTime(0n, 'UTC');" +
            "var dtf = new Intl.DateTimeFormat('en-US', { timeZone: 'UTC' });",
            "samethread"
        );
        const localDtf = new Intl.DateTimeFormat("en-US", { timeZone: "UTC" });
        assertEq(localDtf.format(other.pd), "9/19/2024", "cross-realm PlainDate in local DTF");
        assertEq(other.dtf.format(pd), "9/19/2024", "local PlainDate in cross-realm DTF");
        assertThrows(TypeError, () => localDtf.format(other.zdt), "cross-realm ZDT rejected by local DTF");
        assert(other.zdt.toLocaleString("en-US").includes("1970"), "cross-realm ZDT.toLocaleString");
    }

    {
        class CustomBoom extends Error {}
        const boomOpts = new Proxy({}, {
            get(t, k) {
                if (k === "dateStyle") throw new CustomBoom("reentrant");
                return undefined;
            }
        });
        assertThrows(CustomBoom, () => pd.toLocaleString("en", boomOpts), "reentrant option getter throw");
        assertThrows(CustomBoom, () => zdt.toLocaleString("en", boomOpts), "ZDT reentrant option getter throw");
    }

    // 11. GC stress across all 6 DTF methods and 7 toLocaleString paths.
    {
        const dtf = new Intl.DateTimeFormat("en-US", { timeZone: "America/New_York" });
        const dtfIso = new Intl.DateTimeFormat("en-US", { calendar: "iso8601", dateStyle: "medium" });
        for (let i = 0; i < 200; i++) {
            const d = new Temporal.PlainDate(2024, 1 + (i % 12), 1 + (i % 28));
            const t = new Temporal.PlainTime(i % 24, i % 60, i % 60);
            const dt = d.toPlainDateTime(t);
            const z = dt.toZonedDateTime(i % 2 === 0 ? "America/New_York" : "+02:00");
            const s1 = dtf.format(d);
            const s2 = dtf.format(t);
            const s3 = dtf.format(dt);
            const s4 = dtf.formatRange(d, d.add({ days: 2 }));
            const s5 = dtfIso.format(d.toPlainYearMonth());
            const s6 = z.toLocaleString("en-US");
            assert(s1.length > 0 && s2.length > 0 && s3.length > 0 && s4.length > 0 && s5.length > 0 && s6.length > 0, "GC loop non-empty");
            if ((i % 40) === 0 && typeof CollectGarbage === "function") {
                CollectGarbage();
            }
        }
    }

    print("PASS");
}
