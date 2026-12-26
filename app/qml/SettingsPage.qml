pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import AccioDesk.Models
import AccioDesk.Theme
import AccioDesk.Controls

// Settings: color scheme (Jade / Warm), theme mode, interface language (F-011),
// and offline About & Open-Source Licenses information.
Item {
    id: page

    signal closeRequested()

    readonly property int margin: width < Theme.size.narrowWindowWidth ? Theme.space.pageMarginNarrow
                                                                        : Theme.space.pageMargin

    component NoticeRow: ColumnLayout {
        id: row

        required property string componentName
        required property string licenseLabel
        required property string summary
        required property string actionText
        required property string actionAccessibleName
        required property string dialogTitle
        required property string documentKey
        required property bool showDivider

        signal openRequested(string title, string key)

        Layout.fillWidth: true
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: Theme.space.md
            Layout.bottomMargin: Theme.space.md
            Layout.leftMargin: Theme.space.lg
            Layout.rightMargin: Theme.space.lg
            spacing: Theme.space.lg

            ColumnLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                spacing: Theme.space.xxs

                Flow {
                    Layout.fillWidth: true
                    spacing: Theme.space.sm

                    AText {
                        text: row.componentName
                        role: Theme.bodyStrong
                        elide: Text.ElideNone
                    }
                    AText {
                        text: row.licenseLabel
                        role: Theme.caption
                        color: Theme.color.accentText
                        elide: Text.ElideNone
                    }
                }

                AText {
                    Layout.fillWidth: true
                    text: row.summary
                    role: Theme.caption
                    color: Theme.color.textSecondary
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                }
            }

            ActionButton {
                Layout.alignment: Qt.AlignVCenter
                kind: "secondary"
                text: row.actionText
                accessibleName: row.actionAccessibleName
                onClicked: row.openRequested(row.dialogTitle, row.documentKey)
            }
        }

        Rectangle {
            visible: row.showDivider
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: Theme.color.rowDivider
        }
    }

    Shortcut {
        sequences: ["Escape", "Alt+Left"]
        enabled: page.visible && !licenseDialog.visible
        onActivated: page.closeRequested()
    }

    TapHandler {
        acceptedButtons: Qt.BackButton
        enabled: !licenseDialog.visible
        onTapped: page.closeRequested()
    }

    LicenseDialog {
        id: licenseDialog
        hostWidth: page.width
        hostHeight: page.height
    }

    Flickable {
        anchors.fill: parent
        contentWidth: width
        contentHeight: content.implicitHeight + 2 * page.margin
        clip: true
        boundsBehavior: Flickable.StopAtBounds

        ScrollBar.vertical: ScrollBar {
            id: settingsScrollBar
            policy: ScrollBar.AsNeeded
            contentItem: Rectangle {
                implicitWidth: Theme.space.xs
                radius: width / 2
                color: Theme.color.borderStrong
                opacity: settingsScrollBar.active || settingsScrollBar.hovered ? 0.9 : 0.4
            }
            background: null
        }

        ColumnLayout {
            id: content
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: page.margin
            spacing: Theme.space.xl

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
                    Layout.fillWidth: true
                    text: qsTr("Settings")
                    role: Theme.largeTitle
                    Accessible.role: Accessible.Heading
                }
            }

            Column {
                Layout.fillWidth: true
                spacing: Theme.space.sm
                AText {
                    width: parent.width
                    text: qsTr("Color scheme")
                    role: Theme.subtitle
                    Accessible.role: Accessible.Heading
                }
                Flow {
                    width: parent.width
                    spacing: Theme.space.sm
                    ChoiceChip {
                        text: qsTr("Anodized Jade")
                        checked: Preferences.colorScheme === Preferences.Jade
                        onClicked: Preferences.colorScheme = Preferences.Jade
                    }
                    ChoiceChip {
                        text: qsTr("Warm & Friendly")
                        checked: Preferences.colorScheme === Preferences.Warm
                        onClicked: Preferences.colorScheme = Preferences.Warm
                    }
                }
            }

            Column {
                Layout.fillWidth: true
                spacing: Theme.space.sm
                AText {
                    width: parent.width
                    text: qsTr("Theme")
                    role: Theme.subtitle
                    Accessible.role: Accessible.Heading
                }
                Flow {
                    width: parent.width
                    spacing: Theme.space.sm
                    ChoiceChip {
                        text: qsTr("Same as Windows")
                        checked: Preferences.themeMode === Preferences.System
                        onClicked: Preferences.themeMode = Preferences.System
                    }
                    ChoiceChip {
                        text: qsTr("Dark")
                        checked: Preferences.themeMode === Preferences.Dark
                        onClicked: Preferences.themeMode = Preferences.Dark
                    }
                    ChoiceChip {
                        text: qsTr("Light")
                        checked: Preferences.themeMode === Preferences.Light
                        onClicked: Preferences.themeMode = Preferences.Light
                    }
                }
            }

            Column {
                Layout.fillWidth: true
                spacing: Theme.space.sm
                AText {
                    width: parent.width
                    text: qsTr("Language")
                    role: Theme.subtitle
                    Accessible.role: Accessible.Heading
                }
                Flow {
                    width: parent.width
                    spacing: Theme.space.sm
                    // Language names are written in their own language and never translated.
                    ChoiceChip {
                        text: "English"
                        checked: Preferences.language === "en"
                        onClicked: Preferences.language = "en"
                    }
                    ChoiceChip {
                        text: "فارسی"
                        checked: Preferences.language === "fa"
                        onClicked: Preferences.language = "fa"
                    }
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 1
                color: Theme.color.borderSubtle
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: Theme.space.md

                AText {
                    Layout.fillWidth: true
                    text: qsTr("About")
                    role: Theme.subtitle
                    Accessible.role: Accessible.Heading
                }

                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: aboutCol.implicitHeight + 2 * Theme.space.lg
                    color: Theme.color.surface1
                    radius: Theme.radius.panel
                    border.width: 1
                    border.color: Theme.color.borderSubtle

                    ColumnLayout {
                        id: aboutCol
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: Theme.space.lg
                        spacing: Theme.space.md

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: Theme.space.lg

                            Image {
                                source: "qrc:/icons/acciodesk-64.png"
                                sourceSize: Qt.size(64, 64)
                                Layout.preferredWidth: 64
                                Layout.preferredHeight: 64
                                Layout.alignment: Qt.AlignTop
                                fillMode: Image.PreserveAspectFit
                                Accessible.ignored: true
                            }

                            ColumnLayout {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                spacing: Theme.space.xs

                                AText {
                                    Layout.fillWidth: true
                                    text: "AccioDesk"
                                    role: Theme.title
                                    Accessible.role: Accessible.Heading
                                }
                                AText {
                                    Layout.fillWidth: true
                                    text: qsTr("Version %1").arg(Qt.application.version)
                                    role: Theme.bodyStrong
                                    color: Theme.color.textSecondary
                                }
                                AText {
                                    Layout.fillWidth: true
                                    text: qsTr("Lightweight offline file manager. Runs 100% locally with no network access.")
                                    role: Theme.body
                                    color: Theme.color.textSecondary
                                    wrapMode: Text.Wrap
                                    elide: Text.ElideNone
                                }
                                AText {
                                    Layout.fillWidth: true
                                    text: qsTr("Copyright 2026 AccioDesk Contributors · Licensed under Apache License 2.0")
                                    role: Theme.caption
                                    color: Theme.color.textMuted
                                    wrapMode: Text.Wrap
                                    elide: Text.ElideNone
                                }
                            }
                        }

                        Flow {
                            Layout.fillWidth: true
                            spacing: Theme.space.sm

                            ActionButton {
                                kind: "secondary"
                                glyph: Theme.icon.fileText
                                text: qsTr("Apache-2.0 License")
                                accessibleName: qsTr("View Apache-2.0 License")
                                onClicked: licenseDialog.openDocument(qsTr("Apache License 2.0"), "apache")
                            }
                            ActionButton {
                                kind: "secondary"
                                glyph: Theme.icon.info
                                text: qsTr("Third-Party Notices")
                                accessibleName: qsTr("View Third-Party Notices")
                                onClicked: licenseDialog.openDocument(qsTr("Third-Party Notices"), "notice")
                            }
                        }
                    }
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: Theme.space.sm

                AText {
                    Layout.fillWidth: true
                    text: qsTr("Open-source licenses")
                    role: Theme.subtitle
                    Accessible.role: Accessible.Heading
                }
                AText {
                    Layout.fillWidth: true
                    text: qsTr("AccioDesk is built with open-source components. Full license texts are bundled offline.")
                    role: Theme.caption
                    color: Theme.color.textMuted
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                }

                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: noticesCol.implicitHeight
                    color: Theme.color.surface1
                    radius: Theme.radius.panel
                    border.width: 1
                    border.color: Theme.color.borderSubtle
                    clip: true

                    ColumnLayout {
                        id: noticesCol
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        spacing: 0

                        NoticeRow {
                            componentName: qsTr("Qt %1").arg(LicenseDocuments.qtVersion)
                            licenseLabel: qsTr("GNU LGPL v3 (dynamically linked)")
                            summary: qsTr("Application framework and Qt Quick UI libraries.")
                            actionText: qsTr("View notice")
                            actionAccessibleName: qsTr("View Third-Party Notices for Qt")
                            dialogTitle: qsTr("Third-Party Notices")
                            documentKey: "notice"
                            showDivider: true
                            onOpenRequested: (title, key) => licenseDialog.openDocument(title, key)
                        }
                        NoticeRow {
                            componentName: qsTr("Inter (bundled as Accio Inter)")
                            licenseLabel: qsTr("SIL Open Font License 1.1")
                            summary: qsTr("Latin interface typography by The Inter Project Authors.")
                            actionText: qsTr("View license")
                            actionAccessibleName: qsTr("View Inter font license")
                            dialogTitle: qsTr("Inter Font License (SIL OFL 1.1)")
                            documentKey: "inter"
                            showDivider: true
                            onOpenRequested: (title, key) => licenseDialog.openDocument(title, key)
                        }
                        NoticeRow {
                            componentName: qsTr("Vazirmatn")
                            licenseLabel: qsTr("SIL Open Font License 1.1")
                            summary: qsTr("Persian interface typography by The Vazirmatn Project Authors.")
                            actionText: qsTr("View license")
                            actionAccessibleName: qsTr("View Vazirmatn font license")
                            dialogTitle: qsTr("Vazirmatn Font License (SIL OFL 1.1)")
                            documentKey: "vazirmatn"
                            showDivider: true
                            onOpenRequested: (title, key) => licenseDialog.openDocument(title, key)
                        }
                        NoticeRow {
                            componentName: qsTr("Phosphor Icons")
                            licenseLabel: qsTr("MIT License")
                            summary: qsTr("Interface icon font by Phosphor Icons.")
                            actionText: qsTr("View license")
                            actionAccessibleName: qsTr("View Phosphor Icons license")
                            dialogTitle: qsTr("Phosphor Icons License (MIT)")
                            documentKey: "phosphor"
                            showDivider: true
                            onOpenRequested: (title, key) => licenseDialog.openDocument(title, key)
                        }
                        NoticeRow {
                            componentName: qsTr("SQLite")
                            licenseLabel: qsTr("Public Domain")
                            summary: qsTr("Local library index and full-text search (FTS5) via Qt SQLite driver.")
                            actionText: qsTr("View notice")
                            actionAccessibleName: qsTr("View Third-Party Notices for SQLite")
                            dialogTitle: qsTr("Third-Party Notices")
                            documentKey: "notice"
                            showDivider: true
                            onOpenRequested: (title, key) => licenseDialog.openDocument(title, key)
                        }
                        NoticeRow {
                            componentName: qsTr("xxHash")
                            licenseLabel: qsTr("BSD-2-Clause")
                            summary: qsTr("Fast non-cryptographic hash algorithm (XXH3) by Yann Collet.")
                            actionText: qsTr("View license")
                            actionAccessibleName: qsTr("View xxHash license")
                            dialogTitle: qsTr("xxHash License (BSD-2-Clause)")
                            documentKey: "xxhash"
                            showDivider: false
                            onOpenRequested: (title, key) => licenseDialog.openDocument(title, key)
                        }
                    }
                }
            }
        }
    }
}
