#include "accio/platform/DiskSpace.h"

#include <windows.h>

#if defined(_MSC_VER) && defined(_DEBUG)
#include <crtdbg.h>
#endif

#include <QTest>

#include <cstdint>
#include <filesystem>
#include <string>

using accio::platform::diskSpaceFor;

namespace {

std::wstring windowsFolder()
{
    wchar_t buffer[MAX_PATH] = {};
    const UINT n = GetWindowsDirectoryW(buffer, MAX_PATH);
    return std::wstring(buffer, n);
}

} // namespace

class TstDiskSpace : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void windowsFolderMatchesDirectCall();
    void missingFolderUsesParent();
    void emptyAndRelativeGiveNothing();
    void absentDriveGivesNothing();
};

void TstDiskSpace::initTestCase()
{
#if defined(_MSC_VER) && defined(_DEBUG)
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
    _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
#endif
}

void TstDiskSpace::windowsFolderMatchesDirectCall()
{
    const std::wstring dir = windowsFolder();
    const auto result = diskSpaceFor(std::filesystem::path(dir));
    QVERIFY(result.has_value());
    QVERIFY(result->freeBytes > 0);
    QVERIFY(result->freeBytes <= result->totalBytes);

    ULARGE_INTEGER freeForUser{};
    ULARGE_INTEGER total{};
    QVERIFY(GetDiskFreeSpaceExW(dir.c_str(), &freeForUser, &total, nullptr));
    QCOMPARE(result->totalBytes, std::uint64_t(total.QuadPart));
    const std::uint64_t a = result->freeBytes;
    const std::uint64_t b = freeForUser.QuadPart;
    const std::uint64_t diff = a > b ? a - b : b - a;
    QVERIFY2(diff <= std::uint64_t(64) * 1024 * 1024, "free space differs by more than 64 MB");
}

void TstDiskSpace::missingFolderUsesParent()
{
    const auto base = diskSpaceFor(std::filesystem::path(windowsFolder()));
    QVERIFY(base.has_value());
    const auto deep = diskSpaceFor(
        std::filesystem::path(windowsFolder() + L"\\no-such-folder-ft11\\deeper\\still"));
    QVERIFY(deep.has_value());
    QCOMPARE(deep->totalBytes, base->totalBytes);

    const std::wstring drive = windowsFolder().substr(0, 2);
    const auto underRoot = diskSpaceFor(std::filesystem::path(drive + L"\\no-such-folder-ft11"));
    QVERIFY(underRoot.has_value());
    QCOMPARE(underRoot->totalBytes, base->totalBytes);
}

void TstDiskSpace::emptyAndRelativeGiveNothing()
{
    QVERIFY(!diskSpaceFor(std::filesystem::path()).has_value());
    QVERIFY(!diskSpaceFor(std::filesystem::path(L"relative\\folder")).has_value());
    QVERIFY(!diskSpaceFor(std::filesystem::path(L"C:")).has_value());
}

void TstDiskSpace::absentDriveGivesNothing()
{
    const DWORD mask = GetLogicalDrives();
    wchar_t letter = 0;
    for (int i = 25; i >= 0; --i) {
        if ((mask & (DWORD{1} << i)) == 0) {
            letter = static_cast<wchar_t>(L'A' + i);
            break;
        }
    }
    QVERIFY2(letter != 0, "no free drive letter");
    const std::wstring root = {letter, L':', L'\\'};
    QVERIFY(!diskSpaceFor(std::filesystem::path(root)).has_value());
    QVERIFY(!diskSpaceFor(std::filesystem::path(root + L"some\\folder")).has_value());
}

QTEST_APPLESS_MAIN(TstDiskSpace)
#include "tst_diskspace.moc"
