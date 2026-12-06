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
        anchors.bottomMargin: prefs.colorHudNumbers ? 18 : 4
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
        }
    }
    Text {
        objectName: "colorScopeHudValue"
        visible: prefs.colorHudNumbers === true
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 4 }
        text: Ui.colorHud
        color: "white"
        elide: Text.ElideRight
        font.pixelSize: Style.small
        font.features: { "tnum": 1 }
    }
    // Drag it about when freeform; right-click picks the control's graph.
    MouseArea {
        id: hudMouse
        anchors.fill: parent
        hoverEnabled: true
        acceptedButtons: Qt.LeftButton | Qt.RightButton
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
