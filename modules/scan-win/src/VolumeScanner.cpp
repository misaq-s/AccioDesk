#include "accio/scan/VolumeScanner.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

// Read-only by construction: the only file system calls in this file are CreateFileW on folders
// with list access, GetFileInformationByHandle(Ex) and CloseHandle.

namespace accio::scan {

namespace {

using core::FileId;
using core::ScanIssue;
using core::ScanRecord;

constexpr std::size_t kBatchSize = 10000;
constexpr std::size_t kBufferBytes = 64 * 1024;
constexpr std::int64_t kFileTimeToUnixTicks = 116444736000000000LL;
constexpr DWORD kOnlineOnlyAttributes = FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_OPEN
                                        | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS;

/// Closes the handle when it goes out of scope.
class Handle {
public:
    Handle() = default;
    explicit Handle(HANDLE h) : m_h(h) {}
    Handle(const Handle &) = delete;
    Handle &operator=(const Handle &) = delete;
    ~Handle()
    {
        if (m_h != INVALID_HANDLE_VALUE)
            CloseHandle(m_h);
    }
    bool valid() const { return m_h != INVALID_HANDLE_VALUE; }
    HANDLE get() const { return m_h; }

private:
    HANDLE m_h = INVALID_HANDLE_VALUE;
};

/// Opens a folder for listing only. \p path has no \\?\ prefix; it is added here.
Handle openFolder(const std::wstring &path, DWORD extraFlags)
{
    const std::wstring full = L"\\\\?\\" + path;
    return Handle(CreateFileW(full.c_str(), FILE_LIST_DIRECTORY | SYNCHRONIZE,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                              OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | extraFlags, nullptr));
}

std::int64_t toUnixMs(std::int64_t fileTime)
{
    return (fileTime - kFileTimeToUnixTicks) / 10000;
}

std::int64_t toUnixMs(const FILETIME &ft)
{
    return toUnixMs(static_cast<std::int64_t>((static_cast<std::uint64_t>(ft.dwHighDateTime) << 32)
                                              | ft.dwLowDateTime));
}

std::uint32_t flagsOf(DWORD attributes)
{
    std::uint32_t flags = 0;
    if (attributes & FILE_ATTRIBUTE_HIDDEN)
        flags |= core::EntryFlags::Hidden;
    if (attributes & FILE_ATTRIBUTE_SYSTEM)
        flags |= core::EntryFlags::System;
    if (attributes & FILE_ATTRIBUTE_REPARSE_POINT)
        flags |= core::EntryFlags::ReparsePoint;
    if (attributes & kOnlineOnlyAttributes)
        flags |= core::EntryFlags::OnlineOnly;
    return flags;
}

ScanIssue issueOf(DWORD error)
{
    switch (error) {
    case ERROR_ACCESS_DENIED:
    case ERROR_SHARING_VIOLATION:
        return ScanIssue::AccessDenied;
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:
        return ScanIssue::NotFound;
    default:
        return ScanIssue::Other;
    }
}

/// Absolute path with back-slashes, without trailing separator (except "D:\").
/// Empty result: not a supported root (relative, UNC, or not a drive path).
std::wstring normalizeRoot(const std::filesystem::path &root)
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

/// One folder that still has to be listed.
struct Pending {
    std::wstring path;
    FileId fid;
};

/// Fields of a directory entry that both listing formats share.
struct Entry {
    const wchar_t *name;
    std::size_t nameLength;
    DWORD attributes;
    std::int64_t creationTime;
    std::int64_t lastWriteTime;
    std::int64_t size;
    FileId fid;
};

/// All state of one scan; nothing is shared between scans.
class Walker {
public:
    Walker(CategoryFn categoryOf, const core::IScopePolicy &policy, core::IScanSink &sink,
           const std::atomic<bool> &cancel)
        : m_categoryOf(categoryOf), m_policy(policy), m_sink(sink), m_cancel(cancel),
          m_buffer(kBufferBytes / sizeof(std::uint64_t))
    {
        m_batch.reserve(kBatchSize);
    }

    core::ScanSummary run(const std::filesystem::path &root);

private:
    enum class Format { Extended, Both };

    DWORD list(HANDLE folder, const Pending &parent);
    void handleEntry(const Entry &e, const Pending &parent);
    void add(ScanRecord &&record);
    void flush();
    bool readBlock(HANDLE folder, bool restart, DWORD &error);

    CategoryFn m_categoryOf;
    const core::IScopePolicy &m_policy;
    core::IScanSink &m_sink;
    const std::atomic<bool> &m_cancel;
    // uint64 elements keep the buffer 8-byte aligned for the Win32 structures.
    std::vector<std::uint64_t> m_buffer;
    std::vector<ScanRecord> m_batch;
    std::vector<Pending> m_stack;
    core::ScanSummary m_summary;
    Format m_format = Format::Extended;
    bool m_formatLocked = false;
    bool m_delivered = false;
};

void Walker::flush()
{
    if (m_batch.empty())
        return;
    m_sink.onRecords(std::span<const ScanRecord>(m_batch));
    m_batch.clear();
    m_delivered = true;
}

void Walker::add(ScanRecord &&record)
{
    m_batch.push_back(std::move(record));
    if (m_batch.size() >= kBatchSize)
        flush();
}

/// Reads the next block of entries into the buffer. error = 0 on success or at the end
/// (ERROR_NO_MORE_FILES gives false with error = 0).
bool Walker::readBlock(HANDLE folder, bool restart, DWORD &error)
{
    for (;;) {
        FILE_INFO_BY_HANDLE_CLASS cls;
        if (m_format == Format::Extended)
            cls = restart ? FileIdExtdDirectoryRestartInfo : FileIdExtdDirectoryInfo;
        else
            cls = restart ? FileIdBothDirectoryRestartInfo : FileIdBothDirectoryInfo;
        if (GetFileInformationByHandleEx(folder, cls, m_buffer.data(),
                                         static_cast<DWORD>(kBufferBytes))) {
            m_formatLocked = true;
            error = 0;
            return true;
        }
        const DWORD e = GetLastError();
        if (e == ERROR_NO_MORE_FILES) {
            error = 0;
            return false;
        }
        const bool unsupported = e == ERROR_INVALID_PARAMETER || e == ERROR_NOT_SUPPORTED;
        if (restart && !m_formatLocked && unsupported && m_format == Format::Extended) {
            m_format = Format::Both;
            continue;
        }
        error = e;
        return false;
    }
}

void Walker::handleEntry(const Entry &e, const Pending &parent)
{
    const std::u16string_view name(reinterpret_cast<const char16_t *>(e.name), e.nameLength);
    if (name == u"." || name == u"..")
        return;

    const bool isFolder = (e.attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    std::wstring childPath;
    if (isFolder) {
        childPath = parent.path;
        if (childPath.back() != L'\\')
            childPath += L'\\';
        childPath.append(e.name, e.nameLength);
        if (m_policy.skipReason(std::filesystem::path(childPath)) != core::SkipReason::None) {
            ++m_summary.skippedByPolicy;
            return;
        }
    }

    ScanRecord r;
    r.fid = e.fid;
    r.parentFid = parent.fid;
    r.name.assign(name);
    r.size = isFolder ? 0 : e.size;
    r.mtimeMs = toUnixMs(e.lastWriteTime);
    r.ctimeMs = toUnixMs(e.creationTime);
    r.category = isFolder ? core::Category::Folder
                          : (m_categoryOf ? m_categoryOf(name) : core::Category::Other);
    r.flags = flagsOf(e.attributes);
    add(std::move(r));

    if (!isFolder) {
        ++m_summary.files;
        return;
    }
    ++m_summary.folders;
    const bool enter = (e.attributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_RECALL_ON_OPEN))
                       == 0;
    if (enter)
        m_stack.push_back(Pending{std::move(childPath), e.fid});
}

/// Lists one folder. Returns 0 or the Win32 error that stopped the listing.
DWORD Walker::list(HANDLE folder, const Pending &parent)
{
    bool restart = true;
    for (;;) {
        DWORD error = 0;
        if (!readBlock(folder, restart, error))
            return error;
        restart = false;

        const auto *p = reinterpret_cast<const unsigned char *>(m_buffer.data());
        for (;;) {
            Entry e{};
            DWORD next = 0;
            if (m_format == Format::Extended) {
                const auto *x = reinterpret_cast<const FILE_ID_EXTD_DIR_INFO *>(p);
                e.name = x->FileName;
                e.nameLength = x->FileNameLength / sizeof(wchar_t);
                e.attributes = x->FileAttributes;
                e.creationTime = x->CreationTime.QuadPart;
                e.lastWriteTime = x->LastWriteTime.QuadPart;
                e.size = x->EndOfFile.QuadPart;
                std::memcpy(e.fid.bytes.data(), &x->FileId, e.fid.bytes.size());
                next = x->NextEntryOffset;
            } else {
                const auto *b = reinterpret_cast<const FILE_ID_BOTH_DIR_INFO *>(p);
                e.name = b->FileName;
                e.nameLength = b->FileNameLength / sizeof(wchar_t);
                e.attributes = b->FileAttributes;
                e.creationTime = b->CreationTime.QuadPart;
                e.lastWriteTime = b->LastWriteTime.QuadPart;
                e.size = b->EndOfFile.QuadPart;
                std::memcpy(e.fid.bytes.data(), &b->FileId.QuadPart, sizeof(b->FileId.QuadPart));
                next = b->NextEntryOffset;
            }
            handleEntry(e, parent);
            if (next == 0)
                break;
            p += next;
        }
    }
}

core::ScanSummary Walker::run(const std::filesystem::path &root)
{
    const std::wstring rootPath = normalizeRoot(root);
    if (rootPath.empty())
        return m_summary;

    // Reparse flag: open the link itself so that it can be refused, never its target.
    const Handle rootHandle = openFolder(rootPath, FILE_FLAG_OPEN_REPARSE_POINT);
    if (!rootHandle.valid())
        return m_summary;
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(rootHandle.get(), &info))
        return m_summary;
    if (!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
        return m_summary;

    ScanRecord rec;
    FILE_ID_INFO idInfo{};
    if (GetFileInformationByHandleEx(rootHandle.get(), FileIdInfo, &idInfo, sizeof(idInfo))) {
        std::memcpy(rec.fid.bytes.data(), idInfo.FileId.Identifier, rec.fid.bytes.size());
    } else {
        const std::uint64_t index = (static_cast<std::uint64_t>(info.nFileIndexHigh) << 32)
                                    | info.nFileIndexLow;
        for (std::size_t i = 0; i < 8; ++i)
            rec.fid.bytes[i] = static_cast<std::uint8_t>(index >> (8 * i));
    }
    rec.name.assign(reinterpret_cast<const char16_t *>(rootPath.data()), rootPath.size());
    rec.mtimeMs = toUnixMs(info.ftLastWriteTime);
    rec.ctimeMs = toUnixMs(info.ftCreationTime);
    rec.category = core::Category::Folder;
    rec.flags = flagsOf(info.dwFileAttributes) | core::EntryFlags::Root;
    const FileId rootFid = rec.fid;
    m_batch.push_back(std::move(rec));
    m_summary.rootOk = true;

    bool first = true;
    m_stack.push_back(Pending{rootPath, rootFid});
    while (!m_stack.empty()) {
        if (m_cancel.load()) {
            m_summary.cancelled = true;
            break;
        }
        const Pending cur = std::move(m_stack.back());
        m_stack.pop_back();

        DWORD error = 0;
        if (first) {
            error = list(rootHandle.get(), cur);
            if (error != 0 && !m_delivered) {
                // The root cannot be listed at all: report nothing, like a root that cannot open.
                m_batch.clear();
                return core::ScanSummary{};
            }
        } else {
            // Open the folder itself even if it became a link after it was listed: a link opened
            // this way lists as empty, so the scan can never leave the tree through it.
            const Handle h = openFolder(cur.path, FILE_FLAG_OPEN_REPARSE_POINT);
            error = h.valid() ? list(h.get(), cur) : GetLastError();
        }
        first = false;
        if (error != 0) {
            ++m_summary.unreadableFolders;
            m_sink.onUnreadable(std::filesystem::path(cur.path), issueOf(error), error);
        }
    }
    flush();
    return m_summary;
}

} // namespace

VolumeScanner::VolumeScanner(CategoryFn categoryOf) : m_categoryOf(categoryOf) {}

core::ScanSummary VolumeScanner::scan(const std::filesystem::path &root,
                                      const core::IScopePolicy &policy, core::IScanSink &sink,
                                      const std::atomic<bool> &cancel)
{
    Walker walker(m_categoryOf, policy, sink, cancel);
    return walker.run(root);
}

} // namespace accio::scan
