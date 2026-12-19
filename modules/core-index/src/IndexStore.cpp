#include "accio/index/IndexStore.h"

#include "Connection.h"
#include "ScanTuning.h"

#include "accio/text/NameText.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSqlQuery>
#include <QVariant>

#include <algorithm>
#include <array>
#include <cstring>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace accio::index {

namespace {

using detail::Connection;

constexpr const char16_t *kListIndexSql[] = {
    u"CREATE INDEX IF NOT EXISTS idx_entries_cat_skey ON entries(cat, skey, id)",
    u"CREATE INDEX IF NOT EXISTS idx_entries_all_skey ON entries(skey, id) WHERE cat <> 0",
    u"CREATE INDEX IF NOT EXISTS idx_entries_cat_mtime ON entries(cat, mtime, id)",
    u"CREATE INDEX IF NOT EXISTS idx_entries_cat_size ON entries(cat, size, id)",
    u"CREATE INDEX IF NOT EXISTS idx_entries_all_mtime ON entries(mtime, id) WHERE cat <> 0",
    u"CREATE INDEX IF NOT EXISTS idx_entries_all_size ON entries(size, id) WHERE cat <> 0",
    u"CREATE INDEX IF NOT EXISTS idx_entries_vol_fid ON entries(vol, fid)",
    u"CREATE INDEX IF NOT EXISTS idx_entries_vol_parent ON entries(vol, parent_fid)",
};
constexpr const char16_t *kDropIndexSql[] = {
    u"DROP INDEX IF EXISTS idx_entries_cat_skey",  u"DROP INDEX IF EXISTS idx_entries_all_skey",
    u"DROP INDEX IF EXISTS idx_entries_cat_mtime", u"DROP INDEX IF EXISTS idx_entries_cat_size",
    u"DROP INDEX IF EXISTS idx_entries_all_mtime", u"DROP INDEX IF EXISTS idx_entries_all_size",
    u"DROP INDEX IF EXISTS idx_entries_vol_fid",   u"DROP INDEX IF EXISTS idx_entries_vol_parent",
};
// External content: the match keys are stored once, in entries.key; the table holds only the trigrams.
constexpr const char16_t *kFtsCreateSql =
    u"CREATE VIRTUAL TABLE IF NOT EXISTS entries_fts USING fts5(key, content='entries', content_rowid='id', "
    u"tokenize='trigram')";

constexpr const char16_t *kSchemaSql[] = {
    u"CREATE TABLE meta(key TEXT PRIMARY KEY, value TEXT NOT NULL) WITHOUT ROWID",
    u"CREATE TABLE volumes(id INTEGER PRIMARY KEY, root_path TEXT NOT NULL, root_key TEXT NOT NULL, "
    u"label TEXT NOT NULL, serial INTEGER NOT NULL, scan_complete INTEGER NOT NULL DEFAULT 0, "
    u"journal_id INTEGER NOT NULL DEFAULT 0, last_usn INTEGER NOT NULL DEFAULT 0, "
    u"UNIQUE(serial, root_key))",
    u"CREATE TABLE entries(id INTEGER PRIMARY KEY, vol INTEGER NOT NULL, fid BLOB NOT NULL, "
    u"parent_fid BLOB NOT NULL, name TEXT NOT NULL, skey BLOB NOT NULL, size INTEGER NOT NULL, "
    u"mtime INTEGER NOT NULL, ctime INTEGER NOT NULL, cat INTEGER NOT NULL, flags INTEGER NOT NULL, "
    u"key TEXT NOT NULL)",
    u"CREATE TABLE counts(vol INTEGER NOT NULL, cat INTEGER NOT NULL, n INTEGER NOT NULL, "
    u"bytes INTEGER NOT NULL, PRIMARY KEY(vol, cat)) WITHOUT ROWID",
};

constexpr int kMaxPathSteps = 512;
constexpr int kFolderSizesVersion = 1;

enum class Probe { Good, Corrupt, WrongVersion };

QByteArray toBytes(const core::FileId &id)
{
    return QByteArray(reinterpret_cast<const char *>(id.bytes.data()), static_cast<qsizetype>(id.bytes.size()));
}

QString toQString(const std::u16string &s)
{
    return QString::fromUtf16(s.data(), static_cast<qsizetype>(s.size()));
}

/// Looks at an existing file with a short-lived connection.
Probe probeFile(const QString &file)
{
    Connection c;
    if (!c.open(file, true))
        return Probe::Corrupt;
    QSqlQuery q(c.db());
    // No integrity check here: `PRAGMA quick_check` reads the whole file (seconds for a big library)
    // and this runs at every start of the app. A file that is not a database, or has no meta
    // table, fails on the read below; deeper damage shows up as failed queries later.
    if (!q.exec(QStringLiteral("SELECT key, value FROM meta")))
        return Probe::Corrupt;
    int schema = -1;
    int keys = -1;
    while (q.next()) {
        const QString key = q.value(0).toString();
        if (key == QLatin1String("schema_version"))
            schema = q.value(1).toString().toInt();
        else if (key == QLatin1String("key_version"))
            keys = q.value(1).toString().toInt();
    }
    if (schema < 0 || keys < 0)
        return Probe::Corrupt;
    return (schema == kSchemaVersion && keys == text::kKeyVersion) ? Probe::Good : Probe::WrongVersion;
}

bool removeDatabaseFiles(const QString &file)
{
    // Our own files only: the database and its write-ahead log side files.
    QFile::remove(file + QStringLiteral("-wal"));
    QFile::remove(file + QStringLiteral("-shm"));
    return !QFileInfo::exists(file) || QFile::remove(file);
}

bool createSchema(Connection &c)
{
    if (!c.db().transaction())
        return false;
    bool ok = true;
    for (const char16_t *sql : kSchemaSql)
        ok = ok && c.exec(QString::fromUtf16(sql));
    for (const char16_t *sql : kListIndexSql)
        ok = ok && c.exec(QString::fromUtf16(sql));
    ok = ok && c.exec(QString::fromUtf16(kFtsCreateSql));
    if (ok) {
        QSqlQuery q(c.db());
        ok = q.prepare(QStringLiteral("INSERT INTO meta(key, value) VALUES(?, ?)"));
        const std::array<std::pair<QString, int>, 4> rows{{{QStringLiteral("schema_version"), kSchemaVersion},
                                                           {QStringLiteral("key_version"), text::kKeyVersion},
                                                           {QStringLiteral("list_indexes"), 1},
                                                           {QStringLiteral("folder_sizes_version"), kFolderSizesVersion}}};
        for (const auto &row : rows) {
            if (!ok)
                break;
            q.addBindValue(row.first);
            q.addBindValue(QString::number(row.second));
            ok = q.exec();
        }
    }
    if (!ok) {
        c.db().rollback();
        return false;
    }
    return c.db().commit();
}

bool setListIndexesFlag(Connection &c, bool present)
{
    QSqlQuery q(c.db());
    if (!q.prepare(QStringLiteral("INSERT INTO meta(key, value) VALUES('list_indexes', ?) "
                                  "ON CONFLICT(key) DO UPDATE SET value = excluded.value")))
        return false;
    q.addBindValue(present ? QStringLiteral("1") : QStringLiteral("0"));
    return q.exec();
}

/// False only when the meta row says the list indexes are missing (a missing row means present).
bool listIndexesFlag(Connection &c)
{
    QSqlQuery q(c.db());
    if (!q.exec(QStringLiteral("SELECT value FROM meta WHERE key = 'list_indexes'")) || !q.next())
        return true;
    return q.value(0).toString() != QLatin1String("0");
}

int folderSizesVersion(Connection &c)
{
    QSqlQuery q(c.db());
    if (!q.exec(QStringLiteral("SELECT value FROM meta WHERE key = 'folder_sizes_version'")) || !q.next())
        return 0;
    return q.value(0).toString().toInt();
}

bool setFolderSizesVersion(Connection &c, int version)
{
    QSqlQuery q(c.db());
    if (!q.prepare(QStringLiteral("INSERT INTO meta(key, value) VALUES('folder_sizes_version', ?) "
                                  "ON CONFLICT(key) DO UPDATE SET value = excluded.value")))
        return false;
    q.addBindValue(QString::number(version));
    return q.exec();
}

/// Recomputes recursive logical file sizes for every folder of \p volume using a bottom-up
/// Kahn topological pass in C++ (non-recursive, cycle-safe, O(N)).
bool recomputeVolumeFolderSizes(Connection &c, core::VolumeId volume)
{
    QSqlDatabase &db = c.db();
    if (!db.transaction())
        return false;

    struct FolderNode {
        qlonglong id = 0;
        QByteArray parentFid;
        qlonglong oldSize = 0;
        qlonglong bytes = 0;
        int parentIdx = -1;
        int inDegree = 0;
        bool isRoot = false;
    };

    const int vol = static_cast<int>(volume);
    std::vector<FolderNode> nodes;
    std::unordered_map<std::string, int> byFid;

    {
        QSqlQuery q(db);
        q.setForwardOnly(true);
        if (!q.prepare(QStringLiteral("SELECT id, fid, parent_fid, flags, size FROM entries WHERE vol = ? AND cat = 0"))) {
            db.rollback();
            return false;
        }
        q.addBindValue(vol);
        if (!q.exec()) {
            db.rollback();
            return false;
        }
        while (q.next()) {
            FolderNode node;
            node.id = q.value(0).toLongLong();
            const QByteArray fidBytes = q.value(1).toByteArray();
            node.parentFid = q.value(2).toByteArray();
            const auto flags = static_cast<std::uint32_t>(q.value(3).toLongLong());
            node.oldSize = q.value(4).toLongLong();
            node.isRoot = (flags & core::EntryFlags::Root) != 0;
            const int idx = static_cast<int>(nodes.size());
            if (fidBytes.size() == 16)
                byFid.emplace(std::string(fidBytes.constData(), static_cast<std::size_t>(fidBytes.size())), idx);
            nodes.push_back(std::move(node));
        }
    }

    if (nodes.empty())
        return db.commit();

    for (std::size_t i = 0; i < nodes.size(); ++i) {
        if (nodes[i].isRoot || nodes[i].parentFid.size() != 16)
            continue;
        const auto it = byFid.find(
            std::string(nodes[i].parentFid.constData(), static_cast<std::size_t>(nodes[i].parentFid.size())));
        if (it == byFid.end() || it->second == static_cast<int>(i))
            continue;
        nodes[i].parentIdx = it->second;
        ++nodes[static_cast<std::size_t>(it->second)].inDegree;
    }

    {
        QSqlQuery q(db);
        q.setForwardOnly(true);
        if (!q.prepare(QStringLiteral("SELECT parent_fid, size FROM entries WHERE vol = ? AND cat <> 0"))) {
            db.rollback();
            return false;
        }
        q.addBindValue(vol);
        if (!q.exec()) {
            db.rollback();
            return false;
        }
        while (q.next()) {
            const QByteArray parentFid = q.value(0).toByteArray();
            if (parentFid.size() != 16)
                continue;
            const auto it = byFid.find(
                std::string(parentFid.constData(), static_cast<std::size_t>(parentFid.size())));
            if (it == byFid.end())
                continue;
            const qlonglong sz = q.value(1).toLongLong();
            if (sz > 0)
                nodes[static_cast<std::size_t>(it->second)].bytes += sz;
        }
    }

    std::vector<int> queue;
    queue.reserve(nodes.size());
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        if (nodes[i].inDegree == 0)
            queue.push_back(static_cast<int>(i));
    }
    for (std::size_t head = 0; head < queue.size(); ++head) {
        const FolderNode &u = nodes[static_cast<std::size_t>(queue[head])];
        const int p = u.parentIdx;
        if (p < 0)
            continue;
        FolderNode &parent = nodes[static_cast<std::size_t>(p)];
        parent.bytes += u.bytes;
        if (--parent.inDegree == 0)
            queue.push_back(p);
    }

    QSqlQuery upd(db);
    if (!upd.prepare(QStringLiteral("UPDATE entries SET size = ? WHERE id = ?"))) {
        db.rollback();
        return false;
    }
    for (const FolderNode &node : nodes) {
        if (node.bytes == node.oldSize)
            continue;
        upd.bindValue(0, node.bytes);
        upd.bindValue(1, node.id);
        if (!upd.exec()) {
            db.rollback();
            return false;
        }
        upd.finish();
    }

    return db.commit();
}

bool recomputeAllVolumeFolderSizes(Connection &c)
{
    std::vector<core::VolumeId> vols;
    {
        QSqlQuery q(c.db());
        if (!q.exec(QStringLiteral("SELECT id FROM volumes")))
            return false;
        while (q.next())
            vols.push_back(static_cast<core::VolumeId>(q.value(0).toInt()));
    }
    for (const core::VolumeId vol : vols) {
        if (!recomputeVolumeFolderSizes(c, vol))
            return false;
    }
    return true;
}

/// Walks up the ancestor chain from \p startParentFid to the volume root and adds \p byteDelta
/// to each folder's cached size. Caller must hold an open transaction.
bool propagateFolderSizeDelta(QSqlDatabase &db,
                              int vol,
                              const QByteArray &startParentFid,
                              qlonglong byteDelta,
                              core::CategoryMask *touchedOut = nullptr)
{
    if (byteDelta == 0 || startParentFid.size() != 16)
        return true;

    QSqlQuery findParent(db);
    QSqlQuery addSize(db);
    if (!findParent.prepare(QStringLiteral(
            "SELECT id, parent_fid, flags FROM entries WHERE vol = ? AND fid = ? AND cat = 0 LIMIT 1"))
        || !addSize.prepare(QStringLiteral("UPDATE entries SET size = MAX(0, size + ?) WHERE id = ?"))) {
        return false;
    }

    QByteArray curFid = startParentFid;
    std::set<qlonglong> visited;
    for (int step = 0; step < kMaxPathSteps && curFid.size() == 16; ++step) {
        findParent.bindValue(0, vol);
        findParent.bindValue(1, curFid);
        if (!findParent.exec())
            return false;
        if (!findParent.next()) {
            findParent.finish();
            break;
        }
        const qlonglong id = findParent.value(0).toLongLong();
        const QByteArray nextParent = findParent.value(1).toByteArray();
        const auto flags = static_cast<std::uint32_t>(findParent.value(2).toLongLong());
        findParent.finish();

        if (!visited.insert(id).second)
            break;

        addSize.bindValue(0, byteDelta);
        addSize.bindValue(1, id);
        if (!addSize.exec())
            return false;
        addSize.finish();

        if (touchedOut)
            *touchedOut |= (std::uint32_t{1} << static_cast<int>(core::Category::Folder));

        if ((flags & core::EntryFlags::Root) != 0)
            break;
        curFid = nextParent;
    }
    return true;
}

/// Drops the indexes of bulk-load mode and records it. Runs inside the caller's transaction, so a
/// reader sees either all indexes and flag 1, or none and flag 0.
bool dropListIndexes(Connection &c)
{
    for (const char16_t *sql : kDropIndexSql) {
        if (!c.exec(QString::fromUtf16(sql)))
            return false;
    }
    return c.exec(QStringLiteral("DROP TABLE IF EXISTS entries_fts")) && setListIndexesFlag(c, false);
}

bool inTransaction(Connection &c, const char16_t *sql)
{
    if (!c.db().transaction())
        return false;
    if (!c.exec(QString::fromUtf16(sql))) {
        c.db().rollback();
        return false;
    }
    return c.db().commit();
}

/// Builds the indexes again, one transaction each, and sets the flag last. A stop in between leaves
/// flag 0, so the next call finishes the work. Safe to call when some or all indexes exist.
bool createListIndexes(Connection &c)
{
    for (const char16_t *sql : kListIndexSql) {
        if (!inTransaction(c, sql))
            return false;
    }
    // The search table is built from the finished entries, in the same transaction as the flag.
    if (!c.db().transaction())
        return false;
    if (!c.exec(QString::fromUtf16(kFtsCreateSql))
        || !c.exec(QStringLiteral("INSERT INTO entries_fts(entries_fts) VALUES('rebuild')"))
        || !setListIndexesFlag(c, true)) {
        c.db().rollback();
        return false;
    }
    return c.db().commit();
}

} // namespace

struct IndexStore::Impl {
    // The connection is declared first so it outlives (and is closed after) the queries below.
    Connection conn;
    std::set<core::VolumeId> pending;        ///< volumes begun in this process and not finished
    std::set<core::VolumeId> sessionVolumes; ///< volumes begun inside beginScan() .. endScan()
    bool bulkLoad = false;                   ///< the list indexes are dropped for the running scan(s)
    bool inSession = false;                  ///< between beginScan() and endScan(): build the indexes once, at the end
    QSqlQuery findVolume;
    QSqlQuery volumeExists;
    QSqlQuery insertEntry;
    QSqlQuery upsertCount;

    bool prepare()
    {
        QSqlDatabase &db = conn.db();
        findVolume = QSqlQuery(db);
        volumeExists = QSqlQuery(db);
        insertEntry = QSqlQuery(db);
        upsertCount = QSqlQuery(db);
        return findVolume.prepare(QStringLiteral("SELECT id FROM volumes WHERE serial = ? AND root_key = ?"))
            && volumeExists.prepare(QStringLiteral("SELECT 1 FROM volumes WHERE id = ?"))
            && insertEntry.prepare(QStringLiteral(
                "INSERT INTO entries(vol, fid, parent_fid, name, skey, size, mtime, ctime, cat, flags, key) "
                "VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"))
            && upsertCount.prepare(QStringLiteral(
                "INSERT INTO counts(vol, cat, n, bytes) VALUES(?, ?, ?, ?) "
                "ON CONFLICT(vol, cat) DO UPDATE SET n = n + excluded.n, bytes = bytes + excluded.bytes"));
    }

    /// Bigger page cache for the whole scan; with dropped indexes no automatic check-point either
    /// (it is done once in finishVolume), otherwise a bounded log.
    void enterScanMode()
    {
        conn.exec(QStringLiteral("PRAGMA cache_size=-%1").arg(detail::kScanCacheKib));
        if (bulkLoad) {
            conn.exec(QStringLiteral("PRAGMA wal_autocheckpoint=0"));
            return;
        }
        QSqlQuery q(conn.db());
        long long pageSize = 4096;
        if (q.exec(QStringLiteral("PRAGMA page_size")) && q.next())
            pageSize = std::max<long long>(512, q.value(0).toLongLong());
        conn.exec(QStringLiteral("PRAGMA wal_autocheckpoint=%1").arg(detail::kScanWalTargetBytes / pageSize));
    }

    void leaveScanMode()
    {
        conn.exec(QStringLiteral("PRAGMA wal_autocheckpoint=1000"));
        conn.exec(QStringLiteral("PRAGMA cache_size=-%1").arg(detail::kNormalCacheKib));
    }

    bool volumeKnown(core::VolumeId volume)
    {
        volumeExists.bindValue(0, volume);
        const bool found = volumeExists.exec() && volumeExists.next();
        volumeExists.finish();
        return found;
    }
};

IndexStore::IndexStore(std::unique_ptr<Impl> impl)
    : d(std::move(impl))
{
}

IndexStore::~IndexStore() = default;

std::unique_ptr<IndexStore> IndexStore::open(const QString &databaseFile, OpenStatus *status)
{
    auto report = [status](OpenStatus s) {
        if (status)
            *status = s;
    };
    try {
        const QFileInfo info(databaseFile);
        if (databaseFile.isEmpty() || !info.dir().exists()) {
            report(OpenStatus::Failed);
            return nullptr;
        }

        OpenStatus result = OpenStatus::Created;
        if (info.exists()) {
            const Probe probe = probeFile(databaseFile);
            if (probe == Probe::Good) {
                result = OpenStatus::Opened;
            } else {
                result = probe == Probe::Corrupt ? OpenStatus::RebuiltCorrupt : OpenStatus::RebuiltVersion;
                if (!removeDatabaseFiles(databaseFile)) {
                    report(OpenStatus::Failed);
                    return nullptr;
                }
            }
        }

        auto impl = std::make_unique<Impl>();
        const bool isNew = result != OpenStatus::Opened;
        bool ok = impl->conn.open(databaseFile, false);
        // The page size can only be chosen before the first table exists.
        if (ok && isNew)
            ok = impl->conn.exec(QStringLiteral("PRAGMA page_size=%1").arg(detail::kNewDatabasePageSize));
        if (ok)
            ok = impl->conn.enableWal();
        if (ok && isNew)
            ok = createSchema(impl->conn);
        // An earlier process may have stopped during a scan that had dropped the list indexes:
        // recompute folder sizes and rebuild indexes now so the library is never left inconsistent.
        if (ok && !isNew && !listIndexesFlag(impl->conn)) {
            ok = recomputeAllVolumeFolderSizes(impl->conn)
                && setFolderSizesVersion(impl->conn, kFolderSizesVersion)
                && createListIndexes(impl->conn);
        } else if (ok && !isNew && folderSizesVersion(impl->conn) < kFolderSizesVersion) {
            ok = recomputeAllVolumeFolderSizes(impl->conn)
                && setFolderSizesVersion(impl->conn, kFolderSizesVersion);
        }
        if (!ok || !impl->prepare()) {
            impl.reset();
            // A half-made new file is ours to remove; an existing valid one is left alone.
            if (isNew)
                removeDatabaseFiles(databaseFile);
            report(OpenStatus::Failed);
            return nullptr;
        }
        report(result);
        return std::unique_ptr<IndexStore>(new IndexStore(std::move(impl)));
    } catch (...) {
        report(OpenStatus::Failed);
        return nullptr;
    }
}

core::VolumeId IndexStore::beginVolume(const core::VolumeInfo &info)
{
    try {
        QSqlDatabase &db = d->conn.db();
        if (!db.transaction())
            return 0;
        const QString rootPath = toQString(info.rootPath);
        const QString rootKey = rootPath.toCaseFolded();
        const qlonglong serial = info.serial;

        qlonglong id = 0;
        bool ok = true;
        d->findVolume.bindValue(0, serial);
        d->findVolume.bindValue(1, rootKey);
        if (d->findVolume.exec() && d->findVolume.next())
            id = d->findVolume.value(0).toLongLong();
        d->findVolume.finish();

        // Bulk-load mode (see ScanTuning.h): drop the indexes for full scan sessions
        // (beginScan .. endScan) or when the library is empty (or kBulkLoadEveryScan is true),
        // while keeping existing lists visible during single-volume background catch-up rescans.
        bool dropNow = detail::kBulkLoadEveryScan || d->inSession;
        if (detail::kBulkLoadFirstScan && !dropNow) {
            QSqlQuery e(db);
            ok = e.exec(QStringLiteral("SELECT 1 FROM entries LIMIT 1"));
            dropNow = ok && !e.next();
        }
        if (ok && dropNow && listIndexesFlag(d->conn))
            ok = dropListIndexes(d->conn);
        const bool dropped = ok && !listIndexesFlag(d->conn);

        if (ok && id != 0) {
            if (!dropped) {
                QSqlQuery f(db);
                ok = f.prepare(QStringLiteral("INSERT INTO entries_fts(entries_fts, rowid, key) "
                                              "SELECT 'delete', id, key FROM entries WHERE vol = ?"));
                f.addBindValue(id);
                ok = ok && f.exec();
            }
            QSqlQuery q(db);
            ok = ok && q.prepare(QStringLiteral("DELETE FROM entries WHERE vol = ?"));
            q.addBindValue(id);
            ok = ok && q.exec();
            q.finish();
            ok = ok && q.prepare(QStringLiteral("DELETE FROM counts WHERE vol = ?"));
            q.addBindValue(id);
            ok = ok && q.exec();
            q.finish();
            ok = ok
                && q.prepare(QStringLiteral("UPDATE volumes SET root_path = ?, label = ?, scan_complete = 0, "
                                            "journal_id = 0, last_usn = 0 WHERE id = ?"));
            q.addBindValue(rootPath);
            q.addBindValue(toQString(info.label));
            q.addBindValue(id);
            ok = ok && q.exec();
        } else if (ok) {
            QSqlQuery q(db);
            ok = q.prepare(QStringLiteral(
                "INSERT INTO volumes(root_path, root_key, label, serial, scan_complete, journal_id, last_usn) "
                "VALUES(?, ?, ?, ?, 0, 0, 0)"));
            q.addBindValue(rootPath);
            q.addBindValue(rootKey);
            q.addBindValue(toQString(info.label));
            q.addBindValue(serial);
            ok = ok && q.exec();
            if (ok)
                id = q.lastInsertId().toLongLong();
        }

        if (!ok || id <= 0 || !db.commit()) {
            db.rollback();
            return 0;
        }
        d->bulkLoad = dropped;
        if (d->pending.empty())
            d->enterScanMode();
        d->pending.insert(static_cast<core::VolumeId>(id));
        if (d->inSession)
            d->sessionVolumes.insert(static_cast<core::VolumeId>(id));
        return static_cast<core::VolumeId>(id);
    } catch (...) {
        return 0;
    }
}

bool IndexStore::appendBatch(core::VolumeId volume, std::span<const core::ScanRecord> batch)
{
    try {
        QSqlDatabase &db = d->conn.db();
        if (!d->volumeKnown(volume))
            return false;
        if (batch.empty())
            return true;

        // Rows go in sorted by name inside the batch: rows that sort next to each other then also lie
        // next to each other in the table, which makes the window reads of the lists much cheaper.
        // The sort is stable, so equal names keep their input order (ids rise).
        std::vector<std::string> keys;
        std::vector<QString> matchKeys;
        keys.reserve(batch.size());
        matchKeys.reserve(batch.size());
        for (const core::ScanRecord &r : batch) {
            const QStringView name(r.name.data(), static_cast<qsizetype>(r.name.size()));
            keys.push_back(text::sortKeyBytes(name));
            matchKeys.push_back(toQString(text::matchKey(name)));
        }
        std::vector<std::size_t> order(batch.size());
        for (std::size_t i = 0; i < order.size(); ++i)
            order[i] = i;
        std::stable_sort(order.begin(), order.end(),
                         [&keys](std::size_t a, std::size_t b) { return keys[a] < keys[b]; });

        if (!db.transaction())
            return false;

        // The search table has external content, so it does not follow the inserts by itself. It exists
        // only while the lists are visible (flag 1); then a scan of another volume is still running
        // and its new rows must be added to it here, in the same transaction.
        const bool keepSearchTable = listIndexesFlag(d->conn);
        qlonglong lastIdBefore = 0;
        if (keepSearchTable) {
            QSqlQuery m(db);
            if (m.exec(QStringLiteral("SELECT COALESCE(MAX(id), 0) FROM entries")) && m.next())
                lastIdBefore = m.value(0).toLongLong();
        }

        std::array<qlonglong, core::kCategoryCount> n{};
        std::array<qlonglong, core::kCategoryCount> bytes{};
        QSqlQuery &q = d->insertEntry;
        bool ok = true;
        for (const std::size_t i : order) {
            const core::ScanRecord &r = batch[i];
            const auto cat = static_cast<std::size_t>(r.category);
            if (cat >= n.size()) {
                ok = false;
                break;
            }
            const std::string &skey = keys[i];
            const bool isFolder = (cat == static_cast<std::size_t>(core::Category::Folder));
            const qlonglong storedSize = isFolder ? 0 : static_cast<qlonglong>(r.size);
            q.bindValue(0, volume);
            q.bindValue(1, toBytes(r.fid));
            q.bindValue(2, toBytes(r.parentFid));
            q.bindValue(3, toQString(r.name));
            q.bindValue(4, QByteArray(skey.data(), static_cast<qsizetype>(skey.size())));
            q.bindValue(5, storedSize);
            q.bindValue(6, static_cast<qlonglong>(r.mtimeMs));
            q.bindValue(7, static_cast<qlonglong>(r.ctimeMs));
            q.bindValue(8, static_cast<int>(cat));
            q.bindValue(9, static_cast<qlonglong>(r.flags));
            q.bindValue(10, matchKeys[i]);
            if (!q.exec()) {
                ok = false;
                break;
            }
            ++n[cat];
            if (!isFolder)
                bytes[cat] += storedSize;
        }
        q.finish();

        for (std::size_t cat = 0; ok && cat < n.size(); ++cat) {
            if (n[cat] == 0)
                continue;
            QSqlQuery &u = d->upsertCount;
            u.bindValue(0, volume);
            u.bindValue(1, static_cast<int>(cat));
            u.bindValue(2, n[cat]);
            u.bindValue(3, bytes[cat]);
            ok = u.exec();
            u.finish();
        }

        if (ok && keepSearchTable) {
            QSqlQuery f(db);
            ok = f.prepare(QStringLiteral("INSERT INTO entries_fts(rowid, key) SELECT id, key FROM entries WHERE id > ?"));
            f.addBindValue(lastIdBefore);
            ok = ok && f.exec();
        }

        if (!ok || !db.commit()) {
            db.rollback();
            return false;
        }
        return true;
    } catch (...) {
        d->conn.db().rollback();
        return false;
    }
}

bool IndexStore::finishVolume(core::VolumeId volume)
{
    try {
        if (!d->volumeKnown(volume))
            return false;
        Connection &c = d->conn;
        d->pending.erase(volume);
        const bool lastScan = d->pending.empty();

        // The scan data is final. If the indexes are missing, first move the log into the database
        // file (the log is big after a bulk load), then build them; the big page cache is kept for the
        // sort. The list indexes come back whichever volume finishes first.
        // Inside a scan session (beginScan) folder-size rollup and index rebuild wait for endScan().
        if (!d->inSession) {
            if (!recomputeVolumeFolderSizes(c, volume))
                return false;
        }
        const bool rebuild = !d->inSession && !listIndexesFlag(c);
        if (rebuild) {
            c.exec(QStringLiteral("PRAGMA wal_checkpoint(TRUNCATE)"));
            if (!createListIndexes(c))
                return false;
        }
        if (!d->inSession) {
            d->bulkLoad = false;
            if (lastScan)
                d->leaveScanMode();
        }

        QSqlQuery q(c.db());
        if (!q.prepare(QStringLiteral("UPDATE volumes SET scan_complete = 1 WHERE id = ?")))
            return false;
        q.addBindValue(volume);
        const bool ok = q.exec();
        q.finish();
        if (ok && rebuild)
            c.exec(QStringLiteral("PRAGMA wal_checkpoint(TRUNCATE)"));
        return ok;
    } catch (...) {
        return false;
    }
}

void IndexStore::beginScan()
{
    d->inSession = true;
    d->sessionVolumes.clear();
}

bool IndexStore::endScan()
{
    try {
        Connection &c = d->conn;
        d->inSession = false;
        // Volumes of a cancelled scan stay incomplete (scan_complete = 0) but are no longer pending.
        d->pending.clear();
        const std::set<core::VolumeId> volumes = std::move(d->sessionVolumes);
        d->sessionVolumes.clear();
        bool ok = true;
        for (const core::VolumeId vol : volumes) {
            if (!recomputeVolumeFolderSizes(c, vol)) {
                ok = false;
                break;
            }
        }
        if (ok && !listIndexesFlag(c)) {
            c.exec(QStringLiteral("PRAGMA wal_checkpoint(TRUNCATE)"));
            ok = createListIndexes(c);
        }
        d->bulkLoad = false;
        d->leaveScanMode();
        if (ok)
            c.exec(QStringLiteral("PRAGMA wal_checkpoint(TRUNCATE)"));
        return ok;
    } catch (...) {
        return false;
    }
}

bool IndexStore::removeVolume(core::VolumeId volume)
{
    QSqlDatabase &db = d->conn.db();
    try {
        // A volume that this writer is scanning right now is not removed under the scan.
        if (d->pending.count(volume) != 0 || !d->volumeKnown(volume))
            return false;
        if (!db.transaction())
            return false;
        bool ok = true;
        // The search table has external content: its entries must be removed with the old keys, before
        // the rows go. While a scan has dropped the table there is nothing to keep consistent.
        if (listIndexesFlag(d->conn)) {
            QSqlQuery f(db);
            ok = f.prepare(QStringLiteral("INSERT INTO entries_fts(entries_fts, rowid, key) "
                                          "SELECT 'delete', id, key FROM entries WHERE vol = ?"));
            f.addBindValue(static_cast<int>(volume));
            ok = ok && f.exec();
        }
        for (const char *sql : {"DELETE FROM entries WHERE vol = ?", "DELETE FROM counts WHERE vol = ?",
                                "DELETE FROM volumes WHERE id = ?"}) {
            if (!ok)
                break;
            QSqlQuery q(db);
            ok = q.prepare(QString::fromLatin1(sql));
            q.addBindValue(static_cast<int>(volume));
            ok = ok && q.exec();
        }
        if (!ok || !db.commit()) {
            db.rollback();
            return false;
        }
        return true;
    } catch (...) {
        db.rollback();
        return false;
    }
}

bool IndexStore::removeEntry(core::EntryId id)
{
    QSqlDatabase &db = d->conn.db();
    try {
        if (!db.transaction())
            return false;
        bool ok = true;
        bool found = false;
        qlonglong vol = 0;
        qlonglong size = 0;
        int cat = 0;
        QString key;
        QByteArray parentFid;
        {
            QSqlQuery q(db);
            ok = q.prepare(QStringLiteral("SELECT vol, size, cat, key, parent_fid FROM entries WHERE id = ?"));
            q.addBindValue(static_cast<qlonglong>(id));
            if (ok && q.exec() && q.next()) {
                found = true;
                vol = q.value(0).toLongLong();
                size = q.value(1).toLongLong();
                cat = q.value(2).toInt();
                key = q.value(3).toString();
                parentFid = q.value(4).toByteArray();
            }
        }
        // Folders are not removed this way (their children would be orphaned).
        if (!ok || !found || cat == static_cast<int>(core::Category::Folder)) {
            db.rollback();
            return false;
        }
        if (listIndexesFlag(d->conn)) {
            QSqlQuery f(db);
            ok = f.prepare(QStringLiteral("INSERT INTO entries_fts(entries_fts, rowid, key) VALUES('delete', ?, ?)"));
            f.addBindValue(static_cast<qlonglong>(id));
            f.addBindValue(key);
            ok = ok && f.exec();
        }
        if (ok) {
            QSqlQuery q(db);
            ok = q.prepare(QStringLiteral("DELETE FROM entries WHERE id = ?"));
            q.addBindValue(static_cast<qlonglong>(id));
            ok = ok && q.exec();
        }
        if (ok) {
            QSqlQuery q(db);
            ok = q.prepare(QStringLiteral("UPDATE counts SET n = n - 1, bytes = bytes - ? WHERE vol = ? AND cat = ?"));
            q.addBindValue(size);
            q.addBindValue(vol);
            q.addBindValue(cat);
            ok = ok && q.exec();
        }
        if (ok && size > 0)
            ok = propagateFolderSizeDelta(db, static_cast<int>(vol), parentFid, -size);
        if (!ok || !db.commit()) {
            db.rollback();
            return false;
        }
        return true;
    } catch (...) {
        db.rollback();
        return false;
    }
}

bool IndexStore::setVolumeJournal(core::VolumeId volume, const core::VolumeJournalAnchor &anchor)
{
    try {
        if (!d->volumeKnown(volume))
            return false;
        QSqlQuery q(d->conn.db());
        if (!q.prepare(QStringLiteral("UPDATE volumes SET journal_id = ?, last_usn = ? WHERE id = ?")))
            return false;
        q.addBindValue(static_cast<qlonglong>(anchor.journalId));
        q.addBindValue(static_cast<qlonglong>(anchor.lastUsn));
        q.addBindValue(static_cast<int>(volume));
        return q.exec();
    } catch (...) {
        return false;
    }
}

std::optional<core::FileId> IndexStore::findFileIdByPath(core::VolumeId volume,
                                                         std::span<const std::u16string> segments)
{
    try {
        if (!d->volumeKnown(volume))
            return std::nullopt;
        QSqlDatabase &db = d->conn.db();
        QByteArray curFid;
        {
            QSqlQuery q(db);
            if (!q.prepare(QStringLiteral("SELECT fid FROM entries WHERE vol = ? AND (flags & ?) <> 0 LIMIT 1")))
                return std::nullopt;
            q.addBindValue(static_cast<int>(volume));
            q.addBindValue(static_cast<qlonglong>(core::EntryFlags::Root));
            if (!q.exec() || !q.next())
                return std::nullopt;
            curFid = q.value(0).toByteArray();
        }
        if (curFid.size() != 16)
            return std::nullopt;

        QSqlQuery childQ(db);
        if (!childQ.prepare(QStringLiteral("SELECT fid, name FROM entries WHERE vol = ? AND parent_fid = ?")))
            return std::nullopt;

        for (const std::u16string &seg : segments) {
            const QString target = toQString(seg);
            childQ.bindValue(0, static_cast<int>(volume));
            childQ.bindValue(1, curFid);
            if (!childQ.exec())
                return std::nullopt;
            bool matched = false;
            while (childQ.next()) {
                if (childQ.value(1).toString().compare(target, Qt::CaseInsensitive) == 0) {
                    curFid = childQ.value(0).toByteArray();
                    matched = true;
                    break;
                }
            }
            childQ.finish();
            if (!matched || curFid.size() != 16)
                return std::nullopt;
        }
        core::FileId out;
        std::memcpy(out.bytes.data(), curFid.constData(), 16);
        return out;
    } catch (...) {
        return std::nullopt;
    }
}

core::DeltaApplyResult IndexStore::applyDelta(const core::IndexDelta &delta)
{
    core::DeltaApplyResult result;
    QSqlDatabase &db = d->conn.db();
    try {
        if (d->pending.count(delta.volume) != 0 || !d->volumeKnown(delta.volume))
            return result;
        if (delta.upserts.empty() && delta.removeFiles.empty() && delta.removeSubtrees.empty()
            && delta.refreshedFolders.empty() && !delta.newAnchor) {
            result.ok = true;
            return result;
        }
        if (!db.transaction())
            return result;

        const bool hasFts = listIndexesFlag(d->conn);
        const int vol = static_cast<int>(delta.volume);
        std::array<qlonglong, core::kCategoryCount> deltaN{};
        std::array<qlonglong, core::kCategoryCount> deltaBytes{};
        bool ok = true;

        QSqlQuery ftsDelete(db);
        QSqlQuery ftsInsert(db);
        if (hasFts) {
            ok = ftsDelete.prepare(QStringLiteral(
                     "INSERT INTO entries_fts(entries_fts, rowid, key) VALUES('delete', ?, ?)"))
                && ftsInsert.prepare(QStringLiteral("INSERT INTO entries_fts(rowid, key) VALUES(?, ?)"));
        }
        QSqlQuery deleteById(db);
        ok = ok && deleteById.prepare(QStringLiteral("DELETE FROM entries WHERE id = ?"));

        auto removeCollectedRow = [&](qlonglong id, int cat, qlonglong size, const QString &key) -> bool {
            if (cat < 0 || cat >= core::kCategoryCount)
                return false;
            if (hasFts) {
                ftsDelete.bindValue(0, id);
                ftsDelete.bindValue(1, key);
                if (!ftsDelete.exec())
                    return false;
                ftsDelete.finish();
            }
            deleteById.bindValue(0, id);
            if (!deleteById.exec())
                return false;
            deleteById.finish();
            --deltaN[static_cast<std::size_t>(cat)];
            if (cat != static_cast<int>(core::Category::Folder))
                deltaBytes[static_cast<std::size_t>(cat)] -= size;
            result.touchedCategories |= (std::uint32_t{1} << cat);
            ++result.removed;
            return true;
        };

        // 1. Recursive subtree removals (folders + all descendants).
        if (ok && !delta.removeSubtrees.empty()) {
            QSqlQuery rootParentQ(db);
            QSqlQuery treeQ(db);
            ok = rootParentQ.prepare(QStringLiteral(
                     "SELECT parent_fid, flags FROM entries WHERE vol = ? AND fid = ? LIMIT 1"))
                && treeQ.prepare(QStringLiteral(
                    "WITH RECURSIVE tree(id, fid, cat, size, key, flags) AS ("
                    "  SELECT id, fid, cat, size, key, flags FROM entries WHERE vol = ? AND fid = ?"
                    "  UNION ALL"
                    "  SELECT e.id, e.fid, e.cat, e.size, e.key, e.flags "
                    "  FROM entries e JOIN tree t ON e.vol = ? AND e.parent_fid = t.fid"
                    ") "
                    "SELECT id, cat, size, key, flags FROM tree"));
            std::set<qlonglong> seenIds;
            struct DeadRow {
                qlonglong id;
                int cat;
                qlonglong size;
                QString key;
            };
            for (const core::FileId &folderFid : delta.removeSubtrees) {
                if (!ok)
                    break;
                const QByteArray fb = toBytes(folderFid);
                QByteArray rootParentFid;
                bool isRootFolder = false;
                rootParentQ.bindValue(0, vol);
                rootParentQ.bindValue(1, fb);
                if (!rootParentQ.exec()) {
                    ok = false;
                    break;
                }
                if (rootParentQ.next()) {
                    rootParentFid = rootParentQ.value(0).toByteArray();
                    isRootFolder = (static_cast<std::uint32_t>(rootParentQ.value(1).toLongLong())
                                    & core::EntryFlags::Root)
                        != 0;
                }
                rootParentQ.finish();

                treeQ.bindValue(0, vol);
                treeQ.bindValue(1, fb);
                treeQ.bindValue(2, vol);
                if (!treeQ.exec()) {
                    ok = false;
                    break;
                }
                std::vector<DeadRow> rows;
                while (treeQ.next()) {
                    const auto flags = static_cast<std::uint32_t>(treeQ.value(4).toLongLong());
                    if (flags & core::EntryFlags::Root)
                        continue;
                    const qlonglong rowId = treeQ.value(0).toLongLong();
                    if (!seenIds.insert(rowId).second)
                        continue;
                    rows.push_back({rowId, treeQ.value(1).toInt(), treeQ.value(2).toLongLong(),
                                    treeQ.value(3).toString()});
                }
                treeQ.finish();
                qlonglong subtreeFileBytes = 0;
                for (const DeadRow &row : rows) {
                    if (!removeCollectedRow(row.id, row.cat, row.size, row.key)) {
                        ok = false;
                        break;
                    }
                    if (row.cat != static_cast<int>(core::Category::Folder) && row.size > 0)
                        subtreeFileBytes += row.size;
                }
                if (ok && !isRootFolder && subtreeFileBytes > 0) {
                    ok = propagateFolderSizeDelta(db, vol, rootParentFid, -subtreeFileBytes,
                                                  &result.touchedCategories);
                }
            }
        }

        // 2. Individual file removals (by FileId).
        if (ok && !delta.removeFiles.empty()) {
            QSqlQuery findFile(db);
            ok = findFile.prepare(QStringLiteral(
                "SELECT id, cat, size, key, flags, parent_fid FROM entries WHERE vol = ? AND fid = ?"));
            for (const core::FileId &fileFid : delta.removeFiles) {
                if (!ok)
                    break;
                findFile.bindValue(0, vol);
                findFile.bindValue(1, toBytes(fileFid));
                if (!findFile.exec()) {
                    ok = false;
                    break;
                }
                struct FileRow {
                    qlonglong id;
                    int cat;
                    qlonglong size;
                    QString key;
                    QByteArray parentFid;
                };
                std::vector<FileRow> rows;
                while (findFile.next()) {
                    const int cat = findFile.value(1).toInt();
                    const auto flags = static_cast<std::uint32_t>(findFile.value(4).toLongLong());
                    if (cat == static_cast<int>(core::Category::Folder) || (flags & core::EntryFlags::Root))
                        continue;
                    rows.push_back({findFile.value(0).toLongLong(), cat, findFile.value(2).toLongLong(),
                                    findFile.value(3).toString(), findFile.value(5).toByteArray()});
                }
                findFile.finish();
                for (const FileRow &row : rows) {
                    if (!removeCollectedRow(row.id, row.cat, row.size, row.key)) {
                        ok = false;
                        break;
                    }
                    if (row.size > 0) {
                        ok = propagateFolderSizeDelta(db, vol, row.parentFid, -row.size,
                                                      &result.touchedCategories);
                        if (!ok)
                            break;
                    }
                }
            }
        }

        // 2b. Reconcile vanished direct children of re-enumerated folders (exFAT mtime catch-up).
        if (ok && !delta.refreshedFolders.empty()) {
            QSqlQuery directQ(db);
            QSqlQuery treeQ(db);
            ok = directQ.prepare(QStringLiteral(
                     "SELECT id, fid, cat, size, key, flags FROM entries WHERE vol = ? AND parent_fid = ?"))
                && treeQ.prepare(QStringLiteral(
                    "WITH RECURSIVE tree(id, fid, cat, size, key, flags) AS ("
                    "  SELECT id, fid, cat, size, key, flags FROM entries WHERE vol = ? AND fid = ?"
                    "  UNION ALL"
                    "  SELECT e.id, e.fid, e.cat, e.size, e.key, e.flags "
                    "  FROM entries e JOIN tree t ON e.vol = ? AND e.parent_fid = t.fid"
                    ") "
                    "SELECT id, cat, size, key, flags FROM tree"));

            struct DeadRow {
                qlonglong id;
                int cat;
                qlonglong size;
                QString key;
            };
            std::set<qlonglong> seenRefreshIds;
            for (const core::FolderRefresh &fr : delta.refreshedFolders) {
                if (!ok)
                    break;
                const QByteArray frFolderFidBytes = toBytes(fr.folderFid);
                std::set<QByteArray> keep;
                for (const core::FileId &cfid : fr.currentDirectFids)
                    keep.insert(toBytes(cfid));
                directQ.bindValue(0, vol);
                directQ.bindValue(1, frFolderFidBytes);
                if (!directQ.exec()) {
                    ok = false;
                    break;
                }
                std::vector<DeadRow> deadFiles;
                std::vector<QByteArray> deadSubtrees;
                while (directQ.next()) {
                    const QByteArray fidBytes = directQ.value(1).toByteArray();
                    if (keep.count(fidBytes) != 0)
                        continue;
                    const auto flags = static_cast<std::uint32_t>(directQ.value(5).toLongLong());
                    if (flags & core::EntryFlags::Root)
                        continue;
                    const int cat = directQ.value(2).toInt();
                    if (cat == static_cast<int>(core::Category::Folder)) {
                        deadSubtrees.push_back(fidBytes);
                    } else {
                        deadFiles.push_back({directQ.value(0).toLongLong(), cat,
                                             directQ.value(3).toLongLong(), directQ.value(4).toString()});
                    }
                }
                directQ.finish();
                qlonglong removedBytesUnderFolder = 0;
                for (const DeadRow &row : deadFiles) {
                    if (!seenRefreshIds.insert(row.id).second)
                        continue;
                    if (!removeCollectedRow(row.id, row.cat, row.size, row.key)) {
                        ok = false;
                        break;
                    }
                    if (row.size > 0)
                        removedBytesUnderFolder += row.size;
                }
                for (const QByteArray &subFid : deadSubtrees) {
                    if (!ok)
                        break;
                    treeQ.bindValue(0, vol);
                    treeQ.bindValue(1, subFid);
                    treeQ.bindValue(2, vol);
                    if (!treeQ.exec()) {
                        ok = false;
                        break;
                    }
                    std::vector<DeadRow> rows;
                    while (treeQ.next()) {
                        const auto flags = static_cast<std::uint32_t>(treeQ.value(4).toLongLong());
                        if (flags & core::EntryFlags::Root)
                            continue;
                        const qlonglong rowId = treeQ.value(0).toLongLong();
                        if (!seenRefreshIds.insert(rowId).second)
                            continue;
                        rows.push_back({rowId, treeQ.value(1).toInt(),
                                        treeQ.value(2).toLongLong(), treeQ.value(3).toString()});
                    }
                    treeQ.finish();
                    for (const DeadRow &row : rows) {
                        if (!removeCollectedRow(row.id, row.cat, row.size, row.key)) {
                            ok = false;
                            break;
                        }
                        if (row.cat != static_cast<int>(core::Category::Folder) && row.size > 0)
                            removedBytesUnderFolder += row.size;
                    }
                }
                if (ok && removedBytesUnderFolder > 0) {
                    ok = propagateFolderSizeDelta(db, vol, frFolderFidBytes, -removedBytesUnderFolder,
                                                  &result.touchedCategories);
                }
            }
        }

        // 3. Upserts (inserts and in-place updates). Process folders before files so new parents exist
        //    before their children propagate size deltas up the chain.
        if (ok && !delta.upserts.empty()) {
            QSqlQuery findEntry(db);
            QSqlQuery updateEntry(db);
            ok = findEntry.prepare(QStringLiteral(
                     "SELECT id, parent_fid, name, size, mtime, ctime, cat, flags, key "
                     "FROM entries WHERE vol = ? AND fid = ? LIMIT 1"))
                && updateEntry.prepare(QStringLiteral(
                    "UPDATE entries SET parent_fid = ?, name = ?, skey = ?, size = ?, "
                    "mtime = ?, ctime = ?, cat = ?, flags = ?, key = ? WHERE id = ?"));
            QSqlQuery &ins = d->insertEntry;

            std::vector<std::size_t> upsertOrder(delta.upserts.size());
            for (std::size_t i = 0; i < upsertOrder.size(); ++i)
                upsertOrder[i] = i;
            std::stable_partition(upsertOrder.begin(), upsertOrder.end(), [&](std::size_t i) {
                return delta.upserts[i].category == core::Category::Folder;
            });

            for (const std::size_t uIdx : upsertOrder) {
                if (!ok)
                    break;
                const core::ScanRecord &r = delta.upserts[uIdx];
                const int cat = static_cast<int>(r.category);
                if (cat < 0 || cat >= core::kCategoryCount) {
                    ok = false;
                    break;
                }
                const bool isFolder = (cat == static_cast<int>(core::Category::Folder));
                const QString nameQ = toQString(r.name);
                const QStringView nameView(r.name.data(), static_cast<qsizetype>(r.name.size()));
                const std::string skeyBytes = text::sortKeyBytes(nameView);
                const QByteArray skeyQ(skeyBytes.data(), static_cast<qsizetype>(skeyBytes.size()));
                const QString matchKeyQ = toQString(text::matchKey(nameView));
                const QByteArray fidBytes = toBytes(r.fid);
                const QByteArray parentBytes = toBytes(r.parentFid);

                findEntry.bindValue(0, vol);
                findEntry.bindValue(1, fidBytes);
                if (!findEntry.exec()) {
                    ok = false;
                    break;
                }
                const bool exists = findEntry.next();
                if (exists) {
                    const qlonglong rowId = findEntry.value(0).toLongLong();
                    const QByteArray oldParent = findEntry.value(1).toByteArray();
                    const QString oldName = findEntry.value(2).toString();
                    const qlonglong oldSize = findEntry.value(3).toLongLong();
                    const qlonglong oldMtime = findEntry.value(4).toLongLong();
                    const qlonglong oldCtime = findEntry.value(5).toLongLong();
                    const int oldCat = findEntry.value(6).toInt();
                    const auto oldFlags = static_cast<std::uint32_t>(findEntry.value(7).toLongLong());
                    const QString oldKey = findEntry.value(8).toString();
                    findEntry.finish();

                    const bool oldWasFolder = (oldCat == static_cast<int>(core::Category::Folder));
                    const qlonglong effectiveSize = isFolder
                        ? (oldWasFolder ? oldSize : 0)
                        : std::max<qlonglong>(0, static_cast<qlonglong>(r.size));

                    if (oldParent == parentBytes && oldName == nameQ && oldSize == effectiveSize
                        && oldMtime == r.mtimeMs && oldCtime == r.ctimeMs && oldCat == cat
                        && oldFlags == r.flags) {
                        continue;
                    }
                    if (hasFts && oldKey != matchKeyQ) {
                        ftsDelete.bindValue(0, rowId);
                        ftsDelete.bindValue(1, oldKey);
                        ok = ftsDelete.exec();
                        ftsDelete.finish();
                        if (ok) {
                            ftsInsert.bindValue(0, rowId);
                            ftsInsert.bindValue(1, matchKeyQ);
                            ok = ftsInsert.exec();
                            ftsInsert.finish();
                        }
                    }

                    // If a folder moves across parents, subtract its subtree bytes from old ancestors
                    // before rewriting parent_fid so the old chain does not loop through the new parent.
                    if (ok && isFolder && oldWasFolder && oldParent != parentBytes && oldSize > 0) {
                        ok = propagateFolderSizeDelta(db, vol, oldParent, -oldSize,
                                                      &result.touchedCategories);
                    }

                    if (ok) {
                        updateEntry.bindValue(0, parentBytes);
                        updateEntry.bindValue(1, nameQ);
                        updateEntry.bindValue(2, skeyQ);
                        updateEntry.bindValue(3, effectiveSize);
                        updateEntry.bindValue(4, static_cast<qlonglong>(r.mtimeMs));
                        updateEntry.bindValue(5, static_cast<qlonglong>(r.ctimeMs));
                        updateEntry.bindValue(6, cat);
                        updateEntry.bindValue(7, static_cast<qlonglong>(r.flags));
                        updateEntry.bindValue(8, matchKeyQ);
                        updateEntry.bindValue(9, rowId);
                        ok = updateEntry.exec();
                        updateEntry.finish();
                    }

                    if (ok) {
                        if (isFolder && oldWasFolder) {
                            if (oldParent != parentBytes && oldSize > 0) {
                                ok = propagateFolderSizeDelta(db, vol, parentBytes, oldSize,
                                                              &result.touchedCategories);
                            }
                        } else if (!isFolder && !oldWasFolder) {
                            if (oldParent == parentBytes) {
                                ok = propagateFolderSizeDelta(db, vol, parentBytes,
                                                              effectiveSize - oldSize,
                                                              &result.touchedCategories);
                            } else {
                                ok = propagateFolderSizeDelta(db, vol, oldParent, -oldSize,
                                                              &result.touchedCategories)
                                    && propagateFolderSizeDelta(db, vol, parentBytes, effectiveSize,
                                                                &result.touchedCategories);
                            }
                        } else if (!isFolder && oldWasFolder) {
                            ok = propagateFolderSizeDelta(db, vol, parentBytes, effectiveSize,
                                                          &result.touchedCategories);
                        } else if (isFolder && !oldWasFolder) {
                            ok = propagateFolderSizeDelta(db, vol, oldParent, -oldSize,
                                                          &result.touchedCategories);
                        }
                    }

                    if (ok) {
                        if (oldCat == cat) {
                            if (!isFolder)
                                deltaBytes[static_cast<std::size_t>(cat)] += (effectiveSize - oldSize);
                        } else {
                            if (oldCat >= 0 && oldCat < core::kCategoryCount) {
                                --deltaN[static_cast<std::size_t>(oldCat)];
                                if (!oldWasFolder)
                                    deltaBytes[static_cast<std::size_t>(oldCat)] -= oldSize;
                                result.touchedCategories |= (std::uint32_t{1} << oldCat);
                            }
                            ++deltaN[static_cast<std::size_t>(cat)];
                            if (!isFolder)
                                deltaBytes[static_cast<std::size_t>(cat)] += effectiveSize;
                        }
                        result.touchedCategories |= (std::uint32_t{1} << cat);
                        ++result.upserted;
                    }
                } else {
                    findEntry.finish();
                    const qlonglong insertSize = isFolder
                        ? 0
                        : std::max<qlonglong>(0, static_cast<qlonglong>(r.size));
                    ins.bindValue(0, vol);
                    ins.bindValue(1, fidBytes);
                    ins.bindValue(2, parentBytes);
                    ins.bindValue(3, nameQ);
                    ins.bindValue(4, skeyQ);
                    ins.bindValue(5, insertSize);
                    ins.bindValue(6, static_cast<qlonglong>(r.mtimeMs));
                    ins.bindValue(7, static_cast<qlonglong>(r.ctimeMs));
                    ins.bindValue(8, cat);
                    ins.bindValue(9, static_cast<qlonglong>(r.flags));
                    ins.bindValue(10, matchKeyQ);
                    ok = ins.exec();
                    const qlonglong newId = ok ? ins.lastInsertId().toLongLong() : 0;
                    ins.finish();
                    if (ok && hasFts) {
                        ftsInsert.bindValue(0, newId);
                        ftsInsert.bindValue(1, matchKeyQ);
                        ok = ftsInsert.exec();
                        ftsInsert.finish();
                    }
                    if (ok && !isFolder && insertSize > 0) {
                        ok = propagateFolderSizeDelta(db, vol, parentBytes, insertSize,
                                                      &result.touchedCategories);
                    }
                    if (ok) {
                        ++deltaN[static_cast<std::size_t>(cat)];
                        if (!isFolder)
                            deltaBytes[static_cast<std::size_t>(cat)] += insertSize;
                        result.touchedCategories |= (std::uint32_t{1} << cat);
                        ++result.upserted;
                    }
                }
            }
        }

        // 4. Apply net counts deltas with floor clamping at 0.
        if (ok) {
            QSqlQuery updateCount(db);
            QSqlQuery insertCount(db);
            ok = updateCount.prepare(QStringLiteral(
                     "UPDATE counts SET n = MAX(0, n + ?), bytes = MAX(0, bytes + ?) "
                     "WHERE vol = ? AND cat = ?"))
                && insertCount.prepare(
                    QStringLiteral("INSERT INTO counts(vol, cat, n, bytes) VALUES(?, ?, ?, ?)"));
            for (std::size_t cat = 0; ok && cat < deltaN.size(); ++cat) {
                if (deltaN[cat] == 0 && deltaBytes[cat] == 0)
                    continue;
                updateCount.bindValue(0, deltaN[cat]);
                updateCount.bindValue(1, deltaBytes[cat]);
                updateCount.bindValue(2, vol);
                updateCount.bindValue(3, static_cast<int>(cat));
                ok = updateCount.exec();
                const int affected = ok ? updateCount.numRowsAffected() : 0;
                updateCount.finish();
                if (ok && affected == 0 && deltaN[cat] > 0) {
                    insertCount.bindValue(0, vol);
                    insertCount.bindValue(1, static_cast<int>(cat));
                    insertCount.bindValue(2, deltaN[cat]);
                    insertCount.bindValue(3, std::max<qlonglong>(0, deltaBytes[cat]));
                    ok = insertCount.exec();
                    insertCount.finish();
                }
            }
        }

        // 5. Persist updated journal anchor in the same transaction.
        if (ok && delta.newAnchor) {
            QSqlQuery aq(db);
            ok = aq.prepare(QStringLiteral("UPDATE volumes SET journal_id = ?, last_usn = ? WHERE id = ?"));
            aq.addBindValue(static_cast<qlonglong>(delta.newAnchor->journalId));
            aq.addBindValue(static_cast<qlonglong>(delta.newAnchor->lastUsn));
            aq.addBindValue(vol);
            ok = ok && aq.exec();
        }

        if (!ok || !db.commit()) {
            db.rollback();
            return {};
        }
        result.ok = true;
        return result;
    } catch (...) {
        db.rollback();
        return {};
    }
}

} // namespace accio::index
