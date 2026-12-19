#pragma once

// Offline duplicate file detection over indexed library entries (G10).

#include "accio/core/ILibraryStore.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace accio::cleaner {

/// Filter and volume options for a duplicate scan.
struct DuplicateScanOptions {
    /// One category to scan, or nullopt for all file categories.
    /// Category::Folder always yields an empty result.
    std::optional<core::Category> category;
    /// Minimum file size in bytes to consider (clamped to at least 1).
    std::int64_t minSizeBytes = 1;
    /// Skip entries flagged as EntryFlags::OnlineOnly (cloud placeholders).
    bool skipOnlineOnly = true;
    /// When non-empty, only entries on these volumes are scanned.
    std::unordered_set<core::VolumeId> connectedVolumes;
};

/// One set of byte-identical files sharing the same size and SHA-256 hash.
struct DuplicateGroup {
    std::int64_t fileSize = 0;
    std::string contentHashHex;
    /// Matching entries sorted by id ascending (always at least 2 entries).
    std::vector<core::EntryRow> files;

    std::int64_t wastedBytes() const noexcept
    {
        return files.size() > 1
            ? fileSize * static_cast<std::int64_t>(files.size() - 1)
            : 0;
    }
};

/// Result of a duplicate file scan.
struct DuplicateScanResult {
    /// Groups sorted by wastedBytes() desc, fileSize desc, files.front().id asc.
    std::vector<DuplicateGroup> groups;
    std::int64_t totalDuplicateFiles = 0;
    std::int64_t totalWastedBytes = 0;
    std::int64_t skippedUnreadable = 0;
    bool cancelled = false;
};

/// Progress notification emitted during each scan stage (1 = size, 2 = partial hash, 3 = full hash).
struct DuplicateProgress {
    int stage = 0;
    std::int64_t processed = 0;
    std::int64_t total = 0;
    /// Byte progress during Stage 3 full hashing (0 in earlier stages).
    std::int64_t bytesProcessed = 0;
    std::int64_t bytesTotal = 0;
};

using ProgressCallback = std::function<void(const DuplicateProgress &)>;
using GroupCallback = std::function<void(const DuplicateGroup &)>;

/// Finds exact duplicate files using a 3-stage pipeline:
///   1. Group candidates by exact file size (streaming LargestFirst from the index).
///   2. Hash the first 4 KiB + middle 4 KiB + last 4 KiB (or full content directly for files <= 12 KiB).
///   3. Stream full SHA-256 (smallest candidates first) for surviving files larger than 12 KiB.
/// When @p onGroupFound is provided, each confirmed DuplicateGroup is reported as soon as it is verified.
DuplicateScanResult findDuplicates(core::ILibraryReader &reader,
                                   const DuplicateScanOptions &options,
                                   const std::atomic<bool> &cancel,
                                   const ProgressCallback &progress = {},
                                   const GroupCallback &onGroupFound = {});

} // namespace accio::cleaner
