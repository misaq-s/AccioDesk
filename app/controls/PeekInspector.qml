pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import AccioDesk.Theme

// End-side 318 px preview & metadata panel (warm-card-v1.html Peek Inspector).
// Header "Preview" + close button, scaled preview area, FileNameText, metadata,
// unplugged NoticeLine, soft-disabled Open / Show in folder actions, and keyboard hint.
Item {
    id: panel

    property string fileName: ""
    property string sizeText: ""
    property string dateText: ""
    property string folderPath: ""
    property string driveLabel: ""
    property bool driveConnected: true
    property bool onlineOnly: false
    property string categoryKey: ""
    property string thumbKey: ""
    property bool program: false
    property bool hasSelection: fileName !== ""
    property bool canDelete: true
    property string deleteDisabledReason: ""

    signal closeRequested()
    signal openRequested()
    signal showInFolderRequested()
    signal copyPathRequested()
    signal deleteRequested()

    readonly property bool isFolder: categoryKey === "folder"
    readonly property string offlineReason: !driveConnected
        ? (isFolder ? qsTr("Connect the drive to open this folder.")
                    : qsTr("Connect the drive to open this file."))
        : ""
    readonly property string effectiveDeleteDisabledReason: {
        if (!panel.hasSelection)
            return ""
        if (!panel.driveConnected)
            return qsTr("Connect the drive to delete this file.")
        if (panel.isFolder)
            return qsTr("Folders cannot be deleted here.")
        if (!panel.canDelete)
            return panel.deleteDisabledReason
        return ""
    }

    implicitWidth: Theme.size.peekPanelWidth
    width: Theme.size.peekPanelWidth

    Accessible.role: Accessible.Pane
    Accessible.name: qsTr("Preview")

    CategoryInfo { id: catInfo }

    Rectangle {
        anchors.fill: parent
        color: Theme.color.surface1

        // Inner edge divider (start side of this end-side panel; mirrors in RTL).
        Rectangle {
            anchors.left: parent.left
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            width: 1
            color: Theme.color.borderSubtle
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // Header
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.size.navItemHeight + Theme.space.sm

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: Theme.space.lg
                anchors.rightMargin: Theme.space.sm
                spacing: Theme.space.sm

                AText {
                    Layout.fillWidth: true
                    text: qsTr("Preview")
                    role: Theme.bodyStrong
                    color: Theme.color.textSecondary
                    Accessible.role: Accessible.Heading
                }

                ActionButton {
                    glyph: Theme.icon.closeX
                    kind: "ghost"
                    accessibleName: qsTr("Close preview")
                    onClicked: panel.closeRequested()
                }
            }

            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: 1
                color: Theme.color.borderSubtle
            }
        }

        // Scrollable body
        Flickable {
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: width
            contentHeight: bodyCol.implicitHeight + 2 * Theme.space.md
            clip: true
            boundsBehavior: Flickable.StopAtBounds

            ColumnLayout {
                id: bodyCol
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: Theme.space.md
                spacing: Theme.space.sm

                // Scaled preview area
                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: Theme.size.gridThumbSize + Theme.space.lg
                    radius: Theme.radius.gridCell
                    color: Theme.color.thumbBg
                    clip: true

                    Image {
                        id: previewImg
                        anchors.fill: parent
                        anchors.margins: Theme.space.sm
                        visible: panel.thumbKey !== "" && status === Image.Ready
                        source: panel.thumbKey !== "" ? "image://thumbs/" + panel.thumbKey : ""
                        sourceSize: Qt.size(512, 512)
                        asynchronous: true
                        fillMode: Image.PreserveAspectFit
                    }

                    Rectangle {
                        visible: !previewImg.visible && panel.categoryKey === "document"
                        anchors.centerIn: parent
                        width: Math.round(parent.height * 0.54)
                        height: Math.round(parent.height * 0.80)
                        radius: Theme.radius.xs
                        color: Theme.color.surface1
                        border.width: 1
                        border.color: Theme.color.borderSubtle

                        Column {
                            anchors.fill: parent
                            anchors.margins: Theme.space.md
                            spacing: Theme.space.sm

                            Rectangle { width: parent.width * 0.55; height: 5; radius: 2; color: Theme.color.textMuted }
                            Rectangle { width: parent.width * 0.88; height: 3; radius: 1; color: Theme.color.borderStrong }
                            Rectangle { width: parent.width * 0.76; height: 3; radius: 1; color: Theme.color.borderStrong }
                            Rectangle { width: parent.width * 0.84; height: 3; radius: 1; color: Theme.color.borderStrong }
                            Rectangle { width: parent.width * 0.68; height: 3; radius: 1; color: Theme.color.borderStrong }
                            Rectangle { width: parent.width * 0.80; height: 3; radius: 1; color: Theme.color.borderStrong }
                        }
                    }

                    Icon {
                        visible: !previewImg.visible && panel.categoryKey !== "document"
                        anchors.centerIn: parent
                        glyph: panel.program ? Theme.icon.appWindow : Theme.icon.forCategory(panel.categoryKey)
                        iconSize: Theme.size.iconLg * 2
                        color: Theme.categoryColor(panel.categoryKey)
                    }

                    Rectangle {
                        visible: panel.categoryKey === "video"
                        anchors.centerIn: parent
                        width: Theme.size.iconLg + Theme.space.md
                        height: width
                        radius: width / 2
                        color: Theme.color.scrim

                        Icon {
                            anchors.centerIn: parent
                            glyph: Theme.icon.play
                            filled: true
                            iconSize: Theme.size.iconMd
                            color: Theme.color.onCard
                        }
                    }
                }

                // Name + category kind
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: Theme.space.xxs

                    FileNameText {
                        Layout.fillWidth: true
                        name: panel.fileName
                        role: Theme.subtitle
                        color: Theme.color.textPrimary
                        maxLines: 3
                    }

                    AText {
                        Layout.fillWidth: true
                        text: panel.isFolder ? qsTr("Folder")
                              : (panel.program ? qsTr("Program") : catInfo.title(panel.categoryKey))
                        role: Theme.caption
                        color: Theme.color.textSecondary
                    }
                }

                // Unplugged drive warning
                NoticeLine {
                    Layout.fillWidth: true
                    glyph: Theme.icon.plugOff
                    tone: Theme.color.warning
                    text: (!panel.driveConnected && panel.hasSelection)
                          ? (panel.driveLabel !== ""
                             ? qsTr("This file is on %1, which is not connected. Connect the drive to open it.").arg(panel.driveLabel)
                             : qsTr("This drive is not connected. Connect the drive to open the file."))
                          : ""
                }

                // Metadata grid
                GridLayout {
                    Layout.fillWidth: true
                    columns: 2
                    columnSpacing: Theme.space.md
                    rowSpacing: Theme.space.xs

                    AText {
                        text: qsTr("Size")
                        role: Theme.caption
                        color: Theme.color.textMuted
                    }
                    AText {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        text: panel.sizeText
                        role: Theme.caption
                        color: Theme.color.textPrimary
                    }

                    AText {
                        text: qsTr("Modified")
                        role: Theme.caption
                        color: Theme.color.textMuted
                    }
                    AText {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        text: panel.dateText
                        role: Theme.caption
                        color: Theme.color.textPrimary
                    }

                    AText {
                        Layout.alignment: Qt.AlignTop
                        text: panel.isFolder ? qsTr("Location") : qsTr("Folder")
                        role: Theme.caption
                        color: Theme.color.textMuted
                    }
                    FileNameText {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        Layout.preferredHeight: implicitHeight
                        name: panel.folderPath
                        role: Theme.caption
                        color: Theme.color.textPrimary
                        maxLines: 3
                    }

                    AText {
                        Layout.alignment: Qt.AlignTop
                        text: qsTr("Drive")
                        role: Theme.caption
                        color: Theme.color.textMuted
                    }
                    AText {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        text: panel.driveLabel
                              + (!panel.driveConnected && panel.hasSelection
                                 ? " · " + qsTr("not connected") : "")
                        role: Theme.caption
                        color: Theme.color.textPrimary
                        wrapMode: Text.Wrap
                    }
                }

                // Actions
                Flow {
                    Layout.fillWidth: true
                    spacing: Theme.space.sm

                    ActionButton {
                        kind: "primary"
                        text: panel.isFolder ? qsTr("Open folder") : qsTr("Open")
                        softDisabled: !panel.driveConnected || !panel.hasSelection
                        disabledReason: panel.offlineReason
                        onClicked: panel.openRequested()
                    }
                    ActionButton {
                        kind: "secondary"
                        text: panel.isFolder ? qsTr("Show in parent folder") : qsTr("Show in folder")
                        glyph: Theme.icon.folderOpen
                        softDisabled: !panel.driveConnected || !panel.hasSelection
                        disabledReason: panel.offlineReason
                        onClicked: panel.showInFolderRequested()
                    }
                    ActionButton {
                        kind: "secondary"
                        text: qsTr("Copy path")
                        glyph: Theme.icon.copy
                        softDisabled: !panel.hasSelection
                        onClicked: panel.copyPathRequested()
                    }
                    ActionButton {
                        kind: "secondary"
                        text: qsTr("Delete")
                        glyph: Theme.icon.trash
                        softDisabled: !panel.driveConnected || panel.isFolder || !panel.hasSelection || !panel.canDelete
                        disabledReason: panel.effectiveDeleteDisabledReason
                        onClicked: panel.deleteRequested()
                    }
                }

                AText {
                    Layout.fillWidth: true
                    visible: panel.effectiveDeleteDisabledReason !== ""
                    text: panel.effectiveDeleteDisabledReason
                    role: Theme.caption
                    color: Theme.color.textMuted
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                }

                // Keyboard hint
                AText {
                    Layout.fillWidth: true
                    text: qsTr("Space toggles preview. Arrow keys move between files.")
                    role: Theme.caption
                    color: Theme.color.textMuted
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                }
            }
        }
    }
}
