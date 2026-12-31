#pragma once

// Offline duplicate file detection over indexed library entries (G10).

#include "accio/core/ILibraryStore.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <unordered_set>
#include <vector>

namespace accio::cleaner {

/// Hashing strategy for duplicate file detection.
enum class DuplicateScanMode : std::uint8_t {
    Fast = 0, ///< Exact size + 10-point XXH3-128 fingerprint (full hash for files <= 512 KiB)
    Exact = 1 ///< Exact size + fast fingerprint + 100% byte-by-byte XXH3-128 verification
};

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
    /// Fast fingerprint mode or full byte-by-byte verification mode.
    DuplicateScanMode mode = DuplicateScanMode::Fast;
    /// Optional SQLite hash cache path; empty keeps results in memory only.
    std::u16string hashCachePath;
};

/// One set of duplicate files sharing the same size and XXH3-128 digest (32 lowercase hex chars).
struct DuplicateGroup {
    std::int64_t fileSize = 0;
    std::string contentHashHex;
    /// Matching entries sorted by id ascending (always at least 2 entries).
    std::vector<core::EntryRow> files;
    /// True when verified over 100% of file bytes (always true for files <= 512 KiB).
    bool exactVerified = false;

    std::int64_t wastedBytes() const noexcept
    {
        return files.size() > 1 ? fileSize * static_cast<std::int64_t>(files.size() - 1) : 0;
    }
};

/// Result of a duplicate file scan.
struct DuplicateScanResult {
    /// Groups sorted by wastedBytes() desc, fileSize desc, files.front().id asc.
    std::vector<DuplicateGroup> groups;
    std::int64_t totalDuplicateFiles = 0;
    std::int64_t totalWastedBytes = 0;
    std::int64_t skippedUnreadable = 0;
    std::int64_t cacheHits = 0;
    /// True iff every returned group is 100% byte-verified (vacuously true when no groups).
    bool exactVerified = true;
    bool cancelled = false;
};

/// Progress notification emitted during each scan stage
/// (1 = size, 2 = fast fingerprint, 3 = full hash).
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

/// Finds duplicate files using a 3-stage XXH3-128 pipeline with hardlink deduplication and
/// optional persistent hash caching:
///   1. Group candidates by exact file size (streaming LargestFirst from the index), resolve paths
///      and FileIds once, and collapse duplicate hardlinks sharing (volume, FileId).
///   2. Compute a 10-point XXH3-128 fast fingerprint (or full raw XXH3-128 for files <= 512 KiB),
///      reusing cached digests and dispatching misses across per-volume workers.
///   3. In DuplicateScanMode::Exact, stream full XXH3-128 verification (smallest candidates first)
///      for uncached files larger than 512 KiB.
/// When @p onGroupFound is provided, each confirmed DuplicateGroup is reported as soon as it is
/// ready.
DuplicateScanResult findDuplicates(core::ILibraryReader &reader,
                                   const DuplicateScanOptions &options,
                                   const std::atomic<bool> &cancel,
                                   const ProgressCallback &progress = {},
                                   const GroupCallback &onGroupFound = {});

/// Result of targeted byte-for-byte verification of one duplicate group.
struct VerifyGroupResult {
    /// True iff all files exist, match their indexed size, and share one full XXH3-128 digest.
    bool verifiedIdentical = false;
    bool cancelled = false;
    /// Entry ids that were missing, unreadable, cloud placeholders, or changed size on disk.
    std::vector<core::EntryId> unreadableOrChangedIds;
};

/// Verifies 100% byte-for-byte identity for one duplicate group using XXH3-128 and optional
/// hashes.db cache. Never modifies user files.
VerifyGroupResult verifyDuplicateGroupExact(
    core::ILibraryReader &reader,
    std::span<const core::EntryRow> groupFiles,
    const std::u16string &hashCachePath,
    const std::atomic<bool> &cancel,
    const std::function<void(std::int64_t bytesDone, std::int64_t bytesTotal)> &onBytes = {});

} // namespace accio::cleaner
