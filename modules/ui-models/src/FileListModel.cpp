#include "accio/ui/FileListModel.h"

#include "ViewKeys.h"
#include "accio/classify/CategoryRules.h"
#include "accio/ui/LibraryController.h"

#include <QDate>
#include <QDateTime>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QTimer>
#include <QWindow>

#include <algorithm>
#include <climits>
#include <unordered_map>
#include <vector>

namespace accio::ui {
namespace {

constexpr int kPageSize = 128;
constexpr std::size_t kMaxPages = 8;
// While a scan runs the list is read again at most this often (the scan reports counts often).
constexpr qint64 kReloadIntervalMs = 2000;
// Incremental live/catch-up updates reload at most 4 times per second (F-029).
constexpr int kLiveReloadThrottleMs = 250;
// While a view still prepares positions in the background, pages that came back short are read again.
constexpr int kRetryIntervalMs = 60;

bool matchesCategoryMask(const QString &key, quint32 mask)
{
    if (key.isEmpty())
        return false;
    if (const auto category = detail::categoryForKey(key))
        return (mask & (quint32{1} << int(*category))) != 0;
    // "all" and "recent" show every file category except Folder (bit 0).
    return (mask & ~quint32{1}) != 0;
}

bool allWindowsMinimized()
{
    if (!qobject_cast<QGuiApplication *>(QCoreApplication::instance()))
        return false;
    const QWindowList windows = QGuiApplication::topLevelWindows();
    if (windows.isEmpty())
        return false;
    return std::all_of(windows.begin(), windows.end(), [](const QWindow *w) {
        return !w || w->visibility() == QWindow::Minimized || !w->isVisible();
    });
}

QString toQString(const std::u16string &text)
{
    return QString::fromUtf16(text.data(), qsizetype(text.size()));
}

QString dateSectionKey(qint64 mtimeMs, qint64 nowMs, const QTimeZone &zone)
{
    if (mtimeMs <= 0)
        return QStringLiteral("older");
    const QTimeZone tz = zone.isValid() ? zone : QTimeZone(QTimeZone::UTC);
    const QDate fileDate = QDateTime::fromMSecsSinceEpoch(mtimeMs, tz).date();
    const QDate nowDate = QDateTime::fromMSecsSinceEpoch(nowMs, tz).date();
    const qint64 daysAgo = fileDate.daysTo(nowDate);
    if (daysAgo <= 0)
        return QStringLiteral("today");
    if (daysAgo == 1)
        return QStringLiteral("yesterday");
    if (daysAgo <= 7)
        return QStringLiteral("week");
    if (daysAgo <= 30)
        return QStringLiteral("month");
    return QStringLiteral("older");
}

} // namespace

struct FileListModel::Private {
    struct Page {
        std::int64_t number = 0;
        std::vector<core::EntryRow> rows;
        quint64 lastUse = 0;
    };

    std::unique_ptr<core::IEntryView> view;
    std::unordered_map<core::VolumeId, LibraryController::VolumePresentation> volumes;
    // The cache is a read cache: data() is const.
    mutable std::vector<Page> pages;
    mutable quint64 useCounter = 0;
    QElapsedTimer lastReload;
    qint64 seenCount = 0; ///< library count of this view at the last (re)load
    core::SortOrder order = core::SortOrder::NameAscending;
    FileListModel *owner = nullptr;
    mutable QTimer *retry = nullptr; ///< exists only while a view is not ready and a page came back short
    QTimer *liveTimer = nullptr;     ///< exists only when a live mutation is throttled
    bool pendingReload = false;      ///< true when a reload was deferred while window minimized

    void dropLiveTimer()
    {
        if (!liveTimer)
            return;
        liveTimer->stop();
        liveTimer->deleteLater();
        liveTimer = nullptr;
    }

    void requestLiveReload()
    {
        if (!view)
            return;
        if (allWindowsMinimized()) {
            pendingReload = true;
            return;
        }
        if (lastReload.isValid() && lastReload.elapsed() < kLiveReloadThrottleMs) {
            if (!liveTimer) {
                liveTimer = new QTimer(owner);
                liveTimer->setSingleShot(true);
                QObject::connect(liveTimer, &QTimer::timeout, owner, [this] {
                    dropLiveTimer();
                    if (allWindowsMinimized()) {
                        pendingReload = true;
                        return;
                    }
                    owner->reload();
                });
            }
            if (!liveTimer->isActive()) {
                const int waitMs = std::max(1, int(kLiveReloadThrottleMs - lastReload.elapsed()));
                liveTimer->start(waitMs);
            }
            return;
        }
        dropLiveTimer();
        pendingReload = false;
        owner->reload();
    }

    void dropRetry() const
    {
        if (!retry)
            return;
        retry->stop();
        retry->deleteLater();
        retry = nullptr;
    }

    void scheduleRetry() const
    {
        if (!retry) {
            retry = new QTimer(owner);
            retry->setSingleShot(true);
            retry->setInterval(kRetryIntervalMs);
            QObject::connect(retry, &QTimer::timeout, owner, [this] { onRetry(); });
        }
        if (!retry->isActive())
            retry->start();
    }

    std::size_t expectedRows(std::int64_t number) const
    {
        return std::size_t(std::clamp<std::int64_t>(owner->m_rowCount - number * kPageSize, 0,
                                                    kPageSize));
    }

    void onRetry() const
    {
        if (!view) {
            dropRetry();
            return;
        }
        // Read the flag first: when it is true here, every position is reachable for the read below.
        const bool ready = view->ready();
        std::vector<std::pair<int, int>> ranges;
        for (auto it = pages.begin(); it != pages.end();) {
            const std::size_t expected = expectedRows(it->number);
            if (it->rows.size() < expected) {
                const int first = int(it->number * kPageSize);
                ranges.emplace_back(first, first + int(expected) - 1);
                it = pages.erase(it);
            } else {
                ++it;
            }
        }
        if (ready)
            dropRetry();
        for (const auto &[first, last] : ranges)
            emit owner->dataChanged(owner->index(first), owner->index(last));
    }

    /// Opens the view of the model's key and order; inside begin/endResetModel() only.
    void open(FileListModel &m)
    {
        dropRetry();
        dropLiveTimer();
        pendingReload = false;
        view.reset();
        pages.clear();
        volumes.clear();
        m.m_rowCount = 0;
        if (!m.m_controller || !m.m_controller->reader() || m.m_viewKey.isEmpty())
            return;
        volumes = m.m_controller->volumePresentationMap();
        // "recent" counts from the clock at the time the view is opened.
        view = m.m_controller->reader()->openView(
            detail::viewSpecForKey(m.m_viewKey, order, m.m_controller->nowMs()));
        if (view)
            m.m_rowCount = int(std::min<std::int64_t>(view->rowCount(), INT_MAX));
        seenCount = detail::countForKey(m.m_controller->counts(), m.m_viewKey);
    }

    const core::EntryRow *rowAt(int row) const
    {
        const std::int64_t number = row / kPageSize;
        Page *page = nullptr;
        for (Page &candidate : pages) {
            if (candidate.number == number)
                page = &candidate;
        }
        if (!page) {
            if (pages.size() >= kMaxPages) {
                const auto oldest = std::min_element(
                    pages.begin(), pages.end(),
                    [](const Page &a, const Page &b) { return a.lastUse < b.lastUse; });
                pages.erase(oldest);
            }
            Page fresh;
            fresh.number = number;
            fresh.rows = view->rows(number * kPageSize, kPageSize);
            pages.push_back(std::move(fresh));
            page = &pages.back();
        }
        page->lastUse = ++useCounter;
        if (page->rows.size() < expectedRows(number) && !view->ready())
            scheduleRetry();
        const std::size_t offset = std::size_t(row % kPageSize);
        return offset < page->rows.size() ? &page->rows[offset] : nullptr;
    }
};

FileListModel::FileListModel(QObject *parent)
    : QAbstractListModel(parent), m_controller(LibraryController::instance()),
      d(std::make_unique<Private>())
{
    d->owner = this;
    if (!m_controller)
        return;
    connect(m_controller, &LibraryController::countsChanged, this,
            &FileListModel::onCountsChanged);
    connect(m_controller, &LibraryController::libraryMutated, this,
            [this](quint32 categoryMask) {
                if (!d->view || !matchesCategoryMask(m_viewKey, categoryMask))
                    return;
                d->requestLiveReload();
            });
    if (auto *gui = qobject_cast<QGuiApplication *>(QCoreApplication::instance())) {
        connect(gui, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState) {
            if (d->pendingReload && !allWindowsMinimized()) {
                d->pendingReload = false;
                d->requestLiveReload();
            }
        });
    }
    connect(m_controller, &LibraryController::volumesChanged, this, [this] {
        d->volumes = m_controller->volumePresentationMap();
        if (m_rowCount > 0)
            emit dataChanged(index(0), index(m_rowCount - 1), {DriveConnectedRole, DriveLabelRole});
    });
    connect(m_controller, &LibraryController::languageChanged, this, [this] {
        if (m_rowCount > 0)
            emit dataChanged(index(0), index(m_rowCount - 1), {SizeTextRole, DateTextRole});
        emit countChanged();
    });
}

FileListModel::~FileListModel() = default;

static_assert(int(FileListModel::SortOrder::SmallestFirst)
                  == int(core::SortOrder::SmallestFirst)
              && int(FileListModel::SortOrder::NewestFirst) == int(core::SortOrder::NewestFirst)
              && int(FileListModel::SortOrder::NameDescending)
                  == int(core::SortOrder::NameDescending));

void FileListModel::setViewKey(const QString &key)
{
    const QString effective = detail::isKnownKey(key) ? key : QString();
    if (effective == m_viewKey)
        return;

    // Each key starts with its own order; the user's change is kept until the key changes again.
    const core::SortOrder order = detail::isRecentKey(effective) ? core::SortOrder::NewestFirst
                                                                  : core::SortOrder::NameAscending;
    const bool orderChanged = order != d->order;

    beginResetModel();
    m_viewKey = effective;
    d->order = order;
    d->open(*this);
    endResetModel();
    emit viewKeyChanged();
    emit countChanged();
    if (orderChanged)
        emit sortOrderChanged();
}

FileListModel::SortOrder FileListModel::sortOrder() const
{
    return static_cast<SortOrder>(d->order);
}

void FileListModel::setSortOrder(SortOrder order)
{
    const auto fresh = static_cast<core::SortOrder>(order);
    if (fresh == d->order)
        return;

    beginResetModel();
    d->order = fresh;
    d->open(*this);
    endResetModel();
    emit sortOrderChanged();
    emit countChanged();
}

QString FileListModel::countText() const
{
    return m_controller ? locale::formatCount(m_rowCount, m_controller->language())
                        : QString::number(m_rowCount);
}

int FileListModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_rowCount;
}

QVariant FileListModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.column() != 0 || index.row() < 0 || index.row() >= m_rowCount
        || !d->view || !m_controller) {
        return {};
    }
    const core::EntryRow *row = d->rowAt(index.row());
    if (!row)
        return {};

    switch (role) {
    case Qt::DisplayRole:
    case NameRole:
        return toQString(row->name);
    case EntryIdRole:
        return qint64(row->id);
    case SizeTextRole:
        return locale::formatSize(row->size, m_controller->language());
    case SizeBytesRole:
        return qint64(row->size);
    case DateTextRole:
        return locale::formatDateTime(row->mtimeMs, m_controller->language(),
                                      m_controller->zone());
    case CategoryKeyRole:
        return QString::fromLatin1(core::categoryId(row->category));
    case ProgramRole:
        return row->category != core::Category::Folder && classify::isProgramFileName(row->name);
    case OnlineOnlyRole:
        return (row->flags & core::EntryFlags::OnlineOnly) != 0;
    case ThumbKeyRole:
        if (row->category != core::Category::Image
            || (row->flags & core::EntryFlags::OnlineOnly) != 0) {
            return QString();
        }
        return QStringLiteral("%1/%2/%3").arg(row->id).arg(row->mtimeMs).arg(row->size);
    case DriveConnectedRole: {
        const auto it = d->volumes.find(row->volume);
        return it != d->volumes.end() ? it->second.connected : true;
    }
    case DriveLabelRole: {
        const auto it = d->volumes.find(row->volume);
        return it != d->volumes.end() ? it->second.label : QString();
    }
    case DateSectionRole:
        return dateSectionKey(row->mtimeMs, m_controller->nowMs(), m_controller->zone());
    default:
        break;
    }
    return {};
}

QHash<int, QByteArray> FileListModel::roleNames() const
{
    return {{EntryIdRole, "entryId"},
            {NameRole, "name"},
            {SizeTextRole, "sizeText"},
            {DateTextRole, "dateText"},
            {CategoryKeyRole, "categoryKey"},
            {ProgramRole, "program"},
            {OnlineOnlyRole, "onlineOnly"},
            {ThumbKeyRole, "thumbKey"},
            {DriveConnectedRole, "driveConnected"},
            {DriveLabelRole, "driveLabel"},
            {DateSectionRole, "dateSection"},
            {SizeBytesRole, "sizeBytes"},
            {Qt::DisplayRole, "display"}};
}

qint64 FileListModel::entryIdAt(int row) const
{
    if (row < 0 || row >= m_rowCount || !d->view)
        return 0;
    const core::EntryRow *entry = d->rowAt(row);
    return entry ? qint64(entry->id) : 0;
}

void FileListModel::onCountsChanged()
{
    if (!d->view)
        return;
    const qint64 current = detail::countForKey(m_controller->counts(), m_viewKey);
    if (current == d->seenCount)
        return;
    if (m_controller->scanning() && d->lastReload.isValid()
        && d->lastReload.elapsed() < kReloadIntervalMs) {
        return; // a later countsChanged picks the change up
    }
    if (allWindowsMinimized()) {
        d->pendingReload = true;
        return;
    }
    reload();
}

void FileListModel::reload()
{
    if (!d->view)
        return;
    d->pendingReload = false;
    d->lastReload.start();
    d->seenCount = detail::countForKey(m_controller->counts(), m_viewKey);
    d->volumes = m_controller->volumePresentationMap();

    d->view->refresh();
    d->pages.clear();
    const int oldCount = m_rowCount;
    const int newCount = int(std::min<std::int64_t>(d->view->rowCount(), INT_MAX));

    if (newCount > oldCount) {
        beginInsertRows(QModelIndex(), oldCount, newCount - 1);
        m_rowCount = newCount;
        endInsertRows();
    } else if (newCount < oldCount) {
        beginRemoveRows(QModelIndex(), newCount, oldCount - 1);
        m_rowCount = newCount;
        endRemoveRows();
    }

    // Rows that stayed may show other entries now: make the views read them again.
    const int kept = std::min(oldCount, newCount);
    if (kept > 0)
        emit dataChanged(index(0), index(kept - 1));
    if (newCount != oldCount)
        emit countChanged();
}

} // namespace accio::ui
