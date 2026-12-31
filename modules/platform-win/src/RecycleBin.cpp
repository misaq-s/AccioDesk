#include "accio/platform/RecycleBin.h"

#include "RecycleBin_p.h"

#include <windows.h>

#include <ShlObj.h>
#include <propkey.h>
#include <shellapi.h>
#include <sherrors.h>
#include <shlguid.h>

#include <algorithm>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace accio::platform {

namespace detail {

namespace {

constexpr std::uint64_t kFileTimeTicksPerMs = 10000ULL;
constexpr std::uint64_t kUnixEpochDiffMs = 11644473600000ULL;

constexpr PROPERTYKEY kPkeyDisplacedFrom = {PSGUID_DISPLACED, PID_DISPLACED_FROM};
constexpr PROPERTYKEY kPkeyDisplacedDate = {PSGUID_DISPLACED, PID_DISPLACED_DATE};
constexpr PROPERTYKEY kPkeySize = INIT_PKEY_Size;

class ComApartment {
public:
    ComApartment()
    {
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        m_ready = SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE;
        m_owns = (hr == S_OK || hr == S_FALSE);
    }
    ComApartment(const ComApartment &) = delete;
    ComApartment &operator=(const ComApartment &) = delete;
    ~ComApartment()
    {
        if (m_owns)
            CoUninitialize();
    }
    bool ready() const { return m_ready; }

private:
    bool m_ready = false;
    bool m_owns = false;
};

template <typename T>
class ComPtr {
public:
    ComPtr() = default;
    ComPtr(const ComPtr &) = delete;
    ComPtr &operator=(const ComPtr &) = delete;
    ComPtr(ComPtr &&other) noexcept : m_ptr(other.m_ptr) { other.m_ptr = nullptr; }
    ComPtr &operator=(ComPtr &&other) noexcept
    {
        if (this != &other) {
            reset();
            m_ptr = other.m_ptr;
            other.m_ptr = nullptr;
        }
        return *this;
    }
    ~ComPtr() { reset(); }

    T *get() const { return m_ptr; }
    T **put()
    {
        reset();
        return &m_ptr;
    }
    T *operator->() const { return m_ptr; }
    explicit operator bool() const { return m_ptr != nullptr; }

    void reset(T *ptr = nullptr)
    {
        if (m_ptr != nullptr)
            m_ptr->Release();
        m_ptr = ptr;
    }

private:
    T *m_ptr = nullptr;
};

struct CoTaskMemGuard {
    PWSTR ptr = nullptr;
    explicit CoTaskMemGuard(PWSTR p = nullptr) : ptr(p) {}
    CoTaskMemGuard(const CoTaskMemGuard &) = delete;
    CoTaskMemGuard &operator=(const CoTaskMemGuard &) = delete;
    ~CoTaskMemGuard()
    {
        if (ptr != nullptr)
            CoTaskMemFree(ptr);
    }
};

struct MenuGuard {
    HMENU handle = nullptr;
    explicit MenuGuard(HMENU h = nullptr) : handle(h) {}
    MenuGuard(const MenuGuard &) = delete;
    MenuGuard &operator=(const MenuGuard &) = delete;
    ~MenuGuard()
    {
        if (handle != nullptr)
            DestroyMenu(handle);
    }
};

std::u16string toU16(const wchar_t *text)
{
    if (text == nullptr)
        return {};
    return std::u16string(reinterpret_cast<const char16_t *>(text));
}

std::u16string normalizeKey(const std::u16string &path)
{
    if (path.empty())
        return {};
    const auto *src = reinterpret_cast<const wchar_t *>(path.data());
    const int srcLen = static_cast<int>(path.size());
    const int needed = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, src, srcLen, nullptr, 0,
                                     nullptr, nullptr, 0);
    if (needed <= 0)
        return path;
    std::wstring lowered(static_cast<std::size_t>(needed), L'\0');
    const int written = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, src, srcLen,
                                      lowered.data(), needed, nullptr, nullptr, 0);
    if (written <= 0)
        return path;
    return std::u16string(reinterpret_cast<const char16_t *>(lowered.data()),
                          static_cast<std::size_t>(written));
}

std::u16string readDisplayName(IShellItem *item, SIGDN sigdn)
{
    if (item == nullptr)
        return {};
    CoTaskMemGuard raw;
    if (FAILED(item->GetDisplayName(sigdn, &raw.ptr)) || raw.ptr == nullptr)
        return {};
    return toU16(raw.ptr);
}

std::u16string readDisplacedFrom(IShellItem2 *item2)
{
    if (item2 == nullptr)
        return {};
    CoTaskMemGuard raw;
    if (FAILED(item2->GetString(kPkeyDisplacedFrom, &raw.ptr)) || raw.ptr == nullptr)
        return {};
    return toU16(raw.ptr);
}

std::uint32_t win32FromHResult(HRESULT hr)
{
    if (HRESULT_FACILITY(hr) == FACILITY_WIN32)
        return static_cast<std::uint32_t>(HRESULT_CODE(hr));
    return static_cast<std::uint32_t>(hr);
}

bool isCancelled(const std::atomic_bool *cancel)
{
    return cancel != nullptr && cancel->load(std::memory_order_relaxed);
}

bool fileOrFolderExists(const std::u16string &path)
{
    if (path.empty())
        return false;
    const DWORD attrs = GetFileAttributesW(reinterpret_cast<const wchar_t *>(path.c_str()));
    return attrs != INVALID_FILE_ATTRIBUTES;
}

std::unordered_map<std::u16string, ComPtr<IShellItem>> collectMatchingShellItems(
    const std::vector<std::u16string> &binPaths,
    const std::atomic_bool *cancel,
    bool *enumeratedOk)
{
    std::unordered_map<std::u16string, ComPtr<IShellItem>> found;
    if (enumeratedOk != nullptr)
        *enumeratedOk = false;

    std::unordered_set<std::u16string> wanted;
    wanted.reserve(binPaths.size());
    for (const std::u16string &p : binPaths) {
        if (!p.empty())
            wanted.insert(normalizeKey(p));
    }
    if (wanted.empty()) {
        if (enumeratedOk != nullptr)
            *enumeratedOk = true;
        return found;
    }

    ComPtr<IShellItem> rbFolder;
    if (FAILED(SHGetKnownFolderItem(FOLDERID_RecycleBinFolder, KF_FLAG_DEFAULT, nullptr,
                                    IID_PPV_ARGS(rbFolder.put())))) {
        return found;
    }
    ComPtr<IEnumShellItems> enumItems;
    if (FAILED(rbFolder->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(enumItems.put()))))
        return found;

    if (enumeratedOk != nullptr)
        *enumeratedOk = true;

    for (;;) {
        if (isCancelled(cancel) || found.size() == wanted.size())
            break;
        ComPtr<IShellItem> item;
        ULONG fetched = 0;
        const HRESULT hr = enumItems->Next(1, item.put(), &fetched);
        if (hr != S_OK || fetched == 0 || !item)
            break;
        const std::u16string key = normalizeKey(readDisplayName(item.get(), SIGDN_DESKTOPABSOLUTEPARSING));
        if (!key.empty() && wanted.contains(key))
            found.emplace(key, std::move(item));
    }
    return found;
}

RecycleBinStatus realDeleteShellItemPermanently(IShellItem *item, std::uint32_t *win32Error)
{
    if (item == nullptr)
        return RecycleBinStatus::NotFound;

    ComPtr<IFileOperation> op;
    HRESULT hr = CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(op.put()));
    if (FAILED(hr))
        return mapRecycleBinHResult(hr, win32Error);

    // Explicitly NO FOFX_RECYCLEONDELETE: deletes both $R data and $I metadata cleanly.
    hr = op->SetOperationFlags(FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI | FOFX_EARLYFAILURE);
    if (FAILED(hr))
        return mapRecycleBinHResult(hr, win32Error);

    hr = op->DeleteItem(item, nullptr);
    if (FAILED(hr))
        return mapRecycleBinHResult(hr, win32Error);

    hr = op->PerformOperations();
    if (FAILED(hr))
        return mapRecycleBinHResult(hr, win32Error);

    BOOL anyAborted = FALSE;
    if (SUCCEEDED(op->GetAnyOperationsAborted(&anyAborted)) && anyAborted)
        return RecycleBinStatus::Cancelled;
    return RecycleBinStatus::Ok;
}

RecycleBinStatus realRestoreShellItem(IShellItem *item, std::uint32_t *win32Error)
{
    if (item == nullptr)
        return RecycleBinStatus::NotFound;

    ComPtr<IShellItem2> item2;
    if (SUCCEEDED(item->QueryInterface(IID_PPV_ARGS(item2.put())))) {
        const std::u16string originalFolder = readDisplacedFrom(item2.get());
        const std::u16string name = readDisplayName(item, SIGDN_NORMALDISPLAY);
        const std::u16string originalPath = joinOriginalPath(originalFolder, name);
        if (!originalPath.empty() && fileOrFolderExists(originalPath))
            return RecycleBinStatus::DestExists;
    }

    ComPtr<IContextMenu> ctxMenu;
    HRESULT hr = item->BindToHandler(nullptr, BHID_SFUIObject, IID_PPV_ARGS(ctxMenu.put()));
    if (FAILED(hr))
        return mapRecycleBinHResult(hr, win32Error);

    MenuGuard menu(CreatePopupMenu());
    if (menu.handle == nullptr)
        return RecycleBinStatus::Failed;

    hr = ctxMenu->QueryContextMenu(menu.handle, 0, 1, 0x7FFF, CMF_NORMAL);
    if (FAILED(hr))
        return mapRecycleBinHResult(hr, win32Error);

    CMINVOKECOMMANDINFOEX ici{};
    ici.cbSize = sizeof(ici);
    ici.fMask = CMIC_MASK_UNICODE | CMIC_MASK_FLAG_NO_UI;
    ici.lpVerb = "undelete";
    ici.lpVerbW = L"undelete";
    ici.nShow = SW_HIDE;

    hr = ctxMenu->InvokeCommand(reinterpret_cast<LPCMINVOKECOMMANDINFO>(&ici));
    return mapRecycleBinHResult(hr, win32Error);
}

RecycleBinSummary realQueryRecycleBin(const std::filesystem::path &rootOrEmpty)
{
    SHQUERYRBINFO info{};
    info.cbSize = sizeof(info);
    const LPCWSTR root = rootOrEmpty.empty() ? nullptr : rootOrEmpty.c_str();
    const HRESULT hr = SHQueryRecycleBinW(root, &info);
    if (FAILED(hr))
        return RecycleBinSummary{};
    return RecycleBinSummary{
        static_cast<std::int64_t>(info.i64NumItems),
        static_cast<std::int64_t>(info.i64Size),
        true,
    };
}

std::vector<RecycleBinItem> realListRecycleBinItems(const std::atomic_bool *cancel, bool *ok)
{
    std::vector<RecycleBinItem> items;
    if (ok != nullptr)
        *ok = false;

    ComApartment com;
    if (!com.ready())
        return items;

    ComPtr<IShellItem> rbFolder;
    if (FAILED(SHGetKnownFolderItem(FOLDERID_RecycleBinFolder, KF_FLAG_DEFAULT, nullptr,
                                    IID_PPV_ARGS(rbFolder.put())))) {
        return items;
    }

    ComPtr<IEnumShellItems> enumItems;
    if (FAILED(rbFolder->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(enumItems.put()))))
        return items;

    bool completed = true;
    for (;;) {
        if (isCancelled(cancel)) {
            completed = false;
            break;
        }
        ComPtr<IShellItem> shellItem;
        ULONG fetched = 0;
        const HRESULT hr = enumItems->Next(1, shellItem.put(), &fetched);
        if (hr != S_OK || fetched == 0 || !shellItem)
            break;

        RecycleBinItem entry;
        entry.binPath = readDisplayName(shellItem.get(), SIGDN_DESKTOPABSOLUTEPARSING);
        if (entry.binPath.empty())
            continue;
        entry.name = readDisplayName(shellItem.get(), SIGDN_NORMALDISPLAY);

        SFGAOF attrs = 0;
        if (SUCCEEDED(shellItem->GetAttributes(SFGAO_FOLDER, &attrs)))
            entry.isFolder = (attrs & SFGAO_FOLDER) != 0;

        ComPtr<IShellItem2> item2;
        if (SUCCEEDED(shellItem->QueryInterface(IID_PPV_ARGS(item2.put())))) {
            entry.originalFolder = readDisplacedFrom(item2.get());
            entry.originalPath = joinOriginalPath(entry.originalFolder, entry.name);

            ULONGLONG sz = 0;
            if (SUCCEEDED(item2->GetUInt64(kPkeySize, &sz)))
                entry.sizeBytes = static_cast<std::int64_t>(sz);

            FILETIME ft{};
            if (SUCCEEDED(item2->GetFileTime(kPkeyDisplacedDate, &ft)))
                entry.deletedUtcMs = fileTimeToUnixMs(ft.dwLowDateTime, ft.dwHighDateTime);
        }

        items.push_back(std::move(entry));
    }

    if (ok != nullptr)
        *ok = completed;
    return items;
}

RecycleBinBatchResult realRestoreRecycleBinItems(
    const std::vector<std::u16string> &binPaths,
    const std::function<void(int processed, int total)> &onProgress,
    const std::atomic_bool *cancel)
{
    RecycleBinBatchResult result;
    const int total = static_cast<int>(binPaths.size());
    result.items.reserve(binPaths.size());
    if (total == 0)
        return result;

    ComApartment com;
    if (!com.ready()) {
        for (const std::u16string &p : binPaths)
            result.items.push_back(RecycleBinItemResult{p, RecycleBinStatus::Failed, 0});
        return result;
    }

    bool enumOk = false;
    auto matched = collectMatchingShellItems(binPaths, cancel, &enumOk);
    if (isCancelled(cancel)) {
        result.cancelled = true;
        return result;
    }

    int processed = 0;
    for (const std::u16string &binPath : binPaths) {
        if (isCancelled(cancel)) {
            result.cancelled = true;
            break;
        }
        RecycleBinItemResult itemRes;
        itemRes.binPath = binPath;
        if (!enumOk) {
            itemRes.status = RecycleBinStatus::Failed;
        } else {
            const auto it = matched.find(normalizeKey(binPath));
            if (it == matched.end()) {
                itemRes.status = RecycleBinStatus::NotFound;
            } else {
                itemRes.status = realRestoreShellItem(it->second.get(), &itemRes.win32Error);
            }
        }
        result.items.push_back(std::move(itemRes));
        ++processed;
        if (onProgress)
            onProgress(processed, total);
    }
    return result;
}

RecycleBinBatchResult realDeleteRecycleBinItemsPermanently(
    const std::vector<std::u16string> &binPaths,
    const std::function<void(int processed, int total)> &onProgress,
    const std::atomic_bool *cancel)
{
    RecycleBinBatchResult result;
    const int total = static_cast<int>(binPaths.size());
    result.items.reserve(binPaths.size());
    if (total == 0)
        return result;

    ComApartment com;
    if (!com.ready()) {
        for (const std::u16string &p : binPaths)
            result.items.push_back(RecycleBinItemResult{p, RecycleBinStatus::Failed, 0});
        return result;
    }

    bool enumOk = false;
    auto matched = collectMatchingShellItems(binPaths, cancel, &enumOk);
    if (isCancelled(cancel)) {
        result.cancelled = true;
        return result;
    }

    int processed = 0;
    for (const std::u16string &binPath : binPaths) {
        if (isCancelled(cancel)) {
            result.cancelled = true;
            break;
        }
        RecycleBinItemResult itemRes;
        itemRes.binPath = binPath;
        if (!enumOk) {
            itemRes.status = RecycleBinStatus::Failed;
        } else {
            const auto it = matched.find(normalizeKey(binPath));
            if (it == matched.end()) {
                itemRes.status = RecycleBinStatus::NotFound;
            } else {
                itemRes.status =
                    realDeleteShellItemPermanently(it->second.get(), &itemRes.win32Error);
            }
        }
        result.items.push_back(std::move(itemRes));
        ++processed;
        if (onProgress)
            onProgress(processed, total);
    }
    return result;
}

RecycleBinStatus realEmptyRecycleBin(const std::filesystem::path &rootOrEmpty,
                                     std::uint32_t *win32Error)
{
    const LPCWSTR root = rootOrEmpty.empty() ? nullptr : rootOrEmpty.c_str();
    const HRESULT hr =
        SHEmptyRecycleBinW(nullptr, root, SHERB_NOCONFIRMATION | SHERB_NOPROGRESSUI | SHERB_NOSOUND);
    if (SUCCEEDED(hr))
        return RecycleBinStatus::Ok;
    // Windows returns E_UNEXPECTED when the Recycle Bin is already empty.
    if (hr == E_UNEXPECTED) {
        const RecycleBinSummary summary = realQueryRecycleBin(rootOrEmpty);
        if (summary.ok && summary.itemCount == 0)
            return RecycleBinStatus::Ok;
    }
    return mapRecycleBinHResult(hr, win32Error);
}

RecycleBinBackend g_backend{
    &realQueryRecycleBin,
    &realListRecycleBinItems,
    &realRestoreRecycleBinItems,
    &realDeleteRecycleBinItemsPermanently,
    &realEmptyRecycleBin,
};

} // namespace

RecycleBinBackend setRecycleBinBackend(RecycleBinBackend backend)
{
    const RecycleBinBackend previous = g_backend;
    g_backend = backend;
    return previous;
}

std::int64_t fileTimeToUnixMs(std::uint32_t lowDateTime, std::uint32_t highDateTime)
{
    const std::uint64_t ticks =
        (static_cast<std::uint64_t>(highDateTime) << 32) | static_cast<std::uint64_t>(lowDateTime);
    if (ticks == 0)
        return 0;
    const std::uint64_t msSince1601 = ticks / kFileTimeTicksPerMs;
    if (msSince1601 <= kUnixEpochDiffMs)
        return 0;
    return static_cast<std::int64_t>(msSince1601 - kUnixEpochDiffMs);
}

std::u16string joinOriginalPath(const std::u16string &folder, const std::u16string &name)
{
    if (folder.empty())
        return {};
    if (name.empty())
        return folder;
    if (folder.back() == u'\\' || folder.back() == u'/')
        return folder + name;
    return folder + u'\\' + name;
}

RecycleBinStatus mapRecycleBinHResult(long hrLong, std::uint32_t *win32Error)
{
    const HRESULT hr = static_cast<HRESULT>(hrLong);
    if (win32Error != nullptr)
        *win32Error = 0;
    if (SUCCEEDED(hr))
        return RecycleBinStatus::Ok;

    if (win32Error != nullptr)
        *win32Error = win32FromHResult(hr);

    switch (hr) {
    case COPYENGINE_E_USER_CANCELLED:
    case HRESULT_FROM_WIN32(ERROR_CANCELLED):
        return RecycleBinStatus::Cancelled;
    case E_ACCESSDENIED:
    case COPYENGINE_E_ACCESS_DENIED_SRC:
    case COPYENGINE_E_ACCESS_DENIED_DEST:
    case COPYENGINE_E_ACCESSDENIED_READONLY:
        return RecycleBinStatus::AccessDenied;
    case COPYENGINE_E_SHARING_VIOLATION_SRC:
    case COPYENGINE_E_SHARING_VIOLATION_DEST:
    case HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION):
    case HRESULT_FROM_WIN32(ERROR_LOCK_VIOLATION):
        return RecycleBinStatus::InUse;
    case COPYENGINE_E_PATH_NOT_FOUND_SRC:
    case HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND):
    case HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND):
        return RecycleBinStatus::NotFound;
    case COPYENGINE_E_ALREADY_EXISTS_NORMAL:
    case COPYENGINE_E_ALREADY_EXISTS_READONLY:
    case COPYENGINE_E_ALREADY_EXISTS_SYSTEM:
    case COPYENGINE_E_ALREADY_EXISTS_FOLDER:
    case HRESULT_FROM_WIN32(ERROR_FILE_EXISTS):
    case HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS):
        return RecycleBinStatus::DestExists;
    default:
        return RecycleBinStatus::Failed;
    }
}

} // namespace detail

RecycleBinSummary queryRecycleBin(const std::filesystem::path &rootOrEmpty)
{
    try {
        return detail::g_backend.query ? detail::g_backend.query(rootOrEmpty) : RecycleBinSummary{};
    } catch (...) {
        return RecycleBinSummary{};
    }
}

std::vector<RecycleBinItem> listRecycleBinItems(const std::atomic_bool *cancel, bool *ok)
{
    try {
        if (detail::g_backend.list)
            return detail::g_backend.list(cancel, ok);
    } catch (...) {
    }
    if (ok != nullptr)
        *ok = false;
    return {};
}

RecycleBinBatchResult restoreRecycleBinItems(
    const std::vector<std::u16string> &binPaths,
    const std::function<void(int processed, int total)> &onProgress,
    const std::atomic_bool *cancel)
{
    try {
        if (detail::g_backend.restore)
            return detail::g_backend.restore(binPaths, onProgress, cancel);
    } catch (...) {
    }
    return RecycleBinBatchResult{};
}

RecycleBinBatchResult deleteRecycleBinItemsPermanently(
    const std::vector<std::u16string> &binPaths,
    const std::function<void(int processed, int total)> &onProgress,
    const std::atomic_bool *cancel)
{
    try {
        if (detail::g_backend.deletePermanently)
            return detail::g_backend.deletePermanently(binPaths, onProgress, cancel);
    } catch (...) {
    }
    return RecycleBinBatchResult{};
}

RecycleBinStatus emptyRecycleBin(const std::filesystem::path &rootOrEmpty,
                                 std::uint32_t *win32Error)
{
    try {
        if (detail::g_backend.empty)
            return detail::g_backend.empty(rootOrEmpty, win32Error);
    } catch (...) {
    }
    return RecycleBinStatus::Failed;
}

} // namespace accio::platform
