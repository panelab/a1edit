import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import A1Edit

// The Source and Program monitors: GPU picture, transform handles for the
// selected clip, zoom and pan, timecodes, scrubber and transport.
Item {
    id: monitor
    property bool isSource: false
    readonly property var player: isSource ? source : program
    // The box a shape tool is drawing, in the picture area's coordinates.
    property rect shapeDraw: Qt.rect(-1, -1, 0, 0)
    // The Pen tool's points so far, in the picture area's coordinates:
    // { x, y, hx, hy }, hx and hy the out handle a drag pulls.
    property var penPoints: []
    // Points Undo took back off the path, for Redo; a new point drops them.
    property var penUndone: []
    onPenPointsChanged: if (!isSource) { Ui.penDrawing = penPoints.length > 0; monitor.syncDrawn() }
    onPenUndoneChanged: syncDrawn()
    property bool penDragging: false
    function cancelPen() { penPoints = []; penUndone = []; penDragging = false }
    // What Undo and Redo step through while a path is being drawn here.
    function syncDrawn() {
        if (isSource)
            return
        const masking = maskOverlay.drawing
        Ui.drawnPoints = masking ? maskOverlay.drawn.length : penPoints.length
        Ui.drawnUndone = masking ? maskOverlay.undone.length : penPoints.length > 0 ? penUndone.length : 0
    }
    Connections {
        target: Ui
        enabled: !monitor.isSource
        function onDrawUndo() {
            if (maskOverlay.drawing && maskOverlay.drawn.length > 0) {
                maskOverlay.undone = maskOverlay.undone.concat([maskOverlay.drawn[maskOverlay.drawn.length - 1]])
                maskOverlay.drawn = maskOverlay.drawn.slice(0, -1)
            } else if (monitor.penPoints.length > 0) {
                monitor.penUndone = monitor.penUndone.concat([monitor.penPoints[monitor.penPoints.length - 1]])
                monitor.penPoints = monitor.penPoints.slice(0, -1)
            }
        }
        function onDrawRedo() {
            if (maskOverlay.drawing && maskOverlay.undone.length > 0) {
                const back = maskOverlay.undone[maskOverlay.undone.length - 1]
                maskOverlay.undone = maskOverlay.undone.slice(0, -1)
                maskOverlay.drawn = maskOverlay.drawn.concat([back])
            } else if (monitor.penUndone.length > 0) {
                const back = monitor.penUndone[monitor.penUndone.length - 1]
                monitor.penUndone = monitor.penUndone.slice(0, -1)
                monitor.penPoints = monitor.penPoints.concat([back])
            }
        }
    }
    // Map between monitor overlay coordinates and sequence frame pixels (#58).
    function viewToFrame(x, y) {
        const r = view.frameRect
        const sx = r.width / Math.max(1, timeline.frameWidth)
        const sy = r.height / Math.max(1, timeline.frameHeight)
        return Qt.point((x - view.x - r.x) / Math.max(1e-6, sx), (y - view.y - r.y) / Math.max(1e-6, sy))
    }
    function frameToView(fx, fy) {
        const r = view.frameRect
        const sx = r.width / Math.max(1, timeline.frameWidth)
        const sy = r.height / Math.max(1, timeline.frameHeight)
        return Qt.point(view.x + r.x + fx * sx, view.y + r.y + fy * sy)
    }
    // The Pen's outline as a shape layer of the graphic (Path): closed when
    // the first point was clicked again (`closed`), else an open path,
    // stroked and unfilled (Enter or a double-click end it; two points
    // make a straight line), as Premiere's Pen tool draws.
    // penPoints are stored in sequence frame pixels so zooming mid-path keeps
    // every point locked to the picture (#58).
    function finishPen(closed) {
        const pts = penPoints
        cancelPen()
        if (pts.length < 2 || (closed && pts.length < 3))
            return null
        let x0 = Infinity, y0 = Infinity, x1 = -Infinity, y1 = -Infinity
        for (const q of pts) { x0 = Math.min(x0, q.x); y0 = Math.min(y0, q.y); x1 = Math.max(x1, q.x); y1 = Math.max(y1, q.y) }
        const w = Math.max(4, x1 - x0), h = Math.max(4, y1 - y0)
        const cx = (x0 + x1) / 2, cy = (y0 + y1) / 2
        const n = (v) => Math.round(v * 10000) / 10000
        const path = pts.map(q => [n((q.x - cx) / w), n((q.y - cy) / h), n(q.hx / w), n(q.hy / h)].join(",")).join(";")
        const extra = Object.assign({ width: Math.round(w), height: Math.round(h),
                                      x: Math.round(cx - timeline.frameWidth / 2),
                                      y: Math.round(cy - timeline.frameHeight / 2) },
                                    closed ? {} : { pathOpen: 1, fillOn: 0, strokeOn: 1 })
        return graphicsPanel.newLayer("shape", { shape: "Path", path: path }, extra)
    }
    Connections { target: Ui; function onToolChanged() { if (Ui.tool !== "pen") monitor.cancelPen() } }
    // The transport's chooser. Crop puts a Crop effect on the picked video
    // clip (else the top one under the playhead) when it has none, so its
    // edges are there to drag at once.
    function chooseManipulation(mode) {
        Ui.directManipulation = mode
        if (mode !== "crop" || isSource)
            return
        const id = timeline.firstSelectedVideo || timeline.topVideoClipAt(program.position)
        if (!id)
            return
        const c = timeline.clip(id)
        if (!(c.effects || []).some(e => e.type === "crop"))
            timeline.addEffect([id], "crop")
        timeline.selectIds([id])
    }
    Shortcut { sequences: ["Return", "Enter"]; enabled: monitor.penPoints.length > 1; onActivated: monitor.finishPen(false) }
    Shortcut { sequence: "Escape"; enabled: monitor.penPoints.length > 0; onActivated: monitor.cancelPen() }
    // #75: Graphics -> Insert Emoji... opens the emoji picker on the active or new text layer.
    function openEmojiPicker() {
        if (isSource)
            return
        if (textEditor.clipId === 0) {
            const top = timeline.topVideoClipAt(program.position)
            const layers = top > 0 ? timeline.graphicLayers(top, program.position) : []
            const txt = layers.find(l => l.type === "text")
            if (txt) {
                textEditor.begin(top, txt)
            } else {
                const cid = timeline.addTitle(program.position, "")
                if (cid > 0) {
                    const nl = timeline.graphicLayers(cid, program.position).find(l => l.type === "text")
                    if (nl)
                        textEditor.begin(cid, nl)
                }
            }
        }
        if (textEditor.clipId !== 0)
            textEditor.openEmojiPicker(Qt.point(textEditor.width * 0.5 - 120, Math.max(20, textEditor.height * 0.25)))
    }
    function frameRectForTest() { return view.frameRect }
    // Source clip menu: Close shows the clip opened before; Close All empties it.
    function closeSource() {
        const path = session.sourcePath
        Ui.recentSources = Ui.recentSources.filter(p => p !== path)
        session.loadSource(Ui.recentSources.length > 0 ? Ui.recentSources[0] : "")
    }
    function closeAllSources() {
        Ui.recentSources = []
        session.loadSource("")
    }
    // Zooms the picture keeping the frame point under (x, y) (in the view)
    // where it is, as the timeline zooms about the pointer: the frame sits
    // centred plus view.pan (ProgramView::frameRect).
    function zoomAbout(x, y, from, to) {
        const p = view.mapFromItem(pictureArea, x, y)
        const cx = view.width / 2 + (view.zoom > 0 ? view.pan.x : 0)
        const cy = view.height / 2 + (view.zoom > 0 ? view.pan.y : 0)
        const k = to / Math.max(1e-6, from)
        view.pan = Qt.point(p.x - view.width / 2 - (p.x - cx) * k, p.y - view.height / 2 - (p.y - cy) * k)
        view.zoom = to
    }
    // Nudge Selected Object: the selected clip's Motion position, in pixels.
    function nudgeMotion(dx, dy) {
        if (isSource)
            return false
        overlay.refresh()
        if (!overlay.visible)
            return false
        if (dx) overlay.set("x", overlay.bounds.x + dx)
        if (dy) overlay.set("y", overlay.bounds.y + dy)
        // Lands now and lets the box follow the clip again (live stayed set,
        // so an Undo left the box at the nudged spot).
        overlay.finish()
        return true
    }
    // Shape and Vertical Type tools: a layer at a point of the picture (and
    // a size, when dragged), in sequence pixels.
    function placeLayer(type, strings, x, y, w, h, params) {
        const r = view.frameRect
        const sx = r.width / timeline.frameWidth, s = r.height / timeline.frameHeight
        const left = (x - r.x) / sx, top = (y - r.y) / s
        const extra = Object.assign({}, params || {})
        if (w > 0 && h > 0) {
            extra.width = Math.round(w / sx)
            extra.height = Math.round(h / s)
            extra.x = Math.round(left + extra.width / 2 - timeline.frameWidth / 2)
            extra.y = Math.round(top + extra.height / 2 - timeline.frameHeight / 2)
        } else {
            extra.x = Math.round(left - timeline.frameWidth / 2)
            extra.y = Math.round(top - timeline.frameHeight / 2)
        }
        return graphicsPanel.newLayer(type, strings, extra)
    }
    // Object Mask tool: masks what was clicked in the clip under it (the
    // selected one, else the topmost), then shows its Opacity, ready for
    // Mask Path tracking. Stays on the tool for the next click.
    function objectMaskAt(x, y) {
        const r = view.frameRect
        const fx = (x - r.x) / r.width, fy = (y - r.y) / r.height
        if (fx < 0 || fy < 0 || fx > 1 || fy > 1)
            return false
        const id = timeline.objectMaskTarget(program.position)
        if (!id)
            return false
        // Rendered and detected on a worker; objectMaskReady after the edit.
        return timeline.objectMaskLater(id, program.position, fx, fy)
    }
    Connections {
        target: timeline
        enabled: !monitor.isSource
        function onObjectMaskReady(id, values) {
            if (!values.maskShape)
                return
            timeline.selectIds([id])
            Ui.showPanel("effectControls")
        }
    }
    // The Color panel's mask tools: a click (Object, HSL, Luminance, Pen)
    // or a drag (Ellipse, Rectangle; `w` and `h` in this item's pixels)
    // in the picture adds a mask to the panel's Adjustment.
    function colorMaskAt(x, y, w, h) {
        const r = view.frameRect
        const fx = (x - r.x) / r.width, fy = (y - r.y) / r.height
        if (!Ui.colorPanel || fx < 0 || fy < 0 || fx > 1 || fy > 1)
            return false
        const added = Ui.colorPanel.addMask(Ui.tool, fx, fy, w > 4 && h > 4 ? { x: fx, y: fy, w: w / r.width, h: h / r.height } : null)
        // The Pen's first click is its first point (refresh geo first so toLayer never produces NaN).
        if (added && Ui.tool === "maskPen" && maskOverlay.drawing) {
            maskOverlay.refresh()
            maskOverlay.drawn = [maskOverlay.toLayer(x, y)]
            maskOverlay.forceActiveFocus()
        }
        return added
    }
    // The Edit workspace's mask tools: a mask on the picked video clip
    // (else the top one under the playhead), on the effect picked in Effect
    // Controls or unassigned, drawn right in the picture. Ellipse and Rectangle
    // drag out the box (a click makes a centered one); the Pen clicks points.
    function opacityMaskTarget() {
        return timeline.firstSelectedVideo || timeline.topVideoClipAt(program.position)
    }
    // A point in this item to the layer's fractions (maskOverlay.toLayer's
    // maths, for a clip that isn't the overlay's).
    function layerFraction(g, x, y) {
        const sx = view.frameRect.width / timeline.frameWidth, s = view.frameRect.height / timeline.frameHeight
        const px = (x - view.frameRect.x) / sx - g.cx - g.ax, py = (y - view.frameRect.y) / s - g.cy - g.ay
        const a = -g.rotation * Math.PI / 180, c = Math.cos(a), sn = Math.sin(a)
        return Qt.point((c * px - sn * py + g.ax) / g.w + 0.5, (sn * px + c * py + g.ay) / g.h + 0.5)
    }
    // Which effect the mask tools draw on: the effect picked in Effect
    // Controls when it's on this clip and takes masks (Premiere 26), else
    // the clip's Opacity, so the mask cuts the picture out at once and shows
    // under Opacity. Drawn unassigned (-2) it did nothing until dragged onto
    // an effect, and read as a mask that didn't work; the Masks card (picked)
    // still takes an unassigned one.
    function maskToolEffect(id) {
        const pick = effectControlsPanel.selectedEffect
        if (pick && pick.clipId === id && timeline.effectTakesMasks(id, pick.index))
            return pick.index
        if (pick && pick.clipId === id && ((timeline.clip(id).effects || [])[pick.index] || {}).type === "masks")
            return -2
        const opacity = (timeline.clip(id).effects || []).find(e => e.type === "opacity")
        return opacity ? opacity.index : -2
    }
    function drawOpacityMask(x, y, w, h) {
        const id = opacityMaskTarget()
        const g = id ? timeline.layerGeometry(id, program.position) : ({})
        if (!g.w) {
            Ui.toast(qsTr("Put the playhead over a video clip to mask it."))
            return false
        }
        const effect = maskToolEffect(id)
        if (Ui.tool === "opacityPen") {
            // The Pen's points go into a free mask; the holder for an
            // unassigned one is made now (an empty one shows no card).
            const at = timeline.drawMask(id, effect, program.position, 0)
            if (at.slot === undefined)
                return false
            timeline.selectIds([id])
            Ui.pickMask(id, at.effect, at.slot)
            Ui.maskDrawClip = id
            maskOverlay.refresh()
            // The Pen's first click is its first point (use already-fetched layer geometry so it never NaNs).
            const p0 = layerFraction(g, x, y)
            maskOverlay.drawn = [{ x: p0.x, y: p0.y, hx: 0, hy: 0, ix: 0, iy: 0 }]
            maskOverlay.forceActiveFocus()
            return true
        }
        let a = layerFraction(g, x, y), b = layerFraction(g, x + w, y + h)
        if (w <= 4 || h <= 4) {
            a = Qt.point(a.x - 0.2, a.y - 0.2)
            b = Qt.point(a.x + 0.4, a.y + 0.4)
        }
        const at = timeline.drawMask(id, effect, program.position, Ui.tool === "opacityEllipse" ? 1 : 2,
                                     { x: (a.x + b.x) * 50, y: (a.y + b.y) * 50, width: Math.abs(b.x - a.x) * 100, height: Math.abs(b.y - a.y) * 100 })
        if (at.slot === undefined)
            return false
        timeline.selectIds([id])
        Ui.pickMask(id, at.effect, at.slot)
        return true
    }
    readonly property string role: isSource ? "source" : "program"
    // Wrench > Show Audio Time Units: this monitor's times in seconds and
    // audio samples (or ms, Project Settings' Audio Display Format), as
    // Premiere's monitors offer.
    readonly property bool audioUnits: prefs["monitorAudioUnits_" + role] === true
    // A new title at monitor point (x, y), straight into typing; with
    // `boxWidth` (monitor pixels) a paragraph text box that wide, its lines
    // wrapping and set flush left, as Premiere's dragged Type tool makes;
    // with `boxHeight` too, lines past the box stay hidden.
    function placeTitle(x, y, boxWidth, boxHeight) {
        const r = view.frameRect
        const sx = r.width / timeline.frameWidth, s = r.height / timeline.frameHeight
        const id = timeline.addTitle(program.position, qsTr("Title"), Ui.stillFrames())
        if (id) {
            const fx = timeline.clip(id).effects.findIndex(e => e.type === "motion")
            timeline.setParam(id, fx, "x", (x - r.x) / sx - timeline.frameWidth / 2, program.position)
            timeline.setParam(id, fx, "y", (y - r.y) / s - timeline.frameHeight / 2, program.position)
            const text = timeline.clip(id).effects.findIndex(e => e.type === "text")
            if (boxWidth > 0 && text >= 0) {
                timeline.setParam(id, text, "boxWidth", Math.round(boxWidth / sx), program.position)
                if (boxHeight > 0)
                    timeline.setParam(id, text, "boxHeight", Math.round(boxHeight / s), program.position)
                timeline.setString(id, text, "align", "Left")
            }
            timeline.selectIds([id])
            const layers = timeline.graphicLayers(id, program.position)
            if (layers.length > 0)
                textEditor.begin(id, layers[0])
        }
        Ui.tool = "select"
        return id
    }
    function timeText(frame) {
        if (!audioUnits)
            return monitor.player.timecode(frame)
        // The Source plays at its media's rate: through seconds to the sequence's.
        const rate = monitor.player.fps > 0 ? timeline.fps / monitor.player.fps : 1
        return timeline.audioTimecode(frame * rate)
    }
    // A time typed in audio units (seconds then samples, or ms) as this
    // monitor's frame; -1 when audio units are off or it isn't one.
    function audioFrames(input) {
        const parts = input.trim().split(/[:;.]/)
        if (!audioUnits || parts.length !== 4 || parts.some(p => !/^\d+$/.test(p)))
            return -1
        const unit = timeline.audioDisplayFormat === "ms" ? 1000 : ((timeline.sequenceSettings || {}).audioRate || 48000)
        const seconds = +parts[0] * 3600 + +parts[1] * 60 + +parts[2] + +parts[3] / unit
        const fps = monitor.isSource ? (monitor.player.fps || 30) : timeline.fps
        return Math.round(seconds * fps)
    }
    readonly property real markIn: isSource ? session.sourceIn : timeline.inPoint
    readonly property real markOut: isSource ? session.sourceOut : timeline.outPoint
    readonly property bool empty: isSource ? session.sourcePath === "" : timeline.duration === 0
    property alias textEditor: textEditor
    property alias transport: transportRow
    property alias guides: guideLayer

    function activate() {
        Ui.activatePanel(role)
        // A click on the picture or scrubber ends typing in the monitor's
        // timecode (or zoom) field, so J/K/L, I/O and Space work again.
        const focused = monitor.Window.activeFocusItem
        if (focused && focused.cursorVisible !== undefined) {
            for (let it = focused; it; it = it.parent)
                if (it === monitor) {
                    monitor.forceActiveFocus()
                    break
                }
        }
    }
    readonly property var zoomLevels: [0, 0.1, 0.25, 0.5, 0.75, 1, 1.5, 2, 4]
    // View menu state per monitor: Display Mode ("composite", "alpha", or
    // one of the scope layouts on the Program Monitor), the transparency
    // grid, and magnification (0 fits).
    property string displayMode: "composite"
    property bool transparencyGrid: false
    // Display First Field (1), Second Field (2) or Both Fields (0).
    property int displayField: 0
    // VR Video > Enable: the equirectangular picture through a flat camera,
    // turned by pan and tilt, fov degrees across.
    property bool vrView: false
    property real vrPan: 0
    property real vrTilt: 0
    property real vrFov: 90
    property alias zoom: view.zoom
    function refreshViewSize() { view.refreshSize() }
    function setZoom(level) {
        view.zoom = level
        view.pan = Qt.point(0, 0)
    }
    readonly property var resolutions: [1, 2, 4, 8, 16]
    // Playback Resolution also offers Auto (0): Full, stepping down while
    // frames can't keep up.
    readonly property var playbackResolutions: [0].concat(resolutions)
    function resolutionName(divisor) { return divisor === 0 ? qsTr("Auto") : divisor === 1 ? qsTr("Full") : "1/" + divisor }
    readonly property var displayModes: monitor.isSource
        ? [["composite", qsTr("Composite Video")], ["audioWaveform", qsTr("Audio Waveform")], ["alpha", qsTr("Alpha")], ["red", qsTr("Red")], ["green", qsTr("Green")], ["blue", qsTr("Blue")]]
        : [["composite", qsTr("Composite Video")], ["alpha", qsTr("Alpha")], ["red", qsTr("Red")], ["green", qsTr("Green")], ["blue", qsTr("Blue")], ["allScopes", qsTr("All Scopes")],
           ["vectorscope", qsTr("Vectorscope")], ["ycWaveform", qsTr("YC Waveform")], ["ycbcrParade", qsTr("YCbCr Parade")],
           ["rgbParade", qsTr("RGB Parade")], ["vectWaveYcbcr", qsTr("Vect/YC Wave/YCbCr Parade")],
           ["vectWaveRgb", qsTr("Vect/YC Wave/RGB Parade")]]

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 6
        spacing: 4

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true

            ProgramView {
                id: view
                anchors.fill: parent
                anchors.leftMargin: multicamView.visible || comparison.visible ? parent.width / 2 : 0
                player: monitor.player
                // Non-square pixels at their real shape: the sequence's for
                // the Program monitor, the media's (as interpreted) for Source.
                pixelAspect: prefs.monitorAspectCorrection === false ? 1
                             : monitor.isSource ? (session.sourcePath !== "" && !session.sourcePath.startsWith("sequence://") ? (mediaPool.get(session.sourcePath).pixelAspect || 1) : 1)
                             : (timeline.sequenceSettings.pixelAspect || 1)
                showSafeMargins: monitor.isSource ? Ui.safeMarginsSource : Ui.safeMargins
                feedsScopes: !monitor.isSource
                transparencyGrid: monitor.transparencyGrid
                displayField: monitor.displayField
                vrView: monitor.vrView
                vrPan: monitor.vrPan
                vrTilt: monitor.vrTilt
                vrFov: monitor.vrFov
                vrLayout: monitor.isSource ? "mono" : (timeline.sequenceSettings.vrLayout || "mono")
                displayMode: ["alpha", "red", "green", "blue"].includes(monitor.displayMode) ? monitor.displayMode : "composite"
                // Project Settings > General safe areas, and > Color Viewer
                // Gamma while Display Color Management is on: a picture
                // graded for a 2.4 display looks here as it will there.
                titleSafe: Qt.size(Number(project.settings.titleSafeH), Number(project.settings.titleSafeV))
                actionSafe: Qt.size(Number(project.settings.actionSafeH), Number(project.settings.actionSafeV))
                displayGamma: prefs.colorDisplayManagement ? Number(project.settings.viewerGamma || 2.2) / 2.2 : 1
            }
            // Timecode Overlay During Edit: while a clip is moved or trimmed
            // in the timeline, how far and where the edit point now sits.
            Rectangle {
                objectName: "editTimecodeOverlay"
                readonly property var info: Ui.editFeedback
                visible: !monitor.isSource && info !== null && prefs.monitorEditOverlay !== false
                anchors.horizontalCenter: view.horizontalCenter
                anchors.bottom: view.bottom
                anchors.bottomMargin: 14
                z: 6
                width: overlayRow.implicitWidth + 20
                height: 28
                radius: 6
                color: Qt.rgba(0, 0, 0, 0.72)
                border.color: Qt.rgba(1, 1, 1, 0.12)
                Row {
                    id: overlayRow
                    anchors.centerIn: parent
                    spacing: 10
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: !parent.parent.info ? "" : ({ move: qsTr("Move"), trim: qsTr("Trim"), ripple: qsTr("Ripple"), roll: qsTr("Roll"),
                                                           slip: qsTr("Slip"), slide: qsTr("Slide"), stretch: qsTr("Rate Stretch") })[parent.parent.info.mode] || ""
                        color: Style.textDim
                        font.pixelSize: Style.small
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: !parent.parent.info ? "" : (parent.parent.info.delta < 0 ? "−" : "+") + timeline.smpteTimecode(Math.abs(parent.parent.info.delta))
                        color: parent.parent.info && parent.parent.info.delta !== 0 ? Style.editDelta : "white"
                        font.pixelSize: Style.body + 1
                        font.weight: Font.DemiBold
                        font.features: { "tnum": 1 }
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: !parent.parent.info ? "" : timeline.timecode(parent.parent.info.frame)
                        color: "white"
                        font.pixelSize: Style.body + 1
                        font.features: { "tnum": 1 }
                    }
                }
            }
            // Zoomed past the panel: scrollbars along the bottom and right,
            // as Premiere's, showing which part is in view; drag one to pan.
            Repeater {
                model: [true, false]
                Rectangle {
                    id: bar
                    required property bool modelData
                    readonly property bool horizontal: modelData
                    readonly property real viewLength: horizontal ? view.width : view.height
                    readonly property real content: horizontal ? view.frameRect.width : view.frameRect.height
                    readonly property real start: horizontal ? view.frameRect.x : view.frameRect.y
                    objectName: horizontal ? "monitorScrollH" : "monitorScrollV"
                    visible: view.zoom > 0 && content > viewLength + 1 && prefs.monitorScrollBars !== false
                    x: horizontal ? view.x : view.x + view.width - width
                    y: horizontal ? view.y + view.height - height : view.y
                    // 12 px to grab, the bar drawn 8 px at the edge.
                    width: horizontal ? view.width - 12 : 12
                    height: horizontal ? 12 : view.height - 12
                    color: "transparent"
                    Rectangle {
                        x: bar.horizontal ? 0 : 4
                        y: bar.horizontal ? 4 : 0
                        width: bar.horizontal ? bar.width : 8
                        height: bar.horizontal ? 8 : bar.height
                        color: Qt.rgba(0, 0, 0, 0.35)
                    }
                    z: 5
                    readonly property real track: horizontal ? width : height
                    readonly property real thumbLength: Math.max(20, track * viewLength / Math.max(1, content))
                    readonly property real thumbStart: Math.max(0, Math.min(track - thumbLength, -start / Math.max(1, content - viewLength) * (track - thumbLength)))
                    // Puts the thumb at `at` px along the bar: the frame's
                    // edge (and so the pan) follows.
                    function scrollTo(at) {
                        const t = Math.max(0, Math.min(1, at / Math.max(1, track - thumbLength)))
                        const edge = -t * (content - viewLength)
                        const centred = (viewLength - content) / 2
                        view.pan = horizontal ? Qt.point(edge - centred, view.pan.y) : Qt.point(view.pan.x, edge - centred)
                    }
                    Rectangle {
                        x: bar.horizontal ? bar.thumbStart : 5
                        y: bar.horizontal ? 5 : bar.thumbStart
                        width: bar.horizontal ? bar.thumbLength : 6
                        height: bar.horizontal ? 6 : bar.thumbLength
                        radius: 3
                        color: thumbMouse.pressed ? Qt.rgba(1, 1, 1, 0.7) : thumbMouse.containsMouse ? Qt.rgba(1, 1, 1, 0.55) : Qt.rgba(1, 1, 1, 0.4)
                    }
                    MouseArea {
                        id: thumbMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        preventStealing: true
                        property real grab: 0
                        onPressed: (event) => {
                            const at = bar.horizontal ? event.x : event.y
                            // On the thumb: drag it from where it was held;
                            // elsewhere on the bar: jump there.
                            grab = at >= bar.thumbStart && at <= bar.thumbStart + bar.thumbLength ? at - bar.thumbStart : bar.thumbLength / 2
                            bar.scrollTo(at - grab)
                        }
                        onPositionChanged: (event) => { if (pressed) bar.scrollTo((bar.horizontal ? event.x : event.y) - grab) }
                    }
                }
            }
            // In the VR view a drag looks around: across turns pan, up and
            // down tilts, by the degrees the picture moved under the mouse;
            // the wheel narrows or widens the field of view.
            MouseArea {
                objectName: "vrLook"
                visible: monitor.vrView
                z: 2
                x: view.frameRect.x; y: view.frameRect.y
                width: view.frameRect.width; height: view.frameRect.height
                cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                property point last
                onPressed: (mouse) => last = Qt.point(mouse.x, mouse.y)
                onPositionChanged: (mouse) => {
                    const perPixel = monitor.vrFov / Math.max(1, width)
                    let pan = monitor.vrPan - (mouse.x - last.x) * perPixel
                    pan = ((pan + 180) % 360 + 360) % 360 - 180
                    monitor.vrPan = pan
                    monitor.vrTilt = Math.max(-90, Math.min(90, monitor.vrTilt + (mouse.y - last.y) * perPixel))
                    last = Qt.point(mouse.x, mouse.y)
                }
                onWheel: (wheel) => monitor.vrFov = Math.max(10, Math.min(150, monitor.vrFov - wheel.angleDelta.y / 24))
            }
            // VR view controls: pan, tilt and field of view while VR Video
            // is on.
            Rectangle {
                objectName: "vrControls"
                visible: monitor.vrView
                z: 3
                anchors { top: parent.top; right: parent.right; margins: 8 }
                width: vrRow.implicitWidth + 12
                height: vrRow.implicitHeight + 8
                radius: 4
                color: Qt.rgba(0, 0, 0, 0.6)
                RowLayout {
                    id: vrRow
                    anchors.centerIn: parent
                    spacing: 6
                    Text { text: qsTr("Pan"); color: "white"; font.pixelSize: Style.small }
                    HotNumber { from: -180; to: 180; decimals: 0; suffix: "°"; value: monitor.vrPan; onEdited: (v) => monitor.vrPan = v }
                    Text { text: qsTr("Tilt"); color: "white"; font.pixelSize: Style.small }
                    HotNumber { from: -90; to: 90; decimals: 0; suffix: "°"; value: monitor.vrTilt; onEdited: (v) => monitor.vrTilt = v }
                    Text { text: qsTr("FOV"); color: "white"; font.pixelSize: Style.small }
                    HotNumber { from: 10; to: 150; decimals: 0; suffix: "°"; value: monitor.vrFov; onEdited: (v) => monitor.vrFov = v }
                }
            }
            // An SRT stream of this monitor: a red "SRT" tag while a receiver
            // gets the picture, grey while the stream waits for one.
            Rectangle {
                objectName: "srtBadge"
                z: 6
                visible: srtStream.running && srtStream.player === monitor.player
                x: view.x + 8
                y: 8
                width: srtLabel.implicitWidth + 10
                height: srtLabel.implicitHeight + 4
                radius: 3
                color: srtStream.state === "streaming" ? Style.danger : Qt.rgba(0, 0, 0, 0.6)
                Text {
                    id: srtLabel
                    anchors.centerIn: parent
                    text: qsTr("SRT")
                    color: "white"
                    font.pixelSize: Style.small
                    font.bold: true
                    renderType: Text.NativeRendering
                }
                HoverHandler { id: srtHover }
                ToolTip.visible: srtHover.hovered
                ToolTip.text: srtStream.state === "streaming" ? qsTr("Streaming over SRT") : qsTr("SRT: waiting for a receiver")
            }
            HoverHandler { id: hudHover; enabled: !monitor.isSource && prefs.colorHud }
            // Show Dropped Frame Indicator: a light in the corner, green while
            // every frame arrives on time, yellow once some were skipped.
            Rectangle {
                id: droppedIndicator
                objectName: "droppedIndicator"
                z: 6
                visible: prefs.monitorDroppedFrames === true
                x: view.x + view.width - width - 8
                y: 8
                width: 10; height: 10; radius: 5
                border.color: "black"; border.width: 1
                color: monitor.player.droppedFrames > 0 ? Style.warning : Style.ok
                // A 18 px target round the 10 px dot, and the tip says it resets.
                HoverHandler { id: droppedHover; margin: 4 }
                ToolTip.visible: droppedHover.hovered
                ToolTip.text: qsTr("Dropped frames: %1   Playing at %2 fps (click to reset)").arg(monitor.player.droppedFrames).arg(monitor.player.measuredFps.toFixed(1))
                TapHandler { margin: 4; onTapped: monitor.player.resetStats() }
            }
            // Lumetri heads-up display (Preferences > Color > Heads-up Display
            // Options): the control being changed, in a corner, for a moment.
            Rectangle {
                id: colorHud
                objectName: "colorHud"
                z: 6
                visible: !monitor.isSource && prefs.colorHud && Ui.colorHud !== "" && shown
                // Not hudTimer.running: restart() stops it first, and that blink
                // of visibility on every edit makes Qt re-walk the whole item tree.
                property bool shown: false
                readonly property string corner: prefs.colorHudPosition || "topLeft"
                x: corner.endsWith("Left") ? view.x + 12 : view.x + view.width - width - 12
                y: corner.startsWith("top") ? 12 : view.height - height - 12
                width: hudText.implicitWidth + 20
                height: hudText.implicitHeight + 12
                radius: 4
                color: Qt.rgba(0.08, 0.08, 0.08, prefs.colorHudOpacity)
                border.color: Qt.rgba(1, 1, 1, 0.12)
                // With "Show the RGB values under the pointer", the color of
                // the Program picture where the pointer rests is added.
                readonly property bool pixel: prefs.colorHudPixel === true && visible && hudHover.hovered
                property string pixelText: ""
                onPixelChanged: ScopeSource.watch(pixel)
                Component.onDestruction: if (pixel) ScopeSource.watch(false)
                function samplePixel() {
                    const r = view.frameRect
                    const p = hudHover.point.position
                    const x = (p.x - view.x - r.x) / Math.max(1, r.width), y = (p.y - view.y - r.y) / Math.max(1, r.height)
                    if (x < 0 || y < 0 || x > 1 || y > 1) {
                        pixelText = ""
                        return
                    }
                    const c = ScopeSource.colorAt(x, y)
                    pixelText = "R " + Math.round(c.r * 255) + "  G " + Math.round(c.g * 255) + "  B " + Math.round(c.b * 255)
                }
                Timer { interval: 120; repeat: true; running: colorHud.pixel; onTriggered: colorHud.samplePixel() }
                Text {
                    id: hudText
                    anchors.centerIn: parent
                    text: Ui.colorHud + (colorHud.pixel && colorHud.pixelText !== "" ? "\n" + colorHud.pixelText : "")
                    color: "white"
                    font.pixelSize: Style.body + 1
                    font.features: { "tnum": 1 }
                }
                Timer {
                    id: hudTimer
                    interval: Math.max(200, prefs.colorHudSeconds * 1000)
                    onTriggered: colorHud.shown = false
                }
                Connections {
                    target: Ui
                    function onColorHudStampChanged() { colorHud.shown = true; hudTimer.restart() }
                }
            }
            // Color Mode's scope HUD over the Program picture.
            Loader {
                z: 7
                // Not sized: the HUD keeps its own size, placed in the
                // view's parent's coordinates (the Loader sits at 0, 0).
                active: !monitor.isSource && prefs.colorModeHud === true
                sourceComponent: Component { ColorScopeHud { picture: view } }
            }
            MonitorScopes {
                anchors.fill: view
                z: 4
                mode: monitor.isSource ? "composite" : monitor.displayMode
            }

            Text {
                visible: monitor.empty
                anchors.centerIn: parent
                width: parent.width - 40
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                color: Style.monitorText
                font.pixelSize: Style.title
                renderType: Text.NativeRendering
                text: monitor.isSource ? qsTr("Double-click a clip in the Project panel to open it here.")
                                       : qsTr("Drop media from the Project panel onto the timeline.")
            }

            // Click, pan, Type tool and the context menu.
            // The Pen tool's outline so far: its points, handles and segments.
            Canvas {
                id: penPreview
                objectName: "penPreview"
                z: 7
                // 1 x 1 while hidden: a Canvas repaints on every resize, shown or not.
                width: visible ? parent.width : 1
                height: visible ? parent.height : 1
                visible: monitor.penPoints.length > 0
                onVisibleChanged: if (visible) requestPaint()
                Connections { target: monitor; function onPenPointsChanged() { penPreview.requestPaint() } }
                Connections { target: view; function onFrameRectChanged() { if (penPreview.visible) penPreview.requestPaint() } }
                onPaint: {
                    const ctx = getContext("2d")
                    ctx.reset()
                    const pts = monitor.penPoints
                    if (!pts.length)
                        return
                    const vpt = (q) => monitor.frameToView(q.x, q.y)
                    const vhp = (q, sign) => monitor.frameToView(q.x + sign * q.hx, q.y + sign * q.hy)
                    ctx.strokeStyle = Style.accent
                    ctx.lineWidth = 1.5
                    ctx.beginPath()
                    const p0 = vpt(pts[0])
                    ctx.moveTo(p0.x, p0.y)
                    for (let i = 1; i < pts.length; ++i) {
                        const a = pts[i - 1], b = pts[i]
                        const bp = vpt(b)
                        if (!a.hx && !a.hy && !b.hx && !b.hy)
                            ctx.lineTo(bp.x, bp.y)
                        else {
                            const c1 = vhp(a, 1), c2 = vhp(b, -1)
                            ctx.bezierCurveTo(c1.x, c1.y, c2.x, c2.y, bp.x, bp.y)
                        }
                    }
                    ctx.stroke()
                    for (let i = 0; i < pts.length; ++i) {
                        const q = pts[i]
                        const qp = vpt(q)
                        if (q.hx || q.hy) {
                            const h0 = vhp(q, -1), h1 = vhp(q, 1)
                            ctx.strokeStyle = Style.textDim
                            ctx.lineWidth = 1
                            ctx.beginPath(); ctx.moveTo(h0.x, h0.y); ctx.lineTo(h1.x, h1.y); ctx.stroke()
                        }
                        // The first point is bigger: click it to close the shape.
                        const r = i === 0 && pts.length > 2 ? 5 : 3.5
                        ctx.fillStyle = i === 0 ? "#ffffff" : Style.accent
                        ctx.strokeStyle = Style.accent
                        ctx.fillRect(qp.x - r, qp.y - r, r * 2, r * 2)
                        ctx.strokeRect(qp.x - r, qp.y - r, r * 2, r * 2)
                    }
                }
            }
            // The outline a shape tool is drawing.
            Rectangle {
                z: 7
                visible: monitor.shapeDraw.x >= 0
                x: monitor.shapeDraw.x; y: monitor.shapeDraw.y
                width: monitor.shapeDraw.width; height: monitor.shapeDraw.height
                radius: Ui.tool === "ellipse" || Ui.tool === "maskEllipse" || Ui.tool === "opacityEllipse" ? Math.min(width, height) / 2 : 0
                color: "transparent"
                border.color: Style.accent
                border.width: 1
            }
            MouseArea {
                id: pictureArea
                anchors.fill: parent
                acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.MiddleButton
                // Zoomed in, the picture pans with the Hand tool or a
                // middle-button drag, under a hand cursor.
                readonly property bool panning: pressed && view.zoom > 0 && (Ui.tool === "hand" || pressedButtons & Qt.MiddleButton)
                cursorShape: panning ? Qt.ClosedHandCursor : Ui.tool === "hand" ? Qt.OpenHandCursor : (Ui.tool === "type" || Ui.tool === "verticalType") && !monitor.isSource ? Qt.IBeamCursor
                             : (Ui.tool === "rectangle" || Ui.tool === "ellipse" || Ui.tool === "polygon" || Ui.tool === "pen" || Ui.tool === "objectMask" || Ui.tool.startsWith("mask") || Ui.tool.startsWith("opacity")) && !monitor.isSource ? Qt.CrossCursor : Qt.ArrowCursor
                property point pressAt
                property point startPan
                property real stepCarry: 0
                // The Source picture drags its marked range, picture and
                // sound, to the timeline or the Program Monitor's overlay.
                property bool mediaDragging: false
                // Pinch on a trackpad or touch screen zooms about the picture.
                PinchHandler {
                    target: null
                    property real startZoom: 1
                    onActiveChanged: if (active) startZoom = view.zoom > 0 ? view.zoom : view.frameRect.height / Math.max(1, timeline.frameHeight)
                    // About the pinch's centre, as the wheel zooms about the pointer.
                    onActiveScaleChanged: {
                        if (!active)
                            return
                        const current = view.zoom > 0 ? view.zoom : view.frameRect.height / Math.max(1, timeline.frameHeight)
                        monitor.zoomAbout(centroid.position.x, centroid.position.y, current, Math.max(0.05, Math.min(8, startZoom * activeScale)))
                    }
                }
                onPressed: (event) => {
                    monitor.activate()
                    pressAt = Qt.point(event.x, event.y)
                    startPan = view.pan
                    if (event.button === Qt.RightButton) {
                        (monitorMenuLoader.active = true, monitorMenuLoader.item.menu.popup())
                        return
                    }
                    if (event.button === Qt.MiddleButton)
                        return
                    if ((Ui.tool === "rectangle" || Ui.tool === "ellipse" || Ui.tool === "polygon" || Ui.tool === "maskEllipse" || Ui.tool === "maskRect"
                         || Ui.tool === "opacityEllipse" || Ui.tool === "opacityRect") && !monitor.isSource) {
                        shapeDraw = Qt.rect(event.x, event.y, 0, 0)
                        return
                    }
                    if (Ui.tool === "opacityPen" && !monitor.isSource && !maskOverlay.drawing) {
                        monitor.drawOpacityMask(event.x, event.y, 0, 0)
                        return
                    }
                    if (Ui.tool === "pen" && !monitor.isSource) {
                        // Click the first point again to close the outline (8 px in view space).
                        const pts = monitor.penPoints
                        if (pts.length > 2) {
                            const firstV = monitor.frameToView(pts[0].x, pts[0].y)
                            if (Math.hypot(event.x - firstV.x, event.y - firstV.y) <= 8) {
                                monitor.finishPen(true)
                                return
                            }
                        }
                        // Shift: a straight segment at 45 degree steps from the last point.
                        let vx = event.x, vy = event.y
                        if ((event.modifiers & Qt.ShiftModifier) && pts.length > 0) {
                            const lastV = monitor.frameToView(pts[pts.length - 1].x, pts[pts.length - 1].y)
                            const dx = vx - lastV.x, dy = vy - lastV.y
                            const ang = Math.round(Math.atan2(dy, dx) / (Math.PI / 4)) * (Math.PI / 4), len = Math.hypot(dx, dy)
                            vx = lastV.x + Math.cos(ang) * len
                            vy = lastV.y + Math.sin(ang) * len
                        }
                        const fp = monitor.viewToFrame(vx, vy)
                        monitor.penUndone = []
                        monitor.penPoints = pts.concat([{ x: fp.x, y: fp.y, hx: 0, hy: 0 }])
                        monitor.penDragging = true
                        return
                    }
                    if (Ui.tool.startsWith("mask") && !monitor.isSource) {
                        monitor.colorMaskAt(event.x, event.y, 0, 0)
                        return
                    }
                    if (Ui.tool === "objectMask" && !monitor.isSource) {
                        monitor.objectMaskAt(event.x, event.y)
                        return
                    }
                    if (Ui.tool === "verticalType" && !monitor.isSource) {
                        monitor.placeLayer("text", { orientation: "Vertical", text: qsTr("Text") }, event.x, event.y, 0, 0)
                        Ui.tool = "select"
                        return
                    }
                    // The Type tool: a click puts point text there, a drag a
                    // paragraph text box as wide as the drag (made on release).
                    if (Ui.tool === "type" && !monitor.isSource) {
                        if (textEditor.editAt(event.x, event.y))
                            return
                        shapeDraw = Qt.rect(event.x, event.y, 0, 0)
                        return
                    }
                    // A click on the picture picks the topmost clip there, as
                    // in Premiere (its handles then show).
                    if (Ui.tool === "select" && !monitor.isSource && event.button === Qt.LeftButton) {
                        const r = view.frameRect
                        const sx = r.width / Math.max(1, timeline.frameWidth), s = r.height / Math.max(1, timeline.frameHeight)
                        const id = timeline.pictureClipAt(program.position, (event.x - r.x) / sx, (event.y - r.y) / s, prefs.mediaScaling === "fit")
                        if (id > 0 && timeline.selection.indexOf(id) < 0)
                            timeline.selectIds([id])
                    }
                }
                onPositionChanged: (event) => {
                    if (panning)
                        view.pan = Qt.point(startPan.x + event.x - pressAt.x, startPan.y + event.y - pressAt.y)
                    if (monitor.isSource && !panning && (pressedButtons & Qt.LeftButton) && Ui.tool === "select" && session.sourcePath !== "") {
                        if (!mediaDragging && Math.hypot(event.x - pressAt.x, event.y - pressAt.y) > 8) {
                            mediaDragging = true
                            const m = mediaPool.get(session.sourcePath) || ({})
                            Ui.beginMediaDrag({ path: session.sourcePath, name: m.name || "", inUs: m.inUs !== undefined ? m.inUs : -1,
                                                outUs: m.outUs !== undefined ? m.outUs : -1, streams: 0 },
                                              ["a1edit/media"])
                        }
                        if (mediaDragging) {
                            const q = mapToItem(Ui.dragProxy.parent, event.x, event.y)
                            Ui.dragProxy.x = q.x - Ui.dragProxy.width / 2
                            Ui.dragProxy.y = q.y - Ui.dragProxy.height / 2
                        }
                    }
                    // The mask Pen's first point was put by this press: a drag
                    // pulls its handles, as for every later point.
                    if (pressed && maskOverlay.drawing && maskOverlay.drawn.length === 1 && (Ui.tool === "opacityPen" || Ui.tool === "maskPen")) {
                        let dx = event.x - pressAt.x, dy = event.y - pressAt.y
                        if (Math.hypot(dx, dy) >= 3) {
                            if (event.modifiers & Qt.ShiftModifier) {
                                const a = Math.round(Math.atan2(dy, dx) / (Math.PI / 4)) * (Math.PI / 4), l = Math.hypot(dx, dy)
                                dx = Math.cos(a) * l; dy = Math.sin(a) * l
                            }
                            const first = Object.assign({}, maskOverlay.drawn[0])
                            const tip = maskOverlay.toLayer(pressAt.x + dx, pressAt.y + dy)
                            first.hx = tip.x - first.x
                            first.hy = tip.y - first.y
                            first.ix = -first.hx
                            first.iy = -first.hy
                            maskOverlay.drawn = [first]
                            maskOverlay.penPulling = true
                        }
                        return
                    }
                    if (monitor.penDragging && pressed) {
                        // A drag pulls the point's handles in frame coordinates (#58).
                        const pts = monitor.penPoints.slice()
                        const last = Object.assign({}, pts[pts.length - 1])
                        const lastV = monitor.frameToView(last.x, last.y)
                        const dragged = Math.hypot(event.x - lastV.x, event.y - lastV.y) > 3
                        if (dragged) {
                            const fp = monitor.viewToFrame(event.x, event.y)
                            last.hx = fp.x - last.x
                            last.hy = fp.y - last.y
                        } else {
                            last.hx = 0
                            last.hy = 0
                        }
                        pts[pts.length - 1] = last
                        monitor.penPoints = pts
                        return
                    }
                    if (shapeDraw.x >= 0 && pressed) {
                        // Shift keeps it square, as in Premiere.
                        let w = event.x - pressAt.x, h = event.y - pressAt.y
                        if (event.modifiers & Qt.ShiftModifier) {
                            const m = Math.max(Math.abs(w), Math.abs(h))
                            w = Math.sign(w || 1) * m
                            h = Math.sign(h || 1) * m
                        }
                        shapeDraw = Qt.rect(Math.min(pressAt.x, pressAt.x + w), Math.min(pressAt.y, pressAt.y + h), Math.abs(w), Math.abs(h))
                    }
                }
                onReleased: {
                    maskOverlay.penPulling = false
                    if (monitor.penDragging) {
                        monitor.penDragging = false
                        return
                    }
                    if (mediaDragging) {
                        mediaDragging = false
                        Ui.endMediaDrag()
                        return
                    }
                    if (shapeDraw.x < 0)
                        return
                    // A copy: `r = shapeDraw` would follow the reset below.
                    const r = Qt.rect(shapeDraw.x, shapeDraw.y, shapeDraw.width, shapeDraw.height)
                    shapeDraw = Qt.rect(-1, -1, 0, 0)
                    if (Ui.tool === "type") {
                        if (r.width > 8)
                            monitor.placeTitle(r.x + r.width / 2, r.y + r.height / 2, r.width, r.height > 8 ? r.height : 0)
                        else
                            monitor.placeTitle(r.x, r.y, 0)
                        return
                    }
                    if (Ui.tool.startsWith("mask")) {
                        monitor.colorMaskAt(r.x, r.y, r.width, r.height)
                        return
                    }
                    if (Ui.tool === "opacityEllipse" || Ui.tool === "opacityRect") {
                        monitor.drawOpacityMask(r.x, r.y, r.width, r.height)
                        return
                    }
                    const shape = Ui.tool === "rectangle" ? "Rectangle" : Ui.tool === "ellipse" ? "Ellipse" : "Polygon"
                    // A click without a drag makes the default size.
                    monitor.placeLayer("shape", { shape: shape }, r.x, r.y, r.width > 4 ? r.width : 0, r.height > 4 ? r.height : 0)
                }
                onCanceled: {
                    if (mediaDragging) { mediaDragging = false; Ui.endMediaDrag() }
                    // An interrupted shape drag or Pen pull leaves nothing behind.
                    monitor.shapeDraw = Qt.rect(-1, -1, 0, 0)
                    monitor.penDragging = false
                    maskOverlay.penPulling = false
                }
                onDoubleClicked: (event) => {
                    // Double-click ends the Pen's outline.
                    if (Ui.tool === "pen" && !monitor.isSource) {
                        // (The double-click's first click added a point: drop it.)
                        if (monitor.penPoints.length > 2) {
                            monitor.penPoints = monitor.penPoints.slice(0, -1)
                            monitor.finishPen(false)
                        }
                        return
                    }
                    if (!textEditor.editAt(event.x, event.y))
                        monitor.player.togglePlay()
                }
                onWheel: (wheel) => {
                    if (wheel.modifiers & (Qt.ControlModifier | Qt.AltModifier)) {
                        const current = view.zoom > 0 ? view.zoom : view.frameRect.height / timeline.frameHeight
                        const next = Math.max(0.05, Math.min(8, current * (wheel.angleDelta.y > 0 ? 1.2 : 1 / 1.2)))
                        monitor.zoomAbout(wheel.x, wheel.y, current, next)
                    } else if (view.zoom > 0 && (wheel.pixelDelta.x !== 0 || wheel.pixelDelta.y !== 0)) {
                        // A trackpad swipe pans the zoomed picture.
                        view.pan = Qt.point(view.pan.x + wheel.pixelDelta.x, view.pan.y + wheel.pixelDelta.y)
                    } else if (wheel.pixelDelta.x !== 0 || wheel.pixelDelta.y !== 0) {
                        // A trackpad steps a frame every 24 pixels, not one per event.
                        stepCarry += wheel.pixelDelta.y
                        const steps = Math.trunc(stepCarry / 24)
                        if (steps !== 0) {
                            stepCarry -= steps * 24
                            monitor.player.step(-steps)
                        }
                    } else {
                        monitor.player.step(wheel.angleDelta.y > 0 ? -1 : 1)
                    }
                }
            }

            // Lumetri's eyedroppers: while one is armed, a click on the
            // Program picture samples its color; right-click or Esc cancels.
            MouseArea {
                id: eyedropper
                visible: !monitor.isSource && ScopeSource.picking
                x: view.x + view.frameRect.x
                y: view.y + view.frameRect.y
                width: view.frameRect.width
                height: view.frameRect.height
                z: 50
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                cursorShape: Qt.CrossCursor
                onVisibleChanged: if (visible) forceActiveFocus()
                Keys.onEscapePressed: ScopeSource.cancelPick()
                onPressed: (event) => {
                    if (event.button === Qt.RightButton)
                        ScopeSource.cancelPick()
                    else // a color parameter's reads the pixel, Ctrl-click a 5x5 average
                        ScopeSource.pick(event.x / width, event.y / height, !ScopeSource.pickPurpose.startsWith("swatch:") ? -1
                                         : (event.modifiers & Qt.ControlModifier) ? 2 : 0)
                }
                Rectangle { anchors.fill: parent; color: "transparent"; border.color: Style.accent; border.width: 1 }
            }

            // Remove Background's brush: include and exclude strokes on the
            // Program picture, armed from Effect Controls.
            MatteBrush {
                visible: !monitor.isSource && (Ui.tool === "matteInclude" || Ui.tool === "matteExclude")
                x: view.x + view.frameRect.x
                y: view.y + view.frameRect.y
                width: view.frameRect.width
                height: view.frameRect.height
                z: 50
            }

            // The Object Mask tool: the object under the pointer in red, a
            // click to mask it, brushes to add and subtract. Made only while
            // the tool is up (it prepares each frame the playhead rests on).
            // Above the mask overlay (z 60), whose path it draws over: the
            // tool's clicks and Alt strokes aren't vertex edits.
            Loader {
                active: !monitor.isSource && !monitor.empty && Ui.tool === "objectMask"
                x: view.x + view.frameRect.x
                y: view.y + view.frameRect.y
                width: view.frameRect.width
                height: view.frameRect.height
                z: 65
                sourceComponent: ObjectMaskTool {}
            }

            // Overlays: text in the picture's corners, as Overlay Settings
            // says (View > Overlays in the monitor menu).
            Item {
                id: overlayText
                objectName: "monitorOverlays"
                z: 20
                x: view.x + view.frameRect.x
                y: view.y + view.frameRect.y
                width: view.frameRect.width
                height: view.frameRect.height
                readonly property var cfg: prefs.overlaySettings || ({})
                visible: prefs.monitorOverlays === true && !monitor.empty && (cfg.playback !== false || !monitor.player.playing)
                opacity: (cfg.opacity || 70) / 100
                // The position is read only by the kinds that show it, so a
                // corner with the name, format or duration doesn't re-run on
                // every playback frame.
                function textFor(kind) {
                    const p = monitor.player
                    switch (kind) {
                    case "timecode": return p.timecode(p.position)
                    case "name": return monitor.isSource ? session.sourceName : (timeline.sequenceInfo(timeline.activeSequence).name || "")
                    case "duration": return p.timecode(Math.max(0, p.duration))
                    case "frame": return String(p.position)
                    case "inOut": {
                        const a = monitor.isSource ? session.sourceIn : timeline.inPoint, b = monitor.isSource ? session.sourceOut : timeline.outPoint
                        return (a >= 0 ? p.timecode(a) : "--") + " / " + (b >= 0 ? p.timecode(Math.max(0, b - 1)) : "--")
                    }
                    case "marker": {
                        if (monitor.isSource)
                            return ""
                        const pos = p.position
                        const m = timeline.markers.find(m => pos >= m.frame && pos < m.frame + Math.max(1, m.duration))
                        return m ? m.name : ""
                    }
                    case "format": return p.frameWidth + "×" + p.frameHeight + " · " + (Math.round(p.fps * 100) / 100) + " fps"
                    }
                    return ""
                }
                Repeater {
                    model: ["topLeft", "topRight", "bottomLeft", "bottomRight"]
                    Rectangle {
                        required property string modelData
                        // Worked out only while overlays show (off by default).
                        readonly property string value: overlayText.visible ? overlayText.textFor(overlayText.cfg[modelData] || "none") : ""
                        objectName: "overlay_" + modelData
                        visible: value !== ""
                        x: modelData.endsWith("Left") ? 6 : overlayText.width - width - 6
                        y: modelData.startsWith("top") ? 6 : overlayText.height - height - 6
                        width: label.implicitWidth + 10
                        height: label.implicitHeight + 4
                        radius: 2
                        color: Qt.rgba(0, 0, 0, 0.55)
                        Text {
                            id: label
                            anchors.centerIn: parent
                            text: parent.value
                            color: "white"
                            font.pixelSize: overlayText.cfg.size || Style.body + 3
                            font.family: Style.font
                            font.features: { "tnum": 1 }
                        }
                    }
                }
            }

            // Drag Video Only / Drag Audio Only: handles under the Source
            // picture that drag just the picture or just the sound of the
            // marked range to the timeline.
            Row {
                id: streamHandles
                z: 30
                visible: monitor.isSource && media !== null && media.hasVideo === true && media.hasAudio === true
                anchors { bottom: parent.bottom; bottomMargin: 6; horizontalCenter: parent.horizontalCenter }
                spacing: 6
                // revision/offlineRevision: a probe that finishes later or a
                // relink shows (get() itself doesn't notify).
                readonly property var media: monitor.isSource && session.sourcePath !== "" ? (mediaPool.revision, mediaPool.offlineRevision, mediaPool.get(session.sourcePath)) : null
                function dragItem(streams) {
                    // Read now, not from `media`: that's a snapshot from when
                    // the clip opened, so marks set since were missed.
                    const m = (session.sourcePath !== "" ? mediaPool.get(session.sourcePath) : null) || ({})
                    // The marks in microseconds (session.sourceIn is frames).
                    return { path: session.sourcePath, name: (m.name || "") + (streams === 1 ? qsTr(" [V]") : qsTr(" [A]")),
                             inUs: m.inUs !== undefined ? m.inUs : -1, outUs: m.outUs !== undefined ? m.outUs : -1, streams: streams }
                }
                Repeater {
                    model: [{ streams: 1, icon: "film", tip: qsTr("Drag Video Only") }, { streams: 2, icon: "wave", tip: qsTr("Drag Audio Only") }]
                    Rectangle {
                        id: handle
                        required property var modelData
                        objectName: modelData.streams === 1 ? "dragVideoOnly" : "dragAudioOnly"
                        width: 26
                        height: 20
                        radius: 3
                        color: handleArea.containsMouse ? Qt.rgba(1, 1, 1, 0.25) : Qt.rgba(0, 0, 0, 0.55)
                        border.color: Qt.rgba(1, 1, 1, 0.3)
                        Accessible.role: Accessible.Button
                        Accessible.name: handle.modelData.tip
                        Icon { anchors.centerIn: parent; name: handle.modelData.icon; size: 14; color: "white" }
                        MouseArea {
                            id: handleArea
                            anchors.fill: parent
                            hoverEnabled: true
                            property bool dragging: false
                            property point start
                            onPressed: (event) => { start = Qt.point(event.x, event.y); dragging = false }
                            onPositionChanged: (event) => {
                                if (!pressed)
                                    return
                                if (!dragging && Math.hypot(event.x - start.x, event.y - start.y) > 5) {
                                    dragging = true
                                    Ui.beginMediaDrag(streamHandles.dragItem(handle.modelData.streams), ["a1edit/media"])
                                }
                                if (dragging) {
                                    const q = mapToItem(Ui.dragProxy.parent, event.x, event.y)
                                    Ui.dragProxy.x = q.x - Ui.dragProxy.width / 2
                                    Ui.dragProxy.y = q.y - Ui.dragProxy.height / 2
                                }
                            }
                            onReleased: if (dragging) { dragging = false; Ui.endMediaDrag() }
                            onCanceled: if (dragging) { dragging = false; Ui.endMediaDrag() }
                            ToolTip.visible: containsMouse && !pressed
                            ToolTip.text: handle.modelData.tip
                        }
                    }
                }
            }

            // Source waveform: a sound file shows its sound, with the In/Out
            // range and the playhead, as Premiere's Source Monitor does.
            Item {
                id: sourceWave
                anchors.fill: parent
                anchors.margins: 10
                z: 5
                // revision/offlineRevision: a probe that finishes later or a
                // relink shows (get() itself doesn't notify).
                readonly property var media: monitor.isSource && session.sourcePath !== "" ? (mediaPool.revision, mediaPool.offlineRevision, mediaPool.get(session.sourcePath)) : null
                // A sound file always; a clip with picture too when Display Mode
                // is Audio Waveform, as Premiere's Source Monitor offers.
                objectName: "sourceWave"
                visible: media !== null && media.hasAudio === true && (media.hasVideo === false || monitor.displayMode === "audioWaveform")
                Rectangle { anchors.fill: parent; color: Style.waveBack }
                Waveform {
                    anchors.fill: parent
                    path: sourceWave.visible ? session.sourcePath : ""
                    startUs: 0
                    endUs: sourceWave.media ? sourceWave.media.durationUs : 1
                    color: Style.waveTrace
                }
                // Show iXML metadata: the file's channel names, top left.
                Text {
                    objectName: "sourceIxml"
                    x: 6
                    y: 4
                    readonly property var names: sourceWave.visible && prefs.mediaShowIxml ? (mediaMeta.readsRevision, mediaMeta.channelNames(session.sourcePath)) : []
                    visible: names.length > 0
                    text: names.map((n, i) => (i + 1) + ": " + n).join("   ")
                    color: Style.waveText
                    font.pixelSize: Style.small
                }
                Rectangle {
                    visible: session.sourceIn >= 0 || session.sourceOut >= 0
                    x: Math.max(0, session.sourceIn) / Math.max(1, source.duration) * parent.width
                    width: ((session.sourceOut >= 0 ? session.sourceOut : source.duration) - Math.max(0, session.sourceIn)) / Math.max(1, source.duration) * parent.width
                    height: parent.height
                    color: Qt.alpha(Style.accent, 0.15)
                }
                Rectangle {
                    x: source.position / Math.max(1, source.duration) * parent.width
                    width: 1
                    height: parent.height
                    color: Style.playhead
                }
                MouseArea {
                    anchors.fill: parent
                    onPressed: (e) => { monitor.activate(); source.scrub(Math.round(e.x / width * source.duration)) }
                    onPositionChanged: (e) => { if (pressed) source.scrub(Math.round(Math.max(0, Math.min(1, e.x / width)) * source.duration)) }
                }
            }

            // Comparison view: a reference frame on the left (set from the
            // program at any moment) to match shots against, the program on
            // the right.
            Rectangle {
                id: comparison
                visible: Ui.comparisonView && !monitor.isSource
                anchors { left: parent.left; top: parent.top; bottom: parent.bottom }
                width: parent.width / 2
                z: 54
                color: Style.monitorBack
                Image {
                    anchors.fill: parent
                    anchors.margins: 4
                    anchors.bottomMargin: 30
                    fillMode: Image.PreserveAspectFit
                    cache: false
                    // A 4K still decoded off the GUI thread, at the size shown.
                    asynchronous: true
                    sourceSize: Qt.size(Math.max(1, width * Ui.devicePixelRatio), Math.max(1, height * Ui.devicePixelRatio))
                    source: Ui.referenceFrame !== "" ? (Ui.referenceFrame.startsWith("/") ? "file://" : "file:///") + Ui.referenceFrame + "?" + Ui.referenceAt : ""
                }
                Text {
                    anchors.centerIn: parent
                    visible: Ui.referenceFrame === ""
                    text: qsTr("No reference frame yet.")
                    color: Style.textFaint
                    font.pixelSize: Style.body
                }
                RowLayout {
                    anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 4 }
                    Text {
                        Layout.fillWidth: true
                        text: Ui.referenceAt >= 0 ? qsTr("Reference: %1").arg(timeline.timecode(Ui.referenceAt)) : qsTr("Reference")
                        color: Style.textDim
                        font.pixelSize: Style.small
                    }
                    PButton { text: qsTr("Set to Current Frame"); onClicked: Ui.run("view.setReference") }
                    PButton { text: qsTr("Go to Reference"); enabled: Ui.referenceAt >= 0; onClicked: program.seek(Ui.referenceAt) }
                }
            }

            // Multi-camera view: the cameras of the multicam clip under the
            // playhead on the left, the program on the right. Click a
            // camera (or press its number) to cut to it.
            Rectangle {
                id: multicamView
                visible: Ui.multicamView && !monitor.isSource && clipId !== 0
                anchors { left: parent.left; top: parent.top; bottom: parent.bottom }
                width: parent.width / 2
                z: 55
                color: Style.monitorBack
                property int clipId: 0
                property var angles: []
                property int active: 0
                function refresh() {
                    clipId = timeline.multicamClipAt(program.position)
                    angles = clipId ? timeline.multicamAngles(clipId, program.position) : []
                    active = clipId ? (timeline.clip(clipId).angle || 0) : 0
                }
                Connections { target: program; function onPositionChanged() { if (Ui.multicamView && !multiTimer.running) multiTimer.start() } }
                Connections { target: timeline; function onChanged() { if (Ui.multicamView) multicamView.refresh() } }
                Connections { target: Ui; function onMulticamViewChanged() { multicamView.refresh() } }
                Timer { id: multiTimer; interval: program.playing ? 250 : 60; onTriggered: multicamView.refresh() }
                readonly property int columns: angles.length <= 4 ? 2 : 3
                Grid {
                    anchors.fill: parent
                    anchors.margins: 4
                    columns: multicamView.columns
                    spacing: 4
                    // Keyed by angle: each refresh (four times a second while
                    // playing) updates the tiles in place instead of making
                    // every tile and its thumbnail again.
                    KeyedListModel { id: angleModel; keyProperty: "angle"; values: multicamView.angles }
                    Repeater {
                        model: angleModel
                        Rectangle {
                            required property var modelData
                            width: (parent.width - (multicamView.columns - 1) * 4) / multicamView.columns
                            height: width * 9 / 16
                            color: "black"
                            border.width: 2
                            border.color: modelData.angle === multicamView.active ? (program.playing ? Style.live : Style.picked) : Style.line
                            Image {
                                anchors.fill: parent
                                anchors.margins: 2
                                fillMode: Image.PreserveAspectFit
                                asynchronous: true
                                retainWhileLoading: true
                                cache: false
                                source: modelData.us >= 0 ? "image://thumb/" + Math.round(modelData.us / 40000) * 40000 + "/" + encodeURIComponent(modelData.path) : ""
                            }
                            Text {
                                x: 6; y: 4
                                text: (modelData.angle + 1) + "  " + modelData.name
                                color: "white"
                                style: Text.Outline
                                styleColor: "black"
                                font.pixelSize: Style.small
                            }
                            MouseArea { anchors.fill: parent; onClicked: win.cutToAngle(modelData.angle) }
                        }
                    }
                }
            }

            // A timeline edge trim with Composite Preview During Trim off:
            // the trimmed clip's own frame, without the layers around it.
            Rectangle {
                anchors.fill: parent
                z: 59
                visible: Ui.trimFrame !== "" && !monitor.isSource
                color: "black"
                Image {
                    anchors.fill: parent
                    fillMode: Image.PreserveAspectFit
                    asynchronous: true
                    source: Ui.trimFrame
                }
            }

            // Slip and Slide tool drags: Premiere's four-up of the frames
            // around the clip's edits.
            Loader {
                objectName: "slipPreview"
                anchors.fill: parent
                z: 61
                active: !monitor.isSource && Ui.slipPreview !== null
                sourceComponent: Component { SlipPreview {} }
            }

            // Trim mode: the edit point under the playhead as two frames, the
            // outgoing clip's last and the incoming clip's first, with
            // nudges and a choice of roll or ripple, as Premiere's Trim
            // Monitor.
            Rectangle {
                id: trimView
                anchors.fill: parent
                z: 60
                visible: Ui.trimMode && !monitor.isSource
                color: Style.monitorBack
                property var point: ({})
                property bool looping: false
                property real loopCenter: 0
                function playLoop() {
                    const f = Math.round(program.fps)
                    program.playRange(Math.max(0, loopCenter - prefs.playbackPreroll * f), loopCenter + prefs.playbackPostroll * f)
                }
                function startLoop() {
                    loopCenter = prefs.trimLoopFromPlayhead || !(point.frame >= 0) ? program.position : point.frame
                    looping = true
                    playLoop()
                }
                function stopLoop() {
                    looping = false
                    program.pause()
                }
                Connections {
                    target: program
                    function onPlayingChanged() {
                        // Reached the end of the loop: go round again; stopped
                        // anywhere else (Space, K): the loop ends.
                        if (!trimView.looping || program.playing || !trimView.visible)
                            return
                        if (program.position >= trimView.loopCenter + prefs.playbackPostroll * Math.round(program.fps) - 2)
                            Qt.callLater(trimView.playLoop)
                        else
                            trimView.looping = false
                    }
                }
                property var outClip: ({})
                property var inClip: ({})
                // Out Shift / In Shift, as Premiere's Trim Monitor counts them:
                // how far the outgoing clip's end and the incoming clip's start
                // have moved since this edit came up in Trim mode.
                property var shiftFrom: ({ out: 0, in: 0, outEnd: 0, inStart: 0 })
                readonly property real outShift: outClip.start !== undefined && shiftFrom.out === outClip.clipId ? (outClip.start + outClip.length) - shiftFrom.outEnd : 0
                readonly property real inShift: inClip.start !== undefined && shiftFrom.in === inClip.clipId ? inClip.start + inClip.inPoint / Math.max(1e-9, inClip.speed || 1) - shiftFrom.inStart : 0
                function resetShift() {
                    shiftFrom = { out: outClip.clipId || 0, in: inClip.clipId || 0,
                                 outEnd: outClip.start !== undefined ? outClip.start + outClip.length : 0,
                                 inStart: inClip.start !== undefined ? inClip.start + inClip.inPoint / Math.max(1e-9, inClip.speed || 1) : 0 }
                }
                function refresh() {
                    point = timeline.editPointAt(program.position)
                    outClip = point.outgoing ? timeline.clip(point.outgoing) : ({})
                    inClip = point.incoming ? timeline.clip(point.incoming) : ({})
                    // Another edit (not this one trimmed): the counters start over.
                    if ((outClip.clipId || 0) !== shiftFrom.out || (inClip.clipId || 0) !== shiftFrom.in)
                        resetShift()
                }
                onVisibleChanged: {
                    if (visible) refresh()
                    else if (looping) stopLoop()
                }
                Connections { target: timeline; function onChanged() { if (trimView.visible) trimView.refresh() } }
                // Not on every frame of the loop playback: the edit point
                // doesn't move while playing; once it stops, it is read again.
                Connections {
                    target: program
                    function onPositionChanged() { if (trimView.visible && !program.playing) trimView.refresh() }
                    function onPlayingChanged() { if (trimView.visible && !program.playing) trimView.refresh() }
                }
                function frameUrl(clip, last) {
                    if (!clip.path || clip.kind !== "media")
                        return ""
                    const frames = last ? clip.inPoint + Math.max(0, clip.length - 1) * (clip.speed || 1) : clip.inPoint
                    return "image://thumb/" + Math.round(frames * 1e6 / timeline.fps) + "/" + encodeURIComponent(clip.path)
                }
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 8
                    spacing: 6
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        spacing: 6
                        Repeater {
                            model: [{ last: true, label: qsTr("Outgoing"), kind: "out" }, { last: false, label: qsTr("Incoming"), kind: "in" }]
                            Rectangle {
                                required property var modelData
                                readonly property var clip: modelData.last ? trimView.outClip : trimView.inClip
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                color: "black"
                                border.width: Ui.trimKind === modelData.kind || Ui.trimKind === "roll" ? 2 : 1
                                border.color: Ui.trimKind === modelData.kind ? Style.picked : Ui.trimKind === "roll" ? Style.accent : Style.line
                                Image {
                                    anchors.fill: parent
                                    anchors.margins: 2
                                    fillMode: Image.PreserveAspectFit
                                    asynchronous: true
                                    source: trimView.frameUrl(parent.clip, parent.modelData.last)
                                }
                                Text {
                                    anchors.centerIn: parent
                                    visible: !parent.clip.name
                                    text: qsTr("(gap)")
                                    color: Style.textFaint
                                    font.pixelSize: Style.body
                                }
                                Text {
                                    x: 8; y: 6
                                    text: parent.modelData.label + (parent.clip.name ? ": " + parent.clip.name : "")
                                    color: "white"
                                    style: Text.Outline
                                    styleColor: "black"
                                    font.pixelSize: Style.small
                                }
                                // Out Shift / In Shift under each side.
                                Text {
                                    objectName: parent.modelData.kind === "out" ? "trimOutShift" : "trimInShift"
                                    anchors { left: parent.left; bottom: parent.bottom; leftMargin: 8; bottomMargin: 6 }
                                    readonly property real shift: parent.modelData.kind === "out" ? trimView.outShift : trimView.inShift
                                    text: (parent.modelData.kind === "out" ? qsTr("Out Shift: ") : qsTr("In Shift: "))
                                          + (shift < 0 ? "-" : "+") + timeline.timecode(Math.abs(Math.round(shift)))
                                    color: shift !== 0 ? Style.picked : Style.textDim
                                    style: Text.Outline
                                    styleColor: "black"
                                    font.pixelSize: Style.small
                                    font.features: { "tnum": 1 }
                                }
                                // A click picks the side to ripple (double-click rolls);
                                // a drag across the side trims it, a frame every 4
                                // pixels, as dragging in Premiere's panes does.
                                MouseArea {
                                    objectName: parent.modelData.kind === "out" ? "trimOutPane" : "trimInPane"
                                    anchors.fill: parent
                                    preventStealing: true
                                    property real pressX
                                    property int applied: 0
                                    property bool dragged: false
                                    onPressed: (event) => { pressX = event.x; applied = 0; dragged = false }
                                    onPositionChanged: (event) => {
                                        if (!pressed)
                                            return
                                        const want = Math.round((event.x - pressX) / 4)
                                        if (want === applied)
                                            return
                                        if (!dragged) {
                                            dragged = true
                                            if (Ui.trimKind !== "roll")
                                                Ui.trimKind = parent.modelData.kind
                                        }
                                        Ui.trimNudge(want - applied)
                                        applied = want
                                    }
                                    onClicked: if (!dragged) Ui.trimKind = parent.modelData.kind
                                    onDoubleClicked: Ui.trimKind = "roll"
                                }
                            }
                        }
                    }
                    RowLayout {
                        Layout.alignment: Qt.AlignHCenter
                        spacing: 6
                        // Loop playback around the edit (preroll to postroll), from the
                        // edit point or, with the Trim preference, from the playhead.
                        PButton {
                            objectName: "trimLoop"
                            text: trimView.looping ? qsTr("Stop Loop") : qsTr("Loop")
                            onClicked: trimView.looping ? trimView.stopLoop() : trimView.startLoop()
                        }
                        // The Large Trim Offset buttons: Preferences > Trim's offset.
                        // Worked out only in trim mode: hidden, each looked the edit
                        // point up on every playhead step.
                        PButton { objectName: "trimBackMany"; text: trimView.visible ? "-" + Ui.largeTrimFrames() : ""; onClicked: Ui.trimNudge(-Ui.largeTrimFrames()) }
                        PButton { text: "-1"; onClicked: Ui.trimNudge(-1) }
                        PComboBox {
                            Layout.preferredWidth: 160
                            boxed: true
                            readonly property var kinds: ["roll", "out", "in"]
                            model: [qsTr("Roll"), qsTr("Ripple Outgoing"), qsTr("Ripple Incoming")]
                            currentIndex: kinds.indexOf(Ui.trimKind)
                            onActivated: (index) => Ui.trimKind = kinds[index]
                        }
                        PButton { text: "+1"; onClicked: Ui.trimNudge(1) }
                        PButton { objectName: "trimForwardMany"; text: trimView.visible ? "+" + Ui.largeTrimFrames() : ""; onClicked: Ui.trimNudge(Ui.largeTrimFrames()) }
                        // Apply Default Transitions: video and audio on this edit.
                        IconButton {
                            objectName: "trimApplyTransitions"
                            icon: "transition"
                            tip: qsTr("Apply Default Transitions")
                            onClicked: timeline.addTransition(trimView.point.frame >= 0 ? trimView.point.frame : program.position, true, true, "", Ui.transitionFrames(true), false)
                        }
                        Text { text: timeline.timecode(trimView.point.frame || 0); color: Style.accentInk; font.pixelSize: Style.body; font.features: { "tnum": 1 } }
                        IconButton { icon: "close"; tip: qsTr("Leave Trim Mode (Shift+T)"); onClicked: Ui.trimMode = false }
                    }
                }
            }

            // Text editing in the monitor: a box over the title's text that
            // takes the typing, while the renderer draws the real text
            // underneath at every keystroke.
            Item {
                id: textEditor
                anchors.fill: parent
                z: 50
                visible: clipId !== 0 && textLayer !== null
                property int clipId: 0
                property var textLayer: null
                readonly property rect frame: view.frameRect
                readonly property real s: frame.height / Math.max(1, timeline.frameHeight)
                readonly property real sx: frame.width / Math.max(1, timeline.frameWidth) // wider with non-square pixels

                // The text layer under a point in this item, from the selected
                // titles or the top clip at the playhead.
                function hitAt(x, y) {
                    if (monitor.isSource)
                        return null
                    const candidates = timeline.selection.slice()
                    const top = timeline.topVideoClipAt(program.position)
                    if (top && !candidates.includes(top))
                        candidates.push(top)
                    for (const id of candidates) {
                        const layers = timeline.graphicLayers(id, program.position)
                        for (let i = layers.length - 1; i >= 0; --i) {
                            const l = layers[i]
                            if (l.type !== "text")
                                continue
                            // Into the layer's own (unrotated) space.
                            const dx = (x - frame.x) / sx - l.cx, dy = (y - frame.y) / s - l.cy
                            const a = -l.rotation * Math.PI / 180
                            const lx = dx * Math.cos(a) - dy * Math.sin(a), ly = dx * Math.sin(a) + dy * Math.cos(a)
                            const pad = l.fontSize * 0.3
                            if (Math.abs(lx) <= l.w / 2 + pad && Math.abs(ly) <= l.h / 2 + pad)
                                return { clipId: id, layer: l }
                        }
                    }
                    return null
                }
                function editAt(x, y) {
                    const hit = hitAt(x, y)
                    if (!hit)
                        return false
                    begin(hit.clipId, hit.layer)
                    return true
                }
                function begin(id, found) {
                    program.pause()
                    clipId = id
                    textLayer = found
                    editor.loading = true
                    editor.text = found.text
                    editor.loading = false
                    editor.forceActiveFocus()
                    editor.selectAll()
                    Ui.tool = "select"
                }
                function finish() {
                    // Hidden, the editor would keep the keyboard and swallow
                    // the tool keys (T, V...).
                    if (editor.activeFocus)
                        editor.focus = false
                    clipId = 0
                    textLayer = null
                    if (emojiLoader.item)
                        emojiLoader.item.close()
                }
                // The emoji picker, made on first use: it puts the emoji at
                // the caret, over any selection, and gives the box focus back.
                function openEmoji() {
                    if (clipId === 0)
                        return
                    emojiLoader.active = true
                    const p = emojiLoader.item
                    const at = textBox.mapToItem(textEditor, textBox.width + 6, 0)
                    p.x = Math.max(0, Math.min(textEditor.width - p.width, at.x))
                    p.y = Math.max(0, Math.min(textEditor.height - p.height, at.y))
                    p.open()
                }
                function insertEmoji(emoji) {
                    if (clipId === 0)
                        return
                    const a = Math.min(editor.selectionStart, editor.selectionEnd), b = Math.max(editor.selectionStart, editor.selectionEnd)
                    if (b > a)
                        editor.remove(a, b)
                    editor.insert(a, emoji)
                    editor.cursorPosition = a + emoji.length
                    editor.forceActiveFocus()
                }
                readonly property var emojiPicker: emojiLoader.item
                Loader {
                    id: emojiLoader
                    active: false
                    sourceComponent: EmojiPicker {
                        objectName: "emojiPicker"
                        onPicked: (emoji) => textEditor.insertEmoji(emoji)
                        onClosed: if (textEditor.clipId !== 0) editor.forceActiveFocus()
                    }
                }
                function refresh() {
                    if (clipId === 0)
                        return
                    const index = textLayer.index
                    const next = timeline.graphicLayers(clipId, program.position).find(l => l.index === index)
                    if (next)
                        textLayer = next
                    else
                        finish()
                }
                Connections { target: timeline; function onChanged() { textEditor.refresh() } }
                Connections { target: program; function onPositionChanged() { textEditor.finish() } }

                // Click outside the box to finish.
                MouseArea {
                    anchors.fill: parent
                    enabled: textEditor.visible
                    onPressed: (event) => {
                        textEditor.finish()
                        event.accepted = false
                    }
                }
                Item {
                    id: textBox
                    readonly property var l: textEditor.textLayer || ({ cx: 0, cy: 0, w: 0, h: 0, rotation: 0, fontSize: 10 })
                    readonly property real pad: l.fontSize * 0.3 * textEditor.s
                    width: l.w * textEditor.sx + pad * 2
                    height: l.h * textEditor.s + pad * 2
                    x: textEditor.frame.x + l.cx * textEditor.sx - width / 2
                    y: textEditor.frame.y + l.cy * textEditor.s - height / 2
                    rotation: l.rotation
                    Rectangle {
                        anchors.fill: parent
                        color: "transparent"
                        border.color: Style.accent
                        border.width: 1
                    }
                    // Emoji, on the box's top-right corner (or Ctrl+.).
                    Rectangle {
                        objectName: "emojiButton"
                        width: 20; height: 20; radius: 4
                        x: parent.width + 3
                        y: 0
                        rotation: -textBox.rotation
                        visible: textEditor.clipId !== 0
                        color: emojiArea.containsMouse ? Style.hover : Style.panel
                        border.color: Style.fieldBorder
                        Text { anchors.centerIn: parent; text: "🙂"; font.pixelSize: 12 }
                        MouseArea {
                            id: emojiArea
                            anchors.fill: parent
                            hoverEnabled: true
                            onPressed: (event) => event.accepted = true
                            onClicked: textEditor.openEmoji()
                        }
                        PTip { visible: emojiArea.containsMouse; text: qsTr("Emoji (Ctrl+.)") }
                    }
                    TextEdit {
                        id: editor
                        property bool loading: false
                        anchors.fill: parent
                        anchors.margins: textBox.pad
                        // The renderer draws the glyphs; this shows the caret
                        // and selection in the same place.
                        color: "transparent"
                        selectionColor: Qt.alpha(Style.accent, 0.45)
                        selectedTextColor: "transparent"
                        font.family: textBox.l.font || "Noto Sans"
                        font.pixelSize: Math.max(1, Math.round(textBox.l.fontSize * textEditor.s))
                        font.weight: textBox.l.weight === "Black" ? Font.Black : textBox.l.weight === "Bold" ? Font.Bold
                                   : textBox.l.weight === "Medium" ? Font.Medium : Font.Normal
                        font.italic: textBox.l.italic === true
                        horizontalAlignment: textBox.l.align === "Left" ? TextEdit.AlignLeft : textBox.l.align === "Right" ? TextEdit.AlignRight : TextEdit.AlignHCenter
                        // Paragraph text wraps in its box as the renderer does.
                        wrapMode: textBox.l.paragraph ? TextEdit.WrapAtWordBoundaryOrAnywhere : TextEdit.NoWrap
                        selectByMouse: true
                        cursorDelegate: Rectangle {
                            width: 2
                            color: "white"
                            SequentialAnimation on opacity {
                                loops: Animation.Infinite
                                running: editor.activeFocus
                                NumberAnimation { to: 1; duration: 0 }
                                PauseAnimation { duration: 500 }
                                NumberAnimation { to: 0; duration: 0 }
                                PauseAnimation { duration: 500 }
                            }
                        }
                        onTextChanged: {
                            if (!loading && textEditor.clipId !== 0 && textEditor.textLayer)
                                timeline.setString(textEditor.clipId, textEditor.textLayer.index, "text", text)
                        }
                        Keys.onShortcutOverride: (event) => {
                            // Typing keys stay in the box rather than firing shortcuts.
                            if (!(event.modifiers & Qt.ControlModifier) || event.key === Qt.Key_A || event.key === Qt.Key_C
                                    || event.key === Qt.Key_V || event.key === Qt.Key_X || event.key === Qt.Key_Period)
                                event.accepted = true
                        }
                        Keys.onEscapePressed: textEditor.finish()
                        Keys.onPressed: (event) => {
                            // Ctrl+. opens the emoji picker, as Windows' Win+.
                            if (event.key === Qt.Key_Period && (event.modifiers & Qt.ControlModifier)) {
                                textEditor.openEmoji()
                                event.accepted = true
                                return
                            }
                            // Ctrl+Enter finishes; Enter makes a new line.
                            if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && (event.modifiers & Qt.ControlModifier)) {
                                textEditor.finish()
                                event.accepted = true
                            }
                        }
                    }
                }
            }

            // Motion path: where Position travels, with its keyframes as
            // handles to drag, as in After Effects.
            Item {
                id: motionPath
                anchors.fill: parent
                // Over the transform box, so a key under the clip can still be
                // grabbed; only the handles take the mouse.
                z: 2
                visible: overlay.visible && pathData.points !== undefined
                property var pathData: ({})
                readonly property rect frame: view.frameRect
                readonly property real s: frame.height / Math.max(1, timeline.frameHeight)
                readonly property real sx: frame.width / Math.max(1, timeline.frameWidth) // wider with non-square pixels
                function refresh() {
                    const next = overlay.clipId && overlay.wanted ? timeline.motionPath(overlay.clipId) : ({})
                    // A new empty object on every edit would repaint the
                    // monitor-sized path canvas for nothing.
                    if (next.points === undefined && pathData.points === undefined && next.motionIndex === pathData.motionIndex)
                        return
                    pathData = next
                }
                // A key handle being dragged, in frame pixels: drawn there and
                // moved on release (an edit mid-drag rebuilds the handles).
                property real dragFrame: -1
                property point dragAt
                function finishDrag() {
                    const f = dragFrame, index = pathData.motionIndex
                    dragFrame = -1
                    if (f < 0)
                        return
                    timeline.moveKey(overlay.clipId, index, "x", f, f, dragAt.x - timeline.frameWidth / 2)
                    timeline.moveKey(overlay.clipId, index, "y", f, f, dragAt.y - timeline.frameHeight / 2)
                }
                Connections { target: timeline; function onChanged() { motionPath.refresh() } }
                Connections { target: overlay; function onClipIdChanged() { motionPath.refresh() } function onWantedChanged() { motionPath.refresh() } }
                onPathDataChanged: if (pathCanvas.visible) pathCanvas.requestPaint()
                onFrameChanged: if (pathCanvas.visible) pathCanvas.requestPaint()
                Canvas {
                    id: pathCanvas
                    // 1 x 1 while hidden: Qt repaints a Canvas on every size
                    // change, so the hidden path redrew on each resize step.
                    width: visible ? parent.width : 1
                    height: visible ? parent.height : 1
                    onVisibleChanged: if (visible) requestPaint()
                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.reset()
                        const pts = motionPath.pathData.points
                        if (!pts || pts.length < 2)
                            return
                        ctx.strokeStyle = "rgba(255,255,255,0.75)"
                        ctx.lineWidth = 1
                        ctx.setLineDash([3, 3])
                        ctx.beginPath()
                        const f = motionPath.frame, sc = motionPath.s, scx = motionPath.sx
                        ctx.moveTo(f.x + pts[0].x * scx, f.y + pts[0].y * sc)
                        for (let i = 1; i < pts.length; ++i)
                            ctx.lineTo(f.x + pts[i].x * scx, f.y + pts[i].y * sc)
                        ctx.stroke()
                        // Dots mark frames, closer together where motion is slow.
                        ctx.setLineDash([])
                        ctx.fillStyle = "rgba(255,255,255,0.5)"
                        for (const p of pts)
                            ctx.fillRect(f.x + p.x * scx - 1, f.y + p.y * sc - 1, 2, 2)
                        // Bezier keys' handles: a line through the key.
                        ctx.strokeStyle = "rgba(255,255,255,0.85)"
                        for (const k of motionPath.pathData.keys || []) {
                            if (!k.bezier)
                                continue
                            const h = motionPath.handleDrag && Math.abs(motionPath.handleDrag.frame - k.frame) < 0.5 ? motionPath.handleDrag : k
                            ctx.beginPath()
                            ctx.moveTo(f.x + h.inX * scx, f.y + h.inY * sc)
                            ctx.lineTo(f.x + k.x * scx, f.y + k.y * sc)
                            ctx.lineTo(f.x + h.outX * scx, f.y + h.outY * sc)
                            ctx.stroke()
                        }
                    }
                }
                // A path handle being dragged: its key's handles as they'll be
                // ({frame, inX, inY, outX, outY}), applied once a frame.
                property var handleDrag: null
                onHandleDragChanged: if (pathCanvas.visible) pathCanvas.requestPaint()
                Repeater {
                    model: motionPath.pathData.keys || []
                    Item {
                        id: handlePair
                        required property var modelData
                        visible: modelData.bezier === true
                        Repeater {
                            model: handlePair.visible ? ["in", "out"] : []
                            Rectangle {
                                id: handleKnob
                                required property string modelData
                                objectName: "motionHandle_" + modelData
                                readonly property var key: handlePair.modelData
                                readonly property var shown: motionPath.handleDrag && Math.abs(motionPath.handleDrag.frame - key.frame) < 0.5 ? motionPath.handleDrag : key
                                readonly property real hx: modelData === "in" ? shown.inX : shown.outX
                                readonly property real hy: modelData === "in" ? shown.inY : shown.outY
                                x: motionPath.frame.x + hx * motionPath.sx - 4
                                y: motionPath.frame.y + hy * motionPath.s - 4
                                width: 8; height: 8; radius: 4
                                color: "white"
                                border.color: "#202020"
                                MouseArea {
                                    anchors.fill: parent
                                    anchors.margins: -4
                                    cursorShape: Qt.SizeAllCursor
                                    MoveCursor {}
                                    preventStealing: true
                                    property point start
                                    property point from
                                    onPressed: (event) => {
                                        monitor.activate()
                                        start = mapToItem(monitor, event.x, event.y)
                                        from = Qt.point(handleKnob.hx, handleKnob.hy)
                                        timeline.beginGesture()
                                    }
                                    onPositionChanged: (event) => {
                                        if (!pressed)
                                            return
                                        const p = mapToItem(monitor, event.x, event.y)
                                        const x = from.x + (p.x - start.x) / motionPath.sx, y = from.y + (p.y - start.y) / motionPath.s
                                        const out = handleKnob.modelData === "out", broken = (event.modifiers & Qt.AltModifier) !== 0
                                        motionPath.queueHandle(handleKnob.key.frame, out, x, y, broken)
                                    }
                                    onReleased: { motionPath.flushHandle(); timeline.endGesture() }
                                    onCanceled: { motionPath.flushHandle(); timeline.endGesture() }
                                }
                            }
                        }
                    }
                }
                // Handle drags land at most once a frame.
                property var pendingHandle: null
                function queueHandle(frame, out, x, y, broken) {
                    pendingHandle = { frame: frame, out: out, x: x, y: y, broken: broken }
                    if (!handleTimer.running)
                        handleTimer.start()
                }
                function flushHandle() {
                    handleTimer.stop()
                    const h = pendingHandle
                    pendingHandle = null
                    if (h)
                        timeline.moveMotionHandle(overlay.clipId, h.frame, h.out, h.x, h.y, h.broken)
                }
                Timer { id: handleTimer; interval: 16; onTriggered: motionPath.flushHandle() }
                Repeater {
                    model: motionPath.pathData.keys || []
                    Rectangle {
                        id: keyHandle
                        objectName: "motionKey"
                        required property var modelData
                        readonly property bool dragged: motionPath.dragFrame >= 0 && Math.abs(modelData.frame - motionPath.dragFrame) < 0.5
                        x: motionPath.frame.x + (dragged ? motionPath.dragAt.x : modelData.x) * motionPath.sx - 5
                        y: motionPath.frame.y + (dragged ? motionPath.dragAt.y : modelData.y) * motionPath.s - 5
                        width: 10; height: 10
                        color: Math.abs(modelData.frame - program.position) < 0.5 ? Style.accent : "white"
                        border.color: "#202020"
                        MouseArea {
                            anchors.fill: parent
                            anchors.margins: -4
                            cursorShape: Qt.SizeAllCursor
                            MoveCursor {}
                            preventStealing: true
                            property point start
                            property real startX
                            property real startY
                            onPressed: (event) => {
                                monitor.activate()
                                start = mapToItem(monitor, event.x, event.y)
                                startX = keyHandle.modelData.x - timeline.frameWidth / 2
                                startY = keyHandle.modelData.y - timeline.frameHeight / 2
                            }
                            onPositionChanged: (event) => {
                                if (!pressed)
                                    return
                                const p = mapToItem(monitor, event.x, event.y)
                                motionPath.dragFrame = keyHandle.modelData.frame
                                motionPath.dragAt = Qt.point(startX + timeline.frameWidth / 2 + (p.x - start.x) / motionPath.sx,
                                                             startY + timeline.frameHeight / 2 + (p.y - start.y) / motionPath.s)
                            }
                            onReleased: motionPath.finishDrag()
                            // A drag that loses its grab drops the dragged key, not moves it later.
                            onCanceled: motionPath.dragFrame = -1
                            onDoubleClicked: program.seek(Math.round(keyHandle.modelData.frame))
                        }
                    }
                }
            }

            // Media dragged onto the Program Monitor: Premiere's edit
            // overlay. Each zone is an edit at the playhead (on the targeted
            // tracks, with the Source's In and Out when it comes from there):
            // Place On Top and Append Above along the top, Insert, Overwrite
            // (showing the source frame) and Replace across the middle, and
            // Append along the bottom.
            DropArea {
                id: editDrop
                objectName: "programEditOverlay"
                anchors.fill: parent
                z: 95
                enabled: !monitor.isSource
                keys: ["a1edit/media"]
                property string zone: ""
                readonly property var media: Ui.dragMedia
                readonly property bool usable: containsDrag && !!media && media.transition === undefined
                readonly property var zones: [
                    { id: "placeOnTop", label: qsTr("Place On Top"), x: 0, y: 0, w: 0.5, h: 0.22 },
                    { id: "appendAbove", label: qsTr("Append Above"), x: 0.5, y: 0, w: 0.5, h: 0.22 },
                    { id: "insert", label: qsTr("Insert"), x: 0, y: 0.22, w: 0.25, h: 0.56 },
                    { id: "overwrite", label: qsTr("Overwrite"), x: 0.25, y: 0.22, w: 0.5, h: 0.56 },
                    { id: "replace", label: qsTr("Replace"), x: 0.75, y: 0.22, w: 0.25, h: 0.56 },
                    { id: "append", label: qsTr("Append"), x: 0, y: 0.78, w: 1, h: 0.22 }
                ]
                function zoneAt(x, y) {
                    const u = x / width, v = y / height
                    const hit = zones.find(z => u >= z.x && u < z.x + z.w && v >= z.y && v < z.y + z.h)
                    return hit ? hit.id : "overwrite"
                }
                // The clip under the playhead on the highest track, picture first.
                function topClipAtPlayhead() {
                    // timeline.tracks runs top to bottom: V3, V2, V1, A1...
                    for (const t of timeline.tracks) {
                        const id = timeline.clipAt(t.index, program.position)
                        if (id)
                            return id
                    }
                    return 0
                }
                function perform(zone, media) {
                    const path = media.mediaPath || media.path
                    const inUs = media.inUs !== undefined ? media.inUs : -1
                    const outUs = media.outUs !== undefined ? media.outUs : -1
                    if (zone === "replace") {
                        const id = topClipAtPlayhead()
                        if (!id) {
                            Ui.toast(qsTr("No clip under the playhead to replace."))
                            return []
                        }
                        clipOps.replaceWithClip([id], path, Math.max(0, inUs), -1)
                        return [id]
                    }
                    const placed = timeline.dropEdit(zone, path, program.position, inUs, outUs, media.streams || 0)
                    // Insert, Overwrite and Append leave the playhead after the new clip.
                    if (placed.length > 0 && (zone === "insert" || zone === "overwrite" || zone === "append")) {
                        let end = 0
                        for (const id of placed) {
                            const c = timeline.clip(id)
                            end = Math.max(end, c.start + c.length)
                        }
                        program.seek(end)
                    }
                    return placed
                }
                onEntered: (drag) => { zone = zoneAt(drag.x, drag.y) }
                onPositionChanged: (drag) => { zone = zoneAt(drag.x, drag.y) }
                onExited: zone = ""
                onDropped: (drop) => {
                    const media = Ui.dragMedia
                    const at = zoneAt(drop.x, drop.y)
                    zone = ""
                    if (!media || media.transition !== undefined)
                        return
                    Ui.activePanel = "program"
                    perform(at, media)
                    drop.accept()
                }
                Repeater {
                    model: editDrop.usable ? editDrop.zones : []
                    Rectangle {
                        required property var modelData
                        readonly property bool hot: editDrop.zone === modelData.id
                        x: modelData.x * editDrop.width + 2
                        y: modelData.y * editDrop.height + 2
                        width: modelData.w * editDrop.width - 4
                        height: modelData.h * editDrop.height - 4
                        radius: 4
                        color: hot ? Qt.alpha(Style.accent, 0.6) : Qt.alpha(Qt.darker(Style.panel, 1.6), 0.78)
                        border.color: hot ? Style.strong : Qt.alpha(Style.accent, 0.8)
                        border.width: hot ? 2 : 1
                        // The source frame in the Overwrite zone.
                        Image {
                            visible: parent.modelData.id === "overwrite" && !!editDrop.media
                            anchors { horizontalCenter: parent.horizontalCenter; bottom: zoneLabel.top; bottomMargin: 6 }
                            width: Math.min(parent.width * 0.6, 220)
                            height: Math.min(parent.height - 40, width * 9 / 16)
                            fillMode: Image.PreserveAspectFit
                            asynchronous: true
                            source: visible && (editDrop.media.mediaPath || editDrop.media.path)
                                    ? "image://thumb/" + Math.max(0, editDrop.media.inUs || 0) + "/" + encodeURIComponent(editDrop.media.mediaPath || editDrop.media.path) : ""
                        }
                        Text {
                            id: zoneLabel
                            anchors.centerIn: parent
                            anchors.verticalCenterOffset: parent.modelData.id === "overwrite" ? parent.height * 0.25 : 0
                            text: parent.modelData.label
                            color: parent.hot ? Style.accentText : "white"
                            font.family: Style.font
                            font.pixelSize: Style.body + 2
                            font.weight: parent.hot ? Font.DemiBold : Font.Normal
                        }
                    }
                }
            }

            // Voice-over: the preroll countdown, then a recording tag, over
            // the Program Monitor's picture.
            Item {
                objectName: "voiceOverOverlay"
                anchors.fill: parent
                z: 90
                visible: !monitor.isSource
                readonly property var recorder: Ui.voiceOverRecorder
                Rectangle {
                    anchors.centerIn: parent
                    visible: !!parent.recorder && parent.recorder.waiting && parent.recorder.countdown > 0
                    width: 96
                    height: 96
                    radius: 48
                    color: Qt.rgba(0, 0, 0, 0.55)
                    border.color: Qt.rgba(1, 1, 1, 0.8)
                    border.width: 2
                    Text {
                        anchors.centerIn: parent
                        text: parent.parent.recorder ? parent.parent.recorder.countdown : ""
                        color: "white"
                        font.family: Style.font
                        font.pixelSize: 48
                        font.weight: Font.DemiBold
                        font.features: { "tnum": 1 }
                    }
                }
                Rectangle {
                    objectName: "recordingStop"
                    // A punch-in records through its preroll; the tag shows from In.
                    visible: voiceOver.recording && !(parent.recorder && parent.recorder.waiting)
                    x: 10
                    y: 10
                    width: recLabel.implicitWidth + 26 + 50
                    height: 22
                    radius: 11
                    color: stopMouse.containsMouse ? Qt.rgba(0.88, 0.28, 0.24, 0.85) : Qt.rgba(0, 0, 0, 0.6)
                    Rectangle { x: 8; anchors.verticalCenter: parent.verticalCenter; width: 8; height: 8; radius: stopMouse.containsMouse ? 1 : 4; color: stopMouse.containsMouse ? "white" : "#e0483e" }
                    MouseArea {
                        id: stopMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: if (Ui.voiceOverRecorder) Ui.voiceOverRecorder.stop()
                    }
                    Text {
                        id: recLabel
                        x: 20
                        anchors.verticalCenter: parent.verticalCenter
                        // Read only while it shows: hidden, it laid its text
                        // out again on every playhead step.
                        text: parent.visible && !monitor.isSource ? qsTr("Recording %1 · Stop").arg(timeline.timecode(Math.max(0, program.position - voiceOver.startFrame))) : ""
                        color: "white"
                        font.family: Style.font
                        font.pixelSize: Style.small
                    }
                    // The microphone's level, so a take that hears nothing
                    // shows it at once: green, amber near full, red at clip.
                    Rectangle {
                        objectName: "recordingLevel"
                        x: recLabel.x + recLabel.implicitWidth + 8
                        anchors.verticalCenter: parent.verticalCenter
                        width: 40
                        height: 4
                        radius: 2
                        color: Qt.rgba(1, 1, 1, 0.2)
                        Rectangle {
                            readonly property real db: voiceOver.level > 0 ? 20 * Math.log10(voiceOver.level) : -60
                            width: parent.width * Math.max(0, Math.min(1, (db + 60) / 60))
                            height: parent.height
                            radius: 2
                            color: db > -1 ? Style.danger : db > -9 ? Style.warning : Style.ok
                        }
                    }
                }
            }

            // Rulers and guides (View menu), under the transform handles.
            MonitorGuides {
                id: guideLayer
                anchors.fill: parent
                z: 40
                visible: !Ui.trimMode && (!monitor.isSource || session.sourcePath !== "")
                picture: view
                // The Source Monitor's own rulers, guides and grid, on the
                // clip's frame, its guides kept per clip.
                prefix: monitor.isSource ? "source" : "program"
                readonly property var sourceMedia: monitor.isSource && session.sourcePath !== "" ? (mediaPool.revision, mediaPool.offlineRevision, mediaPool.get(session.sourcePath)) : null
                frameWidth: monitor.isSource ? (sourceMedia && sourceMedia.mediaWidth > 0 ? sourceMedia.mediaWidth : timeline.frameWidth) : timeline.frameWidth
                frameHeight: monitor.isSource ? (sourceMedia && sourceMedia.mediaHeight > 0 ? sourceMedia.mediaHeight : timeline.frameHeight) : timeline.frameHeight
                storeKey: monitor.isSource ? "guides:source:" + session.sourcePath : "guides:" + timeline.activeSequence
            }
            // Platform safe zones (View menu) and the zoom block being edited
            // from a clip's zoom lane (SafeZoneOverlay.qml, ZoomOverlay.qml).
            SafeZoneOverlay {
                anchors.fill: parent
                z: 41
                visible: !monitor.isSource && !Ui.trimMode && m !== null
                picture: view
            }
            // With Safe Margins on, a broadcast caption track's own safe
            // area (Teletext's 4:3 page, the 608/708 and Open Subtitling
            // 80%), where its captions are kept.
            Rectangle {
                id: captionSafe
                objectName: "captionSafeArea"
                readonly property var track: !monitor.isSource && Ui.safeMargins ? timeline.captionTracks[timeline.activeCaptionTrack] || null : null
                readonly property var safe: track && track.format !== "subtitle" ? (timeline.captionFormatInfo(track.format).safe || null) : null
                visible: safe !== null && !Ui.trimMode
                z: 41
                x: safe ? view.frameRect.x + safe.x * view.frameRect.width : 0
                y: safe ? view.frameRect.y + safe.y * view.frameRect.height : 0
                width: safe ? safe.width * view.frameRect.width : 0
                height: safe ? safe.height * view.frameRect.height : 0
                color: "transparent"
                border.color: Qt.rgba(1, 0.82, 0.3, 0.8)
                border.width: 1
                Text {
                    x: 4; y: 2
                    text: qsTr("Caption safe")
                    color: Qt.rgba(1, 0.82, 0.3, 0.9)
                    font.pixelSize: Style.small
                }
            }
            // Before/After split (View > Before/After Split, or one effect from
            // its Effect Controls menu): the line between the two pictures.
            Loader {
                objectName: monitor.isSource ? "" : "compareSplit"
                anchors.fill: parent
                z: 44
                active: !monitor.isSource && monitor.player.compare && !Ui.trimMode
                sourceComponent: Component { CompareSplit { picture: view; player: monitor.player } }
            }
            Loader {
                objectName: monitor.isSource ? "" : "zoomOverlay"
                anchors.fill: parent
                z: 45
                active: !monitor.isSource && typeof screenTools !== "undefined" && screenTools.editing.clipId > 0
                sourceComponent: Component { ZoomOverlay { picture: view } }
            }

            // Credit roll Document View (Premiere 25): with a rolling title
            // selected under the playhead, a scroll bar on the picture's
            // right edge scrolls through the roll (dragging it moves the
            // playhead along the roll's travel). The range is read when the
            // selection or the timeline changes, not on every frame.
            Item {
                id: rollBar
                objectName: "rollDocumentBar"
                property int clipId: 0
                property var range: ({})
                // The thumb's share of the bar: measured (a text layout) when
                // the pointer reaches the bar, -1 until then.
                property real share: -1
                function update() {
                    clipId = monitor.isSource ? 0 : timeline.singleSelectedTitle
                    range = clipId ? timeline.rollRange(clipId) : ({})
                    share = -1
                }
                function measure() {
                    if (share < 0 && clipId)
                        share = timeline.rollRange(clipId, true).view || 1
                }
                Connections { target: monitor.isSource ? null : timeline; function onSelectionChanged() { rollBar.update() } function onChanged() { rollBar.update() } }
                Component.onCompleted: update()
                readonly property bool inside: range.start !== undefined && program.position >= range.start - 1 && program.position <= range.end + 1
                visible: !monitor.isSource && range.start !== undefined && inside
                x: view.frameRect.x + view.frameRect.width - width - 4
                y: view.frameRect.y + 4
                width: 10
                height: Math.max(40, view.frameRect.height - 8)
                z: 44
                readonly property real fraction: range.start !== undefined ? Math.max(0, Math.min(1, (program.position - range.start) / Math.max(1, range.end - range.start))) : 0
                readonly property real thumbHeight: share > 0 ? Math.max(16, height * share) : 24
                function seekTo(y) {
                    const thumb = thumbHeight
                    const f = Math.max(0, Math.min(1, (y - thumb / 2) / Math.max(1, height - thumb)))
                    program.seek(Math.round(range.start + f * (range.end - range.start)))
                }
                Rectangle { anchors.fill: parent; radius: 5; color: Qt.rgba(0, 0, 0, 0.35) }
                Rectangle {
                    objectName: "rollDocumentThumb"
                    x: 1
                    width: parent.width - 2
                    height: rollBar.thumbHeight
                    y: (parent.height - height) * rollBar.fraction
                    radius: 4
                    color: rollArea.pressed ? Style.accent : Qt.rgba(1, 1, 1, 0.7)
                }
                MouseArea {
                    id: rollArea
                    anchors.fill: parent
                    hoverEnabled: true
                    preventStealing: true
                    onContainsMouseChanged: if (containsMouse) rollBar.measure()
                    onPressed: (event) => { rollBar.measure(); rollBar.seekTo(event.y) }
                    onPositionChanged: (event) => { if (pressed) rollBar.seekTo(event.y) }
                }
                PTip { visible: rollArea.containsMouse; text: qsTr("Scroll through the roll") }
            }

            // The selected clip's Opacity mask: its outline, its points to
            // drag, its center to move it by; and Free Draw Bezier, where
            // clicks lay down a new path (click the first point, double-click
            // or Enter to close it, Escape to stop).
            Item {
                id: maskOverlay
                // Moving, scaling or turning the mask: on this frame (a key
                // there when animated), or with Ui.maskClipLevel every key
                // shifted alike (Premiere 26's clip-level adjustment).
                function setShape(clip, index, values, text) {
                    return Ui.maskClipLevel ? timeline.offsetParams(clip, index, values, program.position, text)
                                            : timeline.setParams(clip, index, values, program.position, text)
                }
                objectName: "maskOverlay"
                anchors.fill: parent
                z: 60
                readonly property int clipId: Ui.maskDrawClip > 0 ? Ui.maskDrawClip
                                            : Ui.maskClip === timeline.styleClipId && Ui.maskEffect >= 0 ? Ui.maskClip
                                            : timeline.selection.length > 0 ? timeline.objectMaskTarget(restAt) : 0
                // The playhead while it rests: the overlay is hidden during
                // playback, so it doesn't look a clip up on every frame or
                // compose the frame at each cut it crosses.
                property int restAt: 0
                Component.onCompleted: restAt = program.position
                readonly property bool drawing: Ui.maskDrawClip > 0
                // While a shape/object mask-creation tool is active, hide edit handles
                // so drawing a second mask over an existing one doesn't grab the first.
                // Pen tools keep vertex/handle editing live on the finished path.
                readonly property bool maskCreateTool: Ui.tool === "opacityEllipse" || Ui.tool === "opacityRect"
                                                    || Ui.tool === "maskEllipse" || Ui.tool === "maskRect"
                                                    || Ui.tool === "objectMask"
                readonly property int effect: Ui.maskClip === clipId ? Ui.maskEffect : -1
                // Which of its masks: the one picked, else its first.
                readonly property int pickedSlot: Ui.maskClip === clipId ? Ui.maskSlot : 1
                property int slot: 1
                onEffectChanged: refresh()
                onPickedSlotChanged: refresh()
                property var geo: noGeo
                property var info: noInfo
                // No mask: these two, kept, so a scrub over a clip without
                // one doesn't hand the outline and handle bindings a new
                // empty object (and re-run them) on every step.
                readonly property var noGeo: ({})
                readonly property var noInfo: ({ shape: 0 })
                function clearMask() {
                    if (geo !== noGeo)
                        geo = noGeo
                    if (info !== noInfo)
                        info = noInfo
                    infoText = ""
                }
                property var drawn: []
                // Points Undo took back while drawing, for Redo.
                property var undone: []
                onDrawnChanged: { monitor.syncDrawn(); canvas.requestPaint() }
                onUndoneChanged: monitor.syncDrawn()
                property int dragPoint: -1
                property point dragAt
                // The vertex last pressed: its handles (and the facing ones of
                // its neighbours) show, as Illustrator shows a picked anchor's.
                property int selectedPoint: -1
                // Several vertices picked (Shift-click adds): a drag on any of
                // them moves them all.
                property var selectedPoints: []
                onSlotChanged: { selectedPoint = -1; selectedPoints = []; boxToggled = false }
                // Bounding box mode (Premiere 26): a double-click inside the
                // mask swaps its vertices for a box with eight handles that
                // scale it on one axis (sides) or both (corners), Shift in
                // proportion, Alt from the center; just past a corner turns
                // it. Ellipses start in it.
                property bool boxToggled: false
                // The graphics Pen edits an existing outline until a new graphic starts.
                readonly property bool penEdit: Ui.tool === "pen" && !monitor.penPoints.length
                readonly property bool boxMode: !penEdit && (info.shape === 1 ? !boxToggled : boxToggled)
                // The mask's box in layer pixels: center, size, turn.
                function boxFrame() {
                    const c = info.center || { x: 0.5, y: 0.5 }
                    return { cx: c.x * geo.w, cy: c.y * geo.h, w: maskValue("Width") / 100 * geo.w, h: maskValue("Height") / 100 * geo.h,
                             a: maskRotation * Math.PI / 180 }
                }
                // Box handle (hx, hy each -1, 0 or 1) in this item's pixels.
                function boxPoint(f, hx, hy) {
                    const lx = hx * f.w / 2, ly = hy * f.h / 2, c = Math.cos(f.a), sn = Math.sin(f.a)
                    return toView((f.cx + c * lx - sn * ly) / geo.w, (f.cy + sn * lx + c * ly) / geo.h)
                }
                readonly property var boxHandles: [[-1, -1], [0, -1], [1, -1], [1, 0], [1, 1], [0, 1], [-1, 1], [-1, 0]]
                // The handle under (x, y) as [hx, hy], "rotate" just past a
                // corner, or null.
                function hitBox(x, y) {
                    if (!boxMode || !geo.w)
                        return null
                    const f = boxFrame()
                    for (const h of boxHandles) {
                        const q = boxPoint(f, h[0], h[1])
                        if (Math.abs(q.x - x) <= 6 && Math.abs(q.y - y) <= 6)
                            return h
                    }
                    for (const h of boxHandles) {
                        if (h[0] === 0 || h[1] === 0)
                            continue
                        const q = boxPoint(f, h[0], h[1])
                        const d = Math.hypot(q.x - x, q.y - y)
                        if (d > 6 && d <= 20 && !inside(x, y))
                            return "rotate"
                    }
                    return null
                }
                // A mask value (Width, Height...) of the shown mask now.
                // Read from C++ (timeline.clip() turned the whole clip, every
                // effect and key, into JS for one number).
                function maskValue(k) {
                    if (clipId <= 0 || fxIndex < 0)
                        return 0
                    const key = Ui.maskKey(slot, k)
                    const got = timeline.effectValues(clipId, fxIndex, [key])
                    return got.index === fxIndex ? got.values[key] : 0
                }
                onSelectedPointChanged: canvas.requestPaint()
                // The Pen while drawing: the pointer (for the segment to it),
                // whether a press is pulling the last point's handles.
                property point hoverAt: Qt.point(-1, -1)
                property bool penPulling: false
                // A handle tip `side` (0 in, 1 out) of shown vertex `i`, in
                // this item's pixels; null when it has none to show.
                function handleTip(i, side) {
                    const p = (info.points || [])[i]
                    if (!p || !info.curved || !p.in)
                        return null
                    const t = side === 0 ? p.in : p.out
                    const a = toView(p.x, p.y), b = toView(t.x, t.y)
                    return Math.hypot(b.x - a.x, b.y - a.y) < 0.5 ? null : b
                }
                // The handles on show: the picked vertex's both, the in of the
                // next and the out of the one before.
                function shownHandles() {
                    const n = (info.points || []).length, i = selectedPoint
                    if (i < 0 || i >= n)
                        return []
                    return [[i, 0], [i, 1], [(i + 1) % n, 0], [(i - 1 + n) % n, 1]]
                }
                // A drag on the mask (a vertex, its inside, the center, the
                // feather or expansion handle): edits land at most once a
                // frame, the whole drag one undo step.
                property bool dragging: false
                property string lastGeoKey: ""
                function geoKey() { return timeline.layerPlaceKey(clipId, program.position) }
                property var pendingEdit: null
                function beginDrag() { dragging = true; timeline.beginGesture() }
                function queue(edit) { pendingEdit = edit; if (!editTimer.running) editTimer.start() }
                function applyPending() {
                    const e = pendingEdit
                    pendingEdit = null
                    if (e)
                        e()
                }
                function endDrag() {
                    editTimer.stop()
                    applyPending()
                    timeline.endGesture()
                    dragging = false
                    refresh()
                }
                Timer { id: editTimer; interval: 16; onTriggered: maskOverlay.applyPending() }
                // The mask's effect, its feather and expansion (layer pixels).
                property int fxIndex: -1
                property real feather: 0
                property real expansion: 0
                property real maskRotation: 0
                function readValues() {
                    const keys = [Ui.maskKey(slot, "Feather"), Ui.maskKey(slot, "Expansion"), Ui.maskKey(slot, "Rotation")]
                    const got = clipId > 0 ? timeline.effectValues(clipId, effect, keys) : { index: -1, values: {} }
                    fxIndex = got.index
                    feather = got.values[keys[0]] || 0
                    expansion = got.values[keys[1]] || 0
                    maskRotation = got.values[keys[2]] || 0
                }
                // The outline in this item's pixels, its centre and its top.
                // Explicitly read view.frameRect/x/y so QML re-evaluates on
                // every monitor zoom, pan, or panel resize (#57).
                readonly property var viewOutline: {
                    view.frameRect; view.x; view.y
                    return (info.outline || []).map(p => toView(p.x, p.y))
                }
                // The vertices in this item's pixels, mapped once per change;
                // each handle gets its place only when it moved (bound, all 64
                // of a path's re-ran their mapping on every drag step).
                readonly property var viewPoints: {
                    view.frameRect; view.x; view.y
                    return (info.points || []).map(p => toView(p.x, p.y))
                }
                onViewPointsChanged: syncHandles()
                onDragAtChanged: syncHandles()
                onDraggingChanged: syncHandles()
                function syncHandle(item, i) {
                    const dragged = dragging && dragPoint >= 0 && editMouse.what === "point" && (info.shape === 1 ? i * 2 : i) === dragPoint
                    const at = dragged ? dragAt : i < viewPoints.length ? viewPoints[i] : Qt.point(-100, -100)
                    if (item.at.x !== at.x || item.at.y !== at.y)
                        item.at = at
                }
                function syncHandles() {
                    for (let i = 0; i < pointHandles.count; ++i) {
                        const item = pointHandles.itemAt(i)
                        if (item)
                            syncHandle(item, i)
                    }
                }
                readonly property point viewCenter: {
                    view.frameRect; view.x; view.y
                    return info.center ? toView(info.center.x, info.center.y) : Qt.point(0, 0)
                }
                readonly property point viewTop: {
                    let best = Qt.point(0, 0), y = 1e9
                    for (const q of viewOutline)
                        if (q.y < y) { y = q.y; best = q }
                    return best
                }
                function inside(x, y) {
                    const pts = viewOutline
                    let hit = false
                    for (let i = 0, j = pts.length - 1; i < pts.length; j = i++)
                        if ((pts[i].y > y) !== (pts[j].y > y) && x < (pts[j].x - pts[i].x) * (y - pts[i].y) / (pts[j].y - pts[i].y) + pts[i].x)
                            hit = !hit
                    return hit
                }
                function nearPath(x, y, within) {
                    const pts = viewOutline
                    for (let i = 0; i < pts.length; ++i) {
                        const a = pts[i], b = pts[(i + 1) % pts.length]
                        const dx = b.x - a.x, dy = b.y - a.y, len = dx * dx + dy * dy
                        const t = len > 0 ? Math.max(0, Math.min(1, ((x - a.x) * dx + (y - a.y) * dy) / len)) : 0
                        if (Math.hypot(x - a.x - dx * t, y - a.y - dy * t) <= within)
                            return true
                    }
                    return false
                }
                visible: !monitor.isSource && !program.playing && !Ui.trimMode && clipId > 0 && (drawing || (info.shape > 0 && ((timeline.selectionCount, timeline.isSelected(clipId)) || clipId === timeline.styleClipId)))
                function refresh() {
                    if (program.playing && !drawing)
                        return // hidden while playing; refreshed when it stops
                    if (monitor.isSource || clipId <= 0) {
                        clearMask()
                        return
                    }
                    // Placing the layer composes the frame (opening and
                    // decoding its media), too slow for every scrub step: only
                    // a clip with a mask, or one being drawn, needs it.
                    // The picked mask, or the effect's first when that one's gone.
                    if (drawing) {
                        slot = pickedSlot
                    } else {
                        const used = timeline.masksOf(clipId, effect)
                        slot = used.indexOf(pickedSlot) >= 0 ? pickedSlot : used.length > 0 ? used[0] : pickedSlot
                    }
                    // With the layer's place known for this frame the
                    // outline is read once, at its size.
                    const key = dragging && geo.w ? lastGeoKey : geoKey()
                    const placed = !!geo.w && key === lastGeoKey
                    const early = placed ? timeline.maskOutline(clipId, program.position, geo.w, geo.h, effect, slot)
                                         : timeline.maskOutline(clipId, program.position, 1000, 1000, effect, slot)
                    if (!drawing && !(early.shape > 0)) {
                        clearMask()
                        // Cleared once: repainting the empty, monitor-sized
                        // canvas on every edit and click cost each one a copy
                        // of the whole bitmap.
                        if (canvas.showing) {
                            canvas.showing = false
                            canvas.requestPaint()
                        }
                        return
                    }
                    // Mid-drag only the mask changes: the layer's place (which
                    // composes the frame) is kept from the drag's start.
                    if (!dragging || !geo.w) {
                        // The layer's place depends on the clip's own effects
                        // (all but its masks) and, only where those are
                        // keyframed, on the frame: scrubbing a still layer or
                        // an edit elsewhere keeps the last one.
                        if (key !== lastGeoKey || !geo.w) {
                            // The same place (most keyframed effects don't
                            // move the layer) keeps the object: the outline
                            // and handle bindings read it.
                            const g = timeline.layerGeometry(clipId, program.position)
                            if (!sameGeo(g, geo))
                                geo = g
                            lastGeoKey = key
                        }
                    }
                    // An outline as it was (a playhead step over a still
                    // mask) keeps the handles and the canvas as drawn.
                    const next = placed ? early : geo.w ? timeline.maskOutline(clipId, program.position, geo.w, geo.h, effect, slot) : ({ shape: 0 })
                    const text = JSON.stringify(next)
                    const moved = text !== infoText || geo !== paintedGeo || !canvas.showing
                    if (text !== infoText) {
                        info = next
                        infoText = text
                    }
                    const prevFeather = feather, prevExpansion = expansion, prevRotation = maskRotation
                    readValues()
                    const valuesMoved = prevFeather !== feather || prevExpansion !== expansion || prevRotation !== maskRotation
                    if (moved || valuesMoved) {
                        paintedGeo = geo
                        canvas.showing = true
                        canvas.requestPaint()
                    }
                }
                property string infoText: ""
                property var paintedGeo: null
                function sameGeo(a, b) {
                    for (const k of ["cx", "cy", "w", "h", "rotation", "ax", "ay"])
                        if (a[k] !== b[k])
                            return false
                    return true
                }
                onClipIdChanged: { boxToggled = false; refresh() }
                onDrawingChanged: { drawn = []; undone = []; monitor.syncDrawn(); refresh() }
                Connections { target: timeline; function onChanged() { maskOverlay.refresh() } function onSelectionChanged() { maskOverlay.refresh() } }
                Connections {
                    target: program
                    function onPositionChanged() { if (!program.playing) { maskOverlay.restAt = program.position; maskOverlay.refresh() } }
                    function onPlayingChanged() { if (!program.playing) { maskOverlay.restAt = program.position; maskOverlay.refresh() } }
                }
                readonly property real s: view.frameRect.height / Math.max(1, timeline.frameHeight)
                readonly property real sx: view.frameRect.width / Math.max(1, timeline.frameWidth) // wider with non-square pixels
                // Layer fractions to this item's pixels, and back.
                function toView(u, v) {
                    const g = geo
                    if (!g.w)
                        return Qt.point(0, 0)
                    const dx = (u - 0.5) * g.w - g.ax, dy = (v - 0.5) * g.h - g.ay
                    const a = g.rotation * Math.PI / 180, c = Math.cos(a), sn = Math.sin(a)
                    const px = g.cx + g.ax + c * dx - sn * dy, py = g.cy + g.ay + sn * dx + c * dy
                    return Qt.point(view.x + view.frameRect.x + px * sx, view.y + view.frameRect.y + py * s)
                }
                function toLayer(x, y) {
                    const g = geo
                    const px = (x - view.x - view.frameRect.x) / sx - g.cx - g.ax, py = (y - view.y - view.frameRect.y) / s - g.cy - g.ay
                    const a = -g.rotation * Math.PI / 180, c = Math.cos(a), sn = Math.sin(a)
                    const lx = c * px - sn * py + g.ax, ly = sn * px + c * py + g.ay
                    return Qt.point(lx / g.w + 0.5, ly / g.h + 0.5)
                }
                // Every point goes with its handles (zero for a clicked corner),
                // so clicks draw straight sides and drags curves, as the Pen
                // does in Illustrator.
                function finishDrawing() {
                    if (drawn.length >= 3)
                        timeline.setMaskPoints(clipId, program.position,
                                               drawn.map(p => ({ x: p.x, y: p.y, hx: p.hx || 0, hy: p.hy || 0, ix: p.ix || 0, iy: p.iy || 0 })),
                                               4, effect, slot)
                    Ui.maskDrawClip = 0
                }
                // While drawing, these keys are the Pen's: claim them before the
                // app-wide shortcuts (Return renders In to Out, Backspace and
                // Delete clear the selection) take them.
                Keys.onShortcutOverride: (event) => {
                    if (drawing && (event.key === Qt.Key_Return || event.key === Qt.Key_Enter || event.key === Qt.Key_Escape
                                    || event.key === Qt.Key_Backspace || event.key === Qt.Key_Delete))
                        event.accepted = true
                }
                Keys.onReturnPressed: finishDrawing()
                Keys.onEnterPressed: finishDrawing()
                Keys.onEscapePressed: Ui.maskDrawClip = 0
                // Backspace takes the last point back while drawing.
                Keys.onPressed: (event) => {
                    if (drawing && (event.key === Qt.Key_Backspace || event.key === Qt.Key_Delete) && drawn.length > 0) {
                        drawn = drawn.slice(0, -1)
                        canvas.requestPaint()
                        event.accepted = true
                    }
                }
                Canvas {
                    id: canvas
                    // 1 x 1 while hidden, as the motion path's canvas.
                    width: visible ? parent.width : 1
                    height: visible ? parent.height : 1
                    onVisibleChanged: if (visible) requestPaint()
                    // The picture moved (zoom, pan, a resized panel): drawn
                    // again where it is now. The outline and its box stayed
                    // where they were drawn while the frame shrank away.
                    Connections {
                        target: view
                        function onFrameRectChanged() {
                            maskOverlay.syncHandles()
                            if (canvas.visible && (maskOverlay.geo.w || maskOverlay.drawing))
                                canvas.requestPaint()
                        }
                    }
                    property bool showing: true // drawn on (or not yet cleared)
                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.reset()
                        const o = maskOverlay
                        if (!o.geo.w)
                            return
                        ctx.lineWidth = 1.5
                        ctx.strokeStyle = "#f5c518"
                        const line = (pts, close) => {
                            if (pts.length < 2)
                                return
                            ctx.beginPath()
                            pts.forEach((p, i) => { const q = o.toView(p.x, p.y); if (i === 0) ctx.moveTo(q.x, q.y); else ctx.lineTo(q.x, q.y) })
                            if (close)
                                ctx.closePath()
                            ctx.stroke()
                        }
                        if (o.drawing) {
                            const d = o.drawn
                            const v = (p, dx, dy) => o.toView(p.x + (dx || 0), p.y + (dy || 0))
                            if (d.length > 0) {
                                ctx.beginPath()
                                const first = v(d[0])
                                ctx.moveTo(first.x, first.y)
                                for (let i = 1; i < d.length; ++i) {
                                    const a = d[i - 1], b = d[i]
                                    const c1 = v(a, a.hx, a.hy), c2 = v(b, b.ix, b.iy), e = v(b)
                                    ctx.bezierCurveTo(c1.x, c1.y, c2.x, c2.y, e.x, e.y)
                                }
                                ctx.stroke()
                                // The segment the next click would add, dashed.
                                if (!o.penPulling && o.hoverAt.x >= 0) {
                                    const last = d[d.length - 1], c1 = v(last, last.hx, last.hy), q = v(last)
                                    ctx.setLineDash([4, 3])
                                    ctx.beginPath()
                                    ctx.moveTo(q.x, q.y)
                                    ctx.bezierCurveTo(c1.x, c1.y, o.hoverAt.x, o.hoverAt.y, o.hoverAt.x, o.hoverAt.y)
                                    ctx.stroke()
                                    ctx.setLineDash([])
                                }
                                // The last point's handles while it's pulled.
                                const last = d[d.length - 1]
                                if (last.hx || last.hy || last.ix || last.iy) {
                                    const q = v(last), h1 = v(last, last.hx, last.hy), h0 = v(last, last.ix, last.iy)
                                    ctx.lineWidth = 1
                                    ctx.beginPath()
                                    ctx.moveTo(h0.x, h0.y); ctx.lineTo(q.x, q.y); ctx.lineTo(h1.x, h1.y)
                                    ctx.stroke()
                                    ctx.fillStyle = "white"
                                    for (const h of [h0, h1]) {
                                        ctx.beginPath(); ctx.arc(h.x, h.y, 3.5, 0, 2 * Math.PI); ctx.fill(); ctx.stroke()
                                    }
                                }
                            }
                            return
                        }
                        const pts = o.viewOutline
                        if (pts.length < 2)
                            return
                        const path = (list) => {
                            ctx.beginPath()
                            list.forEach((q, i) => { if (i === 0) ctx.moveTo(q.x, q.y); else ctx.lineTo(q.x, q.y) })
                            ctx.closePath()
                        }
                        // Mask Overlay: the inside tinted, or the outside darkened.
                        const overlay = prefs.maskOverlayMode || "outline"
                        if (overlay === "fill") {
                            ctx.fillStyle = "rgba(245,197,24,0.22)"
                            path(pts)
                            ctx.fill()
                        } else if (overlay === "dim") {
                            ctx.fillStyle = "rgba(0,0,0,0.55)"
                            ctx.beginPath()
                            ctx.rect(0, 0, canvas.width, canvas.height)
                            pts.forEach((q, i) => { if (i === 0) ctx.moveTo(q.x, q.y); else ctx.lineTo(q.x, q.y) })
                            ctx.closePath()
                            ctx.fillRule = Qt.OddEvenFill
                            ctx.fill()
                        }
                        // A dark edge under the line keeps it readable on any picture.
                        ctx.strokeStyle = "rgba(0,0,0,0.55)"
                        ctx.lineWidth = 3
                        path(pts)
                        ctx.stroke()
                        ctx.strokeStyle = "#f5c518"
                        ctx.lineWidth = 1.5
                        path(pts)
                        ctx.stroke()
                        // Expansion boundary (when non-zero) and dashed feather reach,
                        // clamped cleanly so negative expansion never flips vertices past center.
                        const offsetPts = (deltaPx) => {
                            const c = o.viewCenter
                            return pts.map(q => {
                                const dx = q.x - c.x, dy = q.y - c.y, l = Math.max(1, Math.hypot(dx, dy))
                                const nextL = Math.max(1, l + deltaPx)
                                return Qt.point(c.x + dx * nextL / l, c.y + dy * nextL / l)
                            })
                        }
                        if (Math.abs(o.expansion * o.s) > 1) {
                            ctx.strokeStyle = "rgba(245,197,24,0.6)"
                            ctx.setLineDash([2, 2])
                            ctx.lineWidth = 1
                            path(offsetPts(o.expansion * o.s))
                            ctx.stroke()
                            ctx.setLineDash([])
                            ctx.strokeStyle = "#f5c518"
                        }
                        const featherReach = o.feather * o.s
                        if (featherReach > 1) {
                            ctx.setLineDash([4, 3])
                            ctx.lineWidth = 1
                            path(offsetPts(o.expansion * o.s + featherReach))
                            ctx.stroke()
                            ctx.setLineDash([])
                        }
                        // Bounding box mode: the box and its eight square handles.
                        if (o.boxMode) {
                            const f = o.boxFrame()
                            const corners = [[-1, -1], [1, -1], [1, 1], [-1, 1]].map(h => o.boxPoint(f, h[0], h[1]))
                            ctx.lineWidth = 1
                            ctx.strokeStyle = "#f5c518"
                            path(corners)
                            ctx.stroke()
                            ctx.fillStyle = "white"
                            for (const h of o.boxHandles) {
                                const q = o.boxPoint(f, h[0], h[1])
                                ctx.fillRect(q.x - 4, q.y - 4, 8, 8)
                                ctx.strokeRect(q.x - 4, q.y - 4, 8, 8)
                            }
                            return
                        }
                        // The picked vertex's curve handles: a line to each tip
                        // and a round knob, Illustrator's look.
                        const shown = o.shownHandles()
                        ctx.lineWidth = 1
                        ctx.strokeStyle = "#f5c518"
                        ctx.fillStyle = "white"
                        for (const [i, side] of shown) {
                            const tip = o.handleTip(i, side)
                            if (!tip)
                                continue
                            const p = o.info.points[i], a = o.toView(p.x, p.y)
                            ctx.beginPath(); ctx.moveTo(a.x, a.y); ctx.lineTo(tip.x, tip.y); ctx.stroke()
                            ctx.beginPath(); ctx.arc(tip.x, tip.y, 3.5, 0, 2 * Math.PI); ctx.fill(); ctx.stroke()
                        }
                    }
                }
                // Drawing, as Illustrator's Pen: a click puts a corner, a drag
                // pulls the point's handles out both ways (Alt then bends the
                // out handle alone, Shift keeps it to 45 degrees); clicking the
                // first point closes the path, as does Enter or a double-click;
                // Backspace takes the last point back, Esc gives up.
                MouseArea {
                    id: penArea
                    objectName: "maskPenArea"
                    anchors.fill: parent
                    visible: maskOverlay.drawing
                    hoverEnabled: true
                    readonly property bool overFirst: {
                        const d = maskOverlay.drawn
                        if (d.length < 3 || maskOverlay.hoverAt.x < 0)
                            return false
                        const first = maskOverlay.toView(d[0].x, d[0].y)
                        return Math.hypot(first.x - maskOverlay.hoverAt.x, first.y - maskOverlay.hoverAt.y) < 8
                    }
                    cursorShape: Qt.CrossCursor
                    property point pressAt
                    onExited: { maskOverlay.hoverAt = Qt.point(-1, -1); canvas.requestPaint() }
                    onPressed: (event) => {
                        maskOverlay.forceActiveFocus()
                        maskOverlay.hoverAt = Qt.point(event.x, event.y)
                        if (overFirst) {
                            maskOverlay.finishDrawing()
                            return
                        }
                        // Shift: a straight segment from the last point, in
                        // 45 degree steps.
                        let at = Qt.point(event.x, event.y)
                        const d0 = maskOverlay.drawn
                        if ((event.modifiers & Qt.ShiftModifier) && d0.length > 0) {
                            const prev = maskOverlay.toView(d0[d0.length - 1].x, d0[d0.length - 1].y)
                            const dx = at.x - prev.x, dy = at.y - prev.y, l = Math.hypot(dx, dy)
                            const angle = Math.round(Math.atan2(dy, dx) / (Math.PI / 4)) * (Math.PI / 4)
                            at = Qt.point(prev.x + Math.cos(angle) * l, prev.y + Math.sin(angle) * l)
                        }
                        const p = maskOverlay.toLayer(at.x, at.y)
                        maskOverlay.undone = []
                        maskOverlay.drawn = maskOverlay.drawn.concat([{ x: p.x, y: p.y, hx: 0, hy: 0, ix: 0, iy: 0 }])
                        pressAt = at
                        maskOverlay.penPulling = true
                        canvas.showing = true
                        canvas.requestPaint()
                    }
                    onPositionChanged: (event) => {
                        maskOverlay.hoverAt = Qt.point(event.x, event.y)
                        if (!pressed || !maskOverlay.penPulling || maskOverlay.drawn.length === 0) {
                            canvas.requestPaint()
                            return
                        }
                        let dx = event.x - pressAt.x, dy = event.y - pressAt.y
                        if (Math.hypot(dx, dy) < 3) {
                            dx = 0; dy = 0
                        } else if (event.modifiers & Qt.ShiftModifier) {
                            const a = Math.round(Math.atan2(dy, dx) / (Math.PI / 4)) * (Math.PI / 4), l = Math.hypot(dx, dy)
                            dx = Math.cos(a) * l; dy = Math.sin(a) * l
                        }
                        const d = maskOverlay.drawn.slice()
                        const last = Object.assign({}, d[d.length - 1])
                        const tip = maskOverlay.toLayer(pressAt.x + dx, pressAt.y + dy)
                        last.hx = tip.x - last.x
                        last.hy = tip.y - last.y
                        if (!(event.modifiers & Qt.AltModifier)) {
                            last.ix = -last.hx
                            last.iy = -last.hy
                        }
                        d[d.length - 1] = last
                        maskOverlay.drawn = d
                        canvas.requestPaint()
                    }
                    onReleased: maskOverlay.penPulling = false
                    onDoubleClicked: {
                        // The double-click's second press added a point on the last.
                        const d = maskOverlay.drawn
                        if (d.length >= 2) {
                            const a = maskOverlay.toView(d[d.length - 1].x, d[d.length - 1].y), b = maskOverlay.toView(d[d.length - 2].x, d[d.length - 2].y)
                            if (Math.hypot(a.x - b.x, a.y - b.y) < 4)
                                maskOverlay.drawn = d.slice(0, -1)
                        }
                        maskOverlay.finishDrawing()
                    }
                }
                // The first point grows a ring while the pointer is on it: a
                // click there closes the path.
                Rectangle {
                    visible: penArea.visible && penArea.overFirst
                    readonly property point at: maskOverlay.drawn.length > 0 ? maskOverlay.toView(maskOverlay.drawn[0].x, maskOverlay.drawn[0].y) : Qt.point(-100, -100)
                    x: at.x - 8; y: at.y - 8; width: 16; height: 16; radius: 8
                    color: "transparent"; border.color: "#f5c518"; border.width: 1.5
                    z: 2
                }
                Repeater {
                    model: maskOverlay.drawing ? maskOverlay.drawn : []
                    Rectangle {
                        required property var modelData
                        readonly property point at: maskOverlay.toView(modelData.x, modelData.y)
                        x: at.x - 4; y: at.y - 4; width: 8; height: 8
                        color: "#f5c518"; border.color: "black"
                    }
                }
                // Editing, as in Premiere, all through one area so a drag
                // never loses its grab while the handles rebuild: drag a
                // vertex, the feather or expansion handle, the center or the
                // inside; Cmd-click the path to add a vertex, Cmd-click a
                // vertex to delete it. Anywhere else the click goes on to the
                // picture below.
                MouseArea {
                    id: editMouse
                    objectName: "maskEditArea"
                    anchors.fill: parent
                    visible: !maskOverlay.drawing && maskOverlay.info.shape > 0 && !monitor.penPoints.length && !maskOverlay.maskCreateTool
                    preventStealing: true
                    property string what: "" // "point", "move", "feather", "expansion"
                    property point start
                    property point startCenter
                    property var groupStart: []
                    property int handlePoint: -1
                    property int handleSide: 0
                    property bool pulled: false
                    // The handle knob under (x, y), as [vertex, side], or null.
                    function hitHandle(x, y) {
                        for (const [i, side] of maskOverlay.shownHandles()) {
                            const tip = maskOverlay.handleTip(i, side)
                            if (tip && Math.hypot(tip.x - x, tip.y - y) <= 6)
                                return [i, side]
                        }
                        return null
                    }
                    // An ellipse becomes a path of eight points before one of
                    // its four shown vertices is edited: shown vertex `i`
                    // is then point 2i.
                    function makePath(i) {
                        const o = maskOverlay
                        if (o.info.shape !== 1)
                            return i
                        const pt = o.info.points[i]
                        timeline.moveMaskPoint(o.clipId, program.position, i, pt.x, pt.y, o.geo.w, o.geo.h, o.effect, o.slot)
                        return i * 2
                    }
                    function hitPoint(x, y) {
                        const pts = maskOverlay.info.points || []
                        for (let i = 0; i < pts.length; ++i) {
                            const q = maskOverlay.toView(pts[i].x, pts[i].y)
                            if (Math.abs(q.x - x) <= 7 && Math.abs(q.y - y) <= 7)
                                return i
                        }
                        return -1
                    }
                    property var boxHandle: null
                    property var boxStart: null
                    // The pointer over the mask says what a drag would do, as
                    // Premiere's does: a two-way arrow on a box handle (turned
                    // with the mask), the curved arrow just past a corner, the
                    // four-way arrow on a vertex or inside. Elsewhere it is
                    // left to the tool below (undefined resets it).
                    hoverEnabled: true
                    property string hover: ""
                    property real hoverTurn: 0
                    MoveCursor {}
                    cursorShape: hover === "insert" ? Qt.CrossCursor : hover === "rotate" ? Qt.BlankCursor : hover === "move" ? Qt.SizeAllCursor
                               : hover === "h0" ? Qt.SizeHorCursor : hover === "h90" ? Qt.SizeVerCursor
                               : hover === "h45" ? Qt.SizeFDiagCursor : hover === "h135" ? Qt.SizeBDiagCursor : undefined
                    function hoverAt(x, y) {
                        const o = maskOverlay
                        if (o.boxMode) {
                            const h = o.hitBox(x, y)
                            const f = o.boxFrame()
                            if (h === "rotate") {
                                // The nearest corner, for the arrow's turn.
                                let best = 0, bestD = 1e9
                                for (const [cx, cy, turn] of [[-1, -1, 0], [1, -1, 90], [1, 1, 180], [-1, 1, 270]]) {
                                    const q = o.boxPoint(f, cx, cy), d = Math.hypot(q.x - x, q.y - y)
                                    if (d < bestD) { bestD = d; best = turn }
                                }
                                hoverTurn = best + o.maskRotation
                                return "rotate"
                            }
                            if (h) {
                                const deg = ((Math.atan2(h[1] * f.h, h[0] * f.w) * 180 / Math.PI + o.maskRotation) % 180 + 180) % 180
                                return deg < 22.5 || deg >= 157.5 ? "h0" : deg < 67.5 ? "h45" : deg < 112.5 ? "h90" : "h135"
                            }
                        } else if (hitPoint(x, y) >= 0 || hitHandle(x, y)) {
                            return "move"
                        }
                        if (o.penEdit)
                            return o.nearPath(x, y, 6) ? "insert" : ""
                        return o.inside(x, y) ? "move" : ""
                    }
                    onExited: hover = ""
                    Item {
                        objectName: "maskRotateCursor"
                        visible: editMouse.hover === "rotate" && (editMouse.containsMouse || editMouse.pressed)
                        x: editMouse.mouseX - 11
                        y: editMouse.mouseY - 11
                        width: 22; height: 22
                        z: 10
                        rotation: editMouse.hoverTurn
                        Icon { anchors.centerIn: parent; name: "rotateCursor"; size: 22; color: "black"; scale: 1.18; opacity: 0.7 }
                        Icon { anchors.centerIn: parent; name: "rotateCursor"; size: 22; color: "white" }
                    }
                    onDoubleClicked: (event) => {
                        const o = maskOverlay
                        if (!o.penEdit && (o.inside(event.x, event.y) || o.boxMode)) {
                            o.boxToggled = !o.boxToggled
                            o.selectedPoint = -1
                            o.selectedPoints = []
                            canvas.requestPaint()
                        }
                    }
                    onPressed: (event) => {
                        const o = maskOverlay
                        what = ""
                        const cmd = (event.modifiers & Qt.ControlModifier) !== 0
                        const box = o.hitBox(event.x, event.y)
                        if (box && o.fxIndex >= 0) {
                            what = box === "rotate" ? "rotate" : "box"
                            start = Qt.point(event.x, event.y)
                            startCenter = Qt.point(o.maskRotation, 0)
                            boxHandle = box
                            boxStart = o.boxFrame()
                            o.beginDrag()
                            return
                        }
                        const handle = !cmd ? hitHandle(event.x, event.y) : null
                        if (handle) {
                            what = "handle"
                            o.beginDrag()
                            handlePoint = makePath(handle[0])
                            handleSide = handle[1]
                            o.selectedPoint = handlePoint
                            return
                        }
                        const point = hitPoint(event.x, event.y)
                        if (point >= 0 && cmd) {
                            timeline.removeMaskPoint(o.clipId, program.position, point, o.effect, o.slot)
                            o.selectedPoint = -1
                            return
                        }
                        // Alt on a vertex: a click turns it corner <-> smooth,
                        // a drag pulls new handles out of it.
                        if (point >= 0 && (event.modifiers & Qt.AltModifier)) {
                            what = "altPoint"
                            o.beginDrag()
                            handlePoint = makePath(point)
                            start = Qt.point(event.x, event.y)
                            pulled = false
                            o.selectedPoint = handlePoint
                            return
                        }
                        // Shift on a vertex: a click adds it to (or takes it out of)
                        // the picked vertices, a drag scales the whole mask about
                        // its center, as Premiere's Shift-drag does.
                        if (point >= 0 && (event.modifiers & Qt.ShiftModifier) && o.info.shape !== 1) {
                            what = "shiftPoint"
                            o.beginDrag()
                            handlePoint = point
                            start = Qt.point(event.x, event.y)
                            startCenter = Qt.point(o.maskValue("Width"), o.maskValue("Height"))
                            pulled = false
                            return
                        }
                        // A drag on one of several picked vertices moves them all.
                        if (point >= 0 && o.selectedPoints.length > 1 && o.selectedPoints.indexOf(point) >= 0) {
                            what = "points"
                            o.beginDrag()
                            start = Qt.point(event.x, event.y)
                            groupStart = o.selectedPoints.map(i => ({ i: i, at: o.toView(o.info.points[i].x, o.info.points[i].y) }))
                            o.selectedPoint = point
                            return
                        }
                        if (point >= 0) {
                            o.selectedPoint = o.info.shape === 1 ? point * 2 : point
                            o.selectedPoints = [o.selectedPoint]
                            what = "point"
                            o.beginDrag()
                            // An ellipse becomes eight points the first time a
                            // vertex moves; its four shown ones are every
                            // other one of those.
                            const shape = o.info.shape
                            const q = o.toView(o.info.points[point].x, o.info.points[point].y)
                            const p = o.toLayer(q.x, q.y)
                            timeline.moveMaskPoint(o.clipId, program.position, point, p.x, p.y, o.geo.w, o.geo.h, o.effect, o.slot)
                            o.dragPoint = shape === 1 ? point * 2 : point
                            o.dragAt = q
                            start = Qt.point(event.x, event.y)
                            startCenter = q
                            return
                        }
                        o.selectedPoint = -1
                        o.selectedPoints = []
                        const near = (item) => item.visible && Math.abs(item.x + item.width / 2 - event.x) <= 8 && Math.abs(item.y + item.height / 2 - event.y) <= 8
                        if (edgeHandles.visible && near(featherHandle)) { what = "feather"; o.beginDrag(); return }
                        if (edgeHandles.visible && near(expansionHandle)) { what = "expansion"; o.beginDrag(); return }
                        if ((cmd || o.penEdit) && o.nearPath(event.x, event.y, 6)) {
                            const p = o.toLayer(event.x, event.y)
                            timeline.insertMaskPoint(o.clipId, program.position, p.x, p.y, o.geo.w, o.geo.h, o.effect, o.slot)
                            // Keep dragging to pull Bezier handles out of the
                            // new point (a click leaves it a corner).
                            o.refresh()
                            const added = hitPoint(event.x, event.y)
                            if (added >= 0) {
                                what = "newPoint"
                                o.beginDrag()
                                handlePoint = added
                                start = Qt.point(event.x, event.y)
                                pulled = false
                                o.selectedPoint = added
                            }
                            return
                        }
                        // Away from the outline the Pen can start a graphic or new pen mask, even inside an existing mask.
                        if (o.penEdit || Ui.tool === "opacityPen" || Ui.tool === "maskPen") {
                            event.accepted = false
                            return
                        }
                        // Just outside the edge: turn the mask about its center,
                        // as Premiere does past a mask's vertices.
                        if (!o.inside(event.x, event.y) && o.nearPath(event.x, event.y, 16) && !o.nearPath(event.x, event.y, 4) && o.fxIndex >= 0) {
                            what = "rotate"
                            start = Qt.point(event.x, event.y)
                            startCenter = Qt.point(o.maskRotation, 0)
                            o.beginDrag()
                            return
                        }
                        const onCenter = Math.hypot(event.x - o.viewCenter.x, event.y - o.viewCenter.y) <= 9
                        if ((onCenter || o.inside(event.x, event.y)) && o.fxIndex >= 0 && o.info.center) {
                            what = "move"
                            start = Qt.point(event.x, event.y)
                            startCenter = Qt.point(o.info.center.x, o.info.center.y)
                            o.beginDrag()
                            return
                        }
                        event.accepted = false
                    }
                    onPositionChanged: (event) => {
                        const o = maskOverlay
                        if (!pressed) {
                            hover = hoverAt(event.x, event.y)
                            return
                        }
                        if (!o.dragging)
                            return
                        const clip = o.clipId, index = o.fxIndex, fx = o.effect, w = o.geo.w, h = o.geo.h, slot = o.slot
                        const key = (k) => Ui.maskKey(slot, k)
                        if (what === "box") {
                            // In the box's own frame (pixels, unturned): the
                            // dragged side or corner follows the pointer, the
                            // opposite one stays (Alt: the center stays).
                            const f = boxStart, hx = boxHandle[0], hy = boxHandle[1]
                            const p = o.toLayer(event.x, event.y)
                            const px = p.x * o.geo.w - f.cx, py = p.y * o.geo.h - f.cy
                            const c = Math.cos(-f.a), sn = Math.sin(-f.a)
                            const lx = c * px - sn * py, ly = sn * px + c * py
                            const fromCenter = (event.modifiers & Qt.AltModifier) !== 0
                            let w = f.w, h = f.h
                            if (hx !== 0)
                                w = fromCenter ? 2 * Math.abs(lx) : Math.abs(lx + hx * f.w / 2)
                            if (hy !== 0)
                                h = fromCenter ? 2 * Math.abs(ly) : Math.abs(ly + hy * f.h / 2)
                            if ((event.modifiers & Qt.ShiftModifier) && hx !== 0 && hy !== 0) {
                                const k = Math.max(w / Math.max(1e-6, f.w), h / Math.max(1e-6, f.h))
                                w = f.w * k
                                h = f.h * k
                            }
                            // The center moves half the change, toward the dragged side.
                            const mx = fromCenter ? 0 : hx * (w - f.w) / 2, my = fromCenter ? 0 : hy * (h - f.h) / 2
                            const c2 = Math.cos(f.a), s2 = Math.sin(f.a)
                            const cx = f.cx + c2 * mx - s2 * my, cy = f.cy + s2 * mx + c2 * my
                            const values = { [key("X")]: Math.round(cx / o.geo.w * 1000) / 10, [key("Y")]: Math.round(cy / o.geo.h * 1000) / 10,
                                             [key("Width")]: Math.max(0.1, Math.round(w / o.geo.w * 1000) / 10),
                                             [key("Height")]: Math.max(0.1, Math.round(h / o.geo.h * 1000) / 10) }
                            o.queue(() => o.setShape(clip, index, values, qsTr("Scale Mask")))
                            canvas.requestPaint()
                            return
                        }
                        if (what === "shiftPoint") {
                            if (!pulled && Math.hypot(event.x - start.x, event.y - start.y) < 3)
                                return
                            pulled = true
                            const c = o.viewCenter
                            const factor = Math.max(0.01, Math.hypot(event.x - c.x, event.y - c.y) / Math.max(1, Math.hypot(start.x - c.x, start.y - c.y)))
                            const width = Math.round(startCenter.x * factor * 10) / 10, height = Math.round(startCenter.y * factor * 10) / 10
                            o.queue(() => o.setShape(clip, index, { [key("Width")]: width, [key("Height")]: height }, qsTr("Scale Mask")))
                            return
                        }
                        if (what === "points") {
                            const d = shiftLock(event)
                            const dx = d.x, dy = d.y
                            const moves = groupStart.map(g => ({ i: g.i, p: o.toLayer(g.at.x + dx, g.at.y + dy) }))
                            o.queue(() => { for (const m of moves) timeline.moveMaskPoint(clip, program.position, m.i, m.p.x, m.p.y, w, h, fx, slot) })
                            return
                        }
                        if (what === "handle" || what === "altPoint" || what === "newPoint") {
                            if (what !== "handle" && !pulled && Math.hypot(event.x - start.x, event.y - start.y) < 3)
                                return
                            pulled = true
                            const pt = o.info.points[handlePoint] || o.info.points[0]
                            const a = o.toView(pt.x, pt.y)
                            let dx = event.x - a.x, dy = event.y - a.y
                            if (event.modifiers & Qt.ShiftModifier) {
                                const ang = Math.round(Math.atan2(dy, dx) / (Math.PI / 4)) * (Math.PI / 4), l = Math.hypot(dx, dy)
                                dx = Math.cos(ang) * l; dy = Math.sin(ang) * l
                            }
                            const tip = o.toLayer(a.x + dx, a.y + dy)
                            const side = what !== "handle" ? 1 : handleSide
                            const mode = what !== "handle" ? 2 : (event.modifiers & Qt.AltModifier) ? 1 : 0
                            const point = handlePoint
                            o.queue(() => timeline.setMaskHandle(clip, program.position, point, side, tip.x, tip.y, w, h, fx, slot, mode))
                            canvas.requestPaint()
                            return
                        }
                        if (what === "point") {
                            const d = shiftLock(event)
                            o.dragAt = Qt.point(startCenter.x + d.x, startCenter.y + d.y)
                            const p = o.toLayer(o.dragAt.x, o.dragAt.y), point = o.dragPoint
                            o.queue(() => timeline.moveMaskPoint(clip, program.position, point, p.x, p.y, w, h, fx, slot))
                        } else if (what === "move") {
                            const c = o.toView(startCenter.x, startCenter.y), d = shiftLock(event)
                            const to = o.toLayer(c.x + d.x, c.y + d.y)
                            o.queue(() => o.setShape(clip, index, { [key("X")]: to.x * 100, [key("Y")]: to.y * 100 }, qsTr("Move Mask")))
                        } else if (what === "rotate") {
                            const c = o.viewCenter
                            const a0 = Math.atan2(start.y - c.y, start.x - c.x), a1 = Math.atan2(event.y - c.y, event.x - c.x)
                            let d = (a1 - a0) * 180 / Math.PI
                            d = d > 180 ? d - 360 : d < -180 ? d + 360 : d
                            let r = startCenter.x + d
                            if (event.modifiers & Qt.ShiftModifier)
                                r = Math.round(r / 15) * 15
                            const value = Math.round(r * 10) / 10
                            o.queue(() => o.setShape(clip, index, { [key("Rotation")]: value }, qsTr("Mask Rotation")))
                        } else if (what === "expansion") {
                            const value = Math.round((o.viewTop.y - event.y) / Math.max(0.001, o.s) * 10) / 10
                            o.expansion = value
                            o.queue(() => timeline.setParams(clip, index, { [key("Expansion")]: value }, program.position, qsTr("Mask Expansion")))
                        } else if (what === "feather") {
                            const value = Math.max(0, Math.round((edgeHandles.expansionY - 12 - event.y) / Math.max(0.001, o.s) * 10) / 10)
                            o.feather = value
                            o.queue(() => timeline.setParams(clip, index, { [key("Feather")]: value }, program.position, qsTr("Mask Feather")))
                        }
                        canvas.requestPaint()
                    }
                    // How far the pointer moved since the press; with Shift
                    // only along the axis it moved most (Premiere's
                    // horizontal or vertical constraint).
                    function shiftLock(event) {
                        let dx = event.x - start.x, dy = event.y - start.y
                        if (event.modifiers & Qt.ShiftModifier) {
                            if (Math.abs(dx) >= Math.abs(dy))
                                dy = 0
                            else
                                dx = 0
                        }
                        return Qt.point(dx, dy)
                    }
                    function finish() {
                        // An Alt-click that didn't drag: corner <-> smooth, in
                        // the same undo step as the conversion to a path.
                        if (what === "altPoint" && !pulled)
                            timeline.convertMaskPoint(maskOverlay.clipId, program.position, handlePoint, maskOverlay.effect, maskOverlay.slot)
                        // A Shift-click without a drag: the vertex in or out of the picked ones.
                        if (what === "shiftPoint" && !pulled) {
                            const o = maskOverlay, i = handlePoint
                            o.selectedPoints = o.selectedPoints.indexOf(i) >= 0 ? o.selectedPoints.filter(x => x !== i) : o.selectedPoints.concat([i])
                            o.selectedPoint = o.selectedPoints.length > 0 ? o.selectedPoints[o.selectedPoints.length - 1] : -1
                        }
                        if (maskOverlay.dragging)
                            maskOverlay.endDrag()
                        maskOverlay.dragPoint = -1
                        what = ""
                    }
                    onReleased: finish()
                    onCanceled: finish()
                }
                // The vertices, keyed by their count so a drag's edits don't
                // rebuild them; hover only (the area above takes the press).
                Repeater {
                    id: pointHandles
                    model: maskOverlay.drawing || maskOverlay.boxMode ? 0 : (maskOverlay.info.points || []).length
                    Rectangle {
                        id: pointHandle
                        objectName: "maskPoint"
                        required property int index
                        // Set by maskOverlay.syncHandle(), only when they move.
                        property point at: Qt.point(-100, -100)
                        Component.onCompleted: maskOverlay.syncHandle(pointHandle, index)
                        x: at.x - 4.5; y: at.y - 4.5; width: 9; height: 9
                        // Filled when picked, as Illustrator fills a selected anchor.
                        color: pointHover.containsMouse || maskOverlay.selectedPoint === index || maskOverlay.selectedPoints.indexOf(index) >= 0 ? "#f5c518" : "white"
                        border.color: "#f5c518"
                        border.width: 1.5
                        MouseArea {
                            id: pointHover
                            anchors.fill: parent
                            anchors.margins: -5
                            hoverEnabled: true
                            acceptedButtons: Qt.NoButton
                            cursorShape: Qt.SizeAllCursor
                            MoveCursor {}
                        }
                    }
                }
                Rectangle {
                    id: centerHandle
                    objectName: "maskCenter"
                    visible: !maskOverlay.drawing && maskOverlay.info.shape > 0 && !monitor.penPoints.length && !maskOverlay.maskCreateTool && !!maskOverlay.info.center
                    readonly property point at: maskOverlay.viewCenter
                    x: at.x - 6; y: at.y - 6; width: 12; height: 12; radius: 6
                    color: "transparent"; border.color: "#f5c518"; border.width: 2
                    MouseArea { anchors.fill: parent; anchors.margins: -4; hoverEnabled: true; acceptedButtons: Qt.NoButton; cursorShape: Qt.SizeAllCursor; MoveCursor {} }
                }
                // Expansion (square) and feather (circle) handles on a line
                // up from the mask's top, as in Premiere.
                Item {
                    id: edgeHandles
                    anchors.fill: parent
                    visible: !maskOverlay.drawing && maskOverlay.info.shape > 0 && !monitor.penPoints.length && !maskOverlay.maskCreateTool && maskOverlay.viewOutline.length > 2
                    readonly property real expansionY: maskOverlay.viewTop.y - maskOverlay.expansion * maskOverlay.s
                    readonly property real featherY: expansionY - 12 - maskOverlay.feather * maskOverlay.s
                    Rectangle {
                        x: maskOverlay.viewTop.x - 0.5
                        y: Math.min(edgeHandles.featherY, maskOverlay.viewTop.y)
                        width: 1
                        height: Math.abs(maskOverlay.viewTop.y - edgeHandles.featherY)
                        color: "#f5c518"
                        opacity: 0.8
                    }
                    Rectangle {
                        id: expansionHandle
                        objectName: "maskExpansionHandle"
                        x: maskOverlay.viewTop.x - 4; y: edgeHandles.expansionY - 4; width: 8; height: 8
                        color: expansionHover.containsMouse || editMouse.what === "expansion" ? "#f5c518" : "white"
                        border.color: "#f5c518"
                        MouseArea { id: expansionHover; anchors.fill: parent; anchors.margins: -5; hoverEnabled: true; acceptedButtons: Qt.NoButton; cursorShape: Qt.SizeVerCursor }
                    }
                    Rectangle {
                        id: featherHandle
                        objectName: "maskFeatherHandle"
                        x: maskOverlay.viewTop.x - 5; y: edgeHandles.featherY - 5; width: 10; height: 10; radius: 5
                        color: featherHover.containsMouse || editMouse.what === "feather" ? "#f5c518" : "white"
                        border.color: "#f5c518"
                        MouseArea { id: featherHover; anchors.fill: parent; anchors.margins: -5; hoverEnabled: true; acceptedButtons: Qt.NoButton; cursorShape: Qt.SizeVerCursor }
                    }
                }
            }

            // Drags in the monitor edit at most once a frame: the values a
            // drag sets gather here and land together as one edit, so the
            // picture, Effect Controls and Properties redraw once per frame
            // however fast the pointer moves.
            Item {
                id: liveEdit
                objectName: monitor.isSource ? "" : "liveEdit"
                property var pending: ({})
                function set(clip, index, key, value) {
                    const k = clip + ":" + index
                    if (!pending[k])
                        pending[k] = { clip: clip, index: index, values: {} }
                    pending[k].values[key] = value
                    if (!flushTimer.running)
                        flushTimer.start()
                }
                function flush() {
                    flushTimer.stop()
                    const list = pending
                    pending = ({})
                    for (const k in list)
                        timeline.setParams(list[k].clip, list[k].index, list[k].values, program.position)
                }
                Timer { id: flushTimer; interval: 16; onTriggered: liveEdit.flush() }
            }

            // Align and Transform over the picture while a graphic is
            // selected: the same buttons as Graphics Studio' and
            // Properties', which a layout without those panels hid.
            Rectangle {
                id: alignBar
                objectName: "monitorAlignBar"
                readonly property var graphics: Ui.panelItems ? Ui.panelItems.graphics : null
                visible: !monitor.isSource && !program.playing && graphics !== null && graphics !== undefined
                         && graphics.graphicId !== 0 && (timeline.selectionCount, timeline.isSelected(graphics.graphicId))
                anchors.horizontalCenter: view.horizontalCenter
                anchors.top: view.top
                anchors.topMargin: 8
                z: 21
                width: alignRow.implicitWidth + 10
                height: 30
                radius: 7
                color: Qt.rgba(0.11, 0.11, 0.11, 0.88)
                border.color: Style.border
                Row {
                    id: alignRow
                    anchors.centerIn: parent
                    spacing: 1
                    Repeater {
                        model: [{ how: "left", tip: qsTr("Align Left") }, { how: "hcenter", tip: qsTr("Align Center Horizontally") },
                                { how: "right", tip: qsTr("Align Right") }, { how: "top", tip: qsTr("Align Top") },
                                { how: "vcenter", tip: qsTr("Align Center Vertically") }, { how: "bottom", tip: qsTr("Align Bottom") }]
                        AlignButton {
                            required property var modelData
                            objectName: "monitorAlign_" + modelData.how
                            how: modelData.how
                            tip: modelData.tip
                            onClicked: alignBar.graphics.align(modelData.how)
                        }
                    }
                }
            }

            // The Motion panel's Motion Sketch and Anchor Point tool
            // (MotionMonitorTools.qml), over the frame while one is on.
            Loader {
                active: !monitor.isSource && motionTools.monitorMode !== ""
                x: view.frameRect.x
                y: view.frameRect.y
                width: view.frameRect.width
                height: view.frameRect.height
                z: 20
                sourceComponent: MotionMonitorTools {}
            }
            // The anchor point's target, as Premiere's: a circle and cross
            // where the layer turns and scales about; drag it to move the
            // anchor (the picture stays where it is).
            Item {
                id: anchorTarget
                objectName: monitor.isSource ? "" : "anchorTarget"
                visible: overlay.visible && !overlay.tinyBox
                z: 21
                readonly property point at: Qt.point(view.x + view.frameRect.x + (overlay.baseCx + overlay.anchorX) * overlay.sx,
                                                     view.y + view.frameRect.y + (overlay.baseCy + overlay.anchorY) * overlay.s)
                readonly property int sz: overlay.compactBox ? 12 : 20
                x: at.x - sz / 2
                y: at.y - sz / 2
                width: sz
                height: sz
                Rectangle { anchors.centerIn: parent; width: anchorTarget.sz * 0.6; height: anchorTarget.sz * 0.6; radius: width / 2; color: "transparent"; border.color: "white"; border.width: 1.5 }
                Rectangle { anchors.centerIn: parent; width: anchorTarget.sz; height: 1.5; color: "white" }
                Rectangle { anchors.centerIn: parent; width: 1.5; height: anchorTarget.sz; color: "white" }
                Rectangle { anchors.centerIn: parent; width: anchorTarget.sz * 0.7; height: anchorTarget.sz * 0.7; radius: width / 2; color: "transparent"; border.color: Qt.rgba(0, 0, 0, 0.5); border.width: 1 }
                MouseArea {
                    anchors.fill: parent
                    anchors.margins: overlay.compactBox ? 0 : -3
                    hoverEnabled: true
                    preventStealing: true
                    cursorShape: Qt.CrossCursor
                    property point start
                    property real ax0
                    property real ay0
                    property real x0
                    property real y0
                    onPressed: (event) => {
                        monitor.activate()
                        start = mapToItem(monitor, event.x, event.y)
                        ax0 = overlay.anchorX
                        ay0 = overlay.anchorY
                        x0 = overlay.bounds.x
                        y0 = overlay.bounds.y
                        timeline.beginGesture()
                    }
                    onPositionChanged: (event) => {
                        if (!pressed)
                            return
                        const p = mapToItem(monitor, event.x, event.y)
                        const dx = (p.x - start.x) / overlay.sx, dy = (p.y - start.y) / overlay.s
                        // Moving the pivot of a turned layer would swing it:
                        // Position takes back the swing, so it stays put.
                        const a = overlay.turnRadians, c = Math.cos(a), sn = Math.sin(a)
                        overlay.set("anchorX", Math.round((ax0 + dx) * 10) / 10)
                        overlay.set("anchorY", Math.round((ay0 + dy) * 10) / 10)
                        overlay.set("x", x0 - (dx - (c * dx - sn * dy)))
                        overlay.set("y", y0 - (dy - (sn * dx + c * dy)))
                    }
                    onReleased: { overlay.finish(); timeline.endGesture() }
                    onCanceled: { overlay.finish(); timeline.endGesture() }
                }
            }
            // Transform handles for the selected video clip (Motion).
            Item {
                id: overlay
                objectName: monitor.isSource ? "" : "transformOverlay"
                readonly property bool wanted: !monitor.isSource && Ui.tool === "select" && !program.playing
                                               && timeline.selectionCount > 0 && timeline.selectionCount <= 2
                property int clipId: 0
                property var bounds: ({})
                function refresh() {
                    if (!wanted) {
                        if (bounds.valid)
                            bounds = ({})
                        return
                    }
                    // clipBounds is empty for audio, so the first video clip wins.
                    for (const id of timeline.selection) {
                        // A Transform effect picked in Effect Controls: its box.
                        const pe = Ui.pickedEffect
                        const fx = pe && pe.clipId === id && timeline.effectTypeAt(id, pe.index) === "transform" ? pe.index : -1
                        if (fx !== targetEffect && id === clipId)
                            bounds = ({})
                        targetEffect = fx
                        // The shown clip's bounds come back null when they
                        // didn't change: an edit that didn't move it (a
                        // Lumetri drag) neither allocates nor fires bindings.
                        const b = id === clipId && bounds.valid ? timeline.clipBoundsIfChanged(id, program.position, prefs.mediaScaling === "fit", bounds, fx)
                                                                : timeline.clipBounds(id, program.position, prefs.mediaScaling === "fit", fx)
                        const now = b === null ? bounds : b
                        if (now.valid && program.position >= now.start && program.position < now.end) {
                            clipId = id
                            if (b !== null)
                                bounds = b
                            return
                        }
                    }
                    if (bounds.valid)
                        bounds = ({})
                }
                // The Transform effect the box drives, -1 for Motion.
                property int targetEffect: -1
                onWantedChanged: refresh()
                Connections { target: Ui; function onPickedEffectChanged() { if (overlay.wanted) overlay.refresh() } }
                Connections { target: timeline; function onChanged() { overlay.refresh() } function onSelectionChanged() { overlay.refresh() } }
                Connections { target: program; function onPositionChanged() { if (overlay.wanted) overlay.refresh() } }
                visible: wanted && bounds.valid === true
                readonly property real s: view.frameRect.height / Math.max(1, timeline.frameHeight)
                readonly property real sx: view.frameRect.width / Math.max(1, timeline.frameWidth) // wider with non-square pixels
                // While dragging, the handles follow the pointer at once from
                // the values the drag has set (`live`), not from the edit,
                // which lands at most once a frame behind them.
                property var live: ({})
                readonly property real liveScale: live.scale !== undefined ? live.scale / Math.max(0.0001, bounds.scale || 100) : 1
                // The anchor point: the pivot the layer turns and scales
                // about, from the layer's center (sequence pixels).
                readonly property real anchorX: live.anchorX !== undefined ? live.anchorX : (bounds.ax || 0)
                readonly property real anchorY: live.anchorY !== undefined ? live.anchorY : (bounds.ay || 0)
                readonly property real turnRadians: rotation * Math.PI / 180
                readonly property real baseCx: live.x !== undefined ? timeline.frameWidth / 2 + live.x : (bounds.cx || 0)
                readonly property real baseCy: live.y !== undefined ? timeline.frameHeight / 2 + live.y : (bounds.cy || 0)
                // Uniform Scale off: Scale Width drives the width alone.
                readonly property real liveScaleW: bounds.uniform === false
                                                   ? (live.scaleWidth !== undefined ? live.scaleWidth / Math.max(0.0001, bounds.scaleWidth || 100) : 1)
                                                   : liveScale
                // A graphic's box hugs what it draws (clipBounds' bx, by, bw,
                // bh), off the clip's center by bx, by before the turn.
                readonly property bool hugs: bounds.bw !== undefined
                readonly property real boxOffsetX: (bounds.bx || 0) * liveScaleW
                readonly property real boxOffsetY: (bounds.by || 0) * liveScale
                // The clip's center: turned about the anchor, it shifts by the
                // anchor less the anchor turned.
                readonly property real frameCx: baseCx + anchorX - (Math.cos(turnRadians) * anchorX - Math.sin(turnRadians) * anchorY)
                readonly property real frameCy: baseCy + anchorY - (Math.sin(turnRadians) * anchorX + Math.cos(turnRadians) * anchorY)
                // The box's center: the clip's, plus the box's offset turned.
                readonly property real shownCx: frameCx + Math.cos(turnRadians) * boxOffsetX - Math.sin(turnRadians) * boxOffsetY
                readonly property real shownCy: frameCy + Math.sin(turnRadians) * boxOffsetX + Math.cos(turnRadians) * boxOffsetY
                readonly property real shownW: ((hugs ? bounds.bw : bounds.w) || 0) * liveScaleW
                readonly property real shownH: ((hugs ? bounds.bh : bounds.h) || 0) * liveScale
                // The clip's whole frame in the box's own (unturned) space:
                // where crop edges and effect points sit.
                readonly property rect frameBox: Qt.rect(width / 2 - (boxOffsetX + (bounds.w || 0) * liveScaleW / 2) * sx,
                                                         height / 2 - (boxOffsetY + (bounds.h || 0) * liveScale / 2) * s,
                                                         (bounds.w || 0) * liveScaleW * sx, (bounds.h || 0) * liveScale * s)
                x: view.x + view.frameRect.x + (shownCx - shownW / 2) * sx
                y: view.y + view.frameRect.y + (shownCy - shownH / 2) * s
                width: shownW * sx
                height: shownH * s
                // Small layers on screen: hide edge-midpoint handles, push corner
                // handles outward and keep the interior clear to drag (#76).
                readonly property bool compactBox: width < 44 || height < 44
                readonly property bool tinyBox: width < 22 && height < 22
                rotation: (bounds.rotationBase || 0) + (live.rotation !== undefined ? live.rotation : bounds.rotation || 0)

                function set(key, value) {
                    const next = Object.assign({}, live)
                    next[key] = value
                    live = next
                    liveEdit.set(overlay.clipId, overlay.bounds.motionIndex, key, value)
                }
                // The drag is over: its last values land now, inside the
                // drag's undo step, and the handles go back to the clip's own.
                function finish() {
                    liveEdit.flush()
                    live = ({})
                    guideLayer.endMotion()
                    if (inGesture) {
                        inGesture = false
                        timeline.endGesture()
                    }
                }
                property bool inGesture: false
                function beginDrag() {
                    if (!inGesture) {
                        inGesture = true
                        timeline.beginGesture()
                    }
                }

                Rectangle {
                    anchors.fill: parent
                    color: "transparent"
                    border.color: Style.accent
                    border.width: 1
                }

                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.SizeAllCursor
                    MoveCursor { visible: !overlay.compactBox }
                    preventStealing: true
                    property point start
                    property real startX
                    property real startY
                    onPressed: (event) => {
                        overlay.beginDrag() // one drag, one undo step, however long it pauses
                        monitor.activate()
                        start = mapToItem(monitor, event.x, event.y)
                        startX = overlay.bounds.x
                        startY = overlay.bounds.y
                        guideLayer.collectOthers(overlay.clipId, program.position)
                    }
                    onPositionChanged: (event) => {
                        if (!pressed)
                            return
                        const p = mapToItem(monitor, event.x, event.y)
                        let dx = (p.x - start.x) / overlay.sx, dy = (p.y - start.y) / overlay.s
                        // Shift keeps the move straight across or up and down.
                        if (event.modifiers & Qt.ShiftModifier) {
                            if (Math.abs(dx) > Math.abs(dy)) dy = 0
                            else dx = 0
                        }
                        // Snap in Program Monitor: an edge or the center onto
                        // the frame's, a guide, the grid or another clip.
                        // Ctrl (Cmd) moves freely.
                        const moved = timeline.clip(overlay.clipId)
                        const graphic = !!moved && moved.kind !== "media" && moved.kind !== "sequence"
                        const to = guideLayer.snapMotion(overlay.bounds, startX + dx, startY + dy, (event.modifiers & Qt.ControlModifier) !== 0, graphic)
                        overlay.set("x", (event.modifiers & Qt.ShiftModifier) && dx === 0 ? startX : to.x)
                        overlay.set("y", (event.modifiers & Qt.ShiftModifier) && dy === 0 ? startY : to.y)
                    }
                    onReleased: overlay.finish()
                    onCanceled: overlay.finish()
                    // Double-click a title's text to type into it, as in Premiere.
                    onDoubleClicked: (event) => {
                        const p = mapToItem(textEditor, event.x, event.y)
                        textEditor.editAt(p.x, p.y)
                    }
                }
                Repeater {
                    model: [[0, 0], [0.5, 0], [1, 0], [0, 0.5], [1, 0.5], [0, 1], [0.5, 1], [1, 1]]
                    Rectangle {
                        id: scaleHandle
                        required property var modelData
                        objectName: "scaleHandle"
                        // A side handle, not a corner: with Uniform Scale off it
                        // stretches one way only, as in Premiere. Hidden on small
                        // layers so handles don't crowd or overlap (#76).
                        readonly property bool side: modelData[0] === 0.5 || modelData[1] === 0.5
                        readonly property bool across: modelData[1] === 0.5 // drives the width
                        visible: !side || !overlay.compactBox
                        x: modelData[0] * overlay.width + (overlay.compactBox && !side ? (modelData[0] ? 0 : -8) : -4)
                        y: modelData[1] * overlay.height + (overlay.compactBox && !side ? (modelData[1] ? 0 : -8) : -4)
                        width: 8; height: 8
                        color: handleMouse.containsMouse || handleMouse.pressed ? Style.accent : "white"
                        border.color: Style.accent
                        MouseArea {
                            id: handleMouse
                            anchors.fill: parent
                            anchors.margins: overlay.compactBox ? -2 : -4
                            hoverEnabled: true
                            // Each handle's own resize cursor.
                            cursorShape: scaleHandle.side ? (scaleHandle.across ? Qt.SizeHorCursor : Qt.SizeVerCursor)
                                         : (scaleHandle.modelData[0] === scaleHandle.modelData[1] ? Qt.SizeFDiagCursor : Qt.SizeBDiagCursor)
                            property real startDistance
                            property real startScale
                            property real startWidth
                            property real startAlong
                            property bool moveDrag: false
                            property point moveStart
                            property real moveStartX
                            property real moveStartY
                            // From the box's center, and along the box's own
                            // axis (it may be turned).
                            function center() { return overlay.mapToItem(monitor, overlay.width / 2, overlay.height / 2) }
                            function distance(p) { const c = center(); return Math.hypot(p.x - c.x, p.y - c.y) }
                            function along(p) {
                                const c = center(), a = overlay.rotation * Math.PI / 180
                                const dx = p.x - c.x, dy = p.y - c.y
                                return Math.abs(scaleHandle.across ? dx * Math.cos(a) + dy * Math.sin(a) : -dx * Math.sin(a) + dy * Math.cos(a))
                            }
                            preventStealing: true
                            onPressed: (event) => {
                                overlay.beginDrag() // one drag, one undo step, however long it pauses
                                const p = mapToItem(monitor, event.x, event.y)
                                // Holding Cmd/Ctrl lets you move the layer even over a handle (#76).
                                moveDrag = (event.modifiers & Qt.ControlModifier) !== 0
                                if (moveDrag) {
                                    moveStart = p
                                    moveStartX = overlay.bounds.x
                                    moveStartY = overlay.bounds.y
                                    return
                                }
                                startDistance = Math.max(1, distance(p))
                                startAlong = Math.max(1, along(p))
                                startScale = overlay.bounds.scale
                                startWidth = overlay.bounds.scaleWidth || overlay.bounds.scale
                            }
                            onPositionChanged: (event) => {
                                if (!pressed)
                                    return
                                const p = mapToItem(monitor, event.x, event.y)
                                if (moveDrag) {
                                    overlay.set("x", moveStartX + (p.x - moveStart.x) / overlay.sx)
                                    overlay.set("y", moveStartY + (p.y - moveStart.y) / overlay.s)
                                    return
                                }
                                if (overlay.bounds.uniform === false && scaleHandle.side) {
                                    const k = along(p) / startAlong
                                    if (scaleHandle.across)
                                        overlay.set("scaleWidth", Math.max(0, Math.round(startWidth * k * 10) / 10))
                                    else
                                        overlay.set("scale", Math.max(0, Math.round(startScale * k * 10) / 10))
                                    return
                                }
                                const k = distance(p) / startDistance
                                overlay.set("scale", Math.max(0, startScale * k))
                                if (overlay.bounds.uniform === false)
                                    overlay.set("scaleWidth", Math.max(0, startWidth * k))
                            }
                            onReleased: overlay.finish()
                            onCanceled: overlay.finish()
                        }
                    }
                }
                // Rotation handle above the top edge.
                Rectangle {
                    x: overlay.width / 2 - 5
                    y: -26
                    width: 10; height: 10; radius: 5
                    color: Style.accent
                    Rectangle { x: 4.5; y: 10; width: 1; height: 16; color: Style.accent }
                    MouseArea {
                        anchors.fill: parent
                        anchors.margins: -5
                        cursorShape: Qt.CrossCursor
                        property real startAngle
                        property real startRotation
                        // About the anchor point, the pivot the layer turns on.
                        function angle(p) {
                            const c = anchorTarget.mapToItem(monitor, anchorTarget.width / 2, anchorTarget.height / 2)
                            return Math.atan2(p.y - c.y, p.x - c.x) * 180 / Math.PI
                        }
                        onPressed: (event) => {
                            overlay.beginDrag() // one drag, one undo step, however long it pauses
                            startAngle = angle(mapToItem(monitor, event.x, event.y))
                            startRotation = overlay.bounds.rotation
                        }
                        preventStealing: true
                        onPositionChanged: (event) => {
                            if (!pressed)
                                return
                            let r = startRotation + angle(mapToItem(monitor, event.x, event.y)) - startAngle
                            if (event.modifiers & Qt.ShiftModifier)
                                r = Math.round(r / 15) * 15
                            overlay.set("rotation", r)
                        }
                        onReleased: overlay.finish()
                        onCanceled: overlay.finish()
                    }
                }
                // Just outside each corner, as in Premiere: drag to turn the
                // layer about its anchor (Shift: 15 degree steps).
                Repeater {
                    model: [[0, 0], [1, 0], [0, 1], [1, 1]]
                    MouseArea {
                        required property var modelData
                        objectName: "rotateZone"
                        x: modelData[0] * overlay.width + (modelData[0] ? 2 : -18)
                        y: modelData[1] * overlay.height + (modelData[1] ? 2 : -18)
                        width: 16
                        height: 16
                        hoverEnabled: true
                        preventStealing: true
                        // Premiere's curved rotate cursor: the system one hidden,
                        // the arc drawn at the pointer, turned to face this corner.
                        cursorShape: containsMouse || pressed ? Qt.BlankCursor : Qt.ArrowCursor
                        Item {
                            objectName: "rotateCursor"
                            visible: parent.containsMouse || parent.pressed
                            x: parent.mouseX - 11
                            y: parent.mouseY - 11
                            width: 22; height: 22
                            z: 10
                            rotation: (parent.modelData[0] ? (parent.modelData[1] ? 180 : 90) : (parent.modelData[1] ? 270 : 0)) + overlay.bounds.rotation
                            Icon { anchors.centerIn: parent; name: "rotateCursor"; size: 22; color: "black"; scale: 1.18; opacity: 0.7 }
                            Icon { anchors.centerIn: parent; name: "rotateCursor"; size: 22; color: "white" }
                        }
                        property real startAngle
                        property real startRotation
                        function angle(p) {
                            const c = anchorTarget.mapToItem(monitor, anchorTarget.width / 2, anchorTarget.height / 2)
                            return Math.atan2(p.y - c.y, p.x - c.x) * 180 / Math.PI
                        }
                        ToolTip.visible: containsMouse && !pressed
                        ToolTip.delay: 600
                        ToolTip.text: qsTr("Drag to rotate")
                        onPressed: (event) => {
                            overlay.beginDrag() // one drag, one undo step, however long it pauses
                            monitor.activate()
                            startAngle = angle(mapToItem(monitor, event.x, event.y))
                            startRotation = overlay.bounds.rotation
                        }
                        onPositionChanged: (event) => {
                            if (!pressed)
                                return
                            let d = angle(mapToItem(monitor, event.x, event.y)) - startAngle
                            d = d > 180 ? d - 360 : d < -180 ? d + 360 : d
                            let r = startRotation + d
                            if (event.modifiers & Qt.ShiftModifier)
                                r = Math.round(r / 15) * 15
                            overlay.set("rotation", Math.round(r * 10) / 10)
                        }
                        onReleased: overlay.finish()
                        onCanceled: overlay.finish()
                    }
                }
                // Crop picked in Effect Controls: its four edges as handles on
                // the picture, as in Premiere; drag one to crop that side.
                Item {
                    id: cropHandles
                    objectName: "cropHandles"
                    // The clip's whole frame, which a graphic's box may only hug part of.
                    x: overlay.frameBox.x
                    y: overlay.frameBox.y
                    width: overlay.frameBox.width
                    height: overlay.frameBox.height
                    // The picked effect, read from the timeline (once an edit),
                    // so it holds even while Effect Controls is out of sight.
                    // With Crop chosen as the direct manipulation, the clip's
                    // (first) Crop shows its handles without being picked.
                    readonly property var fx: {
                        timeline.historyIndex
                        const pick = effectControlsPanel.selectedEffect
                        if (pick && pick.clipId === overlay.clipId) {
                            const c = timeline.clip(pick.clipId)
                            const e = c ? c.effects.find(e => e.index === pick.index) : null
                            if (e && e.type === "crop")
                                return e
                        }
                        if (Ui.directManipulation !== "crop" || overlay.clipId <= 0)
                            return null
                        const own = timeline.clip(overlay.clipId)
                        return (own && own.effects ? own.effects.find(e => e.type === "crop") : null) || null
                    }
                    visible: fx !== null
                    function val(k) {
                        if (overlay.live["crop:" + k] !== undefined)
                            return overlay.live["crop:" + k]
                        const q = fx ? fx.params.find(p => p.key === k) : null
                        return q ? q.value : 0
                    }
                    readonly property real l: val("left") / 100 * width
                    readonly property real t: val("top") / 100 * height
                    readonly property real r: width - val("right") / 100 * width
                    readonly property real b: height - val("bottom") / 100 * height
                    Rectangle {
                        x: cropHandles.l; y: cropHandles.t
                        width: Math.max(0, cropHandles.r - cropHandles.l); height: Math.max(0, cropHandles.b - cropHandles.t)
                        color: "transparent"; border.color: "#f5c518"; border.width: 1
                    }
                    Repeater {
                        model: ["left", "top", "right", "bottom"]
                        Rectangle {
                            id: cropHandle
                            required property string modelData
                            objectName: "cropHandle_" + modelData
                            readonly property bool across: modelData === "left" || modelData === "right"
                            x: (modelData === "left" ? cropHandles.l : modelData === "right" ? cropHandles.r : (cropHandles.l + cropHandles.r) / 2) - width / 2
                            y: (modelData === "top" ? cropHandles.t : modelData === "bottom" ? cropHandles.b : (cropHandles.t + cropHandles.b) / 2) - height / 2
                            width: across ? 6 : 18
                            height: across ? 18 : 6
                            radius: 2
                            color: cropMouse.containsMouse || cropMouse.pressed ? "#f5c518" : "white"
                            border.color: "#a07d00"
                            MouseArea {
                                id: cropMouse
                                anchors.fill: parent
                                anchors.margins: -5
                                hoverEnabled: true
                                preventStealing: true
                                cursorShape: cropHandle.across ? Qt.SizeHorCursor : Qt.SizeVerCursor
                                onPressed: timeline.beginGesture()
                                onPositionChanged: (event) => {
                                    if (!pressed || !cropHandles.fx)
                                        return
                                    const p = mapToItem(cropHandles, event.x, event.y)
                                    const k = cropHandle.modelData
                                    const pct = k === "left" ? p.x / cropHandles.width : k === "right" ? 1 - p.x / cropHandles.width
                                              : k === "top" ? p.y / cropHandles.height : 1 - p.y / cropHandles.height
                                    const v = Math.round(Math.max(0, Math.min(100, pct * 100)) * 10) / 10
                                    const next = Object.assign({}, overlay.live)
                                    next["crop:" + k] = v
                                    overlay.live = next
                                    liveEdit.set(overlay.clipId, cropHandles.fx.index, k, v)
                                }
                                onReleased: { liveEdit.flush(); overlay.live = ({}); timeline.endGesture() }
                                onCanceled: { liveEdit.flush(); overlay.live = ({}); timeline.endGesture() }
                            }
                        }
                    }
                }
                // Points of the clip's effects (Corner Pin, Ramp, Lens Flare...).
                EffectPoints {
                    id: effectPoints
                    objectName: monitor.isSource ? "" : "effectPoints"
                    // The clip's whole frame, which a graphic's box may only hug part of.
                    x: overlay.frameBox.x
                    y: overlay.frameBox.y
                    width: overlay.frameBox.width
                    height: overlay.frameBox.height
                    clipId: overlay.clipId
                    bounds: overlay.bounds
                    position: program.position
                    editor: liveEdit
                }
            }
        }

        // Audio waveform beside the video (Premiere 26.2): a clip with
        // picture and sound shows its sound in a strip under the picture,
        // with In/Out and the playhead; click or drag to scrub.
        Item {
            id: waveStrip
            objectName: "sourceWaveStrip"
            readonly property var media: monitor.isSource && session.sourcePath !== "" && !session.sourcePath.startsWith("sequence://") ? (mediaPool.revision, mediaPool.offlineRevision, mediaPool.get(session.sourcePath)) : null
            visible: monitor.isSource && prefs.monitorWaveStrip === true && media !== null && media.hasAudio === true && media.hasVideo === true
                     && monitor.displayMode !== "audioWaveform"
            Layout.fillWidth: true
            Layout.preferredHeight: visible ? Math.max(36, Math.min(90, monitor.height * 0.16)) : 0
            Rectangle { anchors.fill: parent; color: Style.waveBack; radius: 2 }
            Waveform {
                anchors.fill: parent
                anchors.margins: 2
                path: waveStrip.visible ? session.sourcePath : ""
                startUs: 0
                endUs: waveStrip.media ? waveStrip.media.durationUs : 1
                color: Style.waveTrace
            }
            Rectangle {
                visible: session.sourceIn >= 0 || session.sourceOut >= 0
                x: Math.max(0, session.sourceIn) / Math.max(1, source.duration) * parent.width
                width: ((session.sourceOut >= 0 ? session.sourceOut : source.duration) - Math.max(0, session.sourceIn)) / Math.max(1, source.duration) * parent.width
                height: parent.height
                color: Qt.alpha(Style.accent, 0.15)
            }
            Rectangle {
                visible: waveStrip.visible
                x: source.position / Math.max(1, source.duration) * parent.width
                width: 1
                height: parent.height
                color: Style.playhead
            }
            MouseArea {
                anchors.fill: parent
                onPressed: (e) => { monitor.activate(); source.scrub(Math.round(Math.max(0, Math.min(1, e.x / width)) * source.duration)) }
                onPositionChanged: (e) => { if (pressed) source.scrub(Math.round(Math.max(0, Math.min(1, e.x / width)) * source.duration)) }
            }
        }

        RowLayout {
            id: monitorFooter
            readonly property bool compactBar: monitor.width < 310
            Layout.fillWidth: true
            spacing: compactBar ? 4 : 8
            // Drag on the timecode to scrub, click to type one.
            TimecodeField {
                objectName: monitor.isSource ? "sourceTimecode" : "programTimecode"
                player: monitor.player
                shown: monitor.timeText(monitor.player.position)
                font.family: Style.font
                font.pixelSize: monitorFooter.compactBar ? Style.body : Style.body + 4
                renderType: Text.NativeRendering
                // The source counts from its own start timecode at its own rate.
                parse: (input) => {
                    const audio = monitor.audioFrames(input)
                    if (audio >= 0)
                        return audio
                    if (!monitor.isSource)
                        return timeline.parseTimecode(input, monitor.player.position)
                    const frames = (t) => {
                        const parts = t.trim().split(/[:;.]/).map(Number)
                        if (parts.some(isNaN))
                            return NaN
                        const last = parts.pop()
                        let seconds = 0
                        for (const p of parts)
                            seconds = seconds * 60 + p
                        return seconds * Math.round(monitor.player.fps || 30) + last
                    }
                    return frames(input) - frames(monitor.player.timecode(0))
                }
                onDone: { monitor.activate(); monitor.forceActiveFocus() }
            }
            // Zoom: pick a level, type any percentage, or drag sideways on
            // the number to zoom smoothly, as in Premiere.
            PComboBox {
                id: zoomBox
                objectName: monitor.isSource ? "sourceZoom" : "programZoom"
                tip: qsTr("Select Zoom Level")
                Layout.preferredWidth: monitorFooter.compactBar ? 62 : 84
                editable: true
                model: [qsTr("Fit"), "10%", "25%", "50%", "75%", "100%", "150%", "200%", "400%"]
                currentIndex: monitor.zoomLevels.indexOf(view.zoom)
                editText: view.zoom > 0 ? Math.round(view.zoom * 100) + "%" : qsTr("Fit")
                validator: RegularExpressionValidator { regularExpression: /^\s*(\d{1,4}(\.\d*)?\s*%?|[Ff][Ii][Tt])\s*$/ }
                onActivated: (index) => { monitor.setZoom(monitor.zoomLevels[index]); monitor.activate() }
                onAccepted: {
                    const t = editText.trim().toLowerCase()
                    const v = parseFloat(t)
                    monitor.setZoom(t === "fit" || !(v > 0) ? 0 : Math.max(0.05, Math.min(8, v / 100)))
                    editText = Qt.binding(() => view.zoom > 0 ? Math.round(view.zoom * 100) + "%" : qsTr("Fit"))
                    monitor.activate()
                    // The keyboard back to the monitor, so J/K/L and Space work again.
                    monitor.forceActiveFocus()
                }
                onEscaped: { monitor.activate(); monitor.forceActiveFocus() }
                MouseArea {
                    anchors { fill: parent; rightMargin: 24 }
                    z: 2 // over the text field, which takes clicks only while editing
                    enabled: !zoomBox.editItem.activeFocus
                    // A dropdown's arrow, as Premiere shows; the sideways drag
                    // still zooms.
                    cursorShape: Qt.ArrowCursor
                    preventStealing: true
                    property real startX
                    property real startZoom
                    property bool dragged
                    onPressed: (event) => {
                        startX = event.x
                        startZoom = view.zoom > 0 ? view.zoom : view.frameRect.height / Math.max(1, timeline.frameHeight)
                        dragged = false
                    }
                    onPositionChanged: (event) => {
                        if (!pressed)
                            return
                        if (Math.abs(event.x - startX) > 3)
                            dragged = true
                        if (dragged) {
                            const z = Math.max(0.05, Math.min(8, startZoom * Math.pow(1.012, event.x - startX)))
                            view.zoom = Math.round(z * 100) / 100
                        }
                    }
                    onReleased: if (!dragged) zoomBox.popup.open()
                    onDoubleClicked: { zoomBox.editItem.forceActiveFocus(); zoomBox.editItem.selectAll() }
                }
            }
            Item { Layout.fillWidth: true }
            PComboBox {
                visible: !monitor.isSource
                tip: qsTr("Select Playback Resolution")
                Layout.preferredWidth: 84
                // Auto names the step it's at while it has stepped down.
                model: monitor.playbackResolutions.map(r => r === 0 && monitor.player.currentDivisor > 1 && monitor.player.playing
                                                            ? qsTr("Auto") + " 1/" + monitor.player.currentDivisor : monitor.resolutionName(r))
                currentIndex: Math.max(0, monitor.playbackResolutions.indexOf(monitor.player.resolution))
                onActivated: (index) => monitor.player.resolution = monitor.playbackResolutions[index]
            }
            Text {
                id: durationLabel
                objectName: monitor.isSource ? "sourceDuration" : "programDuration"
                text: {
                    const from = monitor.markIn >= 0 ? monitor.markIn : 0
                    const to = monitor.markOut >= 0 ? monitor.markOut : monitor.player.duration
                    return monitor.timeText(Math.max(0, to - from))
                }
                color: Style.text
                font.family: Style.font
                font.pixelSize: monitorFooter.compactBar ? Style.body : Style.body + 4
                font.features: { "tnum": 1 }
                renderType: Text.NativeRendering
                MouseArea { id: durHover; anchors.fill: parent; hoverEnabled: true; acceptedButtons: Qt.NoButton }
                PTip { visible: durHover.containsMouse; text: qsTr("Duration: %1").arg(durationLabel.text) }
            }
        }

        MiniScrubber {
            id: miniScrubber
            Layout.fillWidth: true
            player: monitor.player
            // Color Monitor's Clip mode: the ruler spans the current clip.
            Binding on viewStart {
                when: !monitor.isSource && Ui.colorClipRange !== null
                value: Ui.colorClipRange ? Ui.colorClipRange.start / Math.max(1, monitor.player.duration) : 0
                restoreMode: Binding.RestoreValue
            }
            Binding on viewEnd {
                when: !monitor.isSource && Ui.colorClipRange !== null
                value: Ui.colorClipRange ? Ui.colorClipRange.end / Math.max(1, monitor.player.duration) : 1
                restoreMode: Binding.RestoreValue
            }
            inPoint: monitor.markIn
            outPoint: monitor.markOut
            // The Source's markers are the media's own (session.sourceMarkers).
            markers: prefs["monitorShowMarkers_" + monitor.role] === false ? [] : monitor.isSource ? session.sourceMarkers : timeline.markers
            editMarkers: !monitor.isSource
            notes: monitor.isSource ? [] : reviewNotes.current
            showNumbers: prefs["monitorRulerNumbers_" + monitor.role] === true
            // Marks dragged on the ruler: the sequence's as one undo step.
            property bool rangeGesture: false
            onRangeDragged: (inPoint, outPoint) => {
                if (monitor.isSource) {
                    session.setSourceRangeFrames(Math.round(inPoint), Math.round(outPoint))
                    return
                }
                if (!rangeGesture) {
                    rangeGesture = true
                    timeline.beginGesture()
                }
                timeline.setInOutRange(Math.round(inPoint), Math.round(outPoint))
            }
            onRangeDragDone: if (rangeGesture) { rangeGesture = false; timeline.endGesture() }
            onScrubbed: monitor.activate()
        }

        // Show Transport Controls (the panel menu), per monitor, kept.
        MonitorTransport { id: transportRow; objectName: "transportRow"; Layout.fillWidth: true; host: monitor; visible: prefs["monitorTransport_" + monitor.role] !== false }
    }

    // Built on the first right-click (about 70 rows, 8 submenus with live
    // checks on prefs and the player, for both monitors at launch).
    Loader {
        id: monitorMenuLoader
        objectName: "monitorMenuLoader"
        active: false
        sourceComponent: Component {
            Item {
                readonly property alias menu: monitorMenu
        PMenu {
            id: monitorMenu
            // Source: the recent clips, then Close and Close All.
            Repeater {
                model: monitor.isSource ? Ui.recentSources : []
                PMenuItem {
                    required property string modelData
                    text: modelData.startsWith("sequence://") ? modelData.substring(11) : modelData.substring(modelData.lastIndexOf("/") + 1)
                    checkable: true
                    checked: session.sourcePath === modelData
                    onTriggered: session.loadSource(modelData)
                }
            }
            Repeater {
                model: monitor.isSource ? session.linkedSources : []
                PMenuItem {
                    required property var modelData
                    text: modelData.name
                    onTriggered: session.openLinkedSource(modelData.id)
                }
            }
            PMenuItem {
                visible: monitor.isSource && session.linkedSources.length > 1
                height: visible ? implicitHeight : 0
                text: qsTr("Apply In and Out to Linked Clips")
                onTriggered: session.trimLinkedSource()
            }
            PMenuItem {
                objectName: "sourceClose"
                visible: monitor.isSource; height: visible ? implicitHeight : 0
                enabled: session.sourcePath !== ""
                text: qsTr("Close")
                onTriggered: monitor.closeSource()
            }
            PMenuItem {
                objectName: "sourceCloseAll"
                visible: monitor.isSource; height: visible ? implicitHeight : 0
                enabled: Ui.recentSources.length > 0
                text: qsTr("Close All")
                onTriggered: monitor.closeAllSources()
            }
            PMenuSeparator { visible: monitor.isSource; height: visible ? implicitHeight : 0 }
            PMenuItem { visible: !monitor.isSource; height: visible ? implicitHeight : 0; command: "multicam.view"; checkable: true; checked: Ui.multicamView }
            PMenuItem { visible: !monitor.isSource; height: visible ? implicitHeight : 0; command: "view.comparison"; checkable: true; checked: Ui.comparisonView }
            PMenu {
                title: qsTr("Display Mode")
                Repeater {
                    model: monitor.displayModes
                    PMenuItem {
                        required property var modelData
                        text: modelData[1]
                        checkable: true
                        checked: monitor.displayMode === modelData[0]
                        onTriggered: monitor.displayMode = modelData[0]
                    }
                }
            }
            // Premiere 26's mask overlay: how a picked mask shows over the
            // picture besides its outline.
            PMenu {
                title: qsTr("Mask Overlay")
                enabled: !monitor.isSource
                Repeater {
                    model: [["outline", qsTr("Outline Only")], ["fill", qsTr("Tint Inside")], ["dim", qsTr("Darken Outside")]]
                    PMenuItem {
                        required property var modelData
                        objectName: "maskOverlay_" + modelData[0]
                        text: modelData[1]
                        checkable: true
                        checked: (prefs.maskOverlayMode || "outline") === modelData[0]
                        onTriggered: { prefs.set("maskOverlayMode", modelData[0]); canvas.requestPaint() }
                    }
                }
            }
            PMenu {
                title: qsTr("Playback Resolution")
                Repeater {
                    model: monitor.playbackResolutions
                    PMenuItem {
                        required property int modelData
                        text: monitor.resolutionName(modelData)
                        checkable: true
                        checked: monitor.player.resolution === modelData
                        onTriggered: monitor.player.resolution = modelData
                    }
                }
            }
            PMenu {
                title: qsTr("Paused Resolution")
                Repeater {
                    model: monitor.resolutions
                    PMenuItem {
                        required property int modelData
                        text: monitor.resolutionName(modelData)
                        checkable: true
                        checked: monitor.player.pausedResolution === modelData
                        onTriggered: monitor.player.pausedResolution = modelData
                    }
                }
            }
            PMenuItem { text: qsTr("High Quality Playback"); checkable: true; checked: monitor.player.highQuality; onTriggered: monitor.player.highQuality = checked }
            PMenu {
                title: qsTr("Magnification")
                Repeater {
                    model: monitor.zoomLevels
                    PMenuItem {
                        required property real modelData
                        text: modelData === 0 ? qsTr("Fit") : Math.round(modelData * 100) + "%"
                        checkable: true
                        checked: view.zoom === modelData
                        onTriggered: monitor.setZoom(modelData)
                    }
                }
            }
            PMenuItem { text: qsTr("Show Transparency Grid"); checkable: true; checked: monitor.transparencyGrid; onTriggered: monitor.transparencyGrid = checked }
            PMenuItem { objectName: "showScrollBars"; text: qsTr("Show Scroll Bars"); checkable: true; checked: prefs.monitorScrollBars !== false; onTriggered: prefs.set("monitorScrollBars", checked) }
            PMenuItem { objectName: "editOverlay"; visible: !monitor.isSource; height: visible ? implicitHeight : 0; text: qsTr("Timecode Overlay During Edit"); checkable: true; checked: prefs.monitorEditOverlay !== false; onTriggered: prefs.set("monitorEditOverlay", checked) }
            PMenuItem { objectName: "showMarkers"; visible: !monitor.isSource; height: visible ? implicitHeight : 0; text: qsTr("Show Markers"); checkable: true; checked: prefs["monitorShowMarkers_" + monitor.role] !== false; onTriggered: prefs.set("monitorShowMarkers_" + monitor.role, checked) }
            PMenuItem { objectName: "waveStripToggle"; visible: monitor.isSource; height: visible ? implicitHeight : 0; text: qsTr("Show Audio Waveform with Video"); checkable: true; checked: prefs.monitorWaveStrip === true; onTriggered: prefs.set("monitorWaveStrip", checked) }
            PMenuItem { objectName: "monitorAudioUnits"; text: qsTr("Show Audio Time Units"); checkable: true; checked: monitor.audioUnits; onTriggered: prefs.set("monitorAudioUnits_" + monitor.role, checked) }
            // Closed Captions Display: the sequence's captions over the Program picture.
            // A submenu's `visible` opens it (Qt 6.9 crashes doing that while
            // the window isn't set), so the Source monitor takes it out instead.
            PMenu {
                id: captionsDisplayMenu
                title: qsTr("Closed Captions Display")
                Component.onCompleted: if (monitor.isSource) Qt.callLater(() => monitorMenu.removeMenu(captionsDisplayMenu))
                PMenuItem { objectName: "captionsDisplayEnable"; text: qsTr("Enable"); checkable: true; checked: timeline.showCaptions; onTriggered: timeline.showCaptions = checked }
                // Which caption track the picture shows.
                PMenuSeparator { visible: timeline.captionTracks.length > 0 }
                Repeater {
                    model: timeline.captionTracks
                    PMenuItem {
                        required property var modelData
                        objectName: "captionsDisplayTrack"
                        text: modelData.name
                        checkable: true
                        checked: modelData.index === timeline.activeCaptionTrack
                        onTriggered: timeline.setActiveCaptionTrack(modelData.index)
                    }
                }
            }
            PMenuItem { objectName: "rulerNumbers"; text: qsTr("Time Ruler Numbers"); checkable: true; checked: prefs["monitorRulerNumbers_" + monitor.role] === true; onTriggered: prefs.set("monitorRulerNumbers_" + monitor.role, checked) }
            PMenuItem { objectName: "showTransport"; text: qsTr("Show Transport Controls"); checkable: true; checked: transportRow.visible; onTriggered: prefs.set("monitorTransport_" + monitor.role, checked) }
            PMenuItem { objectName: "beforeAfter"; visible: !monitor.isSource; height: visible ? implicitHeight : 0; text: qsTr("Before/After Split"); checkable: true; checked: monitor.player.compare; onTriggered: { Ui.compareSource = ""; monitor.player.compareEffect = ({}); monitor.player.compare = checked } }
            PMenuItem { objectName: "globalFxMute"; text: qsTr("Global FX Mute"); checkable: true; checked: monitor.player.fxMute; onTriggered: monitor.player.fxMute = checked }
            PMenuItem { objectName: "colorSoloItem"; visible: !monitor.isSource; height: visible ? implicitHeight : 0; text: qsTr("Solo Current Clip"); checkable: true; checked: prefs.colorSolo === true; onTriggered: prefs.set("colorSolo", checked) }
            PMenuItem { objectName: "colorClipModeItem"; visible: !monitor.isSource; height: visible ? implicitHeight : 0; text: qsTr("Clip Mode"); checkable: true; checked: prefs.colorClipMode === true; onTriggered: prefs.set("colorClipMode", checked) }
            PMenuItem { visible: !monitor.isSource; height: visible ? implicitHeight : 0; command: "view.colorComparison"; checkable: true; checked: monitor.player.compare && Ui.compareSource !== "" }
            PMenuItem { visible: !monitor.isSource; height: visible ? implicitHeight : 0; command: "markers.addColorReference" }
            PMenu {
                title: qsTr("VR Video")
                PMenuItem { objectName: "vrEnable"; text: qsTr("Enable"); checkable: true; checked: monitor.vrView; onTriggered: monitor.vrView = checked }
                PMenuItem { text: qsTr("Reset View"); enabled: monitor.vrView; onTriggered: { monitor.vrPan = 0; monitor.vrTilt = 0; monitor.vrFov = 90 } }
            }
            PMenu {
                title: qsTr("Display Field")
                Repeater {
                    model: [qsTr("Display First Field"), qsTr("Display Second Field"), qsTr("Display Both Fields")]
                    PMenuItem {
                        required property string modelData
                        required property int index
                        readonly property int field: index === 2 ? 0 : index + 1
                        objectName: "displayField" + field
                        text: modelData
                        checkable: true
                        checked: monitor.displayField === field
                        onTriggered: monitor.displayField = field
                    }
                }
            }
            PMenuSeparator {}
            PMenuItem { text: qsTr("Loop"); checkable: true; checked: monitor.player.loop; onTriggered: monitor.player.loop = checked }
            PMenuItem { text: qsTr("Show Dropped Frame Indicator"); checkable: true; checked: prefs.monitorDroppedFrames === true; onTriggered: prefs.set("monitorDroppedFrames", checked) }
            PMenuItem {
                objectName: "monitorSafeMargins"
                text: qsTr("Safe Margins")
                checkable: true
                checked: monitor.isSource ? Ui.safeMarginsSource : Ui.safeMargins
                onTriggered: { if (monitor.isSource) Ui.safeMarginsSource = checked; else Ui.safeMargins = checked }
            }
            PMenuItem {
                objectName: "displayColorManagement"
                text: qsTr("Display Color Management")
                checkable: true
                checked: prefs.colorDisplayManagement === true
                onTriggered: prefs.set("colorDisplayManagement", checked)
            }
            PMenuItem { objectName: "overlaysToggle"; text: qsTr("Overlays"); checkable: true; checked: prefs.monitorOverlays === true; onTriggered: prefs.set("monitorOverlays", checked) }
            PMenuItem { text: qsTr("Overlay Settings…"); onTriggered: overlaySettingsDialog.openDialog() }
            PMenuItem { text: qsTr("Gang Source and Program"); checkable: true; checked: Ui.gangMonitors; onTriggered: Ui.gangMonitors = checked }
            PMenuItem { objectName: "aspectCorrection"; text: qsTr("Aspect Ratio Correction"); checkable: true; checked: prefs.monitorAspectCorrection !== false; onTriggered: prefs.set("monitorAspectCorrection", checked) }
            PMenuItem { text: qsTr("Toggle Proxies"); checkable: true; checked: monitor.player.useProxies; onTriggered: monitor.player.useProxies = checked }
            PMenuSeparator { visible: !monitor.isSource; height: visible ? implicitHeight : 0 }
            // The Source Monitor's own rulers, guides and grid.
            PMenuSeparator { visible: monitor.isSource; height: visible ? implicitHeight : 0 }
            PMenuItem { objectName: "sourceRulers"; visible: monitor.isSource; height: visible ? implicitHeight : 0; text: qsTr("Show Rulers"); checkable: true; checked: prefs.sourceRulers === true; onTriggered: prefs.set("sourceRulers", checked) }
            PMenuItem { objectName: "sourceGuides"; visible: monitor.isSource; height: visible ? implicitHeight : 0; text: qsTr("Show Guides"); checkable: true; checked: prefs.sourceGuides === true; onTriggered: prefs.set("sourceGuides", checked) }
            PMenuItem { objectName: "sourceGrid"; visible: monitor.isSource; height: visible ? implicitHeight : 0; text: qsTr("Show Grid"); checkable: true; checked: prefs.sourceGrid === true; onTriggered: prefs.set("sourceGrid", checked) }
            PMenuItem { visible: monitor.isSource; height: visible ? implicitHeight : 0; text: qsTr("Clear Guides"); onTriggered: guideLayer.clearGuides() }
            PMenuItem { visible: !monitor.isSource; height: visible ? implicitHeight : 0; command: "view.rulers"; checkable: true; checked: prefs.programRulers === true }
            PMenuItem { visible: !monitor.isSource; height: visible ? implicitHeight : 0; command: "view.guides"; checkable: true; checked: prefs.programGuides === true }
            PMenuItem { visible: !monitor.isSource; height: visible ? implicitHeight : 0; command: "view.addGuide" }
            PMenuItem { visible: !monitor.isSource; height: visible ? implicitHeight : 0; command: "view.lockGuides"; checkable: true; checked: prefs.programGuidesLocked === true }
            PMenuItem { visible: !monitor.isSource; height: visible ? implicitHeight : 0; command: "view.clearGuides" }
            PMenuItem { visible: !monitor.isSource; height: visible ? implicitHeight : 0; command: "view.grid"; checkable: true; checked: prefs.programGrid === true }
            PMenuItem { visible: !monitor.isSource; height: visible ? implicitHeight : 0; command: "view.snapGuides"; checkable: true; checked: prefs.programSnapGuides === true }
            // Snap Graphics: titles and shapes snap to the frame's edges and center
            // and to each other as they're dragged in the Program Monitor.
            PMenuItem { objectName: "snapGraphics"; visible: !monitor.isSource; height: visible ? implicitHeight : 0; text: qsTr("Snap Graphics"); checkable: true; checked: prefs.programSnapGraphics !== false; onTriggered: prefs.set("programSnapGraphics", checked) }
            PMenuSeparator {}
            PMenuItem { text: qsTr("Button Editor…"); onTriggered: Ui.buttonEditorRequested(monitor.role) }
            PMenuSeparator {}
            PMenuItem { command: "file.exportFrame"; visible: !monitor.isSource }
            PMenuItem { command: "markers.in" }
            PMenuItem { command: "markers.out" }
            PMenuItem { command: "markers.clearInOut" }
        }
            }
        }
    }
}
