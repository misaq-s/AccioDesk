pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import AccioDesk.Models
import AccioDesk.Theme
import AccioDesk.Controls

// Drives of the library (F-032, T-006): include/exclude connected drives, remove unplugged drives, scan again.
Item {
    id: page

    signal closeRequested()

    readonly property int margin: width < Theme.size.narrowWindowWidth ? Theme.space.pageMarginNarrow
                                                                        : Theme.space.pageMargin

    DrivesModel { id: drives }

    // A finished scan changes the file counts and the free space.
    Connections {
        target: LibraryController
        function onStateChanged() {
            if (!LibraryController.scanning)
                drives.reload()
        }
    }

    Shortcut {
        sequence: "Alt+Left"
        enabled: page.visible && !removeDialog.visible
        onActivated: page.closeRequested()
    }

    Shortcut {
        sequence: "Escape"
        enabled: page.visible && !removeDialog.visible
        onActivated: page.closeRequested()
    }

    TapHandler {
        acceptedButtons: Qt.BackButton
        onTapped: page.closeRequested()
    }

    RemoveDriveDialog {
        id: removeDialog
        onConfirmed: idx => drives.removeFromLibrary(idx)
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: page.margin
        spacing: Theme.space.md

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.space.md

            ActionButton {
                glyph: Theme.icon.arrowLeft
                mirroredIcon: true
                accessibleName: qsTr("Back")
                onClicked: page.closeRequested()
            }
            AText {
                Layout.fillWidth: true
                text: qsTr("Drives and folders")
                role: Theme.largeTitle
                Accessible.role: Accessible.Heading
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            color: Theme.color.surface1
            radius: Theme.radius.panel
            border.width: 1
            border.color: Theme.color.borderSubtle
            clip: true

            ListView {
                anchors.fill: parent
                model: drives
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                Accessible.role: Accessible.List
                Accessible.name: qsTr("Drives and folders")

                delegate: Item {
                    id: row
                    required property int index
                    required property string rootPath
                    required property string label
                    required property bool connected
                    required property bool included
                    required property bool indexed
                    required property string filesText

                    width: ListView.view.width
                    height: Theme.size.fileRowHeight + 2 * Theme.space.sm

                    readonly property string status: !connected ? qsTr("Not connected")
                        : (!included ? qsTr("Not in the library")
                        : (indexed ? qsTr("%1 files").arg(filesText) : qsTr("Not scanned yet")))

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: Theme.space.lg
                        anchors.rightMargin: Theme.space.lg
                        spacing: Theme.space.lg

                        Icon {
                            glyph: row.connected ? Theme.icon.drives : Theme.icon.plugOff
                            iconSize: Theme.size.iconLg
                            color: row.connected ? Theme.color.textSecondary : Theme.color.warning
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            spacing: 0

                            FileNameText {
                                Layout.fillWidth: true
                                name: row.rootPath
                                role: Theme.bodyStrong
                            }
                            AText {
                                Layout.fillWidth: true
                                text: row.label !== "" ? row.label + " - " + row.status : row.status
                                role: Theme.caption
                                color: row.connected ? Theme.color.textMuted : Theme.color.warning
                                elide: Text.ElideRight
                            }
                        }
                        ActionButton {
                            visible: !row.connected && row.indexed
                            kind: "secondary"
                            text: qsTr("Remove from library")
                            softDisabled: LibraryController.scanning
                            disabledReason: LibraryController.scanning
                                            ? qsTr("Wait for the scan to finish before removing a drive.")
                                            : ""
                            onClicked: {
                                removeDialog.driveIndex = row.index
                                removeDialog.driveName = row.label !== ""
                                    ? row.label + " (" + row.rootPath + ")"
                                    : row.rootPath
                                removeDialog.open()
                            }
                        }
                        DriveCheckBox {
                            visible: row.connected
                            text: qsTr("In the library")
                            enabled: row.connected
                            checked: row.included
                            onToggled: drives.setIncluded(row.index, checked)
                        }
                    }

                    Rectangle {
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.bottom: parent.bottom
                        height: 1
                        color: Theme.color.rowDivider
                    }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.space.md

            AText {
                Layout.fillWidth: true
                visible: !LibraryController.scanning
                text: qsTr("Changes take effect at the next scan.")
                color: Theme.color.textMuted
                wrapMode: Text.Wrap
            }
            StatusPill {
                visible: LibraryController.scanning
                clickable: false
                glyph: Theme.icon.arrowsClockwise
                text: qsTr("Looking for files… %1 found").arg(LibraryController.foundFilesText)
            }
            Item {
                Layout.fillWidth: true
                visible: LibraryController.scanning
            }
            ActionButton {
                visible: LibraryController.scanning
                kind: "secondary"
                text: qsTr("Stop")
                onClicked: LibraryController.cancelScan()
            }
            ActionButton {
                text: qsTr("Scan again")
                glyph: Theme.icon.arrowsClockwise
                kind: "secondary"
                softDisabled: LibraryController.scanning
                disabledReason: LibraryController.scanning ? qsTr("A scan is already running.") : ""
                onClicked: LibraryController.startScan()
            }
        }
    }
}
