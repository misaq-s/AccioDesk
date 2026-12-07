#pragma once

#include <filesystem>
#include <vector>

namespace accio::core {

/// Well-known system locations used to build the default skip list (F-006, D57).
/// Empty paths mean "not known on this system".
struct SystemLocations {
    std::filesystem::path windowsDir;                    ///< for example C:\Windows
    std::vector<std::filesystem::path> programFilesDirs; ///< Program Files, Program Files (x86)
    std::filesystem::path programDataDir;                ///< for example C:\ProgramData
    std::vector<std::filesystem::path> userProfileDirs;  ///< every profile root, for example C:\Users\Sara
    std::vector<std::filesystem::path> tempDirs;         ///< system and per-user temp folders
    std::filesystem::path appDataDir;                    ///< AccioDesk's own data folder
};

/// Source of the system locations. The real implementation asks the operating system;
/// tests use a fake (tests/support).
class IKnownFolders {
public:
    virtual ~IKnownFolders() = default;
    virtual SystemLocations systemLocations() const = 0;
};

} // namespace accio::core
