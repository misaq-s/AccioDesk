// Benchmarks of the index. Numbers are printed with qInfo; limits are asserted in Release only.
// The 1,000,000-record run needs the environment variable ACCIO_BIG_BENCH=1.

#include "accio/index/IndexStore.h"

#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QSet>
#include <QStorageInfo>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTest>
#include <QVariant>

#ifdef _WIN32
#define PSAPI_VERSION 2
#include <windows.h>

#include <psapi.h>
#endif

#if defined(_MSC_VER) && defined(_DEBUG)
#include <crtdbg.h>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <random>
#include <string>
#include <thread>
#include <vector>

using namespace accio;
using core::Category;
using core::ScanRecord;
using index::IndexStore;

#ifdef NDEBUG
constexpr int kRows = 300000;
#else
constexpr int kRows = 30000;
#endif
constexpr int kBigRows = 1000000;
constexpr int kBatchSize = 10000;

#ifdef NDEBUG
// Lowered from 65,000: the first scan now also builds four more list indexes and the search
// table and stores a match key per row. Measured on the development PC (local SSD, Release, 300,000 records,
// begin + append + finish): 44,000 to 56,000 records/s on a quiet PC, about 30,000 on a busy one.
constexpr double kMinRecordsPerSecond = 25000.0;
#endif

namespace {

core::FileId fidOf(std::uint64_t n)
{
    core::FileId id;
    for (int i = 0; i < 8; ++i)
        id.bytes[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>((n >> (8 * i)) & 0xFF);
    return id;
}

/// Builds realistic file names from a fixed seed, folder by folder (files of one folder look alike).
class NameGen {
public:
    explicit NameGen(unsigned seed)
        : m_gen(seed)
    {
        newFolder();
    }

    ScanRecord next(std::uint64_t &counter)
    {
        if (m_left-- <= 0)
            newFolder();
        ScanRecord r;
        r.fid = fidOf(++counter);
        r.parentFid = fidOf(m_folderFid);
        r.mtimeMs = 1700000000000 + static_cast<std::int64_t>(m_gen() % 100000000);
        r.ctimeMs = r.mtimeMs;
        ++m_seq;
        if (pct() < 8) {
            r.category = Category::Folder;
            r.name = folderName();
            return r;
        }
        const int c = pct();
        // 45% image, 10% video, 10% audio, 15% document, 5% archive, 15% other (of the files).
        if (c < 45)
            r.category = Category::Image;
        else if (c < 55)
            r.category = Category::Video;
        else if (c < 65)
            r.category = Category::Audio;
        else if (c < 80)
            r.category = Category::Document;
        else if (c < 85)
            r.category = Category::Archive;
        else
            r.category = Category::Other;
        r.name = fileName(r.category);
        r.size = static_cast<std::int64_t>(m_gen() % 5000000);
        return r;
    }

private:
    int pct() { return static_cast<int>(m_gen() % 100); }
    int range(int lo, int hi) { return lo + static_cast<int>(m_gen() % static_cast<unsigned>(hi - lo + 1)); }

    template <std::size_t N>
    const char16_t *pick(const std::array<const char16_t *, N> &list)
    {
        return list[m_gen() % N];
    }

    static std::u16string num(int v, int width)
    {
        std::u16string s = u16FromAscii(std::to_string(v));
        while (static_cast<int>(s.size()) < width)
            s.insert(s.begin(), u'0');
        return s;
    }

    static std::u16string u16FromAscii(const std::string &s) { return std::u16string(s.begin(), s.end()); }

    void newFolder()
    {
        m_left = range(1, 400);
        m_folderFid = 1000000000ull + m_gen() % 100000000ull;
        m_seq = 0;
        m_stem = englishWord();
        m_persian = pct() < 25;
    }

    std::u16string englishWord()
    {
        static const std::array<const char16_t *, 20> words{
            u"Annual", u"Report",  u"Final",  u"Summary", u"Budget", u"Draft",  u"Holiday", u"Project", u"Alpha", u"Meeting",
            u"Notes",  u"Invoice", u"Travel", u"Family",  u"Music",  u"Archive", u"Design",  u"Client",  u"Review", u"Plan"};
        return pick(words);
    }

    std::u16string persianWord()
    {
        static const std::array<const char16_t *, 20> words{
            u"\u0641\u0627\u06CC\u0644",         u"\u06AF\u0632\u0627\u0631\u0634",     u"\u0639\u06A9\u0633",
            u"\u0633\u0641\u0631",               u"\u0646\u0627\u0645\u0647",           u"\u0642\u0631\u0627\u0631\u062F\u0627\u062F",
            u"\u062F\u0627\u0646\u0634\u06AF\u0627\u0647", u"\u062A\u0627\u0628\u0633\u062A\u0627\u0646", u"\u0645\u0648\u0632\u06CC\u06A9",
            u"\u0641\u06CC\u0644\u0645",         u"\u062E\u0627\u0646\u0648\u0627\u062F\u0647", u"\u062C\u0634\u0646",
            u"\u0639\u0631\u0648\u0633\u06CC",   u"\u06A9\u062A\u0627\u0628",           u"\u062D\u0633\u0627\u0628",
            u"\u0646\u0647\u0627\u06CC\u06CC",   u"\u067E\u0631\u0648\u0698\u0647",     u"\u062F\u0627\u062F\u0647",
            u"\u0628\u0631\u0646\u0627\u0645\u0647", u"\u06A9\u0644\u0627\u0633"};
        return pick(words);
    }

    std::u16string persianTitle()
    {
        std::u16string s = persianWord();
        const int words = range(1, 3);
        for (int i = 0; i < words; ++i) {
            s += u' ';
            s += persianWord();
        }
        if (pct() < 50) {
            s += u' ';
            s += num(range(1, 99), 0);
        }
        return s;
    }

    std::u16string folderName()
    {
        const int c = pct();
        if (c < 30)
            return persianTitle();
        if (c < 60)
            return englishWord() + u' ' + englishWord();
        if (c < 80)
            return englishWord() + u' ' + num(range(2015, 2025), 0);
        return u"New folder (" + num(range(1, 30), 0) + u")";
    }

    const char16_t *extension(Category cat)
    {
        static const std::array<const char16_t *, 6> image{u".jpg", u".jpg", u".jpeg", u".png", u".webp", u".heic"};
        static const std::array<const char16_t *, 4> video{u".mkv", u".mp4", u".avi", u".mov"};
        static const std::array<const char16_t *, 4> audio{u".mp3", u".mp3", u".flac", u".m4a"};
        static const std::array<const char16_t *, 5> doc{u".pdf", u".docx", u".xlsx", u".txt", u".pptx"};
        static const std::array<const char16_t *, 3> archive{u".zip", u".rar", u".7z"};
        static const std::array<const char16_t *, 7> other{u".exe", u".dll", u".bin", u".dat", u".log", u".json", u".iso"};
        switch (cat) {
        case Category::Image:
            return pick(image);
        case Category::Video:
            return pick(video);
        case Category::Audio:
            return pick(audio);
        case Category::Document:
            return pick(doc);
        case Category::Archive:
            return pick(archive);
        default:
            return pick(other);
        }
    }

    std::u16string fileName(Category cat)
    {
        std::u16string base;
        const int style = pct();
        switch (cat) {
        case Category::Image:
            if (m_persian && style < 60)
                base = persianTitle();
            else if (style < 30)
                base = u"IMG_2024" + num(range(1, 12), 2) + num(range(1, 28), 2) + u"_" + num(range(0, 235959), 6);
            else if (style < 55)
                base = u"DSC_" + num(m_seq, 4);
            else if (style < 75)
                base = m_stem + u" photo (" + num(m_seq, 0) + u")";
            else
                base = u"Screenshot " + num(range(2020, 2025), 4) + u"-" + num(range(1, 12), 2) + u"-" + num(range(1, 28), 2);
            break;
        case Category::Video:
            if (m_persian && style < 50)
                base = persianTitle();
            else if (style < 50)
                base = u"Episode " + num(m_seq, 2) + u" - Finale";
            else if (style < 80)
                base = m_stem + u".Name.S01E" + num(m_seq % 30, 2) + u".1080p";
            else
                base = u"VID_" + num(range(0, 99999999), 8);
            break;
        case Category::Audio:
            if (m_persian && style < 60)
                base = persianTitle();
            else if (style < 60)
                base = num(m_seq % 99, 2) + u" - " + englishWord() + u" " + englishWord();
            else
                base = u"Track " + num(m_seq % 99, 2) + u" - " + englishWord();
            break;
        case Category::Document:
            if (m_persian && style < 60)
                base = persianTitle();
            else if (style < 35)
                base = u"report-final (" + num(range(1, 9), 0) + u")";
            else if (style < 60)
                base = u"invoice_" + num(range(2018, 2025), 4) + u"_" + num(m_seq, 3);
            else if (style < 85)
                base = englishWord() + u" " + englishWord() + u" " + englishWord();
            else
                base = m_stem + u" notes";
            break;
        case Category::Archive:
            base = style < 50 ? u"backup-" + num(range(2019, 2025), 4) + u"-" + num(range(1, 12), 2) + u"-" + num(range(1, 28), 2)
                              : m_stem + u"_src_v" + num(range(1, 9), 0) + u"." + num(range(0, 9), 0);
            break;
        default:
            if (style < 40)
                base = u"setup_v" + num(range(1, 9), 0) + u"." + num(range(0, 20), 0) + u"." + num(range(0, 99), 0);
            else if (style < 70)
                base = u"data_" + num(m_seq, 5);
            else
                base = m_stem + u"-" + englishWord();
            break;
        }
        std::u16string name = base + extension(cat);
        if (name.size() < 10)
            name = base + u" copy" + extension(cat);
        if (name.size() > 45) {
            const std::u16string ext = extension(cat);
            name = base.substr(0, 45 - ext.size()) + ext;
        }
        return name;
    }

    std::mt19937 m_gen;
    int m_left = 0;
    int m_seq = 0;
    std::uint64_t m_folderFid = 0;
    std::u16string m_stem;
    bool m_persian = false;
};

qint64 fileSizeOrZero(const QString &path)
{
    const QFileInfo info(path);
    return info.exists() ? info.size() : 0;
}

double percentile(std::vector<double> &v, int pct)
{
    std::sort(v.begin(), v.end());
    return v[v.size() * static_cast<std::size_t>(pct) / 100];
}

#ifdef _WIN32
double peakWorkingSetMb()
{
    PROCESS_MEMORY_COUNTERS pmc{};
    if (!GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc)))
        return 0.0;
    return static_cast<double>(pmc.PeakWorkingSetSize) / (1024.0 * 1024.0);
}
#else
double peakWorkingSetMb()
{
    return 0.0;
}
#endif

/// Prints the size of every table and index, if Qt's SQLite has the dbstat table.
void printSizeBreakdown(const QString &file)
{
    const QString name = QStringLiteral("bench_dbstat");
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
        db.setDatabaseName(file);
        db.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
        if (db.open()) {
            QSqlQuery q(db);
            if (q.exec(QStringLiteral("SELECT name, SUM(pgsize), COUNT(*) FROM dbstat GROUP BY name ORDER BY 2 DESC"))) {
                while (q.next())
                    qInfo().noquote() << QStringLiteral("BENCH dbstat %1: %2 bytes (%3 pages)")
                                             .arg(q.value(0).toString())
                                             .arg(q.value(1).toLongLong())
                                             .arg(q.value(2).toLongLong());
            } else {
                qInfo().noquote() << QStringLiteral("BENCH dbstat: not available (%1)").arg(q.lastError().text());
            }
            if (q.exec(QStringLiteral("SELECT AVG(length(skey)), AVG(length(name)), AVG(length(CAST(name AS BLOB))) FROM entries"))
                && q.next())
                qInfo().noquote() << QStringLiteral("BENCH avg length(skey) %1 bytes, length(name) %2 chars, name %3 bytes")
                                         .arg(q.value(0).toDouble(), 0, 'f', 1)
                                         .arg(q.value(1).toDouble(), 0, 'f', 1)
                                         .arg(q.value(2).toDouble(), 0, 'f', 1);
        }
    }
    QSqlDatabase::removeDatabase(name);
}

struct BenchWords {
    QString common;           ///< a 3-letter word in about 1 percent of the names
    double commonShare = 0.0; ///< its share in the sample
    QString rare;             ///< a 6-letter word that occurs in very few names
};

bool allLetters(const QString &s)
{
    for (const QChar c : s) {
        if (!c.isLetter())
            return false;
    }
    return true;
}

/// Chooses the query words from the data itself: counts the 3-letter and 6-letter pieces of a sample of the keys.
BenchWords pickWords(const QString &file)
{
    BenchWords w;
    const QString name = QStringLiteral("bench_words");
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
        db.setDatabaseName(file);
        db.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
        if (db.open()) {
            QSqlQuery q(db);
            q.setForwardOnly(true);
            QHash<QString, int> tri;
            int sampled = 0;
            if (q.exec(QStringLiteral("SELECT key FROM entries WHERE cat <> 0 AND id % 20 = 0"))) {
                while (q.next()) {
                    ++sampled;
                    const QString k = q.value(0).toString();
                    QSet<QString> seen;
                    for (qsizetype i = 0; i + 3 <= k.size(); ++i) {
                        const QString g = k.mid(i, 3);
                        if (allLetters(g))
                            seen.insert(g);
                    }
                    for (const QString &g : std::as_const(seen))
                        ++tri[g];
                }
            }
            double best = 1e9;
            for (auto it = tri.cbegin(); it != tri.cend(); ++it) {
                const double share = static_cast<double>(it.value()) / std::max(1, sampled);
                const double d = std::abs(share - 0.01);
                if (d < best || (d == best && it.key() < w.common)) {
                    best = d;
                    w.common = it.key();
                    w.commonShare = share;
                }
            }
            q.finish();
            QHash<QString, int> six;
            if (q.exec(QStringLiteral("SELECT key FROM entries WHERE cat <> 0 AND id % 100 = 7"))) {
                while (q.next()) {
                    const QString k = q.value(0).toString();
                    QSet<QString> seen;
                    for (qsizetype i = 0; i + 6 <= k.size(); ++i) {
                        const QString g = k.mid(i, 6);
                        if (allLetters(g))
                            seen.insert(g);
                    }
                    for (const QString &g : std::as_const(seen))
                        ++six[g];
                }
            }
            // The generator uses a small vocabulary, so no piece is unique: take the least frequent one.
            int fewest = 1 << 30;
            for (auto it = six.cbegin(); it != six.cend(); ++it) {
                if (it.value() < fewest || (it.value() == fewest && it.key() < w.rare)) {
                    fewest = it.value();
                    w.rare = it.key();
                }
            }
        }
    }
    QSqlDatabase::removeDatabase(name);
    return w;
}

std::u16string u16Of(const QString &s)
{
    return std::u16string(reinterpret_cast<const char16_t *>(s.utf16()), static_cast<std::size_t>(s.size()));
}

/// Size of the search table: copies the database, drops the table, compacts, compares the file sizes.
qint64 searchTableBytes(const QString &file, const QString &workDir)
{
    const QString copy = workDir + QStringLiteral("/ftscopy.db");
    if (!QFile::copy(file, copy))
        return -1;
    qint64 result = -1;
    const QString name = QStringLiteral("bench_ftscopy");
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
        db.setDatabaseName(copy);
        if (db.open()) {
            {
                QSqlQuery q(db);
                if (q.exec(QStringLiteral("DROP TABLE entries_fts")) && q.exec(QStringLiteral("VACUUM"))) {
                    q.finish();
                    db.close();
                    result = fileSizeOrZero(file) - fileSizeOrZero(copy);
                }
            }
        }
    }
    QSqlDatabase::removeDatabase(name);
    QFile::remove(copy);
    QFile::remove(copy + QStringLiteral("-wal"));
    QFile::remove(copy + QStringLiteral("-shm"));
    return result;
}

struct BenchOutcome {
    double scanRate = 0.0;
    double p95CategoryMs = 0.0;
    double p95AllMs = 0.0;
};

} // namespace

class TstIndexBench : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void appendRateRowsRefreshAndSize();
    void orderBench();
    void bigBench();

private:
    void runBench(int rows, const QString &label, BenchOutcome &outcome);
    void searchBench(const QString &file, const QString &workDir, int rows, const QString &label);
};

/// Spins until the view has prepared all positions; false after 5 s.
static bool waitReady(core::IEntryView &view)
{
    QElapsedTimer t;
    t.start();
    while (!view.ready()) {
        if (t.elapsed() > 5000)
            return false;
        QTest::qWait(1);
    }
    return true;
}

void TstIndexBench::initTestCase()
{
#if defined(_MSC_VER) && defined(_DEBUG)
    // A failed CRT assertion must print to stderr and fail the test, never open a dialog.
    for (int type : {_CRT_ASSERT, _CRT_ERROR}) {
        _CrtSetReportMode(type, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
        _CrtSetReportFile(type, _CRTDBG_FILE_STDERR);
    }
#endif
}

void TstIndexBench::runBench(int rows, const QString &label, BenchOutcome &outcome)
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("bench.db"));
    const QString wal = file + QStringLiteral("-wal");

    NameGen names(2026);
    std::uint64_t counter = 0;
    qint64 appendNs = 0;
    qint64 beginNs = 0;
    qint64 finishNs = 0;
    qint64 peakWal = 0;
    {
        auto store = IndexStore::open(file);
        QVERIFY(store);
        QElapsedTimer t;
        t.start();
        const auto v = store->beginVolume({u"D:\\", u"bench", 1});
        beginNs = t.nsecsElapsed();
        QVERIFY(v != 0);

        for (int done = 0; done < rows; done += kBatchSize) {
            std::vector<ScanRecord> batch;
            batch.reserve(kBatchSize);
            for (int i = 0; i < kBatchSize && done + i < rows; ++i) {
                batch.push_back(names.next(counter));
                // A few unique names, so that a really rare 6-letter word exists in the data.
                if (counter % 60000 == 7 && batch.back().category != Category::Folder)
                    batch.back().name = u"quartz needle.dat";
            }
            t.restart();
            const bool ok = store->appendBatch(v, batch);
            appendNs += t.nsecsElapsed();
            QVERIFY(ok);
            peakWal = std::max(peakWal, fileSizeOrZero(wal));
        }
        t.restart();
        const bool finished = store->finishVolume(v);
        finishNs = t.nsecsElapsed();
        QVERIFY(finished);
        peakWal = std::max(peakWal, fileSizeOrZero(wal));
    }
    const double totalSec = static_cast<double>(beginNs + appendNs + finishNs) / 1e9;
    outcome.scanRate = static_cast<double>(rows) / totalSec;
    qInfo().noquote() << QStringLiteral("BENCH[%1] first scan of %2 records: begin %3 ms, append %4 ms (%5 records/s), "
                                        "finish %6 ms, total %7 s = %8 records/s; peak WAL %9 bytes; peak working set %10 MB")
                             .arg(label).arg(rows).arg(beginNs / 1000000).arg(appendNs / 1000000)
                             .arg(static_cast<double>(rows) / (static_cast<double>(appendNs) / 1e9), 0, 'f', 0)
                             .arg(finishNs / 1000000).arg(totalSec, 0, 'f', 1).arg(outcome.scanRate, 0, 'f', 0)
                             .arg(peakWal).arg(peakWorkingSetMb(), 0, 'f', 0);

    const qint64 bytes = fileSizeOrZero(file);
    qInfo().noquote() << QStringLiteral("BENCH[%1] size: %2 bytes for %3 entries = %4 bytes/entry")
                             .arg(label).arg(bytes).arg(rows).arg(static_cast<double>(bytes) / rows, 0, 'f', 1);
#ifdef NDEBUG
    QVERIFY2(static_cast<double>(bytes) / rows < 600.0, "database larger than 600 bytes per entry");
#endif
    if (rows >= kBigRows || qEnvironmentVariableIsSet("ACCIO_BENCH_DBSTAT"))
        printSizeBreakdown(file);

    // A second drive scanned into the library that already holds the first one.
    int extra = 0;
    if (rows >= kBigRows || qEnvironmentVariableIsSet("ACCIO_BENCH_SECOND")) {
        extra = rows / 5;
        auto store = IndexStore::open(file);
        QVERIFY(store);
        QElapsedTimer t;
        t.start();
        const auto v = store->beginVolume({u"E:\\", u"second", 2});
        const qint64 b2 = t.nsecsElapsed();
        QVERIFY(v != 0);
        qint64 a2 = 0;
        qint64 peak2 = 0;
        for (int done = 0; done < extra; done += kBatchSize) {
            std::vector<ScanRecord> batch;
            for (int i = 0; i < kBatchSize && done + i < extra; ++i)
                batch.push_back(names.next(counter));
            t.restart();
            const bool ok = store->appendBatch(v, batch);
            a2 += t.nsecsElapsed();
            QVERIFY(ok);
            peak2 = std::max(peak2, fileSizeOrZero(wal));
        }
        t.restart();
        QVERIFY(store->finishVolume(v));
        const qint64 f2 = t.nsecsElapsed();
        peak2 = std::max(peak2, fileSizeOrZero(wal));
        const double total2 = static_cast<double>(b2 + a2 + f2) / 1e9;
        qInfo().noquote() << QStringLiteral("BENCH[%1] second volume of %2 records: begin %3 ms, append %4 ms, finish %5 ms, "
                                            "total %6 s = %7 records/s; peak WAL %8 bytes")
                                 .arg(label).arg(extra).arg(b2 / 1000000).arg(a2 / 1000000).arg(f2 / 1000000)
                                 .arg(total2, 0, 'f', 1).arg(static_cast<double>(extra) / total2, 0, 'f', 0).arg(peak2);
    }

    auto reader = IndexStore::openReader(file);
    QVERIFY(reader);
    const core::LibraryCounts counts = reader->counts();
    QCOMPARE(counts.totalFiles() + counts.count(Category::Folder), qint64(rows + extra));
    Category largest = Category::Image;
    for (int c = 1; c < core::kCategoryCount; ++c) {
        if (counts.entries[static_cast<std::size_t>(c)] > counts.count(largest))
            largest = static_cast<Category>(c);
    }

    struct ViewCase {
        const char *name;
        core::ViewSpec spec;
    };
    for (const ViewCase &vc : {ViewCase{"largest category", {largest}}, ViewCase{"All view", {std::nullopt}}}) {
        QElapsedTimer timer;
        timer.start();
        auto view = reader->openView(vc.spec);
        QVERIFY(view);
        const double firstRefreshMs = static_cast<double>(timer.nsecsElapsed()) / 1e6;
        const std::int64_t n = view->rowCount();
        QVERIFY(n > 1000);

        std::vector<double> refreshMs;
        for (int i = 0; i < 3; ++i) {
            timer.restart();
            view->refresh();
            refreshMs.push_back(static_cast<double>(timer.nsecsElapsed()) / 1e6);
        }
        std::sort(refreshMs.begin(), refreshMs.end());
        QVERIFY(waitReady(*view));

        // Warm up the page cache with one pass over random windows, then measure.
        std::vector<double> ms;
        for (int pass = 0; pass < 2; ++pass) {
            ms.clear();
            std::mt19937 p(77);
            for (int i = 0; i < 1000; ++i) {
                const auto first = static_cast<std::int64_t>(p() % static_cast<unsigned>(n - 100));
                timer.restart();
                const auto got = view->rows(first, 100);
                ms.push_back(static_cast<double>(timer.nsecsElapsed()) / 1e6);
                QCOMPARE(got.size(), std::size_t(100));
            }
        }
        const double p50 = percentile(ms, 50);
        const double p95 = percentile(ms, 95);
        qInfo().noquote() << QStringLiteral("BENCH[%1] %2 (%3 rows): refresh creation %4 ms, median of 3 %5 ms; "
                                            "rows(first,100) p50 %6 ms, p95 %7 ms, max %8 ms")
                                 .arg(label).arg(QLatin1String(vc.name)).arg(n).arg(firstRefreshMs, 0, 'f', 1)
                                 .arg(refreshMs[1], 0, 'f', 1).arg(p50, 0, 'f', 3).arg(p95, 0, 'f', 3)
                                 .arg(ms.back(), 0, 'f', 3);
        (vc.spec.category ? outcome.p95CategoryMs : outcome.p95AllMs) = p95;
    }

    searchBench(file, dir.path(), rows + extra, label);
}

void TstIndexBench::appendRateRowsRefreshAndSize()
{
    BenchOutcome o;
    runBench(kRows, QStringLiteral("%1 rows").arg(kRows), o);
#ifdef NDEBUG
    QVERIFY2(o.scanRate >= kMinRecordsPerSecond,
             qPrintable(QStringLiteral("first scan only %1 records/s").arg(o.scanRate, 0, 'f', 0)));
    QVERIFY2(o.p95CategoryMs < 5.0, "rows() p95 not under 5 ms (largest category)");
    QVERIFY2(o.p95AllMs < 5.0, "rows() p95 not under 5 ms (All view)");
#else
    Q_UNUSED(o)
#endif
}

void TstIndexBench::bigBench()
{
    if (qgetenv("ACCIO_BIG_BENCH") != "1")
        QSKIP("set ACCIO_BIG_BENCH=1 to run the 1,000,000 record measurement");
    BenchOutcome o;
    runBench(kBigRows, QStringLiteral("1M rows"), o);
    QVERIFY(o.scanRate > 0.0);
}


void TstIndexBench::searchBench(const QString &file, const QString &workDir, int rows, const QString &label)
{
    auto reader = IndexStore::openReader(file);
    QVERIFY(reader);
    const BenchWords w = pickWords(file);
    QVERIFY(!w.common.isEmpty() && !w.rare.isEmpty());

    auto timeQuery = [&](const QString &text, int runs, core::SearchResult *last) {
        std::vector<double> ms;
        std::atomic<bool> cancel{false};
        core::SearchSpec spec;
        spec.text = u16Of(text);
        for (int i = 0; i < runs; ++i) {
            QElapsedTimer t;
            t.start();
            core::SearchResult res = reader->search(spec, cancel);
            ms.push_back(static_cast<double>(t.nsecsElapsed()) / 1e6);
            if (last)
                *last = std::move(res);
        }
        return ms;
    };
    auto totalMatches = [](const core::SearchResult &r) {
        qint64 n = 0;
        for (const auto v : r.matches)
            n += v;
        return n;
    };

    core::SearchResult res;
    auto common = timeQuery(w.common, 41, &res);
    const qint64 commonMatches = totalMatches(res);
    const double commonP95 = percentile(common, 95);
    qInfo().noquote() << QStringLiteral("BENCH[%1] search \"%2\" (3 letters, %3 matches = %4 percent of %5 records, %6 rows returned): "
                                        "p50 %7 ms, p95 %8 ms, max %9 ms")
                             .arg(label, w.common).arg(commonMatches)
                             .arg(100.0 * static_cast<double>(commonMatches) / rows, 0, 'f', 2).arg(rows).arg(res.rows.size())
                             .arg(percentile(common, 50), 0, 'f', 1).arg(commonP95, 0, 'f', 1).arg(common.back(), 0, 'f', 1);

    // A frequent 6-letter piece of the data (for information), then the rare word planted by runBench().
    auto piece = timeQuery(w.rare, 21, &res);
    qInfo().noquote() << QStringLiteral("BENCH[%1] search of the least frequent 6-letter piece (%2 matches): p50 %3 ms, p95 %4 ms")
                             .arg(label).arg(totalMatches(res)).arg(percentile(piece, 50), 0, 'f', 1).arg(percentile(piece, 95), 0, 'f', 1);
    const QString needle = QStringLiteral("quartz");
    auto rare = timeQuery(needle, 41, &res);
    const qint64 rareMatches = totalMatches(res);
    const double rareP95 = percentile(rare, 95);
    qInfo().noquote() << QStringLiteral("BENCH[%1] search \"%2\" (6 letters, %3 matches): p50 %4 ms, p95 %5 ms, max %6 ms")
                             .arg(label, needle).arg(rareMatches).arg(percentile(rare, 50), 0, 'f', 1).arg(rareP95, 0, 'f', 1)
                             .arg(rare.back(), 0, 'f', 1);
    QVERIFY(rareMatches >= 1);

    const QString one = QStringLiteral("e");
    auto oneLetter = timeQuery(one, 3, &res);
    qInfo().noquote() << QStringLiteral("BENCH[%1] search \"e\" (1 letter, %2 matches, %3 rows returned): median of 3 %4 ms, max %5 ms")
                             .arg(label).arg(totalMatches(res)).arg(res.rows.size()).arg(percentile(oneLetter, 50), 0, 'f', 1)
                             .arg(oneLetter.back(), 0, 'f', 1);
    auto twoLetter = timeQuery(QStringLiteral("zq"), 3, &res);
    qInfo().noquote() << QStringLiteral("BENCH[%1] search \"zq\" (2 letters, scan path, %2 matches): median of 3 %3 ms")
                             .arg(label).arg(totalMatches(res)).arg(percentile(twoLetter, 50), 0, 'f', 1);

    // Cancel latency: the flag is set 15 ms after the start; the time until search() returns is measured.
    double worstCancelMs = 0.0;
    int cancelledRuns = 0;
    for (const QString &text : {one, QStringLiteral("zq"), QStringLiteral("e z")}) {
        for (int i = 0; i < 5; ++i) {
            std::atomic<bool> cancel{false};
            std::atomic<bool> ready{false};
            std::atomic<qint64> doneNs{0};
            std::atomic<bool> wasCancelled{false};
            std::thread t([&] {
                auto r = IndexStore::openReader(file);
                if (!r) {
                    ready = true;
                    return;
                }
                core::SearchSpec spec;
                spec.text = u16Of(text);
                ready = true;
                const auto res2 = r->search(spec, cancel);
                wasCancelled = res2.cancelled;
                doneNs = std::chrono::steady_clock::now().time_since_epoch().count();
            });
            while (!ready)
                std::this_thread::yield();
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
            const qint64 setNs = std::chrono::steady_clock::now().time_since_epoch().count();
            cancel = true;
            t.join();
            if (wasCancelled) {
                ++cancelledRuns;
                worstCancelMs = std::max(worstCancelMs, static_cast<double>(doneNs - setNs) / 1e6);
            }
        }
    }
    qInfo().noquote() << QStringLiteral("BENCH[%1] cancel latency: worst %2 ms over %3 cancelled searches (of 15)")
                             .arg(label).arg(worstCancelMs, 0, 'f', 1).arg(cancelledRuns);

    if (rows >= kBigRows || qEnvironmentVariableIsSet("ACCIO_BENCH_DBSTAT")) {
        const QStorageInfo disk(workDir);
        if (disk.bytesAvailable() > fileSizeOrZero(file) * 3) {
            const qint64 fts = searchTableBytes(file, workDir);
            qInfo().noquote() << QStringLiteral("BENCH[%1] search table: %2 bytes = %3 bytes/entry (database file %4 bytes)")
                                     .arg(label).arg(fts).arg(static_cast<double>(fts) / rows, 0, 'f', 1).arg(fileSizeOrZero(file));
        } else {
            qInfo().noquote() << QStringLiteral("BENCH[%1] search table size not measured: not enough free disk space").arg(label);
        }
    }

#ifdef NDEBUG
    QVERIFY2(commonP95 < 100.0, qPrintable(QStringLiteral("3-letter search p95 %1 ms").arg(commonP95)));
    QVERIFY2(rareP95 < 20.0, qPrintable(QStringLiteral("6-letter search p95 %1 ms").arg(rareP95)));
    QVERIFY2(cancelledRuns > 0, "no search was cancelled while running");
    QVERIFY2(worstCancelMs < 50.0, qPrintable(QStringLiteral("cancel took %1 ms").arg(worstCancelMs)));
#else
    Q_UNUSED(commonP95)
    Q_UNUSED(rareP95)
#endif
}

void TstIndexBench::orderBench()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("orders.db"));
    {
        auto store = IndexStore::open(file);
        QVERIFY(store);
        const auto v = store->beginVolume({u"D:\\", u"orders", 1});
        QVERIFY(v != 0);
        NameGen names(4711);
        std::uint64_t counter = 0;
        for (int done = 0; done < kRows; done += kBatchSize) {
            std::vector<ScanRecord> batch;
            for (int i = 0; i < kBatchSize && done + i < kRows; ++i) {
                ScanRecord r = names.next(counter);
                if (r.category != Category::Folder)
                    r.category = Category::Image; // every file in one category
                batch.push_back(std::move(r));
            }
            QVERIFY(store->appendBatch(v, batch));
        }
        QVERIFY(store->finishVolume(v));
    }
    auto reader = IndexStore::openReader(file);
    QVERIFY(reader);

    {
        // Opening a view must not walk the rows on the calling thread.
        QElapsedTimer timer;
        timer.start();
        auto view = reader->openView({Category::Image});
        const double openMs = static_cast<double>(timer.nsecsElapsed()) / 1e6;
        QVERIFY(view);
        timer.restart();
        const auto head = view->rows(0, 100);
        const double headMs = static_cast<double>(timer.nsecsElapsed()) / 1e6;
        const bool readyAtOnce = view->ready();
        QElapsedTimer sinceOpen;
        sinceOpen.start();
        QVERIFY(waitReady(*view));
        const double readyMs = openMs + static_cast<double>(sinceOpen.nsecsElapsed()) / 1e6;
        qInfo().noquote() << QStringLiteral("BENCH[open %1 rows] openView on the calling thread %2 ms; "
                                            "rows(0,100) right after open %3 ms (%4 rows, ready at once: %5); "
                                            "ready() after %6 ms")
                                 .arg(view->rowCount()).arg(openMs, 0, 'f', 2).arg(headMs, 0, 'f', 2)
                                 .arg(head.size()).arg(readyAtOnce ? QStringLiteral("yes") : QStringLiteral("no"))
                                 .arg(readyMs, 0, 'f', 1);
        QCOMPARE(head.size(), std::size_t(100));
#ifdef NDEBUG
        QVERIFY2(openMs < 16.0, qPrintable(QStringLiteral("openView took %1 ms").arg(openMs)));
#endif
    }

    const char *orderNames[] = {"name A-Z", "name Z-A", "newest first", "oldest first", "largest first", "smallest first"};
    const core::SortOrder orders[] = {core::SortOrder::NameAscending, core::SortOrder::NameDescending, core::SortOrder::NewestFirst,
                                      core::SortOrder::OldestFirst,   core::SortOrder::LargestFirst,   core::SortOrder::SmallestFirst};
    const std::int64_t halfWay = 1700000000000 + 50000000;
    double worstP95 = 0.0;
    struct Case {
        bool all;
        std::int64_t since;
    };
    for (const Case c : {Case{false, 0}, Case{true, 0}, Case{false, halfWay}}) {
        for (int o = 0; o < 6; ++o) {
            core::ViewSpec spec;
            if (!c.all)
                spec.category = Category::Image;
            spec.order = orders[o];
            spec.modifiedSinceMs = c.since;
            QElapsedTimer timer;
            timer.start();
            auto view = reader->openView(spec);
            QVERIFY(view);
            const double openMs = static_cast<double>(timer.nsecsElapsed()) / 1e6;
            const std::int64_t n = view->rowCount();
            QVERIFY(n > 1000);
            QVERIFY(waitReady(*view));
            std::vector<double> ms;
            for (int pass = 0; pass < 2; ++pass) {
                ms.clear();
                std::mt19937 p(77);
                for (int i = 0; i < 1000; ++i) {
                    const auto first = static_cast<std::int64_t>(p() % static_cast<unsigned>(n - 100));
                    timer.restart();
                    const auto got = view->rows(first, 100);
                    ms.push_back(static_cast<double>(timer.nsecsElapsed()) / 1e6);
                    QCOMPARE(got.size(), std::size_t(100));
                }
            }
            const double p95 = percentile(ms, 95);
            if (c.since == 0)
                worstP95 = std::max(worstP95, p95);
            qInfo().noquote() << QStringLiteral("BENCH[orders %1 rows] %2 %3%4 (%5 rows): open+checkpoints %6 ms; "
                                                "rows(first,100) p50 %7 ms, p95 %8 ms, max %9 ms")
                                     .arg(kRows).arg(c.all ? QStringLiteral("All view") : QStringLiteral("one category"))
                                     .arg(QLatin1String(orderNames[o]))
                                     .arg(c.since ? QStringLiteral(", modified in the later half") : QString()).arg(n)
                                     .arg(openMs, 0, 'f', 1).arg(percentile(ms, 50), 0, 'f', 3).arg(p95, 0, 'f', 3)
                                     .arg(ms.back(), 0, 'f', 3);
        }
    }
#ifdef NDEBUG
    QVERIFY2(worstP95 < 5.0, qPrintable(QStringLiteral("rows() p95 %1 ms for some sort order").arg(worstP95)));
#else
    Q_UNUSED(worstP95)
#endif
}

QTEST_GUILESS_MAIN(TstIndexBench)
#include "tst_indexbench.moc"
