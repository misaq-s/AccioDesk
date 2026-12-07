#pragma once

// Maps the view keys used by QML ("all", "image", ...) to library views and counts.

#include "accio/core/Category.h"
#include "accio/core/ILibraryStore.h"

#include <QString>

#include <array>
#include <optional>
#include <string_view>

namespace accio::ui::detail {

/// The eight keys in tile order.
inline constexpr std::array<std::string_view, 8> kViewKeys = {
    "all", "image", "video", "audio", "document", "archive", "recent", "other"};

/// The Recent view shows files changed in this many days (F-027).
inline constexpr int kRecentDays = 30;
inline constexpr std::int64_t kRecentWindowMs = std::int64_t(kRecentDays) * 24 * 3600 * 1000;

/// Category of a key; nullopt for "all", "recent" and for unknown keys.
inline std::optional<core::Category> categoryForKey(const QString &key)
{
    for (int c = 1; c < core::kCategoryCount; ++c) {
        const auto category = static_cast<core::Category>(c);
        if (key == QLatin1String(core::categoryId(category)))
            return category;
    }
    return std::nullopt;
}

inline bool isRecentKey(const QString &key)
{
    return key == QLatin1String("recent");
}

inline bool isKnownKey(const QString &key)
{
    return key == QLatin1String("all") || isRecentKey(key) || categoryForKey(key).has_value();
}

/// The view of a key. "recent" is every file changed in the last 30 days before \p nowMs.
inline core::ViewSpec viewSpecForKey(const QString &key, core::SortOrder order, std::int64_t nowMs)
{
    core::ViewSpec spec;
    spec.category = categoryForKey(key);
    spec.order = order;
    if (isRecentKey(key))
        spec.modifiedSinceMs = nowMs - kRecentWindowMs;
    return spec;
}

/// Number of entries the view of \p key shows, from the kept counts. For "recent" the kept
/// counts cannot tell: the total file count stands in as a change marker.
inline qint64 countForKey(const core::LibraryCounts &counts, const QString &key)
{
    if (const auto category = categoryForKey(key))
        return counts.count(*category);
    return key == QLatin1String("all") || isRecentKey(key) ? counts.totalFiles() : 0;
}

} // namespace accio::ui::detail
