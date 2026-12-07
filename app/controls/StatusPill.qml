pragma ComponentBehavior: Bound

import QtQuick
import AccioDesk.Theme

// Rounded status pill chip ("warning" tone vs neutral surface1), clickable or static.
Item {
    id: pill

    property string text: ""
    property string glyph: ""
    property string tone: "neutral" // "neutral" | "warning"
    property bool warning: false
    property bool clickable: true
    property string accessibleName: text
    signal clicked()

    readonly property bool warningTone: warning || tone === "warning"

    implicitHeight: Theme.size.controlHeight
    implicitWidth: content.implicitWidth + 2 * Theme.space.lg
    activeFocusOnTab: clickable

    Accessible.role: clickable ? Accessible.Button : Accessible.StaticText
    Accessible.name: accessibleName !== "" ? accessibleName : text
    Accessible.onPressAction: if (clickable) clicked()

    Keys.onReturnPressed: if (clickable) clicked()
    Keys.onEnterPressed: if (clickable) clicked()
    Keys.onSpacePressed: if (clickable) clicked()

    Rectangle {
        anchors.fill: parent
        radius: height / 2
        color: Theme.color.surface1
        border.width: 1
        border.color: pill.warningTone ? Theme.color.warning : Theme.color.borderSubtle

        Rectangle {
            anchors.fill: parent
            radius: parent.radius
            color: pill.clickable
                   ? (mouse.pressed ? Theme.color.pressedOverlay
                                    : (mouse.containsMouse ? Theme.color.hoverOverlay : "transparent"))
                   : "transparent"
        }
    }

    Row {
        id: content
        anchors.centerIn: parent
        spacing: Theme.space.sm

        Icon {
            visible: pill.glyph !== ""
            glyph: pill.glyph
            iconSize: Theme.size.iconSm
            color: pill.warningTone ? Theme.color.warning : Theme.color.textSecondary
            anchors.verticalCenter: parent.verticalCenter
        }

        AText {
            text: pill.text
            role: Theme.caption
            color: mouse.containsMouse && pill.clickable
                   ? Theme.color.textPrimary
                   : Theme.color.textSecondary
            anchors.verticalCenter: parent.verticalCenter
        }
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        enabled: pill.clickable
        onClicked: pill.clicked()
    }

    FocusRing {
        shown: pill.clickable && pill.activeFocus
        controlRadius: pill.height / 2
    }
}
