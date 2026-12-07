#include "accio/classify/CategoryRules.h"
#include "accio/index/IndexStore.h"
#include "accio/watch/ChangeCoalescer.h"
#include "accio/watch/DirectoryWatcherWin.h"
#include "accio/watch/UsnJournalSync.h"

#include <QDir>
#include <QElapsedTimer>
#include <QTemporaryDir>
#include <QTest>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

using namespace accio;
namespace fs = std::filesystem;

namespace {

class AllowAllPolicy final : public core::IScopePolicy
{
public:
    core::SkipReason skipReason(const std::filesystem::path &) const override
    {
        return core::SkipReason::None;
    }
};

void writeFile(const fs::path &p, const std::string &content)
{
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

class RecordingSink final : public core::IChangeSink
{
public:
    void onEvents(std::span<const core::RawFsEvent> events) override
    {
        std::lock_guard lock(mutex);
        raw.insert(raw.end(), events.begin(), events.end());
    }
    void onOverflow(core::VolumeId volume) override
    {
        std::lock_guard lock(mutex);
        overflows.push_back(volume);
    }
    void onWatchError(core::VolumeId volume, std::uint32_t err) override
    {
        std::lock_guard lock(mutex);
        errors.emplace_back(volume, err);
    }

    bool hasEvents()
    {
        std::lock_guard lock(mutex);
        return !raw.empty() || !errors.empty() || !overflows.empty();
    }

    std::vector<core::RawFsEvent> takeEvents()
    {
        std::lock_guard lock(mutex);
        std::vector<core::RawFsEvent> out = std::move(raw);
        raw.clear();
        return out;
    }

    std::mutex mutex;
    std::vector<core::RawFsEvent> raw;
    std::vector<core::VolumeId> overflows;
    std::vector<std::pair<core::VolumeId, std::uint32_t>> errors;
};

} // namespace

class TstWatchWin : public QObject
{
    Q_OBJECT

private slots:
    void liveWatcherAndResolvePathsMatchDisk();
    void usnAnchorAndInvalidAnchorFallback();
    void folderMtimeCatchUpHandlesAddsAndDeletes();
};

void TstWatchWin::liveWatcherAndResolvePathsMatchDisk()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const fs::path root(QDir::toNativeSeparators(temp.path()).toStdWString());
    const fs::path sub = root / L"Photos";
    writeFile(sub / L"initial.jpg", "abc");

    const QString dbFile = temp.filePath(QStringLiteral("live.db"));
    auto store = index::IndexStore::open(dbFile);
    QVERIFY(store);
    auto reader = index::IndexStore::openReader(dbFile);
    QVERIFY(reader);

    watch::UsnJournalSync sync(&classify::categoryForFileName);
    AllowAllPolicy policy;

    // Seed root + initial folder & file via resolvePaths? Better: beginVolume + empty, or seed root.
    // Let's seed via FolderMtime or simple ScanRecord root using UsnJournalSync::queryAnchor.
    // Wait: temp dir is a subfolder on D:, let's use root as volume rootPath for watcher test.
    const core::VolumeInfo volInfo{root.u16string(), u"Test", 12345};
    const core::VolumeId volId = store->beginVolume(volInfo);
    QVERIFY(volId != 0);

    // Seed Root record with real FileId via computeFolderMtimeCatchUp or direct open?
    // Even cleaner: resolvePaths uses root's real FileId, so let's seed root + initial items via
    // a quick FolderStamp + resolvePaths! Wait: IndexStore needs a Root row for findFileIdByPath.
    // Use UsnJournalSync on drive root OR seed Root row using real fid from Win32?
    // Wait: let's test DirectoryWatcherWin directly against `root` and verify events + resolvePaths!
    RecordingSink sink;
    watch::DirectoryWatcherWin watcher(sink);
    const std::array<std::pair<core::VolumeId, fs::path>, 1> watched{{{volId, root}}};
    watcher.setWatchedVolumes(watched);
    QTest::qWait(80);

    // 1. Create a file, rename .tmp -> .jpg, create subfolder + file, delete initial.jpg
    writeFile(sub / L"dl.tmp", "123456");
    std::error_code ec;
    fs::rename(sub / L"dl.tmp", sub / L"final.jpg", ec);
    QVERIFY(!ec);
    writeFile(root / L"NewDir" / L"clip.mp4", "video");
    fs::remove(sub / L"initial.jpg", ec);
    QVERIFY(!ec);

    QTRY_VERIFY_WITH_TIMEOUT(sink.hasEvents(), 3000);
    if (!sink.errors.empty()) {
        qWarning("Watcher errors: vol=%d err=%u", int(sink.errors[0].first), sink.errors[0].second);
    }
    QVERIFY(sink.errors.empty());
    // Give watcher a brief settle window and drain all events
    QTest::qWait(150);
    std::vector<core::RawFsEvent> allEvents;
    for (int i = 0; i < 5; ++i) {
        auto ev = sink.takeEvents();
        allEvents.insert(allEvents.end(), ev.begin(), ev.end());
        if (allEvents.size() >= 4)
            break;
        QTest::qWait(40);
    }
    QVERIFY(!allEvents.empty());
    QVERIFY(sink.errors.empty());

    watch::ChangeCoalescer coalescer;
    std::unordered_map<core::VolumeId, fs::path> rootMap{{volId, root}};
    coalescer.push(allEvents, rootMap, &policy);
    const auto batches = coalescer.takePending();
    QVERIFY(!batches.empty());

    std::vector<std::u16string> retryPaths;
    std::atomic<bool> cancel{false};
    const core::IndexDelta delta = sync.resolvePaths(
        volId, root, batches[0].changedRelPaths, batches[0].removedRelPaths, policy,
        [&](std::span<const std::u16string> segs) { return store->findFileIdByPath(volId, segs); },
        retryPaths, cancel);

    QVERIFY(retryPaths.empty());
    bool sawFinalJpg = false;
    bool sawClipMp4 = false;
    for (const core::ScanRecord &r : delta.upserts) {
        if (r.name == u"final.jpg" && r.category == core::Category::Image && r.size == 6)
            sawFinalJpg = true;
        if (r.name == u"clip.mp4" && r.category == core::Category::Video && r.size == 5)
            sawClipMp4 = true;
    }
    QVERIFY(sawFinalJpg);
    QVERIFY(sawClipMp4);

    watcher.stop();
}

void TstWatchWin::usnAnchorAndInvalidAnchorFallback()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const fs::path root(QDir::toNativeSeparators(temp.path()).toStdWString());
    const fs::path driveRoot = root.root_path();

    watch::UsnJournalSync sync(&classify::categoryForFileName);
    const auto anchor = sync.queryAnchor(driveRoot);
    QVERIFY(anchor.has_value());
    QVERIFY(anchor->journalId != 0);
    QVERIFY(anchor->lastUsn > 0);

    AllowAllPolicy policy;
    std::atomic<bool> cancel{false};

    // Wrong journalId -> NeedsFullRescan
    const auto wrongId =
        sync.computeCatchUp(1, driveRoot, {anchor->journalId + 1, anchor->lastUsn}, policy, cancel);
    QCOMPARE(wrongId.status, core::CatchUpStatus::NeedsFullRescan);

    // lastUsn beyond NextUsn -> NeedsFullRescan
    const auto beyond =
        sync.computeCatchUp(1, driveRoot, {anchor->journalId, anchor->lastUsn + 1000000}, policy, cancel);
    QCOMPARE(beyond.status, core::CatchUpStatus::NeedsFullRescan);

    // Exact current NextUsn -> UpToDate (unless OS touched the drive in the last millisecond,
    // in which case AppliedDelta is also valid).
    const auto exact = sync.computeCatchUp(1, driveRoot, *anchor, policy, cancel);
    QVERIFY(exact.status == core::CatchUpStatus::UpToDate
            || exact.status == core::CatchUpStatus::AppliedDelta);
}

void TstWatchWin::folderMtimeCatchUpHandlesAddsAndDeletes()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const fs::path root(QDir::toNativeSeparators(temp.path()).toStdWString());
    const fs::path docs = root / L"Docs";
    writeFile(docs / L"keep.txt", "123");
    writeFile(docs / L"remove.txt", "4567");

    // Seed initial state into IndexStore using a dummy volume scan via computeFolderMtimeCatchUp
    // with Root mtime = -1 so it enumerates `root` and `Docs`!
    const QString dbFile = temp.filePath(QStringLiteral("exfat.db"));
    auto store = index::IndexStore::open(dbFile);
    QVERIFY(store);
    auto reader = index::IndexStore::openReader(dbFile);
    QVERIFY(reader);

    const core::VolumeInfo volInfo{root.u16string(), u"ExFatSim", 777};
    const core::VolumeId volId = store->beginVolume(volInfo);
    QVERIFY(volId != 0);

    // Seed a Root record with stale mtime (-1)
    core::ScanRecord rootRec;
    rootRec.name = root.u16string();
    rootRec.category = core::Category::Folder;
    rootRec.flags = core::EntryFlags::Root;
    rootRec.mtimeMs = -1;
    // Use unique fid=1 for root? No, computeFolderMtimeCatchUp uses folderStamps from DB and reads
    // children's real fids; let's just verify folderMtimeCatchUp picks up new & deleted files when
    // stamp mtime differs from disk!
    // Read root's real fid via find or list:
    watch::UsnJournalSync sync(&classify::categoryForFileName);
    AllowAllPolicy policy;
    std::atomic<bool> cancel{false};

    // First pass: stamp for root with stale mtime -> discovers Docs, keep.txt, remove.txt
    const core::FolderStamp rootStamp{core::FileId{{1}}, -1, u""};
    const std::array<core::FolderStamp, 1> initStamps{rootStamp};
    const auto pass1 = sync.computeFolderMtimeCatchUp(volId, root, initStamps, policy, cancel);
    QCOMPARE(pass1.status, core::CatchUpStatus::AppliedDelta);

    rootRec.fid = rootStamp.fid;
    QVERIFY(store->appendBatch(volId, std::array<core::ScanRecord, 1>{rootRec}));
    QVERIFY(store->finishVolume(volId));
    QVERIFY(store->applyDelta(pass1.delta).ok);
    QCOMPARE(reader->counts().count(core::Category::Document), qint64(2));

    // Modify Docs folder on disk while "offline": delete remove.txt, add fresh.jpg
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    std::error_code ec;
    fs::remove(docs / L"remove.txt", ec);
    QVERIFY(!ec);
    writeFile(docs / L"fresh.jpg", "jpeg");

    const auto stamps = reader->folderStamps(volId);
    QVERIFY(stamps.size() >= 2);
    const auto pass2 = sync.computeFolderMtimeCatchUp(volId, root, stamps, policy, cancel);
    QCOMPARE(pass2.status, core::CatchUpStatus::AppliedDelta);
    QVERIFY(store->applyDelta(pass2.delta).ok);

    QCOMPARE(reader->counts().count(core::Category::Document), qint64(1));
    QCOMPARE(reader->counts().count(core::Category::Image), qint64(1));
}

QTEST_GUILESS_MAIN(TstWatchWin)
#include "tst_watchwin.moc"
