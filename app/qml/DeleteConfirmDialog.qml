pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import AccioDesk.Theme
import AccioDesk.Controls

// Confirms moving files to the Recycle Bin or permanently deleting them (F-028, F-037).
// Modal; Escape cancels when idle; default focus is always on Cancel.
Popup {
    id: dialog

    property bool allowModeChoice: true
    property bool permanentMode: false
    property bool verifying: false
    property bool deleting: false
    property int deleteProcessed: 0
    property int deleteTotal: 0
    property var info: ({})
    property string statusError: ""

    signal confirmed(var entryIds, bool permanent)
    signal cancelOperationRequested()

    readonly property bool busy: verifying || deleting
    readonly property int validCount: info && info.validCount !== undefined ? Number(info.validCount) : 0
    readonly property var validEntryIds: info && info.validEntryIds ? info.validEntryIds : []
    readonly property string totalBytesText: info && info.totalBytesText !== undefined ? String(info.totalBytesText) : ""
    readonly property var previewItems: info && info.previewItems ? info.previewItems : []
    readonly property var previewSlice: previewItems.length > 5 ? previewItems.slice(0, 5) : previewItems
    readonly property bool hasIdenticalPairs: Boolean(info && info.hasIdenticalPairs)
    readonly property bool hasCloudFiles: Boolean(info && info.hasCloudFiles)
    readonly property bool hasNoRecycleBin: Boolean(info && info.hasNoRecycleBin)
    readonly property int skippedUnpluggedCount: info && info.skippedUnpluggedCount !== undefined ? Number(info.skippedUnpluggedCount) : 0
    readonly property int skippedFolderCount: info && info.skippedFolderCount !== undefined ? Number(info.skippedFolderCount) : 0
    readonly property int skippedMissingCount: info && info.skippedMissingCount !== undefined ? Number(info.skippedMissingCount) : 0
    readonly property bool canConfirm: !busy && validCount > 0

    function formatBidiPath(p: string): string {
        return p !== "" ? String.fromCharCode(0x2066) + p + String.fromCharCode(0x2069) : ""
    }

    function summaryText(): string {
        if (dialog.permanentMode) {
            return dialog.totalBytesText !== ""
                ? qsTr("%1 files · %2 · Permanent delete — cannot be restored")
                      .arg(dialog.validCount).arg(dialog.totalBytesText)
                : qsTr("%1 files · Permanent delete — cannot be restored")
                      .arg(dialog.validCount)
        }
        return dialog.totalBytesText !== ""
            ? qsTr("%1 files · %2 · Recycle Bin")
                  .arg(dialog.validCount).arg(dialog.totalBytesText)
            : qsTr("%1 files · Recycle Bin")
                  .arg(dialog.validCount)
    }

    function skippedSummaryText(): string {
        let parts = []
        if (dialog.skippedUnpluggedCount > 0)
            parts.push(qsTr("%1 unplugged files skipped").arg(dialog.skippedUnpluggedCount))
        if (dialog.skippedFolderCount > 0)
            parts.push(qsTr("%1 folders skipped").arg(dialog.skippedFolderCount))
        if (dialog.skippedMissingCount > 0)
            parts.push(qsTr("%1 missing files skipped").arg(dialog.skippedMissingCount))
        return parts.join(" · ")
    }

    parent: Overlay.overlay
    anchors.centerIn: Overlay.overlay
    modal: true
    focus: true
    closePolicy: dialog.busy ? Popup.NoAutoClose : Popup.CloseOnEscape
    padding: 0
    width: Math.max(Theme.size.dialogWidth, 440)

    onOpened: cancelButton.forceActiveFocus()

    Overlay.modal: Rectangle { color: Theme.color.scrim }

    background: Rectangle {
        color: Theme.color.surfaceRaised
        radius: Theme.radius.xl
        border.width: 1
        border.color: dialog.permanentMode ? Theme.color.danger : Theme.color.borderSubtle
    }

    contentItem: Item {
        implicitHeight: body.implicitHeight + 2 * Theme.space.xl
        LayoutMirroring.enabled: Theme.rtl
        LayoutMirroring.childrenInherit: true
        Accessible.role: Accessible.Dialog
        Accessible.name: heading.text

        ColumnLayout {
            id: body
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: Theme.space.xl
            spacing: Theme.space.md

            AText {
                id: heading
                Layout.fillWidth: true
                text: dialog.permanentMode
                      ? qsTr("Delete %1 files permanently?").arg(dialog.validCount)
                      : qsTr("Move %1 files to the Recycle Bin?").arg(dialog.validCount)
                role: Theme.subtitle
                color: dialog.permanentMode ? Theme.color.danger : Theme.color.textPrimary
                wrapMode: Text.Wrap
                elide: Text.ElideNone
                Accessible.role: Accessible.Heading
            }

            AText {
                Layout.fillWidth: true
                text: dialog.summaryText()
                textFormat: Text.PlainText
                role: Theme.body
                color: Theme.color.textSecondary
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }

            // Explicit delete mode selector: always defaults to Recycle Bin when opened normally.
            ColumnLayout {
                Layout.fillWidth: true
                visible: dialog.allowModeChoice
                spacing: Theme.space.xs

                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.space.sm

                    // Option 1: Move to Recycle Bin (Safe default)
                    Item {
                        id: recycleOption
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        implicitHeight: recycleOptionCol.implicitHeight + 2 * Theme.space.sm
                        activeFocusOnTab: visible && !dialog.busy
                        Accessible.role: Accessible.RadioButton
                        Accessible.name: recycleOptionTitle.text
                        Accessible.description: recycleOptionSub.text
                        Accessible.checked: !dialog.permanentMode
                        Accessible.onPressAction: if (!dialog.busy) dialog.permanentMode = false

                        Keys.onReturnPressed: if (!dialog.busy) dialog.permanentMode = false
                        Keys.onEnterPressed: if (!dialog.busy) dialog.permanentMode = false
                        Keys.onSpacePressed: if (!dialog.busy) dialog.permanentMode = false

                        Rectangle {
                            anchors.fill: parent
                            radius: Theme.radius.md
                            color: !dialog.permanentMode ? Theme.color.selectedFill : Theme.color.surface1
                            border.width: !dialog.permanentMode ? 2 : 1
                            border.color: !dialog.permanentMode
                                          ? Theme.color.accentFill
                                          : (recycleMouse.containsMouse && !dialog.busy
                                             ? Theme.color.borderStrong
                                             : Theme.color.borderSubtle)
                            opacity: dialog.busy ? 0.6 : 1.0
                        }

                        ColumnLayout {
                            id: recycleOptionCol
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.margins: Theme.space.sm
                            spacing: Theme.space.xxs

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: Theme.space.xs

                                Icon {
                                    glyph: Theme.icon.trash
                                    iconSize: Theme.size.iconSm
                                    color: !dialog.permanentMode
                                           ? Theme.color.accentText
                                           : Theme.color.textSecondary
                                }
                                AText {
                                    id: recycleOptionTitle
                                    Layout.fillWidth: true
                                    text: qsTr("Recycle Bin")
                                    role: Theme.bodyStrong
                                    color: !dialog.permanentMode
                                           ? Theme.color.textPrimary
                                           : Theme.color.textSecondary
                                    elide: Text.ElideRight
                                }
                            }
                            AText {
                                id: recycleOptionSub
                                Layout.fillWidth: true
                                text: qsTr("Recommended · Can be restored")
                                role: Theme.caption
                                color: Theme.color.textMuted
                                wrapMode: Text.Wrap
                                elide: Text.ElideNone
                            }
                        }

                        MouseArea {
                            id: recycleMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            enabled: !dialog.busy
                            onClicked: dialog.permanentMode = false
                        }

                        FocusRing {
                            shown: recycleOption.activeFocus
                            controlRadius: Theme.radius.md
                        }
                    }

                    // Option 2: Permanent Delete (Explicit opt-in danger mode)
                    Item {
                        id: permanentOption
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        implicitHeight: permanentOptionCol.implicitHeight + 2 * Theme.space.sm
                        activeFocusOnTab: visible && !dialog.busy
                        Accessible.role: Accessible.RadioButton
                        Accessible.name: permanentOptionTitle.text
                        Accessible.description: permanentOptionSub.text
                        Accessible.checked: dialog.permanentMode
                        Accessible.onPressAction: if (!dialog.busy) dialog.permanentMode = true

                        Keys.onReturnPressed: if (!dialog.busy) dialog.permanentMode = true
                        Keys.onEnterPressed: if (!dialog.busy) dialog.permanentMode = true
                        Keys.onSpacePressed: if (!dialog.busy) dialog.permanentMode = true

                        Rectangle {
                            anchors.fill: parent
                            radius: Theme.radius.md
                            color: dialog.permanentMode ? Theme.color.surface2 : Theme.color.surface1
                            border.width: dialog.permanentMode ? 2 : 1
                            border.color: dialog.permanentMode
                                          ? Theme.color.danger
                                          : (permanentMouse.containsMouse && !dialog.busy
                                             ? Theme.color.borderStrong
                                             : Theme.color.borderSubtle)
                            opacity: dialog.busy ? 0.6 : 1.0
                        }

                        ColumnLayout {
                            id: permanentOptionCol
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.margins: Theme.space.sm
                            spacing: Theme.space.xxs

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: Theme.space.xs

                                Icon {
                                    glyph: Theme.icon.warning
                                    iconSize: Theme.size.iconSm
                                    color: dialog.permanentMode
                                           ? Theme.color.danger
                                           : Theme.color.textSecondary
                                }
                                AText {
                                    id: permanentOptionTitle
                                    Layout.fillWidth: true
                                    text: qsTr("Delete permanently")
                                    role: Theme.bodyStrong
                                    color: dialog.permanentMode
                                           ? Theme.color.danger
                                           : Theme.color.textSecondary
                                    elide: Text.ElideRight
                                }
                            }
                            AText {
                                id: permanentOptionSub
                                Layout.fillWidth: true
                                text: qsTr("Cannot be restored")
                                role: Theme.caption
                                color: dialog.permanentMode
                                       ? Theme.color.danger
                                       : Theme.color.textMuted
                                wrapMode: Text.Wrap
                                elide: Text.ElideNone
                            }
                        }

                        MouseArea {
                            id: permanentMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            enabled: !dialog.busy
                            onClicked: dialog.permanentMode = true
                        }

                        FocusRing {
                            shown: permanentOption.activeFocus
                            controlRadius: Theme.radius.md
                        }
                    }
                }
            }

            // Prominent warning banner for permanent delete.
            Rectangle {
                Layout.fillWidth: true
                visible: dialog.permanentMode
                implicitHeight: Math.max(Theme.size.noticeHeight, permBannerText.implicitHeight + 2 * Theme.space.sm)
                color: Theme.color.surface1
                radius: Theme.radius.sm
                border.width: 1
                border.color: Theme.color.danger

                Rectangle {
                    width: Theme.size.indicatorWidth
                    anchors.left: parent.left
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    color: Theme.color.danger
                }

                Icon {
                    id: permBannerIcon
                    glyph: Theme.icon.warning
                    iconSize: Theme.size.iconSm
                    color: Theme.color.danger
                    anchors.left: parent.left
                    anchors.leftMargin: Theme.space.lg
                    anchors.verticalCenter: parent.verticalCenter
                }

                AText {
                    id: permBannerText
                    anchors.left: permBannerIcon.right
                    anchors.leftMargin: Theme.space.sm
                    anchors.right: parent.right
                    anchors.rightMargin: Theme.space.lg
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("These files cannot be restored after permanent deletion.")
                    role: Theme.bodyStrong
                    color: Theme.color.danger
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                }
            }

            // Preview of up to 5 files.
            Rectangle {
                Layout.fillWidth: true
                visible: dialog.previewSlice.length > 0
                implicitHeight: previewCol.implicitHeight + 2 * Theme.space.sm
                color: Theme.color.surface1
                radius: Theme.radius.md
                border.width: 1
                border.color: Theme.color.borderSubtle

                ColumnLayout {
                    id: previewCol
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: Theme.space.sm
                    spacing: Theme.space.xs

                    Repeater {
                        model: dialog.previewSlice
                        delegate: RowLayout {
                            id: previewRow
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
                                    name: previewRow.modelData && previewRow.modelData.name !== undefined
                                          ? String(previewRow.modelData.name) : ""
                                    role: Theme.bodyStrong
                                    maxLines: 1
                                }
                                AText {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    LayoutMirroring.enabled: false
                                    text: dialog.formatBidiPath(
                                              previewRow.modelData && previewRow.modelData.folderPath !== undefined
                                              ? String(previewRow.modelData.folderPath) : "")
                                    textFormat: Text.PlainText
                                    role: Theme.caption
                                    color: Theme.color.textMuted
                                    elide: Text.ElideMiddle
                                    horizontalAlignment: Theme.rtl ? Text.AlignRight : Text.AlignLeft
                                }
                            }

                            AText {
                                text: previewRow.modelData && previewRow.modelData.sizeText !== undefined
                                      ? String(previewRow.modelData.sizeText) : ""
                                role: Theme.caption
                                color: Theme.color.textSecondary
                                Layout.alignment: Qt.AlignTop
                            }
                        }
                    }

                    AText {
                        Layout.fillWidth: true
                        visible: dialog.validCount > 5
                        text: qsTr("… and %1 more").arg(dialog.validCount - 5)
                        role: Theme.caption
                        color: Theme.color.textMuted
                    }
                }
            }

            AText {
                Layout.fillWidth: true
                visible: dialog.skippedUnpluggedCount > 0
                         || dialog.skippedFolderCount > 0
                         || dialog.skippedMissingCount > 0
                text: dialog.skippedSummaryText()
                role: Theme.caption
                color: Theme.color.textMuted
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }

            NoticeLine {
                Layout.fillWidth: true
                visible: dialog.hasIdenticalPairs
                tone: Theme.color.warning
                glyph: Theme.icon.warning
                text: qsTr("Some selected files have the same name and size. Check their folders before deleting.")
            }

            NoticeLine {
                Layout.fillWidth: true
                visible: dialog.hasCloudFiles
                tone: Theme.color.warning
                glyph: Theme.icon.cloud
                text: qsTr("Synced cloud files may be deleted on your other devices too.")
            }

            NoticeLine {
                Layout.fillWidth: true
                visible: dialog.hasNoRecycleBin && !dialog.permanentMode
                tone: Theme.color.info
                glyph: Theme.icon.info
                text: qsTr("Some selected drives do not have a Recycle Bin. Switch to Delete permanently above, or review any affected files afterward.")
            }

            RowLayout {
                Layout.fillWidth: true
                visible: dialog.verifying
                spacing: Theme.space.sm

                Icon {
                    glyph: Theme.icon.arrowsClockwise
                    iconSize: Theme.size.iconSm
                    color: Theme.color.accentText
                }
                AText {
                    Layout.fillWidth: true
                    text: qsTr("Verifying duplicate files byte-for-byte before deleting…")
                    role: Theme.body
                    color: Theme.color.textSecondary
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                }
            }

            RowLayout {
                Layout.fillWidth: true
                visible: dialog.deleting
                spacing: Theme.space.sm

                Icon {
                    glyph: Theme.icon.arrowsClockwise
                    iconSize: Theme.size.iconSm
                    color: Theme.color.accentText
                }
                AText {
                    Layout.fillWidth: true
                    text: qsTr("Deleting… %1 / %2").arg(dialog.deleteProcessed).arg(dialog.deleteTotal)
                    role: Theme.body
                    color: Theme.color.textSecondary
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                }
            }

            NoticeLine {
                Layout.fillWidth: true
                visible: dialog.statusError !== ""
                tone: Theme.color.danger
                glyph: Theme.icon.warning
                text: dialog.statusError
            }

            Row {
                Layout.alignment: Qt.AlignRight
                spacing: Theme.space.sm

                // Standard primary button for Recycle Bin deletion.
                ActionButton {
                    visible: !dialog.permanentMode
                    kind: "primary"
                    text: qsTr("Move to Recycle Bin")
                    softDisabled: !dialog.canConfirm
                    disabledReason: dialog.busy
                                    ? qsTr("Please wait for the current operation to finish.")
                                    : (dialog.validCount === 0 ? qsTr("No files can be deleted.") : "")
                    onClicked: dialog.confirmed(dialog.validEntryIds, false)
                }

                // Danger-styled confirm button for permanent deletion.
                Item {
                    id: dangerConfirmButton
                    visible: dialog.permanentMode
                    implicitHeight: Theme.size.controlHeight
                    implicitWidth: dangerConfirmLabel.implicitWidth + 2 * Theme.space.lg
                    activeFocusOnTab: visible

                    Accessible.role: Accessible.Button
                    Accessible.name: dangerConfirmLabel.text
                    Accessible.onPressAction: if (dialog.canConfirm) dialog.confirmed(dialog.validEntryIds, true)

                    Keys.onReturnPressed: if (dialog.canConfirm) dialog.confirmed(dialog.validEntryIds, true)
                    Keys.onEnterPressed: if (dialog.canConfirm) dialog.confirmed(dialog.validEntryIds, true)
                    Keys.onSpacePressed: if (dialog.canConfirm) dialog.confirmed(dialog.validEntryIds, true)

                    Rectangle {
                        anchors.fill: parent
                        radius: height / 2
                        color: dialog.canConfirm ? Theme.color.dangerFill : Theme.color.surface2
                        border.width: dialog.canConfirm ? 0 : 1
                        border.color: Theme.color.borderSubtle

                        Rectangle {
                            anchors.fill: parent
                            radius: parent.radius
                            color: !dialog.canConfirm
                                   ? "transparent"
                                   : (dangerConfirmMouse.pressed ? Theme.color.pressedOverlay
                                                                   : (dangerConfirmMouse.containsMouse ? Theme.color.hoverOverlay : "transparent"))
                        }
                    }

                    AText {
                        id: dangerConfirmLabel
                        anchors.centerIn: parent
                        text: qsTr("Delete permanently")
                        role: Theme.bodyStrong
                        color: dialog.canConfirm ? Theme.color.onCard : Theme.color.textDisabled
                    }

                    MouseArea {
                        id: dangerConfirmMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        onClicked: if (dialog.canConfirm) dialog.confirmed(dialog.validEntryIds, true)
                    }

                    FocusRing {
                        shown: dangerConfirmButton.activeFocus
                        controlRadius: dangerConfirmButton.height / 2
                    }
                }

                ActionButton {
                    id: cancelButton
                    kind: "secondary"
                    text: qsTr("Cancel")
                    onClicked: {
                        if (dialog.busy)
                            dialog.cancelOperationRequested()
                        else
                            dialog.close()
                    }
                }
            }
        }
    }
}
