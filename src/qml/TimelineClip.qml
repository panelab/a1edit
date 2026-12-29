import QtQuick
import A1Edit

// One clipItem on the timeline. Drags only preview here (through the panel's
// drag state); the edit happens once, on release, in C++.
Item {
    id: clipItem
    required property int index
    required property int clipId
    required property string name
    required property string path
    required property int track
    required property int row
    required property real start
    required property real length
    required property real inPoint
    required property bool isVideo
    // A frame hold: its source frame, -1 when it plays.
    required property real holdAt
    required property int link
    required property bool selected
    required property string kind
    required property real volume
    required property real transIn
    required property real transOut
    required property string transInType
    required property string transOutType
    required property real sourceUs
    required property real inUs
    required property int layout
    required property int channelMode
    required property string soundType
    required property int sequenceId
    // A stereo clip on a track tall enough shows its left and right
    // channels as two lanes, marked L and R, as Premiere does.
    readonly property bool splitChannels: !isVideo && kind === "media" && layout === 2 && (channelMode === 0 || channelMode === 4)
                                          && height >= 56
    readonly property bool hasPrefs: typeof prefs !== "undefined"
    // Short audio tracks drop the name row for more waveform, unless Show
    // Audio Clip Header on Small Tracks keeps it.
    readonly property bool showHeader: isVideo || kind !== "media" || height >= 34 || panel.clipPrefs.audioClipHeader
    readonly property real headerHeight: showHeader ? 14 : 1
    required property bool hasPrev
    required property bool hasNext
    // Frames of empty track to the nearest clip before and after (-1: none).
    required property real gapBefore
    required property real gapAfter
    // Trim edges under the pointer (or dragged): the clip draws above its
    // neighbours meanwhile, so a roll's bar on their side of the cut shows.
    property int hotEdges: 0
    required property real speed
    required property bool reverse
    required property int label
    required property bool clipEnabled
    required property int effectCount
    required property bool keyframed
    required property var band
    // The fx badge, for the corner's fade handle to give way to.
    property Item badgeItem: null // set by the badge as it's made
    required property bool throughEdit
    required property int syncOffset
    required property var duplicates
    required property var clipMarkers
    required property string sourceName
    required property int fxState
    // Near the view (the panel's cull span), from the model: it changes
    // only for the clips that come in or go out on a zoom or scroll step.
    required property bool inView
    required property int transInLead
    required property int transOutLead
    // Ease In * 1000 + Ease Out of each transition, -1 where none applies.
    required property int transInEase
    required property int transOutEase
    required property var shortfallIn
    required property var shortfallOut
    // Typed, so its properties (ppf, viewLeft...) are looked up once, not by name on every zoom step.
    property Item panel // the TimelinePanel; typed as it, the panel and this file load each other in a cycle

    // Read while drawn, from its row's own object (TimelinePanel.trackOfRow):
    // every change to any track (a height, a mute, a fader step) hands out
    // a new track list, and each clip re-read it, away from the view too.
    readonly property var trackInfo: near ? panel.trackOfRow(row) || ({}) : ({})
    readonly property bool inGroup: panel.dragSet[clipId] === true
    readonly property bool moving: inGroup && panel.dragMode === "move" && !panel.dragCopy && !panel.dragInsert
    readonly property string cutEdge: panel.cutPreview.edges?.[clipId] || ""
    readonly property bool trimFromHead: cutEdge ? cutEdge === "head" : panel.trimHead
    readonly property bool trimming: cutEdge === "head" || cutEdge === "tail"
                                     || (panel.dragMode === "trim" || panel.dragMode === "ripple" || panel.dragMode === "stretch")
                                     && (panel.trimId === clipId
                                         || (panel.trimLink !== 0 && link === panel.trimLink && timeline.linkedSelection))
    // Only the clips an edit carries read the drag: each pointer step of a
    // drag re-ran this in every clip of the sequence.
    readonly property real delta: inGroup || cutEdge === "move" || trimming || rippling ? panel.dragFrames : 0
    // Live Ripple Edit: carried along by a ripple trim while it's dragged;
    // decided once as the drag starts, so only these clips read the delta.
    readonly property bool rippling: panel.rippleFollowers[clipId] === true
    readonly property real shownStart: start + (moving || cutEdge === "move" ? delta : 0)
                                       + (trimming && trimFromHead && panel.dragMode !== "ripple" ? delta : 0)
                                       + (rippling ? (panel.trimHead ? -delta : delta) : 0)
    readonly property real shownLength: length + (trimming ? (trimFromHead ? -delta : delta) : 0)
    // What the drawn sound starts from and how fast it plays while an edit
    // is dragged, so the waveform follows a trim, ripple, roll, rate
    // stretch or slip live instead of sliding with the edge. Clips not
    // being edited short-circuit and don't read the drag at all.
    readonly property real shownInUs: inUs + (trimming && trimFromHead !== reverse && panel.dragMode !== "stretch"
                                      ? (reverse ? -delta : delta) * usPerFrame * speed : 0)
                                      + (panel.dragMode === "slip" && inGroup ? delta * usPerFrame : 0)
    readonly property real shownSpeed: trimming && panel.dragMode === "stretch" ? speed * length / Math.max(1, shownLength) : speed
    readonly property int shownRow: {
        if (!moving)
            return row
        if (isVideo !== panel.dragVideo)
            return row + panel.dragMirrorRows
        const target = row + panel.dragRows
        return isVideo ? Math.max(0, Math.min(panel.videoRows - 1, target))
                       : Math.max(panel.videoRows, Math.min(panel.tracks.length - 1, target))
    }
    readonly property real sourceFrames: sourceUs < 0 ? 1e12 : Math.floor(sourceUs * timeline.fps / 1e6 + 1e-6)
    readonly property real usPerFrame: 1e6 / timeline.fps
    readonly property bool modified: effectCount > 0 || keyframed
    // The file is missing or made offline: drawn red, "Media Offline".
    required property bool offline // a model role, updated only for the clips whose file changed
    // The clip starts at the media's first frame, or ends at its last:
    // Premiere's small corner triangles.
    readonly property bool atMediaStart: kind === "media" && sourceUs >= 0 && (reverse ? inPoint + length * speed >= sourceFrames - 0.5 : inPoint <= 0.5)
    readonly property bool atMediaEnd: kind === "media" && sourceUs >= 0 && (reverse ? inPoint <= 0.5 : inPoint + length * speed >= sourceFrames - 0.5)
    // Preferences > Media > Show iXML metadata: the recorder's channel
    // names (BOOM, LAV 1...) beside an audio clip's name.
    readonly property string ixmlName: !isVideo && kind === "media" && panel.clipPrefs.mediaShowIxml
                                       ? (mediaMeta.readsRevision, Ui.ixmlChannels(clipId, path, channelMode)) : ""
    readonly property string labelKind: kind === "title" ? "title" : kind === "sequence" ? "sequence" : kind === "adjustment" ? "adjustment"
                                        : kind !== "media" ? "video" : sourceUs < 0 ? "still" : !isVideo ? "audio" : link !== 0 ? "movie" : "video"
    // Show Sequence Label Color: a nest takes its sequence's label from the
    // Project panel.
    readonly property int sequenceLabel: kind === "sequence" && panel.clipPrefs.sequenceLabel
                                         ? (mediaPool.revision, mediaPool.labelOf("sequence://" + sequenceId)) : -1
    readonly property int shownLabel: label >= 0 ? label : sequenceLabel >= 0 ? sequenceLabel : Style.defaultLabel(labelKind)
    readonly property color baseColor: Style.labelColor(shownLabel, kind === "title" ? Style.titleClip
                                                               : kind === "sequence" ? Style.sequenceClip
                                                               : isVideo ? Style.videoClip : Style.audioClip)
    // Clean audio clip label tint: refined lighter shade without harsh neon glare.
    readonly property bool audioLook: !isVideo && kind === "media" && !offline && shownLabel >= 0
    readonly property color audioTint: Qt.tint(Qt.lighter(baseColor, 1.48), Qt.rgba(0.92, 0.96, 0.94, 0.16))
    readonly property bool trackOff: isVideo ? trackInfo.hidden === true : trackInfo.muted === true

    // Whether the clip is drawn. An off-screen clip keeps a fixed place
    // and size, so a zoom or scroll step moves and resizes only the clips
    // in view (each resize ran through every child of all 2,000 clips of a
    // long sequence, and each re-checked its bounds). A clip being dragged
    // or trimmed checks its shown place itself.
    // Keep dragged/trimmed clips parented even if playback scrolls or a drag
    // crosses the cull margin, so the mouse grab is never cancelled mid-edit.
    // inView already leaves out the rows scrolled away (the model reads the
    // panel's rowsShown, by track). Read here too, by row, it disagreed for
    // an instant whenever a track was added or removed (the rows moved before
    // the string did), and the clips on the rows next to the hidden ones
    // were dropped from view and put back, their keyframe dots made again.
    readonly property bool near: clipId > 0 && (inGroup || trimming ? true : inView)
    x: near ? shownStart * panel.layoutPpf : 0
    // Dragged over the blank space past the top (or bottom) track: on the
    // new track the drop makes.
    readonly property bool toNewTrack: moving && panel.dragZone === (isVideo ? 1 : 2)
    // Placed only while drawn: a vertical scroll or a track's new height
    // moves every row, and with it each clip that reads its row's place.
    y: !near ? 0 : toNewTrack ? panel.newTrackRect(panel.dragZone).y : panel.rowY(shownRow) + 1
    width: near ? Math.max(2, shownLength * panel.layoutPpf) : 2
    height: !near ? 2 : toNewTrack ? panel.newTrackRect(panel.dragZone).height : panel.heightOf(shownRow) - 2
    // A clip away from the view has no parent: its stacking and its body's
    // look wait until it comes back, so Select All on a long sequence
    // restyles only the clips in view.
    z: !near ? 0 : moving || trimming ? 20 : hotEdges > 0 ? 3 : selected ? 2 : 1
    visible: near
    // The clip marker right-clicked, for its menu (built on first use).
    property real markerMenuFrame: 0
    property real markerMenuAt: 0
    Loader {
        id: clipMarkerMenuLoader
        active: false
        sourceComponent: PMenu {
            PMenuItem { text: qsTr("Go to Clip Marker"); onTriggered: program.seek(clipItem.markerMenuAt) }
            PMenuItem { text: qsTr("Clear Clip Marker"); onTriggered: timeline.removeClipMarker(clipItem.clipId, clipItem.markerMenuFrame) }
            PMenuItem {
                text: qsTr("Clear All Clip Markers")
                onTriggered: {
                    timeline.beginGesture()
                    for (const m of clipItem.clipMarkers.slice())
                        timeline.removeClipMarker(clipItem.clipId, m.frame)
                    timeline.endGesture()
                }
            }
        }
    }
    // The content (thumbnails, waveform, badges, edges) is made when the clip
    // comes near the view and kept until the view rests with it away: a zoom
    // or scroll back and forth no longer builds and drops it at every step.
    // A clip under 4 px wide (a long sequence zoomed out) is a bar of its
    // colour: none of that would show, and making it for the hundreds that
    // come into view on each zoom step cost 0.25 ms a clip.
    // In view already means at least 4 px (the model's inView role, set
    // per zoom step), so the width is read only for a clip shown for a
    // drag or trim: a zoom step doesn't re-run this for every clip.
    readonly property bool showsContent: visible && (inView || width >= 4)
    property bool holdContent: false
    onShowsContentChanged: if (showsContent) holdContent = true
    onClipIdChanged: { hotEdges = 0; if (clipId <= 0) holdContent = false; reportDrawn() }
    readonly property bool contentLoading: bodyContent.status === Loader.Loading
    readonly property bool contentActive: showsContent || holdContent
    // Set once the clip and what it shows at first are made (see bodyContent).
    property bool made: false
    Component.onCompleted: made = true
    // Made and placed: the clip strips leave this clip to the item, and
    // draw it themselves until then (Timeline.noteDrawn).
    readonly property bool drawn: made && near
    onDrawnChanged: reportDrawn()
    property int drawnId: 0
    function reportDrawn() {
        const id = drawn ? clipId : 0
        if (id === drawnId)
            return
        if (drawnId > 0)
            timeline.noteDrawn(drawnId, false)
        drawnId = id
        if (id > 0)
            timeline.noteDrawn(id, true)
    }
    Component.onDestruction: if (drawnId > 0) timeline.noteDrawn(drawnId, false)
    Connections {
        target: panel
        function onSweepContent() { if (!clipItem.showsContent) clipItem.holdContent = false }
    }

    // The part of the clip in view, for its thumbnails, waveform and the
    // labels that stay on screen. A hidden clip doesn't read the scroll
    // position at all, so scrolling never re-runs its bindings: they used
    // to cascade through every off-screen clip's thumbnails and waveform.
    // Held at the width once the view has passed the clip, so the clips in
    // the cull margin left of the view don't re-run it on every pixel. A
    // clip clear of the 256 px steps holding the view's edges (edgeLeft,
    // edgeRight) doesn't read the scroll either:
    // only the few clips across an edge follow it pixel by pixel.
    readonly property real visLeft: !visible ? 0 : x >= panel.layoutEdgeLeft + 256 ? 0 : x + width <= panel.layoutEdgeLeft ? width
                                    : Math.min(width, Math.max(0, panel.layoutViewLeft - x))
    // How far the transition boxes reach into this clip from each edge: the
    // name starts after the head one and stops before the tail one, as in
    // Premiere, instead of running under a "Cross Dissolve" label.
    // The default video and audio transitions on one of this clip's cuts,
    // for it and the clips linked to it at that cut, one undo step (the
    // cut's right-click menu, as Premiere's Apply Default Transitions).
    function applyCutTransitions(head) {
        const frame = head ? start : start + length
        const ids = timeline.dragGroup(clipId).filter(id => {
            const c = timeline.clip(id)
            return c && (head ? c.start === frame : c.start + c.length === frame)
        })
        timeline.beginGesture()
        for (const id of ids.length ? ids : [clipId]) {
            const c = timeline.clip(id)
            timeline.applyTransitionToClip(id, frame, c.isVideo ? prefs.transitionVideoDefault : prefs.transitionAudioDefault,
                                           Ui.transitionFrames(c.isVideo))
        }
        timeline.endGesture()
    }
    // Where the transition boxes sit, as Premiere draws them: a bar under
    // the clip's name on a row tall enough for both, else the clip's height.
    readonly property bool transUnderName: showHeader && height >= 34
    readonly property real transTop: transUnderName ? 16 : 1
    readonly property real transHeight: Math.max(8, Math.min(22, height - transTop - 2))
    // What the name row keeps clear of: nothing while the boxes are below it.
    readonly property real nameHeadCover: transUnderName ? 0 : headCover
    readonly property real nameTailCover: transUnderName ? 0 : tailCover
    // Only for a clip in view: with a transition on every cut, each zoom
    // step otherwise works these out again for every clip of the sequence.
    readonly property real headCover: near && transIn > 0 ? Math.min(width, (hasPrev ? transIn - transInLead : transIn) * panel.layoutPpf) : 0
    readonly property real tailCover: near && transOut > 0 ? Math.min(width, (hasNext ? transOutLead : transOut) * panel.layoutPpf) : 0
    readonly property real visRight: !visible ? 0 : x + width <= panel.layoutEdgeRight ? width : x >= panel.layoutEdgeRight + 256 ? visLeft
                                     : Math.max(visLeft, Math.min(width, panel.layoutViewRight - x))

    // The part its waveform and spectrogram draw: bounded by the panel's
    // coarse 512 px-quantized cover span so scrolling doesn't mutate x, width,
    // startUs or endUs on every pixel while keeping peaks pixel-aligned.
    readonly property real drawLeft: !visible || isVideo ? 0 : Math.min(width, Math.max(0, panel.coverLeft - x))
    readonly property real drawRight: !visible || isVideo ? 0 : Math.max(drawLeft, Math.min(width, panel.coverRight - x))

    // Keep the outline above thumbnails and waveforms, two screen pixels
    // wide even while the timeline scales the clip layer during zoom.
    Rectangle {
        objectName: "clipSelectionOutline"
        visible: clipItem.near && clipItem.selected
        z: 32
        transform: panel.unstretch
        width: visible ? clipItem.width * panel.clipStretch : 0
        height: clipItem.height
        color: width <= 4 ? Style.clipOutline : "transparent"
        border.width: 2
        border.color: Style.clipOutline
    }

    Rectangle {
        id: body
        anchors.fill: parent
        radius: 0
        readonly property bool hovered: clipItem.near && bodyMouse.containsMouse && !clipItem.moving
        color: !clipItem.near ? "transparent" : clipItem.offline ? (clipItem.selected ? Style.offlineClipSelected : Style.offlineClip)
               : !clipItem.isVideo && clipItem.shownLabel < 0 && clipItem.kind === "media"
               ? (clipItem.selected ? Style.audioClipSelected : Style.audioClip)
               : clipItem.audioLook ? (clipItem.selected ? Qt.lighter(clipItem.baseColor, 1.14) : clipItem.baseColor)
               : (clipItem.selected ? Qt.lighter(clipItem.baseColor, 1.16) : clipItem.baseColor)
        opacity: clipItem.trackOff || !clipItem.clipEnabled ? 0.35 : (clipItem.moving ? 0.8 : 1)
        border.width: clipItem.selected ? 0 : 1
        border.color: !clipItem.near ? "transparent"
                      : hovered ? Qt.lighter(color, 1.45)
                      : Qt.darker(color, 1.55)
        // Clips its content; a clip too narrow for any has no clip node.
        clip: clipItem.contentActive
        // Crisp hover wash on unselected clips and subtle inner top sheen on selected clips.
        Rectangle {
            visible: body.hovered && !clipItem.selected
            anchors.fill: parent
            anchors.margins: 1
            color: Qt.rgba(1, 1, 1, 0.06)
            z: 24
        }
        Rectangle {
            visible: clipItem.near && clipItem.selected && clipItem.width > 6
            x: 2
            y: 2
            width: Math.max(0, parent.width - 4)
            height: 1
            color: Qt.rgba(1, 1, 1, 0.28)
            z: 25
        }
        // Tactile trim-edge hover cue: shows a crisp 2px accent bar on the hovered cut edge.
        Rectangle {
            visible: clipItem.near && (clipItem.hotEdges & 1) !== 0
            x: 0; y: 0; width: 2; height: parent.height
            color: Style.accent
            z: 28
        }
        Rectangle {
            visible: clipItem.near && (clipItem.hotEdges & 2) !== 0
            x: Math.max(0, parent.width - 2); y: 0; width: 2; height: parent.height
            color: Style.accent
            z: 28
        }

        // The body's content is made only for clips near the view: a long
        // sequence built every clip's thumbnails, waveform, header and
        // badges at load (about 0.9 ms a clip, most of opening a 500-clip
        // project) though only a screenful shows.
        // A clip made with the timeline (a load, an undo) gets it at once.
        // One that comes into view later, by a scroll or the view following
        // the playhead, builds it over the next frames: a jump of half a
        // view brought a dozen clips in together and built them all in one
        // frame (a 28 ms stall in a playhead drag). The body's colour shows
        // meanwhile.
        Loader {
            id: bodyContent
            anchors.fill: parent
            active: clipItem.contentActive
            asynchronous: clipItem.made
            sourceComponent: Component {
                Item {
                // For the Spectral Repair tool, outside this component.
                readonly property Item spectrogram: spectro
                // Locked tracks show their clips hatched, as in Premiere. Made only
                // for locked tracks.
                Loader {
                    anchors.fill: parent
                    active: clipItem.trackInfo.locked === true || clipItem.trackInfo.frozen === true
                    sourceComponent: Component {
                Canvas {
                    Component.onCompleted: requestPaint()
                    onWidthChanged: requestPaint()
                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.reset()
                        ctx.strokeStyle = "rgba(0,0,0,0.35)"
                        ctx.lineWidth = 1.5
                        for (let x = -height; x < width; x += 7) {
                            ctx.beginPath()
                            ctx.moveTo(x, height)
                            ctx.lineTo(x + height, 0)
                            ctx.stroke()
                        }
                    }
                }
                    }
                }
                // Video thumbnails: the head frame, head and tail, or one per
                // thumbnail width across the clip (Continuous), as the wrench says.
                Item {
                    id: thumbs
                    readonly property string mode: panel.clipPrefs.thumbnails
                    // Only while the clip is near the view: Images load even when
                    // hidden, so every clip of a long sequence asked for its head
                    // frame at once (500 exact-frame 4K decodes keeping three cores
                    // busy for minutes). A clip scrolled away cancels its request.
                    readonly property bool shown: clipItem.visible && clipItem.isVideo && clipItem.kind === "media" && !clipItem.offline && thumbs.width > 30 && clipItem.height > 34 && mode !== "none"
                    readonly property real thumbHeight: parent.height - 18
                    readonly property real thumbWidth: Math.max(8, thumbHeight * 16 / 9)
                    readonly property int first: Math.floor(thumbs.leftEdge / thumbWidth)
                    readonly property int last: Math.ceil(thumbs.rightEdge / thumbWidth)
                    function usAt(frame) { return Math.round(clipItem.inUs + frame * clipItem.usPerFrame * clipItem.shownSpeed) }
                    function url(us) { return "image://thumb/" + us + "/" + encodeURIComponent(clipItem.path) }
                    visible: shown
                    // Lay out tiles in screen pixels. Their positions still map
                    // to time through the live zoom, even between layout passes.
                    // Not on audio clips, which have none to lay out.
                    width: parent.width * (clipItem.isVideo ? panel.clipStretch : 1)
                    height: parent.height
                    transform: panel.unstretch
                    readonly property real leftEdge: clipItem.isVideo ? clipItem.visLeft * panel.clipStretch : 0
                    readonly property real rightEdge: clipItem.isVideo ? clipItem.visRight * panel.clipStretch : 0
                    Image {
                        objectName: "clipThumbnail"
                        visible: thumbs.mode !== "continuous"
                        x: thumbs.leftEdge + 2
                        y: 16
                        height: thumbs.thumbHeight
                        width: Math.max(0, Math.min(thumbs.thumbWidth, thumbs.rightEdge - thumbs.leftEdge - 4))
                        fillMode: Image.PreserveAspectCrop
                        horizontalAlignment: Image.AlignLeft
                        asynchronous: true
                        sourceSize.height: 72
                        source: thumbs.shown && thumbs.mode !== "continuous" ? thumbs.url(Math.round(clipItem.inUs)) : ""
                    }
                    Image {
                        objectName: "clipThumbnail"
                        visible: thumbs.mode === "headTail" && thumbs.width > thumbs.thumbWidth * 2 + 8
                        x: thumbs.width - width - 2
                        y: 16
                        height: thumbs.thumbHeight
                        width: thumbs.thumbWidth
                        fillMode: Image.PreserveAspectCrop
                        asynchronous: true
                        sourceSize.height: 72
                        source: visible ? "image://thumb/k" + thumbs.usAt((clipItem.width - 1) / panel.layoutPpf) + "/" + encodeURIComponent(clipItem.path) : ""
                    }
                    Repeater {
                        model: thumbs.shown && thumbs.mode === "continuous" ? Math.max(0, Math.min(200, thumbs.last - thumbs.first)) : 0
                        Image {
                            objectName: "clipThumbnail"
                            retainWhileLoading: true
                            required property int index
                            readonly property real leftX: (thumbs.first + index) * thumbs.thumbWidth
                            x: leftX
                            y: 16
                            height: thumbs.thumbHeight
                            width: Math.min(thumbs.thumbWidth, thumbs.width - leftX)
                            fillMode: Image.PreserveAspectCrop
                            horizontalAlignment: Image.AlignLeft
                            asynchronous: true
                            sourceSize.height: 72
                            // The frame at each thumbnail's left edge, on a coarse
                            // grid so zooming reuses cached frames.
                            // A keyframe ("k") is enough for a tile: one decode, shared
                            // by every tile and zoom level between two keyframes.
                            source: "image://thumb/k" + Math.round(thumbs.usAt(leftX / (panel.thumbnailPpf || panel.ppf)) / 1e5) * 1e5 + "/" + encodeURIComponent(clipItem.path)
                        }
                    }
                }
                Rectangle {
            visible: !clipItem.isVideo && clipItem.kind === "media" && !clipItem.offline && clipItem.shownLabel < 0 && panel.clipPrefs.waveforms
                    x: 1
                    y: clipItem.headerHeight
                    width: parent.width - 2
                    height: parent.height - clipItem.headerHeight - 1
                    color: clipItem.selected ? Style.audioLaneSelected : Style.audioLane
                }
                // Audacity's Spectrogram view in place of the waveform, or above it
                // in Multi-view.
                Spectrogram {
                    id: spectro
                    readonly property string view: panel.clipPrefs.audioView
            visible: view !== "waveform" && !clipItem.isVideo && clipItem.kind === "media" && !clipItem.offline && panel.clipPrefs.waveforms
                    // Hidden (the default Waveform view, and every video clip),
                    // it doesn't follow the scroll or zoom.
                    x: visible ? clipItem.drawLeft : 0
                    y: clipItem.headerHeight
                    width: visible ? clipItem.drawRight - clipItem.drawLeft : 0
                    height: (clipItem.height - clipItem.headerHeight - 2) / (view === "multi" ? 2 : 1)
                    path: visible ? clipItem.path : ""
                    startUs: visible ? clipItem.shownInUs + clipItem.drawLeft / panel.layoutPpf * clipItem.usPerFrame * clipItem.shownSpeed : 0
                    endUs: visible ? clipItem.shownInUs + clipItem.drawRight / panel.layoutPpf * clipItem.usPerFrame * clipItem.shownSpeed : 0
                    scale: panel.clipPrefs.spectrogramScale
                    scheme: panel.clipPrefs.spectrogramScheme
                    gainDb: panel.clipPrefs.spectrogramGain
                    rangeDb: panel.clipPrefs.spectrogramRange
                    minHz: panel.clipPrefs.spectrogramMinHz
                    maxHz: panel.clipPrefs.spectrogramMaxHz
                    fftSize: panel.clipPrefs.spectrogramSize
                }
                Repeater {
                    // One lane for the whole clip, or left and right.
                    model: clipItem.splitChannels ? 2 : 1
                    Waveform {
                        id: wave
                        required property int index
                        readonly property bool multiView: spectro.view === "multi"
                        readonly property real laneTop: multiView ? spectro.height : 0
                        readonly property real laneHeight: (clipItem.height - clipItem.headerHeight - 2 - laneTop) / (clipItem.splitChannels ? 2 : 1)
                visible: spectro.view !== "spectrogram" && !clipItem.isVideo && clipItem.kind === "media" && !clipItem.offline && panel.clipPrefs.waveforms
                        x: visible ? clipItem.drawLeft : 0
                        y: clipItem.headerHeight + laneTop + index * laneHeight
                        width: visible ? clipItem.drawRight - clipItem.drawLeft : 0
                        height: laneHeight - (clipItem.splitChannels && index === 0 ? 1 : 0)
                        // Swapped channels show the source's right on the left lane.
                        channel: !clipItem.splitChannels ? -1 : clipItem.channelMode === 4 ? 1 - index : index
                        path: clipItem.isVideo || clipItem.kind !== "media" ? "" : clipItem.path
                        startUs: visible ? clipItem.shownInUs + clipItem.drawLeft / panel.layoutPpf * clipItem.usPerFrame * clipItem.shownSpeed : 0
                        endUs: visible ? clipItem.shownInUs + clipItem.drawRight / panel.layoutPpf * clipItem.usPerFrame * clipItem.shownSpeed : 0
                        // Dynamic Waveforms follow the clip's volume.
                        gain: panel.clipPrefs.dynamicWaveforms ? Math.pow(10, clipItem.volume / 20) : 1
                        rectified: panel.clipPrefs.rectified
                        logarithmic: panel.clipPrefs.logWaveforms
                        showClipping: panel.clipPrefs.showClipping
                        // On a labeled clip the waveform is a light tint of the label.
                        // Audio Waveforms Use Label Color (the timeline's menu).
                        // High-Contrast Audio Waveforms: Premiere's light grey peaks
                        // (or a paler tint of the label), which read on any clip color.
                        color: panel.clipPrefs.waveformContrast
                               ? (clipItem.selected ? "#ffffff"
                                  : clipItem.shownLabel >= 0 && panel.clipPrefs.waveformLabelColor ? Qt.lighter(clipItem.audioTint, 1.18)
                                  : "#e2e2e2")
                             : clipItem.selected && clipItem.audioLook ? "#d4d4d4"
                             : clipItem.shownLabel >= 0 && panel.clipPrefs.waveformLabelColor ? clipItem.audioTint
                             : clipItem.shownLabel >= 0 ? "#bdbdbd"
                             : clipItem.selected ? Style.waveformSelected : Style.waveform
                    // The lane's channel, in the corner, with a line between the two.
                    Rectangle {
                        visible: clipItem.splitChannels && wave.index === 0
                        anchors.bottom: parent.bottom
                        anchors.bottomMargin: -1
                        x: -wave.x
                        width: clipItem.width
                        height: 1
                        color: Qt.rgba(1, 1, 1, 0.28)
                    }
                    Rectangle {
                        visible: clipItem.splitChannels && panel.clipPrefs.channelLabels
                        transform: panel.unstretch
                        x: clipItem.visLeft - wave.x + 2 / panel.clipStretch // at the clip's visible left edge
                        y: wave.height - height - 2
                        width: 12
                        height: 12
                        radius: 0
                        color: Qt.rgba(0, 0, 0, 0.45)
                        Text {
                            anchors.centerIn: parent
                            text: wave.index === 0 ? "L" : "R"
                            color: "white"
                            font.family: Style.font
                            font.pixelSize: Style.small - 1
                            font.weight: Font.DemiBold
                        }
                    }
                }
                }
                // Keep the header in screen pixels while the clip layer scales.
                // Only the space available for the name changes during zoom.
                Item {
                    id: header
                    visible: clipItem.showHeader
                    x: Math.max(clipItem.visLeft, clipItem.nameHeadCover)
                    width: Math.max(0, Math.min(clipItem.visRight, clipItem.width - clipItem.nameTailCover) - x) * panel.clipStretch
                    height: clipItem.headerHeight
                    transform: panel.unstretch
                Row {
                    x: 5
                    y: 1
                    spacing: 4
                    Item { width: 1; height: 1 }
                    // Out of sync: frames this side has slipped from its linked partner.
                    Rectangle {
                        visible: clipItem.syncOffset !== 0 && panel.clipPrefs.outOfSync
                        anchors.verticalCenter: parent.verticalCenter
                        width: syncText.implicitWidth + 6
                        height: 12
                        radius: 0
                        color: Style.syncBadge
                        Text {
                            id: syncText
                            anchors.centerIn: parent
                            text: (clipItem.syncOffset > 0 ? "+" : "") + clipItem.syncOffset
                            color: "white"
                            font.pixelSize: 9
                            font.bold: true
                            font.features: { "tnum": 1 }
                        }
                    }
                    Text {
                        id: clipName
                        objectName: "clipName"
                        // The audio clip's name sits on a tab of its label colour.
                        leftPadding: clipItem.audioLook ? 5 : 0
                        rightPadding: clipItem.audioLook ? 6 : 0
                        Rectangle {
                            visible: clipItem.audioLook && parent.visible && parent.text !== ""
                            z: -1
                            y: -1
                            width: Math.min(parent.width, parent.implicitWidth)
                            height: parent.height + 1
                            radius: 0
                            color: clipItem.audioTint
                        }
                        text: (panel.clipPrefs.sourceNames ? clipItem.sourceName : clipItem.name)
                              + ((clipItem.kind === "media" || clipItem.kind === "sequence") && clipItem.link !== 0 ? (clipItem.isVideo ? " [V]" : " [A]") : "")
                              + (Math.abs(clipItem.shownSpeed - 1) > 1e-6 || clipItem.reverse
                                 ? " [" + (clipItem.reverse ? "-" : "") + Math.round(clipItem.shownSpeed * 100) + "%]" : "")
                              + (clipItem.ixmlName !== "" ? " · " + clipItem.ixmlName : "")
                        color: clipItem.audioLook ? Style.clipNameOn(clipItem.audioTint) : Style.clipNameOn(clipItem.baseColor)
                        font.pixelSize: Style.body
                        font.weight: Font.Medium
                // Linked clips have their names underlined, as in Premiere.
                font.underline: clipItem.link !== 0
                        // Cut where the room ends, not shortened with dots: letters
                        // came and went at every zoom step, down to an empty tab. The
                        // last bit of room fades it out. Never laid out again.
                        readonly property real room: header.width - 30 - (clipItem.syncOffset !== 0 ? 40 : 0)
                        width: Math.max(0, Math.min(implicitWidth, room))
                        clip: room < implicitWidth
                        opacity: room >= implicitWidth ? 1 : Math.max(0, Math.min(1, (room - 8) / 16))
                        visible: clipItem.isVideo || clipItem.kind !== "media" ? panel.clipPrefs.showNames : panel.clipPrefs.audioNames
                    }
                }

                // The badges at the clip's top right, each behind its Timeline
                // Display Settings toggle: proxy, Audio Studio type, fx.
                Row {
                    id: badges
                    visible: header.width > 26
                    opacity: Math.min(1, (header.width - 26) / 12)
                    // Left of an outgoing transition's box, which is drawn
                    // over the clip's tail and would hide (and take clicks
                    // meant for) the fx badge.
                    x: header.width - width - 5
                    y: 2
                    height: 11
                    spacing: 4
                    // A proxy is attached: Premiere's small "P" tag.
                    Rectangle {
                        objectName: "proxyBadge"
                        visible: panel.clipPrefs.proxyBadges && clipItem.kind === "media"
                                 && header.width > 74
                                 && (proxies.revision, proxies.proxyFile(clipItem.path) !== "")
                        width: 11
                        height: 11
                        radius: 0
                        color: Qt.rgba(1, 1, 1, 0.85)
                        Text {
                            anchors.centerIn: parent
                            text: "P"
                            font.family: Style.font
                            font.pixelSize: 9
                            font.bold: true
                            color: "#1c1c1c"
                        }
                    }
                    // Audio Studio type (Dialogue, Music, SFX, Ambience), just left
                    // of the fx badge, as Premiere marks tagged clips.
                    Icon {
                        objectName: "soundBadge"
                        hostWindow: panel.hostWindow
                        visible: clipItem.soundType !== "" && header.width > 56
                                 && panel.clipPrefs.soundBadges
                        anchors.verticalCenter: parent.verticalCenter
                        size: 13
                        name: ({ dialogue: "soundDialogue", music: "soundMusic", sfx: "soundSfx", ambience: "soundAmbience" })[clipItem.soundType] || ""
                        color: Qt.rgba(1, 1, 1, 0.85)
                    }
                    // The fx badge, as Premiere 25 draws it: a dim "fx" until an
                    // effect is applied, then lit (yellow on video, purple on audio),
                    // outlined while something is keyframed.
                    Rectangle {
                        id: fxBadge
                        objectName: "fxBadge"
                        Component.onCompleted: clipItem.badgeItem = fxBadge
                        visible: panel.clipPrefs.fxBadges
                        width: 15
                        height: 11
                        radius: 0
                // Grey: nothing changed; yellow: Motion, Opacity, Volume or
                // another fixed effect changed; purple: an effect applied;
                // green: both. A red underline: the master clip has effects.
                readonly property int lit: clipItem.fxState & 3
                color: ["transparent", Style.fxBadge[0], Style.fxBadge[1], Style.fxBadge[2]][lit]
                        border.color: clipItem.keyframed ? "white" : "transparent"
                        Text {
                            anchors.centerIn: parent
                            text: "fx"
                            font.pixelSize: 10
                            font.italic: true
                            font.bold: true
                    color: fxBadge.lit ? "#1c1c1c" : Qt.rgba(1, 1, 1, 0.55)
                }
                Rectangle {
                    objectName: "fxMasterLine"
                    visible: (clipItem.fxState & 4) !== 0
                    anchors.top: parent.bottom
                    width: parent.width
                    height: 2
                    color: Style.masterLine
                        }
                    }
                }

                }

        Text {
            objectName: "offlineText"
            transform: Scale { origin.x: offlineLabel.width / 2; xScale: clipItem.offline ? 1 / panel.clipStretch : 1 }
            id: offlineLabel
            visible: clipItem.offline && (clipItem.visRight - clipItem.visLeft) * panel.clipStretch > 60 && clipItem.height > 24
            x: clipItem.visLeft + (clipItem.visRight - clipItem.visLeft - width) / 2
            y: clipItem.headerHeight + (parent.height - clipItem.headerHeight - height) / 2
            text: qsTr("Media Offline")
            color: "white"
            font.family: Style.font
            font.pixelSize: Style.small
            font.bold: true
        }
        // Media ends: a corner triangle where the clip reaches the media's
        // first or last frame, so there's nothing more to trim out to. A
        // square turned 45 degrees on the corner, cut by the body's clip.
        Rectangle {
            transform: panel.unstretch5
            objectName: "mediaStartMark"
            visible: clipItem.atMediaStart && clipItem.width * panel.clipStretch > 16
            x: -5
            y: -5
            width: 10
            height: 10
            rotation: 45
            color: Qt.rgba(1, 1, 1, 0.7)
        }
        Rectangle {
            transform: panel.unstretch5
            objectName: "mediaEndMark"
            visible: clipItem.atMediaEnd && clipItem.width * panel.clipStretch > 16
            x: parent.width - 5
            y: -5
            width: 10
            height: 10
            rotation: 45
            color: Qt.rgba(1, 1, 1, 0.7)
        }
                // Duplicate frame markers: a colored stripe along the bottom where
                // another clip shows the same source frames.
                Repeater {
                    model: panel.clipPrefs.duplicateFrames ? clipItem.duplicates : []
                    Rectangle {
                        required property var modelData
                        x: modelData.from * clipItem.width
                        width: Math.max(2, (modelData.to - modelData.from) * clipItem.width)
                        y: parent.height - 5
                        height: 4
                        color: Style.duplicateColors[modelData.color % 10]
                    }
                }
                // Clip markers, on the media: a small flag at the top.
                Repeater {
                    model: panel.clipPrefs.clipMarkers ? clipItem.clipMarkers : []
                    Item {
                        id: clipMarker
                        objectName: "clipMarkerFlag"
                        transform: panel.unstretch4
                        required property var modelData
                        x: modelData.x * clipItem.width - 4
                        y: 1
                        width: 8
                        height: 10
                        Rectangle { width: 8; height: 6; color: Style.markerColor(clipMarker.modelData.color) }
                        Rectangle { x: 3.5; y: 6; width: 1; height: 4; color: Style.markerColor(clipMarker.modelData.color) }
                        MouseArea {
                            id: clipMarkerMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            acceptedButtons: Qt.LeftButton | Qt.RightButton
                            onClicked: (event) => {
                                if (event.button === Qt.RightButton) {
                                    // Premiere's clip marker menu, made on first use.
                                    clipItem.markerMenuFrame = clipMarker.modelData.frame
                                    clipItem.markerMenuAt = Math.round(clipItem.start + clipMarker.modelData.x * clipItem.length)
                                    clipMarkerMenuLoader.active = true
                                    clipMarkerMenuLoader.item.popup()
                                } else {
                                    program.seek(Math.round(clipItem.start + clipMarker.modelData.x * clipItem.length))
                                }
                            }
                        }
                        Loader {
                            active: clipMarkerMouse.containsMouse
                            sourceComponent: PTip {
                                visible: clipMarkerMouse.containsMouse
                                // Name, time and comment, as Premiere's marker tooltip.
                                text: (clipMarker.modelData.name || qsTr("Clip Marker")) + "  "
                                      + timeline.timecode(Math.round(clipItem.start + clipMarker.modelData.x * clipItem.length))
                                      + (clipMarker.modelData.comment ? "\n" + clipMarker.modelData.comment : "")
                            }
                        }
                    }
                }
                }
            }
        }
    }

    // A through edit at the head: a cut where the media plays straight on,
    // drawn as Premiere's dotted line with a pair of small triangles.
    // Made for clips near the view that have one (a dozen items a clip).
    Loader {
        active: clipItem.contentActive && clipItem.throughEdit && panel.clipPrefs.throughEdits
        objectName: "throughEditMark"
        transform: panel.unstretch1
        x: -1
        z: 6
        sourceComponent: Component {
            Item {
                width: 2
                height: clipItem.height
                Column {
                    y: 2
                    spacing: 2
                    Repeater {
                        model: Math.max(0, Math.floor((clipItem.height - 4) / 4))
                        Rectangle { width: 2; height: 2; color: "white" }
                    }
                }
                Text { x: -5; y: clipItem.height / 2 - 6; text: "◀"; color: "white"; font.pixelSize: 7 }
                Text { x: 2; y: clipItem.height / 2 - 6; text: "▶"; color: "white"; font.pixelSize: 7 }
            }
        }
    }

    MouseArea {
        id: bodyMouse
        property bool badgePress: false
        anchors.fill: parent
        enabled: Ui.tool !== "hand"
        hoverEnabled: true
        preventStealing: true
        // Slip and Slide get drawn cursors (TrimCursors), so the shape is
        // set from a function rather than bound.
        readonly property string cursorTool: Ui.tool
        // The tools' own drawn pointers: blade, pen, magnifier, track select.
        readonly property var drawnCursors: ({ slip: "slip", slide: "slide", razor: "razor", pen: "pen", zoom: "zoomIn",
                                               trackForward: "trackForward", trackBackward: "trackBackward" })
        function applyCursor() {
            const drawn = drawnCursors[cursorTool]
            if (drawn && typeof trimCursors !== "undefined")
                trimCursors.apply(bodyMouse, drawn, false)
            else
                cursorShape = cursorTool === "spectralRepair" ? Qt.CrossCursor : Qt.ArrowCursor
        }
        onCursorToolChanged: applyCursor()
        Component.onCompleted: applyCursor()
        property point pressAt
        property bool dragging: false
        property bool narrowOnRelease: false
        property point penFrom
        acceptedButtons: Qt.LeftButton | Qt.RightButton

        // A clip marker's flag under the pointer: the flags sit in the body,
        // under this area, so their clicks are taken here.
        // The clip marker being dragged (its source frame), or -1.
        property real markerDrag: -1
        property bool markerMoved: false
        function markerAt(x, y) {
            if (y > 12 || !(typeof prefs === "undefined" || prefs.timelineClipMarkers))
                return null
            for (const m of clipItem.clipMarkers)
                if (Math.abs(x - m.x * clipItem.width) <= 5)
                    return m
            return null
        }
        onPressed: (event) => {
            panel.commitZoomLayout()
            panel.dragCancelled = false
            narrowOnRelease = false
            Ui.selectedTransition = null
            // A left click on the fx badge: Show Clip Keyframes for this clip.
            const badge = clipItem.badgeItem
            if (event.button === Qt.LeftButton && badge && badge.visible && Ui.tool === "select") {
                const b = badge.mapFromItem(bodyMouse, event.x, event.y)
                if (b.x >= -2 && b.y >= -2 && b.x <= badge.width + 2 && b.y <= badge.height + 2) {
                    // Opened on release: a menu closes on a release outside it.
                    Ui.activePanel = "timeline"
                    badgePress = true
                    return
                }
            }
            const marker = Ui.tool === "select" ? markerAt(event.x, event.y) : null
            if (marker) {
                const at = Math.round(clipItem.start + marker.x * clipItem.length)
                if (event.button === Qt.RightButton) {
                    clipItem.markerMenuFrame = marker.frame
                    clipItem.markerMenuAt = at
                    clipMarkerMenuLoader.active = true
                    clipMarkerMenuLoader.item.popup()
                } else {
                    program.seek(at)
                    // A drag from here moves the marker.
                    markerDrag = marker.frame
                    markerMoved = false
                    pressAt = mapToItem(clipItem.parent, event.x, event.y)
                }
                return
            }
            if (event.button === Qt.RightButton) {
                Ui.activePanel = "timeline"
                if (!clipItem.selected)
                    timeline.select(clipItem.clipId, false)
                panel.openClipMenu(clipItem.clipId, clipItem.syncOffset)
                return
            }
            Ui.activePanel = "timeline"
            Ui.activeMonitor = "program"
            pressAt = mapToItem(clipItem.parent, event.x, event.y)
            dragging = false
            const shift = (event.modifiers & Qt.ShiftModifier) !== 0
            if (Ui.tool === "razor") {
                panel.razorCut(clipItem.clipId, panel.razorFrame(pressAt.x), event.modifiers)
                return
            }
            // Track Select picks everything forward (or back) of the click,
            // then drags it all, as in Premiere.
            if (Ui.tool === "trackForward" || Ui.tool === "trackBackward") {
                if (Ui.tool === "trackForward")
                    timeline.selectForward(clipItem.start, shift ? -1 : clipItem.track)
                else
                    timeline.selectBackward(clipItem.start + clipItem.length, shift ? -1 : clipItem.track)
                panel.dragIds = timeline.dragGroup(clipItem.clipId)
                panel.dragVideo = clipItem.isVideo
                return
            }
            if (Ui.tool === "zoom") {
                panel.zoomBy((event.modifiers & Qt.AltModifier) ? 1 / 1.6 : 1.6, pressAt.x - panel.viewLeft)
                return
            }
            if (Ui.tool === "pen" || Ui.tool === "spectralRepair") {
                // Pen: a click adds a key; a drag marquees keys. Spectral
                // Repair: a drag marks the area to refill (released below).
                penFrom = Qt.point(event.x, event.y)
                return
            }
            // A click on the clip itself lets go of picked rubber-band keys
            // and edit points.
            if (Ui.selectedKeys.some(k => k.band))
                Ui.selectedKeys = []
            Ui.selectedEdits = []
            // Pin before selection so model sync cannot evict this delegate mid-press.
            panel.dragIds = timeline.dragGroup(clipItem.clipId)
            panel.dragVideo = clipItem.isVideo
            // Alt-click picks one side of a linked or grouped clip, as in Premiere.
            const alt = (event.modifiers & Qt.AltModifier) !== 0
            if (alt)
                timeline.selectSingle(clipItem.clipId, shift)
            else if (!clipItem.selected || shift)
                timeline.select(clipItem.clipId, shift)
            else if (Ui.tool === "select")
                narrowOnRelease = true
            panel.dragIds = timeline.dragGroup(clipItem.clipId)
            panel.dragVideo = clipItem.isVideo
            // Ctrl+Alt held as the drag starts: a rearrange edit.
            panel.dragRearrange = (event.modifiers & Qt.ControlModifier) !== 0 && (event.modifiers & Qt.AltModifier) !== 0
        }
        // The drag again at the same screen point, after the view
        // auto-scrolled under it.
        property int lastModifiers: 0
        function redrag() {
            const q = mapFromItem(null, panel.dragScenePoint.x, panel.dragScenePoint.y)
            move({ x: q.x, y: q.y, modifiers: lastModifiers })
        }
        onPositionChanged: (event) => {
            move(event)
        }
        function move(event) {
            if (!clipItem.parent)
                return
            const p = mapToItem(clipItem.parent, event.x, event.y)
            if (Ui.tool === "razor")
                panel.razorX = panel.razorFrame(p.x) * panel.layoutPpf
            if (!pressed || Ui.tool === "razor" || panel.dragCancelled)
                return
            lastModifiers = event.modifiers
            if (dragging && markerDrag < 0)
                panel.noteDragPointer(bodyMouse, event.x, event.y, redrag)
            if (markerDrag >= 0) {
                if (!markerMoved && Math.abs(p.x - pressAt.x) < 3)
                    return
                if (!markerMoved) {
                    markerMoved = true
                    timeline.beginGesture()
                }
                // An edit only when the frame under the pointer changes.
                const to = Math.round(p.x / panel.layoutPpf)
                const moved = timeline.moveClipMarker(clipItem.clipId, markerDrag, to)
                if (moved >= 0)
                    markerDrag = moved
                panel.hint = timeline.timecode(Math.max(clipItem.start, Math.min(clipItem.start + clipItem.length - 1, to)))
                return
            }
            const dx = p.x - pressAt.x, dy = p.y - pressAt.y
            if (!dragging && Math.abs(dx) * panel.clipStretch < 4 && Math.abs(dy) < 4)
                return
            dragging = true
            if (Ui.tool === "spectralRepair") {
                // The area stays inside the spectrogram.
                const spectro = bodyContent.item ? bodyContent.item.spectrogram : null
                if (!spectro || !spectro.visible || clipItem.isVideo)
                    return
                const top = spectro.mapToItem(bodyMouse, 0, 0).y, bottom = top + spectro.height
                const y0 = Math.max(top, Math.min(bottom, penFrom.y)), y1 = Math.max(top, Math.min(bottom, event.y))
                penMarquee.visible = true
                penMarquee.x = Math.max(0, Math.min(penFrom.x, event.x))
                penMarquee.width = Math.min(width, Math.max(penFrom.x, event.x)) - penMarquee.x
                penMarquee.y = Math.min(y0, y1)
                penMarquee.height = Math.abs(y1 - y0)
                return
            }
            if (Ui.tool === "pen") {
                penMarquee.visible = true
                penMarquee.x = Math.min(penFrom.x, event.x)
                penMarquee.y = Math.min(penFrom.y, event.y)
                penMarquee.width = Math.abs(event.x - penFrom.x)
                penMarquee.height = Math.abs(event.y - penFrom.y)
                return
            }
            if (Ui.tool === "slide") {
                panel.dragMode = "slide"
                const bounds = panel.cutPreview
                const f = bounds.edges ? Math.max(bounds.min, Math.min(bounds.max, Math.round(dx / panel.layoutPpf))) : 0
                panel.dragFrames = f
                Ui.slipPreview = { clipId: clipItem.clipId, frames: f, slide: true }
                panel.showHint(qsTr("Slide %1").arg(panel.signedTimecode(f)), clipItem, event.x, event.y)
                return
            }
            if (Ui.tool === "slip") {
                // A clip that already uses all of its media has nothing to slip.
                if (clipItem.sourceFrames > 0 && clipItem.sourceFrames - clipItem.length <= 0) {
                    panel.showHint(qsTr("Can't slip: the clip already uses all of its media. Trim it first."), clipItem, event.x, event.y)
                    return
                }
                const f = Math.max(-clipItem.inPoint, Math.min(clipItem.sourceFrames - clipItem.inPoint - clipItem.length, -Math.round(dx / panel.layoutPpf)))
                panel.dragMode = "slip"
                panel.dragFrames = f
                Ui.slipPreview = { clipId: clipItem.clipId, frames: f, slide: false }
                panel.showHint(qsTr("Slip %1 · In %2").arg(panel.signedTimecode(f)).arg(timeline.timecode(clipItem.inPoint + f)), clipItem, event.x, event.y)
                return
            }
            if (Ui.tool !== "select" && Ui.tool !== "trackForward" && Ui.tool !== "trackBackward")
                return
            const shifted = (event.modifiers & Qt.ShiftModifier) !== 0
            const upDown = shifted && Math.abs(dy) > Math.abs(dx) * panel.clipStretch
            let f = Math.max(-clipItem.start, Math.round(dx / panel.layoutPpf))
            panel.snapLineFrame = -1
            // A track change should not slide a nest a few frames sideways.
            if (upDown || (Math.abs(dx) * panel.clipStretch < 4 && Math.abs(dy) >= 4)) {
                f = 0
            } else if (Ui.snapping) {
                const hit = timeline.snapMove(clipItem.start + f, clipItem.length,
                                              Math.max(1, Math.round(10 / panel.ppf)), panel.dragIds, program.position)
                f = hit[0] - clipItem.start
                panel.snapLineFrame = hit[1]
            }
            panel.dragMode = "move"
            panel.dragFrames = f
            // Premiere's modifiers while dragging: Alt duplicates, Ctrl
            // inserts; Ctrl+Alt from the start rearranges (extract, then
            // insert: dropped past a neighbor, the two swap).
            panel.dragCopy = !panel.dragRearrange && (event.modifiers & Qt.AltModifier) !== 0
            panel.dragInsert = panel.dragRearrange || (event.modifiers & Qt.ControlModifier) !== 0
            const pinned = shifted && !upDown
            // Rows can differ in height, so find the row under the clip's middle.
            panel.dragRows = pinned ? 0 : panel.rowAt(panel.rowY(clipItem.row) + panel.heightOf(clipItem.row) / 2 + dy) - clipItem.row
            // Past the top video track (or the bottom audio one): a new track.
            if (!pinned && !panel.dragInsert && !panel.dragCopy)
                panel.followDragEdge(p.y)
            const zone = pinned || panel.dragInsert || panel.dragCopy ? 0 : panel.newTrackZone(p.y)
            panel.dragZone = zone === (clipItem.isVideo ? 1 : 2) ? zone : 0
            Ui.statusHint = panel.dragRearrange ? qsTr("Rearrange: extract the clip and insert it here; drop past a neighbor to swap them.")
                          : panel.dragCopy && panel.dragInsert ? qsTr("Duplicate and insert clip. Use Shift to pin to a track.")
                          : panel.dragCopy ? qsTr("Duplicate clip. Use Shift to pin to a track.")
                          : panel.dragInsert ? qsTr("Insert clip, shifting clips after it. Use Shift to pin to a track, Alt to duplicate.")
                          : qsTr("Use Shift, Alt, and Ctrl for other options.")
            panel.showHint(panel.signedTimecode(f), clipItem, event.x, event.y)
        }
        onReleased: (event) => {
            if (badgePress) {
                badgePress = false
                panel.openBandMenu(clipItem.clipId, clipItem.badgeItem)
                return
            }
            if (event.button === Qt.RightButton)
                return
            if (panel.dragCancelled) { // Escape cancelled this drag
                panel.dragCancelled = false
                penMarquee.visible = false
                dragging = false
                narrowOnRelease = false
                return
            }
            if (markerDrag >= 0) {
                if (markerMoved)
                    timeline.endGesture()
                markerDrag = -1
                markerMoved = false
                panel.hint = ""
                return
            }
            if (Ui.tool === "spectralRepair") {
                const shown = penMarquee.visible && penMarquee.width > 2 && penMarquee.height > 2
                penMarquee.visible = false
                if (clipItem.isVideo)
                    return
                const spectro = bodyContent.item ? bodyContent.item.spectrogram : null
                if (!spectro || !spectro.visible) {
                    Ui.toast(qsTr("Spectral Repair works on the spectrogram: set the audio view to Spectrogram or Multi-view."))
                    return
                }
                if (!shown)
                    return
                const r = mapToItem(spectro, penMarquee.x, penMarquee.y)
                const secOf = x => x / panel.layoutPpf * clipItem.usPerFrame / 1e6
                const options = { fromSec: secOf(penMarquee.x), toSec: secOf(penMarquee.x + penMarquee.width),
                                  lowHz: spectro.hzAt(r.y + penMarquee.height), highHz: spectro.hzAt(r.y) }
                const base = typeof project !== "undefined" && project.path !== "" ? project.path.substring(0, project.path.lastIndexOf("/"))
                           : typeof prefs !== "undefined" ? prefs.cacheDirectory : ""
                if (!clipOps.processAudioLater([clipItem.clipId], "spectralRepair", options, base + "/Processed Audio", qsTr("Spectral Repair")))
                    Ui.toast(qsTr("Wait for %1 to finish.").arg(clipOps.task))
                return
            }
            if (Ui.tool === "pen") {
                if (dragging) {
                    // The Pen's marquee picks the rubber-band keys inside it
                    // (Shift adds to what's picked).
                    const r = mapToItem(rubber, penMarquee.x, penMarquee.y)
                    const picked = rubber.keys.filter(k => {
                        const kx = k.x * rubber.width, ky = (1 - k.y) * rubber.height
                        return kx >= r.x && kx <= r.x + penMarquee.width && ky >= r.y && ky <= r.y + penMarquee.height
                    }).map(k => rubber.entry(k))
                    const keep = (event.modifiers & Qt.ShiftModifier) ? Ui.selectedKeys.filter(k => k.band) : []
                    Ui.selectedKeys = keep.concat(picked)
                } else {
                    panel.addBandKey(clipItem, pressAt.x, event.y)
                }
                penMarquee.visible = false
                dragging = false
                return
            }
            if (dragging) {
                const mode = panel.dragMode, ids = panel.dragIds, frames = panel.dragFrames, rows = panel.dragRows
                const copy = panel.dragCopy, insert = panel.dragInsert, zone = panel.dragZone, rearrange = panel.dragRearrange
                panel.resetDrag()
                if (mode === "move" && rearrange)
                    timeline.rearrangeClips(ids, frames, rows)
                else if (mode === "move" && zone > 0)
                    panel.moveToNewTrack(ids, frames, clipItem.row, clipItem.isVideo)
                else if (mode === "move" && insert)
                    timeline.insertMoveClips(ids, frames, rows, copy)
                else if (mode === "move" && copy && (frames !== 0 || rows !== 0))
                    timeline.duplicateClips(ids, frames, rows)
                else if (mode === "move" && (frames !== 0 || rows !== 0))
                    timeline.moveClips(ids, frames, rows, true)
                else if (mode === "slip" && frames !== 0)
                    timeline.slipClips(ids, frames)
                else if (mode === "slide" && frames !== 0)
                    timeline.slideClip(clipItem.clipId, frames)
            } else {
                panel.resetDrag()
                if (narrowOnRelease && Ui.tool === "select" && !(event.modifiers & (Qt.ShiftModifier | Qt.AltModifier)))
                    timeline.select(clipItem.clipId, false)
            }
            narrowOnRelease = false
            dragging = false
        }
        onCanceled: {
            panel.resetDrag()
            narrowOnRelease = false
            dragging = false
            // A clip-marker drag that loses its grab still closes its
            // gesture, or every later edit would merge into it.
            if (markerDrag >= 0 && markerMoved)
                timeline.endGesture()
            markerDrag = -1
            markerMoved = false
            penMarquee.visible = false
            badgePress = false
            panel.hint = ""
        }
        onExited: {
            if (Ui.tool === "razor")
                panel.razorX = -1
            if (!pressed)
                Ui.statusHint = ""
        }
        onEntered: if (Ui.tool === "select") Ui.statusHint = qsTr("Click to select, or drag to move clip. Use Shift, Alt, and Ctrl for other options.")
        onDoubleClicked: (mouse) => {
            // A clip marker's flag: its Marker dialog.
            const marker = Ui.tool === "select" ? markerAt(mouse.x, mouse.y) : null
            if (marker) {
                Ui.clipMarkerEditRequested(clipItem.clipId, marker.frame)
                return
            }
            if (clipItem.kind === "leader") {
                Ui.leaderEditRequested(clipItem.clipId)
                return
            }
            // A nest opens in the timeline; with Ctrl, in the Source monitor.
            if (clipItem.kind === "sequence" && !(mouse.modifiers & Qt.ControlModifier)) {
                win.openNested(clipItem.clipId)
                return
            }
            win.openClipInSource(clipItem.clipId)
        }
    }

    // Hovering a clip: its name, start, end and duration, as Premiere's
    // tooltip has them; audio adds its loudness, measured once in the
    // background (clipOps.clipLoudness) and cached.
    property int loudnessRevision: 0
    Connections {
        target: bodyMouse.containsMouse && !clipItem.isVideo ? clipOps : null
        function onLoudnessMeasured() { ++clipItem.loudnessRevision }
    }
    function tipText() {
        let text = clipItem.name + "\n" + qsTr("Start: %1").arg(timeline.timecode(clipItem.start))
                 + "\n" + qsTr("End: %1").arg(timeline.timecode(clipItem.start + clipItem.length))
                 + "\n" + qsTr("Duration: %1").arg(timeline.timecode(clipItem.length))
        if (!clipItem.isVideo) {
            clipItem.loudnessRevision
            const l = clipOps.clipLoudness(clipItem.clipId)
            text += "\n" + (l.lufs === undefined ? qsTr("Loudness: measuring…")
                    : l.lufs <= -119 ? qsTr("Loudness: silent")
                    : qsTr("Loudness: %1 LUFS, peak %2 dBTP").arg(l.lufs.toFixed(1)).arg(l.truePeakDb.toFixed(1)))
        }
        return text
    }
    // Made on hover, not with every clip.
    Loader {
        active: bodyMouse.containsMouse
        sourceComponent: PTip {
            objectName: "clipTip"
            atPointer: true
            // Closed while the clips move under the pointer: it slid along
            // with its clip. Back beside the pointer once they rest.
            visible: bodyMouse.containsMouse && !bodyMouse.pressed && !bodyMouse.dragging && Ui.tool === "select" && !panel.viewMoving
            // Sound is measured while it shows: room for the numbers from
            // the start, so it doesn't grow under the eye.
            roomFor: clipItem.isVideo ? "" : qsTr("Loudness: %1 LUFS, peak %2 dBTP").arg("-00.0").arg("-00.0")
            text: visible ? clipItem.tipText() : ""
        }
    }

    // Rubber band: opacity for video, volume for audio. Drag the line to set
    // the level; Ctrl-click (or the Pen tool) adds a keyframe; keys drag in
    // time and value.
    Item {
        id: rubber
        x: 0
        y: 14
        width: parent.width
        height: parent.height - 16
        // Show Video/Audio Keyframes, or a tall track; the header's keyframe
        // button can hide them or show the track's own instead.
        visible: ((clipItem.isVideo ? panel.clipPrefs.bands : panel.clipPrefs.audioBands) || clipItem.height >= 60
                  || clipItem.trackInfo.keyframes === "timeRemap")
                 && clipItem.height >= 26 && clipItem.showsContent && clipItem.kind !== "adjustment"
                 && clipItem.trackInfo.keyframes !== "none" && clipItem.trackInfo.keyframes !== "track" && clipItem.trackInfo.keyframes !== "trackPan"
        z: 5
        readonly property var keys: clipItem.band && clipItem.band.keys ? clipItem.band.keys : []
        // The dots, once made, stay while the clip holds its content: a
        // clip leaving the view and coming back (a scroll, a zoom, a
        // panel's edge dragged) made every dot again, two icons and a
        // mouse area each.
        property bool dotsMade: false
        Component.onCompleted: if (visible) dotsMade = true
        Connections {
            target: clipItem
            function onContentActiveChanged() { if (!clipItem.contentActive) rubber.dotsMade = false }
        }
        // What a dot reads while the list it stood for is shorter.
        readonly property var noKey: ({ x: 0, y: 0, frame: 0, time: 0, interpolation: 0 })
        // The key right-clicked, and its menu (one per clip, on first use).
        property var menuKey: null
        Loader {
            id: bandKeyMenuLoader
            active: false
            sourceComponent: PMenu {
                id: bandKeyMenu
                objectName: "bandKeyMenu"
                // The picked band keys of this clip (the clicked one among them).
                readonly property var targets: Ui.selectedKeys.filter(k => k.band && k.clipId === clipItem.clipId)
                function set(kind) {
                    timeline.beginGesture()
                    for (const k of targets)
                        timeline.setKeyInterpolation(clipItem.clipId, clipItem.band.effect, clipItem.band.key, k.frame, kind)
                    timeline.endGesture()
                }
                readonly property int current: rubber.menuKey ? rubber.menuKey.interpolation : -1
                PMenuItem { text: qsTr("Linear"); checkable: true; checked: bandKeyMenu.current === 0; onTriggered: bandKeyMenu.set(0) }
                PMenuItem { text: qsTr("Bezier"); checkable: true; checked: bandKeyMenu.current === 2; onTriggered: bandKeyMenu.set(2) }
                PMenuItem { text: qsTr("Auto Bezier"); checkable: true; checked: bandKeyMenu.current === 5; onTriggered: bandKeyMenu.set(5) }
                PMenuItem { text: qsTr("Continuous Bezier"); checkable: true; checked: bandKeyMenu.current === 6; onTriggered: bandKeyMenu.set(6) }
                PMenuItem { text: qsTr("Hold"); checkable: true; checked: bandKeyMenu.current === 1; onTriggered: bandKeyMenu.set(1) }
                PMenuSeparator {}
                PMenuItem { text: qsTr("Ease In"); checkable: true; checked: bandKeyMenu.current === 3; onTriggered: bandKeyMenu.set(3) }
                PMenuItem { text: qsTr("Ease Out"); checkable: true; checked: bandKeyMenu.current === 4; onTriggered: bandKeyMenu.set(4) }
                PMenuSeparator {}
                PMenuItem {
                    objectName: "bandKeyDelete"
                    text: qsTr("Delete")
                    onTriggered: timeline.deleteKeys(clipItem.clipId, bandKeyMenu.targets.map(k => ({ index: clipItem.band.effect, key: clipItem.band.key, frame: k.frame })))
                }
            }
        }
        readonly property real level: clipItem.band?.level ?? 1
        // How far between two keys the value has come at t (0..1), by their
        // interpolation, as the picture moves: Hold stays, Linear goes
        // straight, the Beziers and eases curve out of (and into) a key.
        function shapeAt(a, b, t) {
            if (a.interpolation === 1)
                return 0
            const outCurved = a.interpolation >= 2, inCurved = b.interpolation >= 2
            if (!outCurved && !inCurved)
                return t
            if (outCurved && inCurved)
                return t * t * (3 - 2 * t)
            return outCurved ? 1 - (1 - t) * (1 - t) : t * t
        }
        // The line as the value moves, sampled in C++ from the keys' own
        // interpolation and handles (timeline.bandCurve): {ys, keys}. Only
        // for keyed clips that show their band, refreshed with the drawing;
        // about one sample every 3 pixels.
        property var curve: null
        function lineAt(fx) {
            if (keys.length === 0)
                return level
            if (curve && curve.ys && curve.ys.length > 1) {
                const ys = curve.ys
                const f = Math.max(0, Math.min(1, fx)) * (ys.length - 1)
                const i = Math.min(ys.length - 2, Math.floor(f))
                return ys[i] + (ys[i + 1] - ys[i]) * (f - i)
            }
            if (fx <= keys[0].x)
                return keys[0].y
            for (let i = 0; i + 1 < keys.length; ++i)
                if (fx <= keys[i + 1].x) {
                    const t = (fx - keys[i].x) / Math.max(1e-6, keys[i + 1].x - keys[i].x)
                    return keys[i].y + (keys[i + 1].y - keys[i].y) * shapeAt(keys[i], keys[i + 1], t)
                }
            return keys[keys.length - 1].y
        }
        // Once per change, however many of keys, level and size moved with it.
        // A clip without keys draws a flat rectangle: nothing to redo when
        // it is resized, so a zoom step doesn't queue a redraw per clip.
        function repaint() {
            if (keys.length > 0 || curve !== null)
                Qt.callLater(redraw)
        }
        function redraw() {
            // Deferred: a clip item made asynchronously can be destroyed
            // (a zoom ran past it) before this runs, its context gone.
            if (typeof timeline === "undefined")
                return
            curve = keys.length > 0 && visible && clipItem.band
                    ? timeline.bandCurve(clipItem.clipId, Math.max(8, Math.min(1024, Math.round(width / 3)))) : null
            if (lineLoader.item)
                lineLoader.item.requestPaint()
        }
        onVisibleChanged: if (visible) { dotsMade = true; repaint() }
        // A band position as the value it stands for.
        function label(v) {
            const kind = clipItem.band ? clipItem.band.kind : ""
            if (kind === "speed")
                return Math.round(Math.pow(10, Math.max(0, Math.min(1, v)) * 3)) + "%"
            return clipItem.isVideo ? Math.round(v * 100) + "%" : (v * 75 - 60).toFixed(1) + " dB"
        }
        // A key as Ui.selectedKeys holds it.
        function entry(k) { return { clipId: clipItem.clipId, index: clipItem.band.effect, key: clipItem.band.key, frame: k.frame, band: true } }
        function picked(k) { return Ui.isKeySelected(clipItem.clipId, clipItem.band.effect, clipItem.band.key, k.frame) }
        // Picked keys being dragged together: shown moved until the release
        // makes it so (an edit mid-drag would rebuild the dots under the mouse).
        property bool grouping: false
        property real groupShift: 0  // frames
        property real groupDy: 0     // band units
        onKeysChanged: repaint()
        onLevelChanged: repaint()
        // While a zoom runs the line keeps its bitmap, stretched to the new
        // width, and is drawn again once the zoom rests: redrawing every
        // keyed clip's line on each zoom step was a fifth of the step.
        onWidthChanged: if (!panel.zooming) repaint()
        onHeightChanged: repaint()
        Connections {
            target: panel
            enabled: lineLoader.active
            function onZoomingChanged() { if (!panel.zooming) rubber.repaint() }
        }

        // Without keyframes the line is flat: a plain rectangle, which costs
        // nothing to move or stretch. A Canvas (a bitmap to reallocate and
        // repaint on every zoom step) only for clips that have keys.
        Rectangle {
            visible: rubber.keys.length === 0
            width: parent.width
            height: 1
            y: Math.round((1 - rubber.level) * parent.height)
            color: clipItem.isVideo ? Style.rubberBandVideo : Style.rubberBandAudio
        }
        Loader {
            id: lineLoader
            anchors.fill: parent
            active: rubber.visible && rubber.keys.length > 0
            sourceComponent: Component {
            Item {
            id: lineBox
            // The width the line was drawn at; the canvas is stretched from
            // it to the clip's width until a zoom rests.
            property real paintWidth: 0
            onWidthChanged: if (!panel.zooming || paintWidth <= 0) paintWidth = width
            Connections {
                target: panel
                function onZoomingChanged() { if (!panel.zooming) lineBox.paintWidth = lineBox.width }
            }
            function requestPaint() { line.requestPaint() }
            Canvas {
            id: line
            width: lineBox.paintWidth
            height: lineBox.height
            transform: Scale { xScale: line.width > 0 ? lineBox.width / line.width : 1 }
            Component.onCompleted: requestPaint()
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                // White over the clip, as Premiere draws its rubber bands.
                ctx.strokeStyle = clipItem.isVideo ? Style.rubberBandVideo : Style.rubberBandAudioLine
                ctx.lineWidth = 1
                ctx.beginPath()
                const k = rubber.keys
                const ys = rubber.curve && rubber.curve.ys ? rubber.curve.ys : null
                if (k.length > 0 && ys && ys.length > 1) {
                    ctx.moveTo(0, (1 - ys[0]) * height)
                    for (let i = 1; i < ys.length; ++i)
                        ctx.lineTo(i / (ys.length - 1) * width, (1 - ys[i]) * height)
                } else if (k.length === 0) {
                    const y = Math.round((1 - rubber.level) * height) + 0.5
                    ctx.moveTo(0, y)
                    ctx.lineTo(width, y)
                } else {
                    ctx.moveTo(0, (1 - k[0].y) * height)
                    ctx.lineTo(k[0].x * width, (1 - k[0].y) * height)
                    for (let i = 0; i + 1 < k.length; ++i) {
                        const a = k[i], b = k[i + 1]
                        if (a.interpolation === 1) {
                            // Hold: flat, then a step at the next key.
                            ctx.lineTo(b.x * width, (1 - a.y) * height)
                            ctx.lineTo(b.x * width, (1 - b.y) * height)
                            continue
                        }
                        const steps = a.interpolation === 0 && b.interpolation === 0 ? 1 : Math.max(2, Math.min(24, Math.round((b.x - a.x) * width / 6)))
                        for (let j = 1; j <= steps; ++j) {
                            const t = j / steps
                            ctx.lineTo((a.x + (b.x - a.x) * t) * width, (1 - (a.y + (b.y - a.y) * rubber.shapeAt(a, b, t))) * height)
                        }
                    }
                    ctx.lineTo(width, (1 - k[k.length - 1].y) * height)
                }
                // A soft dark edge under the line, so it reads over a bright
                // waveform as it does over the clip's colour.
                ctx.lineJoin = "round"
                ctx.lineWidth = 3
                ctx.strokeStyle = "rgba(0, 0, 0, 0.28)"
                ctx.stroke()
                ctx.lineWidth = 1.25
                ctx.strokeStyle = clipItem.isVideo ? Style.rubberBandVideo : Style.rubberBandAudioLine
                ctx.stroke()
            }
            }
            }
            }
        }
        // Whether the pointer is on the line, from a passive hover handler:
        // a hover-enabled mouse area over the whole clip kept the trim
        // edges, edit points and the clip body under it from seeing the
        // pointer, which broke them once the lines show by default.
        HoverHandler {
            id: bandHover
            // Off the line it sets no cursor, so the tool's cursor from the
            // clip body shows through.
            cursorShape: bandMouse.onLine ? (Ui.tool === "pen" || (point.modifiers & Qt.ControlModifier) ? Qt.CrossCursor : Qt.SizeVerCursor) : undefined
            onPointChanged: bandMouse.onLine = hovered && (Ui.tool === "select" || Ui.tool === "pen")
                                               && point.position.x > bandMouse.edgeZone && point.position.x < rubber.width - bandMouse.edgeZone
                                               && Math.abs(point.position.y - (1 - rubber.lineAt(point.position.x / rubber.width)) * rubber.height) < 4
            onHoveredChanged: if (!hovered) bandMouse.onLine = false
        }
        // On the line, its value under the pointer ("Volume: -3.0 dB"), as
        // Premiere's tooltip; made only while there.
        Loader {
            active: bandMouse.onLine && !bandMouse.pressed
            sourceComponent: PTip {
                objectName: "bandTip"
                visible: true
                delay: 300
                readonly property string what: clipItem.band && clipItem.band.kind === "speed" ? qsTr("Speed")
                                               : clipItem.isVideo ? qsTr("Opacity") : qsTr("Volume")
                text: what + ": " + rubber.label(rubber.lineAt(bandHover.point.position.x / Math.max(1, rubber.width)))
            }
        }
        MouseArea {
            id: bandMouse
            anchors.fill: parent
            preventStealing: true
            property bool onLine: false
            property real startY
            property real startLevel
            // The trim edges win near the clip's ends, as in Premiere: an
            // audio clip's 0 dB line runs through the middle of its edges.
            readonly property real edgeZone: Math.min(8, width / 4)
            function near(event) {
                return event.x > edgeZone && event.x < width - edgeZone
                       && Math.abs(event.y - (1 - rubber.lineAt(event.x / width)) * height) < 4
            }
            // With keys: the segment pressed, its keys either side (one past
            // the first or last key) moved up or down together, as Premiere.
            property var segment: []
            onPositionChanged: (event) => {
                if (!pressed)
                    return
                if (rubber.keys.length > 0) {
                    if (segment.length === 0)
                        return
                    const dy = -(event.y - startY) / height
                    timeline.shiftBandKeys(clipItem.clipId, segment.map(k => k.time), segment.map(k => k.y), dy)
                    panel.showHint(rubber.label(Math.max(0, Math.min(1, segment[0].y + dy))), rubber, event.x, event.y)
                    return
                }
                const value = Math.max(0, Math.min(1, startLevel - (event.y - startY) / height))
                timeline.setBand(clipItem.clipId, value, panel.frameAt(clipItem.x + event.x), false)
                const shown = rubber.label(value)
                panel.showHint(shown, rubber, event.x, event.y)
            }
            onPressed: (event) => {
                if (!((Ui.tool === "select" || Ui.tool === "pen") && near(event))) {
                    event.accepted = false
                    return
                }
                Ui.activePanel = "timeline"
                const frame = panel.frameAt(clipItem.x + event.x)
                if (Ui.tool === "pen" || (event.modifiers & Qt.ControlModifier)) {
                    timeline.setBand(clipItem.clipId, rubber.lineAt(event.x / width), frame, true)
                    return
                }
                startY = event.y
                startLevel = rubber.level
                segment = []
                if (rubber.keys.length > 0) {
                    const fx = event.x / width
                    const keys = rubber.keys.slice().sort((a, b) => a.x - b.x)
                    const after = keys.findIndex(k => k.x > fx)
                    let seg = after < 0 ? [keys[keys.length - 1]] : after === 0 ? [keys[0]] : [keys[after - 1], keys[after]]
                    // A Speed line: a ramp between halves stays put; a flat
                    // stretch is its left key's speed, and the next key's too
                    // when that is a left half (holding it).
                    if (after > 0 && keys[after - 1].half)
                        seg = keys[after - 1].half === "left" ? []
                            : keys[after].half === "left" ? seg : [keys[after - 1]]
                    segment = seg.map(k => ({ time: k.time, y: k.y }))
                    if (segment.length > 0)
                        timeline.beginGesture()
                }
            }
            onReleased: {
                panel.hint = ""
                if (segment.length > 0) {
                    segment = []
                    timeline.endGesture()
                }
            }
            onCanceled: if (segment.length > 0) { segment = []; timeline.endGesture() }
        }
        // Bezier handles on the picked Bezier keys, as Premiere shows them on
        // the timeline: drag one to bend the curve, Ctrl to move that side
        // alone. Keyed by count, so an edit mid-drag keeps the handle under
        // the pointer (a new list would rebuild it).
        readonly property var handleKeys: {
            if (!curve || !curve.keys || grouping || !Ui.selectedKeys.some(k => k.band && k.clipId === clipItem.clipId))
                return []
            return curve.keys.filter(k => k.handles && picked(k))
        }
        Repeater {
            model: rubber.handleKeys.length * 2
            Item {
                id: handle
                objectName: "bandHandle"
                required property int index
                readonly property var key: rubber.handleKeys[Math.floor(index / 2)] || null
                readonly property bool outSide: index % 2 === 1
                readonly property bool shown: !!key && (outSide ? key.outX !== undefined : key.inX !== undefined)
                visible: shown
                readonly property real kx: key ? key.x * rubber.width : 0
                readonly property real ky: key ? (1 - key.y) * rubber.height : 0
                readonly property real hx: shown ? (outSide ? key.outX : key.inX) * rubber.width : kx
                readonly property real hy: shown ? (1 - Math.max(-0.5, Math.min(1.5, outSide ? key.outY : key.inY))) * rubber.height : ky
                z: 2
                // The arm, key to handle.
                Rectangle {
                    x: handle.kx
                    y: handle.ky
                    width: Math.hypot(handle.hx - handle.kx, handle.hy - handle.ky)
                    height: 1
                    transformOrigin: Item.TopLeft
                    rotation: Math.atan2(handle.hy - handle.ky, handle.hx - handle.kx) * 180 / Math.PI
                    color: Style.accent
                    antialiasing: true
                }
                Rectangle {
                    transform: panel.unstretch3
                    objectName: "bandHandleDot"
                    x: handle.hx - 3.5
                    y: handle.hy - 3.5
                    width: 7
                    height: 7
                    radius: 0
                    color: handleMouse.pressed ? "white" : Style.accent
                    border.color: "#202020"
                    MouseArea {
                        id: handleMouse
                        anchors.fill: parent
                        anchors.margins: -3
                        cursorShape: Qt.SizeAllCursor
                        MoveCursor {}
                        preventStealing: true
                        property real keyFrame
                        onPressed: {
                            Ui.activePanel = "timeline"
                            keyFrame = handle.key.frame
                            timeline.beginGesture()
                        }
                        onPositionChanged: (event) => {
                            if (!pressed)
                                return
                            const p = mapToItem(rubber, event.x, event.y)
                            const frame = clipItem.start + p.x / Math.max(1, rubber.width) * clipItem.length
                            timeline.setBandHandle(clipItem.clipId, keyFrame, handle.outSide, frame, 1 - p.y / Math.max(1, rubber.height),
                                                   (event.modifiers & Qt.ControlModifier) !== 0)
                            panel.showHint(rubber.label(1 - p.y / Math.max(1, rubber.height)), rubber, p.x, p.y)
                        }
                        onReleased: { panel.hint = ""; timeline.endGesture() }
                        onCanceled: { panel.hint = ""; timeline.endGesture() }
                    }
                }
            }
        }
        // Keyed by count, read by index: a slot taken by another clip with
        // as many keys (a zoom or scroll rebinds hundreds), or an edit that
        // hands keyed clips new key lists (a ripple shifts hundreds), keeps
        // its dots and moves them; keyed on the list it made every dot again,
        // two icons and a mouse area each. None while the band is hidden.
        Repeater {
            model: rubber.visible || (rubber.dotsMade && clipItem.contentActive) ? rubber.keys.length : 0
            Rectangle {
                id: dot
                transform: panel.unstretch3
                objectName: "bandKey"
                required property int index
                readonly property var modelData: rubber.keys[index] || rubber.noKey
                readonly property bool shifted: rubber.grouping && picked
                x: (modelData.x + (shifted ? rubber.groupShift / Math.max(1, clipItem.length) : 0)) * rubber.width - 3.5
                y: (1 - Math.max(0, Math.min(1, modelData.y + (shifted ? rubber.groupDy : 0)))) * rubber.height - 3.5
                width: 7
                height: 7
                readonly property bool picked: rubber.picked(modelData)
                // Effect Controls' glyphs, smaller: a diamond for Linear, an
                // hourglass for Bezier and the eases, a circle for Auto Bezier,
                // a half diamond and block for Hold. Blue when picked.
                readonly property string shape: modelData.half === "left" ? "kfSpeedLeft"
                                              : modelData.half === "right" ? "kfSpeedRight"
                                              : modelData.half === "whole" ? "kfLinear"
                                              : ["kfLinear", "kfHold", "kfBezier", "kfBezier", "kfBezier", "kfAuto", "kfBezier"][modelData.interpolation] || "kfLinear"
                color: "transparent"
                Icon {
                    anchors.centerIn: parent
                    hostWindow: panel.hostWindow
                    name: dot.shape + "Edge"
                    size: dotHover.hovered || dotMouse.pressed ? 13 : 11
                    color: "#161616"
                }
                Icon {
                    anchors.centerIn: parent
                    hostWindow: panel.hostWindow
                    name: dot.shape
                    size: dotHover.hovered || dotMouse.pressed ? 13 : 11
                    color: dotMouse.pressed || dot.picked ? Style.accent : dotHover.hovered ? "#ffffff" : Style.keyDot
                }
                HoverHandler { id: dotHover }
                MouseArea {
                    id: dotMouse
                    anchors.fill: parent
                    anchors.margins: -3
                    cursorShape: Qt.SizeAllCursor
                    MoveCursor {}
                    preventStealing: true
                    property real fromFrame
                    property point press
                    property real startX
                    property real startY
                    // Picked keys moving together: where each started, where each is.
                    property var group: []
                    // A Speed key's half dragged (A13): previewed as a move,
                    // applied once on release.
                    property bool speedDrag: false
                    property bool speedWhole: false
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    onPressed: (event) => {
                        Ui.activePanel = "timeline"
                        // Right-click: Premiere's keyframe menu (interpolation,
                        // delete), on every picked key, made on first use.
                        if (event.button === Qt.RightButton) {
                            if (!dot.picked)
                                Ui.selectedKeys = [rubber.entry(dot.modelData)]
                            rubber.menuKey = dot.modelData
                            bandKeyMenuLoader.active = true
                            bandKeyMenuLoader.item.popup()
                            return
                        }
                        // Shift-click adds the key to the picked ones, or takes it out.
                        if (event.modifiers & Qt.ShiftModifier) {
                            const e = rubber.entry(dot.modelData)
                            Ui.selectedKeys = dot.picked ? Ui.selectedKeys.filter(k => !(k.band && k.clipId === e.clipId && Math.abs(k.frame - e.frame) < 0.5))
                                                         : Ui.selectedKeys.filter(k => k.band).concat([e])
                            group = []
                            return
                        }
                        // Speed keys: a drag pulls the halves apart or moves
                        // one, Alt-drag moves the keyframe, both halves.
                        if (dot.modelData.half && !(event.modifiers & Qt.ControlModifier)) {
                            speedWhole = (event.modifiers & Qt.AltModifier) !== 0
                            const partner = dot.modelData.half === "left" ? rubber.keys[dot.index + 1]
                                          : dot.modelData.half === "right" ? rubber.keys[dot.index - 1] : null
                            Ui.selectedKeys = [rubber.entry(dot.modelData)].concat(speedWhole && partner ? [rubber.entry(partner)] : [])
                            speedDrag = true
                            group = []
                            press = mapToItem(rubber, event.x, event.y)
                            return
                        }
                        if (!dot.picked)
                            Ui.selectedKeys = [rubber.entry(dot.modelData)]
                        group = rubber.keys.filter(k => rubber.picked(k)).map(k => ({ from: Math.round(k.frame), now: Math.round(k.frame), y: k.y }))
                        // Ctrl-click flips the key between Linear and Auto Bezier.
                        if (event.modifiers & Qt.ControlModifier) {
                            timeline.setKeyInterpolation(clipItem.clipId, clipItem.band.effect, clipItem.band.key, dot.modelData.frame,
                                                         dot.modelData.interpolation === 0 ? 5 : 0)
                            return
                        }
                        fromFrame = Math.round(dot.modelData.frame)
                        press = mapToItem(rubber, event.x, event.y)
                        startX = dot.modelData.x
                        startY = dot.modelData.y
                    }
                    onPositionChanged: (event) => {
                        if (!pressed || (event.modifiers & Qt.ControlModifier))
                            return
                        const p = mapToItem(rubber, event.x, event.y)
                        if (speedDrag) {
                            const df = Math.round((p.x - press.x) / Math.max(1, rubber.width) * clipItem.length)
                            rubber.groupShift = Math.max(clipItem.start - dot.modelData.frame, Math.min(clipItem.start + clipItem.length - 1 - dot.modelData.frame, df))
                            rubber.groupDy = 0
                            rubber.grouping = true
                            panel.showHint(panel.signedTimecode(rubber.groupShift), rubber, p.x, p.y)
                            return
                        }
                        if (group.length > 0) {
                            // Shift keeps the drag to one way, as Premiere's: in
                            // time or in level, whichever it has gone further.
                            let mx = p.x - press.x, my = p.y - press.y
                            if (event.modifiers & Qt.ShiftModifier) {
                                if (Math.abs(mx) >= Math.abs(my)) my = 0
                                else mx = 0
                            }
                            // Every picked key (or just this one) by the same time and level.
                            const df = Math.round(mx / rubber.width * clipItem.length)
                            const lo = clipItem.start, hi = clipItem.start + clipItem.length - 1
                            rubber.groupShift = Math.max(lo - Math.min(...group.map(g => g.from)), Math.min(hi - Math.max(...group.map(g => g.from)), df))
                            rubber.groupDy = -my / rubber.height
                            rubber.grouping = true
                            const level = Math.max(0, Math.min(1, dot.modelData.y + rubber.groupDy))
                            panel.showHint(panel.signedTimecode(rubber.groupShift) + "  "
                                           + rubber.label(level), rubber, p.x, p.y)
                        }
                    }
                    onCanceled: {
                        panel.hint = ""
                        speedDrag = false
                        rubber.grouping = false
                        rubber.groupShift = 0
                        rubber.groupDy = 0
                    }
                    onReleased: {
                        panel.hint = ""
                        if (speedDrag) {
                            const shift = rubber.grouping ? rubber.groupShift : 0
                            speedDrag = false
                            rubber.grouping = false
                            rubber.groupShift = 0
                            if (shift !== 0) {
                                // The band rebuilds this dot: nothing of it after.
                                timeline.dragSpeedKey(clipItem.clipId, dot.modelData.time, dot.modelData.frame + shift, speedWhole)
                                Ui.selectedKeys = []
                            }
                            return
                        }
                        if (rubber.grouping) {
                            // The ones furthest along the way go first.
                            const shift = rubber.groupShift, dy = rubber.groupDy
                            const moves = group.slice().sort((a, b) => shift > 0 ? b.from - a.from : a.from - b.from)
                            rubber.grouping = false
                            rubber.groupShift = 0
                            rubber.groupDy = 0
                            // In the panel: the first move rebuilds this dot.
                            panel.moveBandKeys(clipItem.clipId, clipItem.band.effect, clipItem.band.key, moves, shift, dy)
                        } else if (group.length === 1) {
                            Ui.selectedKeys = [rubber.entry(dot.modelData)]
                        }
                    }
                }
            }
        }
    }
    // The Pen's marquee over the clip's rubber band.
    Rectangle {
        id: penMarquee
        visible: false
        z: 6
        color: Qt.rgba(1, 1, 1, 0.12)
        border.color: "white"
        border.width: 1
    }

    // A transition dragged over the clip: where it will land, on the nearer
    // cut, as Premiere outlines it before the drop.
    property int transitionDropSide: 0 // 1 head, 2 tail
    Rectangle {
        objectName: "transitionDropHint"
        visible: clipItem.transitionDropSide !== 0
        z: 40
        // Only while a transition hangs over this clip: bound always, every
        // clip worked the default length out of the preferences (four
        // by-name lookups) again on each zoom step, half a zoom's cost on a
        // 2,000-clip timeline.
        readonly property real span: !visible ? 0 : Math.min(clipItem.width, Math.max(12, Ui.transitionFrames(clipItem.isVideo) * panel.layoutPpf
                                                                          / ((clipItem.transitionDropSide === 1 ? clipItem.hasPrev : clipItem.hasNext) ? 2 : 1)))
        x: clipItem.transitionDropSide === 1 ? 0 : clipItem.width - span
        width: span
        height: clipItem.height
        radius: 0
        color: Qt.alpha(Style.accent, 0.32)
        border.color: Style.accent
        border.width: 2
        Text {
            anchors.centerIn: parent
            id: dropLabel
            transform: Scale { origin.x: dropLabel.width / 2; xScale: clipItem.transitionDropSide !== 0 ? 1 / panel.clipStretch : 1 }
            visible: clipItem.transitionDropSide !== 0 && parent.width * panel.clipStretch > 44
            text: Ui.dragMedia && Ui.dragMedia.transition ? (Ui.dragMedia.name || "") : ""
            color: "white"
            font.pixelSize: 10
            font.weight: Font.DemiBold
            elide: Text.ElideRight
            width: clipItem.transitionDropSide !== 0 ? Math.min(implicitWidth, parent.width * panel.clipStretch - 8) : 0
        }
    }
    // Effects and transitions dragged from the Effects panel.
    DropArea {
        anchors.fill: parent
        keys: ["a1edit/effect"]
        function track(drag) {
            const effect = Ui.dragMedia
            clipItem.transitionDropSide = effect && effect.transition && effect.video === clipItem.isVideo
                                          ? (drag.x < clipItem.width / 2 ? 1 : 2) : 0
        }
        onEntered: (drag) => track(drag)
        onPositionChanged: (drag) => track(drag)
        onExited: clipItem.transitionDropSide = 0
        onDropped: (drop) => {
            clipItem.transitionDropSide = 0
            const effect = Ui.dragMedia
            if (!effect)
                return
            if (effect.isTextStyle) {
                // A text style from the bin: every text layer of the graphic takes it.
                const layers = (timeline.clip(clipItem.clipId).effects || []).filter(e => e.type === "text").map(e => e.index)
                if (layers.length > 0)
                    timeline.setLayerTextStyle(clipItem.clipId, layers, effect.styleId)
            } else if (effect.fromClip !== undefined) {
                // An effect dragged out of Effect Controls: a copy, keys and all.
                timeline.applyEffectsFrom(effect.fromClip, [effect.fromIndex], [clipItem.clipId])
            } else if (effect.transition) {
                const frame = clipItem.start + (drop.x < clipItem.width / 2 ? 0 : clipItem.length)
                timeline.applyTransitionToClip(clipItem.clipId, frame, effect.type,
                                               Ui.transitionFrames(effect.video))
            } else if (effect.look) {
                library.applyLook(effect.path, [clipItem.clipId])
                timeline.selectIds([clipItem.clipId])
                Ui.effectControlsRequested()
            } else if (effect.process) {
                // A process, generator or analysis from the Effects panel:
                // this clip is picked and the dialog opens on it.
                timeline.selectIds([clipItem.clipId])
                audioProcessDialog.openFor(effect.mode, effect.op)
            } else if (effect.preset) {
                library.applyPreset(effect.path, [clipItem.clipId])
                timeline.selectIds([clipItem.clipId])
            } else {
                timeline.addEffect([clipItem.clipId], effect.type)
                timeline.selectIds([clipItem.clipId])
                Ui.effectControlsRequested()
            }
            drop.accept()
        }
    }

    component Edge: MouseArea {
        id: edge
        required property bool head
        objectName: head ? "trimEdgeHead" : "trimEdgeTail"
        // At least 6 px to grab: on a narrow clip the edge reaches out past
        // it (into the gap or the neighbour), leaving the middle third to the
        // body, as Premiere's do.
        readonly property real grab: Math.max(6, Math.min(9, clipItem.width / 3))
        readonly property real inner: Math.min(grab, clipItem.width / 3)
        // Magnetic, as Premiere's: the edge also reaches out into empty track
        // beyond the clip, so the trim cursor shows and the edge grabs a few
        // pixels past it. Never more than half the gap, so a clip just
        // beyond keeps its own edge and body; none at a cut (the neighbour's
        // edge is right there).
        readonly property real gap: head ? clipItem.gapBefore : clipItem.gapAfter
        readonly property real reach: gap < 0 ? 8 : Math.min(8, gap * panel.layoutPpf / 2) // within the Loader's 10
        readonly property real overhang: Math.max(grab - inner, reach)
        width: inner + overhang
        height: parent.height
        enabled: (Ui.tool === "select" && !(clipItem.kind === "sequence" && clipItem.width * panel.clipStretch < panel.narrowWidth))
                 || Ui.tool === "ripple" || Ui.tool === "roll" || Ui.tool === "rateStretch"
        hoverEnabled: true
        preventStealing: true
        // Premiere's trim cursors: red bracket, yellow for ripple, a double
        // bracket for roll; Rate Stretch keeps the plain resize arrow. Under
        // Slip and Slide the edges show that tool's cursor, and under any
        // other tool none, so a disabled edge never shows a trim bracket and
        // the clip body's cursor shows through.
        // Cmd (Ctrl elsewhere) held over a Selection-tool edge makes the drag
        // a ripple, so the cursor turns to the yellow ripple bracket then.
        readonly property bool rippleHeld: typeof keyWatch !== "undefined" && (keyWatch.modifiers & Qt.ControlModifier) !== 0
        readonly property string cursorKind: Ui.tool === "ripple" || Ui.tool === "roll" || Ui.tool === "slip" || Ui.tool === "slide" ? Ui.tool
                                           : Ui.tool === "rateStretch" ? "stretch" : Ui.tool === "select" ? (rippleHeld ? "ripple" : "trim") : "none"
        // Which side of the edit point the pointer is on. As in Premiere the
        // bracket faces the pointer's side: inside the clip it points in
        // ("[>" at the start, "<]" at the end), out in the empty track past
        // the edge it points out the other way. Set while hovering only, so
        // a drag keeps the glyph it began with.
        property bool outside: false
        function applyCursor() {
            if (cursorKind === "none")
                cursorShape = undefined
            else if (typeof trimCursors === "undefined")
                cursorShape = Qt.SizeHorCursor
            else
                trimCursors.apply(edge, cursorKind, (cursorKind === "trim" || cursorKind === "ripple") && outside ? !head : head)
        }
        onCursorKindChanged: applyCursor()
        onOutsideChanged: applyCursor()
        Component.onCompleted: applyCursor()
        property real pressX
        readonly property bool hot: containsMouse || pressed
        onHotChanged: clipItem.hotEdges += hot ? 1 : -1
        Component.onDestruction: if (hot) clipItem.hotEdges -= 1
        onEntered: Ui.statusHint = Ui.tool === "select" ? qsTr("To trim, drag edge. Use Ctrl to ripple trim, Alt to trim one side of a linked clip.") : ""
        onExited: if (!pressed) { Ui.statusHint = ""; outside = false }

        property bool moved: false
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        // Right-click on a cut: its menu, as Premiere's edit point menu.
        Loader {
            id: cutMenuLoader
            active: false
            sourceComponent: PMenu {
                PMenuItem {
                    objectName: "cutApplyDefaultTransitions"
                    text: qsTr("Apply Default Transitions")
                    onTriggered: clipItem.applyCutTransitions(edge.head)
                }
            }
        }
        onPressed: (event) => {
            panel.commitZoomLayout()
            Ui.activePanel = "timeline"
            if (event.button === Qt.RightButton) {
                if (!clipItem.selected)
                    timeline.select(clipItem.clipId, false)
                cutMenuLoader.active = true
                cutMenuLoader.item.popup()
                return
            }
            moved = false
            panel.dragCancelled = false
            panel.trimId = clipItem.clipId
            panel.trimHead = head
            // Alt trims just this side of a linked clip, as the hint says.
            panel.trimLink = (event.modifiers & Qt.AltModifier) ? 0 : clipItem.link
            // Shift-click adds an edit point; the clip selection stays.
            if (!clipItem.selected && !(event.modifiers & Qt.ShiftModifier))
                timeline.select(clipItem.clipId, false)
            pressX = mapToItem(clipItem.parent, event.x, 0).x
            // The linked partners' edges sit on the same frame: snapping
            // to them made the first pixels of a linked trim stick.
            snapExclude = panel.trimLink !== 0 && timeline.linkedSelection ? timeline.dragGroup(clipItem.clipId) : [clipItem.clipId]
            panel.dragMode = Ui.tool === "select" ? edge.selectMode(event) : Ui.tool === "rateStretch" ? "stretch" : Ui.tool
            if (panel.dragMode === "trim" && !(event.modifiers & Qt.AltModifier)
                    && !Ui.editMode(clipItem.clipId, head) && timeline.selectionCount > 1) {
                panel.trimGroup = timeline.selectionTrimLimits(clipItem.clipId, head)
                if (panel.trimGroup.edges)
                    snapExclude = timeline.selection
            }
            panel.dragFrames = 0
        }
        // The Selection tool trims; Ctrl makes it a ripple. With Trim's
        // "without modifier key" preference, the outer edge of a cut between
        // two clips rolls and the rest ripples.
        function selectMode(event) {
            if (event.modifiers & Qt.ControlModifier)
                return "ripple"
            if (typeof prefs === "undefined" || !prefs.trimNoModifier)
                return "trim"
            const joined = head ? clipItem.hasPrev : clipItem.hasNext
            const outer = head ? event.x < 3 : event.x > width - 3
            return joined && outer ? "roll" : "ripple"
        }
        property var snapExclude: []
        function redrag() {
            const q = mapFromItem(null, panel.dragScenePoint.x, panel.dragScenePoint.y)
            move({ x: q.x, y: q.y, modifiers: 0 })
        }
        onPositionChanged: (event) => {
            // The edit point lies `overhang` in from the head edge's left,
            // `inner` in from the tail edge's.
            if (!pressed)
                outside = head ? event.x < overhang : event.x > inner
            move(event)
        }
        function move(event) {
            if (!pressed || !clipItem.parent || panel.dragCancelled || (pressedButtons & Qt.RightButton))
                return
            const x = mapToItem(clipItem.parent, event.x, 0).x
            if (moved)
                panel.noteDragPointer(edge, event.x, event.y, edge.redrag)
            if (!moved && Math.abs(x - pressX) < 3)
                return
            if (!moved && panel.dragMode === "ripple" && clipItem.hasPrefs && prefs.timelineLiveRipple)
                panel.rippleFollowers = timeline.rippleFollowers(clipItem.clipId, head)
            moved = true
            let d = Math.round((x - pressX) / panel.layoutPpf)
            const point = head ? clipItem.start : clipItem.start + clipItem.length
            if (Ui.snapping)
                d = panel.snap(point + d, snapExclude) - point
            if (panel.dragMode === "stretch")
                d = head ? Math.min(clipItem.length - 1, d) : Math.max(1 - clipItem.length, d)
            else if (panel.dragMode === "roll" || panel.trimGroup.edges)
                d = panel.cutPreview.edges ? Math.max(panel.cutPreview.min, Math.min(panel.cutPreview.max, d)) : 0
            else
                // A frame hold's tail has no end of media: it's one frame.
                d = head ? Math.max(-clipItem.inPoint, Math.min(clipItem.length - 1, d))
                         : Math.max(1 - clipItem.length, clipItem.isVideo && clipItem.holdAt >= 0 ? d
                                    : Math.min(clipItem.sourceFrames - clipItem.inPoint - clipItem.length, d))
            // Dragged well past the clip's other end: nothing is trimmed (the
            // clip springs back and the release leaves it alone). Stopping at
            // one frame there left a sliver a couple of pixels wide, easy to
            // make by accident and hard to see or grab afterwards. One frame
            // is still there for the asking, within a few pixels of the end.
            if (panel.dragMode === "trim" || panel.dragMode === "ripple") {
                const past = head ? x - (clipItem.start + clipItem.length) * panel.layoutPpf : clipItem.start * panel.layoutPpf - x
                if (past > 8) {
                    panel.dragFrames = 0
                    panel.trimPreview(clipItem, head, 0)
                    panel.showHint(qsTr("Past the clip's other end: it stays as it was"), clipItem, edge.x + event.x, event.y)
                    return
                }
            }
            panel.dragFrames = d
            panel.trimPreview(clipItem, head, d)
            const label = panel.dragMode === "ripple" ? qsTr("Ripple") + " " : panel.dragMode === "roll" ? qsTr("Roll") + " "
                        : panel.dragMode === "stretch" ? qsTr("Rate Stretch %1%").arg(Math.round(clipItem.speed * clipItem.length / Math.max(1, clipItem.length + (head ? -d : d)) * 100)) + " " : ""
            // Premiere's readout: the change, then the clip's new duration.
            panel.showHint(label + panel.signedTimecode(d) + "  " + qsTr("Duration: %1").arg(timeline.timecode(clipItem.length + (head ? -d : d))),
                           clipItem, edge.x + event.x, event.y)
        }
        onReleased: (event) => {
            if (event.button === Qt.RightButton)
                return
            if (panel.dragCancelled) { // Escape cancelled this trim
                panel.dragCancelled = false
                return
            }
            const d = panel.dragFrames, mode = panel.dragMode
            const groupTrim = !!panel.trimGroup.edges
            const alone = panel.trimLink === 0 && clipItem.link !== 0 // Alt: this side only
            panel.resetDrag()
            panel.endTrimPreview()
            if (!moved) {
                edge.pickEdit(event)
                return
            }
            if (d === 0)
                return
            // A picked edit point dragged: every picked one trims with it.
            if (Ui.editMode(clipItem.clipId, head) !== "" && Ui.selectedEdits.length > 1) {
                Ui.trimSelectedEdits(d)
                return
            }
            if (groupTrim)
                timeline.trimSelection(clipItem.clipId, head, d)
            else if (mode === "roll")
                timeline.rollEdit(clipItem.clipId, head, d)
            else if (mode === "stretch")
                timeline.rateStretch(clipItem.clipId, head, d)
            else
                timeline.trimClip(clipItem.clipId, head, d, mode === "ripple", alone)
        }
        onCanceled: { panel.resetDrag(); panel.endTrimPreview() }
        // A click on the edge picks the edit point, as Premiere's Selection
        // tool does: a red bracket to trim, yellow with Ctrl to ripple (the
        // Ripple and Rolling tools pick theirs). Shift adds or removes one;
        // a linked partner cut at the same frame comes too, unless Alt.
        function pickEdit(event) {
            if (Ui.tool === "rateStretch")
                return
            const mode = Ui.tool === "ripple" ? "ripple" : Ui.tool === "roll" ? "roll"
                       : (event.modifiers & Qt.ControlModifier) ? "ripple" : "trim"
            const frame = head ? clipItem.start : clipItem.start + clipItem.length
            let ids = [clipItem.clipId]
            if (timeline.linkedSelection && !(event.modifiers & Qt.AltModifier) && clipItem.link !== 0)
                for (const id of timeline.dragGroup(clipItem.clipId)) {
                    const c = timeline.clip(id)
                    if (id !== clipItem.clipId && c.link === clipItem.link && (head ? c.start : c.start + c.length) === frame)
                        ids.push(id)
                }
            const picked = ids.map(id => ({ clipId: id, head: head, mode: mode }))
            const same = (a, b) => a.clipId === b.clipId && a.head === b.head
            if (event.modifiers & Qt.ShiftModifier) {
                const had = Ui.editMode(clipItem.clipId, head) !== ""
                const rest = Ui.selectedEdits.filter(e => !picked.some(p => same(p, e)))
                Ui.selectedEdits = had ? rest : rest.concat(picked)
            } else {
                timeline.clearSelection()
                Ui.selectedEdits = picked
            }
        }

        // Premiere marks the edit point under the pointer: a solid bar the
        // clip's height on its edge, red to trim, yellow to ripple; a roll
        // marks both clips' sides of the cut.
        readonly property color barColor: cursorKind === "ripple" ? "#f2c230" : cursorKind === "stretch" ? Style.accent : "#e5372c"
        Rectangle {
            objectName: "trimEdgeBar"
            visible: edge.hot
            x: edge.head ? edge.overhang : edge.width - edge.overhang - width
            width: visible ? Math.max(1, Math.min(3, clipItem.width * panel.clipStretch / 2)) / panel.clipStretch : 3
            height: parent.height
            color: edge.barColor
        }
        Rectangle {
            visible: edge.hot && edge.cursorKind === "roll" && (edge.head ? clipItem.hasPrev : clipItem.hasNext)
            x: edge.head ? edge.overhang - width : edge.width - edge.overhang
            width: visible ? 3 / panel.clipStretch : 3
            height: parent.height
            color: edge.barColor
        }
    }
    // The trim edges, brackets and fade handles are made only for clips
    // near the view, like the body's content: six mouse areas a clip.
    Loader {
        // Wider than the clip by the most an edge reaches out (its overhang),
        // always: Qt skips a subtree for points outside it once it has seen
        // every child inside its parent, and doesn't look again when an edge
        // later grows past the clip (zoom, a neighbour moving away).
        readonly property real outside: 10
        anchors { fill: parent; leftMargin: -outside; rightMargin: -outside }
        active: clipItem.contentActive
        // Over the keyframe band (z 5): at a clip's edge the trim wins, as in
        // Premiere; a key on the edge showed the move cross there instead,
        // and Cmd over the band's line its crosshair.
        z: 6
        sourceComponent: Component {
            Item {
                Edge { id: headEdge; head: true; anchors.left: parent.left; anchors.leftMargin: 10 - headEdge.overhang }
                Edge { id: tailEdge; head: false; anchors.right: parent.right; anchors.rightMargin: 10 - tailEdge.overhang }
            }
        }
    }

    // A picked edit point: Premiere's bracket on the clip's edge, red to
    // trim or roll, yellow to ripple.
    component Bracket: Item {
        required property bool head
        readonly property string mode: Ui.editMode(clipItem.clipId, head)
        objectName: "editBracket"
        visible: mode !== ""
        // Placed only while shown: hidden on almost every clip, and each
        // zoom step re-placed both of every clip's.
        x: !visible || head ? 0 : -width
        width: visible ? Math.max(3, Math.min(8, clipItem.width * panel.clipStretch / 2)) : 0
        height: visible ? clipItem.height : 0
        z: 32
        readonly property color tint: mode === "ripple" ? "#f2c230" : "#e5372c"
        Rectangle { x: parent.head ? 0 : parent.width - 3; width: 3; height: parent.height; color: parent.tint }
        Rectangle { width: parent.width; height: 3; color: parent.tint }
        Rectangle { y: parent.height - 3; width: parent.width; height: 3; color: parent.tint }
    }

    // Fade handles, as Premiere draws them: a small square under the clip's
    // name at each end while the pointer is over it. Dragging one inward
    // fades the clip in (or out) with the default transition, as long as
    // the drag goes; on a transition already there it rides the box's inner
    // corner and changes its duration, down to none (the transition clears).
    HoverHandler { id: clipHover }
    readonly property bool fadeHandlesOn: (isVideo ? panel.clipPrefs.videoFades : panel.clipPrefs.audioFades)
                                         && kind !== "leader" && height >= 16 && !moving && !trimming && trackInfo.locked !== true
    // Wide enough on screen for both.
    readonly property bool fadeHandlesFit: fadeHandlesOn && width * panel.clipStretch >= 40
    component FadeHandle: Item {
        id: fade
        required property bool head
        readonly property real frames: head ? clipItem.transIn : clipItem.transOut
        readonly property string defaultType: clipItem.isVideo ? panel.clipPrefs.transitionVideoDefault : panel.clipPrefs.transitionAudioDefault
        property bool dragging: false
        objectName: head ? "fadeIn" : "fadeOut"
        // The part that doesn't move with zoom is worked out once per clip
        // (fadeHandlesOn): a zoom step then re-checks only the width here,
        // for both handles of every clip.
        visible: clipItem.fadeHandlesFit
        // Drawn while the pointer is over the clip; the corner grabs either way.
        readonly property bool shown: clipHover.hovered || area.containsMouse || dragging
        z: 31
        width: 14
        height: 14
        // Just inside the trim edge (Edge's width), never on it: flush in the
        // corner it took the top of the edge, so a trim started there pulled a
        // fade instead. Rides the fade's inner edge while dragging.
        readonly property real edgeRoom: 9
        // Read only with a fade there, as `cover`.
        readonly property real room: frames <= 0 ? 0 : clipItem.width * panel.clipStretch
        // Read only with a fade there: without one (most clips) a zoom step
        // has nothing to work out here.
        readonly property real cover: frames <= 0 ? 0 : (head ? clipItem.headCover : clipItem.tailCover) * panel.clipStretch
        // From the clip's own end: a zoom step moves only those with a fade.
        x: frames <= 0 ? (head ? edgeRoom : -width - edgeRoom)
                       : Math.max(edgeRoom, Math.min(room - width - edgeRoom, head ? cover - width + 1 : room - cover - 1)) - (head ? 0 : room)
        y: clipItem.transUnderName ? clipItem.transTop - 5 : 0
        Rectangle {
            x: fade.head ? 2 : parent.width - width - 2
            y: 2
            width: 8
            height: 8
            radius: 0
            opacity: fade.shown ? 1 : 0
            color: area.containsMouse || fade.dragging ? "white" : Qt.rgba(1, 1, 1, 0.8)
            border.color: Qt.rgba(0, 0, 0, 0.6)
        }
        MouseArea {
            id: area
            anchors.fill: parent
            hoverEnabled: true
            // Premiere's pointer here: the arrow with a small two-way arrow.
            cursorShape: Qt.SizeHorCursor
            Component.onCompleted: if (typeof trimCursors !== "undefined") trimCursors.apply(area, "fade", false)
            preventStealing: true
            property real pressX
            property real startFrames
            property string type
            onPressed: (event) => {
                // The fx badge sits in the same corner: a press on it is the
                // badge's (Show Clip Keyframes), not a fade.
                const badge = clipItem.badgeItem
                if (!fade.head && badge && badge.visible) {
                    const b = badge.mapFromItem(area, event.x, event.y)
                    if (b.x >= -1 && b.y >= -1 && b.x <= badge.width + 1 && b.y <= badge.height + 1) {
                        event.accepted = false
                        return
                    }
                }
                pressX = mapToItem(clipItem, event.x, 0).x
                fade.dragging = true
                startFrames = fade.frames
                const own = fade.head ? clipItem.transInType : clipItem.transOutType
                type = fade.frames > 0 && own !== "" ? own : fade.defaultType
                Ui.activePanel = "timeline"
            }
            onPositionChanged: (event) => {
                if (!pressed)
                    return
                const at = mapToItem(clipItem, event.x, 0).x
                const dx = fade.head ? at - pressX : pressX - at
                const frames = Math.max(0, Math.min(clipItem.length, Math.round(startFrames + dx / panel.layoutPpf)))
                const now = fade.head ? clipItem.transIn : clipItem.transOut
                // On one of several selected clips, every selected clip
                // fades the same (and selected neighbors cross-fade), as one
                // undo step for the drag.
                if (frames !== now) {
                    if (clipItem.selected && timeline.selection.length > 1)
                        timeline.setClipFades(timeline.selection, fade.head, frames, type)
                    else
                        timeline.setClipTransition(clipItem.clipId, fade.head, frames, frames > 0 ? type : "")
                }
                panel.showHint(clipItem.transitionHint(startFrames, frames), clipItem, at, 0)
            }
            onReleased: { fade.dragging = false; panel.hint = "" }
            onCanceled: { fade.dragging = false; panel.hint = "" }
        }
        Loader {
            active: area.containsMouse
            sourceComponent: PTip {
                visible: area.containsMouse && !area.pressed
                text: fade.frames > 0 ? qsTr("Drag to change the duration") : fade.head ? qsTr("Drag to fade in") : qsTr("Drag to fade out")
            }
        }
    }
    // What a drag of a transition's length shows, as Premiere: how far it
    // has moved and the duration now, or that letting go clears it.
    function transitionHint(from, frames) {
        if (frames <= 0)
            return qsTr("Transition will be cleared.")
        const delta = Math.round(frames - from)
        return (delta < 0 ? "-" : "+") + timeline.timecode(Math.abs(delta)) + "   " + qsTr("Duration: %1").arg(timeline.timecode(frames))
    }
    // Above the transition boxes (30), as the brackets (32) and fade
    // handles (31) were on their own.
    Loader {
        anchors.fill: parent
        z: 31
        active: clipItem.contentActive
        sourceComponent: Component {
            Item {
                // Both ends in screen pixels, including their hit areas: each
                // hangs off its own edge of the clip, so neither is placed
                // again while a zoom stretches the clip between them.
                Item {
                    height: parent.height
                    transform: panel.unstretch
                    Bracket { head: true }
                    FadeHandle { head: true }
                }
                Item {
                    x: parent.width
                    height: parent.height
                    transform: panel.unstretch
                    Bracket { head: false }
                    FadeHandle { head: false }
                }
            }
        }
    }

    // Transitions as Premiere draws them: a labeled box on the cut, each
    // clipItem drawing its half. Click to select, drag the outer edge to change
    // the duration, right-click for more.
    component TransitionBox: Rectangle {
        id: box
        required property bool head
        readonly property real frames: head ? clipItem.transIn : clipItem.transOut
        readonly property bool paired: head ? clipItem.hasPrev : clipItem.hasNext
        readonly property string type: head ? clipItem.transInType : clipItem.transOutType
        readonly property bool picked: Ui.selectedTransition !== null && Ui.selectedTransition.clipId === clipItem.clipId
                                       && Ui.selectedTransition.head === head
        // Frames before the cut, from the transition's Alignment.
        // (The clip's role, not a call on every edit: hundreds of boxes each
        // asked the timeline again after any edit anywhere.)
        readonly property real lead: paired ? (head ? clipItem.transInLead : clipItem.transOutLead) : 0
        // Frames the clips lack under it, repeated: drawn as warning stripes.
        // From the clip's neighbours, worked out with them in the model.
        readonly property var shortfall: paired ? (head ? clipItem.shortfallIn : clipItem.shortfallOut) : ({ start: 0, end: 0 })
        // The cut it sits on, so either half picked lights the whole box.
        readonly property real cut: head ? clipItem.start : clipItem.start + clipItem.length
        readonly property bool lit: picked || (paired && Ui.selectedTransition !== null && Ui.selectedTransition.track === clipItem.track
                                              && Ui.selectedTransition.cut === cut && Ui.selectedTransition.head !== head)
        function pick() { Ui.selectedTransition = { clipId: clipItem.clipId, head: box.head, track: clipItem.track, cut: box.cut } }
        visible: frames > 0
        z: 30
        // A bar under the clip's name, as Premiere draws it.
        y: clipItem.transTop
        height: clipItem.transHeight
        // This clip's side of the cut; the other clip draws the rest.
        width: Math.max(2, Math.min(clipItem.width, (paired ? (head ? frames - lead : lead) : frames) * panel.layoutPpf))
        x: 0 // the Loader places it
        color: "transparent"
        clip: true
        // The curve it runs along (Ease In and Ease Out, or an audio fade's
        // gain), worked out when the transition changes, not per zoom step.
        readonly property int ease: head ? clipItem.transInEase : clipItem.transOutEase
        readonly property var curve: timeline.transitionCurve(type, ease < 0 ? 0 : Math.floor(ease / 1000), ease < 0 ? 0 : ease % 1000, 24)
        // Both halves draw the whole box (fill, outline, the ramp and its
        // name), each clipped to its side of the cut, so the two read as a
        // single block across the cut, as in Premiere.
        Item {
            id: whole
            x: box.head && box.paired ? -box.lead * panel.layoutPpf : 0
            width: Math.max(4, box.frames * panel.layoutPpf)
            height: box.height
            // A dark bar with a light outline; picked, it turns light with a
            // white outline.
            Rectangle {
                anchors.fill: parent
                radius: 0
                color: box.lit ? Qt.rgba(0.80, 0.80, 0.84, 0.50) : Qt.rgba(0.03, 0.03, 0.07, 0.66)
                border.color: box.lit ? "white" : Qt.rgba(1, 1, 1, 0.62)
                border.width: box.lit ? 2 : 1
            }
            // The ramp: how much of the incoming picture (or sound) there is
            // across the transition, along its curve; at a clip's free end the
            // clip itself, falling away. An audio crossfade also draws the
            // outgoing side's line. Painted at one of a few widths and
            // stretched to the box: a zoom step repaints it only when it
            // passes one, and its picture stays small however wide the box.
            Canvas {
                id: ramp
                x: 1
                y: 1
                readonly property real span: Math.max(1, whole.width - 2)
                width: span <= 48 ? 48 : span <= 96 ? 96 : span <= 192 ? 192 : span <= 384 ? 384 : 768
                height: Math.max(1, whole.height - 2)
                transform: Scale { xScale: ramp.span / ramp.width }
                readonly property bool falling: !box.paired && !box.head
                readonly property var curve: box.curve
                readonly property bool lit: box.lit
                onCurveChanged: requestPaint()
                onLitChanged: requestPaint()
                onFallingChanged: requestPaint()
                onWidthChanged: requestPaint()
                onHeightChanged: requestPaint()
                onPaint: {
                    const ctx = getContext("2d")
                    ctx.reset()
                    const w = width, h = height, c = curve, n = c.length - 1
                    if (n < 1)
                        return
                    const trace = (mirror) => {
                        for (let i = 0; i <= n; ++i) {
                            const y = (1 - c[mirror ? n - i : i]) * h
                            if (i === 0) ctx.moveTo(0, y)
                            else ctx.lineTo(i / n * w, y)
                        }
                    }
                    ctx.beginPath()
                    trace(falling)
                    ctx.lineTo(w, h)
                    ctx.lineTo(0, h)
                    ctx.closePath()
                    ctx.fillStyle = lit ? "rgba(255, 255, 255, 0.86)" : "rgba(255, 255, 255, 0.36)"
                    ctx.fill()
                    if (!clipItem.isVideo && box.paired) {
                        ctx.beginPath()
                        trace(true)
                        ctx.lineWidth = 1.2
                        ctx.strokeStyle = lit ? "rgba(20, 20, 24, 0.9)" : "rgba(255, 255, 255, 0.7)"
                        ctx.stroke()
                    }
                }
            }
            // Its name at the left of the bar, on a dark tab so it reads over
            // the ramp; audio transitions are named too.
            Rectangle {
                transform: panel.unstretch
                x: 2 / panel.clipStretch
                y: 2
                visible: whole.width * panel.clipStretch > 30 && whole.height >= 12
                width: Math.min(label.implicitWidth + 8, whole.width * panel.clipStretch - 5)
                height: Math.min(14, whole.height - 4)
                radius: 0
                color: box.lit ? Qt.rgba(0.03, 0.03, 0.07, 0.62) : Qt.rgba(0.03, 0.03, 0.07, 0.4)
                Text {
                    id: label
                    objectName: "transitionName"
                    x: 4
                    width: parent.width - 6
                    anchors.verticalCenter: parent.verticalCenter
                    text: Ui.transitionName(box.type)
                    color: "white"
                    font.family: Style.font
                    font.pixelSize: 10
                    elide: Text.ElideRight
                }
            }
            // Insufficient media: red and white stripes over the frames that
            // repeat, at the start (the incoming clip runs out) and the end
            // (the outgoing one does). Made only when some are missing.
            Repeater {
                model: box.shortfall.start > 0 || box.shortfall.end > 0 ? [true, false] : []
                Loader {
                    id: warning
                    required property bool modelData
                    readonly property real span: (modelData ? box.shortfall.start : box.shortfall.end) * panel.layoutPpf
                    active: span > 0
                    objectName: modelData ? "insufficientStart" : "insufficientEnd"
                    x: modelData ? 0 : whole.width - width
                    width: Math.min(whole.width, span)
                    height: whole.height
                    sourceComponent: Canvas {
                        onWidthChanged: requestPaint()
                        onHeightChanged: requestPaint()
                        onPaint: {
                            const ctx = getContext("2d")
                            ctx.reset()
                            ctx.fillStyle = Qt.rgba(0.85, 0.15, 0.12, 0.55)
                            ctx.fillRect(0, 0, width, height)
                            ctx.strokeStyle = Qt.rgba(1, 1, 1, 0.75)
                            ctx.lineWidth = 1.5
                            ctx.beginPath()
                            for (let x = -height; x < width; x += 6) {
                                ctx.moveTo(x, height)
                                ctx.lineTo(x + height, 0)
                            }
                            ctx.stroke()
                        }
                    }
                    HoverHandler { id: warningHover }
                    PTip { visible: warningHover.hovered; text: qsTr("Insufficient media: %n frame(s) repeat here", "", warning.modelData ? box.shortfall.start : box.shortfall.end) }
                }
            }
        }
        MouseArea {
            // The strip at the clip's own edge stays the clip's: its trim
            // handle (and drawn trim cursor) sits under the box there.
            // (The Edge's grab width, up to a third of the box.)
            readonly property real edgeStrip: Math.min(9, box.width / 3)
            anchors { fill: parent; leftMargin: box.head ? edgeStrip : 0; rightMargin: box.head ? 0 : edgeStrip }
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            // Premiere's pointing hand over a transition (its far edge keeps
            // the resize arrow).
            cursorShape: Qt.PointingHandCursor
            // Dragging the box of a transition between two clips moves the
            // cut and the transition with it (a rolling edit), as in
            // Premiere 26; screen x, since the clip moves under the pointer.
            preventStealing: true
            property real pressGlobalX
            property int rolled: 0
            property bool rolling: false
            onPressed: (event) => {
                Ui.activePanel = "timeline"
                box.pick()
                pressGlobalX = mapToGlobal(event.x, 0).x
                rolled = 0
                rolling = false
                if (event.button === Qt.RightButton) {
                    transitionMenuLoader.active = true
                    transitionMenuLoader.item.popup()
                }
            }
            onPositionChanged: (event) => {
                if (!pressed || !box.paired || !(pressedButtons & Qt.LeftButton) || trackInfo.locked === true)
                    return
                const dx = mapToGlobal(event.x, 0).x - pressGlobalX
                if (!rolling && Math.abs(dx) < 6)
                    return
                rolling = true
                const want = Math.round(dx / panel.layoutPpf)
                if (want !== rolled && timeline.rollTransitionCut(clipItem.clipId, box.head, want - rolled))
                    rolled = want
                panel.showHint(qsTr("Move Cut %1").arg(timeline.timecode(Math.abs(rolled))), clipItem, mapToItem(clipItem, event.x, 0).x, 0)
            }
            onReleased: { rolling = false; panel.hint = "" }
            onDoubleClicked: {
                box.pick()
                if (Ui.transitionDialog)
                    Ui.transitionDialog.openFor(clipItem.clipId, box.head)
            }
        }
        // The far edge changes the duration, under Premiere's red trim
        // bracket; dragged all the way back, letting go clears the transition.
        MouseArea {
            id: lengthEdge
            width: 6
            height: parent.height
            x: box.head ? parent.width - 3 : -3
            cursorShape: Qt.SizeHorCursor
            Component.onCompleted: if (typeof trimCursors !== "undefined") trimCursors.apply(lengthEdge, "trim", !box.head)
            preventStealing: true
            property real pressX
            property real startFrames
            property bool clears: false
            onPressed: (event) => {
                pressX = mapToItem(clipItem, event.x, 0).x
                startFrames = box.frames
                clears = false
                box.pick()
            }
            onPositionChanged: (event) => {
                if (!pressed)
                    return
                const dx = mapToItem(clipItem, event.x, 0).x - pressX
                // Centered, the duration grows on both sides of the cut.
                const scale = box.paired && Math.abs(box.lead * 2 - box.frames) <= 1 ? 2 : 1
                const wanted = Math.round(startFrames + (box.head ? dx : -dx) * scale / panel.layoutPpf)
                clears = wanted <= 0
                const frames = Math.max(1, wanted)
                if (frames !== box.frames)
                    timeline.setClipTransition(clipItem.clipId, box.head, frames, box.type)
                panel.showHint(clipItem.transitionHint(startFrames, clears ? 0 : frames), clipItem, mapToItem(clipItem, event.x, 0).x, 0)
            }
            onReleased: {
                panel.hint = ""
                if (clears) {
                    timeline.setClipTransition(clipItem.clipId, box.head, 0, "")
                    Ui.selectedTransition = null
                }
            }
            onCanceled: panel.hint = ""
        }
        // Built on the first right-click: a menu per transition up front
        // costs hundreds of items on a long timeline.
        Loader { id: transitionMenuLoader; active: false; sourceComponent: transitionMenuComponent }
        Component { id: transitionMenuComponent
        PMenu {
            id: transitionMenu
            readonly property bool isDefault: box.type === (clipItem.isVideo ? panel.clipPrefs.transitionVideoDefault : panel.clipPrefs.transitionAudioDefault)
            PMenuItem {
                text: qsTr("Set Selected as Default Transition")
                enabled: !transitionMenu.isDefault
                onTriggered: prefs.set(clipItem.isVideo ? "transitionVideoDefault" : "transitionAudioDefault", box.type)
            }
            PMenuItem { text: qsTr("Transition Settings…"); onTriggered: if (Ui.transitionDialog) Ui.transitionDialog.openFor(clipItem.clipId, box.head) }
            PMenuItem { text: qsTr("Set Duration…"); onTriggered: Ui.run("internal.transitionDuration") }
            PMenuSeparator {}
            PMenuItem {
                text: qsTr("Cut")
                onTriggered: {
                    Ui.transitionClipboard = { video: clipItem.isVideo, type: box.type, frames: box.frames }
                    timeline.setClipTransition(clipItem.clipId, box.head, 0, "")
                    Ui.selectedTransition = null
                }
            }
            PMenuItem { text: qsTr("Copy"); onTriggered: Ui.transitionClipboard = { video: clipItem.isVideo, type: box.type, frames: box.frames } }
            PMenuItem {
                text: qsTr("Paste")
                enabled: !!Ui.transitionClipboard && Ui.transitionClipboard.video === clipItem.isVideo
                onTriggered: timeline.setClipTransition(clipItem.clipId, box.head, Ui.transitionClipboard.frames, Ui.transitionClipboard.type)
            }
            PMenu {
                title: qsTr("Replace With")
                Repeater {
                    model: clipItem.isVideo ? Ui.videoTransitions : Ui.audioTransitions
                    PMenuItem {
                        required property string modelData
                        text: Ui.transitionName(modelData)
                        checkable: true
                        checked: box.type === modelData
                        onTriggered: timeline.setClipTransition(clipItem.clipId, box.head, box.frames, modelData)
                    }
                }
            }
            PMenuSeparator {}
            PMenuItem { text: qsTr("Clear"); onTriggered: { timeline.setClipTransition(clipItem.clipId, box.head, 0, ""); Ui.selectedTransition = null } }
        }
        }
    }
    // Only clips with a transition at that end, near the view, make a box.
    Loader { active: clipItem.transIn > 0 && clipItem.contentActive; z: 30; sourceComponent: Component { TransitionBox { head: true } } }
    Loader { active: clipItem.transOut > 0 && clipItem.contentActive; z: 30; x: clipItem.width - width; sourceComponent: Component { TransitionBox { head: false } } }
    // Smart Zoom's zoom blocks (ZoomLane.qml), along the bottom of the clip.
    Loader {
        active: clipItem.contentActive && clipItem.clipId > 0 && clipItem.isVideo && typeof screenTools !== "undefined" && (screenTools.revision, screenTools.hasZoom(clipItem.clipId))
        z: 25
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom; bottomMargin: 1 }
        sourceComponent: Component { ZoomLane { host: clipItem; panel: clipItem.panel } }
    }
}
