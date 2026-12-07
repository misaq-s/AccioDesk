#include "accio/platform/SingleInstance.h"

#include <windows.h>

#if defined(_MSC_VER) && defined(_DEBUG)
#include <crtdbg.h>
#endif

#include <QTest>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <string>

using accio::platform::SingleInstance;

namespace {

std::atomic<int> g_counter{0};

std::wstring uniqueId(const wchar_t *tag)
{
    return std::wstring(L"AccioTest-") + tag + L"-" + std::to_wstring(GetCurrentProcessId()) + L"-"
           + std::to_wstring(++g_counter);
}

// Counts onActivate calls and lets the test wait for a given total.
struct Counter {
    std::mutex m;
    std::condition_variable cv;
    int calls = 0;

    std::function<void()> callback()
    {
        return [this] {
            {
                const std::lock_guard<std::mutex> lock(m);
                ++calls;
            }
            cv.notify_all();
        };
    }
    bool waitFor(int total)
    {
        std::unique_lock<std::mutex> lock(m);
        return cv.wait_for(lock, std::chrono::seconds(5), [&] { return calls >= total; });
    }
    int count()
    {
        const std::lock_guard<std::mutex> lock(m);
        return calls;
    }
};

} // namespace

class TstSingleInstance : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void firstIsPrimarySecondIsNot();
    void newObjectAfterDestroyIsPrimary();
    void secondObjectActivatesFirstOnce();
    void threeMoreObjectsGiveThreeMoreCalls();
    void destructorReturnsQuickly();
    void oddIdWorks();
    void differentIdsAreIndependent();
    void withoutCallbackIsStillPrimary();
};

void TstSingleInstance::initTestCase()
{
#if defined(_MSC_VER) && defined(_DEBUG)
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
    _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
#endif
}

void TstSingleInstance::firstIsPrimarySecondIsNot()
{
    const std::wstring id = uniqueId(L"basic");
    SingleInstance first(id);
    SingleInstance second(id);
    QVERIFY(first.isPrimary());
    QVERIFY(!second.isPrimary());
}

void TstSingleInstance::newObjectAfterDestroyIsPrimary()
{
    const std::wstring id = uniqueId(L"again");
    {
        SingleInstance first(id);
        QVERIFY(first.isPrimary());
    }
    SingleInstance next(id);
    QVERIFY(next.isPrimary());
}

void TstSingleInstance::secondObjectActivatesFirstOnce()
{
    const std::wstring id = uniqueId(L"activate");
    Counter counter;
    SingleInstance first(id, counter.callback());
    QVERIFY(first.isPrimary());
    {
        SingleInstance second(id);
        QVERIFY(!second.isPrimary());
        QVERIFY(counter.waitFor(1));
    }
    QTest::qWait(200);
    QCOMPARE(counter.count(), 1);
}

void TstSingleInstance::threeMoreObjectsGiveThreeMoreCalls()
{
    const std::wstring id = uniqueId(L"three");
    Counter counter;
    SingleInstance first(id, counter.callback());
    // One after another: auto-reset events may merge signals that arrive together.
    for (int i = 1; i <= 4; ++i) {
        SingleInstance other(id);
        QVERIFY(!other.isPrimary());
        QVERIFY2(counter.waitFor(i), "activation did not arrive");
    }
    QTest::qWait(200);
    QCOMPARE(counter.count(), 4);
}

void TstSingleInstance::destructorReturnsQuickly()
{
    const std::wstring id = uniqueId(L"dtor");
    Counter counter;
    auto first = std::make_unique<SingleInstance>(id, counter.callback());
    QVERIFY(first->isPrimary());
    const auto start = std::chrono::steady_clock::now();
    first.reset();
    const auto elapsed = std::chrono::steady_clock::now() - start;
    QVERIFY(elapsed < std::chrono::seconds(1));
    QCOMPARE(counter.count(), 0);
}

void TstSingleInstance::oddIdWorks()
{
    const std::wstring id =
        std::wstring(L"AccioTest odd\\id/۱:*?-") + std::to_wstring(GetCurrentProcessId());
    Counter counter;
    SingleInstance first(id, counter.callback());
    SingleInstance second(id);
    QVERIFY(first.isPrimary());
    QVERIFY(!second.isPrimary());
    QVERIFY(counter.waitFor(1));
}

void TstSingleInstance::differentIdsAreIndependent()
{
    Counter counterA;
    Counter counterB;
    SingleInstance a(uniqueId(L"idA"), counterA.callback());
    SingleInstance b(uniqueId(L"idB"), counterB.callback());
    QVERIFY(a.isPrimary());
    QVERIFY(b.isPrimary());
    QTest::qWait(200);
    QCOMPARE(counterA.count(), 0);
    QCOMPARE(counterB.count(), 0);
}

void TstSingleInstance::withoutCallbackIsStillPrimary()
{
    const std::wstring id = uniqueId(L"nocb");
    SingleInstance first(id);
    QVERIFY(first.isPrimary());
    SingleInstance second(id);
    QVERIFY(!second.isPrimary());
}

QTEST_GUILESS_MAIN(TstSingleInstance)
#include "tst_singleinstance.moc"
