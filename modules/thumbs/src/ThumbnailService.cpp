#include "accio/thumbs/ThumbnailService.h"

#include <QBuffer>
#include <QByteArray>
#include <QCryptographicHash>
#include <QFile>
#include <QImageReader>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QVariant>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace accio::thumbs {

namespace {

constexpr int kMinEdge = 16;
constexpr int kMaxEdge = 1024;
constexpr int kFormatVersion = 1;
constexpr std::int64_t kMinMemoryBytes = 1024 * 1024;
constexpr int kJpegQuality = 80;
constexpr int kAllocationLimitMb = 256;
constexpr int kEvictBatch = 32;

std::atomic<int> g_connectionCounter{0};

int clampEdge(int edge)
{
    return std::clamp(edge, kMinEdge, kMaxEdge);
}

// Same path, mtime, size and edge give the same key (D48-D51). Binary SHA-1, kept as std::string for hashing.
std::string makeKey(const ThumbRequest &request, int edge)
{
    QByteArray data = request.path.toCaseFolded().toUtf8();
    data.append('\0');
    data.append(QByteArray::number(static_cast<qlonglong>(request.mtimeMs)));
    data.append('|');
    data.append(QByteArray::number(static_cast<qlonglong>(request.size)));
    data.append('|');
    data.append(QByteArray::number(edge));
    const QByteArray digest = QCryptographicHash::hash(data, QCryptographicHash::Sha1);
    return std::string(digest.constData(), static_cast<std::size_t>(digest.size()));
}

QByteArray keyBlob(const std::string &key)
{
    return QByteArray(key.data(), static_cast<qsizetype>(key.size()));
}

// Fits the size in edge x edge, keeps the aspect ratio, never enlarges, at least 1 pixel per side.
QSize fitSize(const QSize &source, int edge)
{
    const std::int64_t w = source.width();
    const std::int64_t h = source.height();
    if (w <= edge && h <= edge)
        return source;
    const std::int64_t longSide = std::max(w, h);
    const auto scaled = [&](std::int64_t side) {
        return static_cast<int>(std::max<std::int64_t>(1, (side * edge + longSide / 2) / longSide));
    };
    return w >= h ? QSize(edge, scaled(h)) : QSize(scaled(w), edge);
}

QImage normalizeFormat(QImage image)
{
    const auto wanted = image.hasAlphaChannel() ? QImage::Format_ARGB32_Premultiplied : QImage::Format_RGB32;
    if (image.format() != wanted)
        image = image.convertToFormat(wanted);
    return image;
}

// The JPEG decoder of Qt turns a cut-off file into a grey-filled picture and only logs a warning.
// A complete JPEG has an end marker (FF D9) near its end; inside the coded data FF is always
// followed by 00 or a restart marker, so the marker cannot appear there by chance.
// Files that are not JPEG pass. Known gap: a very small cut-off file whose EXIF thumbnail ends in the window.
bool jpegIsComplete(QFile &file)
{
    constexpr qint64 kWindow = 64 * 1024;
    const QByteArray start = file.read(2);
    const bool isJpeg = start.size() == 2 && static_cast<uchar>(start[0]) == 0xFF && static_cast<uchar>(start[1]) == 0xD8;
    bool complete = true;
    if (isJpeg) {
        const qint64 from = std::max<qint64>(2, file.size() - kWindow);
        complete = file.seek(from) && file.readAll().contains("\xFF\xD9");
    }
    return file.seek(0) && complete;
}

// Reads the file read-only. Anything unusual gives a null image.
QImage decodeFile(const QString &path, int edge, std::int64_t maxPixels)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    if (!jpegIsComplete(file))
        return {};
    QImageReader reader(&file);
    reader.setAutoTransform(true);
    const QSize size = reader.size();
    if (!size.isValid() || size.isEmpty())
        return {};
    if (static_cast<std::int64_t>(size.width()) * size.height() > maxPixels)
        return {};

    // size() and the scaled size both use the stored orientation and the rotation comes after the
    // scaling; a rotated result still fits in the same square box (measured with a test JPEG).
    const QSize target = fitSize(size, edge);
    if (target != size)
        reader.setScaledSize(target);

    QImage image = reader.read();
    if (image.isNull())
        return {};
    // Some formats ignore the scaled size; finish the job here.
    const QSize wanted = fitSize(image.size(), edge);
    if (wanted != image.size())
        image = image.scaled(wanted, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    return normalizeFormat(std::move(image));
}

// One SQLite connection. A Qt connection may only be used by the thread that made it, so every
// worker owns one and the constructing thread uses a short-lived one for the setup.
class Connection
{
public:
    Connection() = default;
    Connection(const Connection &) = delete;
    Connection &operator=(const Connection &) = delete;
    ~Connection() { close(); }

    bool open(const QString &file)
    {
        m_name = QStringLiteral("accio_thumbs_%1").arg(g_connectionCounter.fetch_add(1));
        m_db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_name);
        m_db.setDatabaseName(file);
        if (!m_db.open())
            return false;
        if (!exec(QStringLiteral("PRAGMA busy_timeout=5000")))
            return false;
        {
            QSqlQuery q(m_db);
            if (!q.exec(QStringLiteral("PRAGMA journal_mode=WAL")) || !q.next()
                || q.value(0).toString().compare(QLatin1String("wal"), Qt::CaseInsensitive) != 0)
                return false;
        }
        return exec(QStringLiteral("PRAGMA synchronous=NORMAL"));
    }

    void close()
    {
        if (m_name.isEmpty())
            return;
        // Every QSqlQuery is gone already; drop our handle before the name is removed.
        m_db = QSqlDatabase();
        QSqlDatabase::removeDatabase(m_name);
        m_name.clear();
    }

    QSqlDatabase &db() { return m_db; }

    bool exec(const QString &sql)
    {
        QSqlQuery q(m_db);
        return q.exec(sql);
    }

private:
    QSqlDatabase m_db;
    QString m_name;
};

struct SchemaInfo {
    std::int64_t bytes = 0;
    std::int64_t maxLastUsed = 0;
};

// Checks the file or creates the tables. False: the file is not a usable cache of this version.
bool prepareSchema(Connection &c, SchemaInfo &info)
{
    int objects = 0;
    {
        QSqlQuery q(c.db());
        if (!q.exec(QStringLiteral("SELECT COUNT(*) FROM sqlite_master")) || !q.next())
            return false;
        objects = q.value(0).toInt();
    }
    if (objects > 0) {
        QSqlQuery q(c.db());
        if (!q.exec(QStringLiteral("SELECT value FROM meta WHERE key='version'")) || !q.next()
            || q.value(0).toInt() != kFormatVersion)
            return false;
    }
    const bool created = c.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS meta(key TEXT PRIMARY KEY, value TEXT)"))
        && c.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS thumbs(key BLOB PRIMARY KEY, w INTEGER, h INTEGER, "
                                 "format TEXT, data BLOB, bytes INTEGER, last_used INTEGER) WITHOUT ROWID"))
        && c.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS thumbs_last_used ON thumbs(last_used)"))
        && c.exec(QStringLiteral("INSERT OR IGNORE INTO meta(key, value) VALUES('version', '%1')").arg(kFormatVersion));
    if (!created)
        return false;
    QSqlQuery q(c.db());
    if (!q.exec(QStringLiteral("SELECT COALESCE(SUM(bytes), 0), COALESCE(MAX(last_used), 0) FROM thumbs")) || !q.next())
        return false;
    info.bytes = q.value(0).toLongLong();
    info.maxLastUsed = q.value(1).toLongLong();
    return true;
}

} // namespace

struct ThumbnailService::Impl {
    struct Waiter {
        std::uint64_t ticket;
        Callback callback;
    };
    struct Job {
        std::string key;
        ThumbRequest request;
        std::vector<Waiter> waiters;
        bool running = false;
        std::list<std::shared_ptr<Job>>::iterator position;
    };
    struct MemoryEntry {
        std::string key;
        QImage image;
    };

    explicit Impl(Options o)
        : options(std::move(o))
    {
        options.threads = std::clamp(options.threads, 1, 8);
        options.memoryLimitBytes = std::max(options.memoryLimitBytes, kMinMemoryBytes);
        QImageReader::setAllocationLimit(kAllocationLimitMb);
        setupDisk();
        for (int i = 0; i < options.threads; ++i) {
            try {
                workers.emplace_back([this] { workerMain(); });
            } catch (...) {
                break;
            }
        }
    }

    ~Impl()
    {
        {
            std::lock_guard lock(m);
            stopping = true;
            // Waiting requests are dropped; a running job keeps its entry until it finishes.
            for (auto it = jobs.begin(); it != jobs.end();) {
                if (it->second->running)
                    ++it;
                else
                    it = jobs.erase(it);
            }
            waiting.clear();
            tickets.clear();
        }
        workAvailable.notify_all();
        for (auto &t : workers)
            t.join();
    }

    // ---- saved cache -------------------------------------------------------------------------

    bool openAndPrepare(SchemaInfo &info)
    {
        Connection c;
        return c.open(options.cacheFile) && prepareSchema(c, info);
    }

    void removeCacheFiles()
    {
        QFile::remove(options.cacheFile);
        QFile::remove(options.cacheFile + QLatin1String("-wal"));
        QFile::remove(options.cacheFile + QLatin1String("-shm"));
    }

    void setupDisk()
    {
        if (options.cacheFile.isEmpty())
            return;
        SchemaInfo info;
        if (!openAndPrepare(info)) {
            // It is only a cache: start again with a new file.
            removeCacheFiles();
            info = {};
            if (!openAndPrepare(info))
                return;
        }
        diskEnabled = true;
        diskBytes = info.bytes;
        lastUsedCounter = info.maxLastUsed;
    }

    bool diskRead(Connection &c, const std::string &key, QImage &out)
    {
        QByteArray format;
        QByteArray data;
        {
            QSqlQuery q(c.db());
            if (!q.prepare(QStringLiteral("SELECT format, data FROM thumbs WHERE key=?")))
                return false;
            q.addBindValue(keyBlob(key));
            if (!q.exec() || !q.next())
                return false;
            format = q.value(0).toString().toLatin1();
            data = q.value(1).toByteArray();
        }
        QImage image;
        if (!image.loadFromData(data, format.constData()) || image.isNull())
            return false;
        out = normalizeFormat(std::move(image));
        touch(c, key);
        return true;
    }

    // Marks a row as used now; one write per hit.
    void touch(Connection &c, const std::string &key)
    {
        std::lock_guard writeLock(writeMutex);
        QSqlQuery q(c.db());
        if (!q.prepare(QStringLiteral("UPDATE thumbs SET last_used=? WHERE key=?")))
            return;
        q.addBindValue(static_cast<qlonglong>(++lastUsedCounter));
        q.addBindValue(keyBlob(key));
        q.exec();
    }

    void diskWrite(Connection &c, const std::string &key, const QImage &image)
    {
        const bool alpha = image.hasAlphaChannel();
        QByteArray data;
        {
            QBuffer buffer(&data);
            buffer.open(QIODevice::WriteOnly);
            if (!image.save(&buffer, alpha ? "PNG" : "JPEG", alpha ? -1 : kJpegQuality))
                return;
        }
        const std::int64_t bytes = data.size();
        if (bytes > options.diskLimitBytes)
            return;

        std::lock_guard writeLock(writeMutex);
        QSqlDatabase &db = c.db();
        if (!db.transaction())
            return;
        std::int64_t oldBytes = 0;
        bool ok = true;
        {
            QSqlQuery q(db);
            ok = q.prepare(QStringLiteral("SELECT bytes FROM thumbs WHERE key=?"));
            if (ok) {
                q.addBindValue(keyBlob(key));
                ok = q.exec();
                if (ok && q.next())
                    oldBytes = q.value(0).toLongLong();
            }
        }
        if (ok) {
            QSqlQuery q(db);
            ok = q.prepare(QStringLiteral("INSERT OR REPLACE INTO thumbs(key, w, h, format, data, bytes, last_used) "
                                          "VALUES(?, ?, ?, ?, ?, ?, ?)"));
            if (ok) {
                q.addBindValue(keyBlob(key));
                q.addBindValue(image.width());
                q.addBindValue(image.height());
                q.addBindValue(QString::fromLatin1(alpha ? "PNG" : "JPEG"));
                q.addBindValue(data);
                q.addBindValue(static_cast<qlonglong>(bytes));
                q.addBindValue(static_cast<qlonglong>(++lastUsedCounter));
                ok = q.exec();
            }
        }
        if (!ok || !db.commit()) {
            db.rollback();
            return;
        }
        {
            std::lock_guard lock(m);
            diskBytes += bytes - oldBytes;
        }
        evictIfNeeded(c);
    }

    // Caller holds writeMutex. Deletes the least recently used rows down to 90% of the limit.
    void evictIfNeeded(Connection &c)
    {
        const std::int64_t target = options.diskLimitBytes / 10 * 9;
        {
            std::lock_guard lock(m);
            if (diskBytes <= options.diskLimitBytes)
                return;
        }
        for (;;) {
            {
                std::lock_guard lock(m);
                if (diskBytes <= target)
                    return;
            }
            std::vector<std::pair<QByteArray, std::int64_t>> victims;
            {
                QSqlQuery q(c.db());
                q.prepare(QStringLiteral("SELECT key, bytes FROM thumbs ORDER BY last_used ASC LIMIT %1").arg(kEvictBatch));
                if (!q.exec())
                    return;
                while (q.next())
                    victims.emplace_back(q.value(0).toByteArray(), q.value(1).toLongLong());
            }
            if (victims.empty() || !c.db().transaction())
                return;
            std::int64_t freed = 0;
            bool ok = true;
            for (const auto &[victimKey, victimBytes] : victims) {
                QSqlQuery q(c.db());
                ok = q.prepare(QStringLiteral("DELETE FROM thumbs WHERE key=?"));
                if (ok) {
                    q.addBindValue(victimKey);
                    ok = q.exec();
                }
                if (!ok)
                    break;
                freed += victimBytes;
                {
                    std::lock_guard lock(m);
                    if (diskBytes - freed <= target)
                        break;
                }
            }
            if (!ok || !c.db().commit()) {
                c.db().rollback();
                return;
            }
            std::lock_guard lock(m);
            diskBytes -= freed;
        }
    }

    // ---- memory cache (caller holds m) -------------------------------------------------------

    QImage memoryFind(const std::string &key)
    {
        const auto it = memoryIndex.find(key);
        if (it == memoryIndex.end())
            return {};
        memoryList.splice(memoryList.begin(), memoryList, it->second);
        ++memoryHits;
        return it->second->image;
    }

    void memoryPut(const std::string &key, const QImage &image)
    {
        const std::int64_t bytes = image.sizeInBytes();
        if (bytes > options.memoryLimitBytes)
            return;
        if (const auto it = memoryIndex.find(key); it != memoryIndex.end()) {
            memoryBytes -= it->second->image.sizeInBytes();
            memoryList.erase(it->second);
            memoryIndex.erase(it);
        }
        memoryList.push_front({key, image});
        memoryIndex[key] = memoryList.begin();
        memoryBytes += bytes;
        while (memoryBytes > options.memoryLimitBytes && !memoryList.empty()) {
            const auto &last = memoryList.back();
            memoryBytes -= last.image.sizeInBytes();
            memoryIndex.erase(last.key);
            memoryList.pop_back();
        }
    }

    // ---- request flow ------------------------------------------------------------------------

    QImage produce(Connection *c, const Job &job)
    {
        {
            std::lock_guard lock(m);
            if (QImage hit = memoryFind(job.key); !hit.isNull())
                return hit;
        }
        QImage image;
        if (c != nullptr && diskRead(*c, job.key, image)) {
            std::lock_guard lock(m);
            memoryPut(job.key, image);
            ++diskHits;
            return image;
        }
        image = decodeFile(job.request.path, job.request.edge, options.maxPixels);
        if (image.isNull()) {
            std::lock_guard lock(m);
            ++failed;
            return {};
        }
        {
            std::lock_guard lock(m);
            memoryPut(job.key, image);
            ++decoded;
        }
        if (c != nullptr)
            diskWrite(*c, job.key, image);
        return image;
    }

    QImage safeProduce(Connection *c, const Job &job)
    {
        try {
            return produce(c, job);
        } catch (...) {
            std::lock_guard lock(m);
            ++failed;
            return {};
        }
    }

    void workerMain()
    {
        Connection connection;
        Connection *c = nullptr;
        if (diskEnabled && connection.open(options.cacheFile))
            c = &connection;

        std::unique_lock lock(m);
        for (;;) {
            workAvailable.wait(lock, [this] { return stopping || !waiting.empty(); });
            if (stopping)
                break;
            const std::shared_ptr<Job> job = waiting.back();
            waiting.pop_back();
            job->running = true;
            for (const Waiter &w : job->waiters)
                tickets.erase(w.ticket);
            ++busy;
            lock.unlock();

            const QImage image = safeProduce(c, *job);

            lock.lock();
            std::vector<Waiter> waiters = std::move(job->waiters);
            job->waiters.clear();
            if (const auto it = jobs.find(job->key); it != jobs.end() && it->second == job)
                jobs.erase(it);
            lock.unlock();

            for (const Waiter &w : waiters) {
                try {
                    if (w.callback)
                        w.callback(image);
                } catch (...) {
                    // A failing callback must not stop the worker.
                }
            }

            lock.lock();
            --busy;
            if (waiting.empty() && busy == 0)
                idle.notify_all();
        }
    }

    Options options;
    bool diskEnabled = false;

    std::mutex m;
    std::condition_variable workAvailable;
    std::condition_variable idle;
    bool stopping = false;
    int busy = 0;
    std::atomic<std::uint64_t> nextTicket{0};
    std::list<std::shared_ptr<Job>> waiting; // newest at the back
    std::unordered_map<std::string, std::shared_ptr<Job>> jobs; // waiting and running, by key
    std::unordered_map<std::uint64_t, std::shared_ptr<Job>> tickets; // waiting only

    std::list<MemoryEntry> memoryList; // most recently used at the front
    std::unordered_map<std::string, std::list<MemoryEntry>::iterator> memoryIndex;
    std::int64_t memoryBytes = 0;
    std::int64_t diskBytes = 0;
    std::int64_t decoded = 0;
    std::int64_t diskHits = 0;
    std::int64_t memoryHits = 0;
    std::int64_t failed = 0;

    std::mutex writeMutex; // one writer of the saved cache at a time; also guards lastUsedCounter
    std::int64_t lastUsedCounter = 0;

    std::vector<std::thread> workers;
};

ThumbnailService::ThumbnailService(Options options)
    : d(std::make_unique<Impl>(std::move(options)))
{
}

ThumbnailService::~ThumbnailService() = default;

QImage ThumbnailService::cached(const ThumbRequest &request)
{
    const std::string key = makeKey(request, clampEdge(request.edge));
    std::lock_guard lock(d->m);
    return d->memoryFind(key);
}

std::uint64_t ThumbnailService::request(const ThumbRequest &request, Callback callback)
{
    ThumbRequest clamped = request;
    clamped.edge = clampEdge(request.edge);
    std::string key = makeKey(clamped, clamped.edge);
    try {
        const std::uint64_t ticket = ++d->nextTicket;
        if (d->workers.empty()) {
            // No thread could be started: answer at once so nobody waits for ever.
            if (callback)
                callback(QImage());
            return ticket;
        }
        {
            std::lock_guard lock(d->m);
            if (d->stopping)
                return ticket;
            const auto it = d->jobs.find(key);
            if (it != d->jobs.end()) {
                const std::shared_ptr<Impl::Job> &job = it->second;
                job->waiters.push_back({ticket, std::move(callback)});
                if (!job->running) {
                    d->tickets[ticket] = job;
                    // The newest request is served first, also when it joins an older one.
                    d->waiting.splice(d->waiting.end(), d->waiting, job->position);
                }
            } else {
                auto job = std::make_shared<Impl::Job>();
                job->key = key;
                job->request = clamped;
                job->waiters.push_back({ticket, std::move(callback)});
                d->waiting.push_back(job);
                job->position = std::prev(d->waiting.end());
                d->jobs[key] = job;
                d->tickets[ticket] = job;
            }
        }
        d->workAvailable.notify_one();
        return ticket;
    } catch (...) {
        return 1;
    }
}

void ThumbnailService::cancel(std::uint64_t ticket)
{
    std::lock_guard lock(d->m);
    const auto it = d->tickets.find(ticket);
    if (it == d->tickets.end())
        return;
    const std::shared_ptr<Impl::Job> job = it->second;
    d->tickets.erase(it);
    std::erase_if(job->waiters, [ticket](const Impl::Waiter &w) { return w.ticket == ticket; });
    if (job->waiters.empty()) {
        d->waiting.erase(job->position);
        d->jobs.erase(job->key);
        if (d->waiting.empty() && d->busy == 0)
            d->idle.notify_all();
    }
}

void ThumbnailService::waitForIdle()
{
    std::unique_lock lock(d->m);
    d->idle.wait(lock, [this] { return d->waiting.empty() && d->busy == 0; });
}

ThumbStats ThumbnailService::stats()
{
    std::lock_guard lock(d->m);
    ThumbStats s;
    s.memoryBytes = d->memoryBytes;
    s.memoryCount = static_cast<std::int64_t>(d->memoryList.size());
    s.diskBytes = d->diskBytes;
    s.decoded = d->decoded;
    s.diskHits = d->diskHits;
    s.memoryHits = d->memoryHits;
    s.failed = d->failed;
    return s;
}

} // namespace accio::thumbs
