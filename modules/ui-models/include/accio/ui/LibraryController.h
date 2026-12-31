#pragma once

// The library as QML sees it: state, scan control, counts and file actions.

#include "accio/core/IChangeSource.h"
#include "accio/core/IJournalSync.h"
#include "accio/core/ILibraryStore.h"
#include "accio/core/IScanner.h"
#include "accio/core/IScopePolicy.h"
#include "accio/locale/LocaleFormat.h"
#include "accio/ui/ScanPlan.h"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimeZone>
#include <QVariantList>
#include <QVariantMap>
#include <QtQmlIntegration/qqmlintegration.h>

#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

class QQmlEngine;
class QJSEngine;

namespace accio::ui {

class Preferences;

/// Owns the scan thread and tells the models when the library changed.
/// Lives on the GUI thread. All services are passed in by the app (composition root, D72).
class LibraryController : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(State state READ state NOTIFY stateChanged)
    Q_PROPERTY(bool scanning READ scanning NOTIFY stateChanged)
    /// True only while a background catch-up or fallback rescan has been running > 1 s (F-030).
    Q_PROPERTY(bool updating READ updating NOTIFY updatingChanged)
    /// Files found so far by the running scan (0 when no scan runs), and the same as text.
    Q_PROPERTY(qint64 foundFiles READ foundFiles NOTIFY progressChanged)
    Q_PROPERTY(QString foundFilesText READ foundFilesText NOTIFY progressChanged)
    /// Folders the last scan could not read.
    Q_PROPERTY(qint64 unreadableFolders READ unreadableFolders NOTIFY progressChanged)
    /// The scan roots as text ("C:\", "D:\"), for the first-run text.
    Q_PROPERTY(QStringList rootNames READ rootNames CONSTANT)
    Q_PROPERTY(QStringList unreadableList READ unreadableList NOTIFY progressChanged)
    Q_PROPERTY(QVariantList quickFolders READ quickFolders CONSTANT)
    /// True while a background file deletion job is running.
    Q_PROPERTY(bool deleting READ deleting NOTIFY deleteStateChanged)
    Q_PROPERTY(int deleteProcessed READ deleteProcessed NOTIFY deleteProgressChanged)
    Q_PROPERTY(int deleteTotal READ deleteTotal NOTIFY deleteProgressChanged)
    /// Summary of the Windows Recycle Bin (item count and total bytes).
    Q_PROPERTY(qint64 recycleBinCount READ recycleBinCount NOTIFY recycleBinSummaryChanged)
    Q_PROPERTY(QString recycleBinCountText READ recycleBinCountText NOTIFY recycleBinSummaryChanged)
    Q_PROPERTY(QString recycleBinBytesText READ recycleBinBytesText NOTIFY recycleBinSummaryChanged)

public:
    enum class State {
        Empty,    ///< the index has no entries and no scan runs
        Scanning, ///< a scan runs
        Ready     ///< the index has entries and no scan runs
    };
    Q_ENUM(State)

    enum class OpenOutcome {
        Ok,
        NotFound,
        NoAssociation,
        Failed,
        DriveNotConnected ///< the entry's drive is not connected now; nothing was opened or removed
    };
    Q_ENUM(OpenOutcome)

    enum class DeleteStatus {
        Ok = 0,
        NotFound,
        TooBigForRecycleBin,
        NoRecycleBin,
        InUse,
        AccessDenied,
        IsDirectory,
        Cancelled,
        Failed
    };
    Q_ENUM(DeleteStatus)

    struct DeleteProbeInfo {
        bool exists = false;
        bool isDirectory = false;
        bool isCloudPlaceholder = false;
        bool hasRecycleBin = false;
    };

    struct DeleteItemOutcome {
        DeleteStatus status = DeleteStatus::Failed;
        std::uint32_t win32Error = 0;
    };

    enum class RecycleBinStatus {
        Ok = 0,
        NotFound,
        AccessDenied,
        InUse,
        DestExists,
        Cancelled,
        Failed
    };
    Q_ENUM(RecycleBinStatus)

    struct RecycleBinSummaryInfo {
        qint64 itemCount = 0;
        qint64 totalBytes = 0;
        bool ok = false;
    };

    struct RecycleBinEntryInfo {
        QString binPath;
        QString name;
        QString originalFolder;
        QString originalPath;
        qint64 sizeBytes = 0;
        qint64 deletedUtcMs = 0;
        bool isFolder = false;
    };

    struct RecycleBinOpItemOutcome {
        QString binPath;
        RecycleBinStatus status = RecycleBinStatus::Failed;
        quint32 win32Error = 0;
    };

    struct RecycleBinBatchOutcome {
        std::vector<RecycleBinOpItemOutcome> items;
        bool cancelled = false;
    };

    struct QuickFolderInfo {
        QString id;
        QString displayName;
        QString path;
    };

    struct Services {
        /// Reader for the GUI thread. Must outlive the controller.
        core::ILibraryReader *reader = nullptr;
        /// Creates the writer. Called on the scan thread at the start of every scan; the writer
        /// is destroyed on that thread when the scan ends.
        std::function<std::unique_ptr<core::ILibraryWriter>()> makeWriter;
        /// Used only on the scan thread. Must outlive the controller.
        core::IScanner *scanner = nullptr;
        const core::IScopePolicy *policy = nullptr;
        std::vector<ScanRoot> roots;
        /// File actions (F-021). Called on the GUI thread with an absolute path.
        std::function<OpenOutcome(const std::u16string &path)> openFile;
        std::function<OpenOutcome(const std::u16string &path)> showInFolder;
        /// Quick-access folders shown on Home and opened in the system file manager.
        std::vector<QuickFolderInfo> quickFolders;
        std::function<OpenOutcome(const std::u16string &path)> openFolder;
        /// Time zone for dates shown in lists.
        QTimeZone zone = QTimeZone::UTC;
        /// When set, the roots and the policy of a scan come from the plan (roots = the included drives);
        /// `roots` and `policy` are then ignored.
        IScanPlan *plan = nullptr;
        /// Creates a reader for another thread (search). May be empty.
        std::function<std::unique_ptr<core::ILibraryReader>()> makeReader;
        /// Current time in milliseconds since 1970 UTC. Empty: the system clock.
        std::function<qint64()> nowMs;
        /// Total and free bytes of the volume of a root path; false when unknown. May be empty.
        std::function<bool(const std::u16string &rootPath, quint64 &totalBytes, quint64 &freeBytes)> diskSpace;
        /// Live watcher, coalescer, and journal sync (F-029, F-030). Optional (nullptr in headless/smoke).
        core::IChangeSource *changeSource = nullptr;
        core::IChangeCoalescer *coalescer = nullptr;
        core::IJournalSync *journalSync = nullptr;
        /// Persistent SQLite cache for duplicate file hashes (empty = in-memory only).
        std::u16string hashCachePath;
        /// Safe file delete hooks (F-028, F-037). Wired in app/main.cpp; optional in headless tests.
        std::function<DeleteProbeInfo(const std::u16string &path)> probeFileForDelete;
        std::function<DeleteItemOutcome(const std::u16string &path, bool permanent)> deleteFile;
        /// Windows Recycle Bin hooks. Wired in app/main.cpp; optional in headless tests.
        std::function<RecycleBinSummaryInfo()> queryRecycleBin;
        std::function<std::vector<RecycleBinEntryInfo>(const std::atomic_bool *cancel, bool *ok)>
            listRecycleBinItems;
        std::function<RecycleBinBatchOutcome(const QStringList &binPaths,
                                             const std::function<void(int, int)> &onProgress,
                                             const std::atomic_bool *cancel)>
            restoreRecycleBinItems;
        std::function<RecycleBinBatchOutcome(const QStringList &binPaths,
                                             const std::function<void(int, int)> &onProgress,
                                             const std::atomic_bool *cancel)>
            deleteRecycleBinItemsPermanently;
        std::function<RecycleBinStatus()> emptyRecycleBin;
    };

    /// \p preferences must outlive the controller.
    LibraryController(Services services, Preferences &preferences, QObject *parent = nullptr);
    /// Cancels a running scan and waits for the scan thread.
    ~LibraryController() override;

    State state() const { return m_state; }
    bool scanning() const { return m_state == State::Scanning; }
    bool updating() const;
    qint64 foundFiles() const { return m_foundFiles; }
    QString foundFilesText() const;
    qint64 unreadableFolders() const { return m_unreadableFolders; }
    QStringList rootNames() const;
    /// Folders the last scan could not read, at most 500, in scan order.
    QStringList unreadableList() const;
    QVariantList quickFolders() const;

    /// Scans every root again from the start (each volume is replaced in the index).
    /// Does nothing while a scan runs or when there are no roots.
    Q_INVOKABLE void startScan();
    /// Asks the running scan to stop. The state changes when the scan thread has ended.
    Q_INVOKABLE void cancelScan();

    Q_INVOKABLE accio::ui::LibraryController::OpenOutcome openEntry(qint64 entryId);
    Q_INVOKABLE accio::ui::LibraryController::OpenOutcome showEntryInFolder(qint64 entryId);
    Q_INVOKABLE accio::ui::LibraryController::OpenOutcome openQuickFolder(const QString &path);
    /// Absolute path of the folder that holds the entry ("D:\Photos"); empty if unknown.
    Q_INVOKABLE QString entryFolder(qint64 entryId);
    /// Removes an entry that is gone from disk (F-020). False (nothing started) while a scan or
    /// another maintenance job runs or without makeWriter.
    Q_INVOKABLE bool forgetEntry(qint64 entryId);
    /// Removes a volume with all its entries (F-032). Same guards as forgetEntry().
    Q_INVOKABLE bool removeVolume(int volumeId);
    /// Reads the counts again and emits countsChanged() always.
    Q_INVOKABLE void refreshLibrary();
    /// Runs non-blocking offline catch-up on startup and starts live watchers (F-029, F-030).
    Q_INVOKABLE void startStartupCatchUp();

    bool deleting() const;
    int deleteProcessed() const;
    int deleteTotal() const;
    /// Probes selected entries for safe deletion (connected, exists, cloud, Recycle Bin, duplicate names).
    Q_INVOKABLE QVariantMap prepareDelete(const QVariantList &entryIds);
    /// Starts deleting \p entryIds on the serialized worker (Recycle Bin by default, never silent permanent).
    Q_INVOKABLE bool startDelete(const QVariantList &entryIds, bool permanent = false);
    /// Stops the running delete job cleanly after the current file.
    Q_INVOKABLE void cancelDelete();
    /// Copies native full paths (newline-separated) of \p entryIds to the clipboard.
    Q_INVOKABLE bool copyEntryPaths(const QVariantList &entryIds);
    /// Copies existing connected local files as CF_HDROP URLs to the clipboard.
    Q_INVOKABLE bool copyEntryFiles(const QVariantList &entryIds);

    qint64 recycleBinCount() const;
    QString recycleBinCountText() const;
    QString recycleBinBytesText() const;
    /// Queries the Windows Recycle Bin item count and total size in the background.
    Q_INVOKABLE void refreshRecycleBinSummary();

    /// Receives raw live file system events from IChangeSource (safe from any thread).
    core::IChangeSink &changeSink();
    /// Attaches or replaces the live change source after construction (D72 RAII ordering).
    void setChangeSource(core::IChangeSource *source);
    /// Notifies the controller that local drives arrived/departed or system woke from sleep.
    void notifyDrivesChanged();
    void notifySystemResumed();

    // For the models of this module (not for QML).
    const core::LibraryCounts &counts() const { return m_counts; }
    core::ILibraryReader *reader() const { return m_services.reader; }
    locale::Language language() const;
    const QTimeZone &zone() const { return m_services.zone; }
    Preferences &preferences() const { return m_preferences; }
    IScanPlan *plan() const;
    const Services &services() const;
    /// services.nowMs() or the system clock.
    qint64 nowMs() const;

    struct VolumePresentation {
        bool connected = false;
        QString label;
    };
    /// Connection state and display label ("Label (E:)" or "E:") keyed by VolumeId.
    std::unordered_map<core::VolumeId, VolumePresentation> volumePresentationMap() const;
    static QString formatDriveLabel(const QString &label, const QString &rootPath);

    /// QML singleton factory: returns the instance registered with setInstance().
    static LibraryController *create(QQmlEngine *qmlEngine, QJSEngine *jsEngine);
    /// The app registers its instance before loading QML and keeps ownership.
    static void setInstance(LibraryController *instance);
    static LibraryController *instance();

signals:
    void stateChanged();
    void updatingChanged();
    void progressChanged();
    /// The kept counts changed. During a scan at most about 4 times per second; once more when
    /// the scan ends.
    void countsChanged();
    /// Incremental live/catch-up changes committed; bitmask of affected core::Category values.
    void libraryMutated(quint32 categoryMask);
    /// The interface language changed: texts made by the models must be built again.
    void languageChanged();
    /// An entry was removed from the index because its file is gone.
    void entryForgotten(qint64 entryId);
    /// One or more entries were removed by a completed delete job (for instant in-place UI updates).
    void entriesRemoved(const QVariantList &entryIds);
    /// A volume was removed, or a scan ended.
    void volumesChanged();
    void deleteStateChanged();
    void deleteProgressChanged();
    void deleteFinished(const QVariantMap &report);
    void recycleBinSummaryChanged();

private:
    class ScanWorker;
    void onBatchStored(qint64 filesInBatch);
    void onScanFinished(qint64 unreadableFolders);
    void publishCounts();
    void updateState();

    Services m_services;
    Preferences &m_preferences;
    core::LibraryCounts m_counts;
    State m_state = State::Empty;
    qint64 m_foundFiles = 0;
    qint64 m_unreadableFolders = 0;
    struct Private;
    std::unique_ptr<Private> d;
};

} // namespace accio::ui
