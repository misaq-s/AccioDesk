#include "accio/platform/Drives.h"

#include <windows.h>

#include <algorithm>
#include <cwchar>
#include <iterator>
#include <string>

namespace accio::platform {

namespace {

// While alive, a drive that is not ready (empty card reader) raises no system dialog.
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

// \p volumeRoot must end with a back-slash. The caller holds a NoCriticalErrorDialog.
bool readVolume(const std::wstring &volumeRoot, std::u16string &label, std::uint32_t &serial)
{
    wchar_t labelBuffer[MAX_PATH + 1] = {};
    DWORD serialNumber = 0;
    if (!GetVolumeInformationW(volumeRoot.c_str(), labelBuffer, static_cast<DWORD>(std::size(labelBuffer)),
                               &serialNumber, nullptr, nullptr, nullptr, 0)) {
        return false;
    }
    label.assign(reinterpret_cast<const char16_t *>(labelBuffer));
    serial = serialNumber;
    return true;
}

std::u16string toU16(const std::wstring &s)
{
    return std::u16string(reinterpret_cast<const char16_t *>(s.data()), s.size());
}

} // namespace

std::vector<DriveInfo> listLocalDrives()
{
    std::vector<DriveInfo> drives;
    try {
        const DWORD mask = GetLogicalDrives();
        const NoCriticalErrorDialog guard;
        for (int i = 0; i < 26; ++i) {
            if ((mask & (DWORD{1} << i)) == 0)
                continue;
            const std::wstring root = {static_cast<wchar_t>(L'A' + i), L':', L'\\'};
            const UINT type = GetDriveTypeW(root.c_str());
            if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE)
                continue;

            DriveInfo info;
            info.root = root;
            info.removable = (type == DRIVE_REMOVABLE);
            info.volume.rootPath = toU16(root);
            if (!readVolume(root, info.volume.label, info.volume.serial))
                continue;
            drives.push_back(std::move(info));
        }
    } catch (...) {
        // Out of memory: return what we have.
    }
    return drives;
}

std::optional<core::VolumeInfo> volumeInfoFor(const std::filesystem::path &root)
{
    try {
        if (root.empty() || !root.is_absolute())
            return std::nullopt;

        std::wstring text = root.native();
        std::replace(text.begin(), text.end(), L'/', L'\\');
        // A drive root ("C:\") keeps its separator, every other path loses it.
        while (text.size() > 3 && text.back() == L'\\')
            text.pop_back();

        const NoCriticalErrorDialog guard;
        std::wstring volumePath(std::max<size_t>(MAX_PATH, text.size() + 1), L'\0');
        if (!GetVolumePathNameW(text.c_str(), volumePath.data(), static_cast<DWORD>(volumePath.size())))
            return std::nullopt;
        volumePath.resize(std::wcslen(volumePath.c_str()));

        core::VolumeInfo info;
        if (!readVolume(volumePath, info.label, info.serial))
            return std::nullopt;
        info.rootPath = toU16(text);
        return info;
    } catch (...) {
        return std::nullopt;
    }
}

} // namespace accio::platform
