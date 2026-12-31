// Composition root (D72): creates the services and view models, connects them to the system,
// and loads the QML user interface. No other file creates application-wide objects.

#include "AppScanPlan.h"
#include "ThumbnailProvider.h"

#include "accio/classify/CategoryRules.h"
#include "accio/index/IndexStore.h"
#include "accio/platform/DeviceMonitorWin.h"
#include "accio/platform/DiskSpace.h"
#include "accio/platform/Drives.h"
#include "accio/platform/FileOps.h"
#include "accio/platform/KnownFoldersWin.h"
#include "accio/platform/RecycleBin.h"
#include "accio/platform/ShellOpen.h"
#include "accio/platform/SingleInstance.h"
#include "accio/scan/VolumeScanner.h"
#include "accio/thumbs/ThumbnailService.h"
#include "accio/ui/LibraryController.h"
#include "accio/ui/Preferences.h"
#include "accio/watch/ChangeCoalescer.h"
#include "accio/watch/DirectoryWatcherWin.h"
#include "accio/watch/UsnJournalSync.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QFont>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QIcon>
#include <QImage>
#include <QLocale>
#include <QQmlApplicationEngine>
#include <QQmlEngineExtensionPlugin>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSettings>
#include <QSize>
#include <QStandardPaths>
#include <QStringLiteral>
#include <QStyleHints>
#include <QTimeZone>
#include <QTimer>
#include <QWindow>
#include <QTranslator>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

Q_IMPORT_QML_PLUGIN(AccioDesk_ModelsPlugin)
Q_IMPORT_QML_PLUGIN(AccioDesk_ThemePlugin)
Q_IMPORT_QML_PLUGIN(AccioDesk_ControlsPlugin)

namespace {

bool systemUsesDarkMode()
{
    return QGuiApplication::styleHints()->colorScheme() != Qt::ColorScheme::Light;
}

bool systemReducedMotion()
{
#ifdef Q_OS_WIN
    BOOL animations = TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0))
        return animations == FALSE;
#endif
    return false;
}

QIcon loadApplicationIcon()
{
    QIcon icon;
    for (const int size : {16, 32, 64, 256})
        icon.addFile(QStringLiteral(":/icons/acciodesk-%1.png").arg(size), QSize(size, size));
    return icon;
}

/// Registers the bundled fonts. Returns false if one could not be loaded (the UI still works with
/// the system font, but looks different).
bool registerBundledFonts()
{
    bool ok = true;
    for (const char *name : {"AccioInter-Regular", "AccioInter-SemiBold", "Vazirmatn-Regular",
                             "Vazirmatn-SemiBold", "Phosphor", "Phosphor-Fill"}) {
        const QString path = QStringLiteral(":/fonts/%1.ttf").arg(QLatin1String(name));
        if (QFontDatabase::addApplicationFont(path) < 0) {
            qWarning("Could not load the bundled font %s", qPrintable(path));
            ok = false;
        }
    }
    return ok;
}

/// Font order depends on the UI language (style brief "Typography"): Persian UI uses Vazirmatn
/// first (it has its own Latin glyphs, so mixed names stay in one run), English UI uses Inter
/// first. Segoe UI is the last fallback.
void applyLanguage(QGuiApplication &app, QQmlApplicationEngine &engine, QTranslator &translator,
                   const QString &language)
{
    QCoreApplication::removeTranslator(&translator);
    if (language != QLatin1String("en")
        && translator.load(QStringLiteral(":/i18n/accio_%1.qm").arg(language))) {
        QCoreApplication::installTranslator(&translator);
    }
    const bool persian = language == QLatin1String("fa");
    QGuiApplication::setLayoutDirection(persian ? Qt::RightToLeft : Qt::LeftToRight);
    QFont font = QGuiApplication::font();
    font.setFamilies(persian ? QStringList{QStringLiteral("Vazirmatn"), QStringLiteral("Accio Inter"),
                                           QStringLiteral("Segoe UI")}
                             : QStringList{QStringLiteral("Accio Inter"), QStringLiteral("Vazirmatn"),
                                           QStringLiteral("Segoe UI")});
    QGuiApplication::setFont(font);
    Q_UNUSED(app);
    engine.retranslate();
}

/// The folders given with --scan-root as scan roots (empty: the plan uses the local drives).
std::vector<accio::ui::ScanRoot> scanRoots(const QStringList &folders)
{
    std::vector<accio::ui::ScanRoot> roots;
    for (const QString &folder : folders) {
        const std::filesystem::path path(QDir::toNativeSeparators(QDir(folder).absolutePath()).toStdWString());
        if (const auto volume = accio::platform::volumeInfoFor(path))
            roots.push_back({path, *volume});
    }
    return roots;
}

accio::ui::LibraryController::OpenOutcome toOutcome(accio::platform::OpenResult result)
{
    using Outcome = accio::ui::LibraryController::OpenOutcome;
    switch (result) {
    case accio::platform::OpenResult::Ok:
        return Outcome::Ok;
    case accio::platform::OpenResult::NotFound:
        return Outcome::NotFound;
    case accio::platform::OpenResult::NoAssociation:
        return Outcome::NoAssociation;
    case accio::platform::OpenResult::Failed:
        break;
    }
    return Outcome::Failed;
}

accio::ui::LibraryController::DeleteStatus toDeleteStatus(accio::platform::DeleteStatus status)
{
    using Src = accio::platform::DeleteStatus;
    using Dst = accio::ui::LibraryController::DeleteStatus;
    switch (status) {
    case Src::Ok:
        return Dst::Ok;
    case Src::NotFound:
        return Dst::NotFound;
    case Src::TooBigForRecycleBin:
        return Dst::TooBigForRecycleBin;
    case Src::NoRecycleBin:
        return Dst::NoRecycleBin;
    case Src::InUse:
        return Dst::InUse;
    case Src::AccessDenied:
        return Dst::AccessDenied;
    case Src::IsDirectory:
        return Dst::IsDirectory;
    case Src::Cancelled:
        return Dst::Cancelled;
    case Src::Failed:
        break;
    }
    return Dst::Failed;
}

accio::ui::LibraryController::RecycleBinStatus toRecycleBinStatus(
    accio::platform::RecycleBinStatus status)
{
    using Src = accio::platform::RecycleBinStatus;
    using Dst = accio::ui::LibraryController::RecycleBinStatus;
    switch (status) {
    case Src::Ok:
        return Dst::Ok;
    case Src::NotFound:
        return Dst::NotFound;
    case Src::AccessDenied:
        return Dst::AccessDenied;
    case Src::InUse:
        return Dst::InUse;
    case Src::DestExists:
        return Dst::DestExists;
    case Src::Cancelled:
        return Dst::Cancelled;
    case Src::Failed:
        break;
    }
    return Dst::Failed;
}

accio::ui::LibraryController::RecycleBinBatchOutcome toRecycleBinBatchOutcome(
    const accio::platform::RecycleBinBatchResult &res)
{
    accio::ui::LibraryController::RecycleBinBatchOutcome out;
    out.cancelled = res.cancelled;
    out.items.reserve(res.items.size());
    for (const auto &item : res.items) {
        out.items.push_back(accio::ui::LibraryController::RecycleBinOpItemOutcome{
            QString::fromStdU16String(item.binPath),
            toRecycleBinStatus(item.status),
            item.win32Error,
        });
    }
    return out;
}

} // namespace

int main(int argc, char *argv[])
{
    QQuickStyle::setStyle(QStringLiteral("Basic"));
    QGuiApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("AccioDesk"));
    QCoreApplication::setApplicationName(QStringLiteral("AccioDesk"));
    QCoreApplication::setApplicationVersion(QStringLiteral(ACCIO_VERSION));
    registerBundledFonts();
    QGuiApplication::setWindowIcon(loadApplicationIcon());

    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption smokeOption(QStringLiteral("smoke"),
                                         QStringLiteral("Start, then quit after 300 ms (tests)."));
    const QCommandLineOption dataDirOption(
        QStringLiteral("data-dir"), QStringLiteral("Folder for settings and data (tests, portable)."),
        QStringLiteral("path"));
    const QCommandLineOption languageOption(QStringLiteral("lang"),
                                            QStringLiteral("Interface language for this run: en or fa."),
                                            QStringLiteral("code"));
    const QCommandLineOption themeOption(QStringLiteral("theme"),
                                         QStringLiteral("Theme for this run: system, dark or light."),
                                         QStringLiteral("mode"));
    const QCommandLineOption schemeOption(QStringLiteral("scheme"),
                                          QStringLiteral("Color scheme for this run: jade or warm."),
                                          QStringLiteral("name"));
    const QCommandLineOption screenshotOption(
        QStringLiteral("screenshot"), QStringLiteral("Save a PNG of the window, then quit."),
        QStringLiteral("file"));
    const QCommandLineOption pageOption(QStringLiteral("page"),
                                        QStringLiteral("Page to open first: home, search, space, drives, recyclebin, settings."),
                                        QStringLiteral("key"));
    const QCommandLineOption scanRootOption(
        QStringLiteral("scan-root"),
        QStringLiteral("Scan only this folder instead of all local drives (may be repeated)."),
        QStringLiteral("folder"));
    const QCommandLineOption scanNowOption(
        QStringLiteral("scan-now"),
        QStringLiteral("Start a scan at start-up. With --smoke: quit when the scan has ended."));
    parser.addOptions({smokeOption, dataDirOption, languageOption, themeOption, schemeOption,
                       screenshotOption, pageOption, scanRootOption, scanNowOption});
    parser.process(app);

    // One window per user session (F-011): a second start only brings the first window to the
    // front. Runs with their own data folder (tests, screenshots, portable use) are independent.
    std::unique_ptr<accio::platform::SingleInstance> singleInstance;
    if (!parser.isSet(dataDirOption) && !parser.isSet(smokeOption) && !parser.isSet(screenshotOption)) {
        singleInstance = std::make_unique<accio::platform::SingleInstance>(L"AccioDesk", [&app] {
            // Called on a private thread: do the window work on the GUI thread.
            QMetaObject::invokeMethod(&app, [] {
                for (QWindow *window : QGuiApplication::topLevelWindows()) {
                    if (window->visibility() == QWindow::Minimized)
                        window->showNormal();
                    window->raise();
                    window->requestActivate();
                }
            }, Qt::QueuedConnection);
        });
        if (!singleInstance->isPrimary())
            return 0;
    }

    // Settings live in an INI file in the per-user data folder (architecture vision "Storage
    // locations"), never in the registry, so a portable build can keep them next to the program.
    QString dataDir = parser.value(dataDirOption);
    if (dataDir.isEmpty())
        dataDir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    QDir().mkpath(dataDir);
    QSettings settings(QDir(dataDir).filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);

    accio::ui::Preferences::SystemFacts facts;
    facts.darkMode = systemUsesDarkMode();
    facts.uiLanguage = QLocale::system().uiLanguages().value(0);
    facts.reducedMotion = systemReducedMotion();
    accio::ui::Preferences preferences(settings, facts);
    if (parser.isSet(languageOption))
        preferences.setLanguage(parser.value(languageOption));
    if (parser.isSet(themeOption)) {
        const QString mode = parser.value(themeOption);
        preferences.setThemeMode(mode == QLatin1String("dark")    ? accio::ui::Preferences::ThemeMode::Dark
                                 : mode == QLatin1String("light") ? accio::ui::Preferences::ThemeMode::Light
                                                                  : accio::ui::Preferences::ThemeMode::System);
    }
    if (parser.isSet(schemeOption)) {
        const QString scheme = parser.value(schemeOption);
        preferences.setColorScheme(scheme == QLatin1String("warm")
                                       ? accio::ui::Preferences::ColorScheme::Warm
                                       : accio::ui::Preferences::ColorScheme::Jade);
    }
    accio::ui::Preferences::setInstance(&preferences);

    QObject::connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, &preferences,
                     [&preferences](Qt::ColorScheme scheme) {
                         preferences.setSystemDarkMode(scheme != Qt::ColorScheme::Light);
                     });

    // Library services (D72: created and wired here, nowhere else). The index is one SQLite file
    // in the data folder; the scan thread opens its own writer, the GUI thread has one reader.
    const QString indexFile = QDir(dataDir).filePath(QStringLiteral("library.db"));
    accio::index::IndexStore::open(indexFile).reset(); // creates or repairs the file
    const std::unique_ptr<accio::core::ILibraryReader> reader
        = accio::index::IndexStore::openReader(indexFile);
    const accio::platform::KnownFoldersWin knownFolders(
        std::filesystem::path(QDir::toNativeSeparators(dataDir).toStdWString()));
    AppScanPlan scanPlan(knownFolders, QDir(dataDir).filePath(QStringLiteral("scope.json")),
                         scanRoots(parser.values(scanRootOption)));
    accio::scan::VolumeScanner scanner(&accio::classify::categoryForFileName);
    accio::watch::UsnJournalSync journalSync(&accio::classify::categoryForFileName);
    accio::watch::ChangeCoalescer changeCoalescer;

    accio::ui::LibraryController::Services services;
    services.reader = reader.get();
    services.makeWriter = [indexFile]() -> std::unique_ptr<accio::core::ILibraryWriter> {
        return accio::index::IndexStore::open(indexFile);
    };
    services.scanner = &scanner;
    services.plan = &scanPlan;
    services.journalSync = &journalSync;
    services.coalescer = &changeCoalescer;
    services.makeReader = [indexFile] { return accio::index::IndexStore::openReader(indexFile); };
    services.hashCachePath =
        QDir::toNativeSeparators(QDir(dataDir).filePath(QStringLiteral("hashes.db"))).toStdU16String();
    services.openFile = [](const std::u16string &path) {
        return toOutcome(accio::platform::openWithDefaultApp(std::filesystem::path(path)));
    };
    services.showInFolder = [](const std::u16string &path) {
        return toOutcome(accio::platform::showInFolder(std::filesystem::path(path)));
    };
    services.openFolder = [](const std::u16string &path) {
        return toOutcome(accio::platform::openWithDefaultApp(std::filesystem::path(path)));
    };
    services.probeFileForDelete = [](const std::u16string &path) {
        const auto info = accio::platform::probeFileForDelete(std::filesystem::path(path));
        return accio::ui::LibraryController::DeleteProbeInfo{
            info.exists, info.isDirectory, info.isCloudPlaceholder, info.hasRecycleBin};
    };
    services.deleteFile = [](const std::u16string &path, bool permanent) {
        const auto mode = permanent ? accio::platform::DeleteMode::Permanent
                                    : accio::platform::DeleteMode::RecycleBin;
        const auto res = accio::platform::deleteFile(std::filesystem::path(path), mode);
        return accio::ui::LibraryController::DeleteItemOutcome{
            toDeleteStatus(res.status), res.win32Error};
    };
    services.queryRecycleBin = [] {
        const auto s = accio::platform::queryRecycleBin();
        return accio::ui::LibraryController::RecycleBinSummaryInfo{
            s.itemCount, s.totalBytes, s.ok};
    };
    services.listRecycleBinItems = [](const std::atomic_bool *cancel, bool *ok) {
        const auto items = accio::platform::listRecycleBinItems(cancel, ok);
        std::vector<accio::ui::LibraryController::RecycleBinEntryInfo> out;
        out.reserve(items.size());
        for (const auto &item : items) {
            out.push_back(accio::ui::LibraryController::RecycleBinEntryInfo{
                QString::fromStdU16String(item.binPath),
                QString::fromStdU16String(item.name),
                QString::fromStdU16String(item.originalFolder),
                QString::fromStdU16String(item.originalPath),
                item.sizeBytes,
                item.deletedUtcMs,
                item.isFolder,
            });
        }
        return out;
    };
    services.restoreRecycleBinItems = [](const QStringList &binPaths,
                                         const std::function<void(int, int)> &onProgress,
                                         const std::atomic_bool *cancel) {
        std::vector<std::u16string> paths;
        paths.reserve(std::size_t(binPaths.size()));
        for (const QString &p : binPaths)
            paths.push_back(p.toStdU16String());
        return toRecycleBinBatchOutcome(
            accio::platform::restoreRecycleBinItems(paths, onProgress, cancel));
    };
    services.deleteRecycleBinItemsPermanently = [](const QStringList &binPaths,
                                                   const std::function<void(int, int)> &onProgress,
                                                   const std::atomic_bool *cancel) {
        std::vector<std::u16string> paths;
        paths.reserve(std::size_t(binPaths.size()));
        for (const QString &p : binPaths)
            paths.push_back(p.toStdU16String());
        return toRecycleBinBatchOutcome(
            accio::platform::deleteRecycleBinItemsPermanently(paths, onProgress, cancel));
    };
    services.emptyRecycleBin = [] {
        return toRecycleBinStatus(accio::platform::emptyRecycleBin());
    };
    for (const accio::platform::KnownFoldersWin::QuickFolder &folder : knownFolders.userQuickFolders()) {
        const QString id = QString::fromStdU16String(folder.id);
        QString displayName = id;
        if (id == QLatin1String("downloads"))
            displayName = QStringLiteral("Downloads");
        else if (id == QLatin1String("desktop"))
            displayName = QStringLiteral("Desktop");
        else if (id == QLatin1String("documents"))
            displayName = QStringLiteral("Documents");
        else if (id == QLatin1String("telegram"))
            displayName = QStringLiteral("Telegram Desktop");
        const std::u16string path16 = folder.path.u16string();
        services.quickFolders.push_back(
            {id, displayName, QString::fromUtf16(path16.data(), qsizetype(path16.size()))});
    }
    services.zone = QTimeZone::systemTimeZone();
    services.diskSpace = [](const std::u16string &rootPath, quint64 &totalBytes, quint64 &freeBytes) {
        const auto space = accio::platform::diskSpaceFor(std::filesystem::path(rootPath));
        if (!space)
            return false;
        totalBytes = space->totalBytes;
        freeBytes = space->freeBytes;
        return true;
    };
    accio::ui::LibraryController library(std::move(services), preferences);
    accio::ui::LibraryController::setInstance(&library);

    // Live file watcher and drive/power monitor (disabled in headless smoke/screenshot runs).
    // Declared after `library` so their threads stop and join before `library` is destroyed.
    const bool enableBackgroundMonitors =
        !parser.isSet(smokeOption) && !parser.isSet(screenshotOption);
    std::unique_ptr<accio::watch::DirectoryWatcherWin> liveWatcher;
    std::unique_ptr<accio::platform::DeviceMonitorWin> deviceMonitor;
    if (enableBackgroundMonitors) {
        liveWatcher = std::make_unique<accio::watch::DirectoryWatcherWin>(library.changeSink());
        library.setChangeSource(liveWatcher.get());
        deviceMonitor = std::make_unique<accio::platform::DeviceMonitorWin>(
            accio::platform::DeviceMonitorWin::Callbacks{
                .onDrivesChanged =
                    [&library] {
                        QMetaObject::invokeMethod(
                            &library, [&library] { library.notifyDrivesChanged(); },
                            Qt::QueuedConnection);
                    },
                .onSystemResumed =
                    [&library] {
                        QMetaObject::invokeMethod(
                            &library, [&library] { library.notifySystemResumed(); },
                            Qt::QueuedConnection);
                    },
            });
    }

    // Thumbnails: own worker threads and a saved cache next to the index. Declared after the
    // library, so it stops (and its callbacks end) before the library goes away.
    accio::thumbs::ThumbnailService::Options thumbOptions;
    thumbOptions.cacheFile = QDir(dataDir).filePath(QStringLiteral("thumbs.db"));
    accio::thumbs::ThumbnailService thumbnails(thumbOptions);

    QQmlApplicationEngine engine;
    engine.addImageProvider(QStringLiteral("thumbs"), new ThumbnailProvider(&library, &thumbnails));
    QTranslator translator;
    applyLanguage(app, engine, translator, preferences.language());
    QObject::connect(&preferences, &accio::ui::Preferences::languageChanged, &engine,
                     [&] { applyLanguage(app, engine, translator, preferences.language()); });

    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreationFailed, &app,
        [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    if (parser.isSet(pageOption))
        engine.setInitialProperties({{QStringLiteral("currentKey"), parser.value(pageOption)}});
    engine.loadFromModule("AccioDesk", "Main");
    if (engine.rootObjects().isEmpty())
        return 1;

    if (parser.isSet(screenshotOption)) {
        const QString file = parser.value(screenshotOption);
        QTimer::singleShot(800, &app, [&engine, file] {
            auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
            const bool saved = window && window->grabWindow().save(file);
            QCoreApplication::exit(saved ? 0 : 2);
        });
    } else if (parser.isSet(smokeOption) && !parser.isSet(scanNowOption)) {
        QTimer::singleShot(300, &app, [] { QCoreApplication::exit(0); });
    }

    if (parser.isSet(scanNowOption)) {
        if (parser.isSet(smokeOption)) {
            QObject::connect(&library, &accio::ui::LibraryController::stateChanged, &app, [&library] {
                if (!library.scanning())
                    QCoreApplication::exit(0);
            });
        }
        library.startScan();
        if (parser.isSet(smokeOption) && !library.scanning())
            QTimer::singleShot(0, &app, [] { QCoreApplication::exit(0); });
    } else if (enableBackgroundMonitors) {
        QTimer::singleShot(0, &library, [&library] {
            library.refreshRecycleBinSummary();
            library.startStartupCatchUp();
        });
    }

    return QGuiApplication::exec();
}
