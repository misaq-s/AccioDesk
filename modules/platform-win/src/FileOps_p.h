#pragma once

// Private seam and pure helpers for file probe/delete, so tests never touch the Recycle Bin.
// Not part of the public API.

#include "accio/platform/FileOps.h"

#include <filesystem>

namespace accio::platform::detail {

struct FileOpsBackend {
    DeleteProbe (*probeFile)(const std::filesystem::path &file);
    DeleteItemResult (*deleteFile)(const std::filesystem::path &file, DeleteMode mode);
};

/// Replaces the backend used by probeFileForDelete / deleteFile; returns the previous one.
/// Tests only; not thread-safe.
FileOpsBackend setFileOpsBackend(FileOpsBackend backend);

/// Pure helper that maps IFileOperation/sink HRESULTs and safety flags to DeleteItemResult.
/// Uses `long` to match Win32 HRESULT without leaking <windows.h> into this header.
DeleteItemResult mapDeleteHResult(long hr,
                                  long postHr,
                                  bool refusedPermanent,
                                  bool recycledItemCreated,
                                  DeleteMode mode);

} // namespace accio::platform::detail
