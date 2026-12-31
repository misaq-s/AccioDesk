pragma ComponentBehavior: Bound

import QtQuick
import AccioDesk.Theme

// One row of a file list (flat: rectangles, text, no shaders). Values come from FileListModel
// or SearchModel roles. Selected rows use selectedFill, the 3 px indicator, and a check badge;
// the current row draws keyboard focus and a subtle border when unselected.
// Kept reuseItems: true friendly (all sub-items static, visibility toggled).
Item {
    id: row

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
    property bool showDate: true
    // Draw the focus ring only while the list itself has keyboard focus.
    property bool showFocus: false
    signal clicked()
    signal clickedWithModifiers(int modifiers)
    signal doubleClicked()
    signal contextMenuRequested(real x, real y)

    readonly property color metaColor: (selected || current) ? Theme.color.textSecondary : Theme.color.textMuted

    implicitHeight: Theme.size.fileRowHeight

    Accessible.role: Accessible.ListItem
    Accessible.name: name
                     + (!driveConnected ? ", " + qsTr("not connected") : "")
                     + (sizeText !== "" ? ", " + sizeText : "")
                     + ", " + dateText
    Accessible.selected: selected || current

    Rectangle {
        anchors.fill: parent
        color: row.selected ? Theme.color.selectedFill : "transparent"
        border.width: row.current && !row.selected ? 1 : 0
        border.color: Theme.color.borderStrong

        Rectangle {
            anchors.fill: parent
            color: mouse.containsMouse && !row.selected ? Theme.color.hoverOverlay : "transparent"
        }

        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: 1
            color: Theme.color.rowDivider
        }
    }

    Rectangle {
        visible: row.selected
        width: Theme.size.indicatorWidth
        height: Theme.size.indicatorHeight
        radius: width / 2
        color: Theme.color.selectedIndicator
        anchors.left: parent.left
        anchors.verticalCenter: parent.verticalCenter
    }

    Icon {
        id: kindIcon
        glyph: row.program ? Theme.icon.appWindow : Theme.icon.forCategory(row.categoryKey)
        iconSize: Theme.size.iconLg
        color: (row.selected || row.current) ? Theme.color.textPrimary : Theme.categoryColor(row.categoryKey)
        anchors.left: parent.left
        anchors.leftMargin: Theme.space.lg
        anchors.verticalCenter: parent.verticalCenter

        Icon {
            visible: row.onlineOnly
            glyph: Theme.icon.cloud
            iconSize: Theme.size.iconSm
            color: Theme.color.accentText
            anchors.right: parent.right
            anchors.rightMargin: -Theme.space.xs
            anchors.bottom: parent.bottom
            anchors.bottomMargin: -Theme.space.xs
        }
    }

    // Square picture over the category icon; the icon stays visible until the picture is ready.
    Image {
        visible: row.thumbKey !== "" && status === Image.Ready
        source: row.thumbKey !== "" ? "image://thumbs/" + row.thumbKey : ""
        sourceSize: Qt.size(64, 64)
        asynchronous: true
        fillMode: Image.PreserveAspectCrop
        width: Theme.size.fileRowHeight - 2 * Theme.space.xs
        height: width
        anchors.horizontalCenter: kindIcon.horizontalCenter
        anchors.verticalCenter: parent.verticalCenter
    }

    // Selection check badge at top-start of icon/thumbnail (static for reuseItems: true).
    Rectangle {
        visible: row.selected
        width: Theme.size.iconSm
        height: Theme.size.iconSm
        radius: width / 2
        color: Theme.color.accentFill
        border.width: 1
        border.color: Theme.color.surface1
        anchors.left: kindIcon.left
        anchors.leftMargin: -Theme.space.xs
        anchors.top: kindIcon.top
        anchors.topMargin: -Theme.space.xs

        Icon {
            anchors.centerIn: parent
            glyph: Theme.icon.check
            iconSize: Theme.size.iconSm - Theme.space.xs
            color: Theme.color.onAccent
        }
    }

    AText {
        id: sizeLabel
        text: row.sizeText
        role: Theme.body
        color: row.metaColor
        horizontalAlignment: Text.AlignRight
        width: Theme.size.sizeColumnWidth
        anchors.right: parent.right
        anchors.rightMargin: Theme.space.lg
        anchors.verticalCenter: parent.verticalCenter
    }

    AText {
        id: dateLabel
        visible: row.showDate
        text: row.dateText
        role: Theme.body
        color: row.metaColor
        width: Theme.size.dateColumnWidth
        anchors.right: sizeLabel.left
        anchors.rightMargin: Theme.space.lg
        anchors.verticalCenter: parent.verticalCenter
    }

    readonly property real minNameWidth: Math.min(200, Math.round(row.width * 0.36))
    readonly property real availableMiddle: row.width
        - Theme.space.lg - Theme.size.iconLg - Theme.space.md
        - Theme.space.lg - Theme.size.sizeColumnWidth - Theme.space.lg
        - (row.showDate ? Theme.size.dateColumnWidth + Theme.space.lg : 0)
        - Theme.space.lg
    readonly property real maxBadgeWidth: Math.min(176, Math.max(0, availableMiddle - minNameWidth))

    Rectangle {
        id: offlineBadge
        visible: !row.driveConnected && row.maxBadgeWidth > Theme.size.iconSm + 2 * Theme.space.sm
        anchors.right: row.showDate ? dateLabel.left : sizeLabel.left
        anchors.rightMargin: Theme.space.md
        anchors.verticalCenter: parent.verticalCenter
        width: Math.min(2 * Theme.space.sm + offlineIcon.width + Theme.space.xs + offlineText.implicitWidth,
                        row.maxBadgeWidth)
        height: offlineText.implicitHeight + 2 * Theme.space.xxs
        radius: height / 2
        color: Theme.color.thumbBg

        Icon {
            id: offlineIcon
            glyph: Theme.icon.plugOff
            iconSize: Theme.size.iconSm
            color: Theme.color.warning
            anchors.left: parent.left
            anchors.leftMargin: Theme.space.sm
            anchors.verticalCenter: parent.verticalCenter
        }
        AText {
            id: offlineText
            text: row.driveLabel !== "" ? row.driveLabel + " · " + qsTr("not connected")
                                        : qsTr("not connected")
            role: Theme.caption
            color: Theme.color.textSecondary
            anchors.left: offlineIcon.right
            anchors.leftMargin: Theme.space.xs
            anchors.right: parent.right
            anchors.rightMargin: Theme.space.sm
            anchors.verticalCenter: parent.verticalCenter
        }
    }

    FileNameText {
        name: row.name
        highlights: row.highlights
        color: Theme.color.textPrimary
        anchors.left: kindIcon.right
        anchors.leftMargin: Theme.space.md
        anchors.right: offlineBadge.visible ? offlineBadge.left
                                            : (row.showDate ? dateLabel.left : sizeLabel.left)
        anchors.rightMargin: Theme.space.lg
        anchors.verticalCenter: parent.verticalCenter
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        hoverEnabled: true
        onClicked: event => {
            if (event.button === Qt.RightButton) {
                row.contextMenuRequested(event.x, event.y)
            } else {
                row.clicked()
                row.clickedWithModifiers(event.modifiers)
            }
        }
        onDoubleClicked: event => {
            if (event.button === Qt.LeftButton)
                row.doubleClicked()
        }
    }

    Rectangle {
        visible: row.showFocus && row.current
        anchors.fill: parent
        anchors.margins: Theme.size.focusWidth
        color: "transparent"
        border.width: Theme.size.focusWidth
        border.color: Theme.color.focusRing
        radius: Theme.radius.xs
    }
}
