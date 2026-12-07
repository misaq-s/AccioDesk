pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import AccioDesk.Models
import AccioDesk.Theme
import AccioDesk.Controls

// Home side pulse panel (Idea 2 from warm-card-v1.html):
// Space breakdown + Drives summary & scan + Quick folders 2x2 grid.
// Docked on the end side (318 px) when wide, or stacked as a rounded card below on narrow widths.
Item {
    id: panel

    property SpaceModel spaceModel: null
    property DrivesModel drivesModel: null
    property bool embedded: false

    signal spaceRequested()
    signal drivesRequested()

    implicitWidth: Theme.size.pulsePanelWidth
    implicitHeight: panel.embedded
        ? headerBar.implicitHeight + bodyCol.implicitHeight + 2 * Theme.space.md
        : 480

    Accessible.role: Accessible.Pane
    Accessible.name: qsTr("Library pulse")

    CategoryInfo { id: info }

    function formatDriveTitle(label: string, rootPath: string): string {
        let shortRoot = rootPath
        if (shortRoot.length === 3 && shortRoot[1] === ":" && shortRoot[2] === "\\")
            shortRoot = shortRoot.slice(0, 2)
        if (label !== "" && shortRoot !== "")
            return label + " (" + shortRoot + ")"
        return shortRoot !== "" ? shortRoot : label
    }

    function quickFolderTitle(id: string, fallbackName: string): string {
        switch (id) {
        case "downloads": return qsTr("Downloads")
        case "desktop": return qsTr("Desktop")
        case "documents": return qsTr("Documents")
        case "telegram": return qsTr("Telegram Desktop")
        default: return fallbackName
        }
    }

    Rectangle {
        anchors.fill: parent
        color: Theme.color.surface1
        radius: panel.embedded ? Theme.radius.panel : 0
        border.width: panel.embedded ? 1 : 0
        border.color: Theme.color.borderSubtle

        // Start-side divider when docked as an end-side panel.
        Rectangle {
            visible: !panel.embedded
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

        Item {
            id: headerBar
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.size.navItemHeight + Theme.space.sm
            implicitHeight: Theme.size.navItemHeight + Theme.space.sm

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: Theme.space.lg
                anchors.rightMargin: Theme.space.md
                spacing: Theme.space.sm

                AText {
                    Layout.fillWidth: true
                    text: qsTr("Library pulse")
                    role: Theme.bodyStrong
                    color: Theme.color.textSecondary
                    Accessible.role: Accessible.Heading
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

        Flickable {
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: width
            contentHeight: bodyCol.implicitHeight + 2 * Theme.space.md
            interactive: !panel.embedded
            clip: true
            boundsBehavior: Flickable.StopAtBounds

            ScrollBar.vertical: ScrollBar {
                id: pulseScrollBar
                visible: !panel.embedded
                contentItem: Rectangle {
                    implicitWidth: Theme.space.xs
                    radius: width / 2
                    color: Theme.color.borderStrong
                    opacity: pulseScrollBar.active || pulseScrollBar.hovered ? 0.9 : 0.4
                }
                background: null
            }

            ColumnLayout {
                id: bodyCol
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: Theme.space.md
                spacing: Theme.space.sm

                // a) Space block
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: Theme.space.xs

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.space.sm

                        AText {
                            text: qsTr("Space")
                            role: Theme.bodyStrong
                            Accessible.role: Accessible.Heading
                        }
                        AText {
                            Layout.fillWidth: true
                            text: panel.spaceModel ? panel.spaceModel.totalBytesText : ""
                            role: Theme.caption
                            color: Theme.color.textMuted
                        }
                        ActionButton {
                            kind: "ghost"
                            text: qsTr("Open Space")
                            onClicked: panel.spaceRequested()
                        }
                    }

                    Rectangle {
                        id: spaceBar
                        Layout.fillWidth: true
                        Layout.preferredHeight: Theme.space.md
                        radius: Theme.radius.pill
                        color: Theme.color.thumbBg
                        clip: true

                        Row {
                            anchors.fill: parent
                            spacing: Theme.space.xxs

                            Repeater {
                                model: panel.spaceModel

                                delegate: Rectangle {
                                    id: seg
                                    required property string key
                                    required property double fraction

                                    visible: seg.fraction > 0
                                    height: spaceBar.height
                                    width: seg.fraction > 0
                                           ? Math.max(Theme.space.xs,
                                                      Math.round(spaceBar.width * seg.fraction) - Theme.space.xxs)
                                           : 0
                                    radius: Theme.space.xxs
                                    color: Theme.categoryColor(seg.key)
                                }
                            }
                        }
                    }

                    GridLayout {
                        Layout.fillWidth: true
                        columns: 2
                        columnSpacing: Theme.space.md
                        rowSpacing: Theme.space.xs

                        Repeater {
                            model: panel.spaceModel

                            delegate: RowLayout {
                                id: legendItem
                                required property string key
                                required property string bytesText

                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                spacing: Theme.space.xs

                                Rectangle {
                                    Layout.preferredWidth: Theme.space.sm
                                    Layout.preferredHeight: Theme.space.sm
                                    radius: Theme.space.xxs
                                    color: Theme.categoryColor(legendItem.key)
                                }
                                AText {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    text: info.title(legendItem.key) + " · " + legendItem.bytesText
                                    role: Theme.caption
                                    color: Theme.color.textSecondary
                                    elide: Text.ElideRight
                                }
                            }
                        }
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 1
                    color: Theme.color.rowDivider
                }

                // b) Drives block
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: Theme.space.xs

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.space.sm

                        AText {
                            Layout.fillWidth: true
                            text: qsTr("Drives")
                            role: Theme.bodyStrong
                            Accessible.role: Accessible.Heading
                        }
                        ActionButton {
                            kind: "ghost"
                            text: qsTr("Manage")
                            onClicked: panel.drivesRequested()
                        }
                    }

                    Repeater {
                        model: panel.drivesModel

                        delegate: Rectangle {
                            id: driveCard
                            required property string rootPath
                            required property string label
                            required property bool connected
                            required property bool included
                            required property string indexedBytesText

                            readonly property string driveTitle: panel.formatDriveTitle(
                                driveCard.label, driveCard.rootPath)
                            readonly property string driveSub: !driveCard.connected
                                ? qsTr("Unplugged")
                                  + (driveCard.indexedBytesText !== "" ? " · " + driveCard.indexedBytesText : "")
                                : (!driveCard.included
                                   ? qsTr("Not in the library")
                                   : qsTr("Connected")
                                     + (driveCard.indexedBytesText !== "" ? " · " + driveCard.indexedBytesText : ""))

                            Layout.fillWidth: true
                            implicitHeight: driveRow.implicitHeight + 2 * (Theme.space.xs + 2)
                            radius: Theme.radius.xl
                            color: driveCard.connected ? Theme.color.surfaceChrome : Theme.color.thumbBg
                            border.width: 1
                            border.color: driveCard.connected ? Theme.color.borderSubtle : Theme.color.warning

                            RowLayout {
                                id: driveRow
                                anchors.fill: parent
                                anchors.leftMargin: Theme.space.sm
                                anchors.rightMargin: Theme.space.sm
                                anchors.topMargin: Theme.space.xs + 2
                                anchors.bottomMargin: Theme.space.xs + 2
                                spacing: Theme.space.sm

                                Icon {
                                    glyph: driveCard.connected ? Theme.icon.drives : Theme.icon.plugOff
                                    iconSize: Theme.size.iconMd
                                    color: driveCard.connected ? Theme.color.accentText : Theme.color.warning
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    spacing: 0

                                    FileNameText {
                                        Layout.fillWidth: true
                                        name: driveCard.driveTitle
                                        role: Theme.caption
                                        color: Theme.color.textPrimary
                                    }
                                    AText {
                                        Layout.fillWidth: true
                                        text: driveCard.driveSub
                                        role: Theme.caption
                                        color: driveCard.connected ? Theme.color.textMuted : Theme.color.warning
                                        elide: Text.ElideRight
                                    }
                                }
                            }
                        }
                    }

                    ActionButton {
                        Layout.fillWidth: true
                        kind: "secondary"
                        glyph: Theme.icon.arrowsClockwise
                        text: qsTr("Scan again")
                        softDisabled: LibraryController.scanning
                        disabledReason: LibraryController.scanning ? qsTr("A scan is already running.") : ""
                        onClicked: LibraryController.startScan()
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 1
                    color: Theme.color.rowDivider
                    visible: LibraryController.quickFolders.length > 0
                }

                // c) Quick folders block
                ColumnLayout {
                    Layout.fillWidth: true
                    visible: LibraryController.quickFolders.length > 0
                    spacing: Theme.space.xs

                    AText {
                        Layout.fillWidth: true
                        text: qsTr("Quick folders")
                        role: Theme.bodyStrong
                        Accessible.role: Accessible.Heading
                    }

                    Flow {
                        id: quickFlow
                        Layout.fillWidth: true
                        spacing: Theme.space.xs

                        Repeater {
                            model: LibraryController.quickFolders

                            delegate: Item {
                                id: folderCard
                                required property var modelData

                                readonly property string folderId: folderCard.modelData.id
                                    ? String(folderCard.modelData.id) : ""
                                readonly property string folderPath: folderCard.modelData.path
                                    ? String(folderCard.modelData.path) : ""
                                readonly property string folderTitle: panel.quickFolderTitle(
                                    folderId,
                                    folderCard.modelData.name ? String(folderCard.modelData.name) : "")

                                width: Math.min(quickFlow.width, folderRow.implicitWidth + 2 * Theme.space.sm)
                                height: Math.max(Theme.size.chipHeight,
                                                 folderRow.implicitHeight + 2 * (Theme.space.xxs + 2))
                                activeFocusOnTab: true

                                Accessible.role: Accessible.Button
                                Accessible.name: folderCard.folderTitle
                                Accessible.onPressAction: LibraryController.openQuickFolder(folderCard.folderPath)

                                Keys.onReturnPressed: LibraryController.openQuickFolder(folderCard.folderPath)
                                Keys.onEnterPressed: LibraryController.openQuickFolder(folderCard.folderPath)
                                Keys.onSpacePressed: LibraryController.openQuickFolder(folderCard.folderPath)

                                Rectangle {
                                    anchors.fill: parent
                                    radius: Theme.radius.xl
                                    color: Theme.color.surfaceChrome
                                    border.width: 1
                                    border.color: folderMouse.containsMouse
                                                  ? Theme.color.borderStrong
                                                  : Theme.color.borderSubtle

                                    Rectangle {
                                        anchors.fill: parent
                                        radius: parent.radius
                                        color: folderMouse.pressed
                                               ? Theme.color.pressedOverlay
                                               : (folderMouse.containsMouse ? Theme.color.hoverOverlay : "transparent")
                                    }
                                }

                                Row {
                                    id: folderRow
                                    anchors.centerIn: parent
                                    spacing: Theme.space.xs

                                    Icon {
                                        glyph: Theme.icon.folder
                                        iconSize: Theme.size.iconSm
                                        color: Theme.color.accentText
                                        anchors.verticalCenter: parent.verticalCenter
                                    }
                                    AText {
                                        id: folderLabel
                                        width: Math.min(implicitWidth,
                                                        Math.max(0, quickFlow.width - 2 * Theme.space.sm
                                                                    - Theme.size.iconSm - Theme.space.xs))
                                        text: folderCard.folderTitle
                                        role: Theme.caption
                                        color: Theme.color.textPrimary
                                        elide: Text.ElideRight
                                        anchors.verticalCenter: parent.verticalCenter
                                    }
                                }

                                MouseArea {
                                    id: folderMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    onClicked: LibraryController.openQuickFolder(folderCard.folderPath)
                                }

                                FocusRing {
                                    shown: folderCard.activeFocus
                                    controlRadius: Theme.radius.xl
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
