#include "Connection.h"

#include "ScanTuning.h"

#include <QSqlQuery>

#include <atomic>

namespace accio::index::detail {

namespace {
std::atomic<int> g_connectionCounter{0};
}

Connection::~Connection()
{
    if (m_name.isEmpty())
        return;
    // Every QSqlQuery of the owner is gone already; drop our handle before removing the name.
    m_db = QSqlDatabase();
    QSqlDatabase::removeDatabase(m_name);
}

bool Connection::open(const QString &file, bool readOnly)
{
    m_name = QStringLiteral("accio_index_%1").arg(g_connectionCounter.fetch_add(1));
    m_db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_name);
    m_db.setDatabaseName(file);
    if (readOnly)
        m_db.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
    if (!m_db.open())
        return false;
    // Page cache: 16 MB for the writer (D44), more for readers (see ScanTuning.h); the busy timeout lets a
    // reader wait for a short writer lock.
    const int cacheKib = readOnly ? kReaderCacheKib : kNormalCacheKib;
    return exec(QStringLiteral("PRAGMA synchronous=NORMAL"))
        && exec(QStringLiteral("PRAGMA cache_size=-%1").arg(cacheKib))
        && exec(QStringLiteral("PRAGMA foreign_keys=OFF")) && exec(QStringLiteral("PRAGMA busy_timeout=5000"));
}

bool Connection::enableWal()
{
    QSqlQuery q(m_db);
    return q.exec(QStringLiteral("PRAGMA journal_mode=WAL")) && q.next()
        && q.value(0).toString().compare(QLatin1String("wal"), Qt::CaseInsensitive) == 0;
}

bool Connection::exec(const QString &sql)
{
    QSqlQuery q(m_db);
    return q.exec(sql);
}

} // namespace accio::index::detail
