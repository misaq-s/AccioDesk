#include "accio/platform/FileOps.h"

#include "FileOps_p.h"

#include <windows.h>

#include <ShlObj.h>
#include <shellapi.h>
#include <sherrors.h>

#include <atomic>
#include <new>
#include <string>
#include <vector>

namespace accio::platform {

namespace detail {

namespace {

// Balances CoInitializeEx on destruction, but only when this call really initialised COM.
class ComApartment {
public:
    ComApartment()
    {
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        // RPC_E_CHANGED_MODE: COM already runs in another mode on this thread; go on without it.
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
    ~ComPtr() { reset(); }
    ComPtr(const ComPtr &) = delete;
    ComPtr &operator=(const ComPtr &) = delete;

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

struct AdviseGuard {
    IFileOperation *op = nullptr;
    DWORD cookie = 0;

    AdviseGuard(IFileOperation *operation, DWORD adviseCookie)
        : op(operation)
        , cookie(adviseCookie)
    {
    }
    AdviseGuard(const AdviseGuard &) = delete;
    AdviseGuard &operator=(const AdviseGuard &) = delete;
    ~AdviseGuard()
    {
        if (op != nullptr)
            op->Unadvise(cookie);
    }
};

// Guards Recycle Bin operations against silent fallback to permanent deletion and records
// the per-item PostDeleteItem status and recycled-item receipt.
class RecycleGuardSink final : public IFileOperationProgressSink {
public:
    explicit RecycleGuardSink(bool guardRecycle)
        : m_guardRecycle(guardRecycle)
    {
    }

    bool refusedPermanent() const { return m_refusedPermanent; }
    bool recycledItemCreated() const { return m_recycledItemCreated; }
    HRESULT postHr() const { return m_postHr; }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppvObject) override
    {
        if (ppvObject == nullptr)
            return E_POINTER;
        *ppvObject = nullptr;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_IFileOperationProgressSink)) {
            *ppvObject = static_cast<IFileOperationProgressSink *>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override
    {
        return m_refs.fetch_add(1, std::memory_order_relaxed) + 1;
    }

    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG remaining = m_refs.fetch_sub(1, std::memory_order_acq_rel) - 1;
        if (remaining == 0)
            delete this;
        return remaining;
    }

    HRESULT STDMETHODCALLTYPE StartOperations() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE FinishOperations(HRESULT) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PreRenameItem(DWORD, IShellItem *, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PostRenameItem(DWORD, IShellItem *, LPCWSTR, HRESULT, IShellItem *) override
    {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE PreMoveItem(DWORD, IShellItem *, IShellItem *, LPCWSTR) override
    {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE PostMoveItem(DWORD,
                                           IShellItem *,
                                           IShellItem *,
                                           LPCWSTR,
                                           HRESULT,
                                           IShellItem *) override
    {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE PreCopyItem(DWORD, IShellItem *, IShellItem *, LPCWSTR) override
    {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE PostCopyItem(DWORD,
                                           IShellItem *,
                                           IShellItem *,
                                           LPCWSTR,
                                           HRESULT,
                                           IShellItem *) override
    {
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE PreDeleteItem(DWORD dwFlags, IShellItem *) override
    {
        if (m_guardRecycle && (dwFlags & TSF_DELETE_RECYCLE_IF_POSSIBLE) == 0) {
            m_refusedPermanent = true;
            return COPYENGINE_E_USER_CANCELLED;
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE PostDeleteItem(DWORD,
                                             IShellItem *,
                                             HRESULT hrDelete,
                                             IShellItem *psiNewlyCreated) override
    {
        m_postHr = hrDelete;
        m_recycledItemCreated = (psiNewlyCreated != nullptr);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE PreNewItem(DWORD, IShellItem *, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PostNewItem(DWORD,
                                          IShellItem *,
                                          LPCWSTR,
                                          LPCWSTR,
                                          DWORD,
                                          HRESULT,
                                          IShellItem *) override
    {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE UpdateProgress(UINT, UINT) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE ResetTimer() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PauseTimer() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE ResumeTimer() override { return S_OK; }

private:
    ~RecycleGuardSink() = default;

    std::atomic<ULONG> m_refs{1};
    bool m_guardRecycle = false;
    bool m_refusedPermanent = false;
    bool m_recycledItemCreated = false;
    HRESULT m_postHr = S_OK;
};

std::wstring nativePath(const std::filesystem::path &file)
{
    std::filesystem::path p = file;
    return p.make_preferred().native();
}

std::wstring volumeRootForPath(const std::wstring &path, const std::filesystem::path &original)
{
    constexpr std::size_t kMinBufSize = MAX_PATH;
    const std::size_t bufSize = path.size() + 2 > kMinBufSize ? path.size() + 2 : kMinBufSize;
    std::vector<wchar_t> buffer(bufSize, L'\0');
    if (GetVolumePathNameW(path.c_str(), buffer.data(), static_cast<DWORD>(buffer.size())))
        return std::wstring(buffer.data());
    return original.root_path().native();
}

bool hasRecycleBinForPath(const std::wstring &path, const std::filesystem::path &original)
{
    const std::wstring root = volumeRootForPath(path, original);
    if (root.empty())
        return false;

    const UINT driveType = GetDriveTypeW(root.c_str());
    if (driveType == DRIVE_REMOTE || driveType == DRIVE_CDROM || driveType == DRIVE_RAMDISK
        || driveType == DRIVE_UNKNOWN || driveType == DRIVE_NO_ROOT_DIR) {
        return false;
    }

    SHQUERYRBINFO qrb{};
    qrb.cbSize = sizeof(qrb);
    const HRESULT hr = SHQueryRecycleBinW(root.c_str(), &qrb);
    return SUCCEEDED(hr);
}

std::uint32_t win32FromHResult(HRESULT hr)
{
    if (SUCCEEDED(hr))
        return 0;
    if (HRESULT_FACILITY(hr) == FACILITY_WIN32)
        return static_cast<std::uint32_t>(HRESULT_CODE(hr));
    return static_cast<std::uint32_t>(hr);
}

DeleteStatus classifyFailure(HRESULT hr)
{
    if (hr == COPYENGINE_E_RECYCLE_SIZE_TOO_BIG)
        return DeleteStatus::TooBigForRecycleBin;
    if (hr == COPYENGINE_E_RECYCLE_BIN_NOT_FOUND || hr == COPYENGINE_E_RECYCLE_FORCE_NUKE
        || hr == COPYENGINE_E_RECYCLE_PATH_TOO_LONG) {
        return DeleteStatus::NoRecycleBin;
    }
    if (hr == COPYENGINE_E_SHARING_VIOLATION_SRC || hr == HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION)
        || hr == HRESULT_FROM_WIN32(ERROR_LOCK_VIOLATION)) {
        return DeleteStatus::InUse;
    }
    if (hr == E_ACCESSDENIED || hr == COPYENGINE_E_ACCESS_DENIED_SRC
        || hr == COPYENGINE_E_ACCESSDENIED_READONLY) {
        return DeleteStatus::AccessDenied;
    }
    if (hr == COPYENGINE_E_PATH_NOT_FOUND_SRC || hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)
        || hr == HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND)) {
        return DeleteStatus::NotFound;
    }
    if (hr == COPYENGINE_E_USER_CANCELLED)
        return DeleteStatus::Cancelled;
    return DeleteStatus::Failed;
}

DeleteProbe realProbe(const std::filesystem::path &file)
{
    const std::wstring path = nativePath(file);
    const DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES)
        return {};

    DeleteProbe probe{};
    probe.exists = true;
    probe.isDirectory = (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
    constexpr DWORD kCloudAttrs =
        FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_OPEN | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS;
    probe.isCloudPlaceholder = (attrs & kCloudAttrs) != 0;
    probe.hasRecycleBin = hasRecycleBinForPath(path, file);
    return probe;
}

DeleteItemResult realDelete(const std::filesystem::path &file, DeleteMode mode)
{
    const std::wstring path = nativePath(file);
    const DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES)
        return {DeleteStatus::NotFound, static_cast<std::uint32_t>(GetLastError())};
    if ((attrs & FILE_ATTRIBUTE_DIRECTORY) != 0)
        return {DeleteStatus::IsDirectory, 0};

    const ComApartment com;
    if (!com.ready())
        return {DeleteStatus::Failed, 0};

    if (mode == DeleteMode::RecycleBin && !hasRecycleBinForPath(path, file))
        return {DeleteStatus::NoRecycleBin, 0};

    ComPtr<IFileOperation> op;
    HRESULT hr = CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_PPV_ARGS(op.put()));
    if (FAILED(hr))
        return mapDeleteHResult(hr, S_OK, false, false, mode);

    DWORD flags = FOF_SILENT | FOF_NOERRORUI | FOF_NOCONFIRMATION | FOFX_EARLYFAILURE;
    if (mode == DeleteMode::RecycleBin)
        flags |= FOFX_RECYCLEONDELETE | FOF_ALLOWUNDO;

    hr = op->SetOperationFlags(flags);
    if (FAILED(hr))
        return mapDeleteHResult(hr, S_OK, false, false, mode);

    ComPtr<IShellItem> item;
    hr = SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(item.put()));
    if (FAILED(hr))
        return mapDeleteHResult(hr, S_OK, false, false, mode);

    ComPtr<RecycleGuardSink> sink;
    sink.reset(new (std::nothrow) RecycleGuardSink(mode == DeleteMode::RecycleBin));
    if (!sink)
        return {DeleteStatus::Failed, static_cast<std::uint32_t>(ERROR_OUTOFMEMORY)};

    DWORD cookie = 0;
    hr = op->Advise(sink.get(), &cookie);
    if (FAILED(hr))
        return mapDeleteHResult(hr, S_OK, false, false, mode);
    const AdviseGuard adviseGuard(op.get(), cookie);

    hr = op->DeleteItem(item.get(), nullptr);
    if (FAILED(hr))
        return mapDeleteHResult(hr, S_OK, false, false, mode);

    hr = op->PerformOperations();

    BOOL aborted = FALSE;
    if (FAILED(op->GetAnyOperationsAborted(&aborted)))
        aborted = FALSE;
    if (!sink->refusedPermanent() && aborted != FALSE && SUCCEEDED(hr) && SUCCEEDED(sink->postHr()))
        hr = COPYENGINE_E_USER_CANCELLED;

    return mapDeleteHResult(hr, sink->postHr(), sink->refusedPermanent(),
                            sink->recycledItemCreated(), mode);
}

FileOpsBackend &currentBackend()
{
    static FileOpsBackend backend{&realProbe, &realDelete};
    return backend;
}

} // namespace

FileOpsBackend setFileOpsBackend(FileOpsBackend backend)
{
    const FileOpsBackend previous = currentBackend();
    currentBackend() = backend;
    return previous;
}

DeleteItemResult mapDeleteHResult(long hr,
                                  long postHr,
                                  bool refusedPermanent,
                                  bool recycledItemCreated,
                                  DeleteMode mode)
{
    const auto opHr = static_cast<HRESULT>(hr);
    const auto itemHr = static_cast<HRESULT>(postHr);

    if (refusedPermanent)
        return {DeleteStatus::NoRecycleBin, 0};

    if (FAILED(itemHr))
        return {classifyFailure(itemHr), win32FromHResult(itemHr)};

    if (FAILED(opHr))
        return {classifyFailure(opHr), win32FromHResult(opHr)};

    if (mode == DeleteMode::RecycleBin && !recycledItemCreated)
        return {DeleteStatus::NoRecycleBin, 0};

    return {DeleteStatus::Ok, 0};
}

} // namespace detail

DeleteProbe probeFileForDelete(const std::filesystem::path &file)
{
    try {
        return detail::currentBackend().probeFile(file);
    } catch (...) {
        return {};
    }
}

DeleteItemResult deleteFile(const std::filesystem::path &file, DeleteMode mode)
{
    try {
        return detail::currentBackend().deleteFile(file, mode);
    } catch (...) {
        return {DeleteStatus::Failed, 0};
    }
}

} // namespace accio::platform
