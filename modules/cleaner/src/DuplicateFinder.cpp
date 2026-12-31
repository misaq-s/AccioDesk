#include "accio/cleaner/DuplicateFinder.h"

#include "FastHash.h"
#include "HashCache.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace accio::cleaner {
namespace {

constexpr int kViewChunkSize = 2048;
constexpr std::size_t kStage3FlushFileThreshold = 16;
constexpr std::int64_t kStage3FlushByteThreshold = 256 * 1024 * 1024;

struct CandidateFile {
    core::EntryRow row;
    std::u16string path;
    std::optional<core::FileId> fid;
    std::optional<Digest128> fastHash;
    std::optional<Digest128> fullHash;
};

struct Stage2WorkItem {
    std::size_t groupIdx = 0;
    std::size_t fileIdx = 0;
    bool attempted = false;
};

struct Stage3Candidate {
    std::int64_t fileSize = 0;
    std::vector<CandidateFile> files;
};

struct Stage3WorkItem {
    std::size_t candidateIdx = 0;
    std::size_t fileIdx = 0;
};

struct Stage3Completion {
    std::size_t candidateIdx = 0;
    std::size_t fileIdx = 0;
    std::optional<Digest128> digest;
    std::int64_t fileSize = 0;
    bool wasCancelled = false;
};

bool isCancelled(const std::atomic<bool> &cancel) noexcept
{
    return cancel.load(std::memory_order_relaxed);
}

void reportProgress(const ProgressCallback &progress, int stage, std::int64_t processed,
                    std::int64_t total, std::int64_t bytesProcessed = 0,
                    std::int64_t bytesTotal = 0)
{
    if (progress)
        progress({stage, processed, total, bytesProcessed, bytesTotal});
}

void finalizeAndEmitGroup(std::vector<DuplicateGroup> &finalGroups, DuplicateGroup dg,
                          const GroupCallback &onGroupFound)
{
    std::sort(dg.files.begin(), dg.files.end(),
              [](const core::EntryRow &a, const core::EntryRow &b) { return a.id < b.id; });
    if (onGroupFound)
        onGroupFound(dg);
    finalGroups.push_back(std::move(dg));
}

void emitFullHashGroups(const Stage3Candidate &candidate, std::vector<DuplicateGroup> &finalGroups,
                        const GroupCallback &onGroupFound)
{
    std::map<Digest128, std::vector<core::EntryRow>> byFullHash;
    for (const CandidateFile &file : candidate.files) {
        if (!file.fullHash)
            continue;
        byFullHash[*file.fullHash].push_back(file.row);
    }

    for (auto &[digest, entries] : byFullHash) {
        if (entries.size() < 2)
            continue;
        DuplicateGroup dg;
        dg.fileSize = candidate.fileSize;
        dg.contentHashHex = digestToHex(digest);
        dg.files = std::move(entries);
        dg.exactVerified = true;
        finalizeAndEmitGroup(finalGroups, std::move(dg), onGroupFound);
    }
}

void flushStage3Writes(HashCache &cache, std::vector<CacheWriteEntry> &pendingWrites,
                       std::int64_t &pendingBytes)
{
    if (pendingWrites.empty())
        return;
    cache.upsertBatch(pendingWrites);
    pendingWrites.clear();
    pendingBytes = 0;
}

} // namespace

DuplicateScanResult findDuplicates(core::ILibraryReader &reader,
                                   const DuplicateScanOptions &options,
                                   const std::atomic<bool> &cancel,
                                   const ProgressCallback &progress,
                                   const GroupCallback &onGroupFound)
{
    DuplicateScanResult result;

    if (options.category && *options.category == core::Category::Folder)
        return result;

    if (isCancelled(cancel)) {
        result.cancelled = true;
        return result;
    }

    // Stage 1: exact size grouping via LargestFirst streaming view.
    core::ViewSpec spec;
    spec.category = options.category;
    spec.order = core::SortOrder::LargestFirst;
    spec.modifiedSinceMs = 0;

    std::unique_ptr<core::IEntryView> view = reader.openView(spec);
    if (!view)
        return result;

    const std::int64_t totalRows = view->rowCount();
    const std::int64_t minSize = std::max<std::int64_t>(1, options.minSizeBytes);
    std::int64_t offset = 0;

    std::vector<std::vector<core::EntryRow>> rawSizeGroups;
    std::vector<core::EntryRow> currentGroup;
    std::int64_t currentSize = -1;

    while (offset < totalRows) {
        if (isCancelled(cancel)) {
            result.cancelled = true;
            return result;
        }

        std::vector<core::EntryRow> chunk = view->rows(offset, kViewChunkSize);
        if (chunk.empty()) {
            if (!view->ready()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                continue;
            }
            break;
        }

        bool hitBelowMin = false;
        for (core::EntryRow &row : chunk) {
            if (row.category == core::Category::Folder)
                continue;
            if (row.size < minSize) {
                hitBelowMin = true;
                break;
            }
            if (options.skipOnlineOnly && (row.flags & core::EntryFlags::OnlineOnly) != 0)
                continue;
            if (!options.connectedVolumes.empty()
                && !options.connectedVolumes.contains(row.volume)) {
                continue;
            }

            if (row.size == currentSize) {
                currentGroup.push_back(std::move(row));
            } else {
                if (currentGroup.size() >= 2)
                    rawSizeGroups.push_back(std::move(currentGroup));
                currentGroup.clear();
                currentSize = row.size;
                currentGroup.push_back(std::move(row));
            }
        }

        offset += static_cast<std::int64_t>(chunk.size());
        reportProgress(progress, 1, offset, totalRows);

        if (hitBelowMin)
            break;
    }

    if (currentGroup.size() >= 2)
        rawSizeGroups.push_back(std::move(currentGroup));

    if (rawSizeGroups.empty())
        return result;

    // Resolve paths and FileIds once per candidate and collapse hardlinks within each size group.
    std::vector<std::vector<CandidateFile>> sizeGroups;
    sizeGroups.reserve(rawSizeGroups.size());

    for (auto &rawGroup : rawSizeGroups) {
        std::sort(rawGroup.begin(), rawGroup.end(),
                  [](const core::EntryRow &a, const core::EntryRow &b) { return a.id < b.id; });
        std::vector<CandidateFile> candidates;
        candidates.reserve(rawGroup.size());
        std::set<std::pair<core::VolumeId, core::FileId>> seenHardlinks;

        for (core::EntryRow &row : rawGroup) {
            if (isCancelled(cancel)) {
                result.cancelled = true;
                return result;
            }

            std::u16string path = reader.fullPath(row.id);
            if (path.empty() || (options.skipOnlineOnly && isCloudPlaceholderOnDisk(path))) {
                ++result.skippedUnreadable;
                continue;
            }

            std::optional<core::FileId> fid = reader.entryFileId(row.id);
            if (fid && !fid->isNull()) {
                if (!seenHardlinks.emplace(row.volume, *fid).second)
                    continue;
            }

            candidates.push_back(
                CandidateFile{std::move(row), std::move(path), fid, std::nullopt, std::nullopt});
        }

        if (candidates.size() >= 2)
            sizeGroups.push_back(std::move(candidates));
    }

    if (sizeGroups.empty())
        return result;

    // Stage 2: cache lookup followed by per-volume parallel XXH3-128 fast fingerprinting.
    HashCache cache;
    if (!options.hashCachePath.empty())
        cache.open(options.hashCachePath);

    std::int64_t stage2Total = 0;
    for (const auto &group : sizeGroups)
        stage2Total += static_cast<std::int64_t>(group.size());

    std::atomic<std::int64_t> stage2Processed{0};
    reportProgress(progress, 2, 0, stage2Total);

    std::unordered_map<core::VolumeId, std::vector<Stage2WorkItem>> volumeQueues;
    std::mutex progressMutex;

    for (std::size_t groupIdx = 0; groupIdx < sizeGroups.size(); ++groupIdx) {
        auto &group = sizeGroups[groupIdx];
        for (std::size_t fileIdx = 0; fileIdx < group.size(); ++fileIdx) {
            if (isCancelled(cancel)) {
                result.cancelled = true;
                return result;
            }

            CandidateFile &file = group[fileIdx];
            if (cache.isOpen() && file.fid && !file.fid->isNull()) {
                CachedHashes cached;
                if (cache.lookup(file.row.volume, *file.fid, file.row.size, file.row.mtimeMs,
                                 cached)
                    && cached.fastHash) {
                    file.fastHash = cached.fastHash;
                    file.fullHash = cached.fullHash;
                    if (file.row.size <= kFastFullThreshold && !file.fullHash)
                        file.fullHash = file.fastHash;
                    ++result.cacheHits;
                    const std::int64_t done =
                        stage2Processed.fetch_add(1, std::memory_order_relaxed) + 1;
                    reportProgress(progress, 2, done, stage2Total);
                    continue;
                }
            }

            volumeQueues[file.row.volume].push_back(Stage2WorkItem{groupIdx, fileIdx, false});
        }
    }

    std::vector<std::vector<Stage2WorkItem> *> stage2Queues;
    stage2Queues.reserve(volumeQueues.size());
    for (auto &[volume, queue] : volumeQueues) {
        (void)volume;
        std::sort(queue.begin(), queue.end(), [&](const Stage2WorkItem &a, const Stage2WorkItem &b) {
            return sizeGroups[a.groupIdx][a.fileIdx].path < sizeGroups[b.groupIdx][b.fileIdx].path;
        });
        stage2Queues.push_back(&queue);
    }

    if (!stage2Queues.empty()) {
        std::atomic<std::size_t> nextQueueIdx{0};

        auto runStage2Worker = [&]() {
            try {
                std::vector<char> buffer;
                for (;;) {
                    const std::size_t qIdx = nextQueueIdx.fetch_add(1, std::memory_order_relaxed);
                    if (qIdx >= stage2Queues.size())
                        break;

                    // Each thread exclusively owns a whole volume queue to avoid concurrent seeks.
                    for (Stage2WorkItem &item : *stage2Queues[qIdx]) {
                        if (isCancelled(cancel))
                            return;
                        item.attempted = true;
                        CandidateFile &file = sizeGroups[item.groupIdx][item.fileIdx];
                        file.fastHash = computeFastFingerprint(file.path, file.row.size, buffer);
                        const std::int64_t done =
                            stage2Processed.fetch_add(1, std::memory_order_relaxed) + 1;
                        if (progress) {
                            std::lock_guard<std::mutex> lock(progressMutex);
                            progress({2, done, stage2Total, 0, 0});
                        }
                    }
                }
            } catch (...) {
            }
        };

        const std::size_t hwThreads =
            static_cast<std::size_t>(std::max(1u, std::thread::hardware_concurrency()));
        const std::size_t workerCount = std::min(stage2Queues.size(), hwThreads);

        if (workerCount <= 1) {
            runStage2Worker();
        } else {
            std::vector<std::thread> workers;
            workers.reserve(workerCount);
            for (std::size_t i = 0; i < workerCount; ++i)
                workers.emplace_back(runStage2Worker);
            for (std::thread &worker : workers)
                worker.join();
        }
    }

    // Flush newly computed Stage 2 digests even if cancelled so partial progress is retained.
    std::vector<CacheWriteEntry> stage2Writes;
    for (const auto *queue : stage2Queues) {
        for (const Stage2WorkItem &item : *queue) {
            if (!item.attempted)
                continue;
            CandidateFile &file = sizeGroups[item.groupIdx][item.fileIdx];
            if (!file.fastHash) {
                ++result.skippedUnreadable;
                continue;
            }
            if (file.row.size <= kFastFullThreshold)
                file.fullHash = file.fastHash;
            if (cache.isOpen() && file.fid && !file.fid->isNull()) {
                stage2Writes.push_back(CacheWriteEntry{file.row.volume, *file.fid, file.row.size,
                                                       file.row.mtimeMs, file.fastHash,
                                                       file.fullHash});
            }
        }
    }
    cache.upsertBatch(stage2Writes);

    if (isCancelled(cancel)) {
        result.cancelled = true;
        return result;
    }

    // Partition Stage 2 buckets into finished groups or Stage 3 full-verification candidates.
    std::vector<DuplicateGroup> finalGroups;
    std::vector<Stage3Candidate> stage3Candidates;

    for (auto &group : sizeGroups) {
        const std::int64_t groupSize = group.front().row.size;
        const bool isSmall = groupSize <= kFastFullThreshold;
        std::map<Digest128, std::vector<CandidateFile>> byFastHash;

        for (CandidateFile &file : group) {
            if (!file.fastHash)
                continue;
            byFastHash[*file.fastHash].push_back(std::move(file));
        }

        for (auto &[fastDigest, entries] : byFastHash) {
            if (entries.size() < 2)
                continue;

            if (options.mode == DuplicateScanMode::Fast || isSmall) {
                DuplicateGroup dg;
                dg.fileSize = groupSize;
                dg.contentHashHex = digestToHex(fastDigest);
                dg.exactVerified = isSmall;
                dg.files.reserve(entries.size());
                for (CandidateFile &file : entries)
                    dg.files.push_back(std::move(file.row));
                finalizeAndEmitGroup(finalGroups, std::move(dg), onGroupFound);
            } else {
                const bool allFullCached = std::all_of(
                    entries.begin(), entries.end(),
                    [](const CandidateFile &file) { return file.fullHash.has_value(); });
                if (allFullCached) {
                    Stage3Candidate resolved{groupSize, std::move(entries)};
                    emitFullHashGroups(resolved, finalGroups, onGroupFound);
                } else {
                    stage3Candidates.push_back(Stage3Candidate{groupSize, std::move(entries)});
                }
            }
        }
    }

    // Stage 3: full streaming XXH3-128 verification (Exact mode only, smallest candidates first).
    if (!stage3Candidates.empty()) {
        std::sort(stage3Candidates.begin(), stage3Candidates.end(),
                  [](const Stage3Candidate &a, const Stage3Candidate &b) {
                      return a.fileSize < b.fileSize;
                  });

        std::vector<std::size_t> remainingInCandidate(stage3Candidates.size(), 0);
        std::unordered_map<core::VolumeId, std::vector<Stage3WorkItem>> s3VolumeQueues;
        std::int64_t stage3Total = 0;
        std::int64_t stage3TotalBytes = 0;

        for (std::size_t cIdx = 0; cIdx < stage3Candidates.size(); ++cIdx) {
            Stage3Candidate &candidate = stage3Candidates[cIdx];
            for (std::size_t fIdx = 0; fIdx < candidate.files.size(); ++fIdx) {
                CandidateFile &file = candidate.files[fIdx];
                if (file.fullHash)
                    continue;
                ++remainingInCandidate[cIdx];
                ++stage3Total;
                stage3TotalBytes += candidate.fileSize;
                s3VolumeQueues[file.row.volume].push_back(Stage3WorkItem{cIdx, fIdx});
            }
        }

        std::vector<std::vector<Stage3WorkItem> *> s3Queues;
        s3Queues.reserve(s3VolumeQueues.size());
        for (auto &[volume, queue] : s3VolumeQueues) {
            (void)volume;
            std::sort(queue.begin(), queue.end(),
                      [&](const Stage3WorkItem &a, const Stage3WorkItem &b) {
                          const std::int64_t sizeA = stage3Candidates[a.candidateIdx].fileSize;
                          const std::int64_t sizeB = stage3Candidates[b.candidateIdx].fileSize;
                          if (sizeA != sizeB)
                              return sizeA < sizeB;
                          return stage3Candidates[a.candidateIdx].files[a.fileIdx].path
                              < stage3Candidates[b.candidateIdx].files[b.fileIdx].path;
                      });
            s3Queues.push_back(&queue);
        }

        std::atomic<std::int64_t> stage3Processed{0};
        std::atomic<std::int64_t> stage3BytesDone{0};
        reportProgress(progress, 3, 0, stage3Total, 0, stage3TotalBytes);

        std::vector<CacheWriteEntry> pendingWrites;
        std::int64_t pendingBytes = 0;

        auto handleCompletion = [&](const Stage3Completion &c) {
            if (c.wasCancelled)
                return;

            Stage3Candidate &candidate = stage3Candidates[c.candidateIdx];
            CandidateFile &file = candidate.files[c.fileIdx];

            if (!c.digest) {
                ++result.skippedUnreadable;
            } else {
                file.fullHash = c.digest;
                if (cache.isOpen() && file.fid && !file.fid->isNull()) {
                    pendingWrites.push_back(CacheWriteEntry{file.row.volume, *file.fid,
                                                            file.row.size, file.row.mtimeMs,
                                                            file.fastHash, file.fullHash});
                    pendingBytes += c.fileSize;
                    if (pendingWrites.size() >= kStage3FlushFileThreshold
                        || pendingBytes >= kStage3FlushByteThreshold) {
                        flushStage3Writes(cache, pendingWrites, pendingBytes);
                    }
                }
            }

            if (remainingInCandidate[c.candidateIdx] > 0)
                --remainingInCandidate[c.candidateIdx];

            if (remainingInCandidate[c.candidateIdx] == 0 && !isCancelled(cancel))
                emitFullHashGroups(candidate, finalGroups, onGroupFound);
        };

        const std::size_t hwThreads =
            static_cast<std::size_t>(std::max(1u, std::thread::hardware_concurrency()));
        const std::size_t workerCount = std::min(s3Queues.size(), hwThreads);

        auto hashOneStage3Item = [&](const Stage3WorkItem &item, std::vector<char> &buffer) {
            Stage3Candidate &candidate = stage3Candidates[item.candidateIdx];
            CandidateFile &file = candidate.files[item.fileIdx];

            bool wasCancelled = false;
            std::int64_t fileReported = 0;
            std::optional<Digest128> digest = computeFullHash(
                file.path, candidate.fileSize, cancel, wasCancelled, buffer,
                [&](std::int64_t chunkBytes) {
                    fileReported += chunkBytes;
                    const std::int64_t bytesDone =
                        stage3BytesDone.fetch_add(chunkBytes, std::memory_order_relaxed)
                        + chunkBytes;
                    const std::int64_t filesDone = stage3Processed.load(std::memory_order_relaxed);
                    if (progress) {
                        std::lock_guard<std::mutex> lock(progressMutex);
                        progress({3, filesDone, stage3Total, bytesDone, stage3TotalBytes});
                    }
                });

            if (!wasCancelled) {
                const std::int64_t remainingBytes = candidate.fileSize - fileReported;
                const std::int64_t bytesDone = remainingBytes > 0
                    ? stage3BytesDone.fetch_add(remainingBytes, std::memory_order_relaxed)
                        + remainingBytes
                    : stage3BytesDone.load(std::memory_order_relaxed);
                const std::int64_t filesDone =
                    stage3Processed.fetch_add(1, std::memory_order_relaxed) + 1;
                if (progress) {
                    std::lock_guard<std::mutex> lock(progressMutex);
                    progress({3, filesDone, stage3Total, bytesDone, stage3TotalBytes});
                }
            }

            return Stage3Completion{item.candidateIdx, item.fileIdx, digest, candidate.fileSize,
                                    wasCancelled};
        };

        if (workerCount <= 1) {
            std::vector<char> buffer;
            for (const auto *queue : s3Queues) {
                for (const Stage3WorkItem &item : *queue) {
                    if (isCancelled(cancel))
                        break;
                    handleCompletion(hashOneStage3Item(item, buffer));
                }
            }
        } else {
            std::atomic<std::size_t> nextS3QueueIdx{0};
            std::mutex completionMutex;
            std::condition_variable completionCv;
            std::deque<Stage3Completion> completions;
            std::size_t activeWorkers = workerCount;

            auto runStage3Worker = [&]() {
                struct ActiveGuard {
                    std::mutex &mtx;
                    std::condition_variable &cv;
                    std::size_t &active;
                    ~ActiveGuard()
                    {
                        std::lock_guard<std::mutex> lock(mtx);
                        --active;
                        cv.notify_all();
                    }
                } guard{completionMutex, completionCv, activeWorkers};

                try {
                    std::vector<char> buffer;
                    for (;;) {
                        const std::size_t qIdx =
                            nextS3QueueIdx.fetch_add(1, std::memory_order_relaxed);
                        if (qIdx >= s3Queues.size())
                            break;

                        for (const Stage3WorkItem &item : *s3Queues[qIdx]) {
                            if (isCancelled(cancel))
                                return;
                            Stage3Completion c = hashOneStage3Item(item, buffer);
                            {
                                std::lock_guard<std::mutex> lock(completionMutex);
                                completions.push_back(std::move(c));
                            }
                            completionCv.notify_one();
                        }
                    }
                } catch (...) {
                }
            };

            std::vector<std::thread> workers;
            workers.reserve(workerCount);
            for (std::size_t i = 0; i < workerCount; ++i)
                workers.emplace_back(runStage3Worker);

            for (;;) {
                std::deque<Stage3Completion> batch;
                {
                    std::unique_lock<std::mutex> lock(completionMutex);
                    completionCv.wait(lock, [&]() {
                        return !completions.empty() || activeWorkers == 0;
                    });
                    if (completions.empty() && activeWorkers == 0)
                        break;
                    batch.swap(completions);
                }
                for (const Stage3Completion &c : batch)
                    handleCompletion(c);
            }

            for (std::thread &worker : workers)
                worker.join();
        }

        flushStage3Writes(cache, pendingWrites, pendingBytes);

        if (isCancelled(cancel)) {
            result.cancelled = true;
            return result;
        }
    }

    // Finalize ordering, totals, and exact-verification flag.
    std::sort(finalGroups.begin(), finalGroups.end(),
              [](const DuplicateGroup &a, const DuplicateGroup &b) {
                  const std::int64_t wa = a.wastedBytes();
                  const std::int64_t wb = b.wastedBytes();
                  if (wa != wb)
                      return wa > wb;
                  if (a.fileSize != b.fileSize)
                      return a.fileSize > b.fileSize;
                  return a.files.front().id < b.files.front().id;
              });

    std::int64_t totalFiles = 0;
    std::int64_t totalWasted = 0;
    bool allExact = true;
    for (const DuplicateGroup &dg : finalGroups) {
        totalFiles += static_cast<std::int64_t>(dg.files.size());
        totalWasted += dg.wastedBytes();
        allExact = allExact && dg.exactVerified;
    }

    result.groups = std::move(finalGroups);
    result.totalDuplicateFiles = totalFiles;
    result.totalWastedBytes = totalWasted;
    result.exactVerified = allExact;
    return result;
}

VerifyGroupResult verifyDuplicateGroupExact(
    core::ILibraryReader &reader,
    std::span<const core::EntryRow> groupFiles,
    const std::u16string &hashCachePath,
    const std::atomic<bool> &cancel,
    const std::function<void(std::int64_t bytesDone, std::int64_t bytesTotal)> &onBytes)
{
    VerifyGroupResult result;

    if (groupFiles.size() < 2)
        return result;

    if (isCancelled(cancel)) {
        result.cancelled = true;
        return result;
    }

    const std::int64_t expectedSize = groupFiles[0].size;
    if (expectedSize <= 0)
        return result;
    for (std::size_t i = 1; i < groupFiles.size(); ++i) {
        if (groupFiles[i].size != expectedSize)
            return result;
    }

    HashCache cache;
    if (!hashCachePath.empty())
        cache.open(hashCachePath);

    struct PendingHashItem {
        const core::EntryRow *row = nullptr;
        std::optional<core::FileId> fid;
        std::optional<Digest128> cachedFastHash;
    };

    std::vector<Digest128> digests;
    digests.reserve(groupFiles.size());
    std::vector<PendingHashItem> toHash;
    toHash.reserve(groupFiles.size());

    for (const core::EntryRow &row : groupFiles) {
        if (isCancelled(cancel)) {
            result.cancelled = true;
            return result;
        }

        const std::optional<core::FileId> fid = reader.entryFileId(row.id);
        std::optional<Digest128> cachedFastHash;
        if (cache.isOpen() && fid && !fid->isNull()) {
            CachedHashes cached;
            if (cache.lookup(row.volume, *fid, row.size, row.mtimeMs, cached)) {
                if (cached.fullHash) {
                    digests.push_back(*cached.fullHash);
                    continue;
                }
                cachedFastHash = cached.fastHash;
            }
        }

        toHash.push_back(PendingHashItem{&row, fid, cachedFastHash});
    }

    const std::int64_t maxFiles = std::numeric_limits<std::int64_t>::max() / expectedSize;
    const std::int64_t totalBytes =
        static_cast<std::int64_t>(
            std::min<std::size_t>(toHash.size(), static_cast<std::size_t>(maxFiles)))
        * expectedSize;
    std::int64_t bytesDone = 0;

    if (onBytes)
        onBytes(0, totalBytes);

    std::vector<char> buffer;
    std::vector<CacheWriteEntry> pendingWrites;
    pendingWrites.reserve(toHash.size());

    for (const PendingHashItem &item : toHash) {
        if (isCancelled(cancel)) {
            if (!pendingWrites.empty()) {
                cache.upsertBatch(pendingWrites);
                pendingWrites.clear();
            }
            result.cancelled = true;
            return result;
        }

        const core::EntryRow &row = *item.row;
        const std::u16string path = reader.fullPath(row.id);
        if (path.empty() || isCloudPlaceholderOnDisk(path)) {
            result.unreadableOrChangedIds.push_back(row.id);
            continue;
        }

        bool wasCancelled = false;
        std::int64_t fileReported = 0;
        const std::optional<Digest128> digest = computeFullHash(
            path, expectedSize, cancel, wasCancelled, buffer,
            [&](std::int64_t chunkBytes) {
                fileReported += chunkBytes;
                bytesDone += chunkBytes;
                if (onBytes)
                    onBytes(bytesDone, totalBytes);
            });

        if (wasCancelled) {
            if (!pendingWrites.empty()) {
                cache.upsertBatch(pendingWrites);
                pendingWrites.clear();
            }
            result.cancelled = true;
            return result;
        }

        if (!digest) {
            result.unreadableOrChangedIds.push_back(row.id);
            continue;
        }

        const std::int64_t remainingBytes = expectedSize - fileReported;
        if (remainingBytes > 0) {
            bytesDone += remainingBytes;
            if (onBytes)
                onBytes(bytesDone, totalBytes);
        }

        digests.push_back(*digest);
        if (cache.isOpen() && item.fid && !item.fid->isNull()) {
            const std::optional<Digest128> fastToStore =
                row.size <= kFastFullThreshold ? digest : item.cachedFastHash;
            pendingWrites.push_back(CacheWriteEntry{row.volume, *item.fid, row.size, row.mtimeMs,
                                                    fastToStore, digest});
        }
    }

    if (!pendingWrites.empty())
        cache.upsertBatch(pendingWrites);

    bool allEqual = digests.size() == groupFiles.size();
    if (allEqual) {
        const Digest128 &first = digests.front();
        for (std::size_t i = 1; i < digests.size(); ++i) {
            if (digests[i] != first) {
                allEqual = false;
                break;
            }
        }
    }

    result.verifiedIdentical = result.unreadableOrChangedIds.empty() && allEqual;
    return result;
}

} // namespace accio::cleaner
