//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

function assertEqual(actual, expected, msg) {
    if (actual !== expected) {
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

// 1. Global Temporal and Temporal.Now descriptors
const temporalDesc = Object.getOwnPropertyDescriptor(globalThis, "Temporal");
assertEqual(typeof Temporal, "object", "typeof Temporal");
assertEqual(temporalDesc.writable, true, "Temporal.writable");
assertEqual(temporalDesc.enumerable, false, "Temporal.enumerable");
assertEqual(temporalDesc.configurable, true, "Temporal.configurable");
assertEqual(Temporal[Symbol.toStringTag], "Temporal", "Temporal toStringTag");
assertEqual(Object.keys(Temporal).length, 0, "Temporal has no enumerable own keys");

const nowDesc = Object.getOwnPropertyDescriptor(Temporal, "Now");
assertEqual(typeof Temporal.Now, "object", "typeof Temporal.Now");
assertEqual(nowDesc.writable, true, "Temporal.Now.writable");
assertEqual(nowDesc.enumerable, false, "Temporal.Now.enumerable");
assertEqual(nowDesc.configurable, true, "Temporal.Now.configurable");
assertEqual(Temporal.Now[Symbol.toStringTag], "Temporal.Now", "Temporal.Now toStringTag");

const tzId = Temporal.Now.timeZoneId();
assertEqual(typeof tzId, "string", "Temporal.Now.timeZoneId returns string");
assertEqual(tzId.length > 0, true, "Temporal.Now.timeZoneId non-empty");

const nowBeforeMs = Date.now();
const nowInst = Temporal.Now.instant();
const nowAfterMs = Date.now();
assertEqual(nowInst instanceof Temporal.Instant, true, "Temporal.Now.instant instanceof");
assertEqual(nowInst.epochMilliseconds >= nowBeforeMs - 5000, true, "now >= before");
assertEqual(nowInst.epochMilliseconds <= nowAfterMs + 5000, true, "now <= after");
assertThrows(TypeError, () => new Temporal.Now.instant(), "Temporal.Now.instant not constructible");
assertThrows(TypeError, () => new Temporal.Now.timeZoneId(), "Temporal.Now.timeZoneId not constructible");

// 2. Date.prototype.toTemporalInstant
const dtiDesc = Object.getOwnPropertyDescriptor(Date.prototype, "toTemporalInstant");
assertEqual(dtiDesc.writable, true, "toTemporalInstant writable");
assertEqual(dtiDesc.enumerable, false, "toTemporalInstant enumerable");
assertEqual(dtiDesc.configurable, true, "toTemporalInstant configurable");
assertEqual(Date.prototype.toTemporalInstant.name, "toTemporalInstant", "toTemporalInstant name");
assertEqual(Date.prototype.toTemporalInstant.length, 0, "toTemporalInstant length");
assertThrows(TypeError, () => new Date.prototype.toTemporalInstant(), "toTemporalInstant not constructible");

assertEqual(new Date(0).toTemporalInstant().epochNanoseconds, 0n, "Date(0)");
assertEqual(new Date(123456789).toTemporalInstant().epochNanoseconds, 123456789000000n, "Date(+)");
assertEqual(new Date(-123456789).toTemporalInstant().epochNanoseconds, -123456789000000n, "Date(-)");
assertEqual(new Date(8.64e15).toTemporalInstant().epochNanoseconds, 8640000000000000000000n, "Date(max)");
assertEqual(new Date(-8.64e15).toTemporalInstant().epochNanoseconds, -8640000000000000000000n, "Date(min)");
assertThrows(RangeError, () => new Date(NaN).toTemporalInstant(), "Date(NaN) RangeError");
assertThrows(TypeError, () => Date.prototype.toTemporalInstant.call({}), "non-Date receiver");
assertThrows(TypeError, () => Date.prototype.toTemporalInstant.call(null), "null receiver");

// 3. Temporal.Instant constructor, bounds, subclassing
assertThrows(TypeError, () => Temporal.Instant(0n), "Instant requires new");
assertEqual(new Temporal.Instant(0n).epochNanoseconds, 0n, "Instant(0n)");
assertEqual(new Temporal.Instant("1000").epochNanoseconds, 1000n, "Instant string ToBigInt");
assertEqual(new Temporal.Instant(8640000000000000000000n).epochMilliseconds, 8.64e15, "Instant max");
assertEqual(new Temporal.Instant(-8640000000000000000000n).epochMilliseconds, -8.64e15, "Instant min");
assertThrows(RangeError, () => new Temporal.Instant(8640000000000000000001n), "Instant > max");
assertThrows(RangeError, () => new Temporal.Instant(-8640000000000000000001n), "Instant < min");
assertThrows(RangeError, () => new Temporal.Instant(2n ** 128n), "Instant 2^128");
assertThrows(RangeError, () => new Temporal.Instant(-(2n ** 128n)), "Instant -2^128");
assertThrows(TypeError, () => new Temporal.Instant(0), "Instant rejects Number");

class CustomInstant extends Temporal.Instant {}
const sub = new CustomInstant(42n);
assertEqual(sub instanceof CustomInstant, true, "subclass instanceof CustomInstant");
assertEqual(sub instanceof Temporal.Instant, true, "subclass instanceof Instant");
assertEqual(sub.epochNanoseconds, 42n, "subclass epochNanoseconds");

// 4. epochMilliseconds floor semantics
assertEqual(new Temporal.Instant(-1n).epochMilliseconds, -1, "floor(-1ns / 1e6) == -1");
assertEqual(new Temporal.Instant(-1000000n).epochMilliseconds, -1, "floor(-1ms) == -1");
assertEqual(new Temporal.Instant(-1000001n).epochMilliseconds, -2, "floor(-1000001ns) == -2");
assertEqual(new Temporal.Instant(999999n).epochMilliseconds, 0, "floor(999999ns) == 0");

// 5. Static methods: from, fromEpochMilliseconds, fromEpochNanoseconds, compare
assertEqual(Temporal.Instant.from("1970-01-01T00:00Z").epochNanoseconds, 0n, "from Z");
assertEqual(Temporal.Instant.from("1970-01-01T00:00:00.123456789Z").epochNanoseconds, 123456789n, "from frac");
assertEqual(Temporal.Instant.from("1970-01-01T00:19:32.37+00:19:32.37").epochNanoseconds, 0n, "from sub-minute offset");
assertEqual(Temporal.Instant.from("1970-01-01T00:00:60Z").epochNanoseconds, 59000000000n, "from leap second");
assertEqual(Temporal.Instant.from("1970-01-01 00:00+00:00[UTC][u-ca=iso8601]").epochNanoseconds, 0n, "from annotations");
assertEqual(Temporal.Instant.from({ toString() { return "1970-01-01T00:00:01Z"; } }).epochNanoseconds, 1000000000n, "from object toString");
assertThrows(RangeError, () => Temporal.Instant.from("1970-01-01Z"), "date without time");
assertThrows(RangeError, () => Temporal.Instant.from("-000000-01-01T00:00Z"), "-000000 rejected");
assertThrows(RangeError, () => Temporal.Instant.from("1976-11-18T15:23:30.12\u221202:00"), "U+2212 rejected");
assertThrows(RangeError, () => Temporal.Instant.from("1970-01-01T00:00Z[!unknown=value]"), "critical unknown annotation");
assertThrows(RangeError, () => Temporal.Instant.from("1970-01-01T00:00Z[u-ca=iso8601][!u-ca=iso8601]"), "multiple critical calendar");
assertThrows(RangeError, () => Temporal.Instant.from("2021-08-19T17:30-07:00:01[-07:00:01]"), "sub-minute offset in tz annotation");
assertThrows(TypeError, () => Temporal.Instant.from(123), "from number");
assertThrows(TypeError, () => Temporal.Instant.from(Temporal.Instant.prototype), "from prototype");

assertEqual(Temporal.Instant.fromEpochMilliseconds(500).epochNanoseconds, 500000000n, "fromEpochMilliseconds");
assertThrows(RangeError, () => Temporal.Instant.fromEpochMilliseconds(1.5), "fromEpochMilliseconds non-integer");
assertThrows(RangeError, () => Temporal.Instant.fromEpochMilliseconds(NaN), "fromEpochMilliseconds NaN");
assertEqual(Temporal.Instant.fromEpochNanoseconds(123n).epochNanoseconds, 123n, "fromEpochNanoseconds");
assertEqual(Temporal.Instant.compare("1970-01-01T00:00:00Z", "1970-01-01T00:00:01Z"), -1, "compare <");
assertEqual(Temporal.Instant.compare("1970-01-01T00:00:01Z", "1970-01-01T00:00:01Z"), 0, "compare ==");
assertEqual(Temporal.Instant.compare("1970-01-01T00:00:02Z", "1970-01-01T00:00:01Z"), 1, "compare >");

// 6. add & subtract + property read order + reentrancy
const base = new Temporal.Instant(0n);
assertEqual(base.add("PT1.03125H").epochNanoseconds, 3712500000000n, "add fractional hours");
assertEqual(base.add("-PT1.03125H").epochNanoseconds, -3712500000000n, "add negative fractional hours");
assertEqual(base.subtract("PT1H2M3.004005006S").epochNanoseconds, -3723004005006n, "subtract duration string");
assertEqual(base.add({ hours: 1, minutes: 2, seconds: 3 }).epochNanoseconds, 3723000000000n, "add bag");
assertThrows(RangeError, () => base.add({ days: 1 }), "add days rejected");
assertThrows(RangeError, () => base.add({ hours: 1, minutes: -1 }), "add mixed sign rejected");
assertThrows(TypeError, () => base.add({}), "add empty bag rejected");

const readOrder = [];
const durProxy = new Proxy({ hours: 1, nanoseconds: 5 }, {
    get(target, prop) {
        readOrder.push(String(prop));
        maybeGC();
        return target[prop];
    }
});
assertEqual(base.add(durProxy).epochNanoseconds, 3600000000005n, "add proxy result");
assertEqual(
    readOrder.join(","),
    "days,hours,microseconds,milliseconds,minutes,months,nanoseconds,seconds,weeks,years",
    "add alphabetical field read order"
);

// 7. round across all 9 rounding modes on positive AND negative instants
const posHalf = new Temporal.Instant(1500000000n);
const negHalf = new Temporal.Instant(-1500000000n);
const expectedPos = {
    ceil: 2000000000n,
    floor: 1000000000n,
    expand: 2000000000n,
    trunc: 1000000000n,
    halfCeil: 2000000000n,
    halfFloor: 1000000000n,
    halfExpand: 2000000000n,
    halfTrunc: 1000000000n,
    halfEven: 2000000000n
};
const expectedNeg = {
    ceil: -1000000000n,
    floor: -2000000000n,
    expand: -1000000000n,
    trunc: -2000000000n,
    halfCeil: -1000000000n,
    halfFloor: -2000000000n,
    halfExpand: -1000000000n,
    halfTrunc: -2000000000n,
    halfEven: -2000000000n
};
for (const mode of Object.keys(expectedPos)) {
    assertEqual(posHalf.round({ smallestUnit: "second", roundingMode: mode }).epochNanoseconds, expectedPos[mode], "pos round " + mode);
    assertEqual(negHalf.round({ smallestUnit: "second", roundingMode: mode }).epochNanoseconds, expectedNeg[mode], "neg round " + mode);
}
assertEqual(posHalf.round("second").epochNanoseconds, 2000000000n, "round string shorthand");
assertEqual(
    Temporal.Instant.from("2020-01-01T12:00:00Z").round({ smallestUnit: "hour", roundingIncrement: 24 }).toString(),
    "2020-01-02T00:00:00Z",
    "round 24h solar day divisor"
);
assertThrows(RangeError, () => posHalf.round({ smallestUnit: "hour", roundingIncrement: 25 }), "round 25h rejected");
assertThrows(RangeError, () => posHalf.round({ smallestUnit: "day" }), "round day rejected");
assertThrows(TypeError, () => posHalf.round(), "round undefined rejected");

// 8. equals, toString, toLocaleString, toJSON, valueOf
assertEqual(base.equals("1970-01-01T00:00:00Z"), true, "equals true");
assertEqual(base.equals("1970-01-01T00:00:01Z"), false, "equals false");
assertEqual(base.toString(), "1970-01-01T00:00:00Z", "toString default");
assertEqual(base.toString({ timeZone: "UTC" }), "1970-01-01T00:00:00+00:00", "toString UTC");
assertEqual(base.toString({ timeZone: "+05:30" }), "1970-01-01T05:30:00+05:30", "toString +05:30");
assertEqual(base.toString({ timeZone: "-05:00" }), "1969-12-31T19:00:00-05:00", "toString -05:00");
assertEqual(new Temporal.Instant(123400000n).toString(), "1970-01-01T00:00:00.1234Z", "toString auto strips trailing zeros");
assertEqual(new Temporal.Instant(123456789n).toString({ fractionalSecondDigits: 2.9 }), "1970-01-01T00:00:00.12Z", "toString floored fsd");
assertEqual(new Temporal.Instant(123456789n).toString({ smallestUnit: "minute" }), "1970-01-01T00:00Z", "toString minute");
assertEqual(base.toJSON(), "1970-01-01T00:00:00Z", "toJSON");
assertThrows(TypeError, () => base.valueOf(), "valueOf throws TypeError");
assertEqual(typeof base.toLocaleString("en", { timeZone: "UTC" }), "string", "toLocaleString returns string");

if (typeof Intl !== "undefined") {
    assertEqual(base.toString({ timeZone: "America/New_York" }), "1969-12-31T19:00:00-05:00", "IANA America/New_York");
    assertEqual(base.toString({ timeZone: "Africa/Monrovia" }), "1969-12-31T23:15:30-00:45", "IANA Africa/Monrovia sub-minute offset");
    assertEqual(
        Temporal.Instant.from("1880-01-01T00:00:00Z").toString({ timeZone: "America/New_York" }),
        "1879-12-31T19:03:58-04:56",
        "IANA America/New_York 1880 sub-minute offset"
    );
}

// 9. Cross-domain HiddenObjectState receiver safety (Intl <-> Temporal <-> JSON.rawJSON)
const rawJsonObj = JSON.rawJSON("123");
assertThrows(TypeError, () => Temporal.Instant.prototype.toString.call(rawJsonObj), "JSON.rawJSON -> Instant.toString");
assertThrows(TypeError, () => Temporal.Instant.prototype.add.call(rawJsonObj, "PT1S"), "JSON.rawJSON -> Instant.add");

if (typeof Intl !== "undefined") {
    const dtf = new Intl.DateTimeFormat("en", { timeZone: "UTC" });
    const collator = new Intl.Collator("en");
    const locale = new Intl.Locale("en-US");

    assertThrows(TypeError, () => Temporal.Instant.prototype.toString.call(dtf), "Intl.DateTimeFormat -> Instant.toString");
    assertThrows(TypeError, () => Temporal.Instant.prototype.round.call(collator, "second"), "Intl.Collator -> Instant.round");
    assertThrows(TypeError, () => Object.getOwnPropertyDescriptor(Temporal.Instant.prototype, "epochNanoseconds").get.call(locale), "Intl.Locale -> Instant.epochNanoseconds");

    assertThrows(TypeError, () => Intl.DateTimeFormat.prototype.resolvedOptions.call(base), "Instant -> Intl.DateTimeFormat.resolvedOptions");
    assertThrows(TypeError, () => Intl.Collator.prototype.resolvedOptions.call(base), "Instant -> Intl.Collator.resolvedOptions");
    assertThrows(TypeError, () => Intl.Locale.prototype.toString.call(base), "Instant -> Intl.Locale.toString");
}

// 10. Cross-realm receivers (when WScript.LoadScript is available)
if (typeof WScript !== "undefined" && typeof WScript.LoadScript === "function") {
    const otherRealm = WScript.LoadScript(
        "var otherInstant = new Temporal.Instant(987654321000n); var otherDate = new Date(5000);",
        "samethread"
    );
    assertEqual(Temporal.Instant.prototype.toString.call(otherRealm.otherInstant), "1970-01-01T00:16:27.654321Z", "cross-realm Instant toString");
    assertEqual(Temporal.Instant.prototype.equals.call(otherRealm.otherInstant, "1970-01-01T00:16:27.654321Z"), true, "cross-realm Instant equals");
    assertEqual(Date.prototype.toTemporalInstant.call(otherRealm.otherDate).epochNanoseconds, 5000000000n, "cross-realm Date toTemporalInstant");
}

// 11. Reentrant option getters + GC stress loop
const toStringLog = [];
const reentrantOpts = {
    get fractionalSecondDigits() {
        toStringLog.push("fsd");
        maybeGC();
        return 3;
    },
    get roundingMode() {
        toStringLog.push("rm");
        maybeGC();
        return "halfExpand";
    },
    get smallestUnit() {
        toStringLog.push("su");
        maybeGC();
        return undefined;
    },
    get timeZone() {
        toStringLog.push("tz");
        maybeGC();
        return "+02:00";
    }
};
assertEqual(
    new Temporal.Instant(123456789n).toString(reentrantOpts),
    "1970-01-01T02:00:00.123+02:00",
    "reentrant toString result"
);
assertEqual(toStringLog.join(","), "fsd,rm,su,tz", "toString alphabetical option order");

// Verify toString reads timeZone before rejecting disallowed unit (e.g. "month")
const unitValidationLog = [];
assertThrows(RangeError, () => base.toString({
    get fractionalSecondDigits() { unitValidationLog.push("fsd"); return "auto"; },
    get roundingMode() { unitValidationLog.push("rm"); return "expand"; },
    get smallestUnit() { unitValidationLog.push("su"); return "month"; },
    get timeZone() { unitValidationLog.push("tz"); return 123; }
}), "toString date unit RangeError after reading timeZone");
assertEqual(unitValidationLog.join(","), "fsd,rm,su,tz", "toString reads all options before unit validation");

let acc = 0n;
for (let i = 0; i < 2000; ++i) {
    const inst = new Temporal.Instant(BigInt(i) * 1000000n);
    const shifted = inst.add({ milliseconds: 1 });
    acc += shifted.epochNanoseconds;
    if ((i & 255) === 0) {
        maybeGC();
    }
}
assertEqual(acc, 2001000000000n, "GC stress loop sum");

print("PASS");
