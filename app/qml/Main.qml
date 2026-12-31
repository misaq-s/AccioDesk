pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import AccioDesk.Models
import AccioDesk.Theme
import AccioDesk.Controls

// Application shell: page navigation via StackLayout with optional NavPanel kept intact
// behind showNavPanel (disabled by default in the Warm Card layout).
ApplicationWindow {
    id: window

    width: 1100
    height: 700
    minimumWidth: 720
    minimumHeight: 480
    visible: true
    title: "AccioDesk"
    color: Theme.color.canvas

    // The whole UI mirrors for Persian (D37); file names keep their own direction (D38).
    LayoutMirroring.enabled: Preferences.rightToLeft
    LayoutMirroring.childrenInherit: true

    // "home" or another page key. "home:<view key>" (for example "home:image") opens that category
    // page at start; it is turned into "home" at once.
    property string currentKey: "home"
    property string startQuery
    property string openedView: ""
    readonly property bool showNavPanel: false
    // Below 960 px the panel collapses by itself (D66); the toggle then opens it over the page.
    readonly property bool narrow: width < Theme.size.navAutoCollapseWidth
    property bool openedOverPage: false
    readonly property bool panelCollapsed: narrow ? !openedOverPage : Preferences.navCollapsed
    // The page gets its new position once, not during the panel animation (style brief).
    readonly property int pageStart: showNavPanel
        ? (narrow || Preferences.navCollapsed ? Theme.size.navCollapsed : Theme.size.navExpanded)
        : 0

    onNarrowChanged: openedOverPage = false

    onClosing: close => {
        if (LibraryController.deleting || recycleBinPage.busy) {
            close.accepted = false
            closeGuardDialog.open()
        }
    }

    Connections {
        target: LibraryController
        function onDeleteStateChanged() {
            if (!LibraryController.deleting && !recycleBinPage.busy && closeGuardDialog.visible)
                closeGuardDialog.close()
        }
    }

    Connections {
        target: recycleBinPage
        function onBusyChanged() {
            if (!LibraryController.deleting && !recycleBinPage.busy && closeGuardDialog.visible)
                closeGuardDialog.close()
        }
    }

    Popup {
        id: closeGuardDialog

        parent: Overlay.overlay
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        closePolicy: Popup.CloseOnEscape
        padding: 0
        width: Theme.size.dialogWidth

        onOpened: waitButton.forceActiveFocus()

        Overlay.modal: Rectangle { color: Theme.color.scrim }

        background: Rectangle {
            color: Theme.color.surfaceRaised
            radius: Theme.radius.xl
            border.width: 1
            border.color: Theme.color.borderSubtle
        }

        contentItem: Item {
            implicitHeight: closeGuardBody.implicitHeight + 2 * Theme.space.xl
            LayoutMirroring.enabled: Theme.rtl
            LayoutMirroring.childrenInherit: true
            Accessible.role: Accessible.Dialog
            Accessible.name: closeGuardHeading.text

            Column {
                id: closeGuardBody
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: Theme.space.xl
                spacing: Theme.space.md

                AText {
                    id: closeGuardHeading
                    width: closeGuardBody.width
                    text: LibraryController.deleting
                          ? qsTr("Deletion in progress")
                          : qsTr("Recycle Bin operation in progress")
                    role: Theme.subtitle
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                    Accessible.role: Accessible.Heading
                }

                AText {
                    width: closeGuardBody.width
                    text: LibraryController.deleting
                          ? qsTr("AccioDesk is still deleting files (%1 / %2). Wait for it to finish, or cancel after the current file.")
                                .arg(LibraryController.deleteProcessed)
                                .arg(LibraryController.deleteTotal)
                          : qsTr("AccioDesk is still updating the Recycle Bin. Wait for it to finish, or cancel after the current item.")
                    textFormat: Text.PlainText
                    role: Theme.body
                    color: Theme.color.textSecondary
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                }

                Row {
                    spacing: Theme.space.sm
                    anchors.right: closeGuardBody.right

                    ActionButton {
                        kind: "secondary"
                        text: qsTr("Cancel operation")
                        onClicked: {
                            if (LibraryController.deleting)
                                LibraryController.cancelDelete()
                            if (recycleBinPage.busy)
                                recycleBinPage.cancelActiveOperation()
                            closeGuardDialog.close()
                        }
                    }

                    ActionButton {
                        id: waitButton
                        kind: "primary"
                        text: qsTr("Wait")
                        onClicked: closeGuardDialog.close()
                    }
                }
            }
        }
    }

    Component.onCompleted: {
        if (currentKey.startsWith("home:")) {
            openedView = currentKey.substring(5)
            currentKey = "home"
        } else if (currentKey.startsWith("search:")) {
            // Start option --page search:<text> (tests and screenshots).
            startQuery = currentKey.substring(7)
            currentKey = "search"
        }
    }

    function goHome() {
        window.openedView = ""
        window.currentKey = "home"
        homePage.restoreFocus()
    }

    readonly property var pages: [
        { key: "home", text: qsTr("Home"), glyph: Theme.icon.home,
          description: qsTr("Your files by type, from all drives, will appear here.") },
        { key: "search", text: qsTr("Search"), glyph: Theme.icon.search,
          description: qsTr("Search file names on all your drives.") },
        { key: "space", text: qsTr("Space"), glyph: Theme.icon.space,
          description: qsTr("See how much space each type of file uses.") },
        { key: "drives", text: qsTr("Drives and folders"), glyph: Theme.icon.drives,
          description: qsTr("Choose which drives and folders are in your library.") },
        { key: "recyclebin", text: qsTr("Recycle Bin"), glyph: Theme.icon.trash,
          description: qsTr("Restore deleted files or remove them permanently.") }
    ]
    readonly property var bottomPages: [
        { key: "settings", text: qsTr("Settings"), glyph: Theme.icon.settings, description: "" }
    ]

    Item {
        id: pageArea
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        anchors.leftMargin: window.pageStart
        anchors.right: parent.right

        StackLayout {
            anchors.fill: parent
            currentIndex: window.currentKey === "settings" ? window.pages.length
                          : window.pages.findIndex(p => p.key === window.currentKey)

            // Home shows the tiles; a tile opens its category page inside this entry.
            Item {
                id: homeHost

                HomePage {
                    id: homePage
                    anchors.fill: parent
                    visible: window.openedView === ""
                    onTileOpened: key => window.openedView = key
                    onSearchRequested: window.currentKey = "search"
                    onSpaceRequested: window.currentKey = "space"
                    onDrivesRequested: window.currentKey = "drives"
                    onRecycleBinRequested: window.currentKey = "recyclebin"
                    onSettingsRequested: window.currentKey = "settings"
                }
                Loader {
                    anchors.fill: parent
                    active: window.openedView !== ""
                    sourceComponent: CategoryPage {
                        viewKey: window.openedView
                        onCloseRequested: {
                            window.openedView = ""
                            homePage.restoreFocus()
                        }
                    }
                }
            }

            SearchPage {
                startQuery: window.startQuery
                onCloseRequested: window.goHome()
            }
            SpacePage {
                onCloseRequested: window.goHome()
            }
            DrivesPage {
                onCloseRequested: window.goHome()
            }
            RecycleBinPage {
                id: recycleBinPage
                onCloseRequested: window.goHome()
            }
            SettingsPage {
                onCloseRequested: window.goHome()
            }
        }
    }

    NavPanel {
        id: navPanel
        visible: window.showNavPanel
        enabled: window.showNavPanel
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        z: 1
        topEntries: window.pages
        bottomEntries: window.bottomPages
        currentKey: window.currentKey
        collapsed: window.panelCollapsed
        toggleText: window.panelCollapsed ? qsTr("Expand navigation") : qsTr("Collapse navigation")
        onEntryActivated: key => {
            if (key === "home")
                window.openedView = ""
            window.currentKey = key
            window.openedOverPage = false
        }
        onToggleRequested: {
            if (window.narrow)
                window.openedOverPage = !window.openedOverPage
            else
                Preferences.navCollapsed = !Preferences.navCollapsed
        }
    }
}
