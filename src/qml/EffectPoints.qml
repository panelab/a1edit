import QtQuick

// Handles for effects with points on the picture: Corner Pin's corners,
// Lens Flare's center, Ramp's ends and the rest. They sit inside the
// Program Monitor's clip overlay, so they turn and scale with the clip, and
// dragging one sets (or keys) its point at the playhead, as in Premiere.
Item {
    id: points
    property int clipId: 0
    property var bounds: ({})
    property var handles: []
    property real position: 0
    // The monitor's once-a-frame editor (set, flush); without one each
    // move edits at once.
    property var editor: null

    // Keep in step with layerfx::pointKeys().
    readonly property var pointKeys: ({
        cornerPin: [["ulX", "ulY"], ["urX", "urY"], ["llX", "llY"], ["lrX", "lrY"]],
        magnify: [["centerX", "centerY"]],
        offset: [["shiftX", "shiftY"]],
        spherize: [["centerX", "centerY"]],
        twirl: [["centerX", "centerY"]],
        turbulentDisplace: [["offsetX", "offsetY"]],
        ramp: [["startX", "startY"], ["endX", "endY"]],
        fourColorGradient: [["p1X", "p1Y"], ["p2X", "p2Y"], ["p3X", "p3Y"], ["p4X", "p4Y"]],
        lensFlare: [["centerX", "centerY"]],
        lightning: [["startX", "startY"], ["endX", "endY"]],
        lightingEffects: [["l1X", "l1Y"], ["l2X", "l2Y"], ["l3X", "l3Y"], ["l4X", "l4Y"], ["l5X", "l5Y"]],
        vrChroma: [["centerX", "centerY"]],
        vrGradients: [["p1X", "p1Y"], ["p2X", "p2Y"], ["p3X", "p3Y"], ["p4X", "p4Y"], ["p5X", "p5Y"]]
    })

    // The clip's frame in sequence pixels, before Motion's scale: the
    // space effect points are in.
    readonly property real frameW: (bounds.w || 1) / Math.max(0.0001, (bounds.scale === undefined ? 100 : bounds.scale) / 100)
    readonly property real frameH: (bounds.h || 1) / Math.max(0.0001, (bounds.scale === undefined ? 100 : bounds.scale) / 100)

    // Matches the JSON of an effect that has points, so the rest (Lumetri
    // with its hundreds of values) is never parsed.
    readonly property var pointTypes: new RegExp('"type":"(' + Object.keys(pointKeys).join("|") + ')"')
    readonly property var pointTypeList: Object.keys(pointKeys)
    property string handlesJson: "[]"
    // Whether any shown point is keyframed: only then does a new playhead
    // position move a handle (each frame of playback re-read the clip).
    property bool animated: false
    function refresh() {
        const list = []
        let keyed = false
        // Runs on every edit: the clip as JSON text costs far less than
        // timeline.clip(), whose map JS converts value by value.
        // Most clips have no effect with points: then the clip isn't read
        // at all (a 64-point mask drag read and parsed it on every step).
        const parts = clipId && timeline.hasEffectOf(clipId, pointTypeList) ? timeline.clipJson(clipId, Math.round(position), pointTypeList) : []
        const fxs = []
        for (let i = 1; i < parts.length; ++i)
            if (pointTypes.test(parts[i]))
                fxs.push(JSON.parse(parts[i]))
        for (let i = 0; i < fxs.length; ++i) {
            const fx = fxs[i]
            const keys = pointKeys[fx.type]
            if (!keys || fx.enabled === false)
                continue
            const params = fx.params
            const byKey = {}
            for (let j = 0; j < params.length; ++j) {
                byKey[params[j].key] = params[j].value
                if (params[j].animated)
                    keyed = true
            }
            // Lighting Effects shows only its lights that are on; VR Color
            // Gradients only the points in use.
            for (let k = 0; k < keys.length; ++k) {
                if (fx.type === "lightingEffects" && !(byKey["l" + (k + 1) + "Type"] > 0))
                    continue
                if (fx.type === "vrGradients" && k >= byKey.points)
                    continue
                if (byKey[keys[k][0]] !== undefined)
                    list.push({ index: fx.index, type: fx.type, name: fx.name, xKey: keys[k][0], yKey: keys[k][1],
                                x: byKey[keys[k][0]], y: byKey[keys[k][1]] })
            }
        }
        animated = keyed
        // Each new list repaints the outline canvas, as big as the monitor.
        const json = JSON.stringify(list)
        if (json === handlesJson)
            return
        handlesJson = json
        handles = list
    }
    onClipIdChanged: refresh()
    onPositionChanged: if (animated) refresh()
    Connections { target: timeline; function onChanged() { points.refresh() } }
    Component.onCompleted: refresh()
    onHandlesChanged: outline.requestPaint()
    onWidthChanged: outline.requestPaint()
    onHeightChanged: outline.requestPaint()

    // Corner Pin's quad.
    Canvas {
        id: outline
        anchors.fill: parent
        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            const pin = points.handles.filter(h => h.type === "cornerPin")
            if (pin.length !== 4)
                return
            const at = (key) => pin.find(h => h.xKey === key)
            const order = [at("ulX"), at("urX"), at("lrX"), at("llX")]
            ctx.strokeStyle = "rgba(255,255,255,0.8)"
            ctx.lineWidth = 1
            ctx.beginPath()
            for (let i = 0; i < 4; ++i) {
                const x = order[i].x / points.frameW * width, y = order[i].y / points.frameH * height
                if (i === 0)
                    ctx.moveTo(x, y)
                else
                    ctx.lineTo(x, y)
            }
            ctx.closePath()
            ctx.stroke()
        }
    }

    // A count, not the list, so a drag's own edits refresh the handles
    // without rebuilding the one being dragged.
    Repeater {
        model: points.handles.length
        Item {
            id: handle
            required property int index
            readonly property var modelData: points.handles[index] || ({ x: 0, y: 0 })
            x: modelData.x / points.frameW * points.width - 8
            y: modelData.y / points.frameH * points.height - 8
            width: 16; height: 16
            // Premiere's point handle: a circle with a cross.
            Rectangle { anchors.centerIn: parent; width: 12; height: 12; radius: 6; color: "transparent"; border.color: "white"; border.width: 1.5 }
            Rectangle { anchors.centerIn: parent; width: 16; height: 1; color: "white" }
            Rectangle { anchors.centerIn: parent; width: 1; height: 16; color: "white" }
            MouseArea {
                anchors.fill: parent
                anchors.margins: -4
                hoverEnabled: true
                cursorShape: Qt.CrossCursor
                preventStealing: true
                property point start
                property real startX
                property real startY
                // Escape puts the point back (through Ui.scrubbing, as a
                // scrub); Shift keeps it on one axis.
                property bool cancelled: false
                function place(x, y) {
                    if (points.editor) {
                        points.editor.set(points.clipId, handle.modelData.index, handle.modelData.xKey, x)
                        points.editor.set(points.clipId, handle.modelData.index, handle.modelData.yKey, y)
                    } else {
                        timeline.setParam(points.clipId, handle.modelData.index, handle.modelData.xKey, x, points.position)
                        timeline.setParam(points.clipId, handle.modelData.index, handle.modelData.yKey, y, points.position)
                    }
                }
                function cancelScrub() {
                    if (Ui.scrubbing === pointMouse)
                        Ui.scrubbing = null
                    cancelled = true
                    place(startX, startY)
                    if (points.editor)
                        points.editor.flush()
                }
                id: pointMouse
                onPressed: (event) => {
                    start = mapToItem(points, event.x, event.y)
                    startX = handle.modelData.x
                    startY = handle.modelData.y
                    cancelled = false
                    Ui.scrubbing = pointMouse
                }
                onCanceled: if (Ui.scrubbing === pointMouse) Ui.scrubbing = null
                onPositionChanged: (event) => {
                    if (!pressed || cancelled)
                        return
                    const p = mapToItem(points, event.x, event.y)
                    let dx = p.x - start.x, dy = p.y - start.y
                    if (event.modifiers & Qt.ShiftModifier) {
                        if (Math.abs(dx) < Math.abs(dy)) dx = 0
                        else dy = 0
                    }
                    const x = startX + dx / Math.max(1, points.width) * points.frameW
                    const y = startY + dy / Math.max(1, points.height) * points.frameH
                    if (points.editor) {
                        points.editor.set(points.clipId, handle.modelData.index, handle.modelData.xKey, x)
                        points.editor.set(points.clipId, handle.modelData.index, handle.modelData.yKey, y)
                    } else {
                        timeline.setParam(points.clipId, handle.modelData.index, handle.modelData.xKey, x, points.position)
                        timeline.setParam(points.clipId, handle.modelData.index, handle.modelData.yKey, y, points.position)
                    }
                }
                onReleased: {
                    if (Ui.scrubbing === pointMouse)
                        Ui.scrubbing = null
                    if (!cancelled && points.editor)
                        points.editor.flush()
                }
                PTip { visible: parent.containsMouse && !parent.pressed; text: handle.modelData.name }
            }
        }
    }
}
