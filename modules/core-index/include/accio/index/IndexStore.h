#pragma once

// The SQLite library index (F-002, F-010).

#include "accio/core/ILibraryStore.h"

#include <QString>

#include <memory>

namespace accio::index {

/// Version of the database schema. A database with another version is deleted and created again.
inline constexpr int kSchemaVersion = 3;

/// What open() found.
enum class OpenStatus {
    Opened,         ///< an existing, valid database
    Created,        ///< there was no database file
    RebuiltCorrupt, ///< the file was not a usable database; it was replaced by an empty one
    RebuiltVersion, ///< schema or sort-key version differed; replaced by an empty one
    Failed          ///< the database could not be opened or created
};

/// The writer of the index. Create it once per process, on the thread that writes.
class IndexStore final : public core::ILibraryWriter {
public:
    /// Opens or creates the database file. Returns nullptr only for OpenStatus::Failed.
    /// \p status may be nullptr. Never throws.
    static std::unique_ptr<IndexStore> open(const QString &databaseFile, OpenStatus *status = nullptr);

    /// A reader with its own connection, for the calling thread. The database file must have
    /// been created by IndexStore::open() before. Returns nullptr on failure.
    static std::unique_ptr<core::ILibraryReader> openReader(const QString &databaseFile);

    ~IndexStore() override;
    IndexStore(const IndexStore &) = delete;
    IndexStore &operator=(const IndexStore &) = delete;

    core::VolumeId beginVolume(const core::VolumeInfo &info) override;
    bool appendBatch(core::VolumeId volume, std::span<const core::ScanRecord> batch) override;
    bool finishVolume(core::VolumeId volume) override;
    void beginScan() override;
    bool endScan() override;
    bool removeVolume(core::VolumeId volume) override;
    bool removeEntry(core::EntryId id) override;
    bool setVolumeJournal(core::VolumeId volume, const core::VolumeJournalAnchor &anchor) override;
    core::DeltaApplyResult applyDelta(const core::IndexDelta &delta) override;
    std::optional<core::FileId> findFileIdByPath(core::VolumeId volume,
                                                   std::span<const std::u16string> segments) override;

private:
    struct Impl;
    explicit IndexStore(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> d;
};

} // namespace accio::index
