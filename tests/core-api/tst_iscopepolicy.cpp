#include "accio/core/IScopePolicy.h"
#include "FakeKnownFolders.h"

#include <QTest>

#include <array>
#include <cstddef>
#include <filesystem>
#include <string>

using accio::core::IScopePolicy;
using accio::core::SkipReason;

namespace {

class StubScopePolicy final : public IScopePolicy
{
public:
    SkipReason reason = SkipReason::None;

    SkipReason skipReason(const std::filesystem::path & /*absolutePath*/) const override
    {
        return reason;
    }
};

} // namespace

class TstIScopePolicy : public QObject
{
    Q_OBJECT

private slots:
    void fixtureHasExpectedValues();
    void isSkippedFollowsReason();
    void systemLocationsReturnsCopy();
};

void TstIScopePolicy::fixtureHasExpectedValues()
{
    const accio::test::FakeKnownFolders fake;
    const auto loc = fake.systemLocations();

    QCOMPARE(loc.windowsDir.wstring(), std::wstring(L"C:\\Windows"));

    QCOMPARE(loc.programFilesDirs.size(), std::size_t{2});
    QCOMPARE(loc.programFilesDirs[0].wstring(), std::wstring(L"C:\\Program Files"));
    QCOMPARE(loc.programFilesDirs[1].wstring(), std::wstring(L"C:\\Program Files (x86)"));

    QCOMPARE(loc.programDataDir.wstring(), std::wstring(L"C:\\ProgramData"));

    QCOMPARE(loc.userProfileDirs.size(), std::size_t{2});
    QCOMPARE(loc.userProfileDirs[0].wstring(), std::wstring(L"C:\\Users\\Sara"));
    QCOMPARE(loc.userProfileDirs[1].wstring(), std::wstring(L"D:\\Users\\Kaveh"));

    QCOMPARE(loc.tempDirs.size(), std::size_t{2});
    QCOMPARE(loc.tempDirs[0].wstring(), std::wstring(L"C:\\Windows\\Temp"));
    QCOMPARE(loc.tempDirs[1].wstring(),
             std::wstring(L"C:\\Users\\Sara\\AppData\\Local\\Temp"));

    QCOMPARE(loc.appDataDir.wstring(),
             std::wstring(L"C:\\Users\\Sara\\AppData\\Roaming\\AccioDesk"));
}

void TstIScopePolicy::isSkippedFollowsReason()
{
    StubScopePolicy policy;
    const std::filesystem::path samplePath(L"C:\\Users\\Sara\\Documents\\notes.txt");

    policy.reason = SkipReason::None;
    QVERIFY(!policy.isSkipped(samplePath));

    constexpr std::array<SkipReason, 9> kSkippedReasons = {
        SkipReason::SystemFolder,
        SkipReason::ProgramFolder,
        SkipReason::ProgramData,
        SkipReason::UserAppData,
        SkipReason::TempFolder,
        SkipReason::AppOwnData,
        SkipReason::RecycleBinOrSystemVolume,
        SkipReason::NetworkLocation,
        SkipReason::UserExcluded,
    };

    for (const SkipReason r : kSkippedReasons) {
        policy.reason = r;
        QVERIFY(policy.isSkipped(samplePath));
    }
}

void TstIScopePolicy::systemLocationsReturnsCopy()
{
    accio::test::FakeKnownFolders fake;
    fake.locations.windowsDir = std::filesystem::path(L"D:\\Windows");

    auto copy = fake.systemLocations();
    QCOMPARE(copy.windowsDir.wstring(), std::wstring(L"D:\\Windows"));

    // Mutating the returned copy must not alter the fixture's stored state.
    copy.windowsDir = std::filesystem::path(L"E:\\Other");
    QCOMPARE(fake.systemLocations().windowsDir.wstring(), std::wstring(L"D:\\Windows"));
}

QTEST_APPLESS_MAIN(TstIScopePolicy)
#include "tst_iscopepolicy.moc"
