import QtQuick
Item {
    id: points
    property int clipId: 0
    property var bounds: ({})
    property var handles: []
    property real position: 0
    property var editor: null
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
        particles: [["emitterX", "emitterY"]],
        vrChroma: [["centerX", "centerY"]],
        vrGradients: [["p1X", "p1Y"], ["p2X", "p2Y"], ["p3X", "p3Y"], ["p4X", "p4Y"], ["p5X", "p5Y"]],
        puppet: Array.from({ length: 32 }, (_, k) => ["pin" + (k + 1) + "X", "pin" + (k + 1) + "Y"])
    })
    property var puppets: []
    readonly property var pickedPuppet: {
        const pick = Ui.pickedEffect
        if (!pick || pick.clipId !== clipId) return null
        return puppets.find(p => p.index === pick.index) || null
    }
    property var meshLines: []
    function refreshMesh() {
        const shown = puppets.find(p => p.showMesh)
        meshLines = shown ? timeline.puppetMesh(clipId, shown.index, Math.round(position), frameW, frameH) : []
    }
    onMeshLinesChanged: if (mesh.visible) mesh.requestPaint()
    readonly property real frameW: (bounds.w || 1) / Math.max(0.0001, (bounds.scale === undefined ? 100 : bounds.scale) / 100)
    readonly property real frameH: (bounds.h || 1) / Math.max(0.0001, (bounds.scale === undefined ? 100 : bounds.scale) / 100)
    readonly property var pointTypeList: Object.keys(pointKeys)
    property string handlesJson: "[]"
    property bool animated: false
    property var shared: null
    property var shownFx: []
    function refresh() {
        const list = []
        let keyed = false
        const c = clipId && timeline.hasEffectOf(clipId, pointTypeList) ? Ui.shareClip(clipId, Math.round(position), shared) : null
        shared = c
        const fxs = c ? (c.effects || []).filter(e => pointKeys[e.type] !== undefined) : []
        const same = fxs.length === shownFx.length && fxs.every((e, i) => e === shownFx[i])
        shownFx = fxs
        if (same) {
            if (puppets.some(p => p.showMesh) || meshLines.length > 0) refreshMesh()
            return
        }
        const puppetList = []
        for (let i = 0; i < fxs.length; ++i) {
            const fx = fxs[i]
            const keys = pointKeys[fx.type]
            if (!keys || fx.enabled === false) continue
            const params = fx.params
            const byKey = {}
            for (let j = 0; j < params.length; ++j) {
                byKey[params[j].key] = params[j].value
                if (params[j].animated) keyed = true
            }
            if (fx.type === "puppet") puppetList.push({ index: fx.index, showMesh: byKey.showMesh > 0 })
            for (let k = 0; k < keys.length; ++k) {
                if (fx.type === "lightingEffects" && !(byKey["l" + (k + 1) + "Type"] > 0)) continue
                if (fx.type === "vrGradients" && k >= byKey.points) continue
                if (fx.type === "puppet" && !(byKey["pin" + (k + 1) + "On"] > 0)) continue
                if (fx.type === "particles" && !(byKey.emitter > 0)) continue
                if (byKey[keys[k][0]] !== undefined)
                    list.push({ index: fx.index, type: fx.type, name: fx.name, xKey: keys[k][0], yKey: keys[k][1],
                                x: byKey[keys[k][0]], y: byKey[keys[k][1]],
                                emitter: byKey.emitter, w: byKey.emitterWidth, h: byKey.emitterHeight, angle: byKey.emitterAngle })
            }
        }
        animated = keyed
        if (JSON.stringify(puppetList) !== JSON.stringify(puppets)) puppets = puppetList
        if (puppets.some(p => p.showMesh) || meshLines.length > 0) refreshMesh()
        const json = JSON.stringify(list)
        if (json === handlesJson) return
        handlesJson = json
        handles = list
    }
    onClipIdChanged: refresh()
    onPositionChanged: if (animated) refresh()
    Connections { target: timeline; function onChanged() { points.refresh() } }
    Component.onCompleted: refresh()
    onHandlesChanged: if (outline.visible) outline.requestPaint()
    onWidthChanged: if (outline.visible) outline.requestPaint()
    onHeightChanged: if (outline.visible) outline.requestPaint()
    Canvas {
        id: outline
        visible: points.handles.some(h => h.type === "cornerPin" || (h.type === "particles" && h.emitter >= 2))
        width: visible ? parent.width : 1; height: visible ? parent.height : 1
        onVisibleChanged: if (visible) requestPaint()
        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            ctx.strokeStyle = "rgba(255,255,255,0.8)"
            ctx.lineWidth = 1
            for (const e of points.handles.filter(h => h.type === "particles" && h.emitter >= 2)) {
                const sx = width / points.frameW, sy = height / points.frameH
                ctx.save()
                ctx.translate(e.x * sx, e.y * sy)
                ctx.rotate((e.angle || 0) * Math.PI / 180)
                ctx.beginPath()
                if (e.emitter === 2) {
                    ctx.moveTo(-e.w / 2 * sx, 0)
                    ctx.lineTo(e.w / 2 * sx, 0)
                } else if (e.emitter === 3) {
                    ctx.rect(-e.w / 2 * sx, -e.h / 2 * sy, e.w * sx, e.h * sy)
                } else {
                    ctx.scale(Math.max(0.001, e.w / 2 * sx), Math.max(0.001, e.h / 2 * sy))
                    ctx.arc(0, 0, 1, 0, 2 * Math.PI)
                    ctx.restore()
                    ctx.save()
                }
                ctx.stroke()
                ctx.restore()
            }
            const pin = points.handles.filter(h => h.type === "cornerPin")
            if (pin.length !== 4) return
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
    Canvas {
        id: mesh; visible: points.meshLines.length > 0; width: visible ? parent.width : 1; height: visible ? parent.height : 1
        onVisibleChanged: if (visible) requestPaint()
        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            const l = points.meshLines
            if (l.length === 0) return
            const sx = width / points.frameW, sy = height / points.frameH
            ctx.strokeStyle = "rgba(255,230,80,0.55)"
            ctx.lineWidth = 1
            ctx.beginPath()
            for (let i = 0; i + 3 < l.length; i += 4) {
                ctx.moveTo(l[i] * sx, l[i + 1] * sy)
                ctx.lineTo(l[i + 2] * sx, l[i + 3] * sy)
            }
            ctx.stroke()
        }
        onWidthChanged: if (visible) requestPaint()
        onHeightChanged: if (visible) requestPaint()
    }
    MouseArea {
        objectName: "puppetPinArea"; anchors.fill: parent; enabled: points.pickedPuppet !== null; visible: enabled; cursorShape: Qt.CrossCursor
        function put(event) {
            timeline.addPuppetPin(points.clipId, points.pickedPuppet.index, event.x / Math.max(1, width) * points.frameW,
                                  event.y / Math.max(1, height) * points.frameH, Math.round(points.position))
        }
        onClicked: (event) => put(event)
        onDoubleClicked: (event) => put(event)
    }
    Repeater {
        model: points.handles.length
        Item {
            id: handle
            required property int index
            readonly property var modelData: points.handles[index] || ({ x: 0, y: 0 })
            x: modelData.x / points.frameW * points.width - 8; y: modelData.y / points.frameH * points.height - 8; width: 16; height: 16
            Rectangle { anchors.centerIn: parent; width: 12; height: 12; radius: 6; color: "transparent"; border.color: "white"; border.width: 1.5 }
            Rectangle { anchors.centerIn: parent; width: 16; height: 1; color: "white" }
            Rectangle { anchors.centerIn: parent; width: 1; height: 16; color: "white" }
            MouseArea {
                anchors.fill: parent; anchors.margins: -4; hoverEnabled: true; cursorShape: Qt.CrossCursor; preventStealing: true
                property point start
                property real startX
                property real startY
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
                    if (points.editor) points.editor.flush()
                }
                id: pointMouse
                onPressed: (event) => {
                    if (handle.modelData.type === "puppet" && (event.modifiers & Qt.AltModifier)) {
                        timeline.removePuppetPin(points.clipId, handle.modelData.index, parseInt(handle.modelData.xKey.slice(3)))
                        event.accepted = true
                        cancelled = true
                        return
                    }
                    start = mapToItem(points, event.x, event.y)
                    startX = handle.modelData.x
                    startY = handle.modelData.y
                    cancelled = false
                    Ui.scrubbing = pointMouse
                }
                onCanceled: if (Ui.scrubbing === pointMouse) Ui.scrubbing = null
                onPositionChanged: (event) => {
                    if (!pressed || cancelled || (event.modifiers & Qt.AltModifier)) return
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
                    if (!cancelled && points.editor) points.editor.flush()
                }
                PTip {
                    visible: parent.containsMouse && !parent.pressed
                    text: handle.modelData.type === "puppet" ? qsTr("Pin %1 (Alt-click to delete)").arg(handle.modelData.xKey.slice(3, -1))
                                                             : handle.modelData.name
                }
            }
        }
    }
}
