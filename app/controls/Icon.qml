import QtQuick
import AccioDesk.Theme

// One icon glyph from the Theme's icon font. Set "mirrored" for direction icons (style brief:
// back/forward, chevrons, the panel toggle) so they flip in the right-to-left UI.
Text {
    id: icon

    property string glyph
    property int iconSize: Theme.size.iconMd
    property bool mirrored: false
    property bool filled: false

    text: glyph
    font.family: filled ? Theme.iconFamilyFilled : Theme.iconFamily
    font.pixelSize: iconSize
    color: Theme.color.textSecondary
    horizontalAlignment: Text.AlignHCenter
    verticalAlignment: Text.AlignVCenter
    width: iconSize
    height: iconSize
    transform: Scale {
        origin.x: icon.width / 2
        xScale: icon.mirrored && Theme.rtl ? -1 : 1
    }
    Accessible.ignored: true
}
