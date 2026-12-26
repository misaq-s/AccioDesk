pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import AccioDesk.Models
import AccioDesk.Theme
import AccioDesk.Controls

// The files of one library view (F-018) using FileBrowserPane (list/grid, sort chips, PeekInspector).
Item {
    id: page

    property string viewKey
    property bool showDuplicates: false
    onViewKeyChanged: {
        if (page.viewKey === "folder" || page.viewKey === "recent")
            page.showDuplicates = false
    }
    // Back to the tiles: button, Escape (when Peek closed), Alt+Left, mouse back button.
    signal closeRequested()

    readonly property int margin: width < Theme.size.narrowWindowWidth ? Theme.space.pageMarginNarrow
                                                                        : Theme.space.pageMargin
    property real pendingProgramId: 0

    function showOutcome(outcome: int, id: real) {
        switch (outcome) {
        case LibraryController.DriveNotConnected: {
            const folder = LibraryController.entryFolder(id)
            const drive = folder.length >= 2 && folder[1] === ":" ? folder.slice(0, 2) : folder
            browser.noticeText = qsTr("This file is on drive %1, which is not connected. Connect the drive to open the file.").arg(drive)
            break
        }
        case LibraryController.NotFound:
            browser.noticeText = qsTr("This file was not found. It may have been moved or deleted.")
            break
        case LibraryController.NoAssociation:
            browser.noticeText = qsTr("Windows has no program for this type of file.")
            break
        case LibraryController.Failed:
            browser.noticeText = qsTr("The file could not be opened.")
            break
        default:
            browser.noticeText = ""
        }
    }

    function openEntry(id: real) {
        page.showOutcome(LibraryController.openEntry(id), id)
    }

    // Asks first when the file is a program on a connected drive.
    function openCurrent() {
        if (!browser.hasCurrent)
            return
        const id = browser.currentEntryId
        if (browser.currentProgram && browser.currentDriveConnected) {
            page.pendingProgramId = id
            programDialog.fileName = browser.currentName
            programDialog.open()
        } else {
            page.openEntry(id)
        }
    }

    function showCurrentInFolder() {
        if (!browser.hasCurrent)
            return
        const id = browser.currentEntryId
        page.showOutcome(LibraryController.showEntryInFolder(id), id)
    }

    function duplicateProgressText(): string {
        if (duplicates.progressStage === 1 && duplicates.progressTotal > 0)
            return qsTr("Scanning library… %1 / %2").arg(duplicates.progressProcessedText).arg(duplicates.progressTotalText)
        if (duplicates.progressStage === 2 && duplicates.progressTotal > 0)
            return qsTr("Comparing files… %1 / %2").arg(duplicates.progressProcessedText).arg(duplicates.progressTotalText)
        if (duplicates.progressStage === 3 && duplicates.progressTotal > 0) {
            if (duplicates.progressBytesTotal > 0) {
                return qsTr("Verifying files… %1 / %2 (%3 / %4)")
                    .arg(duplicates.progressProcessedText)
                    .arg(duplicates.progressTotalText)
                    .arg(duplicates.progressBytesText)
                    .arg(duplicates.progressTotalBytesText)
            }
            return qsTr("Verifying files… %1 / %2").arg(duplicates.progressProcessedText).arg(duplicates.progressTotalText)
        }
        return qsTr("Checking for duplicates…")
    }

    Component.onCompleted: {
        if (page.viewKey === "image")
            browser.viewMode = "grid"
        browser.focusActiveView()
    }

    FileListModel {
        id: files
        viewKey: page.viewKey
    }

    DuplicatesModel {
        id: duplicates
        viewKey: page.viewKey
        active: page.showDuplicates
    }

    CategoryInfo { id: info }

    Shortcut {
        sequence: "Alt+Left"
        enabled: page.visible && !programDialog.visible
        onActivated: page.closeRequested()
    }

    Shortcut {
        sequence: "Escape"
        enabled: page.visible && !programDialog.visible
        onActivated: {
            if (browser.peekOpen) {
                browser.peekOpen = false
                browser.focusActiveView()
            } else {
                page.closeRequested()
            }
        }
    }

    TapHandler {
        acceptedButtons: Qt.BackButton
        onTapped: page.closeRequested()
    }

    ProgramDialog {
        id: programDialog
        onConfirmed: page.openEntry(page.pendingProgramId)
        onClosed: browser.focusActiveView()
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: page.margin
        spacing: Theme.space.md

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.space.md

            ActionButton {
                glyph: Theme.icon.arrowLeft
                mirroredIcon: true
                accessibleName: qsTr("Back")
                onClicked: page.closeRequested()
            }
            AText {
                text: info.title(page.viewKey)
                role: Theme.largeTitle
                Accessible.role: Accessible.Heading
            }
            AText {
                Layout.fillWidth: true
                text: page.showDuplicates
                      ? (duplicates.busy
                         ? (duplicates.count > 0
                            ? qsTr("Checking… %1 found").arg(duplicates.countText)
                            : qsTr("Checking…"))
                         : qsTr("%1 duplicate files").arg(duplicates.countText))
                      : (page.viewKey === "folder"
                         ? qsTr("%1 folders").arg(files.countText)
                         : qsTr("%1 files").arg(files.countText))
                color: Theme.color.textMuted
                Layout.alignment: Qt.AlignBaseline
            }
        }

        AText {
            Layout.fillWidth: true
            visible: page.viewKey === "recent"
            text: qsTr("Changed in the last %1 days").arg(Number(files.recentDays).toLocaleString(
                      Qt.locale(Preferences.language === "fa" ? "fa_IR" : "en_US"), "f", 0))
            color: Theme.color.textMuted
        }

        FileBrowserPane {
            id: browser
            Layout.fillWidth: true
            Layout.fillHeight: true
            model: page.showDuplicates ? duplicates : files
            accessibleListName: info.title(page.viewKey)
            showSortChips: !page.showDuplicates
            showHighlights: false
            showDate: page.width >= Theme.size.dateHideWidth
            showDateSections: !page.showDuplicates && files.sortOrder === FileListModel.NewestFirst
            sectionProperty: page.showDuplicates ? "groupKey" : ""
            trailingStatusText: !page.showDuplicates
                                ? ""
                                : (duplicates.busy
                                   ? page.duplicateProgressText()
                                   : (duplicates.groupCount > 0
                                      ? (duplicates.verifiedExact
                                         ? qsTr("%1 groups · %2 can be freed · Verified").arg(duplicates.groupCountText).arg(duplicates.wastedBytesText)
                                         : qsTr("%1 groups · %2 can be freed · Fast match").arg(duplicates.groupCountText).arg(duplicates.wastedBytesText))
                                      : ""))
            currentFolderPath: browser.currentEntryId > 0
                               ? LibraryController.entryFolder(browser.currentEntryId)
                               : ""
            emptyVisible: page.showDuplicates
                          ? (!duplicates.busy && duplicates.count === 0)
                          : (files.count === 0)
            emptyTitle: page.showDuplicates
                        ? qsTr("No duplicate files found in this category.")
                        : (page.viewKey === "folder" ? qsTr("No folders here yet.") : qsTr("No files here yet."))
            emptySubtitle: page.showDuplicates
                           ? ""
                           : ((LibraryController.scanning || LibraryController.state === LibraryController.Empty)
                              ? (LibraryController.scanning
                                 ? qsTr("AccioDesk is still looking for files.")
                                 : qsTr("Start from the Home page to build your library."))
                              : "")
            toolbarExtra: [
                ChoiceChip {
                    visible: page.viewKey !== "folder" && page.viewKey !== "recent"
                    text: qsTr("Duplicates")
                    checked: page.showDuplicates
                    onClicked: page.showDuplicates = !page.showDuplicates
                },
                ChoiceChip {
                    visible: page.showDuplicates
                    text: qsTr("Exact verify")
                    checked: duplicates.exactMode
                    onClicked: duplicates.exactMode = !duplicates.exactMode
                },
                ChoiceChip {
                    visible: page.showDuplicates && duplicates.busy
                    text: qsTr("Stop")
                    checked: false
                    onClicked: duplicates.stop()
                }
            ]
            onSortOrderSelected: order => {
                if (files.sortOrder !== order)
                    files.sortOrder = order
            }
            onOpenCurrentRequested: page.openCurrent()
            onShowInFolderRequested: page.showCurrentInFolder()
            onEscapeWhenPeekClosed: page.closeRequested()
        }
    }
}
