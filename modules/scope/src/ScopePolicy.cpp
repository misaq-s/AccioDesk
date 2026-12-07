#include "accio/scope/ScopePolicy.h"

#include "PathNorm.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QSet>
#include <QString>
#include <QStringView>

#include <algorithm>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

namespace accio::scope {
namespace {

using detail::isAsciiAlpha;
using detail::isUncPath;
using detail::normalizeAbsoluteFolded;

bool isUnderNormalized(QStringView path, QStringView entry) noexcept
{
    if (entry.isEmpty() || path.size() < entry.size()) {
        return false;
    }
    if (!path.startsWith(entry)) {
        return false;
    }
    if (path.size() == entry.size()) {
        return true;
    }
    if (entry.endsWith(u'\\')) {
        return true;
    }
    return path[entry.size()] == u'\\';
}

std::optional<core::SkipReason> hardBlockReason(QStringView foldedAbsolute)
{
    qsizetype pos = 0;
    const qsizetype n = foldedAbsolute.size();
    while (pos < n) {
        while (pos < n && foldedAbsolute[pos] == u'\\') {
            ++pos;
        }
        if (pos >= n) {
            break;
        }
        qsizetype end = pos;
        while (end < n && foldedAbsolute[end] != u'\\') {
            ++end;
        }
        const QStringView component = foldedAbsolute.sliced(pos, end - pos);
        if (component == QStringView(u"$recycle.bin")
            || component == QStringView(u"system volume information")) {
            return core::SkipReason::RecycleBinOrSystemVolume;
        }
        pos = end + 1;
    }

    if (isUncPath(foldedAbsolute)) {
        return core::SkipReason::NetworkLocation;
    }
    return std::nullopt;
}

QString formatPathForJson(const std::filesystem::path &path)
{
    QString s = QString::fromStdWString(path.native());
    if (s.isEmpty()) {
        return {};
    }
    s.replace(u'\\', u'/');
    while (s.size() > 1 && s.endsWith(u'/')) {
        if (s.size() == 3 && isAsciiAlpha(s[0].unicode()) && s[1] == u':') {
            break;
        }
        s.chop(1);
    }
    return s;
}

QJsonArray serializePathList(const std::vector<std::filesystem::path> &paths)
{
    struct Item {
        QString display;
        QString folded;
    };

    std::vector<Item> items;
    items.reserve(paths.size());
    QSet<QString> seen;

    for (const std::filesystem::path &p : paths) {
        const QString display = formatPathForJson(p);
        if (display.isEmpty()) {
            continue;
        }
        QString folded = display.toCaseFolded();
        if (seen.contains(folded)) {
            continue;
        }
        seen.insert(folded);
        items.push_back(Item{display, std::move(folded)});
    }

    std::sort(items.begin(), items.end(), [](const Item &a, const Item &b) {
        return a.folded < b.folded;
    });

    QJsonArray arr;
    for (const Item &item : items) {
        arr.append(item.display);
    }
    return arr;
}

bool parsePathArray(const QJsonObject &obj,
                    QLatin1StringView key,
                    std::vector<std::filesystem::path> &out)
{
    if (!obj.contains(key)) {
        return true;
    }
    const QJsonValue val = obj.value(key);
    if (!val.isArray()) {
        return false;
    }
    const QJsonArray arr = val.toArray();
    out.reserve(static_cast<std::size_t>(arr.size()));
    for (const QJsonValue &elem : arr) {
        if (!elem.isString()) {
            return false;
        }
        out.emplace_back(elem.toString().toStdWString());
    }
    return true;
}

struct ActiveDefaultEntry {
    QString foldedPath;
    core::SkipReason reason;
};

} // namespace

struct ScopePolicy::Impl {
    std::vector<DefaultEntry> defaultEntries;
    std::vector<ActiveDefaultEntry> activeDefaults;
    std::vector<QString> userExclusions;
};

ScopePolicy::ScopePolicy(const core::IKnownFolders &known, ScopeSettings settings)
    : d(std::make_unique<Impl>())
{
    QSet<QString> removedSet;
    for (const std::filesystem::path &p : settings.removedDefaultEntries) {
        const QString norm = normalizeAbsoluteFolded(p);
        if (!norm.isEmpty()) {
            removedSet.insert(norm);
        }
    }

    d->userExclusions.reserve(settings.userExclusions.size());
    for (const std::filesystem::path &p : settings.userExclusions) {
        const QString norm = normalizeAbsoluteFolded(p);
        if (!norm.isEmpty()) {
            d->userExclusions.push_back(norm);
        }
    }

    const core::SystemLocations loc = known.systemLocations();
    auto addDefault = [&](const std::filesystem::path &p, core::SkipReason reason) {
        if (p.empty()) {
            return;
        }
        const QString norm = normalizeAbsoluteFolded(p);
        if (norm.isEmpty() || removedSet.contains(norm)) {
            return;
        }
        d->defaultEntries.push_back(DefaultEntry{p, reason});
        d->activeDefaults.push_back(ActiveDefaultEntry{norm, reason});
    };

    addDefault(loc.windowsDir, core::SkipReason::SystemFolder);
    for (const std::filesystem::path &p : loc.programFilesDirs) {
        addDefault(p, core::SkipReason::ProgramFolder);
    }
    addDefault(loc.programDataDir, core::SkipReason::ProgramData);
    for (const std::filesystem::path &profile : loc.userProfileDirs) {
        if (!profile.empty()) {
            addDefault(profile / L"AppData", core::SkipReason::UserAppData);
        }
    }
    for (const std::filesystem::path &p : loc.tempDirs) {
        addDefault(p, core::SkipReason::TempFolder);
    }
    addDefault(loc.appDataDir, core::SkipReason::AppOwnData);
}

ScopePolicy::~ScopePolicy() = default;

core::SkipReason ScopePolicy::skipReason(const std::filesystem::path &absolutePath) const
{
    const QString folded = normalizeAbsoluteFolded(absolutePath);
    if (folded.isEmpty()) {
        return core::SkipReason::None;
    }

    if (const auto blocked = hardBlockReason(folded)) {
        return *blocked;
    }

    for (const QString &excl : d->userExclusions) {
        if (isUnderNormalized(folded, excl)) {
            return core::SkipReason::UserExcluded;
        }
    }

    std::size_t bestLen = 0;
    core::SkipReason bestReason = core::SkipReason::None;
    for (const ActiveDefaultEntry &entry : d->activeDefaults) {
        if (isUnderNormalized(folded, entry.foldedPath)) {
            const std::size_t len = static_cast<std::size_t>(entry.foldedPath.size());
            // Strict '>' ensures ties go to the earlier entry in defaultEntries().
            if (len > bestLen) {
                bestLen = len;
                bestReason = entry.reason;
            }
        }
    }
    return bestReason;
}

std::vector<DefaultEntry> ScopePolicy::defaultEntries() const
{
    return d->defaultEntries;
}

bool ScopePolicy::canAddToScope(const std::filesystem::path &absolutePath)
{
    const QString folded = normalizeAbsoluteFolded(absolutePath);
    if (folded.isEmpty()) {
        return true;
    }
    return !hardBlockReason(folded).has_value();
}

QByteArray ScopeSettings::toJson() const
{
    QJsonObject obj;
    obj.insert(QStringLiteral("removedDefaultEntries"), serializePathList(removedDefaultEntries));
    obj.insert(QStringLiteral("userExclusions"), serializePathList(userExclusions));
    obj.insert(QStringLiteral("version"), 1);
    return QJsonDocument(obj).toJson(QJsonDocument::Compact);
}

std::optional<ScopeSettings> ScopeSettings::fromJson(QByteArrayView json)
{
    QJsonParseError err{};
    const QByteArray raw = QByteArray::fromRawData(json.data(), json.size());
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        return std::nullopt;
    }

    const QJsonObject obj = doc.object();
    const QJsonValue ver = obj.value(QStringLiteral("version"));
    if (!ver.isDouble() || ver.toDouble() != 1.0) {
        return std::nullopt;
    }

    ScopeSettings result;
    if (!parsePathArray(obj, QLatin1StringView("removedDefaultEntries"), result.removedDefaultEntries)
        || !parsePathArray(obj, QLatin1StringView("userExclusions"), result.userExclusions)) {
        return std::nullopt;
    }
    return result;
}

} // namespace accio::scope
