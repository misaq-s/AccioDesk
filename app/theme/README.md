# AccioDesk theme

QML module `AccioDesk.Theme`. Pages (`app/qml`) and controls (`app/controls`) read every colour, size,
space, radius, font and icon from the `Theme` singleton and never hold their own values.

## Files

| File | Content |
|---|---|
| `Theme.qml` | The singleton. Chooses the palette (`Theme.color`) and holds the type roles, icon font names and the objects below. |
| `ThemePalette.qml` | The list of colour tokens every palette must set. |
| `palettes/DarkPalette.qml`, `palettes/LightPalette.qml` | The colour values of each palette. |
| `TypeRole.qml` | One text style: pixel size, weight, line heights (Latin and Persian), letter spacing. |
| `ThemeSpace.qml`, `ThemeRadius.qml`, `ThemeSize.qml` | Spacing, corner radius, control and layout sizes. |
| `ThemeMotion.qml` | Animation durations (all 0 with reduced motion). |
| `ThemeIcons.qml` | Icon glyph names (Phosphor font). |

## Colour tokens (`Theme.color.<name>`)

- `canvas` window background; `surfaceNav` navigation panel; `surface1` cards and lists; `surface2` buttons and inputs; `surfaceRaised` menus and dialogs.
- `scrim` dim layer behind dialogs.
- `borderSubtle` hairlines and dividers; `borderStrong` outlines that must be seen (check boxes, inputs).
- `textPrimary` main text; `textSecondary` supporting text; `textMuted` hints and captions; `textDisabled` disabled text.
- `accentText` links and text buttons; `accentFill` primary button background; `onAccent` text and icons on `accentFill`.
- `hoverOverlay`, `pressedOverlay` translucent layers over any surface; `selectedFill` selected row background; `selectedIndicator` selection marker; `focusRing` keyboard focus outline.
- `info`, `success`, `warning`, `danger` status text and icons; `dangerFill` background of a destructive button.
- `cardBorder` hairline around cards (transparent in dark, visible in light).

## How to change a colour

Edit the value in `palettes/DarkPalette.qml` or `palettes/LightPalette.qml`. Nothing else changes.

## How to add a palette

1. Copy `palettes/DarkPalette.qml` to `palettes/MyPalette.qml` and change the values (set every token; the type is checked by QML).
2. Add the file to `QML_FILES` in `app/theme/CMakeLists.txt`.
3. In `Theme.qml` add `readonly property ThemePalette myPalette: MyPalette {}` and extend the choice in `readonly property ThemePalette color` (today `dark ? darkPalette : lightPalette`; a third palette needs a preference value that selects it).

## Sizes, spacing, radius, typography, icons

- Control and layout sizes: `ThemeSize.qml`. Spacing: `ThemeSpace.qml`. Corner radius: `ThemeRadius.qml`.
- Typography: the `TypeRole` objects in `Theme.qml` (`caption`, `body`, `bodyStrong`, `subtitle`, `title`, `largeTitle`, `numeral`). Fonts are registered in `app/main.cpp`.
- Icons: add a glyph name to `ThemeIcons.qml` and use `Theme.icon.<name>` with the `Icon` control.

## Rule

Pages and controls never contain colours or sizes of their own. If a token is missing, add it here (and to
every palette), then use it. The test `qml_theme_tokens` fails when a QML file in `app/qml` or
`app/controls` has a hex colour, `Qt.rgba/hsla/color(...)` or a named colour (`color: "red"`). Only
`"transparent"` is allowed. Sizes are reviewed by hand.
