pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import AccioDesk.Models
import AccioDesk.Theme
import AccioDesk.Controls

// File name search (F-025, F-035): Back button, SearchPill, type ChoiceChips with counts,
// and shared FileBrowserPane (sort chips, list/grid toggle, search highlights, PeekInspector).
Item {
    id: page

    signal closeRequested()

    readonly property int margin: width < Theme.size.narrowWindowWidth ? Theme.space.pageMarginNarrow
                                                                        : Theme.space.pageMargin
    property real pendingProgramId: 0
    readonly property bool hasQuery: results.query !== ""

    readonly property var types: [
        { key: "all", text: qsTr("All") },
        { key: "folder", text: qsTr("Folders") },
        { key: "image", text: qsTr("Photos") },
        { key: "video", text: qsTr("Videos") },
        { key: "audio", text: qsTr("Music") },
        { key: "document", text: qsTr("Documents") },
        { key: "archive", text: qsTr("Archives") },
        { key: "other", text: qsTr("Other") }
    ]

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

    function focusField() {
        searchField.focusInput()
    }

    onVisibleChanged: if (visible) page.focusField()

    /// Text to search for as soon as the page exists (start option --page search:<text>).
    property string startQuery
    onStartQueryChanged: {
        if (startQuery !== "") {
            searchField.text = startQuery
            results.query = startQuery
        }
    }

    Component.onCompleted: {
        if (startQuery !== "") {
            searchField.text = startQuery
            results.query = startQuery
        }
    }

    SearchModel {
        id: results
        sortByRelevance: true
    }

    // The count text comes from a function of the model; the extra arguments make the binding
    // run again when a new result arrives.
    function matchCount(key: string, resultCount: int, busy: bool): string {
        return resultCount >= 0 && !busy ? results.matchCountText(key) : results.matchCountText(key)
    }

    // The list argument makes the binding run again when the selection changes.
    function chipSelected(key: string, keys: var): bool {
        return keys.length >= 0 && results.isSelected(key)
    }

    Shortcut {
        sequence: "Ctrl+F"
        enabled: page.visible && !programDialog.visible
        onActivated: page.focusField()
    }
    Shortcut {
        sequence: "/"
        enabled: page.visible && !programDialog.visible && !searchField.activeFocus
        onActivated: page.focusField()
    }
    Shortcut {
        sequence: "Alt+Left"
        enabled: page.visible && !programDialog.visible
        onActivated: page.closeRequested()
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
                text: qsTr("Search")
                role: Theme.largeTitle
                Accessible.role: Accessible.Heading
            }
            SearchPill {
                id: searchField
                Layout.fillWidth: true
                editable: true
                placeholderText: qsTr("Search file and folder names")
                shortcutText: "Ctrl+F"
                onTextChanged: {
                    results.query = searchField.text
                    browser.noticeText = ""
                }
                onCleared: {
                    results.query = ""
                    browser.noticeText = ""
                }
                onDownPressed: {
                    if (results.count > 0) {
                        if (browser.currentIndex < 0)
                            browser.setCurrentIndex(0)
                        browser.focusActiveView()
                    }
                }
                onAccepted: {
                    if (results.count > 0) {
                        if (browser.currentIndex < 0)
                            browser.setCurrentIndex(0)
                        browser.focusActiveView()
                    }
                }
            }
        }

        Flow {
            Layout.fillWidth: true
            spacing: Theme.space.sm

            Repeater {
                model: page.types
                delegate: ChoiceChip {
                    id: chip
                    required property var modelData
                    text: page.hasQuery ? qsTr("%1 (%2)").arg(chip.modelData.text)
                                          .arg(page.matchCount(chip.modelData.key, results.count, results.busy))
                                        : chip.modelData.text
                    checked: page.chipSelected(chip.modelData.key, results.categoryKeys)
                    onClicked: results.toggleCategory(chip.modelData.key)
                }
            }
        }

        FileBrowserPane {
            id: browser
            Layout.fillWidth: true
            Layout.fillHeight: true
            model: results
            accessibleListName: qsTr("Search")
            showHighlights: true
            showRelevanceSort: true
            showDate: page.width >= Theme.size.dateHideWidth
            currentFolderPath: browser.currentEntryId > 0
                               ? LibraryController.entryFolder(browser.currentEntryId)
                               : ""
            trailingStatusText: !page.hasQuery ? ""
                                : (results.busy ? qsTr("Searching…")
                                                : (results.partialMatch && results.effectiveQuery !== ""
                                                   ? qsTr("Closest keyword matches for \"%1\" (%2)")
                                                         .arg(results.effectiveQuery).arg(results.countText)
                                                   : (results.partialMatch
                                                      ? qsTr("Closest keyword matches (%1)").arg(results.countText)
                                                      : (results.effectiveQuery !== ""
                                                         ? qsTr("Showing results for \"%1\" (%2)")
                                                               .arg(results.effectiveQuery).arg(results.countText)
                                                         : (results.truncated
                                                            ? qsTr("Showing the first %1 results.").arg(results.countText)
                                                            : results.countText)))))
            emptyVisible: !page.hasQuery || results.empty
            emptyTitle: page.hasQuery ? qsTr("No file or folder name contains this text.")
                                      : qsTr("Type a part of a file or folder name.")
            emptySubtitle: page.hasQuery ? qsTr("Check the spelling, or try a shorter part of the name.")
                                         : ""
            onSortOrderSelected: order => {
                results.sortOrder = order
            }
            onRelevanceSortSelected: {
                results.sortByRelevance = true
            }
            onOpenCurrentRequested: page.openCurrent()
            onShowInFolderRequested: page.showCurrentInFolder()
            onEscapeWhenPeekClosed: page.focusField()
        }
    }
}
