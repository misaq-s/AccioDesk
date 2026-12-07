import QtQuick

// One color palette of the Theme (dark, light). Token meanings: docs/style-brief.md.
QtObject {
    required property color canvas
    required property color surfaceNav
    required property color surface1
    required property color surface2
    required property color surfaceRaised
    required property color scrim
    required property color borderSubtle
    required property color borderStrong
    required property color textPrimary
    required property color textSecondary
    required property color textMuted
    required property color textDisabled
    required property color accentText
    required property color accentFill
    required property color onAccent
    required property color hoverOverlay
    required property color pressedOverlay
    required property color selectedFill
    required property color selectedIndicator
    required property color focusRing
    required property color info
    required property color success
    required property color warning
    required property color danger
    required property color dangerFill
    // Light cards need a hairline edge; dark cards have none.
    required property color cardBorder
    required property color surfaceChrome
    required property color thumbBg
    required property color rowDivider
    required property color onCard
    required property color onCardBadge
    required property color cardAll
    required property color cardPhotos
    required property color cardVideos
    required property color cardMusic
    required property color cardDocuments
    required property color cardArchives
    required property color cardRecent
    required property color cardOther
}
