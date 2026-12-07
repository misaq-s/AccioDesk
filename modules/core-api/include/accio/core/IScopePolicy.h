#pragma once

#include <cstdint>
#include <filesystem>

namespace accio::core {

/// Why a path is not part of the library.
enum class SkipReason : std::uint8_t {
    None = 0,
    SystemFolder,
    ProgramFolder,
    ProgramData,
    UserAppData,
    TempFolder,
    AppOwnData,
    RecycleBinOrSystemVolume,
    NetworkLocation,
    UserExcluded
};

/// Decides whether a path belongs to the library. Implementations are immutable and thread-safe.
class IScopePolicy {
public:
    virtual ~IScopePolicy() = default;

    /// \p absolutePath is an absolute Windows path in any letter case; \\?\ prefixes, forward
    /// slashes and trailing separators are accepted. Never throws.
    virtual SkipReason skipReason(const std::filesystem::path &absolutePath) const = 0;

    bool isSkipped(const std::filesystem::path &absolutePath) const
    {
        return skipReason(absolutePath) != SkipReason::None;
    }
};

} // namespace accio::core
