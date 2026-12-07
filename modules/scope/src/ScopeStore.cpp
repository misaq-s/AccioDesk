#include "accio/scope/ScopeStore.h"

#include "PathNorm.h"

#include <QByteArray>
#include <QFile>
#include <QSaveFile>

#include <algorithm>

namespace accio::scope {

namespace {

constexpr qint64 kMaxFileBytes = 1024 * 1024;

QString foldedKey(const std::filesystem::path &path)
{
    // Not absolute or empty: fall back to separators-only normalization so the compare still works.
    const QString absolute = detail::normalizeAbsoluteFolded(path);
    if (!absolute.isEmpty())
        return absolute;
    return detail::normalizeSeparatorsAndPrefix(path).toCaseFolded();
}

} // namespace

ScopeSettings loadScopeSettings(const QString &file, LoadStatus *status)
{
    auto finish = [status](ScopeSettings settings, LoadStatus s) {
        if (status != nullptr)
            *status = s;
        return settings;
    };
    try {
        QFile f(file);
        if (!f.exists())
            return finish({}, LoadStatus::Missing);
        if (!f.open(QIODevice::ReadOnly) || f.size() > kMaxFileBytes)
            return finish({}, LoadStatus::Invalid);
        const QByteArray bytes = f.readAll();
        if (f.error() != QFileDevice::NoError || bytes.size() > kMaxFileBytes)
            return finish({}, LoadStatus::Invalid);
        if (auto parsed = ScopeSettings::fromJson(bytes))
            return finish(std::move(*parsed), LoadStatus::Loaded);
        return finish({}, LoadStatus::Invalid);
    } catch (...) {
        return finish({}, LoadStatus::Invalid);
    }
}

bool saveScopeSettings(const QString &file, const ScopeSettings &settings)
{
    try {
        QSaveFile out(file);
        out.setDirectWriteFallback(false);
        if (!out.open(QIODevice::WriteOnly))
            return false;
        const QByteArray bytes = settings.toJson();
        if (out.write(bytes) != bytes.size()) {
            out.cancelWriting();
            return false;
        }
        return out.commit();
    } catch (...) {
        return false;
    }
}

ScopeSettings withExclusion(ScopeSettings settings, const std::filesystem::path &path)
{
    try {
        if (!isExcluded(settings, path) && !path.empty())
            settings.userExclusions.push_back(path);
    } catch (...) {
    }
    return settings;
}

ScopeSettings withoutExclusion(ScopeSettings settings, const std::filesystem::path &path)
{
    try {
        const QString key = foldedKey(path);
        std::erase_if(settings.userExclusions,
                      [&key](const std::filesystem::path &p) { return foldedKey(p) == key; });
    } catch (...) {
    }
    return settings;
}

bool isExcluded(const ScopeSettings &settings, const std::filesystem::path &path)
{
    try {
        const QString key = foldedKey(path);
        return std::any_of(settings.userExclusions.begin(), settings.userExclusions.end(),
                           [&key](const std::filesystem::path &p) { return foldedKey(p) == key; });
    } catch (...) {
        return false;
    }
}

} // namespace accio::scope
