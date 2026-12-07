#pragma once

#include "accio/core/IKnownFolders.h"

#include <filesystem>

namespace accio::test {

/// Deterministic Windows system locations fixture for tests.
class FakeKnownFolders : public accio::core::IKnownFolders
{
public:
    accio::core::SystemLocations locations;

    FakeKnownFolders()
    {
        locations.windowsDir = std::filesystem::path(L"C:\\Windows");
        locations.programFilesDirs = {
            std::filesystem::path(L"C:\\Program Files"),
            std::filesystem::path(L"C:\\Program Files (x86)"),
        };
        locations.programDataDir = std::filesystem::path(L"C:\\ProgramData");
        locations.userProfileDirs = {
            std::filesystem::path(L"C:\\Users\\Sara"),
            std::filesystem::path(L"D:\\Users\\Kaveh"),
        };
        locations.tempDirs = {
            std::filesystem::path(L"C:\\Windows\\Temp"),
            std::filesystem::path(L"C:\\Users\\Sara\\AppData\\Local\\Temp"),
        };
        locations.appDataDir =
            std::filesystem::path(L"C:\\Users\\Sara\\AppData\\Roaming\\AccioDesk");
    }

    accio::core::SystemLocations systemLocations() const override
    {
        return locations;
    }
};

} // namespace accio::test
