#pragma once

// Private seam for the two real shell calls, so tests never start a program or an Explorer window.
// Not part of the public API.

#include <cstdint>
#include <filesystem>

namespace accio::platform::detail {

/// Each function returns 0 on success, otherwise a Win32 error code.
struct ShellBackend {
    std::uint32_t (*openFile)(const std::filesystem::path &file);
    std::uint32_t (*showFile)(const std::filesystem::path &file);
};

/// Replaces the backend used by openWithDefaultApp / showInFolder; returns the previous one.
/// Tests only; not thread-safe.
ShellBackend setShellBackend(ShellBackend backend);

} // namespace accio::platform::detail
