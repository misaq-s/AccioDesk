#include "accio/ui/Preferences.h"

#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

using accio::ui::Preferences;

class TstPreferences : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    void defaultsFollowTheSystem_data();
    void defaultsFollowTheSystem();
    void valuesAreSavedAndReadBack();
    void invalidSavedValuesFallBack();
    void unsupportedLanguageIsIgnored();
    void darkThemeFollowsSystemOnlyInSystemMode();
    void signalsOnlyOnRealChanges();

private:
    QString settingsPath() const { return m_dir->filePath(QStringLiteral("settings.ini")); }
    std::unique_ptr<QTemporaryDir> m_dir;
};

void TstPreferences::init()
{
    m_dir = std::make_unique<QTemporaryDir>();
    QVERIFY(m_dir->isValid());
}

void TstPreferences::cleanup()
{
    m_dir.reset();
}

void TstPreferences::defaultsFollowTheSystem_data()
{
    QTest::addColumn<QString>("uiLanguage");
    QTest::addColumn<bool>("systemDark");
    QTest::addColumn<QString>("expectedLanguage");

    QTest::newRow("persian iran dark") << QStringLiteral("fa-IR") << true << QStringLiteral("fa");
    QTest::newRow("persian plain light") << QStringLiteral("fa") << false << QStringLiteral("fa");
    QTest::newRow("english us") << QStringLiteral("en-US") << true << QStringLiteral("en");
    QTest::newRow("german") << QStringLiteral("de-DE") << false << QStringLiteral("en");
    QTest::newRow("empty") << QString() << true << QStringLiteral("en");
}

void TstPreferences::defaultsFollowTheSystem()
{
    QFETCH(QString, uiLanguage);
    QFETCH(bool, systemDark);
    QFETCH(QString, expectedLanguage);

    QSettings settings(settingsPath(), QSettings::IniFormat);
    const Preferences prefs(settings, {systemDark, uiLanguage, false});

    QCOMPARE(prefs.themeMode(), Preferences::ThemeMode::System);
    QCOMPARE(prefs.darkTheme(), systemDark);
    QCOMPARE(prefs.colorScheme(), Preferences::ColorScheme::Jade);
    QCOMPARE(prefs.language(), expectedLanguage);
    QCOMPARE(prefs.rightToLeft(), expectedLanguage == QLatin1String("fa"));
    QCOMPARE(prefs.navCollapsed(), false);
}

void TstPreferences::valuesAreSavedAndReadBack()
{
    {
        QSettings settings(settingsPath(), QSettings::IniFormat);
        Preferences prefs(settings, {true, QStringLiteral("en-US"), false});
        prefs.setThemeMode(Preferences::ThemeMode::Light);
        prefs.setColorScheme(Preferences::ColorScheme::Warm);
        prefs.setLanguage(QStringLiteral("fa"));
        prefs.setNavCollapsed(true);
    }
    QSettings settings(settingsPath(), QSettings::IniFormat);
    const Preferences prefs(settings, {true, QStringLiteral("en-US"), true});
    QCOMPARE(prefs.themeMode(), Preferences::ThemeMode::Light);
    QCOMPARE(prefs.darkTheme(), false);
    QCOMPARE(prefs.colorScheme(), Preferences::ColorScheme::Warm);
    QCOMPARE(prefs.language(), QStringLiteral("fa"));
    QVERIFY(prefs.rightToLeft());
    QVERIFY(prefs.navCollapsed());
    QVERIFY(prefs.reducedMotion());
}

void TstPreferences::invalidSavedValuesFallBack()
{
    QSettings settings(settingsPath(), QSettings::IniFormat);
    settings.setValue(QStringLiteral("ui/theme"), QStringLiteral("purple"));
    settings.setValue(QStringLiteral("ui/colorScheme"), QStringLiteral("neon"));
    settings.setValue(QStringLiteral("ui/language"), QStringLiteral("xx"));
    const Preferences prefs(settings, {false, QStringLiteral("fa-IR"), false});
    QCOMPARE(prefs.themeMode(), Preferences::ThemeMode::System);
    QCOMPARE(prefs.colorScheme(), Preferences::ColorScheme::Jade);
    QCOMPARE(prefs.language(), QStringLiteral("fa"));
}

void TstPreferences::unsupportedLanguageIsIgnored()
{
    QSettings settings(settingsPath(), QSettings::IniFormat);
    Preferences prefs(settings, {true, QStringLiteral("en"), false});
    QSignalSpy spy(&prefs, &Preferences::languageChanged);
    prefs.setLanguage(QStringLiteral("de"));
    QCOMPARE(prefs.language(), QStringLiteral("en"));
    QCOMPARE(spy.count(), 0);
    QVERIFY(!settings.contains(QStringLiteral("ui/language")));
}

void TstPreferences::darkThemeFollowsSystemOnlyInSystemMode()
{
    QSettings settings(settingsPath(), QSettings::IniFormat);
    Preferences prefs(settings, {true, QStringLiteral("en"), false});
    QSignalSpy darkSpy(&prefs, &Preferences::darkThemeChanged);

    prefs.setSystemDarkMode(false);
    QCOMPARE(prefs.darkTheme(), false);
    QCOMPARE(darkSpy.count(), 1);

    prefs.setThemeMode(Preferences::ThemeMode::Dark);
    QCOMPARE(prefs.darkTheme(), true);
    QCOMPARE(darkSpy.count(), 2);

    // A fixed theme ignores system changes.
    prefs.setSystemDarkMode(true);
    prefs.setSystemDarkMode(false);
    QCOMPARE(prefs.darkTheme(), true);
    QCOMPARE(darkSpy.count(), 2);
}

void TstPreferences::signalsOnlyOnRealChanges()
{
    QSettings settings(settingsPath(), QSettings::IniFormat);
    Preferences prefs(settings, {true, QStringLiteral("en"), false});
    QSignalSpy themeSpy(&prefs, &Preferences::themeModeChanged);
    QSignalSpy darkSpy(&prefs, &Preferences::darkThemeChanged);
    QSignalSpy schemeSpy(&prefs, &Preferences::colorSchemeChanged);
    QSignalSpy langSpy(&prefs, &Preferences::languageChanged);
    QSignalSpy navSpy(&prefs, &Preferences::navCollapsedChanged);

    prefs.setThemeMode(Preferences::ThemeMode::System);
    prefs.setColorScheme(Preferences::ColorScheme::Jade);
    prefs.setLanguage(QStringLiteral("en"));
    prefs.setNavCollapsed(false);
    QCOMPARE(themeSpy.count(), 0);
    QCOMPARE(schemeSpy.count(), 0);
    QCOMPARE(langSpy.count(), 0);
    QCOMPARE(navSpy.count(), 0);

    // Dark is already shown (system dark), so choosing Dark changes the mode but not the theme.
    prefs.setThemeMode(Preferences::ThemeMode::Dark);
    QCOMPARE(themeSpy.count(), 1);
    QCOMPARE(darkSpy.count(), 0);

    prefs.setColorScheme(Preferences::ColorScheme::Warm);
    QCOMPARE(schemeSpy.count(), 1);
    prefs.setColorScheme(Preferences::ColorScheme::Warm);
    QCOMPARE(schemeSpy.count(), 1);
    prefs.setColorScheme(Preferences::ColorScheme::Jade);
    QCOMPARE(schemeSpy.count(), 2);
}

QTEST_APPLESS_MAIN(TstPreferences)
#include "tst_preferences.moc"
