#include "accio/text/NameText.h"

#include <QChar>
#include <QString>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace accio::text {
namespace {

constexpr char16_t lowerAscii(char16_t c) noexcept
{
    return (c >= u'A' && c <= u'Z') ? static_cast<char16_t>(c + 32) : c;
}

constexpr bool isBidiControlUnit(char16_t c) noexcept
{
    return c == 0x200E || c == 0x200F || c == 0x061C
        || (c >= 0x202A && c <= 0x202E)
        || (c >= 0x2066 && c <= 0x2069);
}

constexpr bool isRemovedUnit(char16_t c) noexcept
{
    return c == 0x200C || c == 0x200D
        || c == 0x0640
        || (c >= 0x064B && c <= 0x065F)
        || c == 0x0670
        || isBidiControlUnit(c);
}

bool isAllAscii(QStringView sv) noexcept
{
    const char16_t *p = sv.utf16();
    const qsizetype n = sv.size();
    for (qsizetype i = 0; i < n; ++i) {
        if (p[i] >= 0x80) {
            return false;
        }
    }
    return true;
}

void appendNormalizedUnit(char16_t c, std::u16string &out)
{
    if (c < 0x80) {
        out.push_back(lowerAscii(c));
    } else if (c >= 0x06F0 && c <= 0x06F9) {
        out.push_back(static_cast<char16_t>(u'0' + (c - 0x06F0)));
    } else if (c >= 0x0660 && c <= 0x0669) {
        out.push_back(static_cast<char16_t>(u'0' + (c - 0x0660)));
    } else if (c == 0x064A || c == 0x0649) {
        out.push_back(0x06CC);
    } else if (c == 0x0643) {
        out.push_back(0x06A9);
    } else if (c == 0x0623 || c == 0x0625) {
        out.push_back(0x0627);
    } else if (c == 0x0629 || c == 0x06C0) {
        out.push_back(0x0647);
    } else if (!isRemovedUnit(c)) {
        out.push_back(c);
    }
}

void appendMatchKey(QStringView name, std::u16string &out)
{
    if (name.isEmpty()) {
        return;
    }

    // ASCII fast path avoids QString allocation in both matchKey and sortKey.
    if (isAllAscii(name)) {
        const char16_t *p = name.utf16();
        const qsizetype n = name.size();
        out.reserve(out.size() + static_cast<std::size_t>(n));
        for (qsizetype i = 0; i < n; ++i) {
            out.push_back(lowerAscii(p[i]));
        }
        return;
    }

    const QString normalized =
        QString::fromUtf16(name.utf16(), name.size()).normalized(QString::NormalizationForm_KC);
    const QStringView normView(normalized);
    const char16_t *d = normView.utf16();
    const qsizetype n = normView.size();
    out.reserve(out.size() + static_cast<std::size_t>(n));
    for (qsizetype i = 0; i < n; ++i) {
        appendNormalizedUnit(d[i], out);
    }
}

constexpr char16_t kPersianMin = 0x0622;
constexpr char16_t kPersianMax = 0x06CC;
constexpr std::size_t kPersianTableSize = kPersianMax - kPersianMin + 1;

consteval std::array<char16_t, kPersianTableSize> buildPersianWeights()
{
    std::array<char16_t, kPersianTableSize> table{};
    constexpr std::array<char16_t, 33> kAlphabet = {
        0x0622, 0x0627, 0x0628, 0x067E, 0x062A, 0x062B, 0x062C, 0x0686, 0x062D, 0x062E, 0x062F,
        0x0630, 0x0631, 0x0632, 0x0698, 0x0633, 0x0634, 0x0635, 0x0636, 0x0637, 0x0638, 0x0639,
        0x063A, 0x0641, 0x0642, 0x06A9, 0x06AF, 0x0644, 0x0645, 0x0646, 0x0648, 0x0647, 0x06CC,
    };
    for (std::size_t i = 0; i < kAlphabet.size(); ++i) {
        table[kAlphabet[i] - kPersianMin] = static_cast<char16_t>(0x0700 + i);
    }
    // Fold Arabic/hamza variants to their base Persian letters before ordering.
    table[0x0623 - kPersianMin] = table[0x0627 - kPersianMin];
    table[0x0625 - kPersianMin] = table[0x0627 - kPersianMin];
    table[0x0624 - kPersianMin] = table[0x0648 - kPersianMin];
    table[0x0626 - kPersianMin] = table[0x06CC - kPersianMin];
    table[0x0629 - kPersianMin] = table[0x0647 - kPersianMin];
    return table;
}

constexpr std::array<char16_t, kPersianTableSize> kPersianWeights = buildPersianWeights();

constexpr char16_t sortWeight(char16_t c) noexcept
{
    if (c >= kPersianMin && c <= kPersianMax) {
        const char16_t w = kPersianWeights[c - kPersianMin];
        if (w != 0) {
            return w;
        }
    }
    return c;
}

} // namespace

std::u16string matchKey(QStringView name)
{
    std::u16string out;
    appendMatchKey(name, out);
    return out;
}

std::u16string sortKey(QStringView name)
{
    const std::u16string key = matchKey(name);
    std::u16string out;
    out.reserve(key.size() + 12);

    std::size_t i = 0;
    while (i < key.size()) {
        if (key[i] >= u'0' && key[i] <= u'9') {
            std::size_t j = i;
            while (j < key.size() && key[j] >= u'0' && key[j] <= u'9') {
                ++j;
            }
            const std::size_t runLen = j - i;
            if (runLen < 12) {
                out.append(12 - runLen, u'0');
            }
            out.append(key, i, runLen);
            i = j;
        } else {
            out.push_back(sortWeight(key[i]));
            ++i;
        }
    }
    return out;
}

std::string sortKeyBytes(QStringView name)
{
    const std::u16string sk = sortKey(name);
    std::string bytes;
    bytes.resize(sk.size() * 2);
    for (std::size_t i = 0; i < sk.size(); ++i) {
        const char16_t u = sk[i];
        bytes[2 * i] = static_cast<char>((u >> 8) & 0xFF);
        bytes[2 * i + 1] = static_cast<char>(u & 0xFF);
    }
    return bytes;
}

std::u16string realExtension(QStringView name)
{
    const std::u16string key = matchKey(name);
    const std::size_t dot = key.rfind(u'.');
    if (dot == std::u16string::npos || dot == 0 || dot + 1 >= key.size()) {
        return {};
    }
    return key.substr(dot + 1);
}

bool containsBidiControl(QStringView name)
{
    const char16_t *p = name.utf16();
    const qsizetype n = name.size();
    for (qsizetype i = 0; i < n; ++i) {
        if (isBidiControlUnit(p[i])) {
            return true;
        }
    }
    return false;
}

KeyMap matchKeyWithMap(QStringView name)
{
    KeyMap result;
    const char16_t *u = name.utf16();
    const qsizetype n = name.size();
    qsizetype i = 0;
    std::u16string clusterKey;

    while (i < n) {
        const qsizetype clusterStart = i;
        // Leading removed characters belong to the first following cluster.
        while (i < n && isRemovedUnit(u[i])) {
            ++i;
        }
        if (i < n) {
            if (QChar::isHighSurrogate(u[i]) && i + 1 < n && QChar::isLowSurrogate(u[i + 1])) {
                i += 2;
            } else {
                ++i;
            }
            while (i < n) {
                if (isRemovedUnit(u[i])) {
                    ++i;
                    continue;
                }
                char32_t nextCp = u[i];
                qsizetype step = 1;
                if (QChar::isHighSurrogate(u[i]) && i + 1 < n
                    && QChar::isLowSurrogate(u[i + 1])) {
                    nextCp = QChar::surrogateToUcs4(u[i], u[i + 1]);
                    step = 2;
                }
                if (QChar::combiningClass(nextCp) != 0) {
                    i += step;
                } else {
                    break;
                }
            }
        }
        const qsizetype clusterEnd = i;
        clusterKey.clear();
        appendMatchKey(name.sliced(clusterStart, clusterEnd - clusterStart), clusterKey);
        for (const char16_t unit : clusterKey) {
            result.key.push_back(unit);
            result.begin.push_back(static_cast<std::uint32_t>(clusterStart));
            result.end.push_back(static_cast<std::uint32_t>(clusterEnd));
        }
    }
    return result;
}

NameRange nameRangeForKeyRange(const KeyMap &map, std::size_t keyBegin, std::size_t keyEnd)
{
    if (keyBegin >= keyEnd || keyEnd > map.key.size() || keyEnd > map.begin.size()
        || keyEnd > map.end.size()) {
        return {};
    }
    return NameRange{map.begin[keyBegin], map.end[keyEnd - 1]};
}

namespace {

constexpr bool isWordSeparator(char16_t c) noexcept
{
    switch (c) {
    case u' ':
    case u'_':
    case u'-':
    case u'.':
    case u'/':
    case u'\\':
    case u',':
    case u';':
    case u'|':
    case u'(':
    case u')':
    case u'[':
    case u']':
    case u'{':
    case u'}':
    case u'\u060C': // Arabic/Persian comma
    case u'\u061B': // Arabic/Persian semicolon
        return true;
    default:
        return false;
    }
}

constexpr char16_t englishToPersianKey(char16_t c) noexcept
{
    if (c == u'H')
        return 0x0622; // آ
    if (c == u'C')
        return 0x0698; // ژ
    switch (lowerAscii(c)) {
    case u'q': return 0x0636; // ض
    case u'w': return 0x0635; // ص
    case u'e': return 0x062B; // ث
    case u'r': return 0x0642; // ق
    case u't': return 0x0641; // ف
    case u'y': return 0x063A; // غ
    case u'u': return 0x0639; // ع
    case u'i': return 0x0647; // ه
    case u'o': return 0x062E; // خ
    case u'p': return 0x062D; // ح
    case u'[': return 0x062C; // ج
    case u']': return 0x0686; // چ
    case u'a': return 0x0634; // ش
    case u's': return 0x0633; // س
    case u'd': return 0x06CC; // ی
    case u'f': return 0x0628; // ب
    case u'g': return 0x0644; // ل
    case u'h': return 0x0627; // ا
    case u'j': return 0x062A; // ت
    case u'k': return 0x0646; // ن
    case u'l': return 0x0645; // م
    case u';': return 0x06A9; // ک
    case u'\'': return 0x06AF; // گ
    case u'z': return 0x0638; // ظ
    case u'x': return 0x0637; // ط
    case u'c': return 0x0632; // ز
    case u'v': return 0x0631; // ر
    case u'b': return 0x0630; // ذ
    case u'n': return 0x062F; // د
    case u'm': return 0x067E; // پ (ISIRI 9147)
    case u'\\': return 0x067E; // پ (legacy Windows Persian)
    case u',': return 0x0648; // و
    default: return c;
    }
}

constexpr char16_t persianToEnglishKey(char16_t c) noexcept
{
    switch (c) {
    case 0x0636: return u'q';
    case 0x0635: return u'w';
    case 0x062B: return u'e';
    case 0x0642: return u'r';
    case 0x0641: return u't';
    case 0x063A: return u'y';
    case 0x0639: return u'u';
    case 0x0647:
    case 0x0629:
    case 0x06C0: return u'i';
    case 0x062E: return u'o';
    case 0x062D: return u'p';
    case 0x062C: return u'[';
    case 0x0686: return u']';
    case 0x0634: return u'a';
    case 0x0633: return u's';
    case 0x06CC:
    case 0x064A:
    case 0x0649: return u'd';
    case 0x0628: return u'f';
    case 0x0644: return u'g';
    case 0x0627:
    case 0x0622:
    case 0x0623:
    case 0x0625: return u'h';
    case 0x062A: return u'j';
    case 0x0646: return u'k';
    case 0x0645: return u'l';
    case 0x06A9:
    case 0x0643: return u';';
    case 0x06AF: return u'\'';
    case 0x0638: return u'z';
    case 0x0637: return u'x';
    case 0x0632:
    case 0x0698: return u'c';
    case 0x0631: return u'v';
    case 0x0630: return u'b';
    case 0x062F: return u'n';
    case 0x067E:
    case 0x0626: return u'm';
    case 0x0648:
    case 0x0624: return u',';
    default: return c;
    }
}

} // namespace

std::u16string swapKeyboardLayout(QStringView text)
{
    if (text.isEmpty())
        return {};
    const char16_t *p = text.utf16();
    const qsizetype n = text.size();

    qsizetype persianLetters = 0;
    qsizetype latinLetters = 0;
    for (qsizetype i = 0; i < n; ++i) {
        const char16_t c = p[i];
        if ((c >= u'a' && c <= u'z') || (c >= u'A' && c <= u'Z'))
            ++latinLetters;
        else if (c >= 0x0621 && c <= 0x06CC)
            ++persianLetters;
    }
    const bool toEnglish = persianLetters > latinLetters;

    std::u16string out;
    out.reserve(static_cast<std::size_t>(n));
    for (qsizetype i = 0; i < n; ++i) {
        out.push_back(toEnglish ? persianToEnglishKey(p[i]) : englishToPersianKey(p[i]));
    }
    return out;
}

std::u16string splitKeywordSeparators(QStringView text)
{
    std::u16string out;
    out.reserve(static_cast<std::size_t>(text.size()));
    const char16_t *p = text.utf16();
    const qsizetype n = text.size();
    bool prevSpace = true;
    for (qsizetype i = 0; i < n; ++i) {
        const char16_t c = p[i];
        if (isWordSeparator(c)) {
            if (!prevSpace) {
                out.push_back(u' ');
                prevSpace = true;
            }
        } else {
            out.push_back(c);
            prevSpace = false;
        }
    }
    if (!out.empty() && out.back() == u' ')
        out.pop_back();
    return out;
}

int scoreSearchMatch(std::u16string_view key, const std::vector<std::u16string> &words)
{
    if (key.empty() || words.empty())
        return 0;

    int matchedCount = 0;
    int wordScoreSum = 0;
    std::size_t minStart = key.size();
    std::size_t maxEnd = 0;
    std::size_t totalWordLen = 0;
    std::size_t prevPos = std::u16string_view::npos;
    int orderedPairs = 0;

    for (const std::u16string &w : words) {
        if (w.empty())
            continue;
        std::size_t bestPos = std::u16string_view::npos;
        int bestWordScore = -1;
        for (std::size_t pos = key.find(w); pos != std::u16string_view::npos;
             pos = key.find(w, pos + 1)) {
            int s = 150;
            if (pos == 0)
                s = 600;
            else if (isWordSeparator(key[pos - 1]))
                s = 450;
            const std::size_t end = pos + w.size();
            if (end == key.size() || isWordSeparator(key[end]))
                s += 250;
            if (s > bestWordScore) {
                bestWordScore = s;
                bestPos = pos;
            }
        }
        if (bestPos != std::u16string_view::npos) {
            ++matchedCount;
            wordScoreSum += bestWordScore;
            minStart = std::min(minStart, bestPos);
            maxEnd = std::max(maxEnd, bestPos + w.size());
            totalWordLen += w.size();
            if (prevPos != std::u16string_view::npos && bestPos > prevPos)
                ++orderedPairs;
            prevPos = bestPos;
        }
    }

    if (matchedCount == 0)
        return 0;

    int score = matchedCount * 20000 + wordScoreSum + orderedPairs * 300;

    // Exact stem/name and prefix bonuses when all query words matched.
    if (matchedCount == static_cast<int>(words.size())) {
        std::u16string joined;
        for (std::size_t i = 0; i < words.size(); ++i) {
            if (i > 0)
                joined.push_back(u' ');
            joined.append(words[i]);
        }
        const std::size_t dot = key.rfind(u'.');
        const std::u16string_view stem = (dot != std::u16string_view::npos && dot > 0) ? key.substr(0, dot) : key;
        if (key == joined || stem == joined)
            score += 10000;
        else if (key.starts_with(joined))
            score += 5000;
        else if (!words[0].empty() && key.starts_with(words[0]))
            score += 1500;
    }

    // Tighter span between matched keywords ranks higher.
    if (matchedCount >= 2 && maxEnd > minStart) {
        const std::size_t span = maxEnd - minStart;
        const std::size_t gap = span > totalWordLen ? (span - totalWordLen) : 0;
        score += std::max(0, 400 - static_cast<int>(gap) * 8);
    }

    // Mild preference for shorter, cleaner filenames.
    score += std::max(0, 200 - static_cast<int>(key.size()) * 2);
    return score;
}

} // namespace accio::text
