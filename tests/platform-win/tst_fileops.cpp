#include "accio/platform/FileOps.h"

// Private seam of the module; the test target has no include path to modules/platform-win/src.
#include "../../modules/platform-win/src/FileOps_p.h"

#include <windows.h>

#include <sherrors.h>

#if defined(_MSC_VER) && defined(_DEBUG)
#include <crtdbg.h>
#endif

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QString>
#include <QTemporaryDir>
#include <QTest>

using accio::platform::DeleteItemResult;
using accio::platform::DeleteMode;
using accio::platform::DeleteProbe;
using accio::platform::DeleteStatus;
using accio::platform::deleteFile;
using accio::platform::probeFileForDelete;
using accio::platform::detail::FileOpsBackend;
using accio::platform::detail::mapDeleteHResult;
using accio::platform::detail::setFileOpsBackend;

namespace {

struct Fake {
    static inline int probeCalls = 0;
    static inline int deleteCalls = 0;
    static inline DeleteMode lastMode = DeleteMode::Permanent;
    static inline DeleteProbe probeResult{};
    static inline DeleteItemResult deleteResult{};

    static DeleteProbe probe(const std::filesystem::path &)
    {
        ++probeCalls;
        return probeResult;
    }

    static DeleteItemResult del(const std::filesystem::path &, DeleteMode mode)
    {
        ++deleteCalls;
        lastMode = mode;
        return deleteResult;
    }

    static void reset()
    {
        probeCalls = 0;
        deleteCalls = 0;
        lastMode = DeleteMode::Permanent;
        probeResult = {};
        deleteResult = {};
    }
};

struct BackendGuard {
    FileOpsBackend previous;
    explicit BackendGuard(FileOpsBackend replacement)
        : previous(setFileOpsBackend(replacement))
    {
    }
    BackendGuard(const BackendGuard &) = delete;
    BackendGuard &operator=(const BackendGuard &) = delete;
    ~BackendGuard() { setFileOpsBackend(previous); }
};

QString writeTempFile(const QTemporaryDir &dir, const QString &name)
{
    const QString fullPath = dir.path() + QLatin1Char('/') + name;
    QFile file(fullPath);
    if (!file.open(QIODevice::WriteOnly))
        return {};
    file.write("accio-test");
    file.close();
    return fullPath;
}

} // namespace

// Tests never call real DeleteMode::RecycleBin so the Recycle Bin is never modified.
class TstFileOps : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void mapDeleteHResultOkAndReceipts();
    void mapDeleteHResultErrors();
    void mapDeleteHResultPostHrTakesPrecedence();
    void backendSeamRoundTrip();
    void probeMissingFileAndDirectory();
    void permanentDeleteAndSecondCallNotFound();
    void deleteDirectoryRefusedAndPreserved();
};

void TstFileOps::initTestCase()
{
#if defined(_MSC_VER) && defined(_DEBUG)
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
    _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
#endif
}

void TstFileOps::mapDeleteHResultOkAndReceipts()
{
    QCOMPARE(mapDeleteHResult(S_OK, S_OK, false, true, DeleteMode::RecycleBin).status, DeleteStatus::Ok);
    QCOMPARE(mapDeleteHResult(S_OK, S_OK, false, false, DeleteMode::Permanent).status, DeleteStatus::Ok);

    // RecycleBin mode without a newly created recycled-item receipt must fail closed.
    QCOMPARE(mapDeleteHResult(S_OK, S_OK, false, false, DeleteMode::RecycleBin).status,
             DeleteStatus::NoRecycleBin);

    // PreDeleteItem refusing permanent fallback always maps to NoRecycleBin.
    QCOMPARE(mapDeleteHResult(COPYENGINE_E_USER_CANCELLED, COPYENGINE_E_USER_CANCELLED, true, false,
                              DeleteMode::RecycleBin)
                 .status,
             DeleteStatus::NoRecycleBin);
}

void TstFileOps::mapDeleteHResultErrors()
{
    QCOMPARE(mapDeleteHResult(COPYENGINE_E_RECYCLE_SIZE_TOO_BIG, S_OK, false, false,
                              DeleteMode::RecycleBin)
                 .status,
             DeleteStatus::TooBigForRecycleBin);

    QCOMPARE(mapDeleteHResult(COPYENGINE_E_RECYCLE_BIN_NOT_FOUND, S_OK, false, false,
                              DeleteMode::RecycleBin)
                 .status,
             DeleteStatus::NoRecycleBin);
    QCOMPARE(mapDeleteHResult(COPYENGINE_E_RECYCLE_FORCE_NUKE, S_OK, false, false, DeleteMode::RecycleBin)
                 .status,
             DeleteStatus::NoRecycleBin);
    QCOMPARE(mapDeleteHResult(COPYENGINE_E_RECYCLE_PATH_TOO_LONG, S_OK, false, false,
                              DeleteMode::RecycleBin)
                 .status,
             DeleteStatus::NoRecycleBin);

    QCOMPARE(mapDeleteHResult(COPYENGINE_E_SHARING_VIOLATION_SRC, S_OK, false, false,
                              DeleteMode::Permanent)
                 .status,
             DeleteStatus::InUse);
    const DeleteItemResult sharingWin32 =
        mapDeleteHResult(HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION), S_OK, false, false,
                         DeleteMode::Permanent);
    QCOMPARE(sharingWin32.status, DeleteStatus::InUse);
    QCOMPARE(sharingWin32.win32Error, static_cast<std::uint32_t>(ERROR_SHARING_VIOLATION));
    QCOMPARE(mapDeleteHResult(HRESULT_FROM_WIN32(ERROR_LOCK_VIOLATION), S_OK, false, false,
                              DeleteMode::Permanent)
                 .status,
             DeleteStatus::InUse);

    const DeleteItemResult accessDenied =
        mapDeleteHResult(E_ACCESSDENIED, S_OK, false, false, DeleteMode::Permanent);
    QCOMPARE(accessDenied.status, DeleteStatus::AccessDenied);
    QCOMPARE(accessDenied.win32Error, static_cast<std::uint32_t>(ERROR_ACCESS_DENIED));
    QCOMPARE(mapDeleteHResult(COPYENGINE_E_ACCESS_DENIED_SRC, S_OK, false, false, DeleteMode::Permanent)
                 .status,
             DeleteStatus::AccessDenied);
    QCOMPARE(mapDeleteHResult(COPYENGINE_E_ACCESSDENIED_READONLY, S_OK, false, false,
                              DeleteMode::Permanent)
                 .status,
             DeleteStatus::AccessDenied);

    QCOMPARE(mapDeleteHResult(COPYENGINE_E_PATH_NOT_FOUND_SRC, S_OK, false, false, DeleteMode::Permanent)
                 .status,
             DeleteStatus::NotFound);
    QCOMPARE(mapDeleteHResult(HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND), S_OK, false, false,
                              DeleteMode::Permanent)
                 .status,
             DeleteStatus::NotFound);
    QCOMPARE(mapDeleteHResult(HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND), S_OK, false, false,
                              DeleteMode::Permanent)
                 .status,
             DeleteStatus::NotFound);

    QCOMPARE(mapDeleteHResult(COPYENGINE_E_USER_CANCELLED, S_OK, false, false, DeleteMode::Permanent)
                 .status,
             DeleteStatus::Cancelled);

    QCOMPARE(mapDeleteHResult(E_FAIL, S_OK, false, false, DeleteMode::Permanent).status,
             DeleteStatus::Failed);
    QCOMPARE(mapDeleteHResult(COPYENGINE_E_RECYCLE_UNKNOWN_ERROR, S_OK, false, false,
                              DeleteMode::RecycleBin)
                 .status,
             DeleteStatus::Failed);
}

void TstFileOps::mapDeleteHResultPostHrTakesPrecedence()
{
    const DeleteItemResult res = mapDeleteHResult(COPYENGINE_E_USER_CANCELLED,
                                                  COPYENGINE_E_SHARING_VIOLATION_SRC,
                                                  false,
                                                  false,
                                                  DeleteMode::Permanent);
    QCOMPARE(res.status, DeleteStatus::InUse);
}

void TstFileOps::backendSeamRoundTrip()
{
    Fake::reset();
    Fake::probeResult = DeleteProbe{true, false, true, true};
    Fake::deleteResult = DeleteItemResult{DeleteStatus::TooBigForRecycleBin, 0};

    {
        const BackendGuard guard(FileOpsBackend{&Fake::probe, &Fake::del});
        const DeleteProbe probed = probeFileForDelete(L"C:\\fake\\item.txt");
        QCOMPARE(Fake::probeCalls, 1);
        QVERIFY(probed.exists);
        QVERIFY(!probed.isDirectory);
        QVERIFY(probed.isCloudPlaceholder);
        QVERIFY(probed.hasRecycleBin);

        const DeleteItemResult deleted = deleteFile(L"C:\\fake\\item.txt", DeleteMode::RecycleBin);
        QCOMPARE(Fake::deleteCalls, 1);
        QCOMPARE(Fake::lastMode, DeleteMode::RecycleBin);
        QCOMPARE(deleted.status, DeleteStatus::TooBigForRecycleBin);
    }

    // After BackendGuard exits, the real backend is restored.
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const std::filesystem::path missing = (dir.path() + QStringLiteral("/does-not-exist.txt")).toStdWString();
    const DeleteProbe realMissing = probeFileForDelete(missing);
    QVERIFY(!realMissing.exists);
    QCOMPARE(Fake::probeCalls, 1);
}

void TstFileOps::probeMissingFileAndDirectory()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    const std::filesystem::path missing = (dir.path() + QStringLiteral("/no-such-file.txt")).toStdWString();
    const DeleteProbe missingProbe = probeFileForDelete(missing);
    QVERIFY(!missingProbe.exists);
    QVERIFY(!missingProbe.isDirectory);
    QVERIFY(!missingProbe.isCloudPlaceholder);
    QVERIFY(!missingProbe.hasRecycleBin);

    const QString filePath = writeTempFile(dir, QStringLiteral("sample.txt"));
    QVERIFY(!filePath.isEmpty());
    const DeleteProbe fileProbe = probeFileForDelete(filePath.toStdWString());
    QVERIFY(fileProbe.exists);
    QVERIFY(!fileProbe.isDirectory);

    const QString subDirPath = dir.path() + QStringLiteral("/subdir");
    QVERIFY(QDir().mkdir(subDirPath));
    const DeleteProbe dirProbe = probeFileForDelete(subDirPath.toStdWString());
    QVERIFY(dirProbe.exists);
    QVERIFY(dirProbe.isDirectory);
}

void TstFileOps::permanentDeleteAndSecondCallNotFound()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    const QString filePath = writeTempFile(dir, QStringLiteral("throwaway.txt"));
    QVERIFY(!filePath.isEmpty());
    QVERIFY(QFileInfo::exists(filePath));

    const std::filesystem::path native = filePath.toStdWString();
    const DeleteItemResult first = deleteFile(native, DeleteMode::Permanent);
    QCOMPARE(first.status, DeleteStatus::Ok);
    QVERIFY(!QFileInfo::exists(filePath));

    const DeleteItemResult second = deleteFile(native, DeleteMode::Permanent);
    QCOMPARE(second.status, DeleteStatus::NotFound);
}

void TstFileOps::deleteDirectoryRefusedAndPreserved()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    const QString subDirPath = dir.path() + QStringLiteral("/keep-me");
    QVERIFY(QDir().mkdir(subDirPath));
    const std::filesystem::path native = subDirPath.toStdWString();

    const DeleteItemResult res = deleteFile(native, DeleteMode::Permanent);
    QCOMPARE(res.status, DeleteStatus::IsDirectory);
    QVERIFY(QFileInfo::exists(subDirPath));
}

QTEST_APPLESS_MAIN(TstFileOps)
#include "tst_fileops.moc"
