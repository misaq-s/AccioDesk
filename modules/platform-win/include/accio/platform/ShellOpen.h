#pragma once

// Open a file with its default program, or show it in File Explorer (F-021).

#include <cstdint>
#include <filesystem>

namespace accio::platform {

enum class OpenResult : std::uint8_t {
    Ok = 0,
    NotFound,      ///< the file or folder does not exist (any more)
    NoAssociation, ///< Windows has no program for this file type
    Failed
};

/// Starts the default program for \p file. Never runs a verb other than "open". Never throws.
OpenResult openWithDefaultApp(const std::filesystem::path &file);

/// Opens File Explorer with \p file selected. Never throws.
OpenResult showInFolder(const std::filesystem::path &file);

} // namespace accio::platform
