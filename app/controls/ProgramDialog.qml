import QtQuick
import QtQuick.Controls.Basic
import AccioDesk.Theme

// Asks before a program is opened. Modal; Escape cancels; the default focus is on "Cancel",
// never on the action that starts the program.
Popup {
    id: dialog

    property string fileName
    signal confirmed()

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
                width: parent.width
                text: qsTr("Open this program?")
                role: Theme.subtitle
                Accessible.role: Accessible.Heading
            }
            AText {
                width: parent.width
                text: qsTr("%1 is a program. Open it only if you trust where it came from.")
                          .arg("\u2066" + dialog.fileName + "\u2069")
                textFormat: Text.PlainText
                role: Theme.body
                color: Theme.color.textSecondary
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }
            Row {
                spacing: Theme.space.sm
                anchors.right: parent.right

                ActionButton {
                    kind: "primary"
                    text: qsTr("Open")
                    onClicked: {
                        dialog.close()
                        dialog.confirmed()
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
