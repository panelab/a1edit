import QtQuick
Item {
    id: root
    required property Item picture
    property string prefix: "program"
    property real frameWidth: timeline.frameWidth
    property real frameHeight: timeline.frameHeight
    property string storeKey: "guides:" + timeline.activeSequence
    readonly property rect frame: picture.frameRect
    readonly property real frameW: Math.max(1, frameWidth)
    readonly property real frameH: Math.max(1, frameHeight)
    readonly property real s: frame.height / frameH
    readonly property real sx: frame.width / frameW
    readonly property bool rulers: prefs[prefix + "Rulers"] === true
    readonly property bool showGuides: prefs[prefix + "Guides"] === true
    readonly property bool locked: prefs[prefix + "GuidesLocked"] === true
    readonly property bool snapping: prefs[prefix + "SnapGuides"] === true
    readonly property bool grid: prefs[prefix + "Grid"] === true
    readonly property int gridDivisions: Math.max(2, Number(prefs[prefix + "GridDivisions"]) || 8)
    readonly property real gridStep: frameH / gridDivisions
    property var others: ({ v: [], h: [] })
    property var hits: []
    readonly property int rulerSize: 16
    readonly property string key: storeKey
    property var guides: []
    property var pending: null
    function refresh() {
        const saved = mediaPool.viewState(key)
        const list = []
        for (let i = 0; saved && i < (saved.length || 0); ++i) {
            const g = saved[i]
            if (g && (g.o === "h" || g.o === "v") && isFinite(g.pos)) list.push({ o: g.o, pos: Number(g.pos), color: g.color || Style.guide })
        }
        guides = list
    }
    Component.onCompleted: refresh()
    onKeyChanged: refresh()
    Connections { target: mediaPool; function onViewStateChanged(changed) { if (changed === "" || changed === root.key) root.refresh() } }
    function save(list, label, mergeKey) {
        if (!timeline.setViewStateUndoable(key, list.length > 0 ? list : null, label || qsTr("Guides"), mergeKey || "")) refresh()
    }
    function addGuide(orientation, pos, color) {
        save(guides.concat([{ o: orientation, pos: Math.round(pos * 100) / 100, color: color || Style.guide }]))
    }
    function moveGuide(index, pos) {
        const next = guides.slice()
        next[index] = Object.assign({}, next[index], { pos: Math.round(pos * 100) / 100 })
        save(next, qsTr("Move Guide"), "guide" + index)
    }
    function removeGuide(index) { save(guides.filter((g, i) => i !== index)) }
    function clearGuides() { save([]) }
    function updateGuide(index, changes) {
        const next = guides.slice()
        next[index] = Object.assign({}, next[index], changes)
        save(next)
    }
    readonly property var builtInTemplates: {
        const w = frameW, h = frameH
        const third = (o, size) => [{ o: o, f: 1 / 3 }, { o: o, f: 2 / 3 }]
        const vertical916 = Math.min(1, h * 9 / 16 / w), square = Math.min(1, h / w), fourFive = Math.min(1, h * 4 / 5 / w)
        const crop = (fraction) => [{ o: "v", f: 0.5 - fraction / 2 }, { o: "v", f: 0.5 + fraction / 2 }]
        return [
            { name: qsTr("Rule of Thirds"), builtIn: true, guides: third("h").concat(third("v")) },
            { name: qsTr("Center Cross"), builtIn: true, guides: [{ o: "h", f: 0.5 }, { o: "v", f: 0.5 }] },
            { name: qsTr("Title Safe (90%)"), builtIn: true, guides: [{ o: "h", f: 0.05 }, { o: "h", f: 0.95 }, { o: "v", f: 0.05 }, { o: "v", f: 0.95 }] },
            { name: qsTr("Action Safe (93%)"), builtIn: true, guides: [{ o: "h", f: 0.035 }, { o: "h", f: 0.965 }, { o: "v", f: 0.035 }, { o: "v", f: 0.965 }] },
            { name: qsTr("Vertical 9:16 Crop"), builtIn: true, guides: crop(vertical916) },
            { name: qsTr("Square 1:1 Crop"), builtIn: true, guides: crop(square) },
            { name: qsTr("Portrait 4:5 Crop"), builtIn: true, guides: crop(fourFive) }
        ]
    }
    readonly property var userTemplates: {
        const saved = prefs.guideTemplates
        const list = []
        for (let i = 0; saved && i < (saved.length || 0); ++i)
            if (saved[i] && saved[i].name) list.push({ name: String(saved[i].name), guides: Array.from(saved[i].guides || []) })
        return list
    }
    readonly property var templates: builtInTemplates.concat(userTemplates)
    function asFractions() { return guides.map(g => ({ o: g.o, f: g.pos / (g.o === "v" ? frameW : frameH), color: g.color })) }
    function fromFractions(list, color) {
        return Array.from(list || []).filter(g => g && (g.o === "h" || g.o === "v") && isFinite(g.f)).map(g => ({
            o: g.o, pos: Math.round(Math.max(0, Math.min(1, g.f)) * (g.o === "v" ? frameW : frameH) * 100) / 100,
            color: g.color || color || Style.guide }))
    }
    function applyTemplate(name, add) {
        const t = templates.find(t => t.name === name)
        if (!t) return false
        save((add ? guides : []).concat(fromFractions(t.guides)))
        if (!prefs[prefix + "Guides"]) prefs.set(prefix + "Guides", true)
        return true
    }
    function saveTemplate(name) {
        name = String(name || "").trim()
        if (!name || guides.length === 0) return false
        const list = userTemplates.filter(t => t.name !== name)
        list.push({ name: name, guides: asFractions() })
        prefs.set("guideTemplates", list)
        return true
    }
    function deleteTemplate(name) { prefs.set("guideTemplates", userTemplates.filter(t => t.name !== name)) }
    function exportGuides(path) {
        return prefs.writeJsonFile(path, { format: "a1edit-guides", version: 1, frameWidth: frameW, frameHeight: frameH,
                                           guides: asFractions() })
    }
    function importGuides(path) {
        const data = prefs.readJsonFile(path)
        if (!data || !data.guides) return false
        const list = fromFractions(data.guides)
        if (list.length === 0) return false
        save(list)
        if (!prefs[prefix + "Guides"]) prefs.set(prefix + "Guides", true)
        return true
    }
    function toFrameX(x) { return (x - frame.x) / sx }
    function toFrameY(y) { return (y - frame.y) / s }
    function targets(orientation) {
        const size = orientation === "v" ? frameW : frameH
        let list = [0, size / 2, size].concat(guides.filter(g => g.o === orientation).map(g => g.pos))
        list = list.concat(others[orientation] || [])
        if (grid)
            for (let t = gridStep; t < size - 0.5; t += gridStep)
                list.push(orientation === "v" ? size / 2 + Math.round((t - size / 2) / gridStep) * gridStep : t)
        return list
    }
    function collectOthers(exceptId, frame) {
        const v = [], h = []
        for (const t of timeline.tracks) {
            if (!t.video) continue
            const id = timeline.clipAt(t.index, frame)
            if (id <= 0 || id === exceptId) continue
            const b = timeline.clipBounds(id, frame, prefs.mediaScaling === "fit")
            if (!b.valid || Math.abs(b.rotation || 0) > 0.01) continue
            const box = shownBox(b)
            v.push(box.cx - box.hw, box.cx, box.cx + box.hw)
            h.push(box.cy - box.hh, box.cy, box.cy + box.hh)
        }
        others = { v: v, h: h }
    }
    function shownBox(bounds, x, y) {
        const hugs = bounds.bw !== undefined
        return { cx: frameW / 2 + (x === undefined ? bounds.x || 0 : x) + (bounds.bx || 0),
                 cy: frameH / 2 + (y === undefined ? bounds.y || 0 : y) + (bounds.by || 0),
                 hw: ((hugs ? bounds.bw : bounds.w) || 0) / 2, hh: ((hugs ? bounds.bh : bounds.h) || 0) / 2 }
    }
    function endMotion() {
        others = { v: [], h: [] }
        hits = []
    }
    function snapValue(orientation, value) {
        if (!snapping) return value
        let best = value, distance = 6 / Math.max(0.0001, s)
        for (const t of targets(orientation))
            if (Math.abs(t - value) < distance) {
                distance = Math.abs(t - value)
                best = t
            }
        return best
    }
    function snapMotion(bounds, x, y, free, graphic) {
        const on = (snapping || (graphic === true && prefs.programSnapGraphics !== false)) && !free
        const snapAxis = (orientation, offset, center, half) => {
            const c = center + offset
            let shift = 0, distance = (on ? 6 : 0.5) / Math.max(0.0001, s)
            for (const t of targets(orientation))
                for (const edge of [c - half, c, c + half])
                    if (Math.abs(t - edge) < distance) {
                        distance = Math.abs(t - edge)
                        shift = t - edge
                    }
            return on ? offset + shift : offset
        }
        const box = shownBox(bounds, 0, 0)
        const out = Qt.point(snapAxis("v", x, box.cx, box.hw), snapAxis("h", y, box.cy, box.hh))
        const lines = []
        const mark = (orientation, values) => {
            for (const t of targets(orientation))
                if (values.some(v => Math.abs(v - t) < 0.5) && !lines.some(l => l.o === orientation && Math.abs(l.pos - t) < 0.5))
                    lines.push({ o: orientation, pos: t })
        }
        const cx = box.cx + out.x, cy = box.cy + out.y, hw = box.hw, hh = box.hh
        mark("v", [cx - hw, cx, cx + hw])
        mark("h", [cy - hh, cy, cy + hh])
        const same = lines.length === hits.length && lines.every((l, i) => l.o === hits[i].o && Math.abs(l.pos - hits[i].pos) < 0.5)
        if (!same) hits = lines
        return out
    }
    Repeater {
        model: root.showGuides ? root.guides : []
        Item {
            id: guide
            required property var modelData
            required property int index
            readonly property bool vertical: modelData.o === "v"
            x: vertical ? root.frame.x + modelData.pos * root.sx - 6 : 0; y: vertical ? 0 : root.frame.y + modelData.pos * root.s - 6
            width: vertical ? 13 : root.width; height: vertical ? root.height : 13; z: 2
            Rectangle {
                anchors.centerIn: parent; width: guide.vertical ? 1 : parent.width; height: guide.vertical ? parent.height : 1
                color: guide.modelData.color || Style.guide; opacity: guideMouse.containsMouse || guideMouse.pressed ? 1 : 0.8
            }
            MouseArea {
                id: guideMouse; anchors.fill: parent; enabled: !root.locked; hoverEnabled: true; preventStealing: true
                cursorShape: guide.vertical ? Qt.SplitHCursor : Qt.SplitVCursor
                onPositionChanged: (event) => {
                    if (!pressed) return
                    const p = mapToItem(root, event.x, event.y)
                    const value = guide.vertical ? root.toFrameX(p.x) : root.toFrameY(p.y)
                    root.pending = { o: guide.modelData.o, pos: root.snapValue(guide.modelData.o, value), color: guide.modelData.color, index: guide.index }
                }
                onCanceled: root.pending = null
                onReleased: (event) => {
                    const p = mapToItem(root, event.x, event.y)
                    const moved = root.pending
                    root.pending = null
                    if (!moved) return
                    const off = guide.vertical ? p.x < root.frame.x || p.x > root.frame.x + root.frame.width || (root.rulers && p.x < root.rulerSize)
                                               : p.y < root.frame.y || p.y > root.frame.y + root.frame.height || (root.rulers && p.y < root.rulerSize)
                    if (off)
                        root.removeGuide(guide.index)
                    else
                        root.moveGuide(guide.index, moved.pos)
                }
                onDoubleClicked: Ui.addGuideRequested()
            }
        }
    }
    Canvas {
        id: gridCanvas; visible: root.grid; x: root.frame.x; y: root.frame.y; width: visible ? root.frame.width : 1; height: visible ? root.frame.height : 1; z: 1
        property real step: root.gridStep
        onStepChanged: requestPaint()
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
        onVisibleChanged: if (visible) requestPaint()
        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            ctx.lineWidth = 1
            const sy = height / root.frameH, sx = width / root.frameW
            for (let t = root.gridStep; t < root.frameH - 0.5; t += root.gridStep) {
                const y = Math.round(t * sy) + 0.5
                ctx.strokeStyle = Math.abs(t - root.frameH / 2) < 0.5 ? "rgba(255,255,255,0.42)" : "rgba(255,255,255,0.2)"
                ctx.beginPath(); ctx.moveTo(0, y); ctx.lineTo(width, y); ctx.stroke()
            }
            const half = root.frameW / 2
            for (let k = -Math.floor(half / root.gridStep); k <= Math.floor(half / root.gridStep); ++k) {
                const t = half + k * root.gridStep
                if (t <= 0.5 || t >= root.frameW - 0.5) continue
                const x = Math.round(t * sx) + 0.5
                ctx.strokeStyle = k === 0 ? "rgba(255,255,255,0.42)" : "rgba(255,255,255,0.2)"
                ctx.beginPath(); ctx.moveTo(x, 0); ctx.lineTo(x, height); ctx.stroke()
            }
        }
    }
    Repeater {
        model: root.hits
        Rectangle {
            required property var modelData
            readonly property bool vertical: modelData.o === "v"
            x: vertical ? Math.round(root.frame.x + modelData.pos * root.sx) : 0; y: vertical ? 0 : Math.round(root.frame.y + modelData.pos * root.s)
            width: vertical ? 1 : root.width; height: vertical ? root.height : 1; color: Style.guideAlign; z: 5
        }
    }
    Rectangle {
        visible: root.pending !== null; z: 3
        readonly property bool vertical: root.pending !== null && root.pending.o === "v"
        x: vertical ? root.frame.x + root.pending.pos * root.sx : 0; y: vertical || root.pending === null ? 0 : root.frame.y + root.pending.pos * root.s
        width: vertical ? 1 : root.width; height: vertical ? root.height : 1; color: root.pending && root.pending.color ? root.pending.color : Style.guide
        Rectangle {
            x: parent.vertical ? 4 : 24; y: parent.vertical ? 24 : 4; width: posLabel.implicitWidth + 8; height: posLabel.implicitHeight + 4; color: Style.labelBack
            Text {
                id: posLabel; anchors.centerIn: parent; text: root.pending ? qsTr("%1 px").arg(Math.round(root.pending.pos)) : ""; color: "white"
                font.pixelSize: Style.small
            }
        }
    }
    component Ruler: Rectangle {
        id: ruler
        property bool vertical: false
        color: Style.rulerBack; z: 4
        Canvas {
            id: ticks; width: visible ? parent.width : 1; height: visible ? parent.height : 1
            property rect frame: root.frame
            onFrameChanged: if (visible) requestPaint()
            onWidthChanged: if (visible) requestPaint()
            onHeightChanged: if (visible) requestPaint()
            onVisibleChanged: if (visible) requestPaint()
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                const s = ruler.vertical ? root.s : root.sx
                if (s <= 0) return
                const steps = [1, 2, 5, 10, 20, 50, 100, 200, 500, 1000, 2000]
                const minor = steps.find(v => v * s >= 6) || 2000
                const major = steps.find(v => v * s >= 64 && v % minor === 0) || minor * 10
                const origin = ruler.vertical ? root.frame.y - ruler.y : root.frame.x - ruler.x
                const length = ruler.vertical ? height : width
                const first = Math.floor(-origin / s / minor) * minor
                ctx.strokeStyle = Style.rulerTick
                ctx.fillStyle = Style.rulerText
                ctx.font = Math.max(8, Style.small - 2) + "px '" + Style.font + "'"
                ctx.lineWidth = 1
                ctx.beginPath()
                for (let v = first; origin + v * s <= length; v += minor) {
                    const at = Math.round(origin + v * s) + 0.5
                    const big = v % major === 0
                    const size = big ? root.rulerSize : v % (minor * 5) === 0 ? 7 : 4
                    if (ruler.vertical) {
                        ctx.moveTo(root.rulerSize - size, at)
                        ctx.lineTo(root.rulerSize, at)
                    } else {
                        ctx.moveTo(at, root.rulerSize - size)
                        ctx.lineTo(at, root.rulerSize)
                    }
                    if (big) {
                        if (ruler.vertical) {
                            ctx.save()
                            ctx.translate(9, at + 2)
                            ctx.rotate(-Math.PI / 2)
                            ctx.fillText(String(v), 0, 0)
                            ctx.restore()
                        } else { ctx.fillText(String(v), at + 2, 9) }
                    }
                }
                ctx.stroke()
            }
        }
        MouseArea {
            anchors.fill: parent; enabled: !root.locked; preventStealing: true; cursorShape: ruler.vertical ? Qt.SplitHCursor : Qt.SplitVCursor
            onPressed: if (!prefs[prefix + "Guides"]) prefs.set(prefix + "Guides", true)
            onPositionChanged: (event) => {
                if (!pressed) return
                const p = mapToItem(root, event.x, event.y)
                const o = ruler.vertical ? "v" : "h"
                const value = ruler.vertical ? root.toFrameX(p.x) : root.toFrameY(p.y)
                root.pending = { o: o, pos: root.snapValue(o, value), color: Style.guide, index: -1 }
            }
            onCanceled: root.pending = null
            onReleased: (event) => {
                const p = mapToItem(root, event.x, event.y)
                const made = root.pending
                root.pending = null
                if (!made) return
                const inside = ruler.vertical ? p.x >= root.frame.x && p.x <= root.frame.x + root.frame.width && p.x > root.rulerSize
                                              : p.y >= root.frame.y && p.y <= root.frame.y + root.frame.height && p.y > root.rulerSize
                if (inside) root.addGuide(made.o, made.pos)
            }
        }
    }
    Ruler { objectName: "rulerTop"; visible: root.rulers; x: root.rulerSize; width: parent.width - root.rulerSize; height: root.rulerSize }
    Ruler { objectName: "rulerLeft"; visible: root.rulers; vertical: true; y: root.rulerSize; width: root.rulerSize; height: parent.height - root.rulerSize }
    Rectangle { visible: root.rulers; width: root.rulerSize; height: root.rulerSize; color: Style.rulerBack; z: 4 }
}
