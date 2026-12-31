#include "accio/ui/RecycleBinModel.h"

#include "accio/classify/CategoryRules.h"
#include "accio/locale/LocaleFormat.h"
#include "accio/ui/LibraryController.h"

#include <QMetaObject>
#include <QVariantList>

#include <algorithm>
#include <atomic>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace accio::ui {
namespace {

constexpr qsizetype kMaxPreviewItems = 5;

QString categoryKeyForEntry(const LibraryController::RecycleBinEntryInfo &entry)
{
    if (entry.isFolder)
        return QStringLiteral("folder");
    const core::Category cat = classify::categoryForFileName(entry.name.toStdU16String());
    return QString::fromLatin1(core::categoryId(cat));
}

QStringList uniqueNonEmpty(const QStringList &paths)
{
    QStringList out;
    out.reserve(paths.size());
    QSet<QString> seen;
    seen.reserve(paths.size());
    for (const QString &p : paths) {
        if (!p.isEmpty() && !seen.contains(p)) {
            seen.insert(p);
            out.append(p);
        }
    }
    return out;
}

} // namespace

struct RecycleBinModel::Private {
    struct Entry {
        LibraryController::RecycleBinEntryInfo info;
        QString categoryKey;
    };

    std::vector<Entry> allEntries;
    std::vector<std::size_t> visibleIndices;
    std::unordered_set<QString> selectedPaths;

    QString filterQuery;
    QString sortKey = QStringLiteral("deleted");
    QString activeOperation;
    QString notice;
    QString lastError;

    bool loading = false;
    bool busy = false;
    int opProcessed = 0;
    int opTotal = 0;
    qint64 totalBytes = 0;

    std::atomic_bool cancelFlag{false};
    std::atomic_bool stopping{false};
    std::thread workerThread;

    void joinWorker()
    {
        cancelFlag.store(true, std::memory_order_release);
        if (workerThread.joinable())
            workerThread.join();
    }

    bool matchesFilter(const Entry &e) const
    {
        if (filterQuery.isEmpty())
            return true;
        return e.info.name.contains(filterQuery, Qt::CaseInsensitive)
            || e.info.originalFolder.contains(filterQuery, Qt::CaseInsensitive);
    }

    void rebuildVisible(RecycleBinModel *q, bool emitReset = true)
    {
        if (emitReset)
            q->beginResetModel();

        visibleIndices.clear();
        visibleIndices.reserve(allEntries.size());
        for (std::size_t i = 0; i < allEntries.size(); ++i) {
            if (matchesFilter(allEntries[i]))
                visibleIndices.push_back(i);
        }

        const QString key = sortKey;
        std::sort(visibleIndices.begin(), visibleIndices.end(),
                  [this, &key](std::size_t aIdx, std::size_t bIdx) {
                      const auto &a = allEntries[aIdx].info;
                      const auto &b = allEntries[bIdx].info;
                      if (key == QLatin1String("size")) {
                          if (a.sizeBytes != b.sizeBytes)
                              return a.sizeBytes > b.sizeBytes;
                      } else if (key == QLatin1String("name")) {
                          const int cmp = QString::compare(a.name, b.name, Qt::CaseInsensitive);
                          if (cmp != 0)
                              return cmp < 0;
                      } else {
                          // Default: newest deleted first.
                          if (a.deletedUtcMs != b.deletedUtcMs)
                              return a.deletedUtcMs > b.deletedUtcMs;
                      }
                      const int nameCmp = QString::compare(a.name, b.name, Qt::CaseInsensitive);
                      if (nameCmp != 0)
                          return nameCmp < 0;
                      return a.binPath < b.binPath;
                  });

        if (emitReset)
            q->endResetModel();
    }

    void recomputeTotals()
    {
        totalBytes = 0;
        std::unordered_set<QString> present;
        present.reserve(allEntries.size());
        for (const Entry &e : allEntries) {
            if (e.info.sizeBytes > 0)
                totalBytes += e.info.sizeBytes;
            present.insert(e.info.binPath);
        }
        for (auto it = selectedPaths.begin(); it != selectedPaths.end();) {
            if (!present.contains(*it))
                it = selectedPaths.erase(it);
            else
                ++it;
        }
    }

    qint64 selectedBytes() const
    {
        qint64 sum = 0;
        for (const Entry &e : allEntries) {
            if (selectedPaths.contains(e.info.binPath) && e.info.sizeBytes > 0)
                sum += e.info.sizeBytes;
        }
        return sum;
    }

    const Entry *findByBinPath(const QString &binPath) const
    {
        for (const Entry &e : allEntries) {
            if (e.info.binPath == binPath)
                return &e;
        }
        return nullptr;
    }

    void removePaths(const std::unordered_set<QString> &removed)
    {
        if (removed.empty())
            return;
        allEntries.erase(
            std::remove_if(allEntries.begin(), allEntries.end(),
                           [&removed](const Entry &e) { return removed.contains(e.info.binPath); }),
            allEntries.end());
        for (const QString &p : removed)
            selectedPaths.erase(p);
        recomputeTotals();
    }

    locale::Language language(const RecycleBinModel *q) const
    {
        return q->m_controller ? q->m_controller->language() : locale::Language::English;
    }

    bool startBatchOp(RecycleBinModel *q, const QString &opName, const QStringList &rawPaths)
    {
        if (busy || loading || !q->m_controller)
            return false;
        const QStringList paths = uniqueNonEmpty(rawPaths);
        if (paths.isEmpty())
            return false;

        const auto &services = q->m_controller->services();
        const bool isRestore = (opName == QLatin1String("restore"));
        const auto fn = isRestore ? services.restoreRecycleBinItems
                                  : services.deleteRecycleBinItemsPermanently;
        if (!fn)
            return false;

        joinWorker();
        cancelFlag.store(false, std::memory_order_release);
        busy = true;
        activeOperation = opName;
        opProcessed = 0;
        opTotal = int(paths.size());
        lastError.clear();
        emit q->busyChanged();
        emit q->progressChanged();
        emit q->lastErrorChanged();

        workerThread = std::thread([this, q, opName, isRestore, paths, fn] {
            auto onProgress = [this, q](int processed, int total) {
                if (stopping.load(std::memory_order_acquire))
                    return;
                QMetaObject::invokeMethod(
                    q,
                    [this, q, processed, total] {
                        if (!busy)
                            return;
                        opProcessed = processed;
                        opTotal = total;
                        emit q->progressChanged();
                    },
                    Qt::QueuedConnection);
            };
            const LibraryController::RecycleBinBatchOutcome outcome =
                fn(paths, onProgress, &cancelFlag);
            if (stopping.load(std::memory_order_acquire))
                return;
            QMetaObject::invokeMethod(
                q,
                [this, q, opName, isRestore, outcome] {
                    std::unordered_set<QString> removed;
                    int succeeded = 0;
                    int failed = 0;
                    int destExists = 0;
                    for (const auto &item : outcome.items) {
                        using S = LibraryController::RecycleBinStatus;
                        if (item.status == S::Ok) {
                            ++succeeded;
                            removed.insert(item.binPath);
                        } else if (item.status == S::NotFound) {
                            removed.insert(item.binPath);
                        } else if (item.status == S::DestExists) {
                            ++destExists;
                            ++failed;
                        } else if (item.status != S::Cancelled) {
                            ++failed;
                        }
                    }

                    removePaths(removed);
                    rebuildVisible(q);

                    busy = false;
                    activeOperation.clear();

                    QString msg;
                    QString err;
                    if (isRestore) {
                        if (succeeded > 0)
                            msg = RecycleBinModel::tr("Restored %1 items.").arg(succeeded);
                        if (destExists > 0) {
                            err = RecycleBinModel::tr(
                                      "Could not restore %1 items because a file with the same name already exists in the original folder.")
                                      .arg(destExists);
                        } else if (failed > 0) {
                            err = RecycleBinModel::tr("Could not restore %1 items.").arg(failed);
                        }
                    } else {
                        if (succeeded > 0) {
                            msg = RecycleBinModel::tr("Permanently deleted %1 items.")
                                      .arg(succeeded);
                        }
                        if (failed > 0) {
                            err = RecycleBinModel::tr("Could not permanently delete %1 items.")
                                      .arg(failed);
                        }
                    }
                    if (outcome.cancelled && msg.isEmpty() && err.isEmpty())
                        msg = RecycleBinModel::tr("Operation cancelled.");

                    notice = msg;
                    lastError = err;

                    emit q->busyChanged();
                    emit q->countChanged();
                    emit q->summaryChanged();
                    emit q->selectionChanged();
                    emit q->noticeChanged();
                    emit q->lastErrorChanged();

                    const QVariantMap report{
                        {QStringLiteral("operation"), opName},
                        {QStringLiteral("succeededCount"), succeeded},
                        {QStringLiteral("failedCount"), failed},
                        {QStringLiteral("destExistsCount"), destExists},
                        {QStringLiteral("cancelled"), outcome.cancelled},
                        {QStringLiteral("errorText"), err},
                    };
                    emit q->operationFinished(report);
                    if (q->m_controller)
                        q->m_controller->refreshRecycleBinSummary();
                },
                Qt::QueuedConnection);
        });
        return true;
    }
};

RecycleBinModel::RecycleBinModel(QObject *parent)
    : QAbstractListModel(parent)
    , m_controller(LibraryController::instance())
    , d(std::make_unique<Private>())
{
    if (m_controller) {
        connect(m_controller, &LibraryController::languageChanged, this, [this] {
            if (!d->visibleIndices.empty()) {
                emit dataChanged(index(0), index(int(d->visibleIndices.size()) - 1),
                                 {SizeTextRole, DeletedDateTextRole});
            }
            emit countChanged();
            emit summaryChanged();
            emit selectionChanged();
        });
    }
}

RecycleBinModel::~RecycleBinModel()
{
    d->stopping.store(true, std::memory_order_release);
    d->joinWorker();
}

int RecycleBinModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(d->visibleIndices.size());
}

QVariant RecycleBinModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.column() != 0 || index.row() < 0
        || std::size_t(index.row()) >= d->visibleIndices.size()) {
        return {};
    }
    const Private::Entry &entry = d->allEntries[d->visibleIndices[std::size_t(index.row())]];
    const locale::Language lang = d->language(this);
    const QTimeZone zone = m_controller ? m_controller->zone() : QTimeZone::UTC;

    switch (role) {
    case Qt::DisplayRole:
    case NameRole:
        return entry.info.name;
    case BinPathRole:
        return entry.info.binPath;
    case OriginalFolderRole:
        return entry.info.originalFolder;
    case OriginalPathRole:
        return entry.info.originalPath;
    case SizeBytesRole:
        return entry.info.sizeBytes;
    case SizeTextRole:
        if (entry.info.isFolder && entry.info.sizeBytes <= 0)
            return QString();
        return locale::formatSize(entry.info.sizeBytes, lang);
    case DeletedUtcMsRole:
        return entry.info.deletedUtcMs;
    case DeletedDateTextRole:
        if (entry.info.deletedUtcMs <= 0)
            return QString();
        return locale::formatDateTime(entry.info.deletedUtcMs, lang, zone);
    case IsFolderRole:
        return entry.info.isFolder;
    case CategoryKeyRole:
        return entry.categoryKey;
    case SelectedRole:
        return d->selectedPaths.contains(entry.info.binPath);
    default:
        break;
    }
    return {};
}

QHash<int, QByteArray> RecycleBinModel::roleNames() const
{
    return {
        {BinPathRole, "binPath"},
        {NameRole, "name"},
        {OriginalFolderRole, "originalFolder"},
        {OriginalPathRole, "originalPath"},
        {SizeBytesRole, "sizeBytes"},
        {SizeTextRole, "sizeText"},
        {DeletedUtcMsRole, "deletedUtcMs"},
        {DeletedDateTextRole, "deletedDateText"},
        {IsFolderRole, "isFolder"},
        {CategoryKeyRole, "categoryKey"},
        {SelectedRole, "selected"},
        {Qt::DisplayRole, "display"},
    };
}

bool RecycleBinModel::loading() const { return d->loading; }
bool RecycleBinModel::busy() const { return d->busy; }
QString RecycleBinModel::activeOperation() const { return d->activeOperation; }
int RecycleBinModel::opProcessed() const { return d->opProcessed; }
int RecycleBinModel::opTotal() const { return d->opTotal; }
int RecycleBinModel::count() const { return int(d->visibleIndices.size()); }
int RecycleBinModel::totalCount() const { return int(d->allEntries.size()); }

QString RecycleBinModel::totalCountText() const
{
    return locale::formatCount(qint64(d->allEntries.size()), d->language(this));
}

QString RecycleBinModel::totalBytesText() const
{
    return locale::formatSize(d->totalBytes, d->language(this));
}

int RecycleBinModel::selectedCount() const { return int(d->selectedPaths.size()); }

QString RecycleBinModel::selectedCountText() const
{
    return locale::formatCount(qint64(d->selectedPaths.size()), d->language(this));
}

QString RecycleBinModel::selectedBytesText() const
{
    return locale::formatSize(d->selectedBytes(), d->language(this));
}

bool RecycleBinModel::allSelected() const
{
    if (d->visibleIndices.empty())
        return false;
    for (std::size_t idx : d->visibleIndices) {
        if (!d->selectedPaths.contains(d->allEntries[idx].info.binPath))
            return false;
    }
    return true;
}

QString RecycleBinModel::filterQuery() const { return d->filterQuery; }

void RecycleBinModel::setFilterQuery(const QString &query)
{
    const QString trimmed = query.trimmed();
    if (trimmed == d->filterQuery)
        return;
    d->filterQuery = trimmed;
    d->rebuildVisible(this);
    emit filterQueryChanged();
    emit countChanged();
    emit selectionChanged();
}

QString RecycleBinModel::sortKey() const { return d->sortKey; }

void RecycleBinModel::setSortKey(const QString &key)
{
    const QString normalized = (key == QLatin1String("size") || key == QLatin1String("name"))
                                   ? key
                                   : QStringLiteral("deleted");
    if (normalized == d->sortKey)
        return;
    d->sortKey = normalized;
    d->rebuildVisible(this);
    emit sortKeyChanged();
}

QString RecycleBinModel::notice() const { return d->notice; }

void RecycleBinModel::setNotice(const QString &text)
{
    if (text == d->notice)
        return;
    d->notice = text;
    emit noticeChanged();
}

QString RecycleBinModel::lastError() const { return d->lastError; }

void RecycleBinModel::refresh()
{
    if (d->busy || d->loading || !m_controller)
        return;
    const auto listFn = m_controller->services().listRecycleBinItems;
    if (!listFn)
        return;

    d->joinWorker();
    d->cancelFlag.store(false, std::memory_order_release);
    d->loading = true;
    d->lastError.clear();
    emit loadingChanged();
    emit lastErrorChanged();

    d->workerThread = std::thread([this, listFn] {
        bool ok = false;
        auto rawItems = listFn(&d->cancelFlag, &ok);
        if (d->stopping.load(std::memory_order_acquire))
            return;

        std::vector<Private::Entry> entries;
        entries.reserve(rawItems.size());
        for (auto &info : rawItems) {
            QString catKey = categoryKeyForEntry(info);
            entries.push_back(Private::Entry{std::move(info), std::move(catKey)});
        }

        QMetaObject::invokeMethod(
            this,
            [this, entries = std::move(entries), ok]() mutable {
                d->loading = false;
                if (ok) {
                    d->allEntries = std::move(entries);
                    d->recomputeTotals();
                    d->rebuildVisible(this);
                    if (m_controller)
                        m_controller->refreshRecycleBinSummary();
                } else {
                    d->lastError = tr("Could not read the Recycle Bin.");
                    emit lastErrorChanged();
                }
                emit loadingChanged();
                emit countChanged();
                emit summaryChanged();
                emit selectionChanged();
            },
            Qt::QueuedConnection);
    });
}

void RecycleBinModel::toggleSelected(const QString &binPath)
{
    if (binPath.isEmpty())
        return;
    if (d->selectedPaths.contains(binPath))
        d->selectedPaths.erase(binPath);
    else
        d->selectedPaths.insert(binPath);

    for (std::size_t row = 0; row < d->visibleIndices.size(); ++row) {
        if (d->allEntries[d->visibleIndices[row]].info.binPath == binPath) {
            const QModelIndex idx = index(int(row));
            emit dataChanged(idx, idx, {SelectedRole});
            break;
        }
    }
    emit selectionChanged();
}

void RecycleBinModel::selectRange(int fromRow, int toRow)
{
    if (d->visibleIndices.empty())
        return;
    const int last = int(d->visibleIndices.size()) - 1;
    const int lo = std::clamp(std::min(fromRow, toRow), 0, last);
    const int hi = std::clamp(std::max(fromRow, toRow), 0, last);
    for (int r = lo; r <= hi; ++r)
        d->selectedPaths.insert(d->allEntries[d->visibleIndices[std::size_t(r)]].info.binPath);
    emit dataChanged(index(lo), index(hi), {SelectedRole});
    emit selectionChanged();
}

void RecycleBinModel::selectAll()
{
    if (d->visibleIndices.empty())
        return;
    for (std::size_t idx : d->visibleIndices)
        d->selectedPaths.insert(d->allEntries[idx].info.binPath);
    emit dataChanged(index(0), index(int(d->visibleIndices.size()) - 1), {SelectedRole});
    emit selectionChanged();
}

void RecycleBinModel::clearSelection()
{
    if (d->selectedPaths.empty())
        return;
    d->selectedPaths.clear();
    if (!d->visibleIndices.empty())
        emit dataChanged(index(0), index(int(d->visibleIndices.size()) - 1), {SelectedRole});
    emit selectionChanged();
}

QStringList RecycleBinModel::selectedBinPaths() const
{
    QStringList out;
    out.reserve(qsizetype(d->selectedPaths.size()));
    for (std::size_t idx : d->visibleIndices) {
        const QString &p = d->allEntries[idx].info.binPath;
        if (d->selectedPaths.contains(p))
            out.append(p);
    }
    // Include selected items that might currently be filtered out.
    for (const Private::Entry &e : d->allEntries) {
        if (d->selectedPaths.contains(e.info.binPath) && !out.contains(e.info.binPath))
            out.append(e.info.binPath);
    }
    return out;
}

QStringList RecycleBinModel::allBinPaths() const
{
    QStringList out;
    out.reserve(qsizetype(d->allEntries.size()));
    for (const Private::Entry &e : d->allEntries)
        out.append(e.info.binPath);
    return out;
}

QVariantMap RecycleBinModel::previewInfo(const QStringList &binPaths) const
{
    const QStringList unique = uniqueNonEmpty(binPaths);
    const locale::Language lang = d->language(this);
    qint64 bytes = 0;
    QVariantList items;
    for (const QString &p : unique) {
        const Private::Entry *e = d->findByBinPath(p);
        if (!e)
            continue;
        if (e->info.sizeBytes > 0)
            bytes += e->info.sizeBytes;
        if (items.size() < kMaxPreviewItems) {
            items.append(QVariantMap{
                {QStringLiteral("binPath"), e->info.binPath},
                {QStringLiteral("name"), e->info.name},
                {QStringLiteral("folder"), e->info.originalFolder},
                {QStringLiteral("sizeText"),
                 (e->info.isFolder && e->info.sizeBytes <= 0)
                     ? QString()
                     : locale::formatSize(e->info.sizeBytes, lang)},
            });
        }
    }
    return QVariantMap{
        {QStringLiteral("count"), int(unique.size())},
        {QStringLiteral("countText"), locale::formatCount(qint64(unique.size()), lang)},
        {QStringLiteral("totalBytes"), bytes},
        {QStringLiteral("totalBytesText"), locale::formatSize(bytes, lang)},
        {QStringLiteral("previewItems"), items},
    };
}

bool RecycleBinModel::restoreItems(const QStringList &binPaths)
{
    return d->startBatchOp(this, QStringLiteral("restore"), binPaths);
}

bool RecycleBinModel::restoreSelected()
{
    return restoreItems(selectedBinPaths());
}

bool RecycleBinModel::restoreAll()
{
    return restoreItems(allBinPaths());
}

bool RecycleBinModel::deleteItemsPermanently(const QStringList &binPaths)
{
    return d->startBatchOp(this, QStringLiteral("delete"), binPaths);
}

bool RecycleBinModel::deleteSelectedPermanently()
{
    return deleteItemsPermanently(selectedBinPaths());
}

bool RecycleBinModel::emptyRecycleBin()
{
    if (d->busy || d->loading || !m_controller)
        return false;
    const auto emptyFn = m_controller->services().emptyRecycleBin;
    if (!emptyFn)
        return false;

    d->joinWorker();
    d->cancelFlag.store(false, std::memory_order_release);
    d->busy = true;
    d->activeOperation = QStringLiteral("empty");
    d->opProcessed = 0;
    d->opTotal = int(d->allEntries.size());
    d->lastError.clear();
    emit busyChanged();
    emit progressChanged();
    emit lastErrorChanged();

    d->workerThread = std::thread([this, emptyFn] {
        const LibraryController::RecycleBinStatus status = emptyFn();
        if (d->stopping.load(std::memory_order_acquire))
            return;
        QMetaObject::invokeMethod(
            this,
            [this, status] {
                const bool ok = (status == LibraryController::RecycleBinStatus::Ok);
                if (ok) {
                    d->allEntries.clear();
                    d->selectedPaths.clear();
                    d->recomputeTotals();
                    d->rebuildVisible(this);
                    d->notice = tr("Recycle Bin emptied.");
                    d->lastError.clear();
                } else {
                    d->notice.clear();
                    d->lastError = (status == LibraryController::RecycleBinStatus::AccessDenied)
                                       ? tr("Permission denied while emptying the Recycle Bin.")
                                       : tr("Could not empty the Recycle Bin.");
                }
                d->busy = false;
                d->activeOperation.clear();

                emit busyChanged();
                emit countChanged();
                emit summaryChanged();
                emit selectionChanged();
                emit noticeChanged();
                emit lastErrorChanged();

                const QVariantMap report{
                    {QStringLiteral("operation"), QStringLiteral("empty")},
                    {QStringLiteral("succeededCount"), ok ? 1 : 0},
                    {QStringLiteral("failedCount"), ok ? 0 : 1},
                    {QStringLiteral("destExistsCount"), 0},
                    {QStringLiteral("cancelled"), false},
                    {QStringLiteral("errorText"), d->lastError},
                };
                emit operationFinished(report);
                if (m_controller)
                    m_controller->refreshRecycleBinSummary();
            },
            Qt::QueuedConnection);
    });
    return true;
}

void RecycleBinModel::cancelOperation()
{
    d->cancelFlag.store(true, std::memory_order_release);
}

} // namespace accio::ui
