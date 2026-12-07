#include "accio/watch/DirectoryWatcherWin.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

namespace accio::watch {
namespace {

// Spike 03 measured: 64 KB handles bursts cleanly and uses 6x less CPU than 8 MB.
constexpr DWORD kWatchBufferBytes = 64 * 1024;
constexpr ULONG_PTR kStopKey = 0;
constexpr ULONG_PTR kReconfigureKey = 1;
constexpr DWORD kNotifyFilter = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME
    | FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_ATTRIBUTES;

std::wstring normalizeRootW(const std::filesystem::path &root)
{
    std::wstring w = root.wstring();
    std::replace(w.begin(), w.end(), L'/', L'\\');
    if (w.compare(0, 4, L"\\\\?\\") == 0)
        w.erase(0, 4);
    const bool driveForm = w.size() >= 3 && w[1] == L':' && w[2] == L'\\'
        && ((w[0] >= L'A' && w[0] <= L'Z') || (w[0] >= L'a' && w[0] <= L'z'));
    if (!driveForm)
        return {};
    while (w.size() > 3 && w.back() == L'\\')
        w.pop_back();
    return w;
}

struct WatchSlot {
    core::VolumeId volume = 0;
    std::wstring rootPath;
    HANDLE dirHandle = INVALID_HANDLE_VALUE;
    OVERLAPPED overlapped{};
    alignas(DWORD) std::array<unsigned char, kWatchBufferBytes> buffer{};
    bool pending = false;
};

} // namespace

struct DirectoryWatcherWin::Impl {
    explicit Impl(core::IChangeSink &sinkRef) : sink(sinkRef) {}

    core::IChangeSink &sink;
    HANDLE iocp = nullptr;
    std::thread worker;
    std::mutex mutex;
    std::vector<std::pair<core::VolumeId, std::filesystem::path>> desiredRoots;
    bool running = false;
    std::uint64_t renameCookieCounter = 1;

    void ensureStarted()
    {
        if (running)
            return;
        iocp = CreateIoCompletionPort(INVALID_HANDLE_VALUE, nullptr, 0, 1);
        if (!iocp)
            return;
        running = true;
        worker = std::thread([this] { runLoop(); });
    }

    void closeAllSlots(std::unordered_map<ULONG_PTR, std::unique_ptr<WatchSlot>> &slots)
    {
        for (auto &[key, slot] : slots) {
            if (slot->dirHandle != INVALID_HANDLE_VALUE) {
                CancelIoEx(slot->dirHandle, &slot->overlapped);
                CloseHandle(slot->dirHandle);
                slot->dirHandle = INVALID_HANDLE_VALUE;
            }
        }
        slots.clear();
    }

    bool issueRead(WatchSlot &slot, ULONG_PTR key)
    {
        std::memset(&slot.overlapped, 0, sizeof(slot.overlapped));
        slot.pending = false;
        const BOOL ok = ReadDirectoryChangesW(slot.dirHandle, slot.buffer.data(), kWatchBufferBytes,
                                              TRUE, kNotifyFilter, nullptr, &slot.overlapped,
                                              nullptr);
        if (!ok) {
            const DWORD err = GetLastError();
            if (err != ERROR_IO_PENDING) {
                if (err == ERROR_NOTIFY_ENUM_DIR)
                    sink.onOverflow(slot.volume);
                else
                    sink.onWatchError(slot.volume, err);
                return false;
            }
        }
        slot.pending = true;
        (void)key;
        return true;
    }

    void applyDesiredRoots(std::unordered_map<ULONG_PTR, std::unique_ptr<WatchSlot>> &slots,
                           ULONG_PTR &nextSlotKey)
    {
        closeAllSlots(slots);
        std::vector<std::pair<core::VolumeId, std::filesystem::path>> roots;
        {
            std::lock_guard lock(mutex);
            roots = desiredRoots;
        }
        for (const auto &[volId, rootPath] : roots) {
            if (volId == 0)
                continue;
            const std::wstring rootW = normalizeRootW(rootPath);
            if (rootW.empty())
                continue;
            const std::wstring openPath = L"\\\\?\\" + rootW;
            HANDLE h = CreateFileW(openPath.c_str(), FILE_LIST_DIRECTORY,
                                   FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                   OPEN_EXISTING,
                                   FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
            if (h == INVALID_HANDLE_VALUE) {
                sink.onWatchError(volId, GetLastError());
                continue;
            }
            const ULONG_PTR slotKey = nextSlotKey++;
            if (!CreateIoCompletionPort(h, iocp, slotKey, 0)) {
                const DWORD err = GetLastError();
                CloseHandle(h);
                sink.onWatchError(volId, err);
                continue;
            }
            auto slot = std::make_unique<WatchSlot>();
            slot->volume = volId;
            slot->rootPath = rootW;
            slot->dirHandle = h;
            if (issueRead(*slot, slotKey)) {
                slots.emplace(slotKey, std::move(slot));
            } else {
                CloseHandle(h);
            }
        }
    }

    void parseBuffer(core::VolumeId volId, const unsigned char *data, DWORD bytes)
    {
        std::vector<core::RawFsEvent> batch;
        const unsigned char *p = data;
        const unsigned char *end = data + bytes;
        std::uint64_t activeRenameCookie = 0;

        while (p + sizeof(FILE_NOTIFY_INFORMATION) - sizeof(WCHAR) <= end) {
            const auto *info = reinterpret_cast<const FILE_NOTIFY_INFORMATION *>(p);
            const std::size_t nameChars = info->FileNameLength / sizeof(WCHAR);
            const unsigned char *nameEnd =
                reinterpret_cast<const unsigned char *>(info->FileName) + info->FileNameLength;
            if (nameEnd > end)
                break;

            core::RawFsEvent ev;
            ev.volume = volId;
            ev.relativePath.assign(reinterpret_cast<const char16_t *>(info->FileName), nameChars);

            switch (info->Action) {
            case FILE_ACTION_ADDED:
                ev.kind = core::RawChangeKind::Added;
                activeRenameCookie = 0;
                break;
            case FILE_ACTION_REMOVED:
                ev.kind = core::RawChangeKind::Removed;
                activeRenameCookie = 0;
                break;
            case FILE_ACTION_MODIFIED:
                ev.kind = core::RawChangeKind::Modified;
                activeRenameCookie = 0;
                break;
            case FILE_ACTION_RENAMED_OLD_NAME:
                ev.kind = core::RawChangeKind::RenamedOld;
                activeRenameCookie = ++renameCookieCounter;
                ev.renameCookie = activeRenameCookie;
                break;
            case FILE_ACTION_RENAMED_NEW_NAME:
                ev.kind = core::RawChangeKind::RenamedNew;
                ev.renameCookie = activeRenameCookie;
                activeRenameCookie = 0;
                break;
            default:
                activeRenameCookie = 0;
                break;
            }
            batch.push_back(std::move(ev));

            if (info->NextEntryOffset == 0)
                break;
            p += info->NextEntryOffset;
        }
        if (!batch.empty())
            sink.onEvents(batch);
    }

    void runLoop()
    {
        HANDLE loopIocp = iocp;
        std::unordered_map<ULONG_PTR, std::unique_ptr<WatchSlot>> slots;
        ULONG_PTR nextSlotKey = 100;

        for (;;) {
            DWORD bytes = 0;
            ULONG_PTR key = 0;
            LPOVERLAPPED ov = nullptr;
            const BOOL ok = GetQueuedCompletionStatus(loopIocp, &bytes, &key, &ov, INFINITE);
            if (!ok && ov == nullptr)
                break;

            if (key == kStopKey) {
                closeAllSlots(slots);
                break;
            }
            if (key == kReconfigureKey) {
                applyDesiredRoots(slots, nextSlotKey);
                continue;
            }

            const auto it = slots.find(key);
            if (it == slots.end())
                continue;
            WatchSlot &slot = *it->second;
            if (!ok) {
                const DWORD err = GetLastError();
                if (err == ERROR_OPERATION_ABORTED)
                    continue;
                if (err == ERROR_NOTIFY_ENUM_DIR) {
                    sink.onOverflow(slot.volume);
                    if (!issueRead(slot, key)) {
                        CloseHandle(slot.dirHandle);
                        slots.erase(it);
                    }
                } else {
                    sink.onWatchError(slot.volume, err);
                    CloseHandle(slot.dirHandle);
                    slots.erase(it);
                }
                continue;
            }

            if (bytes == 0) {
                sink.onOverflow(slot.volume);
                if (!issueRead(slot, key)) {
                    CloseHandle(slot.dirHandle);
                    slots.erase(it);
                }
                continue;
            }

            // Copy buffer locally and re-arm ReadDirectoryChangesW immediately so zero events are
            // lost during parsing.
            std::vector<unsigned char> copy(slot.buffer.data(), slot.buffer.data() + bytes);
            const core::VolumeId volId = slot.volume;
            const bool rearmed = issueRead(slot, key);
            if (!rearmed) {
                CloseHandle(slot.dirHandle);
                slots.erase(it);
            }
            parseBuffer(volId, copy.data(), bytes);
        }
    }
};

DirectoryWatcherWin::DirectoryWatcherWin(core::IChangeSink &sink)
    : d(std::make_unique<Impl>(sink))
{
}

DirectoryWatcherWin::~DirectoryWatcherWin()
{
    stop();
}

void DirectoryWatcherWin::setWatchedVolumes(
    std::span<const std::pair<core::VolumeId, std::filesystem::path>> roots)
{
    std::lock_guard lock(d->mutex);
    d->desiredRoots.assign(roots.begin(), roots.end());
    if (!d->running) {
        if (d->desiredRoots.empty())
            return;
        d->ensureStarted();
    }
    if (d->iocp)
        PostQueuedCompletionStatus(d->iocp, 0, kReconfigureKey, nullptr);
}

void DirectoryWatcherWin::stop()
{
    std::thread toJoin;
    HANDLE iocpToClose = nullptr;
    {
        std::lock_guard lock(d->mutex);
        d->desiredRoots.clear();
        if (!d->running)
            return;
        d->running = false;
        if (d->iocp)
            PostQueuedCompletionStatus(d->iocp, 0, kStopKey, nullptr);
        toJoin = std::move(d->worker);
        iocpToClose = d->iocp;
        d->iocp = nullptr;
    }
    if (toJoin.joinable())
        toJoin.join();
    if (iocpToClose)
        CloseHandle(iocpToClose);
}

} // namespace accio::watch
