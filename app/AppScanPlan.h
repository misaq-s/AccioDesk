#pragma once

// The app's scan plan: local drives (or fixed test roots), the user's choice per drive saved in
// the scope settings file, and the scope policy built from them (F-032, F-036).

#include "accio/core/IKnownFolders.h"
#include "accio/scope/ScopePolicy.h"
#include "accio/ui/ScanPlan.h"

#include <QString>

#include <memory>
#include <vector>

class AppScanPlan final : public accio::ui::IScanPlan
{
public:
    /// \p known must outlive the plan. \p settingsFile is the JSON file of the scope settings.
    /// \p fixedRoots: when not empty, these roots are used instead of the local drives (--scan-root).
    AppScanPlan(const accio::core::IKnownFolders &known, QString settingsFile,
                std::vector<accio::ui::ScanRoot> fixedRoots);

    std::vector<accio::ui::DriveChoice> drives() override;
    bool setIncluded(const std::u16string &rootPath, bool included) override;
    std::shared_ptr<const accio::core::IScopePolicy> policy() override;

private:
    const accio::core::IKnownFolders &m_known;
    QString m_settingsFile;
    std::vector<accio::ui::ScanRoot> m_fixedRoots;
    accio::scope::ScopeSettings m_settings;
    std::shared_ptr<const accio::core::IScopePolicy> m_policy;
};
