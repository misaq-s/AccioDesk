pragma ComponentBehavior: Bound

import QtQuick
import AccioDesk.Theme

// Compact card for Home 3x2 Recents strip: thumbnail preview (image://thumbs/, non-shader
// doc-page lines for documents, or category icon + play badge for video), FileNameText,
// folder subtitle, and hover/focus border.
Item {
    id: card

    property string name: ""
    property string folderName: ""
    property string categoryKey: ""
    property string thumbKey: ""
    property bool driveConnected: true
    property bool showFocus: false
    signal clicked()

    implicitWidth: 160
    implicitHeight: layout.implicitHeight + 2 * Theme.space.sm
    activeFocusOnTab: true

    Accessible.role: Accessible.Button
    Accessible.name: name
                     + (folderName !== "" ? ", " + folderName : "")
                     + (!driveConnected ? ", " + qsTr("not connected") : "")
    Accessible.onPressAction: clicked()

    Keys.onReturnPressed: clicked()
    Keys.onEnterPressed: clicked()
    Keys.onSpacePressed: clicked()

    Rectangle {
        anchors.fill: parent
        radius: Theme.radius.panel - 4
        color: Theme.color.surface1
        border.width: 1
        border.color: mouse.containsMouse ? Theme.color.borderStrong : Theme.color.borderSubtle

        Rectangle {
            anchors.fill: parent
            radius: parent.radius
            color: mouse.pressed ? Theme.color.pressedOverlay
                                 : (mouse.containsMouse ? Theme.color.hoverOverlay : "transparent")
        }
    }

    Column {
        id: layout
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: Theme.space.sm
        spacing: Theme.space.xs

        Rectangle {
            id: thumbBox
            width: parent.width
            height: Theme.size.recentThumbHeight
            radius: Theme.radius.thumb
            color: Theme.color.thumbBg
            clip: true

            Image {
                id: thumbImage
                anchors.fill: parent
                visible: card.thumbKey !== "" && status === Image.Ready
                source: card.thumbKey !== "" ? "image://thumbs/" + card.thumbKey : ""
                sourceSize: Qt.size(256, 256)
                asynchronous: true
                fillMode: Image.PreserveAspectCrop
            }

            // Non-shader document preview page lines.
            Rectangle {
                visible: !thumbImage.visible && card.categoryKey === "document"
                anchors.centerIn: parent
                width: Math.round(parent.height * 0.58)
                height: Math.round(parent.height * 0.78)
                radius: Theme.radius.xs
                color: Theme.color.surface1
                border.width: 1
                border.color: Theme.color.borderSubtle

                Column {
                    anchors.fill: parent
                    anchors.margins: Theme.space.xs
                    spacing: Theme.space.xxs

                    Rectangle { width: parent.width * 0.55; height: 3; radius: 1; color: Theme.color.textMuted }
                    Rectangle { width: parent.width * 0.85; height: 2; radius: 1; color: Theme.color.borderStrong }
                    Rectangle { width: parent.width * 0.72; height: 2; radius: 1; color: Theme.color.borderStrong }
                    Rectangle { width: parent.width * 0.80; height: 2; radius: 1; color: Theme.color.borderStrong }
                    Rectangle { width: parent.width * 0.60; height: 2; radius: 1; color: Theme.color.borderStrong }
                }
            }

            Icon {
                visible: !thumbImage.visible && card.categoryKey !== "document"
                anchors.centerIn: parent
                glyph: Theme.icon.forCategory(card.categoryKey)
                iconSize: Theme.size.iconLg
                color: Theme.categoryColor(card.categoryKey)
            }

            Rectangle {
                visible: card.categoryKey === "video"
                anchors.centerIn: parent
                width: Theme.size.iconLg + Theme.space.xs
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

            Rectangle {
                visible: !card.driveConnected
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
            width: parent.width
            name: card.name
            role: Theme.caption
            color: Theme.color.textPrimary
            maxLines: 1
        }

        Row {
            width: parent.width
            spacing: Theme.space.xs

            Icon {
                visible: !card.driveConnected
                glyph: Theme.icon.plugOff
                iconSize: Theme.size.iconSm
                color: Theme.color.warning
                anchors.verticalCenter: parent.verticalCenter
            }

            AText {
                width: !card.driveConnected
                       ? Math.max(0, parent.width - Theme.size.iconSm - Theme.space.xs)
                       : parent.width
                text: !card.driveConnected
                      ? (card.folderName !== "" ? card.folderName + " · " + qsTr("not connected")
                                                : qsTr("not connected"))
                      : card.folderName
                role: Theme.caption
                color: Theme.color.textMuted
                elide: Text.ElideRight
                anchors.verticalCenter: parent.verticalCenter
            }
        }
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        onClicked: card.clicked()
    }

    FocusRing {
        shown: card.showFocus || card.activeFocus
        controlRadius: Theme.radius.panel - 4
    }
}
