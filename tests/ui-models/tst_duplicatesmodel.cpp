#include "FakeLibrary.h"
#include "accio/locale/LocaleFormat.h"
#include "accio/ui/DuplicatesModel.h"
#include "accio/ui/LibraryController.h"
#include "accio/ui/Preferences.h"

#include <QAbstractItemModelTester>
#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <functional>
#include <memory>
#include <unordered_map>
#include <vector>

#ifdef _MSC_VER
#include <crtdbg.h>
#endif

using namespace accio;
using core::Category;
using ui::DuplicatesModel;
using ui::LibraryController;

namespace {

core::VolumeInfo volume(const std::u16string &root, std::uint32_t serial)
{
    core::VolumeInfo info;
    info.rootPath = root;
    info.serial = serial;
    return info;
}

void writeFile(const QString &path, const QByteArray &data)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(data), qint64(data.size()));
    file.close();
}

struct Env {
    QTemporaryDir dir;
    QSettings settings{dir.filePath(QStringLiteral("s.ini")), QSettings::IniFormat};
    ui::Preferences prefs{settings, ui::Preferences::SystemFacts{}};
    test::FakeLibrary lib;
    std::unique_ptr<core::ILibraryReader> reader = lib.makeReader();
    test::FakeScanner scanner;
    test::AllowAllPolicy policy;

    std::u16string rootPath16() const
    {
        return QDir::toNativeSeparators(dir.path()).toStdU16String();
    }

    std::function<LibraryController::DeleteItemOutcome(const std::u16string &, bool)> deleteFile;

    std::unique_ptr<LibraryController> controller()
    {
        LibraryController::Services s;
        s.reader = reader.get();
        s.makeWriter = [this] { return lib.makeWriter(); };
        s.makeReader = [this] { return lib.makeReader(); };
        s.scanner = &scanner;
        s.policy = &policy;
        const std::u16string root16 = rootPath16();
        s.roots = {ui::ScanRoot{std::filesystem::path(root16), volume(root16, 1)}};
        s.hashCachePath = QDir::toNativeSeparators(dir.filePath(QStringLiteral("hashes.db"))).toStdU16String();
        s.deleteFile = deleteFile;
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

} // namespace

class TstDuplicatesModel : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();

    void inactiveModelDoesNotScan();
    void activatingFindsDuplicatesAndExposesRoles();
    void deactivatingClearsAndStops();
    void folderViewKeyReturnsEmpty();
    void exactModeDefaultsFalseAndTogglesVerification();
    void extraDuplicateIdsKeepsOldestThenShortest();
    void entriesRemovedPrunesInPlaceWithoutRescan();
    void verifySelectedForDeleteMatchingAndMismatch();
};

void TstDuplicatesModel::initTestCase()
{
#ifdef _MSC_VER
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
    _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
#endif
}

void TstDuplicatesModel::inactiveModelDoesNotScan()
{
    Env env;
    QVERIFY(env.dir.isValid());
    const QByteArray payload(100, 'A');
    writeFile(env.dir.filePath(QStringLiteral("a.jpg")), payload);
    writeFile(env.dir.filePath(QStringLiteral("b.jpg")), payload);
    env.seed({
        test::rec::file(u"a.jpg", 2, Category::Image, payload.size(), 1000),
        test::rec::file(u"b.jpg", 3, Category::Image, payload.size(), 2000),
    });

    auto controller = env.controller();
    InstanceGuard guard(controller.get());
    DuplicatesModel model;
    QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);

    model.setViewKey(QStringLiteral("image"));
    QCOMPARE(model.active(), false);
    QCOMPARE(model.count(), 0);
    QCOMPARE(model.groupCount(), 0);
    QCOMPARE(model.busy(), false);
    QCOMPARE(model.empty(), false);
}

void TstDuplicatesModel::activatingFindsDuplicatesAndExposesRoles()
{
    Env env;
    QVERIFY(env.dir.isValid());
    const QByteArray imgPayload(100, 'I');
    const QByteArray docPayload(100, 'D');
    writeFile(env.dir.filePath(QStringLiteral("img1.jpg")), imgPayload);
    writeFile(env.dir.filePath(QStringLiteral("img2.jpg")), imgPayload);
    writeFile(env.dir.filePath(QStringLiteral("doc1.txt")), docPayload);
    writeFile(env.dir.filePath(QStringLiteral("doc2.txt")), docPayload);
    env.seed({
        test::rec::file(u"img1.jpg", 2, Category::Image, imgPayload.size(), 1000),
        test::rec::file(u"img2.jpg", 3, Category::Image, imgPayload.size(), 2000),
        test::rec::file(u"doc1.txt", 4, Category::Document, docPayload.size(), 3000),
        test::rec::file(u"doc2.txt", 5, Category::Document, docPayload.size(), 4000),
    });

    auto controller = env.controller();
    InstanceGuard guard(controller.get());
    DuplicatesModel model;
    QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);

    model.setViewKey(QStringLiteral("image"));
    model.setActive(true);
    QTRY_VERIFY(!model.busy());

    QCOMPARE(model.groupCount(), 1);
    QCOMPARE(model.count(), 2);
    QCOMPARE(model.empty(), false);
    QCOMPARE(model.wastedBytesText(), locale::formatSize(100, locale::Language::English));
    QCOMPARE(model.countText(), locale::formatCount(2, locale::Language::English));
    QCOMPARE(model.groupCountText(), locale::formatCount(1, locale::Language::English));

    const QString expectedGroupKeyEn = QStringLiteral("%1\t%2\t%3")
                                           .arg(locale::formatCount(1, locale::Language::English),
                                                locale::formatCount(2, locale::Language::English),
                                                locale::formatSize(100, locale::Language::English));
    for (int row = 0; row < model.count(); ++row) {
        const QModelIndex idx = model.index(row, 0);
        QCOMPARE(model.data(idx, DuplicatesModel::GroupIndexRole).toInt(), 1);
        QCOMPARE(model.data(idx, DuplicatesModel::GroupCountRole).toInt(), 2);
        QCOMPARE(model.data(idx, DuplicatesModel::GroupKeyRole).toString(), expectedGroupKeyEn);
        const qint64 id = model.data(idx, DuplicatesModel::EntryIdRole).toLongLong();
        QVERIFY(id > 0);
        QCOMPARE(model.entryIdAt(row), id);
        QCOMPARE(model.data(idx, DuplicatesModel::SizeTextRole).toString(),
                 locale::formatSize(100, locale::Language::English));
        const QString thumbKey = model.data(idx, DuplicatesModel::ThumbKeyRole).toString();
        QVERIFY(thumbKey.startsWith(QStringLiteral("%1/").arg(id)));
        QVERIFY(thumbKey.endsWith(QStringLiteral("/100")));
    }
    QCOMPARE(model.entryIdAt(-1), qint64(0));
    QCOMPARE(model.entryIdAt(2), qint64(0));

    QSignalSpy dataSpy(&model, &QAbstractItemModel::dataChanged);
    QSignalSpy resultSpy(&model, &DuplicatesModel::resultChanged);
    env.prefs.setLanguage(QStringLiteral("fa"));
    QVERIFY(dataSpy.count() >= 1);
    QVERIFY(resultSpy.count() >= 1);

    const QString expectedGroupKeyFa = QStringLiteral("%1\t%2\t%3")
                                           .arg(locale::formatCount(1, locale::Language::Persian),
                                                locale::formatCount(2, locale::Language::Persian),
                                                locale::formatSize(100, locale::Language::Persian));
    QCOMPARE(model.countText(), locale::formatCount(2, locale::Language::Persian));
    QCOMPARE(model.wastedBytesText(), locale::formatSize(100, locale::Language::Persian));
    QCOMPARE(model.data(model.index(0, 0), DuplicatesModel::GroupKeyRole).toString(),
             expectedGroupKeyFa);
}

void TstDuplicatesModel::deactivatingClearsAndStops()
{
    Env env;
    QVERIFY(env.dir.isValid());
    const QByteArray payload(100, 'X');
    writeFile(env.dir.filePath(QStringLiteral("x1.jpg")), payload);
    writeFile(env.dir.filePath(QStringLiteral("x2.jpg")), payload);
    env.seed({
        test::rec::file(u"x1.jpg", 2, Category::Image, payload.size(), 1000),
        test::rec::file(u"x2.jpg", 3, Category::Image, payload.size(), 2000),
    });

    auto controller = env.controller();
    InstanceGuard guard(controller.get());
    DuplicatesModel model;
    QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);

    model.setViewKey(QStringLiteral("image"));
    model.setActive(true);
    QTRY_VERIFY(!model.busy());
    QCOMPARE(model.count(), 2);
    QCOMPARE(model.groupCount(), 1);
    QCOMPARE(model.progressStage(), 0);
    QCOMPARE(model.progressTotal(), qint64(0));
    QCOMPARE(model.progressBytesTotal(), qint64(0));

    model.setActive(false);
    QCOMPARE(model.active(), false);
    QCOMPARE(model.count(), 0);
    QCOMPARE(model.groupCount(), 0);
    QCOMPARE(model.busy(), false);
    QCOMPARE(model.empty(), false);
}

void TstDuplicatesModel::folderViewKeyReturnsEmpty()
{
    Env env;
    QVERIFY(env.dir.isValid());
    const QByteArray payload(100, 'Z');
    writeFile(env.dir.filePath(QStringLiteral("z1.jpg")), payload);
    writeFile(env.dir.filePath(QStringLiteral("z2.jpg")), payload);
    env.seed({
        test::rec::file(u"z1.jpg", 2, Category::Image, payload.size(), 1000),
        test::rec::file(u"z2.jpg", 3, Category::Image, payload.size(), 2000),
    });

    auto controller = env.controller();
    InstanceGuard guard(controller.get());
    DuplicatesModel model;
    QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);

    model.setViewKey(QStringLiteral("folder"));
    model.setActive(true);
    QCOMPARE(model.count(), 0);
    QCOMPARE(model.groupCount(), 0);
    QCOMPARE(model.busy(), false);
    QCOMPARE(model.empty(), true);
}

void TstDuplicatesModel::exactModeDefaultsFalseAndTogglesVerification()
{
    Env env;
    QVERIFY(env.dir.isValid());
    const QByteArray smallPayload(100, 'S');
    const QByteArray largePayload(600 * 1024, 'L');
    writeFile(env.dir.filePath(QStringLiteral("s1.jpg")), smallPayload);
    writeFile(env.dir.filePath(QStringLiteral("s2.jpg")), smallPayload);
    writeFile(env.dir.filePath(QStringLiteral("v1.mp4")), largePayload);
    writeFile(env.dir.filePath(QStringLiteral("v2.mp4")), largePayload);
    env.seed({
        test::rec::file(u"s1.jpg", 2, Category::Image, smallPayload.size(), 1000),
        test::rec::file(u"s2.jpg", 3, Category::Image, smallPayload.size(), 1000),
        test::rec::file(u"v1.mp4", 4, Category::Video, largePayload.size(), 2000),
        test::rec::file(u"v2.mp4", 5, Category::Video, largePayload.size(), 2000),
    });

    auto controller = env.controller();
    InstanceGuard guard(controller.get());
    DuplicatesModel model;
    QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);

    QCOMPARE(model.exactMode(), false);

    // Small files (<= 512 KiB) are always exact-verified even in Fast mode.
    model.setViewKey(QStringLiteral("image"));
    model.setActive(true);
    QTRY_VERIFY(!model.busy());
    QCOMPARE(model.groupCount(), 1);
    QCOMPARE(model.verifiedExact(), true);

    // Large files (> 512 KiB) report Fast match (verifiedExact == false) until exactMode is toggled on.
    model.setViewKey(QStringLiteral("video"));
    QTRY_VERIFY(!model.busy());
    QCOMPARE(model.groupCount(), 1);
    QCOMPARE(model.verifiedExact(), false);

    QSignalSpy exactSpy(&model, &DuplicatesModel::exactModeChanged);
    model.setExactMode(true);
    QCOMPARE(exactSpy.count(), 1);
    QCOMPARE(model.exactMode(), true);
    QTRY_VERIFY(!model.busy());
    QCOMPARE(model.groupCount(), 1);
    QCOMPARE(model.verifiedExact(), true);
}

void TstDuplicatesModel::extraDuplicateIdsKeepsOldestThenShortest()
{
    Env env;
    QVERIFY(env.dir.isValid());
    QVERIFY(env.dir.isValid() && QDir(env.dir.path()).mkpath(QStringLiteral("sub")));

    const QByteArray payloadA(150, 'A');
    const QByteArray payloadB(250, 'B');
    writeFile(env.dir.filePath(QStringLiteral("a_new.jpg")), payloadA);
    writeFile(env.dir.filePath(QStringLiteral("b_old.jpg")), payloadA);
    writeFile(env.dir.filePath(QStringLiteral("c_mid.jpg")), payloadA);
    writeFile(env.dir.filePath(QStringLiteral("short.jpg")), payloadB);
    writeFile(env.dir.filePath(QStringLiteral("sub/deep_file.jpg")), payloadB);

    env.seed({
        test::rec::folder(u"sub", 10),
        test::rec::file(u"a_new.jpg", 2, Category::Image, payloadA.size(), 3000),
        test::rec::file(u"b_old.jpg", 3, Category::Image, payloadA.size(), 1000),
        test::rec::file(u"c_mid.jpg", 4, Category::Image, payloadA.size(), 2000),
        test::rec::file(u"deep_file.jpg", 5, Category::Image, payloadB.size(), 5000, 0, 10),
        test::rec::file(u"short.jpg", 6, Category::Image, payloadB.size(), 5000),
    });

    auto controller = env.controller();
    InstanceGuard guard(controller.get());
    DuplicatesModel model;
    QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);

    model.setViewKey(QStringLiteral("image"));
    model.setActive(true);
    QTRY_VERIFY(!model.busy());
    QCOMPARE(model.groupCount(), 2);
    QCOMPARE(model.count(), 5);

    // Check SizeBytesRole exposes raw logical bytes.
    bool saw150 = false;
    bool saw250 = false;
    std::unordered_map<QString, qint64> idByName;
    for (int row = 0; row < model.count(); ++row) {
        const QModelIndex idx = model.index(row, 0);
        const qint64 sz = model.data(idx, DuplicatesModel::SizeBytesRole).toLongLong();
        if (sz == 150)
            saw150 = true;
        if (sz == 250)
            saw250 = true;
        idByName.emplace(model.data(idx, DuplicatesModel::NameRole).toString(),
                         model.data(idx, DuplicatesModel::EntryIdRole).toLongLong());
    }
    QVERIFY(saw150 && saw250);

    const QVariantList extra = model.extraDuplicateIds();
    QCOMPARE(extra.size(), 3);
    QVERIFY(extra.contains(idByName[QStringLiteral("a_new.jpg")]));
    QVERIFY(extra.contains(idByName[QStringLiteral("c_mid.jpg")]));
    QVERIFY(!extra.contains(idByName[QStringLiteral("b_old.jpg")]));
    QVERIFY(extra.contains(idByName[QStringLiteral("deep_file.jpg")]));
    QVERIFY(!extra.contains(idByName[QStringLiteral("short.jpg")]));
}

void TstDuplicatesModel::entriesRemovedPrunesInPlaceWithoutRescan()
{
    Env env;
    QVERIFY(env.dir.isValid());
    const QByteArray pPayload(100, 'P');
    const QByteArray qPayload(200, 'Q');
    writeFile(env.dir.filePath(QStringLiteral("p1.jpg")), pPayload);
    writeFile(env.dir.filePath(QStringLiteral("p2.jpg")), pPayload);
    writeFile(env.dir.filePath(QStringLiteral("q1.jpg")), qPayload);
    writeFile(env.dir.filePath(QStringLiteral("q2.jpg")), qPayload);
    writeFile(env.dir.filePath(QStringLiteral("q3.jpg")), qPayload);

    env.seed({
        test::rec::file(u"p1.jpg", 2, Category::Image, pPayload.size(), 1000),
        test::rec::file(u"p2.jpg", 3, Category::Image, pPayload.size(), 2000),
        test::rec::file(u"q1.jpg", 4, Category::Image, qPayload.size(), 1000),
        test::rec::file(u"q2.jpg", 5, Category::Image, qPayload.size(), 2000),
        test::rec::file(u"q3.jpg", 6, Category::Image, qPayload.size(), 3000),
    });

    env.deleteFile = [](const std::u16string &, bool) {
        return LibraryController::DeleteItemOutcome{LibraryController::DeleteStatus::Ok, 0};
    };

    auto controller = env.controller();
    InstanceGuard guard(controller.get());
    DuplicatesModel model;
    QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);

    model.setViewKey(QStringLiteral("image"));
    model.setActive(true);
    QTRY_VERIFY(!model.busy());
    QCOMPARE(model.groupCount(), 2);
    QCOMPARE(model.count(), 5);

    std::unordered_map<QString, qint64> idByName;
    for (int row = 0; row < model.count(); ++row) {
        const QModelIndex idx = model.index(row, 0);
        idByName.emplace(model.data(idx, DuplicatesModel::NameRole).toString(),
                         model.data(idx, DuplicatesModel::EntryIdRole).toLongLong());
    }

    QSignalSpy busySpy(&model, &DuplicatesModel::busyChanged);
    QSignalSpy deleteDone(controller.get(), &LibraryController::deleteFinished);

    QVERIFY(controller->startDelete(
        QVariantList{idByName[QStringLiteral("p1.jpg")], idByName[QStringLiteral("q1.jpg")]}));
    QTRY_COMPARE(deleteDone.count(), 1);

    // Group of 2 vanished; group of 3 shrunk to 2; zero rescan triggered.
    QCOMPARE(busySpy.count(), 0);
    QCOMPARE(model.groupCount(), 1);
    QCOMPARE(model.count(), 2);

    // Single forgetEntry also prunes in-place without triggering a rescan.
    QSignalSpy forgotten(controller.get(), &LibraryController::entryForgotten);
    QVERIFY(controller->forgetEntry(idByName[QStringLiteral("q2.jpg")]));
    QTRY_COMPARE(forgotten.count(), 1);
    QCOMPARE(busySpy.count(), 0);
    QCOMPARE(model.groupCount(), 0);
    QCOMPARE(model.count(), 0);
    QCOMPARE(model.empty(), true);
}

void TstDuplicatesModel::verifySelectedForDeleteMatchingAndMismatch()
{
    Env env;
    QVERIFY(env.dir.isValid());
    const int size = 1024 * 1024; // 1 MiB > 512 KiB fast threshold
    const QByteArray matchPayload(size, 'M');
    const QByteArray diffBase(size, 'D');
    QByteArray diffFlipped = diffBase;
    // Offset 80 KiB sits strictly between edge head [0, 64 KiB) and first interior sample (160 KiB).
    diffFlipped[80 * 1024] = 'X';

    writeFile(env.dir.filePath(QStringLiteral("m1.mp4")), matchPayload);
    writeFile(env.dir.filePath(QStringLiteral("m2.mp4")), matchPayload);
    writeFile(env.dir.filePath(QStringLiteral("d1.mp4")), diffBase);
    writeFile(env.dir.filePath(QStringLiteral("d2.mp4")), diffFlipped);

    env.seed({
        test::rec::file(u"m1.mp4", 2, Category::Video, size, 1000),
        test::rec::file(u"m2.mp4", 3, Category::Video, size, 2000),
        test::rec::file(u"d1.mp4", 4, Category::Video, size, 1000),
        test::rec::file(u"d2.mp4", 5, Category::Video, size, 2000),
    });

    auto controller = env.controller();
    InstanceGuard guard(controller.get());
    DuplicatesModel model;
    QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);

    model.setViewKey(QStringLiteral("video"));
    model.setActive(true);
    QTRY_VERIFY(!model.busy());
    QCOMPARE(model.groupCount(), 2);
    QCOMPARE(model.verifiedExact(), false);

    std::unordered_map<QString, qint64> idByName;
    for (int row = 0; row < model.count(); ++row) {
        const QModelIndex idx = model.index(row, 0);
        idByName.emplace(model.data(idx, DuplicatesModel::NameRole).toString(),
                         model.data(idx, DuplicatesModel::EntryIdRole).toLongLong());
    }

    QSignalSpy verifySpy(&model, &DuplicatesModel::deleteVerificationFinished);
    const QVariantList matchIds{idByName[QStringLiteral("m2.mp4")]};
    model.verifySelectedForDelete(matchIds);
    QTRY_COMPARE(verifySpy.count(), 1);
    QCOMPARE(verifySpy.at(0).at(0).toBool(), true);
    QCOMPARE(verifySpy.at(0).at(1).toList(), matchIds);
    QCOMPARE(verifySpy.at(0).at(2).toString(), QString());
    QCOMPARE(model.verifyingForDelete(), false);

    verifySpy.clear();
    const QVariantList mismatchIds{idByName[QStringLiteral("d2.mp4")]};
    model.verifySelectedForDelete(mismatchIds);
    QTRY_COMPARE(verifySpy.count(), 1);
    QCOMPARE(verifySpy.at(0).at(0).toBool(), false);
    QVERIFY(!verifySpy.at(0).at(2).toString().isEmpty());
    QCOMPARE(model.verifyingForDelete(), false);
}

QTEST_GUILESS_MAIN(TstDuplicatesModel)
#include "tst_duplicatesmodel.moc"
