#include "accio/ui/SearchModel.h"

#include "ViewKeys.h"
#include "accio/classify/CategoryRules.h"
#include "accio/text/NameText.h"
#include "accio/ui/LibraryController.h"

#include <QMetaObject>
#include <QPoint>
#include <QTimer>
#include <QVariantList>

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_map>
#include <vector>

namespace accio::ui {
namespace {

// The search starts when the user paused typing for this long.
constexpr int kDebounceMs = 120;
constexpr int kResultLimit = 2000;

QString toQString(const std::u16string &text)
{
    return QString::fromUtf16(text.data(), qsizetype(text.size()));
}

std::optional<core::Category> categoryOfKey(const QString &key)
{
    return detail::categoryForKey(key);
}

bool isAllKey(const QString &key)
{
    return key.isEmpty() || key == QLatin1String("all");
}

} // namespace

struct SearchModel::Private {
    struct Request {
        quint64 number = 0;
        core::SearchSpec spec;
        std::shared_ptr<std::atomic<bool>> cancel;
    };

    struct RowItem {
        core::EntryRow entry;
        std::size_t nameRank = 0;
    };

    // GUI thread only.
    std::vector<RowItem> rows;
    std::unordered_map<core::VolumeId, LibraryController::VolumePresentation> volumes;
    FileListModel::SortOrder sortOrder = FileListModel::SortOrder::NameAscending;
    std::array<std::int64_t, core::kCategoryCount> matches{};
    bool truncated = false;
    bool empty = false;
    bool busy = false;
    quint64 latest = 0;                              ///< number of the newest request
    QTimer *timer = nullptr;                         ///< exists only while the user types
    std::shared_ptr<std::atomic<bool>> currentCancel; ///< flag of the last started search
    std::vector<std::u16string> words;               ///< match-key words of the query of `rows`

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

    void stopTimer()
    {
        if (!timer)
            return;
        timer->stop();
        timer->deleteLater();
        timer = nullptr;
    }

    /// Returns true when the flag changed.
    bool setBusy(bool value)
    {
        if (busy == value)
            return false;
        busy = value;
        return true;
    }

    static std::vector<std::u16string> wordsOf(const QString &query)
    {
        std::vector<std::u16string> out;
        const std::u16string key = text::matchKey(query);
        for (std::size_t pos = 0; pos < key.size();) {
            const std::size_t space = key.find(u' ', pos);
            const std::size_t end = space == std::u16string::npos ? key.size() : space;
            if (end > pos)
                out.push_back(key.substr(pos, end - pos));
            pos = end + 1;
        }
        return out;
    }

    /// Empties the rows at once (a query without text).
    void clearResult(SearchModel &m)
    {
        const bool hadRows = !rows.empty();
        if (hadRows) {
            m.beginResetModel();
            rows.clear();
            m.endResetModel();
        }
        volumes.clear();
        const bool changed = hadRows || truncated || empty
            || std::any_of(matches.begin(), matches.end(), [](std::int64_t n) { return n != 0; });
        matches.fill(0);
        truncated = false;
        empty = false;
        words.clear();
        if (changed)
            emit m.resultChanged();
    }

    /// A new request replaces the running and the waiting one.
    void schedule(SearchModel &m)
    {
        if (!m.m_controller || !m.m_controller->services().makeReader)
            return;
        cancelCurrent();
        ++latest;
        if (m.m_query.trimmed().isEmpty()) {
            stopTimer();
            clearResult(m);
            if (setBusy(false))
                emit m.busyChanged();
            return;
        }
        const bool busyChangedNow = setBusy(true);
        if (empty) {
            empty = false;
            emit m.resultChanged();
        }
        if (busyChangedNow)
            emit m.busyChanged();
        if (!timer) {
            timer = new QTimer(&m);
            timer->setSingleShot(true);
            timer->setInterval(kDebounceMs);
            QObject::connect(timer, &QTimer::timeout, &m, [&m] {
                m.d->stopTimer();
                m.d->dispatch(m);
            });
        }
        timer->start();
    }

    void dispatch(SearchModel &m)
    {
        Request request;
        request.number = latest;
        request.spec.text = m.m_query.toStdU16String();
        for (const QString &key : std::as_const(m.m_categoryKeys)) {
            if (const auto category = categoryOfKey(key))
                request.spec.categoryMask |= std::uint32_t{1} << int(*category);
        }
        if (m.m_categoryKeys.size() == 1)
            request.spec.category = categoryOfKey(m.m_categoryKeys.first());
        request.spec.limit = kResultLimit;
        request.cancel = std::make_shared<std::atomic<bool>>(false);
        currentCancel = request.cancel;
        {
            const std::lock_guard lock(mutex);
            pending = std::move(request);
        }
        if (!thread.joinable())
            thread = std::thread([this, &m] { work(m); });
        wake.notify_one();
    }

    /// The worker thread: creates its own reader, answers one request at a time.
    void work(SearchModel &m)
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
            auto result = std::make_shared<core::SearchResult>();
            if (reader && !request.cancel->load())
                *result = reader->search(request.spec, *request.cancel);
            if (request.cancel->load())
                result->cancelled = true;
            const quint64 number = request.number;
            QMetaObject::invokeMethod(
                &m, [&m, number, result] { m.d->applyResult(m, number, std::move(*result)); },
                Qt::QueuedConnection);
        }
        reader.reset(); // destroyed on the thread that made it
    }

    void sortRows()
    {
        using Order = FileListModel::SortOrder;
        std::sort(rows.begin(), rows.end(), [order = sortOrder](const RowItem &a, const RowItem &b) {
            switch (order) {
            case Order::NameAscending:
                return a.nameRank < b.nameRank;
            case Order::NameDescending:
                return a.nameRank > b.nameRank;
            case Order::NewestFirst:
                if (a.entry.mtimeMs != b.entry.mtimeMs)
                    return a.entry.mtimeMs > b.entry.mtimeMs;
                return a.entry.id > b.entry.id;
            case Order::OldestFirst:
                if (a.entry.mtimeMs != b.entry.mtimeMs)
                    return a.entry.mtimeMs < b.entry.mtimeMs;
                return a.entry.id < b.entry.id;
            case Order::LargestFirst:
                if (a.entry.size != b.entry.size)
                    return a.entry.size > b.entry.size;
                return a.entry.id > b.entry.id;
            case Order::SmallestFirst:
                if (a.entry.size != b.entry.size)
                    return a.entry.size < b.entry.size;
                return a.entry.id < b.entry.id;
            }
            return a.nameRank < b.nameRank;
        });
    }

    void applyResult(SearchModel &m, quint64 number, core::SearchResult result)
    {
        if (number != latest || result.cancelled)
            return;
        m.beginResetModel();
        rows.clear();
        rows.reserve(result.rows.size());
        for (std::size_t i = 0; i < result.rows.size(); ++i)
            rows.push_back({std::move(result.rows[i]), i});
        sortRows();
        volumes = m.m_controller->volumePresentationMap();
        m.endResetModel();
        matches = result.matches;
        truncated = result.truncated;
        empty = rows.empty();
        words = wordsOf(m.m_query);
        const bool busyChangedNow = setBusy(false);
        emit m.resultChanged();
        if (busyChangedNow)
            emit m.busyChanged();
    }

    QVariantList highlightsOf(const std::u16string &name) const
    {
        const text::KeyMap map = text::matchKeyWithMap(QStringView(name));
        std::vector<std::pair<std::size_t, std::size_t>> ranges;
        for (const std::u16string &word : words) {
            for (std::size_t pos = map.key.find(word); pos != std::u16string::npos;
                 pos = map.key.find(word, pos + 1)) {
                const text::NameRange range
                    = text::nameRangeForKeyRange(map, pos, pos + word.size());
                if (!range.empty())
                    ranges.emplace_back(range.begin, range.end);
            }
        }
        std::sort(ranges.begin(), ranges.end());
        std::vector<std::pair<std::size_t, std::size_t>> merged;
        for (const auto &range : ranges) {
            if (!merged.empty() && range.first < merged.back().second)
                merged.back().second = std::max(merged.back().second, range.second);
            else
                merged.push_back(range);
        }
        QVariantList out;
        for (const auto &range : merged)
            out.append(QPoint(int(range.first), int(range.second - range.first)));
        return out;
    }
};

SearchModel::SearchModel(QObject *parent)
    : QAbstractListModel(parent), m_controller(LibraryController::instance()),
      d(std::make_unique<Private>())
{
    if (!m_controller)
        return;
    connect(m_controller, &LibraryController::countsChanged, this, [this] {
        if (!m_controller->scanning() && !m_query.trimmed().isEmpty())
            d->schedule(*this);
    });
    connect(m_controller, &LibraryController::entryForgotten, this, [this] {
        if (!m_query.trimmed().isEmpty())
            d->schedule(*this);
    });
    connect(m_controller, &LibraryController::libraryMutated, this, [this](quint32 categoryMask) {
        if (m_query.trimmed().isEmpty())
            return;
        quint32 activeMask = ~quint32{1};
        if (!m_categoryKeys.isEmpty()) {
            activeMask = 0;
            for (const QString &key : std::as_const(m_categoryKeys)) {
                if (const auto category = categoryOfKey(key))
                    activeMask |= quint32{1} << int(*category);
            }
        }
        if ((categoryMask & activeMask) != 0)
            d->schedule(*this);
    });
    connect(m_controller, &LibraryController::volumesChanged, this, [this] {
        if (d->rows.empty())
            return;
        d->volumes = m_controller->volumePresentationMap();
        emit dataChanged(index(0), index(int(d->rows.size()) - 1),
                         {DriveConnectedRole, DriveLabelRole});
    });
    connect(m_controller, &LibraryController::languageChanged, this, [this] {
        if (!d->rows.empty())
            emit dataChanged(index(0), index(int(d->rows.size()) - 1), {SizeTextRole, DateTextRole});
        emit resultChanged();
    });
}

SearchModel::~SearchModel() = default;

void SearchModel::setQuery(const QString &text)
{
    if (text == m_query)
        return;
    m_query = text;
    emit queryChanged();
    d->schedule(*this);
}

void SearchModel::setCategoryKey(const QString &key)
{
    if (isAllKey(key)) {
        const bool wasEmpty = m_categoryKeys.isEmpty();
        setCategoryKeys({});
        // "" and "all" are two spellings of the same search: the property still notifies for
        // the switch between them, but nothing is searched again.
        const bool spellingChanged = key != m_allSpelling;
        m_allSpelling = key;
        if (wasEmpty && spellingChanged)
            emit categoryKeyChanged();
    } else if (categoryOfKey(key))
        setCategoryKeys({key});
    // An unknown key is refused.
}

void SearchModel::setCategoryKeys(const QStringList &keys)
{
    static const QStringList order{QStringLiteral("image"),    QStringLiteral("video"),
                                   QStringLiteral("audio"),    QStringLiteral("document"),
                                   QStringLiteral("archive"),  QStringLiteral("other")};
    QStringList canonical;
    for (const QString &candidate : order) {
        if (keys.contains(candidate))
            canonical.append(candidate);
    }
    if (canonical.size() == order.size())
        canonical.clear();
    if (canonical == m_categoryKeys)
        return;
    const QString oldKey = categoryKey();
    m_categoryKeys = canonical;
    m_allSpelling.clear();
    emit categoryKeysChanged();
    if (categoryKey() != oldKey)
        emit categoryKeyChanged();
    d->schedule(*this);
}

void SearchModel::toggleCategory(const QString &key)
{
    if (isAllKey(key)) {
        setCategoryKeys({});
        return;
    }
    if (!categoryOfKey(key))
        return;
    QStringList keys = m_categoryKeys;
    if (keys.contains(key))
        keys.removeAll(key);
    else if (m_categoryKeys.isEmpty())
        keys = {key};
    else
        keys.append(key);
    setCategoryKeys(keys);
}

bool SearchModel::isSelected(const QString &key) const
{
    if (isAllKey(key))
        return m_categoryKeys.isEmpty();
    return m_categoryKeys.contains(key);
}

bool SearchModel::busy() const
{
    return d->busy;
}

int SearchModel::count() const
{
    return int(d->rows.size());
}

QString SearchModel::countText() const
{
    return m_controller ? locale::formatCount(count(), m_controller->language())
                        : QString::number(count());
}

bool SearchModel::truncated() const
{
    return d->truncated;
}

bool SearchModel::empty() const
{
    return d->empty;
}

FileListModel::SortOrder SearchModel::sortOrder() const
{
    return d->sortOrder;
}

void SearchModel::setSortOrder(FileListModel::SortOrder order)
{
    if (d->sortOrder == order)
        return;
    d->sortOrder = order;
    if (!d->rows.empty()) {
        beginResetModel();
        d->sortRows();
        endResetModel();
    }
    emit sortOrderChanged();
}

int SearchModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(d->rows.size());
}

QVariant SearchModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.column() != 0 || index.row() < 0
        || index.row() >= int(d->rows.size()) || !m_controller) {
        return {};
    }
    const core::EntryRow &row = d->rows[std::size_t(index.row())].entry;
    switch (role) {
    case Qt::DisplayRole:
    case NameRole:
        return toQString(row.name);
    case EntryIdRole:
        return qint64(row.id);
    case SizeTextRole:
        return locale::formatSize(row.size, m_controller->language());
    case DateTextRole:
        return locale::formatDateTime(row.mtimeMs, m_controller->language(), m_controller->zone());
    case CategoryKeyRole:
        return QString::fromLatin1(core::categoryId(row.category));
    case ProgramRole:
        return classify::isProgramFileName(row.name);
    case OnlineOnlyRole:
        return (row.flags & core::EntryFlags::OnlineOnly) != 0;
    case ThumbKeyRole:
        if (row.category != core::Category::Image || (row.flags & core::EntryFlags::OnlineOnly) != 0)
            return QString();
        return QStringLiteral("%1/%2/%3").arg(row.id).arg(row.mtimeMs).arg(row.size);
    case HighlightsRole:
        return d->highlightsOf(row.name);
    case DriveConnectedRole: {
        const auto it = d->volumes.find(row.volume);
        return it != d->volumes.end() ? it->second.connected : true;
    }
    case DriveLabelRole: {
        const auto it = d->volumes.find(row.volume);
        return it != d->volumes.end() ? it->second.label : QString();
    }
    default:
        break;
    }
    return {};
}

QHash<int, QByteArray> SearchModel::roleNames() const
{
    return {{EntryIdRole, "entryId"},         {NameRole, "name"},
            {SizeTextRole, "sizeText"},       {DateTextRole, "dateText"},
            {CategoryKeyRole, "categoryKey"}, {ProgramRole, "program"},
            {OnlineOnlyRole, "onlineOnly"},   {ThumbKeyRole, "thumbKey"},
            {HighlightsRole, "highlights"},   {DriveConnectedRole, "driveConnected"},
            {DriveLabelRole, "driveLabel"},   {Qt::DisplayRole, "display"}};
}

QString SearchModel::matchCountText(const QString &categoryKey) const
{
    qint64 value = 0;
    if (isAllKey(categoryKey)) {
        for (std::size_t i = 1; i < d->matches.size(); ++i)
            value += d->matches[i];
    } else if (const auto category = categoryOfKey(categoryKey)) {
        value = d->matches[std::size_t(*category)];
    }
    return m_controller ? locale::formatCount(value, m_controller->language())
                        : QString::number(value);
}

qint64 SearchModel::entryIdAt(int row) const
{
    if (row < 0 || row >= int(d->rows.size()))
        return 0;
    return qint64(d->rows[std::size_t(row)].entry.id);
}

void SearchModel::stop()
{
    d->cancelCurrent();
    ++d->latest; // a result that is already on its way is ignored
    d->stopTimer();
    if (d->setBusy(false))
        emit busyChanged();
}

} // namespace accio::ui
