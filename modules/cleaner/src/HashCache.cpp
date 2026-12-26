#include "HashCache.h"

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMetaType>
#include <QSqlError>
#include <QVariant>

#include <atomic>
#include <chrono>
#include <cstring>

namespace accio::cleaner {
namespace {

constexpr char kSchemaVersion[] = "1";
constexpr char kHashAlgo[] = "xxh3_128_v1";
constexpr std::int64_t kMaxCachedRows = 500000;
constexpr qsizetype kDigestBytes = 16;

std::atomic<std::uint64_t> gNextConnectionId{1};

QString toQString(const std::u16string &text)
{
    return QString::fromUtf16(text.data(), static_cast<qsizetype>(text.size()));
}

std::int64_t currentEpochMs() noexcept
{
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
}

bool isMemoryPath(const QString &qpath)
{
    return qpath == QLatin1String(":memory:");
}

void removeDatabaseFiles(const QString &qpath)
{
    if (isMemoryPath(qpath) || qpath.isEmpty())
        return;
    QFile::remove(qpath);
    QFile::remove(qpath + QStringLiteral("-wal"));
    QFile::remove(qpath + QStringLiteral("-shm"));
}

bool execPragmas(QSqlDatabase &db)
{
    QSqlQuery query(db);
    if (!query.exec(QStringLiteral("PRAGMA busy_timeout=5000")))
        return false;
    if (!query.exec(QStringLiteral("PRAGMA journal_mode=WAL")))
        return false;
    if (!query.exec(QStringLiteral("PRAGMA synchronous=NORMAL")))
        return false;
    return true;
}

std::optional<Digest128> decodeDigest(const QVariant &value)
{
    if (value.isNull())
        return std::nullopt;
    const QByteArray bytes = value.toByteArray();
    if (bytes.size() != kDigestBytes)
        return std::nullopt;
    Digest128 digest{};
    std::memcpy(digest.data(), bytes.constData(), static_cast<std::size_t>(kDigestBytes));
    return digest;
}

QVariant encodeOptionalDigest(const std::optional<Digest128> &digest)
{
    if (!digest)
        return QVariant(QMetaType(QMetaType::QByteArray));
    return QByteArray(reinterpret_cast<const char *>(digest->data()), kDigestBytes);
}

QByteArray encodeFileId(const core::FileId &fid)
{
    return QByteArray(reinterpret_cast<const char *>(fid.bytes.data()), kDigestBytes);
}

} // namespace

HashCache::~HashCache()
{
    close();
}

bool HashCache::open(const std::u16string &path)
{
    close();
    if (path.empty())
        return false;

    const QString qpath = toQString(path);
    if (!isMemoryPath(qpath)) {
        const QString parentDir = QFileInfo(qpath).absolutePath();
        if (!parentDir.isEmpty() && !QDir(parentDir).exists())
            QDir().mkpath(parentDir);
    }

    bool needsReset = false;
    if (tryOpenInternal(qpath, needsReset)) {
        m_open = true;
        return true;
    }

    close();
    if (!needsReset || isMemoryPath(qpath))
        return false;

    removeDatabaseFiles(qpath);

    bool retryReset = false;
    if (tryOpenInternal(qpath, retryReset)) {
        m_open = true;
        return true;
    }

    close();
    return false;
}

void HashCache::close()
{
    m_open = false;
    m_lookupQuery.reset();

    if (!m_connectionName.isEmpty()) {
        if (m_db.isOpen())
            m_db.close();
        m_db = QSqlDatabase();
        QSqlDatabase::removeDatabase(m_connectionName);
        m_connectionName.clear();
    } else {
        m_db = QSqlDatabase();
    }
}

bool HashCache::tryOpenInternal(const QString &qpath, bool &needsReset)
{
    needsReset = false;

    const bool existed =
        !isMemoryPath(qpath) && QFileInfo::exists(qpath) && QFileInfo(qpath).size() > 0;

    const std::uint64_t connNum = gNextConnectionId.fetch_add(1, std::memory_order_relaxed);
    m_connectionName = QStringLiteral("accio_hashes_%1").arg(connNum);
    m_db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connectionName);
    m_db.setDatabaseName(qpath);

    if (!m_db.open())
        return false;

    if (!execPragmas(m_db)) {
        needsReset = true;
        return false;
    }

    if (existed) {
        if (!validateExistingSchema()) {
            needsReset = true;
            return false;
        }
    } else {
        if (!initFreshSchema()) {
            needsReset = true;
            return false;
        }
    }

    if (!prepareLookupQuery()) {
        needsReset = true;
        return false;
    }

    return true;
}

bool HashCache::initFreshSchema()
{
    QSqlQuery query(m_db);
    if (!query.exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS meta(key TEXT PRIMARY KEY, value TEXT NOT NULL) "
            "WITHOUT ROWID"))) {
        return false;
    }
    if (!query.exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS file_hashes("
            "vol INTEGER NOT NULL,"
            "fid BLOB NOT NULL,"
            "size INTEGER NOT NULL,"
            "mtime_ms INTEGER NOT NULL,"
            "fast_hash BLOB,"
            "full_hash BLOB,"
            "last_used INTEGER NOT NULL,"
            "PRIMARY KEY(vol, fid)"
            ") WITHOUT ROWID"))) {
        return false;
    }
    if (!query.exec(QStringLiteral(
            "CREATE INDEX IF NOT EXISTS file_hashes_last_used ON file_hashes(last_used)"))) {
        return false;
    }

    if (!m_db.transaction())
        return false;

    QSqlQuery metaInsert(m_db);
    if (!metaInsert.prepare(
            QStringLiteral("INSERT OR REPLACE INTO meta(key, value) VALUES(?, ?)"))) {
        m_db.rollback();
        return false;
    }

    metaInsert.addBindValue(QStringLiteral("version"));
    metaInsert.addBindValue(QString::fromLatin1(kSchemaVersion));
    if (!metaInsert.exec()) {
        m_db.rollback();
        return false;
    }
    metaInsert.finish();

    metaInsert.bindValue(0, QStringLiteral("algo"));
    metaInsert.bindValue(1, QString::fromLatin1(kHashAlgo));
    if (!metaInsert.exec()) {
        m_db.rollback();
        return false;
    }
    metaInsert.finish();

    return m_db.commit();
}

bool HashCache::validateExistingSchema()
{
    QSqlQuery query(m_db);
    if (!query.exec(QStringLiteral("SELECT key, value FROM meta")))
        return false;

    bool versionOk = false;
    bool algoOk = false;
    while (query.next()) {
        const QString key = query.value(0).toString();
        const QString value = query.value(1).toString();
        if (key == QLatin1String("version"))
            versionOk = (value == QLatin1String(kSchemaVersion));
        else if (key == QLatin1String("algo"))
            algoOk = (value == QLatin1String(kHashAlgo));
    }
    query.finish();

    if (!versionOk || !algoOk)
        return false;

    // Ensure expected columns exist on file_hashes before accepting the existing DB.
    QSqlQuery probe(m_db);
    if (!probe.prepare(QStringLiteral(
            "SELECT size, mtime_ms, fast_hash, full_hash FROM file_hashes LIMIT 0"))) {
        return false;
    }
    if (!probe.exec())
        return false;
    probe.finish();
    return true;
}

bool HashCache::prepareLookupQuery()
{
    auto query = std::make_unique<QSqlQuery>(m_db);
    if (!query->prepare(QStringLiteral(
            "SELECT size, mtime_ms, fast_hash, full_hash "
            "FROM file_hashes WHERE vol = ? AND fid = ?"))) {
        return false;
    }
    m_lookupQuery = std::move(query);
    return true;
}

bool HashCache::lookup(core::VolumeId vol, const core::FileId &fid, std::int64_t size,
                       std::int64_t mtimeMs, CachedHashes &out)
{
    out = {};
    if (!m_open || !m_lookupQuery || fid.isNull())
        return false;

    m_lookupQuery->bindValue(0, vol);
    m_lookupQuery->bindValue(1, encodeFileId(fid));

    if (!m_lookupQuery->exec()) {
        m_lookupQuery->finish();
        return false;
    }

    bool hit = false;
    if (m_lookupQuery->next()) {
        const std::int64_t storedSize = m_lookupQuery->value(0).toLongLong();
        const std::int64_t storedMtime = m_lookupQuery->value(1).toLongLong();
        if (storedSize == size && storedMtime == mtimeMs) {
            out.fastHash = decodeDigest(m_lookupQuery->value(2));
            out.fullHash = decodeDigest(m_lookupQuery->value(3));
            hit = out.fastHash.has_value() || out.fullHash.has_value();
        }
    }

    m_lookupQuery->finish();
    return hit;
}

void HashCache::upsertBatch(std::span<const CacheWriteEntry> entries)
{
    if (!m_open || entries.empty())
        return;

    if (!m_db.transaction())
        return;

    QSqlQuery query(m_db);
    if (!query.prepare(QStringLiteral(
            "INSERT INTO file_hashes(vol, fid, size, mtime_ms, fast_hash, full_hash, last_used) "
            "VALUES(?, ?, ?, ?, ?, ?, ?) "
            "ON CONFLICT(vol, fid) DO UPDATE SET "
            "fast_hash = CASE "
            "WHEN file_hashes.size = excluded.size AND file_hashes.mtime_ms = excluded.mtime_ms "
            "THEN COALESCE(excluded.fast_hash, file_hashes.fast_hash) "
            "ELSE excluded.fast_hash END, "
            "full_hash = CASE "
            "WHEN file_hashes.size = excluded.size AND file_hashes.mtime_ms = excluded.mtime_ms "
            "THEN COALESCE(excluded.full_hash, file_hashes.full_hash) "
            "ELSE excluded.full_hash END, "
            "size = excluded.size, "
            "mtime_ms = excluded.mtime_ms, "
            "last_used = excluded.last_used"))) {
        m_db.rollback();
        return;
    }

    const std::int64_t nowMs = currentEpochMs();
    bool wroteAny = false;

    for (const CacheWriteEntry &entry : entries) {
        if (entry.fid.isNull() || (!entry.fastHash && !entry.fullHash))
            continue;

        query.bindValue(0, entry.vol);
        query.bindValue(1, encodeFileId(entry.fid));
        query.bindValue(2, static_cast<qlonglong>(entry.size));
        query.bindValue(3, static_cast<qlonglong>(entry.mtimeMs));
        query.bindValue(4, encodeOptionalDigest(entry.fastHash));
        query.bindValue(5, encodeOptionalDigest(entry.fullHash));
        query.bindValue(6, static_cast<qlonglong>(nowMs));

        if (!query.exec()) {
            query.finish();
            m_db.rollback();
            return;
        }
        query.finish();
        wroteAny = true;
    }

    if (wroteAny) {
        QSqlQuery countQuery(m_db);
        if (countQuery.exec(QStringLiteral("SELECT COUNT(*) FROM file_hashes"))
            && countQuery.next()) {
            const std::int64_t totalRows = countQuery.value(0).toLongLong();
            countQuery.finish();
            if (totalRows > kMaxCachedRows) {
                const std::int64_t toDelete = totalRows - kMaxCachedRows;
                QSqlQuery pruneQuery(m_db);
                if (pruneQuery.prepare(QStringLiteral(
                        "DELETE FROM file_hashes WHERE (vol, fid) IN ("
                        "SELECT vol, fid FROM file_hashes ORDER BY last_used ASC LIMIT ?)"))) {
                    pruneQuery.bindValue(0, static_cast<qlonglong>(toDelete));
                    pruneQuery.exec();
                    pruneQuery.finish();
                }
            }
        }
    }

    if (!m_db.commit())
        m_db.rollback();
}

} // namespace accio::cleaner
