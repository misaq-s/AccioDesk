#pragma once

// Private seam and pure helpers for Recycle Bin operations, so tests never touch the real Recycle Bin.
// Not part of the public API.

#include "accio/platform/RecycleBin.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace accio::platform::detail {

struct RecycleBinBackend {
    RecycleBinSummary (*query)(const std::filesystem::path &rootOrEmpty) = nullptr;
    std::vector<RecycleBinItem> (*list)(const std::atomic_bool *cancel, bool *ok) = nullptr;
    RecycleBinBatchResult (*restore)(
        const std::vector<std::u16string> &binPaths,
        const std::function<void(int processed, int total)> &onProgress,
        const std::atomic_bool *cancel) = nullptr;
    RecycleBinBatchResult (*deletePermanently)(
        const std::vector<std::u16string> &binPaths,
        const std::function<void(int processed, int total)> &onProgress,
        const std::atomic_bool *cancel) = nullptr;
    RecycleBinStatus (*empty)(const std::filesystem::path &rootOrEmpty,
                              std::uint32_t *win32Error) = nullptr;
};

/// Replaces the backend used by Recycle Bin functions; returns the previous one.
/// Tests only; not thread-safe.
RecycleBinBackend setRecycleBinBackend(RecycleBinBackend backend);

struct ScopedRecycleBinBackend {
    RecycleBinBackend previous;
    explicit ScopedRecycleBinBackend(RecycleBinBackend replacement)
        : previous(setRecycleBinBackend(replacement))
    {
    }
    ScopedRecycleBinBackend(const ScopedRecycleBinBackend &) = delete;
    ScopedRecycleBinBackend &operator=(const ScopedRecycleBinBackend &) = delete;
    ~ScopedRecycleBinBackend() { setRecycleBinBackend(previous); }
};

/// Pure helper converting a Windows FILETIME (100ns intervals since 1601-01-01 UTC) to Unix ms UTC.
/// Returns 0 for zero or pre-1970 timestamps.
std::int64_t fileTimeToUnixMs(std::uint32_t lowDateTime, std::uint32_t highDateTime);

/// Pure helper combining an original folder and display name into a full original path.
std::u16string joinOriginalPath(const std::u16string &folder, const std::u16string &name);

/// Pure helper mapping Win32/COM HRESULT values to RecycleBinStatus.
/// Uses `long` to avoid leaking <windows.h> into this header.
RecycleBinStatus mapRecycleBinHResult(long hr, std::uint32_t *win32Error = nullptr);

} // namespace accio::platform::detail
