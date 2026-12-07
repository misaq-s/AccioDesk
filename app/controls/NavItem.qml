import QtQuick
import QtQuick.Controls.Basic
import AccioDesk.Theme

// One entry of the navigation panel: icon + label, 40 px high (style brief "Navigation panel").
// Selected: selectedFill, a 3 x 16 pill at the start edge and a SemiBold label, so selection is
// never shown by color alone. Collapsed: icon only, the label becomes a tooltip.
Item {
    id: item

    property string text
    property string glyph
    property bool selected: false
    property bool collapsed: false
    property bool mirroredIcon: false
    signal activated()

    implicitHeight: Theme.size.navItemHeight
    activeFocusOnTab: true

    Accessible.role: Accessible.PageTab
    Accessible.name: text
    Accessible.selected: selected
    Accessible.onPressAction: activated()

    Keys.onReturnPressed: activated()
    Keys.onEnterPressed: activated()
    Keys.onSpacePressed: activated()

    Rectangle {
        id: background
        anchors.fill: parent
        radius: Theme.radius.sm
        color: item.selected ? Theme.color.selectedFill : "transparent"

        // Hover and pressed overlays: plain color, no animation (style brief).
        Rectangle {
            anchors.fill: parent
            radius: parent.radius
            color: mouse.pressed ? Theme.color.pressedOverlay
                                 : (mouse.containsMouse ? Theme.color.hoverOverlay : "transparent")
        }
    }

    Rectangle {
        id: indicator
        visible: item.selected
        width: Theme.size.indicatorWidth
        height: Theme.size.indicatorHeight
        radius: width / 2
        color: Theme.color.selectedIndicator
        anchors.left: parent.left
        anchors.verticalCenter: parent.verticalCenter
    }

    Icon {
        id: icon
        glyph: item.glyph
        filled: item.selected
        mirrored: item.mirroredIcon
        color: item.selected ? Theme.color.textPrimary : Theme.color.textSecondary
        anchors.left: parent.left
        anchors.leftMargin: (Theme.size.navCollapsed - 2 * Theme.space.sm - Theme.size.iconMd) / 2
        anchors.verticalCenter: parent.verticalCenter
    }

    AText {
        text: item.text
        role: item.selected ? Theme.bodyStrong : Theme.body
        color: item.selected ? Theme.color.textPrimary : Theme.color.textSecondary
        opacity: item.collapsed ? 0 : 1
        visible: opacity > 0
        anchors.left: icon.right
        anchors.leftMargin: Theme.space.md
        anchors.right: parent.right
        anchors.rightMargin: Theme.space.sm
        anchors.verticalCenter: parent.verticalCenter
        Behavior on opacity {
            NumberAnimation { duration: Theme.motion.labelFade }
        }
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        onClicked: item.activated()
    }

    ToolTip.visible: item.collapsed && (mouse.containsMouse || item.visualFocus)
    ToolTip.text: item.text
    ToolTip.delay: 500

    // Only Tab and arrow keys give focus (the mouse area never takes it), so focus is always visual.
    readonly property bool visualFocus: activeFocus

    FocusRing {
        shown: item.visualFocus
        controlRadius: Theme.radius.sm
    }
}
