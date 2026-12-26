#include "FastHash.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory>

#define XXH_INLINE_ALL
#ifdef _MSC_VER
#pragma warning(push, 0)
#endif
#include <xxhash.h>
#ifdef _MSC_VER
#pragma warning(pop)
#endif

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <QFile>
#include <QIODevice>
#include <QString>
#endif

namespace accio::cleaner {
namespace {

struct Xxh3StateDeleter {
    void operator()(XXH3_state_t *state) const noexcept
    {
        if (state != nullptr)
            XXH3_freeState(state);
    }
};

using Xxh3StatePtr = std::unique_ptr<XXH3_state_t, Xxh3StateDeleter>;

Xxh3StatePtr makeXxh3State()
{
    Xxh3StatePtr state(XXH3_createState());
    if (!state || XXH3_128bits_reset(state.get()) != XXH_OK)
        return {};
    return state;
}

Digest128 canonicalDigest(XXH128_hash_t hash) noexcept
{
    XXH128_canonical_t canonical{};
    XXH128_canonicalFromHash(&canonical, hash);
    Digest128 out{};
    std::copy_n(canonical.digest, out.size(), out.begin());
    return out;
}

std::array<std::uint8_t, 8> encodeLittleEndianU64(std::uint64_t value) noexcept
{
    std::array<std::uint8_t, 8> out{};
    for (std::size_t i = 0; i < out.size(); ++i)
        out[i] = static_cast<std::uint8_t>((value >> (i * 8u)) & 0xFFu);
    return out;
}

std::int64_t interiorSampleOffset(std::int64_t expectedSize, std::int64_t index) noexcept
{
    const auto interiorStart = static_cast<std::uint64_t>(kEdgeChunkBytes);
    const auto span = static_cast<std::uint64_t>(expectedSize - 2 * kEdgeChunkBytes);
    const auto maxDelta = span - static_cast<std::uint64_t>(kMidChunkBytes);
    const auto offset = interiorStart
        + (maxDelta * static_cast<std::uint64_t>(index + 1))
            / static_cast<std::uint64_t>(kMidChunkCount + 1);
    return static_cast<std::int64_t>(offset);
}

void ensureBufferSize(std::vector<char> &buffer, std::int64_t needed)
{
    if (needed <= 0)
        return;
    const auto size = static_cast<std::size_t>(needed);
    if (buffer.size() < size)
        buffer.resize(size);
}

bool isCancelled(const std::atomic<bool> &cancel) noexcept
{
    return cancel.load(std::memory_order_relaxed);
}

#ifdef _WIN32

struct WinHandleDeleter {
    void operator()(void *handle) const noexcept
    {
        if (handle != nullptr && handle != INVALID_HANDLE_VALUE)
            CloseHandle(static_cast<HANDLE>(handle));
    }
};

using UniqueHandle = std::unique_ptr<void, WinHandleDeleter>;

UniqueHandle openReadHandle(const std::u16string &path, DWORD flags)
{
    const HANDLE h = CreateFileW(reinterpret_cast<const wchar_t *>(path.c_str()), GENERIC_READ,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                 OPEN_EXISTING, flags, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return {};
    return UniqueHandle(h);
}

bool verifyFileSize(HANDLE handle, std::int64_t expectedSize) noexcept
{
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(handle, &size))
        return false;
    return size.QuadPart == expectedSize;
}

bool seekHandle(HANDLE handle, std::int64_t offset) noexcept
{
    LARGE_INTEGER dist{};
    dist.QuadPart = offset;
    return SetFilePointerEx(handle, dist, nullptr, FILE_BEGIN) != FALSE;
}

bool readExactHandle(HANDLE handle, char *buffer, std::int64_t count) noexcept
{
    constexpr std::int64_t kMaxSingleRead = 16 * 1024 * 1024;
    std::int64_t totalRead = 0;
    while (totalRead < count) {
        const auto toRead = static_cast<DWORD>(std::min(count - totalRead, kMaxSingleRead));
        DWORD bytesRead = 0;
        if (!ReadFile(handle, buffer + totalRead, toRead, &bytesRead, nullptr) || bytesRead == 0)
            return false;
        totalRead += static_cast<std::int64_t>(bytesRead);
    }
    return true;
}

bool hashChunkAt(HANDLE handle, std::int64_t offset, std::int64_t length, char *buffer,
                 XXH3_state_t *state) noexcept
{
    if (!seekHandle(handle, offset) || !readExactHandle(handle, buffer, length))
        return false;
    return XXH3_128bits_update(state, buffer, static_cast<std::size_t>(length)) == XXH_OK;
}

#else

bool readExactFile(QFile &file, char *buffer, std::int64_t count)
{
    std::int64_t totalRead = 0;
    while (totalRead < count) {
        const qint64 n = file.read(buffer + totalRead, static_cast<qint64>(count - totalRead));
        if (n <= 0)
            return false;
        totalRead += static_cast<std::int64_t>(n);
    }
    return true;
}

bool hashChunkAt(QFile &file, std::int64_t offset, std::int64_t length, char *buffer,
                 XXH3_state_t *state)
{
    if (!file.seek(static_cast<qint64>(offset)) || !readExactFile(file, buffer, length))
        return false;
    return XXH3_128bits_update(state, buffer, static_cast<std::size_t>(length)) == XXH_OK;
}

QString toQString(const std::u16string &text)
{
    return QString::fromUtf16(text.data(), static_cast<qsizetype>(text.size()));
}

#endif

} // namespace

std::string digestToHex(const Digest128 &digest)
{
    static constexpr char kHex[] = "0123456789abcdef";
    std::string hex;
    hex.resize(digest.size() * 2);
    for (std::size_t i = 0; i < digest.size(); ++i) {
        const std::uint8_t byte = digest[i];
        hex[i * 2] = kHex[byte >> 4u];
        hex[i * 2 + 1] = kHex[byte & 0x0Fu];
    }
    return hex;
}

std::optional<Digest128> computeFastFingerprint(const std::u16string &path,
                                                std::int64_t expectedSize,
                                                std::vector<char> &reusableBuffer)
{
    if (expectedSize < 0)
        return std::nullopt;

    Xxh3StatePtr state = makeXxh3State();
    if (!state)
        return std::nullopt;

    const bool isSmall = expectedSize <= kFastFullThreshold;

#ifdef _WIN32
    const DWORD openFlags = isSmall ? FILE_FLAG_SEQUENTIAL_SCAN : FILE_FLAG_RANDOM_ACCESS;
    UniqueHandle handle = openReadHandle(path, openFlags);
    if (!handle || !verifyFileSize(handle.get(), expectedSize))
        return std::nullopt;

    if (isSmall) {
        if (expectedSize > 0) {
            ensureBufferSize(reusableBuffer, expectedSize);
            if (!readExactHandle(handle.get(), reusableBuffer.data(), expectedSize))
                return std::nullopt;
            if (XXH3_128bits_update(state.get(), reusableBuffer.data(),
                                    static_cast<std::size_t>(expectedSize))
                != XXH_OK) {
                return std::nullopt;
            }
        }
    } else {
        // Domain-separate sampled fingerprints from raw full-file hashes using file size.
        const auto sizeLe = encodeLittleEndianU64(static_cast<std::uint64_t>(expectedSize));
        if (XXH3_128bits_update(state.get(), sizeLe.data(), sizeLe.size()) != XXH_OK)
            return std::nullopt;

        ensureBufferSize(reusableBuffer, kEdgeChunkBytes);
        if (!hashChunkAt(handle.get(), 0, kEdgeChunkBytes, reusableBuffer.data(), state.get()))
            return std::nullopt;

        for (std::int64_t i = 0; i < kMidChunkCount; ++i) {
            const std::int64_t offset = interiorSampleOffset(expectedSize, i);
            if (!hashChunkAt(handle.get(), offset, kMidChunkBytes, reusableBuffer.data(),
                             state.get())) {
                return std::nullopt;
            }
        }

        const std::int64_t tailOffset = expectedSize - kEdgeChunkBytes;
        if (!hashChunkAt(handle.get(), tailOffset, kEdgeChunkBytes, reusableBuffer.data(),
                         state.get())) {
            return std::nullopt;
        }
    }

    if (!verifyFileSize(handle.get(), expectedSize))
        return std::nullopt;
#else
    QFile file(toQString(path));
    if (!file.open(QIODevice::ReadOnly) || file.size() != expectedSize)
        return std::nullopt;

    if (isSmall) {
        if (expectedSize > 0) {
            ensureBufferSize(reusableBuffer, expectedSize);
            if (!readExactFile(file, reusableBuffer.data(), expectedSize))
                return std::nullopt;
            if (XXH3_128bits_update(state.get(), reusableBuffer.data(),
                                    static_cast<std::size_t>(expectedSize))
                != XXH_OK) {
                return std::nullopt;
            }
        }
    } else {
        // Domain-separate sampled fingerprints from raw full-file hashes using file size.
        const auto sizeLe = encodeLittleEndianU64(static_cast<std::uint64_t>(expectedSize));
        if (XXH3_128bits_update(state.get(), sizeLe.data(), sizeLe.size()) != XXH_OK)
            return std::nullopt;

        ensureBufferSize(reusableBuffer, kEdgeChunkBytes);
        if (!hashChunkAt(file, 0, kEdgeChunkBytes, reusableBuffer.data(), state.get()))
            return std::nullopt;

        for (std::int64_t i = 0; i < kMidChunkCount; ++i) {
            const std::int64_t offset = interiorSampleOffset(expectedSize, i);
            if (!hashChunkAt(file, offset, kMidChunkBytes, reusableBuffer.data(), state.get()))
                return std::nullopt;
        }

        const std::int64_t tailOffset = expectedSize - kEdgeChunkBytes;
        if (!hashChunkAt(file, tailOffset, kEdgeChunkBytes, reusableBuffer.data(), state.get()))
            return std::nullopt;
    }

    if (file.size() != expectedSize)
        return std::nullopt;
#endif

    return canonicalDigest(XXH3_128bits_digest(state.get()));
}

std::optional<Digest128> computeFullHash(const std::u16string &path, std::int64_t expectedSize,
                                         const std::atomic<bool> &cancel, bool &wasCancelled,
                                         std::vector<char> &reusableBuffer,
                                         const std::function<void(std::int64_t)> &onBytesRead)
{
    wasCancelled = false;
    if (expectedSize < 0)
        return std::nullopt;

    Xxh3StatePtr state = makeXxh3State();
    if (!state)
        return std::nullopt;

    const std::int64_t chunkCap = std::min(expectedSize, kFullReadBufferBytes);
    ensureBufferSize(reusableBuffer, chunkCap);

#ifdef _WIN32
    UniqueHandle handle = openReadHandle(path, FILE_FLAG_SEQUENTIAL_SCAN);
    if (!handle || !verifyFileSize(handle.get(), expectedSize))
        return std::nullopt;

    std::int64_t remaining = expectedSize;
    std::int64_t sinceReport = 0;
    while (remaining > 0) {
        if (isCancelled(cancel)) {
            wasCancelled = true;
            return std::nullopt;
        }
        const auto toRead = static_cast<DWORD>(std::min(remaining, chunkCap));
        DWORD bytesRead = 0;
        if (!ReadFile(handle.get(), reusableBuffer.data(), toRead, &bytesRead, nullptr)
            || bytesRead == 0) {
            return std::nullopt;
        }
        if (XXH3_128bits_update(state.get(), reusableBuffer.data(),
                                static_cast<std::size_t>(bytesRead))
            != XXH_OK) {
            return std::nullopt;
        }
        remaining -= static_cast<std::int64_t>(bytesRead);
        if (onBytesRead) {
            sinceReport += static_cast<std::int64_t>(bytesRead);
            if (sinceReport >= kProgressReportIntervalBytes) {
                onBytesRead(sinceReport);
                sinceReport = 0;
            }
        }
    }

    if (onBytesRead && sinceReport > 0)
        onBytesRead(sinceReport);

    if (!verifyFileSize(handle.get(), expectedSize))
        return std::nullopt;
#else
    QFile file(toQString(path));
    if (!file.open(QIODevice::ReadOnly) || file.size() != expectedSize)
        return std::nullopt;

    std::int64_t remaining = expectedSize;
    std::int64_t sinceReport = 0;
    while (remaining > 0) {
        if (isCancelled(cancel)) {
            wasCancelled = true;
            return std::nullopt;
        }
        const auto toRead = static_cast<qint64>(std::min(remaining, chunkCap));
        const qint64 bytesRead = file.read(reusableBuffer.data(), toRead);
        if (bytesRead <= 0)
            return std::nullopt;
        if (XXH3_128bits_update(state.get(), reusableBuffer.data(),
                                static_cast<std::size_t>(bytesRead))
            != XXH_OK) {
            return std::nullopt;
        }
        remaining -= static_cast<std::int64_t>(bytesRead);
        if (onBytesRead) {
            sinceReport += static_cast<std::int64_t>(bytesRead);
            if (sinceReport >= kProgressReportIntervalBytes) {
                onBytesRead(sinceReport);
                sinceReport = 0;
            }
        }
    }

    if (onBytesRead && sinceReport > 0)
        onBytesRead(sinceReport);

    if (file.size() != expectedSize)
        return std::nullopt;
#endif

    return canonicalDigest(XXH3_128bits_digest(state.get()));
}

bool isCloudPlaceholderOnDisk(const std::u16string &path)
{
#ifdef _WIN32
    constexpr DWORD kCloudFlags =
        FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_OPEN | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS;
    const DWORD attrs = GetFileAttributesW(reinterpret_cast<const wchar_t *>(path.c_str()));
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & kCloudFlags) != 0)
        return true;
#else
    (void)path;
#endif
    return false;
}

} // namespace accio::cleaner
