import QtQuick

// Icon glyphs: code points of the bundled Phosphor icon font (MIT, v2.1.2; Regular for the UI,
// Fill for the selected navigation item). Names follow Phosphor's names.
QtObject {
    readonly property string panel: "\uEC24"     // sidebar-simple (mirrored in RTL)
    readonly property string home: "\uE2C2"      // house
    readonly property string search: "\uE30C"    // magnifying-glass (never mirrored)
    readonly property string space: "\uE158"     // chart-pie
    readonly property string drives: "\uE2A0"    // hard-drives
    readonly property string settings: "\uE272"  // gear-six
    readonly property string check: "\uE182"    // check
    readonly property string files: "\uE710"     // files (All files)
    readonly property string image: "\uE2CA"     // image (Photos)
    readonly property string filmStrip: "\uE792" // film-strip (Videos)
    readonly property string musicNotes: "\uE340" // music-notes (Music)
    readonly property string fileText: "\uE23A"  // file-text (Documents)
    readonly property string fileArchive: "\uEB2A" // file-archive (Archives)
    readonly property string dotsThree: "\uE1FE" // dots-three (More)
    readonly property string file: "\uE230"      // file (generic file)
    readonly property string arrowLeft: "\uE058" // arrow-left (back; mirrored in RTL)
    readonly property string folderOpen: "\uE256" // folder-open (show in folder)
    readonly property string warning: "\uE4E0"   // warning
    readonly property string info: "\uE2CE"      // info
    readonly property string arrowsClockwise: "\uE094" // arrows-clockwise (scan again)
    readonly property string cloud: "\uE1AA"     // cloud (online-only)
    readonly property string clock: ""     // clock (Recent; never mirrored)
    readonly property string appWindow: "\uE5DA" // app-window (program)
    readonly property string folder: "\uE24A"    // folder
    readonly property string play: "\uE3D0"      // play
    readonly property string listBullets: "\uE2F2" // list-bullets
    readonly property string squaresFour: "\uE464" // squares-four
    readonly property string closeX: "\uE4F6"    // x (close)
    readonly property string plugOff: "\uEB56"   // plugs (disconnected/unplugged)
    readonly property string trash: "\uE4A6"     // trash
    readonly property string restore: "\uE038"   // arrow-counter-clockwise (restore)
    readonly property string copy: "\uE1CA"      // copy
    readonly property string checks: "\uE53A"    // checks (select duplicates)

    // Icon of a library view or file category key (never mirrored).
    function forCategory(key: string): string {
        switch (key) {
        case "all": return files
        case "folder": return folder
        case "image": return image
        case "video": return filmStrip
        case "audio": return musicNotes
        case "document": return fileText
        case "archive": return fileArchive
        case "recent": return clock
        case "other": return dotsThree
        default: return file
        }
    }
}
