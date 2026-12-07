#include "accio/text/NameText.h"

#include <QChar>
#include <QString>

#include <array>
#include <cstddef>
#include <cstdint>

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

} // namespace accio::text
