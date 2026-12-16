import QtQuick

// A keyframed property twirled open in Effect Controls: its Value graph
// over the Velocity graph, lined up with the keyframe lane. Drag a key up
// or down to change its value, or a Bezier handle to bend the curve; in
// the velocity graph a handle sets the speed (up and down) and influence
// (sideways). Ctrl-drag breaks a Continuous Bezier's handles apart.
Item {
    id: graph
    property int clipId
    property int effectIndex
    property var paramKeys: []          // one curve each (Position has two)
    property real laneLeft: 300          // where the lane starts in this item
    property real laneWidth: 200
    property real clipStart: 0
    property real clipLength: 1
    // Where a key may go in time (the clip, not just the part in view) and
    // how a dragged key snaps: Effect Controls passes its own rule.
    property real keyFirst: clipStart
    property real keyLast: clipStart + clipLength - 1
    property var snapFrame: (frame, force) => frame
    property bool locked: false
    readonly property real valueHeight: 92
    readonly property real velocityHeight: 58
    readonly property var colors: [Style.graphValue, Style.graphSpeed]
    height: valueHeight + velocityHeight + 6

    // {key: paramGraph(...)}; refreshed on every edit.
    property var graphs: ({})
    property real lo: 0
    property real hi: 1
    property real vlo: -1
    property real vhi: 1
    property bool frozen: false // keep the scale still while dragging
    function refresh() {
        const next = {}
        // Responsive sample density during active drags, full resolution at rest (#88).
        const maxSamples = frozen ? 180 : 600
        const samples = Math.max(2, Math.min(maxSamples, Math.round(laneWidth / (frozen ? 3 : 2))))
        for (const key of paramKeys)
            next[key] = timeline.paramGraph(clipId, effectIndex, key, samples, clipStart, clipLength)
        graphs = next
        if (!frozen)
            rescale()
        canvas.requestPaint()
    }
    function rescale() {
        let a = Infinity, b = -Infinity, v = 0
        for (const key of paramKeys) {
            const g = graphs[key]
            if (!g || !g.keys)
                continue
            a = Math.min(a, g.min); b = Math.max(b, g.max)
            v = Math.max(v, Math.abs(g.vmin), Math.abs(g.vmax))
            const fps = timeline.fps
            for (const k of g.keys)
                v = Math.max(v, Math.abs(k.inSpeed * fps), Math.abs(k.outSpeed * fps))
        }
        if (!isFinite(a)) { a = 0; b = 1 }
        if (b - a < 1e-6) { a -= 1; b += 1 }
        const pad = (b - a) * 0.12
        lo = a - pad; hi = b + pad
        v = Math.max(v, 1e-3) * 1.15
        vlo = -v; vhi = v
    }
    Component.onCompleted: refresh()
    onParamKeysChanged: refresh()
    // A burst of edits or a panel resize refreshes once, and a hidden graph
    // not at all until it shows (every timeline change anywhere, and every
    // pixel of a resize, re-ran paramGraph for each curve).
    onLaneWidthChanged: refreshLater.restart()
    // Zooming or scrolling the view samples the curve over what shows.
    onClipStartChanged: refreshLater.restart()
    onClipLengthChanged: refreshLater.restart()
    onVisibleChanged: if (visible && stale) refreshLater.restart()
    property bool stale: false
    Timer { id: refreshLater; interval: 30; onTriggered: { graph.stale = false; graph.refresh() } }
    Connections {
        target: timeline
        function onChanged() {
            if (graph.frozen)
                graph.refresh() // a drag here shows at once
            else if (graph.visible)
                refreshLater.restart()
            else
                graph.stale = true
        }
    }

    function xOf(frame) { return laneLeft + (frame - clipStart) / clipLength * laneWidth }
    function frameOf(x) { return clipStart + (x - laneLeft) / laneWidth * clipLength }
    function yOf(value) { return 4 + (hi - value) / (hi - lo) * (valueHeight - 8) }
    function valueOf(y) { return hi - (y - 4) / (valueHeight - 8) * (hi - lo) }
    readonly property real velocityTop: valueHeight + 6
    function vyOf(v) { return velocityTop + 3 + (vhi - v) / (vhi - vlo) * (velocityHeight - 6) }
    function velocityOf(y) { return vhi - (y - velocityTop - 3) / (velocityHeight - 6) * (vhi - vlo) }
    function hasHandles(k) { return k.interpolation >= 2 }
    // Frames to the neighboring keys, which the influences are fractions of.
    function spans(list, i) {
        return { before: i > 0 ? list[i].frame - list[i - 1].frame : 0, after: i + 1 < list.length ? list[i + 1].frame - list[i].frame : 0 }
    }
    function fmt(v) { return Math.abs(v) >= 100 ? v.toFixed(0) : Math.abs(v) >= 10 ? v.toFixed(1) : v.toFixed(2) }

    Rectangle { x: graph.laneLeft; width: graph.laneWidth; height: graph.valueHeight; color: Style.gray(0.082) }
    Rectangle { x: graph.laneLeft; y: graph.velocityTop; width: graph.laneWidth; height: graph.velocityHeight; color: Style.gray(0.082) }
    // The scale, on the left as Premiere shows it.
    Column {
        x: graph.laneLeft - 70
        width: 64
        Text { width: parent.width; height: graph.valueHeight - 14; text: graph.fmt(graph.hi); color: Style.textFaint; font.pixelSize: Style.small; horizontalAlignment: Text.AlignRight }
        Text { width: parent.width; height: 20; text: graph.fmt(graph.lo); color: Style.textFaint; font.pixelSize: Style.small; horizontalAlignment: Text.AlignRight }
        Text { width: parent.width; height: graph.velocityHeight - 14; text: graph.fmt(graph.vhi) + qsTr("/sec"); color: Style.textFaint; font.pixelSize: Style.small; horizontalAlignment: Text.AlignRight }
        Text { width: parent.width; text: graph.fmt(graph.vlo) + qsTr("/sec"); color: Style.textFaint; font.pixelSize: Style.small; horizontalAlignment: Text.AlignRight }
    }
    Text { x: 46; y: 4; text: qsTr("Value"); color: Style.textDim; font.pixelSize: Style.small }
    Text { x: 46; y: graph.velocityTop + 2; text: qsTr("Velocity"); color: Style.textDim; font.pixelSize: Style.small }
    // The reading under the pointer, as Premiere shows it beside the graphs:
    // the curve's value and velocity where it hovers, a key's value, or a
    // handle's velocity and influence while it hovers or drags.
    property string valueReadout: ""
    property string velocityReadout: ""
    Text {
        objectName: "graphValueReadout"
        x: 46; y: 20
        width: Math.max(0, graph.laneLeft - 124)
        text: graph.valueReadout
        visible: text !== ""
        color: Style.text
        elide: Text.ElideRight
        font.pixelSize: Style.small
        font.features: { "tnum": 1 }
    }
    Text {
        objectName: "graphVelocityReadout"
        x: 46; y: graph.velocityTop + 18
        width: Math.max(0, graph.laneLeft - 124)
        text: graph.velocityReadout
        visible: text !== ""
        color: Style.text
        clip: true // two lines on a handle: velocity, then influence
        font.pixelSize: Style.small
        font.features: { "tnum": 1 }
    }
    // The sampled curve at a frame, linearly between samples: {value, velocity}.
    function sampleAt(g, frame) {
        const f = g.frames
        if (!f || !f.length)
            return null
        let a = 0, b = f.length - 1
        if (frame <= f[0])
            return { value: g.values[0], velocity: g.velocities[0] }
        if (frame >= f[b])
            return { value: g.values[b], velocity: g.velocities[b] }
        while (b - a > 1) {
            const m = (a + b) >> 1
            if (f[m] <= frame) a = m; else b = m
        }
        const t = (frame - f[a]) / Math.max(1e-9, f[b] - f[a])
        return { value: g.values[a] + (g.values[b] - g.values[a]) * t, velocity: g.velocities[a] + (g.velocities[b] - g.velocities[a]) * t }
    }
    function velocityText(perSecond) { return qsTr("Velocity: %1 / second").arg(fmt(perSecond)) }
    function valueText(v) { return qsTr("Value: %1").arg(fmt(v)) }
    // Readouts for what the pointer is on (a hit(), or null for the curve).
    function readAt(px, py, on) {
        if (on) {
            const g = graphs[on.key]
            const k = g && g.keys ? g.keys[on.index] : null
            if (!k) { clearReadout(); return }
            valueReadout = valueText(k.value)
            if (on.kind === "key") {
                velocityReadout = ""
                return
            }
            const speed = on.side < 0 ? k.inSpeed : k.outSpeed, inf = on.side < 0 ? k.inInfluence : k.outInfluence
            velocityReadout = velocityText(speed * timeline.fps) + "\n" + qsTr("Influence: %1%").arg((inf * 100).toFixed(1))
            return
        }
        // The curve nearest the pointer (Position's X or Y), at its frame.
        const frame = frameOf(px + laneLeft)
        let best = null, bestDistance = Infinity
        for (const key of paramKeys) {
            const g = graphs[key]
            const s = g ? sampleAt(g, frame) : null
            if (!s)
                continue
            const d = py < velocityTop ? Math.abs(yOf(s.value) - py) : Math.abs(vyOf(s.velocity) - py)
            if (d < bestDistance) { bestDistance = d; best = s }
        }
        if (!best) { clearReadout(); return }
        valueReadout = valueText(best.value)
        velocityReadout = velocityText(best.velocity)
    }
    function clearReadout() { valueReadout = ""; velocityReadout = "" }

    Canvas {
        id: canvas
        anchors.fill: parent
        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            ctx.save()
            ctx.beginPath()
            ctx.rect(graph.laneLeft, 0, graph.laneWidth, graph.height)
            ctx.clip()
            // Zero velocity and the playhead.
            ctx.strokeStyle = Style.line
            ctx.lineWidth = 1
            ctx.beginPath()
            ctx.moveTo(graph.laneLeft, graph.vyOf(0) + 0.5)
            ctx.lineTo(graph.laneLeft + graph.laneWidth, graph.vyOf(0) + 0.5)
            ctx.stroke()
            let c = 0
            for (const key of graph.paramKeys) {
                const g = graph.graphs[key]
                const color = graph.colors[c++ % graph.colors.length]
                if (!g || !g.frames)
                    continue
                const frames = g.frames, values = g.values, velocities = g.velocities
                const n = frames.length
                const xScale = graph.laneWidth / Math.max(1e-9, graph.clipLength), xBase = graph.laneLeft - graph.clipStart * xScale
                const yScale = (graph.valueHeight - 8) / Math.max(1e-9, graph.hi - graph.lo), yTop = 4 + graph.hi * yScale
                const vyScale = (graph.velocityHeight - 6) / Math.max(1e-9, graph.vhi - graph.vlo), vyTop = graph.velocityTop + 3 + graph.vhi * vyScale
                ctx.strokeStyle = color
                ctx.lineWidth = 1.5
                ctx.beginPath()
                for (let i = 0; i < n; ++i) {
                    const x = xBase + frames[i] * xScale, y = yTop - values[i] * yScale
                    i ? ctx.lineTo(x, y) : ctx.moveTo(x, y)
                }
                ctx.stroke()
                ctx.beginPath()
                for (let i = 0; i < n; ++i) {
                    const x = xBase + frames[i] * xScale, y = vyTop - velocities[i] * vyScale
                    i ? ctx.lineTo(x, y) : ctx.moveTo(x, y)
                }
                ctx.stroke()
                const keys = g.keys, fps = timeline.fps
                for (let i = 0; i < keys.length; ++i) {
                    const k = keys[i], s = graph.spans(keys, i)
                    const x = graph.xOf(k.frame), y = graph.yOf(k.value)
                    if (graph.hasHandles(k)) {
                        ctx.strokeStyle = Style.graphKeyHandle
                        ctx.fillStyle = Style.graphKeyHandle
                        ctx.lineWidth = 1
                        for (const side of [-1, 1]) {
                            const span = side < 0 ? s.before : s.after
                            if (span <= 0)
                                continue
                            const inf = side < 0 ? k.inInfluence : k.outInfluence, speed = side < 0 ? k.inSpeed : k.outSpeed
                            const hx = graph.xOf(k.frame + side * inf * span), hy = graph.yOf(k.value + side * speed * inf * span)
                            ctx.beginPath(); ctx.moveTo(x, y); ctx.lineTo(hx, hy); ctx.stroke()
                            ctx.beginPath(); ctx.arc(hx, hy, 3, 0, Math.PI * 2); ctx.fill()
                            const vy = graph.vyOf(speed * fps)
                            ctx.beginPath(); ctx.moveTo(x, vy); ctx.lineTo(hx, vy); ctx.stroke()
                            ctx.beginPath(); ctx.arc(hx, vy, 3, 0, Math.PI * 2); ctx.fill()
                        }
                    }
                    ctx.fillStyle = color
                    ctx.fillRect(x - 3, y - 3, 6, 6)
                }
            }
            ctx.restore()
        }
    }
    // The playhead is a line over the canvas: the curves are drawn again
    // only when they change, not on every frame of playback.
    Rectangle {
        readonly property real px: graph.xOf(program.position)
        x: canvas.x + Math.round(px)
        y: canvas.y
        width: 1
        height: canvas.height
        color: Style.graphKey
        visible: px >= graph.laneLeft && px <= graph.laneLeft + graph.laneWidth
    }

    MouseArea {
        id: mouse
        objectName: "keyframeGraphMouse"
        x: graph.laneLeft
        width: graph.laneWidth
        height: graph.height
        enabled: !graph.locked
        preventStealing: true
        hoverEnabled: true
        acceptedButtons: Qt.LeftButton
        // What the press caught: {kind: "key"|"handle"|"vhandle", key, index, side}.
        property var grab: null
        property real keyFrame
        // A key's drag: where it started (frame, value, pointer) and the
        // index it had in the graph (frozen while dragging).
        property real startFrame
        property real startValue
        property point pressAt
        property int grabIndex: -1
        function hit(px, py) {
            const x = px + graph.laneLeft
            const fps = timeline.fps
            let best = null, bestDistance = 7
            for (const key of graph.paramKeys) {
                const g = graph.graphs[key]
                if (!g || !g.keys)
                    continue
                for (let i = 0; i < g.keys.length; ++i) {
                    const k = g.keys[i], s = graph.spans(g.keys, i)
                    const consider = (kind, side, hx, hy) => {
                        const d = Math.hypot(hx - x, hy - py)
                        if (d < bestDistance) { bestDistance = d; best = { kind: kind, key: key, index: i, side: side } }
                    }
                    if (graph.hasHandles(k))
                        for (const side of [-1, 1]) {
                            const span = side < 0 ? s.before : s.after
                            if (span <= 0)
                                continue
                            const inf = side < 0 ? k.inInfluence : k.outInfluence, speed = side < 0 ? k.inSpeed : k.outSpeed
                            const hx = graph.xOf(k.frame + side * inf * span)
                            consider("handle", side, hx, graph.yOf(k.value + side * speed * inf * span))
                            consider("vhandle", side, hx, graph.vyOf(speed * fps))
                        }
                    consider("key", 0, graph.xOf(k.frame), graph.yOf(k.value))
                }
            }
            return best
        }
        // What the pointer rests on, unpressed: a key or handle shows the
        // open hand before it is grabbed.
        property var hover: null
        cursorShape: pressed && grab ? Qt.ClosedHandCursor : hover ? Qt.OpenHandCursor : Qt.ArrowCursor
        onExited: { hover = null; if (!pressed) graph.clearReadout() }
        onPressed: (event) => {
            Ui.activePanel = "effectControls"
            cancelled = false
            grab = hit(event.x, event.y)
            graph.readAt(event.x, event.y, grab)
            if (!grab) {
                // A click on an empty graph moves the playhead, as on the lane.
                program.seek(Math.round(Math.max(graph.clipStart, Math.min(graph.clipStart + graph.clipLength - 1, graph.frameOf(event.x + graph.laneLeft)))))
                return
            }
            graph.frozen = true
            const k0 = graph.graphs[grab.key].keys[grab.index]
            keyFrame = k0.frame
            startFrame = k0.frame
            startValue = k0.value
            grabIndex = grab.index
            pressAt = Qt.point(event.x, event.y)
            // One drag (a Ctrl-drag's switch to Bezier included) is one undo step.
            timeline.beginGesture()
            dragged = false
            Ui.scrubbing = mouse
        }
        // Escape (general.escape, through Ui.scrubbing) undoes the drag so far.
        property bool dragged: false
        property bool cancelled: false // the rest of this press does nothing
        function cancelScrub() {
            if (Ui.scrubbing === mouse)
                Ui.scrubbing = null
            cancelled = true
            if (!grab)
                return
            timeline.endGesture()
            if (dragged)
                timeline.undo()
            grab = null
            graph.frozen = false
            graph.refresh()
        }
        // Coalesce high-rate mouse moves to one atomic timeline edit per frame (~60 fps, #88).
        property var pendingEdit: null
        Timer {
            id: dragCommitTimer
            interval: 16
            onTriggered: mouse.flushPendingEdit()
        }
        function flushPendingEdit() {
            dragCommitTimer.stop()
            const p = pendingEdit
            if (!p)
                return
            pendingEdit = null
            if (p.kind === "key") {
                if (timeline.moveKey(graph.clipId, graph.effectIndex, p.key, keyFrame, p.to, p.value))
                    keyFrame = p.to
            } else {
                timeline.setKeyHandles(graph.clipId, graph.effectIndex, p.key, p.frame, p.inSpeed, p.inInf, p.outSpeed, p.outInf, p.interp)
            }
        }
        onPositionChanged: (event) => {
            if (!pressed) {
                hover = hit(event.x, event.y)
                graph.readAt(event.x, event.y, hover)
                return
            }
            if (pressed && !grab && !cancelled) {
                // Dragging on empty graph space scrubs, as the lane does.
                program.seek(Math.round(Math.max(graph.clipStart, Math.min(graph.clipStart + graph.clipLength - 1, graph.frameOf(event.x + graph.laneLeft)))))
                graph.readAt(event.x, event.y, null)
                return
            }
            if (!pressed || !grab)
                return
            const g = graph.graphs[grab.key]
            const list = g.keys
            const i = grab.kind === "key" ? grabIndex : list.findIndex(k => Math.abs(k.frame - keyFrame) < 0.5)
            if (i < 0 || i >= list.length)
                return
            const k = list[i], s = graph.spans(list, i)
            const x = event.x + graph.laneLeft
            if (grab.kind === "key") {
                // A key moves in time and value, as in Premiere's graph. Shift
                // keeps it to the way the pointer has gone further, and a
                // move in time then snaps as a Shift-drag on the lane does.
                const dx = event.x - pressAt.x, dy = event.y - pressAt.y
                if (!dragged && Math.hypot(dx, dy) < 3)
                    return
                dragged = true
                const constrain = (event.modifiers & Qt.ShiftModifier) !== 0
                const alongTime = Math.abs(dx) >= Math.abs(dy)
                // Between its neighbours (the graph is frozen while dragging)
                // and inside the clip.
                const lo = i > 0 ? list[i - 1].frame + 1 : graph.keyFirst
                const hi = i + 1 < list.length ? list[i + 1].frame - 1 : graph.keyLast
                let to = startFrame
                if (!constrain || alongTime) {
                    to = Math.round(startFrame + dx / Math.max(1e-6, graph.laneWidth) * graph.clipLength)
                    if (constrain)
                        to = Math.round(graph.snapFrame(to, true))
                    to = Math.max(lo, Math.min(hi, to))
                }
                const value = constrain && alongTime ? startValue : graph.valueOf(event.y)
                pendingEdit = { kind: "key", key: grab.key, to: to, value: value }
                if (!dragCommitTimer.running) {
                    flushPendingEdit()
                    dragCommitTimer.start()
                }
                graph.valueReadout = graph.valueText(value)
                graph.velocityReadout = ""
                return
            }
            const span = grab.side < 0 ? s.before : s.after
            if (span <= 0)
                return
            dragged = true
            const influence = Math.max(0.01, Math.min(1, Math.abs(graph.frameOf(x) - k.frame) / span))
            let speed
            if (grab.kind === "handle") {
                const reach = Math.max(0.01, influence) * span
                speed = grab.side * (graph.valueOf(event.y) - k.value) / reach
            } else {
                speed = graph.velocityOf(event.y) / timeline.fps
            }
            let inSpeed = k.inSpeed, inInf = k.inInfluence, outSpeed = k.outSpeed, outInf = k.outInfluence
            if (grab.side < 0) { inSpeed = speed; inInf = influence } else { outSpeed = speed; outInf = influence }
            const broken = (event.modifiers & Qt.ControlModifier) !== 0
            let interp = -1
            // Continuous and Auto Bezier keep one speed through the key; Ctrl breaks atomically in one edit (#88).
            if ((k.interpolation === 5 || k.interpolation === 6) && !broken) {
                if (grab.side < 0) outSpeed = speed; else inSpeed = speed
            } else if (broken && k.interpolation !== 2) {
                interp = 2
            }
            pendingEdit = { kind: "handle", key: grab.key, frame: k.frame, inSpeed: inSpeed, inInf: inInf, outSpeed: outSpeed, outInf: outInf, interp: interp }
            if (!dragCommitTimer.running) {
                flushPendingEdit()
                dragCommitTimer.start()
            }
            graph.valueReadout = graph.valueText(k.value)
            graph.velocityReadout = graph.velocityText(speed * timeline.fps) + "\n" + qsTr("Influence: %1%").arg((influence * 100).toFixed(1))
        }
        onReleased: (event) => {
            flushPendingEdit()
            if (Ui.scrubbing === mouse) Ui.scrubbing = null
            if (grab) timeline.endGesture()
            grab = null; graph.frozen = false; graph.refresh()
            // The reading stays on what is under the pointer now.
            if (containsMouse) { hover = hit(event.x, event.y); graph.readAt(event.x, event.y, hover) } else { hover = null; graph.clearReadout() }
        }
        onCanceled: { flushPendingEdit(); if (Ui.scrubbing === mouse) Ui.scrubbing = null; if (grab) timeline.endGesture(); grab = null; graph.frozen = false; graph.refresh() }
    }
}
