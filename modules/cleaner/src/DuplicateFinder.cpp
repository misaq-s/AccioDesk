#include "accio/cleaner/DuplicateFinder.h"

#include <QByteArray>
#include <QByteArrayView>
#include <QCryptographicHash>
#include <QFile>
#include <QIODevice>
#include <QString>

#include <algorithm>
#include <chrono>
#include <map>
#include <memory>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace accio::cleaner {
namespace {

constexpr int kViewChunkSize = 2048;
constexpr qint64 kPartialChunkBytes = 4096;
constexpr qint64 kPartialSmallThreshold = 3 * kPartialChunkBytes;
constexpr qint64 kFullHashChunkBytes = 1024 * 1024;
constexpr qint64 kProgressReportIntervalBytes = 4 * 1024 * 1024;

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

bool readExact(QFile &file, char *buffer, qint64 count)
{
    qint64 totalRead = 0;
    while (totalRead < count) {
        const qint64 n = file.read(buffer + totalRead, count - totalRead);
        if (n <= 0)
            return false;
        totalRead += n;
    }
    return true;
}

std::optional<QByteArray> computePartialHash(QFile &file, qint64 expectedSize)
{
    QCryptographicHash hasher(QCryptographicHash::Sha256);
    QByteArray buffer(kPartialChunkBytes, Qt::Uninitialized);

    // Head 4 KiB.
    if (!readExact(file, buffer.data(), kPartialChunkBytes))
        return std::nullopt;
    hasher.addData(QByteArrayView(buffer));

    // Middle 4 KiB.
    const qint64 midOffset = (expectedSize - kPartialChunkBytes) / 2;
    if (!file.seek(midOffset))
        return std::nullopt;
    if (!readExact(file, buffer.data(), kPartialChunkBytes))
        return std::nullopt;
    hasher.addData(QByteArrayView(buffer));

    // Tail 4 KiB.
    if (!file.seek(expectedSize - kPartialChunkBytes))
        return std::nullopt;
    if (!readExact(file, buffer.data(), kPartialChunkBytes))
        return std::nullopt;
    hasher.addData(QByteArrayView(buffer));

    if (file.size() != expectedSize)
        return std::nullopt;

    return hasher.result();
}

std::optional<QByteArray> computeFullHash(QFile &file, qint64 expectedSize,
                                          const std::atomic<bool> &cancel, bool &wasCancelled,
                                          const std::function<void(qint64)> &onBytesRead = {})
{
    wasCancelled = false;
    QCryptographicHash hasher(QCryptographicHash::Sha256);
    QByteArray buffer(static_cast<qsizetype>(std::min<qint64>(expectedSize, kFullHashChunkBytes)),
                      Qt::Uninitialized);

    qint64 remaining = expectedSize;
    qint64 sinceReport = 0;
    while (remaining > 0) {
        if (isCancelled(cancel)) {
            wasCancelled = true;
            return std::nullopt;
        }
        const qint64 toRead = std::min<qint64>(remaining, buffer.size());
        const qint64 n = file.read(buffer.data(), toRead);
        if (n <= 0)
            return std::nullopt;
        hasher.addData(QByteArrayView(buffer.constData(), static_cast<qsizetype>(n)));
        remaining -= n;
        if (onBytesRead) {
            sinceReport += n;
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

    return hasher.result();
}

QString toQString(const std::u16string &text)
{
    return QString::fromUtf16(text.data(), static_cast<qsizetype>(text.size()));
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

    std::vector<std::vector<core::EntryRow>> sizeGroups;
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
                    sizeGroups.push_back(std::move(currentGroup));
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
        sizeGroups.push_back(std::move(currentGroup));

    if (sizeGroups.empty())
        return result;

    // Stage 2: partial hash (first + middle + last 4 KiB), or full hash directly for files <= 12 KiB.
    std::int64_t stage2Total = 0;
    for (const auto &group : sizeGroups)
        stage2Total += static_cast<std::int64_t>(group.size());
    std::int64_t stage2Processed = 0;
    reportProgress(progress, 2, 0, stage2Total);

    std::vector<DuplicateGroup> finalGroups;
    struct Stage3Candidate {
        std::int64_t fileSize = 0;
        std::vector<core::EntryRow> files;
    };
    std::vector<Stage3Candidate> stage3Candidates;

    for (auto &group : sizeGroups) {
        const std::int64_t groupSize = group.front().size;
        const bool isSmall = groupSize <= kPartialSmallThreshold;
        std::map<QByteArray, std::vector<core::EntryRow>> byHash;

        for (core::EntryRow &row : group) {
            if (isCancelled(cancel)) {
                result.cancelled = true;
                return result;
            }

            const std::u16string path = reader.fullPath(row.id);
            if (path.empty() || (options.skipOnlineOnly && isCloudPlaceholderOnDisk(path))) {
                ++result.skippedUnreadable;
                ++stage2Processed;
                reportProgress(progress, 2, stage2Processed, stage2Total);
                continue;
            }

            QFile file(toQString(path));
            if (!file.open(QIODevice::ReadOnly) || file.size() != row.size) {
                ++result.skippedUnreadable;
                ++stage2Processed;
                reportProgress(progress, 2, stage2Processed, stage2Total);
                continue;
            }

            std::optional<QByteArray> digest;
            if (isSmall) {
                bool wasCancelled = false;
                digest = computeFullHash(file, row.size, cancel, wasCancelled);
                if (wasCancelled) {
                    result.cancelled = true;
                    return result;
                }
            } else {
                digest = computePartialHash(file, row.size);
            }

            if (!digest)
                ++result.skippedUnreadable;
            else
                byHash[*digest].push_back(std::move(row));

            ++stage2Processed;
            reportProgress(progress, 2, stage2Processed, stage2Total);
        }

        for (auto &[hashBytes, entries] : byHash) {
            if (entries.size() < 2)
                continue;
            if (isSmall) {
                DuplicateGroup dg;
                dg.fileSize = groupSize;
                dg.contentHashHex = hashBytes.toHex().toStdString();
                dg.files = std::move(entries);
                finalizeAndEmitGroup(finalGroups, std::move(dg), onGroupFound);
            } else {
                stage3Candidates.push_back({groupSize, std::move(entries)});
            }
        }
    }

    // Stage 3: full streaming SHA-256 for large candidates surviving Stage 2.
    // Process smallest candidates first so quick duplicates appear right away while
    // multi-GB files stream in with live byte progress.
    std::sort(stage3Candidates.begin(), stage3Candidates.end(),
              [](const Stage3Candidate &a, const Stage3Candidate &b) {
                  return a.fileSize < b.fileSize;
              });

    std::int64_t stage3Total = 0;
    std::int64_t stage3TotalBytes = 0;
    for (const auto &candidate : stage3Candidates) {
        const auto count = static_cast<std::int64_t>(candidate.files.size());
        stage3Total += count;
        stage3TotalBytes += count * candidate.fileSize;
    }
    std::int64_t stage3Processed = 0;
    std::int64_t stage3BytesDone = 0;
    if (stage3Total > 0)
        reportProgress(progress, 3, 0, stage3Total, 0, stage3TotalBytes);

    for (auto &candidate : stage3Candidates) {
        std::map<QByteArray, std::vector<core::EntryRow>> byFullHash;

        for (core::EntryRow &row : candidate.files) {
            if (isCancelled(cancel)) {
                result.cancelled = true;
                return result;
            }

            const std::int64_t bytesBeforeFile = stage3BytesDone;
            const std::u16string path = reader.fullPath(row.id);
            if (path.empty() || (options.skipOnlineOnly && isCloudPlaceholderOnDisk(path))) {
                ++result.skippedUnreadable;
                ++stage3Processed;
                stage3BytesDone = bytesBeforeFile + candidate.fileSize;
                reportProgress(progress, 3, stage3Processed, stage3Total, stage3BytesDone,
                               stage3TotalBytes);
                continue;
            }

            QFile file(toQString(path));
            if (!file.open(QIODevice::ReadOnly) || file.size() != candidate.fileSize) {
                ++result.skippedUnreadable;
                ++stage3Processed;
                stage3BytesDone = bytesBeforeFile + candidate.fileSize;
                reportProgress(progress, 3, stage3Processed, stage3Total, stage3BytesDone,
                               stage3TotalBytes);
                continue;
            }

            bool wasCancelled = false;
            const std::optional<QByteArray> digest = computeFullHash(
                file, candidate.fileSize, cancel, wasCancelled,
                [&](qint64 chunkBytes) {
                    stage3BytesDone += chunkBytes;
                    reportProgress(progress, 3, stage3Processed, stage3Total, stage3BytesDone,
                                   stage3TotalBytes);
                });
            if (wasCancelled) {
                result.cancelled = true;
                return result;
            }

            if (!digest)
                ++result.skippedUnreadable;
            else
                byFullHash[*digest].push_back(std::move(row));

            ++stage3Processed;
            stage3BytesDone = bytesBeforeFile + candidate.fileSize;
            reportProgress(progress, 3, stage3Processed, stage3Total, stage3BytesDone,
                           stage3TotalBytes);
        }

        for (auto &[hashBytes, entries] : byFullHash) {
            if (entries.size() < 2)
                continue;
            DuplicateGroup dg;
            dg.fileSize = candidate.fileSize;
            dg.contentHashHex = hashBytes.toHex().toStdString();
            dg.files = std::move(entries);
            finalizeAndEmitGroup(finalGroups, std::move(dg), onGroupFound);
        }
    }

    // Finalize ordering and totals.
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
    for (const DuplicateGroup &dg : finalGroups) {
        totalFiles += static_cast<std::int64_t>(dg.files.size());
        totalWasted += dg.wastedBytes();
    }

    result.groups = std::move(finalGroups);
    result.totalDuplicateFiles = totalFiles;
    result.totalWastedBytes = totalWasted;
    return result;
}

} // namespace accio::cleaner
