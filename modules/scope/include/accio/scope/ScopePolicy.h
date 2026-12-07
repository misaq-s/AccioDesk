#pragma once

// Scope rules and default skip-list matching (F-006).

#include "accio/core/IKnownFolders.h"
#include "accio/core/IScopePolicy.h"

#include <QByteArray>
#include <QByteArrayView>

#include <filesystem>
#include <memory>
#include <optional>
#include <vector>

namespace accio::scope {

/// One entry of the default skip list.
struct DefaultEntry {
    std::filesystem::path path;
    core::SkipReason reason = core::SkipReason::None;
};

/// The user's changes to the scope, saved as JSON.
struct ScopeSettings {
    std::vector<std::filesystem::path> removedDefaultEntries;
    std::vector<std::filesystem::path> userExclusions;

    /// {"removedDefaultEntries":[...],"userExclusions":[...],"version":1}
    QByteArray toJson() const;
    /// nullopt for invalid JSON or an unknown version.
    static std::optional<ScopeSettings> fromJson(QByteArrayView json);
};

/// IScopePolicy built from the known folders and the user's settings. Immutable, thread-safe.
class ScopePolicy final : public core::IScopePolicy {
public:
    explicit ScopePolicy(const core::IKnownFolders &known, ScopeSettings settings = {});
    ~ScopePolicy() override;

    ScopePolicy(const ScopePolicy &) = delete;
    ScopePolicy &operator=(const ScopePolicy &) = delete;

    core::SkipReason skipReason(const std::filesystem::path &absolutePath) const override;

    /// The default skip list in rule order (spec rule 2), without removed entries.
    std::vector<DefaultEntry> defaultEntries() const;

    /// False only for hard blocks (Recycle Bin, System Volume Information, network paths).
    static bool canAddToScope(const std::filesystem::path &absolutePath);

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace accio::scope
