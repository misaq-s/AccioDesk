import QtQuick

// Display titles for the library view keys (shared by the Home tiles and the category page).
QtObject {
    function title(key: string): string {
        switch (key) {
        case "all": return qsTr("All files")
        case "folder": return qsTr("Folders")
        case "image": return qsTr("Photos")
        case "video": return qsTr("Videos")
        case "audio": return qsTr("Music")
        case "document": return qsTr("Documents")
        case "archive": return qsTr("Archives")
        case "recent": return qsTr("Recent")
        default: return qsTr("More")
        }
    }
}
