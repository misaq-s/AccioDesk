#include "accio/ui/DuplicatesModel.h"

#include "ViewKeys.h"
#include "accio/classify/CategoryRules.h"
#include "accio/cleaner/DuplicateFinder.h"
#include "accio/ui/LibraryController.h"

#include <QMetaObject>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace accio::ui {
namespace {

bool compareGroups(const cleaner::DuplicateGroup &a, const cleaner::DuplicateGroup &b)
{
    const std::int64_t wa = a.wastedBytes();
    const std::int64_t wb = b.wastedBytes();
    if (wa != wb)
        return wa > wb;
    if (a.fileSize != b.fileSize)
        return a.fileSize > b.fileSize;
    if (!a.files.empty() && !b.files.empty())
        return a.files.front().id < b.files.front().id;
    return a.files.size() > b.files.size();
}

QString toQString(const std::u16string &text)
{
    return QString::fromUtf16(text.data(), qsizetype(text.size()));
}

bool isScannableViewKey(const QString &key, std::optional<core::Category> &categoryOut)
{
    if (key == QLatin1String("all")) {
        categoryOut = std::nullopt;
        return true;
    }
    const auto category = detail::categoryForKey(key);
    if (category && *category != core::Category::Folder) {
        categoryOut = *category;
        return true;
    }
    return false;
}

} // namespace

struct DuplicatesModel::Private {
    struct Request {
        quint64 number = 0;
        cleaner::DuplicateScanOptions options;
        std::shared_ptr<std::atomic<bool>> cancel;
    };

    struct RowItem {
        core::EntryRow entry;
        int groupIndex = 0; ///< 1-based
        int groupCount = 0; ///< copies in group
    };

    // GUI thread only.
    std::vector<cleaner::DuplicateGroup> groups;
    std::vector<RowItem> rows;
    std::unordered_map<core::VolumeId, LibraryController::VolumePresentation> volumes;
    int groupCount = 0;
    std::int64_t wastedBytes = 0;
    bool allGroupsExact = true;
    cleaner::DuplicateProgress progress;
    bool busy = false;
    bool verifyingForDelete = false;
    quint64 latest = 0;
    std::shared_ptr<std::atomic<bool>> currentCancel;
    std::shared_ptr<std::atomic<bool>> verifyCancel;

    // Shared with the worker thread.
    std::mutex mutex;
    std::condition_variable wake;
    std::optional<Request> pending;
    bool stopping = false;
    std::thread thread;
    std::thread verifyThread;

    ~Private()
    {
        {
            const std::lock_guard lock(mutex);
            stopping = true;
        }
        if (currentCancel)
            *currentCancel = true;
        if (verifyCancel)
            *verifyCancel = true;
        wake.notify_all();
        if (thread.joinable())
            thread.join();
        if (verifyThread.joinable())
            verifyThread.join();
    }

    void cancelCurrent()
    {
        if (currentCancel)
            *currentCancel = true;
        if (verifyCancel)
            *verifyCancel = true;
        const std::lock_guard lock(mutex);
        pending.reset();
    }

    void pruneRemovedIds(DuplicatesModel &m, const std::unordered_set<core::EntryId> &removed)
    {
        if (removed.empty() || groups.empty())
            return;
        bool changed = false;
        for (cleaner::DuplicateGroup &group : groups) {
            const std::size_t before = group.files.size();
            std::erase_if(group.files, [&](const core::EntryRow &entry) {
                return removed.count(entry.id) != 0;
            });
            if (group.files.size() != before)
                changed = true;
        }
        if (!changed)
            return;
        std::erase_if(groups, [](const cleaner::DuplicateGroup &group) {
            return group.files.size() < 2;
        });
        rebuildRowsFromGroups(m);
        emit m.resultChanged();
    }

    bool setBusy(bool value)
    {
        if (busy == value)
            return false;
        busy = value;
        return true;
    }

    bool clearProgress()
    {
        const bool changed = progress.stage != 0 || progress.processed != 0
            || progress.total != 0 || progress.bytesProcessed != 0
            || progress.bytesTotal != 0;
        progress = {};
        return changed;
    }

    bool clearResultData(DuplicatesModel &m)
    {
        const bool hadRows = !rows.empty();
        if (hadRows) {
            m.beginResetModel();
            rows.clear();
            m.endResetModel();
        }
        groups.clear();
        volumes.clear();
        const bool changed = hadRows || groupCount != 0 || wastedBytes != 0
            || allGroupsExact != m.m_exactMode;
        groupCount = 0;
        wastedBytes = 0;
        allGroupsExact = m.m_exactMode;
        return changed;
    }

    void rebuildRowsFromGroups(DuplicatesModel &m)
    {
        std::sort(groups.begin(), groups.end(), compareGroups);
        std::size_t totalRows = 0;
        std::int64_t totalWasted = 0;
        bool exactAll = groups.empty() ? m.m_exactMode : true;
        for (const cleaner::DuplicateGroup &group : groups) {
            totalRows += group.files.size();
            totalWasted += group.wastedBytes();
            if (!group.exactVerified)
                exactAll = false;
        }

        m.beginResetModel();
        rows.clear();
        rows.reserve(totalRows);
        for (std::size_t g = 0; g < groups.size(); ++g) {
            const cleaner::DuplicateGroup &group = groups[g];
            const int gIndex = int(g + 1);
            const int gCount = int(group.files.size());
            for (const core::EntryRow &entry : group.files)
                rows.push_back({entry, gIndex, gCount});
        }
        volumes = m.m_controller ? m.m_controller->volumePresentationMap()
                                 : std::unordered_map<core::VolumeId,
                                                      LibraryController::VolumePresentation>{};
        groupCount = int(groups.size());
        wastedBytes = totalWasted;
        allGroupsExact = exactAll;
        m.endResetModel();
    }

    void clearAndStop(DuplicatesModel &m, bool oldEmpty)
    {
        cancelCurrent();
        ++latest;
        const bool dataChangedNow = clearResultData(m);
        const bool progressChangedNow = clearProgress();
        const bool busyChangedNow = setBusy(false);
        if (dataChangedNow || oldEmpty != m.empty())
            emit m.resultChanged();
        if (progressChangedNow)
            emit m.progressChanged();
        if (busyChangedNow)
            emit m.busyChanged();
    }

    void schedule(DuplicatesModel &m, bool oldEmpty)
    {
        if (!m.m_controller || !m.m_controller->services().makeReader) {
            clearAndStop(m, oldEmpty);
            return;
        }

        std::optional<core::Category> category;
        if (!isScannableViewKey(m.m_viewKey, category)) {
            clearAndStop(m, oldEmpty);
            return;
        }

        cleaner::DuplicateScanOptions options;
        options.category = category;
        options.mode = m.m_exactMode ? cleaner::DuplicateScanMode::Exact
                                     : cleaner::DuplicateScanMode::Fast;
        options.hashCachePath = m.m_controller->services().hashCachePath;
        const auto volumeMap = m.m_controller->volumePresentationMap();
        if (!volumeMap.empty()) {
            for (const auto &[volumeId, presentation] : volumeMap) {
                if (presentation.connected)
                    options.connectedVolumes.insert(volumeId);
            }
            // Empty connectedVolumes means "do not filter" in DuplicateFinder, so short-circuit
            // when volumes are known and every single one is disconnected.
            if (options.connectedVolumes.empty()) {
                clearAndStop(m, oldEmpty);
                return;
            }
        }

        cancelCurrent();
        ++latest;

        Request request;
        request.number = latest;
        request.options = std::move(options);
        request.cancel = std::make_shared<std::atomic<bool>>(false);
        currentCancel = request.cancel;

        const bool dataChangedNow = clearResultData(m);
        const bool progressChangedNow = clearProgress();
        const bool busyChangedNow = setBusy(true);
        const bool emptyChangedNow = oldEmpty != m.empty();
        {
            const std::lock_guard lock(mutex);
            pending = std::move(request);
        }
        if (!thread.joinable())
            thread = std::thread([this, &m] { work(m); });
        wake.notify_one();

        if (dataChangedNow || emptyChangedNow)
            emit m.resultChanged();
        if (progressChangedNow)
            emit m.progressChanged();
        if (busyChangedNow)
            emit m.busyChanged();
    }

    void work(DuplicatesModel &m)
    {
        std::unique_ptr<core::ILibraryReader> reader = m.m_controller->services().makeReader();
        for (;;) {
            Request request;
            {
                std::unique_lock lock(mutex);
                wake.wait(lock, [this] { return stopping || pending.has_value(); });
                if (stopping)
                    break;
                request = std::move(*pending);
                pending.reset();
            }
            const quint64 number = request.number;
            auto lastProgressTime = std::chrono::steady_clock::time_point{};
            int lastStage = 0;

            auto batchGroups = std::make_shared<std::vector<cleaner::DuplicateGroup>>();
            auto lastGroupTime = std::chrono::steady_clock::time_point{};
            bool sentFirstGroup = false;

            auto flushGroups = [&]() {
                if (batchGroups->empty())
                    return;
                auto toSend = std::move(batchGroups);
                batchGroups = std::make_shared<std::vector<cleaner::DuplicateGroup>>();
                QMetaObject::invokeMethod(
                    &m,
                    [&m, number, toSend] {
                        m.d->appendGroups(m, number, std::move(*toSend));
                    },
                    Qt::QueuedConnection);
            };

            auto onProgress = [&](const cleaner::DuplicateProgress &p) {
                const auto now = std::chrono::steady_clock::now();
                if (p.stage == lastStage
                    && (now - lastProgressTime) < std::chrono::milliseconds(120)) {
                    return;
                }
                lastStage = p.stage;
                lastProgressTime = now;
                QMetaObject::invokeMethod(
                    &m, [&m, number, p] { m.d->applyProgress(m, number, p); },
                    Qt::QueuedConnection);
            };

            auto onGroupFound = [&](const cleaner::DuplicateGroup &dg) {
                batchGroups->push_back(dg);
                const auto now = std::chrono::steady_clock::now();
                if (!sentFirstGroup
                    || (now - lastGroupTime) >= std::chrono::milliseconds(150)) {
                    sentFirstGroup = true;
                    lastGroupTime = now;
                    flushGroups();
                }
            };

            auto result = std::make_shared<cleaner::DuplicateScanResult>();
            if (reader && !request.cancel->load()) {
                *result = cleaner::findDuplicates(*reader, request.options, *request.cancel,
                                                  onProgress, onGroupFound);
            }
            if (request.cancel->load())
                result->cancelled = true;
            else
                flushGroups();

            QMetaObject::invokeMethod(
                &m, [&m, number, result] { m.d->applyResult(m, number, std::move(*result)); },
                Qt::QueuedConnection);
        }
        reader.reset();
    }

    void applyProgress(DuplicatesModel &m, quint64 number, const cleaner::DuplicateProgress &p)
    {
        if (number != latest || !busy)
            return;
        progress = p;
        emit m.progressChanged();
    }

    void appendGroups(DuplicatesModel &m, quint64 number,
                      std::vector<cleaner::DuplicateGroup> newGroups)
    {
        if (number != latest || !busy || newGroups.empty())
            return;
        groups.insert(groups.end(), std::make_move_iterator(newGroups.begin()),
                      std::make_move_iterator(newGroups.end()));
        rebuildRowsFromGroups(m);
        emit m.resultChanged();
    }

    void applyResult(DuplicatesModel &m, quint64 number, cleaner::DuplicateScanResult result)
    {
        if (number != latest || result.cancelled)
            return;

        groups = std::move(result.groups);
        rebuildRowsFromGroups(m);

        const bool progressChangedNow = clearProgress();
        const bool busyChangedNow = setBusy(false);
        emit m.resultChanged();
        if (progressChangedNow)
            emit m.progressChanged();
        if (busyChangedNow)
            emit m.busyChanged();
    }
};

DuplicatesModel::DuplicatesModel(QObject *parent)
    : QAbstractListModel(parent), m_controller(LibraryController::instance()),
      d(std::make_unique<Private>())
{
    if (!m_controller)
        return;
    connect(m_controller, &LibraryController::entryForgotten, this, [this](qint64 id) {
        if (id > 0)
            d->pruneRemovedIds(*this, {core::EntryId(id)});
    });
    connect(m_controller, &LibraryController::entriesRemoved, this,
            [this](const QVariantList &ids) {
                std::unordered_set<core::EntryId> removed;
                removed.reserve(std::size_t(ids.size()));
                for (const QVariant &v : ids) {
                    bool ok = false;
                    const qint64 id = v.toLongLong(&ok);
                    if (ok && id > 0)
                        removed.insert(core::EntryId(id));
                }
                d->pruneRemovedIds(*this, removed);
            });
    connect(m_controller, &LibraryController::volumesChanged, this, [this] {
        if (d->rows.empty())
            return;
        d->volumes = m_controller->volumePresentationMap();
        emit dataChanged(index(0), index(int(d->rows.size()) - 1),
                         {DriveConnectedRole, DriveLabelRole});
    });
    connect(m_controller, &LibraryController::languageChanged, this, [this] {
        if (!d->rows.empty()) {
            emit dataChanged(index(0), index(int(d->rows.size()) - 1),
                             {SizeTextRole, DateTextRole, GroupKeyRole});
        }
        emit resultChanged();
        if (d->busy)
            emit progressChanged();
    });
}

DuplicatesModel::~DuplicatesModel() = default;

void DuplicatesModel::setViewKey(const QString &key)
{
    if (key == m_viewKey)
        return;
    const bool oldEmpty = empty();
    m_viewKey = key;
    emit viewKeyChanged();
    if (m_active)
        d->schedule(*this, oldEmpty);
}

void DuplicatesModel::setActive(bool value)
{
    if (value == m_active)
        return;
    const bool oldEmpty = empty();
    m_active = value;
    emit activeChanged();
    if (m_active)
        d->schedule(*this, oldEmpty);
    else
        d->clearAndStop(*this, oldEmpty);
}

void DuplicatesModel::setExactMode(bool exact)
{
    if (exact == m_exactMode)
        return;
    const bool oldEmpty = empty();
    m_exactMode = exact;
    emit exactModeChanged();
    if (m_active) {
        d->schedule(*this, oldEmpty);
    } else if (d->rows.empty() && d->allGroupsExact != m_exactMode) {
        d->allGroupsExact = m_exactMode;
        emit resultChanged();
    }
}

bool DuplicatesModel::verifiedExact() const
{
    return d->allGroupsExact;
}

bool DuplicatesModel::verifyingForDelete() const
{
    return d->verifyingForDelete;
}

bool DuplicatesModel::busy() const
{
    return d->busy;
}

int DuplicatesModel::count() const
{
    return int(d->rows.size());
}

QString DuplicatesModel::countText() const
{
    return m_controller ? locale::formatCount(count(), m_controller->language())
                        : QString::number(count());
}

int DuplicatesModel::groupCount() const
{
    return d->groupCount;
}

QString DuplicatesModel::groupCountText() const
{
    return m_controller ? locale::formatCount(d->groupCount, m_controller->language())
                        : QString::number(d->groupCount);
}

QString DuplicatesModel::wastedBytesText() const
{
    return m_controller ? locale::formatSize(d->wastedBytes, m_controller->language())
                        : QString::number(d->wastedBytes);
}

bool DuplicatesModel::empty() const
{
    return m_active && !d->busy && d->rows.empty();
}

int DuplicatesModel::progressStage() const
{
    return d->progress.stage;
}

qint64 DuplicatesModel::progressProcessed() const
{
    return qint64(d->progress.processed);
}

qint64 DuplicatesModel::progressTotal() const
{
    return qint64(d->progress.total);
}

qint64 DuplicatesModel::progressBytesTotal() const
{
    return qint64(d->progress.bytesTotal);
}

QString DuplicatesModel::progressProcessedText() const
{
    return m_controller ? locale::formatCount(d->progress.processed, m_controller->language())
                        : QString::number(d->progress.processed);
}

QString DuplicatesModel::progressTotalText() const
{
    return m_controller ? locale::formatCount(d->progress.total, m_controller->language())
                        : QString::number(d->progress.total);
}

QString DuplicatesModel::progressBytesText() const
{
    return m_controller ? locale::formatSize(d->progress.bytesProcessed, m_controller->language())
                        : QString::number(d->progress.bytesProcessed);
}

QString DuplicatesModel::progressTotalBytesText() const
{
    return m_controller ? locale::formatSize(d->progress.bytesTotal, m_controller->language())
                        : QString::number(d->progress.bytesTotal);
}

int DuplicatesModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(d->rows.size());
}

QVariant DuplicatesModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.column() != 0 || index.row() < 0
        || index.row() >= int(d->rows.size()) || !m_controller) {
        return {};
    }
    const Private::RowItem &item = d->rows[std::size_t(index.row())];
    const core::EntryRow &row = item.entry;
    const locale::Language lang = m_controller->language();
    switch (role) {
    case Qt::DisplayRole:
    case NameRole:
        return toQString(row.name);
    case EntryIdRole:
        return qint64(row.id);
    case SizeTextRole:
        return locale::formatSize(row.size, lang);
    case SizeBytesRole:
        return qint64(row.size);
    case DateTextRole:
        return locale::formatDateTime(row.mtimeMs, lang, m_controller->zone());
    case CategoryKeyRole:
        return QString::fromLatin1(core::categoryId(row.category));
    case ProgramRole:
        return row.category != core::Category::Folder && classify::isProgramFileName(row.name);
    case OnlineOnlyRole:
        return (row.flags & core::EntryFlags::OnlineOnly) != 0;
    case ThumbKeyRole:
        if (row.category != core::Category::Image || (row.flags & core::EntryFlags::OnlineOnly) != 0)
            return QString();
        return QStringLiteral("%1/%2/%3").arg(row.id).arg(row.mtimeMs).arg(row.size);
    case DriveConnectedRole: {
        const auto it = d->volumes.find(row.volume);
        return it != d->volumes.end() ? it->second.connected : true;
    }
    case DriveLabelRole: {
        const auto it = d->volumes.find(row.volume);
        return it != d->volumes.end() ? it->second.label : QString();
    }
    case GroupIndexRole:
        return item.groupIndex;
    case GroupCountRole:
        return item.groupCount;
    case GroupKeyRole:
        return QStringLiteral("%1\t%2\t%3")
            .arg(locale::formatCount(item.groupIndex, lang),
                 locale::formatCount(item.groupCount, lang),
                 locale::formatSize(row.size, lang));
    default:
        break;
    }
    return {};
}

QHash<int, QByteArray> DuplicatesModel::roleNames() const
{
    return {{EntryIdRole, "entryId"},       {NameRole, "name"},
            {SizeTextRole, "sizeText"},     {DateTextRole, "dateText"},
            {CategoryKeyRole, "categoryKey"}, {ProgramRole, "program"},
            {OnlineOnlyRole, "onlineOnly"}, {ThumbKeyRole, "thumbKey"},
            {DriveConnectedRole, "driveConnected"},
            {DriveLabelRole, "driveLabel"}, {GroupIndexRole, "groupIndex"},
            {GroupCountRole, "groupCount"}, {GroupKeyRole, "groupKey"},
            {SizeBytesRole, "sizeBytes"},
            {Qt::DisplayRole, "display"}};
}

qint64 DuplicatesModel::entryIdAt(int row) const
{
    if (row < 0 || row >= int(d->rows.size()))
        return 0;
    return qint64(d->rows[std::size_t(row)].entry.id);
}

void DuplicatesModel::refresh()
{
    if (m_active)
        d->schedule(*this, empty());
}

void DuplicatesModel::stop()
{
    const bool oldEmpty = empty();
    d->cancelCurrent();
    ++d->latest;
    const bool progressChangedNow = d->clearProgress();
    const bool busyChangedNow = d->setBusy(false);
    if (oldEmpty != empty())
        emit resultChanged();
    if (progressChangedNow)
        emit progressChanged();
    if (busyChangedNow)
        emit busyChanged();
}

QVariantList DuplicatesModel::extraDuplicateIds() const
{
    QVariantList out;
    core::ILibraryReader *reader = m_controller ? m_controller->reader() : nullptr;
    for (const cleaner::DuplicateGroup &group : d->groups) {
        if (group.files.size() < 2)
            continue;
        const core::EntryRow *keeper = &group.files.front();
        std::size_t keeperPathLen = reader ? reader->fullPath(keeper->id).size() : 0;
        for (std::size_t i = 1; i < group.files.size(); ++i) {
            const core::EntryRow &cand = group.files[i];
            bool better = false;
            std::size_t candPathLen = 0;
            if (cand.mtimeMs != keeper->mtimeMs) {
                better = cand.mtimeMs < keeper->mtimeMs;
            } else {
                candPathLen = reader ? reader->fullPath(cand.id).size() : 0;
                if (candPathLen != keeperPathLen)
                    better = candPathLen < keeperPathLen;
                else
                    better = cand.id < keeper->id;
            }
            if (better) {
                const bool sameMtime = (cand.mtimeMs == keeper->mtimeMs);
                keeper = &cand;
                keeperPathLen = sameMtime
                    ? candPathLen
                    : (reader ? reader->fullPath(keeper->id).size() : 0);
            }
        }
        for (const core::EntryRow &entry : group.files) {
            if (entry.id != keeper->id)
                out.append(qint64(entry.id));
        }
    }
    return out;
}

void DuplicatesModel::verifySelectedForDelete(const QVariantList &entryIds)
{
    if (d->verifyingForDelete)
        return;

    std::unordered_set<core::EntryId> selectedSet;
    selectedSet.reserve(std::size_t(entryIds.size()));
    for (const QVariant &v : entryIds) {
        bool ok = false;
        const qint64 id = v.toLongLong(&ok);
        if (ok && id > 0)
            selectedSet.insert(core::EntryId(id));
    }

    struct VerifyCandidate {
        std::int64_t fileSize = 0;
        std::string contentHashHex;
        std::vector<core::EntryRow> files;
    };
    std::vector<VerifyCandidate> candidates;
    for (const cleaner::DuplicateGroup &group : d->groups) {
        if (group.exactVerified || group.files.size() < 2)
            continue;
        const bool hit = std::any_of(group.files.begin(), group.files.end(),
                                     [&](const core::EntryRow &entry) {
                                         return selectedSet.count(entry.id) != 0;
                                     });
        if (hit)
            candidates.push_back({group.fileSize, group.contentHashHex, group.files});
    }

    if (candidates.empty()) {
        emit deleteVerificationFinished(true, entryIds, {});
        return;
    }

    if (!m_controller || !m_controller->services().makeReader) {
        emit deleteVerificationFinished(
            false, {}, tr("Could not open library to verify files."));
        return;
    }

    if (d->verifyThread.joinable())
        d->verifyThread.join();

    auto cancel = std::make_shared<std::atomic<bool>>(false);
    d->verifyCancel = cancel;
    d->verifyingForDelete = true;
    emit verifyingForDeleteChanged();

    auto makeReader = m_controller->services().makeReader;
    const std::u16string hashCachePath = m_controller->services().hashCachePath;

    d->verifyThread = std::thread(
        [this, candidates = std::move(candidates), entryIds, cancel, makeReader,
         hashCachePath]() mutable {
            bool cancelled = false;
            bool allOk = true;
            std::vector<std::pair<std::int64_t, std::string>> verifiedKeys;
            {
                std::unique_ptr<core::ILibraryReader> reader = makeReader();
                if (!reader) {
                    allOk = false;
                } else {
                    for (const VerifyCandidate &cand : candidates) {
                        if (cancel->load(std::memory_order_relaxed)) {
                            cancelled = true;
                            break;
                        }
                        const cleaner::VerifyGroupResult res = cleaner::verifyDuplicateGroupExact(
                            *reader, cand.files, hashCachePath, *cancel);
                        if (res.cancelled) {
                            cancelled = true;
                            break;
                        }
                        if (!res.verifiedIdentical) {
                            allOk = false;
                            break;
                        }
                        verifiedKeys.emplace_back(cand.fileSize, cand.contentHashHex);
                    }
                }
            }

            QMetaObject::invokeMethod(
                this,
                [this, cancelled, allOk, entryIds, verifiedKeys = std::move(verifiedKeys)] {
                    d->verifyingForDelete = false;
                    d->verifyCancel.reset();
                    emit verifyingForDeleteChanged();

                    if (cancelled) {
                        emit deleteVerificationFinished(
                            false, {}, tr("Verification cancelled."));
                        return;
                    }
                    if (allOk) {
                        for (cleaner::DuplicateGroup &group : d->groups) {
                            for (const auto &[sz, hex] : verifiedKeys) {
                                if (group.fileSize == sz && group.contentHashHex == hex) {
                                    group.exactVerified = true;
                                    break;
                                }
                            }
                        }
                        bool exactAll = d->groups.empty() ? m_exactMode : true;
                        for (const cleaner::DuplicateGroup &group : d->groups) {
                            if (!group.exactVerified) {
                                exactAll = false;
                                break;
                            }
                        }
                        d->allGroupsExact = exactAll;
                        emit resultChanged();
                        emit deleteVerificationFinished(true, entryIds, {});
                        return;
                    }
                    emit deleteVerificationFinished(
                        false, {},
                        tr("Some selected files do not match byte-for-byte. Run Exact verify to refresh."));
                },
                Qt::QueuedConnection);
        });
}

void DuplicatesModel::cancelDeleteVerification()
{
    if (d->verifyCancel)
        *d->verifyCancel = true;
}

} // namespace accio::ui
