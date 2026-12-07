#include "FakeLibrary.h"
#include "accio/locale/LocaleFormat.h"
#include "accio/ui/DrivesModel.h"
#include "accio/ui/LibraryController.h"
#include "accio/ui/Preferences.h"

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
using ui::DrivesModel;
using ui::LibraryController;
using core::Category;

namespace {

constexpr std::uint64_t kGiB = 1024ull * 1024 * 1024;
constexpr std::uint64_t kMiB = 1024ull * 1024;

core::VolumeInfo volume(const char16_t *root, std::uint32_t serial, const char16_t *label = u"")
{
    core::VolumeInfo info;
    info.rootPath = root;
    info.serial = serial;
    info.label = label;
    return info;
}

ui::DriveChoice drive(const char16_t *root, std::uint32_t serial, const char16_t *label,
                      bool removable, bool included)
{
    ui::DriveChoice choice;
    choice.root.path = std::filesystem::path(root);
    choice.root.volume = volume(root, serial, label);
    choice.removable = removable;
    choice.included = included;
    return choice;
}

struct Env {
    QTemporaryDir dir;
    QSettings settings{dir.filePath(QStringLiteral("s.ini")), QSettings::IniFormat};
    ui::Preferences prefs{settings, ui::Preferences::SystemFacts{}};
    test::FakeLibrary lib;
    std::unique_ptr<core::ILibraryReader> reader = lib.makeReader();
    test::FakeScanner scanner;
    test::FakeScanPlan plan;
    test::FakeDiskSpace disk;
    bool usePlan = true;
    bool useDisk = true;

    std::unique_ptr<LibraryController> controller()
    {
        LibraryController::Services s;
        s.reader = reader.get();
        s.makeWriter = [this] { return lib.makeWriter(); };
        s.scanner = &scanner;
        if (usePlan)
            s.plan = &plan;
        if (useDisk) {
            s.diskSpace = [this](const std::u16string &root, quint64 &total, quint64 &free) {
                return disk(root, total, free);
            };
        }
        return std::make_unique<LibraryController>(s, prefs);
    }

    /// Connected: C:\ (fixed, included, indexed, ids 1) and E:\ (removable, excluded, not indexed).
    /// Unplugged volumes in the index: F:\ (id 2, complete) and B:\ (id 3, scan not finished).
    void seedSample()
    {
        using namespace test::rec;
        plan.driveList = {drive(u"C:\\", 1, u"System", false, true),
                          drive(u"E:\\", 2, u"Usb", true, false)};
        disk.volumes[u"C:\\"] = {kGiB, 256 * kMiB};

        lib.seed(volume(u"C:\\", 1, u"System"),
                 {root(u"C:\\"), file(u"a.jpg", 2, Category::Image, 1024),
                  file(u"b.jpg", 3, Category::Image, 2048), file(u"t.pdf", 4, Category::Document, 1024),
                  folder(u"Dir", 5)});
        lib.seed(volume(u"F:\\", 3, u"Old"),
                 {root(u"F:\\"), file(u"m.mp4", 2, Category::Video, 1536)});
        const core::VolumeId b = lib.beginVolume(volume(u"B:\\", 4, u"Half"));
        const std::vector<core::ScanRecord> records{root(u"B:\\"),
                                                    file(u"x.txt", 2, Category::Document, 1024),
                                                    file(u"y.txt", 3, Category::Document, 1024)};
        lib.appendBatch(b, records);
    }
};

struct InstanceGuard {
    explicit InstanceGuard(LibraryController *c) { LibraryController::setInstance(c); }
    ~InstanceGuard() { LibraryController::setInstance(nullptr); }
};

QVariant roleAt(const DrivesModel &m, int row, int role)
{
    return m.data(m.index(row, 0), role);
}

QStringList rootPaths(const DrivesModel &m)
{
    QStringList out;
    for (int i = 0; i < m.rowCount(); ++i)
        out.append(roleAt(m, i, DrivesModel::RootPathRole).toString());
    return out;
}

} // namespace

class TstDrivesModel : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();

    void rowsAndRoles();
    void roleNamesAreTheDocumentedOnes();
    void diskSpaceIsAskedOncePerReloadAndConnectedDrive();
    void setIncludedCallsThePlanWithoutReset();
    void setIncludedRefusesOtherRowsAndFailures();
    void removeFromLibraryOfAnUnpluggedVolume();
    void removeFromLibraryOfAConnectedDriveKeepsTheRow();
    void removeFromLibraryRefusesRowsWithoutIndex();
    void aDriveBecomesIndexedAfterAScan();
    void pluggingInAnIndexedVolumeMatchesWithoutLetterCase();
    void reloadWithoutChangeSignalsNothing();
    void noPlanShowsIndexedVolumesAsUnplugged();
    void noDiskSpaceFunction();
    void languageChangeUpdatesTextsWithoutReset();
    void noReloadDuringAScan();
    void hasUnpluggedAndUnpluggedLabelTrackChanges();
};

void TstDrivesModel::initTestCase()
{
#ifdef _MSC_VER
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
    _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
#endif
}

void TstDrivesModel::rowsAndRoles()
{
    Env env;
    env.seedSample();
    auto c = env.controller();
    InstanceGuard guard(c.get());
    DrivesModel model;
    QAbstractItemModelTester tester(&model);

    QCOMPARE(model.count(), 4);
    QCOMPARE(model.hasUnplugged(), true);
    QCOMPARE(model.unpluggedLabel(), QStringLiteral("Half (B:)"));
    // Connected drives in plan order, then the unplugged volumes by root path.
    QCOMPARE(rootPaths(model), (QStringList{"C:\\", "E:\\", "B:\\", "F:\\"}));

    // C: connected, fixed, included, indexed, with disk space.
    QCOMPARE(roleAt(model, 0, DrivesModel::LabelRole).toString(), QStringLiteral("System"));
    QCOMPARE(roleAt(model, 0, DrivesModel::ConnectedRole).toBool(), true);
    QCOMPARE(roleAt(model, 0, DrivesModel::RemovableRole).toBool(), false);
    QCOMPARE(roleAt(model, 0, DrivesModel::IncludedRole).toBool(), true);
    QCOMPARE(roleAt(model, 0, DrivesModel::IndexedRole).toBool(), true);
    QCOMPARE(roleAt(model, 0, DrivesModel::VolumeIdRole).toInt(), 1);
    QCOMPARE(roleAt(model, 0, DrivesModel::ScanCompleteRole).toBool(), true);
    QCOMPARE(roleAt(model, 0, DrivesModel::FilesTextRole).toString(), QStringLiteral("3"));
    QCOMPARE(roleAt(model, 0, DrivesModel::IndexedBytesTextRole).toString(),
             QStringLiteral("4.0\u00A0KiB"));
    QCOMPARE(roleAt(model, 0, DrivesModel::TotalTextRole).toString(), QStringLiteral("1.0\u00A0GiB"));
    QCOMPARE(roleAt(model, 0, DrivesModel::FreeTextRole).toString(), QStringLiteral("256\u00A0MiB"));
    QCOMPARE(roleAt(model, 0, DrivesModel::UsedFractionRole).toDouble(), 0.75);

    // E: connected, removable, excluded, not indexed, disk space unknown.
    QCOMPARE(roleAt(model, 1, DrivesModel::LabelRole).toString(), QStringLiteral("Usb"));
    QCOMPARE(roleAt(model, 1, DrivesModel::ConnectedRole).toBool(), true);
    QCOMPARE(roleAt(model, 1, DrivesModel::RemovableRole).toBool(), true);
    QCOMPARE(roleAt(model, 1, DrivesModel::IncludedRole).toBool(), false);
    QCOMPARE(roleAt(model, 1, DrivesModel::IndexedRole).toBool(), false);
    QCOMPARE(roleAt(model, 1, DrivesModel::VolumeIdRole).toInt(), 0);
    QCOMPARE(roleAt(model, 1, DrivesModel::ScanCompleteRole).toBool(), false);
    QCOMPARE(roleAt(model, 1, DrivesModel::FilesTextRole).toString(), QString());
    QCOMPARE(roleAt(model, 1, DrivesModel::IndexedBytesTextRole).toString(), QString());
    QCOMPARE(roleAt(model, 1, DrivesModel::TotalTextRole).toString(), QString());
    QCOMPARE(roleAt(model, 1, DrivesModel::FreeTextRole).toString(), QString());
    QCOMPARE(roleAt(model, 1, DrivesModel::UsedFractionRole).toDouble(), 0.0);

    // B: unplugged, scan not finished.
    QCOMPARE(roleAt(model, 2, DrivesModel::LabelRole).toString(), QStringLiteral("Half"));
    QCOMPARE(roleAt(model, 2, DrivesModel::ConnectedRole).toBool(), false);
    QCOMPARE(roleAt(model, 2, DrivesModel::RemovableRole).toBool(), false);
    QCOMPARE(roleAt(model, 2, DrivesModel::IncludedRole).toBool(), false);
    QCOMPARE(roleAt(model, 2, DrivesModel::IndexedRole).toBool(), true);
    QCOMPARE(roleAt(model, 2, DrivesModel::VolumeIdRole).toInt(), 3);
    QCOMPARE(roleAt(model, 2, DrivesModel::ScanCompleteRole).toBool(), false);
    QCOMPARE(roleAt(model, 2, DrivesModel::FilesTextRole).toString(), QStringLiteral("2"));
    QCOMPARE(roleAt(model, 2, DrivesModel::IndexedBytesTextRole).toString(),
             QStringLiteral("2.0\u00A0KiB"));
    QCOMPARE(roleAt(model, 2, DrivesModel::TotalTextRole).toString(), QString());
    QCOMPARE(roleAt(model, 2, DrivesModel::FreeTextRole).toString(), QString());
    QCOMPARE(roleAt(model, 2, DrivesModel::UsedFractionRole).toDouble(), 0.0);

    // F: unplugged, complete.
    QCOMPARE(roleAt(model, 3, DrivesModel::LabelRole).toString(), QStringLiteral("Old"));
    QCOMPARE(roleAt(model, 3, DrivesModel::ConnectedRole).toBool(), false);
    QCOMPARE(roleAt(model, 3, DrivesModel::IncludedRole).toBool(), false);
    QCOMPARE(roleAt(model, 3, DrivesModel::VolumeIdRole).toInt(), 2);
    QCOMPARE(roleAt(model, 3, DrivesModel::ScanCompleteRole).toBool(), true);
    QCOMPARE(roleAt(model, 3, DrivesModel::FilesTextRole).toString(), QStringLiteral("1"));
    QCOMPARE(roleAt(model, 3, DrivesModel::IndexedBytesTextRole).toString(),
             QStringLiteral("1.5\u00A0KiB"));

    QVERIFY(!model.data(model.index(4, 0), DrivesModel::RootPathRole).isValid());
}

void TstDrivesModel::roleNamesAreTheDocumentedOnes()
{
    Env env;
    auto c = env.controller();
    InstanceGuard guard(c.get());
    DrivesModel model;
    QAbstractItemModelTester tester(&model);

    const QHash<int, QByteArray> names = model.roleNames();
    for (const char *expected :
         {"rootPath", "label", "connected", "removable", "included", "indexed", "volumeId",
          "scanComplete", "filesText", "indexedBytesText", "totalText", "freeText", "usedFraction"}) {
        QVERIFY2(names.values().contains(expected), expected);
    }
}

void TstDrivesModel::diskSpaceIsAskedOncePerReloadAndConnectedDrive()
{
    Env env;
    env.seedSample();
    auto c = env.controller();
    InstanceGuard guard(c.get());
    DrivesModel model;
    QAbstractItemModelTester tester(&model);

    QCOMPARE(env.disk.asked, (std::vector<std::u16string>{u"C:\\", u"E:\\"}));
    for (int pass = 0; pass < 3; ++pass) {
        for (int row = 0; row < model.rowCount(); ++row) {
            roleAt(model, row, DrivesModel::FreeTextRole);
            roleAt(model, row, DrivesModel::UsedFractionRole);
        }
    }
    QCOMPARE(env.disk.asked.size(), std::size_t(2)); // data() never asks

    model.reload();
    QCOMPARE(env.disk.asked.size(), std::size_t(4));
}

void TstDrivesModel::setIncludedCallsThePlanWithoutReset()
{
    Env env;
    env.seedSample();
    auto c = env.controller();
    InstanceGuard guard(c.get());
    DrivesModel model;
    QAbstractItemModelTester tester(&model);
    QSignalSpy resetSpy(&model, &QAbstractItemModel::modelReset);
    QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);

    QVERIFY(model.setIncluded(1, true));
    QVERIFY(env.plan.driveList[1].included);
    QCOMPARE(roleAt(model, 1, DrivesModel::IncludedRole).toBool(), true);
    QCOMPARE(resetSpy.count(), 0);
    QCOMPARE(changed.count(), 1);
    QCOMPARE(changed.at(0).at(0).value<QModelIndex>().row(), 1);
    QCOMPARE(changed.at(0).at(1).value<QModelIndex>().row(), 1);

    QVERIFY(model.setIncluded(0, false));
    QVERIFY(!env.plan.driveList[0].included);
    QCOMPARE(roleAt(model, 0, DrivesModel::IncludedRole).toBool(), false);
    QCOMPARE(resetSpy.count(), 0);
}

void TstDrivesModel::setIncludedRefusesOtherRowsAndFailures()
{
    Env env;
    env.seedSample();
    auto c = env.controller();
    InstanceGuard guard(c.get());
    DrivesModel model;
    QAbstractItemModelTester tester(&model);
    QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);

    QVERIFY(!model.setIncluded(2, true)); // unplugged
    QVERIFY(!model.setIncluded(-1, true));
    QVERIFY(!model.setIncluded(4, true));
    env.plan.saveFails = true;
    QVERIFY(!model.setIncluded(1, true));
    QCOMPARE(roleAt(model, 1, DrivesModel::IncludedRole).toBool(), false);
    QCOMPARE(changed.count(), 0);
}

void TstDrivesModel::removeFromLibraryOfAnUnpluggedVolume()
{
    Env env;
    env.seedSample();
    auto c = env.controller();
    InstanceGuard guard(c.get());
    DrivesModel model;
    QAbstractItemModelTester tester(&model);
    QSignalSpy resetSpy(&model, &QAbstractItemModel::modelReset);
    QSignalSpy countSpy(&model, &DrivesModel::countChanged);

    QVERIFY(model.removeFromLibrary(3)); // F:\ (volume id 2)
    QTRY_COMPARE(model.count(), 3);
    QCOMPARE(rootPaths(model), (QStringList{"C:\\", "E:\\", "B:\\"}));
    QCOMPARE(resetSpy.count(), 1);
    QCOMPARE(countSpy.count(), 1);
    QCOMPARE(env.lib.removeVolumeCalls.load(), 1);
}

void TstDrivesModel::removeFromLibraryOfAConnectedDriveKeepsTheRow()
{
    Env env;
    env.seedSample();
    auto c = env.controller();
    InstanceGuard guard(c.get());
    DrivesModel model;
    QAbstractItemModelTester tester(&model);
    QSignalSpy resetSpy(&model, &QAbstractItemModel::modelReset);

    QVERIFY(model.removeFromLibrary(0)); // C:\ is connected and indexed
    QTRY_VERIFY(!roleAt(model, 0, DrivesModel::IndexedRole).toBool());
    QCOMPARE(model.count(), 4);
    QCOMPARE(roleAt(model, 0, DrivesModel::VolumeIdRole).toInt(), 0);
    QCOMPARE(roleAt(model, 0, DrivesModel::FilesTextRole).toString(), QString());
    QCOMPARE(roleAt(model, 0, DrivesModel::ConnectedRole).toBool(), true);
    QCOMPARE(resetSpy.count(), 0);
}

void TstDrivesModel::removeFromLibraryRefusesRowsWithoutIndex()
{
    Env env;
    env.seedSample();
    auto c = env.controller();
    InstanceGuard guard(c.get());
    DrivesModel model;
    QAbstractItemModelTester tester(&model);

    QVERIFY(!model.removeFromLibrary(1)); // E:\ is not indexed
    QVERIFY(!model.removeFromLibrary(-1));
    QVERIFY(!model.removeFromLibrary(4));
    QCOMPARE(env.lib.removeVolumeCalls.load(), 0);
}

void TstDrivesModel::aDriveBecomesIndexedAfterAScan()
{
    using namespace test::rec;
    Env env;
    env.seedSample();
    auto c = env.controller();
    InstanceGuard guard(c.get());
    DrivesModel model;
    QAbstractItemModelTester tester(&model);
    QSignalSpy resetSpy(&model, &QAbstractItemModel::modelReset);
    QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);

    env.lib.seed(volume(u"E:\\", 2, u"Usb"),
                 {root(u"E:\\", 60), file(u"p.png", 61, Category::Image, 4096, 0, 0, 60)});
    emit c->volumesChanged();

    QCOMPARE(resetSpy.count(), 0);
    QCOMPARE(changed.count(), 1);
    QCOMPARE(changed.at(0).at(0).value<QModelIndex>().row(), 1);
    QCOMPARE(roleAt(model, 1, DrivesModel::IndexedRole).toBool(), true);
    QCOMPARE(roleAt(model, 1, DrivesModel::FilesTextRole).toString(), QStringLiteral("1"));
    QVERIFY(roleAt(model, 1, DrivesModel::VolumeIdRole).toInt() > 0);
    QCOMPARE(model.count(), 4);
}

void TstDrivesModel::pluggingInAnIndexedVolumeMatchesWithoutLetterCase()
{
    Env env;
    env.seedSample();
    auto c = env.controller();
    InstanceGuard guard(c.get());
    DrivesModel model;
    QAbstractItemModelTester tester(&model);
    QSignalSpy resetSpy(&model, &QAbstractItemModel::modelReset);
    QSignalSpy countSpy(&model, &DrivesModel::countChanged);

    // The old F:\ (serial 3) is plugged in again, now reported as "f:\".
    env.plan.driveList.push_back(drive(u"f:\\", 3, u"Old", true, true));
    model.reload();

    QCOMPARE(resetSpy.count(), 1);
    QCOMPARE(countSpy.count(), 0); // the unplugged F row became the connected row: same count
    QCOMPARE(model.count(), 4);
    QCOMPARE(rootPaths(model), (QStringList{"C:\\", "E:\\", "f:\\", "B:\\"}));
    QCOMPARE(roleAt(model, 2, DrivesModel::ConnectedRole).toBool(), true);
    QCOMPARE(roleAt(model, 2, DrivesModel::IndexedRole).toBool(), true);
    QCOMPARE(roleAt(model, 2, DrivesModel::VolumeIdRole).toInt(), 2);
    QCOMPARE(roleAt(model, 2, DrivesModel::RemovableRole).toBool(), true);

    // A drive with the same letter but another serial is a different volume.
    env.plan.driveList.push_back(drive(u"B:\\", 99, u"Other", false, true));
    model.reload();
    QCOMPARE(model.count(), 5);
    const int connectedB = rootPaths(model).indexOf(QStringLiteral("B:\\"));
    QVERIFY(connectedB >= 0);
    QCOMPARE(roleAt(model, 3, DrivesModel::RootPathRole).toString(), QStringLiteral("B:\\"));
    QCOMPARE(roleAt(model, 3, DrivesModel::ConnectedRole).toBool(), true);
    QCOMPARE(roleAt(model, 3, DrivesModel::IndexedRole).toBool(), false);
    QCOMPARE(roleAt(model, 4, DrivesModel::RootPathRole).toString(), QStringLiteral("B:\\"));
    QCOMPARE(roleAt(model, 4, DrivesModel::ConnectedRole).toBool(), false);
    QCOMPARE(roleAt(model, 4, DrivesModel::IndexedRole).toBool(), true);
}

void TstDrivesModel::reloadWithoutChangeSignalsNothing()
{
    Env env;
    env.seedSample();
    auto c = env.controller();
    InstanceGuard guard(c.get());
    DrivesModel model;
    QAbstractItemModelTester tester(&model);
    QSignalSpy resetSpy(&model, &QAbstractItemModel::modelReset);
    QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);

    model.reload();
    c->refreshLibrary();
    emit c->volumesChanged();
    QCOMPARE(resetSpy.count(), 0);
    QCOMPARE(changed.count(), 0);
}

void TstDrivesModel::noPlanShowsIndexedVolumesAsUnplugged()
{
    Env env;
    env.seedSample();
    env.usePlan = false;
    auto c = env.controller();
    InstanceGuard guard(c.get());
    DrivesModel model;
    QAbstractItemModelTester tester(&model);

    QCOMPARE(rootPaths(model), (QStringList{"B:\\", "C:\\", "F:\\"}));
    for (int row = 0; row < 3; ++row) {
        QCOMPARE(roleAt(model, row, DrivesModel::ConnectedRole).toBool(), false);
        QCOMPARE(roleAt(model, row, DrivesModel::IncludedRole).toBool(), false);
        QCOMPARE(roleAt(model, row, DrivesModel::IndexedRole).toBool(), true);
        QCOMPARE(roleAt(model, row, DrivesModel::FreeTextRole).toString(), QString());
    }
    QVERIFY(!model.setIncluded(0, true));
    QVERIFY(env.disk.asked.empty());
}

void TstDrivesModel::noDiskSpaceFunction()
{
    Env env;
    env.seedSample();
    env.useDisk = false;
    auto c = env.controller();
    InstanceGuard guard(c.get());
    DrivesModel model;
    QAbstractItemModelTester tester(&model);

    QCOMPARE(model.count(), 4);
    for (int row = 0; row < 4; ++row) {
        QCOMPARE(roleAt(model, row, DrivesModel::TotalTextRole).toString(), QString());
        QCOMPARE(roleAt(model, row, DrivesModel::FreeTextRole).toString(), QString());
        QCOMPARE(roleAt(model, row, DrivesModel::UsedFractionRole).toDouble(), 0.0);
    }
    QCOMPARE(roleAt(model, 0, DrivesModel::FilesTextRole).toString(), QStringLiteral("3"));
}

void TstDrivesModel::languageChangeUpdatesTextsWithoutReset()
{
    Env env;
    env.seedSample();
    auto c = env.controller();
    InstanceGuard guard(c.get());
    DrivesModel model;
    QAbstractItemModelTester tester(&model);
    QSignalSpy resetSpy(&model, &QAbstractItemModel::modelReset);
    QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);

    env.prefs.setLanguage(QStringLiteral("fa"));
    QCOMPARE(resetSpy.count(), 0);
    QCOMPARE(changed.count(), 1);
    QCOMPARE(changed.at(0).at(0).value<QModelIndex>().row(), 0);
    QCOMPARE(changed.at(0).at(1).value<QModelIndex>().row(), 3);
    QCOMPARE(roleAt(model, 0, DrivesModel::FilesTextRole).toString(), QStringLiteral("\u06F3"));
    QCOMPARE(roleAt(model, 0, DrivesModel::FreeTextRole).toString(),
             locale::formatSize(qint64(256 * kMiB), locale::Language::Persian));
    QCOMPARE(roleAt(model, 1, DrivesModel::FilesTextRole).toString(), QString());
}

void TstDrivesModel::noReloadDuringAScan()
{
    using namespace test::rec;
    Env env;
    env.seedSample();
    env.scanner.batches = {{root(u"C:\\"), file(u"n.txt", 10, Category::Document)},
                           {file(u"o.txt", 11, Category::Document)}};
    env.scanner.allowedBatches = 1;
    auto c = env.controller();
    InstanceGuard guard(c.get());
    DrivesModel model;
    QAbstractItemModelTester tester(&model);
    const std::size_t askedBefore = env.disk.asked.size();

    c->startScan(); // scans C:\ only, E:\ is excluded
    QTRY_COMPARE(env.scanner.batchesDelivered.load(), 1);
    QVERIFY(c->scanning());
    c->refreshLibrary();
    QCOMPARE(env.disk.asked.size(), askedBefore);

    env.scanner.allowedBatches = INT_MAX;
    QTRY_VERIFY(!c->scanning());
    QVERIFY(env.disk.asked.size() > askedBefore); // reloaded after the scan
    QTRY_COMPARE(roleAt(model, 0, DrivesModel::FilesTextRole).toString(), QStringLiteral("2"));
    QCOMPARE(roleAt(model, 0, DrivesModel::ScanCompleteRole).toBool(), true);
}

void TstDrivesModel::hasUnpluggedAndUnpluggedLabelTrackChanges()
{
    using namespace test::rec;
    Env env;
    env.plan.driveList = {drive(u"C:\\", 1, u"System", false, true)};
    env.lib.seed(volume(u"C:\\", 1, u"System"),
                 {root(u"C:\\"), file(u"a.jpg", 2, Category::Image, 1024)});
    auto c = env.controller();
    InstanceGuard guard(c.get());
    DrivesModel model;
    QAbstractItemModelTester tester(&model);
    QSignalSpy countSpy(&model, &DrivesModel::countChanged);

    QCOMPARE(model.hasUnplugged(), false);
    QCOMPARE(model.unpluggedLabel(), QString());

    // An unplugged drive with a label appears.
    env.lib.seed(volume(u"E:\\", 2, u"Backup 4TB"),
                 {root(u"E:\\"), file(u"b.pdf", 2, Category::Document, 512)});
    model.reload();
    QCOMPARE(model.hasUnplugged(), true);
    QCOMPARE(model.unpluggedLabel(), QStringLiteral("Backup 4TB (E:)"));
    QCOMPARE(countSpy.count(), 1);

    // Plugging E:\ in keeps count() == 2, but hasUnplugged flips to false and notifies.
    env.plan.driveList.push_back(drive(u"E:\\", 2, u"Backup 4TB", true, true));
    model.reload();
    QCOMPARE(model.count(), 2);
    QCOMPARE(model.hasUnplugged(), false);
    QCOMPARE(model.unpluggedLabel(), QString());
    QCOMPARE(countSpy.count(), 2);

    // Unplugged drive without a volume label falls back to short root ("F:").
    env.lib.seed(volume(u"F:\\", 3, u""),
                 {root(u"F:\\"), file(u"c.txt", 2, Category::Document, 128)});
    model.reload();
    QCOMPARE(model.hasUnplugged(), true);
    QCOMPARE(model.unpluggedLabel(), QStringLiteral("F:"));
    QCOMPARE(countSpy.count(), 3);
}

QTEST_GUILESS_MAIN(TstDrivesModel)
#include "tst_drivesmodel.moc"
