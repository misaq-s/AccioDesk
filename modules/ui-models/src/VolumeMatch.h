#pragma once

#include "accio/core/LibraryTypes.h"

#include <QString>

#include <string>

namespace accio::ui::detail {

/// True when a and b are the same volume: equal serial and equal rootPath without letter case
/// (the rule of core::VolumeInfo).
inline bool sameVolume(const core::VolumeInfo &a, const core::VolumeInfo &b)
{
    if (a.serial != b.serial)
        return false;
    return QString::compare(QString::fromUtf16(a.rootPath.data(), qsizetype(a.rootPath.size())),
                            QString::fromUtf16(b.rootPath.data(), qsizetype(b.rootPath.size())),
                            Qt::CaseInsensitive) == 0;
}

/// True when \p path lies on the root \p rootPath, compared without letter case:
/// path starts with rootPath, and either rootPath ends with '\' or path is exactly rootPath
/// or the next character of path is '\'. An empty rootPath is never a match.
inline bool pathIsOnRoot(const std::u16string &path, const std::u16string &rootPath)
{
    if (rootPath.empty() || path.size() < rootPath.size())
        return false;
    if (QString::compare(QString::fromUtf16(path.data(), qsizetype(rootPath.size())),
                         QString::fromUtf16(rootPath.data(), qsizetype(rootPath.size())),
                         Qt::CaseInsensitive) != 0) {
        return false;
    }
    return rootPath.back() == u'\\' || path.size() == rootPath.size()
        || path[rootPath.size()] == u'\\';
}

} // namespace accio::ui::detail
