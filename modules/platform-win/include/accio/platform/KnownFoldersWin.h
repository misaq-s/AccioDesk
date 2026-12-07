#pragma once

// The real system locations of this Windows machine (F-006).

#include "accio/core/IKnownFolders.h"

#include <filesystem>
#include <string>
#include <vector>

namespace accio::platform {

class KnownFoldersWin final : public core::IKnownFolders {
public:
    struct QuickFolder {
        std::u16string id;
        std::filesystem::path path;
    };

    /// \p appDataDir is the data folder of AccioDesk (it becomes SystemLocations::appDataDir).
    explicit KnownFoldersWin(std::filesystem::path appDataDir);

    core::SystemLocations systemLocations() const override;
    std::vector<QuickFolder> userQuickFolders() const;

private:
    std::filesystem::path m_appDataDir;
};

} // namespace accio::platform
