#include "AppScanPlan.h"

#include "accio/platform/Drives.h"
#include "accio/scope/ScopeStore.h"

#include <utility>

using accio::ui::DriveChoice;
using accio::ui::ScanRoot;

namespace {

std::filesystem::path toPath(const std::u16string &text)
{
    return std::filesystem::path(text);
}

} // namespace

AppScanPlan::AppScanPlan(const accio::core::IKnownFolders &known, QString settingsFile,
                         std::vector<ScanRoot> fixedRoots)
    : m_known(known), m_settingsFile(std::move(settingsFile)), m_fixedRoots(std::move(fixedRoots)),
      m_settings(accio::scope::loadScopeSettings(m_settingsFile))
{
}

std::vector<DriveChoice> AppScanPlan::drives()
{
    std::vector<DriveChoice> result;
    if (!m_fixedRoots.empty()) {
        for (const ScanRoot &root : m_fixedRoots)
            result.push_back({root, false, !accio::scope::isExcluded(m_settings, root.path)});
        return result;
    }
    for (const accio::platform::DriveInfo &drive : accio::platform::listLocalDrives()) {
        DriveChoice choice;
        choice.root = {drive.root, drive.volume};
        choice.removable = drive.removable;
        choice.included = !accio::scope::isExcluded(m_settings, drive.root);
        result.push_back(std::move(choice));
    }
    return result;
}

bool AppScanPlan::setIncluded(const std::u16string &rootPath, bool included)
{
    const std::filesystem::path path = toPath(rootPath);
    accio::scope::ScopeSettings changed = included
        ? accio::scope::withoutExclusion(m_settings, path)
        : accio::scope::withExclusion(m_settings, path);
    if (!accio::scope::saveScopeSettings(m_settingsFile, changed))
        return false;
    m_settings = std::move(changed);
    m_policy.reset(); // built again for the next scan
    return true;
}

std::shared_ptr<const accio::core::IScopePolicy> AppScanPlan::policy()
{
    if (!m_policy)
        m_policy = std::make_shared<accio::scope::ScopePolicy>(m_known, m_settings);
    return m_policy;
}
