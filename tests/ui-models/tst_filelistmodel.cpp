#include "FakeLibrary.h"
#include "accio/locale/LocaleFormat.h"
#include "accio/ui/FileListModel.h"
#include "accio/ui/LibraryController.h"
#include "accio/ui/Preferences.h"

#include <QAbstractItemModelTester>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include <algorithm>
#include <memory>
#include <numeric>
#include <random>

#ifdef _MSC_VER
#include <crtdbg.h>
#endif

using namespace accio;
using ui::FileListModel;
using ui::LibraryController;
using core::Category;

namespace {

core::VolumeInfo volume(const char16_t *root, std::uint32_t serial)
{
    core::VolumeInfo info;
    info.rootPath = root;
    info.serial = serial;
    return info;
}

std::u16string imageName(int i)
{
    const QString s = QStringLiteral("img%1.jpg").arg(i, 4, 10, QLatin1Char('0'));
    return std::u16string(reinterpret_cast<const char16_t *>(s.utf16()), size_t(s.size()));
}

// Root record plus `count` images named img0000.jpg ... in name order.
std::vector<core::ScanRecord> images(int count, std::uint64_t firstFid = 100, const char16_t *rootPath = u"D:\\")
{
    std::vector<core::ScanRecord> out{test::rec::root(rootPath)};
    for (int i = 0; i < count; ++i)
        out.push_back(test::rec::file(imageName(i), firstFid + std::uint64_t(i), Category::Image));
    return out;
}

struct Env {
    QTemporaryDir dir;
    QSettings settings{dir.filePath(QStringLiteral("s.ini")), QSettings::IniFormat};
    ui::Preferences prefs{settings, ui::Preferences::SystemFacts{}};
    test::FakeLibrary lib;
    std::unique_ptr<core::ILibraryReader> reader = lib.makeReader();
    test::FakeScanner scanner;
    test::AllowAllPolicy policy;
    qint64 clockMs = 1731504600000; // 2024-11-13 13:30 UTC

    std::unique_ptr<LibraryController> controller(const char16_t *rootPath = u"D:\\",
                                                  std::uint32_t serial = 1)
    {
        LibraryController::Services s;
        s.nowMs = [this] { return clockMs; };
        s.reader = reader.get();
        s.makeWriter = [this] { return lib.makeWriter(); };
        s.scanner = &scanner;
        s.policy = &policy;
        s.roots = {ui::ScanRoot{std::filesystem::path(rootPath), volume(rootPath, serial)}};
        return std::make_unique<LibraryController>(s, prefs);
    }
};

struct InstanceGuard {
    explicit InstanceGuard(LibraryController *c) { LibraryController::setInstance(c); }
    ~InstanceGuard() { LibraryController::setInstance(nullptr); }
};

QString nameAt(const FileListModel &m, int row)
{
    return m.data(m.index(row, 0), FileListModel::NameRole).toString();
}

} // namespace

class TstFileListModel : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();

    void emptyKeyShowsNothing();
    void keysShowTheRightEntries();
    void rolesOfARow();
    void thousandRowsInRandomOrder();
    void atMostEightPagesAreKept();
    void growthInsertsRows();
    void shrinkRemovesRows();
    void reloadIsThrottledWhileScanning();
    void unknownKeyBehavesAsEmpty();
    void entryIdAtOutOfRange();
    void languageChangeUpdatesTexts();

    void everySortOrderGivesTheExpectedOrder();
    void changingTheOrderResetsOnceAndKeepsTheKey();
    void recentUsesTheClockAndIncludesTheBoundary();
    void defaultOrderPerKey();
    void recentReloadsWhenTheFileCountChanges();
    void thumbKeyOnlyForOnlineImages();

    void shortPagesAreRetriedUntilTheViewIsReady();
    void driveConnectedAndLabelRoles();
    void dateSectionClassifiesRelativeToNow();
    void libraryMutatedRefreshesMatchingCategoryOnly();
    void folderViewShowsFoldersWithoutSizeOrProgram();
};

void TstFileListModel::initTestCase()
{
#ifdef _MSC_VER
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
    _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
#endif
}

void TstFileListModel::emptyKeyShowsNothing()
{
    Env env;
    env.lib.seed(volume(u"D:\\", 1), images(3));
    auto c = env.controller();
    InstanceGuard guard(c.get());
    FileListModel model;
    QAbstractItemModelTester tester(&model);
    QCOMPARE(model.rowCount(), 0);
    QCOMPARE(model.count(), 0);
    QCOMPARE(model.viewKey(), QString());
    QCOMPARE(model.countText(), QStringLiteral("0"));
}

void TstFileListModel::keysShowTheRightEntries()
{
    using namespace test::rec;
    Env env;
    env.lib.seed(volume(u"D:\\", 1),
                 {root(u"D:\\"), file(u"b.jpg", 2, Category::Image), file(u"a.png", 3, Category::Image),
                  file(u"m.mp4", 4, Category::Video), file(u"s.mp3", 5, Category::Audio),
                  file(u"t.pdf", 6, Category::Document), file(u"z.zip", 7, Category::Archive),
                  file(u"x.bin", 8, Category::Other), folder(u"Dir", 9)});
    auto c = env.controller();
    InstanceGuard guard(c.get());
    FileListModel model;
    QAbstractItemModelTester tester(&model);
    QSignalSpy keySpy(&model, &FileListModel::viewKeyChanged);
    QSignalSpy countSpy(&model, &FileListModel::countChanged);

    auto names = [&] {
        QStringList out;
        for (int i = 0; i < model.rowCount(); ++i)
            out << nameAt(model, i);
        return out;
    };
    const QList<std::pair<QString, QStringList>> expected{
        {"all", {"a.png", "b.jpg", "m.mp4", "s.mp3", "t.pdf", "x.bin", "z.zip"}},
        {"image", {"a.png", "b.jpg"}},
        {"video", {"m.mp4"}},
        {"audio", {"s.mp3"}},
        {"document", {"t.pdf"}},
        {"archive", {"z.zip"}},
        {"other", {"x.bin"}}};
    int changes = 0;
    for (const auto &[key, list] : expected) {
        model.setViewKey(key);
        ++changes;
        QCOMPARE(model.viewKey(), key);
        QCOMPARE(names(), list);
        QCOMPARE(model.count(), int(list.size()));
    }
    QCOMPARE(keySpy.count(), changes);
    QCOMPARE(countSpy.count(), changes);
    model.setViewKey(QStringLiteral("other"));
    QCOMPARE(keySpy.count(), changes); // same key: nothing
}

void TstFileListModel::rolesOfARow()
{
    using namespace test::rec;
    const qint64 mtime = 1731504600000; // 2024-11-13 13:30 UTC
    Env env;
    env.lib.seed(volume(u"D:\\", 1),
                 {root(u"D:\\"),
                  file(u"setup.exe", 2, Category::Other, 1572864, mtime),
                  file(u"zcloud.jpg", 3, Category::Image, 0, 0, core::EntryFlags::OnlineOnly)});
    auto c = env.controller();
    InstanceGuard guard(c.get());
    FileListModel model;
    QAbstractItemModelTester tester(&model);
    model.setViewKey(QStringLiteral("all"));
    QCOMPARE(model.rowCount(), 2);

    const QModelIndex setup = model.index(0, 0);
    QCOMPARE(model.data(setup, Qt::DisplayRole).toString(), QStringLiteral("setup.exe"));
    QCOMPARE(model.data(setup, FileListModel::NameRole).toString(), QStringLiteral("setup.exe"));
    QVERIFY(model.data(setup, FileListModel::EntryIdRole).toLongLong() > 0);
    QCOMPARE(model.data(setup, FileListModel::SizeTextRole).toString(), QStringLiteral("1.5 MiB"));
    QCOMPARE(model.data(setup, FileListModel::DateTextRole).toString(),
             QStringLiteral("2024-11-13 13:30"));
    QCOMPARE(model.data(setup, FileListModel::CategoryKeyRole).toString(), QStringLiteral("other"));
    QVERIFY(model.data(setup, FileListModel::ProgramRole).toBool());
    QVERIFY(!model.data(setup, FileListModel::OnlineOnlyRole).toBool());

    const QModelIndex cloud = model.index(1, 0);
    QCOMPARE(model.data(cloud, FileListModel::CategoryKeyRole).toString(), QStringLiteral("image"));
    QVERIFY(!model.data(cloud, FileListModel::ProgramRole).toBool());
    QVERIFY(model.data(cloud, FileListModel::OnlineOnlyRole).toBool());

    const QHash<int, QByteArray> names = model.roleNames();
    QCOMPARE(names.value(FileListModel::EntryIdRole), QByteArray("entryId"));
    QCOMPARE(names.value(FileListModel::OnlineOnlyRole), QByteArray("onlineOnly"));
    QCOMPARE(names.value(FileListModel::DriveConnectedRole), QByteArray("driveConnected"));
    QCOMPARE(names.value(FileListModel::DriveLabelRole), QByteArray("driveLabel"));
    QCOMPARE(names.value(FileListModel::DateSectionRole), QByteArray("dateSection"));

    env.prefs.setLanguage(QStringLiteral("fa"));
    QCOMPARE(model.data(setup, FileListModel::SizeTextRole).toString(),
             locale::formatSize(1572864, locale::Language::Persian));
    QCOMPARE(model.data(setup, FileListModel::DateTextRole).toString(),
             locale::formatDateTime(mtime, locale::Language::Persian, QTimeZone::UTC));
    QVERIFY(model.data(setup, FileListModel::DateTextRole).toString().contains(QChar(0x06F1)));
}

void TstFileListModel::thousandRowsInRandomOrder()
{
    Env env;
    env.lib.seed(volume(u"D:\\", 1), images(1000));
    auto c = env.controller();
    InstanceGuard guard(c.get());
    FileListModel model;
    QAbstractItemModelTester tester(&model);
    model.setViewKey(QStringLiteral("image"));
    QCOMPARE(model.rowCount(), 1000);
    QCOMPARE(model.countText(), QStringLiteral("1,000"));

    std::vector<int> order(1000);
    std::iota(order.begin(), order.end(), 0);
    std::mt19937 rng(12345);
    std::shuffle(order.begin(), order.end(), rng);
    for (int row : order)
        QCOMPARE(nameAt(model, row), QStringLiteral("img%1.jpg").arg(row, 4, 10, QLatin1Char('0')));
}

void TstFileListModel::atMostEightPagesAreKept()
{
    Env env;
    env.lib.seed(volume(u"D:\\", 1), images(1300));
    auto c = env.controller();
    InstanceGuard guard(c.get());
    FileListModel model;
    model.setViewKey(QStringLiteral("image"));
    env.lib.rowsCalls = 0;

    for (int page = 0; page < 8; ++page)
        nameAt(model, page * 128);
    QCOMPARE(env.lib.rowsCalls.load(), 8);
    nameAt(model, 5); // page 0 again: cached, and now the most recently used
    QCOMPARE(env.lib.rowsCalls.load(), 8);

    nameAt(model, 8 * 128); // page 8: evicts page 1, the least recently used
    QCOMPARE(env.lib.rowsCalls.load(), 9);
    nameAt(model, 3); // page 0 still cached
    QCOMPARE(env.lib.rowsCalls.load(), 9);
    nameAt(model, 128); // page 1 was dropped: loaded again
    QCOMPARE(env.lib.rowsCalls.load(), 10);
    const auto firsts = env.lib.rowsFirstArguments();
    QCOMPARE(firsts.back(), std::int64_t(128));

    // Reading 9 pages in order, then the first again, loads the first again.
    Env env2;
    env2.lib.seed(volume(u"D:\\", 1), images(1300));
    auto c2 = env2.controller();
    InstanceGuard guard2(c2.get());
    FileListModel model2;
    model2.setViewKey(QStringLiteral("image"));
    env2.lib.rowsCalls = 0;
    for (int page = 0; page < 9; ++page)
        nameAt(model2, page * 128);
    nameAt(model2, 0);
    QCOMPARE(env2.lib.rowsCalls.load(), 10);
}

void TstFileListModel::growthInsertsRows()
{
    Env env;
    env.lib.seed(volume(u"D:\\", 1), images(3));
    // The scan reads another volume, so nothing is removed.
    env.scanner.batches = {images(5, 1000, u"E:\\")};
    env.scanner.allowedBatches = 0;
    auto c = env.controller(u"E:\\", 2);
    InstanceGuard guard(c.get());
    FileListModel model;
    QAbstractItemModelTester tester(&model);
    model.setViewKey(QStringLiteral("image"));
    QCOMPARE(model.rowCount(), 3);
    QSignalSpy inserted(&model, &QAbstractItemModel::rowsInserted);
    QSignalSpy removed(&model, &QAbstractItemModel::rowsRemoved);
    QSignalSpy reset(&model, &QAbstractItemModel::modelReset);
    QSignalSpy countSpy(&model, &FileListModel::countChanged);

    c->startScan();
    env.scanner.allowedBatches = INT_MAX;
    QTRY_COMPARE(model.rowCount(), 8);
    QTRY_VERIFY(c->state() == LibraryController::State::Ready);
    QVERIFY(inserted.count() >= 1);
    QCOMPARE(inserted.at(0).at(1).toInt(), 3);
    QCOMPARE(inserted.last().at(2).toInt(), 7);
    QCOMPARE(removed.count(), 0);
    QCOMPARE(reset.count(), 0);
    QVERIFY(countSpy.count() >= 1);
    QCOMPARE(model.countText(), QStringLiteral("8"));
}

void TstFileListModel::shrinkRemovesRows()
{
    Env env;
    env.lib.seed(volume(u"D:\\", 1), images(5));
    env.scanner.batches = {images(2)};
    env.scanner.allowedBatches = 0;
    auto c = env.controller();
    InstanceGuard guard(c.get());
    FileListModel model;
    model.setViewKey(QStringLiteral("image"));
    QCOMPARE(model.rowCount(), 5);
    QSignalSpy inserted(&model, &QAbstractItemModel::rowsInserted);
    QSignalSpy removed(&model, &QAbstractItemModel::rowsRemoved);
    QSignalSpy reset(&model, &QAbstractItemModel::modelReset);

    c->startScan();
    // The volume is wiped when the scan starts; rows that are gone give an empty value.
    QTRY_COMPARE(env.lib.beginCalls.load(), 2); // seed + scan
    QVERIFY(!model.data(model.index(0, 0), FileListModel::NameRole).isValid());
    QCOMPARE(model.entryIdAt(0), qint64(0));

    env.scanner.allowedBatches = INT_MAX;
    QTRY_COMPARE(model.rowCount(), 2);
    QTRY_VERIFY(c->state() == LibraryController::State::Ready);
    QCOMPARE(model.rowCount(), 2);
    QVERIFY(removed.count() >= 1);
    QCOMPARE(removed.last().at(1).toInt(), 2);
    QCOMPARE(removed.last().at(2).toInt(), 4);
    QCOMPARE(inserted.count(), 0);
    QCOMPARE(reset.count(), 0);
}

void TstFileListModel::reloadIsThrottledWhileScanning()
{
    using namespace test::rec;
    Env env;
    env.lib.seed(volume(u"D:\\", 1), {root(u"D:\\")});
    auto batch = [](int firstFid, int n) {
        std::vector<core::ScanRecord> out;
        for (int i = 0; i < n; ++i)
            out.push_back(file(imageName(firstFid + i), std::uint64_t(firstFid + i), Category::Image,
                               0, 0, 0, 1));
        return out;
    };
    auto b1 = batch(0, 2);
    b1.insert(b1.begin(), root(u"E:\\", 1));
    env.scanner.batches = {b1, batch(10, 3), batch(20, 4)};
    env.scanner.allowedBatches = 1;
    auto c = env.controller(u"E:\\", 2);
    InstanceGuard guard(c.get());
    FileListModel model;
    QAbstractItemModelTester tester(&model);
    model.setViewKey(QStringLiteral("image"));
    QSignalSpy inserted(&model, &QAbstractItemModel::rowsInserted);
    QSignalSpy counts(c.get(), &LibraryController::countsChanged);

    c->startScan();
    QTRY_COMPARE(model.rowCount(), 2);
    QCOMPARE(inserted.count(), 1);

    // Second countsChanged comes well inside 2 s: the list must not reload.
    env.scanner.allowedBatches = 2;
    QTRY_COMPARE(c->counts().count(Category::Image), 5);
    QTRY_VERIFY(counts.count() >= 2);
    QVERIFY(c->scanning());
    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(inserted.count(), 1);

    // The final countsChanged (scan ended) always reloads.
    env.scanner.allowedBatches = INT_MAX;
    QTRY_VERIFY(c->state() == LibraryController::State::Ready);
    QCOMPARE(model.rowCount(), 9);
    QCOMPARE(inserted.count(), 2);
}

void TstFileListModel::unknownKeyBehavesAsEmpty()
{
    Env env;
    env.lib.seed(volume(u"D:\\", 1), images(3));
    auto c = env.controller();
    InstanceGuard guard(c.get());
    FileListModel model;
    QAbstractItemModelTester tester(&model);
    model.setViewKey(QStringLiteral("image"));
    QCOMPARE(model.rowCount(), 3);
    QSignalSpy keySpy(&model, &FileListModel::viewKeyChanged);

    model.setViewKey(QStringLiteral("bogus"));
    QCOMPARE(model.viewKey(), QString());
    QCOMPARE(model.rowCount(), 0);
    QCOMPARE(keySpy.count(), 1);
    model.setViewKey(QStringLiteral("nonsense")); // "" again: no change
    QCOMPARE(keySpy.count(), 1);
}

void TstFileListModel::entryIdAtOutOfRange()
{
    Env env;
    env.lib.seed(volume(u"D:\\", 1), images(3));
    auto c = env.controller();
    InstanceGuard guard(c.get());
    FileListModel model;
    model.setViewKey(QStringLiteral("image"));
    QVERIFY(model.entryIdAt(0) > 0);
    QCOMPARE(model.entryIdAt(3), qint64(0));
    QCOMPARE(model.entryIdAt(-1), qint64(0));
    QCOMPARE(model.entryIdAt(100000), qint64(0));
}

void TstFileListModel::languageChangeUpdatesTexts()
{
    Env env;
    env.lib.seed(volume(u"D:\\", 1), images(1500));
    auto c = env.controller();
    InstanceGuard guard(c.get());
    FileListModel model;
    model.setViewKey(QStringLiteral("image"));
    QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
    QSignalSpy countSpy(&model, &FileListModel::countChanged);
    QCOMPARE(model.countText(), QStringLiteral("1,500"));

    env.prefs.setLanguage(QStringLiteral("fa"));
    QCOMPARE(changed.count(), 1);
    QCOMPARE(changed.at(0).at(0).value<QModelIndex>().row(), 0);
    QCOMPARE(changed.at(0).at(1).value<QModelIndex>().row(), 1499);
    QCOMPARE(changed.at(0).at(2).value<QList<int>>(),
             (QList<int>{FileListModel::SizeTextRole, FileListModel::DateTextRole}));
    QCOMPARE(countSpy.count(), 1);
    QCOMPARE(model.countText(), QStringLiteral("\u06F1\u066C\u06F5\u06F0\u06F0"));
}

namespace {

QStringList allNames(const FileListModel &m)
{
    QStringList out;
    for (int i = 0; i < m.rowCount(); ++i)
        out << nameAt(m, i);
    return out;
}

// Ids in append order: root 1, a 2, b 3, c 4, d 5. a and c tie on size and date.
std::vector<core::ScanRecord> orderData()
{
    using namespace test::rec;
    return {root(u"D:\\"),
            file(u"a.jpg", 2, Category::Image, 30, 200),
            file(u"b.jpg", 3, Category::Image, 10, 100),
            file(u"c.jpg", 4, Category::Image, 30, 200),
            file(u"d.jpg", 5, Category::Image, 20, 300)};
}

} // namespace

void TstFileListModel::everySortOrderGivesTheExpectedOrder()
{
    Env env;
    env.lib.seed(volume(u"D:\\", 1), orderData());
    auto c = env.controller();
    InstanceGuard guard(c.get());
    FileListModel model;
    QAbstractItemModelTester tester(&model);
    model.setViewKey(QStringLiteral("image"));

    using Order = FileListModel::SortOrder;
    // Ties go by the entry id, in the direction of the order.
    const QList<std::pair<Order, QStringList>> expected{
        {Order::NameAscending, {"a.jpg", "b.jpg", "c.jpg", "d.jpg"}},
        {Order::NameDescending, {"d.jpg", "c.jpg", "b.jpg", "a.jpg"}},
        {Order::NewestFirst, {"d.jpg", "c.jpg", "a.jpg", "b.jpg"}},
        {Order::OldestFirst, {"b.jpg", "a.jpg", "c.jpg", "d.jpg"}},
        {Order::LargestFirst, {"c.jpg", "a.jpg", "d.jpg", "b.jpg"}},
        {Order::SmallestFirst, {"b.jpg", "d.jpg", "a.jpg", "c.jpg"}}};
    for (const auto &[order, names] : expected) {
        model.setSortOrder(order);
        QCOMPARE(model.sortOrder(), order);
        QCOMPARE(allNames(model), names);
    }
    // The enum values equal the core values (saved in settings).
    QCOMPARE(int(Order::NameAscending), int(core::SortOrder::NameAscending));
    QCOMPARE(int(Order::NameDescending), int(core::SortOrder::NameDescending));
    QCOMPARE(int(Order::NewestFirst), int(core::SortOrder::NewestFirst));
    QCOMPARE(int(Order::OldestFirst), int(core::SortOrder::OldestFirst));
    QCOMPARE(int(Order::LargestFirst), int(core::SortOrder::LargestFirst));
    QCOMPARE(int(Order::SmallestFirst), int(core::SortOrder::SmallestFirst));
}

void TstFileListModel::changingTheOrderResetsOnceAndKeepsTheKey()
{
    Env env;
    env.lib.seed(volume(u"D:\\", 1), orderData());
    auto c = env.controller();
    InstanceGuard guard(c.get());
    FileListModel model;
    QAbstractItemModelTester tester(&model);
    model.setViewKey(QStringLiteral("image"));
    QSignalSpy reset(&model, &QAbstractItemModel::modelReset);
    QSignalSpy keySpy(&model, &FileListModel::viewKeyChanged);
    QSignalSpy orderSpy(&model, &FileListModel::sortOrderChanged);

    model.setSortOrder(FileListModel::SortOrder::LargestFirst);
    QCOMPARE(reset.count(), 1);
    QCOMPARE(orderSpy.count(), 1);
    QCOMPARE(keySpy.count(), 0);
    QCOMPARE(model.viewKey(), QStringLiteral("image"));
    QCOMPARE(model.count(), 4);

    model.setSortOrder(FileListModel::SortOrder::LargestFirst); // same order: nothing
    QCOMPARE(reset.count(), 1);
    QCOMPARE(orderSpy.count(), 1);

    // The property is writable from QML.
    QVERIFY(model.setProperty("sortOrder", int(FileListModel::SortOrder::OldestFirst)));
    QCOMPARE(reset.count(), 2);
    QCOMPARE(allNames(model), (QStringList{"b.jpg", "a.jpg", "c.jpg", "d.jpg"}));
}

void TstFileListModel::recentUsesTheClockAndIncludesTheBoundary()
{
    using namespace test::rec;
    constexpr qint64 thirtyDays = 30LL * 24 * 3600 * 1000;
    Env env;
    const qint64 now = env.clockMs;
    env.lib.seed(volume(u"D:\\", 1),
                 {root(u"D:\\"), file(u"edge.jpg", 2, Category::Image, 1, now - thirtyDays),
                  file(u"older.jpg", 3, Category::Image, 1, now - thirtyDays - 1),
                  file(u"fresh.mp4", 4, Category::Video, 1, now - 1000),
                  file(u"future.txt", 5, Category::Document, 1, now + 5000),
                  file(u"epoch.bin", 6, Category::Other, 1, 0), folder(u"Dir", 7)});
    auto c = env.controller();
    InstanceGuard guard(c.get());
    FileListModel model;
    QAbstractItemModelTester tester(&model);

    QCOMPARE(model.recentDays(), 30);
    model.setViewKey(QStringLiteral("recent"));
    // Newest first; the file at exactly 30 days is in, one millisecond older is out.
    QCOMPARE(allNames(model), (QStringList{"future.txt", "fresh.mp4", "edge.jpg"}));
    QCOMPARE(model.count(), 3);

    // The cut-off is computed when the view is opened, from the clock at that time.
    env.clockMs = now + 1;
    model.setViewKey(QStringLiteral("all"));
    model.setViewKey(QStringLiteral("recent"));
    QCOMPARE(allNames(model), (QStringList{"future.txt", "fresh.mp4"}));
}

void TstFileListModel::defaultOrderPerKey()
{
    Env env;
    env.lib.seed(volume(u"D:\\", 1), orderData());
    auto c = env.controller();
    InstanceGuard guard(c.get());
    FileListModel model;
    QAbstractItemModelTester tester(&model);
    QSignalSpy orderSpy(&model, &FileListModel::sortOrderChanged);
    using Order = FileListModel::SortOrder;

    QCOMPARE(model.sortOrder(), Order::NameAscending);
    model.setViewKey(QStringLiteral("recent"));
    QCOMPARE(model.sortOrder(), Order::NewestFirst);
    QCOMPARE(orderSpy.count(), 1);

    model.setViewKey(QStringLiteral("image"));
    QCOMPARE(model.sortOrder(), Order::NameAscending);
    QCOMPARE(orderSpy.count(), 2);

    // The user's change is kept until the key changes again.
    model.setSortOrder(Order::SmallestFirst);
    QCOMPARE(orderSpy.count(), 3);
    model.setViewKey(QStringLiteral("image")); // same key: nothing changes
    QCOMPARE(model.sortOrder(), Order::SmallestFirst);
    c->refreshLibrary();
    QCOMPARE(model.sortOrder(), Order::SmallestFirst);
    model.setViewKey(QStringLiteral("all"));
    QCOMPARE(model.sortOrder(), Order::NameAscending);
    QCOMPARE(orderSpy.count(), 4);

    model.setViewKey(QStringLiteral("recent"));
    model.setSortOrder(Order::LargestFirst);
    model.setViewKey(QString());
    QCOMPARE(model.sortOrder(), Order::NameAscending);
}

void TstFileListModel::recentReloadsWhenTheFileCountChanges()
{
    using namespace test::rec;
    Env env;
    const qint64 now = env.clockMs;
    env.lib.seed(volume(u"D:\\", 1),
                 {root(u"D:\\"), file(u"one.jpg", 2, Category::Image, 1, now - 5)});
    // The scan reads another volume: two recent files and one old audio file arrive.
    env.scanner.batches = {{root(u"E:\\", 1), file(u"two.mp4", 2, Category::Video, 1, now - 3, 0, 1),
                            file(u"three.pdf", 3, Category::Document, 1, now - 2, 0, 1),
                            file(u"old.mp3", 4, Category::Audio, 1, 5, 0, 1)}};
    auto c = env.controller(u"E:\\", 2);
    InstanceGuard guard(c.get());
    FileListModel model;
    QAbstractItemModelTester tester(&model);
    model.setViewKey(QStringLiteral("recent"));
    QCOMPARE(allNames(model), (QStringList{"one.jpg"}));
    QSignalSpy inserted(&model, &QAbstractItemModel::rowsInserted);

    c->startScan();
    QTRY_VERIFY(c->state() == LibraryController::State::Ready);
    QCOMPARE(allNames(model), (QStringList{"three.pdf", "two.mp4", "one.jpg"}));
    QVERIFY(inserted.count() >= 1);
}

void TstFileListModel::thumbKeyOnlyForOnlineImages()
{
    using namespace test::rec;
    Env env;
    env.lib.seed(volume(u"D:\\", 1),
                 {root(u"D:\\"), file(u"a.jpg", 2, Category::Image, 1234, 1731504600000),
                  file(u"b.mp4", 3, Category::Video, 99, 5),
                  file(u"c.jpg", 4, Category::Image, 77, 8, core::EntryFlags::OnlineOnly)});
    auto c = env.controller();
    InstanceGuard guard(c.get());
    FileListModel model;
    QAbstractItemModelTester tester(&model);
    model.setViewKey(QStringLiteral("all"));
    QCOMPARE(model.rowCount(), 3);

    const QModelIndex image = model.index(0, 0);
    QCOMPARE(model.data(image, FileListModel::NameRole).toString(), QStringLiteral("a.jpg"));
    QCOMPARE(model.data(image, FileListModel::ThumbKeyRole).toString(),
             QStringLiteral("%1/1731504600000/1234").arg(model.entryIdAt(0)));
    QCOMPARE(model.data(model.index(1, 0), FileListModel::ThumbKeyRole).toString(), QString());
    QCOMPARE(model.data(model.index(2, 0), FileListModel::NameRole).toString(),
             QStringLiteral("c.jpg"));
    QCOMPARE(model.data(model.index(2, 0), FileListModel::ThumbKeyRole).toString(), QString());
    QCOMPARE(model.roleNames().value(FileListModel::ThumbKeyRole), QByteArray("thumbKey"));
    QVERIFY(model.data(model.index(0, 0), FileListModel::ThumbKeyRole).isValid());
}

void TstFileListModel::shortPagesAreRetriedUntilTheViewIsReady()
{
    Env env;
    env.lib.seed(volume(u"D:\\", 1), images(1000));
    env.lib.viewsReady = false;
    auto c = env.controller();
    InstanceGuard guard(c.get());
    FileListModel model;
    QAbstractItemModelTester tester(&model);
    QSignalSpy resets(&model, &QAbstractItemModel::modelReset);
    model.setViewKey(QStringLiteral("image"));
    QCOMPARE(resets.count(), 1);
    QCOMPARE(model.rowCount(), 1000); // the count is known at once
    QCOMPARE(model.countText(), QStringLiteral("1,000"));

    QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
    // Stands in for a list view: it reads the rows again when they are announced as changed.
    QObject::connect(&model, &QAbstractItemModel::dataChanged, &model,
                     [&model](const QModelIndex &first) { nameAt(model, first.row()); });
    QCOMPARE(nameAt(model, 5), QStringLiteral("img0005.jpg"));
    QCOMPARE(nameAt(model, 700), QString()); // not reachable yet
    QVERIFY(model.findChildren<QTimer *>().size() == 1);

    // Still not ready: the model keeps asking, without a reset.
    QTest::qWait(200);
    QVERIFY(env.lib.rowsCalls.load() > 2);
    QCOMPARE(nameAt(model, 700), QString());

    env.lib.viewsReady = true;
    const int changesBefore = int(changed.count());
    QTRY_VERIFY(changed.count() > changesBefore);
    QCOMPARE(nameAt(model, 700), QStringLiteral("img0700.jpg"));
    QCOMPARE(resets.count(), 1);

    // The timer is gone and nothing asks the view any more.
    QTRY_COMPARE(model.findChildren<QTimer *>().size(), 0);
    const int calls = env.lib.rowsCalls.load();
    QTest::qWait(300);
    QCOMPARE(env.lib.rowsCalls.load(), calls);
}

void TstFileListModel::driveConnectedAndLabelRoles()
{
    using namespace test::rec;
    Env env;
    core::VolumeInfo vD = volume(u"D:\\", 1);
    vD.label = u"Data";
    core::VolumeInfo vE = volume(u"E:\\", 2);
    vE.label = u"Backup 4TB";
    core::VolumeInfo vF = volume(u"F:\\", 3);

    env.lib.seed(vD, {root(u"D:\\"), file(u"a_local.txt", 2, Category::Document)});
    env.lib.seed(vE, {root(u"E:\\"), file(u"b_backup.txt", 2, Category::Document)});
    env.lib.seed(vF, {root(u"F:\\"), file(u"c_nolabel.txt", 2, Category::Document)});

    test::FakeScanPlan plan;
    ui::DriveChoice choiceD;
    choiceD.root = {std::filesystem::path(u"D:\\"), vD};
    choiceD.included = true;
    plan.driveList = {choiceD};

    LibraryController::Services s;
    s.reader = env.reader.get();
    s.makeWriter = [&env] { return env.lib.makeWriter(); };
    s.scanner = &env.scanner;
    s.plan = &plan;
    LibraryController c(s, env.prefs);
    InstanceGuard guard(&c);

    FileListModel model;
    QAbstractItemModelTester tester(&model);
    model.setViewKey(QStringLiteral("all"));
    QCOMPARE(model.rowCount(), 3);

    QCOMPARE(nameAt(model, 0), QStringLiteral("a_local.txt"));
    QCOMPARE(model.data(model.index(0, 0), FileListModel::DriveConnectedRole).toBool(), true);
    QCOMPARE(model.data(model.index(0, 0), FileListModel::DriveLabelRole).toString(),
             QStringLiteral("Data (D:)"));

    QCOMPARE(nameAt(model, 1), QStringLiteral("b_backup.txt"));
    QCOMPARE(model.data(model.index(1, 0), FileListModel::DriveConnectedRole).toBool(), false);
    QCOMPARE(model.data(model.index(1, 0), FileListModel::DriveLabelRole).toString(),
             QStringLiteral("Backup 4TB (E:)"));

    QCOMPARE(nameAt(model, 2), QStringLiteral("c_nolabel.txt"));
    QCOMPARE(model.data(model.index(2, 0), FileListModel::DriveConnectedRole).toBool(), false);
    QCOMPARE(model.data(model.index(2, 0), FileListModel::DriveLabelRole).toString(),
             QStringLiteral("F:"));

    QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
    ui::DriveChoice choiceE;
    choiceE.root = {std::filesystem::path(u"E:\\"), vE};
    choiceE.included = true;
    plan.driveList.push_back(choiceE);
    emit c.volumesChanged();

    QCOMPARE(changed.count(), 1);
    QVERIFY(changed.at(0).at(2).value<QList<int>>().contains(FileListModel::DriveConnectedRole));
    QCOMPARE(model.data(model.index(1, 0), FileListModel::DriveConnectedRole).toBool(), true);
}

void TstFileListModel::dateSectionClassifiesRelativeToNow()
{
    using namespace test::rec;
    constexpr qint64 kDay = 24LL * 3600 * 1000;
    Env env;
    const qint64 now = env.clockMs; // 2024-11-13 13:30 UTC
    env.lib.seed(volume(u"D:\\", 1),
                 {root(u"D:\\"),
                  file(u"0_future.txt", 2, Category::Document, 10, now + 5000),
                  file(u"1_today.txt", 3, Category::Document, 10, now - 3600 * 1000),
                  file(u"2_yesterday.txt", 4, Category::Document, 10, now - kDay),
                  file(u"3_week.txt", 5, Category::Document, 10, now - 7 * kDay),
                  file(u"4_month.txt", 6, Category::Document, 10, now - 8 * kDay),
                  file(u"5_month30.txt", 7, Category::Document, 10, now - 30 * kDay),
                  file(u"6_older.txt", 8, Category::Document, 10, now - 31 * kDay),
                  file(u"7_epoch.txt", 9, Category::Document, 10, 0)});
    auto c = env.controller();
    InstanceGuard guard(c.get());
    FileListModel model;
    QAbstractItemModelTester tester(&model);
    model.setViewKey(QStringLiteral("all"));
    QCOMPARE(model.rowCount(), 8);

    const auto sec = [&](int row) {
        return model.data(model.index(row, 0), FileListModel::DateSectionRole).toString();
    };
    QCOMPARE(sec(0), QStringLiteral("today"));
    QCOMPARE(sec(1), QStringLiteral("today"));
    QCOMPARE(sec(2), QStringLiteral("yesterday"));
    QCOMPARE(sec(3), QStringLiteral("week"));
    QCOMPARE(sec(4), QStringLiteral("month"));
    QCOMPARE(sec(5), QStringLiteral("month"));
    QCOMPARE(sec(6), QStringLiteral("older"));
    QCOMPARE(sec(7), QStringLiteral("older"));
}

void TstFileListModel::libraryMutatedRefreshesMatchingCategoryOnly()
{
    using namespace test::rec;
    Env env;
    const auto v1 = env.lib.seed(volume(u"D:\\", 1),
                                 {root(u"D:\\"),
                                  file(u"a.jpg", 2, Category::Image, 100),
                                  file(u"b.txt", 3, Category::Document, 50)});
    auto c = env.controller();
    InstanceGuard guard(c.get());
    FileListModel model;
    QAbstractItemModelTester tester(&model);
    model.setViewKey(QStringLiteral("image"));
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(nameAt(model, 0), QStringLiteral("a.jpg"));

    QSignalSpy changedSpy(&model, &QAbstractItemModel::dataChanged);
    // Unrelated Document mutation -> does NOT reload image view
    emit c->libraryMutated(quint32{1} << int(Category::Document));
    QCOMPARE(changedSpy.count(), 0);

    // Wait past 250 ms throttle, rename a.jpg -> renamed.jpg and emit Image mutation
    QTest::qWait(260);
    core::IndexDelta d;
    d.volume = v1;
    d.upserts.push_back(file(u"renamed.jpg", 2, Category::Image, 100));
    QVERIFY(env.lib.applyDelta(d).ok);
    emit c->libraryMutated(quint32{1} << int(Category::Image));

    QCOMPARE(changedSpy.count(), 1);
    QCOMPARE(nameAt(model, 0), QStringLiteral("renamed.jpg"));
}

void TstFileListModel::folderViewShowsFoldersWithoutSizeOrProgram()
{
    using namespace test::rec;
    Env env;
    const auto v1 = env.lib.seed(volume(u"D:\\", 1),
                                 {root(u"D:\\"),
                                  file(u"Projects", 2, Category::Folder, 1536, 0, 0, 1),
                                  folder(u"setup.exe", 3),
                                  file(u"photo.jpg", 4, Category::Image, 100)});
    auto c = env.controller();
    InstanceGuard guard(c.get());
    FileListModel model;
    QAbstractItemModelTester tester(&model);
    model.setViewKey(QStringLiteral("folder"));

    QCOMPARE(model.rowCount(), 3); // root + 2 folders
    for (int i = 0; i < model.rowCount(); ++i) {
        const QString name = nameAt(model, i);
        QCOMPARE(model.data(model.index(i, 0), FileListModel::CategoryKeyRole).toString(),
                 QStringLiteral("folder"));
        const QString expectedSize = (name == QLatin1String("Projects"))
            ? QStringLiteral("1.5\u00A0KiB")
            : QStringLiteral("0\u00A0B");
        QCOMPARE(model.data(model.index(i, 0), FileListModel::SizeTextRole).toString(), expectedSize);
        QCOMPARE(model.data(model.index(i, 0), FileListModel::ProgramRole).toBool(), false);
    }

    // Folder mutation reloads the folder view.
    core::IndexDelta d;
    d.volume = v1;
    d.upserts.push_back(folder(u"Work", 5));
    QVERIFY(env.lib.applyDelta(d).ok);
    emit c->libraryMutated(quint32{1} << int(Category::Folder));
    QTRY_COMPARE(model.rowCount(), 4);
}

QTEST_GUILESS_MAIN(TstFileListModel)
#include "tst_filelistmodel.moc"
