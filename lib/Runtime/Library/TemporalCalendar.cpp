//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#include "RuntimeLibraryPch.h"
#include "Library/TemporalCalendar.h"
#include "Library/TemporalPlainDate.h"
#include "Library/TemporalPlainDateTime.h"
#include "Library/TemporalZonedDateTime.h"
#ifdef INTL_ICU
#include "PlatformAgnostic/ChakraICU.h"
#endif
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>

// Ownership record (doc/memory-management.md section 3):
//
// Resource / creation call:   Call-local ICU4C UCalendar handles (PlatformAgnostic::ICUHelpers::
//                             ScopedUCalendar via ucal_open/ucal_close) under INTL_ICU for the
//                             three non-closed-form calendars (chinese, dangi, islamic-umalqura),
//                             plus call-local ScopedAsciiString scratch buffers.
// Domain / allocator:         ICU library heap (strictly stack-RAII via ScopedUCalendar) and
//                             ScopedAsciiString stack/NoCheckHeapNewArray overflow buffer.
//                             Thirteen calendars (iso8601, gregory, buddhist, roc, japanese,
//                             coptic, ethioaa, ethiopic, hebrew, indian, islamic-civil,
//                             islamic-tbla, persian) are 100% pure C++ closed-form arithmetic
//                             with zero heap or ICU allocations.
// Physical base / release:    ScopedUCalendar closes deterministically in ~ScopedICUObject() on
//                             every normal and error exit path. Process-wide cached atomic
//                             integers hold only immutable epoch calibration scalars (no pointers
//                             or heap allocations).
// Logical / borrowed views:   All JS property reads, coercions, and error checks in
//                             PrepareCalendarFields / ToTemporalCalendarIdentifier complete before
//                             acquiring any ScopedUCalendar. Returned CalendarDateRecord /
//                             IsoDateRecord structs contain only POD values and static ASCII
//                             string literals.
// Owner / transfer point:     No native handle escapes TemporalCalendar.cpp; no GC pointers are
//                             stored in native structures.
// Borrow invalidation:        TryGetCalendarIdFromTemporalObject validates TemporalState via
//                             HiddenObjectState (magic + domain + kind) before reading POD slots.
// Reentrancy:                 PrepareCalendarFields, RejectTemporalLikeObject,
//                             ToTemporalCalendarIdentifier, and GetTemporalCalendarNameOption
//                             execute user JS while holding zero ICU handles or raw GC pointers.
// Thread / context:           Owning ScriptContext thread only; cached epoch calibration atomics
//                             use relaxed memory ordering on idempotent read-only ICU constants.
// Bounds / exhaustion:        All calendar arithmetic uses int64 with Euclidean FloorDiv64/
//                             FloorMod64 to prevent overflow across [-271821-04-19, +275760-09-13].
//                             Chinese/Dangi outside the ICU-supported [-50000, +50000]
//                             range use a bijective Metonic lunisolar fallback avoiding
//                             ICU4C ChineseCalendar::setTimeInMillis range errors above
//                             +50000. U_MEMORY_ALLOCATION_ERROR maps to
//                             JavascriptError::ThrowOutOfMemoryError.
// Tests:                      test/Temporal/temporal_t3_calendar_date.js (under -CollectGarbage,
//                             -intl-, ASan, UBSan, FullJIT) and Test262 built-ins/Temporal +
//                             intl402/Temporal {PlainDate,PlainYearMonth,PlainMonthDay,Duration}.

namespace Js
{
    namespace Temporal
    {
        namespace
        {
            static constexpr int64 kEpochToRd = 719163LL; // RD(1970-01-01) = 719163, RD(0001-01-01) = 1
            static constexpr int64 kMinIsoRd = kMinIsoEpochDays + kEpochToRd;
            static constexpr int64 kMaxIsoRd = kMaxIsoEpochDays + kEpochToRd;
            // ICU's Chinese/Dangi astronomical calendar is valid far beyond the
            // original +/-5000 cutoff (verified through +/-50000 on ICU 74-79);
            // only use the Metonic fallback outside that supported range or if
            // an ICU call actually fails.
            static constexpr int32 kLunisolarIcuMinYear = -50000;
            static constexpr int32 kLunisolarIcuMaxYear = 50000;

            inline int64 FloorDiv64(int64 a, int64 b)
            {
                Assert(b > 0);
                int64 q = a / b;
                int64 r = a % b;
                if (r < 0)
                {
                    --q;
                }
                return q;
            }

            inline int64 FloorMod64(int64 a, int64 b)
            {
                Assert(b > 0);
                int64 r = a % b;
                if (r < 0)
                {
                    r += b;
                }
                return r;
            }

            inline int64 IsoToRd(int32 year, int32 month, int32 day)
            {
                return IsoDateToEpochDays(year, month, day) + kEpochToRd;
            }

            inline IsoDateRecord RdToIso(int64 rd)
            {
                int32 y = 0;
                int32 m = 0;
                int32 d = 0;
                EpochDaysToIsoDate(rd - kEpochToRd, &y, &m, &d);
                IsoDateRecord rec;
                rec.year = y;
                rec.month = static_cast<uint8>(m);
                rec.day = static_cast<uint8>(d);
                return rec;
            }

            inline bool IsAsciiDigit(char ch)
            {
                return ch >= '0' && ch <= '9';
            }

            inline bool IsAsciiAlpha(char ch)
            {
                return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z');
            }

            inline bool IsAsciiLower(char ch)
            {
                return ch >= 'a' && ch <= 'z';
            }

            inline bool IsAsciiAlnum(char ch)
            {
                return IsAsciiAlpha(ch) || IsAsciiDigit(ch);
            }

            inline char ToAsciiLower(char ch)
            {
                return (ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch + ('a' - 'A')) : ch;
            }

            bool AsciiEqualsIgnoreCase(const char* a, size_t aLen, const char* b, size_t bLen)
            {
                if (aLen != bLen)
                {
                    return false;
                }
                for (size_t i = 0; i < aLen; ++i)
                {
                    if (ToAsciiLower(a[i]) != ToAsciiLower(b[i]))
                    {
                        return false;
                    }
                }
                return true;
            }

            bool AsciiEqualsExact(const char* a, const char* b)
            {
                return strcmp(a, b) == 0;
            }

            bool ParseExactDigits(const char* s, size_t len, size_t pos, size_t count, int32* outVal)
            {
                if (pos + count > len)
                {
                    return false;
                }
                int32 v = 0;
                for (size_t i = 0; i < count; ++i)
                {
                    char ch = s[pos + i];
                    if (!IsAsciiDigit(ch))
                    {
                        return false;
                    }
                    v = v * 10 + (ch - '0');
                }
                *outVal = v;
                return true;
            }

            bool IsValidTzLeadingChar(char ch)
            {
                return IsAsciiAlpha(ch) || ch == '.' || ch == '_';
            }

            bool IsValidTzChar(char ch)
            {
                return IsAsciiAlnum(ch) || ch == '.' || ch == '_' || ch == '+' || ch == '-';
            }

            bool IsValidTimeZoneIANAName(const char* s, size_t len)
            {
                if (s == nullptr || len == 0)
                {
                    return false;
                }
                size_t pos = 0;
                while (pos < len)
                {
                    size_t compStart = pos;
                    if (!IsValidTzLeadingChar(s[pos]))
                    {
                        return false;
                    }
                    ++pos;
                    while (pos < len && s[pos] != '/')
                    {
                        if (!IsValidTzChar(s[pos]))
                        {
                            return false;
                        }
                        ++pos;
                    }
                    size_t compLen = pos - compStart;
                    if ((compLen == 1 && s[compStart] == '.') ||
                        (compLen == 2 && s[compStart] == '.' && s[compStart + 1] == '.'))
                    {
                        return false;
                    }
                    if (pos < len)
                    {
                        ++pos;
                        if (pos == len)
                        {
                            return false;
                        }
                    }
                }
                return true;
            }

            bool IsValidAnnotationKey(const char* s, size_t len)
            {
                if (len == 0 || !(IsAsciiLower(s[0]) || s[0] == '_'))
                {
                    return false;
                }
                for (size_t i = 1; i < len; ++i)
                {
                    char ch = s[i];
                    if (!(IsAsciiLower(ch) || IsAsciiDigit(ch) || ch == '_' || ch == '-'))
                    {
                        return false;
                    }
                }
                return true;
            }

            bool IsValidAnnotationValue(const char* s, size_t len)
            {
                if (len == 0)
                {
                    return false;
                }
                size_t pos = 0;
                while (pos < len)
                {
                    size_t start = pos;
                    while (pos < len && s[pos] != '-')
                    {
                        if (!IsAsciiAlnum(s[pos]))
                        {
                            return false;
                        }
                        ++pos;
                    }
                    if (pos == start)
                    {
                        return false;
                    }
                    if (pos < len)
                    {
                        ++pos;
                        if (pos == len)
                        {
                            return false;
                        }
                    }
                }
                return true;
            }

            bool ParseRfc9557Annotations(const char* str, size_t len, size_t& pos, ParsedISODateTime* outParsed)
            {
                bool seenKeyValueAnnotation = false;
                int calendarCount = 0;
                bool anyCalendarCritical = false;

                while (pos < len && str[pos] == '[')
                {
                    ++pos;
                    bool critical = false;
                    if (pos < len && str[pos] == '!')
                    {
                        critical = true;
                        ++pos;
                    }

                    size_t contentStart = pos;
                    size_t eqPos = static_cast<size_t>(-1);
                    while (pos < len && str[pos] != ']')
                    {
                        if (str[pos] == '[' || str[pos] == '!')
                        {
                            return false;
                        }
                        if (str[pos] == '=' && eqPos == static_cast<size_t>(-1))
                        {
                            eqPos = pos;
                        }
                        ++pos;
                    }
                    if (pos >= len || str[pos] != ']')
                    {
                        return false;
                    }
                    size_t contentEnd = pos;
                    ++pos; // consume ']'

                    if (eqPos == static_cast<size_t>(-1))
                    {
                        if (outParsed->hasTimeZoneAnnotation || seenKeyValueAnnotation)
                        {
                            return false;
                        }
                        const char* tzPtr = str + contentStart;
                        size_t tzLen = contentEnd - contentStart;
                        if (tzLen == 0 || tzLen >= sizeof(outParsed->timeZoneAnnotation))
                        {
                            return false;
                        }

                        Int128 tzOffsetNs = 0;
                        bool tzHadSubMinute = false;
                        if (ParseUtcOffsetNanoseconds(tzPtr, tzLen, false, &tzOffsetNs, &tzHadSubMinute))
                        {
                            outParsed->hasTimeZoneAnnotation = true;
                            outParsed->timeZoneAnnotationIsOffset = true;
                            js_memcpy_s(outParsed->timeZoneAnnotation, sizeof(outParsed->timeZoneAnnotation), tzPtr, tzLen);
                            outParsed->timeZoneAnnotation[tzLen] = '\0';
                        }
                        else if (IsValidTimeZoneIANAName(tzPtr, tzLen))
                        {
                            outParsed->hasTimeZoneAnnotation = true;
                            outParsed->timeZoneAnnotationIsOffset = false;
                            js_memcpy_s(outParsed->timeZoneAnnotation, sizeof(outParsed->timeZoneAnnotation), tzPtr, tzLen);
                            outParsed->timeZoneAnnotation[tzLen] = '\0';
                        }
                        else
                        {
                            return false;
                        }
                    }
                    else
                    {
                        seenKeyValueAnnotation = true;
                        const char* keyPtr = str + contentStart;
                        size_t keyLen = eqPos - contentStart;
                        const char* valPtr = str + eqPos + 1;
                        size_t valLen = contentEnd - (eqPos + 1);

                        if (!IsValidAnnotationKey(keyPtr, keyLen) || !IsValidAnnotationValue(valPtr, valLen))
                        {
                            return false;
                        }

                        if (keyLen == 4 && memcmp(keyPtr, "u-ca", 4) == 0)
                        {
                            if (critical)
                            {
                                anyCalendarCritical = true;
                            }
                            if (calendarCount == 0)
                            {
                                if (valLen >= sizeof(outParsed->calendarAnnotation))
                                {
                                    return false;
                                }
                                outParsed->hasCalendarAnnotation = true;
                                js_memcpy_s(outParsed->calendarAnnotation, sizeof(outParsed->calendarAnnotation), valPtr, valLen);
                                outParsed->calendarAnnotation[valLen] = '\0';
                            }
                            ++calendarCount;
                            if (calendarCount > 1 && anyCalendarCritical)
                            {
                                return false;
                            }
                        }
                        else if (critical)
                        {
                            return false;
                        }
                    }
                }

                return pos == len;
            }

            void FormatIsoYearToBuf(int32 year, char* buf, size_t cap, size_t& pos)
            {
                if (year >= 0 && year <= 9999)
                {
                    int written = snprintf(buf + pos, cap - pos, "%04d", year);
                    if (written > 0)
                    {
                        pos += static_cast<size_t>(written);
                    }
                }
                else
                {
                    char sign = (year < 0) ? '-' : '+';
                    int64 absY = (year < 0) ? -static_cast<int64>(year) : static_cast<int64>(year);
                    int written = snprintf(buf + pos, cap - pos, "%c%06lld", sign, static_cast<long long>(absY));
                    if (written > 0)
                    {
                        pos += static_cast<size_t>(written);
                    }
                }
            }

            void AppendCalendarAnnotation(
                TemporalCalendarId cal,
                CalendarDisplayMode mode,
                char* buf,
                size_t cap,
                size_t& pos)
            {
                if (mode == CalendarDisplayMode::Never)
                {
                    return;
                }
                if (mode == CalendarDisplayMode::Auto && cal == TemporalCalendarId::Iso8601)
                {
                    return;
                }
                const char* prefix = (mode == CalendarDisplayMode::Critical) ? "[!u-ca=" : "[u-ca=";
                int written = snprintf(buf + pos, cap - pos, "%s%s]", prefix, CalendarIdToAscii(cal));
                if (written > 0)
                {
                    pos += static_cast<size_t>(written);
                }
            }

            int32 IsoDayOfYear(int32 year, int32 month, int32 day)
            {
                static const int32 kCumDays[12] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
                int32 doy = kCumDays[month - 1] + day;
                if (month > 2 && IsIsoLeapYear(year))
                {
                    ++doy;
                }
                return doy;
            }

            void ComputeIsoWeekDate(int64 epochDays, int32* outWeekOfYear, int32* outYearOfWeek)
            {
                int32 dow = static_cast<int32>(FloorMod64(epochDays + 3, 7)) + 1;
                int64 thursdayEpoch = epochDays + (4 - dow);
                int32 ty = 0;
                int32 tm = 0;
                int32 td = 0;
                EpochDaysToIsoDate(thursdayEpoch, &ty, &tm, &td);
                int64 jan1Epoch = IsoDateToEpochDays(ty, 1, 1);
                *outYearOfWeek = ty;
                *outWeekOfYear = static_cast<int32>((thursdayEpoch - jan1Epoch) / 7 + 1);
            }

            // -----------------------------------------------------------------
            // Pure C++ Closed-Form Non-Gregorian Calendars (8 calendars)
            // -----------------------------------------------------------------

            // 1. Coptic (epoch 1 AM = RD 103605)
            int64 CopticNewYearRd(int64 year)
            {
                return 103605LL + 365LL * (year - 1) + FloorDiv64(year, 4);
            }

            bool CopticIsLeap(int64 year)
            {
                return FloorMod64(year, 4) == 3;
            }

            int32 CopticDaysInMonth(int64 year, int32 month)
            {
                if (month >= 1 && month <= 12)
                {
                    return 30;
                }
                return CopticIsLeap(year) ? 6 : 5;
            }

            // 2. Ethiopic / Ethioaa (epoch 1 AM = RD 2796; Ethioaa year = Ethiopic year + 5500)
            int64 EthiopicNewYearRd(int64 year)
            {
                return 2796LL + 365LL * (year - 1) + FloorDiv64(year, 4);
            }

            // 3. Indian National Calendar (Saka, epoch ISO year 78)
            int64 IndianNewYearRd(int64 year)
            {
                int64 g = year + 78;
                bool leap = (g % 4 == 0) && ((g % 100 != 0) || (g % 400 == 0));
                return IsoToRd(static_cast<int32>(g), 3, leap ? 21 : 22);
            }

            bool IndianIsLeap(int64 year)
            {
                int64 g = year + 78;
                return (g % 4 == 0) && ((g % 100 != 0) || (g % 400 == 0));
            }

            int32 IndianDaysInMonth(int64 year, int32 month)
            {
                if (month == 1)
                {
                    return IndianIsLeap(year) ? 31 : 30;
                }
                if (month >= 2 && month <= 6)
                {
                    return 31;
                }
                return 30;
            }

            // 4. Islamic-civil (epoch 227015) & Islamic-tbla (epoch 227014)
            int64 IslamicTabularNewYearRd(int64 year, int64 epochRd)
            {
                return epochRd + 354LL * (year - 1) + FloorDiv64(3LL + 11LL * year, 30LL);
            }

            bool IslamicTabularIsLeap(int64 year)
            {
                return FloorMod64(11LL * year + 14LL, 30LL) < 11LL;
            }

            int32 IslamicTabularDaysInMonth(int64 year, int32 month)
            {
                if (month == 12)
                {
                    return IslamicTabularIsLeap(year) ? 30 : 29;
                }
                return (month % 2 == 1) ? 30 : 29;
            }

            int32 IslamicTabularDaysBeforeMonth(int32 month)
            {
                return 29 * (month - 1) + (month / 2);
            }

            // 5. Persian (33-year arithmetic cycle matching Iranian authority 1206..1498 AP & ICU4C)
            int64 PersianNewYearRd(int64 year)
            {
                return 226895LL + 365LL * (year - 1) + FloorDiv64(8LL * year + 21LL, 33LL);
            }

            bool PersianIsLeap(int64 year)
            {
                return FloorMod64(25LL * year + 11LL, 33LL) < 8LL;
            }

            int32 PersianDaysInMonth(int64 year, int32 month)
            {
                if (month <= 6)
                {
                    return 31;
                }
                if (month <= 11)
                {
                    return 30;
                }
                return PersianIsLeap(year) ? 30 : 29;
            }

            // 6. Hebrew (Dershowitz-Reingold exact arithmetic, civil year Tishri..Elul)
            bool HebrewIsLeap(int64 year)
            {
                return FloorMod64(7LL * year + 1LL, 19LL) < 7LL;
            }

            int64 HebrewElapsedDays(int64 year)
            {
                int64 months = FloorDiv64(235LL * year - 234LL, 19LL);
                int64 parts = 12084LL + 13753LL * months;
                int64 days = 29LL * months + FloorDiv64(parts, 25920LL);
                if (FloorMod64(3LL * (days + 1LL), 7LL) < 3LL)
                {
                    ++days;
                }
                return days;
            }

            int64 HebrewNewYearRd(int64 year)
            {
                int64 e0 = HebrewElapsedDays(year - 1);
                int64 e1 = HebrewElapsedDays(year);
                int64 e2 = HebrewElapsedDays(year + 1);
                int64 delay = 0;
                if (e2 - e1 == 356)
                {
                    delay = 2;
                }
                else if (e1 - e0 == 382)
                {
                    delay = 1;
                }
                return -1373427LL + e1 + delay;
            }

            int32 HebrewYearLength(int64 year)
            {
                return static_cast<int32>(HebrewNewYearRd(year + 1) - HebrewNewYearRd(year));
            }

            int32 HebrewDaysInOrdinalMonth(int64 year, int32 ordMonth, int32 yearLen)
            {
                bool leap = HebrewIsLeap(year);
                if (ordMonth == 1) return 30;
                if (ordMonth == 2) return (yearLen == 355 || yearLen == 385) ? 30 : 29;
                if (ordMonth == 3) return (yearLen == 353 || yearLen == 383) ? 29 : 30;
                if (ordMonth == 4) return 29;
                if (ordMonth == 5) return 30;
                int32 mAdj = ordMonth;
                if (leap)
                {
                    if (ordMonth == 6) return 30; // M05L (Adar I)
                    mAdj = ordMonth - 1;
                }
                return (mAdj % 2 == 1) ? 30 : 29;
            }

            void HebrewOrdinalToMonthCode(int64 year, int32 ordMonth, int32* outMonthNum, bool* outIsLeap)
            {
                bool leap = HebrewIsLeap(year);
                if (leap)
                {
                    if (ordMonth <= 5)
                    {
                        *outMonthNum = ordMonth;
                        *outIsLeap = false;
                    }
                    else if (ordMonth == 6)
                    {
                        *outMonthNum = 5;
                        *outIsLeap = true;
                    }
                    else
                    {
                        *outMonthNum = ordMonth - 1;
                        *outIsLeap = false;
                    }
                }
                else
                {
                    *outMonthNum = ordMonth;
                    *outIsLeap = false;
                }
            }

            // -----------------------------------------------------------------
            // Lunisolar Metonic Fallback (bijective outside ICU4C [-5000, +5000]
            // and for !INTL_ICU builds)
            // -----------------------------------------------------------------
            // 19-year Metonic cycle:
            //   Leap years at r in {2, 5, 7, 10, 13, 15, 18} (13 months, M06L = 30d, 384d total).
            //   Long common years at r in {0, 4, 9, 14} (355d, except r==0 is 354d when cycle % 5 >= 3).
            //   Other common years: 354d.
            //   5-cycle span = 3*6940 + 2*6939 = 34698 days / 95 yrs = 365.2421 days/yr (< 30d drift / 275k yrs).
            struct LunisolarYearInfo
            {
                int64 year;
                int64 startRd;
                int32 daysInYear;
                int32 monthsInYear;
                int32 leapMonth; // 0 if non-leap, else 1..12
                uint8 monthDays[13];
                uint8 monthCodePacked[13]; // bits 0..6: month number (1..12), bit 7: isLeapMonth
            };

            // Bounded fixed-size thread-local LRU cache for ICU/Metonic year layouts
            // (Chinese, Dangi, IslamicUmalqura). Zero heap allocations, zero mutexes,
            // zero cross-thread races; year layouts are immutable per (calId, year).
            struct CalendarYearInfoCacheEntry
            {
                int64 year;
                TemporalCalendarId calId;
                bool valid;
                uint32 stamp;
                LunisolarYearInfo info;
            };

            constexpr size_t kCalendarYearInfoCacheSize = 32;
            thread_local CalendarYearInfoCacheEntry gCalendarYearInfoCache[kCalendarYearInfoCacheSize] = {};
            thread_local uint32 gCalendarYearInfoCacheClock = 0;

            bool LookupCalendarYearInfoCache(
                TemporalCalendarId calId,
                int64 year,
                LunisolarYearInfo* outInfo)
            {
                for (size_t i = 0; i < kCalendarYearInfoCacheSize; ++i)
                {
                    CalendarYearInfoCacheEntry& e = gCalendarYearInfoCache[i];
                    if (e.valid && e.calId == calId && e.year == year)
                    {
                        uint32 nextClock = ++gCalendarYearInfoCacheClock;
                        if (nextClock == 0)
                        {
                            for (size_t j = 0; j < kCalendarYearInfoCacheSize; ++j)
                            {
                                gCalendarYearInfoCache[j].stamp = 0;
                            }
                            nextClock = ++gCalendarYearInfoCacheClock;
                        }
                        e.stamp = nextClock;
                        *outInfo = e.info;
                        return true;
                    }
                }
                return false;
            }

            void StoreCalendarYearInfoCache(
                TemporalCalendarId calId,
                int64 year,
                const LunisolarYearInfo& info)
            {
                size_t victim = 0;
                uint32 bestStamp = UINT32_MAX;
                for (size_t i = 0; i < kCalendarYearInfoCacheSize; ++i)
                {
                    CalendarYearInfoCacheEntry& e = gCalendarYearInfoCache[i];
                    if (!e.valid || (e.calId == calId && e.year == year))
                    {
                        victim = i;
                        break;
                    }
                    if (e.stamp < bestStamp)
                    {
                        bestStamp = e.stamp;
                        victim = i;
                    }
                }
                uint32 nextClock = ++gCalendarYearInfoCacheClock;
                if (nextClock == 0)
                {
                    for (size_t j = 0; j < kCalendarYearInfoCacheSize; ++j)
                    {
                        gCalendarYearInfoCache[j].stamp = 0;
                    }
                    nextClock = ++gCalendarYearInfoCacheClock;
                }
                CalendarYearInfoCacheEntry& slot = gCalendarYearInfoCache[victim];
                slot.year = year;
                slot.calId = calId;
                slot.valid = true;
                slot.stamp = nextClock;
                slot.info = info;
            }

            bool MetonicIsLeapPos(int32 r)
            {
                return r == 2 || r == 5 || r == 7 || r == 10 || r == 13 || r == 15 || r == 18;
            }

            bool MetonicIsLongCommonPos(int32 r, int64 cycle)
            {
                if (r == 4 || r == 9 || r == 14)
                {
                    return true;
                }
                if (r == 0)
                {
                    return FloorMod64(cycle, 5) < 3;
                }
                return false;
            }

            int32 MetonicYearDays(int64 cycle, int32 r)
            {
                if (MetonicIsLeapPos(r))
                {
                    return 384;
                }
                return MetonicIsLongCommonPos(r, cycle) ? 355 : 354;
            }

            int64 MetonicDaysBeforeCycle(int64 cycle)
            {
                int64 q5 = FloorDiv64(cycle, 5);
                int64 m5 = FloorMod64(cycle, 5);
                int64 extra = (m5 < 3) ? m5 : 3;
                return 6939LL * cycle + 3LL * q5 + extra;
            }

            int64 MetonicStartOffset(int64 offsetYears)
            {
                int64 cycle = FloorDiv64(offsetYears, 19);
                int32 r = static_cast<int32>(FloorMod64(offsetYears, 19));
                int64 d = MetonicDaysBeforeCycle(cycle);
                for (int32 i = 0; i < r; ++i)
                {
                    d += MetonicYearDays(cycle, i);
                }
                return d;
            }

            void BuildMetonicYearInfo(int64 year, int64 anchorYear, int64 anchorRd, LunisolarYearInfo* outInfo)
            {
                int64 offsetYears = year - anchorYear;
                int64 cycle = FloorDiv64(offsetYears, 19);
                int32 r = static_cast<int32>(FloorMod64(offsetYears, 19));
                bool leap = MetonicIsLeapPos(r);
                bool longCommon = !leap && MetonicIsLongCommonPos(r, cycle);

                outInfo->year = year;
                outInfo->startRd = anchorRd + MetonicStartOffset(offsetYears);
                outInfo->monthsInYear = leap ? 13 : 12;
                outInfo->leapMonth = leap ? 6 : 0;
                outInfo->daysInYear = 0;
                for (int32 i = 0; i < outInfo->monthsInYear; ++i)
                {
                    uint8 len = (i % 2 == 0) ? 30 : 29;
                    if (!leap && longCommon && i == 11)
                    {
                        len = 30;
                    }
                    outInfo->monthDays[i] = len;
                    int32 ordM = i + 1;
                    int32 mNum = ordM;
                    bool isLeapM = false;
                    if (leap)
                    {
                        if (ordM == 7)
                        {
                            mNum = 6;
                            isLeapM = true;
                        }
                        else if (ordM > 7)
                        {
                            mNum = ordM - 1;
                        }
                    }
                    outInfo->monthCodePacked[i] = static_cast<uint8>(mNum | (isLeapM ? 0x80u : 0u));
                    outInfo->daysInYear += len;
                }
            }

            void FindMetonicYearForRd(int64 rd, int64 anchorYear, int64 anchorRd, LunisolarYearInfo* outInfo)
            {
                int64 diff = rd - anchorRd;
                int64 estYear = anchorYear + FloorDiv64(diff * 19LL, 6940LL);
                while (anchorRd + MetonicStartOffset((estYear + 1) - anchorYear) <= rd)
                {
                    ++estYear;
                }
                while (anchorRd + MetonicStartOffset(estYear - anchorYear) > rd)
                {
                    --estYear;
                }
                BuildMetonicYearInfo(estYear, anchorYear, anchorRd, outInfo);
            }

            // -----------------------------------------------------------------
            // ICU4C 74+ Bridge for chinese, dangi, islamic-umalqura
            // -----------------------------------------------------------------
#ifdef INTL_ICU
            static std::atomic<int32> gChineseEyOffset(std::numeric_limits<int32>::min());
            static std::atomic<int32> gDangiEyOffset(std::numeric_limits<int32>::min());
            static std::atomic<int64> gChineseLowRd(std::numeric_limits<int64>::min());
            static std::atomic<int64> gChineseHighRd(std::numeric_limits<int64>::min());
            static std::atomic<int64> gDangiLowRd(std::numeric_limits<int64>::min());
            static std::atomic<int64> gDangiHighRd(std::numeric_limits<int64>::min());

            UCalendar* OpenUtcCalendar(const char* localeWithCal, UErrorCode* status, ScriptContext* scriptContext)
            {
                static const UChar kUtcZone[4] = { 'U', 'T', 'C', 0 };
                *status = U_ZERO_ERROR;
                UCalendar* cal = ucal_open(kUtcZone, 3, localeWithCal, UCAL_DEFAULT, status);
                if (*status == U_MEMORY_ALLOCATION_ERROR)
                {
                    if (cal != nullptr)
                    {
                        ucal_close(cal);
                    }
                    JavascriptError::ThrowOutOfMemoryError(scriptContext);
                }
                if (U_FAILURE(*status) || cal == nullptr)
                {
                    if (cal != nullptr)
                    {
                        ucal_close(cal);
                    }
                    return nullptr;
                }
                return cal;
            }

            bool GetLunisolarEyOffset(
                UCalendar* cal,
                TemporalCalendarId calId,
                int32* outOffset,
                ScriptContext* scriptContext)
            {
                std::atomic<int32>& slot = (calId == TemporalCalendarId::Chinese) ? gChineseEyOffset : gDangiEyOffset;
                int32 cached = slot.load(std::memory_order_relaxed);
                if (cached != std::numeric_limits<int32>::min())
                {
                    *outOffset = cached;
                    return true;
                }
                // 1970-06-15 is unconditionally in Chinese/Dangi calendar year 1970.
                // ICU 74.2 returns 1970 + 2637; ICU 78/79+ returns 1970 (+0).
                UErrorCode st = U_ZERO_ERROR;
                double ms1970 = static_cast<double>(IsoDateToEpochDays(1970, 6, 15)) * 86400000.0;
                ucal_setMillis(cal, ms1970, &st);
                int32 ey = ucal_get(cal, UCAL_EXTENDED_YEAR, &st);
                if (st == U_MEMORY_ALLOCATION_ERROR && scriptContext != nullptr)
                {
                    JavascriptError::ThrowOutOfMemoryError(scriptContext);
                }
                if (U_FAILURE(st))
                {
                    return false;
                }
                int32 offset = ey - 1970;
                slot.store(offset, std::memory_order_relaxed);
                *outOffset = offset;
                return true;
            }

            bool IcuLunisolarNewYearRd(
                UCalendar* cal,
                TemporalCalendarId calId,
                int32 year,
                int64* outRd,
                ScriptContext* scriptContext)
            {
                int32 offset = 0;
                if (!GetLunisolarEyOffset(cal, calId, &offset, scriptContext))
                {
                    return false;
                }
                UErrorCode st = U_ZERO_ERROR;
                ucal_clear(cal);
                ucal_set(cal, UCAL_EXTENDED_YEAR, year + offset);
                ucal_set(cal, UCAL_MONTH, 0);
                ucal_set(cal, UCAL_IS_LEAP_MONTH, 0);
                ucal_set(cal, UCAL_DATE, 1);
                double ms = ucal_getMillis(cal, &st);
                if (st == U_MEMORY_ALLOCATION_ERROR && scriptContext != nullptr)
                {
                    JavascriptError::ThrowOutOfMemoryError(scriptContext);
                }
                if (U_FAILURE(st))
                {
                    return false;
                }
                int64 epochDays = static_cast<int64>(std::floor(ms / 86400000.0 + 0.5));
                *outRd = epochDays + kEpochToRd;
                return true;
            }

            bool GetLunisolarIcuBounds(
                TemporalCalendarId calId,
                int64* outLowRd,
                int64* outHighRd,
                ScriptContext* scriptContext)
            {
                std::atomic<int64>& lowSlot = (calId == TemporalCalendarId::Chinese) ? gChineseLowRd : gDangiLowRd;
                std::atomic<int64>& highSlot = (calId == TemporalCalendarId::Chinese) ? gChineseHighRd : gDangiHighRd;
                int64 lo = lowSlot.load(std::memory_order_relaxed);
                int64 hi = highSlot.load(std::memory_order_relaxed);
                if (lo != std::numeric_limits<int64>::min() && hi != std::numeric_limits<int64>::min())
                {
                    *outLowRd = lo;
                    *outHighRd = hi;
                    return true;
                }

                const char* loc = (calId == TemporalCalendarId::Chinese) ? "en@calendar=chinese" : "en@calendar=dangi";
                UErrorCode st = U_ZERO_ERROR;
                PlatformAgnostic::ICUHelpers::ScopedUCalendar cal(OpenUtcCalendar(loc, &st, scriptContext));
                if (static_cast<UCalendar*>(cal) == nullptr)
                {
                    return false;
                }
                if (!IcuLunisolarNewYearRd(cal, calId, kLunisolarIcuMinYear, &lo, scriptContext) ||
                    !IcuLunisolarNewYearRd(cal, calId, kLunisolarIcuMaxYear + 1, &hi, scriptContext))
                {
                    return false;
                }
                lowSlot.store(lo, std::memory_order_relaxed);
                highSlot.store(hi, std::memory_order_relaxed);
                *outLowRd = lo;
                *outHighRd = hi;
                return true;
            }

            bool QueryIcuLunisolarYearInfo(
                UCalendar* cal,
                TemporalCalendarId calId,
                int32 year,
                LunisolarYearInfo* outInfo,
                ScriptContext* scriptContext)
            {
                int32 offset = 0;
                if (!GetLunisolarEyOffset(cal, calId, &offset, scriptContext))
                {
                    return false;
                }
                UErrorCode st = U_ZERO_ERROR;
                ucal_clear(cal);
                ucal_set(cal, UCAL_EXTENDED_YEAR, year + offset);
                ucal_set(cal, UCAL_MONTH, 0);
                ucal_set(cal, UCAL_IS_LEAP_MONTH, 0);
                ucal_set(cal, UCAL_DATE, 1);
                double ms0 = ucal_getMillis(cal, &st);
                if (st == U_MEMORY_ALLOCATION_ERROR && scriptContext != nullptr)
                {
                    JavascriptError::ThrowOutOfMemoryError(scriptContext);
                }
                if (U_FAILURE(st))
                {
                    return false;
                }
                int32 diy = ucal_getLimit(cal, UCAL_DAY_OF_YEAR, UCAL_ACTUAL_MAXIMUM, &st);
                if (st == U_MEMORY_ALLOCATION_ERROR && scriptContext != nullptr)
                {
                    JavascriptError::ThrowOutOfMemoryError(scriptContext);
                }
                if (U_FAILURE(st) || diy < 300 || diy > 400)
                {
                    return false;
                }

                outInfo->year = year;
                outInfo->startRd = static_cast<int64>(std::floor(ms0 / 86400000.0 + 0.5)) + kEpochToRd;
                outInfo->daysInYear = diy;
                outInfo->monthsInYear = (diy > 365) ? 13 : 12;
                outInfo->leapMonth = 0;

                // Portable ICU 74.2+ / Windows ICU month stepping: UTC calendar has no DST, so
                // advancing by `dim` days in milliseconds lands on day 1 of the next ordinal month
                // without referencing @draft ICU 73 UCAL_ORDINAL_MONTH (and avoids ICU's
                // UCAL_ORDINAL_MONTH=12 wrap bug in M11L/M12L years such as Chinese/Dangi 2033).
                double curMs = ms0;
                for (int32 ord = 0; ord < outInfo->monthsInYear; ++ord)
                {
                    st = U_ZERO_ERROR;
                    if (ord > 0)
                    {
                        ucal_setMillis(cal, curMs, &st);
                    }
                    int32 dim = ucal_getLimit(cal, UCAL_DATE, UCAL_ACTUAL_MAXIMUM, &st);
                    int32 isLeapM = ucal_get(cal, UCAL_IS_LEAP_MONTH, &st);
                    int32 mNum = ucal_get(cal, UCAL_MONTH, &st) + 1;
                    if (st == U_MEMORY_ALLOCATION_ERROR && scriptContext != nullptr)
                    {
                        JavascriptError::ThrowOutOfMemoryError(scriptContext);
                    }
                    if (U_FAILURE(st) || dim < 29 || dim > 30 || mNum < 1 || mNum > 12)
                    {
                        return false;
                    }
                    outInfo->monthDays[ord] = static_cast<uint8>(dim);
                    outInfo->monthCodePacked[ord] = static_cast<uint8>(mNum | ((isLeapM != 0) ? 0x80u : 0u));
                    if (isLeapM != 0)
                    {
                        outInfo->leapMonth = mNum;
                    }
                    curMs += static_cast<double>(dim) * 86400000.0;
                }
                return true;
            }

            // Lightweight month-count query for Chinese/Dangi using an already-open
            // UCalendar handle (avoids per-year ucal_open/ucal_close and 12-month walk).
            // Returns 12 or 13 on success, or -1 if ICU cannot answer for `year`.
            int32 IcuLunisolarMonthsInYear(
                UCalendar* cal,
                TemporalCalendarId calId,
                int32 year,
                int32 eyOffset,
                ScriptContext* scriptContext)
            {
                LunisolarYearInfo cached;
                if (LookupCalendarYearInfoCache(calId, year, &cached))
                {
                    return cached.monthsInYear;
                }
                UErrorCode st = U_ZERO_ERROR;
                ucal_clear(cal);
                ucal_set(cal, UCAL_EXTENDED_YEAR, year + eyOffset);
                ucal_set(cal, UCAL_MONTH, 0);
                ucal_set(cal, UCAL_IS_LEAP_MONTH, 0);
                ucal_set(cal, UCAL_DATE, 1);
                int32 diy = ucal_getLimit(cal, UCAL_DAY_OF_YEAR, UCAL_ACTUAL_MAXIMUM, &st);
                if (st == U_MEMORY_ALLOCATION_ERROR && scriptContext != nullptr)
                {
                    JavascriptError::ThrowOutOfMemoryError(scriptContext);
                }
                if (U_FAILURE(st) || diy < 300 || diy > 400)
                {
                    return -1;
                }
                return (diy > 365) ? 13 : 12;
            }

            int64 CountIcuLunisolarMonthsInRange(
                TemporalCalendarId calId,
                int64 startYear,
                int64 endYear,
                ScriptContext* scriptContext)
            {
                if (startYear >= endYear)
                {
                    return 0;
                }
                const char* loc = (calId == TemporalCalendarId::Chinese)
                    ? "en@calendar=chinese"
                    : "en@calendar=dangi";
                UErrorCode st = U_ZERO_ERROR;
                PlatformAgnostic::ICUHelpers::ScopedUCalendar cal(OpenUtcCalendar(loc, &st, scriptContext));
                int32 eyOffset = 0;
                const bool haveCal = (static_cast<UCalendar*>(cal) != nullptr) &&
                    GetLunisolarEyOffset(cal, calId, &eyOffset, scriptContext);
                int64 total = 0;
                for (int64 y = startYear; y < endYear; ++y)
                {
                    int32 miy = haveCal
                        ? IcuLunisolarMonthsInYear(cal, calId, static_cast<int32>(y), eyOffset, scriptContext)
                        : -1;
                    if (miy < 0)
                    {
                        LunisolarYearInfo info;
                        BuildMetonicYearInfo(y, 1970, IsoToRd(1970, 2, 6), &info);
                        miy = info.monthsInYear;
                    }
                    total += miy;
                }
                return total;
            }

            bool GetIslamicUmalquraYearInfo(
                int64 year,
                LunisolarYearInfo* outInfo,
                ScriptContext* scriptContext)
            {
                if (year < -300000 || year > 300000)
                {
                    return false;
                }
                if (LookupCalendarYearInfoCache(TemporalCalendarId::IslamicUmalqura, year, outInfo))
                {
                    return true;
                }
                UErrorCode st = U_ZERO_ERROR;
                PlatformAgnostic::ICUHelpers::ScopedUCalendar ucal(
                    OpenUtcCalendar("en@calendar=islamic-umalqura", &st, scriptContext));
                if (static_cast<UCalendar*>(ucal) == nullptr)
                {
                    return false;
                }

                // Derive year/month boundaries from ICU instants rather than
                // ucal_getLimit(UCAL_ACTUAL_MAXIMUM): ICU 79 returns the
                // maximum possible month length (30) for negative Umm al-Qura
                // years, disagreeing with its own ucal_getMillis conversion.
                auto monthStartMs = [&](int64 targetYear, int32 month, double* outMs) -> bool
                {
                    UErrorCode msSt = U_ZERO_ERROR;
                    ucal_clear(ucal);
                    ucal_set(ucal, UCAL_EXTENDED_YEAR, static_cast<int32>(targetYear));
                    ucal_set(ucal, UCAL_MONTH, month);
                    ucal_set(ucal, UCAL_DATE, 1);
                    double ms = ucal_getMillis(ucal, &msSt);
                    if (msSt == U_MEMORY_ALLOCATION_ERROR && scriptContext != nullptr)
                    {
                        JavascriptError::ThrowOutOfMemoryError(scriptContext);
                    }
                    if (U_FAILURE(msSt))
                    {
                        return false;
                    }
                    *outMs = ms;
                    return true;
                };

                double ms0 = 0;
                double nextYearMs0 = 0;
                if (!monthStartMs(year, 0, &ms0) || !monthStartMs(year + 1, 0, &nextYearMs0))
                {
                    return false;
                }
                int64 diy = static_cast<int64>(std::floor((nextYearMs0 - ms0) / 86400000.0 + 0.5));
                if (diy < 353 || diy > 356)
                {
                    return false;
                }

                LunisolarYearInfo info = {};
                info.year = year;
                info.startRd = static_cast<int64>(std::floor(ms0 / 86400000.0 + 0.5)) + kEpochToRd;
                info.daysInYear = static_cast<int32>(diy);
                info.monthsInYear = 12;
                info.leapMonth = 0;

                double monthStart = ms0;
                int32 sumDim = 0;
                for (int32 m = 0; m < 12; ++m)
                {
                    double nextMonthStart = nextYearMs0;
                    if (m < 11 && !monthStartMs(year, m + 1, &nextMonthStart))
                    {
                        return false;
                    }
                    int64 dim64 = static_cast<int64>(std::floor((nextMonthStart - monthStart) / 86400000.0 + 0.5));
                    if (dim64 < 29 || dim64 > 30)
                    {
                        return false;
                    }
                    int32 dim = static_cast<int32>(dim64);
                    info.monthDays[m] = static_cast<uint8>(dim);
                    info.monthCodePacked[m] = static_cast<uint8>(m + 1);
                    sumDim += dim;
                    monthStart = nextMonthStart;
                }
                if (sumDim != info.daysInYear)
                {
                    return false;
                }
                *outInfo = info;
                StoreCalendarYearInfoCache(TemporalCalendarId::IslamicUmalqura, year, *outInfo);
                return true;
            }
#endif // INTL_ICU

            void GetLunisolarYearInfo(
                TemporalCalendarId calId,
                int64 year,
                LunisolarYearInfo* outInfo,
                ScriptContext* scriptContext)
            {
                if (LookupCalendarYearInfoCache(calId, year, outInfo))
                {
                    return;
                }
#ifdef INTL_ICU
                int64 loRd = 0;
                int64 hiRd = 0;
                if (GetLunisolarIcuBounds(calId, &loRd, &hiRd, scriptContext))
                {
                    if (year >= kLunisolarIcuMinYear && year <= kLunisolarIcuMaxYear)
                    {
                        const char* loc = (calId == TemporalCalendarId::Chinese)
                            ? "en@calendar=chinese"
                            : "en@calendar=dangi";
                        UErrorCode st = U_ZERO_ERROR;
                        PlatformAgnostic::ICUHelpers::ScopedUCalendar cal(OpenUtcCalendar(loc, &st, scriptContext));
                        if (static_cast<UCalendar*>(cal) != nullptr &&
                            QueryIcuLunisolarYearInfo(cal, calId, static_cast<int32>(year), outInfo, scriptContext))
                        {
                            StoreCalendarYearInfoCache(calId, year, *outInfo);
                            return;
                        }
                    }
                    else if (year > kLunisolarIcuMaxYear)
                    {
                        BuildMetonicYearInfo(year, kLunisolarIcuMaxYear + 1, hiRd, outInfo);
                        StoreCalendarYearInfoCache(calId, year, *outInfo);
                        return;
                    }
                    else
                    {
                        BuildMetonicYearInfo(year, kLunisolarIcuMinYear, loRd, outInfo);
                        StoreCalendarYearInfoCache(calId, year, *outInfo);
                        return;
                    }
                }
#endif
                // !INTL_ICU fallback anchored to Chinese New Year 1970 (1970-02-06 = RD 719199)
                BuildMetonicYearInfo(year, 1970, IsoToRd(1970, 2, 6), outInfo);
                StoreCalendarYearInfoCache(calId, year, *outInfo);
            }

            // -----------------------------------------------------------------
            // Unified Calendar Projection & Inverse Helpers
            // -----------------------------------------------------------------
            int32 CalendarMonthsInYear(TemporalCalendarId cal, int64 year, ScriptContext* scriptContext)
            {
                switch (cal)
                {
                case TemporalCalendarId::Coptic:
                case TemporalCalendarId::Ethioaa:
                case TemporalCalendarId::Ethiopic:
                    return 13;
                case TemporalCalendarId::Hebrew:
                    return HebrewIsLeap(year) ? 13 : 12;
                case TemporalCalendarId::Chinese:
                case TemporalCalendarId::Dangi:
                {
                    LunisolarYearInfo info;
                    GetLunisolarYearInfo(cal, year, &info, scriptContext);
                    return info.monthsInYear;
                }
                default:
                    return 12;
                }
            }

            int32 CalendarDaysInMonth(TemporalCalendarId cal, int64 year, int32 ordMonth, ScriptContext* scriptContext)
            {
                switch (cal)
                {
                case TemporalCalendarId::Iso8601:
                case TemporalCalendarId::Gregory:
                case TemporalCalendarId::Japanese:
                    return IsoDaysInMonth(static_cast<int32>(year), ordMonth);
                case TemporalCalendarId::Buddhist:
                    return IsoDaysInMonth(static_cast<int32>(year - 543), ordMonth);
                case TemporalCalendarId::Roc:
                    return IsoDaysInMonth(static_cast<int32>(year + 1911), ordMonth);
                case TemporalCalendarId::Coptic:
                case TemporalCalendarId::Ethiopic:
                    return CopticDaysInMonth(year, ordMonth);
                case TemporalCalendarId::Ethioaa:
                    return CopticDaysInMonth(year - 5500, ordMonth);
                case TemporalCalendarId::Indian:
                    return IndianDaysInMonth(year, ordMonth);
                case TemporalCalendarId::IslamicCivil:
                case TemporalCalendarId::IslamicTbla:
                    return IslamicTabularDaysInMonth(year, ordMonth);
                case TemporalCalendarId::Persian:
                    return PersianDaysInMonth(year, ordMonth);
                case TemporalCalendarId::Hebrew:
                    return HebrewDaysInOrdinalMonth(year, ordMonth, HebrewYearLength(year));
                case TemporalCalendarId::IslamicUmalqura:
                {
#ifdef INTL_ICU
                    LunisolarYearInfo umInfo;
                    if (ordMonth >= 1 && ordMonth <= 12 &&
                        GetIslamicUmalquraYearInfo(year, &umInfo, scriptContext))
                    {
                        return umInfo.monthDays[ordMonth - 1];
                    }
                    UErrorCode st = U_ZERO_ERROR;
                    PlatformAgnostic::ICUHelpers::ScopedUCalendar ucal(
                        OpenUtcCalendar("en@calendar=islamic-umalqura", &st, scriptContext));
                    if (static_cast<UCalendar*>(ucal) != nullptr)
                    {
                        // Derive month length from month-start instants rather than
                        // ucal_getLimit(UCAL_ACTUAL_MAXIMUM): ICU 79 returns 30 for
                        // negative Umm al-Qura years, disagreeing with ucal_getMillis.
                        double ms1 = 0.0;
                        double ms2 = 0.0;
                        ucal_clear(ucal);
                        ucal_set(ucal, UCAL_EXTENDED_YEAR, static_cast<int32>(year));
                        ucal_set(ucal, UCAL_MONTH, ordMonth - 1);
                        ucal_set(ucal, UCAL_DATE, 1);
                        st = U_ZERO_ERROR;
                        ms1 = ucal_getMillis(ucal, &st);
                        if (st == U_MEMORY_ALLOCATION_ERROR && scriptContext != nullptr)
                        {
                            JavascriptError::ThrowOutOfMemoryError(scriptContext);
                        }
                        if (U_SUCCESS(st))
                        {
                            const int64 nextYear = (ordMonth == 12) ? (year + 1) : year;
                            const int32 nextMonth = (ordMonth == 12) ? 0 : ordMonth;
                            ucal_clear(ucal);
                            ucal_set(ucal, UCAL_EXTENDED_YEAR, static_cast<int32>(nextYear));
                            ucal_set(ucal, UCAL_MONTH, nextMonth);
                            ucal_set(ucal, UCAL_DATE, 1);
                            st = U_ZERO_ERROR;
                            ms2 = ucal_getMillis(ucal, &st);
                            if (st == U_MEMORY_ALLOCATION_ERROR && scriptContext != nullptr)
                            {
                                JavascriptError::ThrowOutOfMemoryError(scriptContext);
                            }
                            if (U_SUCCESS(st))
                            {
                                int64 dim64 = static_cast<int64>(std::floor((ms2 - ms1) / 86400000.0 + 0.5));
                                if (dim64 >= 29 && dim64 <= 30)
                                {
                                    return static_cast<int32>(dim64);
                                }
                            }
                        }
                    }
#endif
                    return IslamicTabularDaysInMonth(year, ordMonth);
                }
                case TemporalCalendarId::Chinese:
                case TemporalCalendarId::Dangi:
                {
                    LunisolarYearInfo info;
                    GetLunisolarYearInfo(cal, year, &info, scriptContext);
                    if (ordMonth >= 1 && ordMonth <= info.monthsInYear)
                    {
                        return info.monthDays[ordMonth - 1];
                    }
                    return 29;
                }
                }
                return 30;
            }

            // Convert valid (cal, arithmeticYear, ordMonth, day) -> RD (caller guarantees ordMonth & day valid).
            int64 CalendarYmdToRd(
                TemporalCalendarId cal,
                int64 year,
                int32 ordMonth,
                int32 day,
                ScriptContext* scriptContext)
            {
                switch (cal)
                {
                case TemporalCalendarId::Iso8601:
                case TemporalCalendarId::Gregory:
                case TemporalCalendarId::Japanese:
                    return IsoToRd(static_cast<int32>(year), ordMonth, day);
                case TemporalCalendarId::Buddhist:
                    return IsoToRd(static_cast<int32>(year - 543), ordMonth, day);
                case TemporalCalendarId::Roc:
                    return IsoToRd(static_cast<int32>(year + 1911), ordMonth, day);
                case TemporalCalendarId::Coptic:
                    return CopticNewYearRd(year) + 30LL * (ordMonth - 1) + (day - 1);
                case TemporalCalendarId::Ethiopic:
                    return EthiopicNewYearRd(year) + 30LL * (ordMonth - 1) + (day - 1);
                case TemporalCalendarId::Ethioaa:
                    return EthiopicNewYearRd(year - 5500) + 30LL * (ordMonth - 1) + (day - 1);
                case TemporalCalendarId::Indian:
                {
                    int64 rd = IndianNewYearRd(year);
                    for (int32 m = 1; m < ordMonth; ++m)
                    {
                        rd += IndianDaysInMonth(year, m);
                    }
                    return rd + (day - 1);
                }
                case TemporalCalendarId::IslamicCivil:
                    return IslamicTabularNewYearRd(year, 227015LL) + IslamicTabularDaysBeforeMonth(ordMonth) + (day - 1);
                case TemporalCalendarId::IslamicTbla:
                    return IslamicTabularNewYearRd(year, 227014LL) + IslamicTabularDaysBeforeMonth(ordMonth) + (day - 1);
                case TemporalCalendarId::Persian:
                {
                    int64 doy = (ordMonth <= 6)
                        ? 31LL * (ordMonth - 1) + (day - 1)
                        : 186LL + 30LL * (ordMonth - 7) + (day - 1);
                    return PersianNewYearRd(year) + doy;
                }
                case TemporalCalendarId::Hebrew:
                {
                    int64 rd = HebrewNewYearRd(year);
                    int32 yl = HebrewYearLength(year);
                    for (int32 m = 1; m < ordMonth; ++m)
                    {
                        rd += HebrewDaysInOrdinalMonth(year, m, yl);
                    }
                    return rd + (day - 1);
                }
                case TemporalCalendarId::IslamicUmalqura:
                {
#ifdef INTL_ICU
                    LunisolarYearInfo umInfo;
                    if (ordMonth >= 1 && ordMonth <= 12 &&
                        GetIslamicUmalquraYearInfo(year, &umInfo, scriptContext))
                    {
                        int64 rd = umInfo.startRd;
                        for (int32 m = 0; m < ordMonth - 1; ++m)
                        {
                            rd += umInfo.monthDays[m];
                        }
                        return rd + (day - 1);
                    }
                    UErrorCode st = U_ZERO_ERROR;
                    PlatformAgnostic::ICUHelpers::ScopedUCalendar ucal(
                        OpenUtcCalendar("en@calendar=islamic-umalqura", &st, scriptContext));
                    if (static_cast<UCalendar*>(ucal) != nullptr)
                    {
                        ucal_clear(ucal);
                        ucal_set(ucal, UCAL_EXTENDED_YEAR, static_cast<int32>(year));
                        ucal_set(ucal, UCAL_MONTH, ordMonth - 1);
                        ucal_set(ucal, UCAL_DATE, 1);
                        st = U_ZERO_ERROR;
                        double ms = ucal_getMillis(ucal, &st);
                        if (U_SUCCESS(st))
                        {
                            int64 rd1 = static_cast<int64>(std::floor(ms / 86400000.0 + 0.5)) + kEpochToRd;
                            return rd1 + (day - 1);
                        }
                    }
#endif
                    return IslamicTabularNewYearRd(year, 227015LL) + IslamicTabularDaysBeforeMonth(ordMonth) + (day - 1);
                }
                case TemporalCalendarId::Chinese:
                case TemporalCalendarId::Dangi:
                {
                    LunisolarYearInfo info;
                    GetLunisolarYearInfo(cal, year, &info, scriptContext);
                    int64 rd = info.startRd;
                    for (int32 m = 0; m < ordMonth - 1 && m < info.monthsInYear; ++m)
                    {
                        rd += info.monthDays[m];
                    }
                    return rd + (day - 1);
                }
                }
                return kEpochToRd;
            }

            // Validate monthCode for a given calendar (independent of year).
            bool IsValidMonthCodeForCalendar(TemporalCalendarId cal, const ParsedMonthCode& mc)
            {
                if (mc.monthNumber < 1)
                {
                    return false;
                }
                switch (cal)
                {
                case TemporalCalendarId::Coptic:
                case TemporalCalendarId::Ethioaa:
                case TemporalCalendarId::Ethiopic:
                    return !mc.isLeapMonth && mc.monthNumber <= 13;
                case TemporalCalendarId::Hebrew:
                    if (mc.isLeapMonth)
                    {
                        return mc.monthNumber == 5; // M05L only
                    }
                    return mc.monthNumber <= 12;
                case TemporalCalendarId::Chinese:
                case TemporalCalendarId::Dangi:
                    return mc.monthNumber <= 12; // M01..M12 and M01L..M12L
                default:
                    return !mc.isLeapMonth && mc.monthNumber <= 12;
                }
            }

            // Resolve (cal, year, monthCode) -> ordinal month (1..13) respecting overflow.
            // Returns false if invalid/rejected.
            bool ResolveMonthCodeInYear(
                TemporalCalendarId cal,
                int64 year,
                const ParsedMonthCode& mc,
                TemporalOverflow overflow,
                int32* outOrdMonth,
                ScriptContext* scriptContext)
            {
                if (!IsValidMonthCodeForCalendar(cal, mc))
                {
                    return false;
                }
                switch (cal)
                {
                case TemporalCalendarId::Hebrew:
                {
                    bool leap = HebrewIsLeap(year);
                    if (mc.isLeapMonth)
                    {
                        // M05L
                        if (leap)
                        {
                            *outOrdMonth = 6;
                            return true;
                        }
                        if (overflow == TemporalOverflow::Reject)
                        {
                            return false;
                        }
                        // Hebrew M05L (Adar I) constrains to M06 (Adar, ordinal month 6 in common year)!
                        *outOrdMonth = 6;
                        return true;
                    }
                    if (!leap)
                    {
                        *outOrdMonth = mc.monthNumber;
                        return true;
                    }
                    *outOrdMonth = (mc.monthNumber <= 5) ? mc.monthNumber : (mc.monthNumber + 1);
                    return true;
                }
                case TemporalCalendarId::Chinese:
                case TemporalCalendarId::Dangi:
                {
                    LunisolarYearInfo info;
                    GetLunisolarYearInfo(cal, year, &info, scriptContext);
                    if (mc.isLeapMonth)
                    {
                        if (info.leapMonth == mc.monthNumber)
                        {
                            *outOrdMonth = mc.monthNumber + 1;
                            return true;
                        }
                        if (overflow == TemporalOverflow::Reject)
                        {
                            return false;
                        }
                        // Chinese/Dangi MxxL constrains to non-leap Mxx in same year!
                        int32 ord = mc.monthNumber;
                        if (info.leapMonth > 0 && mc.monthNumber > info.leapMonth)
                        {
                            ++ord;
                        }
                        *outOrdMonth = ord;
                        return true;
                    }
                    int32 ord = mc.monthNumber;
                    if (info.leapMonth > 0 && mc.monthNumber > info.leapMonth)
                    {
                        ++ord;
                    }
                    *outOrdMonth = ord;
                    return true;
                }
                default:
                    *outOrdMonth = mc.monthNumber;
                    return true;
                }
            }

            // Convert (cal, era, eraYear) -> arithmetic year. Returns false if era is unknown for cal.
            bool ResolveEraToArithmeticYear(
                TemporalCalendarId cal,
                const char* era,
                double eraYear,
                double* outArithYear)
            {
                switch (cal)
                {
                case TemporalCalendarId::Gregory:
                    if (AsciiEqualsExact(era, "ce") || AsciiEqualsExact(era, "ad"))
                    {
                        *outArithYear = eraYear;
                        return true;
                    }
                    if (AsciiEqualsExact(era, "bce") || AsciiEqualsExact(era, "bc"))
                    {
                        *outArithYear = 1.0 - eraYear;
                        return true;
                    }
                    return false;
                case TemporalCalendarId::Buddhist:
                    if (AsciiEqualsExact(era, "be"))
                    {
                        *outArithYear = eraYear;
                        return true;
                    }
                    return false;
                case TemporalCalendarId::Roc:
                    if (AsciiEqualsExact(era, "roc"))
                    {
                        *outArithYear = eraYear;
                        return true;
                    }
                    if (AsciiEqualsExact(era, "broc"))
                    {
                        *outArithYear = 1.0 - eraYear;
                        return true;
                    }
                    return false;
                case TemporalCalendarId::Japanese:
                    if (AsciiEqualsExact(era, "ce") || AsciiEqualsExact(era, "ad"))
                    {
                        *outArithYear = eraYear;
                        return true;
                    }
                    if (AsciiEqualsExact(era, "bce") || AsciiEqualsExact(era, "bc"))
                    {
                        *outArithYear = 1.0 - eraYear;
                        return true;
                    }
                    if (AsciiEqualsExact(era, "meiji"))
                    {
                        *outArithYear = 1867.0 + eraYear;
                        return true;
                    }
                    if (AsciiEqualsExact(era, "taisho"))
                    {
                        *outArithYear = 1911.0 + eraYear;
                        return true;
                    }
                    if (AsciiEqualsExact(era, "showa"))
                    {
                        *outArithYear = 1925.0 + eraYear;
                        return true;
                    }
                    if (AsciiEqualsExact(era, "heisei"))
                    {
                        *outArithYear = 1988.0 + eraYear;
                        return true;
                    }
                    if (AsciiEqualsExact(era, "reiwa"))
                    {
                        *outArithYear = 2018.0 + eraYear;
                        return true;
                    }
                    return false;
                case TemporalCalendarId::Coptic:
                    if (AsciiEqualsExact(era, "am"))
                    {
                        *outArithYear = eraYear;
                        return true;
                    }
                    return false;
                case TemporalCalendarId::Ethioaa:
                    if (AsciiEqualsExact(era, "aa"))
                    {
                        *outArithYear = eraYear;
                        return true;
                    }
                    return false;
                case TemporalCalendarId::Ethiopic:
                    if (AsciiEqualsExact(era, "am"))
                    {
                        *outArithYear = eraYear;
                        return true;
                    }
                    if (AsciiEqualsExact(era, "aa"))
                    {
                        *outArithYear = eraYear - 5500.0;
                        return true;
                    }
                    return false;
                case TemporalCalendarId::Hebrew:
                    if (AsciiEqualsExact(era, "am"))
                    {
                        *outArithYear = eraYear;
                        return true;
                    }
                    return false;
                case TemporalCalendarId::Indian:
                    if (AsciiEqualsExact(era, "shaka"))
                    {
                        *outArithYear = eraYear;
                        return true;
                    }
                    return false;
                case TemporalCalendarId::Persian:
                    if (AsciiEqualsExact(era, "ap"))
                    {
                        *outArithYear = eraYear;
                        return true;
                    }
                    return false;
                case TemporalCalendarId::IslamicCivil:
                case TemporalCalendarId::IslamicTbla:
                case TemporalCalendarId::IslamicUmalqura:
                    if (AsciiEqualsExact(era, "ah"))
                    {
                        *outArithYear = eraYear;
                        return true;
                    }
                    if (AsciiEqualsExact(era, "bh"))
                    {
                        *outArithYear = 1.0 - eraYear;
                        return true;
                    }
                    return false;
                default:
                    return false;
                }
            }

            void PopulateEraFromCalendarDate(
                TemporalCalendarId cal,
                const IsoDateRecord& iso,
                int32 arithYear,
                CalendarDateRecord* outDate)
            {
                outDate->hasEra = false;
                outDate->era = nullptr;
                outDate->eraYear = 0;

                switch (cal)
                {
                case TemporalCalendarId::Iso8601:
                case TemporalCalendarId::Chinese:
                case TemporalCalendarId::Dangi:
                    break;
                case TemporalCalendarId::Gregory:
                    outDate->hasEra = true;
                    if (arithYear >= 1)
                    {
                        outDate->era = "ce";
                        outDate->eraYear = arithYear;
                    }
                    else
                    {
                        outDate->era = "bce";
                        outDate->eraYear = 1 - arithYear;
                    }
                    break;
                case TemporalCalendarId::Buddhist:
                    outDate->hasEra = true;
                    outDate->era = "be";
                    outDate->eraYear = arithYear;
                    break;
                case TemporalCalendarId::Roc:
                    outDate->hasEra = true;
                    if (arithYear >= 1)
                    {
                        outDate->era = "roc";
                        outDate->eraYear = arithYear;
                    }
                    else
                    {
                        outDate->era = "broc";
                        outDate->eraYear = 1 - arithYear;
                    }
                    break;
                case TemporalCalendarId::Japanese:
                {
                    outDate->hasEra = true;
                    int32 y = iso.year;
                    int32 m = iso.month;
                    int32 d = iso.day;
                    if (y > 2019 || (y == 2019 && m >= 5))
                    {
                        outDate->era = "reiwa";
                        outDate->eraYear = y - 2018;
                    }
                    else if (y > 1989 || (y == 1989 && (m > 1 || d >= 8)))
                    {
                        outDate->era = "heisei";
                        outDate->eraYear = y - 1988;
                    }
                    else if (y > 1926 || (y == 1926 && m == 12 && d >= 25))
                    {
                        outDate->era = "showa";
                        outDate->eraYear = y - 1925;
                    }
                    else if (y > 1912 || (y == 1912 && (m > 7 || (m == 7 && d >= 30))))
                    {
                        outDate->era = "taisho";
                        outDate->eraYear = y - 1911;
                    }
                    else if (y >= 1873)
                    {
                        // ECMA-402 Meiji cutoff is 1873-01-01 (Meiji 6)
                        outDate->era = "meiji";
                        outDate->eraYear = y - 1867;
                    }
                    else if (y >= 1)
                    {
                        outDate->era = "ce";
                        outDate->eraYear = y;
                    }
                    else
                    {
                        outDate->era = "bce";
                        outDate->eraYear = 1 - y;
                    }
                    break;
                }
                case TemporalCalendarId::Coptic:
                    outDate->hasEra = true;
                    outDate->era = "am";
                    outDate->eraYear = arithYear;
                    break;
                case TemporalCalendarId::Ethioaa:
                    outDate->hasEra = true;
                    outDate->era = "aa";
                    outDate->eraYear = arithYear;
                    break;
                case TemporalCalendarId::Ethiopic:
                    outDate->hasEra = true;
                    if (arithYear >= 1)
                    {
                        outDate->era = "am";
                        outDate->eraYear = arithYear;
                    }
                    else
                    {
                        outDate->era = "aa";
                        outDate->eraYear = arithYear + 5500;
                    }
                    break;
                case TemporalCalendarId::Hebrew:
                    outDate->hasEra = true;
                    outDate->era = "am";
                    outDate->eraYear = arithYear;
                    break;
                case TemporalCalendarId::Indian:
                    outDate->hasEra = true;
                    outDate->era = "shaka";
                    outDate->eraYear = arithYear;
                    break;
                case TemporalCalendarId::Persian:
                    outDate->hasEra = true;
                    outDate->era = "ap";
                    outDate->eraYear = arithYear;
                    break;
                case TemporalCalendarId::IslamicCivil:
                case TemporalCalendarId::IslamicTbla:
                case TemporalCalendarId::IslamicUmalqura:
                    outDate->hasEra = true;
                    if (arithYear >= 1)
                    {
                        outDate->era = "ah";
                        outDate->eraYear = arithYear;
                    }
                    else
                    {
                        outDate->era = "bh";
                        outDate->eraYear = 1 - arithYear;
                    }
                    break;
                }
            }

            // Maximum possible day in ANY year for (cal, monthCode) (for PlainMonthDay).
            int32 MaxPossibleDaysForMonthCode(TemporalCalendarId cal, const ParsedMonthCode& mc)
            {
                switch (cal)
                {
                case TemporalCalendarId::Iso8601:
                case TemporalCalendarId::Gregory:
                case TemporalCalendarId::Buddhist:
                case TemporalCalendarId::Roc:
                case TemporalCalendarId::Japanese:
                    return IsoDaysInMonth(1972, mc.monthNumber); // 1972 is leap (M02 = 29)
                case TemporalCalendarId::Coptic:
                case TemporalCalendarId::Ethioaa:
                case TemporalCalendarId::Ethiopic:
                    return (mc.monthNumber <= 12) ? 30 : 6;
                case TemporalCalendarId::Indian:
                    return (mc.monthNumber <= 6) ? 31 : 30; // M01 has 31 in leap year
                case TemporalCalendarId::Persian:
                    return (mc.monthNumber <= 6) ? 31 : 30; // M12 has 30 in leap year
                case TemporalCalendarId::IslamicCivil:
                case TemporalCalendarId::IslamicTbla:
                    if (mc.monthNumber == 12) return 30;
                    return (mc.monthNumber % 2 == 1) ? 30 : 29;
                case TemporalCalendarId::IslamicUmalqura:
                    return 30;
                case TemporalCalendarId::Hebrew:
                    if (mc.isLeapMonth) return 30; // M05L always 30
                    if (mc.monthNumber == 1 || mc.monthNumber == 2 || mc.monthNumber == 3 ||
                        mc.monthNumber == 5 || mc.monthNumber == 7 || mc.monthNumber == 9 || mc.monthNumber == 11)
                    {
                        return 30;
                    }
                    return 29;
                case TemporalCalendarId::Chinese:
                case TemporalCalendarId::Dangi:
                    return 30;
                }
                return 30;
            }

            // Resolve (cal, year, month/monthCode, day) after presence & era checks -> ISO date.
            IsoDateRecord ResolveCalendarYmdToIso(
                TemporalCalendarId cal,
                int64 year,
                bool hasMonth,
                int32 monthInput,
                bool hasMonthCode,
                const ParsedMonthCode& mcInput,
                int32 dayInput,
                TemporalOverflow overflow,
                CalendarResolveType resolveType,
                ScriptContext* scriptContext)
            {
                // Guard arithmetic year well before calendar conversion to prevent int32 overflow.
                // Extreme ISO dates [-271821, +275760] yield calendar years well inside [-300000, +300000].
                if (year < -300000LL || year > 300000LL)
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Date is outside the representable Temporal range"));
                }

                int32 miy = CalendarMonthsInYear(cal, year, scriptContext);
                int32 resolvedOrdMonth = 0;

                if (hasMonthCode)
                {
                    if (!IsValidMonthCodeForCalendar(cal, mcInput))
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("Invalid monthCode for calendar"));
                    }
                    if (!ResolveMonthCodeInYear(cal, year, mcInput, overflow, &resolvedOrdMonth, scriptContext))
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("monthCode does not exist in the specified year"));
                    }
                    if (hasMonth)
                    {
                        // When both month and monthCode are supplied, they must agree strictly
                        // (including rejecting a leap monthCode that does not exist in this year).
                        if (mcInput.isLeapMonth)
                        {
                            int32 strictOrd = 0;
                            if (!ResolveMonthCodeInYear(cal, year, mcInput, TemporalOverflow::Reject, &strictOrd, scriptContext))
                            {
                                ThrowRangeErrorMessage(scriptContext, _u("Conflicting month and monthCode"));
                            }
                            if (monthInput != strictOrd)
                            {
                                ThrowRangeErrorMessage(scriptContext, _u("Conflicting month and monthCode"));
                            }
                        }
                        else if (monthInput != resolvedOrdMonth)
                        {
                            ThrowRangeErrorMessage(scriptContext, _u("Conflicting month and monthCode"));
                        }
                    }
                }
                else
                {
                    if (monthInput < 1)
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("month out of range"));
                    }
                    if (monthInput > miy)
                    {
                        if (overflow == TemporalOverflow::Reject)
                        {
                            ThrowRangeErrorMessage(scriptContext, _u("month out of range"));
                        }
                        resolvedOrdMonth = miy;
                    }
                    else
                    {
                        resolvedOrdMonth = monthInput;
                    }
                }

                int32 dim = CalendarDaysInMonth(cal, year, resolvedOrdMonth, scriptContext);
                int32 resolvedDay = dayInput;
                if (resolvedDay < 1)
                {
                    ThrowRangeErrorMessage(scriptContext, _u("day out of range"));
                }
                if (resolvedDay > dim)
                {
                    if (overflow == TemporalOverflow::Reject)
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("day out of range"));
                    }
                    resolvedDay = dim;
                }

                int64 rd = CalendarYmdToRd(cal, year, resolvedOrdMonth, resolvedDay, scriptContext);
                IsoDateRecord iso = RdToIso(rd);

                if (resolveType == CalendarResolveType::YearMonth)
                {
                    if (!IsIsoYearMonthWithinLimits(iso.year, iso.month))
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("PlainYearMonth is outside the representable range"));
                    }
                }
                else
                {
                    if (!IsIsoDateWithinLimits(iso.year, iso.month, iso.day))
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("Date is outside the representable Temporal range"));
                    }
                }
                return iso;
            }

            // Find latest ISO date <= 1972-12-31 matching (cal, mc, day).
            bool FindLatestRefDateLe1972(
                TemporalCalendarId cal,
                const ParsedMonthCode& mc,
                int32 day,
                IsoDateRecord* outIso,
                ScriptContext* scriptContext)
            {
                const int64 rd1972End = IsoToRd(1972, 12, 31);
                IsoDateRecord endIso = { 1972, 12, 31 };
                CalendarDateRecord endCal;
                CalendarIsoToDate(cal, endIso, &endCal, scriptContext);

                int64 startCalYear = endCal.year;
                // Search up to 80 calendar years backwards (covers all Hebrew/Islamic/Chinese/Dangi regular months)
                for (int64 cy = startCalYear; cy >= startCalYear - 80; --cy)
                {
                    int32 ordMonth = 0;
                    if (!ResolveMonthCodeInYear(cal, cy, mc, TemporalOverflow::Reject, &ordMonth, scriptContext))
                    {
                        continue;
                    }
                    int32 dim = CalendarDaysInMonth(cal, cy, ordMonth, scriptContext);
                    if (day > dim)
                    {
                        continue;
                    }
                    int64 rd = CalendarYmdToRd(cal, cy, ordMonth, day, scriptContext);
                    if (rd <= rd1972End)
                    {
                        *outIso = RdToIso(rd);
                        return true;
                    }
                }
                return false;
            }

            int32 ToPositiveIntegerClamped(Var val, ScriptContext* scriptContext, const char16* fieldName)
            {
                double d = ToIntegerWithTruncation(val, scriptContext, fieldName);
                if (d < 1.0)
                {
                    ThrowRangeErrorMessage(scriptContext, fieldName);
                }
                if (d > 1000000.0)
                {
                    return 1000000;
                }
                return static_cast<int32>(d);
            }

            JavascriptString* ToPrimitiveAndRequireString(
                Var val,
                ScriptContext* scriptContext,
                const char16* fieldName)
            {
                Var prim = val;
                if (JavascriptOperators::IsObject(val))
                {
                    prim = JavascriptConversion::ToPrimitive<JavascriptHint::HintString>(val, scriptContext);
                }
                if (!VarIs<JavascriptString>(prim))
                {
                    ThrowTypeErrorMessage(scriptContext, fieldName);
                }
                return VarTo<JavascriptString>(prim);
            }

            // Internal calendar year resolution from CalendarFieldBag (after presence check).
            double ResolveBagArithmeticYear(
                TemporalCalendarId cal,
                const CalendarFieldBag& fields,
                ScriptContext* scriptContext)
            {
                bool hasEras = CalendarHasEras(cal);
                if (hasEras && fields.hasEra)
                {
                    if (!fields.eraAsciiValid)
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("Unknown calendar era"));
                    }
                    double eraArithYear = 0.0;
                    if (!ResolveEraToArithmeticYear(cal, fields.era, fields.eraYear, &eraArithYear))
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("Unknown calendar era"));
                    }
                    if (fields.hasYear && fields.year != eraArithYear)
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("Conflicting year and era/eraYear"));
                    }
                    return eraArithYear;
                }
                return fields.year;
            }
        } // namespace

        // ---------------------------------------------------------------------
        // ISO Limits & Comparison
        // ---------------------------------------------------------------------
        bool IsIsoDateWithinLimits(int32 year, int32 month, int32 day)
        {
            if (!IsValidIsoDate(year, month, day))
            {
                return false;
            }
            int64 epochDays = IsoDateToEpochDays(year, month, day);
            return epochDays >= kMinIsoEpochDays && epochDays <= kMaxIsoEpochDays;
        }

        bool IsIsoYearMonthWithinLimits(int32 year, int32 month)
        {
            if (month < 1 || month > 12)
            {
                return false;
            }
            if (year < -271821 || year > 275760)
            {
                return false;
            }
            if (year == -271821 && month < 4)
            {
                return false;
            }
            if (year == 275760 && month > 9)
            {
                return false;
            }
            return true;
        }

        int32 CompareIsoDates(const IsoDateRecord& a, const IsoDateRecord& b)
        {
            if (a.year != b.year)
            {
                return (a.year < b.year) ? -1 : 1;
            }
            if (a.month != b.month)
            {
                return (a.month < b.month) ? -1 : 1;
            }
            if (a.day != b.day)
            {
                return (a.day < b.day) ? -1 : 1;
            }
            return 0;
        }

        // ---------------------------------------------------------------------
        // Calendar Identification & Canonicalization
        // ---------------------------------------------------------------------
        const char* CalendarIdToAscii(TemporalCalendarId id)
        {
            switch (id)
            {
            case TemporalCalendarId::Iso8601: return "iso8601";
            case TemporalCalendarId::Buddhist: return "buddhist";
            case TemporalCalendarId::Chinese: return "chinese";
            case TemporalCalendarId::Coptic: return "coptic";
            case TemporalCalendarId::Dangi: return "dangi";
            case TemporalCalendarId::Ethioaa: return "ethioaa";
            case TemporalCalendarId::Ethiopic: return "ethiopic";
            case TemporalCalendarId::Gregory: return "gregory";
            case TemporalCalendarId::Hebrew: return "hebrew";
            case TemporalCalendarId::Indian: return "indian";
            case TemporalCalendarId::IslamicCivil: return "islamic-civil";
            case TemporalCalendarId::IslamicTbla: return "islamic-tbla";
            case TemporalCalendarId::IslamicUmalqura: return "islamic-umalqura";
            case TemporalCalendarId::Japanese: return "japanese";
            case TemporalCalendarId::Persian: return "persian";
            case TemporalCalendarId::Roc: return "roc";
            }
            return "iso8601";
        }

        bool CalendarHasEras(TemporalCalendarId id)
        {
            return id != TemporalCalendarId::Iso8601 &&
                id != TemporalCalendarId::Chinese &&
                id != TemporalCalendarId::Dangi;
        }

        bool CanonicalizeCalendarString(const char* str, size_t len, TemporalCalendarId* outId)
        {
            if (str == nullptr || len == 0 || outId == nullptr)
            {
                return false;
            }
            struct Entry
            {
                const char* name;
                size_t len;
                TemporalCalendarId id;
            };
            static const Entry kTable[] = {
                { "iso8601", 7, TemporalCalendarId::Iso8601 },
                { "buddhist", 8, TemporalCalendarId::Buddhist },
                { "chinese", 7, TemporalCalendarId::Chinese },
                { "coptic", 6, TemporalCalendarId::Coptic },
                { "dangi", 5, TemporalCalendarId::Dangi },
                { "ethioaa", 7, TemporalCalendarId::Ethioaa },
                { "ethiopic-amete-alem", 19, TemporalCalendarId::Ethioaa },
                { "ethiopic", 8, TemporalCalendarId::Ethiopic },
                { "gregory", 7, TemporalCalendarId::Gregory },
                { "hebrew", 6, TemporalCalendarId::Hebrew },
                { "indian", 6, TemporalCalendarId::Indian },
                { "islamic-civil", 13, TemporalCalendarId::IslamicCivil },
                { "islamicc", 8, TemporalCalendarId::IslamicCivil },
                { "islamic-tbla", 12, TemporalCalendarId::IslamicTbla },
                { "islamic-umalqura", 16, TemporalCalendarId::IslamicUmalqura },
                { "japanese", 8, TemporalCalendarId::Japanese },
                { "persian", 7, TemporalCalendarId::Persian },
                { "roc", 3, TemporalCalendarId::Roc }
            };
            for (size_t i = 0; i < _countof(kTable); ++i)
            {
                if (AsciiEqualsIgnoreCase(str, len, kTable[i].name, kTable[i].len))
                {
                    *outId = kTable[i].id;
                    return true;
                }
            }
            // Note: "islamic" and "islamic-rgsa" are intentionally absent and rejected with RangeError.
            return false;
        }

        bool TryGetCalendarIdFromTemporalObject(Var val, TemporalCalendarId* outId)
        {
            TemporalState* raw = TryGetAnyState(val);
            if (raw == nullptr || outId == nullptr)
            {
                return false;
            }
            switch (raw->GetKind())
            {
            case TemporalKind::PlainDate:
                *outId = static_cast<TemporalPlainDateState*>(raw)->GetCalendarId();
                return true;
            case TemporalKind::PlainYearMonth:
                *outId = static_cast<TemporalPlainYearMonthState*>(raw)->GetCalendarId();
                return true;
            case TemporalKind::PlainMonthDay:
                *outId = static_cast<TemporalPlainMonthDayState*>(raw)->GetCalendarId();
                return true;
            case TemporalKind::PlainDateTime:
                *outId = static_cast<TemporalPlainDateTimeState*>(raw)->GetCalendarId();
                return true;
            case TemporalKind::ZonedDateTime:
                *outId = static_cast<TemporalZonedDateTimeState*>(raw)->GetCalendarId();
                return true;
            default:
                return false;
            }
        }

        TemporalCalendarId CanonicalizeCalendarVar(Var val, ScriptContext* scriptContext)
        {
            if (!VarIs<JavascriptString>(val))
            {
                ThrowTypeErrorMessage(scriptContext, _u("Calendar identifier must be a string"));
            }
            ScopedAsciiString ascii;
            if (!ascii.Init(VarTo<JavascriptString>(val)))
            {
                if (ascii.IsOom())
                {
                    JavascriptError::ThrowOutOfMemoryError(scriptContext);
                }
                ThrowRangeErrorMessage(scriptContext, _u("Invalid calendar identifier"));
            }
            TemporalCalendarId id = TemporalCalendarId::Iso8601;
            if (!CanonicalizeCalendarString(ascii.Data(), ascii.Length(), &id))
            {
                ThrowRangeErrorMessage(scriptContext, _u("Invalid calendar identifier"));
            }
            return id;
        }

        TemporalCalendarId ToTemporalCalendarIdentifier(Var val, ScriptContext* scriptContext)
        {
            TemporalCalendarId id = TemporalCalendarId::Iso8601;
            if (TryGetCalendarIdFromTemporalObject(val, &id))
            {
                return id;
            }
            if (!VarIs<JavascriptString>(val))
            {
                ThrowTypeErrorMessage(scriptContext, _u("Calendar identifier must be a string or Temporal object"));
            }
            ScopedAsciiString ascii;
            if (!ascii.Init(VarTo<JavascriptString>(val)))
            {
                if (ascii.IsOom())
                {
                    JavascriptError::ThrowOutOfMemoryError(scriptContext);
                }
                ThrowRangeErrorMessage(scriptContext, _u("Invalid calendar identifier"));
            }
            if (!ParseTemporalCalendarString(ascii.Data(), ascii.Length(), &id))
            {
                ThrowRangeErrorMessage(scriptContext, _u("Invalid calendar identifier"));
            }
            return id;
        }

        TemporalCalendarId GetTemporalCalendarIdentifierWithISODefault(
            RecyclableObject* obj,
            ScriptContext* scriptContext)
        {
            TemporalCalendarId id = TemporalCalendarId::Iso8601;
            if (TryGetCalendarIdFromTemporalObject(obj, &id))
            {
                return id;
            }
            PropertyId calPid = scriptContext->GetOrAddPropertyIdTracked(_u("calendar"), 8);
            Var calVal = JavascriptOperators::GetProperty(obj, calPid, scriptContext);
            if (JavascriptOperators::IsUndefined(calVal))
            {
                return TemporalCalendarId::Iso8601;
            }
            return ToTemporalCalendarIdentifier(calVal, scriptContext);
        }

        CalendarDisplayMode GetTemporalCalendarNameOption(
            RecyclableObject* options,
            ScriptContext* scriptContext)
        {
            static const char16* const kAllowed[] = { _u("auto"), _u("always"), _u("never"), _u("critical") };
            size_t idx = 0;
            if (!GetStringOption(options, _u("calendarName"), kAllowed, _countof(kAllowed), &idx, scriptContext))
            {
                return CalendarDisplayMode::Auto;
            }
            return static_cast<CalendarDisplayMode>(idx);
        }

        // ---------------------------------------------------------------------
        // ISO Parsing & Formatting
        // ---------------------------------------------------------------------
        bool ParseMonthCodeString(const char* str, size_t len, ParsedMonthCode* outParsed)
        {
            if (str == nullptr || outParsed == nullptr)
            {
                return false;
            }
            if (len != 3 && len != 4)
            {
                return false;
            }
            if (str[0] != 'M' || !IsAsciiDigit(str[1]) || !IsAsciiDigit(str[2]))
            {
                return false;
            }
            bool isLeap = false;
            if (len == 4)
            {
                if (str[3] != 'L')
                {
                    return false;
                }
                isLeap = true;
            }
            int32 num = (str[1] - '0') * 10 + (str[2] - '0');
            if (num < 1 || num > 99)
            {
                return false;
            }
            outParsed->monthNumber = num;
            outParsed->isLeapMonth = isLeap;
            return true;
        }

        void FormatMonthCode(int32 monthNumber, bool isLeapMonth, char outBuf[6])
        {
            if (isLeapMonth)
            {
                snprintf(outBuf, 6, "M%02dL", monthNumber);
            }
            else
            {
                snprintf(outBuf, 6, "M%02d", monthNumber);
            }
        }

        bool ParseTemporalYearMonthString(
            const char* str,
            size_t len,
            ParsedISODateTime* outParsed,
            bool* outHasDay)
        {
            if (str == nullptr || len == 0 || outParsed == nullptr || outHasDay == nullptr)
            {
                return false;
            }
            // First try full ISO DateTime string
            if (ParseTemporalDateTimeString(str, len, outParsed))
            {
                *outHasDay = true;
                return true;
            }

            // Otherwise parse AnnotatedYearMonth: DateYear [-?] DateMonth [Annotations]
            memset(outParsed, 0, sizeof(*outParsed));
            size_t pos = 0;
            int32 year = 0;
            if (str[pos] == '+' || str[pos] == '-')
            {
                bool neg = (str[pos] == '-');
                ++pos;
                int32 absYear = 0;
                if (!ParseExactDigits(str, len, pos, 6, &absYear))
                {
                    return false;
                }
                if (neg && absYear == 0)
                {
                    return false;
                }
                year = neg ? -absYear : absYear;
                pos += 6;
            }
            else
            {
                if (!ParseExactDigits(str, len, pos, 4, &year))
                {
                    return false;
                }
                pos += 4;
            }

            if (pos < len && str[pos] == '-')
            {
                ++pos;
            }

            int32 month = 0;
            if (!ParseExactDigits(str, len, pos, 2, &month) || month < 1 || month > 12)
            {
                return false;
            }
            pos += 2;

            if (!ParseRfc9557Annotations(str, len, pos, outParsed))
            {
                return false;
            }

            outParsed->year = year;
            outParsed->month = month;
            outParsed->day = 1;
            *outHasDay = false;
            return true;
        }

        bool ParseTemporalMonthDayString(
            const char* str,
            size_t len,
            ParsedISODateTime* outParsed,
            bool* outHasYear)
        {
            if (str == nullptr || len == 0 || outParsed == nullptr || outHasYear == nullptr)
            {
                return false;
            }
            // First try full ISO DateTime string
            if (ParseTemporalDateTimeString(str, len, outParsed))
            {
                *outHasYear = true;
                return true;
            }

            // Otherwise parse AnnotatedMonthDay: [--]? DateMonth [-?] DateDay [Annotations]
            memset(outParsed, 0, sizeof(*outParsed));
            size_t pos = 0;
            if (len >= 2 && str[0] == '-' && str[1] == '-')
            {
                pos = 2;
            }

            int32 month = 0;
            if (!ParseExactDigits(str, len, pos, 2, &month) || month < 1 || month > 12)
            {
                return false;
            }
            pos += 2;

            if (pos < len && str[pos] == '-')
            {
                ++pos;
            }

            int32 day = 0;
            if (!ParseExactDigits(str, len, pos, 2, &day) || day < 1 || day > IsoDaysInMonth(1972, month))
            {
                return false;
            }
            pos += 2;

            if (!ParseRfc9557Annotations(str, len, pos, outParsed))
            {
                return false;
            }

            outParsed->year = 1972;
            outParsed->month = month;
            outParsed->day = day;
            *outHasYear = false;
            return true;
        }

        bool ParseTemporalCalendarString(
            const char* str,
            size_t len,
            TemporalCalendarId* outId)
        {
            if (str == nullptr || len == 0 || outId == nullptr)
            {
                return false;
            }
            if (CanonicalizeCalendarString(str, len, outId))
            {
                return true;
            }

            ParsedISODateTime parsed;
            bool flag = false;
            bool ok = ParseTemporalDateTimeString(str, len, &parsed) ||
                ParseTemporalYearMonthString(str, len, &parsed, &flag) ||
                ParseTemporalMonthDayString(str, len, &parsed, &flag) ||
                ParseTemporalTimeString(str, len, &parsed);
            if (!ok)
            {
                return false;
            }
            if (!parsed.hasCalendarAnnotation)
            {
                *outId = TemporalCalendarId::Iso8601;
                return true;
            }
            return CanonicalizeCalendarString(
                parsed.calendarAnnotation,
                strlen(parsed.calendarAnnotation),
                outId);
        }

        JavascriptString* FormatPlainDateISOString(
            const IsoDateRecord& iso,
            TemporalCalendarId cal,
            CalendarDisplayMode mode,
            ScriptContext* scriptContext)
        {
            char buf[96];
            size_t pos = 0;
            FormatIsoYearToBuf(iso.year, buf, sizeof(buf), pos);
            int written = snprintf(buf + pos, sizeof(buf) - pos, "-%02u-%02u", iso.month, iso.day);
            if (written > 0)
            {
                pos += static_cast<size_t>(written);
            }
            AppendCalendarAnnotation(cal, mode, buf, sizeof(buf), pos);
            return CreateAsciiString(buf, pos, scriptContext);
        }

        JavascriptString* FormatPlainYearMonthISOString(
            const IsoDateRecord& iso,
            TemporalCalendarId cal,
            CalendarDisplayMode mode,
            ScriptContext* scriptContext)
        {
            char buf[96];
            size_t pos = 0;
            FormatIsoYearToBuf(iso.year, buf, sizeof(buf), pos);
            bool showDay = (cal != TemporalCalendarId::Iso8601) ||
                (mode == CalendarDisplayMode::Always) ||
                (mode == CalendarDisplayMode::Critical);
            int written = showDay
                ? snprintf(buf + pos, sizeof(buf) - pos, "-%02u-%02u", iso.month, iso.day)
                : snprintf(buf + pos, sizeof(buf) - pos, "-%02u", iso.month);
            if (written > 0)
            {
                pos += static_cast<size_t>(written);
            }
            AppendCalendarAnnotation(cal, mode, buf, sizeof(buf), pos);
            return CreateAsciiString(buf, pos, scriptContext);
        }

        JavascriptString* FormatPlainMonthDayISOString(
            const IsoDateRecord& iso,
            TemporalCalendarId cal,
            CalendarDisplayMode mode,
            ScriptContext* scriptContext)
        {
            char buf[96];
            size_t pos = 0;
            bool showYear = (cal != TemporalCalendarId::Iso8601) ||
                (mode == CalendarDisplayMode::Always) ||
                (mode == CalendarDisplayMode::Critical);
            if (showYear)
            {
                FormatIsoYearToBuf(iso.year, buf, sizeof(buf), pos);
                int written = snprintf(buf + pos, sizeof(buf) - pos, "-%02u-%02u", iso.month, iso.day);
                if (written > 0)
                {
                    pos += static_cast<size_t>(written);
                }
            }
            else
            {
                int written = snprintf(buf + pos, sizeof(buf) - pos, "%02u-%02u", iso.month, iso.day);
                if (written > 0)
                {
                    pos += static_cast<size_t>(written);
                }
            }
            AppendCalendarAnnotation(cal, mode, buf, sizeof(buf), pos);
            return CreateAsciiString(buf, pos, scriptContext);
        }

        // ---------------------------------------------------------------------
        // CalendarIsoToDate (all 16 canonical calendars)
        // ---------------------------------------------------------------------
        void CalendarIsoToDate(
            TemporalCalendarId cal,
            const IsoDateRecord& iso,
            CalendarDateRecord* outDate,
            ScriptContext* scriptContext)
        {
            memset(outDate, 0, sizeof(*outDate));
            int64 epochDays = IsoDateToEpochDays(iso.year, iso.month, iso.day);
            int64 rd = epochDays + kEpochToRd;
            outDate->dayOfWeek = static_cast<int32>(FloorMod64(epochDays + 3, 7)) + 1;

            if (cal == TemporalCalendarId::Iso8601)
            {
                outDate->hasWeek = true;
                ComputeIsoWeekDate(epochDays, &outDate->weekOfYear, &outDate->yearOfWeek);
            }

            switch (cal)
            {
            case TemporalCalendarId::Iso8601:
            case TemporalCalendarId::Gregory:
            case TemporalCalendarId::Buddhist:
            case TemporalCalendarId::Roc:
            case TemporalCalendarId::Japanese:
            {
                int32 y = iso.year;
                if (cal == TemporalCalendarId::Buddhist) y = iso.year + 543;
                else if (cal == TemporalCalendarId::Roc) y = iso.year - 1911;

                bool leap = IsIsoLeapYear(iso.year);
                outDate->year = y;
                outDate->month = iso.month;
                outDate->day = iso.day;
                outDate->dayOfYear = IsoDayOfYear(iso.year, iso.month, iso.day);
                outDate->daysInMonth = IsoDaysInMonth(iso.year, iso.month);
                outDate->daysInYear = leap ? 366 : 365;
                outDate->monthsInYear = 12;
                outDate->inLeapYear = leap;
                FormatMonthCode(iso.month, false, outDate->monthCode);
                PopulateEraFromCalendarDate(cal, iso, y, outDate);
                return;
            }
            case TemporalCalendarId::Coptic:
            {
                int64 y = FloorDiv64(4LL * (rd - 103605LL) + 1463LL, 1461LL);
                int32 doy0 = static_cast<int32>(rd - CopticNewYearRd(y));
                int32 m = doy0 / 30 + 1;
                int32 d = doy0 % 30 + 1;
                bool leap = CopticIsLeap(y);
                outDate->year = static_cast<int32>(y);
                outDate->month = m;
                outDate->day = d;
                outDate->dayOfYear = doy0 + 1;
                outDate->daysInMonth = CopticDaysInMonth(y, m);
                outDate->daysInYear = leap ? 366 : 365;
                outDate->monthsInYear = 13;
                outDate->inLeapYear = leap;
                FormatMonthCode(m, false, outDate->monthCode);
                PopulateEraFromCalendarDate(cal, iso, outDate->year, outDate);
                return;
            }
            case TemporalCalendarId::Ethiopic:
            case TemporalCalendarId::Ethioaa:
            {
                int64 yAm = FloorDiv64(4LL * (rd - 2796LL) + 1463LL, 1461LL);
                int32 doy0 = static_cast<int32>(rd - EthiopicNewYearRd(yAm));
                int32 m = doy0 / 30 + 1;
                int32 d = doy0 % 30 + 1;
                bool leap = CopticIsLeap(yAm);
                int32 y = static_cast<int32>((cal == TemporalCalendarId::Ethioaa) ? (yAm + 5500LL) : yAm);
                outDate->year = y;
                outDate->month = m;
                outDate->day = d;
                outDate->dayOfYear = doy0 + 1;
                outDate->daysInMonth = CopticDaysInMonth(yAm, m);
                outDate->daysInYear = leap ? 366 : 365;
                outDate->monthsInYear = 13;
                outDate->inLeapYear = leap;
                FormatMonthCode(m, false, outDate->monthCode);
                PopulateEraFromCalendarDate(cal, iso, y, outDate);
                return;
            }
            case TemporalCalendarId::Indian:
            {
                int64 y = static_cast<int64>(iso.year) - 78LL;
                int64 ny = IndianNewYearRd(y);
                if (rd < ny)
                {
                    --y;
                    ny = IndianNewYearRd(y);
                }
                int32 doy0 = static_cast<int32>(rd - ny);
                bool leap = IndianIsLeap(y);
                int32 m1 = leap ? 31 : 30;
                int32 m = 1;
                int32 d = 1;
                if (doy0 < m1)
                {
                    m = 1;
                    d = doy0 + 1;
                }
                else
                {
                    int32 rem = doy0 - m1;
                    if (rem < 5 * 31)
                    {
                        m = rem / 31 + 2;
                        d = rem % 31 + 1;
                    }
                    else
                    {
                        rem -= 5 * 31;
                        m = rem / 30 + 7;
                        d = rem % 30 + 1;
                    }
                }
                outDate->year = static_cast<int32>(y);
                outDate->month = m;
                outDate->day = d;
                outDate->dayOfYear = doy0 + 1;
                outDate->daysInMonth = IndianDaysInMonth(y, m);
                outDate->daysInYear = leap ? 366 : 365;
                outDate->monthsInYear = 12;
                outDate->inLeapYear = leap;
                FormatMonthCode(m, false, outDate->monthCode);
                PopulateEraFromCalendarDate(cal, iso, outDate->year, outDate);
                return;
            }
            case TemporalCalendarId::IslamicCivil:
            case TemporalCalendarId::IslamicTbla:
            {
                int64 epochRd = (cal == TemporalCalendarId::IslamicCivil) ? 227015LL : 227014LL;
                int64 y = FloorDiv64(30LL * (rd - epochRd) + 10646LL, 10631LL);
                while (IslamicTabularNewYearRd(y + 1, epochRd) <= rd) ++y;
                while (IslamicTabularNewYearRd(y, epochRd) > rd) --y;
                int32 doy0 = static_cast<int32>(rd - IslamicTabularNewYearRd(y, epochRd));
                int32 m = static_cast<int32>(FloorDiv64(11LL * doy0 + 330LL, 325LL));
                if (m > 12) m = 12;
                if (m < 1) m = 1;
                while (m > 1 && IslamicTabularDaysBeforeMonth(m) > doy0) --m;
                while (m < 12 && IslamicTabularDaysBeforeMonth(m + 1) <= doy0) ++m;
                int32 d = doy0 - IslamicTabularDaysBeforeMonth(m) + 1;
                bool leap = IslamicTabularIsLeap(y);
                outDate->year = static_cast<int32>(y);
                outDate->month = m;
                outDate->day = d;
                outDate->dayOfYear = doy0 + 1;
                outDate->daysInMonth = IslamicTabularDaysInMonth(y, m);
                outDate->daysInYear = leap ? 355 : 354;
                outDate->monthsInYear = 12;
                outDate->inLeapYear = leap;
                FormatMonthCode(m, false, outDate->monthCode);
                PopulateEraFromCalendarDate(cal, iso, outDate->year, outDate);
                return;
            }
            case TemporalCalendarId::Persian:
            {
                int64 y = FloorDiv64(33LL * (rd - 226895LL) + 3LL, 12053LL) + 1LL;
                while (PersianNewYearRd(y + 1) <= rd) ++y;
                while (PersianNewYearRd(y) > rd) --y;
                int32 doy0 = static_cast<int32>(rd - PersianNewYearRd(y));
                int32 m = 1;
                int32 d = 1;
                if (doy0 < 186)
                {
                    m = doy0 / 31 + 1;
                    d = doy0 % 31 + 1;
                }
                else
                {
                    m = (doy0 - 186) / 30 + 7;
                    d = (doy0 - 186) % 30 + 1;
                }
                bool leap = PersianIsLeap(y);
                outDate->year = static_cast<int32>(y);
                outDate->month = m;
                outDate->day = d;
                outDate->dayOfYear = doy0 + 1;
                outDate->daysInMonth = PersianDaysInMonth(y, m);
                outDate->daysInYear = leap ? 366 : 365;
                outDate->monthsInYear = 12;
                outDate->inLeapYear = leap;
                FormatMonthCode(m, false, outDate->monthCode);
                PopulateEraFromCalendarDate(cal, iso, outDate->year, outDate);
                return;
            }
            case TemporalCalendarId::Hebrew:
            {
                int64 y = FloorDiv64(98496LL * (rd + 1373427LL), 35975351LL) + 1LL;
                while (HebrewNewYearRd(y + 1) <= rd) ++y;
                while (HebrewNewYearRd(y) > rd) --y;
                int64 ny = HebrewNewYearRd(y);
                int32 yl = static_cast<int32>(HebrewNewYearRd(y + 1) - ny);
                int32 doy0 = static_cast<int32>(rd - ny);
                int32 rem = doy0;
                int32 ordM = 1;
                int32 dim = 30;
                while (true)
                {
                    dim = HebrewDaysInOrdinalMonth(y, ordM, yl);
                    if (rem < dim)
                    {
                        break;
                    }
                    rem -= dim;
                    ++ordM;
                }
                bool leap = HebrewIsLeap(y);
                int32 mcNum = 1;
                bool mcLeap = false;
                HebrewOrdinalToMonthCode(y, ordM, &mcNum, &mcLeap);
                outDate->year = static_cast<int32>(y);
                outDate->month = ordM;
                outDate->day = rem + 1;
                outDate->dayOfYear = doy0 + 1;
                outDate->daysInMonth = dim;
                outDate->daysInYear = yl;
                outDate->monthsInYear = leap ? 13 : 12;
                outDate->inLeapYear = leap;
                FormatMonthCode(mcNum, mcLeap, outDate->monthCode);
                PopulateEraFromCalendarDate(cal, iso, outDate->year, outDate);
                return;
            }
            case TemporalCalendarId::IslamicUmalqura:
            {
#ifdef INTL_ICU
                // Fast path via bounded 32-entry thread-local year layout cache.
                int64 estY = FloorDiv64((rd - 227015LL) * 30LL + 10646LL, 10631LL);
                if (estY >= -299990 && estY <= 299990)
                {
                    LunisolarYearInfo info;
                    int64 candY = estY;
                    bool matched = false;
                    for (int step = 0; step < 4; ++step)
                    {
                        if (!GetIslamicUmalquraYearInfo(candY, &info, scriptContext))
                        {
                            break;
                        }
                        if (rd < info.startRd)
                        {
                            --candY;
                        }
                        else if (rd >= info.startRd + info.daysInYear)
                        {
                            ++candY;
                        }
                        else
                        {
                            matched = true;
                            break;
                        }
                    }
                    if (matched)
                    {
                        int32 doy0 = static_cast<int32>(rd - info.startRd);
                        int32 rem = doy0;
                        int32 m = 1;
                        while (m < 12 && rem >= info.monthDays[m - 1])
                        {
                            rem -= info.monthDays[m - 1];
                            ++m;
                        }
                        outDate->year = static_cast<int32>(info.year);
                        outDate->month = m;
                        outDate->day = rem + 1;
                        outDate->dayOfYear = doy0 + 1;
                        outDate->daysInMonth = info.monthDays[m - 1];
                        outDate->daysInYear = info.daysInYear;
                        outDate->monthsInYear = 12;
                        outDate->inLeapYear = (info.daysInYear == 355);
                        FormatMonthCode(m, false, outDate->monthCode);
                        PopulateEraFromCalendarDate(cal, iso, static_cast<int32>(info.year), outDate);
                        return;
                    }
                }
                UErrorCode st = U_ZERO_ERROR;
                PlatformAgnostic::ICUHelpers::ScopedUCalendar ucal(
                    OpenUtcCalendar("en@calendar=islamic-umalqura", &st, scriptContext));
                if (static_cast<UCalendar*>(ucal) != nullptr)
                {
                    double ms = static_cast<double>(epochDays) * 86400000.0;
                    st = U_ZERO_ERROR;
                    ucal_setMillis(ucal, ms, &st);
                    int32 y = ucal_get(ucal, UCAL_EXTENDED_YEAR, &st);
                    int32 m = ucal_get(ucal, UCAL_MONTH, &st) + 1;
                    int32 d = ucal_get(ucal, UCAL_DATE, &st);
                    int32 doy = ucal_get(ucal, UCAL_DAY_OF_YEAR, &st);
                    if (U_SUCCESS(st))
                    {
                        LunisolarYearInfo fbInfo;
                        int32 dim = 0;
                        int32 diy = 0;
                        if (m >= 1 && m <= 12 && GetIslamicUmalquraYearInfo(y, &fbInfo, scriptContext))
                        {
                            dim = fbInfo.monthDays[m - 1];
                            diy = fbInfo.daysInYear;
                        }
                        else
                        {
                            dim = CalendarDaysInMonth(TemporalCalendarId::IslamicUmalqura, y, m, scriptContext);
                            diy = IslamicTabularIsLeap(y) ? 355 : 354;
                        }
                        outDate->year = y;
                        outDate->month = m;
                        outDate->day = d;
                        outDate->dayOfYear = doy;
                        outDate->daysInMonth = dim;
                        outDate->daysInYear = diy;
                        outDate->monthsInYear = 12;
                        outDate->inLeapYear = (diy == 355);
                        FormatMonthCode(m, false, outDate->monthCode);
                        PopulateEraFromCalendarDate(cal, iso, y, outDate);
                        return;
                    }
                }
#endif
                // !INTL_ICU fallback -> islamic-civil
                CalendarIsoToDate(TemporalCalendarId::IslamicCivil, iso, outDate, scriptContext);
                return;
            }
            case TemporalCalendarId::Chinese:
            case TemporalCalendarId::Dangi:
            {
#ifdef INTL_ICU
                int64 loRd = 0;
                int64 hiRd = 0;
                if (GetLunisolarIcuBounds(cal, &loRd, &hiRd, scriptContext))
                {
                    if (rd >= loRd && rd < hiRd)
                    {
                        // Resolve via cached LunisolarYearInfo (avoids opening UCalendar per
                        // getter and eliminates @draft UCAL_ORDINAL_MONTH on ICU 74.2).
                        LunisolarYearInfo info;
                        int64 candY = static_cast<int64>(iso.year);
                        if (candY < kLunisolarIcuMinYear)
                        {
                            candY = kLunisolarIcuMinYear;
                        }
                        else if (candY > kLunisolarIcuMaxYear)
                        {
                            candY = kLunisolarIcuMaxYear;
                        }
                        bool matched = false;
                        for (int step = 0; step < 4; ++step)
                        {
                            GetLunisolarYearInfo(cal, candY, &info, scriptContext);
                            if (rd < info.startRd)
                            {
                                --candY;
                            }
                            else if (rd >= info.startRd + info.daysInYear)
                            {
                                ++candY;
                            }
                            else
                            {
                                matched = true;
                                break;
                            }
                        }
                        if (matched)
                        {
                            int32 doy0 = static_cast<int32>(rd - info.startRd);
                            int32 rem = doy0;
                            int32 ordM = 1;
                            while (ordM < info.monthsInYear && rem >= info.monthDays[ordM - 1])
                            {
                                rem -= info.monthDays[ordM - 1];
                                ++ordM;
                            }
                            uint8 packed = info.monthCodePacked[ordM - 1];
                            int32 mNum = static_cast<int32>(packed & 0x7Fu);
                            bool isLeapM = ((packed & 0x80u) != 0);
                            outDate->year = static_cast<int32>(info.year);
                            outDate->month = ordM;
                            outDate->day = rem + 1;
                            outDate->dayOfYear = doy0 + 1;
                            outDate->daysInMonth = info.monthDays[ordM - 1];
                            outDate->daysInYear = info.daysInYear;
                            outDate->monthsInYear = info.monthsInYear;
                            outDate->inLeapYear = (info.monthsInYear == 13);
                            FormatMonthCode(mNum, isLeapM, outDate->monthCode);
                            return;
                        }
                    }
                    else
                    {
                        LunisolarYearInfo info;
                        if (rd >= hiRd)
                        {
                            FindMetonicYearForRd(rd, kLunisolarIcuMaxYear + 1, hiRd, &info);
                        }
                        else
                        {
                            FindMetonicYearForRd(rd, kLunisolarIcuMinYear, loRd, &info);
                        }
                        int32 doy0 = static_cast<int32>(rd - info.startRd);
                        int32 rem = doy0;
                        int32 ordM = 1;
                        while (ordM < info.monthsInYear && rem >= info.monthDays[ordM - 1])
                        {
                            rem -= info.monthDays[ordM - 1];
                            ++ordM;
                        }
                        int32 mNum = ordM;
                        bool isLeapM = false;
                        if (info.leapMonth > 0)
                        {
                            if (ordM == info.leapMonth + 1)
                            {
                                mNum = info.leapMonth;
                                isLeapM = true;
                            }
                            else if (ordM > info.leapMonth + 1)
                            {
                                mNum = ordM - 1;
                            }
                        }
                        outDate->year = static_cast<int32>(info.year);
                        outDate->month = ordM;
                        outDate->day = rem + 1;
                        outDate->dayOfYear = doy0 + 1;
                        outDate->daysInMonth = info.monthDays[ordM - 1];
                        outDate->daysInYear = info.daysInYear;
                        outDate->monthsInYear = info.monthsInYear;
                        outDate->inLeapYear = (info.monthsInYear == 13);
                        FormatMonthCode(mNum, isLeapM, outDate->monthCode);
                        return;
                    }
                }
#endif
                // !INTL_ICU fallback
                LunisolarYearInfo info;
                FindMetonicYearForRd(rd, 1970, IsoToRd(1970, 2, 6), &info);
                int32 doy0 = static_cast<int32>(rd - info.startRd);
                int32 rem = doy0;
                int32 ordM = 1;
                while (ordM < info.monthsInYear && rem >= info.monthDays[ordM - 1])
                {
                    rem -= info.monthDays[ordM - 1];
                    ++ordM;
                }
                int32 mNum = ordM;
                bool isLeapM = false;
                if (info.leapMonth > 0)
                {
                    if (ordM == info.leapMonth + 1)
                    {
                        mNum = info.leapMonth;
                        isLeapM = true;
                    }
                    else if (ordM > info.leapMonth + 1)
                    {
                        mNum = ordM - 1;
                    }
                }
                outDate->year = static_cast<int32>(info.year);
                outDate->month = ordM;
                outDate->day = rem + 1;
                outDate->dayOfYear = doy0 + 1;
                outDate->daysInMonth = info.monthDays[ordM - 1];
                outDate->daysInYear = info.daysInYear;
                outDate->monthsInYear = info.monthsInYear;
                outDate->inLeapYear = (info.monthsInYear == 13);
                FormatMonthCode(mNum, isLeapM, outDate->monthCode);
                return;
            }
            }
        }

        // ---------------------------------------------------------------------
        // PrepareCalendarFields, RejectTemporalLikeObject & CalendarMergeFields
        // ---------------------------------------------------------------------
        void RejectTemporalLikeObject(Var item, ScriptContext* scriptContext)
        {
            if (!JavascriptOperators::IsObject(item))
            {
                ThrowTypeErrorMessage(scriptContext, _u("Temporal with() requires an object"));
            }
            if (TryGetAnyState(item) != nullptr)
            {
                ThrowTypeErrorMessage(scriptContext, _u("Temporal with() does not accept a Temporal object"));
            }
            RecyclableObject* obj = VarTo<RecyclableObject>(item);
            PropertyId calPid = scriptContext->GetOrAddPropertyIdTracked(_u("calendar"), 8);
            Var calProp = JavascriptOperators::GetProperty(obj, calPid, scriptContext);
            if (!JavascriptOperators::IsUndefined(calProp))
            {
                ThrowTypeErrorMessage(scriptContext, _u("Temporal with() object must not have a calendar property"));
            }
            PropertyId tzPid = scriptContext->GetOrAddPropertyIdTracked(_u("timeZone"), 8);
            Var tzProp = JavascriptOperators::GetProperty(obj, tzPid, scriptContext);
            if (!JavascriptOperators::IsUndefined(tzProp))
            {
                ThrowTypeErrorMessage(scriptContext, _u("Temporal with() object must not have a timeZone property"));
            }
        }

        void PrepareCalendarFields(
            TemporalCalendarId cal,
            RecyclableObject* bag,
            bool includeDay,
            bool includeYear,
            bool requireAny,
            CalendarFieldBag* outFields,
            ScriptContext* scriptContext)
        {
            memset(outFields, 0, sizeof(*outFields));
            bool includeEras = includeYear && CalendarHasEras(cal);
            bool anyDefined = false;

            // Exact ECMA-262 alphabetical read order: day, [era, eraYear], month, monthCode, year.
            if (includeDay)
            {
                PropertyId pid = scriptContext->GetOrAddPropertyIdTracked(_u("day"), 3);
                Var val = JavascriptOperators::GetProperty(bag, pid, scriptContext);
                if (!JavascriptOperators::IsUndefined(val))
                {
                    anyDefined = true;
                    outFields->hasDay = true;
                    outFields->day = ToPositiveIntegerClamped(val, scriptContext, _u("day"));
                }
            }

            if (includeEras)
            {
                PropertyId eraPid = scriptContext->GetOrAddPropertyIdTracked(_u("era"), 3);
                Var eraVal = JavascriptOperators::GetProperty(bag, eraPid, scriptContext);
                if (!JavascriptOperators::IsUndefined(eraVal))
                {
                    anyDefined = true;
                    outFields->hasEra = true;
                    JavascriptString* eraStr = JavascriptConversion::ToString(eraVal, scriptContext);
                    ScopedAsciiString ascii;
                    if (ascii.Init(eraStr) && ascii.Length() < sizeof(outFields->era))
                    {
                        outFields->eraAsciiValid = true;
                        js_memcpy_s(outFields->era, sizeof(outFields->era), ascii.Data(), ascii.Length() + 1);
                    }
                    else
                    {
                        if (ascii.IsOom())
                        {
                            JavascriptError::ThrowOutOfMemoryError(scriptContext);
                        }
                        outFields->eraAsciiValid = false;
                        outFields->era[0] = '\0';
                    }
                }

                PropertyId eraYearPid = scriptContext->GetOrAddPropertyIdTracked(_u("eraYear"), 7);
                Var eraYearVal = JavascriptOperators::GetProperty(bag, eraYearPid, scriptContext);
                if (!JavascriptOperators::IsUndefined(eraYearVal))
                {
                    anyDefined = true;
                    outFields->hasEraYear = true;
                    outFields->eraYear = ToIntegerWithTruncation(eraYearVal, scriptContext, _u("eraYear"));
                }
            }

            {
                PropertyId monthPid = scriptContext->GetOrAddPropertyIdTracked(_u("month"), 5);
                Var monthVal = JavascriptOperators::GetProperty(bag, monthPid, scriptContext);
                if (!JavascriptOperators::IsUndefined(monthVal))
                {
                    anyDefined = true;
                    outFields->hasMonth = true;
                    outFields->month = ToPositiveIntegerClamped(monthVal, scriptContext, _u("month"));
                }
            }

            {
                PropertyId mcPid = scriptContext->GetOrAddPropertyIdTracked(_u("monthCode"), 9);
                Var mcVal = JavascriptOperators::GetProperty(bag, mcPid, scriptContext);
                if (!JavascriptOperators::IsUndefined(mcVal))
                {
                    anyDefined = true;
                    JavascriptString* mcStr = ToPrimitiveAndRequireString(mcVal, scriptContext, _u("monthCode"));
                    ScopedAsciiString ascii;
                    if (!ascii.Init(mcStr))
                    {
                        if (ascii.IsOom())
                        {
                            JavascriptError::ThrowOutOfMemoryError(scriptContext);
                        }
                        ThrowRangeErrorMessage(scriptContext, _u("Invalid monthCode"));
                    }
                    ParsedMonthCode parsedMc;
                    if (!ParseMonthCodeString(ascii.Data(), ascii.Length(), &parsedMc))
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("Invalid monthCode"));
                    }
                    outFields->hasMonthCode = true;
                    outFields->monthCode = parsedMc;
                }
            }

            if (includeYear)
            {
                PropertyId yearPid = scriptContext->GetOrAddPropertyIdTracked(_u("year"), 4);
                Var yearVal = JavascriptOperators::GetProperty(bag, yearPid, scriptContext);
                if (!JavascriptOperators::IsUndefined(yearVal))
                {
                    anyDefined = true;
                    outFields->hasYear = true;
                    outFields->year = ToIntegerWithTruncation(yearVal, scriptContext, _u("year"));
                }
            }

            if (requireAny && !anyDefined)
            {
                ThrowTypeErrorMessage(scriptContext, _u("Temporal object must define at least one calendar field"));
            }
        }

        CalendarFieldBag IsoDateToBaseCalendarFields(
            TemporalCalendarId cal,
            const IsoDateRecord& iso,
            CalendarResolveType type,
            ScriptContext* scriptContext)
        {
            CalendarDateRecord cd;
            CalendarIsoToDate(cal, iso, &cd, scriptContext);

            CalendarFieldBag bag;
            memset(&bag, 0, sizeof(bag));
            ParsedMonthCode mc;
            bool ok = ParseMonthCodeString(cd.monthCode, strlen(cd.monthCode), &mc);
            Assert(ok);
            (void)ok;

            bag.hasMonthCode = true;
            bag.monthCode = mc;

            if (type == CalendarResolveType::Date || type == CalendarResolveType::YearMonth)
            {
                bag.hasYear = true;
                bag.year = static_cast<double>(cd.year);
            }
            if (type == CalendarResolveType::Date || type == CalendarResolveType::MonthDay)
            {
                bag.hasDay = true;
                bag.day = cd.day;
            }
            return bag;
        }

        CalendarFieldBag CalendarMergeFields(
            TemporalCalendarId cal,
            const CalendarFieldBag& baseFields,
            const CalendarFieldBag& partialFields)
        {
            CalendarFieldBag merged = baseFields;
            bool hasEras = CalendarHasEras(cal);

            if (partialFields.hasDay)
            {
                merged.hasDay = true;
                merged.day = partialFields.day;
            }

            // month vs monthCode mutual exclusion
            if (partialFields.hasMonth || partialFields.hasMonthCode)
            {
                merged.hasMonth = partialFields.hasMonth;
                merged.month = partialFields.month;
                merged.hasMonthCode = partialFields.hasMonthCode;
                merged.monthCode = partialFields.monthCode;
            }

            // year vs (era, eraYear) mutual exclusion (only on calendars that have eras)
            bool partialHasEraFields = hasEras && (partialFields.hasEra || partialFields.hasEraYear);
            if (partialFields.hasYear || partialHasEraFields)
            {
                merged.hasYear = partialFields.hasYear;
                merged.year = partialFields.year;
                merged.hasEra = hasEras && partialFields.hasEra;
                merged.eraAsciiValid = partialFields.eraAsciiValid;
                js_memcpy_s(merged.era, sizeof(merged.era), partialFields.era, sizeof(merged.era));
                merged.hasEraYear = hasEras && partialFields.hasEraYear;
                merged.eraYear = partialFields.eraYear;
            }

            return merged;
        }

        // ---------------------------------------------------------------------
        // CalendarDateFromFields / CalendarYearMonthFromFields / CalendarMonthDayFromFields
        // ---------------------------------------------------------------------
        IsoDateRecord CalendarDateFromFields(
            TemporalCalendarId cal,
            const CalendarFieldBag& fields,
            TemporalOverflow overflow,
            ScriptContext* scriptContext)
        {
            // Step 1: Presence checks -> TypeError BEFORE RangeError!
            bool hasEras = CalendarHasEras(cal);
            if (hasEras && (fields.hasEra != fields.hasEraYear))
            {
                ThrowTypeErrorMessage(scriptContext, _u("Both era and eraYear must be provided together"));
            }
            bool hasYearSpec = fields.hasYear || (hasEras && fields.hasEra && fields.hasEraYear);
            if (!hasYearSpec)
            {
                ThrowTypeErrorMessage(scriptContext, _u("Missing year (or era and eraYear) field"));
            }
            if (!fields.hasMonth && !fields.hasMonthCode)
            {
                ThrowTypeErrorMessage(scriptContext, _u("Missing month or monthCode field"));
            }
            if (!fields.hasDay)
            {
                ThrowTypeErrorMessage(scriptContext, _u("Missing day field"));
            }

            // Step 2: Range & consistency validation -> RangeError
            double arithYearD = ResolveBagArithmeticYear(cal, fields, scriptContext);
            if (arithYearD < -300000.0 || arithYearD > 300000.0)
            {
                ThrowRangeErrorMessage(scriptContext, _u("Year is outside the representable Temporal range"));
            }
            int64 arithYear = static_cast<int64>(arithYearD);

            return ResolveCalendarYmdToIso(
                cal,
                arithYear,
                fields.hasMonth,
                fields.month,
                fields.hasMonthCode,
                fields.monthCode,
                fields.day,
                overflow,
                CalendarResolveType::Date,
                scriptContext);
        }

        IsoDateRecord CalendarYearMonthFromFields(
            TemporalCalendarId cal,
            const CalendarFieldBag& fields,
            TemporalOverflow overflow,
            ScriptContext* scriptContext)
        {
            // Step 1: Presence checks -> TypeError BEFORE RangeError!
            bool hasEras = CalendarHasEras(cal);
            if (hasEras && (fields.hasEra != fields.hasEraYear))
            {
                ThrowTypeErrorMessage(scriptContext, _u("Both era and eraYear must be provided together"));
            }
            bool hasYearSpec = fields.hasYear || (hasEras && fields.hasEra && fields.hasEraYear);
            if (!hasYearSpec)
            {
                ThrowTypeErrorMessage(scriptContext, _u("Missing year (or era and eraYear) field"));
            }
            if (!fields.hasMonth && !fields.hasMonthCode)
            {
                ThrowTypeErrorMessage(scriptContext, _u("Missing month or monthCode field"));
            }

            // Step 2: Range & consistency -> resolve first day of calendar month
            double arithYearD = ResolveBagArithmeticYear(cal, fields, scriptContext);
            if (arithYearD < -300000.0 || arithYearD > 300000.0)
            {
                ThrowRangeErrorMessage(scriptContext, _u("Year is outside the representable Temporal range"));
            }
            int64 arithYear = static_cast<int64>(arithYearD);

            return ResolveCalendarYmdToIso(
                cal,
                arithYear,
                fields.hasMonth,
                fields.month,
                fields.hasMonthCode,
                fields.monthCode,
                1,
                overflow,
                CalendarResolveType::YearMonth,
                scriptContext);
        }

        IsoDateRecord CalendarMonthDayFromFields(
            TemporalCalendarId cal,
            const CalendarFieldBag& fields,
            TemporalOverflow overflow,
            ScriptContext* scriptContext)
        {
            // Step 1: Presence checks -> TypeError BEFORE RangeError!
            bool hasEras = CalendarHasEras(cal);
            if (hasEras && (fields.hasEra != fields.hasEraYear))
            {
                ThrowTypeErrorMessage(scriptContext, _u("Both era and eraYear must be provided together"));
            }
            if (!fields.hasMonth && !fields.hasMonthCode)
            {
                ThrowTypeErrorMessage(scriptContext, _u("Missing month or monthCode field"));
            }
            if (!fields.hasDay)
            {
                ThrowTypeErrorMessage(scriptContext, _u("Missing day field"));
            }

            bool hasYearSpec = fields.hasYear || (hasEras && fields.hasEra && fields.hasEraYear);
            if (fields.hasMonth && !hasYearSpec && cal != TemporalCalendarId::Iso8601)
            {
                ThrowTypeErrorMessage(
                    scriptContext,
                    _u("month without year is only allowed for iso8601 PlainMonthDay"));
            }

            // Case A: ISO 8601 fast path
            if (cal == TemporalCalendarId::Iso8601)
            {
                int32 m = 0;
                if (fields.hasMonthCode)
                {
                    if (!IsValidMonthCodeForCalendar(cal, fields.monthCode))
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("Invalid monthCode for iso8601"));
                    }
                    m = fields.monthCode.monthNumber;
                    if (fields.hasMonth && fields.month != m)
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("Conflicting month and monthCode"));
                    }
                }
                else
                {
                    if (fields.month > 12)
                    {
                        if (overflow == TemporalOverflow::Reject)
                        {
                            ThrowRangeErrorMessage(scriptContext, _u("month out of range"));
                        }
                        m = 12;
                    }
                    else
                    {
                        m = fields.month;
                    }
                }

                int32 refYear = 1972;
                int32 day = fields.day;
                if (hasYearSpec)
                {
                    // ES2026 iso-year-used-only-for-overflow: year is used solely to determine
                    // leap year for Feb 29 overflow, NOT checked against ISODateWithinLimits!
                    double mod400 = std::fmod(fields.year, 400.0);
                    int32 yMod400 = static_cast<int32>(mod400);
                    int32 dimY = IsoDaysInMonth(yMod400, m);
                    if (day > dimY)
                    {
                        if (overflow == TemporalOverflow::Reject)
                        {
                            ThrowRangeErrorMessage(scriptContext, _u("day out of range"));
                        }
                        day = dimY;
                    }
                }
                else
                {
                    int32 dimRef = IsoDaysInMonth(refYear, m);
                    if (day > dimRef)
                    {
                        if (overflow == TemporalOverflow::Reject)
                        {
                            ThrowRangeErrorMessage(scriptContext, _u("day out of range"));
                        }
                        day = dimRef;
                    }
                }
                IsoDateRecord iso;
                iso.year = refYear;
                iso.month = static_cast<uint8>(m);
                iso.day = static_cast<uint8>(day);
                return iso;
            }

            // Case B: Non-ISO calendars
            ParsedMonthCode mc;
            int32 day = fields.day;

            if (hasYearSpec)
            {
                // First resolve full date in the supplied year (early RangeError on out-of-range year)
                IsoDateRecord fullIso = CalendarDateFromFields(cal, fields, overflow, scriptContext);
                CalendarDateRecord cd;
                CalendarIsoToDate(cal, fullIso, &cd, scriptContext);
                bool ok = ParseMonthCodeString(cd.monthCode, strlen(cd.monthCode), &mc);
                Assert(ok);
                (void)ok;
                day = cd.day;
            }
            else
            {
                // No year supplied -> must have monthCode (guaranteed by check above)
                Assert(fields.hasMonthCode);
                mc = fields.monthCode;
                if (!IsValidMonthCodeForCalendar(cal, mc))
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Invalid monthCode for calendar"));
                }
                if (fields.hasMonth)
                {
                    // Overspecified month + monthCode without year: validate for non-lunisolar/non-Hebrew?
                    // Note: for calendars without leap months, month must equal mc.monthNumber!
                    if (cal != TemporalCalendarId::Hebrew &&
                        cal != TemporalCalendarId::Chinese &&
                        cal != TemporalCalendarId::Dangi &&
                        fields.month != mc.monthNumber)
                    {
                        ThrowRangeErrorMessage(scriptContext, _u("Conflicting month and monthCode"));
                    }
                }
            }

            // Clamp/reject day against max possible days for (cal, mc)
            int32 maxDays = MaxPossibleDaysForMonthCode(cal, mc);
            if (day > maxDays)
            {
                if (overflow == TemporalOverflow::Reject)
                {
                    ThrowRangeErrorMessage(scriptContext, _u("day out of range"));
                }
                day = maxDays;
            }

            // Chinese & Dangi leap months: ECMA-402 Table 6
            if ((cal == TemporalCalendarId::Chinese || cal == TemporalCalendarId::Dangi) && mc.isLeapMonth)
            {
                // Indexed by monthNumber - 1 (0..11 => M01L..M12L); 0 means none (nonexistent).
                static const int32 kRefYearDays1To29[12] = {
                    0, 1947, 1966, 1963, 1971, 1960, 1968, 1957, 2014, 1984, 2033, 0
                };
                static const int32 kRefYearDay30[12] = {
                    0, 0, 1955, 1944, 1952, 1941, 1938, 0, 0, 0, 0, 0
                };
                int32 idx = mc.monthNumber - 1;
                int32 refCalYear = (day == 30) ? kRefYearDay30[idx] : kRefYearDays1To29[idx];
                if (refCalYear == 0)
                {
                    if (overflow == TemporalOverflow::Reject)
                    {
                        ThrowRangeErrorMessage(
                            scriptContext,
                            _u("Leap month/day combination does not occur in reference range"));
                    }
                    // Constrain to the corresponding non-leap month (keeping day)!
                    mc.isLeapMonth = false;
                }
                else
                {
                    int32 ordM = 0;
                    if (ResolveMonthCodeInYear(cal, refCalYear, mc, TemporalOverflow::Reject, &ordM, scriptContext))
                    {
                        int32 dim = CalendarDaysInMonth(cal, refCalYear, ordM, scriptContext);
                        if (day <= dim)
                        {
                            return RdToIso(CalendarYmdToRd(cal, refCalYear, ordM, day, scriptContext));
                        }
                    }
                    if (overflow == TemporalOverflow::Reject)
                    {
                        ThrowRangeErrorMessage(
                            scriptContext,
                            _u("Leap month/day combination does not occur in reference range"));
                    }
                    mc.isLeapMonth = false;
                }
            }

            IsoDateRecord refIso;
            if (!FindLatestRefDateLe1972(cal, mc, day, &refIso, scriptContext))
            {
                ThrowRangeErrorMessage(scriptContext, _u("Unable to determine PlainMonthDay reference date"));
            }
            return refIso;
        }

        // ---------------------------------------------------------------------
        // CalendarDateAdd & CalendarDateUntil
        // ---------------------------------------------------------------------
        bool TryCalendarDateAdd(
            TemporalCalendarId cal,
            const IsoDateRecord& iso,
            const CalendarDateDuration& dur,
            TemporalOverflow overflow,
            bool checkIsoDateLimits,
            IsoDateRecord* outIso,
            ScriptContext* scriptContext)
        {
            if (dur.years == 0 && dur.months == 0 && dur.weeks == 0 && dur.days == 0)
            {
                *outIso = iso;
                return true;
            }

            if (dur.years < -1000000LL || dur.years > 1000000LL ||
                dur.months < -12000000LL || dur.months > 12000000LL ||
                dur.weeks < -50000000LL || dur.weeks > 50000000LL ||
                dur.days < -300000000LL || dur.days > 300000000LL)
            {
                return false;
            }

            const int64 minRd = checkIsoDateLimits ? kMinIsoRd : (kMinIsoRd - 40LL);
            const int64 maxRd = checkIsoDateLimits ? kMaxIsoRd : (kMaxIsoRd + 40LL);

            // Fast path when only weeks and/or days are added (calendar-independent!)
            if (dur.years == 0 && dur.months == 0)
            {
                int64 rd = IsoToRd(iso.year, iso.month, iso.day) + dur.weeks * 7LL + dur.days;
                if (rd < minRd || rd > maxRd)
                {
                    return false;
                }
                *outIso = RdToIso(rd);
                return true;
            }

            CalendarDateRecord cd;
            CalendarIsoToDate(cal, iso, &cd, scriptContext);

            int64 y = cd.year;
            int32 ordMonth = cd.month;

            // Step 1: Add years preserving monthCode (resolves leap month using overflow BEFORE adding months!)
            if (dur.years != 0)
            {
                y += dur.years;
                if (y < -300000LL || y > 300000LL)
                {
                    return false;
                }
                ParsedMonthCode mc;
                bool ok = ParseMonthCodeString(cd.monthCode, strlen(cd.monthCode), &mc);
                Assert(ok);
                (void)ok;
                if (!ResolveMonthCodeInYear(cal, y, mc, overflow, &ordMonth, scriptContext))
                {
                    return false;
                }
            }

            // Step 2: Add ordinal months, balancing across years
            if (dur.months != 0)
            {
                if (cal != TemporalCalendarId::Hebrew &&
                    cal != TemporalCalendarId::Chinese &&
                    cal != TemporalCalendarId::Dangi)
                {
                    int64 miy = (cal == TemporalCalendarId::Coptic ||
                        cal == TemporalCalendarId::Ethioaa ||
                        cal == TemporalCalendarId::Ethiopic) ? 13LL : 12LL;
                    int64 totalM = static_cast<int64>(ordMonth - 1) + dur.months;
                    y += FloorDiv64(totalM, miy);
                    ordMonth = static_cast<int32>(FloorMod64(totalM, miy)) + 1;
                }
                else
                {
                    int64 rem = static_cast<int64>(ordMonth - 1) + dur.months;
                    // O(1) bounds pre-check: Hebrew/Chinese/Dangi years have 12 or 13 months.
                    if (rem > 0 && (rem / 13) > (300000LL - y))
                    {
                        return false;
                    }
                    if (rem < 0)
                    {
                        int64 negRem = (rem == std::numeric_limits<int64>::min())
                            ? std::numeric_limits<int64>::max()
                            : -rem;
                        if ((negRem / 13) > (y + 300000LL))
                        {
                            return false;
                        }
                    }

                    const bool isLunisolar = (cal == TemporalCalendarId::Chinese || cal == TemporalCalendarId::Dangi);
#ifdef INTL_ICU
                    const bool useIcuLunisolar = isLunisolar;
                    struct LazyUCalendar
                    {
                        UCalendar* ptr;
                        LazyUCalendar() : ptr(nullptr) {}
                        ~LazyUCalendar()
                        {
                            if (ptr != nullptr)
                            {
                                ucal_close(ptr);
                            }
                        }
                        LazyUCalendar(const LazyUCalendar&) = delete;
                        LazyUCalendar& operator=(const LazyUCalendar&) = delete;
                    };
                    LazyUCalendar icuCal;
                    int32 icuEyOffset = 0;
                    bool icuInitAttempted = false;
                    bool icuReady = false;
                    auto ensureIcuCal = [&]() -> bool
                    {
                        if (!icuInitAttempted)
                        {
                            icuInitAttempted = true;
                            const char* loc = (cal == TemporalCalendarId::Chinese)
                                ? "en@calendar=chinese"
                                : "en@calendar=dangi";
                            UErrorCode st = U_ZERO_ERROR;
                            icuCal.ptr = OpenUtcCalendar(loc, &st, scriptContext);
                            icuReady = (icuCal.ptr != nullptr) &&
                                GetLunisolarEyOffset(icuCal.ptr, cal, &icuEyOffset, scriptContext);
                        }
                        return icuReady;
                    };
#else
                    const bool useIcuLunisolar = false;
#endif
                    if (rem >= 0)
                    {
                        while (true)
                        {
                            if (y > 300000LL)
                            {
                                return false;
                            }
                            if (isLunisolar && rem >= 235)
                            {
                                // Every 19-year Metonic cycle outside ICU's range has exactly 235 months.
                                if (!useIcuLunisolar)
                                {
                                    int64 cycles = rem / 235;
                                    if (cycles > (300000LL - y) / 19 + 1)
                                    {
                                        return false;
                                    }
                                    y += cycles * 19;
                                    rem -= cycles * 235;
                                    continue;
                                }
                                if (y > kLunisolarIcuMaxYear)
                                {
                                    int64 cycles = rem / 235;
                                    if (cycles > (300000LL - y) / 19 + 1)
                                    {
                                        return false;
                                    }
                                    y += cycles * 19;
                                    rem -= cycles * 235;
                                    continue;
                                }
                                if (y < kLunisolarIcuMinYear)
                                {
                                    int64 maxCyclesToMin = (kLunisolarIcuMinYear - y) / 19;
                                    if (maxCyclesToMin > 0)
                                    {
                                        int64 cycles = rem / 235;
                                        if (cycles > maxCyclesToMin)
                                        {
                                            cycles = maxCyclesToMin;
                                        }
                                        y += cycles * 19;
                                        rem -= cycles * 235;
                                        continue;
                                    }
                                }
                            }
                            int32 miy = -1;
#ifdef INTL_ICU
                            if (useIcuLunisolar && y >= kLunisolarIcuMinYear && y <= kLunisolarIcuMaxYear && ensureIcuCal())
                            {
                                miy = IcuLunisolarMonthsInYear(icuCal.ptr, cal, static_cast<int32>(y), icuEyOffset, scriptContext);
                            }
#endif
                            if (miy < 0)
                            {
                                miy = CalendarMonthsInYear(cal, y, scriptContext);
                            }
                            if (rem < miy)
                            {
                                ordMonth = static_cast<int32>(rem) + 1;
                                break;
                            }
                            rem -= miy;
                            ++y;
                        }
                    }
                    else
                    {
                        while (rem < 0)
                        {
                            if (isLunisolar && rem <= -235)
                            {
                                if (!useIcuLunisolar)
                                {
                                    int64 cycles = (-rem) / 235;
                                    if (cycles > (y + 300000LL) / 19 + 1)
                                    {
                                        return false;
                                    }
                                    y -= cycles * 19;
                                    rem += cycles * 235;
                                    continue;
                                }
                                if (y <= kLunisolarIcuMinYear)
                                {
                                    int64 cycles = (-rem) / 235;
                                    if (cycles > (y + 300000LL) / 19 + 1)
                                    {
                                        return false;
                                    }
                                    y -= cycles * 19;
                                    rem += cycles * 235;
                                    continue;
                                }
                                if (y > kLunisolarIcuMaxYear + 1)
                                {
                                    int64 maxCyclesToMax = (y - (kLunisolarIcuMaxYear + 1)) / 19;
                                    if (maxCyclesToMax > 0)
                                    {
                                        int64 cycles = (-rem) / 235;
                                        if (cycles > maxCyclesToMax)
                                        {
                                            cycles = maxCyclesToMax;
                                        }
                                        y -= cycles * 19;
                                        rem += cycles * 235;
                                        continue;
                                    }
                                }
                            }
                            --y;
                            if (y < -300000LL)
                            {
                                return false;
                            }
                            int32 miy = -1;
#ifdef INTL_ICU
                            if (useIcuLunisolar && y >= kLunisolarIcuMinYear && y <= kLunisolarIcuMaxYear && ensureIcuCal())
                            {
                                miy = IcuLunisolarMonthsInYear(icuCal.ptr, cal, static_cast<int32>(y), icuEyOffset, scriptContext);
                            }
#endif
                            if (miy < 0)
                            {
                                miy = CalendarMonthsInYear(cal, y, scriptContext);
                            }
                            rem += miy;
                        }
                        ordMonth = static_cast<int32>(rem) + 1;
                    }
                }
            }

            if (y < -300000LL || y > 300000LL)
            {
                return false;
            }

            // Step 3: Constrain or reject day against target month length
            int32 dim = CalendarDaysInMonth(cal, y, ordMonth, scriptContext);
            int32 day = cd.day;
            if (day > dim)
            {
                if (overflow == TemporalOverflow::Reject)
                {
                    return false;
                }
                day = dim;
            }

            // Step 4: Convert to RD and add weeks*7 + days
            int64 rd = CalendarYmdToRd(cal, y, ordMonth, day, scriptContext);
            rd += dur.weeks * 7LL + dur.days;
            if (rd < minRd || rd > maxRd)
            {
                return false;
            }
            *outIso = RdToIso(rd);
            return true;
        }

        IsoDateRecord CalendarDateAdd(
            TemporalCalendarId cal,
            const IsoDateRecord& iso,
            const CalendarDateDuration& dur,
            TemporalOverflow overflow,
            ScriptContext* scriptContext)
        {
            IsoDateRecord res;
            if (!TryCalendarDateAdd(cal, iso, dur, overflow, true, &res, scriptContext))
            {
                ThrowRangeErrorMessage(scriptContext, _u("Date arithmetic result is outside representable Temporal range"));
            }
            return res;
        }

        CalendarDateDuration CalendarDateUntil(
            TemporalCalendarId cal,
            const IsoDateRecord& one,
            const IsoDateRecord& two,
            TemporalUnit largestUnit,
            ScriptContext* scriptContext)
        {
            CalendarDateDuration result = { 0, 0, 0, 0 };
            int32 sign = CompareIsoDates(two, one);
            if (sign == 0)
            {
                return result;
            }

            int64 rd1 = IsoToRd(one.year, one.month, one.day);
            int64 rd2 = IsoToRd(two.year, two.month, two.day);
            int64 diffDays = rd2 - rd1;

            if (largestUnit == TemporalUnit::Day)
            {
                result.days = diffDays;
                return result;
            }
            if (largestUnit == TemporalUnit::Week)
            {
                result.weeks = diffDays / 7LL;
                result.days = diffDays % 7LL;
                return result;
            }

            CalendarDateRecord c1;
            CalendarDateRecord c2;
            CalendarIsoToDate(cal, one, &c1, scriptContext);
            CalendarIsoToDate(cal, two, &c2, scriptContext);

            auto McKey = [](const ParsedMonthCode& mc) -> int32
            {
                return mc.monthNumber * 2 + (mc.isLeapMonth ? 1 : 0);
            };

            auto CompareSurpasses = [&](int64 y, int32 mcKey, int32 d, int64 ty, int32 tMcKey, int32 td) -> bool
            {
                if (y != ty) return ((y < ty) ? -1 : 1) * sign > 0;
                if (mcKey != tMcKey) return ((mcKey < tMcKey) ? -1 : 1) * sign > 0;
                if (d != td) return ((d < td) ? -1 : 1) * sign > 0;
                return false;
            };

            auto OrdToMcKey = [&](int64 y, int32 ordMonth) -> int32
            {
                if (cal == TemporalCalendarId::Hebrew)
                {
                    int32 mNum = 1;
                    bool isLeap = false;
                    HebrewOrdinalToMonthCode(y, ordMonth, &mNum, &isLeap);
                    return mNum * 2 + (isLeap ? 1 : 0);
                }
                if (cal == TemporalCalendarId::Chinese || cal == TemporalCalendarId::Dangi)
                {
                    LunisolarYearInfo info;
                    GetLunisolarYearInfo(cal, y, &info, scriptContext);
                    if (info.leapMonth > 0)
                    {
                        if (ordMonth == info.leapMonth + 1)
                        {
                            return info.leapMonth * 2 + 1;
                        }
                        if (ordMonth > info.leapMonth + 1)
                        {
                            return (ordMonth - 1) * 2;
                        }
                    }
                    return ordMonth * 2;
                }
                return ordMonth * 2;
            };

            auto StepOneMonth = [&](int64& y, int32& ordMonth, int32 dir)
            {
                if (dir > 0)
                {
                    int32 miy = CalendarMonthsInYear(cal, y, scriptContext);
                    if (ordMonth < miy)
                    {
                        ++ordMonth;
                    }
                    else
                    {
                        ++y;
                        ordMonth = 1;
                    }
                }
                else
                {
                    if (ordMonth > 1)
                    {
                        --ordMonth;
                    }
                    else
                    {
                        --y;
                        ordMonth = CalendarMonthsInYear(cal, y, scriptContext);
                    }
                }
            };

            ParsedMonthCode mc1;
            ParsedMonthCode mc2;
            bool ok1 = ParseMonthCodeString(c1.monthCode, strlen(c1.monthCode), &mc1);
            bool ok2 = ParseMonthCodeString(c2.monthCode, strlen(c2.monthCode), &mc2);
            Assert(ok1 && ok2);
            (void)ok1;
            (void)ok2;
            int32 mcKey1 = McKey(mc1);
            int32 mcKey2 = McKey(mc2);

            if (largestUnit == TemporalUnit::Year)
            {
                // Step 1: O(1) exact year count via ECMA-402 CompareSurpasses.
                // Check both raw monthCode and resolved (constrained) monthCode in targetYear
                // with unconstrained c1.day so leap-month constraining (e.g. Hebrew M05L -> M06,
                // Chinese M06L -> M06) never overshoots c2 or yields opposite-sign residual days.
                int64 years = static_cast<int64>(c2.year) - static_cast<int64>(c1.year);
                if (years != 0)
                {
                    int64 targetY = static_cast<int64>(c1.year) + years;
                    bool surpasses = CompareSurpasses(targetY, mcKey1, c1.day, c2.year, mcKey2, c2.day);
                    if (!surpasses && mc1.isLeapMonth)
                    {
                        int32 resOrd = 0;
                        bool okM = ResolveMonthCodeInYear(cal, targetY, mc1, TemporalOverflow::Constrain, &resOrd, scriptContext);
                        Assert(okM);
                        (void)okM;
                        int32 resMcKey = OrdToMcKey(targetY, resOrd);
                        if (resMcKey != mcKey1)
                        {
                            surpasses = CompareSurpasses(targetY, resMcKey, c1.day, c2.year, mcKey2, c2.day);
                        }
                    }
                    if (surpasses)
                    {
                        years -= sign;
                    }
                }

                // Step 2: Anchor (curY, curOrd) after adding `years` (constraining absent leap month)
                int64 curY = static_cast<int64>(c1.year) + years;
                int32 curOrd = c1.month;
                if (years != 0)
                {
                    bool okM = ResolveMonthCodeInYear(cal, curY, mc1, TemporalOverflow::Constrain, &curOrd, scriptContext);
                    Assert(okM);
                    (void)okM;
                }

                // Step 3: Step months one at a time (at most 13 iterations) using CompareSurpasses
                int64 months = 0;
                while (true)
                {
                    int64 nextY = curY;
                    int32 nextOrd = curOrd;
                    StepOneMonth(nextY, nextOrd, sign);
                    int32 nextMcKey = OrdToMcKey(nextY, nextOrd);
                    if (CompareSurpasses(nextY, nextMcKey, c1.day, c2.year, mcKey2, c2.day))
                    {
                        break;
                    }
                    curY = nextY;
                    curOrd = nextOrd;
                    months += sign;
                }

                int32 dim = CalendarDaysInMonth(cal, curY, curOrd, scriptContext);
                int32 clampedDay = (c1.day > dim) ? dim : c1.day;
                int64 midRd = CalendarYmdToRd(cal, curY, curOrd, clampedDay, scriptContext);
                result.years = years;
                result.months = months;
                result.days = rd2 - midRd;
                return result;
            }

            // largestUnit == Month: exact ordinal month distance between (c1.year, c1.month) and (c2.year, c2.month)
            auto TotalOrdinalMonthsBeforeYear = [&](int64 y) -> int64
            {
                if (cal == TemporalCalendarId::Coptic ||
                    cal == TemporalCalendarId::Ethioaa ||
                    cal == TemporalCalendarId::Ethiopic)
                {
                    return y * 13LL;
                }
                if (cal == TemporalCalendarId::Hebrew)
                {
                    return FloorDiv64(235LL * y - 234LL, 19LL);
                }
                if (cal != TemporalCalendarId::Chinese && cal != TemporalCalendarId::Dangi)
                {
                    return y * 12LL;
                }
                // Chinese / Dangi: Metonic O(1) outside [-5000, +5000], sum inside [-5000, +5000]
                return 0;
            };

            int64 totalMonths = 0;
            if (cal == TemporalCalendarId::Chinese || cal == TemporalCalendarId::Dangi)
            {
                auto MetonicMonthsBeforeOffset = [](int64 off) -> int64
                {
                    int64 cycle = FloorDiv64(off, 19);
                    int32 r = static_cast<int32>(FloorMod64(off, 19));
                    int64 m = cycle * 235LL;
                    for (int32 i = 0; i < r; ++i)
                    {
                        m += MetonicIsLeapPos(i) ? 13LL : 12LL;
                    }
                    return m;
                };

                int64 loY = (c1.year < c2.year) ? c1.year : c2.year;
                int64 hiY = (c1.year < c2.year) ? c2.year : c1.year;
                int64 spanMonths = 0;
#ifdef INTL_ICU
                const bool useIcuLunisolar = true;
#else
                const bool useIcuLunisolar = false;
#endif
                if (!useIcuLunisolar)
                {
                    // Match !INTL_ICU GetLunisolarYearInfo anchor at 1970.
                    spanMonths = MetonicMonthsBeforeOffset(hiY - 1970) - MetonicMonthsBeforeOffset(loY - 1970);
                }
                else
                {
                    // Count months across years [loY, hiY)
                    int64 yCur = loY;
                    if (yCur < kLunisolarIcuMinYear)
                    {
                        int64 segEnd = (hiY < kLunisolarIcuMinYear) ? hiY : kLunisolarIcuMinYear;
                        spanMonths += MetonicMonthsBeforeOffset(segEnd - kLunisolarIcuMinYear) -
                            MetonicMonthsBeforeOffset(yCur - kLunisolarIcuMinYear);
                        yCur = segEnd;
                    }
                    if (yCur < hiY && yCur <= kLunisolarIcuMaxYear)
                    {
                        int64 segEnd = (hiY <= kLunisolarIcuMaxYear + 1) ? hiY : (kLunisolarIcuMaxYear + 1);
#ifdef INTL_ICU
                        spanMonths += CountIcuLunisolarMonthsInRange(cal, yCur, segEnd, scriptContext);
#else
                        for (int64 y = yCur; y < segEnd; ++y)
                        {
                            spanMonths += CalendarMonthsInYear(cal, y, scriptContext);
                        }
#endif
                        yCur = segEnd;
                    }
                    if (yCur < hiY)
                    {
                        spanMonths += MetonicMonthsBeforeOffset(hiY - (kLunisolarIcuMaxYear + 1)) -
                            MetonicMonthsBeforeOffset(yCur - (kLunisolarIcuMaxYear + 1));
                    }
                }

                if (c1.year <= c2.year)
                {
                    totalMonths = spanMonths + (c2.month - c1.month);
                }
                else
                {
                    totalMonths = -spanMonths + (c2.month - c1.month);
                }
            }
            else
            {
                totalMonths = (TotalOrdinalMonthsBeforeYear(c2.year) + c2.month) -
                    (TotalOrdinalMonthsBeforeYear(c1.year) + c1.month);
            }

            int64 curY = c2.year;
            int32 curOrd = c2.month;
            // Check CompareSurpasses on day at (c2.year, c2.month) with unconstrained c1.day
            if (totalMonths != 0 && ((c1.day < c2.day ? -1 : (c1.day > c2.day ? 1 : 0)) * sign > 0))
            {
                totalMonths -= sign;
                StepOneMonth(curY, curOrd, -sign);
            }

            int32 dim = CalendarDaysInMonth(cal, curY, curOrd, scriptContext);
            int32 clampedDay = (c1.day > dim) ? dim : c1.day;
            int64 midRd = CalendarYmdToRd(cal, curY, curOrd, clampedDay, scriptContext);
            result.months = totalMonths;
            result.days = rd2 - midRd;
            return result;
        }
    } // namespace Temporal
} // namespace Js
