pragma ComponentBehavior: Bound

import QtQuick
import AccioDesk.Theme

// Pill search field or trigger: 38 px tall, radius height / 2, surface1 + borderStrong,
// magnifier icon, placeholder/input, Ctrl+F hint chip when unfocused/empty, and clear button
// when text is non-empty. Set editable: false to use as a trigger button (e.g. on Home).
FocusScope {
    id: root

    property alias text: input.text
    property string placeholderText: qsTr("Search files")
    property string shortcutText: "Ctrl+F"
    property bool editable: true
    property string accessibleName: placeholderText

    signal activated()
    signal accepted()
    signal cleared()
    signal downPressed()
    signal escapePressed()

    function focusInput() {
        if (editable) {
            input.forceActiveFocus()
            input.selectAll()
        } else {
            root.forceActiveFocus()
        }
    }

    function selectAll() {
        if (editable)
            input.selectAll()
    }

    implicitWidth: Theme.size.searchWidth
    implicitHeight: Theme.size.searchHeight
    activeFocusOnTab: true

    Accessible.role: editable ? Accessible.EditableText : Accessible.Button
    Accessible.name: accessibleName
    Accessible.onPressAction: {
        if (editable)
            focusInput()
        else
            activated()
    }

    Keys.onReturnPressed: event => {
        if (!root.editable) {
            root.activated()
            event.accepted = true
        }
    }
    Keys.onEnterPressed: event => {
        if (!root.editable) {
            root.activated()
            event.accepted = true
        }
    }
    Keys.onSpacePressed: event => {
        if (!root.editable) {
            root.activated()
            event.accepted = true
        }
    }

    Rectangle {
        anchors.fill: parent
        radius: height / 2
        color: Theme.color.surface1
        border.width: 1
        border.color: (root.activeFocus && !clearButton.activeFocus)
                      ? Theme.color.focusRing
                      : Theme.color.borderStrong

        Rectangle {
            anchors.fill: parent
            radius: parent.radius
            color: !root.editable
                   ? (triggerMouse.pressed ? Theme.color.pressedOverlay
                                           : (triggerMouse.containsMouse ? Theme.color.hoverOverlay : "transparent"))
                   : "transparent"
        }
    }

    MouseArea {
        id: triggerMouse
        anchors.fill: parent
        hoverEnabled: true
        onClicked: {
            if (root.editable)
                input.forceActiveFocus()
            else
                root.activated()
        }
    }

    Icon {
        id: searchIcon
        glyph: Theme.icon.search
        iconSize: Theme.size.iconMd
        color: Theme.color.textMuted
        anchors.left: parent.left
        anchors.leftMargin: Theme.space.lg
        anchors.verticalCenter: parent.verticalCenter
    }

    Rectangle {
        id: shortcutChip
        visible: !root.activeFocus && root.text === "" && root.shortcutText !== ""
        anchors.right: parent.right
        anchors.rightMargin: Theme.space.md
        anchors.verticalCenter: parent.verticalCenter
        width: shortcutLabel.implicitWidth + 2 * Theme.space.sm
        height: shortcutLabel.implicitHeight + 2 * Theme.space.xxs
        radius: height / 2
        color: "transparent"
        border.width: 1
        border.color: Theme.color.borderSubtle

        AText {
            id: shortcutLabel
            anchors.centerIn: parent
            LayoutMirroring.enabled: false
            text: root.shortcutText
            role: Theme.caption
            color: Theme.color.textMuted
        }
    }

    Item {
        id: clearButton
        visible: root.editable && root.text !== ""
        width: Theme.size.iconLg
        height: Theme.size.iconLg
        anchors.right: parent.right
        anchors.rightMargin: Theme.space.sm
        anchors.verticalCenter: parent.verticalCenter
        activeFocusOnTab: visible

        Accessible.role: Accessible.Button
        Accessible.name: qsTr("Clear")
        Accessible.onPressAction: {
            input.text = ""
            root.cleared()
            input.forceActiveFocus()
        }

        Keys.onReturnPressed: {
            input.text = ""
            root.cleared()
            input.forceActiveFocus()
        }
        Keys.onEnterPressed: {
            input.text = ""
            root.cleared()
            input.forceActiveFocus()
        }
        Keys.onSpacePressed: {
            input.text = ""
            root.cleared()
            input.forceActiveFocus()
        }

        Rectangle {
            anchors.fill: parent
            radius: height / 2
            color: clearMouse.pressed ? Theme.color.pressedOverlay
                                      : (clearMouse.containsMouse ? Theme.color.hoverOverlay : "transparent")
        }

        Icon {
            anchors.centerIn: parent
            glyph: Theme.icon.closeX
            iconSize: Theme.size.iconSm
            color: Theme.color.textSecondary
        }

        MouseArea {
            id: clearMouse
            anchors.fill: parent
            hoverEnabled: true
            onClicked: {
                input.text = ""
                root.cleared()
                input.forceActiveFocus()
            }
        }

        FocusRing {
            shown: clearButton.activeFocus
            controlRadius: clearButton.height / 2
        }
    }

    Item {
        anchors.left: searchIcon.right
        anchors.leftMargin: Theme.space.sm
        anchors.right: clearButton.visible ? clearButton.left
                                           : (shortcutChip.visible ? shortcutChip.left : parent.right)
        anchors.rightMargin: Theme.space.sm
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        clip: true

        AText {
            anchors.fill: parent
            visible: input.text === ""
            text: root.placeholderText
            role: Theme.body
            color: Theme.color.textMuted
        }

        TextInput {
            id: input
            anchors.fill: parent
            visible: root.editable
            enabled: root.editable
            focus: root.editable
            color: Theme.color.textPrimary
            selectionColor: Theme.color.selectedFill
            selectedTextColor: Theme.color.textPrimary
            font.pixelSize: Theme.body.pixelSize
            font.weight: Theme.body.weight
            font.letterSpacing: Theme.rtl ? 0 : Theme.body.letterSpacingLatin
            verticalAlignment: TextInput.AlignVCenter
            horizontalAlignment: Theme.rtl ? TextInput.AlignRight : TextInput.AlignLeft
            selectByMouse: true

            Accessible.role: Accessible.EditableText
            Accessible.name: root.accessibleName

            onAccepted: root.accepted()
            Keys.onDownPressed: event => {
                root.downPressed()
                event.accepted = true
            }
            Keys.onEscapePressed: event => {
                if (input.text !== "") {
                    input.text = ""
                    root.cleared()
                }
                root.escapePressed()
                event.accepted = true
            }
        }
    }

    FocusRing {
        shown: root.activeFocus && !clearButton.activeFocus
        controlRadius: root.height / 2
    }
}
