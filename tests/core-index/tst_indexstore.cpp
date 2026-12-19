#include "accio/index/IndexStore.h"
#include "accio/text/NameText.h"

// Private query text, so the plan test checks the very statements the views run.
#include "../../modules/core-index/src/ScanTuning.h"
#include "../../modules/core-index/src/ViewSql.h"

#include <QDir>
#include <QElapsedTimer>
#include <QStringList>
#include <QFile>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTest>
#include <QVariant>

#if defined(_MSC_VER) && defined(_DEBUG)
#include <crtdbg.h>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <thread>
#include <vector>

using namespace accio;
using core::Category;
using core::EntryRow;
using core::ScanRecord;
using index::IndexStore;
using index::OpenStatus;

namespace {

QString qs(const std::u16string &s)
{
    return QString::fromUtf16(s.data(), static_cast<qsizetype>(s.size()));
}

std::u16string u16(const QString &s)
{
    return std::u16string(reinterpret_cast<const char16_t *>(s.utf16()), static_cast<std::size_t>(s.size()));
}

core::FileId fidOf(std::uint64_t n)
{
    core::FileId id;
    for (int i = 0; i < 8; ++i)
        id.bytes[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>((n >> (8 * i)) & 0xFF);
    return id;
}

/// Hands out unique file ids and builds records.
struct Maker {
    std::uint64_t counter = 0;

    ScanRecord make(const std::u16string &name, Category cat, std::int64_t size = 0, core::FileId parent = {},
                    std::uint32_t flags = 0)
    {
        ScanRecord r;
        r.fid = fidOf(++counter);
        r.parentFid = parent;
        r.name = name;
        r.size = size;
        r.mtimeMs = 1000 + static_cast<std::int64_t>(counter);
        r.ctimeMs = 500;
        r.category = cat;
        r.flags = flags;
        return r;
    }
};

/// A second, independent connection used only to check what the store wrote.
class TestDb {
public:
    explicit TestDb(const QString &file)
    {
        static std::atomic<int> counter{0};
        m_name = QStringLiteral("tst_index_%1").arg(counter.fetch_add(1));
        m_db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_name);
        m_db.setDatabaseName(file);
        m_open = m_db.open();
    }
    ~TestDb()
    {
        m_db = QSqlDatabase();
        QSqlDatabase::removeDatabase(m_name);
    }
    bool isOpen() const { return m_open; }
    QSqlDatabase &db() { return m_db; }

private:
    QString m_name;
    QSqlDatabase m_db;
    bool m_open = false;
};

/// Spins until the view has prepared all positions; false after 5 s.
bool waitReady(core::IEntryView &view)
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

std::vector<EntryRow> allRows(core::IEntryView &view)
{
    waitReady(view);
    return view.rows(0, static_cast<int>(view.rowCount()));
}

std::vector<core::EntryId> idsOf(const std::vector<EntryRow> &rows)
{
    std::vector<core::EntryId> ids;
    for (const EntryRow &r : rows)
        ids.push_back(r.id);
    return ids;
}

core::VolumeInfo volume(const QString &root, std::uint32_t serial = 1)
{
    return {u16(root), u"label", serial};
}

std::string keyOf(const std::u16string &name)
{
    return text::sortKeyBytes(QStringView(name.data(), static_cast<qsizetype>(name.size())));
}

constexpr core::SortOrder kAllOrders[] = {core::SortOrder::NameAscending, core::SortOrder::NameDescending,
                                         core::SortOrder::NewestFirst,   core::SortOrder::OldestFirst,
                                         core::SortOrder::LargestFirst,  core::SortOrder::SmallestFirst};

} // namespace

class TstIndexStore : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void openStatuses();
    void countsExact();
    void countsProperty();
    void batchAtomicUnknownVolume();
    void beginVolumeSameVolume();
    void viewOrder();
    void viewWindows();
    void allFilesView();
    void snapshotRule();
    void readerOnOtherThread();
    void fullPath();
    void queryPlan();
    void persistence();
    void bulkLoadPhases();
    void crashLeavesRecoverableDatabase();
    void laterScansAndOverlappingScans();
    void sortOrders();
    void modifiedSince();
    void searchBasics();
    void searchCategoriesLimitAndOrder();
    void searchCancel();
    void searchCategoryMask();
    void searchIncludeFolders();
    void searchDuringScanIsEmpty();
    void searchEqualsBruteForce();
    void volumesSummary();
    void overlappingScansKeepSearchComplete();
    void removeEntryRules();
    void removeVolumeRules();
    void removeSeenWholeByOtherConnection();
    void crashKeepsSearchWorking();
    void scanSessionBuildsIndexesOnce();
    void backgroundPass();
    void backgroundPassCancelsFast();
    void dateCountUsesDateIndex();
    void deltaUpsertRenameAndCategoryChange();
    void deltaRecursiveSubtreeDelete();
    void journalAnchorAndFolderStamps();
    void findFileIdByPathLookup();
    void folderSizesComputedOnScanAndSortedBySize();
    void folderSizesUpdatedOnDeltaAndRemove();
    void folderSizesCycleSafe();
};

void TstIndexStore::initTestCase()
{
#if defined(_MSC_VER) && defined(_DEBUG)
    // A failed CRT assertion must print to stderr and fail the test, never open a dialog.
    for (int type : {_CRT_ASSERT, _CRT_ERROR}) {
        _CrtSetReportMode(type, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
        _CrtSetReportFile(type, _CRTDBG_FILE_STDERR);
    }
#endif
}

void TstIndexStore::openStatuses()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("a.db"));
    OpenStatus status = OpenStatus::Failed;
    Maker m;

    {
        auto store = IndexStore::open(file, &status);
        QVERIFY(store);
        QCOMPARE(status, OpenStatus::Created);
    }
    {
        auto store = IndexStore::open(file, &status);
        QVERIFY(store);
        QCOMPARE(status, OpenStatus::Opened);
    }

    // 4 KB of random bytes.
    {
        QFile f(file);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        std::mt19937 gen(7);
        QByteArray junk;
        for (int i = 0; i < 4096; ++i)
            junk.append(static_cast<char>(gen() & 0xFF));
        f.write(junk);
    }
    {
        auto store = IndexStore::open(file, &status);
        QVERIFY(store);
        QCOMPARE(status, OpenStatus::RebuiltCorrupt);
        const auto v = store->beginVolume(volume(QStringLiteral("D:\\")));
        QVERIFY(v != 0);
        const std::vector<ScanRecord> batch{m.make(u"x", Category::Image, 5)};
        QVERIFY(store->appendBatch(v, batch));
    }

    // A zero-byte file is a valid empty database without a meta table.
    {
        QVERIFY(QFile::remove(file));
        QFile f(file);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.close();
        auto store = IndexStore::open(file, &status);
        QVERIFY(store);
        QCOMPARE(status, OpenStatus::RebuiltCorrupt);
        QVERIFY(store->beginVolume(volume(QStringLiteral("D:\\"))) != 0);
    }

    // Another schema version, changed by hand through a separate connection.
    for (const char *key : {"schema_version", "key_version"}) {
        {
            TestDb t(file);
            QVERIFY(t.isOpen());
            QSqlQuery q(t.db());
            QVERIFY(q.exec(QStringLiteral("UPDATE meta SET value = '999' WHERE key = '%1'")
                               .arg(QLatin1String(key))));
        }
        auto store = IndexStore::open(file, &status);
        QVERIFY(store);
        QCOMPARE(status, OpenStatus::RebuiltVersion);
        const auto v = store->beginVolume(volume(QStringLiteral("D:\\")));
        QVERIFY(v != 0);
        const std::vector<ScanRecord> batch{m.make(u"y", Category::Audio, 5)};
        QVERIFY(store->appendBatch(v, batch));
    }
    {
        // The rebuilt database is empty and valid.
        auto store = IndexStore::open(file, &status);
        QVERIFY(store);
        QCOMPARE(status, OpenStatus::Opened);
    }

    // The parent folder must exist.
    status = OpenStatus::Created;
    auto missing = IndexStore::open(dir.filePath(QStringLiteral("no-such-folder/a.db")), &status);
    QVERIFY(!missing);
    QCOMPARE(status, OpenStatus::Failed);
}

void TstIndexStore::countsExact()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("a.db"));
    auto store = IndexStore::open(file);
    QVERIFY(store);
    Maker m;

    const auto v = store->beginVolume(volume(QStringLiteral("D:\\")));
    QVERIFY(v != 0);
    std::vector<ScanRecord> b1{m.make(u"d1", Category::Folder), m.make(u"a.jpg", Category::Image, 100),
                               m.make(u"b.jpg", Category::Image, 50), m.make(u"c.mp3", Category::Audio, 7)};
    std::vector<ScanRecord> b2{m.make(u"d2", Category::Folder), m.make(u"e.jpg", Category::Image, 1),
                               m.make(u"f.zip", Category::Archive, 1000), m.make(u"g.bin", Category::Other, 3)};
    QVERIFY(store->appendBatch(v, b1));
    QVERIFY(store->appendBatch(v, b2));
    QVERIFY(store->finishVolume(v));

    auto reader = IndexStore::openReader(file);
    QVERIFY(reader);
    core::LibraryCounts expected;
    expected.entries[0] = 2;
    expected.entries[1] = 3;
    expected.bytes[1] = 151;
    expected.entries[3] = 1;
    expected.bytes[3] = 7;
    expected.entries[5] = 1;
    expected.bytes[5] = 1000;
    expected.entries[6] = 1;
    expected.bytes[6] = 3;
    const core::LibraryCounts got = reader->counts();
    QVERIFY(got == expected);
    QCOMPARE(got.totalFiles(), qint64(6));
    QCOMPARE(got.count(Category::Folder), qint64(2));

    // A second volume adds to the sums.
    const auto v2 = store->beginVolume(volume(QStringLiteral("E:\\"), 2));
    QVERIFY(v2 != 0 && v2 != v);
    std::vector<ScanRecord> b3{m.make(u"h.jpg", Category::Image, 9)};
    QVERIFY(store->appendBatch(v2, b3));
    const core::LibraryCounts got2 = reader->counts();
    QCOMPARE(got2.count(Category::Image), qint64(4));
    QCOMPARE(got2.bytes[1], qint64(160));
    QVERIFY(!store->finishVolume(core::VolumeId(9999)));
}

void TstIndexStore::countsProperty()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("a.db"));
    auto store = IndexStore::open(file);
    QVERIFY(store);
    const auto v = store->beginVolume(volume(QStringLiteral("D:\\")));
    QVERIFY(v != 0);

    std::mt19937 gen(12345);
    Maker m;
    for (int b = 0; b < 20; ++b) {
        std::vector<ScanRecord> batch;
        const int n = 1 + static_cast<int>(gen() % 400);
        for (int i = 0; i < n; ++i) {
            std::u16string name;
            const int len = 1 + static_cast<int>(gen() % 12);
            for (int k = 0; k < len; ++k)
                name.push_back(static_cast<char16_t>(u'a' + gen() % 26));
            batch.push_back(m.make(name, static_cast<Category>(gen() % core::kCategoryCount),
                                   static_cast<std::int64_t>(gen() % 100000)));
        }
        QVERIFY(store->appendBatch(v, batch));
    }

    auto reader = IndexStore::openReader(file);
    QVERIFY(reader);
    const core::LibraryCounts got = reader->counts();

    core::LibraryCounts expected;
    {
        TestDb t(file);
        QVERIFY(t.isOpen());
        QSqlQuery q(t.db());
        QVERIFY(q.exec(QStringLiteral("SELECT cat, COUNT(*), SUM(size) FROM entries GROUP BY cat")));
        while (q.next()) {
            const auto cat = static_cast<std::size_t>(q.value(0).toInt());
            expected.entries[cat] = q.value(1).toLongLong();
            expected.bytes[cat] = q.value(2).toLongLong();
        }
    }
    QVERIFY(got == expected);
    QVERIFY(got.totalFiles() > 0);
}

void TstIndexStore::batchAtomicUnknownVolume()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("a.db"));
    auto store = IndexStore::open(file);
    QVERIFY(store);
    Maker m;
    const std::vector<ScanRecord> batch{m.make(u"a", Category::Image, 1), m.make(u"b", Category::Image, 2)};
    QVERIFY(!store->appendBatch(core::VolumeId(42), batch));
    QVERIFY(store->appendBatch(core::VolumeId(42), {}) == false);

    auto reader = IndexStore::openReader(file);
    QVERIFY(reader);
    QVERIFY(reader->counts() == core::LibraryCounts{});
    auto view = reader->openView({Category::Image});
    QVERIFY(view);
    QCOMPARE(view->rowCount(), qint64(0));

    // An empty batch for a known volume is fine; a bad category rolls the whole batch back.
    const auto v = store->beginVolume(volume(QStringLiteral("D:\\")));
    QVERIFY(store->appendBatch(v, {}));
    std::vector<ScanRecord> bad{m.make(u"a", Category::Image, 1), m.make(u"b", Category::Image, 2)};
    bad.back().category = static_cast<Category>(99);
    QVERIFY(!store->appendBatch(v, bad));
    QVERIFY(reader->counts() == core::LibraryCounts{});
    view->refresh();
    QCOMPARE(view->rowCount(), qint64(0));
}

void TstIndexStore::beginVolumeSameVolume()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("a.db"));
    auto store = IndexStore::open(file);
    QVERIFY(store);
    Maker m;

    const auto a = store->beginVolume(volume(QStringLiteral("D:\\"), 77));
    const auto other = store->beginVolume(volume(QStringLiteral("D:\\"), 78));
    QVERIFY(a != 0 && other != 0 && a != other);
    const std::vector<ScanRecord> ba{m.make(u"one.jpg", Category::Image, 10), m.make(u"two.jpg", Category::Image, 20)};
    const std::vector<ScanRecord> bo{m.make(u"three.jpg", Category::Image, 30)};
    QVERIFY(store->appendBatch(a, ba));
    QVERIFY(store->appendBatch(other, bo));
    QVERIFY(store->finishVolume(a));
    QVERIFY(store->finishVolume(other));

    auto reader = IndexStore::openReader(file);
    QVERIFY(reader);
    QCOMPARE(reader->counts().count(Category::Image), qint64(3));

    // Same serial, same path in another letter case: the same volume.
    const auto again = store->beginVolume(volume(QStringLiteral("d:\\"), 77));
    QCOMPARE(again, a);
    const core::LibraryCounts c = reader->counts();
    QCOMPARE(c.count(Category::Image), qint64(1));
    QCOMPARE(c.bytes[1], qint64(30));

    // The new scan starts incomplete and the second scan can be stored again.
    const std::vector<ScanRecord> again2{m.make(u"four.jpg", Category::Image, 5)};
    QVERIFY(store->appendBatch(again, again2));
    QCOMPARE(reader->counts().count(Category::Image), qint64(2));

    // Lists are read after the scan has finished (every scan runs without the list indexes, see
    // ScanTuning.h). The entry of the other volume is still there, next to the new one.
    QVERIFY(store->finishVolume(again));
    auto view = reader->openView({Category::Image});
    QVERIFY(view);
    const auto rows = allRows(*view);
    QCOMPARE(rows.size(), std::size_t(2));
    QCOMPARE(qs(rows[0].name), QStringLiteral("four.jpg"));
    QCOMPARE(rows[0].volume, again);
    QCOMPARE(qs(rows[1].name), QStringLiteral("three.jpg"));
    QCOMPARE(rows[1].volume, other);
}

void TstIndexStore::viewOrder()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("a.db"));
    auto store = IndexStore::open(file);
    QVERIFY(store);
    Maker m;
    const auto v = store->beginVolume(volume(QStringLiteral("D:\\")));

    const std::vector<std::u16string> names{u"b", u"a", u"B", u"10", u"9", u"\u0628", u"\u0627", u"a", u"b"};
    std::vector<ScanRecord> batch;
    for (const auto &n : names)
        batch.push_back(m.make(n, Category::Document, 1));
    QVERIFY(store->appendBatch(v, batch));
    QVERIFY(store->finishVolume(v));

    std::vector<std::size_t> order(names.size());
    for (std::size_t i = 0; i < order.size(); ++i)
        order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](std::size_t x, std::size_t y) {
        return keyOf(names[x]) < keyOf(names[y]);
    });

    auto reader = IndexStore::openReader(file);
    QVERIFY(reader);
    auto view = reader->openView({Category::Document});
    QVERIFY(view);
    const auto rows = allRows(*view);
    QCOMPARE(rows.size(), names.size());
    for (std::size_t i = 0; i < rows.size(); ++i)
        QCOMPARE(qs(rows[i].name), qs(names[order[i]]));
    // Equal names keep insertion order (ids rise).
    for (std::size_t i = 1; i < rows.size(); ++i) {
        if (rows[i].name == rows[i - 1].name)
            QVERIFY(rows[i].id > rows[i - 1].id);
    }
    // The other fields come back as stored.
    QCOMPARE(rows[0].size, qint64(1));
    QCOMPARE(rows[0].category, Category::Document);
    QCOMPARE(rows[0].volume, v);
}

void TstIndexStore::viewWindows()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("a.db"));
    auto store = IndexStore::open(file);
    QVERIFY(store);
    Maker m;
    const auto v = store->beginVolume(volume(QStringLiteral("D:\\")));

    std::vector<int> numbers(1000);
    for (int i = 0; i < 1000; ++i)
        numbers[static_cast<std::size_t>(i)] = i;
    std::mt19937 gen(99);
    std::shuffle(numbers.begin(), numbers.end(), gen);
    std::vector<ScanRecord> batch;
    for (int n : numbers)
        batch.push_back(m.make(u16(QStringLiteral("f%1").arg(n, 4, 10, QLatin1Char('0'))), Category::Image, n));
    QVERIFY(store->appendBatch(v, batch));
    QVERIFY(store->finishVolume(v));

    auto reader = IndexStore::openReader(file);
    QVERIFY(reader);
    auto view = reader->openView({Category::Image});
    QVERIFY(view);
    QCOMPARE(view->rowCount(), qint64(1000));
    const auto full = allRows(*view);
    QCOMPARE(full.size(), std::size_t(1000));
    for (std::size_t i = 0; i < full.size(); ++i)
        QCOMPARE(qs(full[i].name), QStringLiteral("f%1").arg(i, 4, 10, QLatin1Char('0')));

    const std::vector<core::EntryId> fullIds = idsOf(full);
    QVERIFY(waitReady(*view));
    for (int first : {0, 1, 255, 256, 257, 511, 512, 999}) {
        for (int count : {1, 100, 300}) {
            const auto got = view->rows(first, count);
            const std::size_t end = std::min<std::size_t>(1000, static_cast<std::size_t>(first + count));
            const std::vector<core::EntryId> expected(fullIds.begin() + first,
                                                      fullIds.begin() + static_cast<std::ptrdiff_t>(end));
            QCOMPARE(idsOf(got), expected);
        }
    }
    QVERIFY(view->rows(1000, 10).empty());
    QVERIFY(view->rows(-1, 10).empty());
    QVERIFY(view->rows(0, 0).empty());
    QVERIFY(view->rows(5, -3).empty());
    QCOMPARE(view->rows(990, 100).size(), std::size_t(10));
}

void TstIndexStore::allFilesView()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("a.db"));
    auto store = IndexStore::open(file);
    QVERIFY(store);
    Maker m;
    const auto v = store->beginVolume(volume(QStringLiteral("D:\\")));

    std::vector<ScanRecord> batch;
    struct Item {
        std::u16string name;
        Category cat;
    };
    const std::vector<Item> items{{u"m", Category::Image},   {u"folder", Category::Folder}, {u"a", Category::Audio},
                                  {u"z", Category::Other},   {u"b", Category::Archive},     {u"c", Category::Video},
                                  {u"d", Category::Document}, {u"b", Category::Image},      {u"A", Category::Folder}};
    for (const Item &it : items)
        batch.push_back(m.make(it.name, it.cat, 1));
    QVERIFY(store->appendBatch(v, batch));
    QVERIFY(store->finishVolume(v));

    std::vector<std::size_t> expected;
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (items[i].cat != Category::Folder)
            expected.push_back(i);
    }
    std::stable_sort(expected.begin(), expected.end(), [&](std::size_t x, std::size_t y) {
        return keyOf(items[x].name) < keyOf(items[y].name);
    });

    auto reader = IndexStore::openReader(file);
    QVERIFY(reader);
    auto all = reader->openView({std::nullopt});
    QVERIFY(all);
    const auto rows = allRows(*all);
    QCOMPARE(rows.size(), expected.size());
    for (std::size_t i = 0; i < rows.size(); ++i) {
        QCOMPARE(qs(rows[i].name), qs(items[expected[i]].name));
        QVERIFY(rows[i].category != Category::Folder);
    }

    auto images = reader->openView({Category::Image});
    const auto img = allRows(*images);
    QCOMPARE(img.size(), std::size_t(2));
    for (const EntryRow &r : img)
        QCOMPARE(r.category, Category::Image);
    auto folders = reader->openView({Category::Folder});
    QCOMPARE(folders->rowCount(), qint64(2));
}

void TstIndexStore::snapshotRule()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("a.db"));
    auto store = IndexStore::open(file);
    QVERIFY(store);
    Maker m;
    const auto v = store->beginVolume(volume(QStringLiteral("D:\\")));
    const std::vector<ScanRecord> b1{m.make(u"m", Category::Image), m.make(u"n", Category::Image)};
    QVERIFY(store->appendBatch(v, b1));
    QVERIFY(store->finishVolume(v));

    auto reader = IndexStore::openReader(file);
    QVERIFY(reader);
    auto view = reader->openView({Category::Image});
    QCOMPARE(view->rowCount(), qint64(2));

    const std::vector<ScanRecord> b2{m.make(u"a", Category::Image), m.make(u"z", Category::Image)};
    QVERIFY(store->appendBatch(v, b2));
    QCOMPARE(view->rowCount(), qint64(2));
    view->refresh();
    QCOMPARE(view->rowCount(), qint64(4));
    const auto rows = allRows(*view);
    QCOMPARE(qs(rows.front().name), QStringLiteral("a"));
    QCOMPARE(qs(rows.back().name), QStringLiteral("z"));

    // Rows that disappear after the last refresh only shorten the answer.
    QVERIFY(store->beginVolume(volume(QStringLiteral("D:\\"))) == v);
    const auto after = view->rows(0, 10);
    QVERIFY(after.size() <= 4);
    view->refresh();
    QCOMPARE(view->rowCount(), qint64(0));
}

void TstIndexStore::readerOnOtherThread()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("a.db"));
    auto store = IndexStore::open(file);
    QVERIFY(store);
    Maker m;
    const auto v = store->beginVolume(volume(QStringLiteral("D:\\")));

    constexpr int kBatch = 500;
    constexpr int kBatches = 30;
    // The lists are empty during a first scan, so one batch is finished first; the reader then sees
    // whole batches only while the writer keeps appending to the finished volume.
    {
        std::vector<ScanRecord> first;
        for (int i = 0; i < kBatch; ++i)
            first.push_back(m.make(u16(QStringLiteral("first%1").arg(i)), Category::Image, 1));
        QVERIFY(store->appendBatch(v, first));
        QVERIFY(store->finishVolume(v));
    }
    std::atomic<bool> done{false};
    std::atomic<int> bad{0};
    std::atomic<int> reads{0};
    std::atomic<bool> readerFailed{false};

    std::thread t([&] {
        auto reader = IndexStore::openReader(file);
        if (!reader) {
            readerFailed = true;
            return;
        }
        auto view = reader->openView({Category::Image});
        while (!done.load()) {
            const core::LibraryCounts c = reader->counts();
            if (c.count(Category::Image) % kBatch != 0)
                ++bad;
            view->refresh();
            if (view->rowCount() % kBatch != 0)
                ++bad;
            const auto rows = view->rows(0, 10);
            if (view->rowCount() > 0 && rows.empty())
                ++bad;
            ++reads;
        }
    });

    for (int b = 0; b < kBatches; ++b) {
        std::vector<ScanRecord> batch;
        for (int i = 0; i < kBatch; ++i)
            batch.push_back(m.make(u16(QStringLiteral("n%1_%2").arg(b).arg(i)), Category::Image, 1));
        QVERIFY(store->appendBatch(v, batch));
    }
    done = true;
    t.join();
    QVERIFY(!readerFailed.load());
    QCOMPARE(bad.load(), 0);
    QVERIFY(reads.load() > 0);
}

void TstIndexStore::fullPath()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("a.db"));
    auto store = IndexStore::open(file);
    QVERIFY(store);
    Maker m;

    const auto v = store->beginVolume(volume(QStringLiteral("D:\\"), 1));
    ScanRecord root = m.make(u"D:\\", Category::Folder, 0, {}, core::EntryFlags::Root);
    ScanRecord photos = m.make(u"Photos", Category::Folder, 0, root.fid);
    ScanRecord y2024 = m.make(u"2024", Category::Folder, 0, photos.fid);
    ScanRecord a = m.make(u"a.jpg", Category::Image, 1, photos.fid);
    ScanRecord deep = m.make(u"deep.jpg", Category::Image, 1, y2024.fid);
    ScanRecord orphan = m.make(u"orphan.jpg", Category::Image, 1, fidOf(123456));
    QVERIFY(store->appendBatch(v, std::vector<ScanRecord>{root, photos, y2024, a, deep, orphan}));

    const auto v2 = store->beginVolume(volume(QStringLiteral("C:\\Data\\Lib"), 2));
    ScanRecord root2 = m.make(u"C:\\Data\\Lib", Category::Folder, 0, {}, core::EntryFlags::Root);
    ScanRecord b = m.make(u"b.txt", Category::Document, 1, root2.fid);
    QVERIFY(store->appendBatch(v2, std::vector<ScanRecord>{root2, b}));
    QVERIFY(store->finishVolume(v));
    QVERIFY(store->finishVolume(v2));

    auto reader = IndexStore::openReader(file);
    QVERIFY(reader);
    auto idOf = [&](const QString &name, Category cat) -> core::EntryId {
        auto view = reader->openView({cat});
        for (const EntryRow &r : allRows(*view)) {
            if (qs(r.name) == name)
                return r.id;
        }
        return 0;
    };
    QCOMPARE(qs(reader->fullPath(idOf(QStringLiteral("a.jpg"), Category::Image))), QStringLiteral("D:\\Photos\\a.jpg"));
    QCOMPARE(qs(reader->fullPath(idOf(QStringLiteral("deep.jpg"), Category::Image))),
             QStringLiteral("D:\\Photos\\2024\\deep.jpg"));
    QCOMPARE(qs(reader->fullPath(idOf(QStringLiteral("b.txt"), Category::Document))),
             QStringLiteral("C:\\Data\\Lib\\b.txt"));
    QCOMPARE(qs(reader->fullPath(idOf(QStringLiteral("Photos"), Category::Folder))), QStringLiteral("D:\\Photos"));
    QCOMPARE(qs(reader->fullPath(idOf(QStringLiteral("D:\\"), Category::Folder))), QStringLiteral("D:\\"));
    QVERIFY(reader->fullPath(idOf(QStringLiteral("orphan.jpg"), Category::Image)).empty());
    QVERIFY(reader->fullPath(core::EntryId(987654)).empty());
}

void TstIndexStore::queryPlan()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("a.db"));
    auto store = IndexStore::open(file);
    QVERIFY(store);
    Maker m;
    const auto v = store->beginVolume(volume(QStringLiteral("D:\\")));
    std::vector<ScanRecord> batch;
    for (int i = 0; i < 2000; ++i)
        batch.push_back(m.make(u16(QStringLiteral("n%1").arg(i)), i % 2 ? Category::Image : Category::Video, i));
    QVERIFY(store->appendBatch(v, batch));
    QVERIFY(store->finishVolume(v));

    TestDb t(file);
    QVERIFY(t.isOpen());
    for (const core::SortOrder order : kAllOrders) {
        for (const bool all : {false, true}) {
            for (const bool since : {false, true}) {
                const bool nameOrder = order == core::SortOrder::NameAscending || order == core::SortOrder::NameDescending;
                const QString expectedIndex = index::detail::indexName(all, order);
                for (const bool window : {true, false}) {
                    const QString sql = window ? index::detail::windowSql(all, order, since)
                                               : index::detail::passSql(all, order, since);
                    QSqlQuery q(t.db());
                    QVERIFY(q.prepare(QStringLiteral("EXPLAIN QUERY PLAN ") + sql));
                    int bindCount = 0;
                    if (!all)
                        q.bindValue(bindCount++, 1);
                    if (since)
                        q.bindValue(bindCount++, 1000);
                    if (window) {
                        q.bindValue(bindCount++, nameOrder ? QVariant(QByteArray("a")) : QVariant(5));
                        q.bindValue(bindCount++, 1);
                        q.bindValue(bindCount++, 100);
                    }
                    QCOMPARE(bindCount, int(sql.count(QLatin1Char('?'))));
                    QVERIFY2(q.exec(), qPrintable(sql));
                    QString plan;
                    while (q.next())
                        plan += q.value(3).toString() + QLatin1Char('\n');
                    const QString what = sql + QStringLiteral("\n") + plan;
                    QVERIFY2(plan.contains(expectedIndex), qPrintable(what));
                    QVERIFY2(!plan.contains(QStringLiteral("TEMP B-TREE")), qPrintable(what));
                    // The pass query is a full ordered walk of the index by design; only the window query must SEARCH.
                    if (window)
                        QVERIFY2(!plan.contains(QStringLiteral("SCAN")), qPrintable(what));
                }
            }
        }
    }
}

namespace {

/// Names of the entries indexes that exist, read through a separate connection.
QStringList entryIndexes(const QString &file)
{
    QStringList names;
    TestDb t(file);
    if (!t.isOpen())
        return names;
    QSqlQuery q(t.db());
    if (q.exec(QStringLiteral("SELECT name FROM sqlite_master WHERE type = 'index' AND name LIKE 'idx_entries_%' "
                              "ORDER BY name"))) {
        while (q.next())
            names << q.value(0).toString();
    }
    return names;
}

QString metaValue(const QString &file, const QString &key)
{
    TestDb t(file);
    QSqlQuery q(t.db());
    if (t.isOpen() && q.exec(QStringLiteral("SELECT value FROM meta WHERE key = '%1'").arg(key)) && q.next())
        return q.value(0).toString();
    return {};
}

QString scanComplete(const QString &file)
{
    TestDb t(file);
    QSqlQuery q(t.db());
    if (t.isOpen() && q.exec(QStringLiteral("SELECT scan_complete FROM volumes ORDER BY id LIMIT 1")) && q.next())
        return q.value(0).toString();
    return {};
}

const QStringList kAllIndexes{
    QStringLiteral("idx_entries_all_mtime"), QStringLiteral("idx_entries_all_size"), QStringLiteral("idx_entries_all_skey"),
    QStringLiteral("idx_entries_cat_mtime"), QStringLiteral("idx_entries_cat_size"), QStringLiteral("idx_entries_cat_skey"),
    QStringLiteral("idx_entries_vol_fid"),   QStringLiteral("idx_entries_vol_parent")};

std::vector<ScanRecord> mixedBatch(Maker &m, int n)
{
    std::vector<ScanRecord> batch;
    for (int i = 0; i < n; ++i)
        batch.push_back(m.make(u16(QStringLiteral("file%1").arg(n - i, 4, 10, QLatin1Char('0'))),
                               i % 3 == 0 ? Category::Document : Category::Image, 10));
    return batch;
}

} // namespace

void TstIndexStore::bulkLoadPhases()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("a.db"));
    auto store = IndexStore::open(file);
    QVERIFY(store);
    QCOMPARE(entryIndexes(file), kAllIndexes);
    QCOMPARE(metaValue(file, QStringLiteral("list_indexes")), QStringLiteral("1"));
    Maker m;

    const auto v = store->beginVolume(volume(QStringLiteral("D:\\")));
    QVERIFY(v != 0);
    const auto batch = mixedBatch(m, 600);
    QVERIFY(store->appendBatch(v, batch));
    const std::size_t images = 400;

    // During the first scan: the counts are exact; the lists are empty if the indexes are dropped.
    const bool dropped = index::detail::kBulkLoadFirstScan;
    QCOMPARE(entryIndexes(file), dropped ? QStringList{} : kAllIndexes);
    QCOMPARE(metaValue(file, QStringLiteral("list_indexes")), dropped ? QStringLiteral("0") : QStringLiteral("1"));
    auto reader = IndexStore::openReader(file);
    QVERIFY(reader);
    QCOMPARE(reader->counts().count(Category::Image), qint64(images));
    auto view = reader->openView({Category::Image});
    QVERIFY(view);
    auto all = reader->openView({std::nullopt});
    QVERIFY(all);
    QCOMPARE(view->rowCount(), dropped ? qint64(0) : qint64(images));
    QCOMPARE(all->rowCount(), dropped ? qint64(0) : qint64(600));
    if (dropped) {
        QVERIFY(view->rows(0, 50).empty());
        QVERIFY(all->rows(0, 50).empty());
    }

    // A refresh while the indexes are missing keeps the lists empty and does not fail.
    view->refresh();
    QCOMPARE(view->rowCount(), dropped ? qint64(0) : qint64(images));

    QVERIFY(store->finishVolume(v));
    QCOMPARE(entryIndexes(file), kAllIndexes);
    QCOMPARE(metaValue(file, QStringLiteral("list_indexes")), QStringLiteral("1"));
    QCOMPARE(scanComplete(file), QStringLiteral("1"));
    view->refresh();
    all->refresh();
    QCOMPARE(view->rowCount(), qint64(images));
    QCOMPARE(all->rowCount(), qint64(600));
    const auto rows = allRows(*view);
    QCOMPARE(rows.size(), images);
    for (std::size_t i = 1; i < rows.size(); ++i)
        QVERIFY(keyOf(rows[i - 1].name) <= keyOf(rows[i].name));
    QVERIFY(reader->counts().count(Category::Image) == qint64(images));
    // The read path uses the indexes again.
    QVERIFY(waitReady(*view));
    QCOMPARE(view->rows(100, 50).size(), std::size_t(50));
}

void TstIndexStore::crashLeavesRecoverableDatabase()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("a.db"));
    Maker m;
    const auto batch = mixedBatch(m, 500);
    {
        auto store = IndexStore::open(file);
        QVERIFY(store);
        const auto v = store->beginVolume(volume(QStringLiteral("D:\\")));
        QVERIFY(v != 0);
        QVERIFY(store->appendBatch(v, batch));
        // The store is destroyed here without finishVolume(), like a killed process.
    }
    QCOMPARE(scanComplete(file), QStringLiteral("0"));
    if (index::detail::kBulkLoadFirstScan)
        QCOMPARE(entryIndexes(file), QStringList{});

    OpenStatus status = OpenStatus::Failed;
    auto store = IndexStore::open(file, &status);
    QVERIFY(store);
    QCOMPARE(status, OpenStatus::Opened);
    QCOMPARE(entryIndexes(file), kAllIndexes);
    QCOMPARE(metaValue(file, QStringLiteral("list_indexes")), QStringLiteral("1"));
    QCOMPARE(scanComplete(file), QStringLiteral("0"));

    auto reader = IndexStore::openReader(file);
    QVERIFY(reader);
    auto view = reader->openView({std::nullopt});
    QVERIFY(view);
    QCOMPARE(view->rowCount(), qint64(500));
    QCOMPARE(reader->counts().totalFiles(), qint64(500));

    // The interrupted volume can be scanned again from the start.
    const auto v = store->beginVolume(volume(QStringLiteral("D:\\")));
    QVERIFY(v != 0);
    QCOMPARE(reader->counts().totalFiles(), qint64(0));
    QVERIFY(store->appendBatch(v, mixedBatch(m, 40)));
    QVERIFY(store->finishVolume(v));
    QCOMPARE(entryIndexes(file), kAllIndexes);
    QCOMPARE(scanComplete(file), QStringLiteral("1"));
    view->refresh();
    QCOMPARE(view->rowCount(), qint64(40));
}

void TstIndexStore::laterScansAndOverlappingScans()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("a.db"));
    auto store = IndexStore::open(file);
    QVERIFY(store);
    Maker m;
    const auto a = store->beginVolume(volume(QStringLiteral("D:\\"), 1));
    QVERIFY(store->appendBatch(a, mixedBatch(m, 300)));
    QVERIFY(store->finishVolume(a));

    auto reader = IndexStore::openReader(file);
    QVERIFY(reader);
    auto all = reader->openView({std::nullopt});
    QCOMPARE(all->rowCount(), qint64(300));

    // A second drive is scanned while the first one is indexed.
    const auto b = store->beginVolume(volume(QStringLiteral("E:\\"), 2));
    QVERIFY(b != 0);
    QVERIFY(store->appendBatch(b, mixedBatch(m, 200)));
    const bool hidden = index::detail::kBulkLoadEveryScan;
    QCOMPARE(entryIndexes(file), hidden ? QStringList{} : kAllIndexes);
    all->refresh();
    QCOMPARE(all->rowCount(), hidden ? qint64(0) : qint64(500)); // committed batches are visible
    QCOMPARE(reader->counts().totalFiles(), qint64(500));
    QVERIFY(store->finishVolume(b));
    all->refresh();
    QCOMPARE(all->rowCount(), qint64(500));

    // Two volumes scanned at the same time on an empty library: the indexes come back when the first
    // one finishes, the other scan goes on and ends correctly.
    QTemporaryDir dir2;
    QVERIFY(dir2.isValid());
    const QString file2 = dir2.filePath(QStringLiteral("b.db"));
    auto s2 = IndexStore::open(file2);
    QVERIFY(s2);
    const auto x = s2->beginVolume(volume(QStringLiteral("D:\\"), 1));
    const auto y = s2->beginVolume(volume(QStringLiteral("E:\\"), 2));
    QVERIFY(x != 0 && y != 0);
    QVERIFY(s2->appendBatch(x, mixedBatch(m, 100)));
    QVERIFY(s2->appendBatch(y, mixedBatch(m, 100)));
    QVERIFY(s2->finishVolume(x));
    QCOMPARE(entryIndexes(file2), kAllIndexes);
    QVERIFY(s2->appendBatch(y, mixedBatch(m, 50)));
    QVERIFY(s2->finishVolume(y));
    auto r2 = IndexStore::openReader(file2);
    QVERIFY(r2);
    auto v2 = r2->openView({std::nullopt});
    QCOMPARE(v2->rowCount(), qint64(250));
    QCOMPARE(r2->counts().totalFiles(), qint64(250));
}
void TstIndexStore::persistence()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("a.db"));
    Maker m;
    core::LibraryCounts before;
    std::vector<core::EntryId> idsBefore;
    {
        auto store = IndexStore::open(file);
        QVERIFY(store);
        const auto v = store->beginVolume(volume(QStringLiteral("D:\\")));
        std::vector<ScanRecord> batch;
        for (int i = 0; i < 700; ++i)
            batch.push_back(m.make(u16(QStringLiteral("p%1").arg(i * 7 % 700)), Category::Audio, i));
        QVERIFY(store->appendBatch(v, batch));
        QVERIFY(store->finishVolume(v));
        auto reader = IndexStore::openReader(file);
        QVERIFY(reader);
        before = reader->counts();
        auto view = reader->openView({Category::Audio});
        idsBefore = idsOf(allRows(*view));
    }
    OpenStatus status = OpenStatus::Failed;
    auto store = IndexStore::open(file, &status);
    QVERIFY(store);
    QCOMPARE(status, OpenStatus::Opened);
    auto reader = IndexStore::openReader(file);
    QVERIFY(reader);
    QVERIFY(reader->counts() == before);
    QCOMPARE(before.count(Category::Audio), qint64(700));
    auto view = reader->openView({Category::Audio});
    QCOMPARE(idsOf(allRows(*view)), idsBefore);
}


namespace {

/// A store with one volume and the given records, finished.
struct Filled {
    QTemporaryDir dir;
    QString file;
    std::unique_ptr<IndexStore> store;
    core::VolumeId vol = 0;
    std::unique_ptr<core::ILibraryReader> reader;

    bool init(const std::vector<ScanRecord> &records, bool finish = true)
    {
        if (!dir.isValid())
            return false;
        file = dir.filePath(QStringLiteral("a.db"));
        store = IndexStore::open(file);
        if (!store)
            return false;
        vol = store->beginVolume(volume(QStringLiteral("D:\\")));
        if (vol == 0 || !store->appendBatch(vol, records))
            return false;
        if (finish && !store->finishVolume(vol))
            return false;
        reader = IndexStore::openReader(file);
        return reader != nullptr;
    }
};

core::SearchResult runSearch(core::ILibraryReader &r, const QString &text, std::optional<Category> cat = std::nullopt,
                             int limit = 2000)
{
    std::atomic<bool> cancel{false};
    core::SearchSpec spec;
    spec.text = u16(text);
    spec.category = cat;
    spec.limit = limit;
    return r.search(spec, cancel);
}

QStringList namesOf(const std::vector<EntryRow> &rows)
{
    QStringList names;
    for (const EntryRow &r : rows)
        names << qs(r.name);
    return names;
}

/// Every non-folder row of the index, read through the category views (the ground truth of the search tests).
std::vector<EntryRow> allFileRows(core::ILibraryReader &r)
{
    std::vector<EntryRow> rows;
    for (int c = 1; c < core::kCategoryCount; ++c) {
        auto view = r.openView({static_cast<Category>(c)});
        const auto part = allRows(*view);
        rows.insert(rows.end(), part.begin(), part.end());
    }
    return rows;
}

/// Checks through a second connection that the search table agrees with the entries table.
bool searchTableConsistent(const QString &file)
{
    TestDb t(file);
    if (!t.isOpen())
        return false;
    QSqlQuery q(t.db());
    return q.exec(QStringLiteral("INSERT INTO entries_fts(entries_fts, rank) VALUES('integrity-check', 1)"));
}

/// COUNT(*) and SUM(size) of the entries of one category, read from the table itself.
std::pair<qint64, qint64> tableTotals(const QString &file, int cat)
{
    TestDb t(file);
    QSqlQuery q(t.db());
    if (t.isOpen() && q.exec(QStringLiteral("SELECT COUNT(*), COALESCE(SUM(size), 0) FROM entries WHERE cat = %1").arg(cat))
        && q.next())
        return {q.value(0).toLongLong(), q.value(1).toLongLong()};
    return {-1, -1};
}

bool keptCountsEqualTable(const QString &file, core::ILibraryReader &reader)
{
    const core::LibraryCounts c = reader.counts();
    for (int cat = 0; cat < core::kCategoryCount; ++cat) {
        const auto totals = tableTotals(file, cat);
        if (totals.first != c.entries[static_cast<std::size_t>(cat)])
            return false;
        const qint64 expectedBytes = (cat == static_cast<int>(Category::Folder)) ? qint64(0) : totals.second;
        if (expectedBytes != c.bytes[static_cast<std::size_t>(cat)])
            return false;
    }
    return true;
}

/// The rows sorted the way the contract says: by the order's column, then by id in the same direction.
std::vector<EntryRow> sortedLike(std::vector<EntryRow> rows, core::SortOrder order)
{
    std::map<core::EntryId, std::string> keys;
    for (const EntryRow &r : rows)
        keys[r.id] = keyOf(r.name);
    const bool desc = order == core::SortOrder::NameDescending || order == core::SortOrder::NewestFirst
        || order == core::SortOrder::LargestFirst;
    auto less = [&](const EntryRow &a, const EntryRow &b) {
        switch (order) {
        case core::SortOrder::NameAscending:
        case core::SortOrder::NameDescending:
            if (keys[a.id] != keys[b.id])
                return keys[a.id] < keys[b.id];
            break;
        case core::SortOrder::NewestFirst:
        case core::SortOrder::OldestFirst:
            if (a.mtimeMs != b.mtimeMs)
                return a.mtimeMs < b.mtimeMs;
            break;
        case core::SortOrder::LargestFirst:
        case core::SortOrder::SmallestFirst:
            if (a.size != b.size)
                return a.size < b.size;
            break;
        }
        return a.id < b.id;
    };
    std::sort(rows.begin(), rows.end(), less);
    if (desc)
        std::reverse(rows.begin(), rows.end());
    return rows;
}

/// 1,000 images with many repeated names, sizes and times, plus 100 files of other kinds and 50 folders.
std::vector<ScanRecord> orderRecords(Maker &m)
{
    std::vector<ScanRecord> batch;
    std::mt19937 gen(5);
    for (int i = 0; i < 1000; ++i) {
        ScanRecord r = m.make(u16(QStringLiteral("f%1").arg(static_cast<int>(gen() % 120))), Category::Image,
                              static_cast<std::int64_t>(gen() % 37));
        r.mtimeMs = 1000 + static_cast<std::int64_t>(gen() % 53);
        batch.push_back(r);
    }
    for (int i = 0; i < 100; ++i) {
        ScanRecord r = m.make(u16(QStringLiteral("g%1").arg(static_cast<int>(gen() % 30))),
                              i % 2 ? Category::Video : Category::Document, static_cast<std::int64_t>(gen() % 37));
        r.mtimeMs = 1000 + static_cast<std::int64_t>(gen() % 53);
        batch.push_back(r);
    }
    for (int i = 0; i < 50; ++i) {
        ScanRecord r = m.make(u16(QStringLiteral("d%1").arg(i)), Category::Folder, 0);
        r.mtimeMs = 1000 + static_cast<std::int64_t>(gen() % 53);
        batch.push_back(r);
    }
    return batch;
}

} // namespace

void TstIndexStore::sortOrders()
{
    Maker m;
    Filled f;
    QVERIFY(f.init(orderRecords(m)));
    const auto base = [&](std::optional<Category> cat) {
        auto view = f.reader->openView({cat, core::SortOrder::NameAscending});
        return allRows(*view);
    };
    const std::vector<EntryRow> images = base(Category::Image);
    const std::vector<EntryRow> allFiles = base(std::nullopt);
    QCOMPARE(images.size(), std::size_t(1000));
    QCOMPARE(allFiles.size(), std::size_t(1100));

    for (const core::SortOrder order : kAllOrders) {
        for (const bool all : {false, true}) {
            const std::vector<EntryRow> &set = all ? allFiles : images;
            const std::vector<EntryRow> expected = sortedLike(set, order);
            auto view = f.reader->openView({all ? std::nullopt : std::optional<Category>(Category::Image), order});
            QVERIFY(view);
            QCOMPARE(view->rowCount(), qint64(expected.size()));
            const auto got = allRows(*view);
            QCOMPARE(idsOf(got), idsOf(expected));
            for (const EntryRow &r : got)
                QVERIFY(r.category != Category::Folder);
            // Windows around the check-points.
            const std::vector<core::EntryId> expectedIds = idsOf(expected);
            for (int first : {0, 1, 255, 256, 257, 511, 512, 999}) {
                for (int count : {1, 100, 300}) {
                    const std::size_t end = std::min<std::size_t>(expected.size(), static_cast<std::size_t>(first + count));
                    const std::vector<core::EntryId> slice(expectedIds.begin() + first,
                                                           expectedIds.begin() + static_cast<std::ptrdiff_t>(end));
                    QCOMPARE(idsOf(view->rows(first, count)), slice);
                }
            }
            QVERIFY(view->rows(static_cast<int>(expected.size()), 10).empty());
        }
    }
    // The folder view works in every order too.
    for (const core::SortOrder order : kAllOrders) {
        auto view = f.reader->openView({Category::Folder, order});
        QCOMPARE(view->rowCount(), qint64(50));
        QCOMPARE(view->rows(0, 100).size(), std::size_t(50));
    }
}

void TstIndexStore::modifiedSince()
{
    Maker m;
    Filled f;
    QVERIFY(f.init(orderRecords(m)));
    auto fileRows = [&](std::optional<Category> cat) {
        auto view = f.reader->openView({cat, core::SortOrder::NameAscending});
        return allRows(*view);
    };
    const auto images = fileRows(Category::Image);
    const auto allFiles = fileRows(std::nullopt);
    // 1000 is the smallest time in the data; 1052 the largest.
    for (const std::int64_t since : {std::int64_t(1), std::int64_t(1000), std::int64_t(1020), std::int64_t(1052),
                                     std::int64_t(1053), std::int64_t(5000)}) {
        for (const core::SortOrder order : kAllOrders) {
            for (const bool all : {false, true}) {
                std::vector<EntryRow> set;
                for (const EntryRow &r : all ? allFiles : images) {
                    if (r.mtimeMs >= since)
                        set.push_back(r);
                }
                const auto expected = sortedLike(set, order);
                core::ViewSpec spec;
                if (!all)
                    spec.category = Category::Image;
                spec.order = order;
                spec.modifiedSinceMs = since;
                auto view = f.reader->openView(spec);
                QVERIFY(view);
                QCOMPARE(view->rowCount(), qint64(expected.size()));
                QCOMPARE(idsOf(allRows(*view)), idsOf(expected));
                if (expected.size() > 300) {
                    const std::vector<core::EntryId> ids = idsOf(expected);
                    const std::vector<core::EntryId> slice(ids.begin() + 255, ids.begin() + 300);
                    QCOMPARE(idsOf(view->rows(255, 45)), slice);
                }
            }
        }
    }
    // The boundary itself is included: exactly the rows with time 1020 and later.
    core::ViewSpec spec;
    spec.category = Category::Image;
    spec.modifiedSinceMs = 1020;
    qint64 expectedCount = 0;
    for (const EntryRow &r : images)
        expectedCount += r.mtimeMs >= 1020 ? 1 : 0;
    QVERIFY(expectedCount > 0 && expectedCount < 1000);
    QCOMPARE(f.reader->openView(spec)->rowCount(), expectedCount);
}

void TstIndexStore::searchBasics()
{
    Maker m;
    std::vector<ScanRecord> batch;
    const std::vector<std::pair<std::u16string, Category>> items{
        {u"Holiday Photo 2024.JPG", Category::Image},
        {u"holiday video.mp4", Category::Video},
        {u"Report Final.pdf", Category::Document},
        {u"final report draft.docx", Category::Document},
        {u"\u0641\u06CC\u0644\u0645 \u062E\u0627\u0646\u0648\u0627\u062F\u0647.mp4", Category::Video},
        {u"\u0639\u06A9\u0633 \u0633\u0641\u0631 \u062C\u0646\u06AF\u0644.jpg", Category::Image},
        {u"a\"b.txt", Category::Document},
        {u"axb.txt", Category::Document},
        {u"100%_done.txt", Category::Document},
        {u"100abcdone.txt", Category::Document},
        {u"x*y.txt", Category::Document},
        {u"xzy.txt", Category::Document},
        {u"it's here.txt", Category::Document},
        {u"holiday", Category::Folder},
        {u"q.txt", Category::Document},
        {u"zq.bin", Category::Other},
    };
    for (const auto &it : items)
        batch.push_back(m.make(it.first, it.second, 10));
    Filled f;
    QVERIFY(f.init(batch));
    auto &r = *f.reader;

    // Case folding; the folder named "holiday" is never a result.
    QCOMPARE(runSearch(r, QStringLiteral("HOLIDAY")).rows.size(), std::size_t(2));
    QCOMPARE(namesOf(runSearch(r, QStringLiteral("photo")).rows), QStringList{QStringLiteral("Holiday Photo 2024.JPG")});
    // Persian: Arabic yeh finds Persian yeh.
    const auto yeh = runSearch(r, QStringLiteral("\u0641\u064A\u0644\u0645"));
    QCOMPARE(yeh.rows.size(), std::size_t(1));
    QCOMPARE(qs(yeh.rows[0].name), qs(items[4].first));
    // Two words in any order.
    QCOMPARE(runSearch(r, QStringLiteral("\u062C\u0646\u06AF\u0644 \u0639\u06A9\u0633")).rows.size(), std::size_t(1));
    QCOMPARE(runSearch(r, QStringLiteral("\u0639\u06A9\u0633 \u062C\u0646\u06AF\u0644")).rows.size(), std::size_t(1));
    QCOMPARE(runSearch(r, QStringLiteral("final report")).rows.size(), std::size_t(2));
    QCOMPARE(runSearch(r, QStringLiteral("report   final")).rows.size(), std::size_t(2));
    QCOMPARE(runSearch(r, QStringLiteral("draft report")).rows.size(), std::size_t(1));
    // A 1-letter and a 2-letter word alone, and mixed with a long word.
    QCOMPARE(runSearch(r, QStringLiteral("q")).rows.size(), std::size_t(2));
    QCOMPARE(namesOf(runSearch(r, QStringLiteral("zq")).rows), QStringList{QStringLiteral("zq.bin")});
    QVERIFY(runSearch(r, QStringLiteral("q holiday")).rows.empty());
    QCOMPARE(namesOf(runSearch(r, QStringLiteral("hol 20")).rows), QStringList{QStringLiteral("Holiday Photo 2024.JPG")});
    QCOMPARE(runSearch(r, QStringLiteral("o p")).rows.size(), std::size_t(4));
    QCOMPARE(namesOf(runSearch(r, QStringLiteral("ok report")).rows), QStringList{});
    QCOMPARE(runSearch(r, QStringLiteral("ep fi")).rows.size(), std::size_t(2));
    // Special characters match literally.
    QCOMPARE(namesOf(runSearch(r, QStringLiteral("a\"b")).rows), QStringList{QStringLiteral("a\"b.txt")});
    QCOMPARE(namesOf(runSearch(r, QStringLiteral("0%_d")).rows), QStringList{QStringLiteral("100%_done.txt")});
    QCOMPARE(namesOf(runSearch(r, QStringLiteral("%")).rows), QStringList{QStringLiteral("100%_done.txt")});
    QCOMPARE(namesOf(runSearch(r, QStringLiteral("_")).rows), QStringList{QStringLiteral("100%_done.txt")});
    QCOMPARE(namesOf(runSearch(r, QStringLiteral("x*y")).rows), QStringList{QStringLiteral("x*y.txt")});
    QCOMPARE(namesOf(runSearch(r, QStringLiteral("it's")).rows), QStringList{QStringLiteral("it's here.txt")});
    QCOMPARE(namesOf(runSearch(r, QStringLiteral("\"")).rows), QStringList{QStringLiteral("a\"b.txt")});
    QCOMPARE(namesOf(runSearch(r, QStringLiteral("*")).rows), QStringList{QStringLiteral("x*y.txt")});
    // Empty text and only spaces: an empty result.
    for (const QString &t : {QString(), QStringLiteral("   ")}) {
        const auto e = runSearch(r, t);
        QVERIFY(e.rows.empty() && !e.truncated && !e.cancelled);
        for (const auto n : e.matches)
            QCOMPARE(n, qint64(0));
    }
    QVERIFY(runSearch(r, QStringLiteral("nothing like this")).rows.empty());
}

void TstIndexStore::searchCategoriesLimitAndOrder()
{
    Maker m;
    std::vector<ScanRecord> batch;
    std::mt19937 gen(3);
    for (int i = 0; i < 60; ++i)
        batch.push_back(m.make(u16(QStringLiteral("alpha%1.jpg").arg(static_cast<int>(gen() % 1000), 3, 10, QLatin1Char('0'))),
                               Category::Image, 1));
    for (int i = 0; i < 20; ++i)
        batch.push_back(m.make(u16(QStringLiteral("alpha%1.mp3").arg(i)), Category::Audio, 2));
    batch.push_back(m.make(u"alpha folder", Category::Folder));
    Filled f;
    QVERIFY(f.init(batch));
    auto &r = *f.reader;

    // matches counts every category even when one category is asked for; folders never count.
    const auto img = runSearch(r, QStringLiteral("alpha"), Category::Image);
    QCOMPARE(img.matches[static_cast<std::size_t>(Category::Image)], qint64(60));
    QCOMPARE(img.matches[static_cast<std::size_t>(Category::Audio)], qint64(20));
    QCOMPARE(img.matches[static_cast<std::size_t>(Category::Folder)], qint64(0));
    QCOMPARE(img.rows.size(), std::size_t(60));
    for (const EntryRow &row : img.rows)
        QCOMPARE(row.category, Category::Image);
    const auto both = runSearch(r, QStringLiteral("alpha"));
    QCOMPARE(both.rows.size(), std::size_t(80));
    QVERIFY(!both.truncated);
    // The order is (sort key, id).
    for (std::size_t i = 1; i < both.rows.size(); ++i) {
        const std::string a = keyOf(both.rows[i - 1].name);
        const std::string b = keyOf(both.rows[i].name);
        QVERIFY(a < b || (a == b && both.rows[i - 1].id < both.rows[i].id));
    }
    // Limit and truncated: the rows are the first rows of the full answer; matches ignore the limit.
    const auto limited = runSearch(r, QStringLiteral("alpha"), std::nullopt, 10);
    QCOMPARE(limited.rows.size(), std::size_t(10));
    QVERIFY(limited.truncated);
    const std::vector<core::EntryId> bothIds = idsOf(both.rows);
    QCOMPARE(idsOf(limited.rows), std::vector<core::EntryId>(bothIds.begin(), bothIds.begin() + 10));
    QCOMPARE(limited.matches[static_cast<std::size_t>(Category::Image)], qint64(60));
    const auto exact = runSearch(r, QStringLiteral("alpha"), std::nullopt, 80);
    QCOMPARE(exact.rows.size(), std::size_t(80));
    QVERIFY(!exact.truncated);
    // The limit is kept between 1 and 10,000.
    QCOMPARE(runSearch(r, QStringLiteral("alpha"), std::nullopt, 0).rows.size(), std::size_t(1));
    QCOMPARE(runSearch(r, QStringLiteral("alpha"), std::nullopt, -5).rows.size(), std::size_t(1));
    QCOMPARE(runSearch(r, QStringLiteral("alpha"), std::nullopt, 1000000).rows.size(), std::size_t(80));
    // Truncation looks only at the asked category.
    const auto audioOnly = runSearch(r, QStringLiteral("alpha"), Category::Audio, 20);
    QVERIFY(!audioOnly.truncated);
    QCOMPARE(audioOnly.rows.size(), std::size_t(20));
    // Folders give no rows but the counts are still there.
    const auto folderAsk = runSearch(r, QStringLiteral("alpha"), Category::Folder);
    QVERIFY(folderAsk.rows.empty());
    QCOMPARE(folderAsk.matches[static_cast<std::size_t>(Category::Image)], qint64(60));
    // Words shorter than three characters take the scan path and give the same kind of answer.
    const auto shortWord = runSearch(r, QStringLiteral("ph"), Category::Audio);
    QCOMPARE(shortWord.rows.size(), std::size_t(20));
    QCOMPARE(runSearch(r, QStringLiteral("a")).matches[static_cast<std::size_t>(Category::Image)], qint64(60));
}

void TstIndexStore::searchCancel()
{
    Maker m;
    std::vector<ScanRecord> batch;
    for (int i = 0; i < 5000; ++i)
        batch.push_back(m.make(u16(QStringLiteral("file%1.txt").arg(i)), Category::Document, 1));
    Filled f;
    QVERIFY(f.init(batch));

    std::atomic<bool> cancel{true};
    for (const QString &text : {QStringLiteral("file"), QStringLiteral("i"), QStringLiteral("xt")}) {
        core::SearchSpec spec;
        spec.text = u16(text);
        const auto res = f.reader->search(spec, cancel);
        QVERIFY(res.cancelled);
        QVERIFY(res.rows.empty());
    }
    // Empty text stays an empty result, not a cancelled one.
    core::SearchSpec empty;
    QVERIFY(!f.reader->search(empty, cancel).cancelled);
    // Not set: the search runs to the end.
    cancel = false;
    core::SearchSpec spec;
    spec.text = u"file";
    const auto done = f.reader->search(spec, cancel);
    QVERIFY(!done.cancelled);
    QCOMPARE(done.rows.size(), std::size_t(2000));
    QVERIFY(done.truncated);
    QCOMPARE(done.matches[static_cast<std::size_t>(Category::Document)], qint64(5000));
}

void TstIndexStore::searchCategoryMask()
{
    Maker m;
    std::vector<ScanRecord> batch;
    batch.push_back(m.make(u"mix_a.jpg", Category::Image, 1));
    batch.push_back(m.make(u"mix_b.mp4", Category::Video, 1));
    batch.push_back(m.make(u"mix_c.mp3", Category::Audio, 1));
    batch.push_back(m.make(u"mix_d.txt", Category::Document, 1));
    batch.push_back(m.make(u"mix_e.jpg", Category::Image, 1));
    batch.push_back(m.make(u"mix_f.mp4", Category::Video, 1));
    batch.push_back(m.make(u"mix_folder", Category::Folder, 1));
    Filled f;
    QVERIFY(f.init(batch));

    const auto bit = [](Category c) { return std::uint32_t{1} << static_cast<int>(c); };
    const auto search = [&](std::uint32_t mask, int limit, std::optional<Category> cat = std::nullopt) {
        std::atomic<bool> cancel{false};
        core::SearchSpec spec;
        spec.text = u"mix";
        spec.categoryMask = mask;
        spec.category = cat;
        spec.limit = limit;
        return f.reader->search(spec, cancel);
    };
    const auto matchesOf = [](const core::SearchResult &r, Category c) {
        return r.matches[static_cast<std::size_t>(c)];
    };

    const auto two = search(bit(Category::Image) | bit(Category::Video), 2000, Category::Audio);
    QCOMPARE(namesOf(two.rows),
             (QStringList{QStringLiteral("mix_a.jpg"), QStringLiteral("mix_b.mp4"), QStringLiteral("mix_e.jpg"),
                          QStringLiteral("mix_f.mp4")}));
    QVERIFY(!two.truncated);
    QCOMPARE(matchesOf(two, Category::Image), qint64(2));
    QCOMPARE(matchesOf(two, Category::Video), qint64(2));
    QCOMPARE(matchesOf(two, Category::Audio), qint64(1));
    QCOMPARE(matchesOf(two, Category::Document), qint64(1));
    QCOMPARE(matchesOf(two, Category::Folder), qint64(0));

    const auto limited = search(bit(Category::Image) | bit(Category::Video), 3);
    QCOMPARE(namesOf(limited.rows),
             (QStringList{QStringLiteral("mix_a.jpg"), QStringLiteral("mix_b.mp4"), QStringLiteral("mix_e.jpg")}));
    QVERIFY(limited.truncated);
    QCOMPARE(matchesOf(limited, Category::Video), qint64(2));

    // Exactly as many rows as the limit is not truncated.
    QVERIFY(!search(bit(Category::Image) | bit(Category::Video), 4).truncated);

    // The Folder bit is ignored: a mask with only that bit selects nothing.
    QVERIFY(search(bit(Category::Folder), 2000).rows.empty());
    const auto withFolder = search(bit(Category::Folder) | bit(Category::Document), 2000);
    QCOMPARE(namesOf(withFolder.rows), QStringList{QStringLiteral("mix_d.txt")});

    // Mask 0 keeps the old behaviour.
    QCOMPARE(search(0, 2000).rows.size(), std::size_t(6));
    QCOMPARE(namesOf(search(0, 2000, Category::Audio).rows), QStringList{QStringLiteral("mix_c.mp3")});
}

void TstIndexStore::searchIncludeFolders()
{
    Maker m;
    ScanRecord root = m.make(u"D:\\ProjectsRoot", Category::Folder, 0, {}, core::EntryFlags::Root);
    ScanRecord projects = m.make(u"Projects", Category::Folder, 0, root.fid);
    ScanRecord abFolder = m.make(u"ab_folder", Category::Folder, 0, root.fid);
    ScanRecord projectsTxt = m.make(u"projects.txt", Category::Document, 10, projects.fid);
    ScanRecord abTxt = m.make(u"ab_note.txt", Category::Document, 20, abFolder.fid);

    Filled f;
    QVERIFY(f.init({root, projects, abFolder, projectsTxt, abTxt}));

    const auto search = [&](const QString &text, bool includeFolders, std::uint32_t mask = 0,
                            std::optional<Category> cat = std::nullopt) {
        std::atomic<bool> cancel{false};
        core::SearchSpec spec;
        spec.text = u16(text);
        spec.includeFolders = includeFolders;
        spec.categoryMask = mask;
        spec.category = cat;
        return f.reader->search(spec, cancel);
    };

    // Default includeFolders = false still excludes folders and keeps matches[0] == 0.
    const auto filesOnly = search(QStringLiteral("projects"), false);
    QCOMPARE(namesOf(filesOnly.rows), QStringList{QStringLiteral("projects.txt")});
    QCOMPARE(filesOnly.matches[static_cast<std::size_t>(Category::Folder)], qint64(0));

    // FTS path (>= 3 chars) with includeFolders = true returns non-root folder and file, never Root.
    const auto ftsWithFolders = search(QStringLiteral("projects"), true);
    QCOMPARE(namesOf(ftsWithFolders.rows), (QStringList{QStringLiteral("Projects"), QStringLiteral("projects.txt")}));
    QCOMPARE(ftsWithFolders.matches[static_cast<std::size_t>(Category::Folder)], qint64(1));
    QCOMPARE(ftsWithFolders.matches[static_cast<std::size_t>(Category::Document)], qint64(1));

    // Short-word scan path (< 3 chars) also returns non-root folders and excludes Root.
    const auto shortWithFolders = search(QStringLiteral("ab"), true);
    QCOMPARE(namesOf(shortWithFolders.rows), (QStringList{QStringLiteral("ab_folder"), QStringLiteral("ab_note.txt")}));
    QCOMPARE(shortWithFolders.matches[static_cast<std::size_t>(Category::Folder)], qint64(1));
    QCOMPARE(shortWithFolders.matches[static_cast<std::size_t>(Category::Document)], qint64(1));

    // Filtering strictly to Category::Folder via category or categoryMask (bit 0).
    const auto folderOnlyCat = search(QStringLiteral("projects"), true, 0, Category::Folder);
    QCOMPARE(namesOf(folderOnlyCat.rows), QStringList{QStringLiteral("Projects")});
    QCOMPARE(folderOnlyCat.matches[static_cast<std::size_t>(Category::Document)], qint64(1));

    const auto folderOnlyMask = search(QStringLiteral("ab"), true, std::uint32_t{1} << static_cast<int>(Category::Folder));
    QCOMPARE(namesOf(folderOnlyMask.rows), QStringList{QStringLiteral("ab_folder")});
}

void TstIndexStore::searchDuringScanIsEmpty()
{
    Maker m;
    Filled f;
    std::vector<ScanRecord> batch;
    for (int i = 0; i < 100; ++i)
        batch.push_back(m.make(u16(QStringLiteral("scanned%1.txt").arg(i)), Category::Document, 1));
    QVERIFY(f.init(batch, false));
    QCOMPARE(metaValue(f.file, QStringLiteral("list_indexes")), QStringLiteral("0"));
    for (const QString &text : {QStringLiteral("scanned"), QStringLiteral("s")}) {
        const auto res = runSearch(*f.reader, text);
        QVERIFY(res.rows.empty());
        QVERIFY(!res.cancelled && !res.truncated);
        for (const auto n : res.matches)
            QCOMPARE(n, qint64(0));
    }
    QVERIFY(f.store->finishVolume(f.vol));
    QCOMPARE(runSearch(*f.reader, QStringLiteral("scanned")).rows.size(), std::size_t(100));
    QVERIFY(searchTableConsistent(f.file));
}

void TstIndexStore::searchEqualsBruteForce()
{
    // Names built from fragments, so that many substrings occur in several names.
    const std::vector<std::u16string> parts{u"Holiday", u"photo", u"IMG_", u"2024", u"report", u"Final", u"a.b", u"x",
                                            u"\u0641\u06CC\u0644\u0645", u"\u06AF\u0632\u0627\u0631\u0634", u"\u0639\u06A9\u0633",
                                            u"\u064A\u0643", u" ", u"-", u"_", u"%", u"\"", u"'", u"*", u"\u06F1\u06F2",
                                            u"\u0661\u0662", u"ab", u"zz", u"Q"};
    std::mt19937 gen(2026);
    Maker m;
    std::vector<ScanRecord> batch;
    for (int i = 0; i < 3000; ++i) {
        std::u16string name;
        const int n = 1 + static_cast<int>(gen() % 4);
        for (int k = 0; k < n; ++k)
            name += parts[gen() % parts.size()];
        const auto cat = static_cast<Category>(gen() % static_cast<unsigned>(core::kCategoryCount));
        batch.push_back(m.make(name, cat, 1));
    }
    Filled f;
    QVERIFY(f.init(batch));
    auto &r = *f.reader;

    const std::vector<EntryRow> files = allFileRows(r);
    QVERIFY(files.size() > 2000);
    std::map<core::EntryId, QString> keyOfRow;
    std::map<core::EntryId, std::string> skeyOfRow;
    for (const EntryRow &row : files) {
        const std::u16string k = text::matchKey(QStringView(row.name.data(), static_cast<qsizetype>(row.name.size())));
        keyOfRow[row.id] = qs(k);
        skeyOfRow[row.id] = keyOf(row.name);
    }

    int nonEmpty = 0;
    for (int i = 0; i < 200; ++i) {
        // Words are pieces of real names (1 to 6 characters), sometimes upper-cased or altered.
        const int wordCount = (gen() % 5 < 3) ? 1 : 2 + static_cast<int>(gen() % 2);
        QStringList words;
        for (int w = 0; w < wordCount; ++w) {
            const QString name = qs(files[gen() % files.size()].name);
            const qsizetype len = 1 + static_cast<qsizetype>(gen() % 6);
            const qsizetype start = static_cast<qsizetype>(gen() % static_cast<unsigned>(std::max<qsizetype>(1, name.size())));
            QString piece = name.mid(start, len).trimmed();
            if (piece.isEmpty())
                piece = QStringLiteral("a");
            if (gen() % 4 == 0)
                piece = piece.toUpper();
            if (gen() % 12 == 0)
                piece += QLatin1Char('!'); // may match nothing
            words << piece;
        }
        const QString text = words.join(QLatin1Char(' '));
        const std::optional<Category> cat = (gen() % 3 == 0)
            ? std::optional<Category>(static_cast<Category>(1 + gen() % static_cast<unsigned>(core::kCategoryCount - 1)))
            : std::nullopt;

        const std::u16string qk = text::matchKey(QStringView(reinterpret_cast<const char16_t *>(text.utf16()), text.size()));
        const QStringList qwords = qs(qk).split(QLatin1Char(' '), Qt::SkipEmptyParts);
        std::vector<EntryRow> expected;
        std::array<std::int64_t, core::kCategoryCount> expectedMatches{};
        for (const EntryRow &row : files) {
            bool all = !qwords.isEmpty();
            for (const QString &w : qwords)
                all = all && keyOfRow[row.id].contains(w);
            if (!all)
                continue;
            ++expectedMatches[static_cast<std::size_t>(row.category)];
            if (!cat || *cat == row.category)
                expected.push_back(row);
        }
        std::sort(expected.begin(), expected.end(), [&](const EntryRow &a, const EntryRow &b) {
            return skeyOfRow[a.id] != skeyOfRow[b.id] ? skeyOfRow[a.id] < skeyOfRow[b.id] : a.id < b.id;
        });
        nonEmpty += expected.empty() ? 0 : 1;

        const auto got = runSearch(r, text, cat, 10000);
        QVERIFY2(idsOf(got.rows) == idsOf(expected), qPrintable(QStringLiteral("query #%1: %2").arg(i).arg(text)));
        QVERIFY2(got.matches == expectedMatches, qPrintable(QStringLiteral("matches of query #%1: %2").arg(i).arg(text)));
        QVERIFY(!got.truncated && !got.cancelled);
    }
    qInfo() << "random queries with a non-empty answer:" << nonEmpty << "of 200";
    QVERIFY2(nonEmpty > 80, "the random queries should often find something");
}

void TstIndexStore::volumesSummary()
{
    Maker m;
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("a.db"));
    auto writer = IndexStore::open(file);
    QVERIFY(writer);
    auto reader = IndexStore::openReader(file);
    QVERIFY(reader);
    QVERIFY(reader->volumes().empty());

    const auto e = writer->beginVolume({u"E:\\", u"Backup", 7});
    const auto d = writer->beginVolume({u"D:\\", u"Data", 3});
    QVERIFY(e != 0 && d != 0);
    // Before the scans end: both rows are there, not complete, ordered by root path.
    auto vols = reader->volumes();
    QCOMPARE(vols.size(), std::size_t(2));
    QCOMPARE(qs(vols[0].info.rootPath), QStringLiteral("D:\\"));
    QCOMPARE(qs(vols[1].info.rootPath), QStringLiteral("E:\\"));
    QVERIFY(!vols[0].scanComplete && !vols[1].scanComplete);

    std::vector<ScanRecord> bd;
    for (int i = 0; i < 30; ++i)
        bd.push_back(m.make(u16(QStringLiteral("d%1").arg(i)), i % 2 ? Category::Image : Category::Video, 100 + i));
    std::vector<ScanRecord> be;
    for (int i = 0; i < 12; ++i)
        be.push_back(m.make(u16(QStringLiteral("e%1").arg(i)), Category::Audio, 5));
    be.push_back(m.make(u"folder", Category::Folder));
    QVERIFY(writer->appendBatch(d, bd));
    QVERIFY(writer->appendBatch(e, be));
    QVERIFY(writer->finishVolume(d));

    vols = reader->volumes();
    QCOMPARE(vols.size(), std::size_t(2));
    QCOMPARE(vols[0].id, d);
    QCOMPARE(qs(vols[0].info.label), QStringLiteral("Data"));
    QCOMPARE(vols[0].info.serial, std::uint32_t(3));
    QVERIFY(vols[0].scanComplete);
    QVERIFY(!vols[1].scanComplete);
    QCOMPARE(vols[1].id, e);
    QCOMPARE(qs(vols[1].info.label), QStringLiteral("Backup"));
    QCOMPARE(vols[1].info.serial, std::uint32_t(7));
    QCOMPARE(vols[0].counts.count(Category::Image), qint64(15));
    QCOMPARE(vols[0].counts.count(Category::Video), qint64(15));
    QCOMPARE(vols[0].counts.count(Category::Audio), qint64(0));
    QCOMPARE(vols[1].counts.count(Category::Audio), qint64(12));
    QCOMPARE(vols[1].counts.count(Category::Folder), qint64(1));
    QCOMPARE(vols[1].counts.bytes[static_cast<std::size_t>(Category::Audio)], qint64(60));
    qint64 imageBytes = 0;
    for (int i = 0; i < 30; ++i)
        imageBytes += (i % 2) ? 100 + i : 0;
    QCOMPARE(vols[0].counts.bytes[static_cast<std::size_t>(Category::Image)], imageBytes);

    QVERIFY(writer->finishVolume(e));
    vols = reader->volumes();
    QVERIFY(vols[0].scanComplete && vols[1].scanComplete);
    // The totals of the volumes add up to the totals of the library.
    core::LibraryCounts sum;
    for (const auto &v : vols) {
        for (std::size_t c = 0; c < sum.entries.size(); ++c) {
            sum.entries[c] += v.counts.entries[c];
            sum.bytes[c] += v.counts.bytes[c];
        }
    }
    QVERIFY(sum == reader->counts());
}

void TstIndexStore::overlappingScansKeepSearchComplete()
{
    // Two scans at once: the first one ends (lists and search come back), the second one goes on
    // appending. Its later rows must be searchable after it ends, and while it runs.
    Maker m;
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("a.db"));
    auto writer = IndexStore::open(file);
    QVERIFY(writer);
    auto reader = IndexStore::openReader(file);
    QVERIFY(reader);
    const auto a = writer->beginVolume({u"D:\\", u"A", 1});
    const auto b = writer->beginVolume({u"E:\\", u"B", 2});
    auto named = [&](const QString &prefix, int n) {
        std::vector<ScanRecord> v;
        for (int i = 0; i < n; ++i)
            v.push_back(m.make(u16(QStringLiteral("%1%2.txt").arg(prefix).arg(i)), Category::Document, 1));
        return v;
    };
    QVERIFY(writer->appendBatch(a, named(QStringLiteral("first"), 50)));
    QVERIFY(writer->appendBatch(b, named(QStringLiteral("second"), 40)));
    QVERIFY(writer->finishVolume(a));
    QCOMPARE(runSearch(*reader, QStringLiteral("first")).rows.size(), std::size_t(50));
    QVERIFY(writer->appendBatch(b, named(QStringLiteral("secondlater"), 30)));
    QCOMPARE(runSearch(*reader, QStringLiteral("secondlater")).rows.size(), std::size_t(30));
    QVERIFY(searchTableConsistent(file));
    QVERIFY(writer->finishVolume(b));
    QCOMPARE(runSearch(*reader, QStringLiteral("second")).rows.size(), std::size_t(70));
    QVERIFY(searchTableConsistent(file));
}

void TstIndexStore::removeEntryRules()
{
    Maker m;
    std::vector<ScanRecord> batch;
    batch.push_back(m.make(u"keep alpha.txt", Category::Document, 10));
    batch.push_back(m.make(u"remove alpha.txt", Category::Document, 20));
    batch.push_back(m.make(u"remove beta.jpg", Category::Image, 30));
    batch.push_back(m.make(u"alpha folder", Category::Folder));
    Filled f;
    QVERIFY(f.init(batch));
    auto &r = *f.reader;
    auto docs = r.openView({Category::Document});
    const auto rows = allRows(*docs);
    QCOMPARE(rows.size(), std::size_t(2));
    core::EntryId removeId = 0;
    for (const EntryRow &row : rows) {
        if (qs(row.name).startsWith(QLatin1String("remove")))
            removeId = row.id;
    }
    QVERIFY(removeId != 0);
    core::EntryId folderId = 0;
    {
        auto folders = r.openView({Category::Folder});
        folderId = allRows(*folders).at(0).id;
    }

    // The writer used for the removal is a new one on the existing file: no scan runs.
    f.store.reset();
    auto writer = IndexStore::open(f.file);
    QVERIFY(writer);
    QVERIFY(!writer->removeEntry(0));
    QVERIFY(!writer->removeEntry(987654));
    QVERIFY(!writer->removeEntry(folderId));
    QCOMPARE(runSearch(r, QStringLiteral("alpha")).rows.size(), std::size_t(2));
    QVERIFY(writer->removeEntry(removeId));
    QVERIFY(!writer->removeEntry(removeId));

    const auto after = runSearch(r, QStringLiteral("alpha"));
    QCOMPARE(namesOf(after.rows), QStringList{QStringLiteral("keep alpha.txt")});
    QCOMPARE(after.matches[static_cast<std::size_t>(Category::Document)], qint64(1));
    QCOMPARE(runSearch(r, QStringLiteral("remove")).rows.size(), std::size_t(1)); // the image is still there
    QCOMPARE(r.counts().count(Category::Document), qint64(1));
    QCOMPARE(r.counts().bytes[static_cast<std::size_t>(Category::Document)], qint64(10));
    QVERIFY(keptCountsEqualTable(f.file, r));
    QVERIFY(searchTableConsistent(f.file));
    docs->refresh();
    QCOMPARE(docs->rowCount(), qint64(1));
    QVERIFY(r.fullPath(removeId).empty());
}

void TstIndexStore::removeVolumeRules()
{
    Maker m;
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("a.db"));
    auto writer = IndexStore::open(file);
    QVERIFY(writer);
    const auto a = writer->beginVolume({u"D:\\", u"A", 1});
    const auto b = writer->beginVolume({u"E:\\", u"B", 2});
    std::vector<ScanRecord> ba;
    std::vector<ScanRecord> bb;
    for (int i = 0; i < 200; ++i) {
        ba.push_back(m.make(u16(QStringLiteral("shared%1 only-on-a").arg(i)), i % 5 ? Category::Image : Category::Document, i));
        bb.push_back(m.make(u16(QStringLiteral("shared%1 only-on-b").arg(i)), Category::Video, 2 * i));
    }
    ba.push_back(m.make(u"folder on a", Category::Folder));
    QVERIFY(writer->appendBatch(a, ba));
    QVERIFY(writer->appendBatch(b, bb));
    QVERIFY(!writer->removeVolume(a)); // being scanned by this writer
    QVERIFY(!writer->removeVolume(b));
    QVERIFY(writer->finishVolume(a));
    QVERIFY(!writer->removeVolume(b)); // b is still being scanned
    QVERIFY(writer->finishVolume(b));

    auto reader = IndexStore::openReader(file);
    QVERIFY(reader);
    QCOMPARE(runSearch(*reader, QStringLiteral("shared")).matches[static_cast<std::size_t>(Category::Video)], qint64(200));
    QVERIFY(!writer->removeVolume(core::VolumeId(999)));
    QVERIFY(!writer->removeVolume(0));
    auto view = reader->openView({std::nullopt});
    QCOMPARE(view->rowCount(), qint64(400));

    QVERIFY(writer->removeVolume(a));
    QVERIFY(!writer->removeVolume(a));
    QCOMPARE(runSearch(*reader, QStringLiteral("only-on-a")).rows.size(), std::size_t(0));
    const auto left = runSearch(*reader, QStringLiteral("shared"));
    QCOMPARE(left.rows.size(), std::size_t(200));
    QCOMPARE(left.matches[static_cast<std::size_t>(Category::Image)], qint64(0));
    QCOMPARE(runSearch(*reader, QStringLiteral("s")).rows.size(), std::size_t(200));
    QCOMPARE(reader->volumes().size(), std::size_t(1));
    QCOMPARE(reader->volumes()[0].id, b);
    QCOMPARE(reader->counts().count(Category::Image), qint64(0));
    QCOMPARE(reader->counts().count(Category::Video), qint64(200));
    QCOMPARE(reader->counts().count(Category::Folder), qint64(0));
    QVERIFY(keptCountsEqualTable(file, *reader));
    QVERIFY(searchTableConsistent(file));
    view->refresh();
    QCOMPARE(view->rowCount(), qint64(200));

    // The last volume goes too; the library is empty and a new scan works.
    QVERIFY(writer->removeVolume(b));
    QCOMPARE(reader->volumes().size(), std::size_t(0));
    QVERIFY(runSearch(*reader, QStringLiteral("shared")).rows.empty());
    QVERIFY(keptCountsEqualTable(file, *reader));
    QVERIFY(searchTableConsistent(file));
    const auto again = writer->beginVolume({u"D:\\", u"A", 1});
    QVERIFY(again != 0);
    QVERIFY(writer->appendBatch(again, std::vector<ScanRecord>{m.make(u"fresh start.txt", Category::Document, 3)}));
    QVERIFY(writer->finishVolume(again));
    QCOMPARE(runSearch(*reader, QStringLiteral("fresh")).rows.size(), std::size_t(1));
    QVERIFY(searchTableConsistent(file));
}

void TstIndexStore::removeSeenWholeByOtherConnection()
{
    // A reader running searches on another thread sees a removal either not at all or completely.
    Maker m;
    std::vector<ScanRecord> keep;
    for (int i = 0; i < 300; ++i)
        keep.push_back(m.make(u16(QStringLiteral("zeta%1.txt").arg(i)), Category::Document, 1));
    Filled f;
    QVERIFY(f.init(keep));
    f.store.reset();
    auto writer = IndexStore::open(f.file);
    QVERIFY(writer);
    const auto second = writer->beginVolume({u"E:\\", u"B", 2});
    std::vector<ScanRecord> other;
    for (int i = 0; i < 2000; ++i)
        other.push_back(m.make(u16(QStringLiteral("zeta-other%1.txt").arg(i)), Category::Document, 1));
    QVERIFY(writer->appendBatch(second, other));
    QVERIFY(writer->finishVolume(second));

    std::atomic<bool> stop{false};
    std::atomic<int> bad{0};
    std::thread t([&] {
        auto reader = IndexStore::openReader(f.file);
        if (!reader) {
            bad = 1000;
            return;
        }
        while (!stop) {
            const auto res = runSearch(*reader, QStringLiteral("zeta"), std::nullopt, 10000);
            const auto n = res.matches[static_cast<std::size_t>(Category::Document)];
            if ((n != 2300 && n != 300) || static_cast<qint64>(res.rows.size()) != n)
                ++bad;
        }
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    QVERIFY(writer->removeVolume(second));
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    stop = true;
    t.join();
    QCOMPARE(bad.load(), 0);
}

void TstIndexStore::scanSessionBuildsIndexesOnce()
{
    // beginScan() .. endScan(): lists and search stay empty after every finishVolume() and are
    // complete after endScan(), also for a volume whose scan was cancelled (never finished).
    Maker m;
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("a.db"));
    auto writer = IndexStore::open(file);
    QVERIFY(writer);
    auto reader = IndexStore::openReader(file);
    QVERIFY(reader);
    auto named = [&](const QString &prefix, int n) {
        std::vector<ScanRecord> v;
        for (int i = 0; i < n; ++i)
            v.push_back(m.make(u16(QStringLiteral("%1%2.txt").arg(prefix).arg(i)), Category::Document, 1));
        return v;
    };

    writer->beginScan();
    const auto a = writer->beginVolume({u"D:\\", u"A", 1});
    QVERIFY(writer->appendBatch(a, named(QStringLiteral("first"), 50)));
    QVERIFY(writer->finishVolume(a));
    auto view = reader->openView({Category::Document});
    QVERIFY(view);
    QCOMPARE(view->rowCount(), std::int64_t(0));
    QCOMPARE(runSearch(*reader, QStringLiteral("first")).rows.size(), std::size_t(0));
    QCOMPARE(reader->counts().count(Category::Document), std::int64_t(50)); // counts stay live

    const auto b = writer->beginVolume({u"E:\\", u"B", 2});
    QVERIFY(writer->appendBatch(b, named(QStringLiteral("second"), 40)));
    QVERIFY(writer->finishVolume(b));
    const auto c = writer->beginVolume({u"G:\\", u"C", 3});
    QVERIFY(writer->appendBatch(c, named(QStringLiteral("third"), 30))); // cancelled: no finishVolume
    view->refresh();
    QCOMPARE(view->rowCount(), std::int64_t(0));

    QVERIFY(writer->endScan());
    view->refresh();
    QCOMPARE(view->rowCount(), std::int64_t(120));
    QVERIFY(waitReady(*view));
    QCOMPARE(view->rows(0, 200).size(), std::size_t(120));
    QCOMPARE(runSearch(*reader, QStringLiteral("second")).rows.size(), std::size_t(40));
    QCOMPARE(runSearch(*reader, QStringLiteral("third")).rows.size(), std::size_t(30));
    QVERIFY(searchTableConsistent(file));
    const auto volumes = reader->volumes();
    QCOMPARE(volumes.size(), std::size_t(3));
    QCOMPARE(volumes[0].scanComplete, true);
    QCOMPARE(volumes[2].scanComplete, false);

    // Explicit full scan sessions (beginScan..endScan) use bulk-load mode on rescans too,
    // dropping and rebuilding the indexes once instead of slow row-by-row FTS5 deletes.
    writer->beginScan();
    const auto again = writer->beginVolume({u"D:\\", u"A", 1});
    QCOMPARE(again, a);
    QCOMPARE(metaValue(file, QStringLiteral("list_indexes")), QStringLiteral("0"));
    QVERIFY(view->rows(0, 10).empty());
    QVERIFY(writer->appendBatch(again, named(QStringLiteral("first"), 5)));
    QVERIFY(writer->finishVolume(again));
    QVERIFY(writer->endScan());
    view->refresh();
    QCOMPARE(view->rowCount(), std::int64_t(75));
    QVERIFY(searchTableConsistent(file));

    // Without a session every finishVolume() still leaves the index complete.
    const auto d = writer->beginVolume({u"H:\\", u"D", 4});
    QVERIFY(writer->appendBatch(d, named(QStringLiteral("fourth"), 7)));
    QVERIFY(writer->finishVolume(d));
    view->refresh();
    QCOMPARE(view->rowCount(), std::int64_t(82));
}

void TstIndexStore::crashKeepsSearchWorking()
{
    Maker m;
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("a.db"));
    {
        auto store = IndexStore::open(file);
        QVERIFY(store);
        const auto v = store->beginVolume(volume(QStringLiteral("D:\\")));
        std::vector<ScanRecord> batch;
        for (int i = 0; i < 400; ++i)
            batch.push_back(m.make(u16(QStringLiteral("crash%1 name.dat").arg(i)), Category::Other, 7));
        QVERIFY(store->appendBatch(v, batch));
        // Destroyed between appendBatch and finishVolume.
    }
    {
        auto reader = IndexStore::openReader(file);
        QVERIFY(reader);
        QVERIFY(runSearch(*reader, QStringLiteral("crash")).rows.empty()); // hidden until the repair
    }
    OpenStatus status = OpenStatus::Failed;
    auto store = IndexStore::open(file, &status);
    QVERIFY(store);
    QCOMPARE(status, OpenStatus::Opened);
    auto reader = IndexStore::openReader(file);
    QVERIFY(reader);
    QCOMPARE(runSearch(*reader, QStringLiteral("crash")).rows.size(), std::size_t(400));
    std::size_t expected = 0;
    for (int i = 0; i < 400; ++i)
        expected += QString::number(i).contains(QLatin1String("12")) ? 1 : 0;
    QCOMPARE(runSearch(*reader, QStringLiteral("name.dat 12")).rows.size(), expected);
    auto view = reader->openView({Category::Other, core::SortOrder::LargestFirst});
    QCOMPARE(view->rowCount(), qint64(400));
    QVERIFY(searchTableConsistent(file));
    QVERIFY(keptCountsEqualTable(file, *reader));
}

void TstIndexStore::backgroundPass()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("a.db"));
    auto store = IndexStore::open(file);
    QVERIFY(store);
    Maker m;
    const auto v = store->beginVolume(volume(QStringLiteral("D:\\")));
    std::vector<int> numbers(5000);
    for (int i = 0; i < 5000; ++i)
        numbers[static_cast<std::size_t>(i)] = i;
    std::mt19937 gen(7);
    std::shuffle(numbers.begin(), numbers.end(), gen);
    std::vector<ScanRecord> batch;
    for (int n : numbers) {
        batch.push_back(m.make(u16(QStringLiteral("f%1").arg(n, 5, 10, QLatin1Char('0'))),
                               n % 5 == 0 ? Category::Document : Category::Image, n));
    }
    QVERIFY(store->appendBatch(v, batch));
    QVERIFY(store->finishVolume(v));

    auto reader = IndexStore::openReader(file);
    QVERIFY(reader);

    // A category view: the count is right at once, the first rows are complete before ready.
    auto view = reader->openView({Category::Image});
    QVERIFY(view);
    QCOMPARE(view->rowCount(), qint64(4000));
    QCOMPARE(view->rows(0, 100).size(), std::size_t(100));
    QVERIFY(waitReady(*view));
    const auto full = allRows(*view);
    QCOMPARE(full.size(), std::size_t(4000));
    const std::vector<core::EntryId> fullIds = idsOf(full);
    for (int first : {0, 1, 255, 256, 257, 1000, 3000, 3999}) {
        for (int count : {1, 100, 300}) {
            const std::size_t end = std::min<std::size_t>(4000, static_cast<std::size_t>(first + count));
            const std::vector<core::EntryId> expected(fullIds.begin() + first,
                                                      fullIds.begin() + static_cast<std::ptrdiff_t>(end));
            QCOMPARE(idsOf(view->rows(first, count)), expected);
        }
    }

    // The All view.
    auto all = reader->openView({std::nullopt});
    QCOMPARE(all->rowCount(), qint64(5000));
    QCOMPARE(allRows(*all).size(), std::size_t(5000));

    // refresh() twice in a row gives a consistent view.
    view->refresh();
    view->refresh();
    QCOMPARE(view->rowCount(), qint64(4000));
    QCOMPARE(idsOf(allRows(*view)), fullIds);

    // A date filter: the count is right at once.
    core::ViewSpec spec;
    spec.category = Category::Image;
    spec.modifiedSinceMs = 1000 + 2500;
    qint64 expectedCount = 0;
    for (const EntryRow &r : full)
        expectedCount += r.mtimeMs >= spec.modifiedSinceMs ? 1 : 0;
    QVERIFY(expectedCount > 300 && expectedCount < 4000);
    auto recent = reader->openView(spec);
    QCOMPARE(recent->rowCount(), expectedCount);
    QCOMPARE(allRows(*recent).size(), static_cast<std::size_t>(expectedCount));

    // During a non-session single-volume rescan (background catch-up without beginScan()) when
    // the library already has entries, lists stay visible when kBulkLoadEveryScan is false (F-030).
    auto writer = IndexStore::open(file);
    QVERIFY(writer);
    const auto v2 = writer->beginVolume(volume(QStringLiteral("E:\\"), 2));
    QVERIFY(v2 != 0);
    auto during = reader->openView({Category::Image});
    QVERIFY(during);
    if (index::detail::kBulkLoadEveryScan) {
        QCOMPARE(during->rowCount(), qint64(0));
        QVERIFY(during->ready());
        QVERIFY(during->rows(0, 10).empty());
    } else {
        QCOMPARE(during->rowCount(), qint64(4000));
        QCOMPARE(during->rows(0, 10).size(), std::size_t(10));
    }
    QVERIFY(writer->finishVolume(v2));
}

void TstIndexStore::backgroundPassCancelsFast()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("a.db"));
    {
        auto store = IndexStore::open(file);
        QVERIFY(store);
        Maker m;
        const auto v = store->beginVolume(volume(QStringLiteral("D:\\")));
        std::vector<ScanRecord> batch;
        for (int i = 0; i < 50000; ++i)
            batch.push_back(m.make(u16(QStringLiteral("n%1").arg(i)), Category::Image, i));
        QVERIFY(store->appendBatch(v, batch));
        QVERIFY(store->finishVolume(v));
    }
    auto reader = IndexStore::openReader(file);
    QVERIFY(reader);
    for (int round = 0; round < 20; ++round) {
        auto view = reader->openView({Category::Image});
        QVERIFY(view);
        QCOMPARE(view->rowCount(), qint64(50000));
        QElapsedTimer t;
        t.start();
        view.reset();
        QVERIFY2(t.elapsed() < 200, qPrintable(QStringLiteral("destroying a view took %1 ms").arg(t.elapsed())));
    }
}

void TstIndexStore::dateCountUsesDateIndex()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("a.db"));
    auto store = IndexStore::open(file);
    QVERIFY(store);
    Maker m;
    const auto v = store->beginVolume(volume(QStringLiteral("D:\\")));
    std::vector<ScanRecord> batch;
    for (int i = 0; i < 2000; ++i)
        batch.push_back(m.make(u16(QStringLiteral("n%1").arg(i)), i % 2 ? Category::Image : Category::Video, i));
    QVERIFY(store->appendBatch(v, batch));
    QVERIFY(store->finishVolume(v));

    TestDb t(file);
    QVERIFY(t.isOpen());
    for (const bool all : {false, true}) {
        QSqlQuery q(t.db());
        QString sql = index::detail::countSinceSql(all);
        sql.replace(QLatin1Char('?'), QLatin1Char('1'));
        QVERIFY(q.exec(QStringLiteral("EXPLAIN QUERY PLAN ") + sql));
        QString plan;
        while (q.next())
            plan += q.value(3).toString() + QLatin1Char('\n');
        const QString index = index::detail::indexName(all, core::SortOrder::NewestFirst);
        QVERIFY2(plan.contains(index) && plan.contains(QLatin1String("SEARCH")) && !plan.contains(QLatin1String("SCAN entries")),
                 qPrintable(plan));
    }
}

void TstIndexStore::deltaUpsertRenameAndCategoryChange()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("delta.db"));
    auto store = IndexStore::open(file);
    QVERIFY(store);
    auto reader = IndexStore::openReader(file);
    QVERIFY(reader);

    Maker m;
    ScanRecord rootRec = m.make(u"D:\\", Category::Folder, 0, {}, core::EntryFlags::Root);
    ScanRecord dlRec = m.make(u"download.crdownload", Category::Other, 100, rootRec.fid);
    const auto v = store->beginVolume(volume(QStringLiteral("D:\\"), 1));
    QVERIFY(v != 0);
    QVERIFY(store->appendBatch(v, std::vector<ScanRecord>{rootRec, dlRec}));
    QVERIFY(store->finishVolume(v));

    // Insert a photo + update download.crdownload -> vacation.jpg (Other -> Image)
    ScanRecord noteRec = m.make(u"notes.txt", Category::Document, 50, rootRec.fid);
    ScanRecord renamed = dlRec;
    renamed.name = u"vacation.jpg";
    renamed.size = 2048;
    renamed.category = Category::Image;
    renamed.mtimeMs = 9999;

    core::IndexDelta delta;
    delta.volume = v;
    delta.upserts = {noteRec, renamed};
    delta.newAnchor = core::VolumeJournalAnchor{42ULL, 777LL};
    const core::DeltaApplyResult res = store->applyDelta(delta);
    QVERIFY(res.ok);
    QCOMPARE(res.upserted, qint64(2));
    QCOMPARE(res.removed, qint64(0));
    QVERIFY((res.touchedCategories & (1u << int(Category::Other))) != 0);
    QVERIFY((res.touchedCategories & (1u << int(Category::Image))) != 0);
    QVERIFY((res.touchedCategories & (1u << int(Category::Document))) != 0);

    const auto counts = reader->counts();
    QCOMPARE(counts.count(Category::Other), qint64(0));
    QCOMPARE(counts.bytes[std::size_t(Category::Other)], qint64(0));
    QCOMPARE(counts.count(Category::Image), qint64(1));
    QCOMPARE(counts.bytes[std::size_t(Category::Image)], qint64(2048));
    QCOMPARE(counts.count(Category::Document), qint64(1));
    QCOMPARE(counts.bytes[std::size_t(Category::Document)], qint64(50));

    // Search reflects renamed match key and removed old key
    QVERIFY(runSearch(*reader, QStringLiteral("crdownload")).rows.empty());
    QCOMPARE(runSearch(*reader, QStringLiteral("vacation")).rows.size(), std::size_t(1));
    QCOMPARE(runSearch(*reader, QStringLiteral("notes")).rows.size(), std::size_t(1));
    QVERIFY(searchTableConsistent(file));

    // Re-applying identical upserts is a no-op
    core::IndexDelta noop;
    noop.volume = v;
    noop.upserts = {noteRec, renamed};
    const auto noopRes = store->applyDelta(noop);
    QVERIFY(noopRes.ok);
    QCOMPARE(noopRes.upserted, qint64(0));

    // Delete single file via removeFiles
    core::IndexDelta del;
    del.volume = v;
    del.removeFiles = {noteRec.fid};
    const auto delRes = store->applyDelta(del);
    QVERIFY(delRes.ok);
    QCOMPARE(delRes.removed, qint64(1));
    QCOMPARE(reader->counts().count(Category::Document), qint64(0));
    QVERIFY(runSearch(*reader, QStringLiteral("notes")).rows.empty());
    QVERIFY(searchTableConsistent(file));
}

void TstIndexStore::deltaRecursiveSubtreeDelete()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("tree.db"));
    auto store = IndexStore::open(file);
    QVERIFY(store);
    auto reader = IndexStore::openReader(file);
    QVERIFY(reader);

    Maker m;
    ScanRecord rootRec = m.make(u"D:\\", Category::Folder, 0, {}, core::EntryFlags::Root);
    ScanRecord topDir = m.make(u"FolderA", Category::Folder, 0, rootRec.fid);
    ScanRecord subDir = m.make(u"SubB", Category::Folder, 0, topDir.fid);
    ScanRecord deepDir = m.make(u"DeepC", Category::Folder, 0, subDir.fid);
    ScanRecord f1 = m.make(u"one.jpg", Category::Image, 100, topDir.fid);
    ScanRecord f2 = m.make(u"two.mp4", Category::Video, 200, subDir.fid);
    ScanRecord f3 = m.make(u"three.txt", Category::Document, 300, deepDir.fid);
    ScanRecord survivor = m.make(u"keep.txt", Category::Document, 50, rootRec.fid);

    const auto v = store->beginVolume(volume(QStringLiteral("D:\\"), 1));
    QVERIFY(store->appendBatch(v, std::vector<ScanRecord>{rootRec, topDir, subDir, deepDir, f1, f2, f3, survivor}));
    QVERIFY(store->finishVolume(v));

    core::IndexDelta delta;
    delta.volume = v;
    delta.removeSubtrees = {topDir.fid};
    const auto res = store->applyDelta(delta);
    QVERIFY(res.ok);
    QCOMPARE(res.removed, qint64(6)); // topDir, subDir, deepDir, f1, f2, f3
    const auto counts = reader->counts();
    QCOMPARE(counts.count(Category::Folder), qint64(1)); // rootRec only
    QCOMPARE(counts.count(Category::Image), qint64(0));
    QCOMPARE(counts.count(Category::Video), qint64(0));
    QCOMPARE(counts.count(Category::Document), qint64(1));
    QCOMPARE(counts.bytes[std::size_t(Category::Document)], qint64(50));
    QVERIFY(runSearch(*reader, QStringLiteral("one")).rows.empty());
    QVERIFY(runSearch(*reader, QStringLiteral("three")).rows.empty());
    QCOMPARE(runSearch(*reader, QStringLiteral("keep")).rows.size(), std::size_t(1));
    QVERIFY(searchTableConsistent(file));
}

void TstIndexStore::journalAnchorAndFolderStamps()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("journal.db"));
    auto store = IndexStore::open(file);
    QVERIFY(store);
    auto reader = IndexStore::openReader(file);
    QVERIFY(reader);

    Maker m;
    ScanRecord rootRec = m.make(u"D:\\", Category::Folder, 0, {}, core::EntryFlags::Root);
    rootRec.mtimeMs = 111;
    ScanRecord f1 = m.make(u"Alpha", Category::Folder, 0, rootRec.fid);
    f1.mtimeMs = 222;
    ScanRecord f2 = m.make(u"Beta", Category::Folder, 0, f1.fid);
    f2.mtimeMs = 333;
    ScanRecord leaf = m.make(u"doc.txt", Category::Document, 10, f2.fid);

    const auto v = store->beginVolume(volume(QStringLiteral("D:\\"), 99));
    QVERIFY(store->appendBatch(v, std::vector<ScanRecord>{rootRec, f1, f2, leaf}));
    QVERIFY(store->setVolumeJournal(v, {0xCAFEBABE12345678ULL, 987654321LL}));
    QVERIFY(store->finishVolume(v));

    const auto vols = reader->volumes();
    QCOMPARE(vols.size(), std::size_t(1));
    QCOMPARE(vols[0].journal.journalId, std::uint64_t(0xCAFEBABE12345678ULL));
    QCOMPARE(vols[0].journal.lastUsn, std::int64_t(987654321LL));

    const auto stamps = reader->folderStamps(v);
    QCOMPARE(stamps.size(), std::size_t(3));
    std::map<std::u16string, std::int64_t> byRel;
    for (const auto &s : stamps)
        byRel[s.relativePath] = s.mtimeMs;
    QCOMPARE(byRel[u""], std::int64_t(111));
    QCOMPARE(byRel[u"Alpha"], std::int64_t(222));
    QCOMPARE(byRel[u"Alpha\\Beta"], std::int64_t(333));
}

void TstIndexStore::findFileIdByPathLookup()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("lookup.db"));
    auto store = IndexStore::open(file);
    QVERIFY(store);

    Maker m;
    ScanRecord rootRec = m.make(u"D:\\", Category::Folder, 0, {}, core::EntryFlags::Root);
    ScanRecord folder = m.make(u"Photos", Category::Folder, 0, rootRec.fid);
    ScanRecord pic = m.make(u"Cat.JPG", Category::Image, 123, folder.fid);
    const auto v = store->beginVolume(volume(QStringLiteral("D:\\"), 1));
    QVERIFY(store->appendBatch(v, std::vector<ScanRecord>{rootRec, folder, pic}));
    QVERIFY(store->finishVolume(v));

    const std::array<std::u16string, 2> segs{u"photos", u"cat.jpg"};
    const auto found = store->findFileIdByPath(v, segs);
    QVERIFY(found.has_value());
    QCOMPARE(*found, pic.fid);

    const std::array<std::u16string, 2> missing{u"photos", u"dog.jpg"};
    QVERIFY(!store->findFileIdByPath(v, missing).has_value());
}

void TstIndexStore::folderSizesComputedOnScanAndSortedBySize()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("folders.db"));
    Maker m;

    ScanRecord rootRec = m.make(u"D:\\", Category::Folder, 0, {}, core::EntryFlags::Root);
    ScanRecord big = m.make(u"Big", Category::Folder, 0, rootRec.fid);
    ScanRecord inner = m.make(u"Inner", Category::Folder, 0, big.fid);
    ScanRecord small = m.make(u"Small", Category::Folder, 0, rootRec.fid);
    ScanRecord empty = m.make(u"Empty", Category::Folder, 0, rootRec.fid);
    ScanRecord fInner = m.make(u"video.mp4", Category::Video, 5000, inner.fid);
    ScanRecord fBig = m.make(u"photo.jpg", Category::Image, 1000, big.fid);
    ScanRecord fSmall = m.make(u"note.txt", Category::Document, 200, small.fid);

    {
        auto store = IndexStore::open(file);
        QVERIFY(store);
        store->beginScan();
        const auto v = store->beginVolume(volume(QStringLiteral("D:\\"), 1));
        QVERIFY(store->appendBatch(v, std::vector<ScanRecord>{rootRec, big, inner, small, empty, fInner, fBig, fSmall}));
        QVERIFY(store->finishVolume(v));
        QVERIFY(store->endScan());
    }

    auto verifySizes = [&] {
        auto reader = IndexStore::openReader(file);
        QVERIFY(reader);
        auto view = reader->openView({Category::Folder, core::SortOrder::LargestFirst});
        QVERIFY(view);
        const auto rows = allRows(*view);
        QCOMPARE(namesOf(rows), (QStringList{QStringLiteral("D:\\"), QStringLiteral("Big"), QStringLiteral("Inner"),
                                             QStringLiteral("Small"), QStringLiteral("Empty")}));
        QCOMPARE(rows[0].size, std::int64_t(6200));
        QCOMPARE(rows[1].size, std::int64_t(6000));
        QCOMPARE(rows[2].size, std::int64_t(5000));
        QCOMPARE(rows[3].size, std::int64_t(200));
        QCOMPARE(rows[4].size, std::int64_t(0));
        QCOMPARE(reader->counts().bytes[static_cast<std::size_t>(Category::Folder)], std::int64_t(0));
        QVERIFY(keptCountsEqualTable(file, *reader));
    };

    verifySizes();

    // Verify single-volume non-session finishVolume also computes sizes.
    {
        auto store = IndexStore::open(file);
        QVERIFY(store);
        const auto v = store->beginVolume(volume(QStringLiteral("D:\\"), 1));
        QVERIFY(store->appendBatch(v, std::vector<ScanRecord>{rootRec, big, inner, small, empty, fInner, fBig, fSmall}));
        QVERIFY(store->finishVolume(v));
    }
    verifySizes();

    // Simulate an older DB without folder_sizes_version and zeroed folder sizes.
    {
        TestDb t(file);
        QVERIFY(t.isOpen());
        QSqlQuery q(t.db());
        QVERIFY(q.exec(QStringLiteral("UPDATE entries SET size = 0 WHERE cat = 0")));
        QVERIFY(q.exec(QStringLiteral("DELETE FROM meta WHERE key = 'folder_sizes_version'")));
    }
    {
        auto store = IndexStore::open(file);
        QVERIFY(store);
    }
    QCOMPARE(metaValue(file, QStringLiteral("folder_sizes_version")), QStringLiteral("1"));
    verifySizes();
}

void TstIndexStore::folderSizesUpdatedOnDeltaAndRemove()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("delta_sizes.db"));
    Maker m;

    ScanRecord rootRec = m.make(u"D:\\", Category::Folder, 0, {}, core::EntryFlags::Root);
    ScanRecord dirA = m.make(u"A", Category::Folder, 0, rootRec.fid);
    ScanRecord dirB = m.make(u"B", Category::Folder, 0, rootRec.fid);
    ScanRecord file1 = m.make(u"f1.bin", Category::Other, 100, dirA.fid);
    ScanRecord file2 = m.make(u"f2.bin", Category::Other, 400, dirA.fid);

    auto store = IndexStore::open(file);
    QVERIFY(store);
    auto reader = IndexStore::openReader(file);
    QVERIFY(reader);
    const auto v = store->beginVolume(volume(QStringLiteral("D:\\"), 1));
    QVERIFY(store->appendBatch(v, std::vector<ScanRecord>{rootRec, dirA, dirB, file1, file2}));
    QVERIFY(store->finishVolume(v));

    auto sizeOfFolder = [&](const QString &name) -> std::int64_t {
        auto view = reader->openView({Category::Folder});
        for (const EntryRow &r : allRows(*view)) {
            if (qs(r.name) == name)
                return r.size;
        }
        return -1;
    };
    auto idOfFile = [&](const QString &name) -> core::EntryId {
        auto view = reader->openView({Category::Other});
        for (const EntryRow &r : allRows(*view)) {
            if (qs(r.name) == name)
                return r.id;
        }
        return 0;
    };

    QCOMPARE(sizeOfFolder(QStringLiteral("D:\\")), std::int64_t(500));
    QCOMPARE(sizeOfFolder(QStringLiteral("A")), std::int64_t(500));
    QCOMPARE(sizeOfFolder(QStringLiteral("B")), std::int64_t(0));

    // removeEntry subtracts from parent and root.
    QVERIFY(store->removeEntry(idOfFile(QStringLiteral("f1.bin"))));
    QCOMPARE(sizeOfFolder(QStringLiteral("A")), std::int64_t(400));
    QCOMPARE(sizeOfFolder(QStringLiteral("D:\\")), std::int64_t(400));

    // New file listed BEFORE its new parent folder in delta.upserts.
    ScanRecord subNew = m.make(u"SubNew", Category::Folder, 0, dirB.fid);
    ScanRecord fNew = m.make(u"fnew.bin", Category::Other, 300, subNew.fid);
    {
        core::IndexDelta d;
        d.volume = v;
        d.upserts = {fNew, subNew};
        const auto res = store->applyDelta(d);
        QVERIFY(res.ok);
        QVERIFY((res.touchedCategories & (std::uint32_t{1} << static_cast<int>(Category::Folder))) != 0);
    }
    QCOMPARE(sizeOfFolder(QStringLiteral("SubNew")), std::int64_t(300));
    QCOMPARE(sizeOfFolder(QStringLiteral("B")), std::int64_t(300));
    QCOMPARE(sizeOfFolder(QStringLiteral("D:\\")), std::int64_t(700));

    // Grow file2 (400 -> 900) and move to B.
    file2.size = 900;
    file2.parentFid = dirB.fid;
    {
        core::IndexDelta d;
        d.volume = v;
        d.upserts = {file2};
        QVERIFY(store->applyDelta(d).ok);
    }
    QCOMPARE(sizeOfFolder(QStringLiteral("A")), std::int64_t(0));
    QCOMPARE(sizeOfFolder(QStringLiteral("B")), std::int64_t(1200));
    QCOMPARE(sizeOfFolder(QStringLiteral("D:\\")), std::int64_t(1200));

    // Rename SubNew (r.size = 0) -> preserves 300 B.
    subNew.name = u"SubRenamed";
    subNew.size = 0;
    {
        core::IndexDelta d;
        d.volume = v;
        d.upserts = {subNew};
        QVERIFY(store->applyDelta(d).ok);
    }
    QCOMPARE(sizeOfFolder(QStringLiteral("SubRenamed")), std::int64_t(300));

    // Move SubRenamed from B to A (r.size = 0) -> B drops to 900, A rises to 300.
    subNew.parentFid = dirA.fid;
    subNew.size = 0;
    {
        core::IndexDelta d;
        d.volume = v;
        d.upserts = {subNew};
        QVERIFY(store->applyDelta(d).ok);
    }
    QCOMPARE(sizeOfFolder(QStringLiteral("SubRenamed")), std::int64_t(300));
    QCOMPARE(sizeOfFolder(QStringLiteral("A")), std::int64_t(300));
    QCOMPARE(sizeOfFolder(QStringLiteral("B")), std::int64_t(900));
    QCOMPARE(sizeOfFolder(QStringLiteral("D:\\")), std::int64_t(1200));

    // removeFiles on f2.bin inside B -> B drops to 0, D:\ drops to 300.
    {
        core::IndexDelta d;
        d.volume = v;
        d.removeFiles = {file2.fid};
        QVERIFY(store->applyDelta(d).ok);
    }
    QCOMPARE(sizeOfFolder(QStringLiteral("B")), std::int64_t(0));
    QCOMPARE(sizeOfFolder(QStringLiteral("D:\\")), std::int64_t(300));

    // removeSubtrees on SubRenamed inside A -> A and D:\ drop to 0.
    {
        core::IndexDelta d;
        d.volume = v;
        d.removeSubtrees = {subNew.fid};
        QVERIFY(store->applyDelta(d).ok);
    }
    QCOMPARE(sizeOfFolder(QStringLiteral("A")), std::int64_t(0));
    QCOMPARE(sizeOfFolder(QStringLiteral("D:\\")), std::int64_t(0));

    // refreshedFolders removes vanished child file + vanished subfolder.
    ScanRecord subGone = m.make(u"SubGone", Category::Folder, 0, dirA.fid);
    ScanRecord fDirect = m.make(u"direct.bin", Category::Other, 150, dirA.fid);
    ScanRecord fSub = m.make(u"sub.bin", Category::Other, 250, subGone.fid);
    {
        core::IndexDelta d;
        d.volume = v;
        d.upserts = {subGone, fDirect, fSub};
        QVERIFY(store->applyDelta(d).ok);
    }
    QCOMPARE(sizeOfFolder(QStringLiteral("A")), std::int64_t(400));
    QCOMPARE(sizeOfFolder(QStringLiteral("D:\\")), std::int64_t(400));
    {
        core::IndexDelta d;
        d.volume = v;
        d.refreshedFolders = {{dirA.fid, {}}};
        QVERIFY(store->applyDelta(d).ok);
    }
    QCOMPARE(sizeOfFolder(QStringLiteral("A")), std::int64_t(0));
    QCOMPARE(sizeOfFolder(QStringLiteral("D:\\")), std::int64_t(0));
    QCOMPARE(reader->counts().bytes[static_cast<std::size_t>(Category::Folder)], std::int64_t(0));
    QVERIFY(keptCountsEqualTable(file, *reader));
}

void TstIndexStore::folderSizesCycleSafe()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("cycle.db"));
    Maker m;

    ScanRecord fA = m.make(u"CycleA", Category::Folder, 0);
    ScanRecord fB = m.make(u"CycleB", Category::Folder, 0);
    fA.parentFid = fB.fid;
    fB.parentFid = fA.fid;
    ScanRecord item = m.make(u"x.bin", Category::Other, 50, fA.fid);

    auto store = IndexStore::open(file);
    QVERIFY(store);
    const auto v = store->beginVolume(volume(QStringLiteral("D:\\"), 1));
    QVERIFY(store->appendBatch(v, std::vector<ScanRecord>{fA, fB, item}));
    QVERIFY(store->finishVolume(v));
}

QTEST_GUILESS_MAIN(TstIndexStore)
#include "tst_indexstore.moc"
