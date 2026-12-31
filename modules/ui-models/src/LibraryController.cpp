#include "accio/ui/LibraryController.h"

#include "VolumeMatch.h"
#include "accio/ui/Preferences.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJSEngine>
#include <QMetaObject>
#include <QMimeData>
#include <QTimer>
#include <QUrl>
#include <QVariantMap>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace accio::ui {
namespace {

LibraryController *g_instance = nullptr;

constexpr int kCountsIntervalMs = 250;
constexpr int kCoalesceIntervalMs = 250;
constexpr int kUpdatingThresholdMs = 1000;
constexpr qint64 kSelfDeleteSuppressMs = 2000;
constexpr qint64 kBulkDeleteSuppressMs = 10000;
constexpr qsizetype kMaxUnreadableListed = 500;
constexpr qsizetype kMaxDeletePreviewItems = 5;

QString toQString(const std::u16string &text)
{
    return QString::fromUtf16(text.data(), qsizetype(text.size()));
}

QString folderFromPath(const std::u16string &path)
{
    const std::size_t cut = path.rfind(u'\\');
    if (cut == std::u16string::npos)
        return {};
    const bool driveRoot = cut == 0 || (cut == 2 && path[1] == u':');
    return QString::fromUtf16(path.data(), qsizetype(driveRoot ? cut + 1 : cut));
}

QString fileNameFromPath(const std::u16string &path)
{
    const std::size_t cut = path.rfind(u'\\');
    if (cut == std::u16string::npos)
        return toQString(path);
    return QString::fromUtf16(path.data() + cut + 1, qsizetype(path.size() - cut - 1));
}

std::vector<qint64> uniquePositiveIds(const QVariantList &entryIds)
{
    std::vector<qint64> out;
    out.reserve(std::size_t(entryIds.size()));
    std::unordered_set<qint64> seen;
    seen.reserve(std::size_t(entryIds.size()));
    for (const QVariant &v : entryIds) {
        bool ok = false;
        const qint64 id = v.toLongLong(&ok);
        if (ok && id > 0 && seen.insert(id).second)
            out.push_back(id);
    }
    return out;
}

bool isPathConnected(const LibraryController::Services &services,
                     const std::vector<core::VolumeSummary> &volumes,
                     const std::u16string &path)
{
    if (path.empty())
        return false;
    std::vector<core::VolumeInfo> candidates;
    for (const core::VolumeSummary &summary : volumes) {
        if (detail::pathIsOnRoot(path, summary.info.rootPath))
            candidates.push_back(summary.info);
    }
    if (candidates.size() != 1)
        return true;
    const core::VolumeInfo &info = candidates.front();
    if (services.plan) {
        for (const DriveChoice &choice : services.plan->drives()) {
            if (detail::sameVolume(choice.root.volume, info))
                return true;
        }
        return false;
    }
    for (const ScanRoot &root : services.roots) {
        if (detail::sameVolume(root.volume, info))
            return true;
    }
    return false;
}

QString deleteStatusReason(LibraryController::DeleteStatus status)
{
    using DS = LibraryController::DeleteStatus;
    switch (status) {
    case DS::Ok:
        return {};
    case DS::NotFound:
        return LibraryController::tr("File no longer exists.");
    case DS::TooBigForRecycleBin:
        return LibraryController::tr("Too large for the Recycle Bin.");
    case DS::NoRecycleBin:
        return LibraryController::tr("This drive does not have a Recycle Bin.");
    case DS::InUse:
        return LibraryController::tr("File is open in another program.");
    case DS::AccessDenied:
        return LibraryController::tr("Permission denied.");
    case DS::IsDirectory:
        return LibraryController::tr("Folder deletion is not available yet.");
    case DS::Cancelled:
        return LibraryController::tr("Cancelled.");
    case DS::Failed:
        break;
    }
    return LibraryController::tr("Could not delete this file.");
}

QString foldRelPath(const std::u16string &rootPath, const std::u16string &relPath)
{
    QString r = toQString(rootPath);
    if (!r.endsWith(QLatin1Char('\\')))
        r += QLatin1Char('\\');
    QString rel = toQString(relPath);
    rel.replace(QLatin1Char('/'), QLatin1Char('\\'));
    while (rel.startsWith(QLatin1Char('\\')))
        rel.remove(0, 1);
    return (r + rel).toCaseFolded();
}

/// Sink used during background single-volume fallback rescans inside CatchUpJob.
class SilentScanSink final : public core::IScanSink
{
public:
    SilentScanSink(core::ILibraryWriter &writer, core::VolumeId volume)
        : m_writer(writer), m_volume(volume)
    {
    }
    void onRecords(std::span<const core::ScanRecord> batch) override
    {
        m_writer.appendBatch(m_volume, batch);
    }
    void onUnreadable(const std::filesystem::path &, core::ScanIssue, std::uint32_t) override {}

private:
    core::ILibraryWriter &m_writer;
    core::VolumeId m_volume;
};

} // namespace

struct LibraryController::Private {
    struct CatchUpTarget {
        core::VolumeSummary summary;
        std::filesystem::path rootPath;
        std::vector<core::FolderStamp> stamps;
    };

    struct Job {
        enum class Kind { FullScan, CatchUp, LiveDelta, Maintenance };
        Kind kind = Kind::Maintenance;
        std::shared_ptr<std::atomic<bool>> cancel;
        std::function<void(const std::atomic<bool> &)> run;
    };

    class Sink final : public core::IChangeSink
    {
    public:
        explicit Sink(LibraryController &ctrl) : m_ctrl(ctrl) {}
        void onEvents(std::span<const core::RawFsEvent> events) override
        {
            m_ctrl.d->handleRawEvents(&m_ctrl, events);
        }
        void onOverflow(core::VolumeId volume) override
        {
            QMetaObject::invokeMethod(
                &m_ctrl, [ctrl = &m_ctrl, volume] { ctrl->d->enqueueOverflowCatchUp(ctrl, volume); },
                Qt::QueuedConnection);
        }
        void onWatchError(core::VolumeId, std::uint32_t) override {}

    private:
        LibraryController &m_ctrl;
    };

    explicit Private(LibraryController &owner) : sink(owner) {}

    // Worker thread and serialized job queue.
    std::mutex jobMutex;
    std::condition_variable jobCv;
    std::deque<Job> jobQueue;
    std::shared_ptr<std::atomic<bool>> activeCancel;
    bool workerStarted = false;
    bool stopping = false;
    std::thread workerThread;

    // GUI-thread state.
    QTimer *countsTimer = nullptr;
    QTimer *updatingTimer = nullptr;
    QTimer *coalesceTimer = nullptr;
    QTimer *retryTimer = nullptr;
    bool maintenanceActive = false;
    bool deleting = false;
    int deleteProcessed = 0;
    int deleteTotal = 0;
    std::shared_ptr<std::atomic<bool>> deleteCancel;
    bool updating = false;
    int activeCatchUpJobs = 0;
    qint64 recycleBinCount = 0;
    qint64 recycleBinBytes = 0;
    std::atomic_bool recycleBinQueryInFlight{false};
    std::atomic_bool recycleBinStopping{false};
    std::mutex recycleBinThreadMutex;
    std::thread recycleBinQueryThread;
    QStringList unreadableList;
    std::function<void(bool)> maintenanceDone;
    std::unordered_map<QString, qint64> suppressedDeletes;

    // Shared between watcher thread and GUI thread under coalescerMutex.
    std::mutex coalescerMutex;
    std::unordered_map<core::VolumeId, std::filesystem::path> watchedRootMap;
    std::shared_ptr<const core::IScopePolicy> watchedPolicy;
    Sink sink;

    void ensureWorkerStarted()
    {
        if (workerStarted)
            return;
        workerStarted = true;
        workerThread = std::thread([this] { workerLoop(); });
    }

    void workerLoop()
    {
        for (;;) {
            Job job;
            bool isStopping = false;
            {
                std::unique_lock lock(jobMutex);
                jobCv.wait(lock, [this] { return stopping || !jobQueue.empty(); });
                if (jobQueue.empty())
                    return;
                job = std::move(jobQueue.front());
                jobQueue.pop_front();
                activeCancel = job.cancel;
                isStopping = stopping;
            }
            const bool cancelled = job.cancel && job.cancel->load(std::memory_order_relaxed);
            const bool skipped = (job.kind != Job::Kind::Maintenance)
                && ((isStopping && cancelled) || (job.kind == Job::Kind::LiveDelta && cancelled));
            if (job.run && !skipped)
                job.run(*job.cancel);
            {
                std::lock_guard lock(jobMutex);
                activeCancel.reset();
            }
        }
    }

    std::shared_ptr<std::atomic<bool>> enqueueJob(Job::Kind kind,
                                                  std::function<void(const std::atomic<bool> &)> fn)
    {
        auto cancel = std::make_shared<std::atomic<bool>>(false);
        {
            std::lock_guard lock(jobMutex);
            if (stopping)
                return cancel;
            ensureWorkerStarted();
            jobQueue.push_back(Job{kind, cancel, std::move(fn)});
        }
        jobCv.notify_one();
        return cancel;
    }

    void cancelAll()
    {
        std::lock_guard lock(jobMutex);
        if (activeCancel)
            activeCancel->store(true, std::memory_order_release);
        for (Job &j : jobQueue) {
            if (j.kind != Job::Kind::Maintenance && j.cancel)
                j.cancel->store(true, std::memory_order_release);
        }
    }

    /// Reads the kept counts again. The state follows the counts unless a scan runs.
    /// Returns true when the state changed.
    bool reloadCounts(LibraryController *q)
    {
        if (q->m_services.reader)
            q->m_counts = q->m_services.reader->counts();
        if (q->m_state == State::Scanning)
            return false;
        const State before = q->m_state;
        q->updateState();
        return before != q->m_state;
    }

    /// Runs \p job with a fresh writer on the serialized worker; \p done runs on the GUI thread.
    bool startMaintenance(LibraryController *q, std::function<bool(core::ILibraryWriter &)> job,
                          std::function<void(bool)> done)
    {
        if (q->m_state == State::Scanning || maintenanceActive || !q->m_services.makeWriter)
            return false;
        maintenanceActive = true;
        maintenanceDone = std::move(done);
        enqueueJob(Job::Kind::Maintenance,
                   [q, makeWriter = q->m_services.makeWriter, job = std::move(job)](
                       const std::atomic<bool> &) {
                       bool ok = false;
                       {
                           std::unique_ptr<core::ILibraryWriter> writer = makeWriter();
                           ok = writer && job(*writer);
                       } // destroyed on worker thread
                       QMetaObject::invokeMethod(
                           q, [q, ok] { q->d->finishMaintenance(ok); }, Qt::QueuedConnection);
                   });
        return true;
    }

    void finishMaintenance(bool ok)
    {
        maintenanceActive = false;
        std::function<void(bool)> done = std::move(maintenanceDone);
        maintenanceDone = nullptr;
        if (done)
            done(ok);
    }

    std::vector<std::pair<ScanRoot, bool>> resolveConfiguredRoots(
        const LibraryController *q,
        std::shared_ptr<const core::IScopePolicy> &policyOut) const
    {
        std::vector<std::pair<ScanRoot, bool>> out;
        if (q->m_services.plan) {
            for (const DriveChoice &drive : q->m_services.plan->drives())
                out.emplace_back(drive.root, drive.included);
            policyOut = q->m_services.plan->policy();
        } else {
            for (const ScanRoot &root : q->m_services.roots)
                out.emplace_back(root, true);
            if (q->m_services.policy) {
                const core::IScopePolicy *raw = q->m_services.policy;
                policyOut = std::shared_ptr<const core::IScopePolicy>(raw, [](const core::IScopePolicy *) {});
            }
        }
        return out;
    }

    void syncWatchedVolumes(LibraryController *q)
    {
        if (q->m_state == State::Scanning)
            return;
        std::shared_ptr<const core::IScopePolicy> policy;
        const auto configured = resolveConfiguredRoots(q, policy);
        std::vector<std::pair<core::VolumeId, std::filesystem::path>> watchList;
        std::unordered_map<core::VolumeId, std::filesystem::path> newRootMap;

        if (q->m_services.reader) {
            for (const core::VolumeSummary &vol : q->m_services.reader->volumes()) {
                for (const auto &[root, included] : configured) {
                    if (included && detail::sameVolume(root.volume, vol.info)) {
                        watchList.emplace_back(vol.id, root.path);
                        newRootMap.emplace(vol.id, root.path);
                        break;
                    }
                }
            }
        }
        {
            std::lock_guard lock(coalescerMutex);
            watchedRootMap = std::move(newRootMap);
            watchedPolicy = std::move(policy);
        }
        if (q->m_services.changeSource)
            q->m_services.changeSource->setWatchedVolumes(watchList);
    }

    void handleRawEvents(LibraryController *q, std::span<const core::RawFsEvent> events)
    {
        if (!q->m_services.coalescer || events.empty())
            return;
        bool needTimer = false;
        {
            std::lock_guard lock(coalescerMutex);
            q->m_services.coalescer->push(events, watchedRootMap, watchedPolicy.get());
            needTimer = q->m_services.coalescer->hasPending();
        }
        if (needTimer) {
            QMetaObject::invokeMethod(
                q, [q] { q->d->scheduleCoalesceTimer(q); }, Qt::QueuedConnection);
        }
    }

    void scheduleCoalesceTimer(LibraryController *q)
    {
        if (stopping || q->m_state == State::Scanning)
            return;
        if (!coalesceTimer) {
            coalesceTimer = new QTimer(q);
            coalesceTimer->setSingleShot(true);
            coalesceTimer->setInterval(kCoalesceIntervalMs);
            QObject::connect(coalesceTimer, &QTimer::timeout, q, [q] { q->d->flushLiveChanges(q); });
        }
        if (!coalesceTimer->isActive())
            coalesceTimer->start();
    }

    void scheduleRetryTimer(LibraryController *q)
    {
        if (stopping || !q->m_services.coalescer)
            return;
        int delay = -1;
        {
            std::lock_guard lock(coalescerMutex);
            delay = q->m_services.coalescer->nextRetryDelayMs(q->nowMs());
        }
        if (delay < 0)
            return;
        if (!retryTimer) {
            retryTimer = new QTimer(q);
            retryTimer->setSingleShot(true);
            QObject::connect(retryTimer, &QTimer::timeout, q, [q] { q->d->flushRetries(q); });
        }
        retryTimer->start(std::max(1, delay));
    }

    void filterSuppressedDeletes(LibraryController *q,
                                 std::vector<core::CoalescedVolumeBatch> &batches,
                                 const std::unordered_map<core::VolumeId, std::filesystem::path> &roots)
    {
        const qint64 now = q->nowMs();
        for (auto it = suppressedDeletes.begin(); it != suppressedDeletes.end();) {
            if (it->second <= now)
                it = suppressedDeletes.erase(it);
            else
                ++it;
        }
        if (suppressedDeletes.empty())
            return;
        for (core::CoalescedVolumeBatch &b : batches) {
            const auto rit = roots.find(b.volume);
            if (rit == roots.end())
                continue;
            const std::u16string root16 = rit->second.u16string();
            std::erase_if(b.removedRelPaths, [&](const std::u16string &rel) {
                return suppressedDeletes.count(foldRelPath(root16, rel)) != 0;
            });
        }
        std::erase_if(batches, [](const core::CoalescedVolumeBatch &b) {
            return b.changedRelPaths.empty() && b.removedRelPaths.empty();
        });
    }

    void dispatchLiveBatches(LibraryController *q, std::vector<core::CoalescedVolumeBatch> batches)
    {
        if (batches.empty() || !q->m_services.makeWriter || !q->m_services.journalSync)
            return;
        std::unordered_map<core::VolumeId, std::filesystem::path> rootMap;
        std::shared_ptr<const core::IScopePolicy> policy;
        {
            std::lock_guard lock(coalescerMutex);
            rootMap = watchedRootMap;
            policy = watchedPolicy;
        }
        if (!policy) {
            resolveConfiguredRoots(q, policy);
            if (!policy)
                return;
        }
        filterSuppressedDeletes(q, batches, rootMap);
        if (batches.empty())
            return;

        enqueueJob(
            Job::Kind::LiveDelta,
            [q, batches = std::move(batches), rootMap = std::move(rootMap),
             policy = std::move(policy), makeWriter = q->m_services.makeWriter,
             journalSync = q->m_services.journalSync](const std::atomic<bool> &cancel) {
                core::CategoryMask touched = 0;
                std::vector<std::pair<core::VolumeId, std::vector<std::u16string>>> retries;
                {
                    std::unique_ptr<core::ILibraryWriter> writer = makeWriter();
                    if (writer) {
                        for (const core::CoalescedVolumeBatch &batch : batches) {
                            if (cancel.load(std::memory_order_relaxed))
                                break;
                            const auto rit = rootMap.find(batch.volume);
                            if (rit == rootMap.end())
                                continue;
                            std::vector<std::u16string> locked;
                            const core::IndexDelta delta = journalSync->resolvePaths(
                                batch.volume, rit->second, batch.changedRelPaths,
                                batch.removedRelPaths, *policy,
                                [&](std::span<const std::u16string> segs) {
                                    return writer->findFileIdByPath(batch.volume, segs);
                                },
                                locked, cancel);
                            if (!locked.empty())
                                retries.emplace_back(batch.volume, std::move(locked));
                            const core::DeltaApplyResult applied = writer->applyDelta(delta);
                            if (applied.ok)
                                touched |= applied.touchedCategories;
                        }
                    }
                }
                QMetaObject::invokeMethod(
                    q,
                    [q, touched, retries = std::move(retries)]() mutable {
                        q->d->onLiveDeltaFinished(q, touched, std::move(retries));
                    },
                    Qt::QueuedConnection);
            });
    }

    void flushLiveChanges(LibraryController *q)
    {
        if (!q->m_services.coalescer || q->m_state == State::Scanning)
            return;
        std::vector<core::CoalescedVolumeBatch> batches;
        {
            std::lock_guard lock(coalescerMutex);
            batches = q->m_services.coalescer->takePending();
        }
        dispatchLiveBatches(q, std::move(batches));
    }

    void flushRetries(LibraryController *q)
    {
        if (!q->m_services.coalescer || q->m_state == State::Scanning)
            return;
        std::vector<core::CoalescedVolumeBatch> batches;
        {
            std::lock_guard lock(coalescerMutex);
            batches = q->m_services.coalescer->takeDueRetries(q->nowMs());
        }
        dispatchLiveBatches(q, std::move(batches));
        scheduleRetryTimer(q);
    }

    void onLiveDeltaFinished(
        LibraryController *q,
        core::CategoryMask touched,
        std::vector<std::pair<core::VolumeId, std::vector<std::u16string>>> retries)
    {
        if (!retries.empty() && q->m_services.coalescer) {
            const qint64 now = q->nowMs();
            {
                std::lock_guard lock(coalescerMutex);
                for (const auto &[volId, paths] : retries)
                    q->m_services.coalescer->scheduleRetries(volId, paths, now);
            }
            scheduleRetryTimer(q);
        }
        if (touched != 0) {
            const bool stateChangedNow = reloadCounts(q);
            emit q->countsChanged();
            if (stateChangedNow)
                emit q->stateChanged();
            emit q->libraryMutated(quint32(touched));
        }
    }

    void enqueueCatchUp(LibraryController *q, core::VolumeId targetVolumeId)
    {
        if (q->m_state == State::Scanning || !q->m_services.makeWriter || !q->m_services.reader
            || !q->m_services.journalSync) {
            return;
        }
        std::shared_ptr<const core::IScopePolicy> policy;
        const auto configured = resolveConfiguredRoots(q, policy);
        if (!policy)
            return;

        std::vector<CatchUpTarget> targets;
        for (const core::VolumeSummary &vol : q->m_services.reader->volumes()) {
            if (targetVolumeId != 0 && vol.id != targetVolumeId)
                continue;
            for (const auto &[root, included] : configured) {
                if (included && detail::sameVolume(root.volume, vol.info)) {
                    CatchUpTarget t;
                    t.summary = vol;
                    t.rootPath = root.path;
                    if (vol.journal.journalId == 0)
                        t.stamps = q->m_services.reader->folderStamps(vol.id);
                    targets.push_back(std::move(t));
                    break;
                }
            }
        }
        if (targets.empty()) {
            syncWatchedVolumes(q);
            return;
        }

        ++activeCatchUpJobs;
        if (activeCatchUpJobs == 1 && !updating) {
            if (!updatingTimer) {
                updatingTimer = new QTimer(q);
                updatingTimer->setSingleShot(true);
                updatingTimer->setInterval(kUpdatingThresholdMs);
                QObject::connect(updatingTimer, &QTimer::timeout, q, [q] {
                    if (q->d->activeCatchUpJobs > 0 && !q->d->updating) {
                        q->d->updating = true;
                        emit q->updatingChanged();
                    }
                });
            }
            updatingTimer->start();
        }

        enqueueJob(
            Job::Kind::CatchUp,
            [q, targets = std::move(targets), policy = std::move(policy),
             makeWriter = q->m_services.makeWriter, journalSync = q->m_services.journalSync,
             scanner = q->m_services.scanner](const std::atomic<bool> &cancel) {
                core::CategoryMask touched = 0;
                if (!cancel.load(std::memory_order_relaxed)) {
                    std::unique_ptr<core::ILibraryWriter> writer = makeWriter();
                    if (writer) {
                        for (const CatchUpTarget &t : targets) {
                            if (cancel.load(std::memory_order_relaxed))
                                break;
                            core::CatchUpResult res;
                            if (t.summary.journal.journalId != 0) {
                                res = journalSync->computeCatchUp(t.summary.id, t.rootPath,
                                                                  t.summary.journal, *policy, cancel);
                            } else {
                                res = journalSync->computeFolderMtimeCatchUp(
                                    t.summary.id, t.rootPath, t.stamps, *policy, cancel);
                            }
                            if (res.status == core::CatchUpStatus::AppliedDelta) {
                                const core::DeltaApplyResult applied = writer->applyDelta(res.delta);
                                if (applied.ok)
                                    touched |= applied.touchedCategories;
                            } else if (res.status == core::CatchUpStatus::NeedsFullRescan
                                       && scanner && !cancel.load(std::memory_order_relaxed)) {
                                const auto anchor = journalSync->queryAnchor(t.rootPath);
                                const core::VolumeId vid = writer->beginVolume(t.summary.info);
                                if (vid != 0) {
                                    SilentScanSink sink(*writer, vid);
                                    const core::ScanSummary sum =
                                        scanner->scan(t.rootPath, *policy, sink, cancel);
                                    if (!sum.cancelled) {
                                        if (anchor)
                                            writer->setVolumeJournal(vid, *anchor);
                                        writer->finishVolume(vid);
                                    }
                                    touched |= 0xFFFFFFFFu;
                                }
                            }
                        }
                    }
                }
                QMetaObject::invokeMethod(
                    q, [q, touched] { q->d->onCatchUpFinished(q, touched); }, Qt::QueuedConnection);
            });
    }

    void enqueueOverflowCatchUp(LibraryController *q, core::VolumeId volume)
    {
        if (q->m_services.coalescer) {
            std::lock_guard lock(coalescerMutex);
            q->m_services.coalescer->clearVolume(volume);
        }
        enqueueCatchUp(q, volume);
    }

    void onCatchUpFinished(LibraryController *q, core::CategoryMask touched)
    {
        activeCatchUpJobs = std::max(0, activeCatchUpJobs - 1);
        if (activeCatchUpJobs == 0) {
            if (updatingTimer)
                updatingTimer->stop();
            if (updating) {
                updating = false;
                emit q->updatingChanged();
            }
        }
        if (touched != 0) {
            const bool stateChangedNow = reloadCounts(q);
            emit q->countsChanged();
            if (stateChangedNow)
                emit q->stateChanged();
            emit q->libraryMutated(quint32(touched));
        }
        syncWatchedVolumes(q);
    }
};

LibraryController::LibraryController(Services services, Preferences &preferences, QObject *parent)
    : QObject(parent), m_services(std::move(services)), m_preferences(preferences),
      d(std::make_unique<Private>(*this))
{
    if (m_services.reader)
        m_counts = m_services.reader->counts();
    updateState();

    d->countsTimer = new QTimer(this);
    d->countsTimer->setSingleShot(true);
    d->countsTimer->setInterval(kCountsIntervalMs);
    connect(d->countsTimer, &QTimer::timeout, this, [this] { publishCounts(); });

    connect(&m_preferences, &Preferences::languageChanged, this, [this] {
        emit languageChanged();
        emit progressChanged();
        emit recycleBinSummaryChanged();
    });
}

LibraryController::~LibraryController()
{
    if (m_services.changeSource)
        m_services.changeSource->stop();
    if (d->countsTimer)
        d->countsTimer->stop();
    if (d->updatingTimer)
        d->updatingTimer->stop();
    if (d->coalesceTimer)
        d->coalesceTimer->stop();
    if (d->retryTimer)
        d->retryTimer->stop();
    if (d->deleteCancel)
        d->deleteCancel->store(true, std::memory_order_release);
    d->cancelAll();
    {
        std::lock_guard lock(d->jobMutex);
        d->stopping = true;
    }
    d->jobCv.notify_all();
    if (d->workerThread.joinable())
        d->workerThread.join();
    d->recycleBinStopping.store(true, std::memory_order_release);
    std::thread rbThread;
    {
        std::lock_guard lock(d->recycleBinThreadMutex);
        rbThread = std::move(d->recycleBinQueryThread);
    }
    if (rbThread.joinable())
        rbThread.join();
}

bool LibraryController::updating() const
{
    return d->updating;
}

core::IChangeSink &LibraryController::changeSink()
{
    return d->sink;
}

void LibraryController::setChangeSource(core::IChangeSource *source)
{
    m_services.changeSource = source;
}

QString LibraryController::foundFilesText() const
{
    return locale::formatCount(m_foundFiles, language());
}

QStringList LibraryController::rootNames() const
{
    QStringList names;
    if (m_services.plan) {
        for (const DriveChoice &drive : m_services.plan->drives()) {
            if (drive.included)
                names.append(toQString(drive.root.volume.rootPath));
        }
        return names;
    }
    for (const ScanRoot &root : m_services.roots)
        names.append(toQString(root.volume.rootPath));
    return names;
}

QStringList LibraryController::unreadableList() const
{
    return d->unreadableList;
}

QVariantList LibraryController::quickFolders() const
{
    QVariantList out;
    out.reserve(qsizetype(m_services.quickFolders.size()));
    for (const QuickFolderInfo &folder : m_services.quickFolders) {
        out.append(QVariantMap{
            {QStringLiteral("id"), folder.id},
            {QStringLiteral("name"), folder.displayName},
            {QStringLiteral("path"), folder.path},
        });
    }
    return out;
}

IScanPlan *LibraryController::plan() const
{
    return m_services.plan;
}

const LibraryController::Services &LibraryController::services() const
{
    return m_services;
}

qint64 LibraryController::nowMs() const
{
    return m_services.nowMs ? m_services.nowMs() : QDateTime::currentMSecsSinceEpoch();
}

QString LibraryController::formatDriveLabel(const QString &label, const QString &rootPath)
{
    QString shortRoot = rootPath;
    if (shortRoot.size() == 3 && shortRoot[1] == QLatin1Char(':') && shortRoot[2] == QLatin1Char('\\'))
        shortRoot.chop(1);
    if (!label.isEmpty() && !shortRoot.isEmpty())
        return QStringLiteral("%1 (%2)").arg(label, shortRoot);
    return !shortRoot.isEmpty() ? shortRoot : label;
}

std::unordered_map<core::VolumeId, LibraryController::VolumePresentation>
LibraryController::volumePresentationMap() const
{
    std::unordered_map<core::VolumeId, VolumePresentation> out;
    if (!m_services.reader)
        return out;

    std::vector<core::VolumeInfo> connectedDrives;
    if (m_services.plan) {
        const std::vector<DriveChoice> drives = m_services.plan->drives();
        connectedDrives.reserve(drives.size());
        for (const DriveChoice &choice : drives)
            connectedDrives.push_back(choice.root.volume);
    } else {
        connectedDrives.reserve(m_services.roots.size());
        for (const ScanRoot &root : m_services.roots)
            connectedDrives.push_back(root.volume);
    }

    for (const core::VolumeSummary &summary : m_services.reader->volumes()) {
        VolumePresentation entry;
        std::u16string label16 = summary.info.label;
        for (const core::VolumeInfo &drive : connectedDrives) {
            if (detail::sameVolume(drive, summary.info)) {
                entry.connected = true;
                if (!drive.label.empty())
                    label16 = drive.label;
                break;
            }
        }
        entry.label = formatDriveLabel(toQString(label16), toQString(summary.info.rootPath));
        out.emplace(summary.id, std::move(entry));
    }
    return out;
}

locale::Language LibraryController::language() const
{
    return m_preferences.language() == QLatin1String("fa") ? locale::Language::Persian
                                                           : locale::Language::English;
}

/// Receives the records of one root on the scan thread: stores them and reports file counts.
class LibraryController::ScanWorker final : public core::IScanSink
{
public:
    ScanWorker(LibraryController *controller, core::ILibraryWriter &writer, core::VolumeId volume,
               qint64 &unreadable, QStringList &unreadablePaths)
        : m_controller(controller), m_writer(writer), m_volume(volume), m_unreadable(unreadable),
          m_paths(unreadablePaths)
    {
    }

    void onRecords(std::span<const core::ScanRecord> batch) override
    {
        if (!m_writer.appendBatch(m_volume, batch))
            return;
        qint64 files = 0;
        for (const core::ScanRecord &record : batch) {
            if (record.category != core::Category::Folder)
                ++files;
        }
        LibraryController *controller = m_controller;
        QMetaObject::invokeMethod(
            controller, [controller, files] { controller->onBatchStored(files); },
            Qt::QueuedConnection);
    }

    void onUnreadable(const std::filesystem::path &folder, core::ScanIssue, std::uint32_t) override
    {
        ++m_unreadable;
        if (m_paths.size() < kMaxUnreadableListed)
            m_paths.append(toQString(folder.u16string()));
    }

private:
    LibraryController *m_controller;
    core::ILibraryWriter &m_writer;
    core::VolumeId m_volume;
    qint64 &m_unreadable;
    QStringList &m_paths;
};

void LibraryController::startScan()
{
    if (m_state == State::Scanning || d->maintenanceActive || !m_services.makeWriter
        || !m_services.scanner) {
        return;
    }

    std::vector<ScanRoot> roots;
    std::shared_ptr<const core::IScopePolicy> heldPolicy;
    const core::IScopePolicy *policy = m_services.policy;
    if (m_services.plan) {
        for (DriveChoice &drive : m_services.plan->drives()) {
            if (drive.included)
                roots.push_back(std::move(drive.root));
        }
        if (roots.empty())
            return;
        heldPolicy = m_services.plan->policy();
        policy = heldPolicy.get();
    } else {
        roots = m_services.roots;
    }
    if (roots.empty() || !policy)
        return;

    m_foundFiles = 0;
    m_unreadableFolders = 0;
    d->unreadableList.clear();
    m_state = State::Scanning;
    if (d->coalesceTimer)
        d->coalesceTimer->stop();
    if (d->retryTimer)
        d->retryTimer->stop();
    {
        std::lock_guard lock(d->jobMutex);
        if (d->activeCancel)
            d->activeCancel->store(true, std::memory_order_release);
        for (Private::Job &j : d->jobQueue) {
            if ((j.kind == Private::Job::Kind::CatchUp || j.kind == Private::Job::Kind::LiveDelta)
                && j.cancel) {
                j.cancel->store(true, std::memory_order_release);
            }
        }
    }
    emit stateChanged();
    emit progressChanged();

    d->enqueueJob(
        Private::Job::Kind::FullScan,
        [this, makeWriter = m_services.makeWriter, scanner = m_services.scanner,
         journalSync = m_services.journalSync, policy, heldPolicy = std::move(heldPolicy),
         roots = std::move(roots)](const std::atomic<bool> &cancel) {
            qint64 unreadable = 0;
            QStringList unreadablePaths;
            if (!cancel.load(std::memory_order_relaxed)) {
                std::unique_ptr<core::ILibraryWriter> writer = makeWriter();
                if (writer) {
                    writer->beginScan();
                    for (const ScanRoot &root : roots) {
                        if (cancel.load(std::memory_order_relaxed))
                            break;
                        const auto anchor =
                            journalSync ? journalSync->queryAnchor(root.path) : std::nullopt;
                        const core::VolumeId id = writer->beginVolume(root.volume);
                        if (id == 0)
                            continue;
                        if (m_services.coalescer) {
                            std::lock_guard lock(d->coalescerMutex);
                            m_services.coalescer->clearVolume(id);
                        }
                        ScanWorker worker(this, *writer, id, unreadable, unreadablePaths);
                        const core::ScanSummary summary =
                            scanner->scan(root.path, *policy, worker, cancel);
                        if (!summary.cancelled) {
                            if (anchor)
                                writer->setVolumeJournal(id, *anchor);
                            writer->finishVolume(id);
                        }
                    }
                    writer->endScan();
                }
            }
            QMetaObject::invokeMethod(
                this,
                [this, unreadable, paths = std::move(unreadablePaths)] {
                    d->unreadableList = paths;
                    onScanFinished(unreadable);
                },
                Qt::QueuedConnection);
        });
}

void LibraryController::cancelScan()
{
    std::lock_guard lock(d->jobMutex);
    if (d->activeCancel)
        d->activeCancel->store(true, std::memory_order_release);
    for (Private::Job &j : d->jobQueue) {
        if (j.kind == Private::Job::Kind::FullScan && j.cancel)
            j.cancel->store(true, std::memory_order_release);
    }
}

namespace {

LibraryController::OpenOutcome performEntryAction(
    LibraryController *controller,
    const LibraryController::Services &services,
    qint64 entryId,
    const std::function<LibraryController::OpenOutcome(const std::u16string &)> &action)
{
    const std::u16string path =
        services.reader ? services.reader->fullPath(entryId) : std::u16string();
    if (path.empty())
        return LibraryController::OpenOutcome::NotFound;

    const std::vector<core::VolumeSummary> volumes =
        services.reader ? services.reader->volumes() : std::vector<core::VolumeSummary>();
    std::vector<core::VolumeInfo> candidates;
    for (const core::VolumeSummary &summary : volumes) {
        if (detail::pathIsOnRoot(path, summary.info.rootPath))
            candidates.push_back(summary.info);
    }

    if (candidates.size() == 1) {
        const core::VolumeInfo &info = candidates.front();
        bool connected = false;
        if (services.plan) {
            for (const DriveChoice &choice : services.plan->drives()) {
                if (detail::sameVolume(choice.root.volume, info)) {
                    connected = true;
                    break;
                }
            }
        } else {
            for (const ScanRoot &root : services.roots) {
                if (detail::sameVolume(root.volume, info)) {
                    connected = true;
                    break;
                }
            }
        }

        if (!connected)
            return LibraryController::OpenOutcome::DriveNotConnected;

        const LibraryController::OpenOutcome outcome =
            action ? action(path) : LibraryController::OpenOutcome::Failed;
        if (outcome == LibraryController::OpenOutcome::NotFound)
            controller->forgetEntry(entryId);
        return outcome;
    }

    return action ? action(path) : LibraryController::OpenOutcome::Failed;
}

} // namespace

LibraryController::OpenOutcome LibraryController::openEntry(qint64 entryId)
{
    return performEntryAction(this, m_services, entryId, m_services.openFile);
}

LibraryController::OpenOutcome LibraryController::showEntryInFolder(qint64 entryId)
{
    return performEntryAction(this, m_services, entryId, m_services.showInFolder);
}

LibraryController::OpenOutcome LibraryController::openQuickFolder(const QString &path)
{
    if (path.isEmpty())
        return OpenOutcome::NotFound;
    if (!m_services.openFolder)
        return OpenOutcome::Failed;
    return m_services.openFolder(path.toStdU16String());
}

QString LibraryController::entryFolder(qint64 entryId)
{
    const std::u16string path =
        m_services.reader ? m_services.reader->fullPath(entryId) : std::u16string();
    return folderFromPath(path);
}

bool LibraryController::deleting() const
{
    return d->deleting;
}

int LibraryController::deleteProcessed() const
{
    return d->deleteProcessed;
}

int LibraryController::deleteTotal() const
{
    return d->deleteTotal;
}

QVariantMap LibraryController::prepareDelete(const QVariantList &entryIds)
{
    QVariantList validEntryIds;
    QVariantList previewItems;
    qint64 totalBytes = 0;
    bool hasIdenticalPairs = false;
    bool hasCloudFiles = false;
    bool hasNoRecycleBin = false;
    int skippedUnpluggedCount = 0;
    int skippedFolderCount = 0;
    int skippedMissingCount = 0;

    const locale::Language lang = language();
    if (m_services.reader) {
        const std::vector<qint64> ids = uniquePositiveIds(entryIds);
        const std::vector<core::VolumeSummary> volumes = m_services.reader->volumes();
        std::unordered_set<QString> seenNameSize;

        for (qint64 id : ids) {
            const std::u16string path = m_services.reader->fullPath(id);
            if (path.empty()) {
                ++skippedMissingCount;
                continue;
            }
            if (!isPathConnected(m_services, volumes, path)) {
                ++skippedUnpluggedCount;
                continue;
            }
            const QString qpath = toQString(path);
            DeleteProbeInfo probe;
            if (m_services.probeFileForDelete) {
                probe = m_services.probeFileForDelete(path);
            } else {
                const QFileInfo fi(qpath);
                probe.exists = fi.exists();
                probe.isDirectory = fi.isDir();
                probe.isCloudPlaceholder = false;
                probe.hasRecycleBin = false;
            }
            if (!probe.exists) {
                ++skippedMissingCount;
                continue;
            }
            if (probe.isDirectory) {
                ++skippedFolderCount;
                continue;
            }

            const qint64 sizeBytes = QFileInfo(qpath).size();
            const QString name = fileNameFromPath(path);
            const QString folderPath = folderFromPath(path);

            validEntryIds.append(id);
            totalBytes += sizeBytes;
            if (probe.isCloudPlaceholder)
                hasCloudFiles = true;
            if (!probe.hasRecycleBin)
                hasNoRecycleBin = true;

            const QString pairKey =
                name.toCaseFolded() + QLatin1Char('\n') + QString::number(sizeBytes);
            if (!seenNameSize.insert(pairKey).second)
                hasIdenticalPairs = true;

            if (previewItems.size() < kMaxDeletePreviewItems) {
                previewItems.append(QVariantMap{
                    {QStringLiteral("entryId"), id},
                    {QStringLiteral("name"), name},
                    {QStringLiteral("folderPath"), folderPath},
                    {QStringLiteral("sizeText"), locale::formatSize(sizeBytes, lang)},
                    {QStringLiteral("isCloud"), probe.isCloudPlaceholder},
                    {QStringLiteral("hasRecycleBin"), probe.hasRecycleBin},
                });
            }
        }
    }

    return QVariantMap{
        {QStringLiteral("validEntryIds"), validEntryIds},
        {QStringLiteral("validCount"), int(validEntryIds.size())},
        {QStringLiteral("totalBytes"), totalBytes},
        {QStringLiteral("totalBytesText"), locale::formatSize(totalBytes, lang)},
        {QStringLiteral("previewItems"), previewItems},
        {QStringLiteral("hasIdenticalPairs"), hasIdenticalPairs},
        {QStringLiteral("hasCloudFiles"), hasCloudFiles},
        {QStringLiteral("hasNoRecycleBin"), hasNoRecycleBin},
        {QStringLiteral("skippedUnpluggedCount"), skippedUnpluggedCount},
        {QStringLiteral("skippedFolderCount"), skippedFolderCount},
        {QStringLiteral("skippedMissingCount"), skippedMissingCount},
    };
}

bool LibraryController::startDelete(const QVariantList &entryIds, bool permanent)
{
    if (m_state == State::Scanning || d->deleting || d->maintenanceActive
        || !m_services.makeWriter || !m_services.deleteFile || !m_services.reader) {
        return false;
    }

    struct DeleteTarget {
        qint64 entryId = 0;
        std::u16string path;
        QString name;
        QString folderPath;
        qint64 sizeBytes = 0;
    };
    struct DeleteFailure {
        qint64 entryId = 0;
        QString name;
        QString folderPath;
        DeleteStatus status = DeleteStatus::Failed;
    };

    const std::vector<qint64> ids = uniquePositiveIds(entryIds);
    const std::vector<core::VolumeSummary> volumes = m_services.reader->volumes();
    std::vector<DeleteTarget> targets;
    targets.reserve(ids.size());
    for (qint64 id : ids) {
        const std::u16string path = m_services.reader->fullPath(id);
        if (path.empty() || !isPathConnected(m_services, volumes, path))
            continue;
        const QString qpath = toQString(path);
        targets.push_back(DeleteTarget{
            id,
            path,
            fileNameFromPath(path),
            folderFromPath(path),
            QFileInfo(qpath).size(),
        });
    }
    if (targets.empty())
        return false;

    const qint64 suppressUntil = nowMs() + kBulkDeleteSuppressMs;
    for (const DeleteTarget &target : targets)
        d->suppressedDeletes[toQString(target.path).toCaseFolded()] = suppressUntil;

    auto myCancel = std::make_shared<std::atomic<bool>>(false);
    d->deleting = true;
    d->maintenanceActive = true;
    d->deleteProcessed = 0;
    d->deleteTotal = int(targets.size());
    d->deleteCancel = myCancel;
    emit deleteStateChanged();
    emit deleteProgressChanged();

    d->enqueueJob(
        Private::Job::Kind::Maintenance,
        [this, targets = std::move(targets), permanent, myCancel,
         deleteFileFn = m_services.deleteFile,
         makeWriter = m_services.makeWriter](const std::atomic<bool> &) {
            std::vector<qint64> removedIds;
            std::vector<qint64> committedRemovedIds;
            std::vector<DeleteFailure> failures;
            int succeededCount = 0;
            qint64 succeededBytes = 0;
            int processed = 0;
            bool cancelled = false;

            for (const DeleteTarget &target : targets) {
                if (myCancel->load(std::memory_order_relaxed)) {
                    cancelled = true;
                    break;
                }
                const DeleteItemOutcome outcome = deleteFileFn(target.path, permanent);
                if (outcome.status == DeleteStatus::Ok
                    || outcome.status == DeleteStatus::NotFound) {
                    removedIds.push_back(target.entryId);
                    succeededBytes += target.sizeBytes;
                    if (outcome.status == DeleteStatus::Ok)
                        ++succeededCount;
                } else {
                    failures.push_back(DeleteFailure{
                        target.entryId, target.name, target.folderPath, outcome.status});
                }
                ++processed;
                const int p = processed;
                QMetaObject::invokeMethod(
                    this,
                    [this, p] {
                        if (!d->deleting)
                            return;
                        d->deleteProcessed = p;
                        emit deleteProgressChanged();
                    },
                    Qt::QueuedConnection);
            }

            if (!removedIds.empty()) {
                std::unique_ptr<core::ILibraryWriter> writer = makeWriter();
                if (writer) {
                    committedRemovedIds.reserve(removedIds.size());
                    for (qint64 id : removedIds) {
                        if (writer->removeEntry(id))
                            committedRemovedIds.push_back(id);
                    }
                }
            } // writer destroyed on worker thread

            QMetaObject::invokeMethod(
                this,
                [this, committedRemovedIds = std::move(committedRemovedIds),
                 failures = std::move(failures), succeededCount, succeededBytes, processed,
                 cancelled, permanent] {
                    d->deleting = false;
                    d->maintenanceActive = false;
                    d->deleteCancel.reset();
                    d->deleteProcessed = processed;
                    const bool stateChangedNow = d->reloadCounts(this);

                    QVariantList removedQVariantIds;
                    removedQVariantIds.reserve(qsizetype(committedRemovedIds.size()));
                    for (qint64 id : committedRemovedIds)
                        removedQVariantIds.append(id);

                    QVariantList failedItems;
                    failedItems.reserve(qsizetype(failures.size()));
                    for (const DeleteFailure &f : failures) {
                        failedItems.append(QVariantMap{
                            {QStringLiteral("entryId"), f.entryId},
                            {QStringLiteral("name"), f.name},
                            {QStringLiteral("folderPath"), f.folderPath},
                            {QStringLiteral("status"), int(f.status)},
                            {QStringLiteral("reasonText"), deleteStatusReason(f.status)},
                            {QStringLiteral("canPermanentDelete"),
                             !permanent
                                 && (f.status == DeleteStatus::TooBigForRecycleBin
                                     || f.status == DeleteStatus::NoRecycleBin)},
                        });
                    }

                    const QVariantMap report{
                        {QStringLiteral("succeededCount"), succeededCount},
                        {QStringLiteral("succeededBytes"), succeededBytes},
                        {QStringLiteral("succeededBytesText"),
                         locale::formatSize(succeededBytes, language())},
                        {QStringLiteral("removedCount"), int(committedRemovedIds.size())},
                        {QStringLiteral("cancelled"), cancelled},
                        {QStringLiteral("permanent"), permanent},
                        {QStringLiteral("failedItems"), failedItems},
                    };

                    emit deleteProgressChanged();
                    emit countsChanged();
                    if (stateChangedNow)
                        emit stateChanged();
                    if (!removedQVariantIds.isEmpty())
                        emit entriesRemoved(removedQVariantIds);
                    emit deleteStateChanged();
                    emit deleteFinished(report);
                    if (!permanent && succeededCount > 0)
                        refreshRecycleBinSummary();
                },
                Qt::QueuedConnection);
        });
    return true;
}

void LibraryController::cancelDelete()
{
    if (d->deleteCancel)
        d->deleteCancel->store(true, std::memory_order_release);
}

bool LibraryController::copyEntryPaths(const QVariantList &entryIds)
{
    if (!m_services.reader)
        return false;
    QClipboard *clipboard = qobject_cast<QGuiApplication *>(QCoreApplication::instance())
        ? QGuiApplication::clipboard()
        : nullptr;
    if (!clipboard)
        return false;
    const std::vector<qint64> ids = uniquePositiveIds(entryIds);
    QStringList paths;
    paths.reserve(qsizetype(ids.size()));
    for (qint64 id : ids) {
        const std::u16string path = m_services.reader->fullPath(id);
        if (!path.empty())
            paths.append(QDir::toNativeSeparators(toQString(path)));
    }
    if (paths.isEmpty())
        return false;
    clipboard->setText(paths.join(QLatin1Char('\n')));
    return true;
}

bool LibraryController::copyEntryFiles(const QVariantList &entryIds)
{
    if (!m_services.reader)
        return false;
    QClipboard *clipboard = qobject_cast<QGuiApplication *>(QCoreApplication::instance())
        ? QGuiApplication::clipboard()
        : nullptr;
    if (!clipboard)
        return false;
    const std::vector<qint64> ids = uniquePositiveIds(entryIds);
    const std::vector<core::VolumeSummary> volumes = m_services.reader->volumes();
    QList<QUrl> urls;
    urls.reserve(qsizetype(ids.size()));
    for (qint64 id : ids) {
        const std::u16string path = m_services.reader->fullPath(id);
        if (path.empty() || !isPathConnected(m_services, volumes, path))
            continue;
        const QString qpath = QDir::toNativeSeparators(toQString(path));
        const QFileInfo fi(qpath);
        if (fi.exists() && fi.isFile())
            urls.append(QUrl::fromLocalFile(qpath));
    }
    if (urls.isEmpty())
        return false;
    auto *mime = new QMimeData();
    mime->setUrls(urls);
    clipboard->setMimeData(mime);
    return true;
}

qint64 LibraryController::recycleBinCount() const
{
    return d->recycleBinCount;
}

QString LibraryController::recycleBinCountText() const
{
    return locale::formatCount(d->recycleBinCount, language());
}

QString LibraryController::recycleBinBytesText() const
{
    return locale::formatSize(d->recycleBinBytes, language());
}

void LibraryController::refreshRecycleBinSummary()
{
    if (!m_services.queryRecycleBin)
        return;
    bool expected = false;
    if (!d->recycleBinQueryInFlight.compare_exchange_strong(expected, true,
                                                            std::memory_order_acq_rel)) {
        return;
    }
    std::lock_guard lock(d->recycleBinThreadMutex);
    if (d->recycleBinQueryThread.joinable())
        d->recycleBinQueryThread.join();
    d->recycleBinQueryThread = std::thread([this, query = m_services.queryRecycleBin] {
        const RecycleBinSummaryInfo info = query();
        d->recycleBinQueryInFlight.store(false, std::memory_order_release);
        if (d->recycleBinStopping.load(std::memory_order_acquire))
            return;
        QMetaObject::invokeMethod(
            this,
            [this, info] {
                if (info.ok) {
                    const qint64 newCount = std::max<qint64>(0, info.itemCount);
                    const qint64 newBytes = std::max<qint64>(0, info.totalBytes);
                    if (newCount != d->recycleBinCount || newBytes != d->recycleBinBytes) {
                        d->recycleBinCount = newCount;
                        d->recycleBinBytes = newBytes;
                        emit recycleBinSummaryChanged();
                    }
                }
            },
            Qt::QueuedConnection);
    });
}

bool LibraryController::forgetEntry(qint64 entryId)
{
    if (m_state != State::Scanning && !d->maintenanceActive && m_services.makeWriter
        && m_services.reader) {
        const std::u16string fullPath = m_services.reader->fullPath(entryId);
        if (!fullPath.empty()) {
            d->suppressedDeletes[toQString(fullPath).toCaseFolded()] =
                nowMs() + kSelfDeleteSuppressMs;
        }
    }
    return d->startMaintenance(
        this, [entryId](core::ILibraryWriter &writer) { return writer.removeEntry(entryId); },
        [this, entryId](bool ok) {
            if (!ok)
                return;
            const bool stateChangedNow = d->reloadCounts(this);
            emit countsChanged();
            if (stateChangedNow)
                emit stateChanged();
            emit entryForgotten(entryId);
        });
}

bool LibraryController::removeVolume(int volumeId)
{
    if (m_services.coalescer) {
        std::lock_guard lock(d->coalescerMutex);
        m_services.coalescer->clearVolume(core::VolumeId(volumeId));
    }
    return d->startMaintenance(
        this, [volumeId](core::ILibraryWriter &writer) { return writer.removeVolume(volumeId); },
        [this](bool ok) {
            if (!ok)
                return;
            const bool stateChangedNow = d->reloadCounts(this);
            emit countsChanged();
            if (stateChangedNow)
                emit stateChanged();
            emit volumesChanged();
            d->syncWatchedVolumes(this);
        });
}

void LibraryController::refreshLibrary()
{
    const bool stateChangedNow = d->reloadCounts(this);
    emit countsChanged();
    if (stateChangedNow)
        emit stateChanged();
}

void LibraryController::startStartupCatchUp()
{
    d->enqueueCatchUp(this, 0);
}

void LibraryController::notifyDrivesChanged()
{
    emit volumesChanged();
    d->syncWatchedVolumes(this);
    d->enqueueCatchUp(this, 0);
}

void LibraryController::notifySystemResumed()
{
    d->enqueueCatchUp(this, 0);
}

LibraryController *LibraryController::create(QQmlEngine *, QJSEngine *)
{
    Q_ASSERT_X(g_instance, "LibraryController::create",
               "setInstance() must be called before QML loads");
    QJSEngine::setObjectOwnership(g_instance, QJSEngine::CppOwnership);
    return g_instance;
}

void LibraryController::setInstance(LibraryController *instance)
{
    g_instance = instance;
}

LibraryController *LibraryController::instance()
{
    return g_instance;
}

void LibraryController::onBatchStored(qint64 filesInBatch)
{
    if (m_state != State::Scanning)
        return;
    m_foundFiles += filesInBatch;
    emit progressChanged();
    if (!d->countsTimer->isActive())
        d->countsTimer->start();
}

void LibraryController::onScanFinished(qint64 unreadableFolders)
{
    d->countsTimer->stop();

    if (m_services.reader)
        m_counts = m_services.reader->counts();
    m_unreadableFolders = unreadableFolders;
    updateState();
    emit countsChanged();
    emit stateChanged();
    emit progressChanged();
    emit volumesChanged();
    d->syncWatchedVolumes(this);
}

void LibraryController::publishCounts()
{
    if (!m_services.reader)
        return;
    const core::LibraryCounts fresh = m_services.reader->counts();
    if (fresh == m_counts)
        return;
    m_counts = fresh;
    emit countsChanged();
}

void LibraryController::updateState()
{
    bool any = m_counts.totalFiles() > 0;
    for (const std::int64_t n : m_counts.entries)
        any = any || n > 0;
    m_state = any ? State::Ready : State::Empty;
}

} // namespace accio::ui
