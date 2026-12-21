//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// Focused Wave R2 review-remediation verification for Temporal (Option D1) and Intl I3 (Option A):
// - Cross-realm Intl I3 resolvedOptions(), DurationFormat.formatToParts(), and bound compare/format getters
//   (both A->B and B->A via WScript.LoadScript(..., "samethread")).
// - Chinese M02L->M02 and Hebrew M05L->M06 CalendarDateUntil(largestUnit: "year").
// - Chinese/Dangi CalendarDateUntil(largestUnit: "month") consistency under both default and -intl-.
// - PlainDateTime.until and Duration.round time-rounding day-carry BubblePlainDateDuration.
// - Intl.DurationFormat rejecting deprecated U+2212 minus in ISO duration strings.
// - Hot-path cache correctness and GC stress across DTF Temporal caches, ZDT cachedOffsetNs +
//   ScriptContext 4-entry MRU UCalendar cache, DurationFormat unit/result caches, Chinese/Dangi/
//   Islamic-Umalqura 32-entry LRU cache, ISO fast-path getters, ASCII Collator, and NumberFormat.

function assert(cond, msg) {
    if (!cond) {
        throw new Error("FAIL: " + msg);
    }
}

function assertEq(actual, expected, msg) {
    if (actual !== expected) {
        throw new Error(
            "FAIL: " + msg + " | expected=" + JSON.stringify(expected) + " actual=" + JSON.stringify(actual)
        );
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

// -----------------------------------------------------------------------------
// 1. Chinese M02L -> M02 and Hebrew M05L -> M06 CalendarDateUntil(year)
//    Per ECMA-402 / Test262 2025 Igalia leap-months-{chinese,hebrew}.js:
//    CompareSurpasses checks unconstrained monthCode first (M02L->M02 forward is
//    12 months, not 1 year; Hebrew M05L->M06 backwards is -12 months, not -1 year).
// -----------------------------------------------------------------------------
{
    const c1 = Temporal.PlainDate.from({ calendar: "chinese", year: 2023, monthCode: "M02L", day: 15 });
    const c2 = Temporal.PlainDate.from({ calendar: "chinese", year: 2024, monthCode: "M02", day: 20 });
    assertEq(c1.until(c2, { largestUnit: "year" }).toString(), "P12M5D", "chinese M02L->M02 +5d is 12m5d");
    assert(c1.add(c1.until(c2, { largestUnit: "year" })).equals(c2), "chinese M02L->M02 +5d roundtrip");

    const c3 = Temporal.PlainDate.from({ calendar: "chinese", year: 2024, monthCode: "M02", day: 15 });
    assertEq(c1.until(c3, { largestUnit: "year" }).toString(), "P12M", "chinese M02L->M02 exact is 12m not 1y");

    const cPrev = Temporal.PlainDate.from({ calendar: "chinese", year: 2022, monthCode: "M02", day: 15 });
    assertEq(c1.until(cPrev, { largestUnit: "year" }).toString(), "-P1Y", "chinese M02L->2022 M02 backwards constrains to -1y");

    const h1 = Temporal.PlainDate.from({ calendar: "hebrew", year: 5784, monthCode: "M05L", day: 15 });
    const h2 = Temporal.PlainDate.from({ calendar: "hebrew", year: 5783, monthCode: "M06", day: 10 });
    assertEq(h1.until(h2, { largestUnit: "year" }).toString(), "-P12M5D", "hebrew M05L->M06 backwards is -12m5d");
    assert(h1.add(h1.until(h2, { largestUnit: "year" })).equals(h2), "hebrew M05L->M06 roundtrip");

    const h3 = Temporal.PlainDate.from({ calendar: "hebrew", year: 5783, monthCode: "M06", day: 15 });
    assertEq(h1.until(h3, { largestUnit: "year" }).toString(), "-P12M", "hebrew M05L->M06 exact backwards is -12m not -1y");

    const hNext = Temporal.PlainDate.from({ calendar: "hebrew", year: 5785, monthCode: "M06", day: 15 });
    assertEq(h1.until(hNext, { largestUnit: "year" }).toString(), "P1Y", "hebrew M05L->5785 M06 forward constrains to 1y");
}

// -----------------------------------------------------------------------------
// 2. Chinese/Dangi CalendarDateUntil(largestUnit: "month") under default & -intl-
// -----------------------------------------------------------------------------
{
    for (const cal of ["chinese", "dangi"]) {
        const d1 = Temporal.PlainDate.from({ calendar: cal, year: 1970, month: 1, day: 1 });
        const d2 = Temporal.PlainDate.from({ calendar: cal, year: 1972, month: 1, day: 1 });
        const diff = d1.until(d2, { largestUnit: "month" });
        assertEq(diff.days, 0, cal + " 1970->1972 until(month) zero residual days");
        assert(d1.add(diff).equals(d2), cal + " 1970 + diff === 1972 (consistent under default and -intl-)");
        assertEq(d2.until(d1, { largestUnit: "month" }).months, -diff.months, cal + " symmetric negative month count");
    }
}

// -----------------------------------------------------------------------------
// 3. PlainDateTime.until & Duration.round day-carry BubblePlainDateDuration
// -----------------------------------------------------------------------------
{
    assertEq(
        Temporal.PlainDateTime.from("2020-01-31T00:00").until("2020-02-28T23:30", {
            largestUnit: "month",
            smallestUnit: "hour",
            roundingMode: "ceil"
        }).toString(),
        "P1M",
        "PlainDateTime.until month-end day-carry bubbles to P1M"
    );

    assertEq(
        Temporal.PlainDateTime.from("2020-02-29T00:00").until("2021-02-27T23:30", {
            largestUnit: "year",
            smallestUnit: "hour",
            roundingMode: "ceil"
        }).toString(),
        "P1Y",
        "PlainDateTime.until leap-year day-carry bubbles to P1Y"
    );

    assertEq(
        Temporal.PlainDateTime.from("2020-01-31T00:00").until("2020-02-29T00:00", {
            largestUnit: "month",
            smallestUnit: "hour",
            roundingMode: "ceil"
        }).toString(),
        "P29D",
        "PlainDateTime.until un-carried P29D stays P29D"
    );

    assertEq(
        Temporal.Duration.from("P28DT23H30M").round({
            largestUnit: "month",
            smallestUnit: "hour",
            roundingMode: "ceil",
            relativeTo: "2020-01-31"
        }).toString(),
        "P1M",
        "Duration.round day-carry bubbles to P1M"
    );

    assertEq(
        Temporal.Duration.from("P29D").round({
            largestUnit: "month",
            smallestUnit: "hour",
            roundingMode: "ceil",
            relativeTo: "2020-01-31"
        }).toString(),
        "P29D",
        "Duration.round un-carried P29D stays P29D"
    );

    assertEq(
        Temporal.Duration.from("P11M29DT23H30M").round({
            largestUnit: "year",
            smallestUnit: "hour",
            roundingMode: "ceil",
            relativeTo: "2020-02-29"
        }).toString(),
        "P1Y",
        "Duration.round year-end day-carry bubbles to P1Y"
    );

    assertEq(
        Temporal.Duration.from("P11M30D").round({
            largestUnit: "year",
            smallestUnit: "hour",
            roundingMode: "ceil",
            relativeTo: "2020-02-29"
        }).toString(),
        "P11M30D",
        "Duration.round un-carried P11M30D stays P11M30D"
    );
}

// -----------------------------------------------------------------------------
// 4. Intl I3 fixes & cross-realm safety (when Intl is enabled)
// -----------------------------------------------------------------------------
if (typeof Intl !== "undefined") {
    // 4a. Intl.DurationFormat rejects U+2212 minus in ISO duration strings.
    {
        const df = new Intl.DurationFormat("en");
        assertEq(df.format("-PT1H"), "-1 hr", "DurationFormat accepts ASCII minus");
        assertThrows(RangeError, () => df.format("\u2212PT1H"), "DurationFormat rejects U+2212 minus");
        assertThrows(RangeError, () => df.formatToParts("\u2212PT1H"), "DurationFormat.formatToParts rejects U+2212");
    }

    // 4b. Cross-realm resolvedOptions(), DurationFormat.formatToParts(), and bound getters (A->B & B->A).
    if (typeof WScript !== "undefined" && typeof WScript.LoadScript === "function") {
        const realmB = WScript.LoadScript(
            "var makeColl = function() { return new Intl.Collator('en-US', { sensitivity: 'base' }); };\n" +
            "var makePR = function() { return new Intl.PluralRules('en-US', { type: 'ordinal' }); };\n" +
            "var makeNF = function() { return new Intl.NumberFormat('en-US', { style: 'currency', currency: 'USD' }); };\n" +
            "var makeDTF = function() { return new Intl.DateTimeFormat('en-US', { dateStyle: 'medium', timeStyle: 'short', timeZone: 'UTC' }); };\n" +
            "var makeDF = function() { return new Intl.DurationFormat('en-US', { style: 'digital' }); };\n" +
            "var resolvedFromB = function(ctorName, obj) { return Intl[ctorName].prototype.resolvedOptions.call(obj); };\n" +
            "var dfPartsFromB = function(obj, dur) { return Intl.DurationFormat.prototype.formatToParts.call(obj, dur); };\n" +
            "var getCompareFromB = function(obj) { return Object.getOwnPropertyDescriptor(Intl.Collator.prototype, 'compare').get.call(obj); };\n" +
            "var getNfFormatFromB = function(obj) { return Object.getOwnPropertyDescriptor(Intl.NumberFormat.prototype, 'format').get.call(obj); };\n" +
            "var getDtfFormatFromB = function(obj) { return Object.getOwnPropertyDescriptor(Intl.DateTimeFormat.prototype, 'format').get.call(obj); };\n",
            "samethread"
        );

        // Realm A objects accessed from Realm B (resolvedOptions + formatToParts).
        const collA = new Intl.Collator("en-US", { sensitivity: "base" });
        const prA = new Intl.PluralRules("en-US", { type: "ordinal" });
        const nfA = new Intl.NumberFormat("en-US", { style: "currency", currency: "USD" });
        const dtfA = new Intl.DateTimeFormat("en-US", { dateStyle: "medium", timeStyle: "short", timeZone: "UTC" });
        const dfA = new Intl.DurationFormat("en-US", { style: "digital" });

        assertEq(realmB.resolvedFromB("Collator", collA).locale, "en-US", "cross-realm Collator.resolvedOptions");
        assertEq(realmB.resolvedFromB("PluralRules", prA).type, "ordinal", "cross-realm PluralRules.resolvedOptions");
        assertEq(realmB.resolvedFromB("NumberFormat", nfA).currency, "USD", "cross-realm NumberFormat.resolvedOptions");
        assertEq(realmB.resolvedFromB("DateTimeFormat", dtfA).timeZone, "UTC", "cross-realm DateTimeFormat.resolvedOptions");
        assertEq(realmB.resolvedFromB("DurationFormat", dfA).style, "digital", "cross-realm DurationFormat.resolvedOptions");

        const partsB = realmB.dfPartsFromB(dfA, { hours: 1, minutes: 2, seconds: 3 });
        assert(Array.isArray(partsB) && partsB.length >= 5, "cross-realm DurationFormat.formatToParts");
        assert(partsB.some(p => p.type === "literal" && p.value === ":"), "cross-realm digital timeSeparator part");

        // Realm B objects accessed from Realm A.
        assertEq(Intl.Collator.prototype.resolvedOptions.call(realmB.makeColl()).locale, "en-US", "B->A Collator.resolvedOptions");
        assertEq(Intl.PluralRules.prototype.resolvedOptions.call(realmB.makePR()).type, "ordinal", "B->A PluralRules.resolvedOptions");
        assertEq(Intl.NumberFormat.prototype.resolvedOptions.call(realmB.makeNF()).currency, "USD", "B->A NumberFormat.resolvedOptions");
        assertEq(Intl.DateTimeFormat.prototype.resolvedOptions.call(realmB.makeDTF()).timeZone, "UTC", "B->A DateTimeFormat.resolvedOptions");
        assertEq(Intl.DurationFormat.prototype.resolvedOptions.call(realmB.makeDF()).style, "digital", "B->A DurationFormat.resolvedOptions");
        const partsA = Intl.DurationFormat.prototype.formatToParts.call(realmB.makeDF(), { hours: 1, minutes: 2, seconds: 3 });
        assert(partsA.some(p => p.type === "literal" && p.value === ":"), "B->A DurationFormat.formatToParts");

        // Bound getter cross-realm A->B (cached in A first, then fetched via B).
        const cmpA1 = collA.compare;
        const cmpB1 = realmB.getCompareFromB(collA);
        assertEq(cmpA1("a", "b"), -1, "A->B collA.compare in A");
        assertEq(cmpB1("a", "b"), -1, "A->B collA.compare via B");

        const nfFmtA1 = nfA.format;
        const nfFmtB1 = realmB.getNfFormatFromB(nfA);
        assertEq(nfFmtA1(42), nfFmtB1(42), "A->B nfA.format");

        const dtfFmtA1 = dtfA.format;
        const dtfFmtB1 = realmB.getDtfFormatFromB(dtfA);
        assertEq(dtfFmtA1(0), dtfFmtB1(0), "A->B dtfA.format");

        // Bound getter cross-realm B->A (cached in B first on A's instance, then fetched via A).
        const collA2 = new Intl.Collator("en-US");
        const nfA2 = new Intl.NumberFormat("en-US");
        const dtfA2 = new Intl.DateTimeFormat("en-US", { timeZone: "UTC" });

        const cmpB2 = realmB.getCompareFromB(collA2);
        const cmpA2 = Object.getOwnPropertyDescriptor(Intl.Collator.prototype, "compare").get.call(collA2);
        assertEq(cmpB2("x", "y"), -1, "B->A collA2.compare via B");
        assertEq(cmpA2("x", "y"), -1, "B->A collA2.compare back in A");

        const nfFmtB2 = realmB.getNfFormatFromB(nfA2);
        const nfFmtA2 = Object.getOwnPropertyDescriptor(Intl.NumberFormat.prototype, "format").get.call(nfA2);
        assertEq(nfFmtB2(1234.5), nfFmtA2(1234.5), "B->A nfA2.format");

        const dtfFmtB2 = realmB.getDtfFormatFromB(dtfA2);
        const dtfFmtA2 = Object.getOwnPropertyDescriptor(Intl.DateTimeFormat.prototype, "format").get.call(dtfA2);
        assertEq(dtfFmtB2(0), dtfFmtA2(0), "B->A dtfA2.format");
    }

    // -------------------------------------------------------------------------
    // 5. Cache stress & correctness loops (safe under -CollectGarbage)
    // -------------------------------------------------------------------------

    // 5a. Intl.DateTimeFormat Temporal cache + timezone preservation across interleaving.
    {
        const dtfDefault = new Intl.DateTimeFormat("en-US", { timeZone: "America/New_York" });
        const dtfExplicit = new Intl.DateTimeFormat("en-US", {
            year: "numeric",
            month: "short",
            day: "2-digit",
            hour: "2-digit",
            minute: "2-digit",
            timeZone: "America/New_York",
            timeZoneName: "short"
        });
        const dtfStyle = new Intl.DateTimeFormat("en-US", {
            dateStyle: "medium",
            timeStyle: "short",
            timeZone: "America/New_York"
        });
        const dtfTimeOnly = new Intl.DateTimeFormat("en-US", { timeStyle: "short", timeZone: "UTC" });

        const inst1 = Temporal.Instant.from("2024-07-15T18:30:00Z");
        const inst2 = Temporal.Instant.from("2024-07-16T18:30:00Z");
        const date1 = new Date("2024-07-15T18:30:00Z");
        const pd1 = Temporal.PlainDate.from("2024-07-15");
        const pd2 = Temporal.PlainDate.from("2024-07-20");
        const pt1 = Temporal.PlainTime.from("14:30:15");
        const pt2 = Temporal.PlainTime.from("16:45:00");
        const pdt1 = Temporal.PlainDateTime.from("2024-07-15T14:30:15");
        const pdt2 = Temporal.PlainDateTime.from("2024-07-16T16:45:00");
        const pym1 = Temporal.PlainYearMonth.from({ year: 2024, month: 7, calendar: "gregory" });
        const pym2 = Temporal.PlainYearMonth.from({ year: 2024, month: 9, calendar: "gregory" });
        const pmd1 = Temporal.PlainMonthDay.from({ monthCode: "M07", day: 15, calendar: "gregory" });
        const pmd2 = Temporal.PlainMonthDay.from({ monthCode: "M07", day: 20, calendar: "gregory" });

        const refDate = dtfExplicit.format(date1);
        const refInst = dtfExplicit.format(inst1);
        assertEq(refInst, refDate, "DTF explicit Instant matches Date");

        const refStyleDate = dtfStyle.format(date1);
        const refStyleInst = dtfStyle.format(inst1);
        assertEq(refStyleInst, refStyleDate, "DTF style Instant matches Date");

        const refDefInst = dtfDefault.format(inst1);
        const refDefPd = dtfDefault.format(pd1);
        const refDefPt = dtfDefault.format(pt1);
        const refDefPdt = dtfDefault.format(pdt1);
        const refDefPym = dtfDefault.format(pym1);
        const refDefPmd = dtfDefault.format(pmd1);
        const refDefRangePd = dtfDefault.formatRange(pd1, pd2);
        const refExpRangeInst = dtfExplicit.formatRange(inst1, inst2);

        for (let i = 0; i < 64; ++i) {
            assertEq(dtfDefault.format(pdt1), refDefPdt, "cached DTF default PDT #" + i);
            assertEq(dtfDefault.format(inst1), refDefInst, "cached DTF default Instant after PDT #" + i);
            assertEq(dtfDefault.format(pd1), refDefPd, "cached DTF default PD #" + i);
            assertEq(dtfDefault.format(pt1), refDefPt, "cached DTF default PT #" + i);
            assertEq(dtfDefault.format(pym1), refDefPym, "cached DTF default PYM #" + i);
            assertEq(dtfDefault.format(pmd1), refDefPmd, "cached DTF default PMD #" + i);
            assertEq(dtfDefault.formatRange(pd1, pd2), refDefRangePd, "cached DTF range PD #" + i);
            assert(dtfDefault.formatRangeToParts(pt1, pt2).length > 0, "cached DTF rangeToParts PT #" + i);
            assert(dtfDefault.formatRangeToParts(pdt1, pdt2).length > 0, "cached DTF rangeToParts PDT #" + i);
            assert(dtfDefault.formatRangeToParts(pym1, pym2).length > 0, "cached DTF rangeToParts PYM #" + i);
            assert(dtfDefault.formatRangeToParts(pmd1, pmd2).length > 0, "cached DTF rangeToParts PMD #" + i);

            // Verify timezone is preserved after formatting PlainDateTime.
            assertEq(dtfExplicit.format(pdt1).indexOf("EDT"), -1, "PDT strips timeZoneName");
            assertEq(dtfExplicit.format(date1), refDate, "Date preserves NY tz after PDT #" + i);
            assertEq(dtfExplicit.format(inst1), refInst, "Instant reuses main formatter #" + i);
            assertEq(dtfExplicit.formatRange(inst1, inst2), refExpRangeInst, "Instant reuses main rangeFormatter #" + i);
            assertEq(dtfStyle.format(inst1), refStyleInst, "Style Instant reuses main formatter #" + i);
            assertEq(dtfStyle.format(date1), refStyleDate, "Style Date preserves NY tz #" + i);
            assertThrows(TypeError, () => dtfTimeOnly.format(pd1), "timeStyle-only rejects PlainDate cleanly #" + i);
        }
    }

    // 5b. Intl.DurationFormat unit/result caches (positive, negative, zero, digital, fractional).
    {
        const dfShort = new Intl.DurationFormat("en", { style: "short" });
        const dfDigital = new Intl.DurationFormat("en", { style: "digital", fractionalDigits: 3 });

        const posRef = dfShort.format({ hours: 1, minutes: 2, seconds: 3 });
        const negRef = dfShort.format({ hours: -1, minutes: -2, seconds: -3 });
        const digRef = dfDigital.format({ hours: -2, minutes: -5, seconds: -9, milliseconds: -40 });

        assertEq(posRef, "1 hr, 2 min, 3 sec", "DurationFormat positive");
        assertEq(negRef, "-1 hr, 2 min, 3 sec", "DurationFormat negative suppresses inner signs");

        for (let i = 0; i < 64; ++i) {
            assertEq(dfShort.format({ hours: 1, minutes: 2, seconds: 3 }), posRef, "cached DF pos #" + i);
            assertEq(dfShort.format({ hours: -1, minutes: -2, seconds: -3 }), negRef, "cached DF neg #" + i);
            assertEq(dfShort.format({ minutes: -5, seconds: -10 }), "-5 min, 10 sec", "cached DF neg shifted lead #" + i);
            assertEq(dfDigital.format({ hours: -2, minutes: -5, seconds: -9, milliseconds: -40 }), digRef, "cached DF digital #" + i);
            const parts = dfDigital.formatToParts({ hours: 1, minutes: 2, seconds: 3, milliseconds: 500 });
            assert(parts.some(p => p.type === "fraction" && p.value === "500"), "cached DF parts #" + i);
        }
    }

    // 5c. Intl.Collator ASCII fast-path vs NFC non-ASCII + Intl.NumberFormat cached result.
    {
        const coll = new Intl.Collator("en");
        const nf = new Intl.NumberFormat("en-US", { minimumFractionDigits: 2 });
        for (let i = 0; i < 64; ++i) {
            assertEq(coll.compare("apple", "banana"), -1, "ASCII collator less #" + i);
            assertEq(coll.compare("hello", "hello"), 0, "ASCII collator eq #" + i);
            assertEq(coll.compare("zebra", "apple"), 1, "ASCII collator greater #" + i);
            assertEq(coll.compare("e\u0301", "\u00e9"), 0, "NFC non-ASCII collator eq #" + i);
            assertEq(nf.format(1234.5), "1,234.50", "cached NF format #" + i);
            const np = nf.formatToParts(1234.5);
            assertEq(np.map(p => p.value).join(""), "1,234.50", "cached NF formatToParts #" + i);
        }
    }

    // 5d. Temporal.ZonedDateTime cachedOffsetNs + 4-entry MRU ScriptContext UCalendar cache (>4 zones -> eviction).
    {
        const zones = [
            "America/New_York",
            "Europe/London",
            "Asia/Tokyo",
            "Australia/Sydney",
            "America/Los_Angeles",
            "Pacific/Auckland"
        ];
        const zdts = zones.map(z => Temporal.ZonedDateTime.from("2024-07-15T12:00:00[" + z + "]"));
        for (let iter = 0; iter < 32; ++iter) {
            for (let z = 0; z < zdts.length; ++z) {
                const item = zdts[z];
                assertEq(item.year, 2024, "ZDT cached year " + zones[z]);
                assertEq(item.month, 7, "ZDT cached month " + zones[z]);
                assertEq(item.day, 15, "ZDT cached day " + zones[z]);
                assertEq(item.hour, 12, "ZDT cached hour " + zones[z]);
                assertEq(item.timeZoneId, zones[z], "ZDT tzId " + zones[z]);
                assert(item.toString().indexOf("[" + zones[z] + "]") > 0, "ZDT cached toString " + zones[z]);
            }
        }
        const ny = Temporal.ZonedDateTime.from("2024-03-10T01:30:00-05:00[America/New_York]");
        assertEq(ny.offset, "-05:00", "ZDT pre-DST offset");
        const nyAfter = ny.add({ hours: 1 });
        assertEq(nyAfter.offset, "-04:00", "ZDT post-DST offset");
        assertEq(nyAfter.hour, 3, "ZDT post-DST wall hour");
        assertEq(ny.until(nyAfter, { largestUnit: "hour" }).hours, 1, "ZDT until across DST");
    }
}

// -----------------------------------------------------------------------------
// 6. Calendar LRU cache eviction (>32 years) & ISO fast-path getters
// -----------------------------------------------------------------------------
{
    for (let y = 1990; y < 2035; ++y) {
        const isoPd = new Temporal.PlainDate(y, 6, 15);
        assertEq(isoPd.year, y, "ISO PlainDate fast-path year");
        assertEq(isoPd.month, 6, "ISO PlainDate fast-path month");
        assertEq(isoPd.day, 15, "ISO PlainDate fast-path day");

        const isoPdt = new Temporal.PlainDateTime(y, 6, 15, 10, 20, 30);
        assertEq(isoPdt.year, y, "ISO PlainDateTime fast-path year");
        assertEq(isoPdt.month, 6, "ISO PlainDateTime fast-path month");
        assertEq(isoPdt.day, 15, "ISO PlainDateTime fast-path day");

        for (const cal of ["chinese", "dangi", "islamic-umalqura"]) {
            const cpd = isoPd.withCalendar(cal);
            const rt = Temporal.PlainDate.from({
                calendar: cal,
                year: cpd.year,
                monthCode: cpd.monthCode,
                day: cpd.day
            });
            assert(rt.equals(cpd), cal + " roundtrip year=" + y);
        }
    }
}

// -----------------------------------------------------------------------------
// 7. Wave 2 audit fixes: H7 (Chinese/Dangi until/add bounds & speed) and
//    M9 (islamic-umalqura negative years < -5000 month-length consistency)
// -----------------------------------------------------------------------------
{
    // H7: Large-span until and out-of-range add must finish fast and stay exact.
    const t0 = Date.now();
    const d1 = Temporal.PlainDate.from("-002000-01-01[u-ca=chinese]");
    const d2 = Temporal.PlainDate.from("+002000-01-01[u-ca=chinese]");
    const u = d1.until(d2, { largestUnit: "months" });
    assertEq(u.toString(), "P49473M3D", "H7 chinese 4000y until");
    assert(Date.now() - t0 < 2000, "H7 chinese 4000y until completes fast");

    const t1 = Date.now();
    assertThrows(
        RangeError,
        () => Temporal.PlainDate.from("2020-01-01[u-ca=chinese]").add({ months: 5000000 }),
        "H7 chinese +5M months RangeError"
    );
    assertThrows(
        RangeError,
        () => Temporal.PlainDate.from("2020-01-01[u-ca=chinese]").add({ months: -5000000 }),
        "H7 chinese -5M months RangeError"
    );
    assertThrows(
        RangeError,
        () => Temporal.PlainDate.from("2020-01-01[u-ca=dangi]").add({ months: 5000000 }),
        "H7 dangi +5M months RangeError"
    );
    assert(Date.now() - t1 < 500, "H7 lunisolar out-of-range add fails fast");

    // H7: add/until round-trip across ICU/Metonic boundary (-50000 and +50000).
    for (const cal of ["chinese", "dangi"]) {
        for (const baseY of [-50005, 49995]) {
            const start = Temporal.PlainDate.from({ calendar: cal, year: baseY, month: 1, day: 1 });
            const end = start.add({ months: 140 });
            const diff = start.until(end, { largestUnit: "months" });
            assertEq(diff.months, 140, "H7 " + cal + " boundary add/until months from " + baseY);
            assertEq(diff.days, 0, "H7 " + cal + " boundary add/until days from " + baseY);
            const back = end.add({ months: -140 });
            assert(back.equals(start), "H7 " + cal + " boundary reverse add from " + baseY);
        }
    }

    // M9: islamic-umalqura year < -5000 daysInMonth matches add({days}) month rollover.
    for (let m = 1; m <= 12; ++m) {
        const d = Temporal.PlainDate.from({ calendar: "islamic-umalqura", year: -6000, month: m, day: 1 });
        const dim = d.daysInMonth;
        assert(dim === 29 || dim === 30, "M9 umalqura -6000 m=" + m + " dim in {29,30}");
        const lastDay = d.add({ days: dim - 1 });
        assertEq(lastDay.month, m, "M9 umalqura -6000 m=" + m + " last day stays in month");
        assertEq(lastDay.day, dim, "M9 umalqura -6000 m=" + m + " last day number");
        const nextFirst = d.add({ days: dim });
        assertEq(nextFirst.day, 1, "M9 umalqura -6000 m=" + m + " rollover day=1");
        assertEq(nextFirst.month, (m % 12) + 1, "M9 umalqura -6000 m=" + m + " rollover month");
    }
}

print("PASS");
