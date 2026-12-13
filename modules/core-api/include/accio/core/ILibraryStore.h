#pragma once

// Read and write contracts of the library index (F-002, F-010; D43, D45).

#include "accio/core/IJournalSync.h"
#include "accio/core/LibraryTypes.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace accio::core {

/// Kept totals of the library (D45): reading them never scans the entries table.
struct LibraryCounts {
    /// Number of entries per category; the index is the numeric Category value.
    std::array<std::int64_t, kCategoryCount> entries{};
    /// Sum of sizes in bytes per category.
    std::array<std::int64_t, kCategoryCount> bytes{};

    std::int64_t count(Category c) const noexcept { return entries[static_cast<std::size_t>(c)]; }

    /// All files of the library: every category except Folder (the "All files" tile, D65).
    std::int64_t totalFiles() const noexcept
    {
        std::int64_t sum = 0;
        for (std::size_t i = 1; i < entries.size(); ++i)
            sum += entries[i];
        return sum;
    }
    bool operator==(const LibraryCounts &) const = default;
};

/// Sort order of a view (F-019). Ties are always broken by the entry id, in the same direction.
/// The values are saved in settings: never renumber.
enum class SortOrder : std::uint8_t {
    NameAscending = 0,
    NameDescending = 1,
    NewestFirst = 2,  ///< by last write time
    OldestFirst = 3,
    LargestFirst = 4, ///< by size
    SmallestFirst = 5
};

/// Which entries a view shows.
struct ViewSpec {
    /// One category, or nullopt for "All files" (every category except Folder).
    std::optional<Category> category;
    SortOrder order = SortOrder::NameAscending;
    /// When above 0: only entries whose last write time is at or after this instant
    /// (milliseconds since 1970-01-01 UTC). Used by the Recent view (F-027).
    std::int64_t modifiedSinceMs = 0;
};

/// A file or folder name search (F-025).
struct SearchSpec {
    /// What the user typed. Words are separated by spaces; an entry matches when every word is
    /// part of its name (compared through the match key of the name text engine).
    std::u16string text;
    /// One category, or nullopt for every allowed category.
    std::optional<Category> category;
    /// Bit mask of the categories to return: bit (1 << numeric Category value). 0: use `category` (one category or all).
    std::uint32_t categoryMask = 0;
    /// When true, non-root folders (Category::Folder without EntryFlags::Root) are counted in
    /// matches[0] and returned when permitted by category / categoryMask. Scan roots are never returned.
    bool includeFolders = false;
    /// Largest number of rows to return (1 to 10,000).
    int limit = 2000;
};

struct SearchResult {
    std::vector<EntryRow> rows; ///< in name order (sort key, then id)
    /// Number of matching entries per category (index = numeric Category value), counted over all
    /// matches of the text in every allowed category, also beyond the limit.
    /// Folder (index 0) stays 0 unless SearchSpec::includeFolders is true.
    std::array<std::int64_t, kCategoryCount> matches{};
    bool truncated = false; ///< more rows matched than the limit
    bool cancelled = false; ///< the cancel flag stopped the search; rows and matches are not complete
};

/// One scanned volume with its kept totals (F-032, F-035).
struct VolumeSummary {
    VolumeId id = 0;
    VolumeInfo info;
    bool scanComplete = false;
    LibraryCounts counts;
    VolumeJournalAnchor journal;
};

/// Bit mask of categories affected by a delta (bit 1 << numeric Category value).
using CategoryMask = std::uint32_t;

/// Summary of applying an IndexDelta to the store.
struct DeltaApplyResult {
    bool ok = false;
    CategoryMask touchedCategories = 0;
    std::int64_t upserted = 0;
    std::int64_t removed = 0;
};

/// A windowed, ordered view over the entries of one ViewSpec (key-set paging, D43).
/// A view is a snapshot of positions: rowCount() and the row order change only in refresh().
/// Use a view only on the thread that created it.
class IEntryView {
public:
    virtual ~IEntryView() = default;

    /// Number of rows as of the last refresh() (or of creation). Known at once, also while
    /// ready() is false.
    virtual std::int64_t rowCount() const = 0;

    /// Rows [first, first + count) in view order. Returns fewer rows (or none) when the range
    /// passes the end or a row was removed since the last refresh(). Never throws.
    virtual std::vector<EntryRow> rows(std::int64_t first, int count) = 0;

    /// Reads the current state of the index again (new row count, new check-points).
    virtual void refresh() = 0;

    /// False while the view is still preparing positions in the background: rows() may then return fewer rows (or none) for positions it cannot reach yet. Ask again later. Views that prepare nothing return true.
    virtual bool ready() const { return true; }
};

/// Read side of the index. One reader object per thread.
class ILibraryReader {
public:
    virtual ~ILibraryReader() = default;

    /// Kept counts over all volumes. Cost does not depend on the number of entries.
    virtual LibraryCounts counts() = 0;

    virtual std::unique_ptr<IEntryView> openView(const ViewSpec &spec) = 0;

    /// Absolute path of an entry, built from its parents ("D:\Photos\a.jpg").
    /// Empty when the entry or one of its parents is unknown.
    virtual std::u16string fullPath(EntryId id) = 0;

    /// Runs a search on the calling thread. Checks \p cancel often and returns early when it is
    /// set. An empty text (or only spaces) gives an empty result. Never throws.
    virtual SearchResult search(const SearchSpec &spec, const std::atomic<bool> &cancel)
    {
        (void)spec;
        (void)cancel;
        return {};
    }

    /// Every volume of the index, ordered by root path. Cost does not depend on the number of entries.
    virtual std::vector<VolumeSummary> volumes() { return {}; }

    /// Stored folder timestamps for a volume, used for non-journal (e.g. exFAT) catch-up (F-030).
    virtual std::vector<FolderStamp> folderStamps(VolumeId volume)
    {
        (void)volume;
        return {};
    }

    /// Returns the FileId of an indexed entry, or nullopt if unknown.
    virtual std::optional<FileId> entryFileId(EntryId id)
    {
        (void)id;
        return std::nullopt;
    }
};

/// Write side of the index. One writer for the whole process, used from one thread at a time.
class ILibraryWriter {
public:
    virtual ~ILibraryWriter() = default;

    /// Starts a full scan of a volume: registers it (or finds it again) and removes every entry
    /// the index had for it, with its counts. Returns 0 on failure.
    virtual VolumeId beginVolume(const VolumeInfo &info) = 0;

    /// Stores one batch in one transaction and updates the kept counts in the same transaction.
    /// Either the whole batch is stored or nothing. Returns false on failure.
    virtual bool appendBatch(VolumeId volume, std::span<const ScanRecord> batch) = 0;

    /// Marks the scan of the volume as complete. Returns false on failure.
    virtual bool finishVolume(VolumeId volume) = 0;

    /// Tells the writer that several volumes are scanned in one go. Between beginScan() and
    /// endScan() the writer may leave lists and search unusable (it builds its list indexes once,
    /// in endScan(), instead of after every volume). Optional: without it every finishVolume()
    /// leaves the index complete.
    virtual void beginScan() {}

    /// Ends what beginScan() started: lists and search are complete again. Call it once after the
    /// last volume, also when the scan was cancelled. Returns false on failure.
    virtual bool endScan() { return true; }

    /// Removes a volume with all its entries and counts (F-032). False for an unknown id or on failure.
    virtual bool removeVolume(VolumeId volume)
    {
        (void)volume;
        return false;
    }

    /// Removes one entry that no longer exists on disk and updates the counts (F-020).
    /// False for an unknown id or on failure. Folders cannot be removed this way.
    virtual bool removeEntry(EntryId id)
    {
        (void)id;
        return false;
    }

    /// Persists the change-journal anchor recorded before scanning \p volume (F-030, D41).
    virtual bool setVolumeJournal(VolumeId volume, const VolumeJournalAnchor &anchor)
    {
        (void)volume;
        (void)anchor;
        return false;
    }

    /// Atomically applies incremental upserts, file removals, recursive subtree removals,
    /// FTS5 sync, kept counts updates, and an optional new journal anchor (F-029, F-030).
    virtual DeltaApplyResult applyDelta(const IndexDelta &delta)
    {
        (void)delta;
        return {};
    }

    /// Resolves a relative path (split into individual segments) inside \p volume to its stored
    /// FileId, or nullopt if any segment is not in the index.
    virtual std::optional<FileId> findFileIdByPath(VolumeId volume,
                                                   std::span<const std::u16string> segments)
    {
        (void)volume;
        (void)segments;
        return std::nullopt;
    }
};

} // namespace accio::core
