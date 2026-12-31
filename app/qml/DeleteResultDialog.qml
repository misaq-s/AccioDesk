pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import AccioDesk.Models
import AccioDesk.Theme
import AccioDesk.Controls

// Displays files that could not be deleted, with Show in folder, Try again (in-use),
// and an explicit Delete permanently… path (which opens a second confirmation dialog).
Popup {
    id: dialog

    property var failedItems: []
    property int succeededCount: 0
    property string succeededBytesText: ""
    property bool cancelled: false

    signal showInFolderRequested(real entryId)
    signal retryRequested(var entryIds)
    signal permanentDeleteRequested(var entryIds)

    readonly property int failedCount: failedItems ? failedItems.length : 0
    readonly property bool hasInUseItems: {
        if (!failedItems)
            return false
        for (let i = 0; i < failedItems.length; ++i) {
            if (failedItems[i] && failedItems[i].status === LibraryController.InUse)
                return true
        }
        return false
    }
    readonly property bool hasPermanentDeletableItems: {
        if (!failedItems)
            return false
        for (let i = 0; i < failedItems.length; ++i) {
            if (failedItems[i] && Boolean(failedItems[i].canPermanentDelete))
                return true
        }
        return false
    }

    function inUseIds(): var {
        let ids = []
        if (!dialog.failedItems)
            return ids
        for (let i = 0; i < dialog.failedItems.length; ++i) {
            const item = dialog.failedItems[i]
            if (item && item.status === LibraryController.InUse)
                ids.push(item.entryId)
        }
        return ids
    }

    function permanentDeletableIds(): var {
        let ids = []
        if (!dialog.failedItems)
            return ids
        for (let i = 0; i < dialog.failedItems.length; ++i) {
            const item = dialog.failedItems[i]
            if (item && Boolean(item.canPermanentDelete))
                ids.push(item.entryId)
        }
        return ids
    }

    function formatBidiPath(p: string): string {
        return p !== "" ? String.fromCharCode(0x2066) + p + String.fromCharCode(0x2069) : ""
    }

    function summaryText(): string {
        if (dialog.succeededCount > 0) {
            return dialog.succeededBytesText !== ""
                ? qsTr("%1 deleted (%2). %3 could not be deleted.")
                      .arg(dialog.succeededCount).arg(dialog.succeededBytesText).arg(dialog.failedCount)
                : qsTr("%1 deleted. %2 could not be deleted.")
                      .arg(dialog.succeededCount).arg(dialog.failedCount)
        }
        return qsTr("%1 files could not be deleted.").arg(dialog.failedCount)
    }

    parent: Overlay.overlay
    anchors.centerIn: Overlay.overlay
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape
    padding: 0
    width: Math.max(Theme.size.dialogWidth, 480)

    onOpened: closeButton.forceActiveFocus()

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

        ColumnLayout {
            id: body
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: Theme.space.xl
            spacing: Theme.space.md

            AText {
                id: heading
                Layout.fillWidth: true
                text: dialog.cancelled
                      ? qsTr("Deletion stopped")
                      : (dialog.succeededCount > 0
                         ? qsTr("Some files could not be deleted")
                         : qsTr("Files could not be deleted"))
                role: Theme.subtitle
                wrapMode: Text.Wrap
                elide: Text.ElideNone
                Accessible.role: Accessible.Heading
            }

            AText {
                Layout.fillWidth: true
                text: dialog.summaryText()
                textFormat: Text.PlainText
                role: Theme.body
                color: Theme.color.textSecondary
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(240, Math.max(64, failedList.contentHeight))
                color: Theme.color.surface1
                radius: Theme.radius.md
                border.width: 1
                border.color: Theme.color.borderSubtle
                clip: true

                ListView {
                    id: failedList
                    anchors.fill: parent
                    model: dialog.failedItems
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds

                    ScrollBar.vertical: ScrollBar {
                        id: failedBar
                        policy: ScrollBar.AsNeeded
                        contentItem: Rectangle {
                            implicitWidth: Theme.space.xs
                            radius: width / 2
                            color: Theme.color.borderStrong
                            opacity: failedBar.active || failedBar.hovered ? 0.9 : 0.4
                        }
                        background: null
                    }

                    delegate: Item {
                        id: row
                        required property var modelData
                        required property int index

                        width: ListView.view.width
                        implicitHeight: rowLayout.implicitHeight + 2 * Theme.space.sm
                        height: implicitHeight

                        RowLayout {
                            id: rowLayout
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.margins: Theme.space.sm
                            spacing: Theme.space.sm

                            ColumnLayout {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                spacing: 0

                                FileNameText {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    name: row.modelData && row.modelData.name !== undefined
                                          ? String(row.modelData.name) : ""
                                    role: Theme.bodyStrong
                                    maxLines: 1
                                }
                                AText {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    LayoutMirroring.enabled: false
                                    text: dialog.formatBidiPath(
                                              row.modelData && row.modelData.folderPath !== undefined
                                              ? String(row.modelData.folderPath) : "")
                                    textFormat: Text.PlainText
                                    role: Theme.caption
                                    color: Theme.color.textMuted
                                    elide: Text.ElideMiddle
                                    horizontalAlignment: Theme.rtl ? Text.AlignRight : Text.AlignLeft
                                }
                                AText {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    text: row.modelData && row.modelData.reasonText !== undefined
                                          ? String(row.modelData.reasonText) : ""
                                    textFormat: Text.PlainText
                                    role: Theme.caption
                                    color: Theme.color.danger
                                    wrapMode: Text.Wrap
                                    elide: Text.ElideNone
                                }
                            }

                            ActionButton {
                                kind: "ghost"
                                text: qsTr("Show in folder")
                                Layout.alignment: Qt.AlignVCenter
                                onClicked: {
                                    const id = row.modelData && row.modelData.entryId !== undefined
                                               ? Number(row.modelData.entryId) : 0
                                    if (id > 0)
                                        dialog.showInFolderRequested(id)
                                }
                            }
                        }

                        Rectangle {
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            height: 1
                            visible: row.index + 1 < dialog.failedCount
                            color: Theme.color.rowDivider
                        }
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.space.sm

                // Outlined danger button so users know this opens a second stronger confirmation dialog.
                Item {
                    id: permButton
                    visible: dialog.hasPermanentDeletableItems
                    implicitHeight: Theme.size.controlHeight
                    implicitWidth: permLabel.implicitWidth + 2 * Theme.space.lg
                    activeFocusOnTab: visible

                    Accessible.role: Accessible.Button
                    Accessible.name: permLabel.text
                    Accessible.onPressAction: {
                        const ids = dialog.permanentDeletableIds()
                        dialog.close()
                        dialog.permanentDeleteRequested(ids)
                    }

                    Keys.onReturnPressed: {
                        const ids = dialog.permanentDeletableIds()
                        dialog.close()
                        dialog.permanentDeleteRequested(ids)
                    }
                    Keys.onEnterPressed: {
                        const ids = dialog.permanentDeletableIds()
                        dialog.close()
                        dialog.permanentDeleteRequested(ids)
                    }
                    Keys.onSpacePressed: {
                        const ids = dialog.permanentDeletableIds()
                        dialog.close()
                        dialog.permanentDeleteRequested(ids)
                    }

                    Rectangle {
                        anchors.fill: parent
                        radius: height / 2
                        color: Theme.color.surface2
                        border.width: 1
                        border.color: Theme.color.danger

                        Rectangle {
                            anchors.fill: parent
                            radius: parent.radius
                            color: permMouse.pressed ? Theme.color.pressedOverlay
                                                     : (permMouse.containsMouse ? Theme.color.hoverOverlay : "transparent")
                        }
                    }

                    AText {
                        id: permLabel
                        anchors.centerIn: parent
                        text: qsTr("Delete permanently…")
                        role: Theme.bodyStrong
                        color: Theme.color.danger
                    }

                    MouseArea {
                        id: permMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        onClicked: {
                            const ids = dialog.permanentDeletableIds()
                            dialog.close()
                            dialog.permanentDeleteRequested(ids)
                        }
                    }

                    FocusRing {
                        shown: permButton.activeFocus
                        controlRadius: permButton.height / 2
                    }
                }

                Item { Layout.fillWidth: true }

                ActionButton {
                    visible: dialog.hasInUseItems
                    kind: "primary"
                    text: qsTr("Try again")
                    onClicked: {
                        const ids = dialog.inUseIds()
                        dialog.close()
                        dialog.retryRequested(ids)
                    }
                }

                ActionButton {
                    id: closeButton
                    kind: "secondary"
                    text: qsTr("Close")
                    onClicked: dialog.close()
                }
            }
        }
    }
}
