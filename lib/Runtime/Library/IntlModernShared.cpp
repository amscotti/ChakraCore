//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#include "RuntimeLibraryPch.h"
#include "Library/IntlModernShared.h"
#include "Library/IntlCollator.h"
#include "Library/IntlNumberFormat.h"
#include "Library/IntlDateTimeFormat.h"

#ifdef INTL_ICU

namespace Js
{
    namespace IntlModern
    {
        namespace
        {
            static const int gIntlModernStateSentinel = 0;

            struct Subtag
            {
                size_t start;
                size_t len;
            };

            template <typename T, size_t StackCap>
            class SmallList
            {
            private:
                T stack[StackCap];
                T* ptr;
                size_t count;
                size_t cap;
                bool oom;

            public:
                SmallList() : ptr(stack), count(0), cap(StackCap), oom(false) {}

                ~SmallList()
                {
                    if (ptr != stack)
                    {
                        NoCheckHeapDeleteArray(cap, ptr);
                    }
                }

                SmallList(const SmallList&) = delete;
                SmallList& operator=(const SmallList&) = delete;

                bool Push(const T& item)
                {
                    if (oom)
                    {
                        return false;
                    }
                    if (count == cap)
                    {
                        if (cap > static_cast<size_t>(INT32_MAX) / 2 || (cap * 2) > SIZE_MAX / sizeof(T))
                        {
                            oom = true;
                            return false;
                        }
                        size_t newCap = cap * 2;
                        T* newPtr = NoCheckHeapNewArray(T, newCap);
                        if (newPtr == nullptr)
                        {
                            oom = true;
                            return false;
                        }
                        js_memcpy_s(newPtr, newCap * sizeof(T), ptr, count * sizeof(T));
                        if (ptr != stack)
                        {
                            NoCheckHeapDeleteArray(cap, ptr);
                        }
                        ptr = newPtr;
                        cap = newCap;
                    }
                    ptr[count++] = item;
                    return true;
                }

                void RemoveAt(size_t index)
                {
                    if (index >= count)
                    {
                        return;
                    }
                    for (size_t i = index + 1; i < count; ++i)
                    {
                        ptr[i - 1] = ptr[i];
                    }
                    --count;
                }

                void Clear() { count = 0; }
                size_t Count() const { return count; }
                bool IsOom() const { return oom; }
                T& operator[](size_t index) { return ptr[index]; }
                const T& operator[](size_t index) const { return ptr[index]; }
            };

            class CharBuffer
            {
            private:
                char stackBuf[256];
                char* buf;
                size_t len;
                size_t cap;
                bool oom;

            public:
                CharBuffer() : buf(stackBuf), len(0), cap(sizeof(stackBuf)), oom(false)
                {
                    stackBuf[0] = '\0';
                }

                ~CharBuffer()
                {
                    if (buf != stackBuf)
                    {
                        NoCheckHeapDeleteArray(cap, buf);
                    }
                }

                CharBuffer(const CharBuffer&) = delete;
                CharBuffer& operator=(const CharBuffer&) = delete;

                bool EnsureAdditional(size_t add)
                {
                    if (oom)
                    {
                        return false;
                    }
                    if (len + add + 1 <= cap)
                    {
                        return true;
                    }
                    size_t newCap = cap * 2;
                    while (newCap < len + add + 1)
                    {
                        if (newCap > (size_t)INT32_MAX / 2)
                        {
                            oom = true;
                            return false;
                        }
                        newCap *= 2;
                    }
                    char* newBuf = NoCheckHeapNewArray(char, newCap);
                    if (newBuf == nullptr)
                    {
                        oom = true;
                        return false;
                    }
                    js_memcpy_s(newBuf, newCap, buf, len + 1);
                    if (buf != stackBuf)
                    {
                        NoCheckHeapDeleteArray(cap, buf);
                    }
                    buf = newBuf;
                    cap = newCap;
                    return true;
                }

                bool Append(const char* s, size_t n)
                {
                    if (n == 0)
                    {
                        return !oom;
                    }
                    if (!EnsureAdditional(n))
                    {
                        return false;
                    }
                    js_memcpy_s(buf + len, cap - len, s, n);
                    len += n;
                    buf[len] = '\0';
                    return true;
                }

                bool AppendChar(char c)
                {
                    return Append(&c, 1);
                }

                bool AppendSz(const char* s)
                {
                    return s != nullptr ? Append(s, strlen(s)) : !oom;
                }

                bool AppendLower(const char* s, size_t n)
                {
                    if (!EnsureAdditional(n))
                    {
                        return false;
                    }
                    for (size_t i = 0; i < n; ++i)
                    {
                        buf[len + i] = ToAsciiLower(s[i]);
                    }
                    len += n;
                    buf[len] = '\0';
                    return true;
                }

                bool AppendUpper(const char* s, size_t n)
                {
                    if (!EnsureAdditional(n))
                    {
                        return false;
                    }
                    for (size_t i = 0; i < n; ++i)
                    {
                        buf[len + i] = ToAsciiUpper(s[i]);
                    }
                    len += n;
                    buf[len] = '\0';
                    return true;
                }

                bool AppendTitle(const char* s, size_t n)
                {
                    if (!EnsureAdditional(n))
                    {
                        return false;
                    }
                    for (size_t i = 0; i < n; ++i)
                    {
                        buf[len + i] = (i == 0) ? ToAsciiUpper(s[i]) : ToAsciiLower(s[i]);
                    }
                    len += n;
                    buf[len] = '\0';
                    return true;
                }

                Subtag AppendSliceLower(const char* s, size_t n)
                {
                    size_t start = len;
                    if (!AppendLower(s, n))
                    {
                        return Subtag{ 0, 0 };
                    }
                    return Subtag{ start, n };
                }

                Subtag AppendSliceSz(const char* s)
                {
                    size_t start = len;
                    size_t n = s != nullptr ? strlen(s) : 0;
                    if (!Append(s, n))
                    {
                        return Subtag{ 0, 0 };
                    }
                    return Subtag{ start, n };
                }

                Subtag AppendSliceUpper(const char* s, size_t n)
                {
                    size_t start = len;
                    if (!AppendUpper(s, n))
                    {
                        return Subtag{ 0, 0 };
                    }
                    return Subtag{ start, n };
                }

                Subtag AppendSliceTitle(const char* s, size_t n)
                {
                    size_t start = len;
                    if (!AppendTitle(s, n))
                    {
                        return Subtag{ 0, 0 };
                    }
                    return Subtag{ start, n };
                }

                void Clear()
                {
                    len = 0;
                    buf[0] = '\0';
                }

                const char* Data() const { return buf; }
                size_t Length() const { return len; }
                bool IsOom() const { return oom; }
            };

            bool IsAllAlpha(const char* s, size_t len)
            {
                for (size_t i = 0; i < len; ++i)
                {
                    if (!IsAsciiAlpha(s[i]))
                    {
                        return false;
                    }
                }
                return true;
            }

            bool IsAllDigit(const char* s, size_t len)
            {
                for (size_t i = 0; i < len; ++i)
                {
                    if (!IsAsciiDigit(s[i]))
                    {
                        return false;
                    }
                }
                return true;
            }

            bool IsAllAlnum(const char* s, size_t len)
            {
                for (size_t i = 0; i < len; ++i)
                {
                    if (!IsAsciiAlnum(s[i]))
                    {
                        return false;
                    }
                }
                return true;
            }

            bool SubtagEqualsIgnoreCase(const char* a, size_t aLen, const char* b, size_t bLen)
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

            int CompareSlices(const char* a, size_t aLen, const char* b, size_t bLen)
            {
                size_t minLen = (aLen < bLen) ? aLen : bLen;
                for (size_t i = 0; i < minLen; ++i)
                {
                    unsigned char ac = static_cast<unsigned char>(a[i]);
                    unsigned char bc = static_cast<unsigned char>(b[i]);
                    if (ac != bc)
                    {
                        return (ac < bc) ? -1 : 1;
                    }
                }
                if (aLen == bLen)
                {
                    return 0;
                }
                return (aLen < bLen) ? -1 : 1;
            }

            bool SplitSubtags(const char* tag, size_t len, SmallList<Subtag, 64>& out)
            {
                if (tag == nullptr || len == 0 || tag[0] == '-' || tag[len - 1] == '-')
                {
                    return false;
                }
                size_t start = 0;
                for (size_t i = 0; i < len; ++i)
                {
                    char ch = tag[i];
                    if (ch == '-')
                    {
                        if (i == start || !out.Push(Subtag{ start, i - start }))
                        {
                            return false;
                        }
                        start = i + 1;
                    }
                    else if (!IsAsciiAlnum(ch))
                    {
                        return false;
                    }
                }
                if (start >= len)
                {
                    return false;
                }
                return out.Push(Subtag{ start, len - start });
            }

            struct Key2
            {
                char k0;
                char k1;
            };

            bool ParseUnicodeLanguageIdAt(const char* tag, const SmallList<Subtag, 64>& subtags, size_t& pos)
            {
                size_t count = subtags.Count();
                if (pos >= count)
                {
                    return false;
                }
                const Subtag& lang = subtags[pos];
                if (!IsUnicodeLanguageSubtag(tag + lang.start, lang.len))
                {
                    return false;
                }
                ++pos;

                if (pos < count && IsUnicodeScriptSubtag(tag + subtags[pos].start, subtags[pos].len))
                {
                    ++pos;
                }

                if (pos < count && IsUnicodeRegionSubtag(tag + subtags[pos].start, subtags[pos].len))
                {
                    ++pos;
                }

                size_t variantStart = pos;
                while (pos < count && IsUnicodeVariantSubtag(tag + subtags[pos].start, subtags[pos].len))
                {
                    const Subtag& cur = subtags[pos];
                    for (size_t prev = variantStart; prev < pos; ++prev)
                    {
                        if (SubtagEqualsIgnoreCase(
                                tag + subtags[prev].start, subtags[prev].len,
                                tag + cur.start, cur.len))
                        {
                            return false;
                        }
                    }
                    ++pos;
                }

                return true;
            }

            bool ValidateUnicodeLanguageTagInternal(const char* tag, size_t len, bool* outOom)
            {
                if (outOom != nullptr)
                {
                    *outOom = false;
                }

                SmallList<Subtag, 64> subtags;
                if (!SplitSubtags(tag, len, subtags))
                {
                    if (outOom != nullptr && subtags.IsOom())
                    {
                        *outOom = true;
                    }
                    return false;
                }

                size_t pos = 0;
                if (!ParseUnicodeLanguageIdAt(tag, subtags, pos))
                {
                    return false;
                }

                uint64 seenSingletons = 0;
                size_t count = subtags.Count();
                while (pos < count)
                {
                    const Subtag& sigTag = subtags[pos++];
                    if (sigTag.len != 1)
                    {
                        return false;
                    }

                    char sig = ToAsciiLower(tag[sigTag.start]);
                    uint64 bit = (sig >= '0' && sig <= '9')
                        ? (1ULL << (sig - '0'))
                        : (1ULL << (10 + (sig - 'a')));
                    if ((seenSingletons & bit) != 0)
                    {
                        return false;
                    }
                    seenSingletons |= bit;

                    if (sig == 'x')
                    {
                        if (pos >= count)
                        {
                            return false;
                        }
                        while (pos < count)
                        {
                            const Subtag& pu = subtags[pos++];
                            if (pu.len < 1 || pu.len > 8)
                            {
                                return false;
                            }
                        }
                        break;
                    }
                    else if (sig == 'u')
                    {
                        if (pos >= count)
                        {
                            return false;
                        }
                        bool hasUItem = false;
                        while (pos < count && subtags[pos].len >= 3 && subtags[pos].len <= 8)
                        {
                            hasUItem = true;
                            ++pos;
                        }

                        while (pos < count && subtags[pos].len != 1)
                        {
                            const Subtag& ukey = subtags[pos];
                            if (ukey.len != 2 ||
                                !IsAsciiAlnum(tag[ukey.start]) ||
                                !IsAsciiAlpha(tag[ukey.start + 1]))
                            {
                                return false;
                            }
                            hasUItem = true;
                            ++pos;

                            while (pos < count && subtags[pos].len >= 3 && subtags[pos].len <= 8)
                            {
                                ++pos;
                            }
                        }

                        if (!hasUItem)
                        {
                            return false;
                        }
                    }
                    else if (sig == 't')
                    {
                        if (pos >= count)
                        {
                            return false;
                        }
                        bool hasTContent = false;
                        if (IsUnicodeLanguageSubtag(tag + subtags[pos].start, subtags[pos].len))
                        {
                            if (!ParseUnicodeLanguageIdAt(tag, subtags, pos))
                            {
                                return false;
                            }
                            hasTContent = true;
                        }

                        SmallList<Key2, 16> seenTKeys;
                        while (pos < count && subtags[pos].len != 1)
                        {
                            const Subtag& tkey = subtags[pos];
                            if (tkey.len != 2 ||
                                !IsAsciiAlpha(tag[tkey.start]) ||
                                !IsAsciiDigit(tag[tkey.start + 1]))
                            {
                                return false;
                            }
                            char tk0 = ToAsciiLower(tag[tkey.start]);
                            char tk1 = tag[tkey.start + 1];
                            for (size_t i = 0; i < seenTKeys.Count(); ++i)
                            {
                                if (seenTKeys[i].k0 == tk0 && seenTKeys[i].k1 == tk1)
                                {
                                    return false;
                                }
                            }
                            if (!seenTKeys.Push(Key2{ tk0, tk1 }))
                            {
                                if (outOom != nullptr && seenTKeys.IsOom())
                                {
                                    *outOom = true;
                                }
                                return false;
                            }
                            ++pos;

                            size_t tvalCount = 0;
                            while (pos < count && subtags[pos].len >= 3 && subtags[pos].len <= 8)
                            {
                                ++tvalCount;
                                ++pos;
                            }
                            if (tvalCount == 0)
                            {
                                return false;
                            }
                            hasTContent = true;
                        }

                        if (!hasTContent)
                        {
                            return false;
                        }
                    }
                    else
                    {
                        size_t extCount = 0;
                        while (pos < count && subtags[pos].len >= 2 && subtags[pos].len <= 8)
                        {
                            ++extCount;
                            ++pos;
                        }
                        if (extCount == 0)
                        {
                            return false;
                        }
                    }
                }

                return true;
            }

            struct AliasBundles
            {
                UResourceBundle* meta;
                UResourceBundle* alias;
                UResourceBundle* language;
                UResourceBundle* script;
                UResourceBundle* territory;
                UResourceBundle* variant;
                UResourceBundle* subdivision;

                AliasBundles() :
                    meta(nullptr),
                    alias(nullptr),
                    language(nullptr),
                    script(nullptr),
                    territory(nullptr),
                    variant(nullptr),
                    subdivision(nullptr)
                {
                }

                ~AliasBundles()
                {
                    if (subdivision != nullptr) ures_close(subdivision);
                    if (variant != nullptr) ures_close(variant);
                    if (territory != nullptr) ures_close(territory);
                    if (script != nullptr) ures_close(script);
                    if (language != nullptr) ures_close(language);
                    if (alias != nullptr) ures_close(alias);
                    if (meta != nullptr) ures_close(meta);
                }

                AliasBundles(const AliasBundles&) = delete;
                AliasBundles& operator=(const AliasBundles&) = delete;

                void Init()
                {
                    UErrorCode err = U_ZERO_ERROR;
                    meta = ures_openDirect(nullptr, "metadata", &err);
                    if (U_FAILURE(err) || meta == nullptr)
                    {
                        if (meta != nullptr) { ures_close(meta); meta = nullptr; }
                        return;
                    }
                    alias = ures_getByKey(meta, "alias", nullptr, &err);
                    if (U_FAILURE(err) || alias == nullptr)
                    {
                        if (alias != nullptr) { ures_close(alias); alias = nullptr; }
                        return;
                    }

                    auto openSub = [&](const char* key) -> UResourceBundle* {
                        UErrorCode e = U_ZERO_ERROR;
                        UResourceBundle* sub = ures_getByKey(alias, key, nullptr, &e);
                        if (U_FAILURE(e) && sub != nullptr)
                        {
                            ures_close(sub);
                            sub = nullptr;
                        }
                        return U_SUCCESS(e) ? sub : nullptr;
                    };

                    language = openSub("language");
                    script = openSub("script");
                    territory = openSub("territory");
                    variant = openSub("variant");
                    subdivision = openSub("subdivision");
                }
            };

            bool LookupAliasReplacement(UResourceBundle* table, const char* key, CharBuffer& out)
            {
                out.Clear();
                if (table == nullptr || key == nullptr || key[0] == '\0')
                {
                    return false;
                }
                UErrorCode err = U_ZERO_ERROR;
                PlatformAgnostic::ICUHelpers::ScopedUResourceBundle entry(ures_getByKey(table, key, nullptr, &err));
                if (U_FAILURE(err) || entry == nullptr)
                {
                    return false;
                }
                int32_t repLen = 0;
                const UChar* repU = ures_getStringByKey(entry, "replacement", &repLen, &err);
                if (U_FAILURE(err) || repU == nullptr || repLen <= 0)
                {
                    return false;
                }
                for (int32_t i = 0; i < repLen; ++i)
                {
                    if (!out.AppendChar(static_cast<char>(repU[i] & 0xFF)))
                    {
                        return false;
                    }
                }
                return true;
            }

            void ExtractFirstSpaceToken(const char* src, size_t len, char* dst, size_t dstCap)
            {
                size_t n = 0;
                while (n < len && src[n] != ' ' && n + 1 < dstCap)
                {
                    dst[n] = src[n];
                    ++n;
                }
                dst[n] = '\0';
            }

            bool SpaceListContainsToken(const char* list, size_t listLen, const char* token, size_t tokenLen)
            {
                if (tokenLen == 0)
                {
                    return false;
                }
                size_t pos = 0;
                while (pos < listLen)
                {
                    while (pos < listLen && list[pos] == ' ')
                    {
                        ++pos;
                    }
                    size_t start = pos;
                    while (pos < listLen && list[pos] != ' ')
                    {
                        ++pos;
                    }
                    if (pos - start == tokenLen && strncmp(list + start, token, tokenLen) == 0)
                    {
                        return true;
                    }
                }
                return false;
            }

            struct CanonicalLangId
            {
                Subtag lang;
                Subtag script;
                Subtag region;
                SmallList<Subtag, 16> variants;

                CanonicalLangId() : lang{ 0, 0 }, script{ 0, 0 }, region{ 0, 0 } {}
            };

            bool BuildLanguageIdFromSubtags(
                const char* src,
                const SmallList<Subtag, 64>& subtags,
                size_t& pos,
                CharBuffer& pool,
                CanonicalLangId& out)
            {
                size_t count = subtags.Count();
                if (pos >= count || !IsUnicodeLanguageSubtag(src + subtags[pos].start, subtags[pos].len))
                {
                    return false;
                }
                out.lang = pool.AppendSliceLower(src + subtags[pos].start, subtags[pos].len);
                ++pos;

                if (pos < count && IsUnicodeScriptSubtag(src + subtags[pos].start, subtags[pos].len))
                {
                    out.script = pool.AppendSliceTitle(src + subtags[pos].start, subtags[pos].len);
                    ++pos;
                }
                if (pos < count && IsUnicodeRegionSubtag(src + subtags[pos].start, subtags[pos].len))
                {
                    out.region = pool.AppendSliceUpper(src + subtags[pos].start, subtags[pos].len);
                    ++pos;
                }
                while (pos < count && IsUnicodeVariantSubtag(src + subtags[pos].start, subtags[pos].len))
                {
                    Subtag v = pool.AppendSliceLower(src + subtags[pos].start, subtags[pos].len);
                    out.variants.Push(v);
                    ++pos;
                }
                return !pool.IsOom() && !out.variants.IsOom();
            }

            void ApplyLanguageReplacementTokens(
                CanonicalLangId& lid,
                const char* rep,
                size_t repLen,
                CharBuffer& pool)
            {
                char firstRep[64];
                ExtractFirstSpaceToken(rep, repLen, firstRep, sizeof(firstRep));

                size_t tokStart = 0;
                size_t firstLen = strlen(firstRep);
                size_t idx = 0;
                while (tokStart <= firstLen)
                {
                    size_t tokEnd = tokStart;
                    while (tokEnd < firstLen && firstRep[tokEnd] != '_' && firstRep[tokEnd] != '-')
                    {
                        ++tokEnd;
                    }
                    size_t tokLen = tokEnd - tokStart;
                    const char* tok = firstRep + tokStart;
                    if (tokLen > 0)
                    {
                        if (idx == 0)
                        {
                            lid.lang = pool.AppendSliceLower(tok, tokLen);
                        }
                        else if (IsUnicodeScriptSubtag(tok, tokLen))
                        {
                            if (lid.script.len == 0)
                            {
                                lid.script = pool.AppendSliceTitle(tok, tokLen);
                            }
                        }
                        else if (IsUnicodeRegionSubtag(tok, tokLen))
                        {
                            if (lid.region.len == 0)
                            {
                                lid.region = pool.AppendSliceUpper(tok, tokLen);
                            }
                        }
                        else if (IsUnicodeVariantSubtag(tok, tokLen))
                        {
                            lid.variants.Push(pool.AppendSliceLower(tok, tokLen));
                        }
                    }
                    ++idx;
                    if (tokEnd >= firstLen)
                    {
                        break;
                    }
                    tokStart = tokEnd + 1;
                }
            }

            void SortAndDedupVariants(CanonicalLangId& lid, const CharBuffer& pool)
            {
                size_t n = lid.variants.Count();
                if (n <= 1)
                {
                    return;
                }
                const char* base = pool.Data();
                for (size_t i = 0; i + 1 < n; ++i)
                {
                    for (size_t j = i + 1; j < n; ++j)
                    {
                        if (CompareSlices(
                                base + lid.variants[j].start, lid.variants[j].len,
                                base + lid.variants[i].start, lid.variants[i].len) < 0)
                        {
                            Subtag tmp = lid.variants[i];
                            lid.variants[i] = lid.variants[j];
                            lid.variants[j] = tmp;
                        }
                    }
                }
                size_t writeIdx = 0;
                for (size_t i = 0; i < n; ++i)
                {
                    if (writeIdx == 0 ||
                        CompareSlices(
                            base + lid.variants[writeIdx - 1].start, lid.variants[writeIdx - 1].len,
                            base + lid.variants[i].start, lid.variants[i].len) != 0)
                    {
                        lid.variants[writeIdx++] = lid.variants[i];
                    }
                }
                while (lid.variants.Count() > writeIdx)
                {
                    lid.variants.RemoveAt(lid.variants.Count() - 1);
                }
            }

            bool CanonicalizeLangId(
                CanonicalLangId& lid,
                CharBuffer& pool,
                const AliasBundles& bundles)
            {
                SortAndDedupVariants(lid, pool);

                CharBuffer repBuf;
                CharBuffer keyBuf;
                bool langMatched = false;

                // Step 1: lang[_region][_variant]
                if (lid.region.len > 0 && lid.variants.Count() > 0)
                {
                    for (size_t i = 0; i < lid.variants.Count(); ++i)
                    {
                        keyBuf.Clear();
                        keyBuf.Append(pool.Data() + lid.lang.start, lid.lang.len);
                        keyBuf.AppendChar('_');
                        keyBuf.Append(pool.Data() + lid.region.start, lid.region.len);
                        keyBuf.AppendChar('_');
                        keyBuf.Append(pool.Data() + lid.variants[i].start, lid.variants[i].len);
                        if (LookupAliasReplacement(bundles.language, keyBuf.Data(), repBuf))
                        {
                            lid.variants.RemoveAt(i);
                            lid.region = Subtag{ 0, 0 };
                            ApplyLanguageReplacementTokens(lid, repBuf.Data(), repBuf.Length(), pool);
                            langMatched = true;
                            break;
                        }
                    }
                }

                // Step 2: lang[_variant]
                if (!langMatched && lid.variants.Count() > 0)
                {
                    for (size_t i = 0; i < lid.variants.Count(); ++i)
                    {
                        keyBuf.Clear();
                        keyBuf.Append(pool.Data() + lid.lang.start, lid.lang.len);
                        keyBuf.AppendChar('_');
                        keyBuf.Append(pool.Data() + lid.variants[i].start, lid.variants[i].len);
                        if (LookupAliasReplacement(bundles.language, keyBuf.Data(), repBuf))
                        {
                            lid.variants.RemoveAt(i);
                            ApplyLanguageReplacementTokens(lid, repBuf.Data(), repBuf.Length(), pool);
                            langMatched = true;
                            break;
                        }
                    }
                    // Legacy ICU rule for hy-arevela -> hy when script & region are absent
                    if (!langMatched &&
                        lid.lang.len == 2 &&
                        strncmp(pool.Data() + lid.lang.start, "hy", 2) == 0 &&
                        lid.script.len == 0 &&
                        lid.region.len == 0)
                    {
                        for (size_t i = 0; i < lid.variants.Count(); ++i)
                        {
                            if (lid.variants[i].len == 7 &&
                                strncmp(pool.Data() + lid.variants[i].start, "arevela", 7) == 0)
                            {
                                lid.variants.RemoveAt(i);
                                langMatched = true;
                                break;
                            }
                        }
                    }
                }

                // Step 3: lang[_region]
                if (!langMatched && lid.region.len > 0)
                {
                    keyBuf.Clear();
                    keyBuf.Append(pool.Data() + lid.lang.start, lid.lang.len);
                    keyBuf.AppendChar('_');
                    keyBuf.Append(pool.Data() + lid.region.start, lid.region.len);
                    if (LookupAliasReplacement(bundles.language, keyBuf.Data(), repBuf))
                    {
                        lid.region = Subtag{ 0, 0 };
                        ApplyLanguageReplacementTokens(lid, repBuf.Data(), repBuf.Length(), pool);
                        langMatched = true;
                    }
                }

                // Step 4: lang
                if (!langMatched)
                {
                    keyBuf.Clear();
                    keyBuf.Append(pool.Data() + lid.lang.start, lid.lang.len);
                    if (LookupAliasReplacement(bundles.language, keyBuf.Data(), repBuf))
                    {
                        ApplyLanguageReplacementTokens(lid, repBuf.Data(), repBuf.Length(), pool);
                    }
                }

                // Script alias
                if (lid.script.len > 0)
                {
                    keyBuf.Clear();
                    keyBuf.Append(pool.Data() + lid.script.start, lid.script.len);
                    if (LookupAliasReplacement(bundles.script, keyBuf.Data(), repBuf))
                    {
                        char tok[16];
                        ExtractFirstSpaceToken(repBuf.Data(), repBuf.Length(), tok, sizeof(tok));
                        if (tok[0] != '\0')
                        {
                            lid.script = pool.AppendSliceTitle(tok, strlen(tok));
                        }
                    }
                }

                // Territory alias
                if (lid.region.len > 0)
                {
                    keyBuf.Clear();
                    keyBuf.Append(pool.Data() + lid.region.start, lid.region.len);
                    if (LookupAliasReplacement(bundles.territory, keyBuf.Data(), repBuf))
                    {
                        char chosen[16];
                        ExtractFirstSpaceToken(repBuf.Data(), repBuf.Length(), chosen, sizeof(chosen));

                        bool hasMultiple = false;
                        for (size_t i = 0; i < repBuf.Length(); ++i)
                        {
                            if (repBuf.Data()[i] == ' ')
                            {
                                hasMultiple = true;
                                break;
                            }
                        }

                        if (hasMultiple)
                        {
                            char baseIcu[32];
                            CharBuffer baseBuf;
                            baseBuf.Append(pool.Data() + lid.lang.start, lid.lang.len);
                            if (lid.script.len > 0)
                            {
                                baseBuf.AppendChar('_');
                                baseBuf.Append(pool.Data() + lid.script.start, lid.script.len);
                            }
                            if (baseBuf.Length() < sizeof(baseIcu))
                            {
                                js_memcpy_s(baseIcu, sizeof(baseIcu), baseBuf.Data(), baseBuf.Length() + 1);
                                UErrorCode err = U_ZERO_ERROR;
                                char maxLoc[ULOC_FULLNAME_CAPACITY] = { 0 };
                                int32_t mlen = uloc_addLikelySubtags(baseIcu, maxLoc, static_cast<int32_t>(sizeof(maxLoc)), &err);
                                if (!ICU_FAILURE(err) && mlen > 0 && static_cast<size_t>(mlen) < sizeof(maxLoc))
                                {
                                    char country[16] = { 0 };
                                    UErrorCode cErr = U_ZERO_ERROR;
                                    int32_t clen = uloc_getCountry(maxLoc, country, static_cast<int32_t>(sizeof(country)), &cErr);
                                    if (!ICU_FAILURE(cErr) && clen > 0 && static_cast<size_t>(clen) < sizeof(country) &&
                                        SpaceListContainsToken(repBuf.Data(), repBuf.Length(), country, static_cast<size_t>(clen)))
                                    {
                                        js_memcpy_s(chosen, sizeof(chosen), country, static_cast<size_t>(clen) + 1);
                                    }
                                }
                            }
                        }

                        if (chosen[0] != '\0')
                        {
                            lid.region = pool.AppendSliceUpper(chosen, strlen(chosen));
                        }
                    }
                }

                // Paired variant alias: hepburn-heploc -> alalc97
                bool hasHepburn = false;
                size_t hepburnIdx = static_cast<size_t>(-1);
                bool hasHeploc = false;
                for (size_t i = 0; i < lid.variants.Count(); ++i)
                {
                    const char* vptr = pool.Data() + lid.variants[i].start;
                    size_t vlen = lid.variants[i].len;
                    if (vlen == 7 && strncmp(vptr, "hepburn", 7) == 0)
                    {
                        hasHepburn = true;
                        hepburnIdx = i;
                    }
                    else if (vlen == 6 && strncmp(vptr, "heploc", 6) == 0)
                    {
                        hasHeploc = true;
                    }
                }
                if (hasHepburn && hasHeploc)
                {
                    lid.variants.RemoveAt(hepburnIdx);
                }

                // Variant alias
                for (size_t i = 0; i < lid.variants.Count(); ++i)
                {
                    keyBuf.Clear();
                    keyBuf.Append(pool.Data() + lid.variants[i].start, lid.variants[i].len);
                    if (LookupAliasReplacement(bundles.variant, keyBuf.Data(), repBuf))
                    {
                        char tok[32];
                        ExtractFirstSpaceToken(repBuf.Data(), repBuf.Length(), tok, sizeof(tok));
                        if (tok[0] != '\0')
                        {
                            lid.variants[i] = pool.AppendSliceLower(tok, strlen(tok));
                        }
                    }
                }

                SortAndDedupVariants(lid, pool);
                return !pool.IsOom() && !repBuf.IsOom() && !keyBuf.IsOom();
            }

            bool EmitLangId(const CanonicalLangId& lid, const CharBuffer& pool, CharBuffer& out, bool lowercaseAll = false)
            {
                const char* base = pool.Data();
                if (!out.Append(base + lid.lang.start, lid.lang.len))
                {
                    return false;
                }
                if (lid.script.len > 0)
                {
                    if (!out.AppendChar('-') ||
                        !(lowercaseAll ? out.AppendLower(base + lid.script.start, lid.script.len)
                                       : out.Append(base + lid.script.start, lid.script.len)))
                    {
                        return false;
                    }
                }
                if (lid.region.len > 0)
                {
                    if (!out.AppendChar('-') ||
                        !(lowercaseAll ? out.AppendLower(base + lid.region.start, lid.region.len)
                                       : out.Append(base + lid.region.start, lid.region.len)))
                    {
                        return false;
                    }
                }
                for (size_t i = 0; i < lid.variants.Count(); ++i)
                {
                    if (!out.AppendChar('-') || !out.Append(base + lid.variants[i].start, lid.variants[i].len))
                    {
                        return false;
                    }
                }
                return true;
            }

            struct KeyValueSlice
            {
                Subtag key;
                Subtag value;
            };

            struct ExtSpan
            {
                char singleton;
                size_t startSubtag;
                size_t endSubtag;
            };

            bool CanonicalizeFullTag(
                const char* tag,
                size_t len,
                CharBuffer& out,
                bool* outOom)
            {
                if (outOom != nullptr)
                {
                    *outOom = false;
                }

                SmallList<Subtag, 64> subtags;
                if (!SplitSubtags(tag, len, subtags))
                {
                    if (outOom != nullptr && subtags.IsOom())
                    {
                        *outOom = true;
                    }
                    return false;
                }

                CharBuffer pool;
                CanonicalLangId mainLid;
                size_t pos = 0;
                if (!BuildLanguageIdFromSubtags(tag, subtags, pos, pool, mainLid))
                {
                    if (outOom != nullptr && (pool.IsOom() || mainLid.variants.IsOom()))
                    {
                        *outOom = true;
                    }
                    return false;
                }

                AliasBundles bundles;
                bundles.Init();

                if (!CanonicalizeLangId(mainLid, pool, bundles))
                {
                    if (outOom != nullptr)
                    {
                        *outOom = true;
                    }
                    return false;
                }

                if (!EmitLangId(mainLid, pool, out))
                {
                    if (outOom != nullptr)
                    {
                        *outOom = true;
                    }
                    return false;
                }

                SmallList<ExtSpan, 16> exts;
                ExtSpan privateUse = { '\0', 0, 0 };
                bool hasPrivateUse = false;

                size_t count = subtags.Count();
                while (pos < count)
                {
                    char sig = ToAsciiLower(tag[subtags[pos].start]);
                    ++pos;
                    size_t startIdx = pos;
                    if (sig == 'x')
                    {
                        privateUse = ExtSpan{ 'x', startIdx, count };
                        hasPrivateUse = true;
                        break;
                    }
                    while (pos < count && subtags[pos].len != 1)
                    {
                        ++pos;
                    }
                    if (!exts.Push(ExtSpan{ sig, startIdx, pos }))
                    {
                        if (outOom != nullptr)
                        {
                            *outOom = true;
                        }
                        return false;
                    }
                }

                // Sort extensions alphabetically by singleton
                for (size_t i = 0; i + 1 < exts.Count(); ++i)
                {
                    for (size_t j = i + 1; j < exts.Count(); ++j)
                    {
                        if (static_cast<unsigned char>(exts[j].singleton) < static_cast<unsigned char>(exts[i].singleton))
                        {
                            ExtSpan tmp = exts[i];
                            exts[i] = exts[j];
                            exts[j] = tmp;
                        }
                    }
                }

                for (size_t e = 0; e < exts.Count(); ++e)
                {
                    const ExtSpan& ext = exts[e];
                    if (!out.AppendChar('-') || !out.AppendChar(ext.singleton))
                    {
                        if (outOom != nullptr) *outOom = true;
                        return false;
                    }

                    if (ext.singleton == 'u')
                    {
                        SmallList<Subtag, 16> attrs;
                        SmallList<KeyValueSlice, 16> kws;
                        size_t p = ext.startSubtag;

                        while (p < ext.endSubtag && subtags[p].len >= 3)
                        {
                            Subtag attrSub = pool.AppendSliceLower(tag + subtags[p].start, subtags[p].len);
                            if (pool.IsOom())
                            {
                                if (outOom != nullptr) *outOom = true;
                                return false;
                            }
                            ++p;

                            // Deduplicate attributes (first wins per UTS #35 / ECMA-402)
                            bool dupAttr = false;
                            for (size_t i = 0; i < attrs.Count(); ++i)
                            {
                                if (CompareSlices(
                                        pool.Data() + attrs[i].start, attrs[i].len,
                                        pool.Data() + attrSub.start, attrSub.len) == 0)
                                {
                                    dupAttr = true;
                                    break;
                                }
                            }
                            if (!dupAttr)
                            {
                                if (!attrs.Push(attrSub))
                                {
                                    if (outOom != nullptr) *outOom = true;
                                    return false;
                                }
                            }
                        }

                        // Sort attributes
                        for (size_t i = 0; i + 1 < attrs.Count(); ++i)
                        {
                            for (size_t j = i + 1; j < attrs.Count(); ++j)
                            {
                                if (CompareSlices(
                                        pool.Data() + attrs[j].start, attrs[j].len,
                                        pool.Data() + attrs[i].start, attrs[i].len) < 0)
                                {
                                    Subtag tmp = attrs[i];
                                    attrs[i] = attrs[j];
                                    attrs[j] = tmp;
                                }
                            }
                        }

                        while (p < ext.endSubtag)
                        {
                            Subtag keySub = pool.AppendSliceLower(tag + subtags[p].start, subtags[p].len);
                            if (pool.IsOom())
                            {
                                if (outOom != nullptr) *outOom = true;
                                return false;
                            }
                            ++p;

                            CharBuffer typeJoin;
                            size_t valCount = 0;
                            while (p < ext.endSubtag && subtags[p].len >= 3)
                            {
                                if (valCount > 0)
                                {
                                    typeJoin.AppendChar('-');
                                }
                                typeJoin.AppendLower(tag + subtags[p].start, subtags[p].len);
                                if (typeJoin.IsOom())
                                {
                                    if (outOom != nullptr) *outOom = true;
                                    return false;
                                }
                                ++valCount;
                                ++p;
                            }

                            // Duplicate keyword check: first wins per UTS #35
                            bool dupKey = false;
                            for (size_t i = 0; i < kws.Count(); ++i)
                            {
                                if (CompareSlices(
                                        pool.Data() + kws[i].key.start, kws[i].key.len,
                                        pool.Data() + keySub.start, keySub.len) == 0)
                                {
                                    dupKey = true;
                                    break;
                                }
                            }
                            if (dupKey)
                            {
                                continue;
                            }

                            Subtag valSub = { 0, 0 };
                            if (valCount > 0)
                            {
                                char keySz[4] = { 0 };
                                js_memcpy_s(keySz, sizeof(keySz), pool.Data() + keySub.start, keySub.len);
                                keySz[keySub.len] = '\0';

                                if ((strcmp(keySz, "sd") == 0 || strcmp(keySz, "rg") == 0) && valCount == 1)
                                {
                                    CharBuffer subRep;
                                    if (LookupAliasReplacement(bundles.subdivision, typeJoin.Data(), subRep))
                                    {
                                        char tok[32];
                                        ExtractFirstSpaceToken(subRep.Data(), subRep.Length(), tok, sizeof(tok));
                                        if (tok[0] != '\0')
                                        {
                                            typeJoin.Clear();
                                            typeJoin.AppendLower(tok, strlen(tok));
                                        }
                                    }
                                    if (subRep.IsOom() || typeJoin.IsOom())
                                    {
                                        if (outOom != nullptr) *outOom = true;
                                        return false;
                                    }
                                }
                                else
                                {
                                    const char* canonType = uloc_toUnicodeLocaleType(keySz, typeJoin.Data());
                                    if (canonType != nullptr && canonType[0] != '\0' && canonType != typeJoin.Data())
                                    {
                                        CharBuffer tmpCanon;
                                        tmpCanon.AppendLower(canonType, strlen(canonType));
                                        if (tmpCanon.IsOom())
                                        {
                                            if (outOom != nullptr) *outOom = true;
                                            return false;
                                        }
                                        typeJoin.Clear();
                                        typeJoin.Append(tmpCanon.Data(), tmpCanon.Length());
                                        if (typeJoin.IsOom())
                                        {
                                            if (outOom != nullptr) *outOom = true;
                                            return false;
                                        }
                                    }
                                }

                                if (strcmp(typeJoin.Data(), "true") != 0)
                                {
                                    valSub = pool.AppendSliceLower(typeJoin.Data(), typeJoin.Length());
                                    if (pool.IsOom())
                                    {
                                        if (outOom != nullptr) *outOom = true;
                                        return false;
                                    }
                                }
                            }

                            if (!kws.Push(KeyValueSlice{ keySub, valSub }))
                            {
                                if (outOom != nullptr) *outOom = true;
                                return false;
                            }
                        }

                        if (attrs.IsOom() || kws.IsOom())
                        {
                            if (outOom != nullptr) *outOom = true;
                            return false;
                        }

                        // Sort keywords by key
                        for (size_t i = 0; i + 1 < kws.Count(); ++i)
                        {
                            for (size_t j = i + 1; j < kws.Count(); ++j)
                            {
                                if (CompareSlices(
                                        pool.Data() + kws[j].key.start, kws[j].key.len,
                                        pool.Data() + kws[i].key.start, kws[i].key.len) < 0)
                                {
                                    KeyValueSlice tmp = kws[i];
                                    kws[i] = kws[j];
                                    kws[j] = tmp;
                                }
                            }
                        }

                        for (size_t i = 0; i < attrs.Count(); ++i)
                        {
                            out.AppendChar('-');
                            out.Append(pool.Data() + attrs[i].start, attrs[i].len);
                        }
                        for (size_t i = 0; i < kws.Count(); ++i)
                        {
                            out.AppendChar('-');
                            out.Append(pool.Data() + kws[i].key.start, kws[i].key.len);
                            if (kws[i].value.len > 0)
                            {
                                out.AppendChar('-');
                                out.Append(pool.Data() + kws[i].value.start, kws[i].value.len);
                            }
                        }
                    }
                    else if (ext.singleton == 't')
                    {
                        size_t p = ext.startSubtag;
                        if (p < ext.endSubtag && IsUnicodeLanguageSubtag(tag + subtags[p].start, subtags[p].len))
                        {
                            CanonicalLangId tlang;
                            if (!BuildLanguageIdFromSubtags(tag, subtags, p, pool, tlang) ||
                                !CanonicalizeLangId(tlang, pool, bundles))
                            {
                                if (outOom != nullptr) *outOom = true;
                                return false;
                            }
                            out.AppendChar('-');
                            EmitLangId(tlang, pool, out, true);
                        }

                        SmallList<KeyValueSlice, 16> tfields;
                        while (p < ext.endSubtag)
                        {
                            Subtag tkSub = pool.AppendSliceLower(tag + subtags[p].start, subtags[p].len);
                            if (pool.IsOom())
                            {
                                if (outOom != nullptr) *outOom = true;
                                return false;
                            }
                            ++p;

                            CharBuffer tvalJoin;
                            size_t valCount = 0;
                            while (p < ext.endSubtag && subtags[p].len >= 3)
                            {
                                if (valCount > 0)
                                {
                                    tvalJoin.AppendChar('-');
                                }
                                tvalJoin.AppendLower(tag + subtags[p].start, subtags[p].len);
                                if (tvalJoin.IsOom())
                                {
                                    if (outOom != nullptr) *outOom = true;
                                    return false;
                                }
                                ++valCount;
                                ++p;
                            }

                            char tkeySz[4] = { 0 };
                            js_memcpy_s(tkeySz, sizeof(tkeySz), pool.Data() + tkSub.start, tkSub.len);
                            tkeySz[tkSub.len] = '\0';

                            const char* canonTVal = uloc_toUnicodeLocaleType(tkeySz, tvalJoin.Data());
                            Subtag tvSub = (canonTVal != nullptr && canonTVal[0] != '\0')
                                ? pool.AppendSliceLower(canonTVal, strlen(canonTVal))
                                : pool.AppendSliceLower(tvalJoin.Data(), tvalJoin.Length());
                            if (pool.IsOom() || !tfields.Push(KeyValueSlice{ tkSub, tvSub }))
                            {
                                if (outOom != nullptr) *outOom = true;
                                return false;
                            }
                        }

                        if (tfields.IsOom())
                        {
                            if (outOom != nullptr) *outOom = true;
                            return false;
                        }

                        for (size_t i = 0; i + 1 < tfields.Count(); ++i)
                        {
                            for (size_t j = i + 1; j < tfields.Count(); ++j)
                            {
                                if (CompareSlices(
                                        pool.Data() + tfields[j].key.start, tfields[j].key.len,
                                        pool.Data() + tfields[i].key.start, tfields[i].key.len) < 0)
                                {
                                    KeyValueSlice tmp = tfields[i];
                                    tfields[i] = tfields[j];
                                    tfields[j] = tmp;
                                }
                            }
                        }

                        for (size_t i = 0; i < tfields.Count(); ++i)
                        {
                            out.AppendChar('-');
                            out.Append(pool.Data() + tfields[i].key.start, tfields[i].key.len);
                            out.AppendChar('-');
                            out.Append(pool.Data() + tfields[i].value.start, tfields[i].value.len);
                        }
                    }
                    else
                    {
                        for (size_t p = ext.startSubtag; p < ext.endSubtag; ++p)
                        {
                            out.AppendChar('-');
                            out.AppendLower(tag + subtags[p].start, subtags[p].len);
                        }
                    }
                }

                if (hasPrivateUse)
                {
                    out.Append("-x", 2);
                    for (size_t p = privateUse.startSubtag; p < privateUse.endSubtag; ++p)
                    {
                        out.AppendChar('-');
                        out.AppendLower(tag + subtags[p].start, subtags[p].len);
                    }
                }

                if (out.IsOom() || pool.IsOom())
                {
                    if (outOom != nullptr)
                    {
                        *outOom = true;
                    }
                    return false;
                }
                return true;
            }

            JavascriptString* TransformLikelySubtags(
                const char* canonicalTag,
                size_t len,
                bool maximize,
                ScriptContext* scriptContext)
            {
                SmallList<Subtag, 64> subtags;
                if (!SplitSubtags(canonicalTag, len, subtags))
                {
                    return CreateAsciiString(canonicalTag, len, scriptContext);
                }

                CharBuffer pool;
                CanonicalLangId lid;
                size_t pos = 0;
                if (!BuildLanguageIdFromSubtags(canonicalTag, subtags, pos, pool, lid))
                {
                    return CreateAsciiString(canonicalTag, len, scriptContext);
                }

                CharBuffer icuBase;
                icuBase.Append(pool.Data() + lid.lang.start, lid.lang.len);
                if (lid.script.len > 0)
                {
                    icuBase.AppendChar('_');
                    icuBase.Append(pool.Data() + lid.script.start, lid.script.len);
                }
                if (lid.region.len > 0)
                {
                    icuBase.AppendChar('_');
                    icuBase.Append(pool.Data() + lid.region.start, lid.region.len);
                }

                if (icuBase.IsOom())
                {
                    JavascriptError::ThrowOutOfMemoryError(scriptContext);
                }

                UErrorCode err = U_ZERO_ERROR;
                char transformedIcu[ULOC_FULLNAME_CAPACITY] = { 0 };
                int32_t tlen = maximize
                    ? uloc_addLikelySubtags(icuBase.Data(), transformedIcu, static_cast<int32_t>(sizeof(transformedIcu)), &err)
                    : uloc_minimizeSubtags(icuBase.Data(), transformedIcu, static_cast<int32_t>(sizeof(transformedIcu)), &err);
                if (ICU_FAILURE(err) || tlen <= 0 || static_cast<size_t>(tlen) >= sizeof(transformedIcu))
                {
                    return CreateAsciiString(canonicalTag, len, scriptContext);
                }

                err = U_ZERO_ERROR;
                char bcpBase[ULOC_FULLNAME_CAPACITY] = { 0 };
                int32_t blen = uloc_toLanguageTag(transformedIcu, bcpBase, static_cast<int32_t>(sizeof(bcpBase)), FALSE, &err);
                if (ICU_FAILURE(err) || blen <= 0 || static_cast<size_t>(blen) >= sizeof(bcpBase))
                {
                    return CreateAsciiString(canonicalTag, len, scriptContext);
                }

                CharBuffer finalOut;
                finalOut.Append(bcpBase, static_cast<size_t>(blen));
                for (size_t i = 0; i < lid.variants.Count(); ++i)
                {
                    finalOut.AppendChar('-');
                    finalOut.Append(pool.Data() + lid.variants[i].start, lid.variants[i].len);
                }
                if (pos < subtags.Count())
                {
                    size_t extStart = subtags[pos].start;
                    finalOut.AppendChar('-');
                    finalOut.Append(canonicalTag + extStart, len - extStart);
                }
                if (finalOut.IsOom())
                {
                    JavascriptError::ThrowOutOfMemoryError(scriptContext);
                }
                return CreateAsciiString(finalOut.Data(), finalOut.Length(), scriptContext);
            }

            bool IcuLocaleIdMatchesTag(const char* icuLocaleId, const char* bcp47NoExt, size_t tagLen)
            {
                if (icuLocaleId == nullptr)
                {
                    return false;
                }
                size_t icuLen = strlen(icuLocaleId);
                if (icuLen != tagLen)
                {
                    return false;
                }
                for (size_t i = 0; i < tagLen; ++i)
                {
                    char a = icuLocaleId[i];
                    char b = bcp47NoExt[i];
                    if (a == '_')
                    {
                        a = '-';
                    }
                    if (ToAsciiLower(a) != ToAsciiLower(b))
                    {
                        return false;
                    }
                }
                return true;
            }

            // The ICU availability lists are immutable process data; cache exact
            // tag probes unless IntlPlatform hooks are active. The cache is a
            // thread-local direct-mapped table with no GC or allocator ownership.
            const size_t kLocaleAvailabilityCacheSize = 128;
            const size_t kLocaleAvailabilityKeyCap = ULOC_FULLNAME_CAPACITY;
            static_assert(ULOC_FULLNAME_CAPACITY <= UINT16_MAX, "locale cache key length");

            struct LocaleAvailabilityCacheEntry
            {
                uint16_t state; // 0 empty, 1 unavailable, 2 available
                uint16_t length;
                uint8_t kind;
                char key[kLocaleAvailabilityKeyCap];
            };

            bool IsExactLocaleAvailableUncached(
                IntlModernKind kind,
                const char* bcp47NoExt,
                size_t tagLen)
            {
                auto matchesList = [&](const char* candidate, size_t candLen) -> bool
                {
                    if (kind == IntlModernKind::Collator)
                    {
                        int32_t total = ucol_countAvailable();
                        for (int32_t i = 0; i < total; ++i)
                        {
                            if (IcuLocaleIdMatchesTag(ucol_getAvailable(i), candidate, candLen))
                            {
                                return true;
                            }
                        }
                        return false;
                    }

                    if (kind == IntlModernKind::NumberFormat)
                    {
                        int32_t total = unum_countAvailable();
                        for (int32_t i = 0; i < total; ++i)
                        {
                            if (IcuLocaleIdMatchesTag(unum_getAvailable(i), candidate, candLen))
                            {
                                return true;
                            }
                        }
                        return false;
                    }

                    if (kind == IntlModernKind::DateTimeFormat)
                    {
                        int32_t total = udat_countAvailable();
                        for (int32_t i = 0; i < total; ++i)
                        {
                            if (IcuLocaleIdMatchesTag(udat_getAvailable(i), candidate, candLen))
                            {
                                return true;
                            }
                        }
                        return false;
                    }

                    if (kind == IntlModernKind::Segmenter)
                    {
                        int32_t total = ubrk_countAvailable();
                        for (int32_t i = 0; i < total; ++i)
                        {
                            if (IcuLocaleIdMatchesTag(ubrk_getAvailable(i), candidate, candLen))
                            {
                                return true;
                            }
                        }
                        return false;
                    }

                    int32_t total = uloc_countAvailable();
                    for (int32_t i = 0; i < total; ++i)
                    {
                        if (IcuLocaleIdMatchesTag(uloc_getAvailable(i), candidate, candLen))
                        {
                            return true;
                        }
                    }
                    return false;
                };

                if (matchesList(bcp47NoExt, tagLen))
                {
                    return true;
                }

                if (tagLen > 0 && tagLen < ULOC_FULLNAME_CAPACITY)
                {
                    char icuId[ULOC_FULLNAME_CAPACITY] = { 0 };
                    for (size_t i = 0; i < tagLen; ++i)
                    {
                        icuId[i] = (bcp47NoExt[i] == '-') ? '_' : bcp47NoExt[i];
                    }
                    icuId[tagLen] = '\0';

                    UErrorCode err = U_ZERO_ERROR;
                    char likelyBuf[ULOC_FULLNAME_CAPACITY] = { 0 };
                    int32_t likelyLen = uloc_addLikelySubtags(icuId, likelyBuf, static_cast<int32_t>(sizeof(likelyBuf)), &err);
                    if (U_SUCCESS(err) && likelyLen > 0 && static_cast<size_t>(likelyLen) < sizeof(likelyBuf))
                    {
                        for (int32_t i = 0; i < likelyLen; ++i)
                        {
                            if (likelyBuf[i] == '_')
                            {
                                likelyBuf[i] = '-';
                            }
                        }
                        return matchesList(likelyBuf, static_cast<size_t>(likelyLen));
                    }
                }

                return false;
            }

            bool IsExactLocaleAvailable(
                IntlModernKind kind,
                const char* bcp47NoExt,
                size_t tagLen,
                ScriptContext* scriptContext)
            {
                if (CONFIG_FLAG(IntlPlatform) && scriptContext != nullptr)
                {
                    const char16* hookName = nullptr;
                    if (kind == IntlModernKind::Collator)
                    {
                        hookName = _u("isCollatorLocaleAvailable");
                    }
                    else if (kind == IntlModernKind::PluralRules)
                    {
                        hookName = _u("isPRLocaleAvailable");
                    }
                    else if (kind == IntlModernKind::NumberFormat)
                    {
                        hookName = _u("isNFLocaleAvailable");
                    }
                    else if (kind == IntlModernKind::DateTimeFormat)
                    {
                        hookName = _u("isDTFLocaleAvailable");
                    }

                    if (hookName != nullptr)
                    {
                        JavascriptLibrary* library = scriptContext->GetLibrary();
                        DynamicObject* intlObj = (library != nullptr) ? library->GetIntlObject() : nullptr;
                        if (intlObj != nullptr)
                        {
                            bool hasPlatformResult = false;
                            Var res = nullptr;
                            BEGIN_SAFE_REENTRANT_CALL(scriptContext->GetThreadContext())
                            {
                                Var platformVar = JavascriptOperators::GetPropertyNoCache(intlObj, PropertyIds::platform, scriptContext);
                                if (VarIs<RecyclableObject>(platformVar))
                                {
                                    RecyclableObject* platformObj = VarTo<RecyclableObject>(platformVar);
                                    PropertyId availPid = scriptContext->GetOrAddPropertyIdTracked(
                                        hookName, static_cast<charcount_t>(wcslen(hookName)));
                                    Var fnVar = JavascriptOperators::GetPropertyNoCache(platformObj, availPid, scriptContext);
                                    if (VarIs<JavascriptFunction>(fnVar))
                                    {
                                        JavascriptFunction* fn = VarTo<JavascriptFunction>(fnVar);
                                        JavascriptString* tagStr = CreateAsciiString(bcp47NoExt, tagLen, scriptContext);
                                        Var callArgs[] = { platformObj, tagStr };
                                        res = JavascriptFunction::CallFunction<true>(
                                            fn,
                                            fn->GetEntryPoint(),
                                            Arguments(CallInfo(CallFlags_Value, _countof(callArgs)), callArgs));
                                        hasPlatformResult = true;
                                    }
                                }
                            }
                            END_SAFE_REENTRANT_CALL
                            if (hasPlatformResult)
                            {
                                return JavascriptConversion::ToBoolean(res, scriptContext) != FALSE;
                            }
                        }
                    }
                }

                thread_local LocaleAvailabilityCacheEntry cache[kLocaleAvailabilityCacheSize] = {};
                const bool useCache = !CONFIG_FLAG(IntlPlatform) && tagLen < kLocaleAvailabilityKeyCap;
                uint32_t hash = 2166136261u;
                LocaleAvailabilityCacheEntry* entry = nullptr;
                if (useCache)
                {
                    hash = (hash ^ static_cast<uint8_t>(kind)) * 16777619u;
                    for (size_t i = 0; i < tagLen; ++i)
                    {
                        hash = (hash ^ static_cast<uint8_t>(ToAsciiLower(bcp47NoExt[i]))) * 16777619u;
                    }
                    entry = &cache[hash & (kLocaleAvailabilityCacheSize - 1)];
                    if (entry->state != 0 &&
                        entry->kind == static_cast<uint8_t>(kind) &&
                        entry->length == tagLen)
                    {
                        bool same = true;
                        for (size_t i = 0; i < tagLen; ++i)
                        {
                            if (entry->key[i] != ToAsciiLower(bcp47NoExt[i]))
                            {
                                same = false;
                                break;
                            }
                        }
                        if (same)
                        {
                            return entry->state == 2;
                        }
                    }
                }

                bool available = IsExactLocaleAvailableUncached(kind, bcp47NoExt, tagLen);
                if (useCache)
                {
                    entry->state = available ? 2 : 1;
                    entry->length = static_cast<uint16_t>(tagLen);
                    entry->kind = static_cast<uint8_t>(kind);
                    for (size_t i = 0; i < tagLen; ++i)
                    {
                        entry->key[i] = ToAsciiLower(bcp47NoExt[i]);
                    }
                }
                return available;
            }

            bool StripUnicodeAndPrivateExtensions(const char* tag, size_t len, size_t* outBaseLen)
            {
                SmallList<Subtag, 64> subtags;
                if (!SplitSubtags(tag, len, subtags))
                {
                    return false;
                }
                size_t endLen = len;
                for (size_t i = 1; i < subtags.Count(); ++i)
                {
                    if (subtags[i].len == 1)
                    {
                        endLen = subtags[i].start - 1;
                        break;
                    }
                }
                *outBaseLen = endLen;
                return true;
            }

            bool BestAvailableLocale(
                IntlModernKind kind,
                const char* candidate,
                size_t candidateLen,
                char* outBuf,
                size_t outCap,
                size_t* outLen,
                ScriptContext* scriptContext = nullptr)
            {
                if (candidateLen == 0 || candidateLen >= outCap)
                {
                    return false;
                }
                js_memcpy_s(outBuf, outCap, candidate, candidateLen);
                outBuf[candidateLen] = '\0';
                size_t curLen = candidateLen;

                while (curLen > 0)
                {
                    if (IsExactLocaleAvailable(kind, outBuf, curLen, scriptContext))
                    {
                        *outLen = curLen;
                        return true;
                    }

                    size_t pos = curLen;
                    while (pos > 0 && outBuf[pos - 1] != '-')
                    {
                        --pos;
                    }
                    if (pos == 0)
                    {
                        return false;
                    }
                    --pos;
                    if (pos >= 2 && outBuf[pos - 2] == '-')
                    {
                        pos -= 2;
                    }
                    curLen = pos;
                    outBuf[curLen] = '\0';
                }

                return false;
            }

            bool ExtractNumberingSystemFromTag(const char* tag, size_t len, char* outNu, size_t outCap)
            {
                SmallList<Subtag, 64> subtags;
                if (!SplitSubtags(tag, len, subtags))
                {
                    return false;
                }
                size_t count = subtags.Count();
                for (size_t i = 1; i < count; ++i)
                {
                    if (subtags[i].len == 1)
                    {
                        char sig = ToAsciiLower(tag[subtags[i].start]);
                        if (sig == 'x')
                        {
                            break;
                        }
                        if (sig == 'u')
                        {
                            size_t pos = i + 1;
                            while (pos < count && subtags[pos].len >= 3)
                            {
                                ++pos;
                            }
                            while (pos < count && subtags[pos].len != 1)
                            {
                                const Subtag& k = subtags[pos++];
                                char k0 = ToAsciiLower(tag[k.start]);
                                char k1 = (k.len == 2) ? ToAsciiLower(tag[k.start + 1]) : '\0';
                                size_t valStart = pos;
                                size_t valCount = 0;
                                while (pos < count && subtags[pos].len >= 3)
                                {
                                    ++valCount;
                                    ++pos;
                                }
                                if (k.len == 2 && k0 == 'n' && k1 == 'u' && valCount == 1)
                                {
                                    const Subtag& val = subtags[valStart];
                                    if (val.len < outCap)
                                    {
                                        for (size_t j = 0; j < val.len; ++j)
                                        {
                                            outNu[j] = ToAsciiLower(tag[val.start + j]);
                                        }
                                        outNu[val.len] = '\0';
                                        return true;
                                    }
                                    return false;
                                }
                            }
                            break;
                        }
                    }
                }
                return false;
            }

            void GetDefaultNumberingSystemForLocale(const char* icuLocaleId, char* outNu, size_t outCap)
            {
                UErrorCode err = U_ZERO_ERROR;
                PlatformAgnostic::ICUHelpers::ScopedUNumberingSystem ns(unumsys_open(icuLocaleId, &err));
                if (U_SUCCESS(err) && ns != nullptr && !unumsys_isAlgorithmic(ns))
                {
                    const char* name = unumsys_getName(ns);
                    if (name != nullptr)
                    {
                        size_t nlen = strlen(name);
                        if (nlen > 0 && nlen < outCap)
                        {
                            js_memcpy_s(outNu, outCap, name, nlen + 1);
                            return;
                        }
                    }
                }
                js_memcpy_s(outNu, outCap, "latn", 5);
            }
        } // namespace

        IntlModernState::IntlModernState(IntlModernKind kind) :
            HiddenObjectState(&gIntlModernStateSentinel, HiddenObjectStateDomain::IntlModern, static_cast<uint8>(kind))
        {
        }

        bool IntlModernState::IsValidState() const
        {
            return MatchesDomain(&gIntlModernStateSentinel, HiddenObjectStateDomain::IntlModern);
        }

        bool SetState(DynamicObject* obj, IntlModernState* state)
        {
            Assert(obj != nullptr && state != nullptr);
            return obj->SetInternalProperty(InternalPropertyIds::HiddenObject, state, PropertyOperation_None, nullptr) != FALSE;
        }

        IntlModernState* TryGetRawState(Var val, IntlModernKind kind)
        {
            DynamicObject* obj = nullptr;
            if (kind == IntlModernKind::BoundFunction)
            {
                if (VarIs<JavascriptFunction>(val))
                {
                    obj = UnsafeVarTo<DynamicObject>(val);
                }
            }
            else
            {
                obj = DynamicObject::TryVarToBaseDynamicObject(val);
            }

            HiddenObjectState* baseState = TryGetHiddenObjectState(
                obj,
                &gIntlModernStateSentinel,
                HiddenObjectStateDomain::IntlModern);
            if (baseState == nullptr || baseState->GetRawKind() != static_cast<uint8>(kind))
            {
                return nullptr;
            }

            return static_cast<IntlModernState*>(baseState);
        }

        class IntlBoundState : public IntlModernState
        {
        private:
            Field(IntlModernState*) target;

        public:
            explicit IntlBoundState(IntlModernState* target) :
                IntlModernState(IntlModernKind::BoundFunction),
                target(target)
            {
            }

            static IntlBoundState* New(Recycler* recycler, IntlModernState* target)
            {
                return RecyclerNewWithBarrierFinalized(recycler, IntlBoundState, target);
            }

            IntlModernState* GetTarget() const { return target; }

            virtual void Dispose(bool /* isShutdown */) override
            {
                target = nullptr;
                InvalidateMagic();
            }
        };

        RuntimeFunction* CreateBoundIntlFunction(
            JavascriptLibrary* library,
            FunctionInfo* functionInfo,
            int length,
            IntlModernState* target)
        {
            Assert(library != nullptr && functionInfo != nullptr && target != nullptr);
            RuntimeFunction* fn = IntlModernBuiltIns::CreateBoundFunctionImpl(library, functionInfo, length);
            IntlBoundState* boundState = IntlBoundState::New(library->GetRecycler(), target);
            BOOL attached = fn->SetInternalProperty(
                InternalPropertyIds::HiddenObject,
                boundState,
                PropertyOperationFlags::PropertyOperation_Force,
                nullptr);
            AssertOrFailFast(attached != FALSE);
            return fn;
        }

        IntlModernState* TryGetBoundTargetRaw(Var fnVal, IntlModernKind expectedTargetKind)
        {
            IntlBoundState* boundState = TryGetState<IntlBoundState>(fnVal, IntlModernKind::BoundFunction);
            if (boundState == nullptr || !boundState->IsValidState())
            {
                return nullptr;
            }
            IntlModernState* target = boundState->GetTarget();
            if (target == nullptr || !target->IsValidState() || target->GetKind() != expectedTargetKind)
            {
                return nullptr;
            }
            return target;
        }

        void ThrowInvalidReceiverTypeError(ScriptContext* scriptContext, const char16* methodName)
        {
            JavascriptError::ThrowTypeError(
                scriptContext,
                JSERR_FunctionArgument_NeedObject,
                methodName != nullptr ? methodName : _u("Intl"));
        }

        JavascriptString* GetLocaleTagFromState(IntlModernState* localeState)
        {
            if (localeState == nullptr || !localeState->IsValidState())
            {
                return nullptr;
            }
            return localeState->GetLocaleTag();
        }

        JavascriptString* TryGetLocaleTagIfLocaleObject(Var val)
        {
            IntlModernState* state = TryGetRawState(val, IntlModernKind::Locale);
            return GetLocaleTagFromState(state);
        }

        DynamicObject* OrdinaryCreateFromConstructor(
            Var newTarget,
            ScriptContext* scriptContext,
            DynamicObject* (JavascriptLibrary::*getProto)() const)
        {
            Assert(newTarget != nullptr && scriptContext != nullptr);
            if (!VarIs<RecyclableObject>(newTarget))
            {
                JavascriptError::ThrowTypeError(scriptContext, JSERR_NeedObject);
            }

            RecyclableObject* newTargetObj = VarTo<RecyclableObject>(newTarget);
            Var proto = JavascriptOperators::GetPropertyNoCache(newTargetObj, PropertyIds::prototype, scriptContext);
            RecyclableObject* targetProto = nullptr;
            if (JavascriptOperators::IsObject(proto))
            {
                targetProto = VarTo<RecyclableObject>(proto);
            }
            else
            {
                ScriptContext* realmCtx = JavascriptOperators::GetFunctionRealm(newTargetObj, scriptContext);
                if (realmCtx == nullptr)
                {
                    realmCtx = scriptContext;
                }

                JavascriptLibrary* realmLib = realmCtx->GetLibrary();
                realmLib->EnsureIntlObjectReady();
                DynamicObject* defaultProto = (realmLib->*getProto)();
                if (defaultProto == nullptr)
                {
                    JavascriptLibrary* curLib = scriptContext->GetLibrary();
                    curLib->EnsureIntlObjectReady();
                    defaultProto = (curLib->*getProto)();
                }
                Assert(defaultProto != nullptr);
                targetProto = defaultProto;
            }

            if (CrossSite::NeedMarshalVar(targetProto, scriptContext))
            {
                Var marshaled = CrossSite::MarshalVar(scriptContext, targetProto);
                if (JavascriptOperators::IsObject(marshaled))
                {
                    targetProto = VarTo<RecyclableObject>(marshaled);
                }
            }
            return scriptContext->GetLibrary()->CreateObject(targetProto);
        }

        DynamicObject* RegisterIntlClass(
            JavascriptLibrary* library,
            DynamicObject* intlObject,
            const char16* className,
            FunctionInfo* ctorInfo,
            int length,
            const char16* toStringTag,
            DynamicObject* prototypeParent,
            RuntimeFunction** outCtor)
        {
            return IntlModernBuiltIns::RegisterClassImpl(
                library,
                intlObject,
                className,
                ctorInfo,
                length,
                toStringTag,
                prototypeParent,
                outCtor);
        }

        JavascriptFunction* AddIntlMethod(
            JavascriptLibrary* library,
            DynamicObject* obj,
            const char16* methodName,
            FunctionInfo* functionInfo,
            int length)
        {
            return IntlModernBuiltIns::AddMethodImpl(library, obj, methodName, functionInfo, length);
        }

        RuntimeFunction* AddIntlGetter(
            JavascriptLibrary* library,
            DynamicObject* obj,
            const char16* propName,
            FunctionInfo* functionInfo)
        {
            return IntlModernBuiltIns::AddGetterImpl(library, obj, propName, functionInfo);
        }

        DynamicObject* CreatePlainDataObject(ScriptContext* scriptContext)
        {
            Assert(scriptContext != nullptr);
            return scriptContext->GetLibrary()->CreateObject();
        }

        void SetDataProperty(DynamicObject* obj, PropertyId propId, Var value)
        {
            Assert(obj != nullptr && value != nullptr);
            ScriptContext* objCtx = obj->GetScriptContext();
            if (CrossSite::NeedMarshalVar(value, objCtx))
            {
                value = CrossSite::MarshalVar(objCtx, value);
            }
            obj->SetPropertyWithAttributes(propId, value, PropertyDynamicTypeDefaults, nullptr, PropertyOperation_None, SideEffects_None);
        }

        void SetDataProperty(DynamicObject* obj, const char16* propName, Var value, ScriptContext* scriptContext)
        {
            Assert(obj != nullptr && propName != nullptr && scriptContext != nullptr);
            PropertyId propId = scriptContext->GetOrAddPropertyIdTracked(propName, static_cast<charcount_t>(wcslen(propName)));
            SetDataProperty(obj, propId, value);
        }

        JavascriptString* CreateAsciiString(const char* ascii, size_t len, ScriptContext* scriptContext)
        {
            Assert(scriptContext != nullptr);
            if (len == 0 || ascii == nullptr)
            {
                return scriptContext->GetLibrary()->GetEmptyString();
            }
            if (len > INT32_MAX - 1)
            {
                JavascriptError::ThrowOutOfMemoryError(scriptContext);
            }
            charcount_t charLen = static_cast<charcount_t>(len);
            char16* buf = RecyclerNewArrayLeaf(scriptContext->GetRecycler(), char16, charLen + 1);
            for (charcount_t i = 0; i < charLen; ++i)
            {
                buf[i] = static_cast<char16>(static_cast<unsigned char>(ascii[i]));
            }
            buf[charLen] = _u('\0');
            return JavascriptString::NewWithBuffer(buf, charLen, scriptContext);
        }

        JavascriptString* CreateAsciiString(const char* ascii, ScriptContext* scriptContext)
        {
            return CreateAsciiString(ascii, ascii != nullptr ? strlen(ascii) : 0, scriptContext);
        }

        JavascriptString* CreateUtf16String(const UChar* utf16, int32_t len, ScriptContext* scriptContext)
        {
            Assert(scriptContext != nullptr);
            if (len <= 0 || utf16 == nullptr)
            {
                return scriptContext->GetLibrary()->GetEmptyString();
            }
            charcount_t charLen = static_cast<charcount_t>(len);
            char16* buf = RecyclerNewArrayLeaf(scriptContext->GetRecycler(), char16, charLen + 1);
            js_memcpy_s(buf, (charLen + 1) * sizeof(char16), utf16, charLen * sizeof(char16));
            buf[charLen] = _u('\0');
            return JavascriptString::NewWithBuffer(buf, charLen, scriptContext);
        }

        ScopedAsciiString::ScopedAsciiString() :
            buf(stackBuf),
            len(0),
            isAscii(true),
            oom(false)
        {
            stackBuf[0] = '\0';
        }

        ScopedAsciiString::~ScopedAsciiString()
        {
            if (buf != stackBuf)
            {
                NoCheckHeapDeleteArray(len + 1, buf);
            }
        }

        bool ScopedAsciiString::Init(JavascriptString* str)
        {
            Assert(str != nullptr);
            if (buf != stackBuf)
            {
                NoCheckHeapDeleteArray(len + 1, buf);
                buf = stackBuf;
            }
            len = str->GetLength();
            isAscii = true;
            oom = false;

            if (len + 1 > sizeof(stackBuf))
            {
                char* newBuf = NoCheckHeapNewArray(char, len + 1);
                if (newBuf == nullptr)
                {
                    oom = true;
                    len = 0;
                    stackBuf[0] = '\0';
                    return false;
                }
                buf = newBuf;
            }

            const char16* sz = str->GetString();
            for (size_t i = 0; i < len; ++i)
            {
                char16 ch = sz[i];
                if (ch > 0x7F)
                {
                    isAscii = false;
                    buf[i] = '\0';
                    return false;
                }
                buf[i] = static_cast<char>(ch);
            }
            buf[len] = '\0';
            return true;
        }

        void __declspec(noreturn) ThrowRangeErrorMessage(ScriptContext* scriptContext, const char16* message)
        {
            Assert(scriptContext != nullptr);
            const char16* safeMsg = (message != nullptr) ? message : _u("");
            size_t msgLen = wcslen(safeMsg);
            char16* gcCopy = RecyclerNewArrayLeaf(scriptContext->GetRecycler(), char16, msgLen + 1);
            js_memcpy_s(gcCopy, (msgLen + 1) * sizeof(char16), safeMsg, (msgLen + 1) * sizeof(char16));

            JavascriptError* pError = scriptContext->GetLibrary()->CreateRangeError();
            JavascriptError::SetErrorMessageProperties(pError, E_FAIL, gcCopy, scriptContext);
            JavascriptExceptionOperators::Throw(pError, scriptContext);
        }

        void __declspec(noreturn) ThrowLocaleRangeError(ScriptContext* scriptContext, JavascriptString* tag)
        {
            Assert(scriptContext != nullptr);
            const char16* tagStr = (tag != nullptr) ? tag->GetSz() : _u("");
            charcount_t tagLen = (tag != nullptr) ? tag->GetLength() : 0;

            const char16 prefix[] = _u("Locale '");
            const char16 suffix[] = _u("' is not well-formed");
            size_t prefixLen = _countof(prefix) - 1;
            size_t suffixLen = _countof(suffix) - 1;
            size_t totalLen = prefixLen + tagLen + suffixLen;

            char16* msg = RecyclerNewArrayLeaf(scriptContext->GetRecycler(), char16, totalLen + 1);
            js_memcpy_s(msg, (totalLen + 1) * sizeof(char16), prefix, prefixLen * sizeof(char16));
            if (tagLen > 0)
            {
                js_memcpy_s(msg + prefixLen, (totalLen + 1 - prefixLen) * sizeof(char16), tagStr, tagLen * sizeof(char16));
            }
            js_memcpy_s(msg + prefixLen + tagLen, (suffixLen + 1) * sizeof(char16), suffix, (suffixLen + 1) * sizeof(char16));

            JavascriptError* pError = scriptContext->GetLibrary()->CreateRangeError();
            JavascriptError::SetErrorMessageProperties(pError, E_FAIL, msg, scriptContext);
            JavascriptExceptionOperators::Throw(pError, scriptContext);
        }

        void __declspec(noreturn) ThrowOptionRangeError(
            ScriptContext* scriptContext,
            const char16* optionName,
            JavascriptString* optionValue,
            const char16* const* expectedValues,
            size_t expectedCount)
        {
            Assert(scriptContext != nullptr);
            CompoundString* cs = CompoundString::NewWithCharCapacity(128, scriptContext->GetLibrary());
            cs->Append(_u("Option value '"));
            if (optionValue != nullptr)
            {
                cs->Append(optionValue);
            }
            cs->Append(_u("' for '"));
            const char16* optSz = (optionName != nullptr) ? optionName : _u("");
            cs->Append(optSz, static_cast<charcount_t>(wcslen(optSz)));
            cs->Append(_u("' is outside of valid range. Expected: ["));
            for (size_t i = 0; i < expectedCount; ++i)
            {
                if (i > 0)
                {
                    cs->Append(_u(", "));
                }
                cs->Append(_u("'"));
                cs->Append(expectedValues[i], static_cast<charcount_t>(wcslen(expectedValues[i])));
                cs->Append(_u("'"));
            }
            cs->Append(_u("]"));

            const char16* sz = cs->GetSz();
            ThrowRangeErrorMessage(scriptContext, sz);
        }

        bool IsAsciiAlpha(char ch)
        {
            return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
        }

        bool IsAsciiDigit(char ch)
        {
            return ch >= '0' && ch <= '9';
        }

        bool IsAsciiAlnum(char ch)
        {
            return IsAsciiAlpha(ch) || IsAsciiDigit(ch);
        }

        char ToAsciiLower(char ch)
        {
            return (ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch + ('a' - 'A')) : ch;
        }

        char ToAsciiUpper(char ch)
        {
            return (ch >= 'a' && ch <= 'z') ? static_cast<char>(ch - ('a' - 'A')) : ch;
        }

        bool IsUnicodeLanguageSubtag(const char* sub, size_t len)
        {
            if (sub == nullptr)
            {
                return false;
            }
            if (!(len == 2 || len == 3 || (len >= 5 && len <= 8)))
            {
                return false;
            }
            return IsAllAlpha(sub, len);
        }

        bool IsUnicodeScriptSubtag(const char* sub, size_t len)
        {
            return sub != nullptr && len == 4 && IsAllAlpha(sub, len);
        }

        bool IsUnicodeRegionSubtag(const char* sub, size_t len)
        {
            if (sub == nullptr)
            {
                return false;
            }
            if (len == 2)
            {
                return IsAllAlpha(sub, 2);
            }
            if (len == 3)
            {
                return IsAllDigit(sub, 3);
            }
            return false;
        }

        bool IsUnicodeVariantSubtag(const char* sub, size_t len)
        {
            if (sub == nullptr)
            {
                return false;
            }
            if (len >= 5 && len <= 8)
            {
                return IsAllAlnum(sub, len);
            }
            if (len == 4)
            {
                return IsAsciiDigit(sub[0]) && IsAllAlnum(sub + 1, 3);
            }
            return false;
        }

        bool IsUnicodeTypeNonterminal(const char* str, size_t len)
        {
            SmallList<Subtag, 64> subtags;
            if (!SplitSubtags(str, len, subtags))
            {
                return false;
            }
            for (size_t i = 0; i < subtags.Count(); ++i)
            {
                if (subtags[i].len < 3 || subtags[i].len > 8)
                {
                    return false;
                }
            }
            return true;
        }

        bool IsValidUnicodeLanguageId(const char* tag, size_t len)
        {
            SmallList<Subtag, 64> subtags;
            if (!SplitSubtags(tag, len, subtags))
            {
                return false;
            }
            size_t pos = 0;
            return ParseUnicodeLanguageIdAt(tag, subtags, pos) && pos == subtags.Count();
        }

        bool IsStructurallyValidUnicodeLanguageTag(const char* tag, size_t len)
        {
            return ValidateUnicodeLanguageTagInternal(tag, len, nullptr);
        }

        bool TryCanonicalizeUnicodeLocaleId(
            const char* tag,
            size_t len,
            ScriptContext* scriptContext,
            JavascriptString** outCanonical)
        {
            Assert(scriptContext != nullptr && outCanonical != nullptr);
            *outCanonical = nullptr;

            bool oom = false;
            if (!ValidateUnicodeLanguageTagInternal(tag, len, &oom))
            {
                if (oom)
                {
                    JavascriptError::ThrowOutOfMemoryError(scriptContext);
                }
                return false;
            }

            CharBuffer out;
            if (!CanonicalizeFullTag(tag, len, out, &oom))
            {
                if (oom)
                {
                    JavascriptError::ThrowOutOfMemoryError(scriptContext);
                }
                return false;
            }

            *outCanonical = CreateAsciiString(out.Data(), out.Length(), scriptContext);
            return true;
        }

        JavascriptString* CanonicalizeUnicodeLocaleId(const char* tag, size_t len, ScriptContext* scriptContext)
        {
            JavascriptString* canonical = nullptr;
            if (!TryCanonicalizeUnicodeLocaleId(tag, len, scriptContext, &canonical))
            {
                JavascriptString* inputStr = CreateAsciiString(tag, len, scriptContext);
                ThrowLocaleRangeError(scriptContext, inputStr);
            }
            return canonical;
        }

        JavascriptString* ValidateAndCanonicalizeUnicodeLocaleId(JavascriptString* tag, ScriptContext* scriptContext)
        {
            Assert(tag != nullptr && scriptContext != nullptr);
            ScopedAsciiString ascii;
            if (!ascii.Init(tag))
            {
                if (ascii.IsOom())
                {
                    JavascriptError::ThrowOutOfMemoryError(scriptContext);
                }
                ThrowLocaleRangeError(scriptContext, tag);
            }

            JavascriptString* canonical = nullptr;
            if (!TryCanonicalizeUnicodeLocaleId(ascii.Data(), ascii.Length(), scriptContext, &canonical))
            {
                ThrowLocaleRangeError(scriptContext, tag);
            }
            return canonical;
        }

        JavascriptString* MaximizeLocaleId(const char* canonicalTag, size_t len, ScriptContext* scriptContext)
        {
            Assert(canonicalTag != nullptr && scriptContext != nullptr);
            return TransformLikelySubtags(canonicalTag, len, true, scriptContext);
        }

        JavascriptString* MinimizeLocaleId(const char* canonicalTag, size_t len, ScriptContext* scriptContext)
        {
            Assert(canonicalTag != nullptr && scriptContext != nullptr);
            return TransformLikelySubtags(canonicalTag, len, false, scriptContext);
        }

        JavascriptArray* CanonicalizeLocaleList(Var locales, ScriptContext* scriptContext)
        {
            Assert(scriptContext != nullptr);
            JavascriptLibrary* library = scriptContext->GetLibrary();
            JavascriptArray* seen = library->CreateArray(0);
            if (JavascriptOperators::IsUndefined(locales))
            {
                return seen;
            }

            if (VarIs<JavascriptString>(locales))
            {
                JavascriptString* canonical = ValidateAndCanonicalizeUnicodeLocaleId(VarTo<JavascriptString>(locales), scriptContext);
                seen->DirectSetItemAt(0, canonical);
                return seen;
            }

            JavascriptString* directLocaleTag = TryGetLocaleTagIfLocaleObject(locales);
            if (directLocaleTag != nullptr)
            {
                JavascriptString* canonical = ValidateAndCanonicalizeUnicodeLocaleId(directLocaleTag, scriptContext);
                seen->DirectSetItemAt(0, canonical);
                return seen;
            }

            RecyclableObject* obj = JavascriptOperators::ToObject(locales, scriptContext);
            Var lenVar = JavascriptOperators::GetProperty(obj, PropertyIds::length, scriptContext);
            int64 lenSigned = JavascriptConversion::ToLength(lenVar, scriptContext);
            uint64 len = (lenSigned > 0) ? static_cast<uint64>(lenSigned) : 0;

            uint32 seenCount = 0;
            for (uint64 k = 0; k < len; ++k)
            {
                PropertyRecord const* propertyRecord = nullptr;
                JavascriptOperators::GetPropertyIdForInt(k, scriptContext, &propertyRecord);
                PropertyId propId = propertyRecord->GetPropertyId();

                if (!JavascriptOperators::HasProperty(obj, propId))
                {
                    continue;
                }

                Var kValue = JavascriptOperators::GetProperty(obj, propId, scriptContext);
                bool isString = VarIs<JavascriptString>(kValue) != FALSE;
                bool isObject = JavascriptOperators::IsObject(kValue) != FALSE;
                if (!isString && !isObject)
                {
                    JavascriptError::ThrowTypeError(scriptContext, JSERR_NeedObject);
                }

                JavascriptString* tag = nullptr;
                if (!isString)
                {
                    tag = TryGetLocaleTagIfLocaleObject(kValue);
                }
                if (tag == nullptr)
                {
                    tag = JavascriptConversion::ToString(kValue, scriptContext);
                }

                JavascriptString* canonical = ValidateAndCanonicalizeUnicodeLocaleId(tag, scriptContext);
                bool duplicate = false;
                for (uint32 i = 0; i < seenCount; ++i)
                {
                    Var existingVar = seen->DirectGetItem(i);
                    if (JavascriptString::Equals(VarTo<JavascriptString>(existingVar), canonical))
                    {
                        duplicate = true;
                        break;
                    }
                }
                if (!duplicate)
                {
                    seen->DirectSetItemAt(seenCount++, canonical);
                }
            }

            return seen;
        }

        RecyclableObject* GetOptionsObject(Var options, ScriptContext* scriptContext)
        {
            Assert(scriptContext != nullptr);
            if (JavascriptOperators::IsUndefined(options))
            {
                return nullptr;
            }
            if (!JavascriptOperators::IsObject(options))
            {
                JavascriptError::ThrowTypeError(scriptContext, JSERR_NeedObject);
            }
            return VarTo<RecyclableObject>(options);
        }

        RecyclableObject* CoerceOptionsToObject(Var options, ScriptContext* scriptContext)
        {
            Assert(scriptContext != nullptr);
            if (JavascriptOperators::IsUndefined(options))
            {
                return nullptr;
            }
            return JavascriptOperators::ToObject(options, scriptContext);
        }

        JavascriptString* GetStringOption(
            RecyclableObject* options,
            PropertyId propId,
            const char16* optionName,
            const char16* const* values,
            size_t valueCount,
            const char16* fallback,
            ScriptContext* scriptContext)
        {
            Assert(scriptContext != nullptr);
            if (options == nullptr)
            {
                return (fallback != nullptr) ? JavascriptString::NewWithSz(fallback, scriptContext) : nullptr;
            }

            Var value = JavascriptOperators::GetProperty(options, propId, scriptContext);
            if (JavascriptOperators::IsUndefined(value))
            {
                return (fallback != nullptr) ? JavascriptString::NewWithSz(fallback, scriptContext) : nullptr;
            }

            JavascriptString* strValue = JavascriptConversion::ToString(value, scriptContext);
            if (values != nullptr && valueCount > 0)
            {
                const char16* actualSz = strValue->GetSz();
                charcount_t actualLen = strValue->GetLength();
                for (size_t i = 0; i < valueCount; ++i)
                {
                    const char16* allowed = values[i];
                    size_t allowedLen = wcslen(allowed);
                    if (actualLen == allowedLen && wmemcmp(actualSz, allowed, allowedLen) == 0)
                    {
                        return strValue;
                    }
                }
                ThrowOptionRangeError(scriptContext, optionName, strValue, values, valueCount);
            }

            return strValue;
        }

        JavascriptString* GetStringOption(
            RecyclableObject* options,
            const char16* optionName,
            const char16* const* values,
            size_t valueCount,
            const char16* fallback,
            ScriptContext* scriptContext)
        {
            Assert(optionName != nullptr && scriptContext != nullptr);
            if (options == nullptr)
            {
                return (fallback != nullptr) ? JavascriptString::NewWithSz(fallback, scriptContext) : nullptr;
            }
            PropertyId propId = scriptContext->GetOrAddPropertyIdTracked(optionName, static_cast<charcount_t>(wcslen(optionName)));
            return GetStringOption(options, propId, optionName, values, valueCount, fallback, scriptContext);
        }

        int GetBoolOption(RecyclableObject* options, PropertyId propId, int fallback, ScriptContext* scriptContext)
        {
            Assert(scriptContext != nullptr);
            if (options == nullptr)
            {
                return fallback;
            }
            Var value = JavascriptOperators::GetProperty(options, propId, scriptContext);
            if (JavascriptOperators::IsUndefined(value))
            {
                return fallback;
            }
            return JavascriptConversion::ToBoolean(value, scriptContext) ? 1 : 0;
        }

        int GetBoolOption(RecyclableObject* options, const char16* propName, int fallback, ScriptContext* scriptContext)
        {
            Assert(propName != nullptr && scriptContext != nullptr);
            if (options == nullptr)
            {
                return fallback;
            }
            PropertyId propId = scriptContext->GetOrAddPropertyIdTracked(propName, static_cast<charcount_t>(wcslen(propName)));
            return GetBoolOption(options, propId, fallback, scriptContext);
        }

        int32 DefaultNumberOption(
            Var value,
            int32 minimum,
            int32 maximum,
            int32 fallback,
            bool hasFallback,
            bool* outIsUndefined,
            ScriptContext* scriptContext)
        {
            Assert(scriptContext != nullptr);
            if (outIsUndefined != nullptr)
            {
                *outIsUndefined = false;
            }
            if (JavascriptOperators::IsUndefined(value))
            {
                if (outIsUndefined != nullptr)
                {
                    *outIsUndefined = true;
                }
                return hasFallback ? fallback : minimum;
            }

            double num = JavascriptConversion::ToNumber(value, scriptContext);
            if (NumberUtilities::IsNan(num) || num < static_cast<double>(minimum) || num > static_cast<double>(maximum))
            {
                char16 msg[96] = { 0 };
                swprintf_s(msg, _countof(msg), _u("Intl option value is out of range [%d - %d]"), minimum, maximum);
                ThrowRangeErrorMessage(scriptContext, msg);
            }
            double floored = floor(num);
            return static_cast<int32>(floored);
        }

        int32 GetNumberOption(
            RecyclableObject* options,
            PropertyId propId,
            int32 minimum,
            int32 maximum,
            int32 fallback,
            ScriptContext* scriptContext)
        {
            Assert(scriptContext != nullptr);
            if (options == nullptr)
            {
                return fallback;
            }
            Var value = JavascriptOperators::GetProperty(options, propId, scriptContext);
            return DefaultNumberOption(value, minimum, maximum, fallback, true, nullptr, scriptContext);
        }

        int32 GetNumberOption(
            RecyclableObject* options,
            const char16* propName,
            int32 minimum,
            int32 maximum,
            int32 fallback,
            ScriptContext* scriptContext)
        {
            Assert(propName != nullptr && scriptContext != nullptr);
            if (options == nullptr)
            {
                return fallback;
            }
            PropertyId propId = scriptContext->GetOrAddPropertyIdTracked(propName, static_cast<charcount_t>(wcslen(propName)));
            return GetNumberOption(options, propId, minimum, maximum, fallback, scriptContext);
        }

        namespace
        {
            bool IsValidRoundingIncrement(int32 increment)
            {
                static const int32 kAllowed[] = { 1, 2, 5, 10, 20, 25, 50, 100, 200, 250, 500, 1000, 2000, 2500, 5000 };
                for (size_t i = 0; i < _countof(kAllowed); ++i)
                {
                    if (kAllowed[i] == increment)
                    {
                        return true;
                    }
                }
                return false;
            }

            bool AppendSkeletonAscii(UChar* buf, size_t cap, size_t* inOutLen, const char* ascii, size_t asciiLen)
            {
                if (*inOutLen + asciiLen >= cap)
                {
                    return false;
                }
                for (size_t i = 0; i < asciiLen; ++i)
                {
                    buf[(*inOutLen)++] = static_cast<UChar>(static_cast<unsigned char>(ascii[i]));
                }
                buf[*inOutLen] = 0;
                return true;
            }

            bool AppendSkeletonChar(UChar* buf, size_t cap, size_t* inOutLen, UChar ch, int32 count)
            {
                if (count < 0 || *inOutLen + static_cast<size_t>(count) >= cap)
                {
                    return false;
                }
                for (int32 i = 0; i < count; ++i)
                {
                    buf[(*inOutLen)++] = ch;
                }
                buf[*inOutLen] = 0;
                return true;
            }
        } // namespace

        void SetNumberFormatDigitOptions(
            RecyclableObject* options,
            int32 mnfdDefault,
            int32 mxfdDefault,
            bool isCompactNotation,
            NumberDigitOptions* outOpts,
            ScriptContext* scriptContext)
        {
            Assert(outOpts != nullptr && scriptContext != nullptr);
            Var undef = scriptContext->GetLibrary()->GetUndefined();

            // 1. minimumIntegerDigits
            int32 mnid = GetNumberOption(options, PropertyIds::minimumIntegerDigits, 1, 21, 1, scriptContext);

            // 2-5. Raw property reads for fraction and significant digit options.
            Var mnfdVar = (options != nullptr) ? JavascriptOperators::GetProperty(options, PropertyIds::minimumFractionDigits, scriptContext) : undef;
            Var mxfdVar = (options != nullptr) ? JavascriptOperators::GetProperty(options, PropertyIds::maximumFractionDigits, scriptContext) : undef;
            Var mnsdVar = (options != nullptr) ? JavascriptOperators::GetProperty(options, PropertyIds::minimumSignificantDigits, scriptContext) : undef;
            Var mxsdVar = (options != nullptr) ? JavascriptOperators::GetProperty(options, PropertyIds::maximumSignificantDigits, scriptContext) : undef;

            // 6. roundingIncrement
            PropertyId incPid = scriptContext->GetOrAddPropertyIdTracked(_u("roundingIncrement"), 17);
            int32 roundingIncrement = GetNumberOption(options, incPid, 1, 5000, 1, scriptContext);
            if (!IsValidRoundingIncrement(roundingIncrement))
            {
                ThrowRangeErrorMessage(scriptContext, _u("Intl option roundingIncrement is out of range"));
            }

            // 7. roundingMode
            static const char16* const kRoundingModes[] = {
                _u("ceil"), _u("floor"), _u("expand"), _u("trunc"),
                _u("halfCeil"), _u("halfFloor"), _u("halfExpand"), _u("halfTrunc"), _u("halfEven")
            };
            PropertyId rmPid = scriptContext->GetOrAddPropertyIdTracked(_u("roundingMode"), 12);
            JavascriptString* roundingModeStr = GetStringOption(
                options, rmPid, _u("roundingMode"), kRoundingModes, _countof(kRoundingModes), nullptr, scriptContext);
            NumberRoundingMode roundingMode = NumberRoundingMode::HalfExpand;
            if (roundingModeStr != nullptr)
            {
                for (size_t i = 0; i < _countof(kRoundingModes); ++i)
                {
                    if (roundingModeStr->GetLength() == wcslen(kRoundingModes[i]) &&
                        wmemcmp(roundingModeStr->GetSz(), kRoundingModes[i], roundingModeStr->GetLength()) == 0)
                    {
                        roundingMode = static_cast<NumberRoundingMode>(i);
                        break;
                    }
                }
            }

            // 8. roundingPriority
            static const char16* const kRoundingPriorities[] = {
                _u("auto"), _u("morePrecision"), _u("lessPrecision")
            };
            PropertyId rpPid = scriptContext->GetOrAddPropertyIdTracked(_u("roundingPriority"), 16);
            JavascriptString* roundingPriorityStr = GetStringOption(
                options, rpPid, _u("roundingPriority"), kRoundingPriorities, _countof(kRoundingPriorities), nullptr, scriptContext);
            int roundingPriorityKind = 0; // 0: auto, 1: morePrecision, 2: lessPrecision
            if (roundingPriorityStr != nullptr)
            {
                if (roundingPriorityStr->GetLength() == 13 &&
                    wmemcmp(roundingPriorityStr->GetSz(), _u("morePrecision"), 13) == 0)
                {
                    roundingPriorityKind = 1;
                }
                else if (roundingPriorityStr->GetLength() == 13 &&
                    wmemcmp(roundingPriorityStr->GetSz(), _u("lessPrecision"), 13) == 0)
                {
                    roundingPriorityKind = 2;
                }
            }

            // 9. trailingZeroDisplay
            static const char16* const kTrailingZeroValues[] = { _u("auto"), _u("stripIfInteger") };
            PropertyId tzdPid = scriptContext->GetOrAddPropertyIdTracked(_u("trailingZeroDisplay"), 19);
            JavascriptString* trailingZeroStr = GetStringOption(
                options, tzdPid, _u("trailingZeroDisplay"), kTrailingZeroValues, _countof(kTrailingZeroValues), nullptr, scriptContext);
            bool stripTrailing = (trailingZeroStr != nullptr && trailingZeroStr->GetLength() == 14 &&
                wmemcmp(trailingZeroStr->GetSz(), _u("stripIfInteger"), 14) == 0);

            bool hasSd = !JavascriptOperators::IsUndefined(mnsdVar) || !JavascriptOperators::IsUndefined(mxsdVar);
            bool hasFd = !JavascriptOperators::IsUndefined(mnfdVar) || !JavascriptOperators::IsUndefined(mxfdVar);

            bool needSd = false;
            bool needFd = false;
            if (roundingPriorityKind == 0)
            {
                needSd = hasSd;
                needFd = !(hasSd || (!hasFd && isCompactNotation));
            }
            else
            {
                needSd = true;
                needFd = true;
            }

            int32 mnsd = 1;
            int32 mxsd = 21;
            if (needSd)
            {
                if (hasSd)
                {
                    mnsd = DefaultNumberOption(mnsdVar, 1, 21, 1, true, nullptr, scriptContext);
                    mxsd = DefaultNumberOption(mxsdVar, mnsd, 21, 21, true, nullptr, scriptContext);
                }
            }

            int32 mnfd = mnfdDefault;
            int32 mxfd = mxfdDefault;
            if (needFd)
            {
                if (hasFd)
                {
                    bool mnfdUndef = false;
                    bool mxfdUndef = false;
                    mnfd = DefaultNumberOption(mnfdVar, 0, 100, 0, false, &mnfdUndef, scriptContext);
                    mxfd = DefaultNumberOption(mxfdVar, 0, 100, 0, false, &mxfdUndef, scriptContext);
                    if (mnfdUndef)
                    {
                        mnfd = min(mnfdDefault, mxfd);
                    }
                    else if (mxfdUndef)
                    {
                        mxfd = max(mxfdDefault, mnfd);
                    }
                    else if (mnfd > mxfd)
                    {
                        char16 msg[112] = { 0 };
                        swprintf_s(msg, _countof(msg), _u("Intl minimumFractionDigits exceeds maximumFractionDigits [%d - 100]"), mnfd);
                        ThrowRangeErrorMessage(scriptContext, msg);
                    }
                }
            }

            NumberRoundingType roundingType = NumberRoundingType::FractionDigits;
            bool outHasFd = false;
            bool outHasSd = false;
            if (!needSd && !needFd)
            {
                mnfd = 0;
                mxfd = 0;
                mnsd = 1;
                mxsd = 2;
                roundingType = NumberRoundingType::MorePrecision;
                outHasFd = true;
                outHasSd = true;
            }
            else if (roundingPriorityKind == 1)
            {
                roundingType = NumberRoundingType::MorePrecision;
                outHasFd = true;
                outHasSd = true;
            }
            else if (roundingPriorityKind == 2)
            {
                roundingType = NumberRoundingType::LessPrecision;
                outHasFd = true;
                outHasSd = true;
            }
            else if (hasSd)
            {
                roundingType = NumberRoundingType::SignificantDigits;
                outHasFd = false;
                outHasSd = true;
            }
            else
            {
                roundingType = NumberRoundingType::FractionDigits;
                outHasFd = true;
                outHasSd = false;
            }

            if (roundingIncrement != 1)
            {
                if (roundingType != NumberRoundingType::FractionDigits)
                {
                    JavascriptError::ThrowTypeError(scriptContext, JSERR_FunctionArgument_Invalid, _u("roundingIncrement"));
                }
                if (mxfd != mnfd)
                {
                    ThrowRangeErrorMessage(scriptContext, _u("Intl roundingIncrement requires equal minimum and maximum fraction digits"));
                }
            }

            outOpts->minimumIntegerDigits = mnid;
            outOpts->minimumFractionDigits = mnfd;
            outOpts->maximumFractionDigits = mxfd;
            outOpts->minimumSignificantDigits = mnsd;
            outOpts->maximumSignificantDigits = mxsd;
            outOpts->roundingIncrement = roundingIncrement;
            outOpts->roundingType = roundingType;
            outOpts->roundingMode = roundingMode;
            outOpts->stripTrailingZerosIfInteger = stripTrailing;
            outOpts->hasFractionDigits = outHasFd;
            outOpts->hasSignificantDigits = outHasSd;
        }

        bool AppendDigitAndRoundingSkeleton(
            const NumberDigitOptions& opts,
            UChar* buf,
            size_t cap,
            size_t* inOutLen)
        {
            if (buf == nullptr || inOutLen == nullptr)
            {
                return false;
            }

            if (*inOutLen > 0)
            {
                if (!AppendSkeletonAscii(buf, cap, inOutLen, " ", 1))
                {
                    return false;
                }
            }

            // Integer width: integer-width/+0...
            if (!AppendSkeletonAscii(buf, cap, inOutLen, "integer-width/+", 15) ||
                !AppendSkeletonChar(buf, cap, inOutLen, u'0', opts.minimumIntegerDigits))
            {
                return false;
            }

            auto appendFractionToken = [&]() -> bool
            {
                if (opts.roundingIncrement > 1)
                {
                    char incStr[16] = { 0 };
                    int incLen = snprintf(incStr, sizeof(incStr), "%d", opts.roundingIncrement);
                    if (incLen <= 0 || static_cast<size_t>(incLen) >= sizeof(incStr))
                    {
                        return false;
                    }
                    if (!AppendSkeletonAscii(buf, cap, inOutLen, "precision-increment/", 20))
                    {
                        return false;
                    }
                    int32 frac = opts.maximumFractionDigits;
                    if (frac == 0)
                    {
                        return AppendSkeletonAscii(buf, cap, inOutLen, incStr, static_cast<size_t>(incLen));
                    }
                    if (incLen <= frac)
                    {
                        return AppendSkeletonAscii(buf, cap, inOutLen, "0.", 2) &&
                            AppendSkeletonChar(buf, cap, inOutLen, u'0', frac - incLen) &&
                            AppendSkeletonAscii(buf, cap, inOutLen, incStr, static_cast<size_t>(incLen));
                    }
                    int32 intDigits = incLen - frac;
                    return AppendSkeletonAscii(buf, cap, inOutLen, incStr, static_cast<size_t>(intDigits)) &&
                        AppendSkeletonAscii(buf, cap, inOutLen, ".", 1) &&
                        AppendSkeletonAscii(buf, cap, inOutLen, incStr + intDigits, static_cast<size_t>(frac));
                }
                if (opts.minimumFractionDigits == 0 && opts.maximumFractionDigits == 0)
                {
                    return AppendSkeletonAscii(buf, cap, inOutLen, "precision-integer", 17);
                }
                return AppendSkeletonAscii(buf, cap, inOutLen, ".", 1) &&
                    AppendSkeletonChar(buf, cap, inOutLen, u'0', opts.minimumFractionDigits) &&
                    AppendSkeletonChar(buf, cap, inOutLen, u'#', opts.maximumFractionDigits - opts.minimumFractionDigits);
            };

            auto appendSigToken = [&]() -> bool
            {
                return AppendSkeletonChar(buf, cap, inOutLen, u'@', opts.minimumSignificantDigits) &&
                    AppendSkeletonChar(buf, cap, inOutLen, u'#', opts.maximumSignificantDigits - opts.minimumSignificantDigits);
            };

            if (!AppendSkeletonAscii(buf, cap, inOutLen, " ", 1))
            {
                return false;
            }
            if (opts.roundingType == NumberRoundingType::FractionDigits)
            {
                if (!appendFractionToken())
                {
                    return false;
                }
            }
            else if (opts.roundingType == NumberRoundingType::SignificantDigits)
            {
                if (!appendSigToken())
                {
                    return false;
                }
            }
            else
            {
                // In ICU skeletons, `.` + precision-integer doesn't combine cleanly with `/@@#r`:
                // `.` itself represents 0 min / 0 max fraction digits! Wait: earlier we verified
                // `./@@r` and `precision-integer/@@r` BOTH work in ICU; for Fraction+Sig,
                // emit `.00##/@@#r` (or `.00##/@@#s` for lessPrecision).
                if (opts.minimumFractionDigits == 0 && opts.maximumFractionDigits == 0)
                {
                    if (!AppendSkeletonAscii(buf, cap, inOutLen, ".", 1))
                    {
                        return false;
                    }
                }
                else
                {
                    if (!appendFractionToken())
                    {
                        return false;
                    }
                }
                if (!AppendSkeletonAscii(buf, cap, inOutLen, "/", 1) ||
                    !appendSigToken() ||
                    !AppendSkeletonAscii(buf, cap, inOutLen,
                        opts.roundingType == NumberRoundingType::MorePrecision ? "r" : "s", 1))
                {
                    return false;
                }
            }

            if (opts.stripTrailingZerosIfInteger)
            {
                if (!AppendSkeletonAscii(buf, cap, inOutLen, "/w", 2))
                {
                    return false;
                }
            }

            static const char* const kSkeletonRoundingModes[] = {
                " rounding-mode-ceiling",
                " rounding-mode-floor",
                " rounding-mode-up",
                " rounding-mode-down",
                " rounding-mode-half-ceiling",
                " rounding-mode-half-floor",
                " rounding-mode-half-up",
                " rounding-mode-half-down",
                " rounding-mode-half-even"
            };
            const char* rmTok = kSkeletonRoundingModes[static_cast<size_t>(opts.roundingMode)];
            return AppendSkeletonAscii(buf, cap, inOutLen, rmTok, strlen(rmTok));
        }

        const char16* GetRoundingModeName(NumberRoundingMode mode)
        {
            static const char16* const kNames[] = {
                _u("ceil"), _u("floor"), _u("expand"), _u("trunc"),
                _u("halfCeil"), _u("halfFloor"), _u("halfExpand"), _u("halfTrunc"), _u("halfEven")
            };
            return kNames[static_cast<size_t>(mode)];
        }

        const char16* GetRoundingPriorityName(NumberRoundingType type)
        {
            if (type == NumberRoundingType::MorePrecision)
            {
                return _u("morePrecision");
            }
            if (type == NumberRoundingType::LessPrecision)
            {
                return _u("lessPrecision");
            }
            return _u("auto");
        }

        JavascriptString* GetDefaultLocale(ScriptContext* scriptContext)
        {
            Assert(scriptContext != nullptr);
            if (CONFIG_FLAG(IntlPlatform))
            {
                JavascriptLibrary* library = scriptContext->GetLibrary();
                DynamicObject* intlObj = (library != nullptr) ? library->GetIntlObject() : nullptr;
                if (intlObj != nullptr)
                {
                    Var res = nullptr;
                    BEGIN_SAFE_REENTRANT_CALL(scriptContext->GetThreadContext())
                    {
                        Var platformVar = JavascriptOperators::GetPropertyNoCache(intlObj, PropertyIds::platform, scriptContext);
                        if (VarIs<RecyclableObject>(platformVar))
                        {
                            RecyclableObject* platformObj = VarTo<RecyclableObject>(platformVar);
                            PropertyId defPid = scriptContext->GetOrAddPropertyIdTracked(_u("getDefaultLocale"), 16);
                            Var fnVar = JavascriptOperators::GetPropertyNoCache(platformObj, defPid, scriptContext);
                            if (VarIs<JavascriptFunction>(fnVar))
                            {
                                JavascriptFunction* fn = VarTo<JavascriptFunction>(fnVar);
                                Var callArgs[] = { platformObj };
                                res = JavascriptFunction::CallFunction<true>(
                                    fn,
                                    fn->GetEntryPoint(),
                                    Arguments(CallInfo(CallFlags_Value, _countof(callArgs)), callArgs));
                            }
                        }
                    }
                    END_SAFE_REENTRANT_CALL
                    if (VarIs<JavascriptString>(res))
                    {
                        JavascriptString* defStr = UnsafeVarTo<JavascriptString>(res);
                        if (defStr->GetLength() > 0)
                        {
                            return defStr;
                        }
                    }
                }
            }

            const char* icuDef = uloc_getDefault();
            if (icuDef != nullptr && icuDef[0] != '\0')
            {
                UErrorCode err = U_ZERO_ERROR;
                char tagBuf[ULOC_FULLNAME_CAPACITY] = { 0 };
                int32_t tagLen = uloc_toLanguageTag(icuDef, tagBuf, static_cast<int32_t>(sizeof(tagBuf)), FALSE, &err);
                if (U_SUCCESS(err) && tagLen > 0 && static_cast<size_t>(tagLen) < sizeof(tagBuf))
                {
                    JavascriptString* canonical = nullptr;
                    if (TryCanonicalizeUnicodeLocaleId(tagBuf, static_cast<size_t>(tagLen), scriptContext, &canonical))
                    {
                        return canonical;
                    }
                }
            }
            return CreateAsciiString("en-US", 5, scriptContext);
        }

        bool IsSupportedNumberingSystem(const char* nu, size_t len)
        {
            if (nu == nullptr || len == 0 || !IsUnicodeTypeNonterminal(nu, len))
            {
                return false;
            }

            char lowerNu[32];
            if (len >= sizeof(lowerNu))
            {
                return false;
            }
            for (size_t i = 0; i < len; ++i)
            {
                lowerNu[i] = ToAsciiLower(nu[i]);
            }
            lowerNu[len] = '\0';

            UErrorCode err = U_ZERO_ERROR;
            PlatformAgnostic::ICUHelpers::ScopedUEnumeration names(unumsys_openAvailableNames(&err));
            if (U_FAILURE(err) || names == nullptr)
            {
                return false;
            }

            int32_t elemLen = 0;
            const char* elem = nullptr;
            while ((elem = uenum_next(names, &elemLen, &err)) != nullptr && U_SUCCESS(err))
            {
                if (elemLen == static_cast<int32_t>(len) && strncmp(elem, lowerNu, len) == 0)
                {
                    UErrorCode nsErr = U_ZERO_ERROR;
                    PlatformAgnostic::ICUHelpers::ScopedUNumberingSystem ns(unumsys_openByName(lowerNu, &nsErr));
                    if (U_SUCCESS(nsErr) && ns != nullptr && !unumsys_isAlgorithmic(ns))
                    {
                        return true;
                    }
                    return false;
                }
            }

            return false;
        }

        bool StripUnicodeAndPrivateExtensionsTag(const char* tag, size_t len, size_t* outBaseLen)
        {
            Assert(outBaseLen != nullptr);
            return StripUnicodeAndPrivateExtensions(tag, len, outBaseLen);
        }

        bool BestAvailableLocaleTag(
            IntlModernKind kind,
            const char* baseTag,
            size_t baseLen,
            char* outBuf,
            size_t outCap,
            size_t* outLen,
            ScriptContext* scriptContext)
        {
            Assert(outBuf != nullptr && outLen != nullptr);
            return BestAvailableLocale(kind, baseTag, baseLen, outBuf, outCap, outLen, scriptContext);
        }

        const char16* TryGetDebuggerDisplayName(const FunctionInfo* functionInfo)
        {
            if (functionInfo == nullptr)
            {
                return nullptr;
            }
            if (functionInfo == &IntlCollator::EntryInfo::NewInstance)
            {
                return _u("Intl.Collator");
            }
            if (functionInfo == &IntlCollator::EntryInfo::BoundCompare)
            {
                return _u("Intl.Collator.prototype.compare");
            }
            if (functionInfo == &IntlCollator::EntryInfo::SupportedLocalesOf)
            {
                return _u("Intl.Collator.supportedLocalesOf");
            }
            if (functionInfo == &IntlCollator::EntryInfo::ResolvedOptions)
            {
                return _u("Intl.Collator.prototype.resolvedOptions");
            }
            if (functionInfo == &IntlNumberFormat::EntryInfo::NewInstance)
            {
                return _u("Intl.NumberFormat");
            }
            if (functionInfo == &IntlNumberFormat::EntryInfo::BoundFormat)
            {
                return _u("Intl.NumberFormat.prototype.format");
            }
            if (functionInfo == &IntlNumberFormat::EntryInfo::SupportedLocalesOf)
            {
                return _u("Intl.NumberFormat.supportedLocalesOf");
            }
            if (functionInfo == &IntlNumberFormat::EntryInfo::ResolvedOptions)
            {
                return _u("Intl.NumberFormat.prototype.resolvedOptions");
            }
            if (functionInfo == &IntlDateTimeFormat::EntryInfo::NewInstance)
            {
                return _u("Intl.DateTimeFormat");
            }
            if (functionInfo == &IntlDateTimeFormat::EntryInfo::BoundFormat)
            {
                return _u("Intl.DateTimeFormat.prototype.format");
            }
            if (functionInfo == &IntlDateTimeFormat::EntryInfo::SupportedLocalesOf)
            {
                return _u("Intl.DateTimeFormat.supportedLocalesOf");
            }
            if (functionInfo == &IntlDateTimeFormat::EntryInfo::ResolvedOptions)
            {
                return _u("Intl.DateTimeFormat.prototype.resolvedOptions");
            }
            return nullptr;
        }

        bool OrdinaryHasInstanceWithoutSymbol(RecyclableObject* targetProto, Var objVal, ScriptContext* scriptContext)
        {
            Assert(scriptContext != nullptr);
            if (targetProto == nullptr || !JavascriptOperators::IsObject(objVal))
            {
                return false;
            }
            Var protoVar = CrossSite::MarshalVar(scriptContext, targetProto);
            return JavascriptFunction::HasInstance(protoVar, objVal, scriptContext, nullptr, nullptr) != FALSE;
        }

        bool ExtractUnicodeExtensionKeyword(
            const char* canonicalTag,
            size_t len,
            const char key[2],
            char* outVal,
            size_t outCap,
            bool* outPresent)
        {
            Assert(outVal != nullptr && outCap > 0 && outPresent != nullptr);
            *outPresent = false;
            outVal[0] = '\0';
            if (canonicalTag == nullptr || len == 0 || key == nullptr)
            {
                return true;
            }

            SmallList<Subtag, 64> subtags;
            if (!SplitSubtags(canonicalTag, len, subtags))
            {
                return false;
            }

            char want0 = ToAsciiLower(key[0]);
            char want1 = ToAsciiLower(key[1]);
            size_t count = subtags.Count();
            for (size_t i = 1; i < count; ++i)
            {
                if (subtags[i].len == 1)
                {
                    char sig = ToAsciiLower(canonicalTag[subtags[i].start]);
                    if (sig == 'x')
                    {
                        break;
                    }
                    if (sig == 'u')
                    {
                        size_t pos = i + 1;
                        while (pos < count && subtags[pos].len >= 3)
                        {
                            ++pos;
                        }
                        while (pos < count && subtags[pos].len != 1)
                        {
                            const Subtag& k = subtags[pos++];
                            char k0 = ToAsciiLower(canonicalTag[k.start]);
                            char k1 = (k.len == 2) ? ToAsciiLower(canonicalTag[k.start + 1]) : '\0';
                            size_t valStart = pos;
                            size_t valCount = 0;
                            while (pos < count && subtags[pos].len >= 3)
                            {
                                ++valCount;
                                ++pos;
                            }
                            if (k.len == 2 && k0 == want0 && k1 == want1)
                            {
                                *outPresent = true;
                                if (valCount == 0)
                                {
                                    if (outCap < 5)
                                    {
                                        return false;
                                    }
                                    js_memcpy_s(outVal, outCap, "true", 5);
                                    return true;
                                }
                                size_t writePos = 0;
                                for (size_t vi = 0; vi < valCount; ++vi)
                                {
                                    const Subtag& val = subtags[valStart + vi];
                                    size_t need = (vi > 0 ? 1 : 0) + val.len;
                                    if (writePos + need >= outCap)
                                    {
                                        outVal[0] = '\0';
                                        *outPresent = false;
                                        return false;
                                    }
                                    if (vi > 0)
                                    {
                                        outVal[writePos++] = '-';
                                    }
                                    for (size_t j = 0; j < val.len; ++j)
                                    {
                                        outVal[writePos++] = ToAsciiLower(canonicalTag[val.start + j]);
                                    }
                                }
                                outVal[writePos] = '\0';
                                return true;
                            }
                        }
                        break;
                    }
                }
            }
            return true;
        }

        ResolvedLocale ResolveLocale(
            IntlModernKind kind,
            JavascriptArray* requestedLocales,
            const char16* /* localeMatcher */,
            const char16* const* relevantExtensionKeys,
            size_t keyCount,
            const char16* overrideNumberingSystem,
            ScriptContext* scriptContext)
        {
            Assert(scriptContext != nullptr);
            ResolvedLocale result = { nullptr, nullptr, nullptr };

            bool wantNu = false;
            for (size_t i = 0; i < keyCount; ++i)
            {
                if (relevantExtensionKeys != nullptr &&
                    relevantExtensionKeys[i] != nullptr &&
                    wcscmp(relevantExtensionKeys[i], _u("nu")) == 0)
                {
                    wantNu = true;
                    break;
                }
            }

            char matchedBase[ULOC_FULLNAME_CAPACITY] = { 0 };
            size_t matchedLen = 0;
            char requestedNu[32] = { 0 };
            bool hasRequestedNu = false;

            uint32 reqLen = (requestedLocales != nullptr) ? requestedLocales->GetLength() : 0;
            for (uint32 i = 0; i < reqLen; ++i)
            {
                Var itemVar = requestedLocales->DirectGetItem(i);
                if (!VarIs<JavascriptString>(itemVar))
                {
                    continue;
                }
                ScopedAsciiString ascii;
                if (!ascii.Init(VarTo<JavascriptString>(itemVar)))
                {
                    if (ascii.IsOom())
                    {
                        JavascriptError::ThrowOutOfMemoryError(scriptContext);
                    }
                    continue;
                }

                size_t baseLen = 0;
                if (!StripUnicodeAndPrivateExtensions(ascii.Data(), ascii.Length(), &baseLen))
                {
                    continue;
                }

                if (baseLen < sizeof(matchedBase) &&
                    BestAvailableLocale(kind, ascii.Data(), baseLen, matchedBase, sizeof(matchedBase), &matchedLen, scriptContext))
                {
                    if (wantNu)
                    {
                        hasRequestedNu = ExtractNumberingSystemFromTag(
                            ascii.Data(),
                            ascii.Length(),
                            requestedNu,
                            sizeof(requestedNu));
                    }
                    break;
                }
            }

            if (matchedLen == 0)
            {
                JavascriptString* defLocale = GetDefaultLocale(scriptContext);
                ScopedAsciiString defAscii;
                if (defAscii.Init(defLocale))
                {
                    size_t defBaseLen = 0;
                    if (StripUnicodeAndPrivateExtensions(defAscii.Data(), defAscii.Length(), &defBaseLen))
                    {
                        if (!BestAvailableLocale(kind, defAscii.Data(), defBaseLen, matchedBase, sizeof(matchedBase), &matchedLen, scriptContext))
                        {
                            js_memcpy_s(matchedBase, sizeof(matchedBase), "en", 3);
                            matchedLen = 2;
                        }
                    }
                }
                if (matchedLen == 0)
                {
                    js_memcpy_s(matchedBase, sizeof(matchedBase), "en", 3);
                    matchedLen = 2;
                }
            }

            result.dataLocale = CreateAsciiString(matchedBase, matchedLen, scriptContext);

            if (!wantNu)
            {
                result.locale = result.dataLocale;
                return result;
            }

            char icuBase[ULOC_FULLNAME_CAPACITY] = { 0 };
            for (size_t i = 0; i < matchedLen && i < sizeof(icuBase) - 1; ++i)
            {
                icuBase[i] = (matchedBase[i] == '-') ? '_' : matchedBase[i];
            }
            icuBase[matchedLen < sizeof(icuBase) ? matchedLen : sizeof(icuBase) - 1] = '\0';

            char defaultNu[32] = { 0 };
            GetDefaultNumberingSystemForLocale(icuBase, defaultNu, sizeof(defaultNu));

            char chosenNu[32] = { 0 };
            bool appendNuExt = false;

            if (overrideNumberingSystem != nullptr && overrideNumberingSystem[0] != _u('\0'))
            {
                size_t ovLen = wcslen(overrideNumberingSystem);
                if (ovLen < sizeof(chosenNu))
                {
                    bool asciiOk = true;
                    for (size_t i = 0; i < ovLen; ++i)
                    {
                        char16 ch = overrideNumberingSystem[i];
                        if (ch > 0x7F)
                        {
                            asciiOk = false;
                            break;
                        }
                        chosenNu[i] = ToAsciiLower(static_cast<char>(ch));
                    }
                    chosenNu[ovLen] = '\0';
                    if (asciiOk && IsSupportedNumberingSystem(chosenNu, ovLen))
                    {
                        appendNuExt = (strcmp(chosenNu, defaultNu) != 0);
                    }
                    else
                    {
                        chosenNu[0] = '\0';
                    }
                }
            }

            if (chosenNu[0] == '\0' && hasRequestedNu)
            {
                size_t reqNuLen = strlen(requestedNu);
                if (IsSupportedNumberingSystem(requestedNu, reqNuLen))
                {
                    js_memcpy_s(chosenNu, sizeof(chosenNu), requestedNu, reqNuLen + 1);
                    appendNuExt = (strcmp(chosenNu, defaultNu) != 0);
                }
            }

            if (chosenNu[0] == '\0')
            {
                js_memcpy_s(chosenNu, sizeof(chosenNu), defaultNu, strlen(defaultNu) + 1);
                appendNuExt = false;
            }

            result.numberingSystem = CreateAsciiString(chosenNu, scriptContext);
            if (appendNuExt)
            {
                char fullTag[ULOC_FULLNAME_CAPACITY + 40];
                snprintf(fullTag, sizeof(fullTag), "%s-u-nu-%s", matchedBase, chosenNu);
                result.locale = CreateAsciiString(fullTag, scriptContext);
            }
            else
            {
                result.locale = result.dataLocale;
            }

            return result;
        }

        JavascriptArray* SupportedLocales(
            IntlModernKind kind,
            Var locales,
            Var options,
            ScriptContext* scriptContext)
        {
            Assert(scriptContext != nullptr);
            JavascriptArray* requested = CanonicalizeLocaleList(locales, scriptContext);
            RecyclableObject* optObj = CoerceOptionsToObject(options, scriptContext);
            static const char16* const matcherValues[] = { _u("best fit"), _u("lookup") };
            (void)GetStringOption(
                optObj,
                PropertyIds::localeMatcher,
                _u("localeMatcher"),
                matcherValues,
                _countof(matcherValues),
                nullptr,
                scriptContext);

            JavascriptArray* supported = scriptContext->GetLibrary()->CreateArray(0);
            uint32 reqLen = requested->GetLength();
            uint32 outCount = 0;

            for (uint32 i = 0; i < reqLen; ++i)
            {
                Var itemVar = requested->DirectGetItem(i);
                JavascriptString* locStr = VarTo<JavascriptString>(itemVar);
                ScopedAsciiString ascii;
                if (!ascii.Init(locStr))
                {
                    if (ascii.IsOom())
                    {
                        JavascriptError::ThrowOutOfMemoryError(scriptContext);
                    }
                    continue;
                }

                size_t baseLen = 0;
                if (!StripUnicodeAndPrivateExtensions(ascii.Data(), ascii.Length(), &baseLen))
                {
                    continue;
                }

                char matched[ULOC_FULLNAME_CAPACITY] = { 0 };
                size_t matchedLen = 0;
                if (baseLen < sizeof(matched) &&
                    BestAvailableLocale(kind, ascii.Data(), baseLen, matched, sizeof(matched), &matchedLen, scriptContext))
                {
                    supported->DirectSetItemAt(outCount++, locStr);
                }
            }

            return supported;
        }
    } // namespace IntlModern

    DynamicObject* IntlModernBuiltIns::RegisterClassImpl(
        JavascriptLibrary* library,
        DynamicObject* intlObject,
        const char16* className,
        FunctionInfo* ctorInfo,
        int length,
        const char16* toStringTag,
        DynamicObject* prototypeParent,
        RuntimeFunction** outCtor)
    {
        Assert(library != nullptr && intlObject != nullptr && className != nullptr && ctorInfo != nullptr);
        ScriptContext* scriptContext = library->GetScriptContext();

        DynamicObject* proto = (prototypeParent != nullptr)
            ? library->CreateObject(prototypeParent)
            : library->CreateObject();

        if (toStringTag != nullptr)
        {
            JavascriptString* tagStr = JavascriptString::NewCopySz(toStringTag, scriptContext);
            library->AddMember(proto, PropertyIds::_symbolToStringTag, tagStr, PropertyConfigurable);
        }

        PropertyId classPid = scriptContext->GetOrAddPropertyIdTracked(className, static_cast<charcount_t>(wcslen(className)));
        RuntimeFunction* ctor = library->DefaultCreateFunction(ctorInfo, length, proto, nullptr, classPid);
        library->AddMember(proto, PropertyIds::constructor, ctor, PropertyWritable | PropertyConfigurable);
        library->AddMember(intlObject, classPid, ctor, PropertyBuiltInMethodDefaults);

        if (outCtor != nullptr)
        {
            *outCtor = ctor;
        }
        return proto;
    }

    JavascriptFunction* IntlModernBuiltIns::AddMethodImpl(
        JavascriptLibrary* library,
        DynamicObject* obj,
        const char16* methodName,
        FunctionInfo* functionInfo,
        int length)
    {
        Assert(library != nullptr && obj != nullptr && methodName != nullptr && functionInfo != nullptr);
        ScriptContext* scriptContext = library->GetScriptContext();
        PropertyId pid = scriptContext->GetOrAddPropertyIdTracked(methodName, static_cast<charcount_t>(wcslen(methodName)));
        return library->AddFunctionToLibraryObject(obj, pid, functionInfo, length);
    }

    RuntimeFunction* IntlModernBuiltIns::AddGetterImpl(
        JavascriptLibrary* library,
        DynamicObject* obj,
        const char16* propName,
        FunctionInfo* functionInfo)
    {
        Assert(library != nullptr && obj != nullptr && propName != nullptr && functionInfo != nullptr);
        ScriptContext* scriptContext = library->GetScriptContext();
        PropertyId pid = scriptContext->GetOrAddPropertyIdTracked(propName, static_cast<charcount_t>(wcslen(propName)));
        return library->AddGetterToLibraryObject(obj, pid, functionInfo);
    }

    RuntimeFunction* IntlModernBuiltIns::CreateBoundFunctionImpl(
        JavascriptLibrary* library,
        FunctionInfo* functionInfo,
        int length)
    {
        Assert(library != nullptr && functionInfo != nullptr);
        DynamicType* type = library->CreateFunctionWithLengthAndNameType(functionInfo);
        RuntimeFunction* fn = RecyclerNewEnumClass(
            library->GetRecycler(),
            JavascriptLibrary::EnumFunctionClass,
            RuntimeFunction,
            type,
            functionInfo);
        fn->SetPropertyWithAttributes(PropertyIds::length, TaggedInt::ToVarUnchecked(length), PropertyConfigurable, nullptr);
        fn->SetPropertyWithAttributes(PropertyIds::name, library->GetEmptyString(), PropertyConfigurable, nullptr);
        return fn;
    }

    Var IntlModernBuiltIns::EntryGetCanonicalLocales(RecyclableObject* function, CallInfo callInfo, ...)
    {
        PROBE_STACK(function->GetScriptContext(), Js::Constants::MinStackDefault);
        ARGUMENTS(args, callInfo);
        ScriptContext* scriptContext = function->GetScriptContext();
        AUTO_TAG_NATIVE_LIBRARY_ENTRY(function, callInfo, _u("Intl.getCanonicalLocales"));
        Assert(!(callInfo.Flags & CallFlags_New));

        Var locales = args.Info.Count > 1 ? args[1] : scriptContext->GetLibrary()->GetUndefined();
        return IntlModern::CanonicalizeLocaleList(locales, scriptContext);
    }
} // namespace Js

#endif // INTL_ICU
