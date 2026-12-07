#pragma once

// Contract of the volume scanner (F-009). Strictly read-only.

#include "accio/core/IScopePolicy.h"
#include "accio/core/LibraryTypes.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <span>

namespace accio::core {

/// Why a folder could not be read.
enum class ScanIssue : std::uint8_t {
    AccessDenied = 1,
    NotFound = 2, ///< disappeared while scanning
    Other = 3
};

/// Receives the results of a scan. All calls come from the thread that called IScanner::scan().
class IScanSink {
public:
    virtual ~IScanSink() = default;

    /// A batch of at most 10,000 records. The Root record is the first record of the first batch.
    /// A folder's record always comes before the records of its children (maybe in an earlier batch).
    virtual void onRecords(std::span<const ScanRecord> batch) = 0;

    /// A folder that could not be opened or listed. The scan goes on.
    virtual void onUnreadable(const std::filesystem::path &folder, ScanIssue issue,
                              std::uint32_t osError) = 0;
};

struct ScanSummary {
    bool rootOk = false;    ///< false: the root itself could not be opened; nothing was reported
    bool cancelled = false; ///< the cancel flag stopped the scan early
    std::int64_t files = 0;
    std::int64_t folders = 0;         ///< without the root
    std::int64_t unreadableFolders = 0;
    std::int64_t skippedByPolicy = 0; ///< folders not entered because the scope policy skips them
};

class IScanner {
public:
    virtual ~IScanner() = default;

    /// Walks \p root and everything below it and reports each file and folder once.
    /// Blocks until done or until \p cancel becomes true (checked at least once per folder).
    /// Never writes to the scanned volume and never reads file contents. Never throws.
    virtual ScanSummary scan(const std::filesystem::path &root, const IScopePolicy &policy,
                             IScanSink &sink, const std::atomic<bool> &cancel) = 0;
};

} // namespace accio::core
