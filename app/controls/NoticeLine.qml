import QtQuick
import AccioDesk.Theme

// One line of notice (style brief "Notice bar"): neutral surface1, a 3 px bar at the start in the
// semantic color, an icon and the text. Hidden while the text is empty.
Rectangle {
    id: notice

    property string text
    property string glyph: Theme.icon.warning
    property color tone: Theme.color.warning

    visible: text !== ""
    implicitHeight: Math.max(Theme.size.noticeHeight, noticeText.implicitHeight + 2 * Theme.space.sm)
    color: Theme.color.surface1
    radius: Theme.radius.sm

    Accessible.role: Accessible.AlertMessage
    Accessible.name: text

    Rectangle {
        width: Theme.size.indicatorWidth
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        color: notice.tone
    }

    Icon {
        id: noticeIcon
        glyph: notice.glyph
        iconSize: Theme.size.iconSm
        color: notice.tone
        anchors.left: parent.left
        anchors.leftMargin: Theme.space.lg
        anchors.verticalCenter: parent.verticalCenter
    }

    AText {
        id: noticeText
        text: notice.text
        anchors.left: noticeIcon.right
        anchors.leftMargin: Theme.space.sm
        anchors.right: parent.right
        anchors.rightMargin: Theme.space.lg
        anchors.verticalCenter: parent.verticalCenter
        wrapMode: Text.Wrap
        maximumLineCount: 3
    }
}
