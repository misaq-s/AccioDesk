pragma Singleton

import QtQuick
import AccioDesk.Models

// Design tokens of direction E "Vitrine" (docs/style-brief.md). Property names are the contract
// used by every control; values change only here.
QtObject {
    id: theme

    readonly property bool dark: Preferences.darkTheme
    readonly property bool warmScheme: Preferences.colorScheme === Preferences.Warm
    readonly property bool rtl: Preferences.rightToLeft
    readonly property bool reducedMotion: Preferences.reducedMotion

    // The palettes live in palettes/*.qml; add a palette there and choose it below.
    readonly property ThemePalette jadeLightPalette: JadeLightPalette {}
    readonly property ThemePalette jadeDarkPalette: JadeDarkPalette {}
    readonly property ThemePalette warmLightPalette: WarmLightPalette {}
    readonly property ThemePalette warmDarkPalette: WarmDarkPalette {}

    readonly property ThemePalette color: warmScheme
        ? (dark ? warmDarkPalette : warmLightPalette)
        : (dark ? jadeDarkPalette : jadeLightPalette)

    function categoryColor(key: string): color {
        switch (key) {
        case "all": return color.cardAll
        case "folder": return color.cardRecent
        case "image": return color.cardPhotos
        case "video": return color.cardVideos
        case "audio": return color.cardMusic
        case "document": return color.cardDocuments
        case "archive": return color.cardArchives
        case "recent": return color.cardRecent
        case "other": return color.cardOther
        default: return color.cardOther
        }
    }

    // Typography roles (logical px). Persian needs taller lines and never letter spacing.

    readonly property TypeRole caption: TypeRole {
        pixelSize: 12; weight: Font.Normal; lineHeightLatin: 16; lineHeightPersian: 20; letterSpacingLatin: 0
    }
    readonly property TypeRole body: TypeRole {
        pixelSize: 14; weight: Font.Normal; lineHeightLatin: 20; lineHeightPersian: 24; letterSpacingLatin: -0.1
    }
    readonly property TypeRole bodyStrong: TypeRole {
        pixelSize: 14; weight: Font.DemiBold; lineHeightLatin: 20; lineHeightPersian: 24; letterSpacingLatin: -0.1
    }
    readonly property TypeRole subtitle: TypeRole {
        pixelSize: 16; weight: Font.DemiBold; lineHeightLatin: 22; lineHeightPersian: 28; letterSpacingLatin: -0.2
    }
    readonly property TypeRole title: TypeRole {
        pixelSize: 20; weight: Font.DemiBold; lineHeightLatin: 26; lineHeightPersian: 34; letterSpacingLatin: -0.3
    }
    readonly property TypeRole largeTitle: TypeRole {
        pixelSize: 28; weight: Font.DemiBold; lineHeightLatin: 34; lineHeightPersian: 44; letterSpacingLatin: -0.6
    }
    readonly property TypeRole numeral: TypeRole {
        pixelSize: 40; weight: Font.DemiBold; lineHeightLatin: 44; lineHeightPersian: 52; letterSpacingLatin: -0.9
    }

    // Bundled Phosphor icon fonts (registered in main.cpp).
    readonly property string iconFamily: "Phosphor"
    readonly property string iconFamilyFilled: "Phosphor-Fill"
    readonly property ThemeIcons icon: ThemeIcons {}

    readonly property ThemeSpace space: ThemeSpace {}

    readonly property ThemeRadius radius: ThemeRadius {}

    readonly property ThemeSize size: ThemeSize {}

    // Durations in ms; all 0 when Windows animation effects are off.
    readonly property ThemeMotion motion: ThemeMotion { reduced: theme.reducedMotion }
}
