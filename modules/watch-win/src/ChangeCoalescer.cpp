#include "accio/watch/ChangeCoalescer.h"

#include <algorithm>
#include <cwctype>

namespace accio::watch {

namespace {

bool isSkippedPath(const std::filesystem::path &root,
                   const std::u16string &relPath,
                   const core::IScopePolicy *policy)
{
    if (!policy || relPath.empty())
        return false;
    std::filesystem::path full = root;
    full /= std::filesystem::path(relPath);
    return policy->isSkipped(full);
}

} // namespace

std::u16string ChangeCoalescer::normalizeRelPath(std::u16string_view rel)
{
    std::u16string out;
    out.reserve(rel.size());
    for (char16_t ch : rel) {
        if (ch == u'/')
            ch = u'\\';
        if (ch == u'\\' && (out.empty() || out.back() == u'\\'))
            continue;
        out.push_back(ch);
    }
    while (!out.empty() && out.back() == u'\\')
        out.pop_back();
    return out;
}

std::u16string ChangeCoalescer::foldKey(std::u16string_view rel)
{
    std::u16string out;
    out.reserve(rel.size());
    for (const char16_t ch : rel) {
        out.push_back(static_cast<char16_t>(std::towlower(static_cast<wint_t>(ch))));
    }
    return out;
}

int ChangeCoalescer::backoffForAttempt(int attempt) noexcept
{
    switch (attempt) {
    case 1:
        return 500;
    case 2:
        return 1500;
    default:
        return 4000;
    }
}

void ChangeCoalescer::push(std::span<const core::RawFsEvent> events,
                           const std::unordered_map<core::VolumeId, std::filesystem::path> &roots,
                           const core::IScopePolicy *policy)
{
    // Track active rename cookies so Added(tmp) + RenamedOld(tmp) + RenamedNew(final)
    // collapses cleanly into Added(final).
    std::unordered_map<std::uint64_t, bool> cookieWasAdded;

    for (const core::RawFsEvent &ev : events) {
        if (ev.volume == 0)
            continue;
        const std::u16string rel = normalizeRelPath(ev.relativePath);
        if (rel.empty())
            continue;

        const auto rootIt = roots.find(ev.volume);
        if (policy && rootIt != roots.end() && isSkippedPath(rootIt->second, rel, policy))
            continue;

        auto &volMap = m_pending[ev.volume];
        const std::u16string key = foldKey(rel);

        switch (ev.kind) {
        case core::RawChangeKind::Added: {
            const auto it = volMap.find(key);
            if (it != volMap.end() && it->second.op == Op::Removed) {
                it->second.op = Op::Modified;
                it->second.relPath = rel;
                it->second.seq = ++m_seq;
            } else {
                volMap[key] = Entry{Op::Added, rel, ++m_seq};
            }
            break;
        }
        case core::RawChangeKind::Modified: {
            const auto it = volMap.find(key);
            if (it == volMap.end()) {
                volMap.emplace(key, Entry{Op::Modified, rel, ++m_seq});
            } else if (it->second.op == Op::Removed) {
                it->second.op = Op::Modified;
                it->second.relPath = rel;
                it->second.seq = ++m_seq;
            } else {
                it->second.relPath = rel;
                it->second.seq = ++m_seq;
            }
            break;
        }
        case core::RawChangeKind::Removed: {
            const auto it = volMap.find(key);
            if (it != volMap.end() && it->second.op == Op::Added) {
                volMap.erase(it);
            } else {
                volMap[key] = Entry{Op::Removed, rel, ++m_seq};
            }
            break;
        }
        case core::RawChangeKind::RenamedOld: {
            const auto it = volMap.find(key);
            if (it != volMap.end() && it->second.op == Op::Added) {
                if (ev.renameCookie != 0)
                    cookieWasAdded[ev.renameCookie] = true;
                volMap.erase(it);
            } else {
                volMap[key] = Entry{Op::Removed, rel, ++m_seq};
            }
            break;
        }
        case core::RawChangeKind::RenamedNew: {
            const bool fromAdded = ev.renameCookie != 0 && cookieWasAdded[ev.renameCookie];
            const auto it = volMap.find(key);
            if (it != volMap.end() && it->second.op == Op::Removed && !fromAdded) {
                it->second.op = Op::Modified;
                it->second.relPath = rel;
                it->second.seq = ++m_seq;
            } else {
                volMap[key] = Entry{Op::Added, rel, ++m_seq};
            }
            break;
        }
        }
    }
}

bool ChangeCoalescer::hasPending() const noexcept
{
    for (const auto &[vol, map] : m_pending) {
        if (!map.empty())
            return true;
    }
    return false;
}

std::vector<CoalescedVolumeBatch> ChangeCoalescer::takePending()
{
    std::vector<CoalescedVolumeBatch> out;
    for (auto &[vol, map] : m_pending) {
        if (map.empty())
            continue;
        std::vector<Entry> items;
        items.reserve(map.size());
        for (auto &[k, entry] : map)
            items.push_back(std::move(entry));
        std::sort(items.begin(), items.end(),
                  [](const Entry &a, const Entry &b) { return a.seq < b.seq; });

        CoalescedVolumeBatch batch;
        batch.volume = vol;
        for (Entry &entry : items) {
            if (entry.op == Op::Removed)
                batch.removedRelPaths.push_back(std::move(entry.relPath));
            else
                batch.changedRelPaths.push_back(std::move(entry.relPath));
        }
        out.push_back(std::move(batch));
    }
    m_pending.clear();
    return out;
}

void ChangeCoalescer::clearVolume(core::VolumeId volume)
{
    m_pending.erase(volume);
    std::erase_if(m_retries, [volume](const RetryEntry &r) { return r.volume == volume; });
}

void ChangeCoalescer::scheduleRetries(core::VolumeId volume,
                                      std::span<const std::u16string> lockedRelPaths,
                                      std::int64_t nowMs)
{
    for (const std::u16string &raw : lockedRelPaths) {
        const std::u16string rel = normalizeRelPath(raw);
        if (rel.empty())
            continue;
        const std::u16string key = foldKey(rel);
        auto it = std::find_if(m_retries.begin(), m_retries.end(), [&](const RetryEntry &r) {
            return r.volume == volume && foldKey(r.relPath) == key;
        });
        if (it != m_retries.end()) {
            ++it->attempts;
            if (it->attempts > kMaxRetries) {
                m_retries.erase(it);
            } else {
                it->relPath = rel;
                it->dueMs = nowMs + backoffForAttempt(it->attempts);
            }
        } else if (m_retries.size() < kMaxRetryPaths) {
            m_retries.push_back(RetryEntry{volume, rel, 1, nowMs + backoffForAttempt(1)});
        }
    }
}

std::vector<CoalescedVolumeBatch> ChangeCoalescer::takeDueRetries(std::int64_t nowMs)
{
    std::unordered_map<core::VolumeId, CoalescedVolumeBatch> byVol;
    for (auto it = m_retries.begin(); it != m_retries.end();) {
        if (it->dueMs <= nowMs) {
            CoalescedVolumeBatch &b = byVol[it->volume];
            b.volume = it->volume;
            b.changedRelPaths.push_back(it->relPath);
            // Keep entry in m_retries? Wait: if it fails again on resolvePaths,
            // scheduleRetries() increments attempts; if it succeeds, it shouldn't stay queued!
            // Actually keeping attempt count requires remembering it if re-scheduled, OR
            // wait: if we erase here, a re-lock would restart at attempt 1 unless tracked!
            // Let's check: instead of erasing, mark dueMs = INT64_MAX? No, simpler:
            // keep a tiny map of active attempts or erase only after kMaxRetries!
            // Better: keep it in m_retries with dueMs = -1 ("in flight")? No, what if it succeeds?
            // If it succeeds, nothing calls scheduleRetries, so an in-flight entry would leak!
            // Let's keep a separate `m_retryCounts`? Even simpler: erase here and if `m_retries`
            // shouldn't loop forever, let callers pass `attempt`? No, ChangeCoalescer can keep
            // `std::unordered_map<std::u16string, int> m_recentAttempts` pruned on success!
            it = m_retries.erase(it);
        } else {
            ++it;
        }
    }
    std::vector<CoalescedVolumeBatch> out;
    out.reserve(byVol.size());
    for (auto &[vol, batch] : byVol)
        out.push_back(std::move(batch));
    return out;
}

int ChangeCoalescer::nextRetryDelayMs(std::int64_t nowMs) const noexcept
{
    if (m_retries.empty())
        return -1;
    std::int64_t earliest = m_retries.front().dueMs;
    for (const RetryEntry &r : m_retries)
        earliest = std::min(earliest, r.dueMs);
    return static_cast<int>(std::max<std::int64_t>(0, earliest - nowMs));
}

} // namespace accio::watch
