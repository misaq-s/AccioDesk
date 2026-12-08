pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import AccioDesk.Theme

// Pill button: 32 px high, pill radius (height / 2). Kinds: "primary" (accentFill), "secondary"
// (surface2 + borderSubtle) and "ghost" (text only, accentText). With an empty "text" it is an
// icon button (32 x 32) and "accessibleName" names it. Supports softDisabled (stays tab-focusable
// with textDisabled and disabledReason for screen readers and tooltips).
Item {
    id: button

    property string text
    property string accessibleName
    property string glyph
    property bool mirroredIcon: false
    property string kind: "ghost"
    property bool softDisabled: false
    property string disabledReason: ""
    signal clicked()

    readonly property bool primary: kind === "primary"
    readonly property color contentColor: softDisabled
                                          ? Theme.color.textDisabled
                                          : (primary ? Theme.color.onAccent
                                                     : (kind === "ghost" ? Theme.color.accentText
                                                                         : Theme.color.textPrimary))

    implicitHeight: Theme.size.controlHeight
    implicitWidth: text === "" ? Theme.size.controlHeight
                               : content.implicitWidth + 2 * Theme.space.lg
    activeFocusOnTab: true

    Accessible.role: Accessible.Button
    Accessible.name: accessibleName !== "" ? accessibleName : text
    Accessible.description: disabledReason
    Accessible.onPressAction: if (!softDisabled) clicked()

    Keys.onReturnPressed: if (!softDisabled) clicked()
    Keys.onEnterPressed: if (!softDisabled) clicked()
    Keys.onSpacePressed: if (!softDisabled) clicked()

    Rectangle {
        anchors.fill: parent
        radius: height / 2
        color: button.softDisabled
               ? (button.kind === "ghost" ? "transparent" : Theme.color.surface2)
               : (button.primary ? Theme.color.accentFill
                                 : (button.kind === "secondary" ? Theme.color.surface2 : "transparent"))
        border.width: (button.kind === "secondary" || (button.softDisabled && button.primary)) ? 1 : 0
        border.color: Theme.color.borderSubtle

        Rectangle {
            anchors.fill: parent
            radius: parent.radius
            color: button.softDisabled
                   ? "transparent"
                   : (mouse.pressed ? Theme.color.pressedOverlay
                                    : (mouse.containsMouse ? Theme.color.hoverOverlay : "transparent"))
        }
    }

    Row {
        id: content
        anchors.centerIn: parent
        spacing: Theme.space.sm

        Icon {
            visible: button.glyph !== ""
            glyph: button.glyph
            mirrored: button.mirroredIcon
            iconSize: Theme.size.iconMd
            color: button.contentColor
            anchors.verticalCenter: parent.verticalCenter
        }
        AText {
            visible: button.text !== ""
            text: button.text
            role: Theme.bodyStrong
            color: button.contentColor
            anchors.verticalCenter: parent.verticalCenter
        }
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        onClicked: if (!button.softDisabled) button.clicked()
    }

    ToolTip.visible: button.softDisabled && button.disabledReason !== ""
                     && (mouse.containsMouse || button.activeFocus)
    ToolTip.text: button.disabledReason
    ToolTip.delay: 400

    FocusRing {
        shown: button.activeFocus
        controlRadius: button.height / 2
    }
}
