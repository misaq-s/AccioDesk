#pragma once

// In-memory fakes of the library store and the scanner, for view model tests.

#include "accio/core/IChangeSource.h"
#include "accio/core/IJournalSync.h"
#include "accio/core/ILibraryStore.h"
#include "accio/core/IScanner.h"
#include "accio/core/IScopePolicy.h"
#include "accio/ui/ScanPlan.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <climits>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace accio::test {

namespace rec {

inline core::FileId fid(std::uint64_t n)
{
    core::FileId f;
    for (int i = 0; i < 8; ++i)
        f.bytes[std::size_t(i)] = std::uint8_t(n >> (8 * i));
    return f;
}

inline core::ScanRecord root(std::u16string path, std::uint64_t n = 1)
{
    core::ScanRecord r;
    r.fid = fid(n);
    r.name = std::move(path);
    r.category = core::Category::Folder;
    r.flags = core::EntryFlags::Root;
    return r;
}

inline core::ScanRecord file(std::u16string name, std::uint64_t n, core::Category cat,
                             std::int64_t size = 0, std::int64_t mtimeMs = 0,
                             std::uint32_t flags = 0, std::uint64_t parent = 1)
{
    core::ScanRecord r;
    r.fid = fid(n);
    r.parentFid = fid(parent);
    r.name = std::move(name);
    r.size = size;
    r.mtimeMs = mtimeMs;
    r.category = cat;
    r.flags = flags;
    return r;
}

inline core::ScanRecord folder(std::u16string name, std::uint64_t n, std::uint64_t parent = 1)
{
    return file(std::move(name), n, core::Category::Folder, 0, 0, 0, parent);
}

} // namespace rec

/// Thread-safe in-memory store. Writer side: ILibraryWriter. Reader side: makeReader().
class FakeLibrary : public core::ILibraryWriter
{
public:
    struct Rec {
        core::EntryId id = 0;
        core::VolumeId volume = 0;
        core::EntryId parentId = 0;
        core::ScanRecord r;
    };

    // --- ILibraryWriter ---
    core::VolumeId beginVolume(const core::VolumeInfo &info) override
    {
        std::lock_guard lock(m_mutex);
        ++beginCalls;
        if (failBegin.count(info.rootPath))
            return 0;
        core::VolumeId id = 0;
        for (std::size_t i = 0; i < m_volumes.size(); ++i) {
            if (m_volumes[i].serial == info.serial && m_volumes[i].rootPath == info.rootPath
                && !m_removed.count(core::VolumeId(i + 1))) {
                id = core::VolumeId(i + 1);
            }
        }
        if (id == 0) {
            m_volumes.push_back(info);
            id = core::VolumeId(m_volumes.size());
        }
        for (auto it = m_recs.begin(); it != m_recs.end();) {
            if (it->second.volume == id)
                it = m_recs.erase(it);
            else
                ++it;
        }
        for (auto it = m_byFid.begin(); it != m_byFid.end();) {
            if (it->first.first == id)
                it = m_byFid.erase(it);
            else
                ++it;
        }
        m_journals.erase(id);
        return id;
    }

    bool appendBatch(core::VolumeId volume, std::span<const core::ScanRecord> batch) override
    {
        std::lock_guard lock(m_mutex);
        ++appendCalls;
        for (const core::ScanRecord &r : batch) {
            Rec rec;
            rec.id = m_nextId++;
            rec.volume = volume;
            rec.r = r;
            if (!r.parentFid.isNull()) {
                const auto it = m_byFid.find({volume, r.parentFid});
                rec.parentId = it == m_byFid.end() ? 0 : it->second;
            }
            m_byFid[{volume, r.fid}] = rec.id;
            m_recs[rec.id] = rec;
        }
        return true;
    }

    bool finishVolume(core::VolumeId volume) override
    {
        std::lock_guard lock(m_mutex);
        ++finishCalls;
        m_finished.push_back(volume);
        return true;
    }

    bool removeVolume(core::VolumeId volume) override
    {
        std::lock_guard lock(m_mutex);
        ++removeVolumeCalls;
        if (volume < 1 || std::size_t(volume) > m_volumes.size() || m_removed.count(volume))
            return false;
        m_removed.insert(volume);
        for (auto it = m_recs.begin(); it != m_recs.end();) {
            if (it->second.volume == volume)
                it = m_recs.erase(it);
            else
                ++it;
        }
        for (auto it = m_byFid.begin(); it != m_byFid.end();) {
            if (it->first.first == volume)
                it = m_byFid.erase(it);
            else
                ++it;
        }
        return true;
    }

    bool removeEntry(core::EntryId id) override
    {
        std::lock_guard lock(m_mutex);
        ++removeEntryCalls;
        const auto it = m_recs.find(id);
        if (it == m_recs.end() || it->second.r.category == core::Category::Folder)
            return false;
        m_byFid.erase({it->second.volume, it->second.r.fid});
        m_recs.erase(it);
        return true;
    }

    bool setVolumeJournal(core::VolumeId volume, const core::VolumeJournalAnchor &anchor) override
    {
        std::lock_guard lock(m_mutex);
        if (volume < 1 || std::size_t(volume) > m_volumes.size() || m_removed.count(volume))
            return false;
        m_journals[volume] = anchor;
        return true;
    }

    core::DeltaApplyResult applyDelta(const core::IndexDelta &delta) override
    {
        std::lock_guard lock(m_mutex);
        ++applyDeltaCalls;
        core::DeltaApplyResult result;
        if (delta.volume < 1 || std::size_t(delta.volume) > m_volumes.size()
            || m_removed.count(delta.volume)) {
            return result;
        }
        for (const core::FileId &folderFid : delta.removeSubtrees) {
            std::vector<core::FileId> stack{folderFid};
            while (!stack.empty()) {
                const core::FileId cur = stack.back();
                stack.pop_back();
                for (auto it = m_recs.begin(); it != m_recs.end();) {
                    if (it->second.volume == delta.volume && it->second.r.parentFid == cur) {
                        if (it->second.r.category == core::Category::Folder)
                            stack.push_back(it->second.r.fid);
                        result.touchedCategories |= (std::uint32_t{1} << int(it->second.r.category));
                        m_byFid.erase({delta.volume, it->second.r.fid});
                        it = m_recs.erase(it);
                        ++result.removed;
                    } else {
                        ++it;
                    }
                }
                const auto fit = m_byFid.find({delta.volume, cur});
                if (fit != m_byFid.end()) {
                    const auto rit = m_recs.find(fit->second);
                    if (rit != m_recs.end() && !(rit->second.r.flags & core::EntryFlags::Root)) {
                        result.touchedCategories |= (std::uint32_t{1} << int(rit->second.r.category));
                        m_recs.erase(rit);
                        m_byFid.erase(fit);
                        ++result.removed;
                    }
                }
            }
        }
        for (const core::FileId &fileFid : delta.removeFiles) {
            const auto fit = m_byFid.find({delta.volume, fileFid});
            if (fit == m_byFid.end())
                continue;
            const auto rit = m_recs.find(fit->second);
            if (rit != m_recs.end() && rit->second.r.category != core::Category::Folder) {
                result.touchedCategories |= (std::uint32_t{1} << int(rit->second.r.category));
                m_recs.erase(rit);
                m_byFid.erase(fit);
                ++result.removed;
            }
        }
        for (const core::FolderRefresh &fr : delta.refreshedFolders) {
            std::set<core::FileId> keep(fr.currentDirectFids.begin(), fr.currentDirectFids.end());
            std::vector<core::FileId> deadSubs;
            for (auto it = m_recs.begin(); it != m_recs.end();) {
                if (it->second.volume == delta.volume && it->second.r.parentFid == fr.folderFid
                    && keep.count(it->second.r.fid) == 0
                    && !(it->second.r.flags & core::EntryFlags::Root)) {
                    if (it->second.r.category == core::Category::Folder) {
                        deadSubs.push_back(it->second.r.fid);
                        ++it;
                    } else {
                        result.touchedCategories |= (std::uint32_t{1} << int(it->second.r.category));
                        m_byFid.erase({delta.volume, it->second.r.fid});
                        it = m_recs.erase(it);
                        ++result.removed;
                    }
                } else {
                    ++it;
                }
            }
            for (const core::FileId &sub : deadSubs) {
                std::vector<core::FileId> stack{sub};
                while (!stack.empty()) {
                    const core::FileId cur = stack.back();
                    stack.pop_back();
                    for (auto it = m_recs.begin(); it != m_recs.end();) {
                        if (it->second.volume == delta.volume && it->second.r.parentFid == cur) {
                            if (it->second.r.category == core::Category::Folder)
                                stack.push_back(it->second.r.fid);
                            result.touchedCategories |= (std::uint32_t{1} << int(it->second.r.category));
                            m_byFid.erase({delta.volume, it->second.r.fid});
                            it = m_recs.erase(it);
                            ++result.removed;
                        } else {
                            ++it;
                        }
                    }
                    const auto fit = m_byFid.find({delta.volume, cur});
                    if (fit != m_byFid.end()) {
                        const auto rit = m_recs.find(fit->second);
                        if (rit != m_recs.end()) {
                            result.touchedCategories |= (std::uint32_t{1} << int(rit->second.r.category));
                            m_recs.erase(rit);
                            m_byFid.erase(fit);
                            ++result.removed;
                        }
                    }
                }
            }
        }
        for (const core::ScanRecord &r : delta.upserts) {
            const auto fit = m_byFid.find({delta.volume, r.fid});
            core::EntryId parentId = 0;
            if (!r.parentFid.isNull()) {
                const auto pit = m_byFid.find({delta.volume, r.parentFid});
                parentId = pit == m_byFid.end() ? 0 : pit->second;
            }
            if (fit != m_byFid.end()) {
                Rec &existing = m_recs[fit->second];
                result.touchedCategories |= (std::uint32_t{1} << int(existing.r.category));
                existing.parentId = parentId;
                existing.r = r;
            } else {
                Rec rec;
                rec.id = m_nextId++;
                rec.volume = delta.volume;
                rec.parentId = parentId;
                rec.r = r;
                m_byFid[{delta.volume, r.fid}] = rec.id;
                m_recs[rec.id] = std::move(rec);
            }
            result.touchedCategories |= (std::uint32_t{1} << int(r.category));
            ++result.upserted;
        }
        if (delta.newAnchor)
            m_journals[delta.volume] = *delta.newAnchor;
        result.ok = true;
        return result;
    }

    std::optional<core::FileId> findFileIdByPath(core::VolumeId volume,
                                                   std::span<const std::u16string> segments) override
    {
        std::lock_guard lock(m_mutex);
        core::FileId cur;
        bool foundRoot = false;
        for (const auto &[id, rec] : m_recs) {
            if (rec.volume == volume && (rec.r.flags & core::EntryFlags::Root)) {
                cur = rec.r.fid;
                foundRoot = true;
                break;
            }
        }
        if (!foundRoot)
            return std::nullopt;
        for (const std::u16string &seg : segments) {
            bool matched = false;
            for (const auto &[id, rec] : m_recs) {
                if (rec.volume == volume && rec.r.parentFid == cur && rec.r.name == seg) {
                    cur = rec.r.fid;
                    matched = true;
                    break;
                }
            }
            if (!matched)
                return std::nullopt;
        }
        return cur;
    }

    /// A writer object for the controller's makeWriter; it forwards to this store.
    std::unique_ptr<core::ILibraryWriter> makeWriter()
    {
        ++writersCreated;
        return std::make_unique<Forwarder>(*this);
    }

    std::unique_ptr<core::ILibraryReader> makeReader() { return std::make_unique<Reader>(*this); }

    /// Test helper: store records directly (one volume, no scan).
    core::VolumeId seed(const core::VolumeInfo &info, const std::vector<core::ScanRecord> &records)
    {
        const core::VolumeId id = beginVolume(info);
        appendBatch(id, records);
        finishVolume(id);
        return id;
    }

    std::vector<core::VolumeId> finishedVolumes() const
    {
        std::lock_guard lock(m_mutex);
        return m_finished;
    }

    std::set<std::u16string> failBegin; ///< root paths for which beginVolume returns 0
    std::atomic<int> beginCalls{0};
    std::atomic<int> appendCalls{0};
    std::atomic<int> finishCalls{0};
    std::atomic<int> writersCreated{0};
    std::atomic<int> writersDestroyed{0};
    std::atomic<int> removeVolumeCalls{0};
    std::atomic<int> removeEntryCalls{0};
    std::atomic<int> applyDeltaCalls{0};
    std::atomic<int> openViewCalls{0};
    /// While false, removeVolume/removeEntry of a writer made by makeWriter() wait (a test holds
    /// a maintenance job with it).
    std::atomic<bool> maintenanceOpen{true};
    std::atomic<int> rowsCalls{0};  ///< calls of IEntryView::rows()
    /// While false, every view reports ready() == false and returns nothing for rows from
    /// position 256 on (like a real view whose background pass has not got that far).
    std::atomic<bool> viewsReady{true};
    std::vector<std::int64_t> rowsFirsts; ///< `first` argument of every rows() call (under lock)

    std::vector<std::int64_t> rowsFirstArguments() const
    {
        std::lock_guard lock(m_mutex);
        return rowsFirsts;
    }

    // --- search fake ---
    /// The name text engine for the fake search. A hook, so that tests which do not search need not
    /// include the engine (its namespace name clashes with helpers in some test files).
    std::function<std::u16string(const std::u16string &)> matchKeyFn;
    std::function<std::u16string(const std::u16string &)> sortKeyFn;
    std::u16string matchKey(const std::u16string &s) const { return matchKeyFn ? matchKeyFn(s) : s; }
    std::u16string sortKey(const std::u16string &s) const { return sortKeyFn ? sortKeyFn(s) : s; }

    /// While false, search() waits until its cancel flag is set (a test holds a slow search).
    std::atomic<bool> searchOpen{true};
    /// When true, every file matches whatever the text is (a result row whose name has no match).
    std::atomic<bool> searchMatchesEverything{false};
    std::atomic<int> searchEntered{0};  ///< calls of search() that started
    std::atomic<int> searchFinished{0}; ///< calls of search() that returned

    std::vector<core::SearchSpec> searchSpecs() const
    {
        std::lock_guard lock(m_mutex);
        return m_searchSpecs;
    }
    /// Per finished search call: the value of the cancel flag when the call returned.
    std::vector<bool> searchCancelFlags() const
    {
        std::lock_guard lock(m_mutex);
        return m_searchCancelFlags;
    }

private:
    class Forwarder : public core::ILibraryWriter
    {
    public:
        explicit Forwarder(FakeLibrary &lib) : m_lib(lib) {}
        ~Forwarder() override { ++m_lib.writersDestroyed; }
        core::VolumeId beginVolume(const core::VolumeInfo &info) override
        {
            return m_lib.beginVolume(info);
        }
        bool appendBatch(core::VolumeId v, std::span<const core::ScanRecord> b) override
        {
            return m_lib.appendBatch(v, b);
        }
        bool finishVolume(core::VolumeId v) override { return m_lib.finishVolume(v); }
        bool removeVolume(core::VolumeId v) override
        {
            waitForGate();
            return m_lib.removeVolume(v);
        }
        bool removeEntry(core::EntryId id) override
        {
            waitForGate();
            return m_lib.removeEntry(id);
        }
        bool setVolumeJournal(core::VolumeId v, const core::VolumeJournalAnchor &a) override
        {
            return m_lib.setVolumeJournal(v, a);
        }
        core::DeltaApplyResult applyDelta(const core::IndexDelta &d) override
        {
            return m_lib.applyDelta(d);
        }
        std::optional<core::FileId> findFileIdByPath(core::VolumeId v,
                                                       std::span<const std::u16string> s) override
        {
            return m_lib.findFileIdByPath(v, s);
        }

    private:
        void waitForGate() const
        {
            while (!m_lib.maintenanceOpen.load())
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        FakeLibrary &m_lib;
    };

    class View : public core::IEntryView
    {
    public:
        View(FakeLibrary &lib, core::ViewSpec spec) : m_lib(lib), m_spec(spec) { refresh(); }

        std::int64_t rowCount() const override { return std::int64_t(m_ids.size()); }

        bool ready() const override { return m_lib.viewsReady.load(); }

        std::vector<core::EntryRow> rows(std::int64_t first, int count) override
        {
            ++m_lib.rowsCalls;
            std::lock_guard lock(m_lib.m_mutex);
            m_lib.rowsFirsts.push_back(first);
            std::vector<core::EntryRow> out;
            if (first >= 256 && !m_lib.viewsReady.load())
                return out;
            for (std::int64_t i = first; i < first + count && i < std::int64_t(m_ids.size()); ++i) {
                if (i < 0)
                    continue;
                const auto it = m_lib.m_recs.find(m_ids[std::size_t(i)]);
                if (it == m_lib.m_recs.end())
                    continue;
                const Rec &rec = it->second;
                core::EntryRow row;
                row.id = rec.id;
                row.volume = rec.volume;
                row.name = rec.r.name;
                row.size = rec.r.size;
                row.mtimeMs = rec.r.mtimeMs;
                row.category = rec.r.category;
                row.flags = rec.r.flags;
                out.push_back(std::move(row));
            }
            return out;
        }

        void refresh() override
        {
            std::lock_guard lock(m_lib.m_mutex);
            std::vector<const Rec *> match;
            for (const auto &[id, rec] : m_lib.m_recs) {
                const bool ok = (m_spec.category ? rec.r.category == *m_spec.category
                                                 : rec.r.category != core::Category::Folder)
                    && (m_spec.modifiedSinceMs <= 0 || rec.r.mtimeMs >= m_spec.modifiedSinceMs);
                if (ok)
                    match.push_back(&rec);
            }
            const core::SortOrder order = m_spec.order;
            // Ties are broken by the id in the same direction as the primary key.
            std::sort(match.begin(), match.end(), [order](const Rec *a, const Rec *b) {
                using core::SortOrder;
                const bool descending = order == SortOrder::NameDescending
                    || order == SortOrder::NewestFirst || order == SortOrder::LargestFirst;
                int cmp = 0;
                if (order == SortOrder::NameAscending || order == SortOrder::NameDescending) {
                    cmp = a->r.name < b->r.name ? -1 : (a->r.name > b->r.name ? 1 : 0);
                } else if (order == SortOrder::NewestFirst || order == SortOrder::OldestFirst) {
                    cmp = a->r.mtimeMs < b->r.mtimeMs ? -1 : (a->r.mtimeMs > b->r.mtimeMs ? 1 : 0);
                } else {
                    cmp = a->r.size < b->r.size ? -1 : (a->r.size > b->r.size ? 1 : 0);
                }
                if (cmp == 0)
                    cmp = a->id < b->id ? -1 : (a->id > b->id ? 1 : 0);
                return descending ? cmp > 0 : cmp < 0;
            });
            m_ids.clear();
            for (const Rec *rec : match)
                m_ids.push_back(rec->id);
        }

    private:
        FakeLibrary &m_lib;
        core::ViewSpec m_spec;
        std::vector<core::EntryId> m_ids;
    };

    class Reader : public core::ILibraryReader
    {
    public:
        explicit Reader(FakeLibrary &lib) : m_lib(lib) {}

        core::LibraryCounts counts() override
        {
            std::lock_guard lock(m_lib.m_mutex);
            core::LibraryCounts c;
            for (const auto &[id, rec] : m_lib.m_recs) {
                const auto i = std::size_t(rec.r.category);
                ++c.entries[i];
                c.bytes[i] += rec.r.size;
            }
            return c;
        }

        std::unique_ptr<core::IEntryView> openView(const core::ViewSpec &spec) override
        {
            ++m_lib.openViewCalls;
            return std::make_unique<View>(m_lib, spec);
        }

        std::u16string fullPath(core::EntryId id) override
        {
            std::lock_guard lock(m_lib.m_mutex);
            std::vector<const std::u16string *> parts;
            core::EntryId cur = id;
            while (cur != 0) {
                const auto it = m_lib.m_recs.find(cur);
                if (it == m_lib.m_recs.end())
                    return {};
                parts.push_back(&it->second.r.name);
                if (it->second.parentId == 0 && !it->second.r.parentFid.isNull())
                    return {}; // parent unknown
                cur = it->second.parentId;
            }
            std::u16string path;
            for (auto it = parts.rbegin(); it != parts.rend(); ++it) {
                if (!path.empty() && path.back() != u'\\')
                    path += u'\\';
                path += **it;
            }
            return path;
        }

        core::SearchResult search(const core::SearchSpec &spec,
                                  const std::atomic<bool> &cancel) override
        {
            {
                std::lock_guard lock(m_lib.m_mutex);
                m_lib.m_searchSpecs.push_back(spec);
            }
            ++m_lib.searchEntered;
            while (!m_lib.searchOpen.load() && !cancel.load())
                std::this_thread::sleep_for(std::chrono::milliseconds(1));

            core::SearchResult result;
            if (cancel.load()) {
                result.cancelled = true;
            } else {
                runSearch(spec, result);
                result.cancelled = cancel.load();
            }
            {
                std::lock_guard lock(m_lib.m_mutex);
                m_lib.m_searchCancelFlags.push_back(cancel.load());
            }
            ++m_lib.searchFinished;
            return result;
        }

        std::vector<core::VolumeSummary> volumes() override
        {
            std::lock_guard lock(m_lib.m_mutex);
            std::vector<core::VolumeSummary> out;
            for (std::size_t i = 0; i < m_lib.m_volumes.size(); ++i) {
                const auto id = core::VolumeId(i + 1);
                if (m_lib.m_removed.count(id))
                    continue;
                core::VolumeSummary v;
                v.id = id;
                v.info = m_lib.m_volumes[i];
                v.scanComplete = std::find(m_lib.m_finished.begin(), m_lib.m_finished.end(), id)
                    != m_lib.m_finished.end();
                if (const auto jit = m_lib.m_journals.find(id); jit != m_lib.m_journals.end())
                    v.journal = jit->second;
                for (const auto &[eid, rec] : m_lib.m_recs) {
                    if (rec.volume != id)
                        continue;
                    const auto c = std::size_t(rec.r.category);
                    ++v.counts.entries[c];
                    v.counts.bytes[c] += rec.r.size;
                }
                out.push_back(std::move(v));
            }
            std::sort(out.begin(), out.end(), [](const auto &a, const auto &b) {
                return a.info.rootPath < b.info.rootPath;
            });
            return out;
        }

        std::vector<core::FolderStamp> folderStamps(core::VolumeId volume) override
        {
            std::lock_guard lock(m_lib.m_mutex);
            std::vector<core::FolderStamp> out;
            for (const auto &[id, rec] : m_lib.m_recs) {
                if (rec.volume != volume || rec.r.category != core::Category::Folder)
                    continue;
                core::FolderStamp s;
                s.fid = rec.r.fid;
                s.mtimeMs = rec.r.mtimeMs;
                if (!(rec.r.flags & core::EntryFlags::Root))
                    s.relativePath = rec.r.name;
                out.push_back(std::move(s));
            }
            return out;
        }

        std::optional<core::FileId> entryFileId(core::EntryId id) override
        {
            std::lock_guard lock(m_lib.m_mutex);
            const auto it = m_lib.m_recs.find(id);
            if (it == m_lib.m_recs.end())
                return std::nullopt;
            return it->second.r.fid;
        }

    private:
        /// Brute force: every word of the match key of the text must be inside the match key of
        /// the name; rows in sort key order, then id; scan roots never match, and folders match
        /// only when spec.includeFolders is true.
        void runSearch(const core::SearchSpec &spec, core::SearchResult &result)
        {
            std::vector<std::u16string> words;
            const std::u16string textKey = m_lib.matchKey(spec.text);
            for (std::size_t pos = 0; pos < textKey.size();) {
                const std::size_t space = textKey.find(u' ', pos);
                const std::size_t end = space == std::u16string::npos ? textKey.size() : space;
                if (end > pos)
                    words.push_back(textKey.substr(pos, end - pos));
                pos = end + 1;
            }
            if (words.empty())
                return;

            struct Hit {
                std::u16string sortKey;
                const Rec *rec;
            };
            std::vector<Hit> hits;
            std::lock_guard lock(m_lib.m_mutex);
            for (const auto &[id, rec] : m_lib.m_recs) {
                if (rec.r.flags & core::EntryFlags::Root)
                    continue;
                if (rec.r.category == core::Category::Folder && !spec.includeFolders)
                    continue;
                const std::u16string key = m_lib.matchKey(rec.r.name);
                const bool all = std::all_of(words.begin(), words.end(), [&key](const auto &w) {
                    return key.find(w) != std::u16string::npos;
                });
                if (!all && !m_lib.searchMatchesEverything)
                    continue;
                ++result.matches[std::size_t(rec.r.category)];
                const bool wanted = spec.categoryMask != 0
                    ? (spec.categoryMask & (std::uint32_t{1} << int(rec.r.category))) != 0
                    : (!spec.category || *spec.category == rec.r.category);
                if (wanted)
                    hits.push_back({m_lib.sortKey(rec.r.name), &rec});
            }
            std::sort(hits.begin(), hits.end(), [](const Hit &a, const Hit &b) {
                return a.sortKey != b.sortKey ? a.sortKey < b.sortKey : a.rec->id < b.rec->id;
            });
            result.truncated = hits.size() > std::size_t(spec.limit);
            for (std::size_t i = 0; i < hits.size() && i < std::size_t(spec.limit); ++i) {
                const Rec &rec = *hits[i].rec;
                core::EntryRow row;
                row.id = rec.id;
                row.volume = rec.volume;
                row.name = rec.r.name;
                row.size = rec.r.size;
                row.mtimeMs = rec.r.mtimeMs;
                row.category = rec.r.category;
                row.flags = rec.r.flags;
                result.rows.push_back(std::move(row));
            }
        }

        FakeLibrary &m_lib;
    };

    mutable std::mutex m_mutex;
    std::vector<core::SearchSpec> m_searchSpecs;
    std::vector<bool> m_searchCancelFlags;
    std::vector<core::VolumeInfo> m_volumes;
    std::map<core::EntryId, Rec> m_recs;
    std::map<std::pair<core::VolumeId, core::FileId>, core::EntryId> m_byFid;
    std::vector<core::VolumeId> m_finished;
    std::set<core::VolumeId> m_removed;
    std::map<core::VolumeId, core::VolumeJournalAnchor> m_journals;
    core::EntryId m_nextId = 1;
};

/// Delivers prepared batches. Batch i is delivered only while i < allowedBatches, so a test can
/// hold the scan between batches and observe the Scanning state.
class FakeScanner : public core::IScanner
{
public:
    using Batches = std::vector<std::vector<core::ScanRecord>>;

    Batches batches;                  ///< used for every root without an entry in perRoot
    std::map<std::filesystem::path, Batches> perRoot;
    std::int64_t unreadablePerRoot = 0;
    std::atomic<int> allowedBatches{INT_MAX};
    std::atomic<int> scanCalls{0};
    std::atomic<int> batchesDelivered{0};
    std::atomic<const core::IScopePolicy *> lastPolicy{nullptr};

    std::vector<std::filesystem::path> scannedRoots() const
    {
        std::lock_guard lock(m_rootsMutex);
        return m_scannedRoots;
    }

    core::ScanSummary scan(const std::filesystem::path &root, const core::IScopePolicy &policy,
                           core::IScanSink &sink, const std::atomic<bool> &cancel) override
    {
        lastPolicy = &policy;
        {
            std::lock_guard lock(m_rootsMutex);
            m_scannedRoots.push_back(root);
        }
        ++scanCalls;
        const auto found = perRoot.find(root);
        const Batches &plan = found == perRoot.end() ? batches : found->second;
        core::ScanSummary summary;
        summary.rootOk = true;
        for (std::int64_t i = 0; i < unreadablePerRoot; ++i)
            sink.onUnreadable(root / std::to_string(i), core::ScanIssue::AccessDenied, 5);
        summary.unreadableFolders = unreadablePerRoot;
        for (std::size_t i = 0; i < plan.size(); ++i) {
            while (int(i) >= allowedBatches.load() && !cancel.load())
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            if (cancel.load()) {
                summary.cancelled = true;
                return summary;
            }
            sink.onRecords(plan[i]);
            ++batchesDelivered;
            for (const core::ScanRecord &r : plan[i]) {
                if (r.category != core::Category::Folder)
                    ++summary.files;
            }
        }
        return summary;
    }

private:
    mutable std::mutex m_rootsMutex;
    std::vector<std::filesystem::path> m_scannedRoots;
};

class AllowAllPolicy : public core::IScopePolicy
{
public:
    core::SkipReason skipReason(const std::filesystem::path &) const override
    {
        return core::SkipReason::None;
    }
};

/// A scan plan whose drives, choices and policy a test sets directly.
class FakeScanPlan : public ui::IScanPlan
{
public:
    std::vector<ui::DriveChoice> driveList;
    std::shared_ptr<const core::IScopePolicy> currentPolicy = std::make_shared<AllowAllPolicy>();
    int policyCalls = 0;
    bool saveFails = false;

    std::vector<ui::DriveChoice> drives() override { return driveList; }

    bool setIncluded(const std::u16string &rootPath, bool included) override
    {
        if (saveFails)
            return false;
        for (ui::DriveChoice &d : driveList) {
            if (d.root.volume.rootPath == rootPath)
                d.included = included;
        }
        return true;
    }

    std::shared_ptr<const core::IScopePolicy> policy() override
    {
        ++policyCalls;
        return currentPolicy;
    }
};

/// Disk space of volumes by root path, for LibraryController::Services::diskSpace.
class FakeDiskSpace
{
public:
    struct Space {
        std::uint64_t total = 0;
        std::uint64_t free = 0;
    };
    std::map<std::u16string, Space> volumes; ///< roots not in the map fail
    std::vector<std::u16string> asked;

    bool operator()(const std::u16string &rootPath, std::uint64_t &total, std::uint64_t &free)
    {
        asked.push_back(rootPath);
        const auto it = volumes.find(rootPath);
        if (it == volumes.end())
            return false;
        total = it->second.total;
        free = it->second.free;
        return true;
    }
};

class FakeChangeSource : public core::IChangeSource
{
public:
    core::IChangeSink *sink = nullptr;
    std::vector<std::vector<std::pair<core::VolumeId, std::filesystem::path>>> watchHistory;
    int stopCalls = 0;

    void setWatchedVolumes(std::span<const std::pair<core::VolumeId, std::filesystem::path>> roots) override
    {
        std::lock_guard lock(m_mutex);
        watchHistory.emplace_back(roots.begin(), roots.end());
    }

    void stop() override
    {
        std::lock_guard lock(m_mutex);
        ++stopCalls;
    }

    std::vector<std::pair<core::VolumeId, std::filesystem::path>> lastWatched() const
    {
        std::lock_guard lock(m_mutex);
        return watchHistory.empty() ? std::vector<std::pair<core::VolumeId, std::filesystem::path>>{}
                                    : watchHistory.back();
    }

private:
    mutable std::mutex m_mutex;
};

class FakeJournalSync : public core::IJournalSync
{
public:
    std::map<std::filesystem::path, core::VolumeJournalAnchor> anchors;
    std::map<core::VolumeId, core::CatchUpResult> catchUpResults;
    std::map<core::VolumeId, core::CatchUpResult> mtimeResults;
    std::function<core::IndexDelta(core::VolumeId,
                                   std::span<const std::u16string>,
                                   std::span<const std::u16string>)>
        resolveFn;
    std::atomic<int> catchUpCalls{0};
    std::atomic<int> mtimeCalls{0};
    std::atomic<int> resolveCalls{0};
    std::atomic<int> delayMs{0};
    std::atomic<bool> catchUpOpen{true};
    std::atomic<bool> catchUpSawCancel{false};

    std::optional<core::VolumeJournalAnchor> queryAnchor(const std::filesystem::path &root) override
    {
        const auto it = anchors.find(root);
        if (it == anchors.end())
            return std::nullopt;
        return it->second;
    }

    core::CatchUpResult computeCatchUp(core::VolumeId volume,
                                         const std::filesystem::path &,
                                         const core::VolumeJournalAnchor &,
                                         const core::IScopePolicy &,
                                         const std::atomic<bool> &cancel) override
    {
        ++catchUpCalls;
        while (!catchUpOpen.load() && !cancel.load())
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        if (delayMs.load() > 0 && !cancel.load())
            std::this_thread::sleep_for(std::chrono::milliseconds(delayMs.load()));
        if (cancel.load()) {
            catchUpSawCancel = true;
            return {core::CatchUpStatus::Cancelled, {}};
        }
        const auto it = catchUpResults.find(volume);
        return it == catchUpResults.end() ? core::CatchUpResult{core::CatchUpStatus::UpToDate, {}}
                                          : it->second;
    }

    core::CatchUpResult computeFolderMtimeCatchUp(core::VolumeId volume,
                                                    const std::filesystem::path &,
                                                    std::span<const core::FolderStamp>,
                                                    const core::IScopePolicy &,
                                                    const std::atomic<bool> &cancel) override
    {
        ++mtimeCalls;
        if (delayMs.load() > 0 && !cancel.load())
            std::this_thread::sleep_for(std::chrono::milliseconds(delayMs.load()));
        const auto it = mtimeResults.find(volume);
        return it == mtimeResults.end() ? core::CatchUpResult{core::CatchUpStatus::UpToDate, {}}
                                          : it->second;
    }

    core::IndexDelta resolvePaths(
        core::VolumeId volume,
        const std::filesystem::path &,
        std::span<const std::u16string> changedRelPaths,
        std::span<const std::u16string> removedRelPaths,
        const core::IScopePolicy &,
        const std::function<std::optional<core::FileId>(std::span<const std::u16string>)> &,
        std::vector<std::u16string> &,
        const std::atomic<bool> &) override
    {
        ++resolveCalls;
        if (resolveFn)
            return resolveFn(volume, changedRelPaths, removedRelPaths);
        return {.volume = volume};
    }
};

class FakeChangeCoalescer : public core::IChangeCoalescer
{
public:
    void push(std::span<const core::RawFsEvent> events,
              const std::unordered_map<core::VolumeId, std::filesystem::path> &,
              const core::IScopePolicy *) override
    {
        for (const auto &ev : events) {
            auto &b = m_pending[ev.volume];
            b.volume = ev.volume;
            if (ev.kind == core::RawChangeKind::Removed || ev.kind == core::RawChangeKind::RenamedOld)
                b.removedRelPaths.push_back(ev.relativePath);
            else
                b.changedRelPaths.push_back(ev.relativePath);
        }
    }

    bool hasPending() const noexcept override { return !m_pending.empty(); }

    std::vector<core::CoalescedVolumeBatch> takePending() override
    {
        std::vector<core::CoalescedVolumeBatch> out;
        for (auto &[vol, b] : m_pending)
            out.push_back(std::move(b));
        m_pending.clear();
        return out;
    }

    void clearVolume(core::VolumeId volume) override { m_pending.erase(volume); }

    void scheduleRetries(core::VolumeId, std::span<const std::u16string>, std::int64_t) override {}
    std::vector<core::CoalescedVolumeBatch> takeDueRetries(std::int64_t) override { return {}; }
    int nextRetryDelayMs(std::int64_t) const noexcept override { return -1; }

private:
    std::map<core::VolumeId, core::CoalescedVolumeBatch> m_pending;
};

} // namespace accio::test
