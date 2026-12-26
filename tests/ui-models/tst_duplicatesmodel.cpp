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

#include <memory>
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

QTEST_GUILESS_MAIN(TstDuplicatesModel)
#include "tst_duplicatesmodel.moc"
