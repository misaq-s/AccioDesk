#include "FakeLibrary.h"
#include "accio/ui/LibraryController.h"
#include "accio/ui/Preferences.h"
#include "accio/ui/RecentFilesModel.h"

#include <QAbstractItemModelTester>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <climits>
#include <memory>

#ifdef _MSC_VER
#include <crtdbg.h>
#endif

using namespace accio;
using core::Category;
using ui::LibraryController;
using ui::RecentFilesModel;

namespace {

core::VolumeInfo volume(const char16_t *root, std::uint32_t serial, const char16_t *label = u"")
{
    core::VolumeInfo info;
    info.rootPath = root;
    info.serial = serial;
    info.label = label;
    return info;
}

struct Env {
    QTemporaryDir dir;
    QSettings settings{dir.filePath(QStringLiteral("s.ini")), QSettings::IniFormat};
    ui::Preferences prefs{settings, ui::Preferences::SystemFacts{}};
    test::FakeLibrary lib;
    std::unique_ptr<core::ILibraryReader> reader = lib.makeReader();
    test::FakeScanner scanner;
    test::AllowAllPolicy policy;
    test::FakeScanPlan plan;
    bool usePlan = false;
    qint64 clockMs = 1731504600000; // 2024-11-13 13:30 UTC

    std::unique_ptr<LibraryController> controller()
    {
        LibraryController::Services s;
        s.nowMs = [this] { return clockMs; };
        s.reader = reader.get();
        s.makeWriter = [this] { return lib.makeWriter(); };
        s.scanner = &scanner;
        if (usePlan) {
            s.plan = &plan;
        } else {
            s.policy = &policy;
            s.roots = {ui::ScanRoot{std::filesystem::path(u"D:\\"), volume(u"D:\\", 1, u"Data")}};
        }
        return std::make_unique<LibraryController>(s, prefs);
    }
};

struct InstanceGuard {
    explicit InstanceGuard(LibraryController *c) { LibraryController::setInstance(c); }
    ~InstanceGuard() { LibraryController::setInstance(nullptr); }
};

} // namespace

class TstRecentFilesModel : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();

    void emptyLibrary();
    void capsAtSixNewestWithinThirtyDaysAndResolvesRoles();
    void reloadsAfterScanAndOnVolumesOrLanguageChange();
};

void TstRecentFilesModel::initTestCase()
{
#ifdef _MSC_VER
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
    _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
#endif
}

void TstRecentFilesModel::emptyLibrary()
{
    Env env;
    auto c = env.controller();
    InstanceGuard guard(c.get());
    RecentFilesModel model;
    QAbstractItemModelTester tester(&model);

    QCOMPARE(model.count(), 0);
    QCOMPARE(model.rowCount(), 0);
    QCOMPARE(model.entryIdAt(0), qint64(0));
    QCOMPARE(model.entryIdAt(-1), qint64(0));
    QVERIFY(!model.data(model.index(0, 0), RecentFilesModel::NameRole).isValid());

    const QHash<int, QByteArray> names = model.roleNames();
    for (const char *expected : {"entryId", "name", "folderName", "categoryKey", "thumbKey",
                                 "driveConnected", "driveLabel"}) {
        QVERIFY2(names.values().contains(expected), expected);
    }
}

void TstRecentFilesModel::capsAtSixNewestWithinThirtyDaysAndResolvesRoles()
{
    using namespace test::rec;
    constexpr qint64 kThirtyDays = 30LL * 24 * 3600 * 1000;
    Env env;
    const qint64 now = env.clockMs;
    env.usePlan = true;
    const core::VolumeInfo vD = volume(u"D:\\", 1, u"Data");
    const core::VolumeInfo vE = volume(u"E:\\", 2, u"Backup 4TB");
    ui::DriveChoice choiceD;
    choiceD.root = {std::filesystem::path(u"D:\\"), vD};
    choiceD.included = true;
    env.plan.driveList = {choiceD};

    // 8 recent files + 1 too old + 1 folder across connected D:\ and unplugged E:\.
    env.lib.seed(vD,
                 {root(u"D:\\", 1),
                  folder(u"Work", 2, 1),
                  folder(u"Finance", 3, 2),
                  file(u"old.txt", 4, Category::Document, 10, now - kThirtyDays - 1, 0, 1),
                  file(u"r1_edge.jpg", 5, Category::Image, 100, now - kThirtyDays, 0, 1),
                  file(u"r2.mp4", 6, Category::Video, 200, now - 6000, 0, 1),
                  file(u"r3.mp3", 7, Category::Audio, 300, now - 5000, 0, 3),
                  file(u"r4_cloud.jpg", 8, Category::Image, 400, now - 4000, core::EntryFlags::OnlineOnly, 3),
                  file(u"r5.pdf", 9, Category::Document, 500, now - 3000, 0, 3),
                  file(u"r6.zip", 10, Category::Archive, 600, now - 2000, 0, 1)});
    env.lib.seed(vE,
                 {root(u"E:\\", 1),
                  folder(u"Talks", 2, 1),
                  file(u"r7_unplugged.jpg", 3, Category::Image, 700, now - 1000, 0, 2),
                  file(u"r8_root.txt", 4, Category::Document, 800, now, 0, 1)});

    auto c = env.controller();
    InstanceGuard guard(c.get());
    RecentFilesModel model;
    QAbstractItemModelTester tester(&model);

    QCOMPARE(model.count(), 6);
    QCOMPARE(model.rowCount(), 6);

    const auto role = [&](int row, int r) { return model.data(model.index(row, 0), r); };
    // Row 0: r8_root.txt on unplugged E:\ root
    QCOMPARE(role(0, RecentFilesModel::NameRole).toString(), QStringLiteral("r8_root.txt"));
    QCOMPARE(role(0, RecentFilesModel::FolderNameRole).toString(), QStringLiteral("E:\\"));
    QCOMPARE(role(0, RecentFilesModel::CategoryKeyRole).toString(), QStringLiteral("document"));
    QCOMPARE(role(0, RecentFilesModel::ThumbKeyRole).toString(), QString());
    QCOMPARE(role(0, RecentFilesModel::DriveConnectedRole).toBool(), false);
    QCOMPARE(role(0, RecentFilesModel::DriveLabelRole).toString(), QStringLiteral("Backup 4TB (E:)"));
    QCOMPARE(model.entryIdAt(0), role(0, RecentFilesModel::EntryIdRole).toLongLong());

    // Row 1: r7_unplugged.jpg in E:\Talks
    QCOMPARE(role(1, RecentFilesModel::NameRole).toString(), QStringLiteral("r7_unplugged.jpg"));
    QCOMPARE(role(1, RecentFilesModel::FolderNameRole).toString(), QStringLiteral("Talks"));
    QCOMPARE(role(1, RecentFilesModel::CategoryKeyRole).toString(), QStringLiteral("image"));
    QCOMPARE(role(1, RecentFilesModel::ThumbKeyRole).toString(),
             QStringLiteral("%1/%2/700").arg(model.entryIdAt(1)).arg(now - 1000));
    QCOMPARE(role(1, RecentFilesModel::DriveConnectedRole).toBool(), false);

    // Row 2: r6.zip on D:\ root
    QCOMPARE(role(2, RecentFilesModel::NameRole).toString(), QStringLiteral("r6.zip"));
    QCOMPARE(role(2, RecentFilesModel::FolderNameRole).toString(), QStringLiteral("D:\\"));
    QCOMPARE(role(2, RecentFilesModel::DriveConnectedRole).toBool(), true);
    QCOMPARE(role(2, RecentFilesModel::DriveLabelRole).toString(), QStringLiteral("Data (D:)"));

    // Row 3: r5.pdf in D:\Work\Finance (leaf folder is "Finance")
    QCOMPARE(role(3, RecentFilesModel::NameRole).toString(), QStringLiteral("r5.pdf"));
    QCOMPARE(role(3, RecentFilesModel::FolderNameRole).toString(), QStringLiteral("Finance"));

    // Row 4: r4_cloud.jpg (OnlineOnly -> empty thumbKey)
    QCOMPARE(role(4, RecentFilesModel::NameRole).toString(), QStringLiteral("r4_cloud.jpg"));
    QCOMPARE(role(4, RecentFilesModel::ThumbKeyRole).toString(), QString());

    // Row 5: r3.mp3
    QCOMPARE(role(5, RecentFilesModel::NameRole).toString(), QStringLiteral("r3.mp3"));
    QCOMPARE(model.entryIdAt(6), qint64(0));
}

void TstRecentFilesModel::reloadsAfterScanAndOnVolumesOrLanguageChange()
{
    using namespace test::rec;
    Env env;
    const qint64 now = env.clockMs;
    env.scanner.batches = {
        {root(u"D:\\", 1), file(u"first.jpg", 2, Category::Image, 100, now - 1000)},
        {file(u"second.pdf", 3, Category::Document, 200, now)}};
    env.scanner.allowedBatches = 1;
    auto c = env.controller();
    InstanceGuard guard(c.get());
    RecentFilesModel model;
    QAbstractItemModelTester tester(&model);
    QSignalSpy resetSpy(&model, &QAbstractItemModel::modelReset);
    QSignalSpy countSpy(&model, &RecentFilesModel::countChanged);

    c->startScan();
    QTRY_COMPARE(env.scanner.batchesDelivered.load(), 1);
    c->refreshLibrary(); // emits countsChanged while scanning -> ignored by RecentFilesModel
    QCOMPARE(model.count(), 0);
    QCOMPARE(resetSpy.count(), 0);

    env.scanner.allowedBatches = INT_MAX;
    QTRY_VERIFY(!c->scanning());
    QCOMPARE(model.count(), 2);
    QCOMPARE(model.data(model.index(0, 0), RecentFilesModel::NameRole).toString(),
             QStringLiteral("second.pdf"));
    QCOMPARE(model.data(model.index(1, 0), RecentFilesModel::NameRole).toString(),
             QStringLiteral("first.jpg"));
    QVERIFY(countSpy.count() >= 1);

    const int resetsBefore = int(resetSpy.count());
    env.prefs.setLanguage(QStringLiteral("fa"));
    QCOMPARE(resetSpy.count(), resetsBefore + 1);
}

QTEST_GUILESS_MAIN(TstRecentFilesModel)
#include "tst_recentfilesmodel.moc"
