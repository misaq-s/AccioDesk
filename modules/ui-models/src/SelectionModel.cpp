#include "accio/ui/SelectionModel.h"

#include "ViewKeys.h"
#include "accio/locale/LocaleFormat.h"
#include "accio/ui/FileListModel.h"
#include "accio/ui/LibraryController.h"

#include <QMetaObject>

#include <algorithm>
#include <climits>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace accio::ui {
namespace {

constexpr int kMaxVolumeRefreshRows = 10000;

struct CountsTotals {
    std::int64_t count = 0;
    std::int64_t bytes = 0;
};

CountsTotals countsForFileListView(const core::LibraryCounts &counts, const QString &viewKey)
{
    CountsTotals out;
    if (viewKey == QLatin1String("all")) {
        for (std::size_t i = 1; i < counts.entries.size(); ++i) {
            out.count += counts.entries[i];
            out.bytes += counts.bytes[i];
        }
        return out;
    }
    if (const auto category = detail::categoryForKey(viewKey)) {
        const auto idx = static_cast<std::size_t>(*category);
        if (idx < counts.entries.size()) {
            out.count = counts.entries[idx];
            out.bytes = counts.bytes[idx];
        }
    }
    return out;
}

} // namespace

struct SelectionModel::Private {
    struct Meta {
        qint64 sizeBytes = 0;
        bool isFolder = false;
        bool onlineOnly = false;
        bool driveConnected = true;
    };

    // Cached role IDs for the current sourceModel.
    int roleEntryId = -1;
    int roleSizeBytes = -1;
    int roleCategoryKey = -1;
    int roleOnlineOnly = -1;
    int roleDriveConnected = -1;

    // Selection state.
    bool allSelected = false;
    std::unordered_set<qint64> selectedIds;
    std::unordered_set<qint64> excludedIds;
    std::unordered_map<qint64, Meta> meta;
    int anchorRow = -1;

    // Derived stats updated on every state change.
    int count = 0;
    qint64 totalBytes = 0;
    qint64 onlineOnlyBytes = 0;
    bool hasOffline = false;
    bool hasOnlineOnly = false;
    bool hasFolders = false;
    int revision = 0;

    QMetaObject::Connection modelResetConn;
    QMetaObject::Connection modelDestroyedConn;

    void resetRoles()
    {
        roleEntryId = -1;
        roleSizeBytes = -1;
        roleCategoryKey = -1;
        roleOnlineOnly = -1;
        roleDriveConnected = -1;
    }

    void cacheRoles(const QAbstractItemModel *model)
    {
        resetRoles();
        if (!model)
            return;
        const QHash<int, QByteArray> names = model->roleNames();
        for (auto it = names.constBegin(); it != names.constEnd(); ++it) {
            const QByteArray &name = it.value();
            if (name == "entryId")
                roleEntryId = it.key();
            else if (name == "sizeBytes")
                roleSizeBytes = it.key();
            else if (name == "categoryKey")
                roleCategoryKey = it.key();
            else if (name == "onlineOnly")
                roleOnlineOnly = it.key();
            else if (name == "driveConnected")
                roleDriveConnected = it.key();
        }
    }

    void clearState()
    {
        allSelected = false;
        selectedIds.clear();
        excludedIds.clear();
        meta.clear();
        anchorRow = -1;
    }

    bool canUseCountsForAll(const SelectionModel &self) const
    {
        const auto *fileModel = qobject_cast<const FileListModel *>(self.m_sourceModel);
        if (!fileModel || !self.m_controller)
            return false;
        const QString key = fileModel->viewKey();
        if (key.isEmpty() || key == QLatin1String("recent") || key == QLatin1String("folder"))
            return false;
        return key == QLatin1String("all") || detail::categoryForKey(key).has_value();
    }

    bool isControllerBusy(const SelectionModel &self) const
    {
        return self.m_controller && (self.m_controller->deleting() || self.m_controller->scanning());
    }

    bool readRow(const QAbstractItemModel *model, int row, qint64 &idOut, Meta &metaOut) const
    {
        if (!model || roleEntryId < 0 || row < 0 || row >= model->rowCount())
            return false;
        const QModelIndex idx = model->index(row, 0);
        const qint64 id = model->data(idx, roleEntryId).toLongLong();
        if (id <= 0)
            return false;
        Meta info;
        if (roleSizeBytes >= 0)
            info.sizeBytes = std::max<qint64>(0, model->data(idx, roleSizeBytes).toLongLong());
        if (roleCategoryKey >= 0)
            info.isFolder = model->data(idx, roleCategoryKey).toString() == QLatin1String("folder");
        if (roleOnlineOnly >= 0)
            info.onlineOnly = model->data(idx, roleOnlineOnly).toBool();
        if (roleDriveConnected >= 0) {
            const QVariant connected = model->data(idx, roleDriveConnected);
            info.driveConnected = connected.isValid() ? connected.toBool() : true;
        }
        idOut = id;
        metaOut = info;
        return true;
    }

    void recomputeStats(const SelectionModel &self)
    {
        count = 0;
        totalBytes = 0;
        onlineOnlyBytes = 0;
        hasOffline = false;
        hasOnlineOnly = false;
        hasFolders = false;

        if (allSelected) {
            if (!canUseCountsForAll(self)) {
                clearState();
                return;
            }
            const auto *fileModel = qobject_cast<const FileListModel *>(self.m_sourceModel);
            const CountsTotals totals = countsForFileListView(self.m_controller->counts(),
                                                              fileModel->viewKey());
            const std::int64_t effectiveCount =
                std::max<std::int64_t>(0, totals.count - std::int64_t(excludedIds.size()));
            if (effectiveCount == 0) {
                clearState();
                return;
            }
            std::int64_t excludedBytes = 0;
            for (qint64 id : excludedIds) {
                if (const auto it = meta.find(id); it != meta.end())
                    excludedBytes += std::max<qint64>(0, it->second.sizeBytes);
            }
            count = int(std::min<std::int64_t>(effectiveCount, INT_MAX));
            totalBytes = std::max<qint64>(0, totals.bytes - excludedBytes);
            return;
        }

        count = int(std::min<std::size_t>(selectedIds.size(), std::size_t(INT_MAX)));
        for (qint64 id : selectedIds) {
            const auto it = meta.find(id);
            if (it == meta.end())
                continue;
            const Meta &info = it->second;
            totalBytes += std::max<qint64>(0, info.sizeBytes);
            if (info.isFolder)
                hasFolders = true;
            if (info.onlineOnly) {
                hasOnlineOnly = true;
                onlineOnlyBytes += std::max<qint64>(0, info.sizeBytes);
            }
            if (!info.driveConnected)
                hasOffline = true;
        }
    }

    void notifyChanged(SelectionModel &self)
    {
        recomputeStats(self);
        ++revision;
        emit self.selectionChanged();
    }

    void refreshDriveConnectedFromModel(SelectionModel &self)
    {
        if (allSelected || selectedIds.empty() || !self.m_sourceModel || roleEntryId < 0
            || roleDriveConnected < 0) {
            return;
        }
        const int rows = self.m_sourceModel->rowCount();
        if (qobject_cast<FileListModel *>(self.m_sourceModel) && rows > kMaxVolumeRefreshRows)
            return;
        bool changed = false;
        std::size_t seen = 0;
        for (int r = 0; r < rows && seen < selectedIds.size(); ++r) {
            const QModelIndex idx = self.m_sourceModel->index(r, 0);
            const qint64 id = self.m_sourceModel->data(idx, roleEntryId).toLongLong();
            if (!selectedIds.contains(id))
                continue;
            ++seen;
            const QVariant connectedVar = self.m_sourceModel->data(idx, roleDriveConnected);
            const bool connected = connectedVar.isValid() ? connectedVar.toBool() : true;
            Meta &info = meta[id];
            if (info.driveConnected != connected) {
                info.driveConnected = connected;
                changed = true;
            }
        }
        if (changed)
            notifyChanged(self);
    }
};

SelectionModel::SelectionModel(QObject *parent)
    : QObject(parent), m_controller(LibraryController::instance()),
      d(std::make_unique<Private>())
{
    if (!m_controller)
        return;

    connect(m_controller, &LibraryController::entriesRemoved, this,
            [this](const QVariantList &entryIds) {
                if (!d->allSelected && d->selectedIds.empty() && d->excludedIds.empty()
                    && d->meta.empty()) {
                    return;
                }
                bool changed = d->allSelected;
                for (const QVariant &v : entryIds) {
                    const qint64 id = v.toLongLong();
                    if (id <= 0)
                        continue;
                    if (d->selectedIds.erase(id) > 0)
                        changed = true;
                    if (d->excludedIds.erase(id) > 0)
                        changed = true;
                    if (d->meta.erase(id) > 0)
                        changed = true;
                }
                if (changed)
                    d->notifyChanged(*this);
            });
    connect(m_controller, &LibraryController::deleteStateChanged, this,
            [this] { d->notifyChanged(*this); });
    connect(m_controller, &LibraryController::stateChanged, this,
            [this] { d->notifyChanged(*this); });
    connect(m_controller, &LibraryController::languageChanged, this,
            [this] { d->notifyChanged(*this); });
    connect(m_controller, &LibraryController::volumesChanged, this,
            [this] { d->refreshDriveConnectedFromModel(*this); });
    connect(m_controller, &QObject::destroyed, this, [this] {
        m_controller = nullptr;
        if (d->allSelected) {
            d->clearState();
            d->notifyChanged(*this);
        }
    });
}

SelectionModel::~SelectionModel()
{
    disconnect(d->modelResetConn);
    disconnect(d->modelDestroyedConn);
}

void SelectionModel::setSourceModel(QAbstractItemModel *model)
{
    if (model == m_sourceModel)
        return;

    disconnect(d->modelResetConn);
    disconnect(d->modelDestroyedConn);

    m_sourceModel = model;
    d->clearState();
    d->cacheRoles(m_sourceModel);

    if (m_sourceModel) {
        d->modelResetConn = connect(m_sourceModel, &QAbstractItemModel::modelReset, this, [this] {
            d->cacheRoles(m_sourceModel);
            if (d->allSelected)
                d->notifyChanged(*this);
        });
        d->modelDestroyedConn = connect(m_sourceModel, &QObject::destroyed, this, [this] {
            m_sourceModel = nullptr;
            d->resetRoles();
            d->clearState();
            emit sourceModelChanged();
            d->notifyChanged(*this);
        });
    }

    emit sourceModelChanged();
    d->notifyChanged(*this);
}

int SelectionModel::count() const
{
    return d->count;
}

QString SelectionModel::countText() const
{
    return m_controller ? locale::formatCount(d->count, m_controller->language())
                        : QString::number(d->count);
}

QString SelectionModel::totalSizeText() const
{
    return m_controller ? locale::formatSize(d->totalBytes, m_controller->language())
                        : QString::number(d->totalBytes);
}

bool SelectionModel::allSelected() const
{
    return d->allSelected;
}

bool SelectionModel::hasOffline() const
{
    return d->hasOffline;
}

bool SelectionModel::hasOnlineOnly() const
{
    return d->hasOnlineOnly;
}

QString SelectionModel::onlineOnlySizeText() const
{
    return m_controller ? locale::formatSize(d->onlineOnlyBytes, m_controller->language())
                        : QString::number(d->onlineOnlyBytes);
}

bool SelectionModel::hasFolders() const
{
    return d->hasFolders;
}

bool SelectionModel::canOpen() const
{
    return d->count == 1 && !d->hasOffline;
}

QString SelectionModel::openDisabledReason() const
{
    if (d->count == 0)
        return tr("Select a file or folder to open.");
    if (d->count > 1)
        return tr("Select a single item to open.");
    if (d->hasOffline)
        return tr("Connect the drive to open this item.");
    return {};
}

bool SelectionModel::canShowInFolder() const
{
    return d->count == 1 && !d->hasOffline;
}

QString SelectionModel::showInFolderDisabledReason() const
{
    if (d->count == 0)
        return tr("Select a single item to show in folder.");
    if (d->count > 1)
        return tr("Select a single item to show in folder.");
    if (d->hasOffline)
        return tr("Connect the drive to view this folder.");
    return {};
}

bool SelectionModel::canCopyFiles() const
{
    return d->count >= 1 && !d->hasOffline && !d->hasFolders;
}

QString SelectionModel::copyFilesDisabledReason() const
{
    if (d->count == 0)
        return tr("Select at least one file.");
    if (d->hasOffline)
        return tr("Connect the drive to copy selected files.");
    if (d->hasFolders)
        return tr("Copying folders to clipboard is not available yet — use Copy path.");
    return {};
}

bool SelectionModel::canDelete() const
{
    return d->count >= 1 && !d->hasOffline && !d->hasFolders && !d->isControllerBusy(*this);
}

QString SelectionModel::deleteDisabledReason() const
{
    if (d->count == 0)
        return tr("Select at least one file.");
    if (d->isControllerBusy(*this))
        return tr("Wait for the current scan or delete to finish.");
    if (d->hasOffline)
        return tr("Connect the drive to delete selected files.");
    if (d->hasFolders)
        return tr("Folder deletion is not available yet — use Show in folder.");
    return {};
}

int SelectionModel::revision() const
{
    return d->revision;
}

bool SelectionModel::isSelected(qint64 entryId) const
{
    if (entryId <= 0)
        return false;
    if (d->allSelected)
        return !d->excludedIds.contains(entryId);
    return d->selectedIds.contains(entryId);
}

void SelectionModel::selectOnly(int row)
{
    qint64 id = 0;
    Private::Meta info;
    if (!d->readRow(m_sourceModel, row, id, info)) {
        clear();
        return;
    }
    d->clearState();
    d->selectedIds.insert(id);
    d->meta[id] = info;
    d->anchorRow = row;
    d->notifyChanged(*this);
}

void SelectionModel::toggleRow(int row)
{
    qint64 id = 0;
    Private::Meta info;
    if (!d->readRow(m_sourceModel, row, id, info))
        return;
    d->anchorRow = row;
    if (d->allSelected) {
        if (d->excludedIds.erase(id) > 0)
            d->meta.erase(id);
        else {
            d->excludedIds.insert(id);
            d->meta[id] = info;
        }
    } else {
        if (d->selectedIds.erase(id) > 0)
            d->meta.erase(id);
        else {
            d->selectedIds.insert(id);
            d->meta[id] = info;
        }
    }
    d->notifyChanged(*this);
}

void SelectionModel::selectRangeTo(int row)
{
    if (!m_sourceModel)
        return;
    const int total = m_sourceModel->rowCount();
    if (row < 0 || row >= total)
        return;
    if (d->anchorRow < 0 || d->anchorRow >= total)
        d->anchorRow = row;
    const int lo = std::min(d->anchorRow, row);
    const int hi = std::max(d->anchorRow, row);
    if (d->allSelected) {
        for (int r = lo; r <= hi; ++r) {
            qint64 id = 0;
            Private::Meta info;
            if (!d->readRow(m_sourceModel, r, id, info))
                continue;
            d->excludedIds.erase(id);
            d->meta.erase(id);
        }
    } else {
        for (int r = lo; r <= hi; ++r) {
            qint64 id = 0;
            Private::Meta info;
            if (!d->readRow(m_sourceModel, r, id, info))
                continue;
            d->selectedIds.insert(id);
            d->meta[id] = info;
        }
    }
    d->notifyChanged(*this);
}

void SelectionModel::selectAll()
{
    if (!m_sourceModel) {
        clear();
        return;
    }
    if (d->canUseCountsForAll(*this)) {
        const auto *fileModel = qobject_cast<const FileListModel *>(m_sourceModel);
        const CountsTotals totals = countsForFileListView(m_controller->counts(),
                                                          fileModel->viewKey());
        if (totals.count <= 0) {
            clear();
            return;
        }
        d->clearState();
        d->allSelected = true;
        d->notifyChanged(*this);
        return;
    }

    d->clearState();
    const int total = m_sourceModel->rowCount();
    for (int r = 0; r < total; ++r) {
        qint64 id = 0;
        Private::Meta info;
        if (!d->readRow(m_sourceModel, r, id, info))
            continue;
        d->selectedIds.insert(id);
        d->meta[id] = info;
    }
    d->notifyChanged(*this);
}

void SelectionModel::clear()
{
    if (!d->allSelected && d->selectedIds.empty() && d->excludedIds.empty() && d->meta.empty()
        && d->anchorRow == -1) {
        return;
    }
    d->clearState();
    d->notifyChanged(*this);
}

void SelectionModel::selectIds(const QVariantList &ids)
{
    d->clearState();
    if (!m_sourceModel || ids.isEmpty() || d->roleEntryId < 0) {
        d->notifyChanged(*this);
        return;
    }

    std::unordered_set<qint64> wanted;
    wanted.reserve(std::size_t(ids.size()));
    for (const QVariant &v : ids) {
        const qint64 id = v.toLongLong();
        if (id > 0)
            wanted.insert(id);
    }
    if (wanted.empty()) {
        d->notifyChanged(*this);
        return;
    }

    const int total = m_sourceModel->rowCount();
    for (int r = 0; r < total && d->selectedIds.size() < wanted.size(); ++r) {
        qint64 id = 0;
        Private::Meta info;
        if (!d->readRow(m_sourceModel, r, id, info))
            continue;
        if (wanted.contains(id)) {
            d->selectedIds.insert(id);
            d->meta[id] = info;
        }
    }
    d->notifyChanged(*this);
}

QVariantList SelectionModel::selectedIds(int maxCount) const
{
    QVariantList out;
    if (maxCount <= 0)
        return out;

    if (d->allSelected) {
        if (!m_sourceModel || d->roleEntryId < 0)
            return out;
        const int total = m_sourceModel->rowCount();
        const int cap = std::min(total, maxCount);
        out.reserve(qsizetype(cap));
        for (int r = 0; r < total && int(out.size()) < maxCount; ++r) {
            const qint64 id = m_sourceModel->data(m_sourceModel->index(r, 0), d->roleEntryId)
                                  .toLongLong();
            if (id > 0 && !d->excludedIds.contains(id))
                out.append(id);
        }
        return out;
    }

    std::vector<qint64> ids;
    ids.reserve(d->selectedIds.size());
    for (qint64 id : d->selectedIds)
        ids.push_back(id);
    std::sort(ids.begin(), ids.end());
    const std::size_t limit = std::min(ids.size(), std::size_t(maxCount));
    out.reserve(qsizetype(limit));
    for (std::size_t i = 0; i < limit; ++i)
        out.append(ids[i]);
    return out;
}

} // namespace accio::ui
