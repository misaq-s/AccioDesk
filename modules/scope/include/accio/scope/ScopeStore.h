#pragma once

// Saves and loads the user's scope settings as a small JSON file (F-006, F-032, F-036).

#include "accio/scope/ScopePolicy.h"

#include <QString>

#include <filesystem>
#include <optional>

namespace accio::scope {

/// What loadScopeSettings() found.
enum class LoadStatus {
    Loaded,  ///< a valid file
    Missing, ///< no file: default settings are returned
    Invalid  ///< the file could not be read or is not valid: default settings are returned
};

/// Reads the settings file. Always returns usable settings; \p status may be nullptr. Never throws.
ScopeSettings loadScopeSettings(const QString &file, LoadStatus *status = nullptr);

/// Writes the settings file in one step (the old file stays whole if writing fails).
/// The folder of \p file must exist. Returns false on failure. Never throws.
bool saveScopeSettings(const QString &file, const ScopeSettings &settings);

/// Returns \p settings with \p path added to the user's exclusions (once; compared the way the
/// scope policy compares paths: letter case, separators and a trailing separator do not matter).
ScopeSettings withExclusion(ScopeSettings settings, const std::filesystem::path &path);

/// Returns \p settings without \p path in the user's exclusions.
ScopeSettings withoutExclusion(ScopeSettings settings, const std::filesystem::path &path);

/// True when \p path is one of the user's exclusions (same comparison).
bool isExcluded(const ScopeSettings &settings, const std::filesystem::path &path);

} // namespace accio::scope
