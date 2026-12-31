pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import AccioDesk.Theme

// Modal-less context menu for file rows and grid cells. Clamps position inside Overlay.overlay
// (or parentItem fallback), mirrors in RTL, supports arrow/Enter/Space/Escape navigation,
// and shows plain muted reasons directly under disabled items.
Popup {
    id: menu

    property bool canOpen: false
    property string openDisabledReason: ""
    property bool canShowInFolder: false
    property string showInFolderDisabledReason: ""
    property bool canCopyFiles: false
    property string copyFilesDisabledReason: ""
    property bool canDelete: false
    property string deleteDisabledReason: ""

    property int highlightedIndex: 0

    signal openRequested()
    signal showInFolderRequested()
    signal copyFilesRequested()
    signal copyPathsRequested()
    signal deleteRequested()

    modal: false
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    padding: Theme.space.xs
    width: Math.max(240, Math.min(340, menuContent.implicitWidth + 2 * padding))

    component MenuRow: Item {
        id: menuRow

        property int rowIndex: 0
        property string label: ""
        property string shortcutText: ""
        property string glyph: ""
        property bool enabledAction: true
        property string disabledReason: ""
        property bool destructive: false
        property bool highlighted: false
        property bool showFocusRing: false

        signal hovered(int idx)
        signal triggered(int idx)

        readonly property color fgColor: !enabledAction
                                         ? Theme.color.textDisabled
                                         : (destructive ? Theme.color.danger
                                                        : Theme.color.textPrimary)
        readonly property color iconColor: !enabledAction
                                           ? Theme.color.textDisabled
                                           : (destructive ? Theme.color.danger
                                                          : Theme.color.textSecondary)

        implicitHeight: rowCol.implicitHeight + 2 * Theme.space.xs
        implicitWidth: Math.max(220, rowCol.implicitWidth + 2 * Theme.space.sm)

        Accessible.role: Accessible.MenuItem
        Accessible.name: label
        Accessible.description: enabledAction ? shortcutText : disabledReason
        Accessible.onPressAction: if (enabledAction) triggered(rowIndex)

        Rectangle {
            anchors.fill: parent
            radius: Theme.radius.sm
            color: (menuRow.highlighted || rowMouse.containsMouse)
                   ? (menuRow.enabledAction ? Theme.color.selectedFill : Theme.color.hoverOverlay)
                   : "transparent"
        }

        ColumnLayout {
            id: rowCol
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            anchors.leftMargin: Theme.space.sm
            anchors.rightMargin: Theme.space.sm
            spacing: Theme.space.xxs

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.space.sm

                Item {
                    Layout.preferredWidth: Theme.size.iconSm
                    Layout.preferredHeight: Theme.size.iconSm
                    Layout.alignment: Qt.AlignVCenter

                    Icon {
                        anchors.centerIn: parent
                        visible: menuRow.glyph !== ""
                        glyph: menuRow.glyph
                        iconSize: Theme.size.iconSm
                        color: menuRow.iconColor
                    }
                }

                AText {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    text: menuRow.label
                    role: Theme.body
                    color: menuRow.fgColor
                    elide: Text.ElideRight
                }

                AText {
                    visible: menuRow.shortcutText !== ""
                    text: "\u2066" + menuRow.shortcutText + "\u2069"
                    role: Theme.caption
                    color: menuRow.enabledAction ? Theme.color.textMuted : Theme.color.textDisabled
                    Layout.alignment: Qt.AlignVCenter
                }
            }

            AText {
                Layout.fillWidth: true
                Layout.leftMargin: Theme.size.iconSm + Theme.space.sm
                visible: !menuRow.enabledAction && menuRow.disabledReason !== ""
                text: menuRow.disabledReason
                role: Theme.caption
                color: Theme.color.textMuted
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }
        }

        Rectangle {
            visible: menuRow.showFocusRing
            anchors.fill: parent
            radius: Theme.radius.sm
            color: "transparent"
            border.width: Theme.size.focusWidth
            border.color: Theme.color.focusRing
        }

        MouseArea {
            id: rowMouse
            anchors.fill: parent
            hoverEnabled: true
            onEntered: menuRow.hovered(menuRow.rowIndex)
            onClicked: if (menuRow.enabledAction) menuRow.triggered(menuRow.rowIndex)
        }
    }

    function firstEnabledIndex(): int {
        if (menu.canOpen) return 0
        if (menu.canShowInFolder) return 1
        if (menu.canCopyFiles) return 2
        return 3 // Copy path is always enabled.
    }

    function isEnabledAt(idx: int): bool {
        switch (idx) {
        case 0: return menu.canOpen
        case 1: return menu.canShowInFolder
        case 2: return menu.canCopyFiles
        case 3: return true
        case 4: return menu.canDelete
        default: return false
        }
    }

    function activateAt(idx: int) {
        if (!menu.isEnabledAt(idx))
            return
        menu.close()
        switch (idx) {
        case 0: menu.openRequested(); break
        case 1: menu.showInFolderRequested(); break
        case 2: menu.copyFilesRequested(); break
        case 3: menu.copyPathsRequested(); break
        case 4: menu.deleteRequested(); break
        default: break
        }
    }

    function openAt(parentItem: Item, x: real, y: real) {
        if (!parentItem)
            return
        const target = Overlay.overlay ? Overlay.overlay : parentItem
        menu.parent = target
        const pt = parentItem.mapToItem(target, x, y)
        const menuW = Math.max(240, Math.min(340, menuContent.implicitWidth + 2 * menu.padding))
        const menuH = menuContent.implicitHeight + 2 * menu.padding
        const maxX = Math.max(Theme.space.xs, target.width - menuW - Theme.space.xs)
        const maxY = Math.max(Theme.space.xs, target.height - menuH - Theme.space.xs)
        menu.x = Math.max(Theme.space.xs, Math.min(pt.x, maxX))
        menu.y = Math.max(Theme.space.xs, Math.min(pt.y, maxY))
        menu.open()
    }

    onOpened: {
        menu.highlightedIndex = menu.firstEnabledIndex()
        menuContent.forceActiveFocus()
    }

    background: Rectangle {
        color: Theme.color.surfaceRaised
        radius: Theme.radius.md
        border.width: 1
        border.color: Theme.color.borderSubtle
    }

    contentItem: Item {
        id: menuContent
        focus: true
        implicitWidth: itemsCol.implicitWidth
        implicitHeight: itemsCol.implicitHeight
        LayoutMirroring.enabled: Theme.rtl
        LayoutMirroring.childrenInherit: true
        Accessible.role: Accessible.PopupMenu
        Accessible.name: qsTr("File actions")

        Keys.onUpPressed: event => {
            menu.highlightedIndex = (menu.highlightedIndex + 4) % 5
            event.accepted = true
        }
        Keys.onDownPressed: event => {
            menu.highlightedIndex = (menu.highlightedIndex + 1) % 5
            event.accepted = true
        }
        Keys.onPressed: event => {
            if (event.key === Qt.Key_Home) {
                menu.highlightedIndex = 0
                event.accepted = true
            } else if (event.key === Qt.Key_End) {
                menu.highlightedIndex = 4
                event.accepted = true
            }
        }
        Keys.onReturnPressed: event => {
            menu.activateAt(menu.highlightedIndex)
            event.accepted = true
        }
        Keys.onEnterPressed: event => {
            menu.activateAt(menu.highlightedIndex)
            event.accepted = true
        }
        Keys.onSpacePressed: event => {
            menu.activateAt(menu.highlightedIndex)
            event.accepted = true
        }
        Keys.onEscapePressed: event => {
            menu.close()
            event.accepted = true
        }

        ColumnLayout {
            id: itemsCol
            anchors.left: parent.left
            anchors.right: parent.right
            spacing: Theme.space.xxs

            MenuRow {
                Layout.fillWidth: true
                rowIndex: 0
                label: qsTr("Open")
                shortcutText: "Enter"
                enabledAction: menu.canOpen
                disabledReason: menu.openDisabledReason
                highlighted: menu.highlightedIndex === 0
                showFocusRing: menuContent.activeFocus && menu.highlightedIndex === 0
                onHovered: idx => menu.highlightedIndex = idx
                onTriggered: idx => menu.activateAt(idx)
            }

            MenuRow {
                Layout.fillWidth: true
                rowIndex: 1
                label: qsTr("Show in folder")
                glyph: Theme.icon.folderOpen
                enabledAction: menu.canShowInFolder
                disabledReason: menu.showInFolderDisabledReason
                highlighted: menu.highlightedIndex === 1
                showFocusRing: menuContent.activeFocus && menu.highlightedIndex === 1
                onHovered: idx => menu.highlightedIndex = idx
                onTriggered: idx => menu.activateAt(idx)
            }

            MenuRow {
                Layout.fillWidth: true
                rowIndex: 2
                label: qsTr("Copy file")
                shortcutText: "Ctrl+C"
                glyph: Theme.icon.copy
                enabledAction: menu.canCopyFiles
                disabledReason: menu.copyFilesDisabledReason
                highlighted: menu.highlightedIndex === 2
                showFocusRing: menuContent.activeFocus && menu.highlightedIndex === 2
                onHovered: idx => menu.highlightedIndex = idx
                onTriggered: idx => menu.activateAt(idx)
            }

            MenuRow {
                Layout.fillWidth: true
                rowIndex: 3
                label: qsTr("Copy path")
                shortcutText: "Ctrl+Shift+C"
                enabledAction: true
                highlighted: menu.highlightedIndex === 3
                showFocusRing: menuContent.activeFocus && menu.highlightedIndex === 3
                onHovered: idx => menu.highlightedIndex = idx
                onTriggered: idx => menu.activateAt(idx)
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.leftMargin: Theme.space.sm
                Layout.rightMargin: Theme.space.sm
                Layout.topMargin: Theme.space.xxs
                Layout.bottomMargin: Theme.space.xxs
                implicitHeight: 1
                color: Theme.color.rowDivider
            }

            MenuRow {
                Layout.fillWidth: true
                rowIndex: 4
                label: qsTr("Delete to Recycle Bin")
                shortcutText: "Delete"
                glyph: Theme.icon.trash
                destructive: true
                enabledAction: menu.canDelete
                disabledReason: menu.deleteDisabledReason
                highlighted: menu.highlightedIndex === 4
                showFocusRing: menuContent.activeFocus && menu.highlightedIndex === 4
                onHovered: idx => menu.highlightedIndex = idx
                onTriggered: idx => menu.activateAt(idx)
            }
        }
    }
}
