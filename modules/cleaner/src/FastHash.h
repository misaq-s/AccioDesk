#pragma once

// Fast XXH3-128 fingerprinting, full streaming hashing, and cloud-placeholder detection.

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace accio::cleaner {

using Digest128 = std::array<std::uint8_t, 16>;

inline constexpr std::int64_t kFastFullThreshold = 512 * 1024;
inline constexpr std::int64_t kEdgeChunkBytes = 64 * 1024;
inline constexpr std::int64_t kMidChunkBytes = 32 * 1024;
inline constexpr std::int64_t kMidChunkCount = 8;
inline constexpr std::int64_t kFullReadBufferBytes = 2 * 1024 * 1024;
inline constexpr std::int64_t kProgressReportIntervalBytes = 4 * 1024 * 1024;

/// Formats a canonical 128-bit digest as 32 lowercase hexadecimal characters.
std::string digestToHex(const Digest128 &digest);

/// Computes the Stage 2 XXH3-128 fingerprint for @p path assuming @p expectedSize bytes.
/// Files <= kFastFullThreshold are hashed over their full raw bytes (no size prefix), matching
/// computeFullHash(). Larger files feed little-endian expectedSize followed by head 64 KiB,
/// 8 evenly spaced interior 32 KiB windows, and tail 64 KiB.
std::optional<Digest128> computeFastFingerprint(const std::u16string &path,
                                                std::int64_t expectedSize,
                                                std::vector<char> &reusableBuffer);

/// Streams a full raw XXH3-128 digest over @p expectedSize bytes, checking @p cancel per chunk.
std::optional<Digest128> computeFullHash(const std::u16string &path, std::int64_t expectedSize,
                                         const std::atomic<bool> &cancel, bool &wasCancelled,
                                         std::vector<char> &reusableBuffer,
                                         const std::function<void(std::int64_t)> &onBytesRead = {});

/// Returns true if on-disk attributes mark @p path as an offline/cloud placeholder.
bool isCloudPlaceholderOnDisk(const std::u16string &path);

} // namespace accio::cleaner
