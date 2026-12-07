#pragma once

// What a scan covers: the local drives, the user's choice per drive, and the scope policy
// (F-032, F-036). The app implements this interface; the view models only use it.

#include "accio/core/IScopePolicy.h"
#include "accio/core/LibraryTypes.h"

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace accio::ui {

/// One folder tree to scan, with the identity of its volume.
struct ScanRoot {
    std::filesystem::path path;
    core::VolumeInfo volume;
};

/// One local drive and whether the user wants it in the library.
struct DriveChoice {
    ScanRoot root;
    bool removable = false;
    bool included = true;
};

/// Called on the GUI thread only. The object must outlive every view model.
class IScanPlan {
public:
    virtual ~IScanPlan() = default;

    /// The drives that are connected now, ordered by root path, with the user's choice.
    virtual std::vector<DriveChoice> drives() = 0;

    /// Saves the user's choice for a drive at once. \p rootPath is ScanRoot::volume.rootPath.
    /// Returns false when it could not be saved.
    virtual bool setIncluded(const std::u16string &rootPath, bool included) = 0;

    /// The policy for the next scan (built from the current choices). The scan thread keeps the
    /// shared pointer until it ends, so a later change never affects a running scan.
    virtual std::shared_ptr<const core::IScopePolicy> policy() = 0;
};

} // namespace accio::ui
