#include "accio/ui/Preferences.h"

#include <QJSEngine>
#include <QSettings>

namespace accio::ui {
namespace {

const QString kThemeKey = QStringLiteral("ui/theme");
const QString kColorSchemeKey = QStringLiteral("ui/colorScheme");
const QString kLanguageKey = QStringLiteral("ui/language");
const QString kNavCollapsedKey = QStringLiteral("ui/navCollapsed");

Preferences *g_instance = nullptr;

QString themeToText(Preferences::ThemeMode mode)
{
    switch (mode) {
    case Preferences::ThemeMode::Dark:
        return QStringLiteral("dark");
    case Preferences::ThemeMode::Light:
        return QStringLiteral("light");
    case Preferences::ThemeMode::System:
        break;
    }
    return QStringLiteral("system");
}

Preferences::ThemeMode themeFromText(const QString &text)
{
    if (text == QLatin1String("dark"))
        return Preferences::ThemeMode::Dark;
    if (text == QLatin1String("light"))
        return Preferences::ThemeMode::Light;
    return Preferences::ThemeMode::System;
}

QString colorSchemeToText(Preferences::ColorScheme scheme)
{
    switch (scheme) {
    case Preferences::ColorScheme::Warm:
        return QStringLiteral("warm");
    case Preferences::ColorScheme::Jade:
        break;
    }
    return QStringLiteral("jade");
}

Preferences::ColorScheme colorSchemeFromText(const QString &text)
{
    if (text == QLatin1String("warm"))
        return Preferences::ColorScheme::Warm;
    return Preferences::ColorScheme::Jade;
}

QString defaultLanguage(const QString &systemUiLanguage)
{
    // "fa", "fa-IR", "fa_IR" all mean Persian; everything else starts in English.
    return systemUiLanguage.startsWith(QLatin1String("fa"), Qt::CaseInsensitive)
               ? QStringLiteral("fa")
               : QStringLiteral("en");
}

} // namespace

Preferences::Preferences(QSettings &settings, const SystemFacts &facts, QObject *parent)
    : QObject(parent), m_settings(settings), m_systemDark(facts.darkMode),
      m_reducedMotion(facts.reducedMotion)
{
    m_themeMode = themeFromText(m_settings.value(kThemeKey).toString());
    m_colorScheme = colorSchemeFromText(m_settings.value(kColorSchemeKey).toString());

    const QString savedLanguage = m_settings.value(kLanguageKey).toString();
    m_language = isSupportedLanguage(savedLanguage) ? savedLanguage
                                                    : defaultLanguage(facts.uiLanguage);

    m_navCollapsed = m_settings.value(kNavCollapsedKey, false).toBool();
}

void Preferences::setThemeMode(ThemeMode mode)
{
    if (mode == m_themeMode)
        return;
    const bool before = darkTheme();
    m_themeMode = mode;
    m_settings.setValue(kThemeKey, themeToText(mode));
    emit themeModeChanged();
    updateDark(before);
}

bool Preferences::darkTheme() const
{
    switch (m_themeMode) {
    case ThemeMode::Dark:
        return true;
    case ThemeMode::Light:
        return false;
    case ThemeMode::System:
        break;
    }
    return m_systemDark;
}

void Preferences::setColorScheme(ColorScheme scheme)
{
    if (scheme == m_colorScheme)
        return;
    m_colorScheme = scheme;
    m_settings.setValue(kColorSchemeKey, colorSchemeToText(scheme));
    emit colorSchemeChanged();
}

void Preferences::setLanguage(const QString &language)
{
    if (!isSupportedLanguage(language) || language == m_language)
        return;
    m_language = language;
    m_settings.setValue(kLanguageKey, language);
    emit languageChanged();
}

void Preferences::setNavCollapsed(bool collapsed)
{
    if (collapsed == m_navCollapsed)
        return;
    m_navCollapsed = collapsed;
    m_settings.setValue(kNavCollapsedKey, collapsed);
    emit navCollapsedChanged();
}

void Preferences::setSystemDarkMode(bool dark)
{
    if (dark == m_systemDark)
        return;
    const bool before = darkTheme();
    m_systemDark = dark;
    updateDark(before);
}

bool Preferences::isSupportedLanguage(const QString &language)
{
    return language == QLatin1String("en") || language == QLatin1String("fa");
}

Preferences *Preferences::create(QQmlEngine *, QJSEngine *)
{
    Q_ASSERT_X(g_instance, "Preferences::create", "setInstance() must be called before QML loads");
    // The app owns the object; QML must never delete it.
    QJSEngine::setObjectOwnership(g_instance, QJSEngine::CppOwnership);
    return g_instance;
}

void Preferences::setInstance(Preferences *instance)
{
    g_instance = instance;
}

void Preferences::updateDark(bool before)
{
    if (darkTheme() != before)
        emit darkThemeChanged();
}

} // namespace accio::ui
