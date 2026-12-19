#include "FakeLibrary.h"
#include "accio/locale/LocaleFormat.h"
#include "accio/text/NameText.h"
#include "accio/ui/LibraryController.h"
#include "accio/ui/Preferences.h"
#include "accio/ui/SearchModel.h"

#include <QAbstractItemModelTester>
#include <QPoint>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include <chrono>
#include <climits>
#include <memory>
#include <thread>

#ifdef _MSC_VER
#include <crtdbg.h>
#endif

using namespace accio;
using ui::LibraryController;
using ui::SearchModel;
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
    test::FakeScanner scanner;
    test::AllowAllPolicy policy;

    Env()
    {
        lib.matchKeyFn = [](const std::u16string &s) { return text::matchKey(s); };
        lib.sortKeyFn = [](const std::u16string &s) { return text::sortKey(s); };
    }

    std::unique_ptr<LibraryController> controller(bool withMakeReader = true)
    {
        LibraryController::Services s;
        s.reader = reader.get();
        s.makeWriter = [this] { return lib.makeWriter(); };
        if (withMakeReader)
            s.makeReader = [this] { return lib.makeReader(); };
        s.scanner = &scanner;
        s.policy = &policy;
        s.roots = {ui::ScanRoot{std::filesystem::path(u"D:\\"), volume(u"D:\\", 1)}};
        return std::make_unique<LibraryController>(s, prefs);
    }

    void seed(const std::vector<core::ScanRecord> &records)
    {
        std::vector<core::ScanRecord> all{test::rec::root(u"D:\\")};
        all.insert(all.end(), records.begin(), records.end());
        lib.seed(volume(u"D:\\", 1), all);
    }
};

struct InstanceGuard {
    explicit InstanceGuard(LibraryController *c) { LibraryController::setInstance(c); }
    ~InstanceGuard() { LibraryController::setInstance(nullptr); }
};

QString nameAt(const SearchModel &m, int row)
{
    return m.data(m.index(row, 0), SearchModel::NameRole).toString();
}

QList<QPoint> highlightsAt(const SearchModel &m, int row)
{
    QList<QPoint> out;
    const QVariantList list = m.data(m.index(row, 0), SearchModel::HighlightsRole).toList();
    for (const QVariant &v : list)
        out.append(v.toPoint());
    return out;
}

/// Waits without processing events until the fake has finished \p calls searches.
void spinUntilFinished(test::FakeLibrary &lib, int calls)
{
    for (int i = 0; i < 3000 && lib.searchFinished.load() < calls; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

} // namespace

class TstSearchModel : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();

    void typingQuicklyGivesOneSearch();
    void timerExistsOnlyWhileTyping();
    void staleFinishedResultIsIgnored();
    void slowSearchIsCancelledByANewQuery();
    void emptyQueryClearsAtOnce();
    void categoryChangeSearchesAgain();
    void multiTypeSelection();
    void matchCounts();
    void truncatedResult();
    void emptyFlag();
    void rolesOfARow();
    void highlights_data();
    void highlights();
    void highlightOfARowWithoutMatchIsEmpty();
    void stopKeepsTheRows();
    void stopDuringDebounce();
    void rerunsAfterCountsChangedAndForget();
    void noRerunDuringAScan();
    void noMakeReaderStaysEmpty();
    void destroyDuringGatedSearchDoesNotHang();
    void languageChangeUpdatesTextsWithoutReset();
    void oneResetPerResult();
    void unpluggedDriveRolesAndVolumesChanged();
    void sortOrderSortsResultsAndPersistsAcrossSearches();
    void libraryMutatedRerunsMatchingSearchOnly();
    void relevanceSortRanksBestMatchFirst();
    void separatorSplitFallbackFindsGluedQuery();
    void keyboardLayoutSwapFallback();
    void relaxedPartialKeywordMatchRanksByMatchCount();
    void foldersInSearchResults();
};

void TstSearchModel::initTestCase()
{
#ifdef _MSC_VER
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
    _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
#endif
}

void TstSearchModel::typingQuicklyGivesOneSearch()
{
    using namespace test::rec;
    Env env;
    env.seed({file(u"alpha.txt", 2, Category::Document), file(u"alphabet.txt", 3, Category::Document),
              file(u"beta.txt", 4, Category::Document)});
    auto c = env.controller();
    InstanceGuard guard(c.get());
    SearchModel model;
    QAbstractItemModelTester tester(&model);
    QSignalSpy busySpy(&model, &SearchModel::busyChanged);

    model.setQuery(QStringLiteral("a"));
    model.setQuery(QStringLiteral("al"));
    model.setQuery(QStringLiteral("alpha"));
    QVERIFY(model.busy());
    QCOMPARE(busySpy.count(), 1);
    QCOMPARE(env.lib.searchEntered.load(), 0); // still waiting for the typing pause

    QTRY_VERIFY(!model.busy());
    QCOMPARE(busySpy.count(), 2);
    QCOMPARE(env.lib.searchEntered.load(), 1);
    const auto specs = env.lib.searchSpecs();
    QCOMPARE(specs.size(), std::size_t(1));
    QCOMPARE(QString::fromUtf16(specs[0].text.data(), qsizetype(specs[0].text.size())),
             QStringLiteral("alpha"));
    QVERIFY(!specs[0].category.has_value());
    QCOMPARE(specs[0].limit, 2000);
    QCOMPARE(model.count(), 2);
    QCOMPARE(nameAt(model, 0), QStringLiteral("alpha.txt"));
    QCOMPARE(nameAt(model, 1), QStringLiteral("alphabet.txt"));
    QCOMPARE(model.countText(), QStringLiteral("2"));
}

void TstSearchModel::timerExistsOnlyWhileTyping()
{
    using namespace test::rec;
    Env env;
    env.seed({file(u"alpha.txt", 2, Category::Document)});
    auto c = env.controller();
    InstanceGuard guard(c.get());
    SearchModel model;
    QAbstractItemModelTester tester(&model);

    QCOMPARE(model.findChildren<QTimer *>().size(), 0);
    model.setQuery(QStringLiteral("alpha"));
    QCOMPARE(model.findChildren<QTimer *>().size(), 1);
    QTRY_VERIFY(!model.busy());
    QTRY_COMPARE(model.findChildren<QTimer *>().size(), 0);
}

void TstSearchModel::staleFinishedResultIsIgnored()
{
    using namespace test::rec;
    Env env;
    env.seed({file(u"alpha.txt", 2, Category::Document), file(u"beta.txt", 3, Category::Document)});
    auto c = env.controller();
    InstanceGuard guard(c.get());
    SearchModel model;
    QAbstractItemModelTester tester(&model);

    env.lib.searchOpen = false;
    model.setQuery(QStringLiteral("alpha"));
    QTRY_COMPARE(env.lib.searchEntered.load(), 1);
    env.lib.searchOpen = true;
    spinUntilFinished(env.lib, 1); // the result is posted, but this thread has not handled it yet
    QCOMPARE(env.lib.searchFinished.load(), 1);

    model.setQuery(QStringLiteral("beta"));
    QCoreApplication::processEvents(); // the old result arrives now and must be dropped
    QCOMPARE(model.count(), 0);
    QVERIFY(model.busy());

    QTRY_VERIFY(!model.busy());
    QCOMPARE(model.count(), 1);
    QCOMPARE(nameAt(model, 0), QStringLiteral("beta.txt"));
}

void TstSearchModel::slowSearchIsCancelledByANewQuery()
{
    using namespace test::rec;
    Env env;
    env.seed({file(u"alpha.txt", 2, Category::Document), file(u"beta.txt", 3, Category::Document)});
    auto c = env.controller();
    InstanceGuard guard(c.get());
    SearchModel model;
    QAbstractItemModelTester tester(&model);

    env.lib.searchOpen = false;
    model.setQuery(QStringLiteral("alpha"));
    QTRY_COMPARE(env.lib.searchEntered.load(), 1);

    model.setQuery(QStringLiteral("beta")); // sets the cancel flag of the first search
    QTRY_COMPARE(env.lib.searchFinished.load(), 1);
    QCOMPARE(env.lib.searchCancelFlags(), (std::vector<bool>{true}));
    QCOMPARE(model.count(), 0);
    QVERIFY(model.busy());

    env.lib.searchOpen = true;
    QTRY_VERIFY(!model.busy());
    QCOMPARE(env.lib.searchEntered.load(), 2);
    QCOMPARE(model.count(), 1);
    QCOMPARE(nameAt(model, 0), QStringLiteral("beta.txt"));
}

void TstSearchModel::emptyQueryClearsAtOnce()
{
    using namespace test::rec;
    Env env;
    env.seed({file(u"alpha.txt", 2, Category::Document), file(u"alpine.txt", 3, Category::Document)});
    auto c = env.controller();
    InstanceGuard guard(c.get());
    SearchModel model;
    QAbstractItemModelTester tester(&model);

    // Nothing typed yet: no call and no change.
    model.setQuery(QStringLiteral("   "));
    QVERIFY(!model.busy());
    QCOMPARE(model.findChildren<QTimer *>().size(), 0);

    model.setQuery(QStringLiteral("al"));
    QTRY_VERIFY(!model.busy());
    QCOMPARE(model.count(), 2);
    QCOMPARE(env.lib.searchEntered.load(), 1);

    QSignalSpy resetSpy(&model, &QAbstractItemModel::modelReset);
    QSignalSpy resultSpy(&model, &SearchModel::resultChanged);
    model.setQuery(QStringLiteral("alp"));
    QVERIFY(model.busy());
    model.setQuery(QString());
    QVERIFY(!model.busy());
    QCOMPARE(model.count(), 0);
    QCOMPARE(resetSpy.count(), 1);
    QVERIFY(resultSpy.count() >= 1);
    QVERIFY(!model.empty());
    QCOMPARE(model.matchCountText(QStringLiteral("all")), QStringLiteral("0"));

    QTest::qWait(250);
    QCOMPARE(env.lib.searchEntered.load(), 1); // no call for the empty query
    QCOMPARE(model.findChildren<QTimer *>().size(), 0);
}

void TstSearchModel::categoryChangeSearchesAgain()
{
    using namespace test::rec;
    Env env;
    env.seed({file(u"holiday.jpg", 2, Category::Image), file(u"holiday.txt", 3, Category::Document),
              file(u"holiday.mp4", 4, Category::Video)});
    auto c = env.controller();
    InstanceGuard guard(c.get());
    SearchModel model;
    QAbstractItemModelTester tester(&model);

    model.setQuery(QStringLiteral("holiday"));
    QTRY_VERIFY(!model.busy());
    QCOMPARE(model.count(), 3);

    QSignalSpy keySpy(&model, &SearchModel::categoryKeyChanged);
    model.setCategoryKey(QStringLiteral("image"));
    QCOMPARE(keySpy.count(), 1);
    QVERIFY(model.busy());
    QTRY_VERIFY(!model.busy());
    QCOMPARE(env.lib.searchEntered.load(), 2);
    QCOMPARE(model.count(), 1);
    QCOMPARE(nameAt(model, 0), QStringLiteral("holiday.jpg"));
    QVERIFY(env.lib.searchSpecs()[1].category.has_value());
    QCOMPARE(*env.lib.searchSpecs()[1].category, Category::Image);
    // The counts per category still cover every category.
    QCOMPARE(model.matchCountText(QStringLiteral("document")), QStringLiteral("1"));
    QCOMPARE(model.matchCountText(QStringLiteral("all")), QStringLiteral("3"));

    // "" and "all" mean the same search.
    model.setCategoryKey(QStringLiteral("all"));
    QTRY_VERIFY(!model.busy());
    QCOMPARE(env.lib.searchEntered.load(), 3);
    QCOMPARE(model.count(), 3);
    model.setCategoryKey(QString());
    QCOMPARE(keySpy.count(), 3);
    QVERIFY(!model.busy());
    QTest::qWait(200);
    QCOMPARE(env.lib.searchEntered.load(), 3);

    // An unknown key is refused.
    model.setCategoryKey(QStringLiteral("bogus"));
    QCOMPARE(model.categoryKey(), QString());
    QCOMPARE(keySpy.count(), 3);
}

void TstSearchModel::multiTypeSelection()
{
    using namespace test::rec;
    Env env;
    env.seed({file(u"holiday.jpg", 2, Category::Image), file(u"holiday.txt", 3, Category::Document),
              file(u"holiday.mp4", 4, Category::Video)});
    auto c = env.controller();
    InstanceGuard guard(c.get());
    SearchModel model;
    QAbstractItemModelTester tester(&model);
    const auto bit = [](Category cat) { return std::uint32_t{1} << int(cat); };

    model.setQuery(QStringLiteral("holiday"));
    QTRY_VERIFY(!model.busy());
    QCOMPARE(env.lib.searchEntered.load(), 1);
    QCOMPARE(env.lib.searchSpecs()[0].categoryMask, std::uint32_t(0));
    QVERIFY(model.isSelected(QStringLiteral("all")));
    QVERIFY(!model.isSelected(QStringLiteral("video")));

    QSignalSpy keysSpy(&model, &SearchModel::categoryKeysChanged);
    // Toggle on, in any order; the list keeps the fixed order and has no duplicates.
    model.toggleCategory(QStringLiteral("video"));
    QCOMPARE(model.categoryKeys(), QStringList{QStringLiteral("video")});
    QCOMPARE(model.categoryKey(), QStringLiteral("video"));
    QVERIFY(!model.isSelected(QStringLiteral("all")));
    QVERIFY(model.isSelected(QStringLiteral("video")));
    model.toggleCategory(QStringLiteral("image"));
    QCOMPARE(model.categoryKeys(), (QStringList{QStringLiteral("image"), QStringLiteral("video")}));
    QCOMPARE(model.categoryKey(), QString());
    QCOMPARE(keysSpy.count(), 2);
    QTRY_VERIFY(!model.busy());
    // One search per change (the first change was replaced by the second inside the debounce).
    QCOMPARE(env.lib.searchEntered.load(), 2);
    QCOMPARE(env.lib.searchSpecs()[1].categoryMask, bit(Category::Image) | bit(Category::Video));
    QCOMPARE(model.count(), 2);
    QCOMPARE(nameAt(model, 0), QStringLiteral("holiday.jpg"));
    QCOMPARE(nameAt(model, 1), QStringLiteral("holiday.mp4"));
    QCOMPARE(model.matchCountText(QStringLiteral("document")), QStringLiteral("1"));

    // Unknown keys are ignored and cause no search.
    model.toggleCategory(QStringLiteral("bogus"));
    model.setCategoryKeys({QStringLiteral("image"), QStringLiteral("video"), QStringLiteral("bogus")});
    QCOMPARE(keysSpy.count(), 2);
    QTest::qWait(250);
    QCOMPARE(env.lib.searchEntered.load(), 2);

    // Toggle off.
    model.toggleCategory(QStringLiteral("image"));
    QCOMPARE(model.categoryKey(), QStringLiteral("video"));
    QTRY_VERIFY(!model.busy());
    QCOMPARE(env.lib.searchEntered.load(), 3);
    QCOMPARE(model.count(), 1);

    // setCategoryKeys sorts and removes duplicates.
    model.setCategoryKeys({QStringLiteral("other"), QStringLiteral("audio"), QStringLiteral("audio")});
    QCOMPARE(model.categoryKeys(), (QStringList{QStringLiteral("audio"), QStringLiteral("other")}));
    QTRY_VERIFY(!model.busy());
    QCOMPARE(env.lib.searchSpecs().back().categoryMask, bit(Category::Audio) | bit(Category::Other));

    // All seven types equal the empty list.
    model.setCategoryKeys({QStringLiteral("folder"), QStringLiteral("image"), QStringLiteral("video"),
                           QStringLiteral("audio"), QStringLiteral("document"), QStringLiteral("archive"),
                           QStringLiteral("other")});
    QVERIFY(model.categoryKeys().isEmpty());
    QTRY_VERIFY(!model.busy());
    QCOMPARE(env.lib.searchSpecs().back().categoryMask, std::uint32_t(0));
    model.toggleCategory(QStringLiteral("folder"));
    model.toggleCategory(QStringLiteral("image"));
    model.toggleCategory(QStringLiteral("video"));
    model.toggleCategory(QStringLiteral("audio"));
    model.toggleCategory(QStringLiteral("document"));
    model.toggleCategory(QStringLiteral("archive"));
    QCOMPARE(model.categoryKeys().size(), 6);
    model.toggleCategory(QStringLiteral("other"));
    QVERIFY(model.categoryKeys().isEmpty());
    QTRY_VERIFY(!model.busy());

    // "all" and "" clear the list.
    model.toggleCategory(QStringLiteral("image"));
    QTRY_VERIFY(!model.busy());
    const int before = env.lib.searchEntered.load();
    model.toggleCategory(QStringLiteral("all"));
    QVERIFY(model.categoryKeys().isEmpty());
    QTRY_VERIFY(!model.busy());
    QCOMPARE(env.lib.searchEntered.load(), before + 1);
    model.toggleCategory(QStringLiteral("image"));
    model.toggleCategory(QString());
    QVERIFY(model.categoryKeys().isEmpty());
    QTRY_VERIFY(!model.busy());

    // The old property: one key sets the list; reading gives the single key or "".
    model.setCategoryKey(QStringLiteral("audio"));
    QCOMPARE(model.categoryKeys(), QStringList{QStringLiteral("audio")});
    model.toggleCategory(QStringLiteral("image"));
    QCOMPARE(model.categoryKey(), QString());
    model.setCategoryKey(QStringLiteral("document"));
    QCOMPARE(model.categoryKeys(), QStringList{QStringLiteral("document")});
    model.setCategoryKey(QStringLiteral("all"));
    QVERIFY(model.categoryKeys().isEmpty());
}

void TstSearchModel::matchCounts()
{
    using namespace test::rec;
    Env env;
    env.seed({file(u"holiday1.jpg", 2, Category::Image), file(u"holiday2.jpg", 3, Category::Image),
              file(u"holiday.txt", 4, Category::Document), file(u"holiday.zip", 5, Category::Archive),
              file(u"other.jpg", 6, Category::Image), folder(u"holiday folder", 7)});
    auto c = env.controller();
    InstanceGuard guard(c.get());
    SearchModel model;
    QAbstractItemModelTester tester(&model);

    model.setQuery(QStringLiteral("holiday"));
    QTRY_VERIFY(!model.busy());
    QCOMPARE(model.matchCountText(QStringLiteral("folder")), QStringLiteral("1"));
    QCOMPARE(model.matchCountText(QStringLiteral("image")), QStringLiteral("2"));
    QCOMPARE(model.matchCountText(QStringLiteral("document")), QStringLiteral("1"));
    QCOMPARE(model.matchCountText(QStringLiteral("archive")), QStringLiteral("1"));
    QCOMPARE(model.matchCountText(QStringLiteral("video")), QStringLiteral("0"));
    QCOMPARE(model.matchCountText(QStringLiteral("all")), QStringLiteral("5"));
    QCOMPARE(model.matchCountText(QString()), QStringLiteral("5"));
    QCOMPARE(model.matchCountText(QStringLiteral("bogus")), QStringLiteral("0"));

    env.prefs.setLanguage(QStringLiteral("fa"));
    QCOMPARE(model.matchCountText(QStringLiteral("folder")), QStringLiteral("\u06F1"));
    QCOMPARE(model.matchCountText(QStringLiteral("image")), QStringLiteral("\u06F2"));
    QCOMPARE(model.matchCountText(QStringLiteral("all")), QStringLiteral("\u06F5"));
}

void TstSearchModel::truncatedResult()
{
    using namespace test::rec;
    Env env;
    std::vector<core::ScanRecord> records;
    for (int i = 0; i < 2001; ++i) {
        const QString name = QStringLiteral("many%1.txt").arg(i, 4, 10, QLatin1Char('0'));
        records.push_back(file(name.toStdU16String(), 100 + std::uint64_t(i), Category::Document));
    }
    env.seed(records);
    auto c = env.controller();
    InstanceGuard guard(c.get());
    SearchModel model;
    QAbstractItemModelTester tester(&model);

    QVERIFY(!model.truncated());
    model.setQuery(QStringLiteral("many"));
    QTRY_VERIFY(!model.busy());
    QVERIFY(model.truncated());
    QCOMPARE(model.count(), 2000);
    QCOMPARE(model.countText(), QStringLiteral("2,000"));
    QCOMPARE(model.matchCountText(QStringLiteral("all")), QStringLiteral("2,001"));
    QVERIFY(!model.empty());

    model.setQuery(QStringLiteral("many0001"));
    QTRY_VERIFY(!model.busy());
    QVERIFY(!model.truncated());
    QCOMPARE(model.count(), 1);
}

void TstSearchModel::emptyFlag()
{
    using namespace test::rec;
    Env env;
    env.seed({file(u"alpha.txt", 2, Category::Document)});
    auto c = env.controller();
    InstanceGuard guard(c.get());
    SearchModel model;
    QAbstractItemModelTester tester(&model);

    QVERIFY(!model.empty()); // nothing typed
    model.setQuery(QStringLiteral("zzz"));
    QVERIFY(!model.empty()); // not done yet
    QTRY_VERIFY(!model.busy());
    QVERIFY(model.empty());
    QCOMPARE(model.count(), 0);

    model.setQuery(QStringLiteral("zzzz"));
    QVERIFY(!model.empty()); // a new search is waiting
    QTRY_VERIFY(!model.busy());
    QVERIFY(model.empty());

    model.setQuery(QStringLiteral("alpha"));
    QTRY_VERIFY(!model.busy());
    QVERIFY(!model.empty());
    QCOMPARE(model.count(), 1);

    model.setQuery(QStringLiteral("zzz"));
    QTRY_VERIFY(!model.busy());
    QVERIFY(model.empty());
    model.setQuery(QString());
    QVERIFY(!model.empty());
}

void TstSearchModel::rolesOfARow()
{
    using namespace test::rec;
    Env env;
    env.seed({file(u"setup.exe", 2, Category::Other, 2048, 1731504600000),
              file(u"setup.jpg", 3, Category::Image, 1536, 1731504600000),
              file(u"setup-cloud.jpg", 4, Category::Image, 10, 0, core::EntryFlags::OnlineOnly)});
    auto c = env.controller();
    InstanceGuard guard(c.get());
    SearchModel model;
    QAbstractItemModelTester tester(&model);

    model.setQuery(QStringLiteral("setup"));
    QTRY_VERIFY(!model.busy());
    QCOMPARE(model.count(), 3);

    // Name order by sort key: "setup-cloud.jpg", "setup.exe", "setup.jpg" (the fake's rule).
    QHash<QString, int> rowOf;
    for (int i = 0; i < model.count(); ++i)
        rowOf.insert(nameAt(model, i), i);
    const auto at = [&](const char *name, int role) {
        return model.data(model.index(rowOf.value(QString::fromLatin1(name)), 0), role);
    };

    QCOMPARE(at("setup.exe", SearchModel::EntryIdRole).toLongLong(), qint64(2));
    QCOMPARE(at("setup.exe", SearchModel::CategoryKeyRole).toString(), QStringLiteral("other"));
    QCOMPARE(at("setup.exe", SearchModel::ProgramRole).toBool(), true);
    QCOMPARE(at("setup.exe", SearchModel::OnlineOnlyRole).toBool(), false);
    QCOMPARE(at("setup.exe", SearchModel::SizeTextRole).toString(), QStringLiteral("2.0 KiB"));
    QCOMPARE(at("setup.exe", SearchModel::ThumbKeyRole).toString(), QString());
    QCOMPARE(at("setup.exe", SearchModel::DateTextRole).toString(),
             locale::formatDateTime(1731504600000, locale::Language::English, c->zone()));

    QCOMPARE(at("setup.jpg", SearchModel::ProgramRole).toBool(), false);
    QCOMPARE(at("setup.jpg", SearchModel::CategoryKeyRole).toString(), QStringLiteral("image"));
    QCOMPARE(at("setup.jpg", SearchModel::ThumbKeyRole).toString(),
             QStringLiteral("3/1731504600000/1536"));
    QCOMPARE(at("setup.jpg", SearchModel::SizeTextRole).toString(), QStringLiteral("1.5 KiB"));

    QCOMPARE(at("setup-cloud.jpg", SearchModel::OnlineOnlyRole).toBool(), true);
    QCOMPARE(at("setup-cloud.jpg", SearchModel::ThumbKeyRole).toString(), QString());

    QCOMPARE(model.entryIdAt(rowOf.value(QStringLiteral("setup.jpg"))), qint64(3));
    QCOMPARE(model.entryIdAt(-1), qint64(0));
    QCOMPARE(model.entryIdAt(3), qint64(0));
    QVERIFY(!model.data(model.index(3, 0), SearchModel::NameRole).isValid());

    const QHash<int, QByteArray> names = model.roleNames();
    for (const char *expected : {"entryId", "name", "sizeText", "dateText", "categoryKey", "program",
                                 "onlineOnly", "thumbKey", "highlights", "driveConnected",
                                 "driveLabel"}) {
        QVERIFY2(names.values().contains(expected), expected);
    }
}

void TstSearchModel::highlights_data()
{
    QTest::addColumn<QString>("name");
    QTest::addColumn<QString>("query");
    QTest::addColumn<QList<QPoint>>("expected");

    QTest::newRow("one word in the middle")
        << QStringLiteral("holiday_photo.jpg") << QStringLiteral("photo")
        << QList<QPoint>{QPoint(8, 5)};
    QTest::newRow("two words") << QStringLiteral("summer holiday photo.jpg")
                               << QStringLiteral("summer photo")
                               << QList<QPoint>{QPoint(0, 6), QPoint(15, 5)};
    QTest::newRow("words in the other order")
        << QStringLiteral("summer holiday photo.jpg") << QStringLiteral("photo summer")
        << QList<QPoint>{QPoint(0, 6), QPoint(15, 5)};
    QTest::newRow("overlapping occurrences are merged")
        << QStringLiteral("aaa.txt") << QStringLiteral("aa") << QList<QPoint>{QPoint(0, 3)};
    QTest::newRow("two separate occurrences")
        << QStringLiteral("abab.txt") << QStringLiteral("ab")
        << QList<QPoint>{QPoint(0, 2), QPoint(2, 2)};
    QTest::newRow("other letter case")
        << QStringLiteral("Report.PDF") << QStringLiteral("rEPORT") << QList<QPoint>{QPoint(0, 6)};
    QTest::newRow("name in capitals, extension matched")
        << QStringLiteral("Report.PDF") << QStringLiteral("pdf") << QList<QPoint>{QPoint(7, 3)};
    // Name: M, Yeh, ZWNJ, Khah, Waw, Alef, Heh, M, ".txt". The key has no ZWNJ.
    QTest::newRow("Persian name with ZWNJ inside the match")
        << QStringLiteral("\u0645\u06CC\u200C\u062E\u0648\u0627\u0647\u0645.txt")
        << QStringLiteral("\u0645\u06CC\u062E") << QList<QPoint>{QPoint(0, 4)};
}

void TstSearchModel::highlights()
{
    QFETCH(QString, name);
    QFETCH(QString, query);
    QFETCH(QList<QPoint>, expected);

    Env env;
    env.seed({test::rec::file(name.toStdU16String(), 2, Category::Document)});
    auto c = env.controller();
    InstanceGuard guard(c.get());
    SearchModel model;
    QAbstractItemModelTester tester(&model);

    model.setQuery(query);
    QTRY_VERIFY(!model.busy());
    QCOMPARE(model.count(), 1);
    QCOMPARE(highlightsAt(model, 0), expected);
}

void TstSearchModel::highlightOfARowWithoutMatchIsEmpty()
{
    Env env;
    env.seed({test::rec::file(u"readme.txt", 2, Category::Document)});
    env.lib.searchMatchesEverything = true;
    auto c = env.controller();
    InstanceGuard guard(c.get());
    SearchModel model;
    QAbstractItemModelTester tester(&model);

    model.setQuery(QStringLiteral("zzz"));
    QTRY_VERIFY(!model.busy());
    QCOMPARE(model.count(), 1);
    QVERIFY(model.data(model.index(0, 0), SearchModel::HighlightsRole).isValid());
    QVERIFY(highlightsAt(model, 0).isEmpty());
}

void TstSearchModel::stopKeepsTheRows()
{
    using namespace test::rec;
    Env env;
    env.seed({file(u"alpha.txt", 2, Category::Document), file(u"alpine.txt", 3, Category::Document),
              file(u"beta.txt", 4, Category::Document)});
    auto c = env.controller();
    InstanceGuard guard(c.get());
    SearchModel model;
    QAbstractItemModelTester tester(&model);

    model.setQuery(QStringLiteral("al"));
    QTRY_VERIFY(!model.busy());
    QCOMPARE(model.count(), 2);

    env.lib.searchOpen = false;
    model.setQuery(QStringLiteral("beta"));
    QTRY_COMPARE(env.lib.searchEntered.load(), 2);
    QVERIFY(model.busy());

    QSignalSpy resetSpy(&model, &QAbstractItemModel::modelReset);
    QSignalSpy busySpy(&model, &SearchModel::busyChanged);
    model.stop();
    QVERIFY(!model.busy());
    QCOMPARE(busySpy.count(), 1);
    QCOMPARE(model.count(), 2);
    QCOMPARE(nameAt(model, 0), QStringLiteral("alpha.txt"));

    QTRY_COMPARE(env.lib.searchFinished.load(), 2);
    QCOMPARE(env.lib.searchCancelFlags().back(), true);
    QTest::qWait(30);
    QCOMPARE(resetSpy.count(), 0);
    QCOMPARE(model.count(), 2);
    QVERIFY(!model.busy());
}

void TstSearchModel::stopDuringDebounce()
{
    using namespace test::rec;
    Env env;
    env.seed({file(u"alpha.txt", 2, Category::Document)});
    auto c = env.controller();
    InstanceGuard guard(c.get());
    SearchModel model;
    QAbstractItemModelTester tester(&model);

    model.setQuery(QStringLiteral("alpha"));
    QVERIFY(model.busy());
    model.stop();
    QVERIFY(!model.busy());
    QTest::qWait(250);
    QCOMPARE(model.findChildren<QTimer *>().size(), 0);
    QCOMPARE(env.lib.searchEntered.load(), 0);
    QCOMPARE(model.count(), 0);
}

void TstSearchModel::rerunsAfterCountsChangedAndForget()
{
    using namespace test::rec;
    Env env;
    env.seed({file(u"alpha.txt", 2, Category::Document)});
    auto c = env.controller();
    InstanceGuard guard(c.get());
    SearchModel model;
    QAbstractItemModelTester tester(&model);

    // Nothing typed: nothing to run again.
    c->refreshLibrary();
    QTest::qWait(200);
    QCOMPARE(env.lib.searchEntered.load(), 0);

    model.setQuery(QStringLiteral("alpha"));
    QTRY_VERIFY(!model.busy());
    QCOMPARE(env.lib.searchEntered.load(), 1);

    c->refreshLibrary(); // emits countsChanged
    QVERIFY(model.busy());
    QTRY_VERIFY(!model.busy());
    QCOMPARE(env.lib.searchEntered.load(), 2);

    emit c->entryForgotten(2);
    QVERIFY(model.busy());
    QTRY_VERIFY(!model.busy());
    QCOMPARE(env.lib.searchEntered.load(), 3);

    // Both signals close together still give one search.
    c->refreshLibrary();
    emit c->entryForgotten(2);
    QTRY_VERIFY(!model.busy());
    QCOMPARE(env.lib.searchEntered.load(), 4);
    const auto specs = env.lib.searchSpecs();
    QCOMPARE(QString::fromUtf16(specs.back().text.data(), qsizetype(specs.back().text.size())),
             QStringLiteral("alpha"));
}

void TstSearchModel::noRerunDuringAScan()
{
    using namespace test::rec;
    Env env;
    env.seed({file(u"alpha.txt", 2, Category::Document)});
    env.scanner.batches = {{root(u"D:\\"), file(u"alpha.txt", 10, Category::Document)},
                           {file(u"alpha2.txt", 11, Category::Document)}};
    env.scanner.allowedBatches = 1;
    auto c = env.controller();
    InstanceGuard guard(c.get());
    SearchModel model;
    QAbstractItemModelTester tester(&model);

    model.setQuery(QStringLiteral("alpha"));
    QTRY_VERIFY(!model.busy());
    QCOMPARE(env.lib.searchEntered.load(), 1);
    QCOMPARE(model.count(), 1);

    c->startScan();
    QTRY_COMPARE(env.scanner.batchesDelivered.load(), 1);
    QVERIFY(c->scanning());
    c->refreshLibrary();
    QTest::qWait(300); // the controller's own count timer also fires during this time
    QCOMPARE(env.lib.searchEntered.load(), 1);
    QVERIFY(!model.busy());

    env.scanner.allowedBatches = INT_MAX;
    QTRY_VERIFY(!c->scanning());
    QTRY_COMPARE(env.lib.searchEntered.load(), 2); // the final countsChanged
    QTRY_VERIFY(!model.busy());
    QCOMPARE(model.count(), 2);
}

void TstSearchModel::noMakeReaderStaysEmpty()
{
    using namespace test::rec;
    Env env;
    env.seed({file(u"alpha.txt", 2, Category::Document)});
    auto c = env.controller(false);
    InstanceGuard guard(c.get());
    SearchModel model;
    QAbstractItemModelTester tester(&model);
    QSignalSpy busySpy(&model, &SearchModel::busyChanged);

    model.setQuery(QStringLiteral("alpha"));
    QVERIFY(!model.busy());
    QTest::qWait(250);
    QVERIFY(!model.busy());
    QCOMPARE(busySpy.count(), 0);
    QCOMPARE(model.count(), 0);
    QCOMPARE(env.lib.searchEntered.load(), 0);
    QCOMPARE(model.findChildren<QTimer *>().size(), 0);
}

void TstSearchModel::destroyDuringGatedSearchDoesNotHang()
{
    using namespace test::rec;
    Env env;
    env.seed({file(u"alpha.txt", 2, Category::Document)});
    auto c = env.controller();
    InstanceGuard guard(c.get());
    auto model = std::make_unique<SearchModel>();

    env.lib.searchOpen = false;
    model->setQuery(QStringLiteral("alpha"));
    QTRY_COMPARE(env.lib.searchEntered.load(), 1);

    model.reset(); // cancels the search, wakes and joins the worker
    QCOMPARE(env.lib.searchFinished.load(), 1);
    QCoreApplication::processEvents(); // a late result of the dead model is dropped
}

void TstSearchModel::languageChangeUpdatesTextsWithoutReset()
{
    using namespace test::rec;
    Env env;
    env.seed({file(u"alpha1.txt", 2, Category::Document, 1536),
              file(u"alpha2.txt", 3, Category::Document, 1536)});
    auto c = env.controller();
    InstanceGuard guard(c.get());
    SearchModel model;
    QAbstractItemModelTester tester(&model);
    model.setQuery(QStringLiteral("alpha"));
    QTRY_VERIFY(!model.busy());
    QCOMPARE(model.countText(), QStringLiteral("2"));

    QSignalSpy resetSpy(&model, &QAbstractItemModel::modelReset);
    QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
    QSignalSpy resultSpy(&model, &SearchModel::resultChanged);
    env.prefs.setLanguage(QStringLiteral("fa"));
    QCOMPARE(resetSpy.count(), 0);
    QCOMPARE(changed.count(), 1);
    QCOMPARE(changed.at(0).at(1).value<QModelIndex>().row(), 1);
    QCOMPARE(resultSpy.count(), 1);
    QCOMPARE(model.countText(), QStringLiteral("\u06F2"));
    QCOMPARE(model.data(model.index(0, 0), SearchModel::SizeTextRole).toString(),
             locale::formatSize(1536, locale::Language::Persian));
}

void TstSearchModel::oneResetPerResult()
{
    using namespace test::rec;
    Env env;
    env.seed({file(u"alpha1.txt", 2, Category::Document), file(u"alpha2.txt", 3, Category::Document)});
    auto c = env.controller();
    InstanceGuard guard(c.get());
    SearchModel model;
    QAbstractItemModelTester tester(&model);
    QSignalSpy resetSpy(&model, &QAbstractItemModel::modelReset);
    QSignalSpy resultSpy(&model, &SearchModel::resultChanged);
    QSignalSpy busySpy(&model, &SearchModel::busyChanged);

    model.setQuery(QStringLiteral("alpha"));
    QTRY_VERIFY(!model.busy());
    QCOMPARE(resetSpy.count(), 1);
    QCOMPARE(resultSpy.count(), 1);
    QCOMPARE(busySpy.count(), 2);

    // The same rows again: still one reset per result.
    c->refreshLibrary();
    QTRY_COMPARE(resetSpy.count(), 2);
    QCOMPARE(model.count(), 2);
}

void TstSearchModel::unpluggedDriveRolesAndVolumesChanged()
{
    using namespace test::rec;
    Env env;
    core::VolumeInfo vD = volume(u"D:\\", 1);
    vD.label = u"Data";
    core::VolumeInfo vE = volume(u"E:\\", 2);
    vE.label = u"Backup 4TB";

    env.lib.seed(vD, {root(u"D:\\"), file(u"report_local.txt", 2, Category::Document)});
    env.lib.seed(vE, {root(u"E:\\"), file(u"report_usb.txt", 2, Category::Document)});

    test::FakeScanPlan plan;
    ui::DriveChoice choiceD;
    choiceD.root = {std::filesystem::path(u"D:\\"), vD};
    choiceD.included = true;
    plan.driveList = {choiceD};

    LibraryController::Services s;
    s.reader = env.reader.get();
    s.makeWriter = [&env] { return env.lib.makeWriter(); };
    s.makeReader = [&env] { return env.lib.makeReader(); };
    s.scanner = &env.scanner;
    s.plan = &plan;
    LibraryController c(s, env.prefs);
    InstanceGuard guard(&c);

    SearchModel model;
    QAbstractItemModelTester tester(&model);
    model.setQuery(QStringLiteral("report"));
    QTRY_VERIFY(!model.busy());
    QCOMPARE(model.count(), 2);

    QCOMPARE(nameAt(model, 0), QStringLiteral("report_local.txt"));
    QCOMPARE(model.data(model.index(0, 0), SearchModel::DriveConnectedRole).toBool(), true);
    QCOMPARE(model.data(model.index(0, 0), SearchModel::DriveLabelRole).toString(),
             QStringLiteral("Data (D:)"));

    QCOMPARE(nameAt(model, 1), QStringLiteral("report_usb.txt"));
    QCOMPARE(model.data(model.index(1, 0), SearchModel::DriveConnectedRole).toBool(), false);
    QCOMPARE(model.data(model.index(1, 0), SearchModel::DriveLabelRole).toString(),
             QStringLiteral("Backup 4TB (E:)"));

    QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
    ui::DriveChoice choiceE;
    choiceE.root = {std::filesystem::path(u"E:\\"), vE};
    choiceE.included = true;
    plan.driveList.push_back(choiceE);
    emit c.volumesChanged();

    QCOMPARE(changed.count(), 1);
    QVERIFY(changed.at(0).at(2).value<QList<int>>().contains(SearchModel::DriveConnectedRole));
    QCOMPARE(model.data(model.index(1, 0), SearchModel::DriveConnectedRole).toBool(), true);
}

void TstSearchModel::sortOrderSortsResultsAndPersistsAcrossSearches()
{
    using namespace test::rec;
    using Order = ui::FileListModel::SortOrder;
    Env env;
    // Ids in seed order: root=1, alpha=2, beta=3, gamma=4, delta=5, extra_alpha=6.
    env.seed({file(u"alpha.txt", 2, Category::Document, 100, 200),
              file(u"beta.txt", 3, Category::Document, 300, 100),
              file(u"gamma.txt", 4, Category::Document, 200, 300),
              file(u"delta.txt", 5, Category::Document, 300, 200),
              file(u"other_a.txt", 6, Category::Document, 50, 500),
              file(u"other_b.txt", 7, Category::Document, 500, 50)});
    auto c = env.controller();
    InstanceGuard guard(c.get());
    SearchModel model;
    QAbstractItemModelTester tester(&model);
    QSignalSpy orderSpy(&model, &SearchModel::sortOrderChanged);

    auto names = [&] {
        QStringList out;
        for (int i = 0; i < model.rowCount(); ++i)
            out << nameAt(model, i);
        return out;
    };

    QCOMPARE(model.sortOrder(), Order::NameAscending);
    model.setQuery(QStringLiteral("txt"));
    QTRY_VERIFY(!model.busy());
    QCOMPARE(names(),
             (QStringList{"alpha.txt", "beta.txt", "delta.txt", "gamma.txt", "other_a.txt", "other_b.txt"}));

    // NewestFirst: mtime desc, tie-break id desc (delta=5 before alpha=2).
    model.setSortOrder(Order::NewestFirst);
    QCOMPARE(orderSpy.count(), 1);
    QCOMPARE(names(),
             (QStringList{"other_a.txt", "gamma.txt", "delta.txt", "alpha.txt", "beta.txt", "other_b.txt"}));

    // LargestFirst: size desc, tie-break id desc (delta=5 before beta=3).
    model.setSortOrder(Order::LargestFirst);
    QCOMPARE(orderSpy.count(), 2);
    QCOMPARE(names(),
             (QStringList{"other_b.txt", "delta.txt", "beta.txt", "gamma.txt", "alpha.txt", "other_a.txt"}));

    // OldestFirst: mtime asc, tie-break id asc (alpha=2 before delta=5).
    model.setSortOrder(Order::OldestFirst);
    QCOMPARE(orderSpy.count(), 3);
    QCOMPARE(names(),
             (QStringList{"other_b.txt", "beta.txt", "alpha.txt", "delta.txt", "gamma.txt", "other_a.txt"}));

    // NameAscending restores canonical search order.
    model.setSortOrder(Order::NameAscending);
    QCOMPARE(orderSpy.count(), 4);
    QCOMPARE(names(),
             (QStringList{"alpha.txt", "beta.txt", "delta.txt", "gamma.txt", "other_a.txt", "other_b.txt"}));

    // Same order is a no-op.
    model.setSortOrder(Order::NameAscending);
    QCOMPARE(orderSpy.count(), 4);

    // Selected sortOrder persists into subsequent searches.
    model.setSortOrder(Order::LargestFirst);
    model.setQuery(QStringLiteral("other"));
    QTRY_VERIFY(!model.busy());
    QCOMPARE(names(), (QStringList{"other_b.txt", "other_a.txt"}));
}

void TstSearchModel::libraryMutatedRerunsMatchingSearchOnly()
{
    using namespace test::rec;
    Env env;
    env.seed({file(u"alpha.txt", 2, Category::Document, 10),
              file(u"photo.jpg", 3, Category::Image, 20)});
    auto c = env.controller();
    InstanceGuard guard(c.get());
    SearchModel model;
    QAbstractItemModelTester tester(&model);
    model.setCategoryKeys({QStringLiteral("document")});
    model.setQuery(QStringLiteral("alpha"));
    QTRY_VERIFY(!model.busy());
    QCOMPARE(model.rowCount(), 1);
    const int searchesBefore = env.lib.searchFinished.load();

    // Unrelated Image mutation -> no rerun
    emit c->libraryMutated(quint32{1} << int(Category::Image));
    QTest::qWait(180);
    QCOMPARE(env.lib.searchFinished.load(), searchesBefore);

    // Matching Document mutation -> reruns search
    core::IndexDelta d;
    d.volume = 1;
    d.upserts.push_back(file(u"alpha2.txt", 4, Category::Document, 30));
    QVERIFY(env.lib.applyDelta(d).ok);
    emit c->libraryMutated(quint32{1} << int(Category::Document));
    QTRY_COMPARE(model.rowCount(), 2);
}

void TstSearchModel::relevanceSortRanksBestMatchFirst()
{
    using namespace test::rec;
    using Order = ui::FileListModel::SortOrder;
    Env env;
    env.seed({file(u"000_subreport_202699.tmp", 2, Category::Document),
              file(u"annual_report_2026_backup_copy.pdf", 3, Category::Document),
              file(u"Report 2026.pdf", 4, Category::Document)});
    auto c = env.controller();
    InstanceGuard guard(c.get());
    SearchModel model;
    QAbstractItemModelTester tester(&model);

    QVERIFY(!model.sortByRelevance());
    model.setSortByRelevance(true);
    QVERIFY(model.sortByRelevance());

    model.setQuery(QStringLiteral("report 2026"));
    QTRY_VERIFY(!model.busy());
    QCOMPARE(model.count(), 3);
    QCOMPARE(nameAt(model, 0), QStringLiteral("Report 2026.pdf"));
    QCOMPARE(nameAt(model, 1), QStringLiteral("annual_report_2026_backup_copy.pdf"));
    QCOMPARE(nameAt(model, 2), QStringLiteral("000_subreport_202699.tmp"));

    // Selecting an explicit sort order disables relevance mode.
    model.setSortOrder(Order::NameAscending);
    QVERIFY(!model.sortByRelevance());
    QCOMPARE(nameAt(model, 0), QStringLiteral("000_subreport_202699.tmp"));

    // Re-enabling relevance restores best match order.
    model.setSortByRelevance(true);
    QCOMPARE(nameAt(model, 0), QStringLiteral("Report 2026.pdf"));
}

void TstSearchModel::separatorSplitFallbackFindsGluedQuery()
{
    using namespace test::rec;
    Env env;
    env.seed({file(u"Holiday Photo 2024.JPG", 2, Category::Image),
              file(u"other.txt", 3, Category::Document)});
    auto c = env.controller();
    InstanceGuard guard(c.get());
    SearchModel model;
    QAbstractItemModelTester tester(&model);

    model.setQuery(QStringLiteral("holiday_2024"));
    QTRY_VERIFY(!model.busy());
    QCOMPARE(model.count(), 1);
    QCOMPARE(nameAt(model, 0), QStringLiteral("Holiday Photo 2024.JPG"));
    QCOMPARE(model.effectiveQuery(), QStringLiteral("holiday 2024"));
    QVERIFY(!model.partialMatch());
    QCOMPARE(highlightsAt(model, 0), (QList<QPoint>{QPoint(0, 7), QPoint(14, 4)}));
}

void TstSearchModel::keyboardLayoutSwapFallback()
{
    using namespace test::rec;
    Env env;
    env.seed({file(u"\u0633\u0644\u0627\u0645 \u062F\u0646\u06CC\u0627.txt", 2, Category::Document),
              file(u"project_plan.pdf", 3, Category::Document)});
    auto c = env.controller();
    InstanceGuard guard(c.get());
    SearchModel model;
    QAbstractItemModelTester tester(&model);

    // Typed "sghl" with English layout -> matches "سلام دنیا.txt"
    model.setQuery(QStringLiteral("sghl"));
    QTRY_VERIFY(!model.busy());
    QCOMPARE(model.count(), 1);
    QCOMPARE(nameAt(model, 0), QStringLiteral("\u0633\u0644\u0627\u0645 \u062F\u0646\u06CC\u0627.txt"));
    QCOMPARE(model.effectiveQuery(), QStringLiteral("\u0633\u0644\u0627\u0645"));
    QVERIFY(!model.partialMatch());
    QCOMPARE(highlightsAt(model, 0), (QList<QPoint>{QPoint(0, 4)}));

    // Typed "حقختثزف" with Persian layout -> matches "project_plan.pdf"
    model.setQuery(QStringLiteral("\u062D\u0642\u062E\u062A\u062B\u0632\u0641"));
    QTRY_VERIFY(!model.busy());
    QCOMPARE(model.count(), 1);
    QCOMPARE(nameAt(model, 0), QStringLiteral("project_plan.pdf"));
    QCOMPARE(model.effectiveQuery(), QStringLiteral("project"));
    QVERIFY(!model.partialMatch());
    QCOMPARE(highlightsAt(model, 0), (QList<QPoint>{QPoint(0, 7)}));
}

void TstSearchModel::relaxedPartialKeywordMatchRanksByMatchCount()
{
    using namespace test::rec;
    Env env;
    env.seed({file(u"summer_notes.txt", 2, Category::Document),
              file(u"summer_2026_tehran.jpg", 3, Category::Image),
              file(u"unrelated.pdf", 4, Category::Document)});
    auto c = env.controller();
    InstanceGuard guard(c.get());
    SearchModel model;
    QAbstractItemModelTester tester(&model);
    model.setSortByRelevance(true);

    // None of the files has all 3 words; relaxed fallback matches 2/3 before 1/3.
    model.setQuery(QStringLiteral("summer vacation tehran"));
    QTRY_VERIFY(!model.busy());
    QVERIFY(model.partialMatch());
    QCOMPARE(model.count(), 2);
    QCOMPARE(nameAt(model, 0), QStringLiteral("summer_2026_tehran.jpg"));
    QCOMPARE(nameAt(model, 1), QStringLiteral("summer_notes.txt"));
    QCOMPARE(highlightsAt(model, 0), (QList<QPoint>{QPoint(0, 6), QPoint(12, 6)}));
}

void TstSearchModel::foldersInSearchResults()
{
    using namespace test::rec;
    Env env;
    // Root is seeded by env.seed as id=1 ("C:\") or we can include a matching root explicitly.
    core::ScanRecord matchingRoot = root(u"D:\\setup_root", 10);
    core::ScanRecord folderExe = file(u"setup.exe", 11, Category::Folder, 0, 1731504600000, 0, 10);
    core::ScanRecord fileExe = file(u"setup.exe", 12, Category::Other, 2048, 1731504600000, 0, 10);
    core::ScanRecord folderBackup = file(u"project_backup_2026", 13, Category::Folder, 0, 1731504600000, 0, 10);
    env.lib.seed({u"D:\\setup_root", u"Data", 9}, {matchingRoot, folderExe, fileExe, folderBackup});

    auto c = env.controller();
    InstanceGuard guard(c.get());
    SearchModel model;
    QAbstractItemModelTester tester(&model);

    // Search "setup": finds both folder "setup.exe" and file "setup.exe", never the root "D:\setup_root".
    model.setQuery(QStringLiteral("setup"));
    QTRY_VERIFY(!model.busy());
    QVERIFY(env.lib.searchSpecs().back().includeFolders);
    QCOMPARE(model.count(), 2);
    QCOMPARE(model.matchCountText(QStringLiteral("folder")), QStringLiteral("1"));
    QCOMPARE(model.matchCountText(QStringLiteral("other")), QStringLiteral("1"));
    QCOMPARE(model.matchCountText(QStringLiteral("all")), QStringLiteral("2"));

    int folderRow = -1;
    int fileRow = -1;
    for (int i = 0; i < model.count(); ++i) {
        if (model.data(model.index(i, 0), SearchModel::CategoryKeyRole).toString() == QLatin1String("folder"))
            folderRow = i;
        else
            fileRow = i;
    }
    QVERIFY(folderRow >= 0 && fileRow >= 0);
    QCOMPARE(model.data(model.index(folderRow, 0), SearchModel::ProgramRole).toBool(), false);
    QCOMPARE(model.data(model.index(folderRow, 0), SearchModel::SizeTextRole).toString(), QStringLiteral("0\u00A0B"));
    QCOMPARE(model.data(model.index(fileRow, 0), SearchModel::ProgramRole).toBool(), true);
    QCOMPARE(model.data(model.index(fileRow, 0), SearchModel::SizeTextRole).toString(), QStringLiteral("2.0\u00A0KiB"));

    // Filtering to "folder" chip returns only the folder.
    model.toggleCategory(QStringLiteral("folder"));
    QTRY_VERIFY(!model.busy());
    QCOMPARE(model.count(), 1);
    QCOMPARE(model.data(model.index(0, 0), SearchModel::CategoryKeyRole).toString(), QStringLiteral("folder"));

    // Separator split + relaxed partial match still finds folders.
    model.setQuery(QStringLiteral("project_2026"));
    QTRY_VERIFY(!model.busy());
    QCOMPARE(model.count(), 1);
    QCOMPARE(nameAt(model, 0), QStringLiteral("project_backup_2026"));

    // Live mutation on bit 0 (Category::Folder) refreshes an active "all" search.
    model.toggleCategory(QStringLiteral("all"));
    model.setQuery(QStringLiteral("setup"));
    QTRY_VERIFY(!model.busy());
    QCOMPARE(model.count(), 2);

    core::IndexDelta delta;
    delta.volume = 1;
    delta.upserts.push_back(file(u"setup_extra_dir", 14, Category::Folder, 0, 1731504600000, 0, 10));
    QVERIFY(env.lib.applyDelta(delta).ok);
    emit c->libraryMutated(quint32{1} << int(Category::Folder));
    QTRY_COMPARE(model.count(), 3);
}

QTEST_GUILESS_MAIN(TstSearchModel)
#include "tst_searchmodel.moc"
