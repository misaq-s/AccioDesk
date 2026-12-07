#include "accio/scan/VolumeScanner.h"

#include <QByteArray>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QProcess>
#include <QSet>
#include <QString>
#include <QTemporaryDir>
#include <QTest>

#include <atomic>
#include <functional>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

using namespace accio;
using core::Category;
namespace EntryFlags = core::EntryFlags;
using core::FileId;
using core::ScanRecord;

namespace {

Category testCategory(std::u16string_view name)
{
    constexpr std::u16string_view ext = u".jpg";
    if (name.size() >= ext.size() && name.substr(name.size() - ext.size()) == ext)
        return Category::Image;
    return Category::Other;
}

QString str(const std::u16string &s)
{
    return QString::fromUtf16(s.data(), qsizetype(s.size()));
}

struct Unreadable {
    QString path;
    core::ScanIssue issue;
    std::uint32_t osError;
};

class TestSink : public core::IScanSink {
public:
    void onRecords(std::span<const ScanRecord> batch) override
    {
        batches.emplace_back(batch.begin(), batch.end());
        if (onBatch)
            onBatch(batches.size());
    }
    void onUnreadable(const std::filesystem::path &folder, core::ScanIssue issue,
                      std::uint32_t osError) override
    {
        unreadable.push_back({QString::fromStdWString(folder.wstring()), issue, osError});
    }

    std::vector<ScanRecord> all() const
    {
        std::vector<ScanRecord> out;
        for (const auto &b : batches)
            out.insert(out.end(), b.begin(), b.end());
        return out;
    }
    // Record with this name; QVERIFY-free so that it can be used in any context.
    const ScanRecord *find(const QString &name) const
    {
        for (const auto &b : batches)
            for (const auto &r : b)
                if (str(r.name) == name)
                    return &r;
        return nullptr;
    }
    int count(const QString &name) const
    {
        int n = 0;
        for (const auto &b : batches)
            for (const auto &r : b)
                n += str(r.name) == name ? 1 : 0;
        return n;
    }

    std::vector<std::vector<ScanRecord>> batches;
    std::vector<Unreadable> unreadable;
    std::function<void(std::size_t)> onBatch;
};

class SetPolicy : public core::IScopePolicy {
public:
    explicit SetPolicy(QSet<QString> names) : m_names(std::move(names)) {}
    core::SkipReason skipReason(const std::filesystem::path &p) const override
    {
        const QString leaf = QString::fromStdWString(p.filename().wstring()).toLower();
        return m_names.contains(leaf) ? core::SkipReason::UserExcluded : core::SkipReason::None;
    }

private:
    QSet<QString> m_names;
};

void makeFile(const QString &path, const QByteArray &content = {})
{
    QFile f(path);
    QVERIFY2(f.open(QIODevice::WriteOnly), qPrintable(path + f.errorString()));
    f.write(content);
}

// Creates empty files fast; QFile is slow for tens of thousands of files.
bool touch(const QString &nativePath)
{
    const HANDLE h = CreateFileW(reinterpret_cast<LPCWSTR>(nativePath.utf16()), GENERIC_WRITE, 0,
                                 nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    CloseHandle(h);
    return true;
}

void makeManyFiles(const QString &dir, int count)
{
    const QString base = QDir::toNativeSeparators(dir) + QLatin1Char('\\');
    for (int i = 0; i < count; ++i)
        QVERIFY(touch(base + QString::number(i) + QLatin1String(".dat")));
}

void makeTree(const QString &root)
{
    QDir d(root);
    QVERIFY(d.mkpath(QStringLiteral("sub/deep")));
    QVERIFY(d.mkpath(QString::fromUtf16(u"عکس")));
    makeFile(root + QStringLiteral("/a.jpg"), QByteArray("12345"));
    makeFile(root + QStringLiteral("/b.txt"));
    makeFile(root + QStringLiteral("/sub/c.jpg"), QByteArray("xyz"));
    makeFile(root + QStringLiteral("/sub/deep/d.bin"), QByteArray(100, 'q'));
    makeFile(root + QLatin1Char('/') + QString::fromUtf16(u"عکس") + QLatin1Char('/')
             + QString::fromUtf16(u"۱.jpg"));
}

core::ScanSummary runScan(const QString &root, TestSink &sink, const core::IScopePolicy &policy,
                          const std::atomic<bool> &cancel)
{
    scan::VolumeScanner scanner(&testCategory);
    return scanner.scan(std::filesystem::path(root.toStdWString()), policy, sink, cancel);
}

core::ScanSummary runScan(const QString &root, TestSink &sink)
{
    const SetPolicy none({});
    const std::atomic<bool> cancel{false};
    return runScan(root, sink, none, cancel);
}

} // namespace

class TstVolumeScanner : public QObject {
    Q_OBJECT

private slots:
    void emptyFolder();
    void tree();
    void times();
    void rootSpellings();
    void policy();
    void hiddenFile();
    void junction();
    void longPath();
    void batches();
    void cancel();
    void missingRootAndFileRoot();
    void unreadableFolder();
    void readOnlyProof();
};

void TstVolumeScanner::emptyFolder()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    TestSink sink;
    const auto s = runScan(tmp.path(), sink);
    QVERIFY(s.rootOk);
    QVERIFY(!s.cancelled);
    QCOMPARE(s.files, qint64(0));
    QCOMPARE(s.folders, qint64(0));
    QCOMPARE(sink.batches.size(), size_t(1));
    QCOMPARE(sink.batches[0].size(), size_t(1));
    const ScanRecord &root = sink.batches[0][0];
    QCOMPARE(str(root.name), QDir::toNativeSeparators(tmp.path()));
    QVERIFY(root.flags & EntryFlags::Root);
    QVERIFY(root.parentFid.isNull());
    QVERIFY(!root.fid.isNull());
    QCOMPARE(root.category, Category::Folder);
}

void TstVolumeScanner::tree()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    makeTree(tmp.path());
    TestSink sink;
    const auto s = runScan(tmp.path(), sink);
    QVERIFY(s.rootOk);
    QCOMPARE(s.files, qint64(5));
    QCOMPARE(s.folders, qint64(3));

    const std::vector<ScanRecord> all = sink.all();
    QCOMPARE(all.size(), size_t(9));
    const QString persianDir = QString::fromUtf16(u"عکس");
    const QString persianFile = QString::fromUtf16(u"۱.jpg");
    for (const QString &n : {QStringLiteral("a.jpg"), QStringLiteral("b.txt"),
                             QStringLiteral("sub"), QStringLiteral("c.jpg"),
                             QStringLiteral("deep"), QStringLiteral("d.bin"), persianDir,
                             persianFile})
        QCOMPARE(sink.count(n), 1);

    QCOMPARE(sink.find("a.jpg")->size, qint64(5));
    QCOMPARE(sink.find("b.txt")->size, qint64(0));
    QCOMPARE(sink.find("c.jpg")->size, qint64(3));
    QCOMPARE(sink.find("d.bin")->size, qint64(100));
    QCOMPARE(sink.find("sub")->size, qint64(0));
    QCOMPARE(sink.find("a.jpg")->category, Category::Image);
    QCOMPARE(sink.find("b.txt")->category, Category::Other);
    QCOMPARE(sink.find(persianFile)->category, Category::Image);
    QCOMPARE(sink.find("sub")->category, Category::Folder);
    QCOMPARE(sink.find(persianDir)->category, Category::Folder);

    const ScanRecord &root = all[0];
    QVERIFY(root.flags & EntryFlags::Root);
    QVERIFY(sink.find("a.jpg")->parentFid == root.fid);
    QVERIFY(sink.find("b.txt")->parentFid == root.fid);
    QVERIFY(sink.find("sub")->parentFid == root.fid);
    QVERIFY(sink.find(persianDir)->parentFid == root.fid);
    QVERIFY(sink.find("c.jpg")->parentFid == sink.find("sub")->fid);
    QVERIFY(sink.find("deep")->parentFid == sink.find("sub")->fid);
    QVERIFY(sink.find("d.bin")->parentFid == sink.find("deep")->fid);
    QVERIFY(sink.find(persianFile)->parentFid == sink.find(persianDir)->fid);

    QSet<QByteArray> ids;
    QHash<QByteArray, int> position;
    for (size_t i = 0; i < all.size(); ++i) {
        QVERIFY(!all[i].fid.isNull());
        const QByteArray id(reinterpret_cast<const char *>(all[i].fid.bytes.data()), 16);
        ids.insert(id);
        position.insert(id, int(i));
    }
    QCOMPARE(ids.size(), qsizetype(all.size()));
    for (size_t i = 1; i < all.size(); ++i) {
        const QByteArray parent(reinterpret_cast<const char *>(all[i].parentFid.bytes.data()),
                                16);
        QVERIFY(position.contains(parent));
        QVERIFY2(position.value(parent) < int(i), qPrintable(str(all[i].name)));
    }
}

void TstVolumeScanner::times()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    makeFile(tmp.path() + QStringLiteral("/t.txt"), QByteArray("hello"));
    TestSink sink;
    QVERIFY(runScan(tmp.path(), sink).rootOk);
    const ScanRecord *r = sink.find("t.txt");
    QVERIFY(r);
    const QFileInfo fi(tmp.path() + QStringLiteral("/t.txt"));
    QVERIFY(qAbs(r->mtimeMs - fi.lastModified().toMSecsSinceEpoch()) <= 2);
    QVERIFY(qAbs(r->ctimeMs - fi.birthTime().toMSecsSinceEpoch()) <= 2);
    QVERIFY(r->mtimeMs > 1000000000000LL);
}

void TstVolumeScanner::rootSpellings()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    makeTree(tmp.path());
    TestSink reference;
    QVERIFY(runScan(tmp.path(), reference).rootOk);

    const QString native = QDir::toNativeSeparators(tmp.path());
    const QStringList spellings = {native + QLatin1Char('\\'), tmp.path(),
                                   tmp.path() + QLatin1Char('/'), native.toUpper(),
                                   native.toLower()};
    for (const QString &spelling : spellings) {
        TestSink sink;
        const auto s = runScan(spelling, sink);
        QVERIFY2(s.rootOk, qPrintable(spelling));
        QCOMPARE(s.files, qint64(5));
        QCOMPARE(s.folders, qint64(3));
        const auto all = sink.all();
        QCOMPARE(all.size(), size_t(9));
        const QString rootName = str(all[0].name);
        QVERIFY(!rootName.contains(QLatin1Char('/')));
        QVERIFY(!rootName.endsWith(QLatin1Char('\\')));
        QCOMPARE(rootName.toLower(), native.toLower());
        QVERIFY(sink.find("c.jpg") != nullptr);
        QVERIFY(sink.find("c.jpg")->parentFid == sink.find("sub")->fid);
    }
}

void TstVolumeScanner::policy()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QDir d(tmp.path());
    QVERIFY(d.mkpath(QStringLiteral("skipme/deep")));
    QVERIFY(d.mkpath(QStringLiteral("keep")));
    makeFile(tmp.path() + QStringLiteral("/skipme/x.jpg"));
    makeFile(tmp.path() + QStringLiteral("/skipme/deep/y.jpg"));
    makeFile(tmp.path() + QStringLiteral("/keep/z.jpg"));
    makeFile(tmp.path() + QStringLiteral("/keep/skipme"));

    TestSink sink;
    const SetPolicy policy({QStringLiteral("skipme")});
    const std::atomic<bool> cancel{false};
    const auto s = runScan(tmp.path(), sink, policy, cancel);
    QVERIFY(s.rootOk);
    QCOMPARE(s.skippedByPolicy, qint64(1));
    QCOMPARE(s.folders, qint64(1));
    QCOMPARE(s.files, qint64(2));
    QCOMPARE(sink.count("x.jpg"), 0);
    QCOMPARE(sink.count("y.jpg"), 0);
    QCOMPARE(sink.count("deep"), 0);
    QCOMPARE(sink.count("z.jpg"), 1);
    // The file with the skipped name is still reported, and it is a file.
    QCOMPARE(sink.count("skipme"), 1);
    QCOMPARE(sink.find("skipme")->category, Category::Other);
}

void TstVolumeScanner::hiddenFile()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString hidden = tmp.path() + QStringLiteral("/h.txt");
    makeFile(hidden);
    makeFile(tmp.path() + QStringLiteral("/v.txt"));
    QVERIFY(SetFileAttributesW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(hidden).utf16()),
                               FILE_ATTRIBUTE_HIDDEN));
    TestSink sink;
    QVERIFY(runScan(tmp.path(), sink).rootOk);
    QVERIFY(sink.find("h.txt")->flags & EntryFlags::Hidden);
    QVERIFY(!(sink.find("v.txt")->flags & EntryFlags::Hidden));
}

void TstVolumeScanner::junction()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QVERIFY(QDir(tmp.path()).mkpath(QStringLiteral("sub")));
    makeFile(tmp.path() + QStringLiteral("/sub/c.jpg"));
    const QString link = QDir::toNativeSeparators(tmp.path() + QStringLiteral("/link"));
    const QString target = QDir::toNativeSeparators(tmp.path() + QStringLiteral("/sub"));

    QProcess p;
    p.start(QStringLiteral("cmd"),
            {QStringLiteral("/c"), QStringLiteral("mklink"), QStringLiteral("/J"), link, target});
    const bool finished = p.waitForFinished(20000);
    if (!finished || p.exitCode() != 0 || !QFileInfo::exists(link))
        QSKIP(qPrintable(QStringLiteral("cannot create junction: ")
                         + QString::fromLocal8Bit(p.readAllStandardError() + p.readAllStandardOutput())));

    TestSink sink;
    const auto s = runScan(tmp.path(), sink);
    // Remove the junction itself (never its target) before the temp folder is removed.
    RemoveDirectoryW(reinterpret_cast<LPCWSTR>(link.utf16()));
    QVERIFY(s.rootOk);
    const ScanRecord *l = sink.find("link");
    QVERIFY(l);
    QVERIFY(l->flags & EntryFlags::ReparsePoint);
    QCOMPARE(l->category, Category::Folder);
    QCOMPARE(sink.count("c.jpg"), 1);
    QCOMPARE(s.files, qint64(1));
    QCOMPARE(s.folders, qint64(2));
}

void TstVolumeScanner::longPath()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString prefix = QStringLiteral("\\\\?\\");
    QString current = QDir::toNativeSeparators(tmp.path());
    std::vector<QString> created;
    QStringList names;
    while (current.size() <= 300) {
        const QString name = QStringLiteral("level_%1_").arg(names.size()).leftJustified(40, QLatin1Char('x'));
        current += QLatin1Char('\\') + name;
        QVERIFY2(CreateDirectoryW(reinterpret_cast<LPCWSTR>((prefix + current).utf16()), nullptr),
                 qPrintable(current));
        created.push_back(prefix + current);
        names << name;
    }
    const QString filePath = prefix + current + QStringLiteral("\\deep.jpg");
    makeFile(filePath, QByteArray("abc"));

    TestSink sink;
    const auto s = runScan(tmp.path(), sink);

    // Remove what this test created from the bottom up (long paths: do not rely on Qt's cleanup).
    DeleteFileW(reinterpret_cast<LPCWSTR>(filePath.utf16()));
    for (auto it = created.rbegin(); it != created.rend(); ++it)
        RemoveDirectoryW(reinterpret_cast<LPCWSTR>(it->utf16()));

    QVERIFY(s.rootOk);
    QCOMPARE(s.folders, qint64(names.size()));
    QCOMPARE(s.files, qint64(1));
    const ScanRecord *file = sink.find("deep.jpg");
    QVERIFY(file);
    QCOMPARE(file->size, qint64(3));
    const ScanRecord *parent = sink.find(names.last());
    QVERIFY(parent);
    QVERIFY(file->parentFid == parent->fid);
    for (qsizetype i = 1; i < names.size(); ++i)
        QVERIFY(sink.find(names[i])->parentFid == sink.find(names[i - 1])->fid);
    QVERIFY(sink.find(names[0])->parentFid == sink.all()[0].fid);
}

void TstVolumeScanner::batches()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    makeManyFiles(tmp.path(), 25000);
    TestSink sink;
    const auto s = runScan(tmp.path(), sink);
    QVERIFY(s.rootOk);
    QCOMPARE(s.files, qint64(25000));
    QCOMPARE(sink.batches.size(), size_t(3));
    QCOMPARE(sink.batches[0].size(), size_t(10000));
    QCOMPARE(sink.batches[1].size(), size_t(10000));
    QCOMPARE(sink.batches[2].size(), size_t(5001));
    QVERIFY(sink.batches[0][0].flags & EntryFlags::Root);
    QCOMPARE(sink.all().size(), size_t(25001));
}

void TstVolumeScanner::cancel()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    for (int i = 0; i < 30; ++i) {
        const QString dir = tmp.path() + QStringLiteral("/f%1").arg(i);
        QVERIFY(QDir().mkpath(dir));
        makeManyFiles(dir, 1000);
    }
    std::atomic<bool> flag{false};
    TestSink sink;
    sink.onBatch = [&flag](std::size_t) { flag = true; };
    const SetPolicy none({});
    const auto s = runScan(tmp.path(), sink, none, flag);
    QVERIFY(s.rootOk);
    QVERIFY(s.cancelled);
    QVERIFY(sink.all().size() < size_t(30031));
    QVERIFY(sink.all().size() >= size_t(10000));
}

void TstVolumeScanner::missingRootAndFileRoot()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    makeFile(tmp.path() + QStringLiteral("/plain.txt"), QByteArray("x"));
    {
        TestSink sink;
        const auto s = runScan(tmp.path() + QStringLiteral("/nope"), sink);
        QVERIFY(!s.rootOk);
        QVERIFY(sink.batches.empty());
        QVERIFY(sink.unreadable.empty());
    }
    {
        TestSink sink;
        const auto s = runScan(tmp.path() + QStringLiteral("/plain.txt"), sink);
        QVERIFY(!s.rootOk);
        QVERIFY(sink.batches.empty());
        QVERIFY(sink.unreadable.empty());
    }
}

void TstVolumeScanner::unreadableFolder()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QVERIFY(QDir(tmp.path()).mkpath(QStringLiteral("locked")));
    QVERIFY(QDir(tmp.path()).mkpath(QStringLiteral("open")));
    makeFile(tmp.path() + QStringLiteral("/locked/in.txt"));
    makeFile(tmp.path() + QStringLiteral("/open/ok.txt"));

    // A handle that shares nothing makes the scanner's open fail with a sharing violation.
    // It only opens the folder for listing; nothing is changed.
    const QString lockedPath = QDir::toNativeSeparators(tmp.path() + QStringLiteral("/locked"));
    const HANDLE blocker = CreateFileW(reinterpret_cast<LPCWSTR>(lockedPath.utf16()),
                                       FILE_LIST_DIRECTORY, 0, nullptr, OPEN_EXISTING,
                                       FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    QVERIFY(blocker != INVALID_HANDLE_VALUE);

    TestSink sink;
    const auto s = runScan(tmp.path(), sink);
    CloseHandle(blocker);

    QVERIFY(s.rootOk);
    QCOMPARE(s.unreadableFolders, qint64(1));
    QCOMPARE(sink.unreadable.size(), size_t(1));
    QVERIFY(sink.unreadable[0].path.endsWith(QStringLiteral("locked")));
    QCOMPARE(sink.unreadable[0].issue, core::ScanIssue::AccessDenied);
    QCOMPARE(sink.unreadable[0].osError, std::uint32_t(ERROR_SHARING_VIOLATION));
    QVERIFY(sink.find("locked") != nullptr);
    QCOMPARE(sink.count("in.txt"), 0);
    QCOMPARE(sink.count("ok.txt"), 1);
}

void TstVolumeScanner::readOnlyProof()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    makeTree(tmp.path());

    struct Snap {
        qint64 size;
        qint64 mtime;
        QByteArray content;
        bool isDir;
    };
    const auto snapshot = [&tmp]() {
        QHash<QString, Snap> m;
        QDirIterator it(tmp.path(), QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden,
                        QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString p = it.next();
            const QFileInfo fi(p);
            Snap s{fi.size(), fi.lastModified().toMSecsSinceEpoch(), {}, fi.isDir()};
            if (!fi.isDir()) {
                QFile f(p);
                if (f.open(QIODevice::ReadOnly))
                    s.content = f.readAll();
            } else {
                s.size = 0;
            }
            m.insert(p, s);
        }
        return m;
    };

    const auto before = snapshot();
    TestSink sink;
    QVERIFY(runScan(tmp.path(), sink).rootOk);
    const auto after = snapshot();

    QCOMPARE(after.size(), before.size());
    for (auto it = before.cbegin(); it != before.cend(); ++it) {
        QVERIFY2(after.contains(it.key()), qPrintable(it.key()));
        const Snap &a = after.value(it.key());
        QCOMPARE(a.size, it->size);
        QCOMPARE(a.mtime, it->mtime);
        QCOMPARE(a.content, it->content);
        QCOMPARE(a.isDir, it->isDir);
    }
}

QTEST_GUILESS_MAIN(TstVolumeScanner)
#include "tst_volumescanner.moc"
