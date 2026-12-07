import QtQuick

// Durations in ms (style brief "Animation and Motion"); all 0 when "reduced" is true
// (Windows animation effects are off).
QtObject {
    property bool reduced: false
    readonly property int fast: reduced ? 0 : 100
    readonly property int normal: reduced ? 0 : 160
    readonly property int panel: reduced ? 0 : 200
    readonly property int labelFade: reduced ? 0 : 80
    readonly property int view: reduced ? 0 : 140
}
