pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import AccioDesk.Theme
import AccioDesk.Controls

// Confirms removing an unplugged drive from the AccioDesk index (T-006).
// Modal; Escape cancels; default focus is on Cancel.
Popup {
    id: dialog

    property int driveIndex: -1
    property string driveName: ""
    signal confirmed(int driveIndex)

    parent: Overlay.overlay
    anchors.centerIn: Overlay.overlay
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape
    padding: 0
    width: Theme.size.dialogWidth

    onOpened: cancelButton.forceActiveFocus()

    Overlay.modal: Rectangle { color: Theme.color.scrim }

    background: Rectangle {
        color: Theme.color.surfaceRaised
        radius: Theme.radius.xl
        border.width: 1
        border.color: Theme.color.borderSubtle
    }

    contentItem: Item {
        implicitHeight: body.implicitHeight + 2 * Theme.space.xl
        LayoutMirroring.enabled: Theme.rtl
        LayoutMirroring.childrenInherit: true
        Accessible.role: Accessible.Dialog
        Accessible.name: heading.text

        Column {
            id: body
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: Theme.space.xl
            spacing: Theme.space.md

            AText {
                id: heading
                width: body.width
                text: dialog.driveName !== ""
                      ? qsTr("Remove %1 from the library?").arg(
                            String.fromCharCode(0x2066) + dialog.driveName + String.fromCharCode(0x2069))
                      : qsTr("Remove this drive from the library?")
                role: Theme.subtitle
                wrapMode: Text.Wrap
                elide: Text.ElideNone
                Accessible.role: Accessible.Heading
            }
            AText {
                width: body.width
                text: qsTr("The files stay on the drive; only the list in AccioDesk is removed.")
                textFormat: Text.PlainText
                role: Theme.body
                color: Theme.color.textSecondary
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }
            Row {
                spacing: Theme.space.sm
                anchors.right: body.right

                ActionButton {
                    kind: "primary"
                    text: qsTr("Remove")
                    onClicked: {
                        const idx = dialog.driveIndex
                        dialog.close()
                        dialog.confirmed(idx)
                    }
                }
                ActionButton {
                    id: cancelButton
                    kind: "secondary"
                    text: qsTr("Cancel")
                    onClicked: dialog.close()
                }
            }
        }
    }
}
