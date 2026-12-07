import QtQuick
import AccioDesk.Theme
import AccioDesk.Controls

// A page that is not built yet: its title and one line about what it will show.
Item {
    id: page

    property string title
    property string description

    readonly property int margin: width < Theme.size.narrowWindowWidth ? Theme.space.pageMarginNarrow
                                                                        : Theme.space.pageMargin

    Column {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: page.margin
        spacing: Theme.space.sm

        AText {
            width: parent.width
            text: page.title
            role: Theme.largeTitle
            Accessible.role: Accessible.Heading
        }
        AText {
            width: parent.width
            text: page.description
            role: Theme.body
            color: Theme.color.textSecondary
            wrapMode: Text.Wrap
        }
        AText {
            width: parent.width
            text: qsTr("This page is not built yet.")
            role: Theme.caption
            color: Theme.color.textMuted
        }
    }
}
