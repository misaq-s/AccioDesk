#pragma once

// Debounced event coalescer and bounded locked-file retry schedule for live watching (F-029).
// Pure C++ logic with no OS or Qt dependencies.

#include "accio/core/IChangeSource.h"

namespace accio::watch {

using CoalescedVolumeBatch = core::CoalescedVolumeBatch;

class ChangeCoalescer final : public core::IChangeCoalescer
{
public:
    static constexpr int kMaxRetries = 3;
    static constexpr std::size_t kMaxRetryPaths = 256;

    /// Ingests raw events, filters skipped paths early when \p policy and \p roots are provided,
    /// and coalesces redundant transitions (Added+Removed cancel, Added+Rename collapses).
    void push(std::span<const core::RawFsEvent> events,
              const std::unordered_map<core::VolumeId, std::filesystem::path> &roots,
              const core::IScopePolicy *policy) override;

    /// True when at least one pending change is waiting to be flushed.
    bool hasPending() const noexcept override;

    /// Drains all coalesced per-volume batches.
    std::vector<CoalescedVolumeBatch> takePending() override;

    /// Drops pending events for a volume (e.g. before a full rescan of that volume).
    void clearVolume(core::VolumeId volume) override;

    /// Schedules bounded retries (500 ms, 1500 ms, 4000 ms) for locked paths on \p volume.
    void scheduleRetries(core::VolumeId volume,
                         std::span<const std::u16string> lockedRelPaths,
                         std::int64_t nowMs) override;

    /// Extracts retries whose backoff has expired at \p nowMs.
    std::vector<CoalescedVolumeBatch> takeDueRetries(std::int64_t nowMs) override;

    /// Milliseconds until the next retry is due, or -1 if no retries are queued.
    int nextRetryDelayMs(std::int64_t nowMs) const noexcept override;

    /// Normalizes a relative path (forward slashes -> backslashes, trims leading/trailing separators).
    static std::u16string normalizeRelPath(std::u16string_view rel);

private:
    enum class Op : std::uint8_t { Added, Modified, Removed };

    struct Entry {
        Op op = Op::Modified;
        std::u16string relPath;
        std::uint64_t seq = 0;
    };

    struct RetryEntry {
        core::VolumeId volume = 0;
        std::u16string relPath;
        int attempts = 0;
        std::int64_t dueMs = 0;
    };

    static std::u16string foldKey(std::u16string_view rel);
    static int backoffForAttempt(int attempt) noexcept;

    std::unordered_map<core::VolumeId, std::unordered_map<std::u16string, Entry>> m_pending;
    std::vector<RetryEntry> m_retries;
    std::uint64_t m_seq = 0;
};

} // namespace accio::watch
