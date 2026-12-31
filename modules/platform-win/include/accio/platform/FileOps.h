#pragma once

// Safe file probing and deletion helpers (Recycle Bin or permanent delete).

#include <cstdint>
#include <filesystem>

namespace accio::platform {

enum class DeleteMode : std::uint8_t {
    RecycleBin = 0,
    Permanent = 1
};

enum class DeleteStatus : std::uint8_t {
    Ok = 0,
    NotFound,
    TooBigForRecycleBin,
    NoRecycleBin,
    InUse,
    AccessDenied,
    IsDirectory,
    Cancelled,
    Failed
};

struct DeleteProbe {
    bool exists = false;
    bool isDirectory = false;
    bool isCloudPlaceholder = false;
    bool hasRecycleBin = false;
};

struct DeleteItemResult {
    DeleteStatus status = DeleteStatus::Failed;
    std::uint32_t win32Error = 0;
};

/// Probes \p file before deletion without modifying it. Never throws.
DeleteProbe probeFileForDelete(const std::filesystem::path &file);

/// Deletes a single file (never a directory) via the Recycle Bin or permanently.
/// In DeleteMode::RecycleBin, refuses to fall back to permanent deletion. Never throws.
DeleteItemResult deleteFile(const std::filesystem::path &file, DeleteMode mode);

} // namespace accio::platform
