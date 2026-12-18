#include "FakeLibrary.h"
#include "accio/ui/LibraryController.h"
#include "accio/ui/LibraryHomeModel.h"
#include "accio/ui/Preferences.h"

#include <QAbstractItemModelTester>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

#ifdef _MSC_VER
#include <crtdbg.h>
#endif

using namespace accio;
using ui::LibraryController;
using ui::LibraryHomeModel;

namespace {

core::VolumeInfo volume(const char16_t *root, std::uint32_t serial)
{
    core::VolumeInfo info;
    info.rootPath = root;
    info.serial = serial;
    return info;
}

// Batch 1: 1 image + 1 video. Batch 2: audio, document, archive. Batch 3: other + image.
test::FakeScanner::Batches threeBatches()
{
    using namespace test::rec;
    using core::Category;
    return {{root(u"D:\\"), file(u"a.jpg", 2, Category::Image), file(u"b.mp4", 3, Category::Video)},
            {file(u"c.mp3", 5, Category::Audio), file(u"d.pdf", 6, Category::Document),
             file(u"e.zip", 7, Category::Archive)},
            {file(u"f.exe", 8, Category::Other), file(u"g.png", 9, Category::Image)}};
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

    Env() { scanner.batches = threeBatches(); }

    std::unique_ptr<LibraryController> controller()
    {
        LibraryController::Services s;
        s.nowMs = [this] { return clockMs; };
        s.reader = reader.get();
        s.makeWriter = [this] { return lib.makeWriter(); };
        s.scanner = &scanner;
        s.policy = &policy;
        s.roots = {ui::ScanRoot{"D:\\", volume(u"D:\\", 1)}};
        return std::make_unique<LibraryController>(s, prefs);
    }
};

struct InstanceGuard {
    explicit InstanceGuard(LibraryController *c) { LibraryController::setInstance(c); }
    ~InstanceGuard() { LibraryController::setInstance(nullptr); }
};

QString text(const QAbstractItemModel &m, int row, int role)
{
    return m.data(m.index(row, 0), role).toString();
}

} // namespace

class TstLibraryHomeModel : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();

    void eightRowsInOrder();
    void folderCountAndLanguage();
    void folderCountUpdatesLiveDuringScan();
    void folderWithoutReaderIsZero();
    void countsAndTextsInBothLanguages();
    void bytesTextForAllCategoriesAndFolders();
    void lookingOnlyWhileScanningWithZeroCount();
    void dataChangedOnlyForChangedRows();
    void languageChangeUpdatesTextOnly();
};

void TstLibraryHomeModel::initTestCase()
{
#ifdef _MSC_VER
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
    _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
#endif
}

void TstLibraryHomeModel::eightRowsInOrder()
{
    Env env;
    auto c = env.controller();
    InstanceGuard guard(c.get());
    LibraryHomeModel model;
    QAbstractItemModelTester tester(&model);

    QCOMPARE(LibraryHomeModel::kTileCount, 8);
    QCOMPARE(model.rowCount(), 8);
    const QStringList keys{"all",      "image",   "video",  "audio",
                           "document", "archive", "folder", "other"};
    for (int i = 0; i < keys.size(); ++i)
        QCOMPARE(text(model, i, LibraryHomeModel::KeyRole), keys[i]);

    const QHash<int, QByteArray> names = model.roleNames();
    QCOMPARE(names.value(LibraryHomeModel::KeyRole), QByteArray("key"));
    QCOMPARE(names.value(LibraryHomeModel::CountRole), QByteArray("count"));
    QCOMPARE(names.value(LibraryHomeModel::CountTextRole), QByteArray("countText"));
    QCOMPARE(names.value(LibraryHomeModel::LookingRole), QByteArray("looking"));
    QCOMPARE(names.value(LibraryHomeModel::BytesTextRole), QByteArray("bytesText"));
    QVERIFY(!model.data(model.index(8, 0), LibraryHomeModel::KeyRole).isValid());
}

void TstLibraryHomeModel::folderCountAndLanguage()
{
    using namespace test::rec;
    using core::Category;
    Env env;
    env.lib.seed(volume(u"D:\\", 1),
                 {root(u"D:\\"), file(u"a.jpg", 2, Category::Image, 1),
                  folder(u"Photos", 3), folder(u"Work", 4)});
    auto c = env.controller();
    InstanceGuard guard(c.get());
    LibraryHomeModel model;
    QAbstractItemModelTester tester(&model);

    // 1 root + 2 folders = 3 folder entries; "all" has only the 1 file.
    QCOMPARE(model.data(model.index(6, 0), LibraryHomeModel::CountRole).toLongLong(), 3);
    QCOMPARE(text(model, 6, LibraryHomeModel::CountTextRole), QStringLiteral("3"));
    QCOMPARE(model.data(model.index(0, 0), LibraryHomeModel::CountRole).toLongLong(), 1);
    QVERIFY(!model.data(model.index(6, 0), LibraryHomeModel::LookingRole).toBool());

    QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
    env.lib.seed(volume(u"E:\\", 2), {root(u"E:\\"), folder(u"Backups", 2)});
    c->refreshLibrary();
    QCOMPARE(model.data(model.index(6, 0), LibraryHomeModel::CountRole).toLongLong(), 5);
    QCOMPARE(changed.count(), 1);
    QCOMPARE(changed.at(0).at(0).value<QModelIndex>().row(), 6);

    env.prefs.setLanguage(QStringLiteral("fa"));
    QCOMPARE(text(model, 6, LibraryHomeModel::CountTextRole), QStringLiteral("\u06F5"));
}

void TstLibraryHomeModel::folderCountUpdatesLiveDuringScan()
{
    using namespace test::rec;
    using core::Category;
    Env env;
    env.scanner.batches = {{root(u"D:\\"), file(u"a.jpg", 2, Category::Image, 1),
                            folder(u"Dir1", 3)},
                           {folder(u"Dir2", 4), file(u"c.mp3", 5, Category::Audio, 1)}};
    env.scanner.allowedBatches = 1;
    auto c = env.controller();
    InstanceGuard guard(c.get());
    LibraryHomeModel model;
    QAbstractItemModelTester tester(&model);

    auto folders = [&] {
        return model.data(model.index(6, 0), LibraryHomeModel::CountRole).toLongLong();
    };
    auto looking = [&] {
        return model.data(model.index(6, 0), LibraryHomeModel::LookingRole).toBool();
    };
    QSignalSpy counts(c.get(), &LibraryController::countsChanged);
    c->startScan();
    QTRY_VERIFY(counts.count() >= 1); // batch 1 is stored: root + Dir1 = 2 folders
    QCOMPARE(model.data(model.index(0, 0), LibraryHomeModel::CountRole).toLongLong(), 1);
    QCOMPARE(folders(), 2);
    QVERIFY(!looking());

    env.scanner.allowedBatches = INT_MAX;
    QTRY_VERIFY(c->state() == LibraryController::State::Ready);
    QCOMPARE(folders(), 3);
    QVERIFY(!looking());
}

void TstLibraryHomeModel::folderWithoutReaderIsZero()
{
    Env env;
    LibraryController::Services none;
    LibraryController c(none, env.prefs);
    InstanceGuard guard(&c);
    LibraryHomeModel model;
    QAbstractItemModelTester tester(&model);
    QCOMPARE(model.rowCount(), 8);
    QCOMPARE(model.data(model.index(6, 0), LibraryHomeModel::CountRole).toLongLong(), 0);
    c.refreshLibrary();
    QCOMPARE(model.data(model.index(6, 0), LibraryHomeModel::CountRole).toLongLong(), 0);
}

void TstLibraryHomeModel::countsAndTextsInBothLanguages()
{
    using namespace test::rec;
    using core::Category;
    Env env;
    std::vector<core::ScanRecord> records{root(u"D:\\")};
    for (std::uint64_t i = 0; i < 1500; ++i)
        records.push_back(file(u"i" + std::u16string(1, char16_t(u'a' + i % 26)), 100 + i,
                               Category::Image));
    records.push_back(file(u"v.mp4", 5000, Category::Video));
    records.push_back(file(u"v2.mp4", 5001, Category::Video));
    records.push_back(folder(u"Dir", 5002));
    env.lib.seed(volume(u"D:\\", 1), records);

    auto c = env.controller();
    InstanceGuard guard(c.get());
    LibraryHomeModel model;
    QAbstractItemModelTester tester(&model);

    // "All files" has no folders in it: 1500 images + 2 videos.
    QCOMPARE(model.data(model.index(0, 0), LibraryHomeModel::CountRole).toLongLong(), 1502);
    QCOMPARE(text(model, 0, LibraryHomeModel::CountTextRole), QStringLiteral("1,502"));
    QCOMPARE(text(model, 1, LibraryHomeModel::CountTextRole), QStringLiteral("1,500"));
    QCOMPARE(text(model, 2, LibraryHomeModel::CountTextRole), QStringLiteral("2"));
    QCOMPARE(text(model, 3, LibraryHomeModel::CountTextRole), QStringLiteral("0"));
    QCOMPARE(model.data(model.index(3, 0), LibraryHomeModel::CountRole).toLongLong(), 0);

    env.prefs.setLanguage(QStringLiteral("fa"));
    QCOMPARE(text(model, 1, LibraryHomeModel::CountTextRole),
             QStringLiteral("\u06F1\u066C\u06F5\u06F0\u06F0"));
    QCOMPARE(text(model, 2, LibraryHomeModel::CountTextRole), QStringLiteral("\u06F2"));
    QCOMPARE(text(model, 3, LibraryHomeModel::CountTextRole), QStringLiteral("\u06F0"));
}

void TstLibraryHomeModel::bytesTextForAllCategoriesAndFolders()
{
    using namespace test::rec;
    using core::Category;
    Env env;
    const qint64 now = env.clockMs;
    env.lib.seed(volume(u"D:\\", 1),
                 {root(u"D:\\"), file(u"a.jpg", 2, Category::Image, 1024, now),
                  file(u"b.mp4", 3, Category::Video, 2048, now),
                  file(u"c.pdf", 4, Category::Document, 512, 0), folder(u"Dir", 5)});
    auto c = env.controller();
    InstanceGuard guard(c.get());
    LibraryHomeModel model;
    QAbstractItemModelTester tester(&model);

    QCOMPARE(text(model, 0, LibraryHomeModel::BytesTextRole), QStringLiteral("3.5\u00A0KiB"));
    QCOMPARE(text(model, 1, LibraryHomeModel::BytesTextRole), QStringLiteral("1.0\u00A0KiB"));
    QCOMPARE(text(model, 2, LibraryHomeModel::BytesTextRole), QStringLiteral("2.0\u00A0KiB"));
    QCOMPARE(text(model, 3, LibraryHomeModel::BytesTextRole), QStringLiteral("0\u00A0B"));
    QCOMPARE(text(model, 4, LibraryHomeModel::BytesTextRole), QStringLiteral("512\u00A0B"));
    QCOMPARE(text(model, 6, LibraryHomeModel::BytesTextRole), QString());

    QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
    env.lib.seed(volume(u"E:\\", 2),
                 {root(u"E:\\"), file(u"s.mp3", 2, Category::Audio, 4096, now)});
    c->refreshLibrary();
    QSet<int> bytesRows;
    for (const QList<QVariant> &args : changed) {
        if (args.at(2).value<QList<int>>().contains(LibraryHomeModel::BytesTextRole))
            bytesRows.insert(args.at(0).value<QModelIndex>().row());
    }
    QVERIFY(bytesRows.contains(0));
    QVERIFY(bytesRows.contains(3));
    QCOMPARE(text(model, 0, LibraryHomeModel::BytesTextRole), QStringLiteral("7.5\u00A0KiB"));
    QCOMPARE(text(model, 3, LibraryHomeModel::BytesTextRole), QStringLiteral("4.0\u00A0KiB"));

    env.prefs.setLanguage(QStringLiteral("fa"));
    QCOMPARE(text(model, 0, LibraryHomeModel::BytesTextRole),
             locale::formatSize(7680, locale::Language::Persian));
    QCOMPARE(text(model, 6, LibraryHomeModel::BytesTextRole), QString());
}

void TstLibraryHomeModel::lookingOnlyWhileScanningWithZeroCount()
{
    Env env;
    env.scanner.allowedBatches = 1;
    auto c = env.controller();
    InstanceGuard guard(c.get());
    LibraryHomeModel model;
    QAbstractItemModelTester tester(&model);

    auto looking = [&](int row) {
        return model.data(model.index(row, 0), LibraryHomeModel::LookingRole).toBool();
    };
    for (int i = 0; i < 8; ++i)
        QVERIFY(!looking(i)); // no scan runs

    QSignalSpy counts(c.get(), &LibraryController::countsChanged);
    c->startScan();
    QVERIFY(looking(0));
    QVERIFY(looking(3));
    QTRY_VERIFY(counts.count() >= 1); // batch 1 is visible: all, image, video and folder (root) have entries
    QVERIFY(!looking(0));
    QVERIFY(!looking(1));
    QVERIFY(!looking(2));
    QVERIFY(looking(3));
    QVERIFY(looking(4));
    QVERIFY(looking(5));
    QVERIFY(!looking(6));
    QVERIFY(looking(7));

    env.scanner.allowedBatches = INT_MAX;
    QTRY_VERIFY(c->state() == LibraryController::State::Ready);
    for (int i = 0; i < 8; ++i)
        QVERIFY(!looking(i));
}

void TstLibraryHomeModel::dataChangedOnlyForChangedRows()
{
    Env env;
    env.scanner.allowedBatches = 1;
    auto c = env.controller();
    InstanceGuard guard(c.get());
    LibraryHomeModel model;
    QAbstractItemModelTester tester(&model);
    QSignalSpy reset(&model, &QAbstractItemModel::modelReset);
    QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);

    c->startScan();
    QTRY_VERIFY(model.data(model.index(0, 0), LibraryHomeModel::CountRole).toLongLong() == 2);

    // Stage 1: rows all, image, video changed their count; "looking" changed for every row.
    QSet<int> countRows;
    int scanningLookingEvents = 0;
    for (const QList<QVariant> &args : changed) {
        const QModelIndex first = args.at(0).value<QModelIndex>();
        const QModelIndex last = args.at(1).value<QModelIndex>();
        const QList<int> roles = args.at(2).value<QList<int>>();
        if (roles.contains(LibraryHomeModel::CountRole)) {
            QCOMPARE(first.row(), last.row());
            QVERIFY(roles.contains(LibraryHomeModel::CountTextRole));
            QVERIFY(roles.contains(LibraryHomeModel::LookingRole));
            countRows.insert(first.row());
        } else if (roles == QList<int>{LibraryHomeModel::LookingRole}) {
            QCOMPARE(first.row(), 0);
            QCOMPARE(last.row(), 7);
            ++scanningLookingEvents;
        }
    }
    QCOMPARE(countRows, (QSet<int>{0, 1, 2, 6}));
    QCOMPARE(scanningLookingEvents, 1); // the state changed to scanning once

    changed.clear();
    env.scanner.allowedBatches = INT_MAX;
    QTRY_VERIFY(c->state() == LibraryController::State::Ready);

    // Later: audio, document, archive, other appear; all and image grow; video and folder stay at 1.
    QSet<int> laterRows;
    for (const QList<QVariant> &args : changed) {
        const QList<int> roles = args.at(2).value<QList<int>>();
        if (roles.contains(LibraryHomeModel::CountRole))
            laterRows.insert(args.at(0).value<QModelIndex>().row());
    }
    QCOMPARE(laterRows, (QSet<int>{0, 1, 3, 4, 5, 7}));
    QCOMPARE(reset.count(), 0);
}

void TstLibraryHomeModel::languageChangeUpdatesTextOnly()
{
    Env env;
    auto c = env.controller();
    InstanceGuard guard(c.get());
    LibraryHomeModel model;
    QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
    QSignalSpy reset(&model, &QAbstractItemModel::modelReset);

    env.prefs.setLanguage(QStringLiteral("fa"));
    QCOMPARE(changed.count(), 1);
    QCOMPARE(changed.at(0).at(0).value<QModelIndex>().row(), 0);
    QCOMPARE(changed.at(0).at(1).value<QModelIndex>().row(), 7);
    QCOMPARE(changed.at(0).at(2).value<QList<int>>(),
             (QList<int>{LibraryHomeModel::CountTextRole, LibraryHomeModel::BytesTextRole}));
    QCOMPARE(reset.count(), 0);
}

QTEST_GUILESS_MAIN(TstLibraryHomeModel)
#include "tst_libraryhomemodel.moc"
