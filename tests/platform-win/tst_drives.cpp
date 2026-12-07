#include "accio/platform/Drives.h"

#include <windows.h>

#include <QRegularExpression>
#include <QString>
#include <QTest>

using accio::platform::DriveInfo;
using accio::platform::listLocalDrives;
using accio::platform::volumeInfoFor;

namespace {

QString q(const std::filesystem::path &p)
{
    const std::wstring &s = p.native();
    return QString::fromWCharArray(s.data(), static_cast<qsizetype>(s.size()));
}

QString q(const std::u16string &s)
{
    return QString::fromUtf16(s.data(), static_cast<qsizetype>(s.size()));
}

std::wstring windowsFolder()
{
    wchar_t buffer[MAX_PATH] = {};
    const UINT n = GetWindowsDirectoryW(buffer, MAX_PATH);
    return std::wstring(buffer, n);
}

} // namespace

class TstDrives : public QObject
{
    Q_OBJECT

private slots:
    void listIsSane();
    void listContainsWindowsDrive();
    void volumeInfoForWindowsFolder();
    void volumeInfoSeparatorsAreNormalized();
    void volumeInfoDriveRootKeepsSeparator();
    void volumeInfoRejectsEmptyAndRelative();
};

void TstDrives::listIsSane()
{
    const auto drives = listLocalDrives();
    QVERIFY(!drives.empty());
    const QRegularExpression rx(QStringLiteral("^[A-Z]:\\\\$"));
    QString previous;
    for (const DriveInfo &d : drives) {
        const QString root = q(d.root);
        QVERIFY2(rx.match(root).hasMatch(), qPrintable(root));
        QVERIFY2(previous < root, qPrintable(root));
        previous = root;
        QCOMPARE(q(d.volume.rootPath), root);
        const UINT type = GetDriveTypeW(d.root.c_str());
        QVERIFY(type == DRIVE_FIXED || type == DRIVE_REMOVABLE);
        QCOMPARE(d.removable, type == DRIVE_REMOVABLE);
    }
}

void TstDrives::listContainsWindowsDrive()
{
    const QString letter = QString::fromWCharArray(windowsFolder().c_str()).left(1).toUpper();
    bool found = false;
    for (const DriveInfo &d : listLocalDrives())
        found = found || q(d.root).left(1) == letter;
    QVERIFY2(found, qPrintable(letter));
}

void TstDrives::volumeInfoForWindowsFolder()
{
    const std::wstring win = windowsFolder();
    const auto info = volumeInfoFor(std::filesystem::path(win));
    QVERIFY(info.has_value());
    QCOMPARE(q(info->rootPath), QString::fromWCharArray(win.c_str()));

    const QString letter = q(info->rootPath).left(1).toUpper();
    bool matched = false;
    for (const DriveInfo &d : listLocalDrives()) {
        if (q(d.root).left(1) == letter) {
            matched = true;
            QCOMPARE(info->serial, d.volume.serial);
            QCOMPARE(q(info->label), q(d.volume.label));
        }
    }
    QVERIFY(matched);
}

void TstDrives::volumeInfoSeparatorsAreNormalized()
{
    const QString win = QString::fromWCharArray(windowsFolder().c_str());
    const auto plain = volumeInfoFor(std::filesystem::path(win.toStdWString()));
    const auto trailing = volumeInfoFor(std::filesystem::path((win + QLatin1Char('\\')).toStdWString()));
    QString slashes = win;
    slashes.replace(QLatin1Char('\\'), QLatin1Char('/'));
    const auto forward = volumeInfoFor(std::filesystem::path(slashes.toStdWString()));
    QVERIFY(plain.has_value());
    QVERIFY(trailing.has_value());
    QVERIFY(forward.has_value());
    QCOMPARE(q(trailing->rootPath), q(plain->rootPath));
    QCOMPARE(q(forward->rootPath), q(plain->rootPath));
}

void TstDrives::volumeInfoDriveRootKeepsSeparator()
{
    const QString letter = QString::fromWCharArray(windowsFolder().c_str()).left(1);
    const QString root = letter + QStringLiteral(":\\");
    const auto info = volumeInfoFor(std::filesystem::path(root.toStdWString()));
    QVERIFY(info.has_value());
    QCOMPARE(q(info->rootPath), root);
}

void TstDrives::volumeInfoRejectsEmptyAndRelative()
{
    QVERIFY(!volumeInfoFor(std::filesystem::path()).has_value());
    QVERIFY(!volumeInfoFor(std::filesystem::path(L"relative\\folder")).has_value());
    QVERIFY(!volumeInfoFor(std::filesystem::path(L"C:")).has_value());
}

QTEST_APPLESS_MAIN(TstDrives)
#include "tst_drives.moc"
