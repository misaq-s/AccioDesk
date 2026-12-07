#pragma once

#include <cstdint>
#include <string_view>

namespace accio::core {

/// File category of an index entry (decision D47).
/// The numeric values are stored in the database column `cat`: never renumber them.
/// Product names: Image = "Photos", Audio = "Music", Other = "Other files".
enum class Category : std::uint8_t {
    Folder = 0,
    Image = 1,
    Video = 2,
    Audio = 3,
    Document = 4,
    Archive = 5,
    Other = 6
};

inline constexpr int kCategoryCount = 7;

/// Stable ASCII id of a category, for settings and logs (never shown to the user).
constexpr std::string_view categoryId(Category c) noexcept
{
    switch (c) {
    case Category::Folder:
        return "folder";
    case Category::Image:
        return "image";
    case Category::Video:
        return "video";
    case Category::Audio:
        return "audio";
    case Category::Document:
        return "document";
    case Category::Archive:
        return "archive";
    case Category::Other:
        return "other";
    }
    return "other";
}

} // namespace accio::core
