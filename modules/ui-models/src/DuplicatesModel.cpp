#include "accio/ui/DuplicatesModel.h"

#include "ViewKeys.h"
#include "accio/classify/CategoryRules.h"
#include "accio/cleaner/DuplicateFinder.h"
#include "accio/ui/LibraryController.h"

#include <QMetaObject>

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace accio::ui {
namespace {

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
    std::vector<RowItem> rows;
    std::unordered_map<core::VolumeId, LibraryController::VolumePresentation> volumes;
    int groupCount = 0;
    std::int64_t wastedBytes = 0;
    bool busy = false;
    quint64 latest = 0;
    std::shared_ptr<std::atomic<bool>> currentCancel;

    // Shared with the worker thread.
    std::mutex mutex;
    std::condition_variable wake;
    std::optional<Request> pending;
    bool stopping = false;
    std::thread thread;

    ~Private()
    {
        {
            const std::lock_guard lock(mutex);
            stopping = true;
        }
        if (currentCancel)
            *currentCancel = true;
        wake.notify_all();
        if (thread.joinable())
            thread.join();
    }

    void cancelCurrent()
    {
        if (currentCancel)
            *currentCancel = true;
        const std::lock_guard lock(mutex);
        pending.reset();
    }

    bool setBusy(bool value)
    {
        if (busy == value)
            return false;
        busy = value;
        return true;
    }

    bool clearResultData(DuplicatesModel &m)
    {
        const bool hadRows = !rows.empty();
        if (hadRows) {
            m.beginResetModel();
            rows.clear();
            m.endResetModel();
        }
        volumes.clear();
        const bool changed = hadRows || groupCount != 0 || wastedBytes != 0;
        groupCount = 0;
        wastedBytes = 0;
        return changed;
    }

    void clearAndStop(DuplicatesModel &m, bool oldEmpty)
    {
        cancelCurrent();
        ++latest;
        const bool dataChangedNow = clearResultData(m);
        const bool busyChangedNow = setBusy(false);
        if (dataChangedNow || oldEmpty != m.empty())
            emit m.resultChanged();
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

        const bool busyChangedNow = setBusy(true);
        const bool emptyChangedNow = oldEmpty != m.empty();
        {
            const std::lock_guard lock(mutex);
            pending = std::move(request);
        }
        if (!thread.joinable())
            thread = std::thread([this, &m] { work(m); });
        wake.notify_one();

        if (emptyChangedNow)
            emit m.resultChanged();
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
            auto result = std::make_shared<cleaner::DuplicateScanResult>();
            if (reader && !request.cancel->load())
                *result = cleaner::findDuplicates(*reader, request.options, *request.cancel);
            if (request.cancel->load())
                result->cancelled = true;
            const quint64 number = request.number;
            QMetaObject::invokeMethod(
                &m, [&m, number, result] { m.d->applyResult(m, number, std::move(*result)); },
                Qt::QueuedConnection);
        }
        reader.reset();
    }

    void applyResult(DuplicatesModel &m, quint64 number, cleaner::DuplicateScanResult result)
    {
        if (number != latest || result.cancelled)
            return;

        std::size_t totalRows = 0;
        for (const cleaner::DuplicateGroup &group : result.groups)
            totalRows += group.files.size();

        m.beginResetModel();
        rows.clear();
        rows.reserve(totalRows);
        for (std::size_t g = 0; g < result.groups.size(); ++g) {
            cleaner::DuplicateGroup &group = result.groups[g];
            const int gIndex = int(g + 1);
            const int gCount = int(group.files.size());
            for (core::EntryRow &entry : group.files)
                rows.push_back({std::move(entry), gIndex, gCount});
        }
        volumes = m.m_controller ? m.m_controller->volumePresentationMap()
                                 : std::unordered_map<core::VolumeId,
                                                      LibraryController::VolumePresentation>{};
        groupCount = int(result.groups.size());
        wastedBytes = result.totalWastedBytes;
        m.endResetModel();

        const bool busyChangedNow = setBusy(false);
        emit m.resultChanged();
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
    connect(m_controller, &LibraryController::entryForgotten, this, [this] {
        if (m_active)
            d->schedule(*this, empty());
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
    const bool busyChangedNow = d->setBusy(false);
    if (oldEmpty != empty())
        emit resultChanged();
    if (busyChangedNow)
        emit busyChanged();
}

} // namespace accio::ui
