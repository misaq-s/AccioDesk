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
        if (selectionModel)
            selectionModel.clear()
    }
    onShowDuplicatesChanged: {
        if (selectionModel)
            selectionModel.clear()
        page.awaitingDeleteVerification = false
    }
    // Back to the tiles: button, Escape (when Peek closed), Alt+Left, mouse back button.
    signal closeRequested()

    readonly property int margin: width < Theme.size.narrowWindowWidth ? Theme.space.pageMarginNarrow
                                                                        : Theme.space.pageMargin
    property real pendingProgramId: 0
    property bool ownsActiveDelete: false
    property bool awaitingDeleteVerification: false
    property bool pendingPermanent: false
    property bool deleteWasPermanent: false

    function activeIds(): var {
        return selectionModel.count > 0
            ? selectionModel.selectedIds()
            : (browser.hasCurrent ? [browser.currentEntryId] : [])
    }

    function startDeleteJob(entryIds: var, permanent: bool) {
        if (!entryIds || entryIds.length === 0) {
            deleteDialog.statusError = qsTr("No files can be deleted.")
            return
        }
        page.deleteWasPermanent = permanent
        page.ownsActiveDelete = true
        deleteDialog.statusError = ""
        if (!LibraryController.startDelete(entryIds, permanent)) {
            page.ownsActiveDelete = false
            deleteDialog.statusError = qsTr("Could not start deletion. Try again after any running scan or delete finishes.")
        }
    }

    function requestDelete() {
        const ids = page.activeIds()
        if (ids.length === 0)
            return
        const deleteInfo = LibraryController.prepareDelete(ids)
        page.awaitingDeleteVerification = false
        page.pendingPermanent = false
        deleteDialog.allowModeChoice = true
        deleteDialog.permanentMode = false
        deleteDialog.info = deleteInfo
        deleteDialog.statusError = ""
        deleteDialog.open()
    }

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

    SelectionModel {
        id: selectionModel
        sourceModel: page.showDuplicates ? duplicates : files
    }

    Connections {
        target: duplicates
        function onDeleteVerificationFinished(ok: bool, verifiedIds: var, reason: string) {
            if (!page.awaitingDeleteVerification)
                return
            page.awaitingDeleteVerification = false
            if (ok) {
                if (verifiedIds && verifiedIds.length > 0)
                    page.startDeleteJob(verifiedIds, page.pendingPermanent)
                else
                    deleteDialog.statusError = reason !== "" ? reason : qsTr("No files remained after verification.")
            } else {
                deleteDialog.statusError = reason !== "" ? reason : qsTr("Verification failed.")
            }
        }
    }

    Connections {
        target: LibraryController
        function onDeleteFinished(report: var) {
            if (!page.ownsActiveDelete)
                return
            page.ownsActiveDelete = false
            deleteDialog.close()
            if (report && report.removedCount > 0)
                selectionModel.clear()
            const succeededCount = report && report.succeededCount !== undefined ? Number(report.succeededCount) : 0
            const succeededBytesText = report && report.succeededBytesText !== undefined ? String(report.succeededBytesText) : ""
            const permanent = report && report.permanent !== undefined ? Boolean(report.permanent) : page.deleteWasPermanent
            if (succeededCount > 0) {
                browser.noticeText = permanent
                    ? qsTr("Permanently deleted %1 files (%2).").arg(succeededCount).arg(succeededBytesText)
                    : qsTr("Moved %1 files (%2) to the Recycle Bin. Space is freed when you empty the Recycle Bin.").arg(succeededCount).arg(succeededBytesText)
            }
            if (report && report.failedItems && report.failedItems.length > 0) {
                deleteResultDialog.failedItems = report.failedItems
                deleteResultDialog.succeededCount = succeededCount
                deleteResultDialog.succeededBytesText = succeededBytesText
                deleteResultDialog.cancelled = Boolean(report.cancelled)
                deleteResultDialog.open()
            }
        }
    }

    CategoryInfo { id: info }

    Shortcut {
        sequence: "Alt+Left"
        enabled: page.visible && !programDialog.visible && !deleteDialog.visible && !deleteResultDialog.visible
        onActivated: page.closeRequested()
    }

    Shortcut {
        sequence: "Escape"
        enabled: page.visible && !programDialog.visible && !deleteDialog.visible && !deleteResultDialog.visible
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

    DeleteConfirmDialog {
        id: deleteDialog
        verifying: page.showDuplicates && duplicates.verifyingForDelete
        deleting: page.ownsActiveDelete && LibraryController.deleting
        deleteProcessed: LibraryController.deleteProcessed
        deleteTotal: LibraryController.deleteTotal
        onConfirmed: (entryIds, permanent) => {
            if (!entryIds || entryIds.length === 0)
                return
            deleteDialog.statusError = ""
            if (page.showDuplicates && !duplicates.verifiedExact) {
                page.pendingPermanent = permanent
                page.awaitingDeleteVerification = true
                duplicates.verifySelectedForDelete(entryIds)
            } else {
                page.startDeleteJob(entryIds, permanent)
            }
        }
        onCancelOperationRequested: {
            if (page.awaitingDeleteVerification) {
                page.awaitingDeleteVerification = false
                duplicates.cancelDeleteVerification()
            }
            if (page.ownsActiveDelete && LibraryController.deleting)
                LibraryController.cancelDelete()
        }
        onClosed: browser.focusActiveView()
    }

    DeleteResultDialog {
        id: deleteResultDialog
        onShowInFolderRequested: entryId => page.showOutcome(LibraryController.showEntryInFolder(entryId), entryId)
        onRetryRequested: entryIds => {
            const deleteInfo = LibraryController.prepareDelete(entryIds)
            page.awaitingDeleteVerification = false
            page.pendingPermanent = false
            deleteDialog.permanentMode = false
            deleteDialog.info = deleteInfo
            deleteDialog.statusError = ""
            deleteDialog.open()
            if (deleteInfo && deleteInfo.validEntryIds && deleteInfo.validEntryIds.length > 0)
                page.startDeleteJob(deleteInfo.validEntryIds, false)
        }
        onPermanentDeleteRequested: entryIds => {
            const deleteInfo = LibraryController.prepareDelete(entryIds)
            page.awaitingDeleteVerification = false
            page.pendingPermanent = true
            deleteDialog.allowModeChoice = false
            deleteDialog.permanentMode = true
            deleteDialog.info = deleteInfo
            deleteDialog.statusError = ""
            deleteDialog.open()
        }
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
            selection: selectionModel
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
                    visible: page.showDuplicates && !duplicates.busy && duplicates.groupCount > 0
                    text: qsTr("Select duplicates")
                    checked: false
                    onClicked: {
                        const ids = duplicates.extraDuplicateIds()
                        selectionModel.selectIds(ids)
                    }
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
            onCopyFilesRequested: {
                const ok = LibraryController.copyEntryFiles(page.activeIds())
                browser.noticeText = ok ? qsTr("Copied files to clipboard.") : qsTr("Could not copy files.")
            }
            onCopyPathsRequested: {
                const ok = LibraryController.copyEntryPaths(page.activeIds())
                browser.noticeText = ok ? qsTr("Copied paths to clipboard.") : qsTr("Could not copy paths.")
            }
            onDeleteRequested: page.requestDelete()
            onEscapeWhenPeekClosed: page.closeRequested()
        }
    }
}
