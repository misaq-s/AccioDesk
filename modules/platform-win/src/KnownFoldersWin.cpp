#include "accio/platform/KnownFoldersWin.h"

#include <windows.h>

#include <KnownFolders.h>
#include <ShlObj.h>

#include <iterator>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace accio::platform {

namespace {

// Frees the string that SHGetKnownFolderPath allocates, also when an exception passes.
struct CoTaskString {
    PWSTR value = nullptr;
    CoTaskString() = default;
    CoTaskString(const CoTaskString &) = delete;
    CoTaskString &operator=(const CoTaskString &) = delete;
    ~CoTaskString() { CoTaskMemFree(value); }
};

std::optional<std::filesystem::path> knownFolder(const KNOWNFOLDERID &id)
{
    CoTaskString raw;
    if (FAILED(SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &raw.value)) || raw.value == nullptr
        || raw.value[0] == L'\0') {
        return std::nullopt;
    }
    return std::filesystem::path(std::wstring(raw.value));
}

bool sameNoCase(const std::filesystem::path &a, const std::filesystem::path &b)
{
    const std::wstring &x = a.native();
    const std::wstring &y = b.native();
    return CompareStringOrdinal(x.c_str(), static_cast<int>(x.size()), y.c_str(), static_cast<int>(y.size()), TRUE)
        == CSTR_EQUAL;
}

void addUnique(std::vector<std::filesystem::path> &list, const std::filesystem::path &p)
{
    if (p.empty())
        return;
    for (const auto &item : list) {
        if (sameNoCase(item, p))
            return;
    }
    list.push_back(p);
}

// Direct sub-folders that are real folders; junctions and links are left out.
std::vector<std::filesystem::path> realSubFolders(const std::filesystem::path &dir)
{
    std::vector<std::filesystem::path> result;
    const std::wstring pattern = (dir / L"*").native();
    WIN32_FIND_DATAW data{};
    HANDLE h = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &data, FindExSearchNameMatch, nullptr,
                                FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE)
        return result;
    do {
        const std::wstring name = data.cFileName;
        if (name == L"." || name == L"..")
            continue;
        if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0
            || (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
            continue;
        }
        result.push_back(dir / name);
    } while (FindNextFileW(h, &data));
    FindClose(h);
    return result;
}

std::filesystem::path systemTempDir()
{
    wchar_t buffer[MAX_PATH + 2] = {};
    const DWORD n = GetTempPathW(static_cast<DWORD>(std::size(buffer)), buffer);
    if (n == 0 || n >= std::size(buffer))
        return {};
    std::wstring s(buffer, n);
    while (s.size() > 3 && (s.back() == L'\\' || s.back() == L'/'))
        s.pop_back();
    return std::filesystem::path(std::move(s));
}

bool isExistingDir(const std::filesystem::path &p)
{
    const DWORD attrs = GetFileAttributesW(p.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

} // namespace

KnownFoldersWin::KnownFoldersWin(std::filesystem::path appDataDir)
    : m_appDataDir(std::move(appDataDir))
{
}

core::SystemLocations KnownFoldersWin::systemLocations() const
{
    core::SystemLocations loc;
    loc.appDataDir = m_appDataDir;
    try {
        if (const auto p = knownFolder(FOLDERID_Windows))
            loc.windowsDir = *p;

        for (const KNOWNFOLDERID *id : {&FOLDERID_ProgramFiles, &FOLDERID_ProgramFilesX86, &FOLDERID_ProgramFilesX64}) {
            if (const auto p = knownFolder(*id))
                addUnique(loc.programFilesDirs, *p);
        }

        if (const auto p = knownFolder(FOLDERID_ProgramData))
            loc.programDataDir = *p;

        if (const auto users = knownFolder(FOLDERID_UserProfiles)) {
            for (const auto &profile : realSubFolders(*users))
                addUnique(loc.userProfileDirs, profile);
        }
        // The current profile may lie outside the profiles folder.
        if (const auto p = knownFolder(FOLDERID_Profile))
            addUnique(loc.userProfileDirs, *p);

        addUnique(loc.tempDirs, systemTempDir());
        if (!loc.windowsDir.empty())
            addUnique(loc.tempDirs, loc.windowsDir / L"Temp");
    } catch (...) {
        // Out of memory: return what we have.
    }
    return loc;
}

std::vector<KnownFoldersWin::QuickFolder> KnownFoldersWin::userQuickFolders() const
{
    std::vector<QuickFolder> out;
    try {
        const auto downloads = knownFolder(FOLDERID_Downloads);
        if (downloads && isExistingDir(*downloads))
            out.push_back({u"downloads", *downloads});

        if (const auto desktop = knownFolder(FOLDERID_Desktop); desktop && isExistingDir(*desktop))
            out.push_back({u"desktop", *desktop});

        if (const auto docs = knownFolder(FOLDERID_Documents); docs && isExistingDir(*docs))
            out.push_back({u"documents", *docs});

        if (downloads) {
            const std::filesystem::path telegram = *downloads / L"Telegram Desktop";
            if (isExistingDir(telegram))
                out.push_back({u"telegram", telegram});
        }
    } catch (...) {
        // Out of memory: return what we have.
    }
    return out;
}

} // namespace accio::platform
