import QtQuick
import AccioDesk.Theme

// Keyboard focus mark: 2 px ring, 2 px outside the control (style brief, UC-003 BR-18).
// Place it as a child of the focusable item and bind "shown" to its visual focus.
Rectangle {
    property bool shown: false
    property real controlRadius: Theme.radius.sm

    anchors.fill: parent
    anchors.margins: -(Theme.size.focusOffset + Theme.size.focusWidth)
    radius: controlRadius + Theme.size.focusOffset + Theme.size.focusWidth
    color: "transparent"
    border.width: Theme.size.focusWidth
    border.color: Theme.color.focusRing
    visible: shown
}
