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
#include <unordered_set>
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
    if (key == QLatin1String("folder"))
        return core::Category::Folder;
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
        int relevanceScore = 0;
    };

    struct WorkerOutcome {
        core::SearchResult result;
        QString effectiveQuery;
        bool partialMatch = false;
    };

    // GUI thread only.
    std::vector<RowItem> rows;
    std::unordered_map<core::VolumeId, LibraryController::VolumePresentation> volumes;
    FileListModel::SortOrder sortOrder = FileListModel::SortOrder::NameAscending;
    bool sortByRelevance = false;
    std::array<std::int64_t, core::kCategoryCount> matches{};
    bool truncated = false;
    bool empty = false;
    bool busy = false;
    QString effectiveQuery;
    bool partialMatch = false;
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
        const bool changed = hadRows || truncated || empty || !effectiveQuery.isEmpty() || partialMatch
            || std::any_of(matches.begin(), matches.end(), [](std::int64_t n) { return n != 0; });
        matches.fill(0);
        truncated = false;
        empty = false;
        effectiveQuery.clear();
        partialMatch = false;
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
        request.spec.includeFolders = true;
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

    static bool matchesCategoryFilter(const core::SearchSpec &spec, core::Category cat)
    {
        if (cat == core::Category::Folder && !spec.includeFolders)
            return false;
        if (spec.categoryMask != 0)
            return (spec.categoryMask & (std::uint32_t{1} << int(cat))) != 0;
        if (spec.category)
            return *spec.category == cat;
        return true;
    }

    static WorkerOutcome runWithFallbacks(core::ILibraryReader &reader, const core::SearchSpec &spec,
                                          const std::atomic<bool> &cancel)
    {
        WorkerOutcome out;
        out.result = reader.search(spec, cancel);
        if (cancel.load() || out.result.cancelled || !out.result.rows.empty())
            return out;

        const QString rawQuery = toQString(spec.text);
        const std::u16string rawKey = text::matchKey(rawQuery);

        // Fallback 1: split common filename separators (_, -, ., /, \, ,) into space-separated keywords.
        const std::u16string sepText = text::splitKeywordSeparators(rawQuery);
        if (!sepText.empty() && text::matchKey(QStringView(sepText)) != rawKey) {
            core::SearchSpec sepSpec = spec;
            sepSpec.text = sepText;
            core::SearchResult sepRes = reader.search(sepSpec, cancel);
            if (cancel.load() || sepRes.cancelled) {
                out.result.cancelled = true;
                return out;
            }
            if (!sepRes.rows.empty()) {
                out.result = std::move(sepRes);
                out.effectiveQuery = toQString(sepText);
                return out;
            }
        }

        // Fallback 2: swap Persian <-> English keyboard layout (e.g. "sghl" -> "سلام").
        const std::u16string swappedText = text::swapKeyboardLayout(rawQuery);
        if (!swappedText.empty() && text::matchKey(QStringView(swappedText)) != rawKey) {
            core::SearchSpec swapSpec = spec;
            swapSpec.text = swappedText;
            core::SearchResult swapRes = reader.search(swapSpec, cancel);
            if (cancel.load() || swapRes.cancelled) {
                out.result.cancelled = true;
                return out;
            }
            if (!swapRes.rows.empty()) {
                out.result = std::move(swapRes);
                out.effectiveQuery = toQString(swappedText);
                return out;
            }
        }

        // Fallback 3: relaxed multi-word keyword match (any subset of keywords, ranked by match count & relevance).
        const QString tokenSource = !sepText.empty() ? toQString(sepText) : rawQuery;
        std::vector<std::u16string> queryWords = wordsOf(tokenSource);
        std::vector<std::u16string> uniqueWords;
        for (const std::u16string &w : queryWords) {
            if (std::find(uniqueWords.begin(), uniqueWords.end(), w) == uniqueWords.end())
                uniqueWords.push_back(w);
        }
        if (uniqueWords.size() >= 2) {
            constexpr std::size_t kMaxRelaxedWords = 8;
            constexpr int kPerWordLimit = 500;
            const std::size_t wordCount = std::min(uniqueWords.size(), kMaxRelaxedWords);

            std::unordered_map<core::EntryId, core::EntryRow> mergedById;
            for (std::size_t i = 0; i < wordCount; ++i) {
                if (cancel.load()) {
                    out.result.cancelled = true;
                    return out;
                }
                core::SearchSpec wordSpec;
                wordSpec.text = uniqueWords[i];
                wordSpec.includeFolders = spec.includeFolders;
                wordSpec.limit = std::min(spec.limit, kPerWordLimit);
                core::SearchResult wordRes = reader.search(wordSpec, cancel);
                if (cancel.load() || wordRes.cancelled) {
                    out.result.cancelled = true;
                    return out;
                }
                for (core::EntryRow &row : wordRes.rows)
                    mergedById.try_emplace(row.id, std::move(row));
            }

            if (!mergedById.empty()) {
                struct ScoredRow {
                    core::EntryRow row;
                    int score = 0;
                };
                std::vector<ScoredRow> filtered;
                core::SearchResult relaxed;
                const std::size_t minCat = spec.includeFolders ? 0 : 1;
                for (auto &kv : mergedById) {
                    const core::Category cat = kv.second.category;
                    const auto catIdx = static_cast<std::size_t>(cat);
                    if (catIdx >= minCat && catIdx < relaxed.matches.size())
                        ++relaxed.matches[catIdx];
                    if (matchesCategoryFilter(spec, cat)) {
                        const std::u16string mk = text::matchKey(QStringView(kv.second.name));
                        const int sc = text::scoreSearchMatch(mk, uniqueWords);
                        filtered.push_back({std::move(kv.second), sc});
                    }
                }
                std::sort(filtered.begin(), filtered.end(), [](const ScoredRow &a, const ScoredRow &b) {
                    if (a.score != b.score)
                        return a.score > b.score;
                    return a.row.id < b.row.id;
                });
                const std::size_t limit = static_cast<std::size_t>(std::max(1, spec.limit));
                relaxed.truncated = filtered.size() > limit;
                if (filtered.size() > limit)
                    filtered.resize(limit);
                relaxed.rows.reserve(filtered.size());
                for (ScoredRow &sr : filtered)
                    relaxed.rows.push_back(std::move(sr.row));

                out.result = std::move(relaxed);
                out.partialMatch = true;
                if (tokenSource != rawQuery)
                    out.effectiveQuery = tokenSource;
            }
        }
        return out;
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
            auto outcome = std::make_shared<WorkerOutcome>();
            if (reader && !request.cancel->load())
                *outcome = runWithFallbacks(*reader, request.spec, *request.cancel);
            if (request.cancel->load())
                outcome->result.cancelled = true;
            const quint64 number = request.number;
            QMetaObject::invokeMethod(
                &m, [&m, number, outcome] { m.d->applyResult(m, number, std::move(*outcome)); },
                Qt::QueuedConnection);
        }
        reader.reset(); // destroyed on the thread that made it
    }

    void sortRows()
    {
        if (sortByRelevance) {
            std::sort(rows.begin(), rows.end(), [](const RowItem &a, const RowItem &b) {
                if (a.relevanceScore != b.relevanceScore)
                    return a.relevanceScore > b.relevanceScore;
                return a.nameRank < b.nameRank;
            });
            return;
        }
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

    void applyResult(SearchModel &m, quint64 number, WorkerOutcome outcome)
    {
        if (number != latest || outcome.result.cancelled)
            return;
        const QString activeQuery = outcome.effectiveQuery.isEmpty() ? m.m_query : outcome.effectiveQuery;
        const std::vector<std::u16string> activeWords = wordsOf(activeQuery);

        m.beginResetModel();
        words = activeWords;
        rows.clear();
        rows.reserve(outcome.result.rows.size());
        for (std::size_t i = 0; i < outcome.result.rows.size(); ++i) {
            const std::u16string mk = text::matchKey(QStringView(outcome.result.rows[i].name));
            const int score = text::scoreSearchMatch(mk, activeWords);
            rows.push_back({std::move(outcome.result.rows[i]), i, score});
        }
        sortRows();
        volumes = m.m_controller->volumePresentationMap();
        m.endResetModel();
        matches = outcome.result.matches;
        truncated = outcome.result.truncated;
        empty = rows.empty();
        effectiveQuery = std::move(outcome.effectiveQuery);
        partialMatch = outcome.partialMatch;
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
    connect(m_controller, &LibraryController::entriesRemoved, this,
            [this](const QVariantList &entryIds) {
                if (d->rows.empty() || entryIds.isEmpty())
                    return;
                std::unordered_set<core::EntryId> removed;
                removed.reserve(std::size_t(entryIds.size()));
                for (const QVariant &v : entryIds) {
                    const qint64 id = v.toLongLong();
                    if (id > 0)
                        removed.insert(id);
                }
                if (removed.empty())
                    return;
                const bool anyMatch = std::any_of(
                    d->rows.begin(), d->rows.end(),
                    [&removed](const Private::RowItem &item) {
                        return removed.contains(item.entry.id);
                    });
                if (!anyMatch)
                    return;
                beginResetModel();
                std::erase_if(d->rows, [this, &removed](const Private::RowItem &item) {
                    if (!removed.contains(item.entry.id))
                        return false;
                    const auto catIdx = static_cast<std::size_t>(item.entry.category);
                    if (catIdx < d->matches.size() && d->matches[catIdx] > 0)
                        --d->matches[catIdx];
                    return true;
                });
                d->empty = d->rows.empty() && !d->busy && !m_query.trimmed().isEmpty();
                endResetModel();
                emit resultChanged();
            });
    connect(m_controller, &LibraryController::libraryMutated, this, [this](quint32 categoryMask) {
        if (m_query.trimmed().isEmpty())
            return;
        quint32 activeMask = ~quint32{0};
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
    static const QStringList order{QStringLiteral("folder"),   QStringLiteral("image"),
                                   QStringLiteral("video"),    QStringLiteral("audio"),
                                   QStringLiteral("document"), QStringLiteral("archive"),
                                   QStringLiteral("other")};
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
    const bool orderChanged = d->sortOrder != order;
    const bool relevanceChanged = d->sortByRelevance;
    if (!orderChanged && !relevanceChanged)
        return;
    d->sortOrder = order;
    d->sortByRelevance = false;
    if (!d->rows.empty()) {
        beginResetModel();
        d->sortRows();
        endResetModel();
    }
    if (relevanceChanged)
        emit sortByRelevanceChanged();
    if (orderChanged)
        emit sortOrderChanged();
}

bool SearchModel::sortByRelevance() const
{
    return d->sortByRelevance;
}

void SearchModel::setSortByRelevance(bool enabled)
{
    if (d->sortByRelevance == enabled)
        return;
    d->sortByRelevance = enabled;
    if (!d->rows.empty()) {
        beginResetModel();
        d->sortRows();
        endResetModel();
    }
    emit sortByRelevanceChanged();
}

QString SearchModel::effectiveQuery() const
{
    return d->effectiveQuery;
}

bool SearchModel::partialMatch() const
{
    return d->partialMatch;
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
    case SizeBytesRole:
        return qint64(row.size);
    case DateTextRole:
        return locale::formatDateTime(row.mtimeMs, m_controller->language(), m_controller->zone());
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
            {DriveLabelRole, "driveLabel"},   {SizeBytesRole, "sizeBytes"},
            {Qt::DisplayRole, "display"}};
}

QString SearchModel::matchCountText(const QString &categoryKey) const
{
    qint64 value = 0;
    if (isAllKey(categoryKey)) {
        for (std::size_t i = 0; i < d->matches.size(); ++i)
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
