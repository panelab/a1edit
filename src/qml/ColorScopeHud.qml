import QtQuick
import QtQuick.Effects
import A1Edit

// Color Mode's heads-up display: while a Color Controls dial moves (or
// right after a click on one), the scope that control is read on, drawn
// over the Program picture. Each control has its graph (Waveform for
// Contrast and Exposure, Vectorscope for Temperature, Balance and
// Saturation, a Texture graph of fine detail for Texture and
// Sharpness...), picked again from the HUD's right-click menu. Waveforms
// and parades show the frame's Min and Max levels, and Reference White on
// HDR sequences; vectorscopes the hue angles. Anchored to the monitor's
// corner, freeform (drag it), or along the bottom by the tools.
// Hidden, it does nothing: the scope is made only while it shows.
Item {
    id: hud
    objectName: "colorScopeHud"
    required property Item picture
    property bool shown: false
    visible: shown && prefs.colorModeHud === true
    readonly property string key: Ui.colorHudKey
    readonly property var defaults: ({
        contrast: "waveform", pivot: "waveform", exposure: "waveform", black: "waveform", lumShift: "waveform",
        temperature: "vectorscope", tint: "vectorscope", balance: "vectorscope", saturation: "vectorscope",
        satShift: "vectorscopeHls", hueShift: "vectorscopeHls", texture: "texture", textureRadius: "texture", textureThreshold: "texture", sharpness: "texture", sharpRadius: "texture", sharpThreshold: "texture"
    })
    readonly property string graph: (prefs.colorHudGraphs || {})[key] || defaults[key] || "waveform"
    readonly property bool roundGraph: graph.startsWith("vectorscope")
    readonly property real side: prefs.colorHudSize === "small" ? 150 : prefs.colorHudSize === "large" ? 300 : 210
    width: side
    height: roundGraph ? side * 0.85 : side * 0.6
    // The picture's frame in this item's coordinates (the Loader fills the
    // view's parent).
    readonly property rect frame: Qt.rect(picture.x + picture.frameRect.x, picture.y + picture.frameRect.y, picture.frameRect.width, picture.frameRect.height)
    readonly property string space: timeline.sequenceSettings.workingColorSpace || "rec709"
    readonly property real referenceWhite: space === "rec2100pq" ? 0.58 : space === "rec2100hlg" ? 0.75 : -1

    // While dragged, the place is held here and saved once on release (two
    // prefs writes per pointer move re-ran every prefs binding in the HUD).
    property real dragX: -1
    property real dragY: -1
    x: prefs.colorHudAnchor === "free" ? frame.x + (frame.width - width) * Math.max(0, Math.min(1, dragX >= 0 ? dragX : prefs.colorHudX))
       : prefs.colorHudAnchor === "tray" ? frame.x + (frame.width - width) / 2
       : (prefs.colorHudScopeCorner || "bottomRight").endsWith("Left") ? frame.x + 12 : frame.x + frame.width - width - 12
    y: prefs.colorHudAnchor === "free" ? frame.y + (frame.height - height) * Math.max(0, Math.min(1, dragY >= 0 ? dragY : prefs.colorHudY))
       : prefs.colorHudAnchor === "tray" ? frame.y + frame.height - height - 8
       : (prefs.colorHudScopeCorner || "bottomRight").startsWith("top") ? frame.y + 12 : frame.y + frame.height - height - 12

    // Shown on each change (Ui.colorScopeStamp), and kept while a dial is
    // latched; gone a moment after.
    Timer {
        id: hideTimer
        interval: Math.max(600, prefs.colorHudSeconds * 1000)
        onTriggered: if (!Ui.colorLatched && !hudMouse.containsMouse && !graphMenu.opened) hud.shown = false; else restart()
    }
    Connections {
        target: Ui
        function onColorScopeStampChanged() { hud.shown = true; hideTimer.restart() }
    }

    Rectangle {
        anchors.fill: parent
        radius: 5
        color: Qt.rgba(0, 0, 0, prefs.colorHudOverlay)
        border.color: Qt.rgba(1, 1, 1, 0.15)
    }
    Loader {
        id: scopeLoader
        anchors.fill: parent
        anchors.margins: 4
        active: hud.visible
        // HUD Saturation: the traces' color, down to gray.
        layer.enabled: prefs.colorHudSaturation < 0.99
        layer.effect: MultiEffect { saturation: prefs.colorHudSaturation - 1 }
        sourceComponent: Scope {
            mode: hud.graph
            opacity: prefs.colorHudScopeOpacity
            overlayOpacity: prefs.colorHudScopeOpacity
            minMax: prefs.colorHudMinMax === true && !hud.roundGraph && hud.graph !== "histogram"
            hueAngles: prefs.colorHudHueAngles === true && hud.roundGraph
            referenceWhite: prefs.colorHudReferenceWhite === true && !hud.roundGraph ? hud.referenceWhite : -1
            colorspace: hud.space === "rec709" ? "rec709" : "rec2100"

            // The control's mark, where the scope plots it: a level line
            // (Pivot, Black) on waveforms and parades, a hue marker (the
            // Color Shift swatch, the Temperature, Tint or Balance push) on
            // vectorscopes. Positions come from the scope's own layout.
            Item {
                id: marks
                anchors.fill: parent
                readonly property var mark: Ui.colorHudMark || ({})
                readonly property string number: mark.number === undefined ? "" : (Math.abs(mark.number) < 10 ? mark.number.toFixed(3) : mark.number.toFixed(1))
                // Re-read whenever the scope's size or graph changes.
                readonly property real levelY: mark.kind === "level" ? (parent.width, parent.height, parent.mode, parent.levelY(mark.level)) : -1
                readonly property point edge: mark.kind === "hue" ? (parent.width, parent.height, parent.mode, parent.huePoint(mark.hue, 1)) : Qt.point(0, 0)
                readonly property point push: mark.kind === "hue" ? (parent.width, parent.height, parent.mode, parent.huePoint(mark.hue, mark.amount)) : Qt.point(0, 0)
                readonly property point center: (parent.width, parent.height, parent.mode, parent.huePoint(0, 0))
                readonly property bool showLevel: levelY >= 0
                readonly property bool showHue: mark.kind === "hue" && hud.roundGraph

                Rectangle {
                    objectName: "colorScopeHudLevel"
                    visible: marks.showLevel
                    x: 30; width: parent.width - 64
                    y: Math.round(marks.levelY); height: 1
                    color: "white"
                    opacity: 0.85
                }
                // Its label at the plot's right end, clear of the corner's
                // reading: above the line, or below it near the top.
                Text {
                    visible: marks.showLevel
                    x: parent.width - 34 - width - 3
                    y: marks.levelY - height - 1 < 12 ? marks.levelY + 2 : marks.levelY - height - 1
                    horizontalAlignment: Text.AlignRight
                    text: (marks.mark.label || "") + "  " + marks.number
                    color: "white"
                    font.pixelSize: 9
                    font.bold: true
                    font.features: { "tnum": 1 }
                    style: Text.Outline; styleColor: "black"
                }
                // A push (Temperature, Tint, Balance): a line from the middle,
                // as far as it pushes; and a marker on the rim at its hue.
                Canvas {
                    objectName: "colorScopeHudHue"
                    anchors.fill: parent
                    visible: marks.showHue
                    readonly property var key: [marks.edge.x, marks.edge.y, marks.push.x, marks.push.y, marks.mark.swatch === true, visible]
                    onKeyChanged: requestPaint()
                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.reset()
                        if (!visible)
                            return
                        const c = marks.center, e = marks.edge, p = marks.push
                        const color = Qt.hsva(((marks.mark.hue % 360) + 360) % 360 / 360, 0.7, 1, 1)
                        if (!marks.mark.swatch && marks.mark.amount > 0.001) {
                            ctx.strokeStyle = "white"
                            ctx.lineWidth = 1.5
                            ctx.beginPath(); ctx.moveTo(c.x, c.y); ctx.lineTo(p.x, p.y); ctx.stroke()
                        }
                        // A triangle at the rim, pointing in.
                        const dx = c.x - e.x, dy = c.y - e.y, l = Math.max(1e-6, Math.hypot(dx, dy))
                        const ux = dx / l, uy = dy / l, s = 7
                        ctx.fillStyle = color
                        ctx.strokeStyle = "white"
                        ctx.lineWidth = 1
                        ctx.beginPath()
                        ctx.moveTo(e.x + ux * s, e.y + uy * s)
                        ctx.lineTo(e.x - uy * s * 0.7, e.y + ux * s * 0.7)
                        ctx.lineTo(e.x + uy * s * 0.7, e.y - ux * s * 0.7)
                        ctx.closePath()
                        ctx.fill(); ctx.stroke()
                    }
                }
                Text {
                    // A swatch's shift by its marker; a push's number is the corner's.
                    visible: marks.showHue && marks.mark.swatch === true && marks.number !== ""
                    readonly property real inward: 18
                    readonly property real ux: (marks.center.x - marks.edge.x) / Math.max(1e-6, Math.hypot(marks.center.x - marks.edge.x, marks.center.y - marks.edge.y))
                    readonly property real uy: (marks.center.y - marks.edge.y) / Math.max(1e-6, Math.hypot(marks.center.x - marks.edge.x, marks.center.y - marks.edge.y))
                    x: marks.edge.x + ux * inward - width / 2
                    y: marks.edge.y + uy * inward - height / 2
                    text: marks.number
                    color: Style.accentOnDark
                    font.pixelSize: 10
                    font.bold: true
                    font.features: { "tnum": 1 }
                    style: Text.Outline; styleColor: "black"
                }
            }
        }
    }
    // The control and its number in the corner, as Premiere's HUD shows them.
    Column {
        objectName: "colorScopeHudValue"
        visible: prefs.colorHudNumbers === true && Ui.colorHudName !== ""
        x: 8; y: 6
        width: parent.width - 16
        readonly property string text: Ui.colorHud
        Text {
            width: parent.width
            text: Ui.colorHudName
            color: Qt.rgba(1, 1, 1, 0.7)
            elide: Text.ElideRight
            font.pixelSize: 9
            style: Text.Outline; styleColor: "black"
        }
        Text {
            text: Math.abs(Ui.colorHudValue) < 10 ? Ui.colorHudValue.toFixed(3) : Ui.colorHudValue.toFixed(1)
            color: Style.accentOnDark
            font.pixelSize: 13
            font.bold: true
            font.features: { "tnum": 1 }
            style: Text.Outline; styleColor: "black"
        }
    }
    // Drag it about when freeform; right-click picks the control's graph.
    MouseArea {
        id: hudMouse
        anchors.fill: parent
        hoverEnabled: true
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        MoveCursor {}
        cursorShape: prefs.colorHudAnchor === "free" ? Qt.SizeAllCursor : Qt.ArrowCursor
        property point grab
        onPressed: (e) => {
            if (e.button === Qt.RightButton) {
                graphMenu.popup()
                return
            }
            grab = Qt.point(e.x, e.y)
        }
        onPositionChanged: (e) => {
            if (!pressed || prefs.colorHudAnchor !== "free" || (pressedButtons & Qt.RightButton))
                return
            const p = mapToItem(hud.parent, e.x - grab.x, e.y - grab.y)
            hud.dragX = Math.max(0, Math.min(1, (p.x - hud.frame.x) / Math.max(1, hud.frame.width - hud.width)))
            hud.dragY = Math.max(0, Math.min(1, (p.y - hud.frame.y) / Math.max(1, hud.frame.height - hud.height)))
        }
        onReleased: {
            if (hud.dragX >= 0) {
                prefs.set("colorHudX", hud.dragX)
                prefs.set("colorHudY", hud.dragY)
            }
            hud.dragX = hud.dragY = -1
        }
        onCanceled: hud.dragX = hud.dragY = -1
    }
    function setGraph(g) {
        const map = Object.assign({}, prefs.colorHudGraphs || {})
        map[key] = g
        prefs.set("colorHudGraphs", map)
    }
    PMenu {
        id: graphMenu
        objectName: "colorScopeHudMenu"
        Repeater {
            model: [{ id: "waveform", name: qsTr("Waveform (Luma)") }, { id: "waveformRgb", name: qsTr("Waveform (RGB)") },
                    { id: "parade", name: qsTr("Parade") }, { id: "vectorscope", name: qsTr("Vectorscope YUV") },
                    { id: "vectorscopeHls", name: qsTr("Vectorscope HLS") }, { id: "histogram", name: qsTr("Histogram") },
                    { id: "texture", name: qsTr("Texture") }]
            PMenuItem {
                required property var modelData
                text: modelData.name
                checkable: true
                checked: hud.graph === modelData.id
                onTriggered: hud.setGraph(modelData.id)
            }
        }
    }
}
