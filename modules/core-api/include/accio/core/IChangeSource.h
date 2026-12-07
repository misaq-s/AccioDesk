#pragma once

// Platform-agnostic live file system watcher contract (F-029; D11, D28).
// Header-only, std only (no Qt or OS headers).

#include "accio/core/IScopePolicy.h"
#include "accio/core/LibraryTypes.h"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace accio::core {

enum class RawChangeKind : std::uint8_t {
    Added = 0,
    Removed = 1,
    Modified = 2,
    RenamedOld = 3,
    RenamedNew = 4
};

struct RawFsEvent {
    VolumeId volume = 0;
    RawChangeKind kind = RawChangeKind::Modified;
    std::u16string relativePath;    ///< relative to volume root, native separators, no leading slash
    std::uint64_t renameCookie = 0; ///< pairs adjacent RenamedOld / RenamedNew when available
};

struct CoalescedVolumeBatch {
    VolumeId volume = 0;
    std::vector<std::u16string> changedRelPaths;
    std::vector<std::u16string> removedRelPaths;
};

/// Debounces, filters, and coalesces raw watcher events plus bounded locked-file retries (F-029).
class IChangeCoalescer {
public:
    virtual ~IChangeCoalescer() = default;

    virtual void push(std::span<const RawFsEvent> events,
                      const std::unordered_map<VolumeId, std::filesystem::path> &roots,
                      const IScopePolicy *policy) = 0;
    virtual bool hasPending() const noexcept = 0;
    virtual std::vector<CoalescedVolumeBatch> takePending() = 0;
    virtual void clearVolume(VolumeId volume) = 0;
    virtual void scheduleRetries(VolumeId volume,
                                 std::span<const std::u16string> lockedRelPaths,
                                 std::int64_t nowMs) = 0;
    virtual std::vector<CoalescedVolumeBatch> takeDueRetries(std::int64_t nowMs) = 0;
    virtual int nextRetryDelayMs(std::int64_t nowMs) const noexcept = 0;
};

/// Receives raw file system events from a background watcher thread.
/// Implementations must be thread-safe and never block the watcher thread.
class IChangeSink {
public:
    virtual ~IChangeSink() = default;

    virtual void onEvents(std::span<const RawFsEvent> events) = 0;
    virtual void onOverflow(VolumeId volume) = 0;
    virtual void onWatchError(VolumeId volume, std::uint32_t osError) = 0;
};

/// Watches a set of connected volume roots for live file system changes.
class IChangeSource {
public:
    virtual ~IChangeSource() = default;

    /// Replaces the set of watched (volumeId, rootPath) pairs.
    /// Non-blocking for event delivery; events are delivered via IChangeSink on a watcher thread.
    virtual void setWatchedVolumes(std::span<const std::pair<VolumeId, std::filesystem::path>> roots) = 0;

    /// Stops all watches and joins background watcher threads before returning.
    virtual void stop() = 0;
};

} // namespace accio::core
