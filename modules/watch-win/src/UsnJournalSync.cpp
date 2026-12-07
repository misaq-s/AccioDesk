#include "accio/watch/UsnJournalSync.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winioctl.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <cwctype>
#include <unordered_map>
#include <unordered_set>

// Read-only by construction: opens files/folders strictly with FILE_READ_ATTRIBUTES or
// FILE_LIST_DIRECTORY and FILE_FLAG_OPEN_REPARSE_POINT, never reading file content.

namespace accio::watch {
namespace {

#ifndef FSCTL_READ_UNPRIVILEGED_USN_JOURNAL
inline constexpr DWORD kFsctlReadUnprivilegedUsn =
    CTL_CODE(FILE_DEVICE_FILE_SYSTEM, 234, METHOD_NEITHER, FILE_ANY_ACCESS);
#else
inline constexpr DWORD kFsctlReadUnprivilegedUsn = FSCTL_READ_UNPRIVILEGED_USN_JOURNAL;
#endif

constexpr std::size_t kUsnReadBufferBytes = 1024 * 1024;
constexpr std::size_t kDirListBufferBytes = 64 * 1024;
constexpr std::size_t kMaxDeltaItems = 25000;
constexpr std::int64_t kFileTimeToUnixTicks = 116444736000000000LL;
constexpr DWORD kOnlineOnlyAttributes =
    FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_OPEN | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS;

struct Handle {
    HANDLE h = INVALID_HANDLE_VALUE;
    Handle() = default;
    explicit Handle(HANDLE handle) : h(handle) {}
    ~Handle()
    {
        if (h != INVALID_HANDLE_VALUE)
            CloseHandle(h);
    }
    Handle(const Handle &) = delete;
    Handle &operator=(const Handle &) = delete;
    Handle(Handle &&other) noexcept : h(other.h) { other.h = INVALID_HANDLE_VALUE; }
    Handle &operator=(Handle &&other) noexcept
    {
        if (this != &other) {
            if (h != INVALID_HANDLE_VALUE)
                CloseHandle(h);
            h = other.h;
            other.h = INVALID_HANDLE_VALUE;
        }
        return *this;
    }
    bool valid() const noexcept { return h != INVALID_HANDLE_VALUE; }
};

struct FileIdHash {
    std::size_t operator()(const core::FileId &f) const noexcept
    {
        std::uint64_t a = 0;
        std::uint64_t b = 0;
        std::memcpy(&a, f.bytes.data(), 8);
        std::memcpy(&b, f.bytes.data() + 8, 8);
        return std::hash<std::uint64_t>{}(a ^ (b * 0x9e3779b97f4a7c15ULL));
    }
};

std::int64_t toUnixMs(std::int64_t fileTime) noexcept
{
    return (fileTime - kFileTimeToUnixTicks) / 10000;
}

std::int64_t toUnixMs(const FILETIME &ft) noexcept
{
    return toUnixMs(static_cast<std::int64_t>(
        (static_cast<std::uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime));
}

std::uint32_t flagsOf(DWORD attrs) noexcept
{
    std::uint32_t flags = 0;
    if (attrs & FILE_ATTRIBUTE_HIDDEN)
        flags |= core::EntryFlags::Hidden;
    if (attrs & FILE_ATTRIBUTE_SYSTEM)
        flags |= core::EntryFlags::System;
    if (attrs & FILE_ATTRIBUTE_REPARSE_POINT)
        flags |= core::EntryFlags::ReparsePoint;
    if (attrs & kOnlineOnlyAttributes)
        flags |= core::EntryFlags::OnlineOnly;
    return flags;
}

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

std::wstring stripLongPrefix(std::wstring p)
{
    if (p.compare(0, 4, L"\\\\?\\") == 0)
        p.erase(0, 4);
    return p;
}

std::wstring foldW(std::wstring_view s)
{
    std::wstring out;
    out.reserve(s.size());
    for (const wchar_t ch : s)
        out.push_back(static_cast<wchar_t>(std::towlower(ch)));
    return out;
}

std::u16string toU16(std::wstring_view w)
{
    return std::u16string(reinterpret_cast<const char16_t *>(w.data()), w.size());
}

std::wstring toW(std::u16string_view s)
{
    return std::wstring(reinterpret_cast<const wchar_t *>(s.data()), s.size());
}

bool isUnderRoot(std::wstring_view path, std::wstring_view root)
{
    if (path.size() <= root.size())
        return false;
    if (_wcsnicmp(path.data(), root.data(), root.size()) != 0)
        return false;
    if (root.back() == L'\\')
        return true;
    return path[root.size()] == L'\\';
}

std::wstring relativeFromRoot(std::wstring_view absPath, std::wstring_view root)
{
    const std::size_t skip = root.back() == L'\\' ? root.size() : root.size() + 1;
    if (absPath.size() <= skip)
        return {};
    return std::wstring(absPath.substr(skip));
}

Handle openAttrs(const std::wstring &absPath, DWORD extraFlags = 0)
{
    const std::wstring full = L"\\\\?\\" + absPath;
    return Handle(CreateFileW(full.c_str(), FILE_READ_ATTRIBUTES,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                              OPEN_EXISTING,
                              FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT | extraFlags,
                              nullptr));
}

Handle openDirList(const std::wstring &absPath)
{
    const std::wstring full = L"\\\\?\\" + absPath;
    return Handle(CreateFileW(full.c_str(), FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES | SYNCHRONIZE,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                              OPEN_EXISTING,
                              FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
}

bool getFileId(HANDLE h, core::FileId &out) noexcept
{
    FILE_ID_INFO idInfo{};
    if (GetFileInformationByHandleEx(h, FileIdInfo, &idInfo, sizeof(idInfo))) {
        std::memcpy(out.bytes.data(), idInfo.FileId.Identifier, out.bytes.size());
        return true;
    }
    BY_HANDLE_FILE_INFORMATION info{};
    if (GetFileInformationByHandle(h, &info)) {
        out = {};
        const std::uint64_t index =
            (static_cast<std::uint64_t>(info.nFileIndexHigh) << 32) | info.nFileIndexLow;
        std::memcpy(out.bytes.data(), &index, sizeof(index));
        return true;
    }
    return false;
}

bool queryUsnJournal(HANDLE rootH, USN_JOURNAL_DATA_V0 &out) noexcept
{
    char buf[256]{};
    DWORD bytes = 0;
    if (!DeviceIoControl(rootH, FSCTL_QUERY_USN_JOURNAL, nullptr, 0, buf, sizeof(buf), &bytes, nullptr))
        return false;
    std::memcpy(&out, buf, std::min<std::size_t>(sizeof(out), bytes));
    return true;
}

std::wstring parentPathOf(std::wstring_view absPath)
{
    const std::size_t sep = absPath.rfind(L'\\');
    if (sep == std::wstring_view::npos)
        return {};
    if (sep == 2 && absPath[1] == L':')
        return std::wstring(absPath.substr(0, 3));
    return std::wstring(absPath.substr(0, sep));
}

std::wstring fileNameOf(std::wstring_view absPath)
{
    const std::size_t sep = absPath.rfind(L'\\');
    if (sep == std::wstring_view::npos)
        return std::wstring(absPath);
    return std::wstring(absPath.substr(sep + 1));
}

std::vector<std::u16string> splitSegments(std::u16string_view rel)
{
    std::vector<std::u16string> out;
    std::size_t pos = 0;
    while (pos < rel.size()) {
        const std::size_t next = rel.find(u'\\', pos);
        const std::size_t end = next == std::u16string_view::npos ? rel.size() : next;
        if (end > pos)
            out.emplace_back(rel.substr(pos, end - pos));
        if (next == std::u16string_view::npos)
            break;
        pos = next + 1;
    }
    return out;
}

std::size_t pathDepth(std::u16string_view p) noexcept
{
    return static_cast<std::size_t>(std::count(p.begin(), p.end(), u'\\'));
}

bool readEntryStat(HANDLE h,
                   const core::FileId &parentFid,
                   const std::wstring &nameW,
                   UsnJournalSync::CategoryFn categoryOf,
                   core::ScanRecord &out)
{
    core::FileId fid{};
    if (!getFileId(h, fid))
        return false;
    FILE_BASIC_INFO bi{};
    if (!GetFileInformationByHandleEx(h, FileBasicInfo, &bi, sizeof(bi)))
        return false;
    const bool isDir = (bi.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    std::int64_t fileSize = 0;
    if (!isDir) {
        FILE_STANDARD_INFO si{};
        if (!GetFileInformationByHandleEx(h, FileStandardInfo, &si, sizeof(si)))
            return false;
        fileSize = si.EndOfFile.QuadPart;
    }
    const std::u16string nameU16 = toU16(nameW);
    out.fid = fid;
    out.parentFid = parentFid;
    out.name = nameU16;
    out.size = isDir ? 0 : fileSize;
    out.mtimeMs = toUnixMs(bi.LastWriteTime.QuadPart);
    out.ctimeMs = toUnixMs(bi.CreationTime.QuadPart);
    out.category = isDir ? core::Category::Folder
                         : (categoryOf ? categoryOf(nameU16) : core::Category::Other);
    out.flags = flagsOf(bi.FileAttributes);
    return true;
}

/// Lists direct children of \p dirAbsPath; records direct child fids and ScanRecords.
/// Subdirectories eligible for recursion are appended to \p subDirs if non-null.
bool listDirectChildren(const std::wstring &dirAbsPath,
                        const core::FileId &dirFid,
                        const core::IScopePolicy &policy,
                        UsnJournalSync::CategoryFn categoryOf,
                        std::vector<core::ScanRecord> &upserts,
                        std::vector<core::FileId> *directChildFids,
                        std::vector<std::pair<std::wstring, core::FileId>> *subDirs)
{
    Handle h = openDirList(dirAbsPath);
    if (!h.valid())
        return false;

    std::vector<std::uint64_t> buf(kDirListBufferBytes / sizeof(std::uint64_t));
    bool useExtd = true;
    bool formatLocked = false;
    bool restart = true;

    for (;;) {
        FILE_INFO_BY_HANDLE_CLASS cls = useExtd
            ? (restart ? FileIdExtdDirectoryRestartInfo : FileIdExtdDirectoryInfo)
            : (restart ? FileIdBothDirectoryRestartInfo : FileIdBothDirectoryInfo);
        if (!GetFileInformationByHandleEx(h.h, cls, buf.data(), static_cast<DWORD>(kDirListBufferBytes))) {
            const DWORD err = GetLastError();
            if (err == ERROR_NO_MORE_FILES)
                return true;
            if (restart && !formatLocked && useExtd
                && (err == ERROR_INVALID_PARAMETER || err == ERROR_NOT_SUPPORTED)) {
                useExtd = false;
                continue;
            }
            return false;
        }
        formatLocked = true;
        restart = false;

        const auto *p = reinterpret_cast<const unsigned char *>(buf.data());
        for (;;) {
            const wchar_t *namePtr = nullptr;
            std::size_t nameChars = 0;
            DWORD attrs = 0;
            std::int64_t ctime = 0;
            std::int64_t mtime = 0;
            std::int64_t size = 0;
            core::FileId fid{};
            DWORD next = 0;

            if (useExtd) {
                const auto *x = reinterpret_cast<const FILE_ID_EXTD_DIR_INFO *>(p);
                namePtr = x->FileName;
                nameChars = x->FileNameLength / sizeof(wchar_t);
                attrs = x->FileAttributes;
                ctime = x->CreationTime.QuadPart;
                mtime = x->LastWriteTime.QuadPart;
                size = x->EndOfFile.QuadPart;
                std::memcpy(fid.bytes.data(), &x->FileId, fid.bytes.size());
                next = x->NextEntryOffset;
            } else {
                const auto *b = reinterpret_cast<const FILE_ID_BOTH_DIR_INFO *>(p);
                namePtr = b->FileName;
                nameChars = b->FileNameLength / sizeof(wchar_t);
                attrs = b->FileAttributes;
                ctime = b->CreationTime.QuadPart;
                mtime = b->LastWriteTime.QuadPart;
                size = b->EndOfFile.QuadPart;
                std::memcpy(fid.bytes.data(), &b->FileId.QuadPart, sizeof(b->FileId.QuadPart));
                next = b->NextEntryOffset;
            }

            const std::wstring_view nameW(namePtr, nameChars);
            if (nameW != L"." && nameW != L"..") {
                const bool isDir = (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
                std::wstring childPath = dirAbsPath;
                if (childPath.back() != L'\\')
                    childPath += L'\\';
                childPath.append(nameW);

                const bool skip = isDir && policy.isSkipped(std::filesystem::path(childPath));
                if (!skip) {
                    if (directChildFids)
                        directChildFids->push_back(fid);
                    const std::u16string nameU16 = toU16(nameW);
                    core::ScanRecord rec;
                    rec.fid = fid;
                    rec.parentFid = dirFid;
                    rec.name = nameU16;
                    rec.size = isDir ? 0 : size;
                    rec.mtimeMs = toUnixMs(mtime);
                    rec.ctimeMs = toUnixMs(ctime);
                    rec.category = isDir ? core::Category::Folder
                                         : (categoryOf ? categoryOf(nameU16) : core::Category::Other);
                    rec.flags = flagsOf(attrs);
                    upserts.push_back(std::move(rec));

                    if (isDir && subDirs
                        && (attrs & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_RECALL_ON_OPEN)) == 0) {
                        subDirs->emplace_back(std::move(childPath), fid);
                    }
                }
            }
            if (next == 0)
                break;
            p += next;
        }
    }
}

/// Walks a newly visible subtree recursively, obeying policy, reparse guards, and \p maxEntries.
/// Returns false if \p maxEntries is exceeded or \p cancel becomes true.
bool walkSubtree(const std::wstring &startAbsPath,
                 const core::FileId &startFid,
                 const core::IScopePolicy &policy,
                 UsnJournalSync::CategoryFn categoryOf,
                 std::vector<core::ScanRecord> &upserts,
                 std::unordered_set<core::FileId, FileIdHash> &emittedFids,
                 std::size_t maxEntries,
                 const std::atomic<bool> &cancel)
{
    std::vector<std::pair<std::wstring, core::FileId>> stack{{startAbsPath, startFid}};
    while (!stack.empty()) {
        if (cancel.load(std::memory_order_relaxed))
            return false;
        auto [dirPath, dirFid] = std::move(stack.back());
        stack.pop_back();
        std::vector<core::ScanRecord> direct;
        std::vector<std::pair<std::wstring, core::FileId>> subs;
        listDirectChildren(dirPath, dirFid, policy, categoryOf, direct, nullptr, &subs);
        for (core::ScanRecord &r : direct) {
            if (emittedFids.insert(r.fid).second)
                upserts.push_back(std::move(r));
            if (upserts.size() > maxEntries)
                return false;
        }
        for (auto &sub : subs)
            stack.push_back(std::move(sub));
    }
    return true;
}

} // namespace

UsnJournalSync::UsnJournalSync(CategoryFn categoryOf) : m_categoryOf(categoryOf) {}

std::optional<core::VolumeJournalAnchor> UsnJournalSync::queryAnchor(const std::filesystem::path &root)
{
    const std::wstring rootW = normalizeRootW(root);
    if (rootW.empty())
        return std::nullopt;
    Handle h = openAttrs(rootW);
    if (!h.valid())
        return std::nullopt;
    USN_JOURNAL_DATA_V0 ji{};
    if (!queryUsnJournal(h.h, ji))
        return std::nullopt;
    return core::VolumeJournalAnchor{static_cast<std::uint64_t>(ji.UsnJournalID),
                                     static_cast<std::int64_t>(ji.NextUsn)};
}

core::CatchUpResult UsnJournalSync::computeCatchUp(core::VolumeId volume,
                                                   const std::filesystem::path &root,
                                                   const core::VolumeJournalAnchor &savedAnchor,
                                                   const core::IScopePolicy &policy,
                                                   const std::atomic<bool> &cancel)
{
    core::CatchUpResult res;
    res.delta.volume = volume;
    const std::wstring rootW = normalizeRootW(root);
    if (rootW.empty()) {
        res.status = core::CatchUpStatus::VolumeUnavailable;
        return res;
    }
    Handle rootH = openAttrs(rootW);
    if (!rootH.valid()) {
        res.status = core::CatchUpStatus::VolumeUnavailable;
        return res;
    }

    USN_JOURNAL_DATA_V0 ji{};
    if (!queryUsnJournal(rootH.h, ji)) {
        res.status = core::CatchUpStatus::NeedsFullRescan;
        return res;
    }
    if (savedAnchor.journalId == 0 || ji.UsnJournalID != savedAnchor.journalId
        || savedAnchor.lastUsn < ji.FirstUsn || savedAnchor.lastUsn > ji.NextUsn) {
        res.status = core::CatchUpStatus::NeedsFullRescan;
        return res;
    }
    if (savedAnchor.lastUsn == ji.NextUsn) {
        res.status = core::CatchUpStatus::UpToDate;
        return res;
    }

    struct TouchInfo {
        bool maybeDir = false;
        bool dirEnteredOrCreated = false;
    };
    std::unordered_map<core::FileId, TouchInfo, FileIdHash> touched;
    std::vector<char> buf(kUsnReadBufferBytes);
    USN cursor = savedAnchor.lastUsn;
    USN latestNext = savedAnchor.lastUsn;

    for (;;) {
        if (cancel.load(std::memory_order_relaxed)) {
            res.status = core::CatchUpStatus::Cancelled;
            return res;
        }
        READ_USN_JOURNAL_DATA_V1 in{};
        in.StartUsn = cursor;
        in.ReasonMask = 0xFFFFFFFFu;
        in.ReturnOnlyOnClose = FALSE;
        in.Timeout = 0;
        in.BytesToWaitFor = 0;
        in.UsnJournalID = ji.UsnJournalID;
        in.MinMajorVersion = 3;
        in.MaxMajorVersion = 3;

        DWORD bytes = 0;
        if (!DeviceIoControl(rootH.h, kFsctlReadUnprivilegedUsn, &in, sizeof(in), buf.data(),
                             static_cast<DWORD>(buf.size()), &bytes, nullptr)) {
            res.status = core::CatchUpStatus::NeedsFullRescan;
            return res;
        }
        if (bytes <= sizeof(USN)) {
            latestNext = cursor;
            break;
        }
        USN nextUsn = 0;
        std::memcpy(&nextUsn, buf.data(), sizeof(USN));
        const char *p = buf.data() + sizeof(USN);
        const char *end = buf.data() + bytes;
        while (p + sizeof(DWORD) + sizeof(WORD) * 2 <= end) {
            const auto *rec = reinterpret_cast<const USN_RECORD_V3 *>(p);
            if (rec->RecordLength < 8 || p + rec->RecordLength > end)
                break;
            if (rec->MajorVersion == 3 && rec->RecordLength >= offsetof(USN_RECORD_V3, FileName)) {
                core::FileId fid{};
                std::memcpy(fid.bytes.data(), rec->FileReferenceNumber.Identifier, 16);
                TouchInfo &ti = touched[fid];
                if (rec->FileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                    ti.maybeDir = true;
                    if (rec->Reason & (USN_REASON_FILE_CREATE | USN_REASON_RENAME_NEW_NAME))
                        ti.dirEnteredOrCreated = true;
                }
                if (touched.size() > kMaxDeltaItems) {
                    res.status = core::CatchUpStatus::NeedsFullRescan;
                    return res;
                }
            }
            p += rec->RecordLength;
        }
        if (nextUsn <= cursor) {
            latestNext = cursor;
            break;
        }
        cursor = nextUsn;
        latestNext = nextUsn;
    }

    if (touched.empty()) {
        res.delta.newAnchor =
            core::VolumeJournalAnchor{static_cast<std::uint64_t>(ji.UsnJournalID), latestNext};
        res.status = core::CatchUpStatus::AppliedDelta;
        return res;
    }

    core::FileId rootFid{};
    getFileId(rootH.h, rootFid);

    std::unordered_map<std::wstring, core::FileId> parentFidCache;
    parentFidCache.emplace(foldW(rootW), rootFid);
    std::unordered_set<core::FileId, FileIdHash> emittedFids;
    struct UpsertItem {
        std::size_t depth = 0;
        bool isDir = false;
        core::ScanRecord rec;
    };
    std::vector<UpsertItem> items;
    items.reserve(touched.size());

    auto resolveParentFid = [&](const std::wstring &absParent) -> std::optional<core::FileId> {
        const std::wstring key = foldW(absParent);
        if (const auto it = parentFidCache.find(key); it != parentFidCache.end())
            return it->second;
        Handle ph = openAttrs(absParent);
        if (!ph.valid())
            return std::nullopt;
        core::FileId pfid{};
        if (!getFileId(ph.h, pfid))
            return std::nullopt;
        parentFidCache.emplace(key, pfid);
        return pfid;
    };

    for (const auto &[fid, info] : touched) {
        if (cancel.load(std::memory_order_relaxed)) {
            res.status = core::CatchUpStatus::Cancelled;
            return res;
        }
        if (fid == rootFid)
            continue;

        FILE_ID_DESCRIPTOR desc{};
        desc.dwSize = sizeof(desc);
        desc.Type = ExtendedFileIdType;
        std::memcpy(desc.ExtendedFileId.Identifier, fid.bytes.data(), 16);
        Handle fh(OpenFileById(rootH.h, &desc, FILE_READ_ATTRIBUTES,
                               FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                               FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS));
        if (!fh.valid()) {
            if (info.maybeDir)
                res.delta.removeSubtrees.push_back(fid);
            else
                res.delta.removeFiles.push_back(fid);
            continue;
        }

        wchar_t pathBuf[4096];
        const DWORD len = GetFinalPathNameByHandleW(fh.h, pathBuf, 4096, FILE_NAME_NORMALIZED);
        if (len == 0 || len >= 4096) {
            if (info.maybeDir)
                res.delta.removeSubtrees.push_back(fid);
            else
                res.delta.removeFiles.push_back(fid);
            continue;
        }
        const std::wstring absPath = stripLongPrefix(std::wstring(pathBuf, len));
        if (!isUnderRoot(absPath, rootW) || policy.isSkipped(std::filesystem::path(absPath))) {
            if (info.maybeDir)
                res.delta.removeSubtrees.push_back(fid);
            else
                res.delta.removeFiles.push_back(fid);
            continue;
        }

        const std::wstring parentAbs = parentPathOf(absPath);
        const auto parentFid = resolveParentFid(parentAbs);
        if (!parentFid)
            continue;
        core::ScanRecord rec;
        if (!readEntryStat(fh.h, *parentFid, fileNameOf(absPath), m_categoryOf, rec))
            continue;

        const std::wstring relW = relativeFromRoot(absPath, rootW);
        const std::size_t depth = pathDepth(toU16(relW));
        const bool isDir = rec.category == core::Category::Folder;
        const bool isReparse = (rec.flags & core::EntryFlags::ReparsePoint) != 0;
        const bool isOnline = (rec.flags & core::EntryFlags::OnlineOnly) != 0;

        if (emittedFids.insert(rec.fid).second)
            items.push_back({depth, isDir, rec});

        if (isDir && info.dirEnteredOrCreated && !isReparse && !isOnline) {
            std::vector<core::ScanRecord> subUpserts;
            if (!walkSubtree(absPath, rec.fid, policy, m_categoryOf, subUpserts, emittedFids,
                             kMaxDeltaItems - items.size(), cancel)) {
                res.status = cancel.load() ? core::CatchUpStatus::Cancelled
                                           : core::CatchUpStatus::NeedsFullRescan;
                return res;
            }
            for (core::ScanRecord &sr : subUpserts) {
                const bool sDir = sr.category == core::Category::Folder;
                items.push_back({depth + 1, sDir, std::move(sr)});
            }
        }
        if (items.size() > kMaxDeltaItems) {
            res.status = core::CatchUpStatus::NeedsFullRescan;
            return res;
        }
    }

    std::stable_sort(items.begin(), items.end(), [](const UpsertItem &a, const UpsertItem &b) {
        if (a.depth != b.depth)
            return a.depth < b.depth;
        return a.isDir && !b.isDir;
    });
    res.delta.upserts.reserve(items.size());
    for (UpsertItem &it : items)
        res.delta.upserts.push_back(std::move(it.rec));
    res.delta.newAnchor =
        core::VolumeJournalAnchor{static_cast<std::uint64_t>(ji.UsnJournalID), latestNext};
    res.status = core::CatchUpStatus::AppliedDelta;
    return res;
}

core::CatchUpResult UsnJournalSync::computeFolderMtimeCatchUp(core::VolumeId volume,
                                                              const std::filesystem::path &root,
                                                              std::span<const core::FolderStamp> knownFolders,
                                                              const core::IScopePolicy &policy,
                                                              const std::atomic<bool> &cancel)
{
    core::CatchUpResult res;
    res.delta.volume = volume;
    const std::wstring rootW = normalizeRootW(root);
    if (rootW.empty()) {
        res.status = core::CatchUpStatus::VolumeUnavailable;
        return res;
    }
    Handle rootH = openAttrs(rootW);
    if (!rootH.valid()) {
        res.status = core::CatchUpStatus::VolumeUnavailable;
        return res;
    }

    std::unordered_set<std::wstring> knownRelSet;
    knownRelSet.reserve(knownFolders.size() * 2 + 1);
    for (const core::FolderStamp &s : knownFolders)
        knownRelSet.insert(foldW(toW(s.relativePath)));

    std::unordered_set<core::FileId, FileIdHash> emittedFids;
    bool anyChange = false;

    for (const core::FolderStamp &stamp : knownFolders) {
        if (cancel.load(std::memory_order_relaxed)) {
            res.status = core::CatchUpStatus::Cancelled;
            return res;
        }
        const std::wstring relW = toW(stamp.relativePath);
        const std::wstring absPath = relW.empty()
            ? rootW
            : (rootW.back() == L'\\' ? rootW + relW : rootW + L"\\" + relW);

        Handle fh = openAttrs(absPath);
        if (!fh.valid()) {
            if (!relW.empty()) {
                res.delta.removeSubtrees.push_back(stamp.fid);
                anyChange = true;
            }
            continue;
        }
        FILE_BASIC_INFO bi{};
        if (!GetFileInformationByHandleEx(fh.h, FileBasicInfo, &bi, sizeof(bi)))
            continue;
        const bool isDir = (bi.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        const bool isReparse = (bi.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
        if (!isDir || isReparse || (!relW.empty() && policy.isSkipped(std::filesystem::path(absPath)))) {
            if (!relW.empty()) {
                res.delta.removeSubtrees.push_back(stamp.fid);
                anyChange = true;
            }
            continue;
        }

        const std::int64_t diskMtime = toUnixMs(bi.LastWriteTime.QuadPart);
        if (diskMtime == stamp.mtimeMs)
            continue;
        anyChange = true;

        // Update this folder's mtime in the index (if not root).
        if (!relW.empty()) {
            Handle parentH = openAttrs(parentPathOf(absPath));
            core::FileId parentFid{};
            if (parentH.valid() && getFileId(parentH.h, parentFid)) {
                core::ScanRecord folderRec;
                if (readEntryStat(fh.h, parentFid, fileNameOf(absPath), m_categoryOf, folderRec)
                    && emittedFids.insert(folderRec.fid).second) {
                    res.delta.upserts.push_back(std::move(folderRec));
                }
            }
        }

        std::vector<core::ScanRecord> direct;
        std::vector<core::FileId> directFids;
        std::vector<std::pair<std::wstring, core::FileId>> subs;
        if (!listDirectChildren(absPath, stamp.fid, policy, m_categoryOf, direct, &directFids, &subs))
            continue;

        res.delta.refreshedFolders.push_back({stamp.fid, std::move(directFids)});
        for (core::ScanRecord &r : direct) {
            if (emittedFids.insert(r.fid).second)
                res.delta.upserts.push_back(std::move(r));
        }

        for (const auto &[subAbs, subFid] : subs) {
            const std::wstring subRelKey = foldW(relativeFromRoot(subAbs, rootW));
            if (knownRelSet.count(subRelKey) == 0) {
                if (!walkSubtree(subAbs, subFid, policy, m_categoryOf, res.delta.upserts, emittedFids,
                                 kMaxDeltaItems, cancel)) {
                    res.status = cancel.load() ? core::CatchUpStatus::Cancelled
                                               : core::CatchUpStatus::NeedsFullRescan;
                    return res;
                }
            }
        }
        if (res.delta.upserts.size() > kMaxDeltaItems) {
            res.status = core::CatchUpStatus::NeedsFullRescan;
            return res;
        }
    }

    res.status = anyChange ? core::CatchUpStatus::AppliedDelta : core::CatchUpStatus::UpToDate;
    return res;
}

core::IndexDelta UsnJournalSync::resolvePaths(
    core::VolumeId volume,
    const std::filesystem::path &root,
    std::span<const std::u16string> changedRelPaths,
    std::span<const std::u16string> removedRelPaths,
    const core::IScopePolicy &policy,
    const std::function<std::optional<core::FileId>(std::span<const std::u16string>)> &lookupFid,
    std::vector<std::u16string> &lockedRetryPaths,
    const std::atomic<bool> &cancel)
{
    core::IndexDelta delta;
    delta.volume = volume;
    const std::wstring rootW = normalizeRootW(root);
    if (rootW.empty())
        return delta;

    Handle rootH = openAttrs(rootW);
    core::FileId rootFid{};
    if (!rootH.valid() || !getFileId(rootH.h, rootFid))
        return delta;

    std::unordered_map<std::wstring, core::FileId> dirFidCache;
    dirFidCache.emplace(foldW(rootW), rootFid);
    std::unordered_set<core::FileId, FileIdHash> emittedFids;

    // 1. Resolve removals via stored relative path lookup.
    for (const std::u16string &rel : removedRelPaths) {
        if (cancel.load(std::memory_order_relaxed))
            return delta;
        if (rel.empty() || !lookupFid)
            continue;
        const auto segs = splitSegments(rel);
        if (segs.empty())
            continue;
        if (const auto fid = lookupFid(segs))
            delta.removeSubtrees.push_back(*fid);
    }

    // 2. Resolve added/modified/renamed-new paths.
    struct UpsertItem {
        std::size_t depth = 0;
        bool isDir = false;
        core::ScanRecord rec;
    };
    std::vector<UpsertItem> items;

    auto ensureAncestors = [&](const std::wstring &relW) -> std::optional<core::FileId> {
        const auto segs = splitSegments(toU16(relW));
        if (segs.empty())
            return std::nullopt;
        std::wstring curAbs = rootW;
        core::FileId parentFid = rootFid;
        for (std::size_t i = 0; i + 1 < segs.size(); ++i) {
            const std::wstring segW = toW(segs[i]);
            if (curAbs.back() != L'\\')
                curAbs += L'\\';
            curAbs += segW;
            const std::wstring key = foldW(curAbs);
            if (const auto it = dirFidCache.find(key); it != dirFidCache.end()) {
                parentFid = it->second;
                continue;
            }
            if (policy.isSkipped(std::filesystem::path(curAbs)))
                return std::nullopt;
            Handle ah = openAttrs(curAbs);
            if (!ah.valid())
                return std::nullopt;
            core::ScanRecord ancRec;
            if (!readEntryStat(ah.h, parentFid, segW, m_categoryOf, ancRec))
                return std::nullopt;
            dirFidCache.emplace(key, ancRec.fid);
            if (emittedFids.insert(ancRec.fid).second)
                items.push_back({i, true, ancRec});
            parentFid = ancRec.fid;
        }
        return parentFid;
    };

    for (const std::u16string &rel : changedRelPaths) {
        if (cancel.load(std::memory_order_relaxed))
            return delta;
        if (rel.empty())
            continue;
        const std::wstring relW = toW(rel);
        const std::wstring absPath = rootW.back() == L'\\' ? rootW + relW : rootW + L"\\" + relW;
        if (policy.isSkipped(std::filesystem::path(absPath))) {
            if (lookupFid) {
                const auto segs = splitSegments(rel);
                if (const auto fid = lookupFid(segs))
                    delta.removeSubtrees.push_back(*fid);
            }
            continue;
        }

        Handle fh = openAttrs(absPath);
        if (!fh.valid()) {
            const DWORD err = GetLastError();
            if (err == ERROR_SHARING_VIOLATION || err == ERROR_LOCK_VIOLATION) {
                lockedRetryPaths.push_back(rel);
            } else if ((err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) && lookupFid) {
                const auto segs = splitSegments(rel);
                if (const auto fid = lookupFid(segs))
                    delta.removeSubtrees.push_back(*fid);
            }
            continue;
        }

        const auto parentFid = ensureAncestors(relW);
        if (!parentFid)
            continue;

        core::ScanRecord rec;
        if (!readEntryStat(fh.h, *parentFid, fileNameOf(absPath), m_categoryOf, rec))
            continue;

        const std::size_t depth = pathDepth(rel);
        const bool isDir = rec.category == core::Category::Folder;
        const bool isReparse = (rec.flags & core::EntryFlags::ReparsePoint) != 0;
        const bool isOnline = (rec.flags & core::EntryFlags::OnlineOnly) != 0;

        if (isDir)
            dirFidCache.emplace(foldW(absPath), rec.fid);

        const bool wasIndexed = lookupFid ? lookupFid(splitSegments(rel)).has_value() : false;
        if (emittedFids.insert(rec.fid).second)
            items.push_back({depth, isDir, rec});

        if (isDir && !wasIndexed && !isReparse && !isOnline && items.size() < kMaxDeltaItems) {
            std::vector<core::ScanRecord> subUpserts;
            walkSubtree(absPath, rec.fid, policy, m_categoryOf, subUpserts, emittedFids,
                        kMaxDeltaItems - items.size(), cancel);
            for (core::ScanRecord &sr : subUpserts) {
                const bool sDir = sr.category == core::Category::Folder;
                items.push_back({depth + 1, sDir, std::move(sr)});
            }
        }
    }

    // Preserve in-place updates for renamed/moved items whose FileId survived on disk.
    if (!emittedFids.empty()) {
        std::erase_if(delta.removeSubtrees,
                      [&](const core::FileId &id) { return emittedFids.count(id) != 0; });
        std::erase_if(delta.removeFiles,
                      [&](const core::FileId &id) { return emittedFids.count(id) != 0; });
    }

    std::stable_sort(items.begin(), items.end(), [](const UpsertItem &a, const UpsertItem &b) {
        if (a.depth != b.depth)
            return a.depth < b.depth;
        return a.isDir && !b.isDir;
    });
    delta.upserts.reserve(items.size());
    for (UpsertItem &it : items)
        delta.upserts.push_back(std::move(it.rec));

    // Also advance USN anchor if volume supports it.
    if (const auto anchor = queryAnchor(root))
        delta.newAnchor = *anchor;
    return delta;
}

} // namespace accio::watch
