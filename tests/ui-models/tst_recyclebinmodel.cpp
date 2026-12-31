#include "FakeLibrary.h"
#include "accio/ui/LibraryController.h"
#include "accio/ui/Preferences.h"
#include "accio/ui/RecycleBinModel.h"

#include <QAbstractItemModelTester>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
#include <memory>
#include <vector>

using namespace accio;
using ui::LibraryController;
using ui::RecycleBinModel;

namespace {

struct FakeRecycleEnv {
    QTemporaryDir dir;
    QSettings settings{dir.filePath(QStringLiteral("s.ini")), QSettings::IniFormat};
    ui::Preferences prefs{settings, ui::Preferences::SystemFacts{}};
    test::FakeLibrary lib;
    std::unique_ptr<core::ILibraryReader> reader = lib.makeReader();
    std::vector<LibraryController::RecycleBinEntryInfo> items;
    LibraryController::RecycleBinStatus emptyStatus = LibraryController::RecycleBinStatus::Ok;
    QStringList destExistsPaths;
    int restoreCalls = 0;
    int deleteCalls = 0;
    int emptyCalls = 0;

    FakeRecycleEnv()
    {
        items = {
            {QStringLiteral("C:\\bin\\1"), QStringLiteral("photo.jpg"),
             QStringLiteral("D:\\Photos"), QStringLiteral("D:\\Photos\\photo.jpg"),
             2048, 1700000300000LL, false},
            {QStringLiteral("C:\\bin\\2"), QStringLiteral("alpha.txt"),
             QStringLiteral("C:\\Docs"), QStringLiteral("C:\\Docs\\alpha.txt"),
             512, 1700000100000LL, false},
            {QStringLiteral("C:\\bin\\3"), QStringLiteral("movie.mp4"),
             QStringLiteral("D:\\Videos"), QStringLiteral("D:\\Videos\\movie.mp4"),
             10240, 1700000200000LL, false},
            {QStringLiteral("C:\\bin\\4"), QStringLiteral("OldFolder"),
             QStringLiteral("C:\\Temp"), QStringLiteral("C:\\Temp\\OldFolder"),
             0, 1700000050000LL, true},
        };
    }

    LibraryController::Services services()
    {
        LibraryController::Services s;
        s.reader = reader.get();
        s.makeWriter = [this] { return lib.makeWriter(); };
        s.queryRecycleBin = [this] {
            qint64 bytes = 0;
            for (const auto &it : items)
                bytes += it.sizeBytes;
            return LibraryController::RecycleBinSummaryInfo{qint64(items.size()), bytes, true};
        };
        s.listRecycleBinItems = [this](const std::atomic_bool *, bool *ok) {
            if (ok)
                *ok = true;
            return items;
        };
        s.restoreRecycleBinItems = [this](const QStringList &paths,
                                          const std::function<void(int, int)> &onProgress,
                                          const std::atomic_bool *) {
            ++restoreCalls;
            LibraryController::RecycleBinBatchOutcome out;
            int p = 0;
            for (const QString &path : paths) {
                LibraryController::RecycleBinOpItemOutcome r;
                r.binPath = path;
                if (destExistsPaths.contains(path)) {
                    r.status = LibraryController::RecycleBinStatus::DestExists;
                } else {
                    r.status = LibraryController::RecycleBinStatus::Ok;
                    items.erase(std::remove_if(items.begin(), items.end(),
                                               [&path](const auto &e) { return e.binPath == path; }),
                                items.end());
                }
                out.items.push_back(std::move(r));
                if (onProgress)
                    onProgress(++p, int(paths.size()));
            }
            return out;
        };
        s.deleteRecycleBinItemsPermanently = [this](const QStringList &paths,
                                                    const std::function<void(int, int)> &onProgress,
                                                    const std::atomic_bool *) {
            ++deleteCalls;
            LibraryController::RecycleBinBatchOutcome out;
            int p = 0;
            for (const QString &path : paths) {
                items.erase(std::remove_if(items.begin(), items.end(),
                                           [&path](const auto &e) { return e.binPath == path; }),
                            items.end());
                out.items.push_back({path, LibraryController::RecycleBinStatus::Ok, 0});
                if (onProgress)
                    onProgress(++p, int(paths.size()));
            }
            return out;
        };
        s.emptyRecycleBin = [this] {
            ++emptyCalls;
            if (emptyStatus == LibraryController::RecycleBinStatus::Ok)
                items.clear();
            return emptyStatus;
        };
        return s;
    }
};

} // namespace

class TstRecycleBinModel : public QObject
{
    Q_OBJECT

private slots:
    void loadsRolesAndSummary();
    void filterAndSort();
    void selectionAndPreview();
    void restoreSingleWithDestExistsAndRestoreAll();
    void deletePermanentAndEmpty();
    void languageSwitchUpdatesText();
};

void TstRecycleBinModel::loadsRolesAndSummary()
{
    FakeRecycleEnv env;
    LibraryController ctrl(env.services(), env.prefs);
    LibraryController::setInstance(&ctrl);

    RecycleBinModel model;
    QAbstractItemModelTester tester(&model);

    QSignalSpy loadingSpy(&model, &RecycleBinModel::loadingChanged);
    model.refresh();
    QTRY_VERIFY(!model.loading());
    QCOMPARE(model.count(), 4);
    QCOMPARE(model.totalCount(), 4);

    // Default sort is newest deleted first: photo.jpg (300), movie.mp4 (200), alpha.txt (100), OldFolder (050).
    QCOMPARE(model.data(model.index(0), RecycleBinModel::NameRole).toString(), QStringLiteral("photo.jpg"));
    QCOMPARE(model.data(model.index(0), RecycleBinModel::CategoryKeyRole).toString(), QStringLiteral("image"));
    QCOMPARE(model.data(model.index(0), RecycleBinModel::OriginalFolderRole).toString(), QStringLiteral("D:\\Photos"));
    QCOMPARE(model.data(model.index(3), RecycleBinModel::IsFolderRole).toBool(), true);
    QCOMPARE(model.data(model.index(3), RecycleBinModel::CategoryKeyRole).toString(), QStringLiteral("folder"));
    QCOMPARE(model.data(model.index(3), RecycleBinModel::SizeTextRole).toString(), QString());

    QTRY_COMPARE(ctrl.recycleBinCount(), qint64(4));
    LibraryController::setInstance(nullptr);
}

void TstRecycleBinModel::filterAndSort()
{
    FakeRecycleEnv env;
    LibraryController ctrl(env.services(), env.prefs);
    LibraryController::setInstance(&ctrl);

    RecycleBinModel model;
    model.refresh();
    QTRY_VERIFY(!model.loading());

    model.setSortKey(QStringLiteral("size"));
    QCOMPARE(model.data(model.index(0), RecycleBinModel::NameRole).toString(), QStringLiteral("movie.mp4"));

    model.setSortKey(QStringLiteral("name"));
    QCOMPARE(model.data(model.index(0), RecycleBinModel::NameRole).toString(), QStringLiteral("alpha.txt"));

    model.setFilterQuery(QStringLiteral("Videos"));
    QCOMPARE(model.count(), 1);
    QCOMPARE(model.data(model.index(0), RecycleBinModel::NameRole).toString(), QStringLiteral("movie.mp4"));

    model.setFilterQuery(QString());
    QCOMPARE(model.count(), 4);
    LibraryController::setInstance(nullptr);
}

void TstRecycleBinModel::selectionAndPreview()
{
    FakeRecycleEnv env;
    LibraryController ctrl(env.services(), env.prefs);
    LibraryController::setInstance(&ctrl);

    RecycleBinModel model;
    model.refresh();
    QTRY_VERIFY(!model.loading());

    model.toggleSelected(QStringLiteral("C:\\bin\\1"));
    QCOMPARE(model.selectedCount(), 1);
    QVERIFY(!model.allSelected());

    model.selectRange(1, 2);
    QCOMPARE(model.selectedCount(), 3);

    const QVariantMap preview = model.previewInfo(model.selectedBinPaths());
    QCOMPARE(preview.value(QStringLiteral("count")).toInt(), 3);
    QCOMPARE(preview.value(QStringLiteral("previewItems")).toList().size(), 3);

    model.selectAll();
    QCOMPARE(model.selectedCount(), 4);
    QVERIFY(model.allSelected());

    model.clearSelection();
    QCOMPARE(model.selectedCount(), 0);
    QVERIFY(!model.allSelected());
    LibraryController::setInstance(nullptr);
}

void TstRecycleBinModel::restoreSingleWithDestExistsAndRestoreAll()
{
    FakeRecycleEnv env;
    env.destExistsPaths = {QStringLiteral("C:\\bin\\2")};
    LibraryController ctrl(env.services(), env.prefs);
    LibraryController::setInstance(&ctrl);

    RecycleBinModel model;
    model.refresh();
    QTRY_VERIFY(!model.loading());

    QSignalSpy doneSpy(&model, &RecycleBinModel::operationFinished);
    QVERIFY(model.restoreItems({QStringLiteral("C:\\bin\\1"), QStringLiteral("C:\\bin\\2")}));
    QTRY_COMPARE(doneSpy.count(), 1);
    const QVariantMap r1 = doneSpy.takeFirst().at(0).toMap();
    QCOMPARE(r1.value(QStringLiteral("succeededCount")).toInt(), 1);
    QCOMPARE(r1.value(QStringLiteral("destExistsCount")).toInt(), 1);
    QCOMPARE(model.totalCount(), 3);

    env.destExistsPaths.clear();
    QVERIFY(model.restoreAll());
    QTRY_COMPARE(doneSpy.count(), 1);
    const QVariantMap r2 = doneSpy.takeFirst().at(0).toMap();
    QCOMPARE(r2.value(QStringLiteral("succeededCount")).toInt(), 3);
    QCOMPARE(model.totalCount(), 0);
    QTRY_COMPARE(ctrl.recycleBinCount(), qint64(0));
    LibraryController::setInstance(nullptr);
}

void TstRecycleBinModel::deletePermanentAndEmpty()
{
    FakeRecycleEnv env;
    LibraryController ctrl(env.services(), env.prefs);
    LibraryController::setInstance(&ctrl);

    RecycleBinModel model;
    model.refresh();
    QTRY_VERIFY(!model.loading());

    QSignalSpy doneSpy(&model, &RecycleBinModel::operationFinished);
    model.toggleSelected(QStringLiteral("C:\\bin\\3"));
    QVERIFY(model.deleteSelectedPermanently());
    QTRY_COMPARE(doneSpy.count(), 1);
    QCOMPARE(model.totalCount(), 3);
    QCOMPARE(env.deleteCalls, 1);

    QVERIFY(model.emptyRecycleBin());
    QTRY_COMPARE(doneSpy.count(), 2);
    QCOMPARE(model.totalCount(), 0);
    QCOMPARE(env.emptyCalls, 1);
    QTRY_COMPARE(ctrl.recycleBinCount(), qint64(0));
    LibraryController::setInstance(nullptr);
}

void TstRecycleBinModel::languageSwitchUpdatesText()
{
    FakeRecycleEnv env;
    LibraryController ctrl(env.services(), env.prefs);
    LibraryController::setInstance(&ctrl);

    RecycleBinModel model;
    model.refresh();
    QTRY_VERIFY(!model.loading());

    const QString enCount = model.totalCountText();
    env.prefs.setLanguage(QStringLiteral("fa"));
    const QString faCount = model.totalCountText();
    QVERIFY(enCount != faCount);
    QCOMPARE(enCount, QStringLiteral("4"));
    QCOMPARE(faCount, QStringLiteral("۴"));
    LibraryController::setInstance(nullptr);
}

QTEST_MAIN(TstRecycleBinModel)
#include "tst_recyclebinmodel.moc"
