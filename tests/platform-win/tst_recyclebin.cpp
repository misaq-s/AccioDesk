#include "accio/platform/RecycleBin.h"

// Private seam of the module; the test target has no include path to modules/platform-win/src.
#include "../../modules/platform-win/src/RecycleBin_p.h"

#include <windows.h>

#include <sherrors.h>

#if defined(_MSC_VER) && defined(_DEBUG)
#include <crtdbg.h>
#endif

#include <QString>
#include <QTest>

#include <atomic>
#include <vector>

using accio::platform::RecycleBinBatchResult;
using accio::platform::RecycleBinItem;
using accio::platform::RecycleBinItemResult;
using accio::platform::RecycleBinStatus;
using accio::platform::RecycleBinSummary;
using accio::platform::deleteRecycleBinItemsPermanently;
using accio::platform::emptyRecycleBin;
using accio::platform::listRecycleBinItems;
using accio::platform::queryRecycleBin;
using accio::platform::restoreRecycleBinItems;
using accio::platform::detail::RecycleBinBackend;
using accio::platform::detail::ScopedRecycleBinBackend;
using accio::platform::detail::fileTimeToUnixMs;
using accio::platform::detail::joinOriginalPath;
using accio::platform::detail::mapRecycleBinHResult;

namespace {

struct Fake {
    static inline RecycleBinSummary summaryResult{};
    static inline std::vector<RecycleBinItem> listResult{};
    static inline RecycleBinStatus emptyResult = RecycleBinStatus::Ok;
    static inline std::uint32_t emptyWin32 = 0;
    static inline int queryCalls = 0;
    static inline int listCalls = 0;
    static inline int restoreCalls = 0;
    static inline int deleteCalls = 0;
    static inline int emptyCalls = 0;
    static inline std::filesystem::path lastRoot{};

    static RecycleBinSummary query(const std::filesystem::path &root)
    {
        ++queryCalls;
        lastRoot = root;
        return summaryResult;
    }

    static std::vector<RecycleBinItem> list(const std::atomic_bool *cancel, bool *ok)
    {
        ++listCalls;
        if (cancel && cancel->load()) {
            if (ok)
                *ok = false;
            return {};
        }
        if (ok)
            *ok = true;
        return listResult;
    }

    static RecycleBinBatchResult restore(
        const std::vector<std::u16string> &binPaths,
        const std::function<void(int, int)> &onProgress,
        const std::atomic_bool *cancel)
    {
        ++restoreCalls;
        RecycleBinBatchResult res;
        int processed = 0;
        const int total = int(binPaths.size());
        for (const auto &p : binPaths) {
            if (cancel && cancel->load()) {
                res.cancelled = true;
                break;
            }
            RecycleBinStatus st = RecycleBinStatus::Ok;
            if (p.find(u"missing") != std::u16string::npos)
                st = RecycleBinStatus::NotFound;
            else if (p.find(u"exists") != std::u16string::npos)
                st = RecycleBinStatus::DestExists;
            res.items.push_back(RecycleBinItemResult{p, st, 0});
            ++processed;
            if (onProgress)
                onProgress(processed, total);
        }
        return res;
    }

    static RecycleBinBatchResult deletePerm(
        const std::vector<std::u16string> &binPaths,
        const std::function<void(int, int)> &onProgress,
        const std::atomic_bool *cancel)
    {
        ++deleteCalls;
        RecycleBinBatchResult res;
        int processed = 0;
        const int total = int(binPaths.size());
        for (const auto &p : binPaths) {
            if (cancel && cancel->load()) {
                res.cancelled = true;
                break;
            }
            const RecycleBinStatus st = (p.find(u"locked") != std::u16string::npos)
                                            ? RecycleBinStatus::InUse
                                            : RecycleBinStatus::Ok;
            res.items.push_back(RecycleBinItemResult{p, st, 0});
            ++processed;
            if (onProgress)
                onProgress(processed, total);
        }
        return res;
    }

    static RecycleBinStatus empty(const std::filesystem::path &root, std::uint32_t *win32Error)
    {
        ++emptyCalls;
        lastRoot = root;
        if (win32Error)
            *win32Error = emptyWin32;
        return emptyResult;
    }

    static void reset()
    {
        summaryResult = {};
        listResult.clear();
        emptyResult = RecycleBinStatus::Ok;
        emptyWin32 = 0;
        queryCalls = 0;
        listCalls = 0;
        restoreCalls = 0;
        deleteCalls = 0;
        emptyCalls = 0;
        lastRoot.clear();
    }
};

RecycleBinBackend makeFakeBackend()
{
    return RecycleBinBackend{
        &Fake::query,
        &Fake::list,
        &Fake::restore,
        &Fake::deletePerm,
        &Fake::empty,
    };
}

} // namespace

// Tests never touch the real Windows Recycle Bin.
class TstRecycleBin : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void fileTimeConversionEdgeCases();
    void joinOriginalPathFormatting();
    void mapHResultMappings();
    void queryAndListWithCancel();
    void restoreProgressErrorsAndCancel();
    void deletePermanentlyProgressErrorsAndCancel();
    void emptyRecycleBinSeam();
};

void TstRecycleBin::initTestCase()
{
#if defined(_MSC_VER) && defined(_DEBUG)
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
    _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
#endif
}

void TstRecycleBin::fileTimeConversionEdgeCases()
{
    // Zero FILETIME returns 0.
    QCOMPARE(fileTimeToUnixMs(0, 0), std::int64_t{0});

    // Exact Unix epoch (1970-01-01T00:00:00Z = 116444736000000000 ticks) yields 0.
    const std::uint64_t epochTicks = 116444736000000000ULL;
    QCOMPARE(fileTimeToUnixMs(static_cast<std::uint32_t>(epochTicks & 0xFFFFFFFFULL),
                              static_cast<std::uint32_t>(epochTicks >> 32)),
             std::int64_t{0});

    // Pre-1970 date does not underflow.
    const std::uint64_t preEpoch = epochTicks - 50000ULL;
    QCOMPARE(fileTimeToUnixMs(static_cast<std::uint32_t>(preEpoch & 0xFFFFFFFFULL),
                              static_cast<std::uint32_t>(preEpoch >> 32)),
             std::int64_t{0});

    // Epoch + 12345 ms.
    const std::uint64_t after = epochTicks + 12345ULL * 10000ULL;
    QCOMPARE(fileTimeToUnixMs(static_cast<std::uint32_t>(after & 0xFFFFFFFFULL),
                              static_cast<std::uint32_t>(after >> 32)),
             std::int64_t{12345});
}

void TstRecycleBin::joinOriginalPathFormatting()
{
    QCOMPARE(QString::fromStdU16String(joinOriginalPath(u"", u"file.txt")), QString());
    QCOMPARE(QString::fromStdU16String(joinOriginalPath(u"C:\\Temp", u"file.txt")),
             QStringLiteral("C:\\Temp\\file.txt"));
    QCOMPARE(QString::fromStdU16String(joinOriginalPath(u"C:\\", u"file.txt")),
             QStringLiteral("C:\\file.txt"));
    QCOMPARE(QString::fromStdU16String(joinOriginalPath(u"D:\\Docs\\", u"a.pdf")),
             QStringLiteral("D:\\Docs\\a.pdf"));
}

void TstRecycleBin::mapHResultMappings()
{
    std::uint32_t err = 0;
    QCOMPARE(mapRecycleBinHResult(S_OK, &err), RecycleBinStatus::Ok);
    QCOMPARE(err, std::uint32_t{0});

    QCOMPARE(mapRecycleBinHResult(E_ACCESSDENIED, &err), RecycleBinStatus::AccessDenied);
    QCOMPARE(mapRecycleBinHResult(COPYENGINE_E_ACCESS_DENIED_SRC, &err), RecycleBinStatus::AccessDenied);
    QCOMPARE(mapRecycleBinHResult(HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION), &err), RecycleBinStatus::InUse);
    QCOMPARE(err, static_cast<std::uint32_t>(ERROR_SHARING_VIOLATION));
    QCOMPARE(mapRecycleBinHResult(HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND), &err), RecycleBinStatus::NotFound);
    QCOMPARE(mapRecycleBinHResult(HRESULT_FROM_WIN32(ERROR_FILE_EXISTS), &err), RecycleBinStatus::DestExists);
    QCOMPARE(mapRecycleBinHResult(COPYENGINE_E_ALREADY_EXISTS_NORMAL, &err), RecycleBinStatus::DestExists);
    QCOMPARE(mapRecycleBinHResult(COPYENGINE_E_USER_CANCELLED, &err), RecycleBinStatus::Cancelled);
    QCOMPARE(mapRecycleBinHResult(HRESULT_FROM_WIN32(ERROR_CANCELLED), &err), RecycleBinStatus::Cancelled);
    QCOMPARE(mapRecycleBinHResult(E_FAIL, &err), RecycleBinStatus::Failed);
}

void TstRecycleBin::queryAndListWithCancel()
{
    Fake::reset();
    ScopedRecycleBinBackend guard(makeFakeBackend());

    Fake::summaryResult = RecycleBinSummary{3, 4096, true};
    const RecycleBinSummary s = queryRecycleBin(L"D:\\");
    QVERIFY(s.ok);
    QCOMPARE(s.itemCount, std::int64_t{3});
    QCOMPARE(s.totalBytes, std::int64_t{4096});
    QCOMPARE(Fake::queryCalls, 1);

    Fake::listResult = {
        RecycleBinItem{u"C:\\$Recycle.Bin\\$R1.txt", u"a.txt", u"C:\\Temp", u"C:\\Temp\\a.txt", 100, 5000, false},
    };
    bool ok = false;
    const auto items = listRecycleBinItems(nullptr, &ok);
    QVERIFY(ok);
    QCOMPARE(int(items.size()), 1);
    QCOMPARE(QString::fromStdU16String(items[0].name), QStringLiteral("a.txt"));

    std::atomic_bool cancel{true};
    const auto cancelledItems = listRecycleBinItems(&cancel, &ok);
    QVERIFY(!ok);
    QVERIFY(cancelledItems.empty());
}

void TstRecycleBin::restoreProgressErrorsAndCancel()
{
    Fake::reset();
    ScopedRecycleBinBackend guard(makeFakeBackend());

    std::vector<std::pair<int, int>> progress;
    const auto res = restoreRecycleBinItems(
        {u"C:\\bin\\ok1", u"C:\\bin\\missing1", u"C:\\bin\\exists1"},
        [&progress](int p, int t) { progress.emplace_back(p, t); });
    QVERIFY(!res.cancelled);
    QCOMPARE(int(res.items.size()), 3);
    QCOMPARE(res.items[0].status, RecycleBinStatus::Ok);
    QCOMPARE(res.items[1].status, RecycleBinStatus::NotFound);
    QCOMPARE(res.items[2].status, RecycleBinStatus::DestExists);
    QCOMPARE(int(progress.size()), 3);
    QCOMPARE(progress.back().first, 3);
    QCOMPARE(progress.back().second, 3);

    std::atomic_bool cancel{true};
    const auto cancelled = restoreRecycleBinItems({u"C:\\bin\\ok1"}, {}, &cancel);
    QVERIFY(cancelled.cancelled);
    QVERIFY(cancelled.items.empty());
}

void TstRecycleBin::deletePermanentlyProgressErrorsAndCancel()
{
    Fake::reset();
    ScopedRecycleBinBackend guard(makeFakeBackend());

    int lastProcessed = 0;
    int lastTotal = 0;
    const auto res = deleteRecycleBinItemsPermanently(
        {u"C:\\bin\\a", u"C:\\bin\\locked"},
        [&](int p, int t) { lastProcessed = p; lastTotal = t; });
    QVERIFY(!res.cancelled);
    QCOMPARE(int(res.items.size()), 2);
    QCOMPARE(res.items[0].status, RecycleBinStatus::Ok);
    QCOMPARE(res.items[1].status, RecycleBinStatus::InUse);
    QCOMPARE(lastProcessed, 2);
    QCOMPARE(lastTotal, 2);

    std::atomic_bool cancel{true};
    const auto cancelled = deleteRecycleBinItemsPermanently({u"C:\\bin\\a"}, {}, &cancel);
    QVERIFY(cancelled.cancelled);
    QVERIFY(cancelled.items.empty());
}

void TstRecycleBin::emptyRecycleBinSeam()
{
    Fake::reset();
    ScopedRecycleBinBackend guard(makeFakeBackend());

    Fake::emptyResult = RecycleBinStatus::Ok;
    std::uint32_t err = 99;
    QCOMPARE(emptyRecycleBin({}, &err), RecycleBinStatus::Ok);
    QCOMPARE(Fake::emptyCalls, 1);

    Fake::emptyResult = RecycleBinStatus::AccessDenied;
    Fake::emptyWin32 = ERROR_ACCESS_DENIED;
    QCOMPARE(emptyRecycleBin(L"C:\\", &err), RecycleBinStatus::AccessDenied);
    QCOMPARE(err, static_cast<std::uint32_t>(ERROR_ACCESS_DENIED));
}

QTEST_MAIN(TstRecycleBin)
#include "tst_recyclebin.moc"
