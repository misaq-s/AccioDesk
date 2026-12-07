pragma ComponentBehavior: Bound

import QtQuick
import AccioDesk.Theme

// Collapsible navigation panel on the start side (D64; right side in the Persian UI through
// LayoutMirroring). Expanded 232 px, collapsed 56 px; the toggle is at the top, the bottom
// entries (Settings) are pinned to the bottom. The parent decides the target width; this panel
// only animates its own width, so the page next to it is laid out once (style brief).
Rectangle {
    id: panel

    /// [{ key, text, glyph }] for the upper and the bottom group.
    property var topEntries: []
    property var bottomEntries: []
    property string currentKey
    property bool collapsed: false
    property string toggleText

    signal entryActivated(string key)
    signal toggleRequested()

    color: Theme.color.surfaceNav
    width: collapsed ? Theme.size.navCollapsed : Theme.size.navExpanded
    clip: true

    Behavior on width {
        NumberAnimation { duration: Theme.motion.panel; easing.type: Easing.InOutCubic }
    }

    Column {
        id: topColumn
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: Theme.space.sm
        spacing: Theme.space.xxs

        NavItem {
            width: parent.width
            text: panel.toggleText
            glyph: Theme.icon.panel
            mirroredIcon: true
            collapsed: panel.collapsed
            onActivated: panel.toggleRequested()
            Accessible.role: Accessible.Button
        }

        Repeater {
            model: panel.topEntries
            delegate: NavItem {
                id: entry
                required property var modelData
                width: topColumn.width
                text: entry.modelData.text
                glyph: entry.modelData.glyph
                selected: panel.currentKey === entry.modelData.key
                collapsed: panel.collapsed
                onActivated: panel.entryActivated(entry.modelData.key)
            }
        }
    }

    Column {
        id: bottomColumn
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: Theme.space.sm
        spacing: Theme.space.xxs

        Repeater {
            model: panel.bottomEntries
            delegate: NavItem {
                id: bottomEntry
                required property var modelData
                width: bottomColumn.width
                text: bottomEntry.modelData.text
                glyph: bottomEntry.modelData.glyph
                selected: panel.currentKey === bottomEntry.modelData.key
                collapsed: panel.collapsed
                onActivated: panel.entryActivated(bottomEntry.modelData.key)
            }
        }
    }
}
