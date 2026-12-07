#pragma once

#include <QObject>
#include <QString>
#include <QtQmlIntegration/qqmlintegration.h>

class QQmlEngine;
class QJSEngine;
class QSettings;

namespace accio::ui {

/// User interface preferences (theme, language, navigation panel) shown and changed by QML.
/// Values are saved at once in the QSettings object given to the constructor.
/// System facts (Windows dark mode, UI language, animation setting) are passed in by the app, so
/// this class has no platform code and can be tested without a window.
class Preferences : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(ThemeMode themeMode READ themeMode WRITE setThemeMode NOTIFY themeModeChanged)
    Q_PROPERTY(bool darkTheme READ darkTheme NOTIFY darkThemeChanged)
    Q_PROPERTY(ColorScheme colorScheme READ colorScheme WRITE setColorScheme NOTIFY colorSchemeChanged)
    Q_PROPERTY(QString language READ language WRITE setLanguage NOTIFY languageChanged)
    Q_PROPERTY(bool rightToLeft READ rightToLeft NOTIFY languageChanged)
    Q_PROPERTY(bool navCollapsed READ navCollapsed WRITE setNavCollapsed NOTIFY navCollapsedChanged)
    Q_PROPERTY(bool reducedMotion READ reducedMotion CONSTANT)

public:
    enum class ThemeMode { System, Dark, Light };
    Q_ENUM(ThemeMode)

    enum class ColorScheme { Jade, Warm };
    Q_ENUM(ColorScheme)

    /// Facts about the system at start-up.
    struct SystemFacts {
        bool darkMode = true;           ///< Windows apps use dark mode
        QString uiLanguage = "en";      ///< BCP 47 tag of the Windows UI language, e.g. "fa-IR"
        bool reducedMotion = false;     ///< Windows "Animation effects" is off
    };

    /// \p settings must outlive this object. Missing or invalid saved values fall back to defaults:
    /// theme follows the system; language is "fa" when the system UI language is Persian, else "en".
    Preferences(QSettings &settings, const SystemFacts &facts, QObject *parent = nullptr);

    ThemeMode themeMode() const { return m_themeMode; }
    void setThemeMode(ThemeMode mode);

    /// The theme that is really shown: the chosen one, or the system one for ThemeMode::System.
    bool darkTheme() const;

    ColorScheme colorScheme() const { return m_colorScheme; }
    void setColorScheme(ColorScheme scheme);

    /// "en" or "fa". Other values are ignored.
    QString language() const { return m_language; }
    void setLanguage(const QString &language);
    bool rightToLeft() const { return m_language == QLatin1String("fa"); }

    bool navCollapsed() const { return m_navCollapsed; }
    void setNavCollapsed(bool collapsed);

    bool reducedMotion() const { return m_reducedMotion; }

    /// Called by the app when Windows switches between light and dark mode.
    void setSystemDarkMode(bool dark);

    /// The languages the app can show.
    static bool isSupportedLanguage(const QString &language);

    /// QML singleton factory: returns the instance registered with setInstance().
    static Preferences *create(QQmlEngine *qmlEngine, QJSEngine *jsEngine);
    /// The app registers its instance before loading QML. The app keeps ownership.
    static void setInstance(Preferences *instance);

signals:
    void themeModeChanged();
    void darkThemeChanged();
    void colorSchemeChanged();
    void languageChanged();
    void navCollapsedChanged();

private:
    void updateDark(bool before);

    QSettings &m_settings;
    ThemeMode m_themeMode = ThemeMode::System;
    ColorScheme m_colorScheme = ColorScheme::Jade;
    QString m_language;
    bool m_navCollapsed = false;
    bool m_systemDark = true;
    bool m_reducedMotion = false;
};

} // namespace accio::ui
