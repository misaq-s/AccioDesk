#include "accio/scope/ScopePolicy.h"
#include "FakeKnownFolders.h"

#include <QByteArray>
#include <QElapsedTimer>
#include <QString>
#include <QTest>

#include <array>
#include <cstddef>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

using accio::core::SkipReason;
using accio::scope::DefaultEntry;
using accio::scope::ScopePolicy;
using accio::scope::ScopeSettings;

Q_DECLARE_METATYPE(accio::core::SkipReason)

class TstScopePolicy : public QObject
{
    Q_OBJECT

private slots:
    void skipReasonVectors_data();
    void skipReasonVectors();

    void withSettingsVectors_data();
    void withSettingsVectors();

    void defaultEntriesVectors();
    void defaultEntriesWithEmptyFields();

    void canAddToScopeVectors_data();
    void canAddToScopeVectors();

    void jsonVectors();

    void longPath4000();
    void onlySeparators();
    void loneSurrogateInPath();
    void uncExtendedDriveRoot();
    void driveWithoutSeparator();
    void concurrentSkipReason();
    void skipReasonBenchmark100k();
};

void TstScopePolicy::skipReasonVectors_data()
{
    QTest::addColumn<QString>("path");
    QTest::addColumn<SkipReason>("expected");

    QTest::newRow("01 windows exact")
        << QString::fromUtf16(u"C:\\Windows") << SkipReason::SystemFolder;
    QTest::newRow("02 windows sub lowercase")
        << QString::fromUtf16(u"c:\\windows\\system32\\drivers") << SkipReason::SystemFolder;
    QTest::newRow("03 windows trailing slash upper")
        << QString::fromUtf16(u"C:\\WINDOWS\\") << SkipReason::SystemFolder;
    QTest::newRow("04 windows forward slashes")
        << QString::fromUtf16(u"C:/Windows/Fonts") << SkipReason::SystemFolder;
    QTest::newRow("05 windows extended prefix")
        << QString::fromUtf16(u"\\\\?\\C:\\Windows\\x") << SkipReason::SystemFolder;
    QTest::newRow("06 windows2 prefix trap")
        << QString::fromUtf16(u"C:\\Windows2") << SkipReason::None;
    QTest::newRow("07 windows temp longest wins")
        << QString::fromUtf16(u"C:\\Windows\\Temp\\x") << SkipReason::TempFolder;
    QTest::newRow("08 program files")
        << QString::fromUtf16(u"C:\\Program Files\\Qt") << SkipReason::ProgramFolder;
    QTest::newRow("09 program files x86")
        << QString::fromUtf16(u"C:\\Program Files (x86)\\Foo") << SkipReason::ProgramFolder;
    QTest::newRow("10 programdata")
        << QString::fromUtf16(u"C:\\ProgramData\\Foo") << SkipReason::ProgramData;
    QTest::newRow("11 user appdata")
        << QString::fromUtf16(u"C:\\Users\\Sara\\AppData\\Local\\Foo") << SkipReason::UserAppData;
    QTest::newRow("12 second user appdata")
        << QString::fromUtf16(u"D:\\Users\\Kaveh\\AppData") << SkipReason::UserAppData;
    QTest::newRow("13 user temp longest wins")
        << QString::fromUtf16(u"C:\\Users\\Sara\\AppData\\Local\\Temp\\x")
        << SkipReason::TempFolder;
    QTest::newRow("14 app own data longest wins")
        << QString::fromUtf16(u"C:\\Users\\Sara\\AppData\\Roaming\\AccioDesk\\db")
        << SkipReason::AppOwnData;
    QTest::newRow("15 user documents")
        << QString::fromUtf16(u"C:\\Users\\Sara\\Documents") << SkipReason::None;
    QTest::newRow("16 normal folder")
        << QString::fromUtf16(u"D:\\Photos") << SkipReason::None;
    QTest::newRow("17 recycle bin")
        << QString::fromUtf16(u"E:\\$Recycle.Bin\\S-1-5-21")
        << SkipReason::RecycleBinOrSystemVolume;
    QTest::newRow("18 system volume information")
        << QString::fromUtf16(u"e:\\system volume information")
        << SkipReason::RecycleBinOrSystemVolume;
    QTest::newRow("19 unc path")
        << QString::fromUtf16(u"\\\\server\\share\\x") << SkipReason::NetworkLocation;
    QTest::newRow("20 extended unc path")
        << QString::fromUtf16(u"\\\\?\\UNC\\server\\share\\x") << SkipReason::NetworkLocation;
    QTest::newRow("21 relative path")
        << QString::fromUtf16(u"foo\\bar") << SkipReason::None;
    QTest::newRow("22 empty path")
        << QString() << SkipReason::None;
}

void TstScopePolicy::skipReasonVectors()
{
    QFETCH(QString, path);
    QFETCH(SkipReason, expected);

    const accio::test::FakeKnownFolders known;
    const ScopePolicy policy(known);
    const std::filesystem::path fsPath(path.toStdWString());
    QCOMPARE(static_cast<int>(policy.skipReason(fsPath)), static_cast<int>(expected));
}

void TstScopePolicy::withSettingsVectors_data()
{
    QTest::addColumn<QStringList>("removed");
    QTest::addColumn<QStringList>("exclusions");
    QTest::addColumn<QString>("path");
    QTest::addColumn<SkipReason>("expected");

    QTest::newRow("01 user exclusion match")
        << QStringList{} << QStringList{QString::fromUtf16(u"D:\\Games")}
        << QString::fromUtf16(u"d:\\games\\Elden") << SkipReason::UserExcluded;
    QTest::newRow("02 user exclusion prefix trap")
        << QStringList{} << QStringList{QString::fromUtf16(u"D:\\Games")}
        << QString::fromUtf16(u"D:\\Gamesroom") << SkipReason::None;
    QTest::newRow("03 removed program files")
        << QStringList{QString::fromUtf16(u"C:\\Program Files")} << QStringList{}
        << QString::fromUtf16(u"C:\\Program Files\\Qt") << SkipReason::None;
    QTest::newRow("04 sibling program files x86 stays")
        << QStringList{QString::fromUtf16(u"C:\\Program Files")} << QStringList{}
        << QString::fromUtf16(u"C:\\Program Files (x86)\\Foo") << SkipReason::ProgramFolder;
    QTest::newRow("05 removed appdata")
        << QStringList{QString::fromUtf16(u"C:\\Users\\Sara\\AppData")} << QStringList{}
        << QString::fromUtf16(u"C:\\Users\\Sara\\AppData\\Local\\Foo") << SkipReason::None;
    QTest::newRow("06 removed appdata child temp stays")
        << QStringList{QString::fromUtf16(u"C:\\Users\\Sara\\AppData")} << QStringList{}
        << QString::fromUtf16(u"C:\\Users\\Sara\\AppData\\Local\\Temp\\x")
        << SkipReason::TempFolder;
    QTest::newRow("07 removed hard block ignored")
        << QStringList{QString::fromUtf16(u"E:\\$Recycle.Bin")} << QStringList{}
        << QString::fromUtf16(u"E:\\$Recycle.Bin\\x")
        << SkipReason::RecycleBinOrSystemVolume;
}

void TstScopePolicy::withSettingsVectors()
{
    QFETCH(QStringList, removed);
    QFETCH(QStringList, exclusions);
    QFETCH(QString, path);
    QFETCH(SkipReason, expected);

    ScopeSettings settings;
    for (const QString &r : removed) {
        settings.removedDefaultEntries.emplace_back(r.toStdWString());
    }
    for (const QString &e : exclusions) {
        settings.userExclusions.emplace_back(e.toStdWString());
    }

    const accio::test::FakeKnownFolders known;
    const ScopePolicy policy(known, std::move(settings));
    QCOMPARE(static_cast<int>(policy.skipReason(std::filesystem::path(path.toStdWString()))),
             static_cast<int>(expected));
}

void TstScopePolicy::defaultEntriesVectors()
{
    const accio::test::FakeKnownFolders known;
    const ScopePolicy policy(known);
    const std::vector<DefaultEntry> entries = policy.defaultEntries();

    QCOMPARE(entries.size(), std::size_t{9});

    const std::array<std::pair<std::wstring, SkipReason>, 9> expected = {{
        {L"C:\\Windows", SkipReason::SystemFolder},
        {L"C:\\Program Files", SkipReason::ProgramFolder},
        {L"C:\\Program Files (x86)", SkipReason::ProgramFolder},
        {L"C:\\ProgramData", SkipReason::ProgramData},
        {L"C:\\Users\\Sara\\AppData", SkipReason::UserAppData},
        {L"D:\\Users\\Kaveh\\AppData", SkipReason::UserAppData},
        {L"C:\\Windows\\Temp", SkipReason::TempFolder},
        {L"C:\\Users\\Sara\\AppData\\Local\\Temp", SkipReason::TempFolder},
        {L"C:\\Users\\Sara\\AppData\\Roaming\\AccioDesk", SkipReason::AppOwnData},
    }};

    for (std::size_t i = 0; i < expected.size(); ++i) {
        QCOMPARE(entries[i].path.wstring(), expected[i].first);
        QCOMPARE(static_cast<int>(entries[i].reason), static_cast<int>(expected[i].second));
    }
}

void TstScopePolicy::defaultEntriesWithEmptyFields()
{
    accio::test::FakeKnownFolders known;
    known.locations.programDataDir.clear();
    known.locations.userProfileDirs.push_back(std::filesystem::path{});

    const ScopePolicy policy(known);
    const std::vector<DefaultEntry> entries = policy.defaultEntries();

    QCOMPARE(entries.size(), std::size_t{8});
    QCOMPARE(entries[0].path.wstring(), std::wstring(L"C:\\Windows"));
    QCOMPARE(entries[1].path.wstring(), std::wstring(L"C:\\Program Files"));
    QCOMPARE(entries[2].path.wstring(), std::wstring(L"C:\\Program Files (x86)"));
    QCOMPARE(entries[3].path.wstring(), std::wstring(L"C:\\Users\\Sara\\AppData"));
    QCOMPARE(entries[4].path.wstring(), std::wstring(L"D:\\Users\\Kaveh\\AppData"));
    QCOMPARE(entries[5].path.wstring(), std::wstring(L"C:\\Windows\\Temp"));
    QCOMPARE(entries[6].path.wstring(), std::wstring(L"C:\\Users\\Sara\\AppData\\Local\\Temp"));
    QCOMPARE(entries[7].path.wstring(),
             std::wstring(L"C:\\Users\\Sara\\AppData\\Roaming\\AccioDesk"));
}

void TstScopePolicy::canAddToScopeVectors_data()
{
    QTest::addColumn<QString>("path");
    QTest::addColumn<bool>("expected");

    QTest::newRow("false recycle bin") << QString::fromUtf16(u"E:\\$Recycle.Bin") << false;
    QTest::newRow("false system volume info")
        << QString::fromUtf16(u"E:\\System Volume Information\\x") << false;
    QTest::newRow("false unc") << QString::fromUtf16(u"\\\\server\\share") << false;
    QTest::newRow("false extended unc") << QString::fromUtf16(u"\\\\?\\UNC\\s\\x") << false;
    QTest::newRow("true normal folder") << QString::fromUtf16(u"D:\\Photos") << true;
    QTest::newRow("true system folder") << QString::fromUtf16(u"C:\\Windows") << true;
}

void TstScopePolicy::canAddToScopeVectors()
{
    QFETCH(QString, path);
    QFETCH(bool, expected);

    QCOMPARE(ScopePolicy::canAddToScope(std::filesystem::path(path.toStdWString())), expected);
}

void TstScopePolicy::jsonVectors()
{
    ScopeSettings settings;
    settings.removedDefaultEntries.emplace_back(L"C:\\Program Files");
    settings.userExclusions.emplace_back(L"D:\\Games");

    const QByteArray json = settings.toJson();
    QCOMPARE(json,
             QByteArray(R"({"removedDefaultEntries":["C:/Program Files"],"userExclusions":["D:/Games"],"version":1})"));

    const auto parsed = ScopeSettings::fromJson(json);
    QVERIFY(parsed.has_value());
    QCOMPARE(parsed->removedDefaultEntries.size(), std::size_t{1});
    QCOMPARE(parsed->userExclusions.size(), std::size_t{1});
    QCOMPARE(parsed->removedDefaultEntries[0], std::filesystem::path(L"C:/Program Files"));
    QCOMPARE(parsed->userExclusions[0], std::filesystem::path(L"D:/Games"));

    ScopeSettings dedupSettings;
    dedupSettings.userExclusions.emplace_back(L"D:\\b");
    dedupSettings.userExclusions.emplace_back(L"d:\\B\\");
    dedupSettings.userExclusions.emplace_back(L"C:\\a");
    QCOMPARE(dedupSettings.toJson(),
             QByteArray(R"({"removedDefaultEntries":[],"userExclusions":["C:/a","D:/b"],"version":1})"));

    QVERIFY(!ScopeSettings::fromJson(R"({"version":2})").has_value());
    QVERIFY(!ScopeSettings::fromJson(R"([])").has_value());
    QVERIFY(!ScopeSettings::fromJson(R"(not json)").has_value());
    QVERIFY(!ScopeSettings::fromJson(R"({"version":1,"userExclusions":[1]})").has_value());

    const auto empty = ScopeSettings::fromJson(R"({"version":1})");
    QVERIFY(empty.has_value());
    QVERIFY(empty->removedDefaultEntries.empty());
    QVERIFY(empty->userExclusions.empty());
}

void TstScopePolicy::longPath4000()
{
    const accio::test::FakeKnownFolders known;
    const ScopePolicy policy(known);

    std::wstring longAllowed = L"D:\\";
    longAllowed.append(3997, L'a');
    QCOMPARE(longAllowed.size(), std::size_t{4000});
    QCOMPARE(static_cast<int>(policy.skipReason(std::filesystem::path(longAllowed))),
             static_cast<int>(SkipReason::None));

    std::wstring longSkipped = L"C:\\Windows\\";
    longSkipped.append(3989, L'b');
    QCOMPARE(longSkipped.size(), std::size_t{4000});
    QCOMPARE(static_cast<int>(policy.skipReason(std::filesystem::path(longSkipped))),
             static_cast<int>(SkipReason::SystemFolder));
}

void TstScopePolicy::onlySeparators()
{
    const accio::test::FakeKnownFolders known;
    const ScopePolicy policy(known);

    QCOMPARE(static_cast<int>(policy.skipReason(std::filesystem::path(L"\\\\\\"))),
             static_cast<int>(SkipReason::None));
    QCOMPARE(static_cast<int>(policy.skipReason(std::filesystem::path(L"///"))),
             static_cast<int>(SkipReason::None));
}

void TstScopePolicy::loneSurrogateInPath()
{
    const accio::test::FakeKnownFolders known;
    const ScopePolicy policy(known);

    const std::wstring lone{L'C', L':', L'\\', static_cast<wchar_t>(0xD800), L'a'};
    QCOMPARE(static_cast<int>(policy.skipReason(std::filesystem::path(lone))),
             static_cast<int>(SkipReason::None));
}

void TstScopePolicy::uncExtendedDriveRoot()
{
    const accio::test::FakeKnownFolders known;
    const ScopePolicy policy(known);

    QCOMPARE(static_cast<int>(policy.skipReason(std::filesystem::path(L"\\\\?\\C:\\"))),
             static_cast<int>(SkipReason::None));
}

void TstScopePolicy::driveWithoutSeparator()
{
    const accio::test::FakeKnownFolders known;
    const ScopePolicy policy(known);

    QCOMPARE(static_cast<int>(policy.skipReason(std::filesystem::path(L"C:"))),
             static_cast<int>(SkipReason::None));
}

void TstScopePolicy::concurrentSkipReason()
{
    const accio::test::FakeKnownFolders known;
    ScopeSettings settings;
    settings.userExclusions.emplace_back(L"D:\\Games");
    const ScopePolicy policy(known, std::move(settings));

    const std::array<std::pair<std::filesystem::path, SkipReason>, 4> samples = {{
        {std::filesystem::path(L"C:\\Windows\\System32"), SkipReason::SystemFolder},
        {std::filesystem::path(L"C:\\Users\\Sara\\AppData\\Local\\Temp\\a"), SkipReason::TempFolder},
        {std::filesystem::path(L"D:\\Games\\Save"), SkipReason::UserExcluded},
        {std::filesystem::path(L"D:\\Photos\\IMG_001.jpg"), SkipReason::None},
    }};

    bool ok1 = true;
    bool ok2 = true;
    auto worker = [&](int offset, bool &ok) {
        for (int i = 0; i < 10000; ++i) {
            const auto &[p, expected] = samples[(i + offset) % samples.size()];
            if (policy.skipReason(p) != expected) {
                ok = false;
                break;
            }
        }
    };

    std::thread t1(worker, 0, std::ref(ok1));
    std::thread t2(worker, 2, std::ref(ok2));
    t1.join();
    t2.join();
    QVERIFY(ok1);
    QVERIFY(ok2);
}

void TstScopePolicy::skipReasonBenchmark100k()
{
    const accio::test::FakeKnownFolders known;
    const ScopePolicy policy(known);

    const std::array<std::filesystem::path, 20> paths = {{
        std::filesystem::path(L"C:\\Windows\\System32\\notepad.exe"),
        std::filesystem::path(L"C:/Windows/Fonts/arial.ttf"),
        std::filesystem::path(L"\\\\?\\C:\\Windows\\Temp\\log.txt"),
        std::filesystem::path(L"C:\\Program Files\\Qt\\bin\\qt.dll"),
        std::filesystem::path(L"C:\\Program Files (x86)\\App\\app.exe"),
        std::filesystem::path(L"C:\\ProgramData\\Vendor\\data.bin"),
        std::filesystem::path(L"C:\\Users\\Sara\\AppData\\Local\\Cache\\1.dat"),
        std::filesystem::path(L"D:\\Users\\Kaveh\\AppData\\Roaming\\cfg.ini"),
        std::filesystem::path(L"C:\\Users\\Sara\\AppData\\Local\\Temp\\tmp.tmp"),
        std::filesystem::path(L"C:\\Users\\Sara\\AppData\\Roaming\\AccioDesk\\index.db"),
        std::filesystem::path(L"C:\\Users\\Sara\\Documents\\report.pdf"),
        std::filesystem::path(L"D:\\Photos\\2026\\trip.jpg"),
        std::filesystem::path(L"D:\\Projects\\AccioDesk\\src\\main.cpp"),
        std::filesystem::path(L"E:\\Music\\track01.flac"),
        std::filesystem::path(L"E:\\$Recycle.Bin\\S-1-5-21\\deleted.txt"),
        std::filesystem::path(L"E:\\System Volume Information\\tracking.log"),
        std::filesystem::path(L"\\\\server\\share\\docs\\spec.md"),
        std::filesystem::path(L"\\\\?\\UNC\\nas\\backup\\img.png"),
        std::filesystem::path(L"C:\\Windows2\\notes.txt"),
        std::filesystem::path(L"D:\\Work\\Archive\\2025.zip"),
    }};

    QElapsedTimer timer;
    timer.start();
    std::size_t sum = 0;
    for (int i = 0; i < 100000; ++i) {
        sum += static_cast<std::size_t>(policy.skipReason(paths[i % paths.size()]));
    }
    const qint64 elapsedMs = timer.elapsed();

    QVERIFY(sum > 0);
    qInfo("skipReason 100k: %lld ms (checksum=%zu)", elapsedMs, sum);
#ifdef NDEBUG
    QVERIFY2(elapsedMs < 500, "skipReason 100k exceeded 0.5 s Release budget");
#endif
}

QTEST_APPLESS_MAIN(TstScopePolicy)
#include "tst_scopepolicy.moc"
