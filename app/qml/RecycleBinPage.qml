pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import AccioDesk.Models
import AccioDesk.Theme
import AccioDesk.Controls

// In-app Windows Recycle Bin page: browse, filter, sort, restore (single/selected/all),
// permanently delete (single/selected), and empty the Recycle Bin with safe confirmation dialogs.
Item {
    id: page

    signal closeRequested()

    readonly property bool narrow: width < Theme.size.narrowWindowWidth
    readonly property int margin: narrow ? Theme.space.pageMarginNarrow : Theme.space.pageMargin
    readonly property bool busy: recycleBin.busy

    property int lastAnchorRow: -1
    property string confirmMode: "" // "deleteItems", "emptyAll", "restoreAll"
    property var confirmPaths: []
    property var confirmInfo: ({})
    property string menuBinPath: ""
    property bool menuUsesSelection: false

    RecycleBinModel {
        id: recycleBin

        onOperationFinished: report => {
            if (confirmDialog.visible)
                confirmDialog.close()
        }
    }

    function cancelActiveOperation() {
        recycleBin.cancelOperation()
    }

    function formatBidiPath(p: string): string {
        return p !== "" ? String.fromCharCode(0x2066) + p + String.fromCharCode(0x2069) : ""
    }

    function summaryText(): string {
        if (recycleBin.loading)
            return qsTr("Loading…")
        if (recycleBin.totalCount === 0)
            return qsTr("Empty")
        return qsTr("%1 items · %2").arg(recycleBin.totalCountText).arg(recycleBin.totalBytesText)
    }

    function openDeleteConfirm(paths: var) {
        if (!paths || paths.length === 0 || recycleBin.busy)
            return
        page.confirmMode = "deleteItems"
        page.confirmPaths = paths
        page.confirmInfo = recycleBin.previewInfo(paths)
        confirmDialog.open()
    }

    function openEmptyConfirm() {
        if (recycleBin.totalCount === 0 || recycleBin.busy)
            return
        const allPaths = recycleBin.allBinPaths()
        page.confirmMode = "emptyAll"
        page.confirmPaths = allPaths
        page.confirmInfo = recycleBin.previewInfo(allPaths)
        confirmDialog.open()
    }

    function openRestoreAllConfirm() {
        if (recycleBin.totalCount === 0 || recycleBin.busy)
            return
        const allPaths = recycleBin.allBinPaths()
        page.confirmMode = "restoreAll"
        page.confirmPaths = allPaths
        page.confirmInfo = recycleBin.previewInfo(allPaths)
        confirmDialog.open()
    }

    function confirmTargetPaths(): var {
        if (page.menuUsesSelection && recycleBin.selectedCount > 0)
            return recycleBin.selectedBinPaths()
        return page.menuBinPath !== "" ? [page.menuBinPath] : []
    }

    function openRowContextMenu(targetItem: Item, x: real, y: real, binPath: string, rowSelected: bool) {
        if (!targetItem || binPath === "")
            return
        page.menuBinPath = binPath
        page.menuUsesSelection = rowSelected && recycleBin.selectedCount > 1
        const target = Overlay.overlay ? Overlay.overlay : page
        contextMenu.parent = target
        const pt = targetItem.mapToItem(target, x, y)
        const menuW = Math.max(220, Math.min(320, contextMenuContent.implicitWidth + 2 * contextMenu.padding))
        const menuH = contextMenuContent.implicitHeight + 2 * contextMenu.padding
        const maxX = Math.max(Theme.space.xs, target.width - menuW - Theme.space.xs)
        const maxY = Math.max(Theme.space.xs, target.height - menuH - Theme.space.xs)
        contextMenu.x = Math.max(Theme.space.xs, Math.min(pt.x, maxX))
        contextMenu.y = Math.max(Theme.space.xs, Math.min(pt.y, maxY))
        contextMenu.open()
    }

    onVisibleChanged: {
        if (visible) {
            recycleBin.refresh()
            listView.forceActiveFocus()
        } else if (contextMenu.visible) {
            contextMenu.close()
        }
    }

    Shortcut {
        sequence: "Alt+Left"
        enabled: page.visible && !confirmDialog.visible && !contextMenu.visible
        onActivated: page.closeRequested()
    }

    Shortcut {
        sequence: "Escape"
        enabled: page.visible && !confirmDialog.visible
        onActivated: {
            if (contextMenu.visible) {
                contextMenu.close()
            } else if (recycleBin.selectedCount > 0) {
                recycleBin.clearSelection()
            } else {
                page.closeRequested()
            }
        }
    }

    Shortcut {
        sequence: "F5"
        enabled: page.visible && !recycleBin.busy && !recycleBin.loading
        onActivated: recycleBin.refresh()
    }

    Shortcut {
        sequence: "Ctrl+A"
        enabled: page.visible && !confirmDialog.visible && !filterField.activeFocus && recycleBin.count > 0
        onActivated: recycleBin.selectAll()
    }

    Shortcut {
        sequence: "Delete"
        enabled: page.visible && !confirmDialog.visible && !filterField.activeFocus && !recycleBin.busy
        onActivated: {
            if (recycleBin.selectedCount > 0) {
                page.openDeleteConfirm(recycleBin.selectedBinPaths())
            } else if (listView.currentIndex >= 0 && listView.currentItem) {
                const row = listView.currentItem as RecycleRow
                if (row && row.binPath !== "")
                    page.openDeleteConfirm([row.binPath])
            }
        }
    }

    TapHandler {
        acceptedButtons: Qt.BackButton
        onTapped: page.closeRequested()
    }

    // Small reusable danger pill button matching DeleteConfirmDialog's red button style.
    component DangerButton: Item {
        id: dangerBtn

        property string text: ""
        property string glyph: ""
        property bool softDisabled: false

        signal clicked()

        implicitHeight: Theme.size.controlHeight
        implicitWidth: dangerBtnRow.implicitWidth + 2 * Theme.space.lg
        activeFocusOnTab: visible && !softDisabled

        Accessible.role: Accessible.Button
        Accessible.name: text
        Accessible.onPressAction: if (!softDisabled) clicked()

        Keys.onReturnPressed: if (!softDisabled) clicked()
        Keys.onEnterPressed: if (!softDisabled) clicked()
        Keys.onSpacePressed: if (!softDisabled) clicked()

        Rectangle {
            anchors.fill: parent
            radius: height / 2
            color: dangerBtn.softDisabled ? Theme.color.surface2 : Theme.color.dangerFill
            border.width: dangerBtn.softDisabled ? 1 : 0
            border.color: Theme.color.borderSubtle

            Rectangle {
                anchors.fill: parent
                radius: parent.radius
                color: dangerBtn.softDisabled
                       ? "transparent"
                       : (dangerBtnMouse.pressed ? Theme.color.pressedOverlay
                                                 : (dangerBtnMouse.containsMouse ? Theme.color.hoverOverlay : "transparent"))
            }
        }

        Row {
            id: dangerBtnRow
            anchors.centerIn: parent
            spacing: Theme.space.xs

            Icon {
                visible: dangerBtn.glyph !== ""
                glyph: dangerBtn.glyph
                iconSize: Theme.size.iconSm
                color: dangerBtn.softDisabled ? Theme.color.textDisabled : Theme.color.onCard
                anchors.verticalCenter: parent.verticalCenter
            }
            AText {
                text: dangerBtn.text
                role: Theme.bodyStrong
                color: dangerBtn.softDisabled ? Theme.color.textDisabled : Theme.color.onCard
                anchors.verticalCenter: parent.verticalCenter
            }
        }

        MouseArea {
            id: dangerBtnMouse
            anchors.fill: parent
            hoverEnabled: true
            onClicked: if (!dangerBtn.softDisabled) dangerBtn.clicked()
        }

        FocusRing {
            shown: dangerBtn.activeFocus
            controlRadius: dangerBtn.height / 2
        }
    }

    // Inline row delegate for each Recycle Bin item.
    component RecycleRow: Item {
        id: row

        required property int index
        required property string binPath
        required property string name
        required property string originalFolder
        required property string sizeText
        required property string deletedDateText
        required property bool isFolder
        required property string categoryKey
        required property bool selected

        readonly property bool isCurrent: ListView.isCurrentItem
        readonly property bool showActions: rowHover.hovered || row.isCurrent || row.selected

        width: listView.width
        height: Math.max(Theme.size.fileRowHeight + Theme.space.xs, rowCol.implicitHeight + 2 * Theme.space.xs)

        HoverHandler { id: rowHover }

        Rectangle {
            anchors.fill: parent
            color: row.selected
                   ? Theme.color.selectedFill
                   : (rowHover.hovered ? Theme.color.hoverOverlay
                                       : (row.isCurrent ? Theme.color.surface1 : "transparent"))
        }

        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: 1
            color: Theme.color.rowDivider
        }

        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            onClicked: mouse => {
                listView.currentIndex = row.index
                listView.forceActiveFocus()
                if (mouse.button === Qt.RightButton) {
                    page.openRowContextMenu(row, mouse.x, mouse.y, row.binPath, row.selected)
                    return
                }
                if ((mouse.modifiers & Qt.ShiftModifier) && page.lastAnchorRow >= 0) {
                    recycleBin.selectRange(page.lastAnchorRow, row.index)
                } else {
                    recycleBin.toggleSelected(row.binPath)
                    page.lastAnchorRow = row.index
                }
            }
        }

        RowLayout {
            id: rowLayout
            anchors.fill: parent
            anchors.leftMargin: Theme.space.md
            anchors.rightMargin: Theme.space.md
            spacing: Theme.space.sm

            // Checkbox
            Item {
                Layout.preferredWidth: Theme.size.iconLg
                Layout.preferredHeight: Theme.size.iconLg
                Layout.alignment: Qt.AlignVCenter

                Rectangle {
                    anchors.centerIn: parent
                    width: 18
                    height: 18
                    radius: Theme.radius.xs
                    color: row.selected ? Theme.color.accentFill : "transparent"
                    border.width: row.selected ? 0 : 1
                    border.color: Theme.color.borderStrong

                    Icon {
                        anchors.centerIn: parent
                        visible: row.selected
                        glyph: Theme.icon.check
                        iconSize: 12
                        color: Theme.color.onAccent
                    }
                }

                MouseArea {
                    anchors.fill: parent
                    onClicked: {
                        listView.currentIndex = row.index
                        recycleBin.toggleSelected(row.binPath)
                        page.lastAnchorRow = row.index
                    }
                }
            }

            Icon {
                glyph: Theme.icon.forCategory(row.categoryKey)
                iconSize: Theme.size.iconMd
                color: Theme.categoryColor(row.categoryKey)
                Layout.alignment: Qt.AlignVCenter
            }

            ColumnLayout {
                id: rowCol
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                spacing: 0

                FileNameText {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    name: row.name
                    role: Theme.bodyStrong
                    maxLines: 1
                }

                AText {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    LayoutMirroring.enabled: false
                    text: page.formatBidiPath(row.originalFolder)
                    textFormat: Text.PlainText
                    role: Theme.caption
                    color: Theme.color.textMuted
                    elide: Text.ElideMiddle
                    horizontalAlignment: Theme.rtl ? Text.AlignRight : Text.AlignLeft
                }
            }

            AText {
                visible: !page.narrow && row.deletedDateText !== ""
                Layout.preferredWidth: 140
                text: row.deletedDateText
                role: Theme.caption
                color: Theme.color.textMuted
                horizontalAlignment: Text.AlignRight
                elide: Text.ElideRight
            }

            AText {
                Layout.preferredWidth: 84
                text: row.sizeText
                role: Theme.caption
                color: Theme.color.textSecondary
                horizontalAlignment: Text.AlignRight
            }

            Row {
                spacing: Theme.space.xs
                opacity: row.showActions ? 1.0 : 0.0
                visible: true

                ActionButton {
                    kind: "secondary"
                    glyph: Theme.icon.restore
                    accessibleName: qsTr("Restore %1").arg(row.name)
                    softDisabled: recycleBin.busy
                    onClicked: recycleBin.restoreItems([row.binPath])
                }

                ActionButton {
                    kind: "secondary"
                    glyph: Theme.icon.trash
                    accessibleName: qsTr("Delete %1 permanently").arg(row.name)
                    softDisabled: recycleBin.busy
                    onClicked: page.openDeleteConfirm([row.binPath])
                }
            }
        }
    }

    // Main layout
    ColumnLayout {
        anchors.fill: parent
        anchors.margins: page.margin
        spacing: Theme.space.md

        // Header
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.space.sm

            ActionButton {
                glyph: Theme.icon.arrowLeft
                mirroredIcon: true
                accessibleName: qsTr("Back")
                onClicked: page.closeRequested()
            }

            AText {
                text: qsTr("Recycle Bin")
                role: Theme.largeTitle
                Accessible.role: Accessible.Heading
            }

            AText {
                Layout.fillWidth: true
                text: page.summaryText()
                color: Theme.color.textMuted
                Layout.alignment: Qt.AlignBaseline
                elide: Text.ElideRight
            }

            ActionButton {
                kind: "secondary"
                glyph: Theme.icon.arrowsClockwise
                accessibleName: qsTr("Refresh")
                softDisabled: recycleBin.loading || recycleBin.busy
                onClicked: recycleBin.refresh()
            }

            ActionButton {
                kind: "secondary"
                glyph: Theme.icon.restore
                text: page.narrow ? "" : qsTr("Restore all")
                accessibleName: qsTr("Restore all")
                softDisabled: recycleBin.totalCount === 0 || recycleBin.busy || recycleBin.loading
                onClicked: page.openRestoreAllConfirm()
            }

            DangerButton {
                glyph: Theme.icon.trash
                text: page.narrow ? qsTr("Empty") : qsTr("Empty Recycle Bin")
                softDisabled: recycleBin.totalCount === 0 || recycleBin.busy || recycleBin.loading
                onClicked: page.openEmptyConfirm()
            }
        }

        // Filter & Sort bar
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.space.sm

            SearchPill {
                id: filterField
                Layout.fillWidth: true
                editable: true
                placeholderText: qsTr("Filter deleted files or folders")
                shortcutText: ""
                onTextChanged: recycleBin.filterQuery = filterField.text
                onCleared: recycleBin.filterQuery = ""
            }

            ChoiceChip {
                text: qsTr("Deleted date")
                checked: recycleBin.sortKey === "deleted"
                onClicked: recycleBin.sortKey = "deleted"
            }
            ChoiceChip {
                text: qsTr("Size")
                checked: recycleBin.sortKey === "size"
                onClicked: recycleBin.sortKey = "size"
            }
            ChoiceChip {
                text: qsTr("Name")
                checked: recycleBin.sortKey === "name"
                onClicked: recycleBin.sortKey = "name"
            }
        }

        // Notice / error feedback
        NoticeLine {
            Layout.fillWidth: true
            visible: recycleBin.lastError !== ""
            tone: Theme.color.danger
            glyph: Theme.icon.warning
            text: recycleBin.lastError
        }

        NoticeLine {
            Layout.fillWidth: true
            visible: recycleBin.notice !== "" && recycleBin.lastError === ""
            tone: Theme.color.info
            glyph: Theme.icon.info
            text: recycleBin.notice
        }

        // Bulk selection bar
        Rectangle {
            Layout.fillWidth: true
            visible: recycleBin.selectedCount > 0
            implicitHeight: bulkFlow.implicitHeight + 2 * Theme.space.sm
            color: Theme.color.surface2
            radius: Theme.radius.panel
            border.width: 1
            border.color: Theme.color.borderSubtle

            Flow {
                id: bulkFlow
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.leftMargin: Theme.space.md
                anchors.rightMargin: Theme.space.md
                anchors.topMargin: Theme.space.sm
                spacing: Theme.space.sm

                AText {
                    height: Theme.size.controlHeight
                    verticalAlignment: Text.AlignVCenter
                    text: qsTr("%1 selected · %2")
                        .arg(recycleBin.selectedCountText)
                        .arg(recycleBin.selectedBytesText)
                    role: Theme.bodyStrong
                    color: Theme.color.textPrimary
                }

                ActionButton {
                    kind: "primary"
                    glyph: Theme.icon.restore
                    text: qsTr("Restore selected")
                    softDisabled: recycleBin.busy
                    onClicked: recycleBin.restoreSelected()
                }

                DangerButton {
                    glyph: Theme.icon.trash
                    text: qsTr("Delete permanently")
                    softDisabled: recycleBin.busy
                    onClicked: page.openDeleteConfirm(recycleBin.selectedBinPaths())
                }

                ActionButton {
                    kind: "secondary"
                    text: recycleBin.allSelected ? qsTr("All selected") : qsTr("Select all")
                    softDisabled: recycleBin.allSelected || recycleBin.count === 0
                    onClicked: recycleBin.selectAll()
                }

                ActionButton {
                    kind: "ghost"
                    glyph: Theme.icon.closeX
                    text: qsTr("Clear")
                    onClicked: recycleBin.clearSelection()
                }
            }
        }

        // List container
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            color: Theme.color.surface1
            radius: Theme.radius.panel
            border.width: 1
            border.color: Theme.color.borderSubtle
            clip: true

            ListView {
                id: listView
                anchors.fill: parent
                model: recycleBin
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                activeFocusOnTab: true
                keyNavigationEnabled: true
                delegate: RecycleRow {}

                ScrollBar.vertical: ScrollBar {
                    id: listBar
                    contentItem: Rectangle {
                        implicitWidth: Theme.space.sm
                        radius: width / 2
                        color: Theme.color.borderStrong
                        opacity: listBar.active || listBar.hovered ? 0.9 : 0.4
                    }
                    background: null
                }

                Keys.onSpacePressed: event => {
                    if (listView.currentIndex >= 0 && listView.currentItem) {
                        const row = listView.currentItem as RecycleRow
                        if (row && row.binPath !== "") {
                            recycleBin.toggleSelected(row.binPath)
                            page.lastAnchorRow = listView.currentIndex
                            event.accepted = true
                        }
                    }
                }
            }

            // Empty / loading state
            ColumnLayout {
                anchors.centerIn: parent
                width: Math.min(parent.width - 2 * Theme.space.xl, 420)
                visible: recycleBin.count === 0
                spacing: Theme.space.sm

                Icon {
                    Layout.alignment: Qt.AlignHCenter
                    glyph: recycleBin.loading ? Theme.icon.arrowsClockwise : Theme.icon.trash
                    iconSize: Theme.size.iconLg
                    color: Theme.color.textMuted
                }

                AText {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    text: recycleBin.loading
                          ? qsTr("Reading Recycle Bin…")
                          : (recycleBin.totalCount === 0
                             ? qsTr("The Recycle Bin is empty.")
                             : qsTr("No deleted items match this filter."))
                    role: Theme.subtitle
                    wrapMode: Text.Wrap
                }

                AText {
                    Layout.fillWidth: true
                    visible: !recycleBin.loading && recycleBin.totalCount === 0
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTr("Files you move to the Recycle Bin appear here so you can restore them or delete them permanently.")
                    role: Theme.body
                    color: Theme.color.textMuted
                    wrapMode: Text.Wrap
                }
            }
        }
    }

    // Right-click context menu
    Popup {
        id: contextMenu

        property int highlightedIndex: 0

        modal: false
        focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        padding: Theme.space.xs
        width: Math.max(220, Math.min(320, contextMenuContent.implicitWidth + 2 * padding))

        onOpened: {
            contextMenu.highlightedIndex = 0
            contextMenuContent.forceActiveFocus()
        }

        function activate(idx: int) {
            const paths = page.confirmTargetPaths()
            contextMenu.close()
            if (paths.length === 0)
                return
            if (idx === 0)
                recycleBin.restoreItems(paths)
            else if (idx === 1)
                page.openDeleteConfirm(paths)
        }

        background: Rectangle {
            color: Theme.color.surfaceRaised
            radius: Theme.radius.md
            border.width: 1
            border.color: Theme.color.borderSubtle
        }

        contentItem: Item {
            id: contextMenuContent
            focus: true
            implicitWidth: ctxCol.implicitWidth
            implicitHeight: ctxCol.implicitHeight
            LayoutMirroring.enabled: Theme.rtl
            LayoutMirroring.childrenInherit: true
            Accessible.role: Accessible.PopupMenu
            Accessible.name: qsTr("Recycle Bin actions")

            Keys.onUpPressed: event => {
                contextMenu.highlightedIndex = (contextMenu.highlightedIndex + 1) % 2
                event.accepted = true
            }
            Keys.onDownPressed: event => {
                contextMenu.highlightedIndex = (contextMenu.highlightedIndex + 1) % 2
                event.accepted = true
            }
            Keys.onPressed: event => {
                if (event.key === Qt.Key_Home) {
                    contextMenu.highlightedIndex = 0
                    event.accepted = true
                } else if (event.key === Qt.Key_End) {
                    contextMenu.highlightedIndex = 1
                    event.accepted = true
                }
            }
            Keys.onReturnPressed: event => {
                contextMenu.activate(contextMenu.highlightedIndex)
                event.accepted = true
            }
            Keys.onEnterPressed: event => {
                contextMenu.activate(contextMenu.highlightedIndex)
                event.accepted = true
            }
            Keys.onSpacePressed: event => {
                contextMenu.activate(contextMenu.highlightedIndex)
                event.accepted = true
            }
            Keys.onEscapePressed: event => {
                contextMenu.close()
                event.accepted = true
            }

            ColumnLayout {
                id: ctxCol
                anchors.left: parent.left
                anchors.right: parent.right
                spacing: Theme.space.xxs

                Item {
                    Layout.fillWidth: true
                    implicitHeight: ctxRestoreRow.implicitHeight + 2 * Theme.space.xs
                    implicitWidth: Math.max(200, ctxRestoreRow.implicitWidth + 2 * Theme.space.sm)
                    Accessible.role: Accessible.MenuItem
                    Accessible.name: ctxRestoreText.text
                    Accessible.onPressAction: contextMenu.activate(0)

                    Rectangle {
                        anchors.fill: parent
                        radius: Theme.radius.sm
                        color: (contextMenu.highlightedIndex === 0 || ctxRestoreMouse.containsMouse)
                               ? Theme.color.selectedFill : "transparent"
                    }
                    RowLayout {
                        id: ctxRestoreRow
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.leftMargin: Theme.space.sm
                        anchors.rightMargin: Theme.space.sm
                        spacing: Theme.space.sm

                        Icon {
                            glyph: Theme.icon.restore
                            iconSize: Theme.size.iconSm
                            color: Theme.color.textSecondary
                        }
                        AText {
                            id: ctxRestoreText
                            Layout.fillWidth: true
                            text: page.menuUsesSelection && recycleBin.selectedCount > 1
                                  ? qsTr("Restore %1 items").arg(recycleBin.selectedCountText)
                                  : qsTr("Restore")
                            role: Theme.body
                        }
                    }
                    MouseArea {
                        id: ctxRestoreMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        onEntered: contextMenu.highlightedIndex = 0
                        onClicked: contextMenu.activate(0)
                    }
                }

                Item {
                    Layout.fillWidth: true
                    implicitHeight: ctxDeleteRow.implicitHeight + 2 * Theme.space.xs
                    implicitWidth: Math.max(200, ctxDeleteRow.implicitWidth + 2 * Theme.space.sm)
                    Accessible.role: Accessible.MenuItem
                    Accessible.name: ctxDeleteText.text
                    Accessible.onPressAction: contextMenu.activate(1)

                    Rectangle {
                        anchors.fill: parent
                        radius: Theme.radius.sm
                        color: (contextMenu.highlightedIndex === 1 || ctxDeleteMouse.containsMouse)
                               ? Theme.color.selectedFill : "transparent"
                    }
                    RowLayout {
                        id: ctxDeleteRow
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.leftMargin: Theme.space.sm
                        anchors.rightMargin: Theme.space.sm
                        spacing: Theme.space.sm

                        Icon {
                            glyph: Theme.icon.trash
                            iconSize: Theme.size.iconSm
                            color: Theme.color.danger
                        }
                        AText {
                            id: ctxDeleteText
                            Layout.fillWidth: true
                            text: page.menuUsesSelection && recycleBin.selectedCount > 1
                                  ? qsTr("Delete %1 items permanently").arg(recycleBin.selectedCountText)
                                  : qsTr("Delete permanently")
                            role: Theme.body
                            color: Theme.color.danger
                        }
                    }
                    MouseArea {
                        id: ctxDeleteMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        onEntered: contextMenu.highlightedIndex = 1
                        onClicked: contextMenu.activate(1)
                    }
                }
            }
        }
    }

    // Confirmation dialog for Delete permanently, Empty Recycle Bin, and Restore all.
    // Default focus is ALWAYS on Cancel.
    Popup {
        id: confirmDialog

        readonly property bool isDanger: page.confirmMode === "deleteItems" || page.confirmMode === "emptyAll"
        readonly property int targetCount: page.confirmInfo && page.confirmInfo.count !== undefined
                                           ? Number(page.confirmInfo.count) : 0
        readonly property string targetBytesText: page.confirmInfo && page.confirmInfo.totalBytesText !== undefined
                                                  ? String(page.confirmInfo.totalBytesText) : ""
        readonly property var previewItems: page.confirmInfo && page.confirmInfo.previewItems
                                            ? page.confirmInfo.previewItems : []

        parent: Overlay.overlay
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        closePolicy: recycleBin.busy ? Popup.NoAutoClose : Popup.CloseOnEscape
        padding: 0
        width: Math.max(Theme.size.dialogWidth, 440)

        onOpened: cancelBtn.forceActiveFocus()

        Overlay.modal: Rectangle { color: Theme.color.scrim }

        background: Rectangle {
            color: Theme.color.surfaceRaised
            radius: Theme.radius.xl
            border.width: 1
            border.color: confirmDialog.isDanger ? Theme.color.danger : Theme.color.borderSubtle
        }

        contentItem: Item {
            implicitHeight: confirmBody.implicitHeight + 2 * Theme.space.xl
            LayoutMirroring.enabled: Theme.rtl
            LayoutMirroring.childrenInherit: true
            Accessible.role: Accessible.Dialog
            Accessible.name: confirmHeading.text

            ColumnLayout {
                id: confirmBody
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: Theme.space.xl
                spacing: Theme.space.md

                AText {
                    id: confirmHeading
                    Layout.fillWidth: true
                    text: page.confirmMode === "emptyAll"
                          ? qsTr("Empty the Recycle Bin?")
                          : (page.confirmMode === "restoreAll"
                             ? qsTr("Restore all %1 items?").arg(confirmDialog.targetCount)
                             : qsTr("Delete %1 items permanently?").arg(confirmDialog.targetCount))
                    role: Theme.subtitle
                    color: confirmDialog.isDanger ? Theme.color.danger : Theme.color.textPrimary
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                    Accessible.role: Accessible.Heading
                }

                AText {
                    Layout.fillWidth: true
                    text: page.confirmMode === "emptyAll"
                          ? qsTr("%1 items · %2 · All items in the Windows Recycle Bin will be permanently deleted and cannot be restored.")
                                .arg(confirmDialog.targetCount).arg(confirmDialog.targetBytesText)
                          : (page.confirmMode === "restoreAll"
                             ? qsTr("%1 items · %2 · Items will be moved back to their original folders.")
                                   .arg(confirmDialog.targetCount).arg(confirmDialog.targetBytesText)
                             : qsTr("%1 items · %2 · Permanent delete — cannot be restored.")
                                   .arg(confirmDialog.targetCount).arg(confirmDialog.targetBytesText))
                    textFormat: Text.PlainText
                    role: Theme.body
                    color: Theme.color.textSecondary
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                }

                Rectangle {
                    Layout.fillWidth: true
                    visible: confirmDialog.previewItems.length > 0
                    implicitHeight: confirmPreviewCol.implicitHeight + 2 * Theme.space.sm
                    color: Theme.color.surface1
                    radius: Theme.radius.md
                    border.width: 1
                    border.color: Theme.color.borderSubtle

                    ColumnLayout {
                        id: confirmPreviewCol
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: Theme.space.sm
                        spacing: Theme.space.xs

                        Repeater {
                            model: confirmDialog.previewItems
                            delegate: RowLayout {
                                id: cpRow
                                required property var modelData
                                Layout.fillWidth: true
                                spacing: Theme.space.sm

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    spacing: 0

                                    FileNameText {
                                        Layout.fillWidth: true
                                        Layout.minimumWidth: 0
                                        name: cpRow.modelData && cpRow.modelData.name !== undefined
                                              ? String(cpRow.modelData.name) : ""
                                        role: Theme.bodyStrong
                                        maxLines: 1
                                    }
                                    AText {
                                        Layout.fillWidth: true
                                        Layout.minimumWidth: 0
                                        LayoutMirroring.enabled: false
                                        text: page.formatBidiPath(
                                                  cpRow.modelData && cpRow.modelData.folder !== undefined
                                                  ? String(cpRow.modelData.folder) : "")
                                        textFormat: Text.PlainText
                                        role: Theme.caption
                                        color: Theme.color.textMuted
                                        elide: Text.ElideMiddle
                                        horizontalAlignment: Theme.rtl ? Text.AlignRight : Text.AlignLeft
                                    }
                                }
                                AText {
                                    text: cpRow.modelData && cpRow.modelData.sizeText !== undefined
                                          ? String(cpRow.modelData.sizeText) : ""
                                    role: Theme.caption
                                    color: Theme.color.textSecondary
                                    Layout.alignment: Qt.AlignTop
                                }
                            }
                        }

                        AText {
                            Layout.fillWidth: true
                            visible: confirmDialog.targetCount > 5
                            text: qsTr("… and %1 more").arg(confirmDialog.targetCount - 5)
                            role: Theme.caption
                            color: Theme.color.textMuted
                        }
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    visible: recycleBin.busy
                    spacing: Theme.space.sm

                    Icon {
                        glyph: Theme.icon.arrowsClockwise
                        iconSize: Theme.size.iconSm
                        color: Theme.color.accentText
                    }
                    AText {
                        Layout.fillWidth: true
                        text: recycleBin.activeOperation === "restore"
                              ? qsTr("Restoring… %1 / %2").arg(recycleBin.opProcessed).arg(recycleBin.opTotal)
                              : (recycleBin.activeOperation === "empty"
                                 ? qsTr("Emptying Recycle Bin…")
                                 : qsTr("Deleting… %1 / %2").arg(recycleBin.opProcessed).arg(recycleBin.opTotal))
                        role: Theme.body
                        color: Theme.color.textSecondary
                        wrapMode: Text.Wrap
                    }
                }

                Row {
                    Layout.alignment: Qt.AlignRight
                    spacing: Theme.space.sm

                    DangerButton {
                        visible: confirmDialog.isDanger
                        text: page.confirmMode === "emptyAll"
                              ? qsTr("Empty Recycle Bin")
                              : qsTr("Delete permanently")
                        softDisabled: recycleBin.busy
                        onClicked: {
                            if (page.confirmMode === "emptyAll")
                                recycleBin.emptyRecycleBin()
                            else
                                recycleBin.deleteItemsPermanently(page.confirmPaths)
                        }
                    }

                    ActionButton {
                        visible: !confirmDialog.isDanger
                        kind: "primary"
                        text: qsTr("Restore all")
                        softDisabled: recycleBin.busy
                        onClicked: recycleBin.restoreAll()
                    }

                    ActionButton {
                        id: cancelBtn
                        kind: "secondary"
                        text: qsTr("Cancel")
                        onClicked: {
                            if (recycleBin.busy)
                                recycleBin.cancelOperation()
                            else
                                confirmDialog.close()
                        }
                    }
                }
            }
        }
    }
}
