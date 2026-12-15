import QtQuick
import QtQuick.Window
Item {
    id: root
    property string name
    property color color: Style.text
    property real size: 16
    readonly property var glyph: Style.icons[name] || ({})
    property var hostWindow: undefined
    readonly property var shownIn: hostWindow !== undefined ? hostWindow : Window.window
    implicitWidth: size; implicitHeight: size
    readonly property bool showing: visible && shownIn !== null && shownIn.visible
    property bool made: showing
    onShowingChanged: made = true
    function encode(path) {
        if (!path) return "~"
        const digits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_"
        let out = ""
        for (let i = 0; i < path.length; i += 3) {
            const a = path.charCodeAt(i) & 255, b = i + 1 < path.length ? path.charCodeAt(i + 1) & 255 : 0
            const c = i + 2 < path.length ? path.charCodeAt(i + 2) & 255 : 0
            const n = (a << 16) | (b << 8) | c
            out += digits[(n >> 18) & 63] + digits[(n >> 12) & 63]
            if (i + 1 < path.length) out += digits[(n >> 6) & 63]
            if (i + 2 < path.length) out += digits[n & 63]
        }
        return out
    }
    readonly property real density: {
        const s = shownIn ? shownIn.screen : null
        return s && s.devicePixelRatio > 0 ? s.devicePixelRatio : Ui.devicePixelRatio
    }
    readonly property int pixels: Math.max(1, Math.round(size * density))
    readonly property string glyphPart: {
        const memo = Style.glyphParts
        let part = memo[name]
        if (part === undefined) {
            const g = glyph
            part = (g.w || 2) + "/" + (g.c ? g.c[0] : 0) + "/" + (g.c ? g.c[1] : 0) + "/" + encode(g.f) + "/" + encode(g.s)
            memo[name] = part
        }
        return part
    }
    Image {
        anchors.fill: parent; visible: root.made && (root.glyph.f !== undefined || root.glyph.s !== undefined); asynchronous: false; smooth: false; mipmap: false
        sourceSize: Qt.size(root.pixels, root.pixels)
        source: visible ? "image://icon/" + root.pixels + "/" + root.color.toString().substring(1) + "/" + root.glyphPart : ""
    }
}
