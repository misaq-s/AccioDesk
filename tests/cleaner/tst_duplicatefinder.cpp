#include "accio/cleaner/DuplicateFinder.h"

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#ifdef _MSC_VER
#include <crtdbg.h>
#endif

using namespace accio;
using cleaner::DuplicateProgress;
using cleaner::DuplicateScanMode;
using cleaner::DuplicateScanOptions;
using cleaner::DuplicateScanResult;
using core::Category;

namespace {

constexpr std::int64_t kEdgeChunkBytes = 64 * 1024;
constexpr std::int64_t kMidChunkBytes = 32 * 1024;
constexpr int kMidChunkCount = 8;

core::FileId makeFid(std::uint64_t value)
{
    core::FileId f;
    for (int i = 0; i < 8; ++i)
        f.bytes[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(value >> (8 * i));
    return f;
}

std::int64_t interiorWindowOffset(std::int64_t fileSize, int windowIndex)
{
    const std::int64_t interiorStart = kEdgeChunkBytes;
    const std::int64_t span = fileSize - 2 * kEdgeChunkBytes;
    return interiorStart + ((span - kMidChunkBytes) * (windowIndex + 1)) / (kMidChunkCount + 1);
}

bool isValidHex32(const std::string &hex)
{
    if (hex.size() != 32)
        return false;
    for (const char ch : hex) {
        const bool isHex = (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
        if (!isHex)
            return false;
    }
    return true;
}

// Self-contained in-memory ILibraryReader so this non-UI test target does not pull in
// UI-module headers (tests/support/FakeLibrary.h currently includes accio/ui/ScanPlan.h).
class LocalTestLibrary : public core::ILibraryReader
{
public:
    core::EntryId addEntry(core::VolumeId volume, Category category, const QString &fullPath,
                           std::int64_t size, std::uint32_t flags = 0,
                           std::int64_t mtimeMs = 1000,
                           std::optional<core::FileId> fid = std::nullopt)
    {
        const core::EntryId id = m_nextId++;
        core::EntryRow row;
        row.id = id;
        row.volume = volume;
        row.name = QFileInfo(fullPath).fileName().toStdU16String();
        row.size = size;
        row.mtimeMs = mtimeMs;
        row.category = category;
        row.flags = flags;
        m_rows.push_back(std::move(row));
        m_paths[id] = QDir::toNativeSeparators(fullPath).toStdU16String();
        m_fids[id] = fid.has_value() ? *fid : makeFid(static_cast<std::uint64_t>(id));
        return id;
    }

    void setEntrySizeAndMtime(core::EntryId id, std::int64_t size, std::int64_t mtimeMs)
    {
        for (auto &row : m_rows) {
            if (row.id == id) {
                row.size = size;
                row.mtimeMs = mtimeMs;
                return;
            }
        }
    }

    core::EntryRow entryRow(core::EntryId id) const
    {
        for (const auto &row : m_rows) {
            if (row.id == id)
                return row;
        }
        return {};
    }

    core::LibraryCounts counts() override
    {
        core::LibraryCounts c;
        for (const auto &row : m_rows) {
            const auto idx = static_cast<std::size_t>(row.category);
            ++c.entries[idx];
            c.bytes[idx] += row.size;
        }
        return c;
    }

    std::unique_ptr<core::IEntryView> openView(const core::ViewSpec &spec) override
    {
        return std::make_unique<View>(m_rows, spec);
    }

    std::u16string fullPath(core::EntryId id) override
    {
        const auto it = m_paths.find(id);
        return it == m_paths.end() ? std::u16string{} : it->second;
    }

    std::optional<core::FileId> entryFileId(core::EntryId id) override
    {
        const auto it = m_fids.find(id);
        if (it == m_fids.end())
            return std::nullopt;
        return it->second;
    }

private:
    class View : public core::IEntryView
    {
    public:
        View(const std::vector<core::EntryRow> &allRows, core::ViewSpec spec)
            : m_allRows(allRows), m_spec(spec)
        {
            refresh();
        }

        std::int64_t rowCount() const override { return static_cast<std::int64_t>(m_filtered.size()); }

        std::vector<core::EntryRow> rows(std::int64_t first, int count) override
        {
            std::vector<core::EntryRow> out;
            if (first < 0 || count <= 0)
                return out;
            const auto start = static_cast<std::size_t>(first);
            if (start >= m_filtered.size())
                return out;
            const std::size_t end = std::min(m_filtered.size(), start + static_cast<std::size_t>(count));
            out.reserve(end - start);
            for (std::size_t i = start; i < end; ++i)
                out.push_back(m_filtered[i]);
            return out;
        }

        void refresh() override
        {
            m_filtered.clear();
            for (const auto &row : m_allRows) {
                const bool catMatch = m_spec.category
                    ? row.category == *m_spec.category
                    : row.category != Category::Folder;
                if (catMatch)
                    m_filtered.push_back(row);
            }
            const core::SortOrder order = m_spec.order;
            std::sort(m_filtered.begin(), m_filtered.end(),
                      [order](const core::EntryRow &a, const core::EntryRow &b) {
                          const bool desc = order == core::SortOrder::NameDescending
                              || order == core::SortOrder::NewestFirst
                              || order == core::SortOrder::LargestFirst;
                          int cmp = 0;
                          if (order == core::SortOrder::LargestFirst
                              || order == core::SortOrder::SmallestFirst) {
                              cmp = a.size < b.size ? -1 : (a.size > b.size ? 1 : 0);
                          } else if (order == core::SortOrder::NewestFirst
                                     || order == core::SortOrder::OldestFirst) {
                              cmp = a.mtimeMs < b.mtimeMs ? -1 : (a.mtimeMs > b.mtimeMs ? 1 : 0);
                          } else {
                              cmp = a.name < b.name ? -1 : (a.name > b.name ? 1 : 0);
                          }
                          if (cmp == 0)
                              cmp = a.id < b.id ? -1 : (a.id > b.id ? 1 : 0);
                          return desc ? cmp > 0 : cmp < 0;
                      });
        }

    private:
        const std::vector<core::EntryRow> &m_allRows;
        core::ViewSpec m_spec;
        std::vector<core::EntryRow> m_filtered;
    };

    core::EntryId m_nextId = 1;
    std::vector<core::EntryRow> m_rows;
    std::map<core::EntryId, std::u16string> m_paths;
    std::map<core::EntryId, core::FileId> m_fids;
};

QString writeBytes(const QTemporaryDir &dir, const QString &name, const QByteArray &data)
{
    const QString path = dir.filePath(name);
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return {};
    if (file.write(data) != data.size())
        return {};
    file.close();
    return path;
}

QByteArray makePattern(qsizetype size, char fill)
{
    QByteArray data(size, fill);
    for (qsizetype i = 0; i < size; ++i)
        data[i] = static_cast<char>((static_cast<unsigned char>(fill) + i) % 251);
    return data;
}

} // namespace

class TstDuplicateFinder : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
#if defined(_MSC_VER) && defined(_DEBUG)
        for (int type : {_CRT_ASSERT, _CRT_ERROR}) {
            _CrtSetReportMode(type, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
            _CrtSetReportFile(type, _CRTDBG_FILE_STDERR);
        }
#endif
    }

    void findsSmallAndLargeDuplicatesSortedByWastedSpace()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        LocalTestLibrary lib;

        // Small identical files (<= 512 KiB): 2 copies of 512 B -> wasted = 512 B.
        const QByteArray smallData = makePattern(512, 'S');
        const QString smallA = writeBytes(dir, QStringLiteral("small_a.bin"), smallData);
        const QString smallB = writeBytes(dir, QStringLiteral("small_b.bin"), smallData);
        QVERIFY(!smallA.isEmpty() && !smallB.isEmpty());
        const core::EntryId smallId1 = lib.addEntry(1, Category::Other, smallA, smallData.size());
        const core::EntryId smallId2 = lib.addEntry(1, Category::Other, smallB, smallData.size());

        // Large identical files (> 512 KiB): 3 copies of 600 KiB -> wasted = 1200 KiB (ranked first).
        constexpr qsizetype kLargeSize = 600 * 1024;
        const QByteArray largeData = makePattern(kLargeSize, 'L');
        const QString largeA = writeBytes(dir, QStringLiteral("large_a.bin"), largeData);
        const QString largeB = writeBytes(dir, QStringLiteral("large_b.bin"), largeData);
        const QString largeC = writeBytes(dir, QStringLiteral("large_c.bin"), largeData);
        QVERIFY(!largeA.isEmpty() && !largeB.isEmpty() && !largeC.isEmpty());
        const core::EntryId largeId1 = lib.addEntry(1, Category::Video, largeA, largeData.size());
        const core::EntryId largeId2 = lib.addEntry(1, Category::Video, largeB, largeData.size());
        const core::EntryId largeId3 = lib.addEntry(1, Category::Video, largeC, largeData.size());

        // Same-size large file differing in an unsampled gap (caught by Stage 3 in Exact mode).
        QByteArray diffGap = largeData;
        const qsizetype gapOffset = static_cast<qsizetype>(interiorWindowOffset(kLargeSize, 3) + kMidChunkBytes + 64);
        diffGap[gapOffset] = static_cast<char>(diffGap[gapOffset] ^ 0xFF);
        const QString gapPath = writeBytes(dir, QStringLiteral("diff_gap.bin"), diffGap);
        QVERIFY(!gapPath.isEmpty());
        lib.addEntry(1, Category::Video, gapPath, diffGap.size());

        // Same-size large files differing at start / end (caught by Stage 2).
        QByteArray diffStart = largeData;
        diffStart[0] = static_cast<char>(diffStart[0] ^ 0xFF);
        const QString startPath = writeBytes(dir, QStringLiteral("diff_start.bin"), diffStart);
        QVERIFY(!startPath.isEmpty());
        lib.addEntry(1, Category::Video, startPath, diffStart.size());

        QByteArray diffEnd = largeData;
        diffEnd[diffEnd.size() - 1] = static_cast<char>(diffEnd[diffEnd.size() - 1] ^ 0xFF);
        const QString endPath = writeBytes(dir, QStringLiteral("diff_end.bin"), diffEnd);
        QVERIFY(!endPath.isEmpty());
        lib.addEntry(1, Category::Video, endPath, diffEnd.size());

        // Unique size file.
        const QByteArray uniqueData = makePattern(1234, 'U');
        const QString uniquePath = writeBytes(dir, QStringLiteral("unique.bin"), uniqueData);
        QVERIFY(!uniquePath.isEmpty());
        lib.addEntry(1, Category::Document, uniquePath, uniqueData.size());

        // Zero-byte files must be ignored when minSizeBytes = 1.
        const QString emptyA = writeBytes(dir, QStringLiteral("empty_a.bin"), QByteArray{});
        const QString emptyB = writeBytes(dir, QStringLiteral("empty_b.bin"), QByteArray{});
        QVERIFY(!emptyA.isEmpty() && !emptyB.isEmpty());
        lib.addEntry(1, Category::Other, emptyA, 0);
        lib.addEntry(1, Category::Other, emptyB, 0);

        DuplicateScanOptions opts;
        opts.mode = DuplicateScanMode::Exact;
        std::atomic<bool> cancel{false};
        std::set<int> stagesSeen;
        const DuplicateScanResult result = cleaner::findDuplicates(
            lib, opts, cancel,
            [&stagesSeen](const DuplicateProgress &p) { stagesSeen.insert(p.stage); });

        QVERIFY(!result.cancelled);
        QVERIFY(result.exactVerified);
        QCOMPARE(result.skippedUnreadable, std::int64_t{0});
        QCOMPARE(result.groups.size(), std::size_t{2});

        // Group 0: 3x 600 KiB -> 1200 KiB wasted.
        QCOMPARE(result.groups[0].fileSize, std::int64_t{kLargeSize});
        QCOMPARE(result.groups[0].files.size(), std::size_t{3});
        QCOMPARE(result.groups[0].wastedBytes(), std::int64_t{2 * kLargeSize});
        QVERIFY(result.groups[0].exactVerified);
        QVERIFY(isValidHex32(result.groups[0].contentHashHex));
        QCOMPARE(result.groups[0].files[0].id, largeId1);
        QCOMPARE(result.groups[0].files[1].id, largeId2);
        QCOMPARE(result.groups[0].files[2].id, largeId3);

        // Group 1: 2x 512 B -> 512 B wasted.
        QCOMPARE(result.groups[1].fileSize, std::int64_t{512});
        QCOMPARE(result.groups[1].files.size(), std::size_t{2});
        QCOMPARE(result.groups[1].wastedBytes(), std::int64_t{512});
        QVERIFY(result.groups[1].exactVerified);
        QVERIFY(isValidHex32(result.groups[1].contentHashHex));
        QVERIFY(result.groups[1].contentHashHex != result.groups[0].contentHashHex);
        QCOMPARE(result.groups[1].files[0].id, smallId1);
        QCOMPARE(result.groups[1].files[1].id, smallId2);

        QCOMPARE(result.totalDuplicateFiles, std::int64_t{5});
        QCOMPARE(result.totalWastedBytes, std::int64_t{2 * kLargeSize + 512});
        QVERIFY(stagesSeen.contains(1));
        QVERIFY(stagesSeen.contains(2));
        QVERIFY(stagesSeen.contains(3));
    }

    void filtersByCategoryAndSkipsFoldersOnlineOnlyAndUnplugged()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        LocalTestLibrary lib;

        const QByteArray imgData = makePattern(1024, 'I');
        const QString img1 = writeBytes(dir, QStringLiteral("img1.jpg"), imgData);
        const QString img2 = writeBytes(dir, QStringLiteral("img2.jpg"), imgData);
        const QString imgCloud = writeBytes(dir, QStringLiteral("img_cloud.jpg"), imgData);
        const QString imgVol2 = writeBytes(dir, QStringLiteral("img_vol2.jpg"), imgData);
        QVERIFY(!img1.isEmpty() && !img2.isEmpty() && !imgCloud.isEmpty() && !imgVol2.isEmpty());

        const core::EntryId imgId1 = lib.addEntry(1, Category::Image, img1, imgData.size());
        const core::EntryId imgId2 = lib.addEntry(1, Category::Image, img2, imgData.size());
        const core::EntryId imgCloudId =
            lib.addEntry(1, Category::Image, imgCloud, imgData.size(), core::EntryFlags::OnlineOnly);
        const core::EntryId imgVol2Id = lib.addEntry(2, Category::Image, imgVol2, imgData.size());

        const QByteArray docData = makePattern(2048, 'D');
        const QString doc1 = writeBytes(dir, QStringLiteral("doc1.pdf"), docData);
        const QString doc2 = writeBytes(dir, QStringLiteral("doc2.pdf"), docData);
        QVERIFY(!doc1.isEmpty() && !doc2.isEmpty());
        const core::EntryId docId1 = lib.addEntry(1, Category::Document, doc1, docData.size());
        const core::EntryId docId2 = lib.addEntry(1, Category::Document, doc2, docData.size());

        // Folders with non-zero sizes must never be reported.
        lib.addEntry(1, Category::Folder, dir.filePath(QStringLiteral("folder_a")), 4096);
        lib.addEntry(1, Category::Folder, dir.filePath(QStringLiteral("folder_b")), 4096);

        // Missing files must be counted in skippedUnreadable.
        lib.addEntry(1, Category::Archive, dir.filePath(QStringLiteral("missing_a.zip")), 4096);
        lib.addEntry(1, Category::Archive, dir.filePath(QStringLiteral("missing_b.zip")), 4096);

        std::atomic<bool> cancel{false};

        // Category::Folder returns empty immediately.
        {
            DuplicateScanOptions opts;
            opts.category = Category::Folder;
            const DuplicateScanResult res = cleaner::findDuplicates(lib, opts, cancel);
            QVERIFY(!res.cancelled);
            QVERIFY(res.groups.empty());
            QCOMPARE(res.skippedUnreadable, std::int64_t{0});
        }

        // Category::Image on volume 1, skipping OnlineOnly.
        {
            DuplicateScanOptions opts;
            opts.category = Category::Image;
            opts.skipOnlineOnly = true;
            opts.connectedVolumes = {1};
            const DuplicateScanResult res = cleaner::findDuplicates(lib, opts, cancel);
            QVERIFY(!res.cancelled);
            QCOMPARE(res.groups.size(), std::size_t{1});
            QCOMPARE(res.groups[0].files.size(), std::size_t{2});
            QCOMPARE(res.groups[0].files[0].id, imgId1);
            QCOMPARE(res.groups[0].files[1].id, imgId2);
            QCOMPARE(res.skippedUnreadable, std::int64_t{0});
        }

        // Category::Document on volume 1.
        {
            DuplicateScanOptions opts;
            opts.category = Category::Document;
            opts.connectedVolumes = {1};
            const DuplicateScanResult res = cleaner::findDuplicates(lib, opts, cancel);
            QVERIFY(!res.cancelled);
            QCOMPARE(res.groups.size(), std::size_t{1});
            QCOMPARE(res.groups[0].files.size(), std::size_t{2});
            QCOMPARE(res.groups[0].files[0].id, docId1);
            QCOMPARE(res.groups[0].files[1].id, docId2);
        }

        // All file categories on volume 1: finds Document + Image, counts 2 missing Archives.
        {
            DuplicateScanOptions opts;
            opts.category = std::nullopt;
            opts.skipOnlineOnly = true;
            opts.connectedVolumes = {1};
            const DuplicateScanResult res = cleaner::findDuplicates(lib, opts, cancel);
            QVERIFY(!res.cancelled);
            QCOMPARE(res.groups.size(), std::size_t{2});
            QCOMPARE(res.groups[0].fileSize, std::int64_t{2048});
            QCOMPARE(res.groups[1].fileSize, std::int64_t{1024});
            QCOMPARE(res.skippedUnreadable, std::int64_t{2});
        }

        // Including OnlineOnly and volume 2 merges all 4 images into one group.
        {
            DuplicateScanOptions opts;
            opts.category = Category::Image;
            opts.skipOnlineOnly = false;
            opts.connectedVolumes = {1, 2};
            const DuplicateScanResult res = cleaner::findDuplicates(lib, opts, cancel);
            QVERIFY(!res.cancelled);
            QCOMPARE(res.groups.size(), std::size_t{1});
            QCOMPARE(res.groups[0].files.size(), std::size_t{4});
            QCOMPARE(res.groups[0].files[0].id, imgId1);
            QCOMPARE(res.groups[0].files[1].id, imgId2);
            QCOMPARE(res.groups[0].files[2].id, imgCloudId);
            QCOMPARE(res.groups[0].files[3].id, imgVol2Id);
        }
    }

    void cancelsCleanly()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        LocalTestLibrary lib;
        const QByteArray data = makePattern(1024, 'C');
        const QString p1 = writeBytes(dir, QStringLiteral("c1.bin"), data);
        const QString p2 = writeBytes(dir, QStringLiteral("c2.bin"), data);
        QVERIFY(!p1.isEmpty() && !p2.isEmpty());
        lib.addEntry(1, Category::Other, p1, data.size());
        lib.addEntry(1, Category::Other, p2, data.size());

        std::atomic<bool> cancel{true};
        const DuplicateScanResult res = cleaner::findDuplicates(lib, DuplicateScanOptions{}, cancel);
        QVERIFY(res.cancelled);
        QVERIFY(res.groups.empty());
    }

    void streamsGroupsAndByteProgress()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        LocalTestLibrary lib;
        // Two large duplicate pairs (600 KiB and 800 KiB, both > 512 KiB threshold)
        // plus two 700 KiB files with identical edges but differing interior sample window
        // (rejected in Stage 2).
        constexpr qsizetype kSmall600 = 600 * 1024;
        constexpr qsizetype kMid700 = 700 * 1024;
        constexpr qsizetype kBig800 = 800 * 1024;
        const QByteArray small600k = makePattern(kSmall600, 'S');
        const QByteArray big800k = makePattern(kBig800, 'B');
        QByteArray midA = makePattern(kMid700, 'M');
        QByteArray midB = midA;
        const qsizetype sampleDiffIdx = static_cast<qsizetype>(interiorWindowOffset(kMid700, 3) + 100);
        midB[sampleDiffIdx] = static_cast<char>(midB[sampleDiffIdx] ^ 0x55);

        const QString s1 = writeBytes(dir, QStringLiteral("s1.mp4"), small600k);
        const QString s2 = writeBytes(dir, QStringLiteral("s2.mp4"), small600k);
        const QString b1 = writeBytes(dir, QStringLiteral("b1.mp4"), big800k);
        const QString b2 = writeBytes(dir, QStringLiteral("b2.mp4"), big800k);
        const QString m1 = writeBytes(dir, QStringLiteral("m1.mp4"), midA);
        const QString m2 = writeBytes(dir, QStringLiteral("m2.mp4"), midB);
        QVERIFY(!s1.isEmpty() && !s2.isEmpty() && !b1.isEmpty() && !b2.isEmpty()
                && !m1.isEmpty() && !m2.isEmpty());

        lib.addEntry(1, Category::Video, s1, small600k.size());
        lib.addEntry(1, Category::Video, s2, small600k.size());
        lib.addEntry(1, Category::Video, b1, big800k.size());
        lib.addEntry(1, Category::Video, b2, big800k.size());
        lib.addEntry(1, Category::Video, m1, midA.size());
        lib.addEntry(1, Category::Video, m2, midB.size());

        std::vector<cleaner::DuplicateGroup> streamed;
        std::int64_t maxStage3TotalBytes = 0;
        std::int64_t finalStage3Bytes = 0;
        std::int64_t maxStage3Files = 0;

        DuplicateScanOptions opts;
        opts.category = Category::Video;
        opts.mode = DuplicateScanMode::Exact;
        std::atomic<bool> cancel{false};
        const DuplicateScanResult res = cleaner::findDuplicates(
            lib, opts, cancel,
            [&](const cleaner::DuplicateProgress &p) {
                if (p.stage == 3) {
                    maxStage3Files = std::max(maxStage3Files, p.total);
                    maxStage3TotalBytes = std::max(maxStage3TotalBytes, p.bytesTotal);
                    finalStage3Bytes = std::max(finalStage3Bytes, p.bytesProcessed);
                }
            },
            [&](const cleaner::DuplicateGroup &dg) { streamed.push_back(dg); });

        QVERIFY(!res.cancelled);
        QVERIFY(res.exactVerified);
        // Only the 4 truly matching files (2x600 KiB + 2x800 KiB = 2800 KiB) should reach Stage 3;
        // the interior-differing 700 KiB pair must be filtered out in Stage 2.
        constexpr std::int64_t kExpectedBytes = 2LL * (kSmall600 + kBig800);
        QCOMPARE(maxStage3Files, std::int64_t{4});
        QCOMPARE(maxStage3TotalBytes, kExpectedBytes);
        QCOMPARE(finalStage3Bytes, kExpectedBytes);

        // Streamed groups arrive smallest-first (600 KiB then 800 KiB),
        // while final result is sorted largest wastedBytes first (800 KiB then 600 KiB).
        QCOMPARE(streamed.size(), std::size_t{2});
        QCOMPARE(streamed[0].fileSize, std::int64_t{kSmall600});
        QCOMPARE(streamed[1].fileSize, std::int64_t{kBig800});

        QCOMPARE(res.groups.size(), std::size_t{2});
        QCOMPARE(res.groups[0].fileSize, std::int64_t{kBig800});
        QCOMPARE(res.groups[1].fileSize, std::int64_t{kSmall600});
    }

    void fastModeSamplesTenPointsAndRejectsInteriorDiff()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        LocalTestLibrary lib;
        constexpr qsizetype kSize = 700 * 1024;
        const QByteArray base = makePattern(kSize, 'F');
        QByteArray diff = base;
        const qsizetype off = static_cast<qsizetype>(interiorWindowOffset(kSize, 5) + 123);
        diff[off] = static_cast<char>(diff[off] ^ 0xAA);

        const QString p1 = writeBytes(dir, QStringLiteral("f1.mp4"), base);
        const QString p2 = writeBytes(dir, QStringLiteral("f2.mp4"), diff);
        QVERIFY(!p1.isEmpty() && !p2.isEmpty());
        lib.addEntry(1, Category::Video, p1, kSize);
        lib.addEntry(1, Category::Video, p2, kSize);

        DuplicateScanOptions opts;
        opts.category = Category::Video;
        opts.mode = DuplicateScanMode::Fast;
        std::atomic<bool> cancel{false};
        const DuplicateScanResult res = cleaner::findDuplicates(lib, opts, cancel);
        QVERIFY(!res.cancelled);
        QVERIFY(res.groups.empty());
    }

    void exactModeCatchesUnsampledGapDiff()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        LocalTestLibrary lib;
        constexpr qsizetype kSize = 700 * 1024;
        const QByteArray base = makePattern(kSize, 'G');
        QByteArray diff = base;
        const qsizetype gapOff = static_cast<qsizetype>(interiorWindowOffset(kSize, 2) + kMidChunkBytes + 64);
        diff[gapOff] = static_cast<char>(diff[gapOff] ^ 0x7F);

        const QString p1 = writeBytes(dir, QStringLiteral("g1.mp4"), base);
        const QString p2 = writeBytes(dir, QStringLiteral("g2.mp4"), diff);
        QVERIFY(!p1.isEmpty() && !p2.isEmpty());
        lib.addEntry(1, Category::Video, p1, kSize);
        lib.addEntry(1, Category::Video, p2, kSize);

        std::atomic<bool> cancel{false};

        // Fast mode matches the 10-point fingerprint and reports exactVerified == false.
        {
            DuplicateScanOptions opts;
            opts.category = Category::Video;
            opts.mode = DuplicateScanMode::Fast;
            const DuplicateScanResult fastRes = cleaner::findDuplicates(lib, opts, cancel);
            QVERIFY(!fastRes.cancelled);
            QCOMPARE(fastRes.groups.size(), std::size_t{1});
            QVERIFY(!fastRes.groups[0].exactVerified);
            QVERIFY(!fastRes.exactVerified);
            QVERIFY(isValidHex32(fastRes.groups[0].contentHashHex));
        }

        // Exact mode reads every byte and rejects the 1-byte gap difference.
        {
            DuplicateScanOptions opts;
            opts.category = Category::Video;
            opts.mode = DuplicateScanMode::Exact;
            const DuplicateScanResult exactRes = cleaner::findDuplicates(lib, opts, cancel);
            QVERIFY(!exactRes.cancelled);
            QVERIFY(exactRes.groups.empty());
            QVERIFY(exactRes.exactVerified);
        }
    }

    void smallFilesAlwaysExactVerifiedInFastMode()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        LocalTestLibrary lib;
        constexpr qsizetype kSmallSize = 512 * 1024;
        const QByteArray payload = makePattern(kSmallSize, 'Q');
        const QString p1 = writeBytes(dir, QStringLiteral("q1.jpg"), payload);
        const QString p2 = writeBytes(dir, QStringLiteral("q2.jpg"), payload);
        QVERIFY(!p1.isEmpty() && !p2.isEmpty());
        lib.addEntry(1, Category::Image, p1, kSmallSize);
        lib.addEntry(1, Category::Image, p2, kSmallSize);

        DuplicateScanOptions opts;
        opts.category = Category::Image;
        opts.mode = DuplicateScanMode::Fast;
        std::atomic<bool> cancel{false};
        const DuplicateScanResult res = cleaner::findDuplicates(lib, opts, cancel);
        QVERIFY(!res.cancelled);
        QCOMPARE(res.groups.size(), std::size_t{1});
        QVERIFY(res.groups[0].exactVerified);
        QVERIFY(res.exactVerified);
        QVERIFY(isValidHex32(res.groups[0].contentHashHex));
    }

    void persistentCacheHitsInvalidatesAndRecoversFromCorruption()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        const QString cachePath = QDir::toNativeSeparators(dir.filePath(QStringLiteral("hashes.db")));
        constexpr qsizetype kSize = 600 * 1024;
        const QByteArray base = makePattern(kSize, 'H');
        const QString p1 = writeBytes(dir, QStringLiteral("h1.mp4"), base);
        const QString p2 = writeBytes(dir, QStringLiteral("h2.mp4"), base);
        QVERIFY(!p1.isEmpty() && !p2.isEmpty());

        LocalTestLibrary lib;
        const core::EntryId id1 = lib.addEntry(1, Category::Video, p1, kSize, 0, 1000);
        const core::EntryId id2 = lib.addEntry(1, Category::Video, p2, kSize, 0, 1000);

        std::atomic<bool> cancel{false};
        DuplicateScanOptions opts;
        opts.category = Category::Video;
        opts.mode = DuplicateScanMode::Fast;
        opts.hashCachePath = cachePath.toStdU16String();

        // First run populates cache (0 hits).
        const DuplicateScanResult run1 = cleaner::findDuplicates(lib, opts, cancel);
        QVERIFY(!run1.cancelled);
        QCOMPARE(run1.groups.size(), std::size_t{1});
        QCOMPARE(run1.cacheHits, std::int64_t{0});

        // Second run hits cache for both files.
        const DuplicateScanResult run2 = cleaner::findDuplicates(lib, opts, cancel);
        QVERIFY(!run2.cancelled);
        QCOMPARE(run2.groups.size(), std::size_t{1});
        QCOMPARE(run2.cacheHits, std::int64_t{2});
        QCOMPARE(run2.groups[0].contentHashHex, run1.groups[0].contentHashHex);

        // Changing mtimeMs invalidates that entry only.
        lib.setEntrySizeAndMtime(id1, kSize, 2000);
        const DuplicateScanResult run3 = cleaner::findDuplicates(lib, opts, cancel);
        QVERIFY(!run3.cancelled);
        QCOMPARE(run3.groups.size(), std::size_t{1});
        QCOMPARE(run3.cacheHits, std::int64_t{1});

        // Corrupt cache file is safely replaced and scan still succeeds.
        Q_UNUSED(id2);
        writeBytes(dir, QStringLiteral("hashes.db"), QByteArray("not a sqlite database"));
        const DuplicateScanResult run4 = cleaner::findDuplicates(lib, opts, cancel);
        QVERIFY(!run4.cancelled);
        QCOMPARE(run4.groups.size(), std::size_t{1});
        QCOMPARE(run4.cacheHits, std::int64_t{0});
        QCOMPARE(run4.groups[0].contentHashHex, run1.groups[0].contentHashHex);
    }

    void hardlinksWithSameVolumeAndFileIdAreDeduplicated()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        const QByteArray payload = makePattern(8192, 'K');
        const QString p1 = writeBytes(dir, QStringLiteral("k1.bin"), payload);
        const QString p2 = writeBytes(dir, QStringLiteral("k2.bin"), payload);
        const QString p3 = writeBytes(dir, QStringLiteral("k3.bin"), payload);
        QVERIFY(!p1.isEmpty() && !p2.isEmpty() && !p3.isEmpty());

        const core::FileId sharedFid = makeFid(42);
        const core::FileId distinctFid = makeFid(99);
        std::atomic<bool> cancel{false};

        // Two entries pointing to the same (volume, FileId) are hardlinks, not duplicates.
        {
            LocalTestLibrary lib;
            lib.addEntry(1, Category::Other, p1, payload.size(), 0, 1000, sharedFid);
            lib.addEntry(1, Category::Other, p2, payload.size(), 0, 1000, sharedFid);
            const DuplicateScanResult res = cleaner::findDuplicates(lib, DuplicateScanOptions{}, cancel);
            QVERIFY(!res.cancelled);
            QVERIFY(res.groups.empty());
        }

        // Adding a third entry with a distinct FileId yields a 2-file group (1 hardlink collapsed).
        {
            LocalTestLibrary lib;
            const core::EntryId id1 = lib.addEntry(1, Category::Other, p1, payload.size(), 0, 1000, sharedFid);
            lib.addEntry(1, Category::Other, p2, payload.size(), 0, 1000, sharedFid);
            const core::EntryId id3 = lib.addEntry(1, Category::Other, p3, payload.size(), 0, 1000, distinctFid);
            const DuplicateScanResult res = cleaner::findDuplicates(lib, DuplicateScanOptions{}, cancel);
            QVERIFY(!res.cancelled);
            QCOMPARE(res.groups.size(), std::size_t{1});
            QCOMPARE(res.groups[0].files.size(), std::size_t{2});
            QCOMPARE(res.groups[0].files[0].id, id1);
            QCOMPARE(res.groups[0].files[1].id, id3);
        }
    }

    void multiVolumeParallelScanMatchesDeterministicOrder()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        constexpr qsizetype kSmallSize = 4096;
        constexpr qsizetype kLargeSize = 600 * 1024;
        const QByteArray smallData = makePattern(kSmallSize, 'V');
        const QByteArray largeData = makePattern(kLargeSize, 'W');

        const QString s1 = writeBytes(dir, QStringLiteral("vs1.dat"), smallData);
        const QString s2 = writeBytes(dir, QStringLiteral("vs2.dat"), smallData);
        const QString s3 = writeBytes(dir, QStringLiteral("vs3.dat"), smallData);
        const QString l1 = writeBytes(dir, QStringLiteral("vl1.dat"), largeData);
        const QString l2 = writeBytes(dir, QStringLiteral("vl2.dat"), largeData);
        const QString l3 = writeBytes(dir, QStringLiteral("vl3.dat"), largeData);
        QVERIFY(!s1.isEmpty() && !s2.isEmpty() && !s3.isEmpty()
                && !l1.isEmpty() && !l2.isEmpty() && !l3.isEmpty());

        LocalTestLibrary lib;
        const core::EntryId idS1 = lib.addEntry(1, Category::Other, s1, kSmallSize);
        const core::EntryId idS2 = lib.addEntry(2, Category::Other, s2, kSmallSize);
        const core::EntryId idS3 = lib.addEntry(3, Category::Other, s3, kSmallSize);
        const core::EntryId idL1 = lib.addEntry(1, Category::Other, l1, kLargeSize);
        const core::EntryId idL2 = lib.addEntry(2, Category::Other, l2, kLargeSize);
        const core::EntryId idL3 = lib.addEntry(3, Category::Other, l3, kLargeSize);

        DuplicateScanOptions opts;
        opts.mode = DuplicateScanMode::Exact;
        opts.connectedVolumes = {1, 2, 3};
        std::atomic<bool> cancel{false};
        const DuplicateScanResult res = cleaner::findDuplicates(lib, opts, cancel);
        QVERIFY(!res.cancelled);
        QVERIFY(res.exactVerified);
        QCOMPARE(res.skippedUnreadable, std::int64_t{0});
        QCOMPARE(res.groups.size(), std::size_t{2});

        QCOMPARE(res.groups[0].fileSize, std::int64_t{kLargeSize});
        QCOMPARE(res.groups[0].files.size(), std::size_t{3});
        QCOMPARE(res.groups[0].files[0].id, idL1);
        QCOMPARE(res.groups[0].files[1].id, idL2);
        QCOMPARE(res.groups[0].files[2].id, idL3);

        QCOMPARE(res.groups[1].fileSize, std::int64_t{kSmallSize});
        QCOMPARE(res.groups[1].files.size(), std::size_t{3});
        QCOMPARE(res.groups[1].files[0].id, idS1);
        QCOMPARE(res.groups[1].files[1].id, idS2);
        QCOMPARE(res.groups[1].files[2].id, idS3);
    }

    void verifyGroupExactConfirmsIdenticalAndCaches()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        const QString cachePath = QDir::toNativeSeparators(dir.filePath(QStringLiteral("hashes.db")));
        constexpr qsizetype kSize = 600 * 1024;
        const QByteArray payload = makePattern(kSize, 'E');
        const QString p1 = writeBytes(dir, QStringLiteral("ve1.bin"), payload);
        const QString p2 = writeBytes(dir, QStringLiteral("ve2.bin"), payload);
        QVERIFY(!p1.isEmpty() && !p2.isEmpty());

        LocalTestLibrary lib;
        const core::EntryId id1 = lib.addEntry(1, Category::Other, p1, kSize, 0, 1000);
        const core::EntryId id2 = lib.addEntry(1, Category::Other, p2, kSize, 0, 1000);
        const std::vector<core::EntryRow> groupFiles = {lib.entryRow(id1), lib.entryRow(id2)};

        std::atomic<bool> cancel{false};
        bool sawRun1Callback = false;
        std::int64_t run1MaxTotal = -1;
        std::int64_t run1LastDone = -1;
        const cleaner::VerifyGroupResult run1 = cleaner::verifyDuplicateGroupExact(
            lib, groupFiles, cachePath.toStdU16String(), cancel,
            [&](std::int64_t bytesDone, std::int64_t bytesTotal) {
                sawRun1Callback = true;
                run1MaxTotal = std::max(run1MaxTotal, bytesTotal);
                run1LastDone = bytesDone;
            });

        QVERIFY(!run1.cancelled);
        QVERIFY(run1.verifiedIdentical);
        QVERIFY(run1.unreadableOrChangedIds.empty());
        QVERIFY(sawRun1Callback);
        QCOMPARE(run1MaxTotal, static_cast<std::int64_t>(2 * kSize));
        QCOMPARE(run1LastDone, static_cast<std::int64_t>(2 * kSize));

        bool sawRun2Callback = false;
        std::int64_t run2MaxTotal = -1;
        const cleaner::VerifyGroupResult run2 = cleaner::verifyDuplicateGroupExact(
            lib, groupFiles, cachePath.toStdU16String(), cancel,
            [&](std::int64_t bytesDone, std::int64_t bytesTotal) {
                Q_UNUSED(bytesDone);
                sawRun2Callback = true;
                run2MaxTotal = std::max(run2MaxTotal, bytesTotal);
            });

        QVERIFY(!run2.cancelled);
        QVERIFY(run2.verifiedIdentical);
        QVERIFY(run2.unreadableOrChangedIds.empty());
        QVERIFY(sawRun2Callback);
        QCOMPARE(run2MaxTotal, std::int64_t{0});
    }

    void verifyGroupExactRejectsUnsampledGapDiff()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        constexpr qsizetype kSize = 700 * 1024;
        const QByteArray base = makePattern(kSize, 'G');
        QByteArray diff = base;
        const qsizetype gapOff =
            static_cast<qsizetype>(interiorWindowOffset(kSize, 2) + kMidChunkBytes + 64);
        diff[gapOff] = static_cast<char>(diff[gapOff] ^ 0x7F);

        const QString p1 = writeBytes(dir, QStringLiteral("vg1.bin"), base);
        const QString p2 = writeBytes(dir, QStringLiteral("vg2.bin"), diff);
        QVERIFY(!p1.isEmpty() && !p2.isEmpty());

        LocalTestLibrary lib;
        const core::EntryId id1 = lib.addEntry(1, Category::Other, p1, kSize, 0, 1000);
        const core::EntryId id2 = lib.addEntry(1, Category::Other, p2, kSize, 0, 1000);
        const std::vector<core::EntryRow> groupFiles = {lib.entryRow(id1), lib.entryRow(id2)};

        std::atomic<bool> cancel{false};
        const cleaner::VerifyGroupResult res =
            cleaner::verifyDuplicateGroupExact(lib, groupFiles, {}, cancel);

        QVERIFY(!res.cancelled);
        QVERIFY(!res.verifiedIdentical);
        QVERIFY(res.unreadableOrChangedIds.empty());
    }

    void verifyGroupExactReportsMissingFile()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        constexpr qsizetype kSize = 600 * 1024;
        const QByteArray payload = makePattern(kSize, 'M');
        const QString existingPath = writeBytes(dir, QStringLiteral("vm_exists.bin"), payload);
        const QString missingPath = dir.filePath(QStringLiteral("vm_missing.bin"));
        QVERIFY(!existingPath.isEmpty());

        LocalTestLibrary lib;
        const core::EntryId id1 = lib.addEntry(1, Category::Other, existingPath, kSize, 0, 1000);
        const core::EntryId missingId =
            lib.addEntry(1, Category::Other, missingPath, kSize, 0, 1000);
        const std::vector<core::EntryRow> groupFiles = {lib.entryRow(id1), lib.entryRow(missingId)};

        std::atomic<bool> cancel{false};
        const cleaner::VerifyGroupResult res =
            cleaner::verifyDuplicateGroupExact(lib, groupFiles, {}, cancel);

        QVERIFY(!res.cancelled);
        QVERIFY(!res.verifiedIdentical);
        QCOMPARE(res.unreadableOrChangedIds.size(), std::size_t{1});
        QCOMPARE(res.unreadableOrChangedIds[0], missingId);
    }
};

QTEST_GUILESS_MAIN(TstDuplicateFinder)
#include "tst_duplicatefinder.moc"
