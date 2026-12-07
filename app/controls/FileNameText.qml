import QtQuick
import AccioDesk.Theme

// A file name. It always has a left-to-right base direction (D38): wrapped in LRI ... PDI, and
// aligned to the start edge by hand. The inner text switches Qt's own mirroring off, so the
// alignment is the one chosen here and is not flipped a second time.
Item {
    id: root

    property string name
    property TypeRole role: Theme.body
    property color color: Theme.color.textPrimary
    // 1 elides in the middle; more lines wrap anywhere and elide at the end.
    property int maxLines: 1
    // Optional list of QPoint(start, length) in UTF-16 units for search match highlighting.
    property var highlights: []

    readonly property bool hasHighlights: highlights && highlights.length > 0

    function escapeHtml(s: string): string {
        return s.replace(/&/g, "&amp;")
                .replace(/</g, "&lt;")
                .replace(/>/g, "&gt;")
    }

    function formattedText(): string {
        const src = root.name
        if (!root.hasHighlights || src.length === 0)
            return "\u2066" + src + "\u2069"

        let out = "\u2066"
        let cursor = 0
        const len = src.length
        const accent = Theme.color.accentText
        for (let i = 0; i < root.highlights.length; ++i) {
            const pt = root.highlights[i]
            const start = Math.max(cursor, Math.min(len, pt.x))
            const end = Math.max(start, Math.min(len, pt.x + pt.y))
            if (start > cursor)
                out += root.escapeHtml(src.slice(cursor, start))
            if (end > start) {
                out += "<b><font color=\"" + accent + "\">"
                     + root.escapeHtml(src.slice(start, end))
                     + "</font></b>"
            }
            cursor = end
        }
        if (cursor < len)
            out += root.escapeHtml(src.slice(cursor))
        out += "\u2069"
        return out
    }

    implicitWidth: label.implicitWidth
    implicitHeight: label.implicitHeight

    Accessible.role: Accessible.StaticText
    Accessible.name: name

    AText {
        id: label
        anchors.fill: parent
        LayoutMirroring.enabled: false
        text: root.formattedText()
        textFormat: root.hasHighlights ? Text.StyledText : Text.PlainText
        role: root.role
        color: root.color
        wrapMode: root.maxLines > 1 ? Text.WrapAnywhere : Text.NoWrap
        maximumLineCount: root.maxLines
        elide: root.maxLines > 1 ? Text.ElideRight : Text.ElideMiddle
        horizontalAlignment: Theme.rtl ? Text.AlignRight : Text.AlignLeft
    }
}
