pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import AccioDesk.Models
import AccioDesk.Theme
import AccioDesk.Controls

// Settings: color scheme (Jade / Warm), theme mode, and interface language (F-011).
// Changes apply at once and are saved by Preferences.
Item {
    id: page

    signal closeRequested()

    readonly property int margin: width < Theme.size.narrowWindowWidth ? Theme.space.pageMarginNarrow
                                                                        : Theme.space.pageMargin

    Shortcut {
        sequences: ["Escape", "Alt+Left"]
        enabled: page.visible
        onActivated: page.closeRequested()
    }

    TapHandler {
        acceptedButtons: Qt.BackButton
        onTapped: page.closeRequested()
    }

    Column {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: page.margin
        spacing: Theme.space.xl

        RowLayout {
            width: parent.width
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
            width: parent.width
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
            width: parent.width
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
            width: parent.width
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
    }
}
