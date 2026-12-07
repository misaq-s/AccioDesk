#include "accio/platform/KnownFoldersWin.h"

#include <windows.h>

#include <KnownFolders.h>
#include <ShlObj.h>

#include <QSet>
#include <QString>
#include <QTest>

using accio::platform::KnownFoldersWin;

namespace {

QString q(const std::filesystem::path &p)
{
    const std::wstring &s = p.native();
    return QString::fromWCharArray(s.data(), static_cast<qsizetype>(s.size()));
}

bool isFolder(const std::filesystem::path &p)
{
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

QString profileFolder()
{
    PWSTR raw = nullptr;
    QString result;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Profile, KF_FLAG_DEFAULT, nullptr, &raw)))
        result = QString::fromWCharArray(raw);
    CoTaskMemFree(raw);
    return result;
}

bool hasNoCase(const std::vector<std::filesystem::path> &list, const QString &wanted)
{
    for (const auto &p : list) {
        if (q(p).compare(wanted, Qt::CaseInsensitive) == 0)
            return true;
    }
    return false;
}

QStringList lowerNames(const std::vector<std::filesystem::path> &list)
{
    QStringList names;
    for (const auto &p : list)
        names.append(q(p).toLower());
    return names;
}

} // namespace

class TstKnownFolders : public QObject
{
    Q_OBJECT

private slots:
    void windowsDir();
    void programFiles();
    void programData();
    void userProfiles();
    void tempDirs();
    void appDataDirIsUnchanged();
};

void TstKnownFolders::windowsDir()
{
    const auto loc = KnownFoldersWin(L"X:\\data").systemLocations();
    QVERIFY(!loc.windowsDir.empty());
    QVERIFY(loc.windowsDir.is_absolute());
    QVERIFY(isFolder(loc.windowsDir));
}

void TstKnownFolders::programFiles()
{
    const auto loc = KnownFoldersWin(L"X:\\data").systemLocations();
    QVERIFY(loc.programFilesDirs.size() >= 1);
    QVERIFY(loc.programFilesDirs.size() <= 3);
    const QStringList names = lowerNames(loc.programFilesDirs);
    QCOMPARE(QSet<QString>(names.begin(), names.end()).size(), names.size());
    for (const auto &p : loc.programFilesDirs)
        QVERIFY2(isFolder(p), qPrintable(q(p)));
}

void TstKnownFolders::programData()
{
    const auto loc = KnownFoldersWin(L"X:\\data").systemLocations();
    QVERIFY(!loc.programDataDir.empty());
    QVERIFY(isFolder(loc.programDataDir));
}

void TstKnownFolders::userProfiles()
{
    const auto loc = KnownFoldersWin(L"X:\\data").systemLocations();
    QVERIFY(!loc.userProfileDirs.empty());
    const QString own = profileFolder();
    QVERIFY(!own.isEmpty());
    QVERIFY2(hasNoCase(loc.userProfileDirs, own), qPrintable(own));

    // Links such as "All Users" must not be listed as profiles.
    const QStringList names = lowerNames(loc.userProfileDirs);
    QCOMPARE(QSet<QString>(names.begin(), names.end()).size(), names.size());
    for (const auto &p : loc.userProfileDirs) {
        const DWORD a = GetFileAttributesW(p.c_str());
        QVERIFY(a != INVALID_FILE_ATTRIBUTES);
        QVERIFY2((a & FILE_ATTRIBUTE_REPARSE_POINT) == 0, qPrintable(q(p)));
    }
}

void TstKnownFolders::tempDirs()
{
    const auto loc = KnownFoldersWin(L"X:\\data").systemLocations();
    QVERIFY(loc.tempDirs.size() >= 1);
    QVERIFY(loc.tempDirs.size() <= 2);
    const QStringList names = lowerNames(loc.tempDirs);
    QCOMPARE(QSet<QString>(names.begin(), names.end()).size(), names.size());
    for (const auto &p : loc.tempDirs) {
        const QString s = q(p);
        QVERIFY(!s.isEmpty());
        QVERIFY2(!s.endsWith(QLatin1Char('\\')) && !s.endsWith(QLatin1Char('/')), qPrintable(s));
    }
}

void TstKnownFolders::appDataDirIsUnchanged()
{
    const std::filesystem::path given = L"X:\\some\\App Data/folder\\";
    const auto loc = KnownFoldersWin(given).systemLocations();
    QCOMPARE(q(loc.appDataDir), q(given));
}

QTEST_APPLESS_MAIN(TstKnownFolders)
#include "tst_knownfolders.moc"
