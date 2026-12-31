#include "FakeLibrary.h"
#include "accio/locale/LocaleFormat.h"
#include "accio/ui/FileListModel.h"
#include "accio/ui/LibraryController.h"
#include "accio/ui/Preferences.h"
#include "accio/ui/SearchModel.h"
#include "accio/ui/SelectionModel.h"

#include <QAbstractListModel>
#include <QDir>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QVariantList>

#include <memory>
#include <vector>

#ifdef _MSC_VER
#include <crtdbg.h>
#endif

using namespace accio;
using core::Category;
using ui::FileListModel;
using ui::LibraryController;
using ui::SearchModel;
using ui::SelectionModel;

namespace {

core::VolumeInfo volume(const std::u16string &root, std::uint32_t serial)
{
    core::VolumeInfo info;
    info.rootPath = root;
    info.serial = serial;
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
    qint64 fixedNowMs = 1'700'000'000'000;

    std::u16string rootPath16() const
    {
        return QDir::toNativeSeparators(dir.path()).toStdU16String();
    }

    std::unique_ptr<LibraryController> controller()
    {
        LibraryController::Services s;
        s.reader = reader.get();
        s.makeWriter = [this] { return lib.makeWriter(); };
        s.makeReader = [this] { return lib.makeReader(); };
        s.scanner = &scanner;
        s.policy = &policy;
        s.nowMs = [this] { return fixedNowMs; };
        const std::u16string root16 = rootPath16();
        s.roots = {ui::ScanRoot{std::filesystem::path(root16), volume(root16, 1)}};
        return std::make_unique<LibraryController>(s, prefs);
    }

    void seed(const std::vector<core::ScanRecord> &records)
    {
        const std::u16string root16 = rootPath16();
        std::vector<core::ScanRecord> all{test::rec::root(root16)};
        all.insert(all.end(), records.begin(), records.end());
        lib.seed(volume(root16, 1), all);
    }
};

struct InstanceGuard {
    explicit InstanceGuard(LibraryController *c) { LibraryController::setInstance(c); }
    ~InstanceGuard() { LibraryController::setInstance(nullptr); }
};

struct TestRow {
    qint64 id = 0;
    qint64 sizeBytes = 0;
    QString categoryKey;
    bool onlineOnly = false;
    bool driveConnected = true;
};

class TestListModel : public QAbstractListModel
{
public:
    enum Role {
        EntryIdRole = Qt::UserRole + 1,
        SizeBytesRole,
        CategoryKeyRole,
        OnlineOnlyRole,
        DriveConnectedRole
    };

    explicit TestListModel(QObject *parent = nullptr) : QAbstractListModel(parent) {}

    void setRows(std::vector<TestRow> newRows)
    {
        beginResetModel();
        rows = std::move(newRows);
        endResetModel();
    }

    void setDriveConnected(int row, bool connected)
    {
        if (row < 0 || row >= int(rows.size()))
            return;
        rows[std::size_t(row)].driveConnected = connected;
        const QModelIndex idx = index(row, 0);
        emit dataChanged(idx, idx, {DriveConnectedRole});
    }

    int rowCount(const QModelIndex &parent = QModelIndex()) const override
    {
        return parent.isValid() ? 0 : int(rows.size());
    }

    QVariant data(const QModelIndex &idx, int role) const override
    {
        if (!idx.isValid() || idx.column() != 0 || idx.row() < 0 || idx.row() >= int(rows.size()))
            return {};
        const TestRow &r = rows[std::size_t(idx.row())];
        switch (role) {
        case EntryIdRole:
            return r.id;
        case SizeBytesRole:
            return r.sizeBytes;
        case CategoryKeyRole:
            return r.categoryKey;
        case OnlineOnlyRole:
            return r.onlineOnly;
        case DriveConnectedRole:
            return r.driveConnected;
        default:
            return {};
        }
    }

    QHash<int, QByteArray> roleNames() const override
    {
        return {{EntryIdRole, "entryId"},
                {SizeBytesRole, "sizeBytes"},
                {CategoryKeyRole, "categoryKey"},
                {OnlineOnlyRole, "onlineOnly"},
                {DriveConnectedRole, "driveConnected"}};
    }

private:
    std::vector<TestRow> rows;
};

} // namespace

class TstSelectionModel : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();

    void singleToggleAndRangeSelection();
    void selectAllOnFileListModelUsesCounts();
    void selectAllAndDeleteOnDuplicatesOrSearch();
    void onlineOnlyAndFolderAndOfflineDisabledReasons();
    void entriesRemovedPrunesSelectionAndKeepsRest();
    void selectIdsSelectsExactSubset();
};

void TstSelectionModel::initTestCase()
{
#ifdef _MSC_VER
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
    _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
#endif
}

void TstSelectionModel::singleToggleAndRangeSelection()
{
    Env env;
    QVERIFY(env.dir.isValid());
    auto controller = env.controller();
    InstanceGuard guard(controller.get());

    TestListModel list;
    list.setRows({
        {10, 100, QStringLiteral("image"), false, true},
        {20, 200, QStringLiteral("image"), false, true},
        {30, 300, QStringLiteral("document"), false, true},
        {40, 400, QStringLiteral("video"), false, true},
    });

    SelectionModel sel;
    sel.setSourceModel(&list);
    QCOMPARE(sel.count(), 0);
    QCOMPARE(sel.allSelected(), false);
    const int initialRev = sel.revision();

    sel.selectOnly(1);
    QCOMPARE(sel.count(), 1);
    QVERIFY(sel.isSelected(20));
    QVERIFY(!sel.isSelected(10));
    QCOMPARE(sel.totalSizeText(), locale::formatSize(200, locale::Language::English));
    QVERIFY(sel.revision() > initialRev);

    sel.selectRangeTo(3);
    QCOMPARE(sel.count(), 3);
    QVERIFY(sel.isSelected(20));
    QVERIFY(sel.isSelected(30));
    QVERIFY(sel.isSelected(40));
    QVERIFY(!sel.isSelected(10));
    QCOMPARE(sel.totalSizeText(), locale::formatSize(900, locale::Language::English));
    QCOMPARE(sel.selectedIds(), (QVariantList{qint64(20), qint64(30), qint64(40)}));

    sel.toggleRow(2);
    QCOMPARE(sel.count(), 2);
    QVERIFY(!sel.isSelected(30));
    QCOMPARE(sel.totalSizeText(), locale::formatSize(600, locale::Language::English));

    sel.toggleRow(0);
    QCOMPARE(sel.count(), 3);
    QVERIFY(sel.isSelected(10));
    QCOMPARE(sel.totalSizeText(), locale::formatSize(700, locale::Language::English));

    sel.clear();
    QCOMPARE(sel.count(), 0);
    QCOMPARE(sel.totalSizeText(), locale::formatSize(0, locale::Language::English));

    // When anchor is cleared (-1), selectRangeTo uses the target row as its own anchor.
    sel.selectRangeTo(2);
    QCOMPARE(sel.count(), 1);
    QVERIFY(sel.isSelected(30));
}

void TstSelectionModel::selectAllOnFileListModelUsesCounts()
{
    Env env;
    QVERIFY(env.dir.isValid());
    const qint64 recentTs = env.fixedNowMs - 1000;
    const qint64 oldTs = env.fixedNowMs - qint64(60) * 24 * 3600 * 1000;
    env.seed({
        test::rec::file(u"a.jpg", 2, Category::Image, 1000, oldTs),
        test::rec::file(u"b.jpg", 3, Category::Image, 2000, recentTs),
        test::rec::file(u"c.txt", 4, Category::Document, 4000, oldTs),
        test::rec::folder(u"sub", 5),
    });

    auto controller = env.controller();
    InstanceGuard guard(controller.get());

    FileListModel fileModel;
    fileModel.setViewKey(QStringLiteral("all"));
    QCOMPARE(fileModel.rowCount(), 3);
    QVERIFY(fileModel.roleNames().values().contains("sizeBytes"));

    SelectionModel sel;
    sel.setSourceModel(&fileModel);

    sel.selectAll();
    QCOMPARE(sel.allSelected(), true);
    QCOMPARE(sel.count(), 3);
    QCOMPARE(sel.totalSizeText(), locale::formatSize(7000, locale::Language::English));
    const qint64 firstId = fileModel.entryIdAt(0);
    const qint64 firstSize =
        fileModel.data(fileModel.index(0, 0), FileListModel::SizeBytesRole).toLongLong();
    QVERIFY(firstId > 0);
    QVERIFY(firstSize > 0);
    QVERIFY(sel.isSelected(firstId));

    sel.toggleRow(0);
    QCOMPARE(sel.allSelected(), true);
    QCOMPARE(sel.count(), 2);
    QVERIFY(!sel.isSelected(firstId));
    QCOMPARE(sel.totalSizeText(), locale::formatSize(7000 - firstSize, locale::Language::English));
    const QVariantList remaining = sel.selectedIds();
    QCOMPARE(remaining.size(), 2);
    QVERIFY(!remaining.contains(firstId));

    // Toggle back on.
    sel.toggleRow(0);
    QCOMPARE(sel.count(), 3);
    QVERIFY(sel.isSelected(firstId));
    QCOMPARE(sel.totalSizeText(), locale::formatSize(7000, locale::Language::English));

    // Category view uses that category's counts.
    fileModel.setViewKey(QStringLiteral("image"));
    sel.selectAll();
    QCOMPARE(sel.allSelected(), true);
    QCOMPARE(sel.count(), 2);
    QCOMPARE(sel.totalSizeText(), locale::formatSize(3000, locale::Language::English));

    // "recent" must NOT use library counts; it selects rows directly.
    fileModel.setViewKey(QStringLiteral("recent"));
    QCOMPARE(fileModel.rowCount(), 1);
    sel.selectAll();
    QCOMPARE(sel.allSelected(), false);
    QCOMPARE(sel.count(), 1);
    QCOMPARE(sel.totalSizeText(), locale::formatSize(2000, locale::Language::English));
}

void TstSelectionModel::selectAllAndDeleteOnDuplicatesOrSearch()
{
    Env env;
    QVERIFY(env.dir.isValid());
    env.lib.matchKeyFn = [](const std::u16string &s) { return s; };
    env.seed({
        test::rec::file(u"report_1.jpg", 2, Category::Image, 1500, 1000),
        test::rec::file(u"report_2.jpg", 3, Category::Image, 2500, 2000),
        test::rec::file(u"report_3.txt", 4, Category::Document, 3000, 3000),
    });

    auto controller = env.controller();
    InstanceGuard guard(controller.get());

    SearchModel searchModel;
    QVERIFY(searchModel.roleNames().values().contains("sizeBytes"));
    searchModel.setQuery(QStringLiteral("report"));
    QTRY_VERIFY(!searchModel.busy() && searchModel.count() == 3);

    QCOMPARE(searchModel.data(searchModel.index(0, 0), SearchModel::SizeBytesRole).toLongLong(),
             qint64(1500));

    SelectionModel sel;
    sel.setSourceModel(&searchModel);
    sel.selectAll();
    QCOMPARE(sel.allSelected(), false);
    QCOMPARE(sel.count(), 3);
    QCOMPARE(sel.totalSizeText(), locale::formatSize(7000, locale::Language::English));

    const int searchesBefore = env.lib.searchEntered.load();
    const qint64 removedId = searchModel.entryIdAt(1);
    const qint64 removedSize =
        searchModel.data(searchModel.index(1, 0), SearchModel::SizeBytesRole).toLongLong();
    QCOMPARE(removedSize, qint64(2500));

    QSignalSpy searchResultSpy(&searchModel, &SearchModel::resultChanged);
    emit controller->entriesRemoved({removedId});

    // In-place prune on SearchModel: no new search started.
    QCOMPARE(searchModel.count(), 2);
    QCOMPARE(env.lib.searchEntered.load(), searchesBefore);
    QCOMPARE(searchResultSpy.count(), 1);
    QCOMPARE(searchModel.matchCountText(QStringLiteral("image")),
             locale::formatCount(1, locale::Language::English));

    // SelectionModel pruned only the deleted row and kept the rest.
    QCOMPARE(sel.count(), 2);
    QVERIFY(!sel.isSelected(removedId));
    QCOMPARE(sel.totalSizeText(), locale::formatSize(4500, locale::Language::English));
}

void TstSelectionModel::onlineOnlyAndFolderAndOfflineDisabledReasons()
{
    Env env;
    QVERIFY(env.dir.isValid());
    auto controller = env.controller();
    InstanceGuard guard(controller.get());

    TestListModel list;
    list.setRows({
        {1, 1024, QStringLiteral("image"), false, true},   // local connected file
        {2, 2048, QStringLiteral("image"), true, true},    // online-only cloud file
        {3, 0, QStringLiteral("folder"), false, true},     // folder
        {4, 4096, QStringLiteral("document"), false, false} // offline drive file
    });

    SelectionModel sel;
    sel.setSourceModel(&list);

    // 0 selected.
    QCOMPARE(sel.canOpen(), false);
    QCOMPARE(sel.openDisabledReason(), QStringLiteral("Select a file or folder to open."));
    QCOMPARE(sel.canShowInFolder(), false);
    QCOMPARE(sel.showInFolderDisabledReason(),
             QStringLiteral("Select a single item to show in folder."));
    QCOMPARE(sel.canCopyFiles(), false);
    QCOMPARE(sel.copyFilesDisabledReason(), QStringLiteral("Select at least one file."));
    QCOMPARE(sel.canDelete(), false);
    QCOMPARE(sel.deleteDisabledReason(), QStringLiteral("Select at least one file."));

    // Single connected local file.
    sel.selectOnly(0);
    QCOMPARE(sel.canOpen(), true);
    QCOMPARE(sel.openDisabledReason(), QString());
    QCOMPARE(sel.canShowInFolder(), true);
    QCOMPARE(sel.canCopyFiles(), true);
    QCOMPARE(sel.canDelete(), true);
    QCOMPARE(sel.hasOffline(), false);
    QCOMPARE(sel.hasOnlineOnly(), false);
    QCOMPARE(sel.hasFolders(), false);

    // Online-only file reports flag and size.
    sel.selectOnly(1);
    QCOMPARE(sel.hasOnlineOnly(), true);
    QCOMPARE(sel.onlineOnlySizeText(), locale::formatSize(2048, locale::Language::English));
    QCOMPARE(sel.canDelete(), true);

    // Multiple files selected.
    sel.toggleRow(0);
    QCOMPARE(sel.count(), 2);
    QCOMPARE(sel.canOpen(), false);
    QCOMPARE(sel.openDisabledReason(), QStringLiteral("Select a single item to open."));
    QCOMPARE(sel.canShowInFolder(), false);
    QCOMPARE(sel.showInFolderDisabledReason(),
             QStringLiteral("Select a single item to show in folder."));
    QCOMPARE(sel.canCopyFiles(), true);
    QCOMPARE(sel.canDelete(), true);

    // Folder selected.
    sel.selectOnly(2);
    QCOMPARE(sel.hasFolders(), true);
    QCOMPARE(sel.canOpen(), true);
    QCOMPARE(sel.canShowInFolder(), true);
    QCOMPARE(sel.canCopyFiles(), false);
    QCOMPARE(sel.copyFilesDisabledReason(),
             QStringLiteral("Copying folders to clipboard is not available yet \u2014 use Copy path."));
    QCOMPARE(sel.canDelete(), false);
    QCOMPARE(sel.deleteDisabledReason(),
             QStringLiteral("Folder deletion is not available yet \u2014 use Show in folder."));

    // Offline drive file selected.
    sel.selectOnly(3);
    QCOMPARE(sel.hasOffline(), true);
    QCOMPARE(sel.canOpen(), false);
    QCOMPARE(sel.openDisabledReason(), QStringLiteral("Connect the drive to open this item."));
    QCOMPARE(sel.canShowInFolder(), false);
    QCOMPARE(sel.showInFolderDisabledReason(),
             QStringLiteral("Connect the drive to view this folder."));
    QCOMPARE(sel.canCopyFiles(), false);
    QCOMPARE(sel.copyFilesDisabledReason(),
             QStringLiteral("Connect the drive to copy selected files."));
    QCOMPARE(sel.canDelete(), false);
    QCOMPARE(sel.deleteDisabledReason(),
             QStringLiteral("Connect the drive to delete selected files."));

    // volumesChanged refreshes driveConnected metadata.
    sel.selectOnly(0);
    QCOMPARE(sel.hasOffline(), false);
    list.setDriveConnected(0, false);
    emit controller->volumesChanged();
    QCOMPARE(sel.hasOffline(), true);
    QCOMPARE(sel.canDelete(), false);
}

void TstSelectionModel::entriesRemovedPrunesSelectionAndKeepsRest()
{
    Env env;
    QVERIFY(env.dir.isValid());
    auto controller = env.controller();
    InstanceGuard guard(controller.get());

    TestListModel list;
    list.setRows({
        {101, 500, QStringLiteral("image"), false, true},
        {102, 600, QStringLiteral("image"), true, true},
        {103, 700, QStringLiteral("document"), false, true},
    });

    SelectionModel sel;
    sel.setSourceModel(&list);
    sel.selectAll();
    QCOMPARE(sel.count(), 3);
    QCOMPARE(sel.hasOnlineOnly(), true);

    QSignalSpy selSpy(&sel, &SelectionModel::selectionChanged);
    // Unrelated ID does not trigger a change.
    emit controller->entriesRemoved({qint64(999)});
    QCOMPARE(selSpy.count(), 0);
    QCOMPARE(sel.count(), 3);

    // Removing the online-only entry updates count, size, and onlineOnly flag.
    emit controller->entriesRemoved({qint64(102)});
    QCOMPARE(selSpy.count(), 1);
    QCOMPARE(sel.count(), 2);
    QVERIFY(sel.isSelected(101));
    QVERIFY(!sel.isSelected(102));
    QVERIFY(sel.isSelected(103));
    QCOMPARE(sel.hasOnlineOnly(), false);
    QCOMPARE(sel.totalSizeText(), locale::formatSize(1200, locale::Language::English));
}

void TstSelectionModel::selectIdsSelectsExactSubset()
{
    Env env;
    QVERIFY(env.dir.isValid());
    auto controller = env.controller();
    InstanceGuard guard(controller.get());

    TestListModel list;
    list.setRows({
        {11, 100, QStringLiteral("image"), false, true},
        {22, 200, QStringLiteral("image"), false, true},
        {33, 300, QStringLiteral("image"), false, true},
        {44, 400, QStringLiteral("image"), false, true},
    });

    SelectionModel sel;
    sel.setSourceModel(&list);
    sel.selectIds({qint64(44), qint64(22), qint64(22), qint64(0), qint64(-5), qint64(999)});

    QCOMPARE(sel.count(), 2);
    QCOMPARE(sel.selectedIds(), (QVariantList{qint64(22), qint64(44)}));
    QCOMPARE(sel.totalSizeText(), locale::formatSize(600, locale::Language::English));
    QVERIFY(sel.isSelected(22));
    QVERIFY(sel.isSelected(44));
    QVERIFY(!sel.isSelected(11));
    QVERIFY(!sel.isSelected(33));

    sel.selectIds({});
    QCOMPARE(sel.count(), 0);
}

QTEST_GUILESS_MAIN(TstSelectionModel)
#include "tst_selectionmodel.moc"
