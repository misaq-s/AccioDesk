#pragma once

// Contract for offline journal catch-up and live change resolution (F-029, F-030; D41).
// Header-only, std only (no Qt or OS headers).

#include "accio/core/IScopePolicy.h"
#include "accio/core/LibraryTypes.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace accio::core {

/// Direct-children snapshot for a directory whose mtime changed during non-journal catch-up.
/// Any indexed child under \p folderFid whose FileId is not in \p currentDirectFids is removed.
struct FolderRefresh {
    FileId folderFid;
    std::vector<FileId> currentDirectFids;
};

/// Normalized index mutations applied atomically to one volume.
struct IndexDelta {
    VolumeId volume = 0;
    /// Files or folders to insert or update (matched by (vol, fid)).
    /// Newly added parent folders must appear before their children.
    std::vector<ScanRecord> upserts;
    /// Exact FileIds of files to remove from the volume.
    std::vector<FileId> removeFiles;
    /// Folder FileIds whose entire subtree (folder + all descendants) must be removed.
    std::vector<FileId> removeSubtrees;
    /// Folders whose direct children were re-enumerated (for non-journal catch-up deletes).
    std::vector<FolderRefresh> refreshedFolders;
    /// Optional updated journal anchor to persist in the same SQLite transaction.
    std::optional<VolumeJournalAnchor> newAnchor;
};

/// Lightweight folder timestamp snapshot used for exFAT / non-journal catch-up.
struct FolderStamp {
    FileId fid;
    std::int64_t mtimeMs = 0;
    std::u16string relativePath; ///< empty for the volume Root record
};

enum class CatchUpStatus : std::uint8_t {
    UpToDate = 0,          ///< no changes since saved anchor
    AppliedDelta = 1,      ///< delta populated; apply via ILibraryWriter::applyDelta()
    NeedsFullRescan = 2,   ///< journal invalid/wrapped, burst above cutoff, or unsupported FS
    VolumeUnavailable = 3, ///< root cannot be opened
    Cancelled = 4
};

struct CatchUpResult {
    CatchUpStatus status = CatchUpStatus::NeedsFullRescan;
    IndexDelta delta;
};

/// Resolves offline change journals, folder mtime diffs, and live watched paths into IndexDeltas.
/// All operations are strictly read-only and must never hydrate cloud placeholders.
class IJournalSync {
public:
    virtual ~IJournalSync() = default;

    /// Queries the current journal anchor BEFORE a scan begins (D41).
    /// Returns nullopt if the volume has no change journal (e.g. exFAT) or cannot be opened.
    virtual std::optional<VolumeJournalAnchor> queryAnchor(const std::filesystem::path &root) = 0;

    /// Reads offline journal changes since \p savedAnchor and builds an IndexDelta.
    /// Checks \p cancel periodically.
    virtual CatchUpResult computeCatchUp(VolumeId volume,
                                         const std::filesystem::path &root,
                                         const VolumeJournalAnchor &savedAnchor,
                                         const IScopePolicy &policy,
                                         const std::atomic<bool> &cancel) = 0;

    /// Lightweight offline catch-up for volumes without a change journal (e.g. exFAT):
    /// compares disk folder mtime against \p knownFolders and re-lists modified folders.
    virtual CatchUpResult computeFolderMtimeCatchUp(VolumeId volume,
                                                    const std::filesystem::path &root,
                                                    std::span<const FolderStamp> knownFolders,
                                                    const IScopePolicy &policy,
                                                    const std::atomic<bool> &cancel) = 0;

    /// Resolves a batch of coalesced live relative paths into an IndexDelta.
    /// \p lookupFid resolves an indexed relative path (split into segments) to its stored FileId
    /// when a deleted item can no longer be opened on disk.
    /// Locked files (sharing violation) are appended to \p lockedRetryPaths for bounded retry.
    virtual IndexDelta resolvePaths(
        VolumeId volume,
        const std::filesystem::path &root,
        std::span<const std::u16string> changedRelPaths,
        std::span<const std::u16string> removedRelPaths,
        const IScopePolicy &policy,
        const std::function<std::optional<FileId>(std::span<const std::u16string>)> &lookupFid,
        std::vector<std::u16string> &lockedRetryPaths,
        const std::atomic<bool> &cancel) = 0;
};

} // namespace accio::core
