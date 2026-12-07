#pragma once

// Lightweight Windows device-arrival/removal and sleep-resume monitor (F-024, F-030, F-038; D53).
// Runs a hidden HWND_MESSAGE loop blocking in kernel space with 0% idle CPU.

#include <functional>
#include <memory>

namespace accio::platform {

class DeviceMonitorWin final
{
public:
    struct Callbacks {
        std::function<void()> onDrivesChanged;
        std::function<void()> onSystemResumed;
    };

    explicit DeviceMonitorWin(Callbacks callbacks);
    ~DeviceMonitorWin();

    DeviceMonitorWin(const DeviceMonitorWin &) = delete;
    DeviceMonitorWin &operator=(const DeviceMonitorWin &) = delete;

    void stop();

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace accio::platform
