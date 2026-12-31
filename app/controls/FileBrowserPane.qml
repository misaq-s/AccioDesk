pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import AccioDesk.Theme

// Shared file browser pane used by CategoryPage and SearchPage:
// sort chips toolbar + list/grid view toggle + ListView/GridView + NoticeLine + PeekInspector.
// Kept decoupled from AccioDesk.Models: operates on a QAbstractListModel passed via `model`
// (FileListModel or SearchModel) and emits openCurrentRequested / showInFolderRequested.
Item {
    id: pane

    property var model: null
    property var selection: null
    property string accessibleListName: qsTr("Files")
    // Mirrors FileListModel::SortOrder values: 0 NameAsc, 1 NameDesc, 2 Newest, 3 Oldest, 4 Largest, 5 Smallest
    property int sortOrder: (model && model.sortOrder !== undefined) ? model.sortOrder : 0
    property bool showRelevanceSort: false
    property bool sortByRelevance: (model && model.sortByRelevance !== undefined) ? model.sortByRelevance : false
    property string viewMode: "list" // "list" | "grid"
    property bool showSortChips: true
    property bool showViewToggle: true
    property bool showHighlights: false
    property bool showDateSections: false
    property string sectionProperty: ""
    property bool showDate: width >= Theme.size.dateHideWidth
    property bool peekOpen: true
    property string noticeText: ""
    property string trailingStatusText: ""
    property string currentFolderPath: ""
    property string emptyTitle: qsTr("No files here yet.")
    property string emptySubtitle: ""
    property bool emptyVisible: isGrid ? grid.count === 0 : list.count === 0
    property string selectionCountText: pane.selection !== null ? pane.selection.countText : ""
    property string selectionTotalSizeText: pane.selection !== null ? pane.selection.totalSizeText : ""
    property bool selectionHasOnlineOnly: pane.selection !== null ? pane.selection.hasOnlineOnly : false
    property string selectionOnlineOnlySizeText: pane.selection !== null ? pane.selection.onlineOnlySizeText : ""
    property bool canOpenSelection: pane.selection !== null && pane.selection.count > 0
        ? pane.selection.canOpen
        : (hasCurrent && currentDriveConnected)
    property string openDisabledReason: pane.selection !== null && pane.selection.count > 0
        ? pane.selection.openDisabledReason
        : ((hasCurrent && !currentDriveConnected)
           ? (currentCategoryKey === "folder" ? qsTr("Connect the drive to open this folder.")
                                              : qsTr("Connect the drive to open this file."))
           : "")
    property bool canShowInFolderSelection: pane.selection !== null && pane.selection.count > 0
        ? pane.selection.canShowInFolder
        : (hasCurrent && currentDriveConnected)
    property string showInFolderDisabledReason: pane.selection !== null && pane.selection.count > 0
        ? pane.selection.showInFolderDisabledReason
        : ((hasCurrent && !currentDriveConnected)
           ? (currentCategoryKey === "folder" ? qsTr("Connect the drive to open this folder.")
                                              : qsTr("Connect the drive to open this file."))
           : "")
    property bool canCopyFilesSelection: pane.selection !== null && pane.selection.count > 0
        ? pane.selection.canCopyFiles
        : (hasCurrent && currentDriveConnected && currentCategoryKey !== "folder" && !currentOnlineOnly)
    property string copyFilesDisabledReason: pane.selection !== null && pane.selection.count > 0
        ? pane.selection.copyFilesDisabledReason
        : (!hasCurrent ? ""
           : (!currentDriveConnected ? qsTr("Connect the drive to copy this file.")
              : (currentCategoryKey === "folder" ? qsTr("Folders cannot be copied as files here.")
                 : (currentOnlineOnly ? qsTr("Download this online-only file before copying.") : ""))))
    property bool canDeleteSelection: pane.selection !== null && pane.selection.count > 0
        ? pane.selection.canDelete
        : (hasCurrent && currentDriveConnected && currentCategoryKey !== "folder")
    property string deleteDisabledReason: pane.selection !== null && pane.selection.count > 0
        ? pane.selection.deleteDisabledReason
        : (!hasCurrent ? ""
           : (!currentDriveConnected ? qsTr("Connect the drive to delete this file.")
              : (currentCategoryKey === "folder" ? qsTr("Folders cannot be deleted here.") : "")))
    property alias toolbarExtra: extraToolbarSlot.data

    signal sortOrderSelected(int order)
    signal relevanceSortSelected()
    signal openCurrentRequested()
    signal showInFolderRequested()
    signal copyFilesRequested()
    signal copyPathsRequested()
    signal deleteRequested()
    signal escapeWhenPeekClosed()

    readonly property bool isGrid: viewMode === "grid"
    readonly property int currentIndex: isGrid ? grid.currentIndex : list.currentIndex
    readonly property FileRow currentListRow: list.currentItem as FileRow
    readonly property FileGridCell currentGridCell: grid.currentItem as FileGridCell
    readonly property bool hasCurrent: isGrid ? currentGridCell !== null : currentListRow !== null

    readonly property real currentEntryId: (model && currentIndex >= 0) ? model.entryIdAt(currentIndex) : 0
    readonly property string currentName: isGrid
        ? (currentGridCell ? currentGridCell.name : "")
        : (currentListRow ? currentListRow.name : "")
    readonly property string currentSizeText: isGrid
        ? (currentGridCell ? currentGridCell.sizeText : "")
        : (currentListRow ? currentListRow.sizeText : "")
    readonly property string currentDateText: isGrid
        ? (currentGridCell ? currentGridCell.dateText : "")
        : (currentListRow ? currentListRow.dateText : "")
    readonly property string currentCategoryKey: isGrid
        ? (currentGridCell ? currentGridCell.categoryKey : "")
        : (currentListRow ? currentListRow.categoryKey : "")
    readonly property string currentThumbKey: isGrid
        ? (currentGridCell ? currentGridCell.thumbKey : "")
        : (currentListRow ? currentListRow.thumbKey : "")
    readonly property bool currentProgram: isGrid
        ? (currentGridCell ? currentGridCell.program : false)
        : (currentListRow ? currentListRow.program : false)
    readonly property bool currentOnlineOnly: isGrid
        ? (currentGridCell ? currentGridCell.onlineOnly : false)
        : (currentListRow ? currentListRow.onlineOnly : false)
    readonly property bool currentDriveConnected: isGrid
        ? (currentGridCell ? currentGridCell.driveConnected : true)
        : (currentListRow ? currentListRow.driveConnected : true)
    readonly property string currentDriveLabel: isGrid
        ? (currentGridCell ? currentGridCell.driveLabel : "")
        : (currentListRow ? currentListRow.driveLabel : "")

    function sectionLabel(sec: string): string {
        if (sec.indexOf("\t") >= 0) {
            const parts = sec.split("\t")
            if (parts.length >= 3)
                return qsTr("Group %1 · %2 copies · %3 each").arg(parts[0]).arg(parts[1]).arg(parts[2])
        }
        switch (sec) {
        case "today": return qsTr("Today")
        case "yesterday": return qsTr("Yesterday")
        case "week": return qsTr("Earlier this week")
        case "month": return qsTr("Earlier this month")
        case "older": return qsTr("Older")
        default: return sec
        }
    }

    function focusActiveView() {
        if (isGrid)
            grid.forceActiveFocus()
        else
            list.forceActiveFocus()
    }

    function setCurrentIndex(idx: int) {
        list.currentIndex = idx
        grid.currentIndex = idx
    }

    function chooseSort(first: int, opposite: int) {
        const next = (!pane.sortByRelevance && pane.sortOrder === first) ? opposite : first
        if (pane.model && pane.model.sortOrder !== undefined)
            pane.model.sortOrder = next
        else
            pane.sortOrder = next
        pane.sortOrderSelected(next)
        pane.setCurrentIndex(0)
        list.positionViewAtBeginning()
        grid.positionViewAtBeginning()
        pane.focusActiveView()
    }

    function chooseRelevanceSort() {
        if (pane.model && pane.model.sortByRelevance !== undefined)
            pane.model.sortByRelevance = true
        else
            pane.sortByRelevance = true
        pane.relevanceSortSelected()
        pane.setCurrentIndex(0)
        list.positionViewAtBeginning()
        grid.positionViewAtBeginning()
        pane.focusActiveView()
    }

    function setViewModeAndSync(mode: string) {
        if (pane.viewMode === mode)
            return
        const idx = pane.currentIndex
        pane.viewMode = mode
        if (mode === "grid") {
            grid.currentIndex = idx
            if (idx >= 0)
                grid.positionViewAtIndex(idx, GridView.Contain)
        } else {
            list.currentIndex = idx
            if (idx >= 0)
                list.positionViewAtIndex(idx, ListView.Contain)
        }
        pane.focusActiveView()
    }

    function openContextMenuForCurrent() {
        const item = pane.isGrid ? grid.currentItem : list.currentItem
        if (!item)
            return
        const lx = pane.isGrid ? item.width / 2 : Theme.space.lg
        const ly = item.height / 2
        const pt = item.mapToItem(pane, lx, ly)
        contextMenu.openAt(pane, pt.x, pt.y)
    }

    function handleViewKey(event: var, view: var, stepPage: int): bool {
        const ctrl = (event.modifiers & Qt.ControlModifier) !== 0
        const shift = (event.modifiers & Qt.ShiftModifier) !== 0
        const alt = (event.modifiers & Qt.AltModifier) !== 0
        if (ctrl && !alt && !shift && event.key === Qt.Key_A) {
            if (pane.selection)
                pane.selection.selectAll()
            event.accepted = true
            return true
        }
        if (ctrl && !alt && shift && event.key === Qt.Key_C) {
            pane.copyPathsRequested()
            event.accepted = true
            return true
        }
        if (ctrl && !alt && !shift && event.key === Qt.Key_C) {
            pane.copyFilesRequested()
            event.accepted = true
            return true
        }
        if (event.key === Qt.Key_Delete) {
            // Never allow Shift+Delete or any shortcut to trigger permanent deletion.
            if (shift) {
                event.accepted = true
                return true
            }
            pane.deleteRequested()
            event.accepted = true
            return true
        }
        if (event.key === Qt.Key_Menu || (event.key === Qt.Key_F10 && shift)) {
            pane.openContextMenuForCurrent()
            event.accepted = true
            return true
        }
        if (event.key === Qt.Key_Space) {
            pane.peekOpen = !pane.peekOpen
            event.accepted = true
            return true
        }
        if (event.key === Qt.Key_Escape) {
            if (contextMenu.visible) {
                contextMenu.close()
                event.accepted = true
                return true
            }
            if (pane.peekOpen) {
                pane.peekOpen = false
                event.accepted = true
                return true
            }
            if (pane.selection && pane.selection.count > 1) {
                pane.selection.clear()
                event.accepted = true
                return true
            }
            pane.escapeWhenPeekClosed()
            return false
        }
        let target = -1
        if (event.key === Qt.Key_Home)
            target = 0
        else if (event.key === Qt.Key_End)
            target = view.count - 1
        else if (event.key === Qt.Key_PageUp)
            target = Math.max(0, view.currentIndex - stepPage)
        else if (event.key === Qt.Key_PageDown)
            target = Math.min(view.count - 1, view.currentIndex + stepPage)
        if (target >= 0 && view.count > 0) {
            view.currentIndex = target
            view.positionViewAtIndex(target, ListView.Contain)
            event.accepted = true
            return true
        }
        return false
    }

    RowLayout {
        anchors.fill: parent
        spacing: Theme.space.md

        // Main column (toolbar + list/grid + notice)
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumWidth: 0
            spacing: Theme.space.md

            // Toolbar
            Flow {
                Layout.fillWidth: true
                spacing: Theme.space.sm
                visible: pane.showSortChips || pane.showViewToggle || pane.trailingStatusText !== "" || extraToolbarSlot.children.length > 0

                ChoiceChip {
                    visible: pane.showSortChips && pane.showRelevanceSort
                    text: qsTr("Best match")
                    checked: pane.sortByRelevance
                    onClicked: pane.chooseRelevanceSort()
                }
                ChoiceChip {
                    visible: pane.showSortChips
                    text: qsTr("Name")
                    checked: !pane.sortByRelevance && (pane.sortOrder === 0 || pane.sortOrder === 1)
                    onClicked: pane.chooseSort(0, 1)
                }
                ChoiceChip {
                    visible: pane.showSortChips
                    text: qsTr("Newest")
                    checked: !pane.sortByRelevance && pane.sortOrder === 2
                    onClicked: pane.chooseSort(2, 2)
                }
                ChoiceChip {
                    visible: pane.showSortChips
                    text: qsTr("Largest")
                    checked: !pane.sortByRelevance && (pane.sortOrder === 4 || pane.sortOrder === 5)
                    onClicked: pane.chooseSort(4, 5)
                }
                ChoiceChip {
                    visible: pane.showSortChips
                    text: qsTr("Oldest")
                    checked: !pane.sortByRelevance && pane.sortOrder === 3
                    onClicked: pane.chooseSort(3, 3)
                }

                Row {
                    id: extraToolbarSlot
                    spacing: Theme.space.sm
                    visible: extraToolbarSlot.children.length > 0
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.space.sm
                visible: pane.showViewToggle || pane.trailingStatusText !== ""

                AText {
                    visible: pane.trailingStatusText !== ""
                    text: pane.trailingStatusText
                    role: Theme.caption
                    color: Theme.color.textMuted
                }

                Item { Layout.fillWidth: true }

                // List / Grid view segmented pill toggle
                Rectangle {
                    id: viewToggle
                    visible: pane.showViewToggle
                    implicitWidth: toggleRow.implicitWidth + 2 * Theme.space.xxs
                    implicitHeight: Theme.size.chipHeight + 2 * Theme.space.xxs
                    radius: height / 2
                    color: Theme.color.surface1
                    border.width: 1
                    border.color: Theme.color.borderSubtle

                    Row {
                        id: toggleRow
                        anchors.centerIn: parent
                        spacing: Theme.space.xxs

                        Item {
                            id: listToggleBtn
                            width: Theme.size.controlHeight
                            height: Theme.size.chipHeight - Theme.space.xxs
                            activeFocusOnTab: true

                            Accessible.role: Accessible.RadioButton
                            Accessible.name: qsTr("List view")
                            Accessible.checkable: true
                            Accessible.checked: !pane.isGrid
                            Accessible.onPressAction: pane.setViewModeAndSync("list")

                            Keys.onReturnPressed: pane.setViewModeAndSync("list")
                            Keys.onEnterPressed: pane.setViewModeAndSync("list")
                            Keys.onSpacePressed: pane.setViewModeAndSync("list")

                            Rectangle {
                                anchors.fill: parent
                                radius: height / 2
                                color: !pane.isGrid
                                       ? Theme.color.selectedFill
                                       : (listBtnMouse.containsMouse ? Theme.color.hoverOverlay : "transparent")
                            }
                            Icon {
                                anchors.centerIn: parent
                                glyph: Theme.icon.listBullets
                                iconSize: Theme.size.iconSm
                                color: !pane.isGrid ? Theme.color.accentText : Theme.color.textSecondary
                            }
                            MouseArea {
                                id: listBtnMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                onClicked: pane.setViewModeAndSync("list")
                            }
                            FocusRing {
                                shown: listToggleBtn.activeFocus
                                controlRadius: listToggleBtn.height / 2
                            }
                        }

                        Item {
                            id: gridToggleBtn
                            width: Theme.size.controlHeight
                            height: Theme.size.chipHeight - Theme.space.xxs
                            activeFocusOnTab: true

                            Accessible.role: Accessible.RadioButton
                            Accessible.name: qsTr("Grid view")
                            Accessible.checkable: true
                            Accessible.checked: pane.isGrid
                            Accessible.onPressAction: pane.setViewModeAndSync("grid")

                            Keys.onReturnPressed: pane.setViewModeAndSync("grid")
                            Keys.onEnterPressed: pane.setViewModeAndSync("grid")
                            Keys.onSpacePressed: pane.setViewModeAndSync("grid")

                            Rectangle {
                                anchors.fill: parent
                                radius: height / 2
                                color: pane.isGrid
                                       ? Theme.color.selectedFill
                                       : (gridBtnMouse.containsMouse ? Theme.color.hoverOverlay : "transparent")
                            }
                            Icon {
                                anchors.centerIn: parent
                                glyph: Theme.icon.squaresFour
                                iconSize: Theme.size.iconSm
                                color: pane.isGrid ? Theme.color.accentText : Theme.color.textSecondary
                            }
                            MouseArea {
                                id: gridBtnMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                onClicked: pane.setViewModeAndSync("grid")
                            }
                            FocusRing {
                                shown: gridToggleBtn.activeFocus
                                controlRadius: gridToggleBtn.height / 2
                            }
                        }
                    }
                }
            }

            // Multi-selection action bar
            SelectionBar {
                Layout.fillWidth: true
                visible: pane.selection !== null && pane.selection.count > 0
                selectedCount: pane.selection ? pane.selection.count : 0
                countText: pane.selectionCountText !== ""
                           ? pane.selectionCountText
                           : String(pane.selection ? pane.selection.count : 0)
                totalSizeText: pane.selectionTotalSizeText !== ""
                               ? pane.selectionTotalSizeText
                               : (pane.selection && pane.selection.count === 1 ? pane.currentSizeText : "")
                hasOnlineOnly: pane.selectionHasOnlineOnly
                onlineOnlySizeText: pane.selectionOnlineOnlySizeText
                canOpen: pane.canOpenSelection
                openDisabledReason: pane.openDisabledReason
                canShowInFolder: pane.canShowInFolderSelection
                showInFolderDisabledReason: pane.showInFolderDisabledReason
                canCopyFiles: pane.canCopyFilesSelection
                copyFilesDisabledReason: pane.copyFilesDisabledReason
                canDelete: pane.canDeleteSelection
                deleteDisabledReason: pane.deleteDisabledReason
                onOpenRequested: pane.openCurrentRequested()
                onShowInFolderRequested: pane.showInFolderRequested()
                onCopyFilesRequested: pane.copyFilesRequested()
                onCopyPathsRequested: pane.copyPathsRequested()
                onDeleteRequested: pane.deleteRequested()
                onClearRequested: {
                    if (pane.selection)
                        pane.selection.clear()
                    pane.focusActiveView()
                }
            }

            // List / Grid surface
            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                color: pane.isGrid ? "transparent" : Theme.color.surface1
                radius: Theme.radius.panel
                border.width: pane.isGrid ? 0 : 1
                border.color: Theme.color.borderSubtle
                clip: true

                ListView {
                    id: list
                    anchors.fill: parent
                    visible: !pane.isGrid
                    model: pane.model
                    reuseItems: true
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    activeFocusOnTab: visible
                    keyNavigationEnabled: true
                    highlightMoveDuration: 0

                    section.property: pane.sectionProperty !== "" ? pane.sectionProperty : (pane.showDateSections ? "dateSection" : "")
                    section.criteria: ViewSection.FullString
                    section.delegate: Rectangle {
                        id: sectionHeader
                        required property string section
                        width: list.width
                        height: Theme.size.chipHeight + Theme.space.xxs
                        color: Theme.color.surfaceChrome

                        AText {
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.leftMargin: Theme.space.lg
                            anchors.rightMargin: Theme.space.lg
                            anchors.verticalCenter: parent.verticalCenter
                            text: pane.sectionLabel(sectionHeader.section)
                            role: Theme.caption
                            font.weight: Font.DemiBold
                            color: Theme.color.textMuted
                        }

                        Rectangle {
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            height: 1
                            color: Theme.color.rowDivider
                        }
                    }

                    Accessible.role: Accessible.List
                    Accessible.name: pane.accessibleListName

                    ScrollBar.vertical: ScrollBar {
                        id: listBar
                        contentItem: Rectangle {
                            implicitWidth: Theme.space.sm
                            radius: width / 2
                            color: Theme.color.borderStrong
                            opacity: listBar.active || listBar.hovered ? 1 : 0.6
                        }
                        background: null
                    }

                    onCurrentIndexChanged: {
                        pane.noticeText = ""
                        if (!pane.isGrid && grid.currentIndex !== list.currentIndex)
                            grid.currentIndex = list.currentIndex
                    }

                    delegate: FileRow {
                        id: rowDelegate
                        required property var model
                        width: ListView.view.width
                        highlights: pane.showHighlights && rowDelegate.model && rowDelegate.model.highlights !== undefined
                                    ? rowDelegate.model.highlights : []
                        selected: (pane.selection && rowDelegate.model && rowDelegate.model.entryId !== undefined)
                                  ? (pane.selection.revision >= 0 && pane.selection.isSelected(rowDelegate.model.entryId))
                                  : false
                        current: ListView.isCurrentItem
                        showDate: pane.showDate
                        showFocus: list.activeFocus
                        onClickedWithModifiers: modifiers => {
                            if (pane.selection) {
                                if (modifiers & Qt.ControlModifier)
                                    pane.selection.toggleRow(rowDelegate.index)
                                else if (modifiers & Qt.ShiftModifier)
                                    pane.selection.selectRangeTo(rowDelegate.index)
                                else
                                    pane.selection.selectOnly(rowDelegate.index)
                            }
                            list.currentIndex = rowDelegate.index
                            list.forceActiveFocus()
                        }
                        onContextMenuRequested: (lx, ly) => {
                            const eid = (rowDelegate.model && rowDelegate.model.entryId !== undefined)
                                        ? rowDelegate.model.entryId : 0
                            if (pane.selection && !pane.selection.isSelected(eid))
                                pane.selection.selectOnly(rowDelegate.index)
                            list.currentIndex = rowDelegate.index
                            list.forceActiveFocus()
                            const pt = rowDelegate.mapToItem(pane, lx, ly)
                            contextMenu.openAt(pane, pt.x, pt.y)
                        }
                        onDoubleClicked: {
                            list.currentIndex = rowDelegate.index
                            pane.openCurrentRequested()
                        }
                    }

                    Keys.onReturnPressed: pane.openCurrentRequested()
                    Keys.onEnterPressed: pane.openCurrentRequested()
                    Keys.onPressed: event => {
                        const rows = Math.max(1, Math.floor(height / Theme.size.fileRowHeight) - 1)
                        pane.handleViewKey(event, list, rows)
                    }
                }

                GridView {
                    id: grid
                    readonly property int ringRoom: Theme.size.focusOffset + Theme.size.focusWidth
                    readonly property int gap: Theme.space.sm
                    readonly property int usable: Math.max(Theme.size.gridCellWidth + gap,
                                                           width - leftMargin - rightMargin)
                    readonly property int columns: Math.max(1, Math.floor(usable / (Theme.size.gridCellWidth + gap)))
                    readonly property int itemHeight: Theme.size.gridThumbSize
                        + (Theme.rtl ? Theme.caption.lineHeightPersian : Theme.caption.lineHeightLatin)
                        + Theme.space.xs + (Theme.size.gridCellWidth - Theme.size.gridThumbSize)

                    anchors.fill: parent
                    visible: pane.isGrid
                    model: pane.model
                    reuseItems: true
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    activeFocusOnTab: visible
                    keyNavigationEnabled: true
                    highlightMoveDuration: 0
                    leftMargin: ringRoom
                    rightMargin: ringRoom
                    topMargin: ringRoom
                    bottomMargin: ringRoom
                    cellWidth: Math.floor(usable / columns)
                    cellHeight: itemHeight + gap

                    Accessible.role: Accessible.List
                    Accessible.name: pane.accessibleListName

                    ScrollBar.vertical: ScrollBar {
                        id: gridBar
                        contentItem: Rectangle {
                            implicitWidth: Theme.space.sm
                            radius: width / 2
                            color: Theme.color.borderStrong
                            opacity: gridBar.active || gridBar.hovered ? 1 : 0.6
                        }
                        background: null
                    }

                    onCurrentIndexChanged: {
                        pane.noticeText = ""
                        if (pane.isGrid && list.currentIndex !== grid.currentIndex)
                            list.currentIndex = grid.currentIndex
                    }

                    delegate: FileGridCell {
                        id: gridDelegate
                        required property var model
                        highlights: pane.showHighlights && gridDelegate.model && gridDelegate.model.highlights !== undefined
                                    ? gridDelegate.model.highlights : []
                        selected: (pane.selection && gridDelegate.model && gridDelegate.model.entryId !== undefined)
                                  ? (pane.selection.revision >= 0 && pane.selection.isSelected(gridDelegate.model.entryId))
                                  : false
                        current: GridView.isCurrentItem
                        showFocus: grid.activeFocus
                        onClickedWithModifiers: modifiers => {
                            if (pane.selection) {
                                if (modifiers & Qt.ControlModifier)
                                    pane.selection.toggleRow(gridDelegate.index)
                                else if (modifiers & Qt.ShiftModifier)
                                    pane.selection.selectRangeTo(gridDelegate.index)
                                else
                                    pane.selection.selectOnly(gridDelegate.index)
                            }
                            grid.currentIndex = gridDelegate.index
                            grid.forceActiveFocus()
                        }
                        onContextMenuRequested: (lx, ly) => {
                            const eid = (gridDelegate.model && gridDelegate.model.entryId !== undefined)
                                        ? gridDelegate.model.entryId : 0
                            if (pane.selection && !pane.selection.isSelected(eid))
                                pane.selection.selectOnly(gridDelegate.index)
                            grid.currentIndex = gridDelegate.index
                            grid.forceActiveFocus()
                            const pt = gridDelegate.mapToItem(pane, lx, ly)
                            contextMenu.openAt(pane, pt.x, pt.y)
                        }
                        onDoubleClicked: {
                            grid.currentIndex = gridDelegate.index
                            pane.openCurrentRequested()
                        }
                    }

                    Keys.onReturnPressed: pane.openCurrentRequested()
                    Keys.onEnterPressed: pane.openCurrentRequested()
                    Keys.onPressed: event => {
                        const rows = Math.max(1, Math.floor(height / grid.cellHeight)) * grid.columns
                        pane.handleViewKey(event, grid, rows)
                    }
                }

                // Empty state
                ColumnLayout {
                    anchors.centerIn: parent
                    width: parent.width - 2 * Theme.space.xl
                    visible: pane.emptyVisible
                    spacing: Theme.space.xs

                    AText {
                        Layout.fillWidth: true
                        text: pane.emptyTitle
                        role: Theme.subtitle
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                    }
                    AText {
                        Layout.fillWidth: true
                        visible: pane.emptySubtitle !== ""
                        text: pane.emptySubtitle
                        color: Theme.color.textSecondary
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                    }
                }
            }

            NoticeLine {
                Layout.fillWidth: true
                text: pane.noticeText
            }
        }

        // End-side PeekInspector panel
        PeekInspector {
            id: peekPanel
            Layout.fillHeight: true
            Layout.preferredWidth: Theme.size.peekPanelWidth
            visible: pane.peekOpen && pane.hasCurrent
            fileName: pane.currentName
            sizeText: pane.currentSizeText
            dateText: pane.currentDateText
            folderPath: pane.currentFolderPath
            driveLabel: pane.currentDriveLabel
            driveConnected: pane.currentDriveConnected
            onlineOnly: pane.currentOnlineOnly
            categoryKey: pane.currentCategoryKey
            thumbKey: pane.currentThumbKey
            program: pane.currentProgram
            hasSelection: pane.hasCurrent
            canDelete: pane.canDeleteSelection
            deleteDisabledReason: pane.deleteDisabledReason
            onCloseRequested: {
                pane.peekOpen = false
                pane.focusActiveView()
            }
            onOpenRequested: pane.openCurrentRequested()
            onShowInFolderRequested: pane.showInFolderRequested()
            onCopyPathRequested: pane.copyPathsRequested()
            onDeleteRequested: pane.deleteRequested()
        }
    }

    FileContextMenu {
        id: contextMenu
        canOpen: pane.canOpenSelection
        openDisabledReason: pane.openDisabledReason
        canShowInFolder: pane.canShowInFolderSelection
        showInFolderDisabledReason: pane.showInFolderDisabledReason
        canCopyFiles: pane.canCopyFilesSelection
        copyFilesDisabledReason: pane.copyFilesDisabledReason
        canDelete: pane.canDeleteSelection
        deleteDisabledReason: pane.deleteDisabledReason
        onOpenRequested: pane.openCurrentRequested()
        onShowInFolderRequested: pane.showInFolderRequested()
        onCopyFilesRequested: pane.copyFilesRequested()
        onCopyPathsRequested: pane.copyPathsRequested()
        onDeleteRequested: pane.deleteRequested()
    }
}
