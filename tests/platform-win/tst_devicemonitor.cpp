#include "accio/platform/DeviceMonitorWin.h"

#include <QElapsedTimer>
#include <QTest>

using namespace accio::platform;

class TstDeviceMonitor : public QObject
{
    Q_OBJECT

private slots:
    void startsAndStopsCleanly();
};

void TstDeviceMonitor::startsAndStopsCleanly()
{
    QElapsedTimer timer;
    timer.start();
    {
        DeviceMonitorWin monitor({
            .onDrivesChanged = [] {},
            .onSystemResumed = [] {},
        });
        QTest::qWait(20);
        monitor.stop();
        monitor.stop(); // idempotent
    }
    QVERIFY2(timer.elapsed() < 2000, "DeviceMonitorWin took too long to stop");
}

QTEST_GUILESS_MAIN(TstDeviceMonitor)
#include "tst_devicemonitor.moc"
