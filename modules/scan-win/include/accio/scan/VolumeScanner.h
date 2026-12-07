#pragma once

// Read-only volume scanner for Windows (F-009, D40).

#include "accio/core/IScanner.h"

#include <string_view>

namespace accio::scan {

/// Gives the category of a file from its name (folders never reach this function).
using CategoryFn = core::Category (*)(std::u16string_view fileName);

/// Single-threaded scanner that lists folders in bulk with file ids and never opens a file.
class VolumeScanner final : public core::IScanner {
public:
    explicit VolumeScanner(CategoryFn categoryOf);

    core::ScanSummary scan(const std::filesystem::path &root, const core::IScopePolicy &policy,
                           core::IScanSink &sink, const std::atomic<bool> &cancel) override;

private:
    CategoryFn m_categoryOf;
};

} // namespace accio::scan
