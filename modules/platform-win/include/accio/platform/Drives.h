#pragma once

// Local drives of this machine (minimal F-007 until the drive registry exists).

#include "accio/core/LibraryTypes.h"

#include <filesystem>
#include <optional>
#include <vector>

namespace accio::platform {

struct DriveInfo {
    std::filesystem::path root; ///< "C:\"
    bool removable = false;     ///< USB stick or card; false for fixed disks
    core::VolumeInfo volume;    ///< label and serial; rootPath is "C:\"
};

/// Fixed and removable drives that are ready, ordered by drive letter.
/// Network drives, optical drives and RAM disks are never listed. Never throws.
std::vector<DriveInfo> listLocalDrives();

/// Label and serial of the volume that holds \p root, with rootPath in the Root record format
/// (back-slashes, no trailing separator except for a drive root). nullopt if it cannot be read.
std::optional<core::VolumeInfo> volumeInfoFor(const std::filesystem::path &root);

} // namespace accio::platform
