pragma ComponentBehavior: Bound

import QtQuick
import AccioDesk.Theme

// GridView delegate for file grid mode: scaled thumbnail (image://thumbs/), doc-page lines or
// category icon fallback, FileNameText, unplugged indicator, selection border + check badge.
// Kept reuseItems: true friendly (all sub-items static, visibility toggled).
Item {
    id: cell

    required property int index
    required property string name
    required property string sizeText
    required property string dateText
    required property string categoryKey
    required property bool program
    required property bool onlineOnly
    required property string thumbKey
    required property bool driveConnected
    required property string driveLabel

    property var highlights: []
    property bool selected: false
    property bool current: false
    property bool showFocus: false
    signal clicked()
    signal clickedWithModifiers(int modifiers)
    signal doubleClicked()
    signal contextMenuRequested(real x, real y)

    implicitWidth: Theme.size.gridCellWidth
    implicitHeight: Theme.size.gridThumbSize + nameLabel.implicitHeight + Theme.space.xs
                    + (Theme.size.gridCellWidth - Theme.size.gridThumbSize)
    width: Theme.size.gridCellWidth
    height: implicitHeight

    Accessible.role: Accessible.ListItem
    Accessible.name: name
                     + (!driveConnected ? ", " + qsTr("not connected") : "")
                     + (sizeText !== "" ? ", " + sizeText : "")
    Accessible.selected: selected || current

    Rectangle {
        id: card
        anchors.fill: parent
        radius: Theme.radius.gridCell
        color: cell.selected ? Theme.color.selectedFill : Theme.color.surface1
        border.width: (cell.selected || cell.current) ? Theme.size.focusWidth : 1
        border.color: cell.selected
                      ? Theme.color.accentFill
                      : (cell.current ? Theme.color.borderStrong
                                      : (mouse.containsMouse ? Theme.color.borderStrong
                                                             : Theme.color.borderSubtle))

        Rectangle {
            anchors.fill: parent
            radius: parent.radius
            color: !cell.selected && mouse.containsMouse ? Theme.color.hoverOverlay : "transparent"
        }

        Column {
            anchors.fill: parent
            anchors.margins: (cell.width - Theme.size.gridThumbSize) / 2
            spacing: Theme.space.xs

            Rectangle {
                id: thumbArea
                width: Theme.size.gridThumbSize
                height: Theme.size.gridThumbSize
                radius: Theme.radius.thumb
                color: Theme.color.thumbBg
                clip: true

                Image {
                    id: thumbImage
                    anchors.fill: parent
                    visible: cell.thumbKey !== "" && status === Image.Ready
                    source: cell.thumbKey !== "" ? "image://thumbs/" + cell.thumbKey : ""
                    sourceSize: Qt.size(256, 256)
                    asynchronous: true
                    fillMode: Image.PreserveAspectCrop
                }

                // Non-shader document preview page lines.
                Rectangle {
                    visible: !thumbImage.visible && cell.categoryKey === "document"
                    anchors.centerIn: parent
                    width: Math.round(parent.width * 0.52)
                    height: Math.round(parent.height * 0.72)
                    radius: Theme.radius.xs
                    color: Theme.color.surface1
                    border.width: 1
                    border.color: Theme.color.borderSubtle

                    Column {
                        anchors.fill: parent
                        anchors.margins: Theme.space.sm
                        spacing: Theme.space.xs

                        Rectangle { width: parent.width * 0.55; height: 4; radius: 1; color: Theme.color.textMuted }
                        Rectangle { width: parent.width * 0.85; height: 3; radius: 1; color: Theme.color.borderStrong }
                        Rectangle { width: parent.width * 0.70; height: 3; radius: 1; color: Theme.color.borderStrong }
                        Rectangle { width: parent.width * 0.82; height: 3; radius: 1; color: Theme.color.borderStrong }
                        Rectangle { width: parent.width * 0.62; height: 3; radius: 1; color: Theme.color.borderStrong }
                    }
                }

                Icon {
                    visible: !thumbImage.visible && cell.categoryKey !== "document"
                    anchors.centerIn: parent
                    glyph: cell.program ? Theme.icon.appWindow : Theme.icon.forCategory(cell.categoryKey)
                    iconSize: Theme.size.iconLg
                    color: Theme.categoryColor(cell.categoryKey)
                }

                Rectangle {
                    visible: cell.categoryKey === "video"
                    anchors.centerIn: parent
                    width: Theme.size.iconLg + Theme.space.sm
                    height: width
                    radius: width / 2
                    color: Theme.color.scrim

                    Icon {
                        anchors.centerIn: parent
                        glyph: Theme.icon.play
                        filled: true
                        iconSize: Theme.size.iconSm
                        color: Theme.color.onCard
                    }
                }

                // Selection check badge at top-start.
                Rectangle {
                    visible: cell.selected
                    anchors.left: parent.left
                    anchors.top: parent.top
                    anchors.margins: Theme.space.xs
                    width: Theme.size.iconMd
                    height: Theme.size.iconMd
                    radius: width / 2
                    color: Theme.color.accentFill

                    Icon {
                        anchors.centerIn: parent
                        glyph: Theme.icon.check
                        iconSize: Theme.size.iconSm
                        color: Theme.color.onAccent
                    }
                }

                // Online-only indicator at bottom-start.
                Rectangle {
                    visible: cell.onlineOnly
                    anchors.left: parent.left
                    anchors.bottom: parent.bottom
                    anchors.margins: Theme.space.xs
                    width: Theme.size.iconMd
                    height: Theme.size.iconMd
                    radius: width / 2
                    color: Theme.color.surface1

                    Icon {
                        anchors.centerIn: parent
                        glyph: Theme.icon.cloud
                        iconSize: Theme.size.iconSm
                        color: Theme.color.accentText
                    }
                }

                // Unplugged indicator at bottom-end (never color-only: icon + warning border).
                Rectangle {
                    visible: !cell.driveConnected
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    anchors.margins: Theme.space.xs
                    width: Theme.size.iconMd
                    height: Theme.size.iconMd
                    radius: width / 2
                    color: Theme.color.surface1
                    border.width: 1
                    border.color: Theme.color.warning

                    Icon {
                        anchors.centerIn: parent
                        glyph: Theme.icon.plugOff
                        iconSize: Theme.size.iconSm
                        color: Theme.color.warning
                    }
                }
            }

            FileNameText {
                id: nameLabel
                width: parent.width
                name: cell.name
                highlights: cell.highlights
                role: Theme.caption
                color: Theme.color.textPrimary
                maxLines: 1
            }
        }
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        hoverEnabled: true
        onClicked: event => {
            if (event.button === Qt.RightButton) {
                cell.contextMenuRequested(event.x, event.y)
            } else {
                cell.clicked()
                cell.clickedWithModifiers(event.modifiers)
            }
        }
        onDoubleClicked: event => {
            if (event.button === Qt.LeftButton)
                cell.doubleClicked()
        }
    }

    FocusRing {
        shown: cell.showFocus && cell.current
        controlRadius: Theme.radius.gridCell
    }
}
