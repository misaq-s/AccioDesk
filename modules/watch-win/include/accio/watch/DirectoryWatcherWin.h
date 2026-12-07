#pragma once

// Win32 IOCP + ReadDirectoryChangesW live watcher (F-029; D28, D53).
// One IOCP handle and one background thread watch all connected roots with 0% idle CPU.

#include "accio/core/IChangeSource.h"

#include <memory>

namespace accio::watch {

class DirectoryWatcherWin final : public core::IChangeSource
{
public:
    explicit DirectoryWatcherWin(core::IChangeSink &sink);
    ~DirectoryWatcherWin() override;

    DirectoryWatcherWin(const DirectoryWatcherWin &) = delete;
    DirectoryWatcherWin &operator=(const DirectoryWatcherWin &) = delete;

    void setWatchedVolumes(
        std::span<const std::pair<core::VolumeId, std::filesystem::path>> roots) override;

    void stop() override;

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace accio::watch
