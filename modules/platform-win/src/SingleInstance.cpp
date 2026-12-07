#include "accio/platform/SingleInstance.h"

#include <windows.h>

#include <thread>
#include <utility>

namespace accio::platform {

namespace {

std::wstring sanitize(const std::wstring &id)
{
    std::wstring out;
    out.reserve(id.size());
    for (const wchar_t c : id) {
        const bool ok = (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') || (c >= L'0' && c <= L'9')
                        || c == L'.' || c == L'_' || c == L'-';
        out.push_back(ok ? c : L'_');
    }
    return out.empty() ? std::wstring(L"app") : out;
}

} // namespace

struct SingleInstance::Impl {
    HANDLE mutex = nullptr;
    HANDLE activate = nullptr;
    HANDLE stop = nullptr;
    bool primary = true;
    std::function<void()> onActivate;
    std::thread worker;

    void run()
    {
        const HANDLE handles[2] = {activate, stop};
        for (;;) {
            const DWORD r = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
            if (r != WAIT_OBJECT_0)
                return; // stop signalled, or the wait failed
            try {
                onActivate();
            } catch (...) {
                // A failing callback must not end the thread.
            }
        }
    }
};

SingleInstance::SingleInstance(const std::wstring &id, std::function<void()> onActivate)
    : d(std::make_unique<Impl>())
{
    try {
        const std::wstring name = sanitize(id);
        d->mutex = CreateMutexW(nullptr, FALSE, (L"Local\\" + name + L".instance").c_str());
        const DWORD mutexError = GetLastError();
        if (d->mutex == nullptr)
            return; // behave as primary without activation
        d->primary = (mutexError != ERROR_ALREADY_EXISTS);

        d->activate = CreateEventW(nullptr, FALSE, FALSE, (L"Local\\" + name + L".activate").c_str());
        if (d->activate == nullptr)
            return;

        if (!d->primary) {
            SetEvent(d->activate);
            return;
        }
        if (!onActivate)
            return;

        d->stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (d->stop == nullptr)
            return;
        d->onActivate = std::move(onActivate);
        d->worker = std::thread([impl = d.get()] { impl->run(); });
    } catch (...) {
        // Out of memory or no thread: stay primary without activation.
    }
}

SingleInstance::~SingleInstance()
{
    if (d->worker.joinable()) {
        SetEvent(d->stop);
        d->worker.join();
    }
    for (const HANDLE h : {d->stop, d->activate, d->mutex}) {
        if (h != nullptr)
            CloseHandle(h);
    }
}

bool SingleInstance::isPrimary() const
{
    return d->primary;
}

} // namespace accio::platform
