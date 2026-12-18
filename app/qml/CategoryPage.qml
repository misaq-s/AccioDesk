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

    Component.onCompleted: {
        if (page.viewKey === "image")
            browser.viewMode = "grid"
        browser.focusActiveView()
    }

    FileListModel {
        id: files
        viewKey: page.viewKey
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
                text: page.viewKey === "folder"
                      ? qsTr("%1 folders").arg(files.countText)
                      : qsTr("%1 files").arg(files.countText)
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
            model: files
            accessibleListName: info.title(page.viewKey)
            showHighlights: false
            showDate: page.width >= Theme.size.dateHideWidth
            showDateSections: files.sortOrder === FileListModel.NewestFirst
            currentFolderPath: browser.currentEntryId > 0
                               ? LibraryController.entryFolder(browser.currentEntryId)
                               : ""
            emptyTitle: page.viewKey === "folder" ? qsTr("No folders here yet.") : qsTr("No files here yet.")
            emptySubtitle: (LibraryController.scanning || LibraryController.state === LibraryController.Empty)
                           ? (LibraryController.scanning
                              ? qsTr("AccioDesk is still looking for files.")
                              : qsTr("Start from the Home page to build your library."))
                           : ""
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
