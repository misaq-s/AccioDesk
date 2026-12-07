pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import AccioDesk.Theme

// Selectable chip (style brief "Buttons and chips"): 28 px pill. Off: surface1 + borderStrong.
// On: selectedFill + check icon + SemiBold, so the state is not shown by color alone.
// Supports softDisabled (stays tab-focusable with textDisabled and disabledReason).
Item {
    id: chip

    property string text
    property bool checked: false
    property bool softDisabled: false
    property string disabledReason: ""
    signal clicked()

    implicitHeight: Theme.size.chipHeight
    implicitWidth: content.implicitWidth + 2 * Theme.space.md
    activeFocusOnTab: true

    Accessible.role: Accessible.RadioButton
    Accessible.name: text
    Accessible.description: disabledReason
    Accessible.checkable: true
    Accessible.checked: checked
    Accessible.onPressAction: if (!softDisabled) clicked()

    Keys.onReturnPressed: if (!softDisabled) clicked()
    Keys.onEnterPressed: if (!softDisabled) clicked()
    Keys.onSpacePressed: if (!softDisabled) clicked()

    Rectangle {
        anchors.fill: parent
        radius: height / 2
        color: chip.softDisabled
               ? Theme.color.surface1
               : (chip.checked ? Theme.color.selectedFill : Theme.color.surface1)
        border.width: (chip.checked && !chip.softDisabled) ? 0 : 1
        border.color: chip.softDisabled ? Theme.color.borderSubtle : Theme.color.borderStrong

        Rectangle {
            anchors.fill: parent
            radius: parent.radius
            color: chip.softDisabled
                   ? "transparent"
                   : (mouse.pressed ? Theme.color.pressedOverlay
                                    : (mouse.containsMouse ? Theme.color.hoverOverlay : "transparent"))
        }
    }

    Row {
        id: content
        anchors.centerIn: parent
        spacing: Theme.space.xs

        Icon {
            visible: chip.checked
            glyph: Theme.icon.check
            iconSize: Theme.size.iconSm
            color: chip.softDisabled ? Theme.color.textDisabled : Theme.color.textPrimary
            anchors.verticalCenter: parent.verticalCenter
        }
        AText {
            text: chip.text
            role: chip.checked ? Theme.bodyStrong : Theme.body
            color: chip.softDisabled ? Theme.color.textDisabled : Theme.color.textPrimary
            anchors.verticalCenter: parent.verticalCenter
        }
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        onClicked: if (!chip.softDisabled) chip.clicked()
    }

    ToolTip.visible: chip.softDisabled && chip.disabledReason !== ""
                     && (mouse.containsMouse || chip.activeFocus)
    ToolTip.text: chip.disabledReason
    ToolTip.delay: 400

    FocusRing {
        shown: chip.activeFocus
        controlRadius: chip.height / 2
    }
}
