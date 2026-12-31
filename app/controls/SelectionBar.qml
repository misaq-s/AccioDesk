pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import AccioDesk.Theme

// Compact action bar shown above the file list/grid when one or more items are selected.
// Displays selection count, total size, optional online-only size note, soft-disabled action
// buttons, and a plain visible muted reason line whenever Delete or Copy file is unavailable.
Rectangle {
    id: bar

    property int selectedCount: 0
    property string countText: ""
    property string totalSizeText: ""
    property bool hasOnlineOnly: false
    property string onlineOnlySizeText: ""
    property bool canOpen: false
    property string openDisabledReason: ""
    property bool canShowInFolder: false
    property string showInFolderDisabledReason: ""
    property bool canCopyFiles: false
    property string copyFilesDisabledReason: ""
    property bool canDelete: false
    property string deleteDisabledReason: ""

    signal openRequested()
    signal showInFolderRequested()
    signal copyFilesRequested()
    signal copyPathsRequested()
    signal deleteRequested()
    signal clearRequested()

    readonly property string displayCount: bar.countText !== "" ? bar.countText
                                                                : String(bar.selectedCount)
    readonly property string reasonText: {
        const delReason = (!bar.canDelete && bar.deleteDisabledReason !== "")
            ? bar.deleteDisabledReason : ""
        const copyReason = (!bar.canCopyFiles && bar.copyFilesDisabledReason !== "")
            ? bar.copyFilesDisabledReason : ""
        if (delReason !== "" && copyReason !== "" && delReason !== copyReason)
            return delReason + " · " + copyReason
        return delReason !== "" ? delReason : copyReason
    }

    implicitHeight: layout.implicitHeight + 2 * Theme.space.sm
    color: Theme.color.surface2
    border.width: 1
    border.color: Theme.color.borderSubtle
    radius: Theme.radius.panel

    Accessible.role: Accessible.ToolBar
    Accessible.name: qsTr("Selection actions")

    ColumnLayout {
        id: layout
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.leftMargin: Theme.space.md
        anchors.rightMargin: Theme.space.md
        anchors.topMargin: Theme.space.sm
        spacing: Theme.space.xs

        Flow {
            Layout.fillWidth: true
            spacing: Theme.space.sm

            Row {
                spacing: Theme.space.xs
                height: Theme.size.controlHeight

                AText {
                    text: bar.totalSizeText !== ""
                          ? qsTr("%1 selected · %2").arg(bar.displayCount).arg(bar.totalSizeText)
                          : qsTr("%1 selected · %2").arg(bar.displayCount).arg("—")
                    role: Theme.bodyStrong
                    color: Theme.color.textPrimary
                    anchors.verticalCenter: parent.verticalCenter
                }

                AText {
                    visible: bar.hasOnlineOnly
                    text: qsTr("(%1 online-only)").arg(bar.onlineOnlySizeText)
                    role: Theme.caption
                    color: Theme.color.textMuted
                    anchors.verticalCenter: parent.verticalCenter
                }
            }

            ActionButton {
                kind: "secondary"
                text: qsTr("Open")
                softDisabled: !bar.canOpen
                disabledReason: bar.openDisabledReason
                onClicked: bar.openRequested()
            }

            ActionButton {
                kind: "secondary"
                text: qsTr("Show in folder")
                glyph: Theme.icon.folderOpen
                softDisabled: !bar.canShowInFolder
                disabledReason: bar.showInFolderDisabledReason
                onClicked: bar.showInFolderRequested()
            }

            ActionButton {
                kind: "secondary"
                text: qsTr("Copy file")
                glyph: Theme.icon.copy
                softDisabled: !bar.canCopyFiles
                disabledReason: bar.copyFilesDisabledReason
                onClicked: bar.copyFilesRequested()
            }

            ActionButton {
                kind: "secondary"
                text: qsTr("Copy path")
                onClicked: bar.copyPathsRequested()
            }

            ActionButton {
                kind: "secondary"
                text: qsTr("Delete")
                glyph: Theme.icon.trash
                softDisabled: !bar.canDelete
                disabledReason: bar.deleteDisabledReason
                onClicked: bar.deleteRequested()
            }

            ActionButton {
                kind: "ghost"
                text: qsTr("Clear")
                glyph: Theme.icon.closeX
                onClicked: bar.clearRequested()
            }
        }

        AText {
            Layout.fillWidth: true
            visible: bar.reasonText !== ""
            text: bar.reasonText
            role: Theme.caption
            color: Theme.color.textMuted
            wrapMode: Text.Wrap
            elide: Text.ElideNone
        }
    }
}
