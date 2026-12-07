#include "FakeLibrary.h"
#include "accio/locale/LocaleFormat.h"
#include "accio/ui/LibraryController.h"
#include "accio/ui/Preferences.h"
#include "accio/ui/SpaceModel.h"

#include <QAbstractItemModelTester>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <cmath>
#include <memory>

#ifdef _MSC_VER
#include <crtdbg.h>
#endif

using namespace accio;
using ui::LibraryController;
using ui::SpaceModel;
using core::Category;

namespace {

core::VolumeInfo volume(const char16_t *root, std::uint32_t serial)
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

    std::unique_ptr<LibraryController> controller()
    {
        LibraryController::Services s;
        s.reader = reader.get();
        return std::make_unique<LibraryController>(s, prefs);
    }

    /// Image 4096 bytes in 2 files, video 4096 in 1, document 2048 in 1: 10240 bytes, 4 files.
    void seedSample()
    {
        using namespace test::rec;
        lib.seed(volume(u"D:\\", 1),
                 {root(u"D:\\"), file(u"a.jpg", 2, Category::Image, 1024),
                  file(u"b.jpg", 3, Category::Image, 3072), file(u"m.mp4", 4, Category::Video, 4096),
                  file(u"t.pdf", 5, Category::Document, 2048), folder(u"Dir", 6)});
    }
};

struct InstanceGuard {
    explicit InstanceGuard(LibraryController *c) { LibraryController::setInstance(c); }
    ~InstanceGuard() { LibraryController::setInstance(nullptr); }
};

QVariant roleAt(const SpaceModel &m, int row, int role)
{
    return m.data(m.index(row, 0), role);
}

} // namespace

class TstSpaceModel : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();

    void sixRowsInOrderWithTexts();
    void persianTexts();
    void fractionsSumToOne();
    void emptyLibraryGivesZeroFractions();
    void changeSignalsAllRowsAndTotals();
    void noChangeNoSignal();
    void zeroSizeFileSignalsOnlyItsRow();
    void languageChangeUpdatesTexts();
    void outOfRangeRowsGiveNothing();
};

void TstSpaceModel::initTestCase()
{
#ifdef _MSC_VER
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
    _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
#endif
}

void TstSpaceModel::sixRowsInOrderWithTexts()
{
    Env env;
    env.seedSample();
    auto c = env.controller();
    InstanceGuard guard(c.get());
    SpaceModel model;
    QAbstractItemModelTester tester(&model);

    QCOMPARE(model.rowCount(), 6);
    const QStringList keys{"image", "video", "audio", "document", "archive", "other"};
    const QList<qint64> bytes{4096, 4096, 0, 2048, 0, 0};
    const QStringList bytesText{"4.0\u00A0KiB", "4.0\u00A0KiB", "0\u00A0B", "2.0\u00A0KiB",
                                "0\u00A0B",     "0\u00A0B"};
    const QStringList countText{"2", "1", "0", "1", "0", "0"};
    const QList<double> fractions{0.4, 0.4, 0.0, 0.2, 0.0, 0.0};
    for (int row = 0; row < 6; ++row) {
        QCOMPARE(roleAt(model, row, SpaceModel::KeyRole).toString(), keys[row]);
        QCOMPARE(roleAt(model, row, SpaceModel::BytesRole).toLongLong(), bytes[row]);
        QCOMPARE(roleAt(model, row, SpaceModel::BytesTextRole).toString(), bytesText[row]);
        QCOMPARE(roleAt(model, row, SpaceModel::CountTextRole).toString(), countText[row]);
        QVERIFY(std::abs(roleAt(model, row, SpaceModel::FractionRole).toDouble() - fractions[row])
                < 1e-9);
    }
    QCOMPARE(model.totalBytesText(), QStringLiteral("10\u00A0KiB"));
    QCOMPARE(model.totalCountText(), QStringLiteral("4"));

    const QHash<int, QByteArray> names = model.roleNames();
    for (const char *expected : {"key", "bytes", "bytesText", "countText", "fraction"})
        QVERIFY2(names.values().contains(expected), expected);
}

void TstSpaceModel::persianTexts()
{
    Env env;
    env.seedSample();
    auto c = env.controller();
    InstanceGuard guard(c.get());
    SpaceModel model;
    QAbstractItemModelTester tester(&model);

    env.prefs.setLanguage(QStringLiteral("fa"));
    QCOMPARE(roleAt(model, 0, SpaceModel::CountTextRole).toString(), QStringLiteral("\u06F2"));
    QCOMPARE(roleAt(model, 0, SpaceModel::BytesTextRole).toString(),
             locale::formatSize(4096, locale::Language::Persian));
    QCOMPARE(roleAt(model, 0, SpaceModel::BytesTextRole).toString().left(1),
             QStringLiteral("\u06F4"));
    QCOMPARE(model.totalCountText(), QStringLiteral("\u06F4"));
    QCOMPARE(model.totalBytesText(), locale::formatSize(10240, locale::Language::Persian));
    // The key and the bytes do not depend on the language.
    QCOMPARE(roleAt(model, 0, SpaceModel::KeyRole).toString(), QStringLiteral("image"));
    QCOMPARE(roleAt(model, 0, SpaceModel::BytesRole).toLongLong(), qint64(4096));
}

void TstSpaceModel::fractionsSumToOne()
{
    Env env;
    env.seedSample();
    auto c = env.controller();
    InstanceGuard guard(c.get());
    SpaceModel model;
    QAbstractItemModelTester tester(&model);

    double sum = 0;
    for (int row = 0; row < 6; ++row)
        sum += roleAt(model, row, SpaceModel::FractionRole).toDouble();
    QVERIFY(std::abs(sum - 1.0) < 1e-9);
}

void TstSpaceModel::emptyLibraryGivesZeroFractions()
{
    Env env;
    auto c = env.controller();
    InstanceGuard guard(c.get());
    SpaceModel model;
    QAbstractItemModelTester tester(&model);

    for (int row = 0; row < 6; ++row) {
        QCOMPARE(roleAt(model, row, SpaceModel::FractionRole).toDouble(), 0.0);
        QCOMPARE(roleAt(model, row, SpaceModel::BytesRole).toLongLong(), qint64(0));
    }
    QCOMPARE(model.totalBytesText(), QStringLiteral("0\u00A0B"));
    QCOMPARE(model.totalCountText(), QStringLiteral("0"));
}

void TstSpaceModel::changeSignalsAllRowsAndTotals()
{
    using namespace test::rec;
    Env env;
    env.seedSample();
    auto c = env.controller();
    InstanceGuard guard(c.get());
    SpaceModel model;
    QAbstractItemModelTester tester(&model);
    QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
    QSignalSpy resetSpy(&model, &QAbstractItemModel::modelReset);
    QSignalSpy totals(&model, &SpaceModel::totalsChanged);

    // 2048 more bytes of audio on another volume.
    env.lib.seed(volume(u"E:\\", 2), {root(u"E:\\", 50), file(u"s.mp3", 51, Category::Audio, 2048, 0, 0, 50)});
    c->refreshLibrary();

    QCOMPARE(resetSpy.count(), 0);
    QCOMPARE(changed.count(), 1);
    QCOMPARE(changed.at(0).at(0).value<QModelIndex>().row(), 0);
    QCOMPARE(changed.at(0).at(1).value<QModelIndex>().row(), 5);
    QCOMPARE(totals.count(), 1);
    QCOMPARE(model.totalBytesText(), QStringLiteral("12\u00A0KiB"));
    QCOMPARE(model.totalCountText(), QStringLiteral("5"));
    QCOMPARE(roleAt(model, 2, SpaceModel::BytesRole).toLongLong(), qint64(2048));
    QVERIFY(std::abs(roleAt(model, 0, SpaceModel::FractionRole).toDouble() - 4096.0 / 12288.0) < 1e-9);
}

void TstSpaceModel::noChangeNoSignal()
{
    Env env;
    env.seedSample();
    auto c = env.controller();
    InstanceGuard guard(c.get());
    SpaceModel model;
    QAbstractItemModelTester tester(&model);
    QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
    QSignalSpy totals(&model, &SpaceModel::totalsChanged);

    c->refreshLibrary(); // countsChanged without a change of the counts
    QCOMPARE(changed.count(), 0);
    QCOMPARE(totals.count(), 0);
}

void TstSpaceModel::zeroSizeFileSignalsOnlyItsRow()
{
    using namespace test::rec;
    Env env;
    env.seedSample();
    auto c = env.controller();
    InstanceGuard guard(c.get());
    SpaceModel model;
    QAbstractItemModelTester tester(&model);
    QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
    QSignalSpy totals(&model, &SpaceModel::totalsChanged);

    // The total bytes stay equal, so no fraction changes; only the archive count does.
    env.lib.seed(volume(u"E:\\", 2), {root(u"E:\\", 50), file(u"z.zip", 51, Category::Archive, 0, 0, 0, 50)});
    c->refreshLibrary();

    QCOMPARE(changed.count(), 1);
    QCOMPARE(changed.at(0).at(0).value<QModelIndex>().row(), 4);
    QCOMPARE(changed.at(0).at(1).value<QModelIndex>().row(), 4);
    QCOMPARE(roleAt(model, 4, SpaceModel::CountTextRole).toString(), QStringLiteral("1"));
    QCOMPARE(totals.count(), 1); // the total count changed
    QCOMPARE(model.totalCountText(), QStringLiteral("5"));
}

void TstSpaceModel::languageChangeUpdatesTexts()
{
    Env env;
    env.seedSample();
    auto c = env.controller();
    InstanceGuard guard(c.get());
    SpaceModel model;
    QAbstractItemModelTester tester(&model);
    QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
    QSignalSpy resetSpy(&model, &QAbstractItemModel::modelReset);
    QSignalSpy totals(&model, &SpaceModel::totalsChanged);

    env.prefs.setLanguage(QStringLiteral("fa"));
    QCOMPARE(resetSpy.count(), 0);
    QCOMPARE(changed.count(), 1);
    QCOMPARE(changed.at(0).at(2).value<QList<int>>(),
             (QList<int>{SpaceModel::BytesTextRole, SpaceModel::CountTextRole}));
    QCOMPARE(totals.count(), 1);
}

void TstSpaceModel::outOfRangeRowsGiveNothing()
{
    Env env;
    env.seedSample();
    auto c = env.controller();
    InstanceGuard guard(c.get());
    SpaceModel model;
    QAbstractItemModelTester tester(&model);

    QVERIFY(!model.data(model.index(6, 0), SpaceModel::KeyRole).isValid());
    QVERIFY(!model.data(QModelIndex(), SpaceModel::KeyRole).isValid());
    QCOMPARE(model.rowCount(model.index(0, 0)), 0);
}

QTEST_GUILESS_MAIN(TstSpaceModel)
#include "tst_spacemodel.moc"
