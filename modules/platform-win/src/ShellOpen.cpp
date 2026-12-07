#include "accio/platform/ShellOpen.h"

#include "ShellOpen_p.h"

#include <windows.h>

#include <ShlObj.h>
#include <shellapi.h>

#include <string>

namespace accio::platform {

namespace detail {

namespace {

std::uint32_t lastErrorOrGeneric()
{
    const DWORD e = GetLastError();
    return e != 0 ? e : ERROR_GEN_FAILURE;
}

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

struct PidlHolder {
    PIDLIST_ABSOLUTE value = nullptr;
    PidlHolder() = default;
    PidlHolder(const PidlHolder &) = delete;
    PidlHolder &operator=(const PidlHolder &) = delete;
    ~PidlHolder() { CoTaskMemFree(value); }
};

std::wstring nativePath(const std::filesystem::path &file)
{
    std::filesystem::path p = file;
    return p.make_preferred().native();
}

std::uint32_t realOpen(const std::filesystem::path &file)
{
    // The verb is fixed to "open"; no parameters, no command line, no cmd.exe.
    const std::wstring path = nativePath(file);
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof(info);
    info.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    info.lpVerb = L"open";
    info.lpFile = path.c_str();
    info.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&info))
        return lastErrorOrGeneric();
    return 0;
}

std::uint32_t realShow(const std::filesystem::path &file)
{
    const ComApartment com;
    if (!com.ready())
        return ERROR_GEN_FAILURE;

    const std::wstring path = nativePath(file);
    PidlHolder pidl;
    if (FAILED(SHParseDisplayName(path.c_str(), nullptr, &pidl.value, 0, nullptr)) || pidl.value == nullptr)
        return ERROR_GEN_FAILURE;
    if (FAILED(SHOpenFolderAndSelectItems(pidl.value, 0, nullptr, 0)))
        return ERROR_GEN_FAILURE;
    return 0;
}

ShellBackend &currentBackend()
{
    static ShellBackend backend{&realOpen, &realShow};
    return backend;
}

} // namespace

ShellBackend setShellBackend(ShellBackend backend)
{
    const ShellBackend previous = currentBackend();
    currentBackend() = backend;
    return previous;
}

OpenResult runOpen(const std::filesystem::path &file)
{
    if (GetFileAttributesW(file.c_str()) == INVALID_FILE_ATTRIBUTES)
        return OpenResult::NotFound;
    const std::uint32_t error = currentBackend().openFile(file);
    if (error == 0)
        return OpenResult::Ok;
    if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
        return OpenResult::NotFound;
    if (error == ERROR_NO_ASSOCIATION)
        return OpenResult::NoAssociation;
    return OpenResult::Failed;
}

OpenResult runShow(const std::filesystem::path &file)
{
    if (GetFileAttributesW(file.c_str()) == INVALID_FILE_ATTRIBUTES)
        return OpenResult::NotFound;
    return currentBackend().showFile(file) == 0 ? OpenResult::Ok : OpenResult::Failed;
}

} // namespace detail

OpenResult openWithDefaultApp(const std::filesystem::path &file)
{
    try {
        return detail::runOpen(file);
    } catch (...) {
        return OpenResult::Failed;
    }
}

OpenResult showInFolder(const std::filesystem::path &file)
{
    try {
        return detail::runShow(file);
    } catch (...) {
        return OpenResult::Failed;
    }
}

} // namespace accio::platform
