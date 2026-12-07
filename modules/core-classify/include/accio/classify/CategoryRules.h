#pragma once

// File category and program check from the extension (D47, F-021).

#include "accio/core/Category.h"

#include <string_view>

namespace accio::classify {

/// Category for an extension as text::realExtension() returns it (lower-case, no dot).
/// Unknown or empty extensions are Category::Other. Never returns Category::Folder.
core::Category categoryForExtension(std::u16string_view extension) noexcept;

/// True for programs and scripts that need a warning before they are opened (F-021).
bool isProgramExtension(std::u16string_view extension) noexcept;

/// categoryForExtension(text::realExtension(fileName)).
core::Category categoryForFileName(std::u16string_view fileName);

/// isProgramExtension(text::realExtension(fileName)).
bool isProgramFileName(std::u16string_view fileName);

} // namespace accio::classify
