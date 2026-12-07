#include "accio/scan/VolumeScanner.h"

#include <QDir>
#include <QElapsedTimer>
#include <QString>
#include <QTemporaryDir>
#include <QTest>

#include <atomic>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

using namespace accio;

namespace {

core::Category otherCategory(std::u16string_view)
{
    return core::Category::Other;
}

class CountingSink : public core::IScanSink {
public:
    void onRecords(std::span<const core::ScanRecord> batch) override
    {
        records += static_cast<qint64>(batch.size());
    }
    void onUnreadable(const std::filesystem::path &, core::ScanIssue, std::uint32_t) override
    {
        ++unreadable;
    }
    qint64 records = 0;
    qint64 unreadable = 0;
};

class AllowAll : public core::IScopePolicy {
public:
    core::SkipReason skipReason(const std::filesystem::path &) const override
    {
        return core::SkipReason::None;
    }
};

bool touch(const QString &nativePath)
{
    const HANDLE h = CreateFileW(reinterpret_cast<LPCWSTR>(nativePath.utf16()), GENERIC_WRITE, 0,
                                 nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    CloseHandle(h);
    return true;
}

} // namespace

class TstScanBench : public QObject {
    Q_OBJECT

private slots:
    void scanRate();
};

void TstScanBench::scanRate()
{
#ifdef NDEBUG
    constexpr int kFolders = 100;
#else
    constexpr int kFolders = 20;
#endif
    constexpr int kFilesPerFolder = 1000;

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    for (int d = 0; d < kFolders; ++d) {
        const QString dir = tmp.path() + QStringLiteral("/d%1").arg(d);
        QVERIFY(QDir().mkpath(dir));
        const QString base = QDir::toNativeSeparators(dir) + QLatin1Char('\\');
        for (int i = 0; i < kFilesPerFolder; ++i)
            QVERIFY(touch(base + QString::number(i) + QLatin1String(".dat")));
    }

    const qint64 expectedFiles = qint64(kFolders) * kFilesPerFolder;
    const AllowAll policy;
    const std::atomic<bool> cancel{false};
    scan::VolumeScanner scanner(&otherCategory);

    // Run 1 is cold-ish (files were just created), runs 2 and 3 are warm.
    for (int run = 1; run <= 3; ++run) {
        CountingSink sink;
        QElapsedTimer timer;
        timer.start();
        const auto s = scanner.scan(std::filesystem::path(tmp.path().toStdWString()), policy, sink,
                                    cancel);
        const double seconds = double(timer.nsecsElapsed()) / 1e9;
        QVERIFY(s.rootOk);
        QCOMPARE(s.files, expectedFiles);
        QCOMPARE(s.folders, qint64(kFolders));
        QCOMPARE(sink.records, expectedFiles + kFolders + 1);
        qInfo().noquote() << QStringLiteral("SCANBENCH run %1: %2 files in %3 s = %4 files/s")
                                 .arg(run)
                                 .arg(expectedFiles)
                                 .arg(seconds, 0, 'f', 3)
                                 .arg(double(expectedFiles) / seconds, 0, 'f', 0);
    }
}

QTEST_GUILESS_MAIN(TstScanBench)
#include "tst_scanbench.moc"
