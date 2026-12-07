#include "accio/platform/DeviceMonitorWin.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dbt.h>

#include <atomic>
#include <thread>
#include <utility>

namespace accio::platform {
namespace {

constexpr wchar_t kMonitorClassName[] = L"AccioDeskDeviceMonitorWnd";

} // namespace

struct DeviceMonitorWin::Impl {
    Callbacks callbacks;
    HANDLE readyEvent = nullptr;
    HWND hwnd = nullptr;
    std::atomic<bool> stopRequested{false};
    std::thread worker;

    static LRESULT CALLBACK wndProc(HWND wnd, UINT msg, WPARAM wp, LPARAM lp)
    {
        if (msg == WM_NCCREATE) {
            const auto *cs = reinterpret_cast<const CREATESTRUCTW *>(lp);
            SetWindowLongPtrW(wnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return TRUE;
        }
        auto *self = reinterpret_cast<Impl *>(GetWindowLongPtrW(wnd, GWLP_USERDATA));
        if (!self)
            return DefWindowProcW(wnd, msg, wp, lp);

        switch (msg) {
        case WM_DEVICECHANGE:
            if (wp == DBT_DEVICEARRIVAL || wp == DBT_DEVICEREMOVECOMPLETE) {
                const auto *hdr = reinterpret_cast<const DEV_BROADCAST_HDR *>(lp);
                if (hdr && hdr->dbch_devicetype == DBT_DEVTYP_VOLUME && self->callbacks.onDrivesChanged) {
                    try {
                        self->callbacks.onDrivesChanged();
                    } catch (...) {
                    }
                }
            }
            return TRUE;
        case WM_POWERBROADCAST:
            if (wp == PBT_APMRESUMEAUTOMATIC && self->callbacks.onSystemResumed) {
                try {
                    self->callbacks.onSystemResumed();
                } catch (...) {
                }
            }
            return TRUE;
        case WM_CLOSE:
            DestroyWindow(wnd);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(wnd, msg, wp, lp);
        }
    }

    void run()
    {
        HINSTANCE hInst = GetModuleHandleW(nullptr);
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = &Impl::wndProc;
        wc.hInstance = hInst;
        wc.lpszClassName = kMonitorClassName;
        RegisterClassExW(&wc);

        hwnd = CreateWindowExW(0, kMonitorClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                               hInst, this);
        if (readyEvent)
            SetEvent(readyEvent);
        if (!hwnd)
            return;

        if (stopRequested.load(std::memory_order_acquire)) {
            DestroyWindow(hwnd);
        }

        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        hwnd = nullptr;
    }
};

DeviceMonitorWin::DeviceMonitorWin(Callbacks callbacks)
    : d(std::make_unique<Impl>())
{
    d->callbacks = std::move(callbacks);
    try {
        d->readyEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        d->worker = std::thread([impl = d.get()] { impl->run(); });
        if (d->readyEvent) {
            WaitForSingleObject(d->readyEvent, 5000);
            CloseHandle(d->readyEvent);
            d->readyEvent = nullptr;
        }
    } catch (...) {
    }
}

DeviceMonitorWin::~DeviceMonitorWin()
{
    stop();
}

void DeviceMonitorWin::stop()
{
    d->stopRequested.store(true, std::memory_order_release);
    if (d->hwnd)
        PostMessageW(d->hwnd, WM_CLOSE, 0, 0);
    if (d->worker.joinable())
        d->worker.join();
}

} // namespace accio::platform
