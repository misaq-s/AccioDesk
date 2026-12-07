// Benchmark of the thumbnail service. Numbers are printed with qInfo; there is no hard limit.

#include "accio/thumbs/ThumbnailService.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QImage>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTest>
#include <QVariant>

#if defined(_MSC_VER) && defined(_DEBUG)
#include <crtdbg.h>
#endif

#include <atomic>
#include <vector>

using accio::thumbs::ThumbnailService;
using accio::thumbs::ThumbRequest;

#ifdef NDEBUG
constexpr int kFiles = 200;
#else
constexpr int kFiles = 40;
#endif

class TstThumbsBench : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void coldAndSavedCache();

private:
    double runAll(ThumbnailService &service, const std::vector<ThumbRequest> &requests, int &nullCount)
    {
        std::atomic<int> nulls{0};
        QElapsedTimer timer;
        timer.start();
        for (const ThumbRequest &r : requests)
            service.request(r, [&nulls](const QImage &image) {
                if (image.isNull())
                    nulls.fetch_add(1);
            });
        service.waitForIdle();
        const double seconds = double(timer.nsecsElapsed()) / 1e9;
        nullCount = nulls.load();
        return double(requests.size()) / seconds;
    }

    QTemporaryDir m_dir;
};

void TstThumbsBench::initTestCase()
{
#if defined(_MSC_VER) && defined(_DEBUG)
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
    _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
#endif
    QVERIFY(m_dir.isValid());
}

void TstThumbsBench::coldAndSavedCache()
{
    // A smooth picture with a little noise looks like a photo for the JPEG encoder.
    QImage base(3000, 2000, QImage::Format_RGB32);
    quint32 state = 2463534242u;
    for (int y = 0; y < base.height(); ++y) {
        auto *line = reinterpret_cast<quint32 *>(base.scanLine(y));
        for (int x = 0; x < base.width(); ++x) {
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            const quint32 r = quint32((x * 255) / base.width()) + (state & 15u);
            const quint32 g = quint32((y * 255) / base.height()) + ((state >> 4) & 15u);
            const quint32 b = quint32(((x + y) * 255) / (base.width() + base.height())) + ((state >> 8) & 15u);
            line[x] = 0xFF000000u | (qMin(r, 255u) << 16) | (qMin(g, 255u) << 8) | qMin(b, 255u);
        }
    }
    std::vector<ThumbRequest> requests;
    QElapsedTimer makeTimer;
    makeTimer.start();
    for (int i = 0; i < kFiles; ++i) {
        QImage img = base;
        // Make every file different so no cache can help.
        for (int y = 0; y < 50; ++y)
            img.setPixel(i % base.width(), y, qRgb(i & 255, 0, 0));
        const QString path = m_dir.filePath(QStringLiteral("photo_%1.jpg").arg(i));
        QVERIFY(img.save(path, "JPEG", 90));
        const QFileInfo info(path);
        ThumbRequest r;
        r.path = path;
        r.mtimeMs = info.lastModified().toMSecsSinceEpoch();
        r.size = info.size();
        r.edge = 128;
        requests.push_back(r);
    }
    qInfo() << "made" << kFiles << "JPEG files of 3000x2000 in" << makeTimer.elapsed() << "ms";

    for (int threads : {1, 2}) {
        ThumbnailService::Options o;
        o.threads = threads;
        o.cacheFile = m_dir.filePath(QStringLiteral("cold_%1.db").arg(threads));
        ThumbnailService service(o);
        int nulls = -1;
        const double perSecond = runAll(service, requests, nulls);
        QCOMPARE(nulls, 0);
        qInfo().nospace() << "cold, " << threads << " thread(s): " << perSecond << " thumbnails/s ("
                          << service.stats().decoded << " decoded)";
        QCOMPARE(service.stats().decoded, qint64(kFiles));
    }

    {
        ThumbnailService::Options o;
        o.threads = 2;
        o.cacheFile = m_dir.filePath(QStringLiteral("cold_2.db"));
        ThumbnailService service(o);
        int nulls = -1;
        const double perSecond = runAll(service, requests, nulls);
        QCOMPARE(nulls, 0);
        qInfo().nospace() << "saved cache, new service, 2 threads: " << perSecond << " thumbnails/s ("
                          << service.stats().diskHits << " disk hits, " << service.stats().decoded << " decoded)";
        QCOMPARE(service.stats().diskHits, qint64(kFiles));
        QCOMPARE(service.stats().decoded, qint64(0));
        qInfo().nospace() << "bytes per stored thumbnail: " << double(service.stats().diskBytes) / kFiles;
    }
}

QTEST_GUILESS_MAIN(TstThumbsBench)
#include "tst_thumbsbench.moc"
