#pragma once

// Single-thread-owned SQLite WAL cache for XXH3-128 fast fingerprints and full hashes.

#include "FastHash.h"

#include "accio/core/LibraryTypes.h"

#include <QSqlDatabase>
#include <QSqlQuery>
#include <QString>

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>

namespace accio::cleaner {

struct CachedHashes {
    std::optional<Digest128> fastHash;
    std::optional<Digest128> fullHash;
};

struct CacheWriteEntry {
    core::VolumeId vol = 0;
    core::FileId fid{};
    std::int64_t size = 0;
    std::int64_t mtimeMs = 0;
    std::optional<Digest128> fastHash;
    std::optional<Digest128> fullHash;
};

/// Persistent cache keyed by (VolumeId, FileId) and validated against (size, mtimeMs).
/// Must be used from the single coordinator thread that opens it.
class HashCache {
public:
    HashCache() = default;
    ~HashCache();

    HashCache(const HashCache &) = delete;
    HashCache &operator=(const HashCache &) = delete;

    /// Opens or creates the cache DB at @p path. Corrupt or incompatible DBs are recreated once.
    /// Returns false and leaves the cache disabled if the path cannot be opened.
    bool open(const std::u16string &path);
    void close();
    bool isOpen() const noexcept { return m_open; }

    /// Looks up cached hashes matching exact (vol, fid, size, mtimeMs).
    /// Returns true only if at least one valid 16-byte digest is present.
    bool lookup(core::VolumeId vol, const core::FileId &fid, std::int64_t size,
                std::int64_t mtimeMs, CachedHashes &out);

    /// Writes a batch of computed hashes in one transaction and prunes oldest rows above limit.
    void upsertBatch(std::span<const CacheWriteEntry> entries);

private:
    bool tryOpenInternal(const QString &qpath, bool &needsReset);
    bool initFreshSchema();
    bool validateExistingSchema();
    bool prepareLookupQuery();

    QSqlDatabase m_db;
    QString m_connectionName;
    std::unique_ptr<QSqlQuery> m_lookupQuery;
    bool m_open = false;
};

} // namespace accio::cleaner
