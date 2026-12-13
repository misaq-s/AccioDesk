// Reader and view objects behind ILibraryReader / IEntryView, and IndexStore::openReader().

#include "accio/index/IndexStore.h"

#include "Connection.h"
#include "ViewSql.h"

#include "accio/text/NameText.h"

#include <QFileInfo>
#include <QSqlQuery>
#include <QStringList>
#include <QVariant>

#include <algorithm>
#include <atomic>
#include <iterator>
#include <mutex>
#include <queue>
#include <thread>
#include <unordered_map>

namespace accio::index {

namespace {

using detail::Connection;

constexpr std::int64_t kCheckpointStride = 256;
constexpr int kMaxPathSteps = 512;

std::u16string toU16(const QString &s)
{
    return std::u16string(reinterpret_cast<const char16_t *>(s.utf16()), static_cast<std::size_t>(s.size()));
}

core::Category toCategory(int value)
{
    return (value >= 0 && value < core::kCategoryCount) ? static_cast<core::Category>(value) : core::Category::Other;
}

/// While a scan has the list indexes (and the search table) dropped, lists and search are empty. A
/// missing meta row means present (old databases).
bool listIndexesPresent(Connection &conn)
{
    QSqlQuery f(conn.db());
    if (!f.exec(QStringLiteral("SELECT value FROM meta WHERE key = 'list_indexes'")) || !f.next())
        return true;
    return f.value(0).toString() != QLatin1String("0");
}

/// Columns: id, vol, name, size, mtime, cat, flags.
core::EntryRow readRow(QSqlQuery &q)
{
    core::EntryRow row;
    row.id = q.value(0).toLongLong();
    row.volume = static_cast<core::VolumeId>(q.value(1).toInt());
    row.name = toU16(q.value(2).toString());
    row.size = q.value(3).toLongLong();
    row.mtimeMs = q.value(4).toLongLong();
    row.category = toCategory(q.value(5).toInt());
    row.flags = static_cast<std::uint32_t>(q.value(6).toLongLong());
    return row;
}

/// Ends a read transaction (a snapshot) on every path.
class ReadSnapshot {
public:
    explicit ReadSnapshot(QSqlDatabase &db)
        : m_db(db)
        , m_open(db.transaction())
    {
    }
    ~ReadSnapshot()
    {
        if (m_open)
            m_db.rollback();
    }
    ReadSnapshot(const ReadSnapshot &) = delete;
    ReadSnapshot &operator=(const ReadSnapshot &) = delete;

private:
    QSqlDatabase &m_db;
    bool m_open;
};

class EntryView final : public core::IEntryView {
public:
    EntryView(std::shared_ptr<Connection> conn, QString file, const core::ViewSpec &spec)
        : m_conn(std::move(conn))
        , m_file(std::move(file))
        , m_category(spec.category)
        , m_order(spec.order)
        , m_since(std::max<std::int64_t>(0, spec.modifiedSinceMs))
    {
        refresh();
    }

    ~EntryView() override { stopPass(); }

    std::int64_t rowCount() const override { return m_count; }

    bool ready() const override { return m_ready.load(std::memory_order_acquire); }

    std::vector<core::EntryRow> rows(std::int64_t first, int count) override
    {
        std::vector<core::EntryRow> out;
        if (first < 0 || count <= 0 || first >= m_count)
            return out;
        try {
            const auto cpIndex = static_cast<std::size_t>(first / kCheckpointStride);
            Checkpoint cp;
            if (cpIndex > 0) {
                std::lock_guard lock(m_mutex);
                if (cpIndex >= m_checkpoints.size())
                    return out; // the background pass has not reached it yet
                cp = m_checkpoints[cpIndex];
            }
            // A scan may have dropped the list indexes since the last refresh(). Without them the
            // statement below would still run, but as a full scan with a sort (hundreds of ms on the
            // GUI thread for a big library). Return nothing instead; the model reloads soon.
            ReadSnapshot snapshot(m_conn->db());
            if (!listIndexesPresent(*m_conn))
                return out;
            const std::int64_t skip = first % kCheckpointStride;
            const std::int64_t want = std::min<std::int64_t>(count, m_count - first);

            QSqlQuery &query = cpIndex > 0 ? m_rowsQuery : m_startQuery;
            int bind = 0;
            if (m_category)
                query.bindValue(bind++, static_cast<int>(*m_category));
            if (m_since > 0)
                query.bindValue(bind++, static_cast<qlonglong>(m_since));
            if (cpIndex > 0) {
                query.bindValue(bind++, cp.key);
                query.bindValue(bind++, cp.id);
            }
            query.bindValue(bind, static_cast<qlonglong>(skip + want));
            if (!query.exec())
                return out;

            out.reserve(static_cast<std::size_t>(want));
            std::int64_t seen = 0;
            while (seen < skip && query.next())
                ++seen;
            while (static_cast<std::int64_t>(out.size()) < want && query.next()) {
                out.push_back(readRow(query));
            }
            query.finish();
        } catch (...) {
            out.clear();
        }
        return out;
    }

    void refresh() override
    {
        stopPass();
        {
            std::lock_guard lock(m_mutex);
            m_checkpoints.clear();
        }
        m_count = 0;
        m_ready.store(false, std::memory_order_release);
        QSqlDatabase &db = m_conn->db();
        // One read transaction, so the flag and the count come from the same snapshot.
        const bool snapshot = db.transaction();
        try {
            if (listIndexesPresent(*m_conn)) {
                // Prepared here: the statements name a list index, which does not exist while a scan runs.
                const bool all = !m_category.has_value();
                const bool since = m_since > 0;
                m_rowsQuery = QSqlQuery(db);
                m_rowsQuery.setForwardOnly(true);
                m_startQuery = QSqlQuery(db);
                m_startQuery.setForwardOnly(true);
                if (m_rowsQuery.prepare(detail::windowSql(all, m_order, since))
                    && m_startQuery.prepare(detail::windowFromStartSql(all, m_order, since))) {
                    m_count = readCount();
                }
            }
        } catch (...) {
            m_count = 0;
        }
        if (snapshot)
            db.rollback();
        if (m_count <= kCheckpointStride) {
            m_ready.store(true, std::memory_order_release);
            return;
        }
        m_cancel.store(false, std::memory_order_relaxed);
        try {
            m_thread = std::thread([this] { runPass(); });
        } catch (...) {
            m_count = std::min(m_count, kCheckpointStride); // no thread: only the first stride is reachable
            m_ready.store(true, std::memory_order_release);
        }
    }

private:
    struct Checkpoint {
        QVariant key; ///< BLOB for the name orders, integer for the date and size orders
        qlonglong id = 0;
    };

    void stopPass()
    {
        m_cancel.store(true, std::memory_order_relaxed);
        if (m_thread.joinable())
            m_thread.join();
    }

    std::int64_t readCount()
    {
        QSqlQuery q(m_conn->db());
        q.setForwardOnly(true);
        if (m_since > 0) {
            if (!q.prepare(detail::countSinceSql(!m_category.has_value())))
                return 0;
            if (m_category)
                q.addBindValue(static_cast<int>(*m_category));
            q.addBindValue(static_cast<qlonglong>(m_since));
        } else {
            if (!q.prepare(QStringLiteral("SELECT COALESCE(SUM(n), 0) FROM counts WHERE %1")
                               .arg(m_category ? QStringLiteral("cat = ?") : QStringLiteral("cat <> 0"))))
                return 0;
            if (m_category)
                q.addBindValue(static_cast<int>(*m_category));
        }
        return (q.exec() && q.next()) ? q.value(0).toLongLong() : 0;
    }

    /// Background thread: its own connection, one read transaction, a check-point for every 256th row.
    void runPass()
    {
        try {
            Connection conn;
            if (conn.open(m_file, true)) {
                QSqlDatabase &db = conn.db();
                const bool snapshot = db.transaction();
                {
                    QSqlQuery q(db);
                    q.setForwardOnly(true);
                    if (q.prepare(detail::passSql(!m_category.has_value(), m_order, m_since > 0))) {
                        if (m_category)
                            q.addBindValue(static_cast<int>(*m_category));
                        if (m_since > 0)
                            q.addBindValue(static_cast<qlonglong>(m_since));
                        if (q.exec())
                            passRows(q);
                    }
                }
                if (snapshot)
                    db.rollback();
            }
        } catch (...) {
        }
        m_ready.store(true, std::memory_order_release);
    }

    void passRows(QSqlQuery &q)
    {
        constexpr std::size_t kPublishEvery = 64;
        constexpr std::int64_t kCancelEvery = 4096;
        std::vector<Checkpoint> pending;
        std::int64_t i = 0;
        // Only every 256th row is read; the others are stepped over, which is much cheaper.
        while (q.next()) {
            if (i % kCheckpointStride == 0) {
                pending.push_back({q.value(0), q.value(1).toLongLong()});
                if (pending.size() >= kPublishEvery)
                    publish(pending);
            }
            if (++i % kCancelEvery == 0 && m_cancel.load(std::memory_order_relaxed))
                return;
        }
        publish(pending);
    }

    void publish(std::vector<Checkpoint> &pending)
    {
        std::lock_guard lock(m_mutex);
        // Slot 0 (the start of the view) needs no key, but keeps its place so the indexes match.
        m_checkpoints.insert(m_checkpoints.end(), std::make_move_iterator(pending.begin()),
                             std::make_move_iterator(pending.end()));
        pending.clear();
    }

    // The connection is declared first so the queries below are destroyed before it.
    std::shared_ptr<Connection> m_conn;
    QString m_file;
    std::optional<core::Category> m_category;
    core::SortOrder m_order;
    std::int64_t m_since;
    QSqlQuery m_rowsQuery;  ///< window from a check-point
    QSqlQuery m_startQuery; ///< window from the start of the view
    std::mutex m_mutex;     ///< guards m_checkpoints
    std::vector<Checkpoint> m_checkpoints;
    std::int64_t m_count = 0;
    std::atomic<bool> m_ready{false};
    std::atomic<bool> m_cancel{false};
    std::thread m_thread; ///< joined in stopPass(); declared last
};

class Reader final : public core::ILibraryReader {
public:
    Reader(std::shared_ptr<Connection> conn, QString file)
        : m_conn(std::move(conn))
        , m_file(std::move(file))
    {
    }

    bool init()
    {
        m_entryById = QSqlQuery(m_conn->db());
        m_entryByFid = QSqlQuery(m_conn->db());
        return m_entryById.prepare(QStringLiteral("SELECT vol, name, parent_fid, flags FROM entries WHERE id = ?"))
            && m_entryByFid.prepare(
                QStringLiteral("SELECT name, parent_fid, flags FROM entries WHERE vol = ? AND fid = ?"));
    }

    core::LibraryCounts counts() override
    {
        core::LibraryCounts result;
        try {
            QSqlQuery q(m_conn->db());
            if (!q.exec(QStringLiteral("SELECT cat, SUM(n), SUM(bytes) FROM counts GROUP BY cat")))
                return result;
            while (q.next()) {
                const int cat = q.value(0).toInt();
                if (cat < 0 || cat >= core::kCategoryCount)
                    continue;
                result.entries[static_cast<std::size_t>(cat)] = q.value(1).toLongLong();
                result.bytes[static_cast<std::size_t>(cat)] = q.value(2).toLongLong();
            }
        } catch (...) {
            return {};
        }
        return result;
    }

    std::unique_ptr<core::IEntryView> openView(const core::ViewSpec &spec) override
    {
        try {
            return std::make_unique<EntryView>(m_conn, m_file, spec);
        } catch (...) {
            return nullptr;
        }
    }

    core::SearchResult search(const core::SearchSpec &spec, const std::atomic<bool> &cancel) override
    {
        core::SearchResult result;
        try {
            return runSearch(spec, cancel);
        } catch (...) {
            return result;
        }
    }

    std::vector<core::VolumeSummary> volumes() override
    {
        std::vector<core::VolumeSummary> out;
        try {
            QSqlDatabase &db = m_conn->db();
            ReadSnapshot snapshot(db);
            QSqlQuery q(db);
            if (!q.exec(QStringLiteral("SELECT id, root_path, label, serial, scan_complete, journal_id, last_usn "
                                       "FROM volumes ORDER BY root_key, id")))
                return {};
            std::unordered_map<core::VolumeId, std::size_t> position;
            while (q.next()) {
                core::VolumeSummary v;
                v.id = static_cast<core::VolumeId>(q.value(0).toInt());
                v.info.rootPath = toU16(q.value(1).toString());
                v.info.label = toU16(q.value(2).toString());
                v.info.serial = static_cast<std::uint32_t>(q.value(3).toLongLong());
                v.scanComplete = q.value(4).toInt() != 0;
                v.journal.journalId = static_cast<std::uint64_t>(q.value(5).toLongLong());
                v.journal.lastUsn = q.value(6).toLongLong();
                position[v.id] = out.size();
                out.push_back(std::move(v));
            }
            q.finish();
            if (!q.exec(QStringLiteral("SELECT vol, cat, n, bytes FROM counts")))
                return {};
            while (q.next()) {
                const auto it = position.find(static_cast<core::VolumeId>(q.value(0).toInt()));
                const int cat = q.value(1).toInt();
                if (it == position.end() || cat < 0 || cat >= core::kCategoryCount)
                    continue;
                core::LibraryCounts &c = out[it->second].counts;
                c.entries[static_cast<std::size_t>(cat)] = q.value(2).toLongLong();
                c.bytes[static_cast<std::size_t>(cat)] = q.value(3).toLongLong();
            }
        } catch (...) {
            return {};
        }
        return out;
    }

    std::vector<core::FolderStamp> folderStamps(core::VolumeId volume) override
    {
        std::vector<core::FolderStamp> out;
        try {
            QSqlDatabase &db = m_conn->db();
            ReadSnapshot snapshot(db);
            QSqlQuery q(db);
            q.setForwardOnly(true);
            if (!q.prepare(QStringLiteral(
                    "SELECT fid, parent_fid, name, mtime, flags FROM entries WHERE vol = ? AND cat = 0")))
                return {};
            q.addBindValue(static_cast<int>(volume));
            if (!q.exec())
                return {};

            struct Node {
                core::FileId fid;
                QByteArray parentFid;
                QString name;
                std::int64_t mtimeMs = 0;
                bool isRoot = false;
            };
            std::vector<Node> nodes;
            std::unordered_map<std::string, std::size_t> byFid;
            while (q.next()) {
                const QByteArray fidBytes = q.value(0).toByteArray();
                if (fidBytes.size() != 16)
                    continue;
                Node node;
                std::memcpy(node.fid.bytes.data(), fidBytes.constData(), 16);
                node.parentFid = q.value(1).toByteArray();
                node.name = q.value(2).toString();
                node.mtimeMs = q.value(3).toLongLong();
                const auto flags = static_cast<std::uint32_t>(q.value(4).toLongLong());
                node.isRoot = (flags & core::EntryFlags::Root) != 0;
                byFid.emplace(std::string(fidBytes.constData(), static_cast<std::size_t>(fidBytes.size())),
                              nodes.size());
                nodes.push_back(std::move(node));
            }
            out.reserve(nodes.size());
            for (const Node &node : nodes) {
                core::FolderStamp stamp;
                stamp.fid = node.fid;
                stamp.mtimeMs = node.mtimeMs;
                if (!node.isRoot) {
                    QStringList parts{node.name};
                    QByteArray parent = node.parentFid;
                    bool ok = true;
                    int steps = 0;
                    while (true) {
                        if (++steps > kMaxPathSteps) {
                            ok = false;
                            break;
                        }
                        const auto it = byFid.find(
                            std::string(parent.constData(), static_cast<std::size_t>(parent.size())));
                        if (it == byFid.end()) {
                            ok = false;
                            break;
                        }
                        const Node &p = nodes[it->second];
                        if (p.isRoot)
                            break;
                        parts.push_back(p.name);
                        parent = p.parentFid;
                    }
                    if (!ok)
                        continue;
                    QString rel;
                    for (qsizetype i = parts.size() - 1; i >= 0; --i) {
                        if (!rel.isEmpty())
                            rel += QLatin1Char('\\');
                        rel += parts[i];
                    }
                    stamp.relativePath = toU16(rel);
                }
                out.push_back(std::move(stamp));
            }
        } catch (...) {
            return {};
        }
        return out;
    }

    std::optional<core::FileId> entryFileId(core::EntryId id) override
    {
        try {
            QSqlQuery q(m_conn->db());
            if (!q.prepare(QStringLiteral("SELECT fid FROM entries WHERE id = ?")))
                return std::nullopt;
            q.addBindValue(static_cast<qlonglong>(id));
            if (!q.exec() || !q.next())
                return std::nullopt;
            const QByteArray b = q.value(0).toByteArray();
            if (b.size() != 16)
                return std::nullopt;
            core::FileId fid;
            std::memcpy(fid.bytes.data(), b.constData(), 16);
            return fid;
        } catch (...) {
            return std::nullopt;
        }
    }

    std::u16string fullPath(core::EntryId id) override
    {
        try {
            m_entryById.bindValue(0, static_cast<qlonglong>(id));
            if (!m_entryById.exec() || !m_entryById.next()) {
                m_entryById.finish();
                return {};
            }
            const qlonglong vol = m_entryById.value(0).toLongLong();
            QStringList names{m_entryById.value(1).toString()};
            QByteArray parent = m_entryById.value(2).toByteArray();
            std::uint32_t flags = static_cast<std::uint32_t>(m_entryById.value(3).toLongLong());
            m_entryById.finish();

            int steps = 0;
            while (!(flags & core::EntryFlags::Root)) {
                if (++steps > kMaxPathSteps)
                    return {};
                m_entryByFid.bindValue(0, vol);
                m_entryByFid.bindValue(1, parent);
                if (!m_entryByFid.exec() || !m_entryByFid.next()) {
                    m_entryByFid.finish();
                    return {};
                }
                names.push_back(m_entryByFid.value(0).toString());
                parent = m_entryByFid.value(1).toByteArray();
                flags = static_cast<std::uint32_t>(m_entryByFid.value(2).toLongLong());
                m_entryByFid.finish();
            }

            QString path;
            for (qsizetype i = names.size() - 1; i >= 0; --i) {
                if (!path.isEmpty() && !path.endsWith(QLatin1Char('\\')))
                    path += QLatin1Char('\\');
                path += names[i];
            }
            return toU16(path);
        } catch (...) {
            return {};
        }
    }

private:
    /// A matching entry that may belong to the result rows: its sort key decides the place.
    struct Hit {
        QByteArray skey;
        qlonglong id = 0;
    };
    struct HitLess {
        bool operator()(const Hit &a, const Hit &b) const { return a.skey < b.skey || (a.skey == b.skey && a.id < b.id); }
    };
    using HitHeap = std::priority_queue<Hit, std::vector<Hit>, HitLess>;

    /// Collects the matches of one prepared candidate query: counts every category and keeps the
    /// \p limit best hits of the wanted category in a heap (largest on top).
    struct Collector {
        const core::SearchSpec &spec;
        const std::atomic<bool> &cancel;
        std::size_t limit;
        core::SearchResult &result;
        HitHeap heap;
        std::int64_t inCategory = 0;
        std::int64_t fetched = 0;

        /// Returns false when the cancel flag stopped the work.
        bool take(QSqlQuery &q)
        {
            if ((++fetched % 1000) == 0 && cancel.load(std::memory_order_relaxed))
                return false;
            const int cat = q.value(1).toInt();
            const int minCat = spec.includeFolders ? 0 : 1;
            if (cat < minCat || cat >= core::kCategoryCount)
                return true;
            ++result.matches[static_cast<std::size_t>(cat)];
            // matches[] above counts every category; only the returned rows are narrowed here.
            if (spec.categoryMask != 0) {
                if (!(spec.categoryMask & (std::uint32_t{1} << cat)))
                    return true;
            } else if (spec.category && static_cast<int>(*spec.category) != cat) {
                return true;
            }
            ++inCategory;
            Hit hit{q.value(2).toByteArray(), q.value(0).toLongLong()};
            if (heap.size() < limit) {
                heap.push(std::move(hit));
            } else if (HitLess()(hit, heap.top())) {
                heap.pop();
                heap.push(std::move(hit));
            }
            return true;
        }
    };

    static int codePoints(const QString &w)
    {
        int n = 0;
        for (qsizetype i = 0; i < w.size(); ++i) {
            if (!(w[i].isLowSurrogate() && i > 0 && w[i - 1].isHighSurrogate()))
                ++n;
        }
        return n;
    }

    core::SearchResult runSearch(const core::SearchSpec &spec, const std::atomic<bool> &cancel)
    {
        core::SearchResult result;
        const std::u16string key = text::matchKey(QStringView(spec.text.data(), static_cast<qsizetype>(spec.text.size())));
        const QStringList words = toQString(key).split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (words.isEmpty())
            return result;
        if (cancel.load(std::memory_order_relaxed)) {
            result.cancelled = true;
            return result;
        }
        const auto limit = static_cast<std::size_t>(std::clamp(spec.limit, 1, 10000));

        QSqlDatabase &db = m_conn->db();
        // One snapshot for the flag, the candidates and the rows.
        ReadSnapshot snapshot(db);
        if (!listIndexesPresent(*m_conn))
            return result;

        // Words of three or more characters narrow the candidates through the trigram table; every
        // word is also checked with instr() on the stored key, so the answer is exactly "substring".
        QStringList phrases;
        for (const QString &w : words) {
            if (codePoints(w) >= 3) {
                QString quoted = w;
                phrases << QLatin1Char('"') + quoted.replace(QLatin1Char('"'), QStringLiteral("\"\"")) + QLatin1Char('"');
            }
        }
        QString checks;
        for (qsizetype i = 0; i < words.size(); ++i)
            checks += QStringLiteral(" AND instr(%1key, ?) > 0").arg(phrases.isEmpty() ? QString() : QStringLiteral("e."));

        const QString ftsFilter = spec.includeFolders
            ? QStringLiteral("(e.flags & %1) = 0").arg(static_cast<int>(core::EntryFlags::Root))
            : QStringLiteral("e.cat <> 0");
        const QString scanFilter = spec.includeFolders
            ? QStringLiteral("(flags & %1) = 0").arg(static_cast<int>(core::EntryFlags::Root))
            : QStringLiteral("cat <> 0");

        Collector col{spec, cancel, limit, result, {}};
        bool stopped = false;
        if (!phrases.isEmpty()) {
            QSqlQuery q(db);
            q.setForwardOnly(true);
            if (!q.prepare(QStringLiteral("SELECT e.id, e.cat, e.skey FROM entries_fts CROSS JOIN entries AS e "
                                          "ON e.id = entries_fts.rowid WHERE entries_fts MATCH ? AND ")
                           + ftsFilter + checks))
                return {};
            int bind = 0;
            q.bindValue(bind++, phrases.join(QStringLiteral(" AND ")));
            for (const QString &w : words)
                q.bindValue(bind++, w);
            if (!q.exec())
                return {};
            while (!stopped && q.next())
                stopped = !col.take(q);
        } else {
            // Short words only: walk the table in id ranges, so a cancel is seen within a few ms
            // even when no row matches for a long stretch.
            constexpr qlonglong kChunk = 16384;
            QSqlQuery maxQ(db);
            if (!maxQ.exec(QStringLiteral("SELECT COALESCE(MAX(id), 0) FROM entries")) || !maxQ.next())
                return {};
            const qlonglong maxId = maxQ.value(0).toLongLong();
            maxQ.finish();
            QSqlQuery q(db);
            q.setForwardOnly(true);
            if (!q.prepare(QStringLiteral("SELECT id, cat, skey FROM entries WHERE id > ? AND id <= ? AND ")
                           + scanFilter + checks))
                return {};
            for (qlonglong lo = 0; lo < maxId && !stopped; lo += kChunk) {
                if (cancel.load(std::memory_order_relaxed)) {
                    stopped = true;
                    break;
                }
                int bind = 0;
                q.bindValue(bind++, lo);
                q.bindValue(bind++, lo + kChunk);
                for (const QString &w : words)
                    q.bindValue(bind++, w);
                if (!q.exec())
                    return {};
                while (!stopped && q.next())
                    stopped = !col.take(q);
                q.finish();
            }
        }
        if (stopped) {
            result.cancelled = true;
            return result;
        }

        result.truncated = col.inCategory > static_cast<std::int64_t>(limit);
        std::vector<Hit> hits;
        hits.reserve(col.heap.size());
        while (!col.heap.empty()) {
            hits.push_back(col.heap.top());
            col.heap.pop();
        }
        std::reverse(hits.begin(), hits.end());
        if (!loadRows(db, hits, cancel, result))
            result.cancelled = true;
        return result;
    }

    /// Reads the rows of the hits (already in result order) in id lists; false on cancel.
    static bool loadRows(QSqlDatabase &db, const std::vector<Hit> &hits, const std::atomic<bool> &cancel,
                         core::SearchResult &result)
    {
        constexpr std::size_t kList = 500;
        std::unordered_map<qlonglong, core::EntryRow> byId;
        byId.reserve(hits.size());
        for (std::size_t from = 0; from < hits.size(); from += kList) {
            if (cancel.load(std::memory_order_relaxed))
                return false;
            const std::size_t to = std::min(hits.size(), from + kList);
            QString ids;
            for (std::size_t i = from; i < to; ++i)
                ids += (i > from ? QStringLiteral(",") : QString()) + QString::number(hits[i].id);
            QSqlQuery q(db);
            q.setForwardOnly(true);
            if (!q.exec(QStringLiteral("SELECT id, vol, name, size, mtime, cat, flags FROM entries WHERE id IN (%1)")
                            .arg(ids)))
                continue; // rows that cannot be read are left out
            while (q.next())
                byId[q.value(0).toLongLong()] = readRow(q);
        }
        result.rows.reserve(hits.size());
        for (const Hit &h : hits) {
            const auto it = byId.find(h.id);
            if (it != byId.end())
                result.rows.push_back(std::move(it->second));
        }
        return true;
    }

    static QString toQString(const std::u16string &s)
    {
        return QString::fromUtf16(s.data(), static_cast<qsizetype>(s.size()));
    }

    std::shared_ptr<Connection> m_conn;
    QString m_file;
    QSqlQuery m_entryById;
    QSqlQuery m_entryByFid;
};

} // namespace

std::unique_ptr<core::ILibraryReader> IndexStore::openReader(const QString &databaseFile)
{
    try {
        if (!QFileInfo::exists(databaseFile))
            return nullptr;
        auto conn = std::make_shared<Connection>();
        if (!conn->open(databaseFile, true))
            return nullptr;
        auto reader = std::make_unique<Reader>(std::move(conn), databaseFile);
        if (!reader->init())
            return nullptr;
        return reader;
    } catch (...) {
        return nullptr;
    }
}

} // namespace accio::index
