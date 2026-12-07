#pragma once

// Unprivileged NTFS USN journal catch-up, exFAT folder-mtime catch-up, and live path resolver
// (F-029, F-030; D41). Strictly read-only.

#include "accio/core/Category.h"
#include "accio/core/IJournalSync.h"

#include <string_view>

namespace accio::watch {

class UsnJournalSync final : public core::IJournalSync
{
public:
    using CategoryFn = core::Category (*)(std::u16string_view fileName);

    explicit UsnJournalSync(CategoryFn categoryOf);

    std::optional<core::VolumeJournalAnchor> queryAnchor(const std::filesystem::path &root) override;

    core::CatchUpResult computeCatchUp(core::VolumeId volume,
                                         const std::filesystem::path &root,
                                         const core::VolumeJournalAnchor &savedAnchor,
                                         const core::IScopePolicy &policy,
                                         const std::atomic<bool> &cancel) override;

    core::CatchUpResult computeFolderMtimeCatchUp(core::VolumeId volume,
                                                    const std::filesystem::path &root,
                                                    std::span<const core::FolderStamp> knownFolders,
                                                    const core::IScopePolicy &policy,
                                                    const std::atomic<bool> &cancel) override;

    core::IndexDelta resolvePaths(
        core::VolumeId volume,
        const std::filesystem::path &root,
        std::span<const std::u16string> changedRelPaths,
        std::span<const std::u16string> removedRelPaths,
        const core::IScopePolicy &policy,
        const std::function<std::optional<core::FileId>(std::span<const std::u16string>)> &lookupFid,
        std::vector<std::u16string> &lockedRetryPaths,
        const std::atomic<bool> &cancel) override;

private:
    CategoryFn m_categoryOf;
};

} // namespace accio::watch
