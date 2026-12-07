pragma ComponentBehavior: Bound

import QtQuick
import AccioDesk.Theme

// A Home tile: bold warm card with solid category fill, top-start icon, optional size pill
// top-end, and title + count bottom-start. The parent view decides when the tile shows the
// focus ring ("showFocus") and what the screen reader says.
Item {
    id: tile

    property string title
    property string glyph
    property string countText
    property bool looking: false
    property string lookingText
    property bool showFocus: false
    property color cardColor: Theme.color.surface2
    property string sizeText: ""
    property bool solidCard: true
    signal clicked()

    implicitWidth: Theme.size.tileMinWidth
    implicitHeight: Theme.size.tileCardHeight

    Accessible.role: Accessible.Button
    Accessible.name: tile.title
                     + (tile.sizeText !== "" ? ", " + tile.sizeText : "")
                     + (tile.looking ? ", " + tile.lookingText
                                     : (tile.countText !== "" ? ", " + tile.countText : ""))
    Accessible.onPressAction: tile.clicked()

    Rectangle {
        anchors.fill: parent
        radius: Theme.radius.card
        color: tile.solidCard ? tile.cardColor : Theme.color.surface2
        border.width: tile.solidCard ? 0 : 1
        border.color: Theme.color.cardBorder

        Rectangle {
            anchors.fill: parent
            radius: parent.radius
            color: mouse.pressed ? Theme.color.pressedOverlay
                                 : (mouse.containsMouse ? Theme.color.hoverOverlay : "transparent")
        }
    }

    Icon {
        id: tileIcon
        glyph: tile.glyph
        iconSize: Theme.size.iconLg
        color: tile.solidCard ? Theme.color.onCard : Theme.color.accentText
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.leftMargin: Theme.space.lg
        anchors.topMargin: Theme.space.md
    }

    Rectangle {
        id: sizeBadge
        visible: tile.sizeText !== ""
        anchors.right: parent.right
        anchors.rightMargin: Theme.space.lg
        anchors.verticalCenter: tileIcon.verticalCenter
        width: sizeLabel.implicitWidth + 2 * Theme.space.sm
        height: sizeLabel.implicitHeight + 2 * Theme.space.xxs
        radius: height / 2
        color: tile.solidCard ? Theme.color.onCardBadge : Theme.color.thumbBg

        AText {
            id: sizeLabel
            anchors.centerIn: parent
            text: tile.sizeText
            role: Theme.caption
            color: tile.solidCard ? Theme.color.onCard : Theme.color.textSecondary
        }
    }

    Column {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.leftMargin: Theme.space.lg
        anchors.rightMargin: Theme.space.lg
        anchors.bottomMargin: Theme.space.md
        spacing: Theme.space.xxs

        AText {
            width: parent.width
            text: tile.title
            role: Theme.subtitle
            color: tile.solidCard ? Theme.color.onCard : Theme.color.textPrimary
            fontSizeMode: Text.HorizontalFit
            minimumPixelSize: 12
        }

        AText {
            width: parent.width
            text: tile.looking ? tile.lookingText : tile.countText
            role: tile.looking ? Theme.caption : Theme.bodyStrong
            color: tile.solidCard ? Theme.color.onCard
                                  : (tile.looking ? Theme.color.textMuted : Theme.color.textPrimary)
            opacity: tile.solidCard ? 0.92 : 1.0
            fontSizeMode: Text.HorizontalFit
            minimumPixelSize: 11
        }
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        onClicked: tile.clicked()
    }

    FocusRing {
        shown: tile.showFocus
        controlRadius: Theme.radius.card
    }
}
