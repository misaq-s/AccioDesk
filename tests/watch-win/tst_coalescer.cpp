#include "accio/watch/ChangeCoalescer.h"
#include "accio/core/IKnownFolders.h"
#include "accio/scope/ScopePolicy.h"

#include <QTest>

#include <array>
#include <filesystem>
#include <unordered_map>

using namespace accio;

namespace {

class FakeKnownFolders final : public core::IKnownFolders
{
public:
    core::SystemLocations systemLocations() const override
    {
        core::SystemLocations loc;
        loc.windowsDir = "C:\\Windows";
        loc.tempDirs = {"C:\\Windows\\Temp"};
        return loc;
    }
};

} // namespace

class TstCoalescer : public QObject
{
    Q_OBJECT

private slots:
    void addThenRemoveCancelsOut();
    void browserTempRenameCollapsesToAdded();
    void normalRenameKeepsBothSides();
    void skipPolicyDropsNoiseEarly();
    void lockedRetriesBackoffAndCap();
};

void TstCoalescer::addThenRemoveCancelsOut()
{
    watch::ChangeCoalescer c;
    std::unordered_map<core::VolumeId, std::filesystem::path> roots{{1, "D:\\"}};
    const std::array<core::RawFsEvent, 3> evs{{
        {1, core::RawChangeKind::Added, u"temp\\draft.txt", 0},
        {1, core::RawChangeKind::Modified, u"temp\\draft.txt", 0},
        {1, core::RawChangeKind::Removed, u"TEMP/draft.txt", 0},
    }};
    c.push(evs, roots, nullptr);
    QVERIFY(!c.hasPending());
    QVERIFY(c.takePending().empty());
}

void TstCoalescer::browserTempRenameCollapsesToAdded()
{
    watch::ChangeCoalescer c;
    std::unordered_map<core::VolumeId, std::filesystem::path> roots{{1, "D:\\"}};
    const std::array<core::RawFsEvent, 4> evs{{
        {1, core::RawChangeKind::Added, u"Downloads\\video.crdownload", 0},
        {1, core::RawChangeKind::Modified, u"Downloads\\video.crdownload", 0},
        {1, core::RawChangeKind::RenamedOld, u"Downloads\\video.crdownload", 7},
        {1, core::RawChangeKind::RenamedNew, u"Downloads\\video.mp4", 7},
    }};
    c.push(evs, roots, nullptr);
    QVERIFY(c.hasPending());
    const auto batches = c.takePending();
    QCOMPARE(batches.size(), std::size_t(1));
    QCOMPARE(batches[0].changedRelPaths.size(), std::size_t(1));
    QCOMPARE(batches[0].changedRelPaths[0], std::u16string(u"Downloads\\video.mp4"));
    QVERIFY(batches[0].removedRelPaths.empty());
}

void TstCoalescer::normalRenameKeepsBothSides()
{
    watch::ChangeCoalescer c;
    std::unordered_map<core::VolumeId, std::filesystem::path> roots{{1, "D:\\"}};
    const std::array<core::RawFsEvent, 2> evs{{
        {1, core::RawChangeKind::RenamedOld, u"Photos\\old.jpg", 12},
        {1, core::RawChangeKind::RenamedNew, u"Photos\\new.jpg", 12},
    }};
    c.push(evs, roots, nullptr);
    const auto batches = c.takePending();
    QCOMPARE(batches.size(), std::size_t(1));
    QCOMPARE(batches[0].removedRelPaths, std::vector<std::u16string>{u"Photos\\old.jpg"});
    QCOMPARE(batches[0].changedRelPaths, std::vector<std::u16string>{u"Photos\\new.jpg"});
}

void TstCoalescer::skipPolicyDropsNoiseEarly()
{
    FakeKnownFolders known;
    scope::ScopePolicy policy(known);
    std::unordered_map<core::VolumeId, std::filesystem::path> roots{{1, "C:\\"}};

    watch::ChangeCoalescer c;
    const std::array<core::RawFsEvent, 2> evs{{
        {1, core::RawChangeKind::Added, u"Windows\\Temp\\x.tmp", 0},
        {1, core::RawChangeKind::Added, u"Users\\Test\\Pictures\\p.jpg", 0},
    }};
    c.push(evs, roots, &policy);
    const auto batches = c.takePending();
    QCOMPARE(batches.size(), std::size_t(1));
    QCOMPARE(batches[0].changedRelPaths,
             std::vector<std::u16string>{u"Users\\Test\\Pictures\\p.jpg"});
}

void TstCoalescer::lockedRetriesBackoffAndCap()
{
    watch::ChangeCoalescer c;
    const std::array<std::u16string, 1> paths{u"Docs\\locked.docx"};
    c.scheduleRetries(1, paths, 1000);
    QCOMPARE(c.nextRetryDelayMs(1000), 500);
    QVERIFY(c.takeDueRetries(1499).empty());
    const auto due = c.takeDueRetries(1500);
    QCOMPARE(due.size(), std::size_t(1));
    QCOMPARE(due[0].changedRelPaths, std::vector<std::u16string>{u"Docs\\locked.docx"});
    QCOMPARE(c.nextRetryDelayMs(1500), -1);

    // Cap at kMaxRetryPaths
    std::vector<std::u16string> many;
    for (int i = 0; i < 300; ++i)
        many.push_back(u"f_" + std::u16string(1, char16_t(u'a' + (i % 26))) + u"_"
                       + std::filesystem::path(std::to_string(i)).u16string());
    c.scheduleRetries(1, many, 2000);
    const auto allDue = c.takeDueRetries(3000);
    QCOMPARE(allDue.size(), std::size_t(1));
    QCOMPARE(allDue[0].changedRelPaths.size(), watch::ChangeCoalescer::kMaxRetryPaths);
}

QTEST_GUILESS_MAIN(TstCoalescer)
#include "tst_coalescer.moc"
