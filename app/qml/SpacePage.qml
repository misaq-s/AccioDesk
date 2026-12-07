pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import AccioDesk.Models
import AccioDesk.Theme
import AccioDesk.Controls

// Space: segmented category usage summary and connected/disconnected drive cards (F-024).
Item {
    id: page

    signal closeRequested()

    readonly property int margin: width < Theme.size.narrowWindowWidth ? Theme.space.pageMarginNarrow
                                                                        : Theme.space.pageMargin
    readonly property bool libraryEmpty: LibraryController.state === LibraryController.Empty

    CategoryInfo { id: info }
    SpaceModel { id: space }
    DrivesModel { id: drives }

    function formatDriveTitle(label: string, rootPath: string): string {
        let shortRoot = rootPath
        if (shortRoot.length === 3 && shortRoot[1] === ":" && shortRoot[2] === "\\")
            shortRoot = shortRoot.slice(0, 2)
        if (label !== "" && shortRoot !== "")
            return label + " (" + shortRoot + ")"
        return shortRoot !== "" ? shortRoot : label
    }

    // A finished scan changes the free space.
    Connections {
        target: LibraryController
        function onStateChanged() {
            if (!LibraryController.scanning)
                drives.reload()
        }
    }

    Shortcut {
        sequences: ["Escape", "Alt+Left"]
        enabled: page.visible
        onActivated: page.closeRequested()
    }

    TapHandler {
        acceptedButtons: Qt.BackButton
        onTapped: page.closeRequested()
    }

    Flickable {
        anchors.fill: parent
        anchors.margins: page.margin
        contentWidth: width
        contentHeight: content.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds

        ColumnLayout {
            id: content
            width: parent.width
            spacing: Theme.space.lg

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
                    text: qsTr("Space")
                    role: Theme.largeTitle
                    Accessible.role: Accessible.Heading
                }
                AText {
                    Layout.fillWidth: true
                    visible: !page.libraryEmpty
                    text: qsTr("%1 in %2 files").arg(space.totalBytesText).arg(space.totalCountText)
                    color: Theme.color.textMuted
                    Layout.alignment: Qt.AlignBaseline
                }
            }

            AText {
                Layout.fillWidth: true
                visible: page.libraryEmpty
                text: qsTr("Scan your drives from the Home page to see how space is used.")
                color: Theme.color.textMuted
                wrapMode: Text.Wrap
            }

            // Segmented summary card + per-category bars using Theme.categoryColor(key)
            Rectangle {
                Layout.fillWidth: true
                visible: !page.libraryEmpty
                implicitHeight: summaryCol.implicitHeight + 2 * Theme.space.lg
                radius: Theme.radius.panel
                color: Theme.color.surface1
                border.width: 1
                border.color: Theme.color.borderSubtle

                ColumnLayout {
                    id: summaryCol
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: Theme.space.lg
                    spacing: Theme.space.md

                    Rectangle {
                        id: summaryBar
                        Layout.fillWidth: true
                        Layout.preferredHeight: Theme.space.md + Theme.space.xxs
                        radius: Theme.radius.pill
                        color: Theme.color.thumbBg
                        clip: true

                        Row {
                            anchors.fill: parent
                            spacing: Theme.space.xxs

                            Repeater {
                                model: page.libraryEmpty ? null : space

                                delegate: Rectangle {
                                    id: seg
                                    required property string key
                                    required property double fraction

                                    visible: seg.fraction > 0
                                    height: summaryBar.height
                                    width: seg.fraction > 0
                                           ? Math.max(Theme.space.xs,
                                                      Math.round(summaryBar.width * seg.fraction) - Theme.space.xxs)
                                           : 0
                                    radius: Theme.space.xxs
                                    color: Theme.categoryColor(seg.key)
                                }
                            }
                        }
                    }

                    Repeater {
                        model: page.libraryEmpty ? null : space

                        delegate: RowLayout {
                            id: row
                            required property string key
                            required property string bytesText
                            required property string countText
                            required property double fraction

                            Layout.fillWidth: true
                            Layout.preferredHeight: Theme.size.fileRowHeight
                            spacing: Theme.space.md

                            Icon {
                                glyph: Theme.icon.forCategory(row.key)
                                iconSize: Theme.size.iconLg
                                color: Theme.categoryColor(row.key)
                            }
                            AText {
                                Layout.preferredWidth: Theme.size.tileMinWidth / 2
                                text: info.title(row.key)
                                elide: Text.ElideRight
                            }
                            Rectangle {
                                Layout.fillWidth: true
                                Layout.preferredHeight: Theme.space.sm
                                radius: Theme.radius.pill
                                color: Theme.color.thumbBg

                                Rectangle {
                                    anchors.left: parent.left
                                    anchors.top: parent.top
                                    anchors.bottom: parent.bottom
                                    width: parent.width * Math.max(0, Math.min(1, row.fraction))
                                    radius: Theme.radius.pill
                                    color: Theme.categoryColor(row.key)
                                }
                            }
                            AText {
                                Layout.preferredWidth: Theme.size.tileMinWidth / 2
                                text: row.bytesText
                                horizontalAlignment: Text.AlignRight
                            }
                            AText {
                                Layout.preferredWidth: Theme.size.tileMinWidth / 2
                                text: qsTr("%1 files").arg(row.countText)
                                role: Theme.caption
                                color: Theme.color.textMuted
                                horizontalAlignment: Text.AlignRight
                            }
                        }
                    }
                }
            }

            AText {
                Layout.fillWidth: true
                visible: !page.libraryEmpty
                text: qsTr("Drives")
                role: Theme.subtitle
                Accessible.role: Accessible.Heading
            }

            GridLayout {
                Layout.fillWidth: true
                visible: !page.libraryEmpty
                columns: page.width >= Theme.size.navAutoCollapseWidth ? 3 : (page.width >= 680 ? 2 : 1)
                columnSpacing: Theme.space.md
                rowSpacing: Theme.space.md

                Repeater {
                    model: page.libraryEmpty ? null : drives

                    delegate: Rectangle {
                        id: drow
                        required property string rootPath
                        required property string label
                        required property bool connected
                        required property string totalText
                        required property string freeText
                        required property string indexedBytesText
                        required property double usedFraction

                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        implicitHeight: cardCol.implicitHeight + 2 * Theme.space.lg
                        radius: Theme.radius.panel
                        color: Theme.color.surface1
                        border.width: 1
                        border.color: drow.connected ? Theme.color.borderSubtle : Theme.color.warning

                        ColumnLayout {
                            id: cardCol
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.margins: Theme.space.lg
                            spacing: Theme.space.sm

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: Theme.space.sm

                                Icon {
                                    glyph: drow.connected ? Theme.icon.drives : Theme.icon.plugOff
                                    iconSize: Theme.size.iconMd
                                    color: drow.connected ? Theme.color.accentText : Theme.color.warning
                                }
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    spacing: 0

                                    FileNameText {
                                        Layout.fillWidth: true
                                        name: page.formatDriveTitle(drow.label, drow.rootPath)
                                        role: Theme.bodyStrong
                                    }
                                    AText {
                                        Layout.fillWidth: true
                                        text: drow.connected ? qsTr("Connected")
                                                             : qsTr("Not connected (cached in library)")
                                        role: Theme.caption
                                        color: drow.connected ? Theme.color.textMuted : Theme.color.warning
                                        elide: Text.ElideRight
                                    }
                                }
                            }

                            Rectangle {
                                Layout.fillWidth: true
                                Layout.preferredHeight: Theme.space.sm
                                radius: Theme.radius.pill
                                color: Theme.color.thumbBg

                                Rectangle {
                                    anchors.left: parent.left
                                    anchors.top: parent.top
                                    anchors.bottom: parent.bottom
                                    width: parent.width * Math.max(0, Math.min(1, drow.usedFraction))
                                    radius: Theme.radius.pill
                                    color: drow.connected ? Theme.color.accentFill : Theme.color.warning
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: Theme.space.sm

                                AText {
                                    Layout.fillWidth: true
                                    text: drow.totalText !== ""
                                          ? qsTr("%1 free of %2").arg(drow.freeText).arg(drow.totalText)
                                          : qsTr("Not connected")
                                    role: Theme.caption
                                    color: Theme.color.textMuted
                                    elide: Text.ElideRight
                                }
                                AText {
                                    visible: drow.indexedBytesText !== ""
                                    text: qsTr("%1 in the library").arg(drow.indexedBytesText)
                                    role: Theme.caption
                                    color: Theme.color.textMuted
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
