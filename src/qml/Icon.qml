import QtQuick
import QtQuick.Window

// A glyph from Style.icons, drawn by the icon image provider (iconprovider.h)
// once per size and colour at the screen's pixel density. Every Icon with the
// same name, size and colour shares one cached image, and images clip like any
// item: icons drawn as Shapes leaked past a scrolled panel's edge.
Item {
    id: root
    property string name
    property color color: Style.text
    property real size: 16
    readonly property var glyph: Style.icons[name] || ({})
    // The window this icon shows in, when its owner already knows it (the
    // timeline's clips): the Window attached property is then never made.
    // Each one is a watcher on the window, and an item leaving the window
    // (a clip scrolled out of view) searched all of the window's
    // connections to drop it: most of a timeline scroll step.
    property var hostWindow: undefined
    readonly property var shownIn: hostWindow !== undefined ? hostWindow : Window.window

    implicitWidth: size
    implicitHeight: size

    // The image is asked for the first time the icon shows, then kept. Most
    // icons wait hidden (rows of closed menus, unchecked marks, submenu
    // arrows, panels and dialogs not open yet). A dialog's own window counts:
    // its items stay "visible" while it is closed.
    readonly property bool showing: visible && shownIn !== null && shownIn.visible
    // Follows `showing` until it first changes, then stays true.
    property bool made: showing
    onShowingChanged: made = true

    // Base64url without padding, as iconprovider.h reads it. Done here:
    // Qt.btoa(string) is deprecated and logged a warning (written to the
    // log file) for every icon made.
    function encode(path) {
        if (!path)
            return "~"
        const digits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_"
        let out = ""
        for (let i = 0; i < path.length; i += 3) {
            const a = path.charCodeAt(i) & 255, b = i + 1 < path.length ? path.charCodeAt(i + 1) & 255 : 0
            const c = i + 2 < path.length ? path.charCodeAt(i + 2) & 255 : 0
            const n = (a << 16) | (b << 8) | c
            out += digits[(n >> 18) & 63] + digits[(n >> 12) & 63]
            if (i + 1 < path.length)
                out += digits[(n >> 6) & 63]
            if (i + 2 < path.length)
                out += digits[n & 63]
        }
        return out
    }
    // Device pixels of the screen this icon's own window is on (a floating
    // panel or dialog on another monitor has its own scale), so it is crisp
    // on Retina and on 1x screens alike. Read from the window's one screen
    // object, not the Screen attached property: that gave every icon its own
    // screen watcher, and each one leaving a window (a menu closing, with
    // three icons a row) searched all of the screen's connections to drop
    // its own, about 10 ms for one long menu.
    readonly property real density: {
        const s = shownIn ? shownIn.screen : null
        return s && s.devicePixelRatio > 0 ? s.devicePixelRatio : Ui.devicePixelRatio
    }
    readonly property int pixels: Math.max(1, Math.round(size * density))
    // The glyph's part of the id, encoded once per glyph: a hover changes
    // only the colour, which re-encoded every path string before.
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
        anchors.fill: parent
        visible: root.made && (root.glyph.f !== undefined || root.glyph.s !== undefined)
        asynchronous: false
        // Drawn at the exact device size: shown 1:1, never resampled (a
        // fractional position blurred every icon with smoothing on).
        smooth: false
        mipmap: false
        sourceSize: Qt.size(root.pixels, root.pixels)
        source: visible ? "image://icon/" + root.pixels + "/" + root.color.toString().substring(1) + "/" + root.glyphPart : ""
    }
}
