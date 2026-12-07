#include "accio/thumbs/ThumbnailService.h"

#include <QBuffer>
#include <QByteArray>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QImage>
#include <QImageWriter>
#include <QRandomGenerator>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTest>
#include <QVariant>

#if defined(_MSC_VER) && defined(_DEBUG)
#include <crtdbg.h>
#endif

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <future>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

using accio::thumbs::ThumbnailService;
using accio::thumbs::ThumbRequest;

namespace {

struct Snapshot {
    qint64 size = 0;
    QDateTime modified;
    QByteArray sha1;
};

QByteArray fileSha1(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QCryptographicHash::hash(f.readAll(), QCryptographicHash::Sha1);
}

struct Fetch {
    std::mutex m;
    std::condition_variable cv;
    bool done = false;
    QImage image;
};

QImage fetch(ThumbnailService &service, const ThumbRequest &request)
{
    auto f = std::make_shared<Fetch>();
    service.request(request, [f](const QImage &image) {
        std::lock_guard lock(f->m);
        f->image = image;
        f->done = true;
        f->cv.notify_all();
    });
    std::unique_lock lock(f->m);
    f->cv.wait(lock, [&] { return f->done; });
    return f->image;
}

class Gate
{
public:
    void open()
    {
        std::lock_guard lock(m_m);
        m_open = true;
        m_cv.notify_all();
    }
    void wait()
    {
        std::unique_lock lock(m_m);
        m_cv.wait(lock, [this] { return m_open; });
    }

private:
    std::mutex m_m;
    std::condition_variable m_cv;
    bool m_open = false;
};

class Flag
{
public:
    void set()
    {
        std::lock_guard lock(m_m);
        m_set = true;
        m_cv.notify_all();
    }
    bool waitFor(std::chrono::seconds s)
    {
        std::unique_lock lock(m_m);
        return m_cv.wait_for(lock, s, [this] { return m_set; });
    }

private:
    std::mutex m_m;
    std::condition_variable m_cv;
    bool m_set = false;
};

// One value of a SELECT in a cache file, through a short-lived connection of the test.
QVariant querySingle(const QString &file, const QString &sql)
{
    static std::atomic<int> counter{0};
    const QString name = QStringLiteral("tst_thumbs_%1").arg(counter.fetch_add(1));
    QVariant result;
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
        db.setDatabaseName(file);
        if (db.open()) {
            QSqlQuery q(db);
            if (q.exec(sql) && q.next())
                result = q.value(0);
        }
    }
    QSqlDatabase::removeDatabase(name);
    return result;
}

void runSql(const QString &file, const QStringList &statements)
{
    static std::atomic<int> counter{0};
    const QString name = QStringLiteral("tst_thumbs_w_%1").arg(counter.fetch_add(1));
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
        db.setDatabaseName(file);
        if (db.open()) {
            QSqlQuery q(db);
            for (const QString &s : statements)
                q.exec(s);
        }
    }
    QSqlDatabase::removeDatabase(name);
}

QImage quarters(int w, int h, QImage::Format format = QImage::Format_RGB32)
{
    QImage img(w, h, format);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const bool right = x >= w / 2;
            const bool bottom = y >= h / 2;
            QRgb c = bottom ? (right ? qRgb(255, 255, 0) : qRgb(0, 0, 255)) : (right ? qRgb(0, 255, 0) : qRgb(255, 0, 0));
            img.setPixel(x, y, c);
        }
    }
    return img;
}

QImage noise(int w, int h)
{
    QImage img(w, h, QImage::Format_RGB32);
    auto *rng = QRandomGenerator::global();
    for (int y = 0; y < h; ++y) {
        auto *line = reinterpret_cast<quint32 *>(img.scanLine(y));
        for (int x = 0; x < w; ++x)
            line[x] = 0xFF000000u | (rng->generate() & 0x00FFFFFFu);
    }
    return img;
}

bool closeColor(const QColor &a, const QColor &b, int tolerance)
{
    return qAbs(a.red() - b.red()) <= tolerance && qAbs(a.green() - b.green()) <= tolerance
        && qAbs(a.blue() - b.blue()) <= tolerance;
}

// JPEG with an EXIF orientation tag written by hand (no extra library).
QByteArray withExifOrientation(const QByteArray &jpeg, int orientation)
{
    QByteArray tiff;
    tiff.append("MM", 2);
    tiff.append(char(0x00));
    tiff.append('*');
    const char header[] = {0, 0, 0, 8, 0, 1, 0x01, 0x12, 0, 3, 0, 0, 0, 1, 0, char(orientation), 0, 0, 0, 0, 0, 0};
    tiff.append(header, int(sizeof(header)));
    QByteArray payload("Exif\0\0", 6);
    payload.append(tiff);
    const int length = int(payload.size()) + 2;
    QByteArray segment;
    segment.append(static_cast<char>(static_cast<unsigned char>(0xFF)));
    segment.append(static_cast<char>(static_cast<unsigned char>(0xE1)));
    segment.append(char((length >> 8) & 0xFF));
    segment.append(char(length & 0xFF));
    segment.append(payload);
    QByteArray result = jpeg;
    result.insert(2, segment);
    return result;
}

} // namespace

class TstThumbs : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();

    void sizes_data();
    void sizes();
    void edgeIsClamped_data();
    void edgeIsClamped();
    void colorsStayInTheirCorners_data();
    void colorsStayInTheirCorners();
    void exifRotation();
    void alphaSurvivesSavedCache();
    void failuresGiveNullAndAreNotStored();
    void tooManyPixelsAreRefused();
    void memoryCacheHit();
    void memoryCacheIsBounded();
    void savedCacheServesNewService();
    void savedCacheKeyChanges();
    void brokenCacheFileIsReplaced_data();
    void brokenCacheFileIsReplaced();
    void savedCacheKeepsLimit();
    void manyRequestsCallBackOnce();
    void sameRequestDecodesOnce();
    void sameRequestWhileWaiting();
    void newestRequestFirst();
    void cancelBeforeStart();
    void destructorDropsWaitingRequests();
    void sourceImagesAreUntouched();

private:
    QString save(const QImage &image, const char *format, const QString &name)
    {
        const QString path = m_dir.filePath(name);
        [&] { QVERIFY(image.save(path, format)); }();
        remember(path);
        return path;
    }
    void remember(const QString &path)
    {
        const QFileInfo info(path);
        m_snapshots.insert(path, {info.size(), info.lastModified(), fileSha1(path)});
    }
    QString writeBytes(const QByteArray &bytes, const QString &name)
    {
        const QString path = m_dir.filePath(name);
        QFile f(path);
        if (f.open(QIODevice::WriteOnly))
            f.write(bytes);
        return path;
    }
    ThumbRequest request(const QString &path, int edge = 128, qint64 mtimeOffset = 0) const
    {
        const QFileInfo info(path);
        ThumbRequest r;
        r.path = path;
        r.mtimeMs = info.lastModified().toMSecsSinceEpoch() + mtimeOffset;
        r.size = info.size();
        r.edge = edge;
        return r;
    }
    ThumbnailService::Options options(const QString &cacheName = {}, int threads = 1) const
    {
        ThumbnailService::Options o;
        if (!cacheName.isEmpty())
            o.cacheFile = m_dir.filePath(cacheName);
        o.threads = threads;
        return o;
    }
    QString name(const QString &stem, const char *extension)
    {
        return QStringLiteral("%1_%2.%3").arg(stem).arg(++m_counter).arg(QLatin1String(extension));
    }

    QTemporaryDir m_dir;
    QHash<QString, Snapshot> m_snapshots;
    int m_counter = 0;
};

void TstThumbs::initTestCase()
{
#if defined(_MSC_VER) && defined(_DEBUG)
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
    _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
#endif
    QVERIFY(m_dir.isValid());
}

void TstThumbs::sizes_data()
{
    QTest::addColumn<QString>("format");
    QTest::addColumn<int>("w");
    QTest::addColumn<int>("h");
    QTest::addColumn<int>("edge");
    QTest::addColumn<int>("expectedW");
    QTest::addColumn<int>("expectedH");

    QList<QByteArray> writable = QImageWriter::supportedImageFormats();
    for (const char *format : {"png", "jpg", "bmp", "gif"}) {
        if (!writable.contains(QByteArray(format)))
            continue; // this Qt cannot write the format: nothing to test
        const QByteArray f(format);
        QTest::newRow(qPrintable(f + " 400x200")) << QString::fromLatin1(f) << 400 << 200 << 128 << 128 << 64;
        QTest::newRow(qPrintable(f + " 200x400")) << QString::fromLatin1(f) << 200 << 400 << 128 << 64 << 128;
        QTest::newRow(qPrintable(f + " 40x30 stays")) << QString::fromLatin1(f) << 40 << 30 << 128 << 40 << 30;
        QTest::newRow(qPrintable(f + " 1000x10 thin")) << QString::fromLatin1(f) << 1000 << 10 << 128 << 128 << 1;
    }
}

void TstThumbs::sizes()
{
    QFETCH(QString, format);
    QFETCH(int, w);
    QFETCH(int, h);
    QFETCH(int, edge);
    QFETCH(int, expectedW);
    QFETCH(int, expectedH);

    const QString path = save(quarters(w, h), format.toLatin1().constData(), name(QStringLiteral("size"), format.toLatin1().constData()));
    ThumbnailService service(options());
    const QImage thumb = fetch(service, request(path, edge));
    QVERIFY(!thumb.isNull());
    QCOMPARE(thumb.size(), QSize(expectedW, expectedH));
    QCOMPARE(service.stats().decoded, 1);
}

void TstThumbs::edgeIsClamped_data()
{
    QTest::addColumn<int>("edge");
    QTest::addColumn<int>("expectedW");
    QTest::addColumn<int>("expectedH");
    QTest::newRow("8 becomes 16") << 8 << 16 << 8;
    QTest::newRow("0 becomes 16") << 0 << 16 << 8;
    QTest::newRow("-5 becomes 16") << -5 << 16 << 8;
    QTest::newRow("5000 becomes 1024") << 5000 << 1024 << 512;
}

void TstThumbs::edgeIsClamped()
{
    QFETCH(int, edge);
    QFETCH(int, expectedW);
    QFETCH(int, expectedH);
    const QString path = save(quarters(2000, 1000), "PNG", name(QStringLiteral("clamp"), "png"));
    ThumbnailService service(options());
    const QImage thumb = fetch(service, request(path, edge));
    QVERIFY(!thumb.isNull());
    QCOMPARE(thumb.size(), QSize(expectedW, expectedH));
}

void TstThumbs::colorsStayInTheirCorners_data()
{
    QTest::addColumn<QString>("format");
    QTest::addColumn<int>("tolerance");
    QTest::newRow("png") << QStringLiteral("png") << 4;
    QTest::newRow("jpg") << QStringLiteral("jpg") << 60;
}

void TstThumbs::colorsStayInTheirCorners()
{
    QFETCH(QString, format);
    QFETCH(int, tolerance);
    const QString path = save(quarters(512, 512), format.toLatin1().constData(), name(QStringLiteral("quarters"), format.toLatin1().constData()));
    ThumbnailService service(options());
    const QImage thumb = fetch(service, request(path, 64));
    QCOMPARE(thumb.size(), QSize(64, 64));
    QVERIFY(closeColor(thumb.pixelColor(16, 16), QColor(255, 0, 0), tolerance));
    QVERIFY(closeColor(thumb.pixelColor(48, 16), QColor(0, 255, 0), tolerance));
    QVERIFY(closeColor(thumb.pixelColor(16, 48), QColor(0, 0, 255), tolerance));
    QVERIFY(closeColor(thumb.pixelColor(48, 48), QColor(255, 255, 0), tolerance));
}

void TstThumbs::exifRotation()
{
    // Stored 600x200 with orientation 6 (rotate 90 degrees clockwise): shown as 200x600.
    // Stored TL red, TR green, BL blue, BR yellow becomes TL blue, TR red, BL yellow, BR green.
    QByteArray jpeg;
    {
        QBuffer buffer(&jpeg);
        QVERIFY(buffer.open(QIODevice::WriteOnly));
        QVERIFY(quarters(600, 200).save(&buffer, "JPEG", 95));
    }
    const QString path = writeBytes(withExifOrientation(jpeg, 6), name(QStringLiteral("exif"), "jpg"));
    remember(path);
    ThumbnailService service(options());
    const QImage thumb = fetch(service, request(path, 128));
    QVERIFY(!thumb.isNull());
    QCOMPARE(thumb.size(), QSize(43, 128));
    QVERIFY(closeColor(thumb.pixelColor(10, 32), QColor(0, 0, 255), 60));
    QVERIFY(closeColor(thumb.pixelColor(32, 32), QColor(255, 0, 0), 60));
    QVERIFY(closeColor(thumb.pixelColor(10, 96), QColor(255, 255, 0), 60));
    QVERIFY(closeColor(thumb.pixelColor(32, 96), QColor(0, 255, 0), 60));
}

void TstThumbs::alphaSurvivesSavedCache()
{
    QImage img(100, 100, QImage::Format_ARGB32);
    img.fill(Qt::transparent);
    for (int y = 0; y < 100; ++y)
        for (int x = 50; x < 100; ++x)
            img.setPixelColor(x, y, QColor(255, 0, 0, 255));
    const QString path = save(img, "PNG", name(QStringLiteral("alpha"), "png"));
    const QString cache = QStringLiteral("alpha.db");

    {
        ThumbnailService service(options(cache));
        const QImage thumb = fetch(service, request(path, 64));
        QVERIFY(thumb.hasAlphaChannel());
        QCOMPARE(thumb.pixelColor(5, 32).alpha(), 0);
        QCOMPARE(thumb.pixelColor(58, 32).alpha(), 255);
    }
    QCOMPARE(querySingle(m_dir.filePath(cache), QStringLiteral("SELECT format FROM thumbs")).toString(), QStringLiteral("PNG"));
    {
        ThumbnailService service(options(cache));
        const QImage thumb = fetch(service, request(path, 64));
        QVERIFY(thumb.hasAlphaChannel());
        QCOMPARE(thumb.size(), QSize(64, 64));
        QCOMPARE(thumb.pixelColor(5, 32).alpha(), 0);
        QCOMPARE(thumb.pixelColor(58, 32).alpha(), 255);
        QCOMPARE(service.stats().diskHits, 1);
        QCOMPARE(service.stats().decoded, 0);
    }

    // An opaque photo is stored as JPEG.
    const QString photo = save(quarters(100, 100), "PNG", name(QStringLiteral("opaque"), "png"));
    {
        ThumbnailService service(options(QStringLiteral("opaque.db")));
        QVERIFY(!fetch(service, request(photo, 64)).isNull());
    }
    QCOMPARE(querySingle(m_dir.filePath(QStringLiteral("opaque.db")), QStringLiteral("SELECT format FROM thumbs")).toString(),
             QStringLiteral("JPEG"));
}

void TstThumbs::failuresGiveNullAndAreNotStored()
{
    const QString missing = m_dir.filePath(QStringLiteral("does-not-exist.png"));
    const QString empty = writeBytes({}, QStringLiteral("empty.jpg"));
    const QString text = writeBytes("this is not an image at all\n", QStringLiteral("text.jpg"));

    QByteArray jpeg;
    {
        QBuffer buffer(&jpeg);
        QVERIFY(buffer.open(QIODevice::WriteOnly));
        QVERIFY(noise(800, 600).save(&buffer, "JPEG", 90));
    }
    const QString truncated = writeBytes(jpeg.left(jpeg.size() / 2), QStringLiteral("truncated.jpg"));

    const QString cache = QStringLiteral("failures.db");
    ThumbnailService service(options(cache));
    QVERIFY(fetch(service, request(missing)).isNull());
    QVERIFY(fetch(service, request(empty)).isNull());
    QVERIFY(fetch(service, request(text)).isNull());
    QVERIFY(fetch(service, request(truncated)).isNull());
    QCOMPARE(service.stats().failed, 4);
    QCOMPARE(service.stats().decoded, 0);
    QCOMPARE(service.stats().diskBytes, 0);
    QCOMPARE(service.stats().memoryCount, 0);
    QCOMPARE(querySingle(m_dir.filePath(cache), QStringLiteral("SELECT COUNT(*) FROM thumbs")).toInt(), 0);

    // A failed file is tried again.
    QVERIFY(fetch(service, request(missing)).isNull());
    QCOMPARE(service.stats().failed, 5);
}

void TstThumbs::tooManyPixelsAreRefused()
{
    const QString big = save(quarters(200, 200), "PNG", name(QStringLiteral("big"), "png"));
    const QString ok = save(quarters(100, 100), "PNG", name(QStringLiteral("exact"), "png"));
    ThumbnailService::Options o = options();
    o.maxPixels = 10000;
    ThumbnailService service(o);
    QVERIFY(fetch(service, request(big)).isNull());
    QCOMPARE(service.stats().failed, 1);
    QVERIFY(!fetch(service, request(ok)).isNull());
    QCOMPARE(service.stats().decoded, 1);
}

void TstThumbs::memoryCacheHit()
{
    const QString path = save(quarters(300, 300), "PNG", name(QStringLiteral("mem"), "png"));
    ThumbnailService service(options());
    const ThumbRequest r = request(path, 128);
    QVERIFY(service.cached(r).isNull());
    QCOMPARE(service.stats().memoryHits, 0);

    const QImage first = fetch(service, r);
    QVERIFY(!first.isNull());
    const QImage again = service.cached(r);
    QVERIFY(!again.isNull());
    QCOMPARE(again.size(), first.size());
    QCOMPARE(service.stats().memoryHits, 1);

    QVERIFY(!fetch(service, r).isNull());
    QCOMPARE(service.stats().memoryHits, 2);
    QCOMPARE(service.stats().decoded, 1);
    QCOMPARE(service.stats().memoryCount, 1);
    QCOMPARE(service.stats().memoryBytes, first.sizeInBytes());
}

void TstThumbs::memoryCacheIsBounded()
{
    ThumbnailService::Options o = options();
    o.memoryLimitBytes = 1; // below 1 MB means 1 MB
    ThumbnailService service(o);
    const qint64 limit = 1024 * 1024;

    std::vector<ThumbRequest> requests;
    for (int i = 0; i < 12; ++i) {
        QImage img(512, 512, QImage::Format_RGB32);
        img.fill(QColor::fromHsv(i * 20, 255, 255));
        requests.push_back(request(save(img, "PNG", name(QStringLiteral("evict"), "png")), 256));
    }
    for (const ThumbRequest &r : requests) {
        QVERIFY(!fetch(service, r).isNull());
        QVERIFY(service.stats().memoryBytes <= limit);
    }
    QCOMPARE(service.stats().memoryCount, 4);
    QCOMPARE(service.stats().memoryBytes, qint64(4 * 256 * 256 * 4));
    QVERIFY(service.cached(requests.front()).isNull());
    QVERIFY(service.cached(requests[7]).isNull());
    QVERIFY(!service.cached(requests[8]).isNull());
    QVERIFY(!service.cached(requests.back()).isNull());
}

void TstThumbs::savedCacheServesNewService()
{
    const QString path = save(quarters(500, 300), "PNG", name(QStringLiteral("disk"), "png"));
    const QString cache = QStringLiteral("disk.db");
    QSize firstSize;
    {
        ThumbnailService service(options(cache));
        const QImage thumb = fetch(service, request(path, 128));
        firstSize = thumb.size();
        QCOMPARE(service.stats().decoded, 1);
        QVERIFY(service.stats().diskBytes > 0);
    }
    ThumbnailService service(options(cache));
    QVERIFY(service.stats().diskBytes > 0); // read back from the file
    const QImage thumb = fetch(service, request(path, 128));
    QVERIFY(!thumb.isNull());
    QCOMPARE(thumb.size(), firstSize);
    QVERIFY(closeColor(thumb.pixelColor(10, 10), QColor(255, 0, 0), 60));
    QCOMPARE(service.stats().diskHits, 1);
    QCOMPARE(service.stats().decoded, 0);
    // The disk hit was put in the memory cache.
    QVERIFY(!service.cached(request(path, 128)).isNull());
}

void TstThumbs::savedCacheKeyChanges()
{
    const QString path = save(quarters(500, 300), "PNG", name(QStringLiteral("keys"), "png"));
    const QString cache = QStringLiteral("keys.db");
    const ThumbRequest base = request(path, 128);
    {
        ThumbnailService service(options(cache));
        QVERIFY(!fetch(service, base).isNull());
    }
    ThumbnailService service(options(cache));

    ThumbRequest otherMtime = base;
    otherMtime.mtimeMs += 1;
    QVERIFY(!fetch(service, otherMtime).isNull());
    QCOMPARE(service.stats().decoded, 1);

    ThumbRequest otherSize = base;
    otherSize.size += 1;
    QVERIFY(!fetch(service, otherSize).isNull());
    QCOMPARE(service.stats().decoded, 2);

    ThumbRequest otherEdge = base;
    otherEdge.edge = 64;
    const QImage small = fetch(service, otherEdge);
    QCOMPARE(small.width(), 64);
    QCOMPARE(service.stats().decoded, 3);

    ThumbRequest otherCase = base;
    otherCase.path = base.path.toUpper();
    // The key folds case, so this is the same thumbnail as the base request.
    QVERIFY(!fetch(service, otherCase).isNull());
    QCOMPARE(service.stats().decoded, 3);
    QCOMPARE(service.stats().diskHits, 1);
}

void TstThumbs::brokenCacheFileIsReplaced_data()
{
    QTest::addColumn<bool>("randomBytes");
    QTest::newRow("random bytes") << true;
    QTest::newRow("other version") << false;
}

void TstThumbs::brokenCacheFileIsReplaced()
{
    QFETCH(bool, randomBytes);
    const QString path = save(quarters(300, 300), "PNG", name(QStringLiteral("broken"), "png"));
    const QString cacheName = name(QStringLiteral("broken"), "db");
    const QString cache = m_dir.filePath(cacheName);
    if (randomBytes) {
        QByteArray junk(8192, 0);
        for (char &c : junk)
            c = char(QRandomGenerator::global()->generate() & 0xFF);
        writeBytes(junk, cacheName);
    } else {
        runSql(cache,
               {QStringLiteral("CREATE TABLE meta(key TEXT PRIMARY KEY, value TEXT)"),
                QStringLiteral("INSERT INTO meta VALUES('version', '99')")});
    }
    {
        ThumbnailService service(options(cacheName));
        QVERIFY(!fetch(service, request(path)).isNull());
        QCOMPARE(service.stats().decoded, 1);
    }
    QCOMPARE(querySingle(cache, QStringLiteral("SELECT value FROM meta WHERE key='version'")).toInt(), 1);
    ThumbnailService service(options(cacheName));
    QVERIFY(!fetch(service, request(path)).isNull());
    QCOMPARE(service.stats().diskHits, 1);
    QCOMPARE(service.stats().decoded, 0);
}

void TstThumbs::savedCacheKeepsLimit()
{
    const QString cacheName = QStringLiteral("limit.db");
    const QString cache = m_dir.filePath(cacheName);
    ThumbnailService::Options o = options(cacheName);
    o.diskLimitBytes = 100 * 1000;

    std::vector<ThumbRequest> requests;
    for (int i = 0; i < 14; ++i)
        requests.push_back(request(save(noise(128, 96), "PNG", name(QStringLiteral("lim"), "png")), 128));

    {
        ThumbnailService service(o);
        for (const ThumbRequest &r : requests) {
            QVERIFY(!fetch(service, r).isNull());
            QVERIFY(service.stats().diskBytes <= o.diskLimitBytes);
        }
        QCOMPARE(service.stats().decoded, 14);
    }
    const qint64 total = querySingle(cache, QStringLiteral("SELECT SUM(bytes) FROM thumbs")).toLongLong();
    const int rows = querySingle(cache, QStringLiteral("SELECT COUNT(*) FROM thumbs")).toInt();
    QVERIFY2(total <= o.diskLimitBytes, qPrintable(QString::number(total)));
    QVERIFY2(rows > 0 && rows < 14, qPrintable(QString::number(rows)));

    // The newest entries survive, the oldest are gone.
    ThumbnailService service(o);
    QCOMPARE(service.stats().diskBytes, total);
    QVERIFY(!fetch(service, requests.back()).isNull());
    QCOMPARE(service.stats().diskHits, 1);
    QCOMPARE(service.stats().decoded, 0);
    QVERIFY(!fetch(service, requests.front()).isNull());
    QCOMPARE(service.stats().decoded, 1);
}

void TstThumbs::manyRequestsCallBackOnce()
{
    const QString path = save(quarters(64, 64), "PNG", name(QStringLiteral("many"), "png"));
    constexpr int kCount = 200;
    std::vector<std::atomic<int>> calls(kCount);
    for (auto &c : calls)
        c = 0;
    std::atomic<int> nulls{0};
    {
        ThumbnailService service(options(QStringLiteral("many.db"), 2));
        for (int i = 0; i < kCount; ++i) {
            service.request(request(path, 64, i), [&calls, &nulls, i](const QImage &image) {
                calls[size_t(i)].fetch_add(1);
                if (image.isNull())
                    nulls.fetch_add(1);
            });
        }
        service.waitForIdle();
        QCOMPARE(service.stats().decoded, kCount);
    }
    for (int i = 0; i < kCount; ++i)
        QCOMPARE(calls[size_t(i)].load(), 1);
    QCOMPARE(nulls.load(), 0);
}

void TstThumbs::sameRequestDecodesOnce()
{
    const QString path = save(quarters(800, 600), "PNG", name(QStringLiteral("same"), "png"));
    std::atomic<int> calls{0};
    std::atomic<int> nulls{0};
    ThumbnailService service(options(QString(), 2));
    const ThumbRequest r = request(path, 128);
    for (int i = 0; i < 50; ++i) {
        service.request(r, [&](const QImage &image) {
            calls.fetch_add(1);
            if (image.isNull())
                nulls.fetch_add(1);
        });
    }
    service.waitForIdle();
    QCOMPARE(calls.load(), 50);
    QCOMPARE(nulls.load(), 0);
    QCOMPARE(service.stats().decoded, 1);
}

void TstThumbs::sameRequestWhileWaiting()
{
    // The worker is held by another request, so all 50 asks meet in the queue.
    const QString blocker = save(quarters(64, 64), "PNG", name(QStringLiteral("blocker"), "png"));
    const QString path = save(quarters(800, 600), "PNG", name(QStringLiteral("waiting"), "png"));
    Gate gate;
    Flag entered;
    std::atomic<int> calls{0};
    ThumbnailService service(options());
    service.request(request(blocker), [&](const QImage &) {
        entered.set();
        gate.wait();
    });
    QVERIFY(entered.waitFor(std::chrono::seconds(10)));
    for (int i = 0; i < 50; ++i)
        service.request(request(path), [&](const QImage &image) { calls.fetch_add(image.isNull() ? 1000 : 1); });
    gate.open();
    service.waitForIdle();
    QCOMPARE(calls.load(), 50);
    QCOMPARE(service.stats().decoded, 2); // the blocker and one decode for the 50 asks
}

void TstThumbs::newestRequestFirst()
{
    const QString path = save(quarters(64, 64), "PNG", name(QStringLiteral("lifo"), "png"));
    Gate gate;
    Flag entered;
    std::mutex m;
    std::vector<int> order;
    ThumbnailService service(options());
    service.request(request(path, 64, 0), [&](const QImage &) {
        entered.set();
        gate.wait();
        std::lock_guard lock(m);
        order.push_back(0);
    });
    QVERIFY(entered.waitFor(std::chrono::seconds(10)));
    for (int i = 1; i <= 3; ++i) {
        service.request(request(path, 64, i), [&, i](const QImage &) {
            std::lock_guard lock(m);
            order.push_back(i);
        });
    }
    gate.open();
    service.waitForIdle();
    QCOMPARE(order, (std::vector<int>{0, 3, 2, 1}));
}

void TstThumbs::cancelBeforeStart()
{
    const QString path = save(quarters(64, 64), "PNG", name(QStringLiteral("cancel"), "png"));
    Gate gate;
    Flag entered;
    std::atomic<int> runningCalls{0};
    std::atomic<int> cancelledCalls{0};
    std::atomic<int> keptCalls{0};
    ThumbnailService service(options());
    const auto running = service.request(request(path, 64, 0), [&](const QImage &) {
        runningCalls.fetch_add(1);
        entered.set();
        gate.wait();
    });
    QVERIFY(running != 0);
    QVERIFY(entered.waitFor(std::chrono::seconds(10)));
    const auto cancelled = service.request(request(path, 64, 1), [&](const QImage &) { cancelledCalls.fetch_add(1); });
    service.request(request(path, 64, 2), [&](const QImage &) { keptCalls.fetch_add(1); });
    QVERIFY(cancelled != 0 && cancelled != running);
    service.cancel(cancelled);
    service.cancel(running); // already running: ignored, it still finishes
    service.cancel(987654321); // unknown ticket: ignored
    gate.open();
    service.waitForIdle();
    QCOMPARE(runningCalls.load(), 1);
    QCOMPARE(cancelledCalls.load(), 0);
    QCOMPARE(keptCalls.load(), 1);
}

void TstThumbs::destructorDropsWaitingRequests()
{
    const QString path = save(quarters(64, 64), "PNG", name(QStringLiteral("dtor"), "png"));
    Gate gate;
    Flag entered;
    std::atomic<int> runningCalls{0};
    std::atomic<int> waitingCalls{0};
    auto service = std::make_unique<ThumbnailService>(options());
    service->request(request(path, 64, 0), [&](const QImage &) {
        runningCalls.fetch_add(1);
        entered.set();
        gate.wait();
    });
    QVERIFY(entered.waitFor(std::chrono::seconds(10)));
    for (int i = 1; i <= 10; ++i)
        service->request(request(path, 64, i), [&](const QImage &) { waitingCalls.fetch_add(1); });

    auto destroyed = std::async(std::launch::async, [&] { service.reset(); });
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    gate.open();
    QVERIFY(destroyed.wait_for(std::chrono::seconds(20)) == std::future_status::ready);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    QCOMPARE(runningCalls.load(), 1);
    QCOMPARE(waitingCalls.load(), 0);
}

void TstThumbs::sourceImagesAreUntouched()
{
    // Runs last: every image of every test above went through a service.
    QVERIFY(m_snapshots.size() > 10);
    for (auto it = m_snapshots.cbegin(); it != m_snapshots.cend(); ++it) {
        const QFileInfo info(it.key());
        QVERIFY2(info.exists(), qPrintable(it.key()));
        QCOMPARE(info.size(), it.value().size);
        QCOMPARE(info.lastModified(), it.value().modified);
        QCOMPARE(fileSha1(it.key()), it.value().sha1);
    }
}

QTEST_GUILESS_MAIN(TstThumbs)
#include "tst_thumbs.moc"
