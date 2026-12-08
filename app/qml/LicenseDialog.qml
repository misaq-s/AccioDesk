pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import AccioDesk.Models
import AccioDesk.Theme
import AccioDesk.Controls

// Modal dialog displaying bundled offline license and third-party notice texts.
// Escape closes; default focus lands on Close; legal text stays LTR in all locales.
Popup {
    id: dialog

    property real hostWidth: 720
    property real hostHeight: 480
    property string documentTitle: ""
    property string documentText: ""

    function openDocument(title: string, key: string) {
        documentTitle = title
        documentText = LicenseDocuments.textFor(key)
        textFlick.contentY = 0
        open()
    }

    parent: Overlay.overlay
    anchors.centerIn: Overlay.overlay
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape
    padding: 0
    width: Math.min(720, Math.max(Theme.size.dialogWidth, hostWidth - 2 * Theme.space.xxl))
    height: Math.min(540, Math.max(320, hostHeight - 2 * Theme.space.xxl))

    onOpened: closeButton.forceActiveFocus()

    Overlay.modal: Rectangle { color: Theme.color.scrim }

    background: Rectangle {
        color: Theme.color.surfaceRaised
        radius: Theme.radius.xl
        border.width: 1
        border.color: Theme.color.borderSubtle
    }

    contentItem: Item {
        LayoutMirroring.enabled: Theme.rtl
        LayoutMirroring.childrenInherit: true
        Accessible.role: Accessible.Dialog
        Accessible.name: dialog.documentTitle

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: Theme.space.xl
            spacing: Theme.space.md

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.space.sm

                AText {
                    Layout.fillWidth: true
                    text: dialog.documentTitle
                    role: Theme.subtitle
                    Accessible.role: Accessible.Heading
                }

                ActionButton {
                    glyph: Theme.icon.closeX
                    kind: "ghost"
                    accessibleName: qsTr("Close")
                    onClicked: dialog.close()
                }
            }

            Item {
                id: scrollBox

                Layout.fillWidth: true
                Layout.fillHeight: true
                activeFocusOnTab: true
                Accessible.role: Accessible.Document
                Accessible.name: dialog.documentTitle

                function scrollBy(delta: real) {
                    const maxScroll = Math.max(0, textFlick.contentHeight - textFlick.height)
                    textFlick.contentY = Math.max(0, Math.min(maxScroll, textFlick.contentY + delta))
                }

                Keys.onUpPressed: scrollBy(-Theme.space.xl)
                Keys.onDownPressed: scrollBy(Theme.space.xl)
                Keys.onPressed: event => {
                    if (event.key === Qt.Key_PageUp) {
                        scrollBy(-textFlick.height * 0.85)
                        event.accepted = true
                    } else if (event.key === Qt.Key_PageDown) {
                        scrollBy(textFlick.height * 0.85)
                        event.accepted = true
                    } else if (event.key === Qt.Key_Home) {
                        textFlick.contentY = 0
                        event.accepted = true
                    } else if (event.key === Qt.Key_End) {
                        textFlick.contentY = Math.max(0, textFlick.contentHeight - textFlick.height)
                        event.accepted = true
                    }
                }

                Rectangle {
                    anchors.fill: parent
                    color: Theme.color.surface1
                    radius: Theme.radius.md
                    border.width: 1
                    border.color: Theme.color.borderSubtle
                    clip: true

                    Flickable {
                        id: textFlick
                        anchors.fill: parent
                        anchors.margins: Theme.space.md
                        contentWidth: width
                        contentHeight: licenseTextEdit.implicitHeight
                        clip: true
                        boundsBehavior: Flickable.StopAtBounds

                        ScrollBar.vertical: ScrollBar {
                            id: dialogScrollBar
                            policy: ScrollBar.AsNeeded
                            contentItem: Rectangle {
                                implicitWidth: Theme.space.xs
                                radius: width / 2
                                color: Theme.color.borderStrong
                                opacity: dialogScrollBar.active || dialogScrollBar.hovered ? 0.9 : 0.4
                            }
                            background: null
                        }

                        TextEdit {
                            id: licenseTextEdit
                            width: Math.max(0, textFlick.width - Theme.space.md)
                            text: dialog.documentText !== ""
                                  ? dialog.documentText
                                  : qsTr("License text is unavailable.")
                            readOnly: true
                            selectByMouse: true
                            activeFocusOnTab: false
                            wrapMode: TextEdit.Wrap
                            textFormat: TextEdit.PlainText
                            LayoutMirroring.enabled: false
                            horizontalAlignment: TextEdit.AlignLeft
                            color: Theme.color.textPrimary
                            selectionColor: Theme.color.selectedFill
                            selectedTextColor: Theme.color.textPrimary
                            font.pixelSize: Theme.caption.pixelSize
                            font.family: "Accio Inter"
                        }
                    }
                }

                FocusRing {
                    shown: scrollBox.activeFocus
                    controlRadius: Theme.radius.md
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.space.md

                AText {
                    Layout.fillWidth: true
                    text: qsTr("Bundled offline license text")
                    role: Theme.caption
                    color: Theme.color.textMuted
                }

                ActionButton {
                    id: closeButton
                    kind: "primary"
                    text: qsTr("Close")
                    onClicked: dialog.close()
                }
            }
        }
    }
}
