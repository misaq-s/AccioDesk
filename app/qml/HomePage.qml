pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import AccioDesk.Models
import AccioDesk.Theme
import AccioDesk.Controls

// Home (Warm Card Idea 2): heading + settings + search trigger, optional first-run card,
// 8 bold rounded category tiles (4x2), status pill strip, recent files 3x2 grid,
// and responsive LibraryPulsePanel (318 px end-side when >= 960, stacked below when narrow).
Item {
    id: page

    signal tileOpened(string key)
    signal searchRequested()
    signal spaceRequested()
    signal drivesRequested()
    signal recycleBinRequested()
    signal settingsRequested()

    readonly property bool narrow: width < Theme.size.navAutoCollapseWidth
    readonly property int margin: narrow ? Theme.space.pageMarginNarrow : Theme.space.pageMargin
    property string notice: ""

    DrivesModel { id: drives }
    SpaceModel { id: space }
    RecentFilesModel { id: recentFiles }
    LibraryHomeModel { id: homeModel }
    CategoryInfo { id: info }

    function restoreFocus() {
        grid.forceActiveFocus()
    }

    function anyDriveIncluded(): bool {
        for (let i = 0; i < driveList.count; ++i) {
            const box = driveList.itemAt(i) as DriveCheckBox
            if (box && box.checked)
                return true
        }
        return false
    }

    function showOpenOutcome(outcome: int, id: real) {
        switch (outcome) {
        case LibraryController.DriveNotConnected: {
            const folder = LibraryController.entryFolder(id)
            const drive = folder.length >= 2 && folder[1] === ":" ? folder.slice(0, 2) : folder
            page.notice = qsTr("This file is on drive %1, which is not connected. Connect the drive to open the file.").arg(drive)
            break
        }
        case LibraryController.NotFound:
            page.notice = qsTr("This file was not found. It may have been moved or deleted.")
            break
        case LibraryController.NoAssociation:
            page.notice = qsTr("Windows has no program for this type of file.")
            break
        case LibraryController.Failed:
            page.notice = qsTr("The file could not be opened.")
            break
        default:
            page.notice = ""
        }
    }

    function openRecent(entryId: real) {
        if (entryId > 0)
            page.showOpenOutcome(LibraryController.openEntry(entryId), entryId)
    }

    Connections {
        target: LibraryController
        function onStateChanged() {
            page.notice = ""
        }
    }

    Shortcut {
        sequences: ["Ctrl+F", "/"]
        enabled: page.visible
        onActivated: page.searchRequested()
    }

    component TileCell: Item {
        id: cell

        required property int index
        required property string key
        required property string countText
        required property bool looking
        required property string bytesText

        width: grid.cellWidth
        height: grid.cellHeight

        Tile {
            anchors.fill: parent
            anchors.rightMargin: grid.gap
            anchors.bottomMargin: grid.gap
            title: info.title(cell.key)
            glyph: Theme.icon.forCategory(cell.key)
            cardColor: Theme.categoryColor(cell.key)
            sizeText: cell.bytesText
            countText: cell.countText
            looking: cell.looking
            lookingText: qsTr("Looking…")
            showFocus: grid.activeFocus && cell.GridView.isCurrentItem
            Accessible.name: cell.looking
                             ? qsTr("%1, looking for files").arg(title)
                             : (cell.key === "folder"
                                ? qsTr("%1, %2 folders").arg(title).arg(cell.countText)
                                : qsTr("%1, %2 files").arg(title).arg(cell.countText))
            onClicked: {
                grid.currentIndex = cell.index
                grid.forceActiveFocus()
                page.tileOpened(cell.key)
            }
        }
    }

    Component {
        id: pulsePanelComponent

        LibraryPulsePanel {
            spaceModel: space
            drivesModel: drives
            embedded: page.narrow
            onSpaceRequested: page.spaceRequested()
            onDrivesRequested: page.drivesRequested()
        }
    }

    RowLayout {
        anchors.fill: parent
        spacing: 0

        Flickable {
            id: mainScroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: width
            contentHeight: mainCol.implicitHeight + 2 * page.margin
            clip: true
            boundsBehavior: Flickable.StopAtBounds

            ScrollBar.vertical: ScrollBar {
                id: mainBar
                contentItem: Rectangle {
                    implicitWidth: Theme.space.sm
                    radius: width / 2
                    color: Theme.color.borderStrong
                    opacity: mainBar.active || mainBar.hovered ? 0.9 : 0.4
                }
                background: null
            }

            ColumnLayout {
                id: mainCol
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: page.margin
                spacing: Theme.space.md

                // Header
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.space.sm

                    AText {
                        Layout.fillWidth: true
                        text: qsTr("Your desk")
                        role: Theme.largeTitle
                        Accessible.role: Accessible.Heading
                    }
                    ActionButton {
                        kind: "secondary"
                        glyph: Theme.icon.trash
                        text: LibraryController.recycleBinCount > 0
                              ? qsTr("Recycle Bin (%1)").arg(LibraryController.recycleBinCountText)
                              : qsTr("Recycle Bin")
                        accessibleName: qsTr("Recycle Bin")
                        onClicked: page.recycleBinRequested()
                    }
                    ActionButton {
                        kind: "secondary"
                        glyph: Theme.icon.settings
                        accessibleName: qsTr("Settings")
                        onClicked: page.settingsRequested()
                    }
                    SearchPill {
                        editable: false
                        placeholderText: qsTr("Search files")
                        shortcutText: "Ctrl+F"
                        onActivated: page.searchRequested()
                    }
                }

                // First run: explain what will be scanned, then ask.
                Rectangle {
                    Layout.fillWidth: true
                    visible: LibraryController.state === LibraryController.Empty
                    implicitHeight: firstRun.implicitHeight + 2 * Theme.space.lg
                    radius: Theme.radius.panel
                    color: Theme.color.surface1
                    border.width: 1
                    border.color: Theme.color.borderSubtle

                    ColumnLayout {
                        id: firstRun
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: Theme.space.lg
                        spacing: Theme.space.sm

                        AText {
                            Layout.fillWidth: true
                            visible: LibraryController.rootNames.length > 0
                            text: qsTr("AccioDesk will look for your files here:")
                            wrapMode: Text.Wrap
                        }
                        Repeater {
                            id: driveList
                            model: drives

                            DriveCheckBox {
                                id: driveBox
                                required property int index
                                required property string rootPath
                                required property string label
                                required property bool connected
                                required property bool included

                                visible: connected
                                Layout.fillWidth: true
                                Layout.preferredHeight: visible ? implicitHeight : 0
                                // Drive and folder names stay left-to-right in both languages.
                                text: String.fromCharCode(0x2066) + rootPath + (label !== "" ? " - " + label : "")
                                      + String.fromCharCode(0x2069)
                                checked: included
                                onToggled: drives.setIncluded(index, checked)
                            }
                        }
                        AText {
                            Layout.fillWidth: true
                            visible: LibraryController.rootNames.length === 0
                            text: qsTr("No drive was found.")
                            wrapMode: Text.Wrap
                        }
                        AText {
                            Layout.fillWidth: true
                            visible: LibraryController.rootNames.length > 0
                            text: qsTr("System and program folders are skipped. AccioDesk only reads: nothing is changed, and nothing leaves this computer.")
                            role: Theme.body
                            color: Theme.color.textSecondary
                            wrapMode: Text.Wrap
                        }
                        ActionButton {
                            visible: LibraryController.rootNames.length > 0
                            kind: "primary"
                            text: qsTr("Start")
                            softDisabled: !page.anyDriveIncluded()
                            onClicked: LibraryController.startScan()
                        }
                    }
                }

                // 4x2 (responsive 1..4 columns) warm bold category tiles
                GridView {
                    id: grid

                    readonly property int ringRoom: Theme.size.focusOffset + Theme.size.focusWidth
                    readonly property int gap: Theme.space.md
                    readonly property int minTileWidth: 160
                    readonly property int usable: Math.max(minTileWidth + gap,
                                                           width - leftMargin - rightMargin)
                    readonly property int columns: Math.max(1, Math.min(4, Math.floor(usable / (minTileWidth + gap))))
                    readonly property int rows: Math.max(1, Math.ceil(Math.max(1, count) / columns))

                    Layout.fillWidth: true
                    Layout.preferredHeight: rows * cellHeight + topMargin
                    Layout.leftMargin: -ringRoom
                    Layout.rightMargin: -(ringRoom + gap)
                    leftMargin: ringRoom
                    rightMargin: ringRoom
                    topMargin: ringRoom
                    interactive: false
                    clip: false
                    boundsBehavior: Flickable.StopAtBounds
                    activeFocusOnTab: true
                    keyNavigationEnabled: true
                    focus: true
                    cellWidth: Math.floor(usable / columns)
                    cellHeight: Theme.size.tileCardHeight + gap

                    model: homeModel

                    Accessible.role: Accessible.List
                    Accessible.name: qsTr("Your desk")

                    function openCurrent() {
                        const item = grid.currentItem as TileCell
                        if (item)
                            page.tileOpened(item.key)
                    }

                    delegate: TileCell {}

                    Keys.onReturnPressed: grid.openCurrent()
                    Keys.onEnterPressed: grid.openCurrent()
                    Keys.onSpacePressed: grid.openCurrent()
                }

                // StatusPill strip below cards
                Flow {
                    Layout.fillWidth: true
                    spacing: Theme.space.sm
                    visible: LibraryController.state !== LibraryController.Empty || drives.hasUnplugged

                    StatusPill {
                        visible: drives.hasUnplugged
                        warning: true
                        clickable: true
                        glyph: Theme.icon.plugOff
                        text: qsTr("%1 (unplugged)").arg(drives.unpluggedLabel)
                        onClicked: page.drivesRequested()
                    }

                    StatusPill {
                        visible: LibraryController.state === LibraryController.Scanning
                        clickable: false
                        glyph: Theme.icon.arrowsClockwise
                        text: qsTr("Looking for files… %1 found").arg(LibraryController.foundFilesText)
                    }

                    ActionButton {
                        visible: LibraryController.state === LibraryController.Scanning
                        kind: "secondary"
                        text: qsTr("Stop")
                        onClicked: LibraryController.cancelScan()
                    }

                    StatusPill {
                        visible: LibraryController.state === LibraryController.Ready
                                 && LibraryController.unreadableFolders > 0
                        clickable: false
                        glyph: Theme.icon.warning
                        text: qsTr("%1 folders could not be read.").arg(LibraryController.unreadableFolders)
                    }

                    StatusPill {
                        visible: LibraryController.state === LibraryController.Ready
                                 && LibraryController.unreadableFolders <= 0
                        clickable: false
                        glyph: Theme.icon.arrowsClockwise
                        text: qsTr("Library is up to date")
                    }
                }

                NoticeLine {
                    Layout.fillWidth: true
                    text: page.notice
                }

                // Recent files section (3x2 grid)
                ColumnLayout {
                    Layout.fillWidth: true
                    visible: recentFiles.count > 0
                    spacing: Theme.space.sm

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.space.sm

                        AText {
                            Layout.fillWidth: true
                            text: qsTr("Recent files")
                            role: Theme.subtitle
                            Accessible.role: Accessible.Heading
                        }
                        ActionButton {
                            kind: "ghost"
                            text: qsTr("See all")
                            onClicked: page.tileOpened("recent")
                        }
                    }

                    GridLayout {
                        Layout.fillWidth: true
                        columns: mainScroll.width < 520 ? 2 : 3
                        columnSpacing: Theme.space.md
                        rowSpacing: Theme.space.md

                        Repeater {
                            model: recentFiles

                            delegate: Item {
                                id: recentItem
                                required property int index
                                required property string name
                                required property string folderName
                                required property string categoryKey
                                required property string thumbKey
                                required property bool driveConnected

                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                implicitHeight: recentCard.implicitHeight

                                RecentCard {
                                    id: recentCard
                                    anchors.fill: parent
                                    name: recentItem.name
                                    folderName: recentItem.folderName
                                    categoryKey: recentItem.categoryKey
                                    thumbKey: recentItem.thumbKey
                                    driveConnected: recentItem.driveConnected
                                    onClicked: page.openRecent(recentFiles.entryIdAt(recentItem.index))
                                }
                            }
                        }
                    }
                }

                // Stacked LibraryPulsePanel on narrow widths (< 960)
                Loader {
                    Layout.fillWidth: true
                    visible: page.narrow
                    active: page.narrow
                    sourceComponent: pulsePanelComponent
                }
            }
        }

        // End-side LibraryPulsePanel on wide widths (>= 960)
        Loader {
            Layout.fillHeight: true
            Layout.preferredWidth: Theme.size.pulsePanelWidth
            visible: !page.narrow
            active: !page.narrow
            sourceComponent: pulsePanelComponent
        }
    }
}
