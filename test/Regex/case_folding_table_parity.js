//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

// Parity checks for UnifiedRegex::CaseInsensitive::transforms[] across /i, /ui, and /vi.

function assert(cond, msg) {
    if (!cond) {
        throw new Error("Assertion failed: " + msg);
    }
}

function assertEquivClass(members, contextLabel) {
    for (var i = 0; i < members.length; i++) {
        var a = members[i];
        var reU = new RegExp("^" + a + "$", "ui");
        var reV = new RegExp("^" + a + "$", "vi");
        var reClassU = new RegExp("^[" + a + "]$", "ui");
        var reClassV = new RegExp("^[\\q{" + a + "}]$", "vi");
        for (var j = 0; j < members.length; j++) {
            var b = members[j];
            assert(reU.test(b), contextLabel + " /ui literal " + i + "->" + j);
            assert(reV.test(b), contextLabel + " /vi literal " + i + "->" + j);
            assert(reClassU.test(b), contextLabel + " /ui class " + i + "->" + j);
            assert(reClassV.test(b), contextLabel + " /vi \\q " + i + "->" + j);
            assert(/^(.)\1$/ui.test(a + b), contextLabel + " /ui backref " + i + "->" + j);
            assert(/^(.)\1$/vi.test(a + b), contextLabel + " /vi backref " + i + "->" + j);
        }
    }
}

// 1. Cross-plane {U+00DF, U+1E9E, U+1DF95} in /ui and /vi, isolated from /i
assertEquivClass(["\u00DF", "\u1E9E", "\u{1DF95}"], "sharp-s cross-plane");
assert(!/^\u00DF$/i.test("\u1E9E"), "/i must not fold U+00DF to U+1E9E");
assert(!/^\u00DF$/ui.test("ss"), "simple fold must not expand U+00DF to ss");

// 2. BMP CaseFolding overrides: /ui and /vi match; legacy /i keeps UnicodeData isolation
var overrides = [
    ["K", "k", "\u212A", "kelvin"],
    ["S", "s", "\u017F", "long-s"],
    ["\u00C5", "\u00E5", "\u212B", "angstrom"],
    ["\u03A9", "\u03C9", "\u2126", "ohm"]
];
for (var k = 0; k < overrides.length; k++) {
    var entry = overrides[k];
    assertEquivClass([entry[0], entry[1], entry[2]], entry[3]);
    assert(new RegExp("^" + entry[0] + "$", "i").test(entry[1]), "/i ASCII/Latin pair " + entry[3]);
    assert(!new RegExp("^" + entry[0] + "$", "i").test(entry[2]), "/i isolated from CaseFolding override " + entry[3]);
    assert(!new RegExp("^[" + entry[0] + "]$", "i").test(entry[2]), "/i class isolated from CaseFolding override " + entry[3]);
}

// 3. 4-member classes (Greek theta & Cyrillic Te)
assertEquivClass(["\u0398", "\u03B8", "\u03D1", "\u03F4"], "greek-theta-4");
assert(!/^\u0398$/i.test("\u03F4"), "/i must not include U+03F4 in theta class");
assertEquivClass(["\u0422", "\u0442", "\u1C84", "\u1C85"], "cyrillic-te-4");
assertEquivClass(["\u0412", "\u0432", "\u1C80"], "cyrillic-ve-3");
assertEquivClass(["\u1C88", "\uA64A", "\uA64B"], "cyrillic-uk-3");

// 4. Modern Unicode simple case-folding additions (Unicode 9.0 .. 18.0)
assertEquivClass(["\u{1E900}", "\u{1E922}"], "adlam-u9");
assertEquivClass(["\u{104B0}", "\u{104D8}"], "osage-u9");
assertEquivClass(["\u{16E40}", "\u{16E60}"], "medefaidrin-u11");
assertEquivClass(["\u10D0", "\u1C90"], "georgian-mtavruli-u11");
assertEquivClass(["\u{10570}", "\u{10597}"], "vithkuqi-u14");
assertEquivClass(["\u{10D50}", "\u{10D70}"], "garay-u16");
assertEquivClass(["\u{16EA0}", "\u{16EBB}"], "beria-erfe-u17");
assertEquivClass(["\uA7CC", "\uA7CD"], "latin-s-hook-u16");
assertEquivClass(["\u019B", "\uA7DC"], "lambda-stroke-u16");
assertEquivClass(["\u0277", "\uA7DD"], "closed-omega-u18");
assertEquivClass(["\u027C", "\uA7E2"], "r-long-leg-u18");
assertEquivClass(["\u{1DF40}", "\u{1DF41}"], "latin-ext-g-u18-1");
assertEquivClass(["\u{1DF72}", "\u{1DF73}"], "latin-ext-g-u18-2");

// 5. Turkish / full-fold code points must NOT simple-fold
assert(!/^\u0130$/ui.test("i") && !/^\u0130$/ui.test("I"), "U+0130 does not simple-fold");
assert(!/^\u0131$/ui.test("i") && !/^\u0131$/ui.test("I"), "U+0131 does not simple-fold");

// 6. skip=2 alternating range boundaries (U+0100..U+012F and U+A7CC..U+A7DB)
assert(/^\u0100$/i.test("\u0101") && /^\u012E$/i.test("\u012F"), "skip=2 /i endpoints");
assert(!/^\u0101$/i.test("\u0102"), "skip=2 does not bridge adjacent pairs");
assert(/^\uA7CC$/ui.test("\uA7CD") && /^\uA7DA$/ui.test("\uA7DB"), "skip=2 /ui CaseFolding endpoints");
assert(!/^\uA7CD$/ui.test("\uA7CE"), "skip=2 /ui does not bridge adjacent pairs");

print("pass");
