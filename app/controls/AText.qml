import QtQuick
import AccioDesk.Theme

// Text in one of the Theme's typography roles. Letter spacing is used only in the Latin UI,
// because spacing breaks Persian letter joining (style brief).
Text {
    id: label

    property TypeRole role: Theme.body

    color: Theme.color.textPrimary
    font.pixelSize: role.pixelSize
    font.weight: role.weight
    font.letterSpacing: Theme.rtl ? 0 : role.letterSpacingLatin
    lineHeightMode: Text.FixedHeight
    lineHeight: Theme.rtl ? role.lineHeightPersian : role.lineHeightLatin
    verticalAlignment: Text.AlignVCenter
    elide: Text.ElideRight
}
