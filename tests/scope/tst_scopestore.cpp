#include "accio/scope/ScopeStore.h"
#include "FakeKnownFolders.h"

#if defined(_MSC_VER) && defined(_DEBUG)
#include <crtdbg.h>
#endif

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QString>
#include <QTemporaryDir>
#include <QTest>

#include <filesystem>
#include <string>

using accio::core::SkipReason;
using accio::scope::isExcluded;
using accio::scope::loadScopeSettings;
using accio::scope::LoadStatus;
using accio::scope::saveScopeSettings;
using accio::scope::ScopePolicy;
using accio::scope::ScopeSettings;
using accio::scope::withExclusion;
using accio::scope::withoutExclusion;

namespace {

std::filesystem::path P(const wchar_t *s)
{
    return std::filesystem::path(s);
}

QByteArray readAll(const QString &file)
{
    QFile f(file);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

} // namespace

class TstScopeStore : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void saveThenLoad();
    void fileBytesEqualToJson();
    void missingFile();
    void invalidFileIsKept();
    void oversizedFileIsInvalid();
    void missingFolderFailsToSave();
    void exclusionHelpers();
    void policyFromLoadedSettings();
};

void TstScopeStore::initTestCase()
{
#if defined(_MSC_VER) && defined(_DEBUG)
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
    _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
#endif
}

void TstScopeStore::saveThenLoad()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("scope.json"));

    ScopeSettings s;
    s.userExclusions = {
        P(L"D:/Photos/\u0639\u06A9\u0633\u200C\u0647\u0627"),
        P(L"E:/With Space/Sub Folder"),
        std::filesystem::path(std::wstring(L"F:/") + std::wstring(300, L'x') + L"/"
                              + std::wstring(300, L'y')),
    };
    s.removedDefaultEntries = {P(L"C:/Windows/Temp")};
    QVERIFY(saveScopeSettings(file, s));

    LoadStatus status = LoadStatus::Invalid;
    const ScopeSettings back = loadScopeSettings(file, &status);
    QCOMPARE(status, LoadStatus::Loaded);
    QCOMPARE(back.toJson(), s.toJson());
    QCOMPARE(back.userExclusions.size(), size_t(3));
    QCOMPARE(back.removedDefaultEntries.size(), size_t(1));
    for (const auto &p : s.userExclusions)
        QVERIFY(isExcluded(back, p));
}

void TstScopeStore::fileBytesEqualToJson()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("scope.json"));
    ScopeSettings s;
    s.userExclusions = {P(L"D:/A"), P(L"D:/B")};
    QVERIFY(saveScopeSettings(file, s));
    QCOMPARE(readAll(file), s.toJson());
    // A second save replaces the file whole and leaves no temporary file behind.
    s.userExclusions = {P(L"D:/C")};
    QVERIFY(saveScopeSettings(file, s));
    QCOMPARE(readAll(file), s.toJson());
    QCOMPARE(QDir(dir.path()).entryList(QDir::Files).size(), 1);
}

void TstScopeStore::missingFile()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    LoadStatus status = LoadStatus::Loaded;
    const ScopeSettings s = loadScopeSettings(dir.filePath(QStringLiteral("none.json")), &status);
    QCOMPARE(status, LoadStatus::Missing);
    QVERIFY(s.userExclusions.empty());
    QVERIFY(s.removedDefaultEntries.empty());
    // The status pointer is optional.
    QVERIFY(loadScopeSettings(dir.filePath(QStringLiteral("none.json"))).userExclusions.empty());
}

void TstScopeStore::invalidFileIsKept()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("bad.json"));
    {
        QFile f(file);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("{");
    }
    LoadStatus status = LoadStatus::Loaded;
    const ScopeSettings s = loadScopeSettings(file, &status);
    QCOMPARE(status, LoadStatus::Invalid);
    QVERIFY(s.userExclusions.empty());
    QCOMPARE(readAll(file), QByteArray("{"));
}

void TstScopeStore::oversizedFileIsInvalid()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("big.json"));
    {
        QFile f(file);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QByteArray(1024 * 1024 + 1, ' '));
    }
    LoadStatus status = LoadStatus::Loaded;
    loadScopeSettings(file, &status);
    QCOMPARE(status, LoadStatus::Invalid);
}

void TstScopeStore::missingFolderFailsToSave()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QVERIFY(!saveScopeSettings(dir.filePath(QStringLiteral("no/such/dir/scope.json")),
                               ScopeSettings{}));
}

void TstScopeStore::exclusionHelpers()
{
    ScopeSettings s;
    s = withExclusion(s, P(L"D:\\Photos\\Old"));
    s = withExclusion(s, P(L"d:/photos/OLD/"));
    QCOMPARE(s.userExclusions.size(), size_t(1));
    QCOMPARE(s.userExclusions[0].native(), std::wstring(L"D:\\Photos\\Old"));

    QVERIFY(isExcluded(s, P(L"\\\\?\\D:\\PHOTOS\\old\\")));
    QVERIFY(!isExcluded(s, P(L"D:\\Photos")));
    QVERIFY(!isExcluded(s, P(L"D:\\Photos\\Old\\Sub")));

    const ScopeSettings other = withExclusion(s, P(L"E:\\Other"));
    QCOMPARE(other.userExclusions.size(), size_t(2));

    const ScopeSettings removed = withoutExclusion(other, P(L"\\\\?\\d:/PHOTOS/old"));
    QCOMPARE(removed.userExclusions.size(), size_t(1));
    QVERIFY(!isExcluded(removed, P(L"D:\\Photos\\Old")));
    QVERIFY(isExcluded(removed, P(L"e:/other")));

    // Removing something that is not there changes nothing.
    QCOMPARE(withoutExclusion(removed, P(L"Z:\\none")).userExclusions.size(), size_t(1));
}

void TstScopeStore::policyFromLoadedSettings()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("scope.json"));
    QVERIFY(saveScopeSettings(file, withExclusion(ScopeSettings{}, P(L"D:\\Projects\\Big Data"))));

    const ScopeSettings loaded = loadScopeSettings(file);
    const accio::test::FakeKnownFolders known;
    const ScopePolicy policy(known, loaded);
    QCOMPARE(policy.skipReason(P(L"d:\\projects\\big data\\sub\\file.bin")),
             SkipReason::UserExcluded);
    QCOMPARE(policy.skipReason(P(L"D:\\Projects\\Other\\file.bin")), SkipReason::None);
}

QTEST_APPLESS_MAIN(TstScopeStore)
#include "tst_scopestore.moc"
