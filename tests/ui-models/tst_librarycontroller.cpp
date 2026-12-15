#include "FakeLibrary.h"
#include "accio/ui/FileListModel.h"
#include "accio/ui/LibraryController.h"
#include "accio/ui/Preferences.h"

#include <QAbstractItemModelTester>
#include <QDateTime>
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
using State = LibraryController::State;
using Outcome = LibraryController::OpenOutcome;

namespace {

core::VolumeInfo volume(const char16_t *root, std::uint32_t serial)
{
    core::VolumeInfo info;
    info.rootPath = root;
    info.serial = serial;
    return info;
}

// Three batches: 2 + 3 + 2 = 7 files, plus one folder and the root.
test::FakeScanner::Batches threeBatches()
{
    using namespace test::rec;
    using core::Category;
    return {{root(u"D:\\"), file(u"a.jpg", 2, Category::Image, 100),
             file(u"b.mp4", 3, Category::Video, 200), folder(u"Photos", 4)},
            {file(u"c.mp3", 5, Category::Audio), file(u"d.pdf", 6, Category::Document),
             file(u"e.zip", 7, Category::Archive)},
            {file(u"f.exe", 8, Category::Other), file(u"g.png", 9, Category::Image)}};
}

// One fixture object per test: store, services and preferences.
struct Env {
    QTemporaryDir dir;
    QSettings settings{dir.filePath(QStringLiteral("s.ini")), QSettings::IniFormat};
    ui::Preferences prefs{settings, ui::Preferences::SystemFacts{}};
    test::FakeLibrary lib;
    std::unique_ptr<core::ILibraryReader> reader = lib.makeReader();
    test::FakeScanner scanner;
    test::AllowAllPolicy policy;
    std::vector<std::u16string> opened;
    std::vector<std::u16string> shown;
    Outcome openResult = Outcome::Ok;
    Outcome showResult = Outcome::NoAssociation;
    test::FakeScanPlan plan;
    bool usePlan = false;
    qint64 clockMs = 0;

    Env() { scanner.batches = threeBatches(); }

    LibraryController::Services services(bool withRoots = true)
    {
        LibraryController::Services s;
        s.reader = reader.get();
        s.makeWriter = [this] { return lib.makeWriter(); };
        s.scanner = &scanner;
        s.policy = &policy;
        if (withRoots)
            s.roots = {ui::ScanRoot{"D:\\", volume(u"D:\\", 1)}};
        s.openFile = [this](const std::u16string &path) {
            opened.push_back(path);
            return openResult;
        };
        s.showInFolder = [this](const std::u16string &path) {
            shown.push_back(path);
            return showResult;
        };
        if (usePlan)
            s.plan = &plan;
        if (clockMs != 0)
            s.nowMs = [this] { return clockMs; };
        return s;
    }

    std::unique_ptr<LibraryController> controller(bool withRoots = true)
    {
        return std::make_unique<LibraryController>(services(withRoots), prefs);
    }
};

} // namespace

class TstLibraryController : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();

    void initialStateEmpty();
    void initialStateReady();
    void scanOfThreeBatches();
    void startScanIsIgnoredWhileScanning();
    void startScanIsIgnoredWithoutRootsOrServices();
    void cancelStopsTheScan();
    void destroyDuringScanDoesNotHang();
    void beginVolumeZeroSkipsTheRoot();
    void unreadableFoldersAreCounted();
    void openAndShowPassTheFullPath();
    void unknownEntryIsNotFound();
    void missingFunctionFails();
    void entryFolderExamples();
    void foundFilesTextInBothLanguages();
    void languageChangedIsForwarded();
    void rootNamesAreTheVolumePaths();

    void scanTakesRootsAndPolicyFromThePlan();
    void planChangeDuringScanDoesNotAffectIt();
    void noIncludedDriveDoesNothing();
    void unreadableListIsListedAndCapped();
    void forgetEntryRemovesTheEntry();
    void forgetEntryIsRefused();
    void forgetUnknownEntryEmitsNothing();
    void openAndShowForgetAMissingFile();
    void removeVolumeRemovesTheVolume();
    void removeVolumeIsRefusedWhileScanning();
    void volumesChangedAtTheEndOfAScan();
    void nowMsComesFromTheServiceOrTheClock();
    void refreshLibraryAlwaysEmitsCounts();
    void destroyDuringMaintenanceDoesNotHang();

    void unpluggedDriveC1();
    void unpluggedDriveC2();
    void unpluggedDriveC3();
    void unpluggedDriveC4();
    void unpluggedDriveC5();
    void unpluggedDriveC6();
    void unpluggedDriveC7();
    void unpluggedDriveC8();
    void unpluggedDriveRootPrefixBoundary();
    void quickFoldersAndOpenQuickFolder();
    void startupCatchUpNtfsAndExfat();
    void updatingFlagAppearsAfterOneSecond();
    void liveEventsCoalesceAndMutateLibrary();
    void overflowTriggersCatchUpAndSelfDeleteSuppressed();
    void startScanCancelsRunningCatchUp();
    void cancelQueuedFullScanExitsScanningState();
};

void TstLibraryController::initTestCase()
{
#ifdef _MSC_VER
    // A failed debug assertion must write to stderr, never open a dialog.
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
    _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
#endif
}

void TstLibraryController::initialStateEmpty()
{
    Env env;
    auto c = env.controller();
    QCOMPARE(c->state(), State::Empty);
    QVERIFY(!c->scanning());
    QCOMPARE(c->foundFiles(), 0);
    QCOMPARE(c->counts().totalFiles(), 0);
}

void TstLibraryController::initialStateReady()
{
    Env env;
    env.lib.seed(volume(u"D:\\", 1), threeBatches()[0]);
    auto c = env.controller();
    QCOMPARE(c->state(), State::Ready);
    QCOMPARE(c->counts().totalFiles(), 2);

    // Only a folder in the index is also "Ready" (rule: any folder count above 0).
    Env folderOnly;
    folderOnly.lib.seed(volume(u"D:\\", 1), {test::rec::root(u"D:\\")});
    auto f = folderOnly.controller();
    QCOMPARE(f->state(), State::Ready);

    // No reader: counts stay zero.
    LibraryController::Services none;
    LibraryController noReader(none, env.prefs);
    QCOMPARE(noReader.state(), State::Empty);
}

void TstLibraryController::scanOfThreeBatches()
{
    Env env;
    auto c = env.controller();
    std::vector<State> phases;
    connect(c.get(), &LibraryController::stateChanged, this,
            [&] { phases.push_back(c->state()); });
    QSignalSpy counts(c.get(), &LibraryController::countsChanged);
    QSignalSpy progress(c.get(), &LibraryController::progressChanged);

    c->startScan();
    QCOMPARE(c->state(), State::Scanning);
    QVERIFY(c->scanning());
    QTRY_COMPARE(c->state(), State::Ready);

    QCOMPARE(phases, (std::vector<State>{State::Scanning, State::Ready}));
    QCOMPARE(c->foundFiles(), 7);
    QCOMPARE(c->foundFilesText(), QStringLiteral("7"));
    QVERIFY(counts.count() >= 1);
    QVERIFY(progress.count() >= 2);
    QCOMPARE(c->counts(), env.reader->counts());
    QCOMPARE(c->counts().totalFiles(), 7);
    QCOMPARE(env.lib.finishCalls.load(), 1);
    QCOMPARE(env.lib.writersCreated.load(), 1);
    QCOMPARE(env.lib.writersDestroyed.load(), 1);
    QCOMPARE(c->unreadableFolders(), 0);
}

void TstLibraryController::startScanIsIgnoredWhileScanning()
{
    Env env;
    env.scanner.allowedBatches = 1;
    auto c = env.controller();
    QSignalSpy state(c.get(), &LibraryController::stateChanged);

    c->startScan();
    QTRY_COMPARE(env.scanner.batchesDelivered.load(), 1);
    c->startScan();
    QCOMPARE(state.count(), 1);

    env.scanner.allowedBatches = INT_MAX;
    QTRY_COMPARE(c->state(), State::Ready);
    QCOMPARE(env.scanner.scanCalls.load(), 1);
    QCOMPARE(env.lib.writersCreated.load(), 1);
}

void TstLibraryController::startScanIsIgnoredWithoutRootsOrServices()
{
    Env env;
    auto noRoots = env.controller(false);
    noRoots->startScan();
    QCOMPARE(noRoots->state(), State::Empty);

    LibraryController::Services s = env.services();
    s.scanner = nullptr;
    LibraryController noScanner(s, env.prefs);
    noScanner.startScan();
    QCOMPARE(noScanner.state(), State::Empty);

    s = env.services();
    s.makeWriter = nullptr;
    LibraryController noWriter(s, env.prefs);
    noWriter.startScan();
    QCOMPARE(noWriter.state(), State::Empty);

    s = env.services();
    s.policy = nullptr;
    LibraryController noPolicy(s, env.prefs);
    noPolicy.startScan();
    QCOMPARE(noPolicy.state(), State::Empty);
    QCOMPARE(env.scanner.scanCalls.load(), 0);
}

void TstLibraryController::cancelStopsTheScan()
{
    Env env;
    env.scanner.allowedBatches = 1;
    auto c = env.controller();

    c->startScan();
    QTRY_COMPARE(env.scanner.batchesDelivered.load(), 1);
    c->cancelScan();
    QTRY_COMPARE(c->state(), State::Ready); // batch 1 is stored, so the index has entries

    QCOMPARE(c->foundFiles(), 2);
    QVERIFY(c->foundFiles() < 7);
    QCOMPARE(env.lib.finishCalls.load(), 0);
    QCOMPARE(env.lib.writersDestroyed.load(), 1);
}

void TstLibraryController::destroyDuringScanDoesNotHang()
{
    Env env;
    env.scanner.allowedBatches = 1;
    auto c = env.controller();
    c->startScan();
    QTRY_COMPARE(env.scanner.batchesDelivered.load(), 1);

    c.reset(); // sets the cancel flag and joins the scan thread
    QCOMPARE(env.lib.writersDestroyed.load(), 1);
    QCOMPARE(env.lib.finishCalls.load(), 0);
    QCoreApplication::processEvents(); // queued calls of the dead controller are dropped
}

void TstLibraryController::beginVolumeZeroSkipsTheRoot()
{
    Env env;
    env.lib.failBegin = {u"D:\\"};
    LibraryController::Services s = env.services();
    s.roots = {ui::ScanRoot{"D:\\", volume(u"D:\\", 1)}, ui::ScanRoot{"E:\\", volume(u"E:\\", 2)}};
    LibraryController c(s, env.prefs);

    c.startScan();
    QTRY_COMPARE(c.state(), State::Ready);
    QCOMPARE(env.lib.beginCalls.load(), 2);
    QCOMPARE(env.scanner.scanCalls.load(), 1);
    QCOMPARE(env.lib.finishCalls.load(), 1);
}

void TstLibraryController::unreadableFoldersAreCounted()
{
    Env env;
    env.scanner.unreadablePerRoot = 3;
    auto c = env.controller();
    c->startScan();
    QTRY_COMPARE(c->state(), State::Ready);
    QCOMPARE(c->unreadableFolders(), 3);
}

namespace {
qint64 idOf(core::ILibraryReader &reader, const QString &name)
{
    auto view = reader.openView(core::ViewSpec{});
    for (const core::EntryRow &row : view->rows(0, 100)) {
        if (QString::fromUtf16(row.name.data(), qsizetype(row.name.size())) == name)
            return row.id;
    }
    return 0;
}
} // namespace

void TstLibraryController::openAndShowPassTheFullPath()
{
    Env env;
    env.lib.seed(volume(u"D:\\", 1), threeBatches()[0]);
    auto c = env.controller();
    const qint64 id = idOf(*env.reader, QStringLiteral("a.jpg"));
    QVERIFY(id != 0);

    QCOMPARE(c->openEntry(id), Outcome::Ok);
    QCOMPARE(c->showEntryInFolder(id), Outcome::NoAssociation);
    QCOMPARE(env.opened, (std::vector<std::u16string>{u"D:\\a.jpg"}));
    QCOMPARE(env.shown, (std::vector<std::u16string>{u"D:\\a.jpg"}));
}

void TstLibraryController::unknownEntryIsNotFound()
{
    Env env;
    auto c = env.controller();
    QCOMPARE(c->openEntry(9999), Outcome::NotFound);
    QCOMPARE(c->showEntryInFolder(9999), Outcome::NotFound);
    QCOMPARE(c->entryFolder(9999), QString());
    QVERIFY(env.opened.empty());
    QVERIFY(env.shown.empty());

    LibraryController::Services none;
    LibraryController noReader(none, env.prefs);
    QCOMPARE(noReader.openEntry(1), Outcome::NotFound);
}

void TstLibraryController::missingFunctionFails()
{
    Env env;
    env.lib.seed(volume(u"D:\\", 1), threeBatches()[0]);
    LibraryController::Services s = env.services();
    s.openFile = nullptr;
    s.showInFolder = nullptr;
    LibraryController c(s, env.prefs);
    const qint64 id = idOf(*env.reader, QStringLiteral("a.jpg"));
    QCOMPARE(c.openEntry(id), Outcome::Failed);
    QCOMPARE(c.showEntryInFolder(id), Outcome::Failed);
}

void TstLibraryController::entryFolderExamples()
{
    using namespace test::rec;
    Env env;
    env.lib.seed(volume(u"D:\\", 1),
                 {root(u"D:\\"), file(u"a.jpg", 2, core::Category::Image),
                  folder(u"Photos", 3), file(u"p.jpg", 4, core::Category::Image, 0, 0, 0, 3)});
    auto c = env.controller();
    QCOMPARE(c->entryFolder(idOf(*env.reader, QStringLiteral("a.jpg"))), QStringLiteral("D:\\"));
    QCOMPARE(c->entryFolder(idOf(*env.reader, QStringLiteral("p.jpg"))),
             QStringLiteral("D:\\Photos"));
}

void TstLibraryController::foundFilesTextInBothLanguages()
{
    using namespace test::rec;
    Env env;
    std::vector<core::ScanRecord> batch{root(u"D:\\")};
    for (std::uint64_t i = 0; i < 1500; ++i)
        batch.push_back(file(u"f" + std::u16string(1, char16_t(u'a' + i % 26)) + u"x", 10 + i,
                             core::Category::Image));
    env.scanner.batches = {batch};
    auto c = env.controller();
    c->startScan();
    QTRY_COMPARE(c->state(), State::Ready);

    QCOMPARE(c->foundFilesText(), QStringLiteral("1,500"));
    env.prefs.setLanguage(QStringLiteral("fa"));
    QCOMPARE(c->language(), locale::Language::Persian);
    QCOMPARE(c->foundFilesText(), QStringLiteral("\u06F1\u066C\u06F5\u06F0\u06F0"));
    env.prefs.setLanguage(QStringLiteral("en"));
    QCOMPARE(c->language(), locale::Language::English);
}

void TstLibraryController::languageChangedIsForwarded()
{
    Env env;
    auto c = env.controller();
    QSignalSpy spy(c.get(), &LibraryController::languageChanged);
    env.prefs.setLanguage(QStringLiteral("fa"));
    QCOMPARE(spy.count(), 1);
    env.prefs.setLanguage(QStringLiteral("fa")); // no change, no signal
    QCOMPARE(spy.count(), 1);
}

void TstLibraryController::rootNamesAreTheVolumePaths()
{
    Env env;
    LibraryController::Services s = env.services();
    s.roots = {ui::ScanRoot{"C:\\", volume(u"C:\\", 1)}, ui::ScanRoot{"D:\\", volume(u"D:\\", 2)}};
    LibraryController c(s, env.prefs);
    QCOMPARE(c.rootNames(), (QStringList{QStringLiteral("C:\\"), QStringLiteral("D:\\")}));
}

namespace {

struct InstanceGuard {
    explicit InstanceGuard(LibraryController *c) { LibraryController::setInstance(c); }
    ~InstanceGuard() { LibraryController::setInstance(nullptr); }
};

ui::DriveChoice drive(const char16_t *root, std::uint32_t serial, bool included)
{
    ui::DriveChoice choice;
    choice.root = ui::ScanRoot{std::filesystem::path(root), volume(root, serial)};
    choice.included = included;
    return choice;
}

// Two files in volume "D:\" (ids 1 = root, 2 = a.jpg, 3 = b.mp4).
void seedTwoFiles(Env &env)
{
    env.lib.seed(volume(u"D:\\", 1), threeBatches()[0]);
}

// Two files in volume "F:\" serial 7 (unplugged disk).
void seedUnplugged(Env &env)
{
    using namespace test::rec;
    env.lib.seed(volume(u"F:\\", 7),
                 {root(u"F:\\"), file(u"a.jpg", 2, core::Category::Image, 100),
                  file(u"b.mp4", 3, core::Category::Video, 200)});
}

} // namespace

void TstLibraryController::scanTakesRootsAndPolicyFromThePlan()
{
    Env env;
    env.usePlan = true;
    env.plan.driveList = {drive(u"D:\\", 1, true), drive(u"E:\\", 2, false)};
    LibraryController::Services s = env.services(false);
    s.roots = {ui::ScanRoot{"X:\\", volume(u"X:\\", 9)}}; // ignored when a plan is set
    s.policy = &env.policy;                                 // ignored too
    LibraryController c(s, env.prefs);

    QCOMPARE(c.plan(), &env.plan);
    QCOMPARE(c.rootNames(), (QStringList{QStringLiteral("D:\\")}));
    const core::IScopePolicy *planned = env.plan.currentPolicy.get();

    c.startScan();
    QTRY_COMPARE(c.state(), State::Ready);
    QCOMPARE(env.scanner.scanCalls.load(), 1);
    QCOMPARE(env.scanner.scannedRoots(), (std::vector<std::filesystem::path>{"D:\\"}));
    QCOMPARE(env.scanner.lastPolicy.load(), planned);
    QVERIFY(env.scanner.lastPolicy.load() != static_cast<const core::IScopePolicy *>(&env.policy));

    // The choice is read at every scan.
    env.plan.driveList[1].included = true;
    QCOMPARE(c.rootNames(), (QStringList{QStringLiteral("D:\\"), QStringLiteral("E:\\")}));
    c.startScan();
    QTRY_COMPARE(env.scanner.scanCalls.load(), 3);
    QTRY_COMPARE(c.state(), State::Ready);
    QCOMPARE(env.scanner.scannedRoots().back(), std::filesystem::path("E:\\"));
}

void TstLibraryController::planChangeDuringScanDoesNotAffectIt()
{
    Env env;
    env.usePlan = true;
    env.plan.driveList = {drive(u"D:\\", 1, true), drive(u"E:\\", 2, true)};
    env.scanner.allowedBatches = 1;
    LibraryController c(env.services(false), env.prefs);
    const core::IScopePolicy *original = env.plan.currentPolicy.get();

    c.startScan();
    QTRY_COMPARE(env.scanner.batchesDelivered.load(), 1);
    // The user changes the plan while the first drive is being scanned.
    env.plan.driveList[1].included = false;
    env.plan.currentPolicy = std::make_shared<test::AllowAllPolicy>();
    env.scanner.allowedBatches = INT_MAX;
    QTRY_COMPARE(c.state(), State::Ready);

    QCOMPARE(env.scanner.scanCalls.load(), 2);
    QCOMPARE(env.scanner.lastPolicy.load(), original);
    QVERIFY(env.scanner.lastPolicy.load() != env.plan.currentPolicy.get());
}

void TstLibraryController::noIncludedDriveDoesNothing()
{
    Env env;
    env.usePlan = true;
    env.plan.driveList = {drive(u"D:\\", 1, false)};
    LibraryController c(env.services(false), env.prefs);
    QSignalSpy state(&c, &LibraryController::stateChanged);

    c.startScan();
    QCOMPARE(c.state(), State::Empty);
    QCOMPARE(state.count(), 0);
    QCOMPARE(env.scanner.scanCalls.load(), 0);
    QCOMPARE(env.lib.writersCreated.load(), 0);
}

void TstLibraryController::unreadableListIsListedAndCapped()
{
    Env env;
    env.scanner.unreadablePerRoot = 3;
    auto c = env.controller();
    QCOMPARE(c->unreadableList(), QStringList());
    c->startScan();
    QTRY_COMPARE(c->state(), State::Ready);
    QCOMPARE(c->unreadableFolders(), 3);
    QCOMPARE(c->unreadableList(),
             (QStringList{QStringLiteral("D:\\0"), QStringLiteral("D:\\1"), QStringLiteral("D:\\2")}));

    env.scanner.unreadablePerRoot = 600;
    c->startScan();
    QCOMPARE(c->unreadableList(), QStringList()); // cleared when the scan starts
    QTRY_COMPARE(c->state(), State::Ready);
    QCOMPARE(c->unreadableFolders(), 600);
    QCOMPARE(c->unreadableList().size(), 500);
    QCOMPARE(c->unreadableList().first(), QStringLiteral("D:\\0"));
    QCOMPARE(c->unreadableList().last(), QStringLiteral("D:\\499"));

    env.scanner.unreadablePerRoot = 0;
    c->startScan();
    QCOMPARE(c->unreadableList(), QStringList());
    QTRY_COMPARE(c->state(), State::Ready);
    QCOMPARE(c->unreadableFolders(), 0);
    QCOMPARE(c->unreadableList(), QStringList());
}

void TstLibraryController::forgetEntryRemovesTheEntry()
{
    Env env;
    seedTwoFiles(env);
    auto c = env.controller();
    InstanceGuard guard(c.get());
    ui::FileListModel model;
    QAbstractItemModelTester tester(&model);
    model.setViewKey(QStringLiteral("all"));
    QCOMPARE(model.rowCount(), 2);
    const qint64 id = idOf(*env.reader, QStringLiteral("a.jpg"));
    QSignalSpy forgotten(c.get(), &LibraryController::entryForgotten);
    QSignalSpy counts(c.get(), &LibraryController::countsChanged);
    QSignalSpy removed(&model, &QAbstractItemModel::rowsRemoved);

    QVERIFY(c->forgetEntry(id));
    QTRY_COMPARE(forgotten.count(), 1);
    QCOMPARE(forgotten.at(0).at(0).toLongLong(), id);
    QCOMPARE(counts.count(), 1);
    QCOMPARE(c->counts().totalFiles(), 1);
    QCOMPARE(c->counts().count(core::Category::Image), 0);
    QCOMPARE(c->state(), State::Ready);
    QCOMPARE(env.lib.removeEntryCalls.load(), 1);
    QCOMPARE(env.lib.writersDestroyed.load(), 1);
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(removed.count(), 1);
    QCOMPARE(c->openEntry(id), Outcome::NotFound);
}

void TstLibraryController::forgetEntryIsRefused()
{
    Env env;
    seedTwoFiles(env);

    // While a scan runs.
    env.scanner.allowedBatches = 1;
    auto c = env.controller();
    c->startScan();
    QTRY_COMPARE(env.scanner.batchesDelivered.load(), 1);
    QVERIFY(!c->forgetEntry(2));
    QVERIFY(!c->removeVolume(1));
    env.scanner.allowedBatches = INT_MAX;
    QTRY_COMPARE(c->state(), State::Ready);
    QCOMPARE(env.lib.removeEntryCalls.load(), 0);
    QCOMPARE(env.lib.writersCreated.load(), 1);
    // The scan stored its own entries: look the ids up now.
    const qint64 id = idOf(*env.reader, QStringLiteral("a.jpg"));
    QVERIFY(id != 0);

    // Without makeWriter.
    LibraryController::Services s = env.services();
    s.makeWriter = nullptr;
    LibraryController noWriter(s, env.prefs);
    QVERIFY(!noWriter.forgetEntry(id));
    QVERIFY(!noWriter.removeVolume(1));

    // While another maintenance job runs; a scan cannot start then either.
    env.lib.maintenanceOpen = false;
    const qint64 other = idOf(*env.reader, QStringLiteral("b.mp4"));
    QSignalSpy forgotten(c.get(), &LibraryController::entryForgotten);
    QVERIFY(c->forgetEntry(id));
    QVERIFY(!c->forgetEntry(other));
    QVERIFY(!c->removeVolume(1));
    const int scansBefore = env.scanner.scanCalls.load();
    c->startScan();
    QCOMPARE(c->state(), State::Ready);
    env.lib.maintenanceOpen = true;
    QTRY_COMPARE(forgotten.count(), 1);
    QCOMPARE(env.scanner.scanCalls.load(), scansBefore);
    QVERIFY(c->forgetEntry(other)); // free again
    QTRY_COMPARE(forgotten.count(), 2);
}

void TstLibraryController::forgetUnknownEntryEmitsNothing()
{
    Env env;
    seedTwoFiles(env);
    auto c = env.controller();
    QSignalSpy forgotten(c.get(), &LibraryController::entryForgotten);
    QSignalSpy counts(c.get(), &LibraryController::countsChanged);

    QVERIFY(c->forgetEntry(9999));
    QTRY_COMPARE(env.lib.writersDestroyed.load(), 1);
    QTest::qWait(50);
    QCOMPARE(forgotten.count(), 0);
    QCOMPARE(counts.count(), 0);
    QCOMPARE(c->counts().totalFiles(), 2);
    QVERIFY(c->forgetEntry(9999)); // the job slot is free again
    QTRY_COMPARE(env.lib.removeEntryCalls.load(), 2);
}

void TstLibraryController::openAndShowForgetAMissingFile()
{
    Env env;
    seedTwoFiles(env);
    env.openResult = Outcome::NotFound;
    env.showResult = Outcome::NotFound;
    auto c = env.controller();
    const qint64 a = idOf(*env.reader, QStringLiteral("a.jpg"));
    const qint64 b = idOf(*env.reader, QStringLiteral("b.mp4"));
    QSignalSpy forgotten(c.get(), &LibraryController::entryForgotten);

    QCOMPARE(c->openEntry(a), Outcome::NotFound);
    QTRY_COMPARE(forgotten.count(), 1);
    QCOMPARE(forgotten.at(0).at(0).toLongLong(), a);
    QCOMPARE(c->counts().totalFiles(), 1);

    QCOMPARE(c->showEntryInFolder(b), Outcome::NotFound);
    QTRY_COMPARE(forgotten.count(), 2);
    QCOMPARE(forgotten.at(1).at(0).toLongLong(), b);
    QCOMPARE(c->counts().totalFiles(), 0);

    // An unknown id (empty path) is not a file action: nothing to forget, no job.
    QCOMPARE(c->openEntry(9999), Outcome::NotFound);
    QCOMPARE(env.lib.removeEntryCalls.load(), 2);

    // Other failures keep the entry.
    Env keep;
    seedTwoFiles(keep);
    keep.openResult = Outcome::Failed;
    auto k = keep.controller();
    QCOMPARE(k->openEntry(idOf(*keep.reader, QStringLiteral("a.jpg"))), Outcome::Failed);
    QCOMPARE(keep.lib.writersCreated.load(), 0);
}

void TstLibraryController::removeVolumeRemovesTheVolume()
{
    using namespace test::rec;
    Env env;
    env.lib.seed(volume(u"D:\\", 1), {root(u"D:\\"), file(u"a.jpg", 2, core::Category::Image)});
    env.lib.seed(volume(u"E:\\", 2), {root(u"E:\\"), file(u"b.mp4", 2, core::Category::Video)});
    auto c = env.controller();
    QCOMPARE(c->counts().totalFiles(), 2);
    QSignalSpy volumes(c.get(), &LibraryController::volumesChanged);
    QSignalSpy counts(c.get(), &LibraryController::countsChanged);

    QVERIFY(c->removeVolume(2));
    QTRY_COMPARE(volumes.count(), 1);
    QCOMPARE(counts.count(), 1);
    QCOMPARE(c->counts().totalFiles(), 1);
    QCOMPARE(c->counts().count(core::Category::Video), 0);
    QCOMPARE(env.reader->volumes().size(), std::size_t(1));
    QCOMPARE(env.lib.writersDestroyed.load(), 1);

    QVERIFY(c->removeVolume(99)); // unknown: the job runs, nothing is announced
    QTRY_COMPARE(env.lib.removeVolumeCalls.load(), 2);
    QTest::qWait(50);
    QCOMPARE(volumes.count(), 1);
    QCOMPARE(counts.count(), 1);

    // The last volume goes: the library is empty again.
    QSignalSpy state(c.get(), &LibraryController::stateChanged);
    QVERIFY(c->removeVolume(1));
    QTRY_COMPARE(volumes.count(), 2);
    QCOMPARE(c->state(), State::Empty);
    QCOMPARE(state.count(), 1);
}

void TstLibraryController::removeVolumeIsRefusedWhileScanning()
{
    Env env;
    seedTwoFiles(env);
    env.scanner.allowedBatches = 1;
    auto c = env.controller();
    QSignalSpy volumes(c.get(), &LibraryController::volumesChanged);
    c->startScan();
    QTRY_COMPARE(env.scanner.batchesDelivered.load(), 1);
    QVERIFY(!c->removeVolume(1));
    QCOMPARE(env.lib.removeVolumeCalls.load(), 0);
    env.scanner.allowedBatches = INT_MAX;
    QTRY_COMPARE(c->state(), State::Ready);
    QCOMPARE(volumes.count(), 1); // only the end of the scan
}

void TstLibraryController::volumesChangedAtTheEndOfAScan()
{
    Env env;
    auto c = env.controller();
    QSignalSpy volumes(c.get(), &LibraryController::volumesChanged);
    c->startScan();
    QCOMPARE(volumes.count(), 0);
    QTRY_COMPARE(c->state(), State::Ready);
    QCOMPARE(volumes.count(), 1);
}

void TstLibraryController::nowMsComesFromTheServiceOrTheClock()
{
    Env env;
    env.clockMs = 1731504600000;
    auto c = env.controller();
    QCOMPARE(c->nowMs(), qint64(1731504600000));
    env.clockMs = 5;
    QCOMPARE(c->nowMs(), qint64(5));

    Env system;
    auto s = system.controller();
    const qint64 before = QDateTime::currentMSecsSinceEpoch();
    const qint64 now = s->nowMs();
    QVERIFY(now >= before);
    QVERIFY(now - before < 60000);
    QVERIFY(s->services().reader == system.reader.get());
}

void TstLibraryController::refreshLibraryAlwaysEmitsCounts()
{
    Env env;
    seedTwoFiles(env);
    auto c = env.controller();
    QSignalSpy counts(c.get(), &LibraryController::countsChanged);
    c->refreshLibrary();
    QCOMPARE(counts.count(), 1); // nothing changed, the signal comes anyway

    env.lib.seed(volume(u"E:\\", 2), {test::rec::root(u"E:\\"),
                                     test::rec::file(u"c.mp3", 2, core::Category::Audio)});
    c->refreshLibrary();
    QCOMPARE(counts.count(), 2);
    QCOMPARE(c->counts().totalFiles(), 3);
}

void TstLibraryController::destroyDuringMaintenanceDoesNotHang()
{
    Env env;
    seedTwoFiles(env);
    auto c = env.controller();
    env.lib.maintenanceOpen = false;
    QVERIFY(c->forgetEntry(idOf(*env.reader, QStringLiteral("a.jpg"))));

    // The gate opens shortly after; the destructor must wait for the job and return.
    std::thread opener([&env] {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        env.lib.maintenanceOpen = true;
    });
    c.reset();
    opener.join();
    QCOMPARE(env.lib.writersDestroyed.load(), 1);
    QCoreApplication::processEvents(); // the queued finish call of the dead controller is dropped
}

void TstLibraryController::unpluggedDriveC1()
{
    Env env;
    seedUnplugged(env);
    env.usePlan = true;
    env.plan.driveList = {drive(u"D:\\", 1, true)};
    env.openResult = Outcome::NotFound;
    env.showResult = Outcome::NotFound;
    auto c = env.controller();
    const qint64 a = idOf(*env.reader, QStringLiteral("a.jpg"));
    QVERIFY(a != 0);
    QSignalSpy forgotten(c.get(), &LibraryController::entryForgotten);

    QCOMPARE(c->openEntry(a), Outcome::DriveNotConnected);
    QCOMPARE(c->showEntryInFolder(a), Outcome::DriveNotConnected);
    QVERIFY(env.opened.empty());
    QVERIFY(env.shown.empty());
    QTest::qWait(50);
    QCOMPARE(env.lib.writersCreated.load(), 0);
    QCOMPARE(env.lib.removeEntryCalls.load(), 0);
    QCOMPARE(c->counts().totalFiles(), 2);
    QCOMPARE(forgotten.count(), 0);
}

void TstLibraryController::unpluggedDriveC2()
{
    Env env;
    seedUnplugged(env);
    env.usePlan = true;
    env.plan.driveList = {drive(u"D:\\", 1, true), drive(u"F:\\", 8, true)};
    env.openResult = Outcome::NotFound;
    env.showResult = Outcome::NotFound;
    auto c = env.controller();
    const qint64 a = idOf(*env.reader, QStringLiteral("a.jpg"));
    QVERIFY(a != 0);
    QSignalSpy forgotten(c.get(), &LibraryController::entryForgotten);

    QCOMPARE(c->openEntry(a), Outcome::DriveNotConnected);
    QCOMPARE(c->showEntryInFolder(a), Outcome::DriveNotConnected);
    QVERIFY(env.opened.empty());
    QVERIFY(env.shown.empty());
    QTest::qWait(50);
    QCOMPARE(env.lib.writersCreated.load(), 0);
    QCOMPARE(env.lib.removeEntryCalls.load(), 0);
    QCOMPARE(c->counts().totalFiles(), 2);
    QCOMPARE(forgotten.count(), 0);
}

void TstLibraryController::unpluggedDriveC3()
{
    Env env;
    seedUnplugged(env);
    env.usePlan = true;
    env.plan.driveList = {drive(u"f:\\", 7, true)};
    env.openResult = Outcome::Ok;
    auto c = env.controller();
    const qint64 a = idOf(*env.reader, QStringLiteral("a.jpg"));
    QVERIFY(a != 0);

    QCOMPARE(c->openEntry(a), Outcome::Ok);
    QCOMPARE(env.opened, (std::vector<std::u16string>{u"F:\\a.jpg"}));
}

void TstLibraryController::unpluggedDriveC4()
{
    Env env;
    seedUnplugged(env);
    env.usePlan = true;
    env.plan.driveList = {drive(u"F:\\", 7, false)};
    env.openResult = Outcome::Ok;
    auto c = env.controller();
    const qint64 a = idOf(*env.reader, QStringLiteral("a.jpg"));
    QVERIFY(a != 0);

    QCOMPARE(c->openEntry(a), Outcome::Ok);
    QCOMPARE(env.opened, (std::vector<std::u16string>{u"F:\\a.jpg"}));
}

void TstLibraryController::unpluggedDriveC5()
{
    Env env;
    seedUnplugged(env);
    env.usePlan = true;
    env.plan.driveList = {drive(u"F:\\", 7, true)};
    env.openResult = Outcome::NotFound;
    auto c = env.controller();
    const qint64 a = idOf(*env.reader, QStringLiteral("a.jpg"));
    QVERIFY(a != 0);
    QSignalSpy forgotten(c.get(), &LibraryController::entryForgotten);

    QCOMPARE(c->openEntry(a), Outcome::NotFound);
    QTRY_COMPARE(forgotten.count(), 1);
    QCOMPARE(forgotten.at(0).at(0).toLongLong(), a);
    QCOMPARE(c->counts().totalFiles(), 1);
}

void TstLibraryController::unpluggedDriveC6()
{
    Env env;
    seedUnplugged(env);
    env.usePlan = false;
    env.openResult = Outcome::NotFound;
    env.showResult = Outcome::NotFound;
    auto c = env.controller();
    const qint64 a = idOf(*env.reader, QStringLiteral("a.jpg"));
    QVERIFY(a != 0);
    QSignalSpy forgotten(c.get(), &LibraryController::entryForgotten);

    QCOMPARE(c->openEntry(a), Outcome::DriveNotConnected);
    QCOMPARE(c->showEntryInFolder(a), Outcome::DriveNotConnected);
    QVERIFY(env.opened.empty());
    QVERIFY(env.shown.empty());
    QTest::qWait(50);
    QCOMPARE(env.lib.writersCreated.load(), 0);
    QCOMPARE(env.lib.removeEntryCalls.load(), 0);
    QCOMPARE(c->counts().totalFiles(), 2);
    QCOMPARE(forgotten.count(), 0);
}

void TstLibraryController::unpluggedDriveC7()
{
    using namespace test::rec;
    Env env;
    env.usePlan = false;
    env.lib.seed(volume(u"F:\\", 7),
                 {root(u"F:\\", 1), file(u"a.jpg", 2, core::Category::Image, 100, 0, 0, 1)});
    env.lib.seed(volume(u"F:\\", 8),
                 {root(u"F:\\", 10), file(u"c.pdf", 11, core::Category::Document, 200, 0, 0, 10)});
    env.openResult = Outcome::NotFound;
    auto c = env.controller();
    const qint64 a = idOf(*env.reader, QStringLiteral("a.jpg"));
    QVERIFY(a != 0);
    QSignalSpy forgotten(c.get(), &LibraryController::entryForgotten);

    QCOMPARE(c->openEntry(a), Outcome::NotFound);
    QCOMPARE(env.opened, (std::vector<std::u16string>{u"F:\\a.jpg"}));
    QTest::qWait(50);
    QCOMPARE(env.lib.writersCreated.load(), 0);
    QCOMPARE(env.lib.removeEntryCalls.load(), 0);
    QCOMPARE(forgotten.count(), 0);
    QCOMPARE(c->counts().totalFiles(), 2);
}

void TstLibraryController::unpluggedDriveC8()
{
    QCOMPARE(int(Outcome::Ok), 0);
    QCOMPARE(int(Outcome::NotFound), 1);
    QCOMPARE(int(Outcome::NoAssociation), 2);
    QCOMPARE(int(Outcome::Failed), 3);
    QCOMPARE(int(Outcome::DriveNotConnected), 4);
}

void TstLibraryController::unpluggedDriveRootPrefixBoundary()
{
    using namespace test::rec;
    // RV-T-004-r1 finding m1: D:\Data must not match entries on D:\Database.
    {
        Env env;
        env.usePlan = true;
        env.lib.seed(volume(u"D:\\Data", 1),
                     {root(u"D:\\Data", 1), file(u"d1.txt", 2, core::Category::Document)});
        env.lib.seed(volume(u"D:\\Database", 2),
                     {root(u"D:\\Database", 1), file(u"d2.txt", 2, core::Category::Document)});
        env.plan.driveList = {drive(u"D:\\Database", 2, true)};
        env.openResult = Outcome::Ok;
        auto c = env.controller();
        const qint64 d1 = idOf(*env.reader, QStringLiteral("d1.txt"));
        const qint64 d2 = idOf(*env.reader, QStringLiteral("d2.txt"));
        QVERIFY(d1 != 0 && d2 != 0);

        QCOMPARE(c->openEntry(d2), Outcome::Ok);
        QCOMPARE(c->openEntry(d1), Outcome::DriveNotConnected);
        QCOMPARE(env.opened, (std::vector<std::u16string>{u"D:\\Database\\d2.txt"}));
    }
    {
        Env env;
        env.usePlan = true;
        env.lib.seed(volume(u"D:\\Data", 1),
                     {root(u"D:\\Data", 1), file(u"d1.txt", 2, core::Category::Document)});
        env.lib.seed(volume(u"D:\\Database", 2),
                     {root(u"D:\\Database", 1), file(u"d2.txt", 2, core::Category::Document)});
        env.plan.driveList = {drive(u"D:\\Data", 1, true)};
        env.openResult = Outcome::NotFound;
        auto c = env.controller();
        const qint64 d1 = idOf(*env.reader, QStringLiteral("d1.txt"));
        const qint64 d2 = idOf(*env.reader, QStringLiteral("d2.txt"));
        QVERIFY(d1 != 0 && d2 != 0);

        QCOMPARE(c->openEntry(d2), Outcome::DriveNotConnected);
        QVERIFY(env.opened.empty());
        QTest::qWait(50);
        QCOMPARE(env.lib.removeEntryCalls.load(), 0);

        QCOMPARE(c->openEntry(d1), Outcome::NotFound);
        QTRY_COMPARE(env.lib.removeEntryCalls.load(), 1);
    }
}

void TstLibraryController::quickFoldersAndOpenQuickFolder()
{
    Env env;
    LibraryController::Services s = env.services();
    s.quickFolders = {
        {QStringLiteral("downloads"), QStringLiteral("Downloads"), QStringLiteral("C:\\Users\\Test\\Downloads")},
        {QStringLiteral("desktop"), QStringLiteral("Desktop"), QStringLiteral("C:\\Users\\Test\\Desktop")},
    };
    std::vector<std::u16string> openedFolders;
    Outcome folderOutcome = Outcome::Ok;
    s.openFolder = [&](const std::u16string &path) {
        openedFolders.push_back(path);
        return folderOutcome;
    };
    LibraryController c(s, env.prefs);

    const QVariantList list = c.quickFolders();
    QCOMPARE(list.size(), 2);
    QCOMPARE(list.at(0).toMap().value(QStringLiteral("id")).toString(), QStringLiteral("downloads"));
    QCOMPARE(list.at(0).toMap().value(QStringLiteral("name")).toString(), QStringLiteral("Downloads"));
    QCOMPARE(list.at(0).toMap().value(QStringLiteral("path")).toString(),
             QStringLiteral("C:\\Users\\Test\\Downloads"));

    QCOMPARE(c.openQuickFolder(QStringLiteral("C:\\Users\\Test\\Downloads")), Outcome::Ok);
    QCOMPARE(openedFolders, (std::vector<std::u16string>{u"C:\\Users\\Test\\Downloads"}));
    QCOMPARE(c.openQuickFolder(QString()), Outcome::NotFound);

    folderOutcome = Outcome::NoAssociation;
    QCOMPARE(c.openQuickFolder(QStringLiteral("C:\\Users\\Test\\Desktop")), Outcome::NoAssociation);

    LibraryController::Services noFolder = env.services();
    LibraryController cNoFolder(noFolder, env.prefs);
    QCOMPARE(cNoFolder.openQuickFolder(QStringLiteral("C:\\Users\\Test\\Desktop")), Outcome::Failed);
}

void TstLibraryController::startupCatchUpNtfsAndExfat()
{
    using namespace test::rec;
    Env env;
    const auto v1 = env.lib.seed(volume(u"D:\\", 1), {root(u"D:\\")});
    env.lib.setVolumeJournal(v1, {100ULL, 500LL});
    const auto v2 = env.lib.seed(volume(u"E:\\", 2), {root(u"E:\\")});

    test::FakeChangeSource changeSource;
    test::FakeChangeCoalescer coalescer;
    test::FakeJournalSync sync;
    sync.catchUpResults[v1] = {
        core::CatchUpStatus::AppliedDelta,
        {.volume = v1,
         .upserts = {file(u"added_offline.jpg", 20, core::Category::Image, 1024)},
         .newAnchor = core::VolumeJournalAnchor{100ULL, 550LL}},
    };
    sync.mtimeResults[v2] = {
        core::CatchUpStatus::AppliedDelta,
        {.volume = v2,
         .upserts = {file(u"exfat_doc.txt", 30, core::Category::Document, 512)}},
    };

    auto s = env.services(false);
    s.roots = {ui::ScanRoot{"D:\\", volume(u"D:\\", 1)}, ui::ScanRoot{"E:\\", volume(u"E:\\", 2)}};
    s.changeSource = &changeSource;
    s.coalescer = &coalescer;
    s.journalSync = &sync;
    LibraryController c(s, env.prefs);
    QSignalSpy mutated(&c, &LibraryController::libraryMutated);
    QSignalSpy updatingSpy(&c, &LibraryController::updatingChanged);

    c.startStartupCatchUp();
    QTRY_COMPARE(mutated.count(), 1);
    QCOMPARE(sync.catchUpCalls.load(), 1);
    QCOMPARE(sync.mtimeCalls.load(), 1);
    QCOMPARE(c.updating(), false);
    QCOMPARE(updatingSpy.count(), 0); // finished well under 1 s
    QCOMPARE(c.counts().count(core::Category::Image), qint64(1));
    QCOMPARE(c.counts().count(core::Category::Document), qint64(1));
    QCOMPARE(changeSource.lastWatched().size(), std::size_t(2));
}

void TstLibraryController::updatingFlagAppearsAfterOneSecond()
{
    using namespace test::rec;
    Env env;
    const auto v1 = env.lib.seed(volume(u"D:\\", 1), {root(u"D:\\")});
    env.lib.setVolumeJournal(v1, {100ULL, 500LL});

    test::FakeJournalSync sync;
    sync.delayMs = 1150;

    auto s = env.services();
    s.journalSync = &sync;
    LibraryController c(s, env.prefs);
    QSignalSpy updatingSpy(&c, &LibraryController::updatingChanged);

    c.startStartupCatchUp();
    QCOMPARE(c.updating(), false);
    QTRY_VERIFY_WITH_TIMEOUT(c.updating(), 2000);
    QTRY_VERIFY_WITH_TIMEOUT(!c.updating(), 3000);
    QCOMPARE(updatingSpy.count(), 2);
}

void TstLibraryController::liveEventsCoalesceAndMutateLibrary()
{
    using namespace test::rec;
    Env env;
    const auto v1 = env.lib.seed(volume(u"D:\\", 1), {root(u"D:\\")});
    env.lib.setVolumeJournal(v1, {100ULL, 500LL});

    test::FakeChangeSource changeSource;
    test::FakeChangeCoalescer coalescer;
    test::FakeJournalSync sync;
    sync.resolveFn = [](core::VolumeId vol, std::span<const std::u16string> changed,
                        std::span<const std::u16string>) {
        core::IndexDelta d;
        d.volume = vol;
        if (!changed.empty())
            d.upserts.push_back(file(changed[0], 99, core::Category::Image, 777));
        return d;
    };

    auto s = env.services();
    s.changeSource = &changeSource;
    s.coalescer = &coalescer;
    s.journalSync = &sync;
    LibraryController c(s, env.prefs);
    QSignalSpy mutated(&c, &LibraryController::libraryMutated);

    c.startStartupCatchUp();
    QTRY_COMPARE(sync.catchUpCalls.load(), 1);

    const std::array<core::RawFsEvent, 1> evs{{{v1, core::RawChangeKind::Added, u"new_pic.jpg", 0}}};
    c.changeSink().onEvents(evs);

    QTRY_COMPARE(mutated.count(), 1);
    QCOMPARE(sync.resolveCalls.load(), 1);
    QCOMPARE(env.lib.applyDeltaCalls.load(), 1);
    QCOMPARE(c.counts().count(core::Category::Image), qint64(1));
}

void TstLibraryController::overflowTriggersCatchUpAndSelfDeleteSuppressed()
{
    using namespace test::rec;
    Env env;
    const auto v1 = env.lib.seed(volume(u"D:\\", 1),
                                 {root(u"D:\\"), file(u"a.jpg", 2, core::Category::Image, 100)});
    env.lib.setVolumeJournal(v1, {100ULL, 500LL});

    test::FakeChangeSource changeSource;
    test::FakeChangeCoalescer coalescer;
    test::FakeJournalSync sync;

    auto s = env.services();
    s.changeSource = &changeSource;
    s.coalescer = &coalescer;
    s.journalSync = &sync;
    LibraryController c(s, env.prefs);

    c.startStartupCatchUp();
    QTRY_COMPARE(sync.catchUpCalls.load(), 1);

    // Overflow triggers another CatchUp
    c.changeSink().onOverflow(v1);
    QTRY_COMPARE(sync.catchUpCalls.load(), 2);

    // Self-delete via forgetEntry suppresses the matching RawFsEvent::Removed for 2 s
    const qint64 id = idOf(*env.reader, QStringLiteral("a.jpg"));
    QVERIFY(id != 0);
    QSignalSpy forgotten(&c, &LibraryController::entryForgotten);
    QVERIFY(c.forgetEntry(id));
    QTRY_COMPARE(forgotten.count(), 1);

    const std::array<core::RawFsEvent, 1> evs{{{v1, core::RawChangeKind::Removed, u"a.jpg", 0}}};
    c.changeSink().onEvents(evs);
    QTest::qWait(350);
    QCOMPARE(sync.resolveCalls.load(), 0);
}

void TstLibraryController::startScanCancelsRunningCatchUp()
{
    using namespace test::rec;
    Env env;
    const auto v1 = env.lib.seed(volume(u"D:\\", 1), {root(u"D:\\")});
    env.lib.setVolumeJournal(v1, {100ULL, 500LL});

    test::FakeJournalSync sync;
    sync.catchUpOpen = false;

    auto s = env.services();
    s.journalSync = &sync;
    LibraryController c(s, env.prefs);

    c.startStartupCatchUp();
    QTRY_COMPARE(sync.catchUpCalls.load(), 1);

    // Starting a full scan cancels the running CatchUp so the rescan starts immediately.
    c.startScan();
    QVERIFY(c.scanning());
    QTRY_VERIFY(!c.scanning());
    QVERIFY(sync.catchUpSawCancel.load());
    QCOMPARE(c.updating(), false);
    QCOMPARE(c.counts().totalFiles(), qint64(7));
}

void TstLibraryController::cancelQueuedFullScanExitsScanningState()
{
    using namespace test::rec;
    Env env;
    const auto v1 = env.lib.seed(volume(u"D:\\", 1), {root(u"D:\\")});
    env.lib.setVolumeJournal(v1, {100ULL, 500LL});

    test::FakeJournalSync sync;
    sync.catchUpOpen = false;

    auto s = env.services();
    s.journalSync = &sync;
    LibraryController c(s, env.prefs);

    c.startStartupCatchUp();
    QTRY_COMPARE(sync.catchUpCalls.load(), 1);

    // Queue a FullScan, then immediately cancel it while still queued behind CatchUp.
    c.startScan();
    QVERIFY(c.scanning());
    c.cancelScan();
    QTRY_VERIFY(!c.scanning());
    QCOMPARE(env.scanner.scanCalls.load(), 0);
}

QTEST_GUILESS_MAIN(TstLibraryController)
#include "tst_librarycontroller.moc"
