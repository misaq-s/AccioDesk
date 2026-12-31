#pragma once

// Windows Recycle Bin query, enumeration, restore, permanent delete, and empty helpers.

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace accio::platform {

enum class RecycleBinStatus : std::uint8_t {
    Ok = 0,
    NotFound,
    AccessDenied,
    InUse,
    DestExists,
    Cancelled,
    Failed
};

struct RecycleBinSummary {
    std::int64_t itemCount = 0;
    std::int64_t totalBytes = 0;
    bool ok = false;
};

struct RecycleBinItem {
    std::u16string binPath;        ///< Unique parsing path inside $Recycle.Bin (SIGDN_DESKTOPABSOLUTEPARSING)
    std::u16string name;           ///< Display name (SIGDN_NORMALDISPLAY)
    std::u16string originalFolder; ///< Original folder path (PKEY_DisplacedFrom)
    std::u16string originalPath;   ///< originalFolder + "\" + name (when originalFolder is non-empty)
    std::int64_t sizeBytes = 0;    ///< PKEY_Size (0 if unavailable, e.g. some folders)
    std::int64_t deletedUtcMs = 0; ///< PKEY_DisplacedDate as Unix epoch ms UTC (0 if unavailable)
    bool isFolder = false;         ///< SFGAO_FOLDER
};

struct RecycleBinItemResult {
    std::u16string binPath;
    RecycleBinStatus status = RecycleBinStatus::Failed;
    std::uint32_t win32Error = 0;
};

struct RecycleBinBatchResult {
    std::vector<RecycleBinItemResult> items;
    bool cancelled = false;
};

/// Returns the item count and total size of the Recycle Bin (all drives when rootOrEmpty is empty).
/// Never throws.
RecycleBinSummary queryRecycleBin(const std::filesystem::path &rootOrEmpty = {});

/// Enumerates items currently in the Windows Recycle Bin. Never throws.
std::vector<RecycleBinItem> listRecycleBinItems(const std::atomic_bool *cancel = nullptr,
                                                bool *ok = nullptr);

/// Restores items identified by their unique binPath values back to their original locations.
/// Refuses to overwrite if the destination already exists (returns RecycleBinStatus::DestExists).
/// Never throws.
RecycleBinBatchResult restoreRecycleBinItems(
    const std::vector<std::u16string> &binPaths,
    const std::function<void(int processed, int total)> &onProgress = {},
    const std::atomic_bool *cancel = nullptr);

/// Permanently deletes items inside the Recycle Bin using IFileOperation (removing both $R and $I).
/// Never throws.
RecycleBinBatchResult deleteRecycleBinItemsPermanently(
    const std::vector<std::u16string> &binPaths,
    const std::function<void(int processed, int total)> &onProgress = {},
    const std::atomic_bool *cancel = nullptr);

/// Empties the Recycle Bin silently without showing system dialogs.
/// Returns RecycleBinStatus::Ok when already empty. Never throws.
RecycleBinStatus emptyRecycleBin(const std::filesystem::path &rootOrEmpty = {},
                                 std::uint32_t *win32Error = nullptr);

} // namespace accio::platform
