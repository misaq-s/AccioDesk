#pragma once

// Free and total space of the volume that holds a path (F-035).

#include <cstdint>
#include <filesystem>
#include <optional>

namespace accio::platform {

struct DiskSpace {
    std::uint64_t totalBytes = 0;
    std::uint64_t freeBytes = 0; ///< free for the current user
};

/// nullopt when the path is empty or relative, or the volume cannot be asked (not ready).
/// Never shows a system dialog. Never throws.
std::optional<DiskSpace> diskSpaceFor(const std::filesystem::path &path);

} // namespace accio::platform
