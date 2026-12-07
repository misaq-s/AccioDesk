#pragma once

// Private: the path normalization shared by ScopePolicy and ScopeStore.

#include <QString>
#include <QStringView>

#include <filesystem>

namespace accio::scope::detail {

constexpr bool isAsciiAlpha(char16_t c) noexcept
{
    return (c >= u'A' && c <= u'Z') || (c >= u'a' && c <= u'z');
}

inline bool isDriveRoot(QStringView s) noexcept
{
    return s.size() == 3 && isAsciiAlpha(s[0].unicode()) && s[1] == u':' && s[2] == u'\\';
}

inline bool isUncPath(QStringView s) noexcept
{
    return s.size() > 2 && s[0] == u'\\' && s[1] == u'\\' && s[2] != u'\\';
}

inline bool isAbsoluteNormalized(QStringView s) noexcept
{
    if (isUncPath(s)) {
        return true;
    }
    return s.size() >= 3 && isAsciiAlpha(s[0].unicode()) && s[1] == u':' && s[2] == u'\\';
}

// Normalizes a Windows path string without touching the filesystem.
// Returns an empty string if the input is empty or contains only separators.
inline QString normalizeSeparatorsAndPrefix(const std::filesystem::path &path)
{
    QString s = QString::fromStdWString(path.native());
    if (s.isEmpty()) {
        return {};
    }

    s.replace(u'/', u'\\');

    if (s.startsWith(QStringView(u"\\\\?\\"))) {
        if (s.size() >= 8
            && s.sliced(4, 4).compare(QStringView(u"UNC\\"), Qt::CaseInsensitive) == 0) {
            s = QStringLiteral("\\\\") + s.sliced(8);
        } else {
            s = s.sliced(4);
        }
    }

    if (s.isEmpty()) {
        return {};
    }

    const bool startsWithDoubleSlash = s.startsWith(QStringView(u"\\\\"));
    QString collapsed;
    collapsed.reserve(s.size());

    qsizetype i = 0;
    if (startsWithDoubleSlash) {
        collapsed.append(QStringView(u"\\\\"));
        while (i < s.size() && s[i] == u'\\') {
            ++i;
        }
        // Reject strings made solely of separators (e.g. "\\\" or "///").
        if (i == s.size()) {
            return {};
        }
    }

    bool prevWasSlash = false;
    for (; i < s.size(); ++i) {
        const QChar ch = s[i];
        if (ch == u'\\') {
            if (!prevWasSlash) {
                collapsed.append(u'\\');
                prevWasSlash = true;
            }
        } else {
            collapsed.append(ch);
            prevWasSlash = false;
        }
    }

    if (collapsed.size() > 1 && collapsed.endsWith(u'\\') && !isDriveRoot(collapsed)) {
        collapsed.chop(1);
    }

    if (collapsed == QStringView(u"\\")) {
        return {};
    }

    return collapsed;
}

inline QString normalizeAbsoluteFolded(const std::filesystem::path &path)
{
    const QString norm = normalizeSeparatorsAndPrefix(path);
    if (!isAbsoluteNormalized(norm)) {
        return {};
    }
    return norm.toCaseFolded();
}

} // namespace accio::scope::detail
