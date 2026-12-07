import QtQuick
import QtQuick.Controls.Basic
import AccioDesk.Theme

// Check box with a label, drawn with theme tokens only (Home first run and the Drives page).
CheckBox {
    id: box

    spacing: Theme.space.sm
    Accessible.name: text

    indicator: Rectangle {
        x: box.mirrored ? box.width - width - box.rightPadding : box.leftPadding
        y: (box.height - height) / 2
        implicitWidth: Theme.size.iconMd
        implicitHeight: Theme.size.iconMd
        radius: Theme.radius.xs
        color: box.checked ? Theme.color.accentFill : "transparent"
        border.width: box.checked ? 0 : 1
        border.color: Theme.color.borderStrong
        opacity: box.enabled ? 1 : 0.5

        Icon {
            anchors.centerIn: parent
            visible: box.checked
            glyph: Theme.icon.check
            iconSize: Theme.size.iconSm
            color: Theme.color.onAccent
        }
    }
    contentItem: AText {
        text: box.text
        textFormat: Text.PlainText
        elide: Text.ElideMiddle
        opacity: box.enabled ? 1 : 0.5
        verticalAlignment: Text.AlignVCenter
        leftPadding: box.mirrored ? 0 : box.indicator.width + box.spacing
        rightPadding: box.mirrored ? box.indicator.width + box.spacing : 0
    }
    background: Rectangle {
        color: "transparent"
        border.width: box.visualFocus ? Theme.size.focusWidth : 0
        border.color: Theme.color.focusRing
        radius: Theme.radius.xs
    }
}
