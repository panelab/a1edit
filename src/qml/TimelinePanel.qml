import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import A1Edit

// The sequence timeline: timecode and toggles, ruler, track headers and
// lanes. Wheel scrolls; Alt or Ctrl with the wheel zooms around the pointer.
Item {
    id: tl
    readonly property real ppf: Ui.pxPerFrame
    // The scale the clip items are laid out at. A zoom changes ppf only:
    // the clips' layer is stretched to it on the GPU (one transform for
    // every clip, instead of each clip and everything in it placed again
    // at every step: 0.1 ms a clip, 150 ms a step with 1,500 in view), and
    // they're laid out at the new scale once the zoom rests, when it has
    // stretched them past 2x either way, or as soon as anything is pressed.
    property real layoutPpf: 0 // set once at start, not bound to ppf
    readonly property real clipStretch: layoutPpf > 0 ? ppf / layoutPpf : 1
    // What the clip layer's stretch is undone with, for the parts of a clip
    // that keep their proportions (names, badges, thumbnails, keyframes):
    // shared by every clip, one per origin, so a zoom step works each out
    // once instead of several times per clip in view.
    readonly property Scale unstretch: Scale { xScale: 1 / tl.clipStretch }
    readonly property Scale unstretch1: Scale { origin.x: 1; xScale: 1 / tl.clipStretch }
    readonly property Scale unstretch3: Scale { origin.x: 3.5; xScale: 1 / tl.clipStretch }
    readonly property Scale unstretch4: Scale { origin.x: 4; xScale: 1 / tl.clipStretch }
    readonly property Scale unstretch5: Scale { origin.x: 5; xScale: 1 / tl.clipStretch }
    function commitZoomLayout() {
        if (layoutPpf !== ppf)
            layoutPpf = ppf
    }
    // The view's edges in the clip layer's own (layout) coordinates, live
    // through a zoom: held until it rested, names slid out past the left
    // edge, clips coming in had none, and all of it jumped into place at
    // the end. Clips clear of the edges read only the 256 px steps.
    readonly property bool stretched: layoutPpf !== ppf
    property real layoutViewLeft: 0
    property real layoutViewRight: 0
    // Coarse layout-pixel span that waveforms and spectrograms cover (dear to
    // rebuild): quantized to 512 px steps with at least a 512 px (or half-view)
    // margin on each side so continuous horizontal scrolling and Smooth Scroll
    // keep each clip's Waveform/Spectrogram x, width, startUs and endUs stable
    // across 512+ px instead of invalidating WaveformItem's geometry cache on
    // every scroll pixel. Also held while stretched during zoom until the view
    // leaves the covered span or layoutPpf commits.
    property real coverLeft: 0
    property real coverRight: 0
    property real coverPpf: 0
    // Set by hand, once the zoom and the scroll of a step are both in: in
    // between, the old scroll at the new zoom is somewhere else entirely.
    property bool zoomStep: false
    function settleView() {
        if (zoomStep || layoutPpf <= 0)
            return
        const stretch = ppf / layoutPpf, left = viewLeft / stretch, right = viewRight / stretch
        const span = Math.max(0, right - left)
        if (coverPpf !== layoutPpf || left < coverLeft - 0.5 || right > coverRight + 0.5
                || (layoutPpf === ppf && coverRight - coverLeft > span * 3 + 1024)) {
            const pad = Math.max(512, span / 2)
            coverLeft = Math.max(0, Math.floor((left - pad) / 512) * 512)
            coverRight = Math.ceil((right + pad) / 512) * 512
            coverPpf = layoutPpf
        }
        layoutViewLeft = left
        layoutViewRight = right
    }
    // Zoom and scroll together, as one step.
    function setView(newPpf, newX) {
        zoomStep = true
        // Moving left, the view goes first: the narrower content would
        // otherwise pull it back to its end before it was set.
        if (newX < lanes.contentX)
            lanes.contentX = newX
        Ui.pxPerFrame = newPpf
        lanes.contentX = newX
        zoomStep = false
        settleView()
    }
    onViewRightChanged: settleView()
    onLayoutPpfChanged: settleView()
    // The clips are moving under the pointer (a zoom, a scroll, playback
    // that scrolls): their hover tips close until it stops.
    property bool viewMoving: false
    function noteViewMoving() { viewMoving = true; viewRest.restart() }
    onViewLeftChanged: { settleView(); noteViewMoving() }
    Timer { id: viewRest; interval: 200; onTriggered: tl.viewMoving = false }
    readonly property real layoutEdgeLeft: Math.floor(layoutViewLeft / 256) * 256
    readonly property real layoutEdgeRight: Math.floor(layoutViewRight / 256) * 256
    readonly property Item sampleView: sampleLens
    // The preferences the clips read, mirrored once here. prefs is a
    // property map, which QML can't cache: every read from a clip searched
    // it by name, about half of a track height change on a 700-clip
    // sequence (each clip re-checks its fade handles then). Each value is
    // what the clip worked out itself, prefs or not.
    readonly property QtObject clipPrefs: QtObject {
        readonly property bool has: typeof prefs !== "undefined"
        readonly property var audioClipHeader: has && prefs.timelineAudioClipHeader
        readonly property var mediaShowIxml: has && prefs.mediaShowIxml
        readonly property var sequenceLabel: has && prefs.timelineSequenceLabel
        readonly property var thumbnails: has ? prefs.timelineThumbnails : "head"
        readonly property var waveforms: !has || prefs.timelineWaveforms
        readonly property var audioView: has ? prefs.timelineAudioView : "waveform"
        readonly property var spectrogramScale: has ? prefs.spectrogramScale : "log"
        readonly property var spectrogramScheme: has ? prefs.spectrogramScheme : "color"
        readonly property var spectrogramGain: has ? prefs.spectrogramGain : 20
        readonly property var spectrogramRange: has ? prefs.spectrogramRange : 80
        readonly property var spectrogramMinHz: has ? prefs.spectrogramMinHz : 50
        readonly property var spectrogramMaxHz: has ? prefs.spectrogramMaxHz : 16000
        readonly property var spectrogramSize: has ? prefs.spectrogramSize : 2048
        readonly property var dynamicWaveforms: !has || prefs.timelineDynamicWaveforms
        readonly property var rectified: !has || prefs.timelineRectified
        readonly property var waveformContrast: has && prefs.timelineWaveformContrast
        readonly property var logWaveforms: !has || prefs.timelineLogWaveforms
        readonly property var showClipping: !has || prefs.timelineShowClipping
        readonly property var waveformLabelColor: !has || prefs.timelineWaveformLabelColor !== false
        readonly property var channelLabels: !has || prefs.timelineChannelLabels
        readonly property var outOfSync: !has || prefs.timelineOutOfSync
        readonly property var sourceNames: has && prefs.timelineSourceNames
        readonly property var showNames: !has || prefs.timelineShowNames
        readonly property var audioNames: !has || prefs.timelineAudioNames
        readonly property var proxyBadges: has && prefs.timelineProxyBadges
        readonly property var soundBadges: !has || prefs.timelineSoundBadges
        readonly property var fxBadges: !has || prefs.timelineFxBadges
        readonly property var duplicateFrames: has && prefs.timelineDuplicateFrames
        readonly property var clipMarkers: !has || prefs.timelineClipMarkers
        readonly property var throughEdits: has && prefs.timelineThroughEdits
        readonly property var bands: has && prefs.timelineBands
        readonly property var audioBands: has && prefs.timelineAudioBands
        readonly property var videoFades: has && prefs.timelineVideoFades
        readonly property var audioFades: has && prefs.timelineAudioFades
        readonly property var transitionVideoDefault: has ? prefs.transitionVideoDefault : undefined
        readonly property var transitionAudioDefault: has ? prefs.transitionAudioDefault : undefined
    }
    // This panel's window, for its clips' icons (Icon.hostWindow): one
    // window watcher here instead of one per keyframe and badge icon.
    readonly property var hostWindow: Window.window
    // Once the view rests, clips that left it drop their content.
    signal sweepContent()
    Timer {
        id: sweepTimer
        interval: 700
        onTriggered: {
            if (tl.dragMode !== "" || tl.dragIds.length > 0 || tl.trimId > 0) {
                restart()
                return
            }
            // A busy frame can leave delegates or their body loaders under
            // construction. Wait before freeing their model rows and contexts.
            for (let i = 0; i < clipDelegates.count; ++i) {
                const item = clipDelegates.objectAt(i)
                if (!item || item.contentLoading) {
                    restart()
                    return
                }
            }
            tl.sweepContent()
            timeline.trimVisiblePool()
        }
    }
    onPpfChanged: {
        settleView()
        noteViewMoving()
        sweepTimer.restart()
        pushViewRange()
        zooming = true
        if (!thumbnailTick.running)
            thumbnailTick.start()
        zoomRest.restart()
        if (clipStretch > 2 || clipStretch < 0.5)
            commitZoomLayout()
    }
    // #80: scroll timeline so playhead is centered and focus the Timeline panel.
    function revealPlayhead() {
        Ui.activePanel = "timeline"
        tl.forceActiveFocus()
        const targetX = program.position * tl.ppf - lanes.width * 0.5
        const maxX = Math.max(0, lanes.contentWidth - lanes.width)
        lanes.contentX = Math.round(Math.max(0, Math.min(maxX, targetX)))
        pushViewRange()
    }
    Connections {
        target: typeof agentBridge !== "undefined" ? agentBridge : null
        function onRevealPlayheadRequested() { tl.revealPlayhead() }
    }
    property real dragExtraWidth: 0
    onDragModeChanged: if (dragMode === "") dragExtraWidth = 0
    // A zoom is running (the scale changed in the last 150 ms): clips keep
    // drawings that only stretch (keyframe lines) until it rests.
    property bool zooming: false
    // Keep moving tiles every frame, but request new source frames at
    // most ten times a second during a continuous pinch.
    property real thumbnailPpf: 0
    Timer {
        id: thumbnailTick
        interval: 100
        onTriggered: tl.thumbnailPpf = tl.ppf
    }
    Timer {
        id: zoomRest
        interval: 150
        onTriggered: {
            if (tl.dragMode !== "" || tl.dragIds.length > 0 || tl.trimId > 0) {
                restart()
                return
            }
            thumbnailTick.stop()
            tl.thumbnailPpf = tl.ppf
            tl.commitZoomLayout()
            tl.zooming = false
        }
    }
    // The track headers' width: drag their right edge; double-click it for
    // the default. Stored in preferences on release.
    property int resizingHeaderWidth: -1
    readonly property int headerWidth: resizingHeaderWidth > 0 ? resizingHeaderWidth
                                     : Math.max(150, Math.min(480, prefs.timelineHeaderWidth || 208))
    // Premiere's tracks open at about this height (Preferences > Timeline >
    // Default track height changes it; the zoom bar's double-click resets to it).
    readonly property int defaultTrackHeight: 36
    readonly property int trackHeight: typeof prefs === "undefined" ? defaultTrackHeight : prefs.timelineTrackHeight
    readonly property int dividerHeight: 6
    readonly property var tracks: timeline.tracks
    // Track rows keyed by track: a mute, solo or volume change updates the
    // headers and lanes in place instead of rebuilding every one.
    KeyedListModel { id: trackModel; keyProperty: "index"; values: tl.tracks }
    // One object per track row, kept like the headers: a clip reads its
    // track from its row's object, which changes only when that track
    // does. Read from the whole list, a fader step re-ran the lookup (and
    // all that follows it) in every clip near the view.
    // `info` is the track as a JS object, made once per change: read from
    // modelData (a map from C++), every clip made its own copy each time,
    // twice per clip on an Add Track (7 ms of it).
    Instantiator { id: rowTracks; model: trackModel; QtObject { required property var modelData; readonly property var info: Object.assign({}, modelData) } }
    function trackOfRow(row) {
        if (rowTracks.count <= row)
            return undefined
        const o = rowTracks.objectAt(row)
        return o ? o.info : undefined
    }
    // The markers as they were last read: timeline.markers makes every one of
    // them anew on each read, and a zoom reads them at every step.
    readonly property var markerList: Array.from(timeline.markers)
    readonly property var markerFrames: markerList.map(m => m.frame)
    readonly property var captionList: Array.from(timeline.captions)
    // Marker lines filtered to the cull span (as captionBlockModel does), so zooming
    // or scrolling with 150+ markers only moves the few markers in view.
    KeyedListModel {
        id: markerLineModel
        keyProperty: "frame"
        values: {
            const from = tl.cullLeft / tl.ppf, to = tl.cullRight / tl.ppf
            // In frame order: the ends are found by halving.
            const firstAt = frame => {
                let low = 0, high = tl.markerFrames.length
                while (low < high) {
                    const mid = (low + high) >> 1
                    if (tl.markerFrames[mid] < frame)
                        low = mid + 1
                    else
                        high = mid
                }
                return low
            }
            return tl.markerList.slice(firstAt(from), firstAt(to + 1e-6))
        }
    }
    // Only the caption blocks in view (with the clips' cull margin, moved in
    // steps): a transcript's caption track is thousands of blocks,
    // each re-placed on every zoom step. Nothing while the track is hidden.
    KeyedListModel {
        id: captionBlockModel
        keyProperty: "id"
        values: {
            if (tl.captionHeight <= 0)
                return []
            const from = tl.cullLeft / tl.ppf, to = tl.cullRight / tl.ppf
            return tl.captionList.filter(c => c.start + c.duration >= from && c.start <= to)
        }
    }
    readonly property int videoRows: tracks.filter(t => t.video).length
    // Each track can be its own height; rows stack from these offsets, with
    // the divider between the video and audio tracks.
    // The caption track sits above the video tracks once there are captions.
    readonly property int captionHeight: captionList.length > 0 || timeline.captionTracks.length > 0 || Ui.captionTrack ? 26 : 0
    // Premiere's split timeline: the video tracks above a draggable divider,
    // the audio tracks below it, each half scrolling on its own. Rows are
    // placed where they show on screen: video rows rise from the divider
    // (V1 against it), audio rows hang below it.
    property real splitPos: -1          // the divider dragged here; -1 places it
    property real videoLift: 0          // the video half scrolled up, away from V1
    property real audioScroll: 0        // the audio half scrolled down, away from A1
    // Blank room opened above the top video track while a drag is held at
    // the top edge, so a clip can be dropped onto a new track there.
    property real dropHeadroom: 0
    readonly property real videoStack: {
        let h = captionHeight
        for (let i = 0; i < videoRows; ++i)
            h += heightOf(i)
        return h
    }
    readonly property real audioStack: {
        let h = busHeight + mixHeight + 24
        for (let i = videoRows; i < rowShapes.length; ++i)
            h += heightOf(i)
        return h
    }
    // Placed: everything fits as one stack; otherwise the audio tracks get
    // their room and the video half at least half the panel.
    readonly property real splitY: {
        const h = lanes.height
        const s = splitPos >= 0 ? splitPos
                : videoStack + dividerHeight + audioStack <= h ? videoStack
                : Math.max(Math.min(videoStack, h / 2), h - dividerHeight - audioStack)
        return Math.round(Math.max(Math.min(24, videoStack), Math.min(s, h - dividerHeight - 24)))
    }
    readonly property real maxVideoLift: Math.max(0, videoStack + dropHeadroom - splitY)
    readonly property real maxAudioScroll: Math.max(0, audioStack - (lanes.height - splitY - dividerHeight))
    onMaxVideoLiftChanged: if (videoLift > maxVideoLift) videoLift = maxVideoLift
    onMaxAudioScrollChanged: if (audioScroll > maxAudioScroll) audioScroll = maxAudioScroll
    // Scrolls the half under `y` by `dy` pixels (positive: further down the tracks).
    function scrollRows(y, dy) {
        if (y < splitY + dividerHeight / 2 && videoRows > 0)
            videoLift = Math.max(0, Math.min(maxVideoLift, videoLift - dy))
        else
            audioScroll = Math.max(0, Math.min(maxAudioScroll, audioScroll + dy))
    }
    readonly property var rowOffsets: {
        const out = []
        let y = splitY + videoLift
        for (let i = 0; i < videoRows; ++i)
            y -= heightOf(i)
        for (let i = 0; i < videoRows; ++i) {
            out.push(y)
            y += heightOf(i)
        }
        y = splitY + dividerHeight - audioScroll
        for (let i = videoRows; i < rowShapes.length; ++i) {
            out.push(y)
            y += heightOf(i)
        }
        out.push(y)
        return out
    }
    // Which rows show in their half (with a margin), a character a row:
    // "0" scrolled out of it. A string, so it changes only when a row comes
    // in or goes out, not on every pixel of a vertical scroll; the clips on
    // rows away from the view do no work, as with the clips past the ends.
    readonly property string rowsShown: {
        const margin = 48
        let s = ""
        for (let i = 0; i < rowShapes.length; ++i) {
            const top = rowOffsets[i], bottom = top + heightOf(i)
            s += (i < videoRows ? bottom > -margin && top < splitY + margin
                                : bottom > splitY + dividerHeight - margin && top < lanes.height + margin) ? "1" : "0"
        }
        return s
    }
    onRowsShownChanged: timeline.setRowsShown(rowsShown)
    // The caption track's top, above the video tracks.
    readonly property real captionY: splitY + videoLift - videoStack
    // Where the audio tracks end: the submixes and the Mix follow.
    readonly property real lanesHeight: rowOffsets[rowOffsets.length - 1]
    // The Mix track under the audio tracks: the master volume and its keyframes.
    readonly property real mixHeight: prefs.timelineShowMix === false ? 0 : 34
    // Submix tracks, a row each between the audio tracks and the Mix.
    readonly property var submixRows: prefs.timelineShowMix === false ? [] : timeline.submixes
    readonly property real busHeight: submixRows.length * 34
    readonly property real dividerY: splitY
    readonly property real viewLeft: lanes.contentX
    readonly property real viewRight: lanes.contentX + lanes.width
    // Each edge of the view lies in the 256 px step from these: they change
    // only when the edge crosses a step, and the clips clear of them know
    // their visible part without reading the scroll on every pixel.
    readonly property real edgeLeft: Math.floor(viewLeft / 256) * 256
    readonly property real edgeRight: Math.floor(viewRight / 256) * 256
    // Clips show inside these bounds. They move in steps, with a
    // margin, so a scroll re-checks every clip's visibility only
    // when it crosses a step, not on every pixel (500-clip timelines).
    onCullLeftChanged: { sweepTimer.restart(); pushViewRange() }
    onCullRightChanged: pushViewRange()
    // The clips' inView role follows the cull span, once per change of
    // zoom or scroll (a zoom moves both), after the step's values settle.
    property bool viewRangePending: false
    function pushViewRange() {
        if (viewRangePending)
            return
        viewRangePending = true
        Qt.callLater(() => {
            viewRangePending = false
            // A batch of clip items a frame; the strips draw the rest.
            timeline.setViewRangeSpread(cullLeft / ppf, cullRight / ppf, 2 / ppf, narrowWidth / ppf)
        })
    }
    Component.onCompleted: {
        layoutPpf = ppf
        thumbnailPpf = ppf
        timeline.setRowsShown(rowsShown)
        timeline.setViewRange(cullLeft / ppf, cullRight / ppf, 2 / ppf, narrowWidth / ppf)
        // Where Ui.activatePanel("timeline") puts the keyboard.
        Ui.timelineViews = Ui.timelineViews.concat([tl])
    }
    Component.onDestruction: Ui.timelineViews = Ui.timelineViews.filter(v => v !== tl)
    Connections {
        target: timeline
        function onModelReset() {
            if (tl.dragMode !== "" || tl.dragIds.length > 0 || tl.trimId > 0) {
                tl.resetDrag()
                tl.endTrimPreview()
            }
            tl.pushViewRange()
        }
    }
    // Clips narrower than this (pixels) get no item: a ClipStrip per half
    // draws them as bars of their colour, one item for all of them.
    readonly property real narrowWidth: 12
    // The sequence (the strips' own `timeline` property hides the name).
    readonly property QtObject timelineModel: timeline
    readonly property var stripRows: rowOffsets.map((y, row) => [y, heightOf(row)])
    readonly property var stripDefaults: {
        const out = {}
        for (const k of ["title", "sequence", "adjustment", "video", "still", "audio", "movie"])
            out[k] = Style.defaultLabel(k)
        return out
    }
    readonly property var stripPalette: Style.clipLabels.map(l => l.color || "#000000")
    readonly property var stripFallbacks: ({ video: Style.videoClip, audio: Style.audioClip, audioSelected: Style.audioClipSelected,
                                             title: Style.titleClip, sequence: Style.sequenceClip, outline: Style.clipOutline })
    function razorCut(id, frame, modifiers) {
        if (modifiers & Qt.ShiftModifier) {
            timeline.clearSelection()
            timeline.splitAt(frame, true)
        } else if (modifiers & Qt.AltModifier) {
            timeline.splitClipOnly(id, frame)
        } else if (timeline.isSelected(id) && timeline.selectionCount > 1) {
            timeline.splitAt(frame)
        } else {
            timeline.splitClip(id, frame)
        }
    }
    // A click or drag on a narrow clip: picked (Shift adds), dragged to move,
    // its menu, or cut.
    function stripPress(strip, mouse, dragState) {
        const id = strip.clipAt(mouse.x, mouse.y)
        if (!id || (Ui.tool !== "select" && Ui.tool !== "razor")) {
            mouse.accepted = false
            return
        }
        tl.commitZoomLayout()
        Ui.activePanel = "timeline"
        Ui.activeMonitor = "program"
        if (mouse.button === Qt.RightButton) {
            if (!timeline.isSelected(id))
                timeline.select(id, false)
            openClipMenu(id, 0)
        } else if (Ui.tool === "razor") {
            razorCut(id, razorFrame(strip.x + mouse.x), mouse.modifiers)
        } else {
            const shift = (mouse.modifiers & Qt.ShiftModifier) !== 0
            const alt = (mouse.modifiers & Qt.AltModifier) !== 0
            const wasSelected = timeline.isSelected(id)
            const c = timeline.clip(id)
            if (dragState && c && c.clipId) {
                tl.dragCancelled = false
                dragState.clipId = id
                dragState.startFrame = c.start
                dragState.length = c.length
                dragState.row = tl.rowOfTrack[c.track] !== undefined ? tl.rowOfTrack[c.track] : tl.rowAt(mouse.y)
                dragState.isVideo = c.isVideo === true
                dragState.pressX = strip.x + mouse.x
                dragState.pressY = mouse.y
                dragState.dragging = false
                dragState.narrowOnRelease = wasSelected && !shift && !alt
            }
            if (alt)
                timeline.selectSingle(id, shift)
            else if (!wasSelected || shift)
                timeline.select(id, shift)
            if (dragState && c && c.clipId) {
                tl.dragIds = timeline.dragGroup(id)
                tl.dragVideo = c.isVideo === true
            }
        }
    }
    component Strip: ClipStrip {
        id: strip
        timeline: tl.timelineModel
        x: lanes.contentX
        width: lanes.width
        height: lanes.height
        z: 0.5
        ppf: tl.ppf
        minWidth: tl.narrowWidth
        rows: tl.stripRows
        labelColors: tl.stripPalette
        defaultLabels: tl.stripDefaults
        fallbackColors: tl.stripFallbacks
        hidden: tl.dragIds
        MouseArea {
            id: stripMouse
            anchors.fill: parent
            enabled: strip.count > 0
            preventStealing: true
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            property int clipId: 0
            property real startFrame: 0
            property real length: 1
            property int row: 0
            property bool isVideo: true
            property real pressX: 0
            property real pressY: 0
            property bool dragging: false
            property bool narrowOnRelease: false
            onPressed: (mouse) => {
                clipId = 0
                dragging = false
                narrowOnRelease = false
                tl.stripPress(strip, mouse, stripMouse)
            }
            onPositionChanged: (mouse) => {
                if (!pressed || clipId <= 0 || Ui.tool !== "select" || tl.dragCancelled)
                    return
                const curX = strip.x + mouse.x
                const dx = curX - pressX, dy = mouse.y - pressY
                if (!dragging && Math.abs(dx) < 4 && Math.abs(dy) < 4)
                    return
                dragging = true
                const shifted = (mouse.modifiers & Qt.ShiftModifier) !== 0
                const upDown = shifted && Math.abs(dy) > Math.abs(dx)
                let f = Math.max(-startFrame, Math.round(dx / Math.max(0.0001, tl.ppf)))
                tl.snapLineFrame = -1
                if (upDown || (Math.abs(dx) < 4 && Math.abs(dy) >= 4)) {
                    f = 0
                } else if (Ui.snapping) {
                    const hit = timeline.snapMove(startFrame + f, length,
                                                  Math.max(1, Math.round(10 / tl.ppf)), tl.dragIds, program.position)
                    f = hit[0] - startFrame
                    tl.snapLineFrame = hit[1]
                }
                tl.dragMode = "move"
                tl.dragFrames = f
                tl.dragCopy = (mouse.modifiers & Qt.AltModifier) !== 0
                tl.dragInsert = (mouse.modifiers & Qt.ControlModifier) !== 0
                const pinned = shifted && !upDown
                tl.dragRows = pinned ? 0 : tl.rowAt(tl.rowY(row) + tl.heightOf(row) / 2 + dy) - row
                tl.showHint(tl.signedTimecode(f), strip, mouse.x, mouse.y)
            }
            onReleased: (mouse) => {
                if (mouse.button === Qt.RightButton)
                    return
                if (tl.dragCancelled) {
                    tl.dragCancelled = false
                    clipId = 0
                    dragging = false
                    narrowOnRelease = false
                    return
                }
                if (dragging && clipId > 0) {
                    const ids = tl.dragIds, frames = tl.dragFrames, rows = tl.dragRows
                    const copy = tl.dragCopy, insert = tl.dragInsert
                    tl.resetDrag()
                    if (insert)
                        timeline.insertMoveClips(ids, frames, rows, copy)
                    else if (copy && (frames !== 0 || rows !== 0))
                        timeline.duplicateClips(ids, frames, rows)
                    else if (frames !== 0 || rows !== 0)
                        timeline.moveClips(ids, frames, rows, true)
                } else {
                    tl.resetDrag()
                    if (narrowOnRelease && clipId > 0 && !(mouse.modifiers & (Qt.ShiftModifier | Qt.AltModifier)))
                        timeline.select(clipId, false)
                }
                clipId = 0
                dragging = false
                narrowOnRelease = false
            }
            onCanceled: {
                tl.resetDrag()
                clipId = 0
                dragging = false
                narrowOnRelease = false
            }
        }
    }
    // Bucket the right edge itself. Rounding the width up separately
    // added as much as 512 px of clip delegates beyond the viewport at
    // the start of a sequence. Keep a lead for scrolling in both directions.
    readonly property real cullLeft: Math.floor(lanes.contentX / 256) * 256 - 256
    readonly property real cullRight: Math.ceil(viewRight / 128) * 128 + 64

    // Drag preview state, read by every clip.
    property var dragIds: []
    property string dragMode: ""
    property real dragFrames: 0
    // Resolve linked clips and adjacent edges once, before the pointer moves.
    property var trimGroup: ({})
    readonly property var cutPreview: dragMode === "trim" ? trimGroup
                                      : dragMode === "roll" && trimId > 0 ? timeline.rollLimits(trimId, trimHead)
                                      : dragMode === "slide" && dragIds.length ? timeline.slidePreview(dragIds[0]) : ({})
    onCutPreviewChanged: syncPinnedClips()
    function syncPinnedClips() {
        const ids = []
        if (dragIds && dragIds.length)
            for (const id of dragIds) ids.push(id)
        if (trimId > 0)
            ids.push(trimId)
        for (const k in rippleFollowers)
            if (rippleFollowers[k]) ids.push(Number(k))
        if (cutPreview.edges)
            for (const id in cutPreview.edges) ids.push(Number(id))
        timeline.setPinnedClips(ids, trimLink)
    }
    onDragIdsChanged: syncPinnedClips()
    onTrimIdChanged: syncPinnedClips()
    onTrimLinkChanged: syncPinnedClips()
    onRippleFollowersChanged: syncPinnedClips()
    // Clip ids being dragged, as a set: each clip asks whether it's one.
    readonly property var dragSet: { const m = {}; for (const id of dragIds) m[id] = true; return m }
    // Escape during a drag cancels it: the release that follows is ignored.
    property bool dragCancelled: false
    function cancelDrag() {
        if (dragMode === "")
            return false
        dragCancelled = true
        resetDrag()
        endTrimPreview()
        Ui.slipPreview = null
        return true
    }
    // Edge auto-scroll: while a clip or edge is dragged within 30 px of
    // either side of the lanes, the view scrolls and the drag follows.
    property point dragScenePoint: Qt.point(-1, -1)
    property var dragRefresh: null
    function noteDragPointer(item, x, y, refresh) {
        dragScenePoint = item.mapToItem(null, x, y)
        dragRefresh = refresh
    }
    Timer {
        interval: 16
        repeat: true
        running: tl.dragMode !== "" && tl.dragRefresh !== null
        onTriggered: {
            const p = lanes.mapFromItem(null, tl.dragScenePoint.x, tl.dragScenePoint.y)
            const edge = 44
            let step = 0
            if (p.x < edge && lanes.contentX > 0)
                step = -Math.max(2, (edge - p.x) * 0.6)
            else if (p.x > lanes.width - edge && p.x <= lanes.width + 240)
                step = Math.max(2, (p.x - lanes.width + edge) * 0.6)
            if (step === 0)
                return
            const before = lanes.contentX
            // Extend scrollable tail dynamically while dragging past the sequence end (#66).
            if (step > 0 && lanes.contentX + step > tl.maxContentX())
                tl.dragExtraWidth = Math.min(200000, tl.dragExtraWidth + step * 2)
            lanes.contentX = Math.max(0, Math.min(tl.maxContentX(), lanes.contentX + step))
            if (lanes.contentX !== before && tl.dragRefresh)
                tl.dragRefresh()
        }
    }
    // Live Ripple Edit: {clip id: true} for the clips a ripple trim drags along.
    property var rippleFollowers: ({})
    // What the Program Monitor's Timecode Overlay During Edit shows: set
    // while a clip edit runs, only when the frame count changes.
    readonly property var editFeedback: {
        if (dragMode === "" || dragMode === "marquee")
            return null
        const id = trimId > 0 && dragMode !== "move" && dragMode !== "slide" && dragMode !== "slip" ? trimId : (dragIds.length ? dragIds[0] : 0)
        const c = id ? timeline.clip(id) : null
        if (!c)
            return null
        const d = Math.round(dragFrames)
        const point = dragMode === "move" || dragMode === "slide" ? c.start + d
                    : dragMode === "slip" ? c.start
                    : trimHead ? c.start + d : c.start + c.length + d
        return { mode: dragMode, delta: d, frame: point }
    }
    onEditFeedbackChanged: Ui.editFeedback = editFeedback
    property int dragRows: 0
    property bool dragVideo: true
    // The dragged clips of the other kind (the linked audio of dragged
    // video): their top and bottom rows, found once per drag.
    readonly property var dragOtherSpan: {
        let low = -1, high = -1
        if (dragMode === "move")
            for (const id of dragIds) {
                const c = timeline.clip(id)
                const row = c && c.track !== undefined && (c.isVideo === true) !== dragVideo ? rowOfTrack[c.track] : undefined
                if (row === undefined)
                    continue
                low = low < 0 ? row : Math.min(low, row)
                high = Math.max(high, row)
            }
        return { low: low, high: high }
    }
    // Premiere's linked drag: they go the mirror way (V1 up to V2 takes A1
    // down to A2), stopping at their last track; as moveClips(..., true).
    readonly property int dragMirrorRows: {
        if (dragRows === 0 || dragZone > 0 || dragOtherSpan.high < 0)
            return 0
        const first = dragVideo ? videoRows : 0, last = dragVideo ? tracks.length - 1 : videoRows - 1
        return Math.max(first - dragOtherSpan.low, Math.min(last - dragOtherSpan.high, -dragRows))
    }
    // Alt-drag copies the clips, Ctrl-drag inserts them (Premiere's
    // modifiers); the originals stay put and an outline shows where.
    property bool dragCopy: false
    property bool dragInsert: false
    property bool dragRearrange: false
    // Where each dragged clip will land, as outlines in lane coordinates.
    // The dragged clips looked up once per drag, not on every pointer step.
    readonly property var dragGhostClips: {
        if (dragMode !== "move" || !(dragCopy || dragInsert))
            return []
        const out = []
        for (const id of dragIds) {
            const c = timeline.clip(id)
            if (c && c.track !== undefined)
                out.push({ track: c.track, video: c.isVideo === true, start: c.start, length: c.length, speed: c.speed || 1,
                           path: c.kind === "media" && !c.isVideo ? c.path : "", inUs: c.inPoint * 1e6 / timeline.fps })
        }
        return out
    }
    // Track index -> row, made once per track change, not per ghost per step.
    readonly property var rowOfTrack: {
        const map = {}
        for (let i = 0; i < tracks.length; ++i)
            map[tracks[i].index] = i
        return map
    }
    readonly property var dragGhosts: {
        const out = []
        for (const c of dragGhostClips) {
            const found = rowOfTrack[c.track]
            const row = found === undefined ? -1 : found
            if (row < 0)
                continue
            const target = c.video === dragVideo
                ? (c.video ? Math.max(0, Math.min(videoRows - 1, row + dragRows)) : Math.max(videoRows, Math.min(tracks.length - 1, row + dragRows)))
                : row + dragMirrorRows
            out.push({ x: (c.start + dragFrames) * ppf, y: rowY(target) + 1, w: Math.max(2, c.length * ppf), h: heightOf(target) - 2,
                       path: c.path, inUs: c.inUs, endUs: c.inUs + c.length * c.speed * 1e6 / timeline.fps })
        }
        return out
    }
    property int trimId: 0
    property bool trimHead: false
    property int trimLink: 0
    property real razorX: -1
    property string hint: ""
    property point hintAt

    // Drop preview for media dragged from the bin.
    property bool dropping: false
    property real dropFrame: 0
    property real dropLength: 0
    property var dropRows: []
    // 1 or 2 while a drop (or a clip drag, dragZone) would make a new
    // video or audio track (newTrackZone).
    property int dropZone: 0
    property int dragZone: 0
    // The outline of a clip on the track a drop or drag would make.
    function newTrackRect(zone) {
        if (zone === 1) {
            const top = Math.max(0, captionY - trackHeight)
            return Qt.rect(0, top + 1, 0, Math.max(4, captionY - top - 2))
        }
        return Qt.rect(0, lanesHeight + 1, 0, trackHeight - 2)
    }
    // A clip drag released over a new-track zone: make the track, then
    // move the clips onto it, as one undo step.
    function moveToNewTrack(ids, frames, clipRow, video) {
        const rowsBefore = tracks.length
        timeline.beginGesture()
        const made = timeline.addTrack(video)
        if (made)
            timeline.moveClips(ids, frames, video ? -(clipRow + 1) : rowsBefore - clipRow)
        timeline.endGesture()
        return made
    }

    // While a header's edge is dragged, its height previews here and is
    // stored once on release (storing rebuilds the track list).
    property int resizingRow: -1
    property int resizingHeight: 0
    // Each row's stored height and half ("36v,0a,..."): a string notifies
    // only when it changes. heightOf() and rowOffsets read this, not the
    // track list, which is new on every mute, solo or fader step: each of
    // those re-placed every row, lane and clip near the view.
    readonly property string rowShape: tracks.map(t => (t.height > 0 ? t.height : 0) + (t.video ? "v" : "a")).join(",")
    readonly property var rowShapes: rowShape === "" ? [] : rowShape.split(",").map(p => ({ height: parseInt(p), video: p.endsWith("v") }))
    function heightOf(row) {
        if (row === resizingRow)
            return resizingHeight
        const t = rowShapes[row]
        const h = t && t.height > 0 ? t.height : trackHeight
        const scaled = zoomScale !== 1 && t && (zoomVideo === undefined || t.video === zoomVideo)
        return scaled ? Math.max(22, Math.min(400, Math.round(h * zoomScale))) : h
    }
    // While a round end of a half's zoom bar is dragged, that half's tracks
    // (zoomVideo; every track when undefined) scale by this, live; the
    // release stores the heights.
    property real zoomScale: 1
    property var zoomVideo: undefined
    function commitZoomScale() {
        const s = zoomScale, video = zoomVideo
        zoomScale = 1
        zoomVideo = undefined
        if (s === 1)
            return
        const fit = (h) => Math.max(22, Math.min(400, Math.round(h * s)))
        for (const t of tracks) {
            if (video !== undefined && t.video !== video)
                continue
            if (t.height > 0 || video !== undefined)
                timeline.setTrackHeight(t.index, fit(t.height > 0 ? t.height : trackHeight))
        }
        if (video === undefined)
            prefs.set("timelineTrackHeight", Math.max(24, Math.min(160, Math.round(prefs.timelineTrackHeight * s))))
    }
    function rowY(row) { return rowOffsets[Math.max(0, Math.min(row, rowOffsets.length - 1))] }
    // The row in the half under `y`, the nearest one past either end.
    function rowAt(y) {
        const audio = videoRows === 0 || (videoRows < tracks.length && y >= splitY + dividerHeight / 2)
        const from = audio ? videoRows : 0, to = audio ? tracks.length : videoRows
        for (let i = from; i < to; ++i)
            if (y < rowOffsets[i] + heightOf(i))
                return i
        return Math.max(0, to - 1)
    }
    // The row under `y`, or -1 over blank space or the divider.
    function rowUnder(y) {
        const row = rowAt(y)
        return row < tracks.length && y >= rowOffsets[row] && y < rowOffsets[row] + heightOf(row) ? row : -1
    }
    // Over the blank space above the top video track (and its caption
    // track) or below the bottom audio track: a drop there makes a new
    // track, as in Premiere. 0 elsewhere, 1 for a new video, 2 audio.
    function newTrackZone(y) {
        if (y < splitY && videoRows > 0 && y < captionY)
            return 1
        if (y >= splitY + dividerHeight && y >= lanesHeight)
            return 2
        return 0
    }
    // While dragging at the top of the video half, open blank room above
    // the top track and scroll to it; it closes once the drag ends.
    function followDragEdge(y) {
        if (y < 14 && y < splitY && dropHeadroom === 0) {
            dropHeadroom = 40
            videoLift = maxVideoLift
        }
    }
    function frameAt(x) { return Math.max(0, Math.round(x / ppf)) }
    // Where the last snap caught, for the snap indicator; -1 when it didn't.
    property real snapLineFrame: -1
    function snap(frame, exclude) {
        // A trim preview moves the playhead; snap to where it was.
        const s = Ui.snapping ? timeline.snap(frame, Math.max(1, Math.round(10 / ppf)), exclude || [], trimReturn >= 0 ? trimReturn : program.position) : frame
        snapLineFrame = s !== frame ? s : -1
        return s
    }
    function razorFrame(x) { return snap(frameAt(x), []) }
    // The furthest out the ruler goes: the whole sequence across the view,
    // as Premiere stops, so zooming out never leaves the lanes half empty.
    readonly property real minPpf: Math.max(0.002, Math.min(80, (lanes.width - 60) / Math.max(1, timeline.duration + timeline.fps * 10)))
    function zoomBy(factor, anchorX) {
        // Past the closest zoom: the Sample View takes over, at the playhead.
        if (factor > 1 && ppf >= 80 && sampleLens.clipId < 0) {
            sampleLens.openAtPlayhead()
            return
        }
        const headX = program.position * ppf - lanes.contentX
        const headVisible = headX >= 0 && headX <= lanes.width
        const ax = anchorX !== undefined ? Math.max(0, Math.min(lanes.width, anchorX))
                 : (headVisible ? headX : lanes.width * 0.5)
        const frame = (lanes.contentX + ax) / ppf
        const next = Math.max(minPpf, Math.min(80, ppf * factor))
        // The frame under the pointer stays under it; the view never runs
        // past either end.
        const maxX = Math.max(0, (timeline.duration + Math.max(300, timeline.fps * 60)) * next - lanes.width)
        // On a whole pixel: the Flickable rounds its position whenever the
        // content width changes, so a fractional one moved the view twice
        // per step (rounded, then here), and every clip in view with it.
        let to = frame * next - ax
        // Playing, the view follows the playhead: zoomed out of view at the
        // pointer, playback pulled the view back to it at every step. It
        // stays in view instead, as near its place as that allows (Smooth
        // Scroll keeps it in the middle).
        if (program.playing && typeof prefs !== "undefined" && prefs.timelineScroll !== "none" && headX >= -1 && headX <= lanes.width) {
            const head = program.position * next, middle = lanes.width / 2, smooth = prefs.timelineScroll === "smooth"
            to = smooth && headX >= middle - 2 ? head - middle
               : Math.floor(Math.min(head - Math.max(0, Math.min(headX, 24)), Math.max(head - (smooth ? middle : Math.max(middle, lanes.width - 60)), to)))
        }
        const x = Math.round(Math.max(0, Math.min(maxX, to)))
        setView(next, x)
    }
    // The furthest the view scrolls at the current zoom (as zoomBy keeps it).
    function maxContentX(ppf) {
        return Math.max(0, (timeline.duration + Math.max(300, timeline.fps * 60)) * (ppf || Ui.pxPerFrame) + tl.dragExtraWidth - lanes.width)
    }
    // Page Up / Page Down: a screen of time back or forward; the playhead
    // goes to the left edge of the new view, as in Premiere.
    function pageBy(direction) {
        const frames = Math.max(1, Math.floor(lanes.width / ppf))
        const target = Math.max(0, Math.round(lanes.contentX / ppf) + direction * frames)
        lanes.contentX = Math.min(maxContentX(), target * ppf)
        program.pause()
        program.seek(target)
    }
    function zoomToRange(from, to) {
        const frames = Math.max(1, to - from)
        const next = Math.max(minPpf, Math.min(80, lanes.width / frames))
        setView(next, Math.max(0, Math.min(maxContentX(next), from * next)))
    }
    function zoomToFit() {
        setView(Math.max(minPpf, Math.min(80, (lanes.width - 60) / Math.max(1, timeline.duration))), 0)
    }
    function resetDrag() {
        snapLineFrame = -1
        dragRefresh = null
        if (Object.keys(rippleFollowers).length > 0)
            rippleFollowers = ({})
        dragIds = []
        dragMode = ""
        dragFrames = 0
        dragRows = 0
        dragCopy = false
        dragInsert = false
        dragRearrange = false
        trimGroup = ({})
        trimId = 0
        trimLink = 0
        hint = ""
        Ui.statusHint = ""
        dropHeadroom = 0
        dragZone = 0
        Ui.slipPreview = null
    }
    // The time readout follows the pointer, just below it, as Premiere's does.
    function showHint(text, item, x, y) {
        const p = item.mapToItem(tl, x, y)
        hintAt = Qt.point(Math.max(4, Math.min(tl.width - 260, p.x - 20)), Math.min(tl.height - 30, p.y + 26))
        hint = text
    }
    property int menuClip: 0
    property int menuSync: 0 // the menu clip's out-of-sync frames
    function openClipMenu(id, sync) {
        // Read fresh on every open (a binding on menuClip kept the last
        // open's checks when the same clip was right-clicked again), and
        // the selection-wide checks only now, not on every selection change.
        // Read once, before the clip id changes: the rows' checks run once
        // for the new clip, not again for each of the two.
        menuData = id > 0 ? (timeline.clip(id) || ({})) : ({})
        menuDataRead = true
        menuClip = id
        menuDataRead = false
        menuSync = sync || 0
        menuThroughEdits = timeline.throughEditCount(timeline.selection)
        menuMulticam = timeline.selection.some(i => timeline.multicamEnabled(i))
        clipMenu.popup()
    }
    property int menuThroughEdits: 0
    property bool menuMulticam: false
    // Set from elsewhere, the clip id brings its data with it.
    property bool menuDataRead: false
    onMenuClipChanged: if (!menuDataRead) menuData = menuClip > 0 ? (timeline.clip(menuClip) || ({})) : ({})
    function addBandKey(clipItem, contentX, localY) {
        const value = 1 - Math.max(0, Math.min(1, (localY - 14) / Math.max(1, clipItem.height - 16)))
        timeline.setBand(clipItem.clipId, value, frameAt(contentX), true)
    }
    // Picked rubber-band keys ({from, y}) moved by `shift` frames and `dy`
    // band units, in order, then picked again where they landed.
    function moveBandKeys(id, index, key, moves, shift, dy) {
        for (const g of moves)
            timeline.moveBandKey(id, g.from, g.from + shift, Math.max(0, Math.min(1, g.y + dy)))
        Ui.selectedKeys = moves.map(g => ({ clipId: id, index: index, key: key, frame: g.from + shift, band: true }))
    }
    function signedTimecode(frames) { return (frames < 0 ? "-" : "+") + timeline.timecode(Math.abs(frames)) }

    // Edge trims preview in the Program Monitor: the composite at the new
    // edit point, or, with Composite Preview During Trim off, the trimmed
    // clip's own frame. The playhead comes back afterwards.
    property real trimReturn: -1
    function trimPreview(clipItem, head, d) {
        // While it plays, the monitor keeps playing, as Premiere's does: the
        // preview parks the picture on the edit point, which stopped
        // playback the moment an edge was dragged.
        if (program.playing)
            return
        const frame = head ? clipItem.start + d : clipItem.start + clipItem.length + d - 1
        if (prefs.timelineTrimComposite) {
            // The monitor shows the edit point; the playhead stays where it
            // is and nothing sounds (it used to move there and scrub).
            trimReturn = program.position
            program.preview(Math.max(0, frame))
        } else if (clipItem.isVideo && clipItem.kind === "media") {
            const into = head ? d : clipItem.length + d - 1
            const us = clipItem.inUs + into * clipItem.usPerFrame * clipItem.speed
            Ui.trimFrame = "image://thumb/" + Math.round(us / 40000) * 40000 + "/" + encodeURIComponent(clipItem.path)
        }
    }
    function endTrimPreview() {
        Ui.trimFrame = ""
        if (trimReturn >= 0) {
            program.endPreview()
            trimReturn = -1
        }
    }

    // The work area bar, and what the render commands cover: the work area
    // while its bar shows, else In to Out (the whole sequence without marks).
    readonly property bool workAreaShown: prefs.timelineWorkArea
    readonly property real workStart: Math.max(0, timeline.workIn)
    readonly property real workEnd: Math.max(workStart + 1, timeline.workOut >= 0 ? timeline.workOut : timeline.duration)
    function renderRange() {
        if (workAreaShown)
            return [workStart, workEnd]
        return [timeline.inPoint >= 0 ? timeline.inPoint : 0, timeline.outPoint >= 0 ? timeline.outPoint : timeline.duration]
    }
    // Starts a render; minCost 2 renders only red (Render Effects In to
    // Out), 1 red and yellow. Play after rendering previews picks up from
    // the start once it finishes.
    property real playAfterFrom: -1
    property real playAfterTo: -1
    property int playAfterCost: 1
    function render(from, to, minCost) {
        if (previews.busy || to <= from)
            return
        playAfterFrom = prefs.timelinePlayAfterRender ? from : -1
        playAfterTo = to
        playAfterCost = minCost || 1
        previews.render(from, to, minCost || 1)
    }
    function renderSelection() {
        const ids = timeline.selection.slice()
        if (ids.length === 0)
            return
        let from = 1e15, to = 0
        for (const id of ids) {
            const c = timeline.clip(id)
            if (!c || c.start === undefined)
                continue // a stale id
            from = Math.min(from, c.start)
            to = Math.max(to, c.start + c.length)
        }
        if (to > from)
            render(from, to, 1)
    }
    function setWorkPoint(isIn) {
        const frame = program.position
        if (isIn)
            timeline.setWorkArea(frame, timeline.workOut >= 0 && timeline.workOut > frame ? timeline.workOut : -1)
        else
            timeline.setWorkArea(timeline.workIn >= 0 && timeline.workIn < frame ? timeline.workIn : -1, frame)
    }
    Connections {
        target: previews
        function onBusyChanged() {
            if (previews.busy || tl.playAfterFrom < 0)
                return
            const from = tl.playAfterFrom, to = tl.playAfterTo, cost = tl.playAfterCost
            tl.playAfterFrom = -1
            // Only a finished render plays: nothing left that it was asked to do.
            const bar = previews.renderBar
            const left = bar.some(s => s.from < to && s.to > from && (s.state === "heavy" || (cost < 2 && s.state === "live")))
            if (!left) {
                program.seek(from)
                program.play()
            }
        }
    }

    // Saves the wrench menu's settings as a named preset.
    function saveDisplayPreset() {
        prompt.ask(qsTr("Save Timeline Display Preset"), qsTr("My Timeline Display"), (name) => { if (name) displayPresets.capture(name) })
    }
    // Timeline preferences that answer engine events.
    Connections {
        target: timeline
        // The first clip's HDR set the sequence's color setup: often a
        // phone's HLG on a sequence meant for SDR, so ask.
        function onColorSetupFromClip(name, space) {
            const label = space === "rec2100pq" ? qsTr("Rec. 2100 PQ (HDR)") : qsTr("Rec. 2100 HLG (HDR)")
            const settle = (value) => {
                const info = timeline.sequenceInfo(timeline.activeSequence)
                const next = Object.assign({}, timeline.sequenceSettings)
                if (value)
                    next.workingColorSpace = value
                else
                    next.colorFromClip = ""
                timeline.applySequenceSettings(info.width, info.height, info.fpsNum, info.fpsDen, next, false)
            }
            confirm.ask(qsTr("Sequence Color Setup"),
                        qsTr("The sequence's color setup was set from its first clip, “%1”: %2. That may be wrong if you're delivering SDR (an iPhone's HLG video, for one). Color Management shows this until you decide.").arg(name).arg(label),
                        qsTr("Keep HDR"), () => settle(""),
                        qsTr("Use Rec. 709"), () => settle("rec709"))
        }
        function onClipMismatch(name, width, height, fpsNum, fpsDen) {
            confirm.ask(qsTr("Clip Mismatch Warning"),
                        qsTr("“%1” (%2 × %3, %4 fps) doesn't match the sequence settings. Change the sequence to match the clip?")
                            .arg(name).arg(width).arg(height).arg(Number(fpsNum / Math.max(1, fpsDen)).toFixed(2).replace(/\.00$/, "")),
                        qsTr("Change Sequence Settings"), () => timeline.setSequenceFormat(width, height, fpsNum, fpsDen),
                        qsTr("Keep Existing Settings"), () => {})
        }
    }
    Connections {
        target: session
        // Set focus on the Timeline when performing Insert/Overwrite edits.
        function onSourceEdited() {
            if (!prefs.timelineFocusAfterEdit)
                return
            Ui.activePanel = "timeline"
            Ui.activeMonitor = "program"
            tl.forceActiveFocus()
        }
    }
    AddTracksDialog { id: addTracksDialog }
    DeleteTracksDialog { id: deleteTracksDialog }
    HeaderEditor { id: headerEditor }
    DisplayPresetsDialog { id: displayPresets }
    FitClipDialog { id: fitClipDialog }
    property alias fitClip: fitClipDialog
    // Four-point edits that don't fit: the remembered answer, or ask.
    Connections {
        target: session
        function onFitClipNeeded(overwrite, sourceFrames, sequenceFrames) {
            if (prefs.timelineFitClip)
                session.editSourceFit(overwrite, prefs.timelineFitClip)
            else
                fitClipDialog.ask(overwrite, sourceFrames, sequenceFrames)
        }
    }
    // Build a selected-gap descriptor covering the clicked track and any
    // linked/sync-locked partner tracks that share the empty range.
    function makeGap(track, gap, singleOnly) {
        const primaryRow = rowOfTrack[track]
        let rows = []
        if (!singleOnly && gap && gap.tracks && gap.tracks.length > 0) {
            for (const t of gap.tracks) {
                const r = rowOfTrack[t]
                if (r !== undefined && r >= 0 && rows.indexOf(r) < 0)
                    rows.push(r)
            }
        }
        if (rows.length === 0 && primaryRow !== undefined && primaryRow >= 0)
            rows = [primaryRow]
        return { track: track, row: primaryRow, start: gap.start, end: gap.end, rows: rows }
    }
    function openAddTracks() { addTracksDialog.openWith(1, 1) }
    function openDeleteTracks() { deleteTracksDialog.openFor() }
    function customizeHeader(video) { headerEditor.openFor(video) }
    // The matching row of the other kind by place, not by name (renamed
    // tracks broke it): V1 <-> A1, V2 <-> A2..., counted out from where the
    // video rows meet the audio rows; the furthest one when there's no match.
    function partnerRow(row) {
        const t = tracks[row]
        const vids = [], auds = []
        for (let i = 0; i < tracks.length; ++i)
            (tracks[i].video ? vids : auds).push(i)
        if (t.video) {
            if (auds.length === 0)
                return -1
            const k = vids.length - 1 - vids.indexOf(row)
            return auds[Math.min(k, auds.length - 1)]
        }
        if (vids.length === 0)
            return -1
        const k = auds.indexOf(row)
        return vids[Math.max(0, vids.length - 1 - k)]
    }
    // Finder files dropped at lane point (x, y): each is imported (now,
    // so it can be placed) and goes on the track under the drop, the next
    // one after it; a project file opens instead.
    // Files dragged from the system: their kind and length aren't known
    // until they're read, so the ghost is a nominal five seconds on the
    // row under the pointer, or a new track above or below.
    function updateFileDrop(x, y) {
        followDragEdge(y)
        dropZone = newTrackZone(y)
        dropLength = Math.max(1, Math.round(5 * timeline.fps))
        dropFrame = Ui.snapping ? Math.max(0, snap(frameAt(x), [])) : frameAt(x)
        const rows = dropZone === 0 && tracks.length > 0 ? [rowAt(y)] : []
        if (rows.length !== dropRows.length || rows.some((r, i) => r !== dropRows[i]))
            dropRows = rows
        dropping = true
    }
    function dropFiles(urls, x, y, insert, zone) {
        const paths = urls.map(u => Ui.localPath(u))
        const projects = paths.filter(p => project.isProjectFile(p))
        if (projects.length > 0)
            project.openOrImport(projects)
        // Caption files go onto the caption track, the first caption at the drop.
        const captionFile = /\.(srt|vtt|scc|mcc|stl|dfxp|ttml)$/i
        let frame = Math.max(0, frameAt(x))
        for (const path of paths.filter(p => captionFile.test(p)))
            timeline.importSrt(path, frame)
        const media = paths.filter(p => !project.isProjectFile(p) && !captionFile.test(p))
        if (media.length === 0)
            return
        // Probe any new files off the GUI thread in parallel, then place the
        // whole drop in one undo step without freezing the window.
        const startFrame = Ui.snapping && zone !== undefined ? dropFrame : frame
        const dropRow = rowAt(y)
        mediaPool.addBatchLater(media, 0, (joined) => {
            const ready = typeof joined === "string" && joined.length > 0 ? joined.split("\n") : []
            if (ready.length === 0)
                return
            timeline.beginGesture()
            const rowsBefore = tracks.length
            const track = zone > 0 && timeline.addTrack(zone === 1) ? rowsBefore : timeline.trackAtRow(dropRow)
            let at = startFrame
            for (const path of ready) {
                const ids = timeline.placeMedia(path, at, track, insert)
                const first = ids && ids.length > 0 ? timeline.clip(ids[0]) : null
                if (first)
                    at = first.start + first.length
            }
            timeline.endGesture()
        })
    }
    // A typed offset ("+15", "-1.00", "+115" for 1 second 15 frames, as
    // Premiere reads digits): the picked edit points trim by it, else the
    // picked clips move by it. Returns whether anything changed.
    function offsetFrames(text) {
        const t = text.trim()
        const sign = t.startsWith("-") ? -1 : 1
        const body = t.replace(/^[+-]/, "")
        if (body === "")
            return 0
        let frames
        if (/^\d+$/.test(body)) {
            const n = parseInt(body, 10), fps = Math.round(timeline.fps)
            frames = (((Math.floor(n / 1000000) * 60 + Math.floor(n / 10000) % 100) * 60 + Math.floor(n / 100) % 100) * fps) + n % 100
        } else {
            frames = timeline.parseTimecode(body, 0)
            if (!(frames >= 0))
                return 0
        }
        return sign * frames
    }
    function applyOffset(text) {
        const frames = offsetFrames(text)
        if (frames === 0)
            return false
        if (Ui.selectedEdits.length > 0)
            return Ui.trimSelectedEdits(frames)
        return timeline.nudgeSelection(frames)
    }
    property bool offsetTyping: false
    function startOffset(sign) {
        offsetEntry.text = sign
        offsetTyping = true
        offsetEntry.forceActiveFocus()
    }
    function updateDrop(x, y) {
        const media = Ui.dragMedia
        if (!media)
            return
        followDragEdge(y)
        const zone = newTrackZone(y)
        dropZone = zone === 1 && media.hasVideo !== false ? 1 : zone === 2 && media.hasAudio ? 2 : 0
        const row = dropZone === 1 ? 0 : dropZone === 2 ? tracks.length - 1 : rowAt(y)
        // A library graphic carries no times: it drops as a still would, so
        // the length (and the snapped frame) stays a number.
        const startUs = Math.max(0, media.inUs || 0)
        const endUs = media.outUs > 0 ? media.outUs : (media.isStill || !(media.durationUs > 0) ? startUs + 5e6 : media.durationUs)
        dropLength = Math.max(1, Math.floor((endUs - startUs) * timeline.fps / 1e6))
        let frame = frameAt(x)
        if (Ui.snapping) {
            const s = snap(frame, [])
            frame = s !== frame ? s : snap(frame + dropLength, []) - dropLength
        }
        dropFrame = Math.max(0, frame)
        const rows = []
        const video = tracks[row].video
        // A new track's partner is the last one of the other kind, where
        // placeMedia puts it.
        const partner = dropZone === 1 ? tracks.length - 1 : dropZone === 2 ? 0 : partnerRow(row)
        if ((video ? media.hasVideo : media.hasAudio) && dropZone === 0)
            rows.push(row)
        if ((video ? media.hasAudio : media.hasVideo) && partner >= 0)
            rows.push(partner)
        // Same rows: the ghost clips stay, rather than being made again
        // on every pointer move.
        if (rows.length !== dropRows.length || rows.some((r, i) => r !== dropRows[i]))
            dropRows = rows
        dropping = true
    }
    onDroppingChanged: {
        Ui.dropPreview = dropping
        if (!dropping) {
            dropZone = 0
            dropHeadroom = 0
        }
    }

    // One half of the split headers or lanes: it clips what scrolls out of
    // it, and its inner item keeps the panel's own coordinates.
    component Half: Item {
        property bool audio
        readonly property alias inner: innerItem
        y: audio ? tl.splitY + tl.dividerHeight : 0
        height: audio ? Math.max(0, lanes.height - y) : tl.splitY
        clip: true
        readonly property alias clips: clipLayer
        Item {
            id: innerItem
            y: -parent.y; width: parent.width; height: lanes.height
            // The clip items, laid out at tl.layoutPpf and stretched to the
            // current zoom while one runs (see layoutPpf).
            Item {
                id: clipLayer
                z: 1
                width: innerItem.width; height: innerItem.height
                transform: Scale { xScale: tl.clipStretch }
            }
        }
    }
    // The divider between the halves: drag it to give one half more room,
    // double-click to place it again.
    component Divider: Rectangle {
        objectName: "trackDivider"
        y: tl.splitY
        height: tl.dividerHeight
        color: dividerMouse.containsMouse || dividerMouse.pressed ? Style.gray(0.3) : Style.window
        MouseArea {
            id: dividerMouse
            anchors { fill: parent; topMargin: -2; bottomMargin: -2 }
            hoverEnabled: true
            preventStealing: true
            cursorShape: Qt.SplitVCursor
            property real pressY
            property real startSplit
            // Placed again: the divider moving away under the pointer
            // mustn't count as a drag.
            property bool placed: false
            onPressed: (event) => { pressY = mapToItem(tl, 0, event.y).y; startSplit = tl.splitY; placed = false }
            onPositionChanged: (event) => {
                if (pressed && !placed)
                    tl.splitPos = Math.max(24, Math.min(lanes.height - tl.dividerHeight - 24, startSplit + mapToItem(tl, 0, event.y).y - pressY))
            }
            onDoubleClicked: { placed = true; tl.splitPos = -1 }
        }
    }

    Connections {
        target: program
        // The view follows only a playhead that really moved: a repaint or
        // an edit that re-announces the same frame must not pull the view
        // back after I've scrolled away from it.
        property real lastFollowed: -1
        function onPositionChanged() {
            if (program.position === lastFollowed)
                return
            lastFollowed = program.position
            // Never hijack the viewport while the user is dragging, trimming or marqueeing.
            if (tl.dragMode !== "" || tl.marquee.width > 0 || tl.marquee.height > 0)
                return
            if (prefs.timelineScroll === "none" && program.playing)
                return
            const x = program.position * tl.ppf
            // Smooth Scroll: once the playhead reaches the middle it stays
            // there and the sequence slides under it.
            if (program.playing && prefs.timelineScroll === "smooth" && x > lanes.contentX + lanes.width / 2) {
                lanes.contentX = Math.min(Math.max(0, lanes.contentWidth - lanes.width), x - lanes.width / 2)
                if (x <= lanes.contentX + lanes.width - 30)
                    return
            }
            if (x > lanes.contentX + lanes.width - 30)
                lanes.contentX = Math.max(0, Math.min(Math.max(0, lanes.contentWidth - lanes.width),
                                                      program.playing ? (prefs.timelineScroll === "smooth" ? x - lanes.width / 2 : x - 30) : x - lanes.width / 2))
            else if (x < lanes.contentX)
                lanes.contentX = Math.max(0, x - (program.playing ? 30 : lanes.width / 2))
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // Timecode and timeline toggles
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 72
            color: Style.panel
            ColumnLayout {
                anchors.fill: parent
                anchors.leftMargin: 10
                anchors.rightMargin: 8
                anchors.topMargin: 4
                anchors.bottomMargin: 6
                spacing: 4
                TimecodeField {
                    id: timecodeInput
                    objectName: "timelineTimecode"
                    player: program
                    // With Show Audio Time Units, seconds then samples or ms.
                    shown: timeline.audioUnits ? timeline.audioTimecode(program.position) : timeline.timecode(program.position)
                    parse: parsed
                    function parsed(input) {
                        const parts = input.trim().split(/[:;.]/)
                        if (!timeline.audioUnits || parts.length !== 4 || parts.some(p => !/^\d+$/.test(p)))
                            return timeline.parseTimecode(input, program.position)
                        const settings = timeline.sequenceSettings
                        const unit = timeline.audioDisplayFormat === "ms" ? 1000 : (settings.audioRate || 48000)
                        const seconds = +parts[0] * 3600 + +parts[1] * 60 + +parts[2] + +parts[3] / unit
                        return Math.round(seconds * timeline.fps)
                    }
                    font.pixelSize: 16
                    onDone: tl.forceActiveFocus()
                    // The typed offset (keypad + or -), over the timecode while it's typed.
                    Rectangle {
                        anchors.fill: parent
                        visible: tl.offsetTyping
                        color: Style.panel
                        border.color: Style.accent
                        radius: 0
                        TextInput {
                            id: offsetEntry
                            objectName: "timelineOffsetEntry"
                            anchors.fill: parent
                            anchors.leftMargin: 4
                            verticalAlignment: TextInput.AlignVCenter
                            color: Style.accentInk
                            font.family: Style.font
                            font.pixelSize: 16
                            font.features: { "tnum": 1 }
                            validator: RegularExpressionValidator { regularExpression: /[+-][0-9:;.]*/ }
                            // Every key is the entry's while typing: Enter is also
                            // Render, digits switch workspaces...
                            Keys.onShortcutOverride: (event) => event.accepted = true
                            Keys.onReturnPressed: { tl.applyOffset(text); tl.offsetTyping = false; tl.forceActiveFocus() }
                            Keys.onEnterPressed: { tl.applyOffset(text); tl.offsetTyping = false; tl.forceActiveFocus() }
                            Keys.onEscapePressed: { tl.offsetTyping = false; tl.forceActiveFocus() }
                            onActiveFocusChanged: if (!activeFocus) tl.offsetTyping = false
                        }
                    }
                }
                RowLayout {
                Layout.fillWidth: true
                spacing: tl.width < 560 ? 2 : 4
                IconButton {
                    objectName: "nestSequencesButton"
                    visible: tl.width >= 540
                    square: true; chip: true; icon: "insertNest"; iconSize: 15; implicitWidth: 24; implicitHeight: 22
                    tip: timeline.nestSequences ? qsTr("Insert and overwrite sequences as nests (click for individual clips)")
                                                : qsTr("Insert and overwrite sequences as individual clips (click for nests)")
                    checked: timeline.nestSequences
                    onClicked: prefs.set("timelineNestSequences", !timeline.nestSequences)
                }
                Binding { target: timeline; property: "nestSequences"; value: prefs.timelineNestSequences !== false }
                IconButton { square: true; chip: true; icon: "magnet"; iconSize: 15; implicitWidth: 24; implicitHeight: 22; tip: qsTr("Snap in Timeline"); shortcut: Ui.keyText("sequence.snap"); checked: Ui.snapping; onClicked: Ui.snapping = !Ui.snapping }
                IconButton { square: true; chip: true; icon: "link"; iconSize: 15; implicitWidth: 24; implicitHeight: 22; tip: qsTr("Linked Selection"); checked: timeline.linkedSelection; onClicked: timeline.linkedSelection = !timeline.linkedSelection }
                IconButton {
                    objectName: "selectionFollowsButton"
                    square: true; chip: true; icon: "selectionFollows"; iconSize: 15; implicitWidth: 24; implicitHeight: 22
                    tip: qsTr("Selection Follows Playhead")
                    checked: Ui.selectionFollowsPlayhead
                    onClicked: Ui.run("sequence.selectionFollowsPlayhead")
                }
                IconButton { square: true; icon: "addMarker"; iconSize: 14; implicitWidth: 24; implicitHeight: 22; tip: qsTr("Add Marker"); shortcut: Ui.keyText("markers.add"); onClicked: { Ui.activePanel = "timeline"; Ui.activeMonitor = "program"; Ui.run("markers.add") } }
                IconButton { square: true; icon: "wrench"; iconSize: 14; implicitWidth: 24; implicitHeight: 22; tip: qsTr("Timeline Display Settings"); onClicked: displayMenu.popup(this, 0, height) }
                // Caption track options: show them, pick the active track, add one.
                IconButton {
                    objectName: "captionOptionsButton"
                    visible: tl.width >= 520
                    square: true
                    text: "CC"; tint: Style.textDim; implicitHeight: 22
                    tip: qsTr("Caption Track Options")
                    onClicked: captionOptionsMenu.popup(this, 0, height)
                    PMenu {
                        id: captionOptionsMenu
                        PMenuItem { text: qsTr("Show Captions"); checkable: true; checked: timeline.showCaptions; onTriggered: timeline.showCaptions = checked }
                        PMenuSeparator {}
                        Repeater {
                            model: timeline.captionTracks
                            PMenuItem {
                                required property var modelData
                                text: modelData.name
                                checkable: true
                                checked: modelData.index === timeline.activeCaptionTrack
                                onTriggered: timeline.setActiveCaptionTrack(modelData.index)
                            }
                        }
                        // Each track's eye: shown with the active one, so two
                        // languages can be checked against each other.
                        PMenuSeparator { visible: timeline.captionTracks.length > 1 }
                        Repeater {
                            model: timeline.captionTracks.length > 1 ? timeline.captionTracks : []
                            PMenuItem {
                                required property var modelData
                                objectName: "captionTrackShown" + modelData.index
                                text: qsTr("Show %1").arg(modelData.name)
                                checkable: true
                                checked: modelData.shown
                                enabled: modelData.index !== timeline.activeCaptionTrack
                                onTriggered: timeline.setCaptionTrackShown(modelData.index, checked)
                            }
                        }
                        PMenuSeparator {}
                        PMenuItem { command: "captions.newTrack" }
                        PMenuItem { command: "captions.import" }
                    }
                }
                Item { Layout.fillWidth: true }
                Text {
                    visible: tl.width >= 660
                    text: timeline.formatText
                    color: Style.textFaint
                    font.pixelSize: Style.small
                }
                Item { visible: tl.width >= 660; width: 10; height: 1 }
                IconButton { objectName: "timelineZoomOut"; square: true; text: "−"; tip: qsTr("Zoom Out"); shortcut: Ui.keyText("sequence.zoomOut"); onClicked: tl.zoomBy(1 / 1.5) }
                PSlider {
                    objectName: "timelineZoomSlider"
                    square: true
                    Layout.preferredWidth: tl.width < 540 ? 32 : tl.width < 600 ? 48 : tl.width < 700 ? 84 : 120
                    from: Math.log(tl.minPpf)
                    to: Math.log(80)
                    value: Math.log(Ui.pxPerFrame)
                    onMoved: tl.zoomBy(Math.exp(value) / Ui.pxPerFrame)
                }
                IconButton { objectName: "timelineZoomIn"; square: true; text: "+"; tip: qsTr("Zoom In"); shortcut: Ui.keyText("sequence.zoomIn"); onClicked: tl.zoomBy(1.5) }
                IconButton { objectName: "timelineCenterPlayhead"; square: true; text: "◎"; tip: qsTr("Center Playhead in Timeline"); onClicked: tl.revealPlayhead() }
                IconButton { objectName: "timelineZoomFit"; square: true; text: qsTr("Fit"); tip: qsTr("Zoom to Sequence (%1)").arg(timeline.formatText); shortcut: Ui.keyText("sequence.zoomFit"); onClicked: tl.zoomToFit() }
                }
            }
        }

        // Work area bar (sequence panel menu > Work Area Bar): drag its ends
        // or the bar; render commands cover it while it shows.
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: false
            Layout.preferredHeight: 10
            visible: tl.workAreaShown
            spacing: 0
            Rectangle { Layout.preferredWidth: tl.headerWidth; Layout.fillHeight: true; color: Style.panelAlt }
            Item {
                id: workArea
                objectName: "workArea"
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                property real dragIn: -1
                property real dragOut: -1
                readonly property real shownIn: dragIn >= 0 ? dragIn : tl.workStart
                readonly property real shownOut: dragOut >= 0 ? dragOut : tl.workEnd
                Rectangle { anchors.fill: parent; color: Style.gray(0.106) }
                Rectangle {
                    id: workBar
                    x: workArea.shownIn * tl.ppf - lanes.contentX
                    width: Math.max(4, (workArea.shownOut - workArea.shownIn) * tl.ppf)
                    y: 2
                    height: parent.height - 4
                    radius: 0
                    color: workMouse.containsMouse || workMouse.pressed ? Style.workAreaHover : Style.workArea
                    MouseArea {
                        id: workMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        preventStealing: true
                        property real pressX
                        property string mode: ""
                        cursorShape: mode !== "" || mouseX < 5 || mouseX > width - 5 ? Qt.SizeHorCursor : Qt.OpenHandCursor
                        onPressed: (event) => {
                            pressX = mapToItem(workArea, event.x, 0).x
                            mode = event.x < 5 ? "in" : event.x > width - 5 ? "out" : "move"
                        }
                        onPositionChanged: (event) => {
                            if (!pressed)
                                return
                            const d = Math.round((mapToItem(workArea, event.x, 0).x - pressX) / tl.ppf)
                            // The dragged edge snaps (playhead, edits, markers) while Snap is on.
                            if (mode === "in")
                                workArea.dragIn = Math.max(0, Math.min(tl.workEnd - 1, tl.snap(tl.workStart + d, [])))
                            else if (mode === "out")
                                workArea.dragOut = Math.max(tl.workStart + 1, tl.snap(tl.workEnd + d, []))
                            else {
                                let start = tl.snap(tl.workStart + d, [])
                                if (start === tl.workStart + d)
                                    start = tl.snap(tl.workEnd + d, []) - (tl.workEnd - tl.workStart)
                                const shift = Math.max(-tl.workStart, start - tl.workStart)
                                workArea.dragIn = tl.workStart + shift
                                workArea.dragOut = tl.workEnd + shift
                            }
                        }
                        onCanceled: { workArea.dragIn = workArea.dragOut = -1; mode = ""; tl.snapLineFrame = -1 }
                        onReleased: {
                            tl.snapLineFrame = -1
                            if (workArea.dragIn >= 0 || workArea.dragOut >= 0)
                                timeline.setWorkArea(workArea.shownIn, workArea.shownOut)
                            workArea.dragIn = workArea.dragOut = -1
                            mode = ""
                        }
                        // Double-click: the work area covers the whole sequence again.
                        onDoubleClicked: timeline.setWorkArea(-1, -1)
                    }
                    PTip {
                        visible: workMouse.containsMouse || workMouse.pressed
                        text: qsTr("Start: %1\nEnd: %2\nDuration: %3").arg(timeline.timecode(workArea.shownIn))
                              .arg(timeline.timecode(workArea.shownOut)).arg(timeline.timecode(workArea.shownOut - workArea.shownIn))
                    }
                }
            }
        }

        // Ruler
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: false
            Layout.preferredHeight: 30
            spacing: 0
            Rectangle {
                Layout.preferredWidth: tl.headerWidth
                Layout.fillHeight: true
                color: Style.light ? Style.panelAlt : Style.gray(0.090)
                Rectangle { anchors { left: parent.left; right: parent.right; top: parent.top } height: 1; color: Style.border }
                Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 1; color: Style.line }
                Row {
                    anchors { left: parent.left; leftMargin: 6; verticalCenter: parent.verticalCenter }
                    spacing: 3
                    IconButton { icon: "plus"; iconSize: 10; implicitHeight: 20; tint: Style.textDim; text: "V"; tip: qsTr("Add Video Track"); onClicked: timeline.addTrack(true) }
                    IconButton { icon: "plus"; iconSize: 10; implicitHeight: 20; tint: Style.textDim; text: "A"; tip: qsTr("Add Audio Track"); onClicked: timeline.addTrack(false) }
                    IconButton { icon: "plus"; iconSize: 10; implicitHeight: 20; tint: Style.textDim; text: "…"; tip: qsTr("Add Tracks…"); onClicked: tl.openAddTracks() }
                }
                Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: Style.border }
            }
            TimeRuler {
                id: mainRuler
                Layout.fillWidth: true
                Layout.fillHeight: true
                ppf: tl.ppf
                offset: lanes.contentX
                fps: timeline.fps
                inPoint: timeline.inPoint
                outPoint: timeline.outPoint
                markers: timeline.markers
                notes: reviewNotes.current
                position: program.position
                duration: timeline.duration
                onRangeMoved: (inFrame, outFrame) => timeline.setInOutRange(Math.round(inFrame), Math.round(outFrame))
                onRevealPlayheadRequested: tl.revealPlayhead()
                onScrub: (frame) => {
                    program.pause()
                    // Preferences > Timeline > Snap playhead in Timeline when Snap
                    // is enabled; Shift-drag snaps to edits and markers regardless.
                    // Check pixel distance so zooming in lets you focus any single
                    // frame right next to an edit without being yanked to the cut.
                    const snapIt = scrubShift || (Ui.snapping && prefs.timelineSnapPlayhead)
                    if (snapIt) {
                        const pxLimit = scrubShift ? 12 : 6
                        const maxFrames = Math.ceil(pxLimit / Math.max(0.001, tl.ppf))
                        const cand = timeline.snap(frame, maxFrames, [], -1)
                        const ref = exactScrubFrame >= 0 ? exactScrubFrame : frame
                        program.scrub(Math.abs(cand - ref) * tl.ppf <= pxLimit ? cand : frame)
                    } else {
                        program.scrub(frame)
                    }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            Item {
                id: headerColumn
                Layout.preferredWidth: tl.headerWidth
                Layout.fillHeight: true
                clip: true
                // The wheel over the headers scrolls the tracks up and down
                // (Alt and Shift on a header resize it instead).
                MouseArea {
                    anchors.fill: parent
                    z: -1
                    acceptedButtons: Qt.NoButton
                    onWheel: (wheel) => {
                        const amount = wheel.pixelDelta.y || wheel.angleDelta.y || wheel.angleDelta.x
                        tl.scrollRows(wheel.y, -amount)
                    }
                }
                // The headers' right edge: drag to resize them.
                MouseArea {
                    objectName: "headerResize"
                    x: parent.width - 5
                    width: 6
                    height: parent.height
                    z: 10
                    hoverEnabled: true
                    cursorShape: Qt.SplitHCursor
                    property real startX
                    property int startWidth
                    onPressed: (event) => { startX = mapToItem(tl, event.x, 0).x; startWidth = tl.headerWidth; tl.resizingHeaderWidth = startWidth }
                    onPositionChanged: (event) => {
                        if (pressed)
                            tl.resizingHeaderWidth = Math.max(150, Math.min(480, Math.round(startWidth + mapToItem(tl, event.x, 0).x - startX)))
                    }
                    onReleased: { prefs.set("timelineHeaderWidth", tl.resizingHeaderWidth); tl.resizingHeaderWidth = -1 }
                    onCanceled: tl.resizingHeaderWidth = -1
                    onDoubleClicked: { tl.resizingHeaderWidth = -1; prefs.set("timelineHeaderWidth", 208) }
                    Rectangle { anchors.right: parent.right; width: 2; height: parent.height; color: Style.accent; visible: parent.containsMouse || parent.pressed }
                }
                Half { id: videoHeads; width: parent.width }
                Half { id: audioHeads; audio: true; width: parent.width }
                Item {
                    width: parent.width
                    height: parent.height
                    // Caption track header.
                    Rectangle {
                        parent: videoHeads.inner
                        visible: tl.captionHeight > 0
                        y: tl.captionY
                        width: tl.headerWidth - 1
                        height: tl.captionHeight
                        color: Style.panelAlt
                        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Style.border }
                        // The active caption track; click to switch or add one.
                        Text {
                            x: 10
                            width: parent.width - 40
                            anchors.verticalCenter: parent.verticalCenter
                            text: {
                                const list = timeline.captionTracks
                                const t = list[timeline.activeCaptionTrack]
                                return qsTr("C%1  %2").arg(timeline.activeCaptionTrack + 1).arg(t ? t.name : qsTr("Subtitle"))
                                       + (list.length > 1 ? "  ▾" : "")
                            }
                            color: Style.textDim
                            font.pixelSize: Style.small
                            elide: Text.ElideRight
                            MouseArea {
                                anchors.fill: parent
                                onClicked: captionTrackMenu.popup()
                            }
                            PMenu {
                                id: captionTrackMenu
                                Repeater {
                                    model: timeline.captionTracks
                                    PMenuItem {
                                        required property var modelData
                                        text: modelData.name
                                        checkable: true
                                        checked: modelData.index === timeline.activeCaptionTrack
                                        onTriggered: timeline.setActiveCaptionTrack(modelData.index)
                                    }
                                }
                                PMenuSeparator {}
                                PMenuItem { command: "captions.newTrack" }
                            }
                        }
                        IconButton {
                            anchors { right: parent.right; rightMargin: 6; verticalCenter: parent.verticalCenter }
                            icon: timeline.showCaptions ? "eye" : "eyeOff"
                            iconSize: 12
                            tip: qsTr("Show captions in the Program Monitor and exports")
                            onClicked: timeline.showCaptions = !timeline.showCaptions
                        }
                    }
                    Instantiator {
                        // Keyed by track: a track's mute, height or first clip
                        // updates its row in place, and a new track adds one.
                        model: trackModel
                        TrackHeader {
                            required property int index
                            required property var modelData
                            parent: modelData.video ? videoHeads.inner : audioHeads.inner
                            y: tl.rowY(index)
                            width: tl.headerWidth - 1
                            height: tl.heightOf(index)
                            baseHeight: tl.trackHeight
                            panel: tl
                            row: index
                            track: modelData
                        }
                    }
                    Divider { width: parent.width }
                    // Mix track header: its level at the playhead, and the
                    // automation mode it follows.
                    Instantiator {
                        model: tl.submixRows
                        Rectangle {
                            required property var modelData
                            required property int index
                            objectName: "submixHeader" + index
                            parent: audioHeads.inner
                            y: tl.lanesHeight + index * 34
                            width: tl.headerWidth - 1
                            height: 34
                            color: Qt.darker(Style.panelAlt, 1.08)
                            Rectangle { width: parent.width; height: 1; color: Style.border }
                            Text {
                                x: 10
                                width: parent.width - 90
                                anchors.verticalCenter: parent.verticalCenter
                                text: modelData.label + "  " + modelData.name
                                color: Style.text
                                font.pixelSize: Style.small
                                elide: Text.ElideRight
                            }
                            Text {
                                anchors { right: muteButton.left; rightMargin: 8; verticalCenter: parent.verticalCenter }
                                text: modelData.volume.toFixed(1) + " dB"
                                color: Style.textDim
                                font.pixelSize: Style.small
                            }
                            // A real button: hover, a 20 px target, a name for
                            // screen readers, the theme's colours.
                            IconButton {
                                id: muteButton
                                anchors { right: parent.right; rightMargin: 4; verticalCenter: parent.verticalCenter }
                                width: 20; height: 20
                                text: "M"
                                chip: true
                                checked: modelData.muted
                                tip: modelData.muted ? qsTr("Unmute Submix") : qsTr("Mute Submix")
                                onClicked: timeline.setTrackFlag(modelData.index, "muted", !modelData.muted)
                            }
                        }
                    }
                    Rectangle {
                        id: mixTrackHeader
                        objectName: "mixTrackHeader"
                        parent: audioHeads.inner
                        visible: tl.mixHeight > 0
                        y: tl.lanesHeight + tl.busHeight
                        width: tl.headerWidth - 1
                        height: tl.mixHeight
                        color: Style.panelAlt
                        readonly property string automationMode: {
                            if (tl.mixHeight <= 0)
                                return "off"
                            timeline.historyIndex
                            return timeline.masterAutomation()
                        }
                        readonly property bool automated: {
                            if (tl.mixHeight <= 0 || automationMode === "off")
                                return false
                            timeline.historyIndex
                            return timeline.masterAutomationKeys().length > 0
                        }
                        readonly property real shownDb: {
                            if (tl.mixHeight <= 0)
                                return 0
                            timeline.masterVolume
                            timeline.historyIndex
                            return mixTrackHeader.automated ? timeline.masterVolumeAt(program.position) : timeline.masterVolume
                        }
                        Rectangle { width: parent.width; height: 1; color: Style.border }
                        Icon {
                            x: 34
                            anchors.verticalCenter: parent.verticalCenter
                            name: "unlock"
                            size: 14
                            color: Style.textDim
                        }
                        Text {
                            x: 56
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("Mix")
                            color: Style.text
                            font.family: Style.font
                            font.pixelSize: Style.body
                            font.weight: Font.Medium
                            renderType: Text.NativeRendering
                        }
                        HotNumber {
                            objectName: "mixTrackDb"
                            anchors { right: mixStereoIcon.left; rightMargin: 10; verticalCenter: parent.verticalCenter }
                            value: mixTrackHeader.shownDb
                            from: -96; to: 15; step: 0.1; decimals: 1
                            resetValue: 0
                            onEdited: (v) => {
                                if (mixTrackHeader.automated && mixTrackHeader.automationMode !== "off")
                                    timeline.writeTrackAutomation(-2, "volume", v, program.position)
                                else
                                    timeline.setMasterVolume(v)
                            }
                        }
                        // Stereo mix bus indicator (matches Premiere's Mix row icon).
                        Canvas {
                            id: mixStereoIcon
                            anchors { right: parent.right; rightMargin: 10; verticalCenter: parent.verticalCenter }
                            width: 16; height: 11
                            onPaint: {
                                const ctx = getContext("2d")
                                ctx.reset()
                                ctx.fillStyle = Style.text
                                ctx.beginPath()
                                ctx.moveTo(1, 1); ctx.lineTo(7, 5.5); ctx.lineTo(1, 10); ctx.closePath()
                                ctx.moveTo(15, 1); ctx.lineTo(9, 5.5); ctx.lineTo(15, 10); ctx.closePath()
                                ctx.fill()
                            }
                        }
                    }
                }
                Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: Style.border }
            }

            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true

                Flickable {
                    id: lanes
                    objectName: "timelineLanes"
                    anchors { fill: parent; rightMargin: vZoomBar.width }
                    clip: true
                    interactive: false
                    boundsBehavior: Flickable.StopAtBounds
                    // Always keep a full screen + 60 s of editable tail past the last clip or playhead (#66, #67).
                    contentWidth: Math.max(width, (Math.max(timeline.duration, program.position) + Math.max(300, timeline.fps * 60)) * tl.ppf + width + tl.dragExtraWidth)
                    // The halves scroll the rows; the view itself only goes across.
                    contentHeight: height

                    // Row backgrounds go in the back halves, under the empty
                    // lane's mouse area; clips in the front ones, over it.
                    Half { id: videoBack; width: lanes.contentWidth }
                    Half { id: audioBack; audio: true; width: lanes.contentWidth }
                    Half { id: videoFront; width: lanes.contentWidth; z: 10 }
                    Half { id: audioFront; audio: true; width: lanes.contentWidth; z: 10 }

                    // The caption track: a block per caption; click to pick,
                    // drag to move, drag an edge to trim, double-click to edit.
                    Rectangle {
                        parent: videoBack.inner
                        visible: tl.captionHeight > 0
                        y: tl.captionY
                        width: lanes.contentWidth
                        height: tl.captionHeight
                        color: Style.gray(0.110)
                        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Style.gray(0.094) }
                        Repeater {
                            model: captionBlockModel
                            Rectangle {
                                id: captionBlock
                                required property var modelData
                                property real moveFrames: 0
                                property real headFrames: 0
                                property real tailFrames: 0
                                readonly property bool picked: Ui.selectedCaption === modelData.id
                                x: (modelData.start + moveFrames + headFrames) * tl.ppf
                                y: 2
                                width: Math.max(3, (modelData.duration - headFrames + tailFrames) * tl.ppf)
                                height: tl.captionHeight - 4
                                radius: 0
                                color: picked ? Style.captionBlockPicked : Style.captionBlock
                                border.color: picked ? Style.strong : Style.captionEdge
                                clip: true
                                Text {
                                    x: 4
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: parent.width - 8
                                    text: captionBlock.modelData.text.replace(/\n/g, " ")
                                    color: Style.captionText
                                    font.pixelSize: Style.small
                                    elide: Text.ElideRight
                                }
                                MouseArea {
                                    anchors.fill: parent
                                    preventStealing: true
                                    hoverEnabled: true
                                    property real pressX
                                    property string mode: ""
                                    cursorShape: mode === "head" || mode === "tail" ? Qt.SizeHorCursor
                                               : containsMouse && (mouseX < 6 || mouseX > width - 6) ? Qt.SizeHorCursor : Qt.ArrowCursor
                                    // The neighbours' edges, read on press: a block moves
                                    // and trims between them, never over one.
                                    property real prevEnd: 0
                                    property real nextStart: 1e15
                                    onPressed: (event) => {
                                        Ui.activePanel = "timeline"
                                        Ui.selectedCaption = captionBlock.modelData.id
                                        pressX = mapToItem(lanes.contentItem, event.x, 0).x
                                        mode = event.x < 6 ? "head" : event.x > width - 6 ? "tail" : "move"
                                        const c = captionBlock.modelData
                                        prevEnd = 0
                                        nextStart = 1e15
                                        for (const o of timeline.captions) {
                                            if (o.id === c.id || (o.track !== undefined && o.track !== c.track))
                                                continue
                                            if (o.start + o.duration <= c.start)
                                                prevEnd = Math.max(prevEnd, o.start + o.duration)
                                            else if (o.start >= c.start + c.duration)
                                                nextStart = Math.min(nextStart, o.start)
                                        }
                                    }
                                    onPositionChanged: (event) => {
                                        if (!pressed)
                                            return
                                        const d = Math.round((mapToItem(lanes.contentItem, event.x, 0).x - pressX) / tl.ppf)
                                        const c = captionBlock.modelData, end = c.start + c.duration
                                        // The moved edge snaps (playhead, edits, markers) as clips do.
                                        if (mode === "move") {
                                            let start = c.start + d
                                            const snapped = tl.snap(start, [])
                                            if (snapped !== start)
                                                start = snapped
                                            else
                                                start = tl.snap(start + c.duration, []) - c.duration
                                            start = Math.max(prevEnd, Math.min(nextStart - c.duration, start))
                                            captionBlock.moveFrames = start - c.start
                                        } else if (mode === "head") {
                                            const start = Math.max(prevEnd, Math.min(end - 1, tl.snap(c.start + d, [])))
                                            captionBlock.headFrames = start - c.start
                                        } else {
                                            const e = Math.max(c.start + 1, Math.min(nextStart, tl.snap(end + d, [])))
                                            captionBlock.tailFrames = e - end
                                        }
                                    }
                                    onReleased: {
                                        const c = captionBlock.modelData
                                        const start = c.start + captionBlock.moveFrames + captionBlock.headFrames
                                        const duration = c.duration - captionBlock.headFrames + captionBlock.tailFrames
                                        tl.snapLineFrame = -1
                                        if (start !== c.start || duration !== c.duration)
                                            timeline.setCaption(c.id, start, duration, c.text)
                                        else if (mode === "move")
                                            program.seek(c.start)
                                        captionBlock.moveFrames = captionBlock.headFrames = captionBlock.tailFrames = 0
                                        mode = ""
                                    }
                                    onDoubleClicked: {
                                        Ui.showPanel("text")
                                        Ui.captionEditRequested(captionBlock.modelData.id)
                                    }
                                }
                            }
                        }
                    }
                    Instantiator {
                        // Keyed by track: a track's mute, height or first clip
                        // updates its row in place, and a new track adds one.
                        model: trackModel
                        Rectangle {
                            required property int index
                            required property var modelData
                            parent: modelData.video ? videoBack.inner : audioBack.inner
                            y: tl.rowY(index)
                            width: lanes.contentWidth
                            height: tl.heightOf(index)
                            color: index % 2 ? Style.laneAlt : Style.lane
                            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Style.laneLine }
                            Rectangle {
                                visible: modelData.locked
                                anchors.fill: parent
                                color: Style.light ? "#0c000000" : "#08ffffff"
                            }
                        }
                    }
                    // Past the sequence's end the lanes go darker, as in
                    // Premiere: one shade over the rows in each half.
                    // (Two rectangles, not a Repeater: a Repeater stacks its items as
                    // siblings, and these live in different parents.)
                    Rectangle {
                        objectName: "pastEndShade"
                        parent: videoBack.inner
                        z: 5
                        x: timeline.duration * tl.ppf
                        width: Math.max(0, lanes.contentWidth - x)
                        height: tl.lanesHeight
                        color: Style.light ? "#14000000" : "#38000000"
                    }
                    Rectangle {
                        objectName: "pastEndShade"
                        parent: audioBack.inner
                        z: 5
                        x: timeline.duration * tl.ppf
                        width: Math.max(0, lanes.contentWidth - x)
                        height: tl.lanesHeight
                        color: Style.light ? "#14000000" : "#38000000"
                    }
                    Divider { width: lanes.contentWidth; z: 12 }
                    // The snap indicator: a line down the lanes with arrowheads
                    // where a dragged clip, edge or drop snaps, as Premiere's.
                    Item {
                        id: snapIndicator
                        objectName: "snapIndicator"
                        visible: tl.snapLineFrame >= 0 && (tl.dragMode !== "" || tl.dropping)
                        z: 30
                        x: tl.snapLineFrame * tl.ppf
                        width: 1
                        height: tl.lanesHeight
                        Rectangle { x: -0.5; width: 1; height: parent.height; color: "white" }
                        // Arrowheads pointing in at the line from both sides,
                        // at the top and bottom.
                        Repeater {
                            model: [{ y: 2, side: -1 }, { y: 2, side: 1 }, { y: snapIndicator.height - 9, side: -1 }, { y: snapIndicator.height - 9, side: 1 }]
                            Canvas {
                                required property var modelData
                                x: modelData.side < 0 ? -7 : 1
                                y: modelData.y
                                width: 6
                                height: 7
                                onPaint: {
                                    const ctx = getContext("2d")
                                    ctx.reset()
                                    ctx.fillStyle = "white"
                                    ctx.beginPath()
                                    if (modelData.side < 0) {
                                        ctx.moveTo(0, 0); ctx.lineTo(6, 3.5); ctx.lineTo(0, 7)
                                    } else {
                                        ctx.moveTo(6, 0); ctx.lineTo(0, 3.5); ctx.lineTo(6, 7)
                                    }
                                    ctx.closePath()
                                    ctx.fill()
                                }
                            }
                        }
                    }
                    Rectangle {
                        visible: timeline.inPoint >= 0 || timeline.outPoint >= 0
                        x: Math.max(0, timeline.inPoint) * tl.ppf
                        width: Math.max(1, (timeline.outPoint >= 0 ? timeline.outPoint : timeline.duration) * tl.ppf - x)
                        height: tl.lanesHeight
                        color: Qt.alpha(Style.accent, 0.04)
                    }
                    Repeater {
                        model: markerLineModel
                        Rectangle {
                            required property var modelData
                            x: modelData.frame * tl.ppf
                            width: 1
                            height: tl.lanesHeight
                            color: Qt.alpha(Style.markerColor(modelData.color), 0.45)
                        }
                    }
                    // What a silence, filler or take cut would remove, in
                    // red, until I apply or clear it (Text panel).
                    Repeater {
                        model: transcriptTools ? transcriptTools.previewRanges : []
                        Rectangle {
                            required property var modelData
                            objectName: "cutPreview"
                            x: modelData.start * tl.ppf
                            width: Math.max(1, (modelData.end - modelData.start) * tl.ppf)
                            height: tl.lanesHeight
                            color: Qt.alpha("#e5484d", 0.28)
                            border.width: 1
                            border.color: Qt.alpha("#e5484d", 0.7)
                        }
                    }

                    // Empty lane: deselect, Track Select Forward, Hand.
                    MouseArea {
                        width: lanes.contentWidth
                        height: lanes.contentHeight
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        id: emptyLaneMouse
                        hoverEnabled: Ui.tool === "razor"
                        cursorShape: Ui.tool === "hand" ? (pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor) : Qt.ArrowCursor
                        // Track Select and Zoom show their drawn pointers here too.
                        readonly property string drawnTool: Ui.tool === "trackForward" || Ui.tool === "trackBackward" ? Ui.tool
                                                           : Ui.tool === "zoom" ? "zoomIn" : ""
                        onDrawnToolChanged: if (drawnTool !== "" && typeof trimCursors !== "undefined") trimCursors.apply(emptyLaneMouse, drawnTool, false)
                                            else cursorShape = Qt.binding(() => Ui.tool === "hand" ? (pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor) : Qt.ArrowCursor)
                        property real pressGlobalX
                        property real pressGlobalY
                        property real startX
                        property real startLift
                        property real startAudio
                        property bool handVideo
                        onPressed: (event) => {
                            Ui.activePanel = "timeline"
                            Ui.activeMonitor = "program"
                            Ui.selectedTransition = null
                            const g = mapToGlobal(event.x, event.y)
                            pressGlobalX = g.x
                            pressGlobalY = g.y
                            startX = lanes.contentX
                            startLift = tl.videoLift
                            startAudio = tl.audioScroll
                            handVideo = event.y < tl.splitY + tl.dividerHeight / 2 && tl.videoRows > 0
                            // A click on the empty lane lets go of picked edit points.
                            Ui.selectedEdits = []
                            if (event.button === Qt.RightButton) {
                                tl.menuFrame = tl.frameAt(event.x)
                                tl.menuTrack = timeline.trackAtRow(tl.rowAt(event.y))
                                // Right-click in a gap between clips picks it and
                                // offers Ripple Delete alone, as Premiere does.
                                const gap = tl.rowUnder(event.y) >= 0 ? timeline.gapAt(tl.menuTrack, tl.menuFrame) : ({})
                                if (gap.end !== undefined && tl.menuFrame >= gap.start && tl.menuFrame < gap.end) {
                                    timeline.clearSelection()
                                    const picked = tl.makeGap(tl.menuTrack, gap, (event.modifiers & Qt.AltModifier) !== 0)
                                    Ui.selectedGap = picked
                                    gapMenu.targetGap = picked
                                    gapMenu.popup()
                                } else {
                                    laneMenu.targetTrack = tl.menuTrack
                                    laneMenu.targetFrame = tl.menuFrame
                                    laneMenu.popup()
                                }
                                return
                            }
                            if (Ui.tool === "zoom") {
                                marqueeStart = Qt.point(event.x, event.y)
                                return
                            }
                            if (Ui.tool === "trackForward" || Ui.tool === "trackBackward") {
                                const track = timeline.trackAtRow(tl.rowAt(event.y))
                                const only = (event.modifiers & Qt.ShiftModifier) ? -1 : track
                                if (Ui.tool === "trackForward")
                                    timeline.selectForward(tl.frameAt(event.x), only)
                                else
                                    timeline.selectBackward(tl.frameAt(event.x), only)
                            } else if (Ui.tool !== "hand") {
                                if (!(event.modifiers & Qt.ShiftModifier))
                                    timeline.clearSelection()
                                // A plain click between two clips picks the gap
                                // across linked/sync-locked tracks (Alt-click picks this track alone).
                                Ui.selectedGap = null
                                if (!(event.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) && tl.rowUnder(event.y) >= 0) {
                                    const row = tl.rowAt(event.y)
                                    const track = timeline.trackAtRow(row)
                                    const gap = timeline.gapAt(track, tl.frameAt(event.x))
                                    if (gap.end !== undefined)
                                        Ui.selectedGap = tl.makeGap(track, gap, (event.modifiers & Qt.AltModifier) !== 0)
                                }
                                marqueeStart = Qt.point(event.x, event.y)
                                tl.marquee = Qt.rect(event.x, event.y, 0, 0)
                            }
                        }
                        property point marqueeStart
                        onReleased: (event) => {
                            if (Ui.tool === "zoom") {
                                // Zoom tool: a marquee fills the view with its
                                // stretch of time; a click zooms in on the
                                // point, Alt-click out.
                                const m = tl.marquee
                                tl.marquee = Qt.rect(0, 0, 0, 0)
                                if (m.width > 3)
                                    tl.zoomToRange(tl.frameAt(m.x), tl.frameAt(m.x + m.width))
                                else
                                    tl.zoomBy((event.modifiers & Qt.AltModifier) ? 1 / 1.6 : 1.6, event.x - lanes.contentX)
                                return
                            }
                            if (tl.marquee.width > 3 || tl.marquee.height > 3) {
                                const m = tl.marquee
                                timeline.selectRange(tl.frameAt(m.x), tl.frameAt(m.x + m.width), tl.rowAt(m.y), tl.rowAt(m.y + m.height),
                                                     (event.modifiers & Qt.ShiftModifier) !== 0)
                            }
                            tl.marquee = Qt.rect(0, 0, 0, 0)
                        }
                        onPositionChanged: (event) => {
                            if (Ui.tool === "razor")
                                tl.razorX = -1
                            if (pressed && Ui.tool !== "hand" && Ui.tool !== "trackForward" && Ui.tool !== "trackBackward") {
                                if (Math.abs(event.x - marqueeStart.x) > 3 || Math.abs(event.y - marqueeStart.y) > 3)
                                    Ui.selectedGap = null
                                tl.marquee = Qt.rect(Math.min(marqueeStart.x, event.x), Math.min(marqueeStart.y, event.y),
                                                     Math.abs(event.x - marqueeStart.x), Math.abs(event.y - marqueeStart.y))
                                return
                            }
                            if (!pressed || Ui.tool !== "hand")
                                return
                            const g = mapToGlobal(event.x, event.y)
                            lanes.contentX = Math.max(0, Math.min(lanes.contentWidth - lanes.width, startX - (g.x - pressGlobalX)))
                            if (handVideo)
                                tl.videoLift = Math.max(0, Math.min(tl.maxVideoLift, startLift + (g.y - pressGlobalY)))
                            else
                                tl.audioScroll = Math.max(0, Math.min(tl.maxAudioScroll, startAudio - (g.y - pressGlobalY)))
                        }
                    }

                    DropArea {
                        width: lanes.contentWidth
                        height: lanes.contentHeight
                        keys: ["a1edit/media"]
                        onEntered: (drag) => tl.updateDrop(drag.x, drag.y)
                        onPositionChanged: (drag) => tl.updateDrop(drag.x, drag.y)
                        onExited: tl.dropping = false
                        onDropped: (drop) => {
                            const media = Ui.dragMedia
                            const row = tl.rowAt(drop.y)
                            const zone = tl.dropZone
                            const rowsBefore = tl.tracks.length
                            tl.dropping = false
                            if (!media)
                                return
                            Ui.activePanel = "timeline"
                            if (media.transition !== undefined)
                                return
                            // Above the top track or below the bottom one: a
                            // new track first, then the clip on it, one undo step.
                            const newTrack = zone > 0
                            timeline.beginGesture()
                            const track = newTrack && timeline.addTrack(zone === 1) ? rowsBefore : timeline.trackAtRow(row)
                            if (media.libraryItem) { // the Libraries panel
                                assetLibrary.insert(media.libraryItem, tl.dropFrame, track)
                                timeline.endGesture()
                                drop.accept()
                                return
                            }
                            timeline.placeMedia(media.mediaPath || media.path, tl.dropFrame, track,
                                                (drop.modifiers & Qt.ControlModifier) !== 0, media.inUs, media.outUs, 0, media.streams || 0)
                            timeline.endGesture()
                            drop.accept()
                        }
                    }

                    // Files from Finder dropped on the lanes: imported and
                    // placed at the drop, one after another, as one undo
                    // step, as Premiere does.
                    DropArea {
                        width: lanes.contentWidth
                        height: lanes.contentHeight
                        keys: ["text/uri-list"]
                        // The same target row, frame, snap line and new-track
                        // zones as a drag from the bin shows.
                        onEntered: (drag) => { drag.accept(Qt.CopyAction); tl.updateFileDrop(drag.x, drag.y) }
                        onPositionChanged: (drag) => tl.updateFileDrop(drag.x, drag.y)
                        onExited: { tl.dropping = false; tl.snapLineFrame = -1 }
                        onDropped: (drop) => {
                            const zone = tl.dropZone
                            tl.dropping = false
                            tl.snapLineFrame = -1
                            if (!drop.hasUrls)
                                return
                            drop.accept(Qt.CopyAction)
                            Ui.activePanel = "timeline"
                            tl.dropFiles(drop.urls, drop.x, drop.y, (drop.modifiers & Qt.ControlModifier) !== 0, zone)
                        }
                    }

                    Instantiator {
                        id: clipDelegates
                        model: timeline.visibleClips
                        // Made across frames, never in one: a zoom out or a
                        // long scroll brings hundreds of clips into view, and
                        // making them all at once held the window for up to
                        // a second. The strips draw each one until it's made.
                        asynchronous: true
                        // Each clip sits in its half, which clips it.
                        delegate: TimelineClip { panel: tl; parent: !near ? null : isVideo ? videoFront.clips : audioFront.clips }
                    }
                    Strip { objectName: "videoClipStrip"; video: true; parent: videoFront.inner }
                    Strip { objectName: "audioClipStrip"; video: false; parent: audioFront.inner }

                    // Show Track Keyframes: the track's volume line over its
                    // clips, so its points can be grabbed anywhere; presses
                    // away from the line go through to the clips.
                    Instantiator {
                        // Keyed by track: a track's mute, height or first clip
                        // updates its row in place, and a new track adds one.
                        model: trackModel
                        TrackKeyframes {
                            required property int index
                            required property var modelData
                            parent: modelData.video ? videoFront.inner : audioFront.inner
                            visible: modelData.video === false && (modelData.keyframes === "track" || modelData.keyframes === "trackPan")
                            key: modelData.keyframes === "trackPan" ? "pan" : "volume"
                            y: tl.rowY(index)
                            width: lanes.contentWidth
                            height: tl.heightOf(index)
                            panel: tl
                            track: modelData
                            z: 25
                        }
                    }

                    // The Mix track's lane: the master volume line; Ctrl-click
                    // (or the Pen) adds a point, drag moves one.
                    Instantiator {
                        model: tl.submixRows
                        Item {
                            required property var modelData
                            required property int index
                            parent: audioFront.inner
                            y: tl.lanesHeight + index * 34
                            width: lanes.contentWidth
                            height: 34
                            z: 25
                            Rectangle { anchors.fill: parent; color: Qt.alpha(Style.panelAlt, 0.45) }
                            Rectangle { width: parent.width; height: 1; color: Style.border }
                            TrackKeyframes {
                                objectName: "submixKeys" + index
                                anchors.fill: parent
                                panel: tl
                                track: ({ index: modelData.index, volume: modelData.volume, video: false })
                            }
                        }
                    }
                    Rectangle {
                        parent: audioFront.inner
                        visible: tl.mixHeight > 0
                        y: tl.lanesHeight + tl.busHeight
                        width: lanes.contentWidth
                        height: tl.mixHeight
                        color: Qt.alpha(Style.panelAlt, 0.6)
                        Rectangle { width: parent.width; height: 1; color: Style.border }
                    }
                    TrackKeyframes {
                        objectName: "mixTrackKeys"
                        parent: audioFront.inner
                        visible: tl.mixHeight > 0
                        y: tl.lanesHeight + tl.busHeight
                        width: lanes.contentWidth
                        height: tl.mixHeight
                        panel: tl
                        track: ({ index: -2, volume: timeline.masterVolume, video: false })
                        z: 25
                    }

                    // A drop over a new-track zone: the clip on the track it
                    // would make.
                    Rectangle {
                        objectName: "newTrackGhost"
                        readonly property int zone: tl.dropping ? tl.dropZone : 0
                        readonly property rect box: tl.newTrackRect(zone)
                        visible: zone > 0
                        x: tl.dropFrame * tl.ppf
                        y: box.y
                        width: Math.max(2, tl.dropLength * tl.ppf)
                        height: box.height
                        radius: 0
                        color: Qt.alpha(zone === 1 ? Style.videoClip : Style.audioClip, 0.55)
                        border.color: "white"
                        z: 30
                    }
                    Repeater {
                        model: tl.dropping ? tl.dropRows : []
                        Rectangle {
                            required property int modelData
                            x: tl.dropFrame * tl.ppf
                            y: tl.rowY(modelData) + 1
                            width: Math.max(2, tl.dropLength * tl.ppf)
                            height: tl.heightOf(modelData) - 2
                            radius: 0
                            color: Qt.alpha(tl.tracks[modelData].video ? Style.videoClip : Style.audioClip, 0.55)
                            border.color: "white"
                            z: 30
                        }
                    }

                    // The picked gap: crisp square selection across the clicked
                    // track and its linked/sync-locked partner tracks, ready
                    // for Delete or right-click Ripple Delete.
                    Instantiator {
                        model: {
                            const g = Ui.selectedGap
                            if (!g)
                                return []
                            if (g.rows && g.rows.length > 0)
                                return g.rows
                            return g.row >= 0 ? [g.row] : []
                        }
                        delegate: Rectangle {
                            required property int modelData
                            readonly property var gap: Ui.selectedGap
                            readonly property int gapRow: modelData
                            parent: gapRow >= 0 && gapRow < tl.videoRows ? videoFront.inner : audioFront.inner
                            visible: gap !== null && gapRow >= 0 && gapRow < tl.tracks.length
                            x: gap ? gap.start * tl.ppf : 0
                            y: gapRow >= 0 && gapRow < tl.tracks.length ? tl.rowY(gapRow) + 1 : 0
                            width: gap ? Math.max(2, (gap.end - gap.start) * tl.ppf) : 0
                            height: gapRow >= 0 && gapRow < tl.tracks.length ? tl.heightOf(gapRow) - 2 : 0
                            color: Style.gapPicked
                            border.width: 1
                            border.color: Style.gapPickedBorder
                            radius: 0
                            z: 20
                            // Crisp 2px edge accents on left and right boundaries
                            Rectangle { x: 0; y: 0; width: Math.min(2, parent.width); height: parent.height; color: Style.accent }
                            Rectangle { x: Math.max(0, parent.width - 2); y: 0; width: Math.min(2, parent.width); height: parent.height; color: Style.accent }
                        }
                    }
                    // Alt- and Ctrl-drags: where the copies or inserted clips land.
                    Repeater {
                        // Keyed on the count: a drag step moves the outlines
                        // rather than making them (and their waveforms) again.
                        model: tl.dragGhosts.length
                        Rectangle {
                            required property int index
                            readonly property var entry: tl.dragGhosts[index] || ({})
                            x: entry.x || 0
                            y: entry.y || 0
                            width: entry.w || 0
                            height: entry.h || 0
                            radius: 0
                            color: Style.ghostFill
                            border.color: Style.ghostEdge
                            border.width: 1
                            z: 40
                            clip: true
                            // An Alt-drag copy of sound shows its waveform.
                            // Only the part in view is drawn (a long clip zoomed in
                            // would be tens of thousands of columns).
                            Waveform {
                                objectName: "ghostWaveform"
                                readonly property real visL: Math.max(0, tl.viewLeft - parent.x)
                                readonly property real visR: Math.max(visL, Math.min(parent.width, tl.viewRight - parent.x))
                                readonly property real usPerPx: ((parent.entry.endUs || 1) - (parent.entry.inUs || 0)) / Math.max(1, parent.width)
                                x: visL
                                y: 1
                                width: visR - visL
                                height: parent.height - 2
                                visible: path !== "" && (typeof prefs === "undefined" || prefs.timelineWaveforms)
                                path: parent.entry.path || ""
                                startUs: (parent.entry.inUs || 0) + visL * usPerPx
                                endUs: (parent.entry.inUs || 0) + visR * usPerPx
                                color: Qt.rgba(1, 1, 1, 0.55)
                            }
                        }
                    }
                    // Insert point: a line through the tracks with Premiere's
                    // triangles at the top and bottom.
                    Item {
                        visible: tl.dragInsert && tl.dragGhosts.length > 0
                        x: tl.dragGhosts.length > 0 ? Math.min(...tl.dragGhosts.map(g => g.x)) : 0
                        width: 1
                        height: tl.lanesHeight
                        z: 41
                        Rectangle { width: 1; height: parent.height; color: "white" }
                        Canvas {
                            x: -6; y: 0; width: 13; height: 8
                            onPaint: { const c = getContext("2d"); c.reset(); c.fillStyle = "white"; c.beginPath(); c.moveTo(0, 0); c.lineTo(13, 0); c.lineTo(6.5, 8); c.closePath(); c.fill() }
                        }
                        Canvas {
                            x: -6; y: parent.height - 8; width: 13; height: 8
                            onPaint: { const c = getContext("2d"); c.reset(); c.fillStyle = "white"; c.beginPath(); c.moveTo(0, 8); c.lineTo(13, 8); c.lineTo(6.5, 0); c.closePath(); c.fill() }
                        }
                    }
                    Rectangle {
                        visible: tl.marquee.width > 0 || tl.marquee.height > 0
                        x: tl.marquee.x
                        y: tl.marquee.y
                        width: tl.marquee.width
                        height: tl.marquee.height
                        color: Qt.alpha(Style.accent, 0.12)
                        border.color: Style.accent
                        z: 45
                    }
                    Rectangle {
                        visible: Ui.tool === "razor" && tl.razorX >= 0
                        x: tl.razorX
                        width: 1
                        height: tl.lanesHeight
                        color: "white"
                        z: 40
                    }
                    // The voice-over take as it records: a clip from where it
                    // began to the playhead, on its track, until it lands.
                    Rectangle {
                        id: liveTake
                        objectName: "liveTake"
                        readonly property int row: voiceOver.recording ? tl.tracks.findIndex(t => t.index === voiceOver.track) : -1
                        // Follows the playhead only while a take records.
                        readonly property real frames: !voiceOver.recording ? 0
                                                       : Math.max(0, (voiceOver.punchOut >= 0 ? Math.min(program.position, voiceOver.punchOut) : program.position) - voiceOver.startFrame)
                        // Drawn as the clip it will land as, Premiere's way: the
                        // audio label's body, the take's name on its tab and its
                        // waveform filling in behind the playhead.
                        readonly property color base: Style.labelColor(Style.defaultLabel("audio"), Style.audioClip)
                        readonly property color tint: Qt.tint(Qt.lighter(base, 2.3), Qt.rgba(0.82, 0.9, 0.86, 0.38))
                        // The input's peak for each frame recorded so far (mutated
                        // in place; peakCount says how many there are).
                        property var peaks: []
                        property int peakCount: 0
                        property real lastFrame: -1
                        readonly property bool live: row >= 0
                        onLiveChanged: { peaks = []; peakCount = 0; lastFrame = -1 }
                        Connections {
                            target: program
                            enabled: liveTake.live
                            function onPositionChanged() {
                                const f = Math.floor(liveTake.frames)
                                if (f <= liveTake.lastFrame)
                                    return
                                const level = Math.min(1, voiceOver.level)
                                for (let i = Math.max(0, liveTake.lastFrame + 1); i <= f; ++i)
                                    liveTake.peaks[i] = level
                                liveTake.lastFrame = f
                                liveTake.peakCount = f + 1
                            }
                        }
                        visible: live
                        x: voiceOver.startFrame * tl.ppf
                        y: row >= 0 ? tl.rowY(row) + 1 : 0
                        width: Math.max(2, frames * tl.ppf)
                        height: row >= 0 ? tl.heightOf(row) - 2 : 0
                        radius: 0
                        color: base
                        border.color: Qt.darker(base, 1.5)
                        border.width: 1
                        clip: true
                        z: 46
                        readonly property real header: height >= 34 ? 15 : 0
                        // The waveform in 256 px tiles: only the newest repaints as
                        // the take grows, so a long take costs no more a frame
                        // than a short one.
                        // Only the tiles in view exist: a long take at a close
                        // zoom is thousands of tiles, and every one repainted
                        // on each zoom step. The window moves in whole tiles.
                        readonly property int tileCount: Math.ceil(width / 256)
                        readonly property int firstTile: Math.max(0, Math.floor((tl.viewLeft - x) / 256))
                        readonly property int lastTile: Math.min(tileCount - 1, Math.floor((tl.viewRight - x) / 256))
                        Repeater {
                            model: liveTake.live ? Math.max(0, liveTake.lastTile - liveTake.firstTile + 1) : 0
                            Canvas {
                                id: tile
                                required property int index
                                readonly property int tileIndex: liveTake.firstTile + index
                                readonly property bool newest: tileIndex === liveTake.tileCount - 1
                                onTileIndexChanged: requestPaint()
                                x: tileIndex * 256
                                y: liveTake.header
                                width: 256
                                height: liveTake.height - liveTake.header
                                renderStrategy: Canvas.Cooperative
                                property int drawn: -1
                                Connections {
                                    target: liveTake
                                    enabled: tile.newest
                                    function onPeakCountChanged() { tile.requestPaint() }
                                }
                                Connections { target: tl; function onPpfChanged() { tile.requestPaint() } }
                                onPaint: {
                                    const ctx = getContext("2d")
                                    ctx.clearRect(0, 0, width, height)
                                    ctx.fillStyle = liveTake.tint
                                    const ppf = tl.ppf, mid = height / 2, half = Math.max(1, height / 2 - 2)
                                    const first = Math.max(0, Math.floor(x / ppf)), last = Math.min(liveTake.peakCount - 1, Math.ceil((x + width) / ppf))
                                    const step = Math.max(1, Math.floor(1 / ppf)) // frames per pixel when zoomed out
                                    for (let f = first; f <= last; f += step) {
                                        let p = 0
                                        for (let k = f; k < f + step && k <= last; ++k)
                                            p = Math.max(p, liveTake.peaks[k] || 0)
                                        const h = Math.max(1, Math.sqrt(p) * half)
                                        ctx.fillRect(f * ppf - x, mid - h, Math.max(1, ppf * step + 0.5), h * 2)
                                    }
                                }
                            }
                        }
                        // The name on a tab of the label colour, as the landed clip's.
                        Text {
                            visible: liveTake.header > 0 && liveTake.width > 30
                            x: 4
                            y: 2
                            leftPadding: 5
                            rightPadding: 6
                            width: Math.min(implicitWidth, liveTake.width - 22)
                            elide: Text.ElideRight
                            text: voiceOver.takeName
                            color: "#101410"
                            font.pixelSize: Style.body
                            font.weight: Font.Medium
                            Rectangle { z: -1; y: -1; width: parent.width; height: parent.height + 1; radius: 0; color: liveTake.tint }
                        }
                        // Recording: a red dot at the growing edge.
                        Rectangle {
                            objectName: "liveTakeDot"
                            visible: liveTake.width > 18
                            anchors.right: parent.right
                            anchors.rightMargin: 6
                            y: liveTake.header > 0 ? 4 : (liveTake.height - height) / 2
                            width: 7; height: 7; radius: 0
                            // Steady: pulsing, it read as the clip flickering red.
                            color: "#ff4136"
                        }
                    }
                    // The take's status where it's happening, on its track at
                    // the playhead: waiting for the microphone, counting
                    // down, then recording with its length. Outside the
                    // live clip, so it reads from the first frame (the clip
                    // starts 2 px wide and clipped its label).
                    Rectangle {
                        id: takeStatus
                        objectName: "takeStatus"
                        readonly property var recorder: Ui.voiceOverRecorder
                        readonly property int track: recorder ? recorder.activeTrack : -1
                        readonly property int row: track >= 0 ? tl.tracks.findIndex(t => t.index === track) : -1
                        readonly property bool live: voiceOver.recording && !(recorder && recorder.waiting)
                        // While it records the take shows as its clip (liveTake);
                        // the tag is for waiting on the microphone and the countdown.
                        visible: row >= 0 && !live
                        x: Math.max(0, program.position * tl.ppf + 6)
                        y: row >= 0 ? tl.rowY(row) + Math.max(2, (tl.heightOf(row) - height) / 2) : 0
                        width: statusText.implicitWidth + 22
                        height: 20
                        radius: 0
                        color: live ? "#c8372d" : Qt.rgba(0, 0, 0, 0.78)
                        border.color: live ? "#ff8a80" : recorder && recorder.asking ? "#e0a030" : "#e0483e"
                        border.width: 1
                        z: 51
                        Rectangle {
                            x: 8
                            anchors.verticalCenter: parent.verticalCenter
                            width: 7; height: 7; radius: 0
                            color: takeStatus.live ? "white" : takeStatus.recorder && takeStatus.recorder.asking ? "#e0a030" : "#e0483e"
                            SequentialAnimation on opacity {
                                running: takeStatus.visible && takeStatus.live
                                loops: Animation.Infinite
                                onStopped: parent.opacity = 1
                                NumberAnimation { to: 0.25; duration: 500; easing.type: Easing.InOutSine }
                                NumberAnimation { to: 1; duration: 500; easing.type: Easing.InOutSine }
                            }
                        }
                        Text {
                            id: statusText
                            x: 19
                            anchors.verticalCenter: parent.verticalCenter
                            text: !takeStatus.recorder ? ""
                                  : takeStatus.recorder.asking ? qsTr("Waiting for microphone access…")
                                  : takeStatus.live ? qsTr("REC %1 · Space to stop").arg(timeline.timecode(Math.round(liveTake.frames)))
                                  : takeStatus.recorder.countdown > 0 ? qsTr("Recording in %1…").arg(takeStatus.recorder.countdown)
                                  : qsTr("Starting…")
                            color: "white"
                            font.family: Style.font
                            font.pixelSize: Style.small
                            font.features: { "tnum": 1 }
                        }
                    }
                    // Active 1-frame highlight column over tracks when zoomed in.
                    Rectangle {
                        visible: tl.ppf >= 8
                        x: Math.round(program.position * tl.ppf)
                        width: Math.max(2, Math.round(tl.ppf))
                        height: lanes.contentHeight
                        color: Qt.alpha(Style.playhead, 0.07)
                        z: 49
                    }
                    Rectangle {
                        x: Math.round(program.position * tl.ppf)
                        width: 1
                        height: lanes.contentHeight
                        color: Style.playhead
                        z: 50
                    }
                }

                // Pinch on a trackpad or touch screen zooms the time ruler
                // about the fingers.
                PinchHandler {
                    target: null
                    property real startPpf: 1
                    onActiveChanged: if (active) startPpf = tl.ppf
                    onActiveScaleChanged: if (active) tl.zoomBy(startPpf * activeScale / tl.ppf, Math.max(0, Math.min(lanes.width, centroid.position.x)))
                }
                MouseArea {
                    anchors.fill: lanes
                    acceptedButtons: Qt.NoButton
                    // Wheel only: no cursor of its own (a MouseArea sets the arrow
                    // by default, and over the lanes that arrow hid every clip's
                    // trim, ripple, roll, razor and other drawn cursors).
                    cursorShape: undefined
                    onWheel: (wheel) => {
                        const mods = wheel.modifiers
                        const alt = (mods & Qt.AltModifier) !== 0, ctrl = (mods & Qt.ControlModifier) !== 0, shift = (mods & Qt.ShiftModifier) !== 0
                        // Only a touchpad moves the view one to one on both
                        // axes. A Wayland mouse also sends pixel deltas and
                        // scroll phases, so those can't tell a wheel from a
                        // pad: taken as a pad, the plain wheel scrolled the
                        // tracks instead of going across as Premiere does.
                        const trackpad = (wheel.pixelDelta.x !== 0 || wheel.pixelDelta.y !== 0)
                                         && wheel.device && wheel.device.type === PointerDevice.TouchPad
                        // Smooth pixel steps when the device gives them, notches otherwise.
                        const pixels = wheel.pixelDelta.y !== 0 ? wheel.pixelDelta.y : wheel.pixelDelta.x
                        // Qt turns Alt+wheel (and some mice turn Shift+wheel)
                        // into a sideways scroll: take whichever axis moved.
                        const notch = wheel.angleDelta.y !== 0 ? wheel.angleDelta.y : wheel.angleDelta.x
                        const across = prefs.timelineMouseScroll !== "vertical"
                        const clampX = (x) => Math.max(0, Math.min(Math.max(0, lanes.contentWidth - lanes.width), x))
                        if (alt || (ctrl && !across)) {
                            // Alt (and Ctrl with vertical scrolling) zooms at the
                            // pointer, in proportion to how far the wheel turned,
                            // so a high-resolution wheel zooms as fast as a notched one.
                            const amount = trackpad ? (wheel.pixelDelta.y || wheel.pixelDelta.x) * 0.01 : notch / 120 * Math.log(1.25)
                            if (amount !== 0)
                                tl.zoomBy(Math.exp(amount), wheel.x)
                        } else if (trackpad && !shift && !ctrl) {
                            lanes.contentX = clampX(lanes.contentX - wheel.pixelDelta.x)
                            tl.scrollRows(wheel.y, -wheel.pixelDelta.y)
                        } else {
                            const amount = pixels !== 0 ? pixels : notch
                            // A tilt wheel's sideways push always goes across.
                            const sideways = wheel.angleDelta.y === 0 && wheel.angleDelta.x !== 0 && !shift
                            // Timeline Mouse Scrolling: the plain wheel goes
                            // across and Ctrl up and down, or the plain wheel
                            // up and down. Shift+wheel always goes across,
                            // as it does everywhere else on the desktop.
                            const vertical = !sideways && !shift && (across ? ctrl : true)
                            if (vertical)
                                tl.scrollRows(wheel.y, -amount)
                            else
                                lanes.contentX = clampX(lanes.contentX - amount)
                        }
                    }
                }

                // The vertical zoom scroll bars, one per half: drag a bar to
                // scroll its tracks, its round ends to make that half's
                // tracks taller or shorter.
                Item {
                    id: vZoomBar
                    anchors { right: parent.right; top: parent.top; bottom: parent.bottom }
                    width: 16
                    readonly property real knob: 13
                    Repeater {
                        model: [false, true]
                        Item {
                            id: vBar
                            required property bool modelData
                            readonly property bool audio: modelData
                            y: audio ? tl.splitY + tl.dividerHeight : 0
                            width: parent.width
                            height: audio ? Math.max(0, lanes.height - y) : tl.splitY
                            visible: height > vZoomBar.knob * 2
                            readonly property real total: Math.max(1, height, audio ? tl.audioStack : tl.videoStack + tl.dropHeadroom)
                            readonly property real room: height - vZoomBar.knob
                            // How far below the top of its tracks the half shows.
                            readonly property real offset: audio ? tl.audioScroll : tl.maxVideoLift - tl.videoLift
                            function scrollTo(offset) {
                                if (audio)
                                    tl.audioScroll = Math.max(0, Math.min(tl.maxAudioScroll, offset))
                                else
                                    tl.videoLift = Math.max(0, Math.min(tl.maxVideoLift, tl.maxVideoLift - offset))
                            }
                            Rectangle { anchors.horizontalCenter: parent.horizontalCenter; width: 6; height: parent.height; radius: 0; color: Style.gray(0.15) }
                            Rectangle {
                                id: vThumb
                                anchors.horizontalCenter: parent.horizontalCenter
                                y: vBar.offset / vBar.total * vBar.room
                                height: Math.max(vZoomBar.knob * 2, Math.min(1, vBar.height / vBar.total) * vBar.room + vZoomBar.knob)
                                width: 12
                                radius: 0
                                color: vThumbMouse.pressed || vThumbMouse.containsMouse ? Style.gray(0.50) : Style.gray(0.42)
                                Behavior on color { ColorAnimation { duration: Style.motion(80) } }
                                MouseArea {
                                    id: vThumbMouse
                                    anchors { fill: parent; topMargin: vZoomBar.knob; bottomMargin: vZoomBar.knob }
                                    hoverEnabled: true
                                    preventStealing: true
                                    property real pressY
                                    property real startOffset
                                    onPressed: (event) => { pressY = mapToItem(vBar, 0, event.y).y; startOffset = vBar.offset }
                                    onPositionChanged: (event) => {
                                        if (pressed)
                                            vBar.scrollTo(startOffset + (mapToItem(vBar, 0, event.y).y - pressY) / vBar.room * vBar.total)
                                    }
                                }
                                Repeater {
                                    model: [0, 1]
                                    Rectangle {
                                        required property int modelData
                                        objectName: "trackZoomKnob" + modelData
                                        y: modelData === 0 ? 0 : vThumb.height - height
                                        anchors.horizontalCenter: parent.horizontalCenter
                                        width: vZoomBar.knob; height: vZoomBar.knob; radius: 0
                                        color: Style.gray(0.13)
                                        border.width: 2
                                        border.color: vKnobMouse.pressed || vKnobMouse.containsMouse ? Style.strong : Style.text
                                        MouseArea {
                                            id: vKnobMouse
                                            anchors { fill: parent; margins: -3 }
                                            hoverEnabled: true
                                            preventStealing: true
                                            cursorShape: Qt.SizeVerCursor
                                            property real pressY
                                            onPressed: (event) => { pressY = mapToItem(vZoomBar, 0, event.y).y; tl.zoomScale = 1; tl.zoomVideo = !vBar.audio }
                                            onPositionChanged: (event) => {
                                                if (!pressed)
                                                    return
                                                const dy = mapToItem(vZoomBar, 0, event.y).y - pressY
                                                // A shorter bar shows fewer, taller tracks.
                                                tl.zoomScale = Math.pow(1.01, modelData === 1 ? -dy : dy)
                                            }
                                            onReleased: tl.commitZoomScale()
                                            onCanceled: tl.commitZoomScale()
                                            // The half's tracks back to the default height.
                                            onDoubleClicked: {
                                                for (const t of tl.tracks)
                                                    if (t.video === !vBar.audio)
                                                        timeline.setTrackHeight(t.index, 0)
                                                    else if (!(t.height > 0) && tl.trackHeight !== tl.defaultTrackHeight)
                                                        timeline.setTrackHeight(t.index, tl.trackHeight)
                                                prefs.set("timelineTrackHeight", tl.defaultTrackHeight)
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    
        // Premiere's zoom scroll bar: drag the bar to scroll, its round ends
        // to zoom.
        Item {
            id: zoomBar
            Layout.fillWidth: true
            Layout.preferredHeight: 16
            Layout.leftMargin: tl.headerWidth
            readonly property real total: Math.max(1, lanes.contentWidth)
            Rectangle { anchors.verticalCenter: parent.verticalCenter; width: parent.width; height: 6; radius: 0; color: Style.gray(0.15) }
            // A press on the track beside the bar centers the view there and
            // keeps dragging from that point.
            MouseArea {
                anchors.fill: parent
                preventStealing: true
                property real grab: 0
                function place(x) {
                    lanes.contentX = Math.max(0, Math.min(lanes.contentWidth - lanes.width, x / zoomBar.width * zoomBar.total - lanes.width / 2))
                }
                onPressed: (event) => place(event.x)
                onPositionChanged: (event) => { if (pressed) place(event.x) }
            }
            Rectangle {
                id: thumb
                x: lanes.contentX / zoomBar.total * zoomBar.width
                width: Math.max(24, lanes.width / zoomBar.total * zoomBar.width)
                anchors.verticalCenter: parent.verticalCenter
                height: 12
                radius: 0
                color: thumbMouse.pressed || thumbMouse.containsMouse ? Style.gray(0.50) : Style.gray(0.42)
                Behavior on color { ColorAnimation { duration: Style.motion(80) } }
                MouseArea {
                    id: thumbMouse
                    objectName: "zoomBarThumb"
                    hoverEnabled: true
                    preventStealing: true
                    cursorShape: pressed ? Qt.ClosedHandCursor : Qt.ArrowCursor
                    anchors.fill: parent
                    anchors.leftMargin: 8
                    anchors.rightMargin: 8
                    property real pressX
                    property real startContent
                    onPressed: (event) => { pressX = mapToItem(zoomBar, event.x, 0).x; startContent = lanes.contentX }
                    // Hover is on (for the highlight), so a move without the
                    // button must not drag: the bar followed the pointer and
                    // scrolled the timeline after any click on it.
                    onPositionChanged: (event) => {
                        if (!pressed)
                            return
                        const dx = mapToItem(zoomBar, event.x, 0).x - pressX
                        lanes.contentX = Math.max(0, Math.min(lanes.contentWidth - lanes.width, startContent + dx / zoomBar.width * zoomBar.total))
                    }
                }
                Repeater {
                    model: [0, 1]
                    Rectangle {
                        required property int modelData
                        x: modelData === 0 ? -5 : thumb.width - 9
                        anchors.verticalCenter: parent.verticalCenter
                        width: 13; height: 13; radius: 0
                        color: Style.gray(0.13)
                        border.color: handleMouse.pressed || handleMouse.containsMouse ? Style.strong : Style.text
                        border.width: 2
                        MouseArea {
                            id: handleMouse
                            objectName: "zoomBarHandle" + modelData
                            hoverEnabled: true
                            anchors.fill: parent
                            anchors.margins: -3
                            cursorShape: Qt.SizeHorCursor
                            preventStealing: true
                            property real pressX
                            property real startWidth
                            property real startPpf
                            onPressed: (event) => {
                                pressX = mapToItem(zoomBar, event.x, 0).x
                                startWidth = thumb.width
                                startPpf = tl.ppf
                            }
                            // Only while pressed: hovering a handle zoomed the timeline.
                            onPositionChanged: (event) => {
                                if (!pressed)
                                    return
                                const dx = mapToItem(zoomBar, event.x, 0).x - pressX
                                const width = Math.max(24, startWidth + (modelData === 1 ? dx : -dx))
                                // A narrower bar shows less of the sequence: zoom in.
                                tl.zoomBy(startPpf * startWidth / width / tl.ppf, modelData === 1 ? 0 : lanes.width)
                            }
                        }
                    }
                }
            }
        }
}

    Rectangle {
        visible: tl.hint !== ""
        x: tl.hintAt.x
        y: tl.hintAt.y
        width: hintText.implicitWidth + 16
        height: hintText.implicitHeight + 8
        radius: 0
        color: Style.tipBack
        border.color: Style.tipBorder
        z: 100
        Text {
            id: hintText
            anchors.centerIn: parent
            text: tl.hint
            color: Style.tipText
            font.pixelSize: Style.body
            font.features: { "tnum": 1 }
        }
    }

    property rect marquee: Qt.rect(0, 0, 0, 0)
    property real menuFrame: 0
    property int menuTrack: -1
    // Remix to Duration runs on a worker; this says the result is ours.
    property bool remixPending: false
    Connections {
        target: timeline
        function onRemixFinished(ok, variations) {
            if (!tl.remixPending)
                return
            tl.remixPending = false
            if (!ok)
                Ui.toast(qsTr("This clip can't be remixed: Remix needs music at least a few seconds long."))
        }
    }

    // The clip's right-click menu, in Premiere's order. Rows that only mean
    // something for one kind of clip (frame holds on video, gain on audio)
    // appear only for it, as Premiere's do.
    property var menuData: ({})
    readonly property bool menuVideo: menuData.isVideo === true
    readonly property bool menuAudio: menuClip > 0 && menuData.isVideo === false
    readonly property bool menuMedia: menuData.kind === "media"
    component VItem: PMenuItem { visible: tl.menuVideo; height: visible ? implicitHeight : 0 }
    component AItem: PMenuItem { visible: tl.menuAudio; height: visible ? implicitHeight : 0 }
    component VSeparator: PMenuSeparator { visible: tl.menuVideo; height: visible ? implicitHeight : 0 }
    component ASeparator: PMenuSeparator { visible: tl.menuAudio; height: visible ? implicitHeight : 0 }
    PMenu {
        id: clipMenu
        // Out of sync with its linked partner: Premiere's two fixes.
        PMenuItem {
            objectName: "moveIntoSync"
            visible: tl.menuSync !== 0
            height: visible ? implicitHeight : 0
            text: qsTr("Move into Sync")
            onTriggered: timeline.moveIntoSync(tl.menuClip)
        }
        PMenuItem {
            objectName: "slipIntoSync"
            visible: tl.menuSync !== 0
            height: visible ? implicitHeight : 0
            text: qsTr("Slip into Sync")
            onTriggered: timeline.slipIntoSync(tl.menuClip)
        }
        PMenuSeparator { visible: tl.menuSync !== 0; height: visible ? implicitHeight : 0 }
        PMenuItem { command: "edit.cut" }
        PMenuItem { command: "edit.copy" }
        PMenuItem { command: "edit.pasteAttributes" }
        VItem { command: "edit.pasteMask" }
        PMenuItem { command: "edit.removeAttributes" }
        PMenuItem { command: "edit.clear" }
        PMenuItem { command: "edit.rippleDelete" }
        AItem { command: "audio.mergeRecordings" }
        PMenuSeparator {}
        PMenuItem { command: "edit.editOriginal" }
        PMenuItem { command: "clip.editInCompositor" }
        AItem { command: "clip.editInAudioEditor" }
        PMenu {
            title: qsTr("Audio Processing")
            PMenuItem { command: "clip.processAudio" }
            PMenuItem { command: "clip.repeatAudioProcess" }
            PMenuItem { command: "clip.normalizeAudio" }
            PMenuItem { command: "clip.reverseAudio" }
            PMenuItem { command: "clip.truncateSilence" }
            PMenuItem { command: "clip.applyAudioEffects" }
            PMenuItem { command: "clip.analyzeAudio" }
        }
        PMenu {
            title: qsTr("Replace With Clip")
            PMenuItem { command: "clip.replaceFromSource" }
            PMenuItem { command: "clip.replaceFromSourceMatch" }
            PMenuItem { command: "clip.replaceFromBin" }
        }
        PMenuItem { command: "clip.renderReplace" }
        PMenuItem { command: "clip.renderReplaceEffects" }
        PMenuItem { command: "clip.restoreUnrendered" }
        PMenuItem { command: "clip.restoreCaptions"; visible: tl.menuData.kind === "title"; height: visible ? implicitHeight : 0 }
        PMenuItem { command: "sequence.joinThroughEdits"; visible: tl.menuThroughEdits > 0; height: visible ? implicitHeight : 0 }
        PMenuSeparator {}
        PMenuItem { command: "edit.duplicate" }
        PMenuSeparator {}
        PMenuItem {
            text: qsTr("Enable")
            checkable: true
            checked: tl.menuData.enabled === true
            onTriggered: timeline.setClipValue(timeline.selection, "enabled", checked)
        }
        // Unlink on a linked clip, Link on a selection that can be.
        PMenuItem { command: "clip.unlink"; visible: tl.menuData.link !== 0 || !Ui.commandEnabled("clip.link"); height: visible ? implicitHeight : 0 }
        PMenuItem { command: "clip.link"; visible: tl.menuData.link === 0 && Ui.commandEnabled("clip.link"); height: visible ? implicitHeight : 0 }
        PMenuItem { command: "clip.group" }
        PMenuItem { command: "clip.ungroup" }
        PMenuItem { command: "clip.synchronize" }
        PMenuItem { command: "clip.mergeClips" }
        VItem { command: "clip.centerInFrame" }
        PMenuItem { command: "clip.nest" }
        VItem { command: "sequence.makeSubsequence" }
        PMenuItem { command: "sequence.revealNested" }
        PMenu {
            title: qsTr("Multi-Camera")
            PMenuItem { command: "clip.multicamEnable"; checkable: true; checked: tl.menuMulticam }
            PMenuItem { command: "clip.multicamFlatten" }
        }
        PMenuSeparator {}
        PMenu {
            title: qsTr("Label")
            Repeater {
                model: Style.labels
                PMenuItem {
                    required property var modelData
                    required property int index
                    text: modelData.name
                    onTriggered: timeline.setClipValue(timeline.selection, "label", index)
                }
            }
            PMenuSeparator {}
            PMenuItem { text: qsTr("Default"); onTriggered: timeline.setClipValue(timeline.selection, "label", -1) }
        }
        PMenuSeparator {}
        PMenuItem { text: qsTr("Add Clip Marker"); onTriggered: timeline.addClipMarker(tl.menuClip, program.position) }
        PMenuItem {
            text: qsTr("Clear Clip Markers")
            enabled: tl.menuClip > 0 && (tl.menuData.markers || []).length > 0
            onTriggered: {
                const id = tl.menuClip
                timeline.beginGesture()
                for (const m of ((timeline.clip(id) || {}).markers || []).slice())
                    timeline.removeClipMarker(id, m.frame)
                timeline.endGesture()
            }
        }
        PMenuSeparator {}
        PMenuItem { command: "clip.speed" }
        VItem { command: "clip.sceneDetect" }
        PMenuSeparator { visible: tl.menuMedia; height: visible ? implicitHeight : 0 }
        // Ignore Transcript: the clip's words stay out of the Text panel's
        // transcript and the captions made from it.
        PMenuItem {
            objectName: "clipMenuIgnoreTranscript"
            visible: tl.menuMedia
            height: visible ? implicitHeight : 0
            text: qsTr("Ignore Transcript")
            checkable: true
            checked: tl.menuData.ignoreTranscript === true
            onTriggered: timeline.setClipValue(timeline.selection, "ignoreTranscript", checked)
        }
        ASeparator {}
        AItem { command: "clip.audioGain" }
        AItem { command: "clip.audioChannels" }
        AItem { command: "clip.bypassAudioEffects" }
        AItem { command: "clip.autoEqSpeech" }
        AItem { command: "clip.copyAudioEffectChain" }
        AItem { command: "clip.pasteAudioEffectChain" }
        PMenu {
            title: qsTr("Channel Mode")
            enabled: tl.menuAudio
            Repeater {
                model: [qsTr("Stereo"), qsTr("Left Channel Only"), qsTr("Right Channel Only"), qsTr("Mono (Mix Both)"), qsTr("Swap Channels")]
                PMenuItem {
                    required property string modelData
                    required property int index
                    text: modelData
                    checkable: true
                    checked: (tl.menuData.channels || 0) === index
                    onTriggered: timeline.setClipValue(timeline.selection.filter(id => !timeline.clipIsVideo(id)), "channels", index)
                }
            }
        }
        AItem { command: "clip.breakoutMono" }
        AItem { objectName: "clipMenuCrosstalk"; command: "clip.separateCrosstalk" }
        AItem {
            objectName: "clipMenuAutoTag"
            text: qsTr("Auto-Tag Audio Types")
            onTriggered: autoTagger.tag(timeline.selection.filter(id => !timeline.clipIsVideo(id)))
        }
        PMenu {
            title: qsTr("Enhance Audio")
            enabled: tl.menuAudio
            PMenuItem {
                objectName: "clipMenuEnhance"
                text: qsTr("Enhance Speech")
                onTriggered: { soundTools.active = true; soundTools.item.enhance(soundTools.item.enhanceMix) }
            }
            PMenuItem {
                text: qsTr("Remove Enhance Speech")
                onTriggered: { soundTools.active = true; soundTools.item.unenhance() }
            }
        }
        // Remix (music clips): to a new length, from Audio Studio's Duration.
        PMenu {
            title: qsTr("Remix")
            enabled: tl.menuAudio
            PMenuItem {
                objectName: "clipMenuRemix"
                text: qsTr("Remix to Duration…")
                onTriggered: {
                    const id = tl.menuClip
                    const c = timeline.clip(id)
                    prompt.ask(qsTr("Remix to Duration (seconds)"), (c.length / timeline.fps).toFixed(1), (text) => {
                        const seconds = parseFloat(text)
                        // The listening runs on a worker; remixFinished says how it went.
                        if (seconds > 0) {
                            tl.remixPending = true
                            timeline.remixAsync(id, Math.round(seconds * timeline.fps), 1, 0)
                        }
                    })
                }
            }
        }
        VSeparator {}
        VItem { command: "clip.frameHoldOptions" }
        VItem { command: "clip.addFrameHold" }
        VItem { command: "clip.insertFrameHold" }
        VItem { command: "clip.fieldOptions" }
        PMenu {
            title: qsTr("Time Interpolation")
            enabled: tl.menuVideo
            Repeater {
                model: [qsTr("Frame Sampling"), qsTr("Frame Blending"), qsTr("Optical Flow"), qsTr("Shutter Emulation")]
                PMenuItem {
                    required property string modelData
                    required property int index
                    text: modelData
                    checkable: true
                    checked: (tl.menuData.interpolation || 0) === index
                    onTriggered: timeline.setClipValue(timeline.selection.filter(i => timeline.clipIsVideo(i)), "interpolation", index)
                }
            }
        }
        VItem {
            command: "clip.scaleToFrame"
            checkable: true
            checked: { const c = tl.menuData; return c.fit === undefined ? false : c.fit < 0 ? prefs.mediaScaling === "fit" : c.fit === 1 }
        }
        VItem { command: "clip.setToFrame" }
        VItem { command: "clip.fitToFrame" }
        VItem { command: "clip.fillFrame" }
        // Adjustment Layer: a synthetic item (matte, title, bars...) works
        // as an adjustment layer, its effects on everything below.
        VItem {
            objectName: "clipMenuAdjustment"
            readonly property var menuData: tl.menuData
            enabled: menuData.isVideo === true && menuData.kind !== "media" && menuData.kind !== "sequence" && menuData.kind !== "adjustment"
            text: qsTr("Adjustment Layer")
            checkable: true
            checked: menuData.kind === "adjustment" || (!!menuData.item && menuData.item.adjustmentLayer === true)
            onTriggered: timeline.setItemSettings(tl.menuClip, { adjustmentLayer: checked })
        }
        // After Effects' Motion Blur switch: the layer blurs as it moves, at
        // the sequence's shutter (Sequence Settings > Motion Blur).
        VItem {
            objectName: "clipMenuMotionBlur"
            enabled: tl.menuVideo
            text: qsTr("Motion Blur")
            checkable: true
            checked: (timeline.historyIndex, tl.menuClip > 0 && motionTools.motionBlur(tl.menuClip))
            onTriggered: motionTools.setMotionBlur(timeline.selection.filter(i => timeline.clipIsVideo(i)).concat([tl.menuClip]), checked)
        }
        PMenuSeparator {}
        PMenuItem { command: "file.linkMedia" }
        PMenuItem {
            enabled: tl.menuMedia
            text: qsTr("Make Offline…")
            onTriggered: mediaPool.makeOffline(timeline.selection.map(id => timeline.clip(id)).filter(c => c.kind === "media").map(c => c.path))
        }
        PMenuSeparator {}
        PMenuItem { command: "clip.rename" }
        PMenuItem { command: "clip.makeSubclip" }
        PMenuItem { command: "clip.revealInProject" }
        PMenuItem {
            enabled: tl.menuMedia
            text: Qt.platform.os === "osx" ? qsTr("Reveal in Finder…") : Qt.platform.os === "windows" ? qsTr("Reveal in Explorer…") : qsTr("Reveal in File Manager…")
            onTriggered: theme.revealInFileManager(timeline.clip(tl.menuClip).path)
        }
        PMenuItem { command: "file.propertiesSelection" }
        PMenu {
            title: qsTr("Show Clip Keyframes")
            PMenuItem {
                text: timeline.clipIsVideo(tl.menuClip) ? qsTr("Opacity") : qsTr("Volume")
                checkable: true
                checked: { const t = tl.tracks.find(t => t.index === tl.menuData.track); return !t || t.keyframes === "" }
                onTriggered: timeline.setTrackKeyframes(timeline.clip(tl.menuClip).track, "")
            }
            PMenuItem {
                objectName: "showTimeRemapping"
                visible: timeline.clipIsVideo(tl.menuClip)
                text: qsTr("Time Remapping > Speed")
                checkable: true
                checked: { const t = tl.tracks.find(t => t.index === tl.menuData.track); return t !== undefined && t.keyframes === "timeRemap" }
                onTriggered: timeline.setTrackKeyframes(timeline.clip(tl.menuClip).track, "timeRemap")
            }
            PMenuItem {
                text: qsTr("None")
                checkable: true
                checked: { const t = tl.tracks.find(t => t.index === tl.menuData.track); return t !== undefined && t.keyframes === "none" }
                onTriggered: timeline.setTrackKeyframes(timeline.clip(tl.menuClip).track, "none")
            }
        }
        PMenuSeparator {}
        PMenuItem { command: "clip.openInSource" }
        PMenuItem { command: "clip.interpret" }
        PMenuItem { command: "edit.selectMatching" }
        PMenuItem { command: "clip.removeTransitions" }
        PMenuItem { command: "sequence.renderSelection" }
        PMenuItem { command: "window.effectControls" }
    }
    // Shared track header menus (one instance for all tracks instead of two
    // per TrackHeader, cutting addTrack() and track-height updates dramatically).
    function openTrackMenu(hdr) {
        trackHeaderMenu.headerItem = hdr
        trackHeaderMenu.track = hdr ? hdr.track : ({})
        trackHeaderMenu.popup()
    }
    function openTrackKeyframeMenu(hdr) {
        trackKeyframeMenu.headerItem = hdr
        trackKeyframeMenu.track = hdr ? hdr.track : ({})
        trackKeyframeMenu.keyframeMode = hdr ? hdr.keyframeMode : ""
        trackKeyframeMenu.popup()
    }
    PMenu {
        id: trackHeaderMenu
        property Item headerItem: null
        property var track: ({})
        PMenuItem { text: qsTr("Rename"); onTriggered: if (trackHeaderMenu.headerItem) trackHeaderMenu.headerItem.editName() }
        PMenuSeparator {}
        PMenuItem { text: qsTr("Select All on Track"); onTriggered: { Ui.selectedTransitions = []; Ui.selectedTransition = null; timeline.selectTrack(trackHeaderMenu.track.index) } }
        PMenuItem { text: qsTr("Select Transitions on Track"); onTriggered: { const list = timeline.transitionsOnTrack(trackHeaderMenu.track.index); timeline.clearSelection(); Ui.selectedTransitions = list; Ui.selectedTransition = list.length > 0 ? list[0] : null } }
        PMenuItem { text: qsTr("Close Gaps on This Track"); onTriggered: timeline.closeGapsOnTrack(trackHeaderMenu.track.index) }
        PMenuSeparator {}
        PMenuItem { text: qsTr("Add Track"); onTriggered: timeline.addTrack(trackHeaderMenu.track.video) }
        PMenuItem { command: "sequence.addTracks" }
        PMenuItem { text: qsTr("Delete Track"); onTriggered: timeline.deleteTracks([trackHeaderMenu.track.index]) }
        PMenuItem { command: "sequence.deleteTracks" }
        PMenuItem { command: "sequence.deleteEmptyTracks" }
        PMenuItem { command: "sequence.addSubmix"; visible: trackHeaderMenu.track.video === false; height: visible ? implicitHeight : 0 }
        PMenuSeparator {}
        PMenuItem { objectName: "toggleTargetedOutput"; visible: trackHeaderMenu.track.video === true; height: visible ? implicitHeight : 0; text: qsTr("Toggle Track Output for All Targeted Video Tracks"); onTriggered: timeline.toggleTargetedFlag(true, "hidden") }
        PMenuItem { objectName: "toggleTargetedMute"; visible: trackHeaderMenu.track.video === false; height: visible ? implicitHeight : 0; text: qsTr("Toggle Mute for All Targeted Audio Tracks"); onTriggered: timeline.toggleTargetedFlag(false, "muted") }
        PMenuItem { objectName: "toggleTargetedSolo"; visible: trackHeaderMenu.track.video === false; height: visible ? implicitHeight : 0; text: qsTr("Toggle Solo for All Targeted Audio Tracks"); onTriggered: timeline.toggleTargetedFlag(false, "solo") }
        PMenuSeparator {}
        PMenuItem { text: trackHeaderMenu.track.locked ? qsTr("Unlock Track") : qsTr("Lock Track"); onTriggered: timeline.setTrackFlag(trackHeaderMenu.track.index, "locked", !trackHeaderMenu.track.locked) }
        PMenuItem {
            objectName: "styleOmitItem"
            visible: trackHeaderMenu.track.video === true; height: visible ? implicitHeight : 0
            text: qsTr("Omit from Sequence Style")
            checkable: true
            checked: trackHeaderMenu.track.styleOmit === true
            onTriggered: timeline.setTrackFlag(trackHeaderMenu.track.index, "styleOmit", checked)
        }
        PMenuItem {
            objectName: "freezeTrackItem"
            visible: trackHeaderMenu.track.video === false
            height: visible ? implicitHeight : 0
            enabled: trackHeaderMenu.track.frozen === true || (!clipOps.busy && trackHeaderMenu.track.kind !== "5.1" && trackHeaderMenu.track.kind !== "adaptive" && trackHeaderMenu.track.empty === false)
            text: trackHeaderMenu.track.frozen === true ? qsTr("Unfreeze Track") : qsTr("Freeze Track")
            onTriggered: {
                if (trackHeaderMenu.track.frozen === true) {
                    clipOps.unfreezeTrack(trackHeaderMenu.track.index)
                    return
                }
                const base = typeof project !== "undefined" && project.path !== "" ? project.path.substring(0, project.path.lastIndexOf("/"))
                           : typeof prefs !== "undefined" ? prefs.cacheDirectory : ""
                clipOps.freezeTrackLater(trackHeaderMenu.track.index, base + "/Frozen Tracks")
            }
        }
        PMenuItem {
            objectName: "audioDescriptionTrack"
            visible: trackHeaderMenu.track.video === false
            height: visible ? implicitHeight : 0
            text: qsTr("Audio Description Track")
            checkable: true
            checked: trackHeaderMenu.opened ? trackHeaderMenu.track.description === true : tl.tracks.some(t => t.description === true)
            onTriggered: timeline.setTrackFlag(trackHeaderMenu.track.index, "description", checked)
        }
        PMenuItem { text: qsTr("Sync Lock"); checkable: true; checked: trackHeaderMenu.track.syncLock !== false; onTriggered: timeline.setTrackFlag(trackHeaderMenu.track.index, "syncLock", checked) }
        PMenuItem { text: qsTr("Target for Edits"); onTriggered: timeline.setTarget(trackHeaderMenu.track.index) }
        PMenuSeparator {}
        PMenuItem { text: trackHeaderMenu.track.height > 0 ? qsTr("Collapse Track") : qsTr("Expand Track"); onTriggered: timeline.setTrackHeight(trackHeaderMenu.track.index, trackHeaderMenu.track.height > 0 ? 0 : Math.round(tl.trackHeight * 2.4)) }
        PMenuItem { command: "sequence.expandTracks" }
        PMenuItem { command: "sequence.minimizeTracks" }
        PMenuSeparator {}
        PMenuItem { text: trackHeaderMenu.track.video ? qsTr("Customize Video Header…") : qsTr("Customize Audio Header…"); onTriggered: Ui.run(trackHeaderMenu.track.video ? "timeline.customizeVideoHeader" : "timeline.customizeAudioHeader") }
    }
    PMenu {
        id: trackKeyframeMenu
        objectName: "trackKeyframeMenu"
        property Item headerItem: null
        property var track: ({})
        property string keyframeMode: ""
        property var choices: []
        onAboutToShow: choices = track.index !== undefined ? timeline.trackBandChoices(track.index) : []
        onClosed: choices = []
        PMenuItem {
            text: trackKeyframeMenu.track.video ? qsTr("Clip Keyframes (Opacity)") : qsTr("Clip Keyframes (Volume)")
            checkable: true
            checked: trackKeyframeMenu.keyframeMode === ""
            onTriggered: timeline.setTrackKeyframes(trackKeyframeMenu.track.index, "")
        }
        Instantiator {
            model: trackKeyframeMenu.choices
            delegate: PMenu {
                id: trackEffectMenu
                required property var modelData
                title: modelData.name
                Repeater {
                    model: trackEffectMenu.modelData.params
                    PMenuItem {
                        required property var modelData
                        objectName: "trackBand:" + modelData.spec
                        text: modelData.label
                        checkable: true
                        checked: modelData.shown
                        onTriggered: timeline.setTrackKeyframes(trackKeyframeMenu.track.index, modelData.spec)
                    }
                }
            }
            onObjectAdded: (index, object) => trackKeyframeMenu.insertMenu(1 + index, object)
            onObjectRemoved: (index, object) => trackKeyframeMenu.removeMenu(object)
        }
        PMenuItem {
            visible: trackKeyframeMenu.track.video === false
            height: visible ? implicitHeight : 0
            text: qsTr("Track Keyframes (Volume)")
            checkable: true
            checked: trackKeyframeMenu.keyframeMode === "track"
            onTriggered: timeline.setTrackKeyframes(trackKeyframeMenu.track.index, "track")
        }
        PMenuItem {
            visible: trackKeyframeMenu.track.video === false
            height: visible ? implicitHeight : 0
            text: qsTr("Track Keyframes (Panner: Balance)")
            checkable: true
            checked: trackKeyframeMenu.keyframeMode === "trackPan"
            onTriggered: timeline.setTrackKeyframes(trackKeyframeMenu.track.index, "trackPan")
        }
        PMenuItem {
            text: qsTr("Hide Keyframes")
            checkable: true
            checked: trackKeyframeMenu.keyframeMode === "none"
            onTriggered: timeline.setTrackKeyframes(trackKeyframeMenu.track.index, "none")
        }
    }
    // Show Clip Keyframes for one clip (its fx badge, as Premiere's): the
    // track's own choice, or any keyframable number of its effects.
    function openBandMenu(id, item) {
        bandMenu.clipId = id
        bandMenu.choices = timeline.bandChoices(id)
        bandMenu.popup(item, 0, item.height + 2)
    }
    PMenu {
        id: bandMenu
        objectName: "bandMenu"
        property int clipId: 0
        property var choices: []
        readonly property bool anyShown: choices.some(e => e.params.some(p => p.shown))
        PMenuItem {
            text: qsTr("Track Default")
            checkable: true
            checked: { const c = timeline.clip(bandMenu.clipId); return !!c && !(c.item && c.item.bandParam) }
            onTriggered: timeline.setClipBand(bandMenu.clipId, -1, "")
        }
        PMenuSeparator {}
        Instantiator {
            model: bandMenu.choices
            delegate: PMenu {
                id: effectMenu
                required property var modelData
                readonly property int effectIndex: modelData.index
                title: modelData.name
                Repeater {
                    model: effectMenu.modelData.params
                    PMenuItem {
                        required property var modelData
                        text: modelData.label
                        checkable: true
                        checked: modelData.shown
                        onTriggered: timeline.setClipBand(bandMenu.clipId, effectMenu.effectIndex, modelData.key)
                    }
                }
            }
            onObjectAdded: (index, object) => bandMenu.insertMenu(bandMenu.count, object)
            onObjectRemoved: (index, object) => bandMenu.removeMenu(object)
        }
    }
    // Audio Studio's tools for the clip menu's Enhance Audio, made on
    // first use; it works on the selection, as the panel does.
    Loader { id: soundTools; active: false; visible: false; sourceComponent: Component { EssentialSound { visible: false } } }

    PMenu {
        id: gapMenu
        property var targetGap: null
        PMenuItem {
            objectName: "gapRippleDelete"
            text: qsTr("Ripple Delete")
            onTriggered: {
                const gap = gapMenu.targetGap || Ui.selectedGap
                gapMenu.targetGap = null
                Ui.selectedGap = null
                if (gap)
                    timeline.rippleDeleteGap(gap.track, gap.start)
            }
        }
        PMenuItem { command: "sequence.closeGap" }
    }
    PMenu {
        id: laneMenu
        property int targetTrack: -1
        property real targetFrame: 0
        PMenuItem {
            text: qsTr("Ripple Delete")
            onTriggered: timeline.rippleDeleteGap(laneMenu.targetTrack >= 0 ? laneMenu.targetTrack : tl.menuTrack, laneMenu.targetTrack >= 0 ? laneMenu.targetFrame : tl.menuFrame)
        }
        PMenuItem { command: "sequence.closeGap" }
        PMenuItem {
            text: qsTr("Close Gaps on This Track")
            onTriggered: timeline.closeGapsOnTrack(laneMenu.targetTrack >= 0 ? laneMenu.targetTrack : tl.menuTrack)
        }
        PMenuItem {
            text: qsTr("Paste")
            // hasClipboard() has no change signal: re-read it each time the menu opens.
            enabled: { laneMenu.opened; return timeline.hasClipboard() }
            onTriggered: timeline.paste(laneMenu.targetTrack >= 0 ? laneMenu.targetFrame : tl.menuFrame, false, prefs.timelinePasteToTargets !== false)
        }
        PMenuItem { text: qsTr("Add Marker"); onTriggered: timeline.addMarker(laneMenu.targetTrack >= 0 ? laneMenu.targetFrame : tl.menuFrame) }
        PMenuSeparator {}
        PMenuItem { command: "sequence.addVideoTrack" }
        PMenuItem { command: "sequence.addAudioTrack" }
        PMenuItem { command: "sequence.addTracks" }
        PMenuItem { command: "sequence.deleteTracks" }
        PMenuItem { command: "sequence.deleteEmptyTracks" }
        PMenuSeparator {}
        PMenuItem { command: "sequence.joinThroughEdits" }
    }

    function openSequenceMenu() { sequenceMenu.popup() }
    PMenu {
        id: sequenceMenu
        PMenuItem { command: "sequence.settings" }
        PMenuItem { command: "sequence.rename" }
        PMenuItem { command: "sequence.duplicate" }
        PMenuSeparator {}
        PMenuItem { text: qsTr("Close"); enabled: timeline.openSequences.length > 1; onTriggered: timeline.closeSequence(timeline.activeSequence) }
        PMenuItem {
            text: qsTr("Close Others in Panel Group")
            enabled: timeline.openSequences.length > 1
            onTriggered: {
                const keep = timeline.activeSequence
                for (const s of timeline.openSequences.slice())
                    if (s.id !== keep)
                        timeline.closeSequence(s.id)
            }
        }
        PMenuSeparator {}
        PMenuItem { command: "sequence.workAreaBar"; checkable: true; checked: prefs.timelineWorkArea }
        PMenuItem {
            objectName: "audioUnits"
            text: qsTr("Show Audio Time Units")
            checkable: true
            checked: timeline.audioUnits
            onTriggered: timeline.setAudioUnits(checked)
        }
        PMenuItem {
            objectName: "rulerNumbers"
            text: qsTr("Time Ruler Numbers")
            checkable: true
            checked: prefs.timelineRulerNumbers !== false
            onTriggered: prefs.set("timelineRulerNumbers", checked)
        }
        // Start Time: the timecode the sequence's first frame shows.
        PMenuItem {
            objectName: "sequenceStartTime"
            text: qsTr("Start Time…")
            onTriggered: prompt.ask(qsTr("Start Time"), timeline.startTimecodeText(), (text) => { if (text && !timeline.setStartTimecode(text)) Ui.toast(qsTr("Type a timecode such as 01:00:00:00.")) })
        }
        PMenuSeparator {}
        // The waveform and track-height options, which Premiere keeps here
        // rather than under the wrench.
        PMenuItem { objectName: "waveformLabelColor"; text: qsTr("Audio Waveforms Use Label Color"); checkable: true; checked: prefs.timelineWaveformLabelColor !== false; onTriggered: prefs.set("timelineWaveformLabelColor", checked) }
        PMenuItem { text: qsTr("Rectified Audio Waveforms"); checkable: true; checked: prefs.timelineRectified; onTriggered: prefs.set("timelineRectified", checked) }
        PMenuItem { objectName: "waveformContrast"; text: qsTr("High-Contrast Audio Waveforms"); checkable: true; checked: !!prefs.timelineWaveformContrast; onTriggered: prefs.set("timelineWaveformContrast", checked) }
        PMenuItem { text: qsTr("Logarithmic Waveform Scaling"); checkable: true; checked: prefs.timelineLogWaveforms; onTriggered: prefs.set("timelineLogWaveforms", checked) }
        PMenuItem { text: qsTr("Dynamic Waveforms"); checkable: true; checked: prefs.timelineDynamicWaveforms; onTriggered: prefs.set("timelineDynamicWaveforms", checked) }
        PMenuItem { text: qsTr("Show Clipping in Waveforms"); checkable: true; checked: prefs.timelineShowClipping; onTriggered: prefs.set("timelineShowClipping", checked) }
        PMenu {
            title: qsTr("Audio Clip View")
            PMenuItem { text: qsTr("Waveform"); checkable: true; checked: prefs.timelineAudioView === "waveform"; onTriggered: prefs.set("timelineAudioView", "waveform") }
            PMenuItem { text: qsTr("Spectrogram"); checkable: true; checked: prefs.timelineAudioView === "spectrogram"; onTriggered: prefs.set("timelineAudioView", "spectrogram") }
            PMenuItem { text: qsTr("Multi-view"); checkable: true; checked: prefs.timelineAudioView === "multi"; onTriggered: prefs.set("timelineAudioView", "multi") }
            PMenuSeparator {}
            PMenu {
                title: qsTr("Spectrogram Scale")
                Repeater {
                    model: [["linear", qsTr("Linear")], ["log", qsTr("Logarithmic")], ["mel", qsTr("Mel")], ["bark", qsTr("Bark")], ["erb", qsTr("ERB")]]
                    PMenuItem { required property var modelData; text: modelData[1]; checkable: true; checked: prefs.spectrogramScale === modelData[0]; onTriggered: prefs.set("spectrogramScale", modelData[0]) }
                }
            }
            PMenu {
                title: qsTr("Spectrogram Colors")
                Repeater {
                    model: [["color", qsTr("Color")], ["inferno", qsTr("Inferno")], ["gray", qsTr("Grayscale")], ["inverse", qsTr("Inverse Grayscale")]]
                    PMenuItem { required property var modelData; text: modelData[1]; checkable: true; checked: prefs.spectrogramScheme === modelData[0]; onTriggered: prefs.set("spectrogramScheme", modelData[0]) }
                }
            }
            PMenu {
                title: qsTr("Spectrogram Window Size")
                Repeater {
                    model: [[1024, qsTr("1024 (sharper in time)")], [2048, qsTr("2048")], [4096, qsTr("4096 (sharper in frequency)")]]
                    PMenuItem { required property var modelData; text: modelData[1]; checkable: true; checked: prefs.spectrogramSize === modelData[0]; onTriggered: prefs.set("spectrogramSize", modelData[0]) }
                }
            }
            PMenu {
                title: qsTr("Spectrogram Range")
                Repeater {
                    model: [60, 80, 100, 120]
                    PMenuItem { required property var modelData; text: qsTr("%1 dB").arg(modelData); checkable: true; checked: prefs.spectrogramRange === modelData; onTriggered: prefs.set("spectrogramRange", modelData) }
                }
            }
        }
        PMenuItem { text: qsTr("Animate Track Height Changes"); checkable: true; checked: prefs.timelineAnimateHeights; onTriggered: prefs.set("timelineAnimateHeights", checked) }
        PMenuSeparator {}
        // The timeline's panel group, as the other panels' menus have it.
        PMenu {
            title: qsTr("Panel Group Settings")
            PMenuItem { text: qsTr("Maximize Panel Group"); checkable: true; checked: Ui.maximizedPanel === "timeline"; onTriggered: Ui.maximizedPanel = checked ? "timeline" : "" }
            PMenuItem { text: qsTr("Close Panel Group"); enabled: timeline.openSequences.length > 1; onTriggered: { const keep = timeline.activeSequence; for (const s of timeline.openSequences.slice()) if (s.id !== keep) timeline.closeSequence(s.id) } }
        }
    }

    PMenu {
        id: displayMenu
        component Toggle: PMenuItem {
            property string key
            checkable: true
            checked: prefs[key] === true
            onTriggered: prefs.set(key, checked)
        }
        // Premiere's list, in Premiere's order.
        Toggle { objectName: "showSourceNames"; key: "timelineSourceNames"; text: qsTr("Show Source Clip Name and Label") }
        PMenu {
            title: qsTr("Show Video Thumbnails")
            Repeater {
                model: [["none", qsTr("None")], ["head", qsTr("Video Head")], ["headTail", qsTr("Video Head and Tail")], ["continuous", qsTr("Continuous Video Thumbnails")]]
                PMenuItem {
                    required property var modelData
                    text: modelData[1]
                    checkable: true
                    checked: prefs.timelineThumbnails === modelData[0]
                    onTriggered: prefs.set("timelineThumbnails", modelData[0])
                }
            }
        }
        Toggle { key: "timelineBands"; text: qsTr("Show Video Keyframes") }
        Toggle { key: "timelineShowNames"; text: qsTr("Show Video Names") }
        Toggle { key: "timelineVideoFades"; text: qsTr("Show Video Fade Handles") }
        PMenuSeparator {}
        Toggle { key: "timelineAudioClipHeader"; text: qsTr("Show Audio Clip Header on Small Tracks") }
        Toggle { key: "timelineWaveforms"; text: qsTr("Show Audio Waveform") }
        Toggle { key: "timelineAudioBands"; text: qsTr("Show Audio Keyframes") }
        Toggle { key: "timelineAudioNames"; text: qsTr("Show Audio Names") }
        Toggle { key: "timelineAudioFades"; text: qsTr("Show Audio Fade Handles") }
        Toggle { key: "timelineSoundBadges"; text: qsTr("Show Audio Type Badges") }
        Toggle { key: "timelineChannelLabels"; text: qsTr("Show Audio Channel Labels") }
        PMenuSeparator {}
        Toggle { key: "timelineClipMarkers"; text: qsTr("Show Clip Markers") }
        Toggle { key: "timelineDuplicateFrames"; text: qsTr("Show Duplicate Frame Markers") }
        Toggle { key: "timelineThroughEdits"; text: qsTr("Show Through Edits") }
        Toggle { key: "timelineFxBadges"; text: qsTr("Show FX Badges") }
        Toggle { key: "timelineProxyBadges"; text: qsTr("Show Proxy Badges") }
        Toggle { key: "timelineSequenceLabel"; text: qsTr("Show Sequence Label Color") }
        PMenuSeparator {}
        Toggle { key: "timelineTrimComposite"; text: qsTr("Composite Preview During Trim") }
        PMenuSeparator {}
        PMenuItem { command: "sequence.minimizeTracks" }
        PMenuItem { command: "sequence.expandTracks" }
        PMenuItem { text: qsTr("Save Preset…"); onTriggered: tl.saveDisplayPreset() }
        PMenuItem { text: qsTr("Manage Presets…"); onTriggered: displayPresets.open() }
        Repeater {
            model: displayPresets.presets
            PMenuItem {
                required property var modelData
                required property int index
                text: modelData.name
                onTriggered: displayPresets.apply(index)
            }
        }
        PMenuSeparator {}
        PMenuItem { command: "timeline.customizeVideoHeader" }
        PMenuItem { command: "timeline.customizeAudioHeader" }
    }
    // The Labels track, under the tracks (above the Sample View).
    LabelsTrack {
        visible: typeof prefs !== "undefined" && prefs.timelineLabelsTrack === true
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: sampleLens.visible ? sampleLens.top : parent.bottom
        z: 39
        ppf: tl.ppf
        viewLeft: tl.viewLeft
        headerWidth: tl.headerWidth
    }
    // The Sample View, over the bottom of the lanes.
    SampleLens {
        id: sampleLens
        anchors.left: parent.left
        anchors.leftMargin: tl.headerWidth
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        z: 40
    }
}
