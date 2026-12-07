#pragma once

// Value types shared by the scanner, the index store and the view models (Slice 1 contracts).

#include "accio/core/Category.h"

#include <array>
#include <compare>
#include <cstdint>
#include <string>

namespace accio::core {

/// Row id of an entry in the index. 0 is never a valid id.
using EntryId = std::int64_t;

/// Row id of a scanned volume (scan root) in the index. 0 is never a valid id.
using VolumeId = std::int32_t;

/// 128-bit file id from the file system (D39). All zero means "none" (the parent of a root).
struct FileId {
    std::array<std::uint8_t, 16> bytes{};

    bool isNull() const noexcept
    {
        for (std::uint8_t b : bytes) {
            if (b != 0)
                return false;
        }
        return true;
    }
    auto operator<=>(const FileId &) const = default;
};

/// Bit flags of an entry. The values are stored in the database column `flags`: never renumber.
namespace EntryFlags {
inline constexpr std::uint32_t Hidden = 1u << 0;       ///< FILE_ATTRIBUTE_HIDDEN
inline constexpr std::uint32_t System = 1u << 1;       ///< FILE_ATTRIBUTE_SYSTEM
inline constexpr std::uint32_t OnlineOnly = 1u << 2;   ///< cloud placeholder, content not on disk
inline constexpr std::uint32_t Root = 1u << 3;         ///< the scan root folder itself
inline constexpr std::uint32_t ReparsePoint = 1u << 4; ///< junction or symbolic link (never followed)
} // namespace EntryFlags

/// One file or folder found by the scanner.
struct ScanRecord {
    FileId fid;
    FileId parentFid; ///< null for the Root record
    /// File or folder name without any path. For the Root record: the absolute root path with
    /// back-slashes and no trailing separator, except a drive root, which keeps it ("D:\").
    std::u16string name;
    std::int64_t size = 0;    ///< bytes; 0 for folders
    std::int64_t mtimeMs = 0; ///< last write time, milliseconds since 1970-01-01 UTC
    std::int64_t ctimeMs = 0; ///< creation time, same unit
    Category category = Category::Other; ///< Category::Folder for folders
    std::uint32_t flags = 0;  ///< EntryFlags bits
};

/// One entry as read from the index for a list row.
struct EntryRow {
    EntryId id = 0;
    VolumeId volume = 0;
    std::u16string name;
    std::int64_t size = 0;
    std::int64_t mtimeMs = 0;
    Category category = Category::Other;
    std::uint32_t flags = 0;
};

/// Minimal identity of a scanned volume until the drive registry exists (F-007, spike 06).
/// Two VolumeInfo values mean the same volume when serial and rootPath are equal
/// (rootPath compared without letter case).
struct VolumeInfo {
    std::u16string rootPath;  ///< same format as the Root record name
    std::u16string label;     ///< volume label, may be empty
    std::uint32_t serial = 0; ///< volume serial number, 0 if unknown
};

/// Persistent change-journal position for a scanned volume (F-030, D41).
struct VolumeJournalAnchor {
    std::uint64_t journalId = 0; ///< 0 when the file system has no change journal (e.g. exFAT)
    std::int64_t lastUsn = 0;    ///< next USN recorded before scan or after delta commit

    bool operator==(const VolumeJournalAnchor &) const = default;
};

} // namespace accio::core
