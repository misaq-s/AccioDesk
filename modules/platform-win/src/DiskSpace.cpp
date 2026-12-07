#include "accio/platform/DiskSpace.h"

#include <windows.h>

#include <string>

namespace accio::platform {

namespace {

// While alive, a drive that is not ready raises no system dialog.
class NoCriticalErrorDialog {
public:
    NoCriticalErrorDialog() { m_ok = SetThreadErrorMode(SEM_FAILCRITICALERRORS, &m_old) != FALSE; }
    NoCriticalErrorDialog(const NoCriticalErrorDialog &) = delete;
    NoCriticalErrorDialog &operator=(const NoCriticalErrorDialog &) = delete;
    ~NoCriticalErrorDialog()
    {
        if (m_ok)
            SetThreadErrorMode(m_old, nullptr);
    }

private:
    DWORD m_old = 0;
    bool m_ok = false;
};

bool askVolume(const std::wstring &text, DiskSpace &out)
{
    ULARGE_INTEGER freeForUser{};
    ULARGE_INTEGER total{};
    if (!GetDiskFreeSpaceExW(text.c_str(), &freeForUser, &total, nullptr))
        return false;
    out.freeBytes = freeForUser.QuadPart;
    out.totalBytes = total.QuadPart;
    return true;
}

bool isSeparator(wchar_t c)
{
    return c == L'\\' || c == L'/';
}

} // namespace

std::optional<DiskSpace> diskSpaceFor(const std::filesystem::path &path)
{
    try {
        if (path.empty() || !path.is_absolute())
            return std::nullopt;

        std::wstring text = path.native();
        const NoCriticalErrorDialog guard;
        DiskSpace result;
        for (;;) {
            if (askVolume(text, result))
                return result;
            // Try the parent; a drive root ("X:\") has none, so we give up there.
            while (text.size() > 3 && isSeparator(text.back()))
                text.pop_back();
            const size_t cut = text.find_last_of(L"\\/");
            if (cut == std::wstring::npos || text.size() <= 3)
                return std::nullopt;
            const bool parentIsDriveRoot = (cut == 2 && text[1] == L':');
            text.resize(parentIsDriveRoot ? cut + 1 : cut);
        }
    } catch (...) {
        return std::nullopt;
    }
}

} // namespace accio::platform
